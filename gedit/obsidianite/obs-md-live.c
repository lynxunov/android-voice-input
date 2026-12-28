/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Markdown live preview model. See obs-md-live.h.
 *
 * cmark-gfm gives source positions for blocks and inlines, but some of them
 * are approximate (code spans exclude their backticks, setext headings and
 * rules end on the following line, positions in lazy continuation lines can
 * be off). Positions are therefore only used as hints: every piece of markup
 * that is hidden or drawn over is found and checked in the text itself, and
 * skipped when the check fails. A failed check never hides anything.
 *
 * Obsidian's extensions are found by a pre-pass over the lines: the
 * frontmatter, fenced code, code spans, comments and math. The bytes of the
 * frontmatter, comments and math are replaced (in a copy given to cmark) by
 * neutral characters of the same length, so that cmark sees no Markdown in
 * them and every position stays the same. Wikilinks, highlights, tags and
 * escapes are found after the parse, outside code and math.
 */

#include "obs-md-live.h"
#include <string.h>
#include <cmark-gfm.h>
#include <cmark-gfm-extension_api.h>
#include <cmark-gfm-core-extensions.h>
#include "obs-uri-policy.h"

/* aux values of OBS_MD_MARKUP spans: which check applies */
enum
{
	MARKUP_DELIM = 0,  /* only delimiter characters */
	MARKUP_LINK_TAIL,  /* "](destination)" or "][label]" */
	MARKUP_FENCE,      /* a code fence line: fence run + info string */
	MARKUP_WIKI_OPEN,  /* "[[", "![[" or "[[target|" */
	MARKUP_WIKI_CLOSE, /* "]]" */
	MARKUP_HTML,       /* one HTML tag */
	MARKUP_ESCAPE,     /* a backslash before ASCII punctuation */
	MARKUP_HL_COLOR    /* "==" and a highlight color emoji (1.3.0) */
};

/* byte classes of the pre-pass */
enum
{
	B_TEXT = 0,
	B_CODE,
	B_MATH,
	B_FRONT,
	B_COMMENT
};

#define MAX_QUOTE_LEVEL 16
#define MAX_LIST_DEPTH  32
#define MAX_HTML_STACK  32
#define MAX_FRONT_LINES 2000
#define MAX_TAG_LEN     256
#define MAX_HL_LINES    64      /* a highlight reaches at most this many lines further */

typedef struct
{
	const gchar *text;     /* the document */
	gchar *mtext;          /* the copy given to cmark (masked) */
	guint8 *cls;           /* byte classes */
	gsize len;
	GArray *line_starts;   /* guint32 byte offsets, one per line */
	ObsMdLive *live;
	ObsCss *css;
	guint front_last;      /* last line of the frontmatter, or G_MAXUINT */
	/* HTML inline styling inside the current paragraph */
	struct
	{
		gchar *name;
		guint line;
		guint col;
		ObsMdTextStyle style;
	} html_stack[MAX_HTML_STACK];
	guint html_depth;
	guint list_cols[MAX_LIST_DEPTH];
	guint list_depth;
	/* the closing "==" of a highlight over several lines, found while
	 * scanning its opening line: not an opener when its line is scanned */
	guint hl_close_line;
	gsize hl_close_col;
} Ctx;

/* ------------------------------------------------------------ positions --- */

static guint
n_lines (Ctx *c)
{
	return c->line_starts->len;
}

static gsize
line_start (Ctx *c, guint line)
{
	return g_array_index (c->line_starts, guint32, line);
}

/* Length of @line without its line terminator. */
static gsize
line_len (Ctx *c, guint line)
{
	gsize s = line_start (c, line);
	gsize e = (line + 1 < n_lines (c)) ? line_start (c, line + 1) : c->len;

	while (e > s && (c->text[e - 1] == '\n' || c->text[e - 1] == '\r'))
	{
		e--;
	}
	return e - s;
}

/* Byte at (line, col), or 0 outside the line. */
static gchar
ch (Ctx *c, guint line, gssize col)
{
	if (line >= n_lines (c) || col < 0 || (gsize) col >= line_len (c, line))
	{
		return 0;
	}
	return c->text[line_start (c, line) + col];
}

static gboolean
line_is_blank (Ctx *c, guint line)
{
	const gchar *s = c->text + line_start (c, line);
	gsize n = line_len (c, line);
	gsize i;

	for (i = 0; i < n; i++)
	{
		if (s[i] != ' ' && s[i] != '\t')
		{
			return FALSE;
		}
	}
	return TRUE;
}

/* @line begins a list item ("- ", "* ", "+ ", "1. ", "1) "), after
 * indentation and quote markers */
static gboolean
line_starts_item (Ctx *c, guint line)
{
	const gchar *s = c->text + line_start (c, line);
	gsize n = line_len (c, line);
	gsize i = 0;
	gsize d;

	while (i < n && (s[i] == ' ' || s[i] == '\t' || s[i] == '>'))
	{
		i++;
	}
	if (i < n && (s[i] == '-' || s[i] == '*' || s[i] == '+'))
	{
		return i + 1 < n && (s[i + 1] == ' ' || s[i + 1] == '\t');
	}
	d = i;
	while (i < n && g_ascii_isdigit (s[i]))
	{
		i++;
	}
	return i > d && i + 1 < n && (s[i] == '.' || s[i] == ')') && (s[i + 1] == ' ' || s[i + 1] == '\t');
}

/* A hidden part of a link that is shown only while the cursor or the
 * selection touches the link itself, not its whole line (as in Obsidian):
 * aux2 (of the hidden markup and of the link text) holds
 * OBS_MD_ELEMENT_REVEAL, the link's first column (bits 16-30) and
 * its end column (bits 0-15); the link's lines are the reveal lines. Columns
 * beyond those bits fall back to the line. */
static guint32
element_aux2 (guint sc,
              guint ec)
{
	if (sc > 0x7fff || ec > 0xffff)
	{
		return 0;
	}
	return OBS_MD_ELEMENT_REVEAL | (guint32) sc << 16 | (guint32) ec;
}

static guint32
str_hash (const gchar *s)
{
	guint32 h = 2166136261u;

	for (; s != NULL && *s != '\0'; s++)
	{
		h = (h ^ (guchar) *s) * 16777619u;
	}
	return h;
}

static gboolean markup_only_bytes (const ObsMdSpan *span, const gchar *text, gsize len, gsize a, gsize b);

static gboolean
add_span_full (Ctx     *c,
               guint    kind,
               guint    what,
               guint    sl,
               guint    sc,
               guint    el,
               guint    ec,
               guint    rf,
               guint    rl,
               guint32  aux,
               guint32  aux2,
               guint32  ident)
{
	ObsMdSpan s;

	if (c->live->spans->len >= OBS_MD_LIVE_MAX_SPANS)
	{
		c->live->truncated = TRUE;
		return FALSE;
	}
	if (sl >= n_lines (c) || el >= n_lines (c) || el < sl || (el == sl && ec < sc))
	{
		return FALSE;
	}
	if (el == sl && ec == sc && !(kind == OBS_MD_SPAN_RENDER || (kind == OBS_MD_SPAN_STYLE && sc == 0)))
	{
		return FALSE;
	}
	if (sc > line_len (c, sl) || ec > line_len (c, el))
	{
		return FALSE;
	}
	s.start_line = sl;
	s.start_col = sc;
	s.end_line = el;
	s.end_col = ec;
	s.reveal_first = MIN (rf, sl);
	s.reveal_last = MAX (rl, el);
	s.kind = kind;
	s.what = what;
	s.aux = aux;
	s.aux2 = aux2;
	s.ident = ident;
	/* the safety property, enforced for every span that hides, covers or
	 * replaces text, whatever the parser reported */
	if (kind != OBS_MD_SPAN_STYLE &&
	    !markup_only_bytes (&s, c->text, c->len, line_start (c, sl) + sc, line_start (c, el) + ec))
	{
		return FALSE;
	}
	g_array_append_val (c->live->spans, s);
	return TRUE;
}

static gboolean
add_span (Ctx    *c,
          guint   kind,
          guint   what,
          guint   sl,
          guint   sc,
          guint   el,
          guint   ec,
          guint   rf,
          guint   rl,
          guint32 aux)
{
	return add_span_full (c, kind, what, sl, sc, el, ec, rf, rl, aux, 0, aux);
}

static void
style_lines_range (Ctx *c, guint what, guint first, guint last, guint32 aux, guint32 aux2, guint32 ident,
                   gboolean block_reveal)
{
	guint l;

	for (l = first; l <= last && l < n_lines (c); l++)
	{
		/* Empty lines get a zero-width span; the GTK side extends paragraph
		 * styles to the line end. */
		ObsMdSpan s;

		if (c->live->spans->len >= OBS_MD_LIVE_MAX_SPANS)
		{
			c->live->truncated = TRUE;
			return;
		}
		s.start_line = s.end_line = l;
		s.start_col = 0;
		s.end_col = line_len (c, l);
		/* a block style names its whole block (for incremental updates) */
		s.reveal_first = block_reveal ? first : l;
		s.reveal_last = block_reveal ? last : l;
		s.kind = OBS_MD_SPAN_STYLE;
		s.what = what;
		s.aux = aux;
		s.aux2 = aux2;
		s.ident = ident;
		g_array_append_val (c->live->spans, s);
	}
}

static void
style_lines_full (Ctx *c, guint what, guint first, guint last, guint32 aux, guint32 aux2, guint32 ident)
{
	style_lines_range (c, what, first, last, aux, aux2, ident, FALSE);
}

static void
style_lines (Ctx *c, guint what, guint first, guint last, guint32 aux)
{
	style_lines_full (c, what, first, last, aux, 0, aux);
}

/* cmark positions are 1-based; columns are byte columns, the end column is
 * inclusive, and an end column of 0 means "end of the previous line". */
typedef struct { gint sl, sc, el, ec; } Pos;   /* 0-based, ec exclusive */

static gboolean node_pos_full (Ctx *c, cmark_node *n, Pos *p, gboolean clamp);

static gboolean
node_pos (Ctx *c, cmark_node *n, Pos *p)
{
	return node_pos_full (c, n, p, FALSE);
}

/* The first column of the content of line l (0-based) of a paragraph
 * that is quotes deep: after the quote markers and the indentation. A
 * lazy continuation line may lack the markers. */
static gint
content_start (Ctx *c, guint l, guint quotes)
{
	gint k = 0;
	guint q;

	while (ch (c, l, k) == ' ' || ch (c, l, k) == '\t')
	{
		k++;
	}
	for (q = 0; q < quotes && ch (c, l, k) == '>'; q++)
	{
		k++;
		while (ch (c, l, k) == ' ' || ch (c, l, k) == '\t')
		{
			k++;
		}
	}
	return k;
}

/* cmark gives the columns of inlines on the second and following lines
 * of a paragraph as if those lines started where its first line does
 * (from the start of the content in the line). In a lazy continuation
 * line ("- item" then "**text**" at column 0) or a line indented more,
 * they are off by the difference: corrected here. */
static gint
inline_col_fix (Ctx *c, cmark_node *n, gint line)
{
	cmark_node *par = cmark_node_parent (n);
	cmark_node *a;
	guint quotes = 0;
	gint pl;
	gint pc;

	while (par != NULL && cmark_node_get_type (par) != CMARK_NODE_PARAGRAPH)
	{
		if ((cmark_node_get_type (par) & CMARK_NODE_TYPE_MASK) == CMARK_NODE_TYPE_BLOCK)
		{
			return 0;   /* an inline in a block other than a paragraph */
		}
		par = cmark_node_parent (par);
	}
	if (par == NULL)
	{
		return 0;
	}
	pl = cmark_node_get_start_line (par);
	pc = cmark_node_get_start_column (par);
	if (line <= pl || pc < 1 || line - 1 >= (gint) n_lines (c))
	{
		return 0;
	}
	for (a = cmark_node_parent (par); a != NULL; a = cmark_node_parent (a))
	{
		if (cmark_node_get_type (a) == CMARK_NODE_BLOCK_QUOTE)
		{
			quotes++;
		}
	}
	return content_start (c, line - 1, quotes) - (pc - 1);
}

/* the start (first descendant) or the end (last descendant) of an inline
 * node's content, 1-based and corrected like the node's own */
static gboolean
descendant_pos (Ctx *c, cmark_node *n, gboolean first, gint *line, gint *col)
{
	cmark_node *k;

	for (k = first ? cmark_node_first_child (n) : cmark_node_last_child (n); k != NULL;
	     k = first ? cmark_node_next (k) : cmark_node_previous (k))
	{
		gint l = first ? cmark_node_get_start_line (k) : cmark_node_get_end_line (k);
		gint col0 = first ? cmark_node_get_start_column (k) : cmark_node_get_end_column (k);

		if (l >= 1 && col0 >= 1)
		{
			*line = l;
			*col = col0 + inline_col_fix (c, k, l);
			return *col >= 1;
		}
		if (cmark_node_first_child (k) != NULL && descendant_pos (c, k, first, line, col))
		{
			return TRUE;
		}
	}
	return FALSE;
}

/* cmark-gfm 0.29.0.gfm.13 gets some multi-line inlines wrong: a
 * strikethrough over two lines ends (by its positions) on its first line,
 * and a link whose text starts on an earlier line than its destination
 * starts (by its positions) on the destination's line. Such a node is
 * stretched over its content, plus the delimiters next to it (D-MD-28). */
static void
container_pos_fix (Ctx *c, cmark_node *n, gint *sl, gint *sc, gint *el, gint *ec)
{
	gint l;
	gint col;

	if (descendant_pos (c, n, TRUE, &l, &col) && *sl > l)
	{
		gint k = col - 1;   /* 1-based column of the character before the content */
		gint run = 0;

		while (k >= 1 && run < 3 && strchr ("~*_[!=", ch (c, l - 1, k - 1)) != NULL &&
		       ch (c, l - 1, k - 1) != '\0')
		{
			k--;
			run++;
		}
		*sl = l;
		*sc = k + 1;
	}
	if (*ec >= 1 && descendant_pos (c, n, FALSE, &l, &col) && *el < l)
	{
		gint k = col;   /* the content's last column; delimiters follow */
		gint run = 0;

		while (run < 3 && ch (c, l - 1, k) != '\0' && strchr ("~*_", ch (c, l - 1, k)) != NULL)
		{
			k++;
			run++;
		}
		*el = l;
		*ec = k;
	}
}

/* cmark-gfm gives nested emphasis made of one delimiter run ("***x***",
 * "**_x_**" is fine) the positions of the outermost node: the inner node is
 * moved inside the delimiters of the nodes around it (1.3.0, D-MD-28) */
static void
nested_delim_fix (cmark_node *n, gint *sc, gint *ec)
{
	cmark_node *a;
	gint sl = cmark_node_get_start_line (n);
	gint el = cmark_node_get_end_line (n);
	gint sc0 = *sc;
	gint ec0 = *ec;
	cmark_node_type t = cmark_node_get_type (n);

	if (t != CMARK_NODE_EMPH && t != CMARK_NODE_STRONG)
	{
		return;
	}
	for (a = cmark_node_parent (n); a != NULL; a = cmark_node_parent (a))
	{
		cmark_node_type at = cmark_node_get_type (a);
		gint len = at == CMARK_NODE_STRONG ? 2 : 1;

		if ((at != CMARK_NODE_EMPH && at != CMARK_NODE_STRONG) ||
		    cmark_node_get_start_line (a) != sl || cmark_node_get_start_column (a) != sc0 ||
		    cmark_node_get_end_line (a) != el || cmark_node_get_end_column (a) != ec0)
		{
			break;
		}
		*sc += len;
		*ec -= len;
	}
}

static gboolean
node_pos_full (Ctx *c, cmark_node *n, Pos *p, gboolean clamp)
{
	gint sl = cmark_node_get_start_line (n);
	gint sc = cmark_node_get_start_column (n);
	gint el = cmark_node_get_end_line (n);
	gint ec = cmark_node_get_end_column (n);

	if (sl < 1 || sc < 1 || el < 1)
	{
		return FALSE;
	}
	if (ec >= 1)
	{
		nested_delim_fix (n, &sc, &ec);
	}
	if ((cmark_node_get_type (n) & CMARK_NODE_TYPE_MASK) == CMARK_NODE_TYPE_INLINE)
	{
		sc += inline_col_fix (c, n, sl);
		if (ec >= 1)
		{
			ec += inline_col_fix (c, n, el);
			if (ec < 1)
			{
				return FALSE;
			}
		}
		if (sc < 1)
		{
			return FALSE;
		}
		container_pos_fix (c, n, &sl, &sc, &el, &ec);
	}
	p->sl = sl - 1;
	p->sc = sc - 1;
	if (ec < 1)
	{
		p->el = el - 2;
		if (p->el < p->sl)
		{
			p->el = p->sl;
		}
		p->ec = (p->el >= 0 && (guint) p->el < n_lines (c)) ? (gint) line_len (c, p->el) : 0;
	}
	else
	{
		p->el = el - 1;
		p->ec = ec;
	}
	if ((guint) p->sl >= n_lines (c) || (guint) p->el >= n_lines (c))
	{
		return FALSE;
	}
	if ((gsize) p->sc > line_len (c, p->sl))
	{
		if (!clamp)
		{
			return FALSE;
		}
		p->sc = line_len (c, p->sl);
	}
	if ((gsize) p->ec > line_len (c, p->el))
	{
		p->ec = line_len (c, p->el);
	}
	return TRUE;
}

static gboolean
is_type (cmark_node *n, const gchar *name)
{
	const gchar *t = cmark_node_get_type_string (n);
	return t != NULL && strcmp (t, name) == 0;
}

static gint
find_on_line (Ctx *c, gint line, const gchar *needle, gsize nlen, gint near)
{
	/* The occurrence nearest to @near: searched outward from it, so that a
	 * line with thousands of inline nodes stays linear (it was a scan of
	 * the whole line per node, found by T-SEC-5). */
	const gchar *l = c->text + line_start (c, line);
	gsize len = line_len (c, line);
	gint last;
	gint d;

	if (nlen == 0 || nlen > len)
	{
		return -1;
	}
	last = (gint) (len - nlen);
	near = CLAMP (near, 0, last);
	for (d = 0; d <= last; d++)
	{
		gint a = near - d;
		gint b = near + d;

		if (a < 0 && b > last)
		{
			break;
		}
		if (a >= 0 && memcmp (l + a, needle, nlen) == 0)
		{
			return a;
		}
		if (d > 0 && b <= last && memcmp (l + b, needle, nlen) == 0)
		{
			return b;
		}
	}
	return -1;
}

/* --------------------------------------------------------------- blocks --- */

static guint32
block_hash (const ObsMdBlock *b)
{
	guint32 h = (b->type + 1) * 2654435761u;
	guint i;

	h ^= str_hash (b->text) * 3u;
	h ^= str_hash (b->text2) * 7u;
	h ^= str_hash (b->align) * 11u;
	h = (h ^ b->n_rows) * 16777619u;
	h = (h ^ b->n_cols) * 16777619u;
	if (b->cells != NULL)
	{
		for (i = 0; i < b->cells->len; i++)
		{
			h = (h ^ str_hash (g_ptr_array_index (b->cells, i))) * 16777619u;
		}
	}
	return h ? h : 1;
}

static void
block_free (gpointer data)
{
	ObsMdBlock *b = data;

	g_free (b->text);
	g_free (b->text2);
	g_free (b->align);
	if (b->cells != NULL)
	{
		g_ptr_array_unref (b->cells);
	}
	g_free (b);
}

static guint
add_block (Ctx *c, ObsMdBlock *b)
{
	b->hash = block_hash (b);
	g_ptr_array_add (c->live->blocks, b);
	return c->live->blocks->len - 1;
}

static ObsMdBlock *
new_block (guint type)
{
	ObsMdBlock *b = g_new0 (ObsMdBlock, 1);

	b->type = type;
	return b;
}

static guint
add_style (Ctx *c, const ObsMdTextStyle *style)
{
	ObsMdTextStyle *s = g_new (ObsMdTextStyle, 1);

	*s = *style;
	g_ptr_array_add (c->live->styles, s);
	return c->live->styles->len - 1;
}

/* the source of lines @first..@last (with newlines) */
static gchar *
lines_text (Ctx *c, guint first, guint last)
{
	GString *s = g_string_new (NULL);
	guint l;

	for (l = first; l <= last && l < n_lines (c); l++)
	{
		g_string_append_len (s, c->text + line_start (c, l), line_len (c, l));
		if (l < last)
		{
			g_string_append_c (s, '\n');
		}
	}
	return g_string_free (s, FALSE);
}

/* ------------------------------------------------------------- pre-pass --- */

static void
mask (Ctx *c, gsize a, gsize b, guint8 k, gchar fill)
{
	gsize i;

	for (i = a; i < b && i < c->len; i++)
	{
		c->cls[i] = k;
		if (c->mtext[i] != '\n' && c->mtext[i] != '\r')
		{
			c->mtext[i] = fill;
		}
	}
}

/* bytes the post-parse scan must not look at (code, link destinations, HTML) */
static void
protect (Ctx *c, guint sl, guint sc, guint el, guint ec)
{
	gsize a;
	gsize b;
	gsize i;

	if (sl >= n_lines (c) || el >= n_lines (c))
	{
		return;
	}
	a = line_start (c, sl) + MIN (sc, line_len (c, sl));
	b = line_start (c, el) + MIN (ec, line_len (c, el));
	for (i = a; i < b && i < c->len; i++)
	{
		if (c->cls[i] == B_TEXT)
		{
			c->cls[i] = B_CODE;
		}
	}
}

static gboolean
line_is (Ctx *c, guint l, const gchar *what)
{
	const gchar *s = c->text + line_start (c, l);
	gsize n = line_len (c, l);
	gsize w = strlen (what);

	while (n > w && (s[n - 1] == ' ' || s[n - 1] == '\t'))
	{
		n--;
	}
	return n == w && memcmp (s, what, w) == 0;
}

/* ---- frontmatter: a small subset of YAML ---- */

static gchar *
yaml_scalar (const gchar *s, gsize n)
{
	gchar *v;

	while (n > 0 && g_ascii_isspace (*s))
	{
		s++;
		n--;
	}
	while (n > 0 && g_ascii_isspace (s[n - 1]))
	{
		n--;
	}
	/* a trailing comment */
	if (n > 0 && s[0] != '"' && s[0] != '\'')
	{
		gsize i;

		for (i = 1; i < n; i++)
		{
			if (s[i] == '#' && g_ascii_isspace (s[i - 1]))
			{
				n = i;
				while (n > 0 && g_ascii_isspace (s[n - 1]))
				{
					n--;
				}
				break;
			}
		}
	}
	if (n >= 2 && ((s[0] == '"' && s[n - 1] == '"') || (s[0] == '\'' && s[n - 1] == '\'')))
	{
		s++;
		n -= 2;
	}
	v = g_strndup (s, n);
	g_strdelimit (v, "\x1f", ' ');
	return v;
}

static gboolean
is_date (const gchar *v, gboolean *with_time)
{
	gsize n = strlen (v);

	*with_time = FALSE;
	if (n < 10 || !g_ascii_isdigit (v[0]) || !g_ascii_isdigit (v[1]) || !g_ascii_isdigit (v[2]) ||
	    !g_ascii_isdigit (v[3]) || v[4] != '-' || !g_ascii_isdigit (v[5]) || !g_ascii_isdigit (v[6]) ||
	    v[7] != '-' || !g_ascii_isdigit (v[8]) || !g_ascii_isdigit (v[9]))
	{
		return FALSE;
	}
	if (n == 10)
	{
		return TRUE;
	}
	if ((v[10] == 'T' || v[10] == ' ') && n >= 16 && g_ascii_isdigit (v[11]) && v[13] == ':')
	{
		*with_time = TRUE;
		return TRUE;
	}
	return FALSE;
}

static gboolean
is_number (const gchar *v)
{
	gchar *end = NULL;

	if (*v == '\0')
	{
		return FALSE;
	}
	g_ascii_strtod (v, &end);
	return end != NULL && *end == '\0' && (g_ascii_isdigit (*v) || *v == '-' || *v == '+' || *v == '.');
}

static void
parse_frontmatter (Ctx *c, ObsMdBlock *b, guint first, guint last)
{
	GString *types = g_string_new (NULL);
	guint l = first;

	b->cells = g_ptr_array_new_with_free_func (g_free);
	while (l <= last)
	{
		const gchar *s = c->text + line_start (c, l);
		gsize n = line_len (c, l);
		const gchar *colon;
		gchar *key;
		gchar *val;
		GString *list = NULL;
		gchar type = OBS_MD_PROP_TEXT;
		gboolean wt;

		if (n == 0 || s[0] == '#' || s[0] == ' ' || s[0] == '\t' || s[0] == '-')
		{
			l++;
			continue;
		}
		colon = memchr (s, ':', n);
		if (colon == NULL)
		{
			l++;
			continue;
		}
		key = yaml_scalar (s, colon - s);
		val = yaml_scalar (colon + 1, n - (colon + 1 - s));
		l++;

		if (val[0] == '[' && val[strlen (val) - 1] == ']')
		{
			gchar **items;
			guint i;

			list = g_string_new (NULL);
			val[strlen (val) - 1] = '\0';
			items = g_strsplit (val + 1, ",", 256);
			for (i = 0; items[i] != NULL; i++)
			{
				gchar *it = yaml_scalar (items[i], strlen (items[i]));

				if (it[0] != '\0')
				{
					if (list->len > 0)
					{
						g_string_append_c (list, '\x1f');
					}
					g_string_append (list, it);
				}
				g_free (it);
			}
			g_strfreev (items);
		}
		else if (val[0] == '\0' || strcmp (val, "|") == 0 || strcmp (val, ">") == 0 ||
		         strcmp (val, "|-") == 0 || strcmp (val, ">-") == 0)
		{
			/* a block list or a block scalar on the following lines */
			gboolean folded = val[0] != '\0';
			GString *block_text = g_string_new (NULL);

			while (l <= last)
			{
				const gchar *t = c->text + line_start (c, l);
				gsize m = line_len (c, l);
				gsize k = 0;

				while (k < m && (t[k] == ' ' || t[k] == '\t'))
				{
					k++;
				}
				if (m == 0 || (k == 0 && t[0] != '-'))
				{
					if (m == 0 && folded)
					{
						l++;
						continue;
					}
					break;
				}
				if (!folded && k < m && t[k] == '-' && (k + 1 == m || t[k + 1] == ' '))
				{
					gchar *it = yaml_scalar (t + k + 1, m - k - 1);

					if (list == NULL)
					{
						list = g_string_new (NULL);
					}
					if (it[0] != '\0')
					{
						if (list->len > 0)
						{
							g_string_append_c (list, '\x1f');
						}
						g_string_append (list, it);
					}
					g_free (it);
				}
				else if (folded)
				{
					gchar *it = yaml_scalar (t + k, m - k);

					if (block_text->len > 0)
					{
						g_string_append_c (block_text, ' ');
					}
					g_string_append (block_text, it);
					g_free (it);
				}
				else
				{
					break;
				}
				l++;
			}
			if (folded)
			{
				g_free (val);
				val = g_string_free (block_text, FALSE);
			}
			else
			{
				g_string_free (block_text, TRUE);
			}
		}

		if (list != NULL)
		{
			g_free (val);
			val = g_string_free (list, FALSE);
			type = (strcmp (key, "tags") == 0 || strcmp (key, "tag") == 0) ? OBS_MD_PROP_TAGS : OBS_MD_PROP_LIST;
		}
		else if (strcmp (key, "tags") == 0 || strcmp (key, "aliases") == 0 || strcmp (key, "cssclasses") == 0)
		{
			type = key[0] == 't' ? OBS_MD_PROP_TAGS : OBS_MD_PROP_LIST;
		}
		else if (is_date (val, &wt))
		{
			type = wt ? OBS_MD_PROP_DATETIME : OBS_MD_PROP_DATE;
		}
		else if (g_ascii_strcasecmp (val, "true") == 0 || g_ascii_strcasecmp (val, "false") == 0)
		{
			type = OBS_MD_PROP_BOOL;
		}
		else if (is_number (val))
		{
			type = OBS_MD_PROP_NUMBER;
		}
		if (b->cells->len < 2 * 256)
		{
			g_ptr_array_add (b->cells, key);
			g_ptr_array_add (b->cells, val);
			g_string_append_c (types, type);
		}
		else
		{
			g_free (key);
			g_free (val);
		}
	}
	b->n_rows = b->cells->len / 2;
	b->n_cols = 2;
	b->align = g_string_free (types, FALSE);
}

static void
prepass_frontmatter (Ctx *c)
{
	guint l;

	c->front_last = G_MAXUINT;
	if (n_lines (c) < 2 || !line_is (c, 0, "---"))
	{
		return;
	}
	for (l = 1; l < n_lines (c) && l < MAX_FRONT_LINES; l++)
	{
		if (line_is (c, l, "---") || line_is (c, l, "..."))
		{
			c->front_last = l;
			mask (c, 0, line_start (c, l) + line_len (c, l), B_FRONT, ' ');
			return;
		}
	}
}

static void
emit_frontmatter (Ctx *c)
{
	ObsMdBlock *b;
	guint idx;
	guint l;

	if (c->front_last == G_MAXUINT)
	{
		return;
	}
	b = new_block (OBS_MD_BLOCK_FRONTMATTER);
	parse_frontmatter (c, b, 1, c->front_last - 1);
	idx = add_block (c, b);
	style_lines_full (c, OBS_MD_FRONTMATTER, 0, c->front_last, 0, 0, 0);
	for (l = 0; l <= c->front_last; l++)
	{
		add_span_full (c, OBS_MD_SPAN_RENDER, OBS_MD_FRONTMATTER_BLOCK, l, 0, l, line_len (c, l),
		               0, c->front_last, idx, l, b->hash);
	}
}

/* ---- fences, code spans, comments, math ---- */

/* the fence of a line ("```" or "~~~", at most three spaces in), or 0 */
static gchar
fence_of (Ctx *c, guint l, gint *col, gint *run)
{
	gint k = 0;
	gchar f;
	gint r = 0;

	/* any indentation and quote markers: fences in lists and quotes */
	while (ch (c, l, k) == ' ' || ch (c, l, k) == '\t' || ch (c, l, k) == '>')
	{
		k++;
	}
	f = ch (c, l, k);
	if (f != '`' && f != '~')
	{
		return 0;
	}
	while (ch (c, l, k + r) == f)
	{
		r++;
	}
	if (r < 3)
	{
		return 0;
	}
	*col = k;
	*run = r;
	return f;
}

static gboolean
is_ascii_punct (gchar x)
{
	return x != 0 && strchr ("!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~", x) != NULL;
}

/* inline math: "$" + non-space … non-space + "$" not followed by a digit */
static gssize
find_math_close (const gchar *s, gsize n, gsize from)
{
	gsize i;

	for (i = from; i < n; i++)
	{
		if (s[i] == '\\')
		{
			i++;
			continue;
		}
		if (s[i] == '`')
		{
			return -1;
		}
		if (s[i] == '$')
		{
			if (i > from && s[i - 1] != ' ' && s[i - 1] != '\t' &&
			    !(i + 1 < n && g_ascii_isdigit (s[i + 1])))
			{
				return i;
			}
			if (i == from)
			{
				return -1;
			}
		}
	}
	return -1;
}

static void
add_math_block (Ctx *c, guint first, guint last, gsize a, gsize b, gboolean display_lines)
{
	ObsMdBlock *blk = new_block (display_lines ? OBS_MD_BLOCK_MATH : OBS_MD_BLOCK_MATH_INLINE);
	gsize ta = a + 2;
	gsize tb = b - 2;
	guint idx;
	guint l;

	/* the TeX between the dollars */
	if (!display_lines)
	{
		gboolean dd = b - a >= 4 && c->text[a + 1] == '$' && c->text[b - 2] == '$';

		ta = a + (dd ? 2 : 1);
		tb = b - (dd ? 2 : 1);
		blk->n_cols = dd;   /* display style */
	}
	blk->text = g_strndup (c->text + ta, tb > ta ? tb - ta : 0);
	idx = add_block (c, blk);

	if (display_lines)
	{
		for (l = first; l <= last; l++)
		{
			add_span_full (c, OBS_MD_SPAN_STYLE, OBS_MD_MATH_SOURCE, l, 0, l, line_len (c, l),
			               first, last, idx, l - first, blk->hash);
			add_span_full (c, OBS_MD_SPAN_RENDER, OBS_MD_MATH_BLOCK, l, 0, l, line_len (c, l),
			               first, last, idx, l - first, blk->hash);
		}
	}
	else
	{
		guint sc = a - line_start (c, first);
		guint ec = b - line_start (c, first);

		add_span_full (c, OBS_MD_SPAN_STYLE, OBS_MD_MATH_SOURCE, first, sc, first, ec,
		               first, first, idx, 0, blk->hash);
		add_span_full (c, OBS_MD_SPAN_RENDER, OBS_MD_MATH_INLINE, first, sc, first, ec,
		               first, first, idx, 0, blk->hash);
	}
}

static void
prepass (Ctx *c)
{
	guint l;
	gchar fence = 0;
	gint fence_run = 0;
	guint math_open = G_MAXUINT;     /* first line of an open $$ block */
	gsize math_open_at = 0;
	guint comment_line = G_MAXUINT;  /* an open %% comment */
	gsize comment_at = 0;
	guint first;
	guint no_open = G_MAXUINT;   /* a line whose $$ or %% opener has no end */

	prepass_frontmatter (c);
	first = c->front_last == G_MAXUINT ? 0 : c->front_last + 1;

restart:
	for (l = first; l < n_lines (c); l++)
	{
		const gchar *s = c->text + line_start (c, l);
		gsize n = line_len (c, l);
		gsize base = line_start (c, l);
		gsize i;
		gint fc;
		gint fr;
		gchar f;

		/* fenced code */
		if (math_open == G_MAXUINT && comment_line == G_MAXUINT)
		{
			f = fence_of (c, l, &fc, &fr);
			if (fence != 0)
			{
				if (f == fence && fr >= fence_run)
				{
					gsize k = fc + fr;

					while (k < n && (s[k] == ' ' || s[k] == '\t'))
					{
						k++;
					}
					if (k == n)
					{
						fence = 0;
					}
				}
				mask (c, base, base + n, B_CODE, 'X');
				/* keep the code itself for cmark */
				memcpy (c->mtext + base, s, n);
				continue;
			}
			if (f != 0 && !(f == '`' && memchr (s + fc + fr, '`', n - fc - fr) != NULL))
			{
				fence = f;
				fence_run = fr;
				mask (c, base, base + n, B_CODE, 'X');
				memcpy (c->mtext + base, s, n);
				continue;
			}
		}

		/* an open $$ block */
		if (math_open != G_MAXUINT)
		{
			const gchar *close = g_strstr_len (s, n, "$$");

			if (close != NULL)
			{
				gsize end = base + (close - s) + 2;
				gsize k = (close - s) + 2;
				gboolean line_end;

				while (k < n && (s[k] == ' ' || s[k] == '\t'))
				{
					k++;
				}
				line_end = k == n;
				mask (c, math_open_at, end, B_MATH, 'X');
				if (line_end)
				{
					add_math_block (c, math_open, l, math_open_at, end, TRUE);
				}
				math_open = G_MAXUINT;
				i = (close - s) + 2;
			}
			else
			{
				continue;
			}
		}
		else if (comment_line != G_MAXUINT)
		{
			const gchar *close = g_strstr_len (s, n, "%%");

			if (close == NULL)
			{
				continue;
			}
			mask (c, comment_at, base + (close - s) + 2, B_COMMENT, 'X');
			add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_COMMENT, comment_line, comment_at - line_start (c, comment_line),
			          l, (close - s) + 2, comment_line, l, 0);
			comment_line = G_MAXUINT;
			i = (close - s) + 2;
		}
		else
		{
			gsize k = 0;

			i = 0;
			/* a $$ block starts on a line of its own */
			while (k < n && (s[k] == ' ' || s[k] == '\t'))
			{
				k++;
			}
			if (k + 1 < n && s[k] == '$' && s[k + 1] == '$')
			{
				const gchar *close = g_strstr_len (s + k + 2, n - k - 2, "$$");

				if (close == NULL && l != no_open)
				{
					math_open = l;
					math_open_at = base + k;
					continue;
				}
				else if (close == NULL)
				{
					/* never closed: plain text */
				}
				else
				{
					gsize e = (close - s) + 2;
					gsize t = e;

					while (t < n && (s[t] == ' ' || s[t] == '\t'))
					{
						t++;
					}
					if (t == n && close - s > (gssize) k + 2)
					{
						mask (c, base + k, base + e, B_MATH, 'X');
						add_math_block (c, l, l, base + k, base + e, TRUE);
						continue;
					}
				}
			}
		}

		/* inline: code spans, comments, math */
		while (i < n)
		{
			if (s[i] == '\\' && i + 1 < n && is_ascii_punct (s[i + 1]))
			{
				i += 2;
				continue;
			}
			if (s[i] == '`')
			{
				gsize run = 0;
				gsize j;
				gboolean closed = FALSE;

				while (i + run < n && s[i + run] == '`')
				{
					run++;
				}
				for (j = i + run; j < n; j++)
				{
					if (s[j] == '`')
					{
						gsize r2 = 0;

						while (j + r2 < n && s[j + r2] == '`')
						{
							r2++;
						}
						if (r2 == run)
						{
							mask (c, base + i, base + j + r2, B_CODE, 0);
							/* the mask byte only: the code stays for cmark */
							memcpy (c->mtext + base + i, s + i, j + r2 - i);
							i = j + r2;
							closed = TRUE;
							break;
						}
						j += r2 - 1;
					}
				}
				if (!closed)
				{
					i += run;
				}
				continue;
			}
			if (s[i] == '%' && i + 1 < n && s[i + 1] == '%')
			{
				const gchar *close = g_strstr_len (s + i + 2, n - i - 2, "%%");

				if (close != NULL)
				{
					gsize e = (close - s) + 2;

					mask (c, base + i, base + e, B_COMMENT, 'X');
					add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_COMMENT, l, i, l, e, l, l, 0);
					i = e;
					continue;
				}
				/* a comment over several lines, from anywhere in a line (as in
				 * Obsidian; 1.2.x only from a line start); without an end
				 * (no_open) "%%" stays text */
				if (l != no_open)
				{
					comment_line = l;
					comment_at = base + i;
					break;
				}
				i += 2;
				continue;
			}
			if (s[i] == '$')
			{
				if (i + 1 < n && s[i + 1] == '$')
				{
					const gchar *close = g_strstr_len (s + i + 2, n - i - 2, "$$");

					if (close != NULL && close - s > (gssize) i + 2)
					{
						gsize e = (close - s) + 2;

						mask (c, base + i, base + e, B_MATH, 'X');
						add_math_block (c, l, l, base + i, base + e, FALSE);
						i = e;
						continue;
					}
					i += 2;
					continue;
				}
				if (i + 1 < n && s[i + 1] != ' ' && s[i + 1] != '\t' && (i == 0 || s[i - 1] != '$'))
				{
					gssize e = find_math_close (s, n, i + 1);

					if (e > (gssize) i + 1)
					{
						mask (c, base + i, base + e + 1, B_MATH, 'X');
						add_math_block (c, l, l, base + i, base + e + 1, FALSE);
						i = e + 1;
						continue;
					}
				}
			}
			i++;
		}
	}
	if (math_open != G_MAXUINT || comment_line != G_MAXUINT)
	{
		/* an opener without an end: read again from its line, as text */
		first = math_open != G_MAXUINT ? math_open : comment_line;
		no_open = first;
		math_open = G_MAXUINT;
		comment_line = G_MAXUINT;
		fence = 0;
		goto restart;
	}
}

/* --------------------------------------------------------------- blocks --- */

static void
do_heading (Ctx *c, cmark_node *n)
{
	Pos p;
	gint level = cmark_node_get_heading_level (n);
	gint col;
	gint i;
	guint what = OBS_MD_H1 + CLAMP (level, 1, 6) - 1;

	if (!node_pos (c, n, &p))
	{
		return;
	}

	col = p.sc;
	if (ch (c, p.sl, col) == '#')
	{
		/* ATX: "#{level}" + blanks, optional closing "#"s */
		gint run = 0;
		gint end;

		while (ch (c, p.sl, col + run) == '#')
		{
			run++;
		}
		if (run != level)
		{
			return;
		}
		end = col + run;
		while (ch (c, p.sl, end) == ' ' || ch (c, p.sl, end) == '\t')
		{
			end++;
		}
		style_lines (c, what, p.sl, p.sl, 0);
		add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_HEADING_MARK, p.sl, col, p.sl, col + run, p.sl, p.sl, 0);
		add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.sl, col, p.sl, end, p.sl, p.sl, MARKUP_DELIM);

		/* closing sequence: blanks + '#'s at the end of the line */
		{
			gint e = line_len (c, p.sl);
			gint k = e;

			while (k > end && (ch (c, p.sl, k - 1) == ' ' || ch (c, p.sl, k - 1) == '\t'))
			{
				k--;
			}
			i = k;
			while (i > end && ch (c, p.sl, i - 1) == '#')
			{
				i--;
			}
			if (i < k && i > end && (ch (c, p.sl, i - 1) == ' ' || ch (c, p.sl, i - 1) == '\t'))
			{
				while (i > end && (ch (c, p.sl, i - 1) == ' ' || ch (c, p.sl, i - 1) == '\t'))
				{
					i--;
				}
				add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.sl, i, p.sl, e, p.sl, p.sl, MARKUP_DELIM);
			}
		}
	}
	else
	{
		/* setext: text lines, then an underline of '=' or '-' */
		guint l;
		guint under = G_MAXUINT;

		for (l = p.sl + 1; l <= (guint) p.el + 1 && l < n_lines (c); l++)
		{
			gsize k;
			gsize ll = line_len (c, l);
			gboolean only = ll > 0;
			gchar u = 0;

			for (k = 0; k < ll && only; k++)
			{
				gchar x = c->text[line_start (c, l) + k];

				if (x == ' ' || x == '\t')
				{
					continue;
				}
				if ((x == '=' || x == '-') && (u == 0 || u == x))
				{
					u = x;
					continue;
				}
				only = FALSE;
			}
			if (only && u != 0)
			{
				under = l;
				break;
			}
		}
		if (under == G_MAXUINT)
		{
			return;
		}
		style_lines (c, what, p.sl, under - 1, 0);
		add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, under, 0, under, line_len (c, under),
		          p.sl, under, MARKUP_DELIM);
	}
}


/* "[!type]" (+ fold "+"/"-") at (l, col): its end column, or -1 */
static gint
callout_marker (Ctx *c, guint l, gint col, gchar **type, gchar *fold)
{
	gint k = col + 2;
	gint e;

	if (ch (c, l, col) != '[' || ch (c, l, col + 1) != '!')
	{
		return -1;
	}
	while (g_ascii_isalnum (ch (c, l, k)) || ch (c, l, k) == '-' || ch (c, l, k) == '_')
	{
		k++;
	}
	if (k == col + 2 || ch (c, l, k) != ']' || k - col > 40)
	{
		return -1;
	}
	*type = g_ascii_strdown (c->text + line_start (c, l) + col + 2, k - col - 2);
	e = k + 1;
	*fold = 0;
	if (ch (c, l, e) == '+' || ch (c, l, e) == '-')
	{
		*fold = ch (c, l, e);
		e++;
	}
	return e;
}

static void
do_quote (Ctx *c, cmark_node *n, guint level)
{
	Pos p;
	gint l;
	gint callout = -1;
	guint32 ident = 0;

	if (!node_pos (c, n, &p))
	{
		return;
	}

	/* a callout: "> [!type] title" on the first line */
	{
		gint col = p.sc;
		gchar *type = NULL;
		gchar fold = 0;
		gint e;

		while (col < p.sc + 3 && ch (c, p.sl, col) == ' ')
		{
			col++;
		}
		if (ch (c, p.sl, col) == '>')
		{
			col += ch (c, p.sl, col + 1) == ' ' ? 2 : 1;
			e = callout_marker (c, p.sl, col, &type, &fold);
			if (e > 0)
			{
				ObsMdBlock *b = new_block (OBS_MD_BLOCK_CALLOUT);
				gint ts = e;
				gint te = line_len (c, p.sl);

				while (ch (c, p.sl, ts) == ' ' || ch (c, p.sl, ts) == '\t')
				{
					ts++;
				}
				while (te > ts && (ch (c, p.sl, te - 1) == ' ' || ch (c, p.sl, te - 1) == '\t'))
				{
					te--;
				}
				b->text = type;
				b->text2 = te > ts ? g_strndup (c->text + line_start (c, p.sl) + ts, te - ts) : NULL;
				b->n_rows = (guchar) fold;
				b->n_cols = level;
				callout = add_block (c, b);
				ident = b->hash;
				add_span_full (c, OBS_MD_SPAN_RENDER, OBS_MD_CALLOUT_MARKER, p.sl, col, p.sl,
				               ts > e ? (guint) (e + 1) : (guint) e, p.sl, p.sl, callout, 0, ident);
				if (te > ts)
				{
					add_span_full (c, OBS_MD_SPAN_STYLE, OBS_MD_CALLOUT_TITLE, p.sl, ts, p.sl, te,
					               p.sl, p.sl, callout, 0, ident);
				}
			}
		}
	}

	if (callout >= 0)
	{
		style_lines_range (c, OBS_MD_CALLOUT, p.sl, p.el, callout, level, ident, TRUE);
	}
	else
	{
		style_lines_range (c, OBS_MD_QUOTE, p.sl, p.el, MIN (level, MAX_QUOTE_LEVEL), 0,
		                   MIN (level, MAX_QUOTE_LEVEL), TRUE);
	}
	for (l = p.sl; l <= p.el; l++)
	{
		gint col = p.sc;

		/* the marker of this level sits at the quote's start column, after
		 * up to 3 spaces on continuation lines */
		while (col < p.sc + 3 && ch (c, l, col) == ' ')
		{
			col++;
		}
		if (ch (c, l, col) != '>')
		{
			continue;  /* lazy continuation line */
		}
		add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, col, l,
		          col + ((ch (c, l, col + 1) == ' ') ? 2 : 1), l, l, MARKUP_DELIM);
	}
}

static void
do_code_block (Ctx *c, cmark_node *n)
{
	Pos p;
	gint col;
	gchar fc;
	gint run = 0;
	gint l;
	ObsMdBlock *b;
	guint idx;
	const gchar *info = cmark_node_get_fence_info (n);
	const gchar *lit = cmark_node_get_literal (n);

	if (!node_pos (c, n, &p))
	{
		return;
	}
	b = new_block (OBS_MD_BLOCK_CODE);
	b->text = g_strdup (lit != NULL ? lit : "");
	if (info != NULL && info[0] != '\0')
	{
		gchar **w = g_strsplit_set (info, " \t{", 2);

		b->text2 = g_ascii_strdown (w[0], -1);
		g_strfreev (w);
	}
	b->n_rows = p.el - p.sl + 1;
	idx = add_block (c, b);
	protect (c, p.sl, 0, p.el, line_len (c, p.el));
	style_lines_range (c, OBS_MD_CODE_BLOCK, p.sl, p.el, idx, 0, b->hash, TRUE);

	col = p.sc;
	fc = ch (c, p.sl, col);
	if (fc != '`' && fc != '~')
	{
		return;  /* indented code block */
	}
	while (ch (c, p.sl, col + run) == fc)
	{
		run++;
	}
	if (run < 3)
	{
		return;
	}
	add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.sl, col, p.sl, line_len (c, p.sl),
	          p.sl, p.el, MARKUP_FENCE);

	/* closing fence: the last line of the block, only fence characters */
	if (p.el > p.sl)
	{
		gint k = 0;
		gint r = 0;

		l = p.el;
		while (ch (c, l, k) == ' ')
		{
			k++;
		}
		while (ch (c, l, k + r) == fc)
		{
			r++;
		}
		if (r >= run)
		{
			gint e = k + r;

			while (ch (c, l, e) == ' ' || ch (c, l, e) == '\t')
			{
				e++;
			}
			if ((gsize) e == line_len (c, l))
			{
				add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, k, l, e, p.sl, p.el, MARKUP_FENCE);
			}
		}
	}
}

/* LIST_ITEM aux: the hidden part of the marker (start, length) and whether
 * a task box follows it (at start + length); see obs-md-live.h */
#define LIST_ITEM_MAX_COL 0x7fff

static guint32
list_item_aux (gint box_or_hidden_start,
               gint hidden_len)
{
	return (guint32) box_or_hidden_start | (guint32) hidden_len << 16 | 0x80000000u;
}

/* Obsidian's alternative task states ("- [-] cancelled", "- [/] half",
 * "- [>] moved", …): any other printable character in the box makes a
 * checked box, as in Obsidian (themes draw them differently); cmark-gfm's
 * tasklist extension knows only " ", "x" and "X" (1.5.0). The item's text
 * must begin with that "[c] " as plain text (not a link). */
static gboolean
alt_task_box (Ctx *c, cmark_node *n, gint line)
{
	cmark_node *para = cmark_node_first_child (n);
	cmark_node *t = para != NULL ? cmark_node_first_child (para) : NULL;
	const gchar *lit;

	if (para == NULL || cmark_node_get_type (para) != CMARK_NODE_PARAGRAPH || t == NULL ||
	    cmark_node_get_type (t) != CMARK_NODE_TEXT || cmark_node_get_start_line (para) - 1 != line)
	{
		return FALSE;
	}
	lit = cmark_node_get_literal (t);
	return lit != NULL && lit[0] == '[' && lit[1] != 0 && g_ascii_isgraph (lit[1]) &&
	       lit[1] != '[' && lit[1] != ']' && lit[1] != '\\' && lit[2] == ']' &&
	       (lit[3] == ' ' || lit[3] == '\t');
}

static void
do_item (Ctx *c, cmark_node *n, gboolean task, guint depth)
{
	Pos p;
	gchar m;
	gint col;
	gboolean alt;

	if (!node_pos (c, n, &p))
	{
		return;
	}
	col = p.sc;
	m = ch (c, p.sl, col);
	alt = !task && alt_task_box (c, n, p.sl);
	task = task || alt;

	/* indent guide of the parent list, along the lines of this item */
	if (depth >= 2 && depth - 2 < MAX_LIST_DEPTH)
	{
		guint pc = c->list_cols[depth - 2];
		gint l;

		for (l = p.sl; l <= p.el; l++)
		{
			add_span_full (c, OBS_MD_SPAN_STYLE, OBS_MD_LIST_GUIDE, l, 0, l, line_len (c, l), l, l,
			               depth - 1, pc, (depth - 1) * 7919u + pc);
		}
	}
	if (depth >= 1 && depth - 1 < MAX_LIST_DEPTH)
	{
		c->list_cols[depth - 1] = col;
	}

	if (m != '-' && m != '+' && m != '*')
	{
		/* ordered marker: kept, in the accent color */
		gint k = col;

		while (g_ascii_isdigit (ch (c, p.sl, k)))
		{
			k++;
		}
		/* as in Obsidian, a marker is rendered once a space follows it
		 * ("1." alone, still being typed, stays text) */
		if (k > col && (ch (c, p.sl, k) == '.' || ch (c, p.sl, k) == ')') &&
		    (ch (c, p.sl, k + 1) == ' ' || ch (c, p.sl, k + 1) == '\t'))
		{
			gint content = k + 1;
			guint32 item = 0;

			add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_LIST_NUMBER, p.sl, col, p.sl, k + 1, p.sl, p.sl, 0);
			while (ch (c, p.sl, content) == ' ' || ch (c, p.sl, content) == '\t')
			{
				content++;
			}
			/* an ordered task ("1. [x] …"): the number stays, the box is drawn */
			if (task && ch (c, p.sl, content) == '[' && ch (c, p.sl, content + 2) == ']' &&
			    (alt || ch (c, p.sl, content + 1) == ' ' || ch (c, p.sl, content + 1) == 'x' ||
			     ch (c, p.sl, content + 1) == 'X') &&
			    (ch (c, p.sl, content + 3) == ' ' || ch (c, p.sl, content + 3) == '\t'))
			{
				gint b = content;
				gboolean done = ch (c, p.sl, b + 1) != ' ';

				/* drawn while the cursor does not touch the box (Obsidian) */
				add_span_full (c, OBS_MD_SPAN_MARK, done ? OBS_MD_CHECKBOX_DONE : OBS_MD_CHECKBOX,
				               p.sl, b, p.sl, b + 3, p.sl, p.sl, 0, element_aux2 (b, b + 3), 0);
				item = list_item_aux (b, 0);
				content = b + 3;
				while (ch (c, p.sl, content) == ' ' || ch (c, p.sl, content) == '\t')
				{
					content++;
				}
				if (done)
				{
					cmark_node *para = cmark_node_first_child (n);
					Pos q;

					if (para != NULL && cmark_node_get_type (para) == CMARK_NODE_PARAGRAPH &&
					    node_pos (c, para, &q))
					{
						/* an alternative box ("[-]") is part of the paragraph's text */
						gint ts = q.sc;

						if (q.sl == p.sl && ts < b + 3)
						{
							ts = b + 3;
							while (ch (c, q.sl, ts) == ' ' || ch (c, q.sl, ts) == '\t')
							{
								ts++;
							}
						}
						add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_TASK_DONE, q.sl, ts, q.el, q.ec,
						          q.sl, q.el, 0);
					}
				}
			}
			if (content <= LIST_ITEM_MAX_COL)
			{
				add_span_full (c, OBS_MD_SPAN_STYLE, OBS_MD_LIST_ITEM, p.sl, 0, p.sl, line_len (c, p.sl),
				               p.sl, p.sl, item, content, item * 31u + content);
			}
		}
		return;
	}
	/* "-" alone (being typed) stays text until a space follows it */
	if (ch (c, p.sl, col + 1) != ' ' && ch (c, p.sl, col + 1) != '\t')
	{
		return;
	}

	if (task)
	{
		gint b = col + 1;
		gchar x;

		while (ch (c, p.sl, b) == ' ' || ch (c, p.sl, b) == '\t')
		{
			b++;
		}
		x = ch (c, p.sl, b + 1);
		/* the box once a space follows "[ ]" */
		if (ch (c, p.sl, b) == '[' && ch (c, p.sl, b + 2) == ']' &&
		    (alt || x == ' ' || x == 'x' || x == 'X') &&
		    (ch (c, p.sl, b + 3) == ' ' || ch (c, p.sl, b + 3) == '\t'))
		{
			gboolean done = x != ' ';

			/* "- [ ]" is drawn as a box while the cursor does not touch it */
			add_span_full (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.sl, col, p.sl, b, p.sl, p.sl,
			               MARKUP_DELIM, element_aux2 (col, b + 3), MARKUP_DELIM);
			add_span_full (c, OBS_MD_SPAN_MARK, done ? OBS_MD_CHECKBOX_DONE : OBS_MD_CHECKBOX,
			               p.sl, b, p.sl, b + 3, p.sl, p.sl, 0, element_aux2 (col, b + 3), 0);
			{
				gint content = b + 3;

				while (ch (c, p.sl, content) == ' ' || ch (c, p.sl, content) == '\t')
				{
					content++;
				}
				if (content <= LIST_ITEM_MAX_COL)
				{
					guint32 item = list_item_aux (col, b - col);

					add_span_full (c, OBS_MD_SPAN_STYLE, OBS_MD_LIST_ITEM, p.sl, 0, p.sl, line_len (c, p.sl),
					               p.sl, p.sl, item, content, item * 31u + content);
				}
			}
			if (done)
			{
				cmark_node *para = cmark_node_first_child (n);
				Pos q;

				if (para != NULL && cmark_node_get_type (para) == CMARK_NODE_PARAGRAPH &&
				    node_pos (c, para, &q))
				{
					/* an alternative box ("[-]") is part of the paragraph's text */
					gint ts = q.sc;

					if (q.sl == p.sl && ts < b + 3)
					{
						ts = b + 3;
						while (ch (c, q.sl, ts) == ' ' || ch (c, q.sl, ts) == '\t')
						{
							ts++;
						}
					}
					add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_TASK_DONE, q.sl, ts, q.el, q.ec,
					          q.sl, q.el, 0);
				}
			}
			return;
		}
	}
	/* the bullet is drawn while the cursor does not touch the marker,
	 * also on the line being edited (Obsidian) */
	add_span_full (c, OBS_MD_SPAN_MARK, OBS_MD_BULLET, p.sl, col, p.sl, col + 1, p.sl, p.sl, MAX (depth, 1),
	               element_aux2 (col, col + 1), MAX (depth, 1));
	{
		gint content = col + 1;

		while (ch (c, p.sl, content) == ' ' || ch (c, p.sl, content) == '\t')
		{
			content++;
		}
		if (content <= LIST_ITEM_MAX_COL)
		{
			add_span_full (c, OBS_MD_SPAN_STYLE, OBS_MD_LIST_ITEM, p.sl, 0, p.sl, line_len (c, p.sl),
			               p.sl, p.sl, 0, content, content);
		}
	}
}

static void
do_rule (Ctx *c, cmark_node *n)
{
	Pos p;
	gsize k;
	gsize ll;

	if (!node_pos (c, n, &p))
	{
		return;
	}
	ll = line_len (c, p.sl);
	for (k = 0; k < ll; k++)
	{
		gchar x = c->text[line_start (c, p.sl) + k];

		if (x != '-' && x != '*' && x != '_' && x != ' ' && x != '\t')
		{
			return;
		}
	}
	add_span (c, OBS_MD_SPAN_MARK, OBS_MD_RULE, p.sl, 0, p.sl, ll, p.sl, p.sl, 0);
}

/* ---- tables ---- */

/* the cells of a table row line, split at unescaped pipes outside code spans
 * and math (from the masked copy), taken from the document */
static GPtrArray *
split_row (Ctx *c, guint l, gsize prefix)
{
	GPtrArray *cells = g_ptr_array_new_with_free_func (g_free);
	const gchar *s = c->text + line_start (c, l);
	const guint8 *k = c->cls + line_start (c, l);
	gsize n = line_len (c, l);
	gsize i = MIN (prefix, n);
	gsize start;

	while (i < n && (s[i] == ' ' || s[i] == '\t'))
	{
		i++;
	}
	if (i < n && s[i] == '|')
	{
		i++;
	}
	while (n > i && (s[n - 1] == ' ' || s[n - 1] == '\t'))
	{
		n--;
	}
	if (n > i && s[n - 1] == '|' && !(n >= 2 && s[n - 2] == '\\'))
	{
		n--;
	}
	start = i;
	for (; i <= n; i++)
	{
		if (i == n || (s[i] == '|' && k[i] == B_TEXT && (i == 0 || s[i - 1] != '\\')))
		{
			gchar *cell = g_strndup (s + start, i - start);

			g_ptr_array_add (cells, g_strstrip (cell));
			start = i + 1;
		}
	}
	return cells;
}

/* 1.6.0: the length of the quote markers ("> ", @depth of them) that start
 * line @l of a table in a quote or callout */
static gsize
quote_prefix (Ctx *c, guint l, guint depth)
{
	const gchar *s = c->text + line_start (c, l);
	gsize n = line_len (c, l);
	gsize i = 0;
	guint d;

	for (d = 0; d < depth; d++)
	{
		gsize sp = 0;

		while (i < n && s[i] == ' ' && sp < 3)
		{
			i++;
			sp++;
		}
		if (i >= n || s[i] != '>')
		{
			break;
		}
		i++;
		if (i < n && (s[i] == ' ' || s[i] == '\t'))
		{
			i++;
		}
	}
	return i;
}

static gboolean
is_delim_row (Ctx *c, guint l, gsize prefix)
{
	const gchar *s = c->text + line_start (c, l);
	gsize n = line_len (c, l);
	gsize i;
	gboolean dash = FALSE;

	for (i = prefix; i < n; i++)
	{
		if (s[i] == '-')
		{
			dash = TRUE;
		}
		else if (strchr ("|: \t", s[i]) == NULL)
		{
			return FALSE;
		}
	}
	return dash;
}

static void
do_table (Ctx *c, cmark_node *n)
{
	Pos p;
	cmark_node *row;
	gint l;
	ObsMdBlock *b;
	guint idx;
	guint16 ncols = cmark_gfm_extensions_get_table_columns (n);
	guint8 *aligns = cmark_gfm_extensions_get_table_alignments (n);
	GArray *rows = g_array_new (FALSE, FALSE, sizeof (guint));
	guint delim = G_MAXUINT;
	guint depth = 0;
	guint header;
	guint r;
	guint i;

	if (!node_pos (c, n, &p) || ncols == 0)
	{
		g_array_unref (rows);
		return;
	}

	/* 1.6.0 (D-MD-31): the rows are found from the delimiter row rather
	 * than from cmark-gfm's row positions, which are off inside containers
	 * (a table after a callout's title line got the title as its header);
	 * the quote markers of a table in a quote or callout are skipped */
	{
		gboolean in_callout = FALSE;

		for (row = cmark_node_parent (n); row != NULL; row = cmark_node_parent (row))
		{
			if (cmark_node_get_type (row) == CMARK_NODE_BLOCK_QUOTE)
			{
				Pos qp;

				depth++;
				/* a callout ("> [!type]"): its box does not lay out
				 * the rows of a grid yet; the table stays source */
				if (node_pos (c, row, &qp))
				{
					gsize qpre = quote_prefix (c, qp.sl, 1);

					if (line_len (c, qp.sl) > qpre + 1 && c->text[line_start (c, qp.sl) + qpre] == '[' &&
					    c->text[line_start (c, qp.sl) + qpre + 1] == '!')
					{
						in_callout = TRUE;
					}
				}
			}
		}
		if (in_callout)
		{
			style_lines (c, OBS_MD_TABLE, p.sl, p.el, 0);
			g_array_unref (rows);
			return;
		}
	}
	for (l = p.sl + 1; l <= p.el; l++)
	{
		if (is_delim_row (c, (guint) l, quote_prefix (c, (guint) l, depth)))
		{
			delim = (guint) l;
			break;
		}
	}
	if (delim == G_MAXUINT)
	{
		style_lines (c, OBS_MD_TABLE, p.sl, p.el, 0);
		g_array_unref (rows);
		return;
	}
	header = delim - 1;
	style_lines (c, OBS_MD_TABLE, header, p.el, 0);

	/* A table too large to lay out as a grid quickly stays source (with the
	 * table style): no pipe spans, no object (T-SEC-5: 6 000 × 100 cells
	 * took 30 s and 490 MiB). */
	{
		guint all = 0;

		for (row = cmark_node_first_child (n); row != NULL; row = cmark_node_next (row))
		{
			all++;
		}
		if (ncols > OBS_MD_TABLE_MAX_COLS || all > OBS_MD_TABLE_MAX_ROWS ||
		    (gsize) all * ncols > OBS_MD_TABLE_MAX_CELLS)
		{
			g_array_unref (rows);
			return;
		}
	}

	{
		gsize hp = quote_prefix (c, header, depth);

		add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_TABLE_HEADER, header, hp, header, line_len (c, header), header, header, 0);
		g_array_append_val (rows, header);
	}
	for (l = (gint) delim + 1; l <= p.el && rows->len < OBS_MD_TABLE_MAX_ROWS; l++)
	{
		gsize lp = quote_prefix (c, (guint) l, depth);

		if (line_len (c, (guint) l) <= lp)
		{
			break;   /* a blank line ends the table */
		}
		g_array_append_val (rows, l);
	}
	for (l = (gint) header; l <= p.el; l++)
	{
		gsize k;
		gsize ll = line_len (c, l);

		for (k = quote_prefix (c, (guint) l, depth); k < ll; k++)
		{
			if (c->text[line_start (c, l) + k] == '|' && c->cls[line_start (c, l) + k] == B_TEXT &&
			    (k == 0 || c->text[line_start (c, l) + k - 1] != '\\'))
			{
				add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_MARKUP_DIM, l, k, l, k + 1, l, l, 0);
			}
		}
	}
	if (delim == G_MAXUINT || rows->len == 0 || delim >= n_lines (c))
	{
		g_array_unref (rows);
		return;
	}

	b = new_block (OBS_MD_BLOCK_TABLE);
	b->n_cols = MIN (ncols, OBS_MD_TABLE_MAX_COLS);
	b->n_rows = rows->len;
	b->cells = g_ptr_array_new_with_free_func (g_free);
	b->align = g_malloc0 (b->n_cols + 1);
	for (i = 0; i < b->n_cols; i++)
	{
		gchar a = aligns != NULL ? (gchar) aligns[i] : 0;

		b->align[i] = (a == 'c' || a == 'r') ? a : 'l';
	}
	for (r = 0; r < rows->len; r++)
	{
		GPtrArray *cells = split_row (c, g_array_index (rows, guint, r), quote_prefix (c, g_array_index (rows, guint, r), depth));

		for (i = 0; i < b->n_cols; i++)
		{
			const gchar *src = i < cells->len ? g_ptr_array_index (cells, i) : "";

			g_ptr_array_add (b->cells, obs_md_inline_to_markup (src, strlen (src)));
		}
		g_ptr_array_unref (cells);
	}
	idx = add_block (c, b);
	for (r = 0; r < rows->len; r++)
	{
		guint rl = g_array_index (rows, guint, r);

		add_span_full (c, OBS_MD_SPAN_RENDER, OBS_MD_TABLE_ROW, rl, 0, rl, line_len (c, rl),
		               header, p.el, idx, r, b->hash + r);
	}
	add_span_full (c, OBS_MD_SPAN_RENDER, OBS_MD_TABLE_DELIM, delim, 0, delim, line_len (c, delim),
	               header, p.el, idx, 0, b->hash);
	g_array_unref (rows);
}

/* -------------------------------------------------------------- inlines --- */

/* Delimiters used by the emphasis nodes nested in @n that come from the same
 * delimiter run as @n's opener (@closer FALSE) or closer (TRUE): cmark-gfm
 * reports all of them at the run's start (end). */
static gint
same_run_inner (cmark_node *n, gboolean closer)
{
	gint sum = 0;
	cmark_node *k = n;

	for (;;)
	{
		cmark_node *ch_n = closer ? cmark_node_last_child (k) : cmark_node_first_child (k);
		cmark_node_type t = ch_n != NULL ? cmark_node_get_type (ch_n) : CMARK_NODE_NONE;

		if ((t != CMARK_NODE_EMPH && t != CMARK_NODE_STRONG) ||
		    (closer ? (cmark_node_get_end_line (ch_n) != cmark_node_get_end_line (n) ||
		               cmark_node_get_end_column (ch_n) != cmark_node_get_end_column (n))
		            : (cmark_node_get_start_line (ch_n) != cmark_node_get_start_line (n) ||
		               cmark_node_get_start_column (ch_n) != cmark_node_get_start_column (n))))
		{
			return sum;
		}
		sum += t == CMARK_NODE_STRONG ? 2 : 1;
		k = ch_n;
	}
}

static void
do_delimited (Ctx *c, cmark_node *n, guint what, const gchar *chars, gint min_run, gint max_run)
{
	Pos p;
	gchar d;
	gint run = 0;
	gint run_end = 0;
	gint os;
	gint ce;

	if (!node_pos (c, n, &p))
	{
		return;
	}
	d = ch (c, p.sl, p.sc);
	if (d == 0 || strchr (chars, d) == NULL)
	{
		return;
	}
	if (what == OBS_MD_STRIKE)
	{
		while (run < max_run && ch (c, p.sl, p.sc + run) == d)
		{
			run++;
		}
		while (run_end < max_run && p.ec - 1 - run_end >= 0 && ch (c, p.el, p.ec - 1 - run_end) == d)
		{
			run_end++;
		}
		run = run_end = MIN (run, run_end);
		os = p.sc;
		ce = p.ec;
	}
	else
	{
		/* 1.5.0: a delimiter run longer than the nodes it opens or closes
		 * ("**a*", "*a**") keeps its outer characters as text; cmark-gfm
		 * reports the node from the run's start (to its end) */
		gint full_o = 0;
		gint full_c = 0;
		gint in_o;
		gint in_c;

		while (full_o < 64 && ch (c, p.sl, p.sc + full_o) == d)
		{
			full_o++;
		}
		while (full_c < 64 && p.ec - 1 - full_c >= 0 && ch (c, p.el, p.ec - 1 - full_c) == d)
		{
			full_c++;
		}
		in_o = same_run_inner (n, FALSE);
		in_c = same_run_inner (n, TRUE);
		if (full_o < max_run + in_o || full_c < max_run + in_c)
		{
			return;
		}
		run = run_end = max_run;
		os = p.sc + full_o - in_o - max_run;
		ce = p.ec - full_c + in_c + max_run;
	}
	if (run < min_run || run != run_end)
	{
		return;
	}
	if (p.sl == p.el && os + 2 * run >= ce)
	{
		return;
	}
	add_span (c, OBS_MD_SPAN_STYLE, what, p.sl, os + run, p.el, ce - run, p.sl, p.el, 0);
	add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.sl, os, p.sl, os + run, p.sl, p.el, MARKUP_DELIM);
	add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.el, ce - run, p.el, ce, p.sl, p.el, MARKUP_DELIM);
}

static void
do_code_span (Ctx *c, cmark_node *n)
{
	Pos p;
	gint bs;
	gint be;
	gint open = 0;
	gint close = 0;

	if (!node_pos (c, n, &p))
	{
		return;
	}
	/* the reported range is the content (with padding); backticks are
	 * right before and after it, with at most one padding space */
	bs = p.sc;
	if (ch (c, p.sl, bs - 1) != '`' && ch (c, p.sl, bs - 1) == ' ')
	{
		bs--;
	}
	while (ch (c, p.sl, bs - 1 - open) == '`')
	{
		open++;
	}
	be = p.ec;
	if (ch (c, p.el, be) != '`' && ch (c, p.el, be) == ' ')
	{
		be++;
	}
	while (ch (c, p.el, be + close) == '`')
	{
		close++;
	}
	if (open == 0 || open != close)
	{
		return;
	}
	add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_CODE, p.sl, p.sc, p.el, p.ec, p.sl, p.el, 0);
	protect (c, p.sl, p.sc, p.el, p.ec);
	/* aux2 = 1: the backticks keep a little room (the padding of the pill) */
	add_span_full (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.sl, bs - open, p.sl, bs, p.sl, p.el, MARKUP_DELIM, 1, MARKUP_DELIM);
	add_span_full (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.el, be, p.el, be + close, p.sl, p.el, MARKUP_DELIM, 1, MARKUP_DELIM);
}

/* Position of the "](" or "][" that ends the link text, searching backward
 * from the end of the node on its last line. */
static gint
find_text_end (Ctx *c, Pos *p, gchar second)
{
	gint k;
	gint lower = (p->sl == p->el) ? p->sc + 1 : 0;

	for (k = p->ec - 2; k >= lower; k--)
	{
		if (ch (c, p->el, k) == ']' && ch (c, p->el, k + 1) == second)
		{
			return k;
		}
	}
	return -1;
}

/* TRUE when the link node is an autolink (its text equals its source) */
static gboolean
is_autolink_node (cmark_node *n)
{
	cmark_node *child = cmark_node_first_child (n);
	const gchar *url = cmark_node_get_url (n);
	const gchar *lit;

	if (child == NULL || cmark_node_next (child) != NULL || cmark_node_get_type (child) != CMARK_NODE_TEXT)
	{
		return FALSE;
	}
	lit = cmark_node_get_literal (child);
	return lit != NULL && url != NULL && strstr (url, lit) != NULL;
}

static guint32
add_link (Ctx *c, const gchar *url, guint32 *ident)
{
	g_ptr_array_add (c->live->links, g_strdup (url != NULL ? url : ""));
	*ident = str_hash (url) | 1;
	return c->live->links->len - 1;
}

/* Autolinks ("<url>" and bare URLs of the autolink extension). cmark-gfm
 * reports wrong columns for them (bare: one too early; "<url>" after the
 * first line of a paragraph: shifted by the previous lines), so the link is
 * located by its text on the reported line, nearest to the reported column. */
static void
do_autolink (Ctx *c, cmark_node *n, const Pos *p, guint what, const gchar *url)
{
	cmark_node *child = cmark_node_first_child (n);
	const gchar *lit = (child != NULL && cmark_node_get_type (child) == CMARK_NODE_TEXT) ? cmark_node_get_literal (child) : NULL;
	gsize llen;
	gchar *angle;
	gint at;
	guint32 ident;
	guint32 idx;

	if (lit == NULL || p->sl != p->el || strchr (lit, '\n') != NULL)
	{
		return;
	}
	llen = strlen (lit);
	angle = g_strconcat ("<", lit, ">", NULL);
	at = find_on_line (c, p->sl, angle, llen + 2, p->sc);
	g_free (angle);
	if (at >= 0 && (ch (c, p->sl, p->sc) == '<' || ch (c, p->sl, p->sc) != lit[0]))
	{
		idx = add_link (c, url, &ident);
		add_span_full (c, OBS_MD_SPAN_STYLE, what, p->sl, at + 1, p->sl, at + 1 + llen, p->sl, p->sl, idx, 0, ident);
		add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p->sl, at, p->sl, at + 1, p->sl, p->sl, MARKUP_DELIM);
		add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p->sl, at + 1 + llen, p->sl, at + 2 + llen, p->sl, p->sl, MARKUP_DELIM);
		protect (c, p->sl, at, p->sl, at + 2 + llen);
		return;
	}
	at = find_on_line (c, p->sl, lit, llen, p->sc);
	if (at >= 0)
	{
		idx = add_link (c, url, &ident);
		add_span_full (c, OBS_MD_SPAN_STYLE, what, p->sl, at, p->sl, at + llen, p->sl, p->sl, idx, 0, ident);
		protect (c, p->sl, at, p->sl, at + llen);
	}
}

/* TRUE when the line holds only [sc, ec) (and blanks or a list/quote marker before) */
static gboolean
alone_on_line (Ctx *c, guint l, gint sc, gint ec)
{
	gint k;

	for (k = 0; k < sc; k++)
	{
		gchar x = ch (c, l, k);

		if (x != ' ' && x != '\t' && x != '>')
		{
			return FALSE;
		}
	}
	for (k = ec; (gsize) k < line_len (c, l); k++)
	{
		if (ch (c, l, k) != ' ' && ch (c, l, k) != '\t')
		{
			return FALSE;
		}
	}
	return TRUE;
}

static void
add_image (Ctx *c, guint l, gint sc, gint ec, const gchar *src, const gchar *alt, guint width)
{
	ObsMdBlock *b = new_block (OBS_MD_BLOCK_IMAGE);
	guint idx;

	b->text = g_strdup (src != NULL ? src : "");
	b->text2 = g_strdup (alt != NULL ? alt : "");
	b->n_cols = MIN (width, 10000u);
	idx = add_block (c, b);
	add_span_full (c, OBS_MD_SPAN_RENDER, OBS_MD_IMAGE, l, sc, l, ec, l, l, idx, 0, b->hash);
}

static gboolean
email_autolink_pos (Ctx *c, cmark_node *n, Pos *p)
{
	cmark_node *a;
	const gchar *lit = cmark_node_get_literal (cmark_node_first_child (n));
	gsize llen = lit != NULL ? strlen (lit) : 0;
	gint sl = 0;
	gint el = -1;
	gint l;

	for (a = cmark_node_parent (n); a != NULL; a = cmark_node_parent (a))
	{
		if (cmark_node_get_start_line (a) >= 1 && cmark_node_get_end_line (a) >= 1)
		{
			sl = cmark_node_get_start_line (a) - 1;
			el = cmark_node_get_end_line (a) - 1;
			break;
		}
	}
	if (llen == 0)
	{
		return FALSE;
	}
	for (l = sl; l <= el && (guint) l < n_lines (c); l++)
	{
		const gchar *s = c->text + line_start (c, l);
		gsize len = line_len (c, l);
		const gchar *hit = s;

		while ((hit = g_strstr_len (hit, (gssize) (len - (hit - s)), lit)) != NULL)
		{
			gsize at = hit - s;
			gsize k;
			gboolean ok = !(at > 0 && (g_ascii_isalnum (s[at - 1]) || s[at - 1] == '.' ||
			                             s[at - 1] == '-' || s[at - 1] == '_' || s[at - 1] == '+'));

			for (k = at; ok && k < at + llen; k++)
			{
				ok = c->cls[line_start (c, l) + k] == B_TEXT;
			}
			if (ok)
			{
				p->sl = p->el = l;
				p->sc = (gint) at;
				p->ec = (gint) (at + llen);
				return TRUE;
			}
			hit++;
		}
	}
	return FALSE;
}

static void
do_link (Ctx *c, cmark_node *n, gboolean image)
{
	Pos p;
	const gchar *url = cmark_node_get_url (n);
	gint open = image ? 2 : 1;
	gchar last;
	guint what;
	guint32 ident;

	if (!node_pos_full (c, n, &p, !image && is_autolink_node (n)))
	{
		/* cmark-gfm's e-mail autolinks ("a@b.org") have no position: the
		 * first free occurrence in the enclosing block (1.5.0) */
		if (!image && url != NULL && g_str_has_prefix (url, "mailto:") && is_autolink_node (n) &&
		    email_autolink_pos (c, n, &p))
		{
			ObsLinkKind kind = obs_link_classify (url);

			do_autolink (c, n, &p, kind == OBS_LINK_BLOCKED ? OBS_MD_LINK_BLOCKED : OBS_MD_LINK, url);
		}
		return;
	}
	if (image)
	{
		what = OBS_MD_IMAGE_ALT;
	}
	else
	{
		ObsLinkKind kind = obs_link_classify (url != NULL ? url : "");
		what = (kind == OBS_LINK_BLOCKED) ? OBS_MD_LINK_BLOCKED : OBS_MD_LINK;
	}

	if (!image && ch (c, p.sl, p.sc) != '[')
	{
		do_autolink (c, n, &p, what, url);
		return;
	}
	if (image && !(ch (c, p.sl, p.sc) == '!' && ch (c, p.sl, p.sc + 1) == '['))
	{
		return;
	}

	last = ch (c, p.el, p.ec - 1);
	if (image && last == ')' && p.sl == p.el && alone_on_line (c, p.sl, p.sc, p.ec))
	{
		/* an image on a line of its own: drawn; "|300" in the alt text
		 * sets its width, as in Obsidian */
		gint te = find_text_end (c, &p, '(');

		if (te > p.sc + 1 || te == p.sc + 2)
		{
			gchar *alt = g_strndup (c->text + line_start (c, p.sl) + p.sc + 2, MAX (te - p.sc - 2, 0));
			gchar *bar = strrchr (alt, '|');
			guint width = 0;

			if (bar != NULL && g_ascii_isdigit (bar[1]))
			{
				width = (guint) MIN (g_ascii_strtoull (bar + 1, NULL, 10), 10000);
				*bar = '\0';
			}
			add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_IMAGE_ALT, p.sl, p.sc, p.el, p.ec, p.sl, p.el, 0);
			add_image (c, p.sl, p.sc, p.ec, url, alt, width);
			g_free (alt);
			return;
		}
	}
	if (last == ')' || last == ']')
	{
		gint text_end = find_text_end (c, &p, last == ')' ? '(' : '[');
		guint32 idx;

		if (text_end < 0)
		{
			/* "[text]" shortcut reference */
			if (last != ']')
			{
				return;
			}
			text_end = p.ec - 1;
			if (p.sl == p.el && text_end <= p.sc + open)
			{
				return;
			}
			idx = add_link (c, url, &ident);
			add_span_full (c, OBS_MD_SPAN_STYLE, what, p.sl, p.sc + open, p.el, text_end, p.sl, p.el, idx, element_aux2 (p.sc, p.ec), ident);
			add_span_full (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.sl, p.sc, p.sl, p.sc + open, p.sl, p.el,
			               MARKUP_DELIM, element_aux2 (p.sc, p.ec), MARKUP_DELIM);
			add_span_full (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.el, text_end, p.el, text_end + 1, p.sl, p.el,
			               MARKUP_DELIM, element_aux2 (p.sc, p.ec), MARKUP_DELIM);
			protect (c, p.sl, p.sc, p.sl, p.sc + open);
			protect (c, p.el, text_end, p.el, text_end + 1);
			return;
		}
		if (p.sl == p.el && text_end <= p.sc + open)
		{
			return;  /* empty link text: keep it all visible */
		}
		idx = add_link (c, url, &ident);
		add_span_full (c, OBS_MD_SPAN_STYLE, what, p.sl, p.sc + open, p.el, text_end, p.sl, p.el, idx, element_aux2 (p.sc, p.ec), ident);
		add_span_full (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.sl, p.sc, p.sl, p.sc + open, p.sl, p.el,
		               MARKUP_DELIM, element_aux2 (p.sc, p.ec), MARKUP_DELIM);
		add_span_full (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.el, text_end, p.el, p.ec, p.sl, p.el,
		               MARKUP_LINK_TAIL, element_aux2 (p.sc, p.ec), MARKUP_LINK_TAIL);
		protect (c, p.el, text_end, p.el, p.ec);
		protect (c, p.sl, p.sc, p.sl, p.sc + open);
	}
}

/* ---- HTML ---- */

static void
html_reset (Ctx *c)
{
	guint i;

	for (i = 0; i < c->html_depth; i++)
	{
		g_free (c->html_stack[i].name);
	}
	c->html_depth = 0;
}

/* one tag of the source at (l, col), @len bytes; in a paragraph (inline) or
 * an HTML block */
static void
html_tag (Ctx *c, guint l, gint col, gsize len, gboolean in_block)
{
	ObsHtmlTag tag;
	ObsHtmlKind kind;
	const gchar *s = c->text + line_start (c, l) + col;

	if (obs_html_parse_tag (s, len, &tag) != len)
	{
		obs_html_tag_clear (&tag);
		add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_HTML, l, col, l, col + len, l, l, 0);
		return;
	}
	kind = tag.comment ? OBS_HTML_UNKNOWN : obs_html_kind (tag.name);
	switch (kind)
	{
		case OBS_HTML_INLINE:
		case OBS_HTML_BLOCK:
			if (tag.closing)
			{
				gint k;

				for (k = (gint) c->html_depth - 1; k >= 0; k--)
				{
					if (strcmp (c->html_stack[k].name, tag.name) == 0)
					{
						break;
					}
				}
				if (k < 0)
				{
					add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_HTML, l, col, l, col + len, l, l, 0);
					break;
				}
				{
					guint sidx = add_style (c, &c->html_stack[k].style);
					guint32 h = obs_md_text_style_hash (&c->html_stack[k].style);

					if (c->html_stack[k].style.set & OBS_MD_STYLE_ALIGN)
					{
						style_lines_full (c, OBS_MD_PARAGRAPH, c->html_stack[k].line, l, sidx, 0, h);
					}
					add_span_full (c, OBS_MD_SPAN_STYLE, OBS_MD_HTML_STYLE, c->html_stack[k].line,
					               c->html_stack[k].col, l, col, c->html_stack[k].line, l, sidx, 0, h);
				}
				while (c->html_depth > (guint) k)
				{
					g_free (c->html_stack[--c->html_depth].name);
				}
				add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, col, l, col + len, l, l, MARKUP_HTML);
			}
			else if (c->html_depth < MAX_HTML_STACK && !tag.self_closing)
			{
				ObsMdTextStyle st = { 0 };

				if (c->html_depth > 0)
				{
					st = c->html_stack[c->html_depth - 1].style;
					st.set &= ~(guint32) OBS_MD_STYLE_ALIGN;
				}
				{
					ObsMdTextStyle own = { 0 };

					obs_html_tag_style (&tag, c->css, &own);
					obs_md_text_style_merge (&st, &own);
				}
				c->html_stack[c->html_depth].name = g_strdup (tag.name);
				c->html_stack[c->html_depth].line = l;
				c->html_stack[c->html_depth].col = col + len;
				c->html_stack[c->html_depth].style = st;
				c->html_depth++;
				add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, col, l, col + len, l, l, MARKUP_HTML);
			}
			else
			{
				add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, col, l, col + len, l, l, MARKUP_HTML);
			}
			break;
		case OBS_HTML_VOID:
			add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, col, l, col + len, l, l, MARKUP_HTML);
			break;
		case OBS_HTML_IMAGE:
		{
			const gchar *src = obs_html_tag_get_attr (&tag, "src");
			const gchar *w = obs_html_tag_get_attr (&tag, "width");

			if (src != NULL && alone_on_line (c, l, col, col + len))
			{
				add_image (c, l, col, col + len, src, obs_html_tag_get_attr (&tag, "alt"),
				           w != NULL ? (guint) MIN (g_ascii_strtoull (w, NULL, 10), 10000) : 0);
			}
			else
			{
				add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_HTML, l, col, l, col + len, l, l, 0);
			}
			break;
		}
		default:
			add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_HTML, l, col, l, col + len, l, l, 0);
			break;
	}
	(void) in_block;
	obs_html_tag_clear (&tag);
}

static void
do_html_inline (Ctx *c, cmark_node *n)
{
	Pos p;
	const gchar *lit = cmark_node_get_literal (n);
	gsize llen;
	gint at;

	if (lit == NULL || !node_pos_full (c, n, &p, TRUE) || strchr (lit, '\n') != NULL)
	{
		if (lit != NULL && node_pos (c, n, &p))
		{
			add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_HTML, p.sl, p.sc, p.el, p.ec, p.sl, p.el, 0);
		}
		return;
	}
	llen = strlen (lit);
	at = find_on_line (c, p.sl, lit, llen, p.sc);
	if (at < 0)
	{
		return;
	}
	html_tag (c, p.sl, at, llen, FALSE);
	protect (c, p.sl, at, p.sl, at + llen);
}

/* an HTML block: the tags of each line, the text between them styled */
static void
do_html_block (Ctx *c, cmark_node *n)
{
	Pos p;
	gint l;

	if (!node_pos (c, n, &p))
	{
		return;
	}
	/* <style>: a stylesheet (read before the walk), never shown */
	{
		gint k = 0;

		while (ch (c, p.sl, k) == ' ')
		{
			k++;
		}
		if (g_ascii_strncasecmp (c->text + line_start (c, p.sl) + k, "<style", 6) == 0)
		{
			ObsMdBlock *b = new_block (OBS_MD_BLOCK_STYLESHEET);
			guint idx;
			gint e;

			/* the block ends with the line of "</style>" (cmark may report
			 * the line before it) */
			for (e = p.sl; e <= p.el + 1 && (guint) e < n_lines (c); e++)
			{
				gchar *line = g_ascii_strdown (c->text + line_start (c, e), line_len (c, e));
				gboolean end = strstr (line, "</style") != NULL;

				g_free (line);
				if (end)
				{
					p.el = e;
					break;
				}
			}

			b->text = lines_text (c, p.sl, p.el);
			idx = add_block (c, b);
			protect (c, p.sl, 0, p.el, line_len (c, p.el));
			for (l = p.sl; l <= p.el; l++)
			{
				add_span_full (c, OBS_MD_SPAN_RENDER, OBS_MD_STYLESHEET, l, 0, l, line_len (c, l),
				               p.sl, p.el, idx, l - p.sl, b->hash);
				add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_HTML, l, 0, l, line_len (c, l), l, l, 0);
			}
			return;
		}
	}
	html_reset (c);
	protect (c, p.sl, 0, p.el, line_len (c, p.el));
	for (l = p.sl; l <= p.el; l++)
	{
		const gchar *s = c->text + line_start (c, l);
		gsize nn = line_len (c, l);
		gsize i = 0;

		while (i < nn)
		{
			if (s[i] == '<')
			{
				ObsHtmlTag tag;
				gsize tl = obs_html_parse_tag (s + i, nn - i, &tag);

				obs_html_tag_clear (&tag);
				if (tl > 0)
				{
					html_tag (c, l, i, tl, TRUE);
					i += tl;
					continue;
				}
			}
			i++;
		}
	}
	html_reset (c);
}

/* ---- wikilinks, embeds, highlights, tags, escapes (after the parse) ---- */

static gboolean
is_image_name (const gchar *s)
{
	static const gchar *ext[] = { ".png", ".jpg", ".jpeg", ".gif", ".webp", ".bmp", ".svg", ".avif", ".tiff", ".tif", NULL };
	guint i;

	for (i = 0; ext[i] != NULL; i++)
	{
		if (g_str_has_suffix (s, ext[i]))
		{
			return TRUE;
		}
	}
	return FALSE;
}

static gboolean
is_tag_char (const gchar *s, gsize max)
{
	gunichar u = g_utf8_get_char_validated (s, max);

	if (u == (gunichar) -1 || u == (gunichar) -2)
	{
		return FALSE;
	}
	return g_unichar_isalnum (u) || u == '_' || u == '-' || u == '/';
}

/* the text before @i is only quote markers, indentation and a list marker
 * ("- ", "1. "): a task box "[ ]", "[x]" follows */
static gboolean
after_list_marker (const gchar *s,
                   gsize        i)
{
	gsize k = 0;
	gsize d;

	while (k < i && (s[k] == ' ' || s[k] == '\t' || s[k] == '>'))
	{
		k++;
	}
	if (k < i && (s[k] == '-' || s[k] == '+' || s[k] == '*'))
	{
		k++;
	}
	else
	{
		d = k;
		while (k < i && g_ascii_isdigit (s[k]))
		{
			k++;
		}
		if (k == d || k >= i || (s[k] != '.' && s[k] != ')'))
		{
			return FALSE;
		}
		k++;
	}
	if (k >= i || (s[k] != ' ' && s[k] != '\t'))
	{
		return FALSE;
	}
	while (k < i && (s[k] == ' ' || s[k] == '\t'))
	{
		k++;
	}
	return k == i;
}

/* Obsidian's highlight colors: one of six emoji right after "==" colors the
 * highlight and is hidden (1.3.0); 1..6, 0: none */
static guint
hl_color_at (const gchar *s,
             gsize        n,
             gsize        i)
{
	static const gchar *const em[] = {
		"\xf0\x9f\x94\xb4", "\xf0\x9f\x9f\xa0", "\xf0\x9f\x9f\xa1",   /* red orange yellow */
		"\xf0\x9f\x9f\xa2", "\xf0\x9f\x94\xb5", "\xf0\x9f\x9f\xa3"    /* green blue purple */
	};
	guint k;

	for (k = 0; k < G_N_ELEMENTS (em); k++)
	{
		if (i + 4 <= n && memcmp (s + i, em[k], 4) == 0)
		{
			return k + 1;
		}
	}
	return 0;
}

static void
scan_line (Ctx *c, guint l)
{
	const gchar *s = c->text + line_start (c, l);
	gsize n = line_len (c, l);
	gsize base = line_start (c, l);
	gsize i = 0;

	/* Obsidian block identifier " ^id" at the end of a block's last line
	 * (1.5.0): dimmed, as in Obsidian's live preview */
	{
		gsize e = n;
		gsize k;

		while (e > 0 && (s[e - 1] == ' ' || s[e - 1] == '\t' || s[e - 1] == '\r'))
		{
			e--;
		}
		k = e;
		while (k > 0 && (g_ascii_isalnum (s[k - 1]) || s[k - 1] == '-'))
		{
			k--;
		}
		if (k < e && k >= 2 && s[k - 1] == '^' && (s[k - 2] == ' ' || s[k - 2] == '\t') &&
		    c->cls[base + k - 1] == B_TEXT && c->cls[base + e - 1] == B_TEXT &&
		    (l + 1 >= n_lines (c) || line_is_blank (c, l + 1) || line_starts_item (c, l + 1)))
		{
			add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_MARKUP_DIM, l, k - 1, l, e, l, l, 0);
			n = k - 1;
		}
	}

	while (i < n)
	{
		if (c->cls[base + i] != B_TEXT)
		{
			i++;
			continue;
		}
		if (l == c->hl_close_line && i == c->hl_close_col)
		{
			c->hl_close_line = G_MAXUINT;
			i += 2;
			continue;
		}
		/* escapes: the backslash is hidden */
		if (s[i] == '\\' && i + 1 < n && is_ascii_punct (s[i + 1]))
		{
			add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, i, l, i + 1, l, l, MARKUP_ESCAPE);
			i += 2;
			continue;
		}
		/* [[wikilink]], [[target|text]], ![[embed]] */
		if (s[i] == '[' && i + 1 < n && s[i + 1] == '[' && !(i > 0 && s[i - 1] == '['))
		{
			gboolean embed = i > 0 && s[i - 1] == '!';
			gsize st = embed ? i - 1 : i;
			const gchar *close = g_strstr_len (s + i + 2, n - i - 2, "]]");
			const gchar *bad = g_strstr_len (s + i + 2, close != NULL ? close - (s + i + 2) : 0, "[[");

			if (close != NULL && bad == NULL && close > s + i + 2)
			{
				gsize ce = (close - s);
				gchar *inner = g_strndup (s + i + 2, ce - i - 2);
				gchar *bar = strchr (inner, '|');
				gsize ts = bar != NULL ? i + 2 + (bar - inner) + 1 : i + 2;
				gchar *target = bar != NULL ? g_strndup (inner, bar - inner) : g_strdup (inner);
				gsize k;
				gboolean clean = TRUE;

				for (k = st; k < ce + 2; k++)
				{
					clean = clean && c->cls[base + k] == B_TEXT;
				}
				g_strstrip (target);
				if (clean && embed && is_image_name (target) && alone_on_line (c, l, st, ce + 2))
				{
					guint width = bar != NULL ? (guint) MIN (g_ascii_strtoull (bar + 1, NULL, 10), 10000) : 0;

					add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_IMAGE_ALT, l, st, l, ce + 2, l, l, 0);
					add_image (c, l, st, ce + 2, target, target, width);
				}
				else if (clean && ce > ts)
				{
					GString *url = g_string_new (NULL);
					gchar *hash = strchr (target, '#');
					gchar *path = hash != NULL ? g_strndup (target, hash - target) : g_strdup (target);
					guint32 ident;
					guint32 idx;

					if (path[0] != '\0')
					{
						gchar *esc = g_uri_escape_string (path, "/", FALSE);

						g_string_append (url, esc);
						if (strchr (path, '.') == NULL)
						{
							g_string_append (url, ".md");
						}
						g_free (esc);
					}
					idx = add_link (c, url->str, &ident);
					add_span_full (c, OBS_MD_SPAN_STYLE, OBS_MD_WIKILINK, l, ts, l, ce, l, l, idx, embed, ident);
					add_span_full (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, st, l, ts, l, l, MARKUP_WIKI_OPEN,
					               element_aux2 (st, ce + 2), MARKUP_WIKI_OPEN);
					add_span_full (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, ce, l, ce + 2, l, l, MARKUP_WIKI_CLOSE,
					               element_aux2 (st, ce + 2), MARKUP_WIKI_CLOSE);
					g_string_free (url, TRUE);
					g_free (path);
				}
				g_free (target);
				g_free (inner);
				i = ce + 2;
				continue;
			}
		}
		/* "[text]" that is no link (yet): Obsidian shows the brackets dim
		 * and the text in the link color, as an unfinished link.
		 * "[label]:" at the start of a line (a link reference definition,
		 * or a note such as "[BUG/ISSUE]: text"): Obsidian shows the label
		 * as a link (underlined) and hides "[" and "]:" while the cursor
		 * does not touch them (1.2.1; 1.2.0 showed them dim and the rest
		 * of the line as a URL) */
		if (s[i] == '[' && !(i > 0 && (s[i - 1] == '!' || s[i - 1] == '\\')) && i + 2 < n &&
		    s[i + 1] != '[' && s[i + 1] != '^' && s[i + 1] != '!' && !after_list_marker (s, i))
		{
			gsize j = i + 1;
			gboolean ok = TRUE;
			gboolean word = FALSE;

			while (j < n && s[j] != ']' && s[j] != '[')
			{
				ok = ok && c->cls[base + j] == B_TEXT;
				word = word || (s[j] != ' ' && s[j] != '\t');
				j++;
			}
			if (ok && word && j < n && s[j] == ']' && c->cls[base + j] == B_TEXT &&
			    !(j + 1 < n && (s[j + 1] == '(' || s[j + 1] == '[')) && !(j + 1 < n && s[j + 1] == ']'))
			{
				gsize first = 0;
				gboolean def;

				while (first < i && s[first] == ' ')
				{
					first++;
				}
				def = first == i && i <= 3 && j + 1 < n && s[j + 1] == ':' && c->cls[base + j + 1] == B_TEXT;
				if (def)
				{
					guint32 el = element_aux2 ((guint) i, (guint) j + 2);
					gsize d = j + 2;
					gsize e;

					add_span_full (c, OBS_MD_SPAN_STYLE, OBS_MD_REF_LABEL, l, i + 1, l, j, l, l, 0, el, 0);
					add_span_full (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, i, l, i + 1, l, l,
					               MARKUP_DELIM, el, MARKUP_DELIM);
					add_span_full (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, j, l, j + 2, l, l,
					               MARKUP_DELIM, el, MARKUP_DELIM);
					/* a real definition ("[x]: <url> "title""): one destination,
					 * then at most a quoted title: dim, underlined. Any other
					 * text is a paragraph's and keeps its inline formatting. */
					while (d < n && (s[d] == ' ' || s[d] == '\t'))
					{
						d++;
					}
					e = d;
					while (e < n && s[e] != ' ' && s[e] != '\t')
					{
						e++;
					}
					if (d < e)
					{
						gsize t = e;

						while (t < n && (s[t] == ' ' || s[t] == '\t'))
						{
							t++;
						}
						if (t == n || ((s[t] == '"' || s[t] == '\'' || s[t] == '(') && n - t >= 2 &&
						               s[n - 1] == (s[t] == '(' ? ')' : s[t])))
						{
							add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_REF_URL, l, d, l, n, l, l, 0);
							i = n;
							continue;
						}
					}
					i = j + 2;
					continue;
				}
				/* Obsidian's inline footnote "^[text]" (1.5.0): drawn as a
				 * footnote reference, the caret hidden */
				if (i > 0 && s[i - 1] == '^' && c->cls[base + i - 1] == B_TEXT &&
				    !(i > 1 && s[i - 2] == '\\'))
				{
					add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, i - 1, l, i, l, l, MARKUP_DELIM);
					add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_MARKUP_DIM, l, i, l, i + 1, l, l, 0);
					add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_FOOTNOTE_REF, l, i + 1, l, j, l, l, 0);
					add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_MARKUP_DIM, l, j, l, j + 1, l, l, 0);
					i = j + 1;
					continue;
				}
				add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_MARKUP_DIM, l, i, l, i + 1, l, l, 0);
				add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_REF_TEXT, l, i + 1, l, j, l, l, 0);
				add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_MARKUP_DIM, l, j, l, j + 1, l, l, 0);
				i = j + 1;
				continue;
			}
		}
		/* ==highlight== */
		if (s[i] == '=' && i + 2 < n && s[i + 1] == '=' && s[i + 2] != '=' && s[i + 2] != ' ' &&
		    !(i > 0 && s[i - 1] == '='))
		{
			gsize j;
			gboolean found = FALSE;

			for (j = i + 3; j + 1 < n; j++)
			{
				if (c->cls[base + j] != B_TEXT)
				{
					continue;
				}
				if (s[j] == '=' && s[j + 1] == '=' && s[j - 1] != ' ' && !(j + 2 < n && s[j + 2] == '='))
				{
					found = TRUE;
					break;
				}
			}
			if (found)
			{
				guint hc = hl_color_at (s, j, i + 2);
				gsize skip = hc != 0 && j > i + 6 ? 4 : 0;

				add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_HIGHLIGHT, l, i + 2 + skip, l, j, l, l, skip ? hc : 0);
				add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, i, l, i + 2 + skip, l, l,
				          skip ? MARKUP_HL_COLOR : MARKUP_DELIM);
				add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, j, l, j + 2, l, l, MARKUP_DELIM);
				i = j + 2;
				continue;
			}
			/* over the next lines of the same paragraph (1.3.0, as in
			 * Obsidian): not past a blank line or text that is not the
			 * paragraph's (a new block), at most MAX_HL_LINES lines */
			{
				guint l2;
				gsize j2 = 0;
				gboolean found2 = FALSE;

				for (l2 = l + 1; l2 < n_lines (c) && l2 <= l + MAX_HL_LINES && !found2; l2++)
				{
					const gchar *s2 = c->text + line_start (c, l2);
					gsize n2 = line_len (c, l2);
					gsize b2 = line_start (c, l2);
					gsize k = 0;

					while (k < n2 && (s2[k] == ' ' || s2[k] == '\t'))
					{
						k++;
					}
					if (k == n2 || c->cls[b2 + k] != B_TEXT || strchr ("#>|", s2[k]) != NULL ||
					    ((s2[k] == '-' || s2[k] == '*' || s2[k] == '+') && k + 1 < n2 && s2[k + 1] == ' '))
					{
						break;
					}
					for (j2 = k + 1; j2 + 1 < n2; j2++)
					{
						if (c->cls[b2 + j2] == B_TEXT && s2[j2] == '=' && s2[j2 + 1] == '=' &&
						    s2[j2 - 1] != ' ' && s2[j2 - 1] != '=' && !(j2 + 2 < n2 && s2[j2 + 2] == '='))
						{
							found2 = TRUE;
							break;
						}
					}
					if (found2)
					{
						guint hc = hl_color_at (s, n, i + 2);
						gsize skip = hc != 0 && n > i + 6 ? 4 : 0;

						add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_HIGHLIGHT, l, i + 2 + skip, l2, j2, l, l2, skip ? hc : 0);
						add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l, i, l, i + 2 + skip, l, l2,
						          skip ? MARKUP_HL_COLOR : MARKUP_DELIM);
						add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, l2, j2, l2, j2 + 2, l, l2, MARKUP_DELIM);
						c->hl_close_line = l2;
						c->hl_close_col = j2;
					}
				}
				if (found2)
				{
					/* the rest of this line is inside the highlight */
					i += 2;
					continue;
				}
			}
		}
		/* #tag: after a blank or at the line start, not only digits */
		if (s[i] == '#' && (i == 0 || s[i - 1] == ' ' || s[i - 1] == '\t') && i + 1 < n &&
		    is_tag_char (s + i + 1, n - i - 1))
		{
			gsize j = i + 1;
			gboolean letter = FALSE;

			while (j < n && is_tag_char (s + j, n - j) && j - i < MAX_TAG_LEN && c->cls[base + j] == B_TEXT)
			{
				letter = letter || !g_ascii_isdigit (s[j]);
				j = g_utf8_next_char (s + j) - s;
			}
			if (letter && j <= n)
			{
				add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_TAG, l, i, l, j, l, l, 0);
				i = j;
				continue;
			}
		}
		i++;
	}
}

/* Objects inside a line that is drawn as a whole (a table row, the
 * frontmatter, a formula block): the block draws that line, so inline
 * formulas, images and callout markers on it are dropped. */
static void
drop_nested_objects (Ctx *c)
{
	guint8 *whole = g_malloc0 (n_lines (c) + 1);
	guint i;
	guint j = 0;

	for (i = 0; i < c->live->spans->len; i++)
	{
		ObsMdSpan *sp = &g_array_index (c->live->spans, ObsMdSpan, i);

		if (sp->kind == OBS_MD_SPAN_RENDER &&
		    (sp->what == OBS_MD_TABLE_ROW || sp->what == OBS_MD_TABLE_DELIM ||
		     sp->what == OBS_MD_FRONTMATTER_BLOCK || sp->what == OBS_MD_MATH_BLOCK ||
		     sp->what == OBS_MD_STYLESHEET))
		{
			whole[sp->start_line] = TRUE;
		}
	}
	for (i = 0; i < c->live->spans->len; i++)
	{
		ObsMdSpan *sp = &g_array_index (c->live->spans, ObsMdSpan, i);
		gboolean nested = whole[sp->start_line] &&
		                  ((sp->kind == OBS_MD_SPAN_RENDER &&
		                    (sp->what == OBS_MD_MATH_INLINE || sp->what == OBS_MD_IMAGE ||
		                     sp->what == OBS_MD_CALLOUT_MARKER)) ||
		                   (sp->kind == OBS_MD_SPAN_STYLE && sp->what == OBS_MD_MATH_SOURCE &&
		                    sp->start_col > 0));

		if (!nested)
		{
			if (j != i)
			{
				g_array_index (c->live->spans, ObsMdSpan, j) = *sp;
			}
			j++;
		}
	}
	g_array_set_size (c->live->spans, j);
	g_free (whole);
}

/* A line with very many spans (thousands of inline nodes on one line) is
 * shown as source: GtkTextBuffer finds a position inside a line by walking
 * its segments, so applying n spans to one line costs O(n²) (T-SEC-5: 15 000
 * spans on a line kept the editor busy for minutes). The line keeps its
 * paragraph-level styles. */
static gboolean
is_line_level (const ObsMdSpan *sp)
{
	return sp->kind == OBS_MD_SPAN_STYLE &&
	       (sp->what <= OBS_MD_H6 || sp->what == OBS_MD_CODE_BLOCK || sp->what == OBS_MD_QUOTE ||
	        sp->what == OBS_MD_TABLE || sp->what == OBS_MD_CALLOUT || sp->what == OBS_MD_FRONTMATTER ||
	        sp->what == OBS_MD_PARAGRAPH || sp->what == OBS_MD_LIST_GUIDE || sp->what == OBS_MD_LIST_ITEM);
}

static void
limit_dense_lines (Ctx *c)
{
	guint nl = n_lines (c);
	guint *count = g_new0 (guint, nl + 1);
	gboolean any = FALSE;
	guint i;
	guint j = 0;

	for (i = 0; i < c->live->spans->len; i++)
	{
		const ObsMdSpan *sp = &g_array_index (c->live->spans, ObsMdSpan, i);

		if (!is_line_level (sp) && sp->start_line < nl && ++count[sp->start_line] > OBS_MD_MAX_SPANS_PER_LINE)
		{
			any = TRUE;
		}
	}
	if (any)
	{
		for (i = 0; i < c->live->spans->len; i++)
		{
			ObsMdSpan *sp = &g_array_index (c->live->spans, ObsMdSpan, i);
			gboolean dense = (sp->start_line < nl && count[sp->start_line] > OBS_MD_MAX_SPANS_PER_LINE) ||
			                 (sp->end_line < nl && count[sp->end_line] > OBS_MD_MAX_SPANS_PER_LINE);

			if (!dense || is_line_level (sp))
			{
				if (j != i)
				{
					g_array_index (c->live->spans, ObsMdSpan, j) = *sp;
				}
				j++;
			}
		}
		g_array_set_size (c->live->spans, j);
	}
	g_free (count);
}

/* --------------------------------------------------------------- walker --- */

static void
walk_styles (Ctx *c, cmark_node *doc)
{
	cmark_iter *it = cmark_iter_new (doc);
	cmark_event_type ev;

	while ((ev = cmark_iter_next (it)) != CMARK_EVENT_DONE)
	{
		cmark_node *n = cmark_iter_get_node (it);
		const gchar *lit;

		if (ev != CMARK_EVENT_ENTER || cmark_node_get_type (n) != CMARK_NODE_HTML_BLOCK)
		{
			continue;
		}
		lit = cmark_node_get_literal (n);
		while (lit != NULL && g_ascii_isspace (*lit))
		{
			lit++;
		}
		if (lit != NULL && g_ascii_strncasecmp (lit, "<style", 6) == 0)
		{
			const gchar *open = strchr (lit, '>');
			const gchar *end = open != NULL ? strstr (open, "</style") : NULL;

			if (open != NULL)
			{
				if (c->css == NULL)
				{
					c->css = obs_css_new ();
				}
				obs_css_add (c->css, open + 1, end != NULL ? (gsize) (end - open - 1) : strlen (open + 1));
			}
		}
	}
	cmark_iter_free (it);
}

static void
element_styles (Ctx *c)
{
	static const struct { const gchar *el; guint what; } map[] = {
		{ "h1", OBS_MD_H1 }, { "h2", OBS_MD_H2 }, { "h3", OBS_MD_H3 }, { "h4", OBS_MD_H4 },
		{ "h5", OBS_MD_H5 }, { "h6", OBS_MD_H6 }, { "em", OBS_MD_EMPH }, { "i", OBS_MD_EMPH },
		{ "strong", OBS_MD_STRONG }, { "b", OBS_MD_STRONG }, { "del", OBS_MD_STRIKE },
		{ "s", OBS_MD_STRIKE }, { "code", OBS_MD_CODE }, { "pre", OBS_MD_CODE_BLOCK },
		{ "blockquote", OBS_MD_QUOTE }, { "a", OBS_MD_LINK }, { "mark", OBS_MD_HIGHLIGHT },
		{ "table", OBS_MD_TABLE }, { "th", OBS_MD_TABLE_HEADER },
		{ "body", OBS_MD_N_WHATS }, { "p", OBS_MD_N_WHATS },
	};
	guint i;

	if (c->css == NULL)
	{
		return;
	}
	for (i = 0; i < G_N_ELEMENTS (map); i++)
	{
		ObsMdTextStyle st = { 0 };

		if (obs_css_element_style (c->css, map[i].el, &st))
		{
			if (c->live->element_styles[map[i].what] == NULL)
			{
				c->live->element_styles[map[i].what] = g_new0 (ObsMdTextStyle, 1);
			}
			obs_md_text_style_merge (c->live->element_styles[map[i].what], &st);
		}
	}
}

static void
walk (Ctx *c, cmark_node *doc)
{
	cmark_iter *it = cmark_iter_new (doc);
	cmark_event_type ev;
	guint quote_level = 0;
	guint list_depth = 0;

	while ((ev = cmark_iter_next (it)) != CMARK_EVENT_DONE)
	{
		cmark_node *n = cmark_iter_get_node (it);
		cmark_node_type t = cmark_node_get_type (n);

		if (c->live->truncated)
		{
			break;
		}
		if (t == CMARK_NODE_BLOCK_QUOTE)
		{
			if (ev == CMARK_EVENT_ENTER)
			{
				quote_level++;
				do_quote (c, n, quote_level);
			}
			else if (quote_level > 0)
			{
				quote_level--;
			}
			continue;
		}
		if (t == CMARK_NODE_ITEM || is_type (n, "tasklist"))
		{
			if (ev == CMARK_EVENT_ENTER)
			{
				list_depth++;
				do_item (c, n, is_type (n, "tasklist"), list_depth);
			}
			else if (list_depth > 0)
			{
				list_depth--;
			}
			continue;
		}
		if (t == CMARK_NODE_PARAGRAPH || t == CMARK_NODE_HEADING || is_type (n, "table_cell"))
		{
			/* inline HTML styles do not cross paragraphs */
			html_reset (c);
		}
		if (ev != CMARK_EVENT_ENTER)
		{
			continue;
		}
		switch (t)
		{
			case CMARK_NODE_HEADING:
				do_heading (c, n);
				break;
			case CMARK_NODE_CODE_BLOCK:
				do_code_block (c, n);
				break;
			case CMARK_NODE_THEMATIC_BREAK:
				do_rule (c, n);
				break;
			case CMARK_NODE_HTML_BLOCK:
				do_html_block (c, n);
				break;
			case CMARK_NODE_HTML_INLINE:
				do_html_inline (c, n);
				break;
			case CMARK_NODE_EMPH:
				do_delimited (c, n, OBS_MD_EMPH, "*_", 1, 1);
				break;
			case CMARK_NODE_STRONG:
				do_delimited (c, n, OBS_MD_STRONG, "*_", 2, 2);
				break;
			case CMARK_NODE_CODE:
				do_code_span (c, n);
				break;
			case CMARK_NODE_LINK:
				do_link (c, n, FALSE);
				break;
			case CMARK_NODE_IMAGE:
				do_link (c, n, TRUE);
				break;
			case CMARK_NODE_FOOTNOTE_REFERENCE:
			{
				Pos p;
				/* as in Obsidian: "[1]", the caret hidden, the brackets dim */
				if (node_pos (c, n, &p) && p.sl == p.el && p.ec >= p.sc + 4 &&
				    ch (c, p.sl, p.sc) == '[' && ch (c, p.sl, p.sc + 1) == '^' && ch (c, p.sl, p.ec - 1) == ']')
				{
					add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_MARKUP_DIM, p.sl, p.sc, p.sl, p.sc + 1, p.sl, p.sl, 0);
					add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.sl, p.sc + 1, p.sl, p.sc + 2, p.sl, p.sl, MARKUP_DELIM);
					add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_FOOTNOTE_REF, p.sl, p.sc + 2, p.sl, p.ec - 1, p.sl, p.sl, 0);
					add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_MARKUP_DIM, p.sl, p.ec - 1, p.sl, p.ec, p.sl, p.sl, 0);
					protect (c, p.sl, p.sc, p.sl, p.ec);
				}
				break;
			}
			case CMARK_NODE_FOOTNOTE_DEFINITION:
			{
				Pos p;
				if (node_pos (c, n, &p))
				{
					/* the node starts at its content: the label is at the
					 * line start (after a container's markers) */
					gint k = 0;

					while (ch (c, p.sl, k) == ' ' || ch (c, p.sl, k) == '>')
					{
						k++;
					}
					if (ch (c, p.sl, k) == '[' && ch (c, p.sl, k + 1) == '^')
					{
						gint e = k + 2;

						while (ch (c, p.sl, e) != 0 && ch (c, p.sl, e) != ']')
						{
							e++;
						}
						/* "¹ text": the label raised, "[^" and "]:" hidden */
						if (ch (c, p.sl, e) == ']' && ch (c, p.sl, e + 1) == ':' && e > k + 2)
						{
							add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.sl, k, p.sl, k + 2, p.sl, p.sl, MARKUP_DELIM);
							add_span (c, OBS_MD_SPAN_STYLE, OBS_MD_FOOTNOTE_DEF, p.sl, k + 2, p.sl, e, p.sl, p.sl, 0);
							add_span (c, OBS_MD_SPAN_HIDE, OBS_MD_MARKUP, p.sl, e, p.sl, e + 2, p.sl, p.sl, MARKUP_DELIM);
							protect (c, p.sl, k, p.sl, e + 2);
						}
					}
				}
				break;
			}
			default:
				if (is_type (n, "strikethrough"))
				{
					do_delimited (c, n, OBS_MD_STRIKE, "~", 1, 2);
				}
				else if (is_type (n, "table"))
				{
					do_table (c, n);
				}
				break;
		}
	}
	html_reset (c);
	cmark_iter_free (it);
}

static void
attach_extension (cmark_parser *parser, const char *name)
{
	cmark_syntax_extension *ext = cmark_find_syntax_extension (name);

	if (ext != NULL)
	{
		cmark_parser_attach_syntax_extension (parser, ext);
	}
}

ObsMdLive *
obs_md_live_compute (const gchar *text,
                     gsize        len)
{
	static gsize registered = 0;
	ObsMdLive *live;
	cmark_parser *parser;
	cmark_node *doc;
	Ctx c;
	gsize i;
	guint32 zero = 0;
	guint l;

	g_return_val_if_fail (text != NULL || len == 0, NULL);

	if (g_once_init_enter (&registered))
	{
		cmark_gfm_core_extensions_ensure_registered ();
		g_once_init_leave (&registered, 1);
	}

	live = g_new0 (ObsMdLive, 1);
	live->spans = g_array_new (FALSE, FALSE, sizeof (ObsMdSpan));
	live->links = g_ptr_array_new_with_free_func (g_free);
	live->blocks = g_ptr_array_new_with_free_func (block_free);
	live->styles = g_ptr_array_new_with_free_func (g_free);

	memset (&c, 0, sizeof c);
	c.hl_close_line = G_MAXUINT;
	c.text = text != NULL ? text : "";
	c.len = len;
	c.live = live;
	c.mtext = g_malloc (len + 1);
	memcpy (c.mtext, c.text, len);
	c.mtext[len] = '\0';
	c.cls = g_malloc0 (len + 1);
	c.line_starts = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_array_append_val (c.line_starts, zero);
	for (i = 0; i < len; i++)
	{
		if (c.text[i] == '\n' || (c.text[i] == '\r' && (i + 1 >= len || c.text[i + 1] != '\n')))
		{
			guint32 next = i + 1;
			g_array_append_val (c.line_starts, next);
		}
	}
	live->n_lines = c.line_starts->len;

	prepass (&c);
	emit_frontmatter (&c);

	/* No CMARK_OPT_UNSAFE: nothing is rendered as HTML. Without
	 * VALIDATE_UTF8 the parser sees exactly the editor's bytes, so source
	 * positions match the buffer. */
	/* Obsidian strikes through ~~two~~ tildes only, "~one~" stays text
	 * (GFM takes one or two; 1.3.0) */
	parser = cmark_parser_new (CMARK_OPT_SOURCEPOS | CMARK_OPT_FOOTNOTES | CMARK_OPT_STRIKETHROUGH_DOUBLE_TILDE);
	if (parser != NULL)
	{
		attach_extension (parser, "table");
		attach_extension (parser, "strikethrough");
		attach_extension (parser, "autolink");
		attach_extension (parser, "tasklist");
		cmark_parser_feed (parser, c.mtext, len);
		doc = cmark_parser_finish (parser);
		if (doc != NULL)
		{
			walk_styles (&c, doc);
			element_styles (&c);
			walk (&c, doc);
			cmark_node_free (doc);
		}
		cmark_parser_free (parser);
	}
	for (l = 0; l < n_lines (&c) && !live->truncated; l++)
	{
		scan_line (&c, l);
	}
	drop_nested_objects (&c);
	limit_dense_lines (&c);
	html_reset (&c);
	obs_css_free (c.css);
	g_array_unref (c.line_starts);
	g_free (c.mtext);
	g_free (c.cls);
	return live;
}

void
obs_md_live_free (ObsMdLive *live)
{
	guint i;

	if (live == NULL)
	{
		return;
	}
	g_array_unref (live->spans);
	g_ptr_array_unref (live->links);
	g_ptr_array_unref (live->blocks);
	g_ptr_array_unref (live->styles);
	for (i = 0; i <= OBS_MD_N_WHATS; i++)
	{
		g_free (live->element_styles[i]);
	}
	g_free (live);
}

ObsMdBlock *
obs_md_live_get_block (ObsMdLive *live,
                       guint      index)
{
	g_return_val_if_fail (live != NULL, NULL);
	if (index >= live->blocks->len)
	{
		return NULL;
	}
	return g_ptr_array_index (live->blocks, index);
}

/* ---------------------------------------------------------- inline markup --- */

static void
markup_text (GString *out, const gchar *s, gsize n)
{
	gchar *e = g_markup_escape_text (s, n);

	g_string_append (out, e);
	g_free (e);
}

static gsize
find_closing (const gchar *s, gsize n, gsize from, const gchar *delim)
{
	gsize dl = strlen (delim);
	gsize i;

	for (i = from; i + dl <= n; i++)
	{
		if (s[i] == '\\')
		{
			i++;
			continue;
		}
		if (s[i] == '`')
		{
			const gchar *e = memchr (s + i + 1, '`', n - i - 1);

			if (e != NULL)
			{
				i = e - s;
			}
			continue;
		}
		if (memcmp (s + i, delim, dl) == 0 && i > from && s[i - 1] != ' ')
		{
			return i;
		}
	}
	return 0;
}

static void inline_markup (GString *out, const gchar *s, gsize n, guint depth);

static void
inline_markup (GString *out, const gchar *s, gsize n, guint depth)
{
	gsize i = 0;
	gsize run_start = 0;

#define FLUSH() G_STMT_START { if (i > run_start) markup_text (out, s + run_start, i - run_start); } G_STMT_END

	if (depth > 8)
	{
		markup_text (out, s, n);
		return;
	}
	while (i < n)
	{
		gsize e;

		if (s[i] == '\\' && i + 1 < n && is_ascii_punct (s[i + 1]))
		{
			FLUSH ();
			markup_text (out, s + i + 1, 1);
			i += 2;
			run_start = i;
			continue;
		}
		if (s[i] == '`')
		{
			gsize run = 0;
			const gchar *close;

			while (i + run < n && s[i + run] == '`')
			{
				run++;
			}
			close = i + run < n ? g_strstr_len (s + i + run, n - i - run, "`") : NULL;
			if (close != NULL)
			{
				gsize ce = close - s;
				gsize cs = i + run;

				while (cs < ce && s[cs] == ' ')
				{
					cs++;
				}
				FLUSH ();
				g_string_append (out, "<span font_family=\"monospace\" foreground=\"@code\" background=\"@codebg\">");
				markup_text (out, s + cs, ce > cs ? ce - cs : 0);
				g_string_append (out, "</span>");
				i = ce;
				while (i < n && s[i] == '`')
				{
					i++;
				}
				run_start = i;
				continue;
			}
		}
		if (i + 1 < n && (s[i] == '*' || s[i] == '_') && s[i + 1] == s[i] &&
		    (e = find_closing (s, n, i + 2, s[i] == '*' ? "**" : "__")) > 0)
		{
			FLUSH ();
			g_string_append (out, "<span weight=\"bold\" foreground=\"@strong\">");
			inline_markup (out, s + i + 2, e - i - 2, depth + 1);
			g_string_append (out, "</span>");
			i = e + 2;
			run_start = i;
			continue;
		}
		if ((s[i] == '*' || s[i] == '_') && i + 1 < n && s[i + 1] != ' ' &&
		    (e = find_closing (s, n, i + 1, s[i] == '*' ? "*" : "_")) > 0)
		{
			FLUSH ();
			g_string_append (out, "<span style=\"italic\" foreground=\"@em\">");
			inline_markup (out, s + i + 1, e - i - 1, depth + 1);
			g_string_append (out, "</span>");
			i = e + 1;
			run_start = i;
			continue;
		}
		if (i + 1 < n && s[i] == '~' && s[i + 1] == '~' && (e = find_closing (s, n, i + 2, "~~")) > 0)
		{
			FLUSH ();
			g_string_append (out, "<s>");
			inline_markup (out, s + i + 2, e - i - 2, depth + 1);
			g_string_append (out, "</s>");
			i = e + 2;
			run_start = i;
			continue;
		}
		if (i + 1 < n && s[i] == '=' && s[i + 1] == '=' && (e = find_closing (s, n, i + 2, "==")) > 0)
		{
			FLUSH ();
			g_string_append (out, "<span foreground=\"@mark\" background=\"@markbg\">");
			inline_markup (out, s + i + 2, e - i - 2, depth + 1);
			g_string_append (out, "</span>");
			i = e + 2;
			run_start = i;
			continue;
		}
		if (s[i] == '$' && i + 1 < n && s[i + 1] != ' ')
		{
			gssize me = find_math_close (s, n, i + 1);

			if (me > (gssize) i + 1)
			{
				FLUSH ();
				g_string_append (out, "<span style=\"italic\" font_family=\"KaTeX_Main,serif\">");
				markup_text (out, s + i + 1, me - i - 1);
				g_string_append (out, "</span>");
				i = me + 1;
				run_start = i;
				continue;
			}
		}
		if (s[i] == '[' && i + 1 < n && s[i + 1] == '[')
		{
			const gchar *close = g_strstr_len (s + i + 2, n - i - 2, "]]");

			if (close != NULL)
			{
				gsize ce = close - s;
				const gchar *bar = memchr (s + i + 2, '|', ce - i - 2);
				gsize ts = bar != NULL ? (gsize) (bar - s) + 1 : i + 2;

				FLUSH ();
				g_string_append (out, "<span foreground=\"@link\" underline=\"single\">");
				markup_text (out, s + ts, ce - ts);
				g_string_append (out, "</span>");
				i = ce + 2;
				run_start = i;
				continue;
			}
		}
		if (s[i] == '[' || (s[i] == '!' && i + 1 < n && s[i + 1] == '['))
		{
			gsize ts = s[i] == '!' ? i + 2 : i + 1;
			const gchar *rb = memchr (s + ts, ']', n - ts);

			if (rb != NULL && (gsize) (rb - s) + 1 < n && rb[1] == '(')
			{
				const gchar *rp = memchr (rb + 2, ')', n - (rb + 2 - s));

				if (rp != NULL)
				{
					FLUSH ();
					if (s[i] == '!')
					{
						g_string_append (out, "<i>");
						markup_text (out, s + ts, rb - s - ts);
						g_string_append (out, "</i>");
					}
					else
					{
						g_string_append (out, "<span foreground=\"@link\" underline=\"single\">");
						inline_markup (out, s + ts, rb - s - ts, depth + 1);
						g_string_append (out, "</span>");
					}
					i = rp - s + 1;
					run_start = i;
					continue;
				}
			}
		}
		if (s[i] == '<')
		{
			ObsHtmlTag tag;
			gsize tl = obs_html_parse_tag (s + i, n - i, &tag);

			if (tl > 0)
			{
				FLUSH ();
				if (tag.name != NULL && strcmp (tag.name, "br") == 0)
				{
					g_string_append_c (out, '\n');
				}
				obs_html_tag_clear (&tag);
				i += tl;
				run_start = i;
				continue;
			}
		}
		if (s[i] == '#' && (i == 0 || s[i - 1] == ' ') && i + 1 < n && is_tag_char (s + i + 1, n - i - 1))
		{
			gsize j = i + 1;

			while (j < n && is_tag_char (s + j, n - j))
			{
				j = g_utf8_next_char (s + j) - s;
			}
			FLUSH ();
			g_string_append (out, "<span foreground=\"@tag\" background=\"@tagbg\" style=\"italic\">");
			markup_text (out, s + i, j - i);
			g_string_append (out, "</span>");
			i = j;
			run_start = i;
			continue;
		}
		i++;
	}
	FLUSH ();
#undef FLUSH
}

gchar *
obs_md_inline_to_markup (const gchar *text,
                         gsize        len)
{
	GString *out = g_string_new (NULL);

	if (text != NULL && g_utf8_validate (text, len, NULL))
	{
		inline_markup (out, text, len, 0);
	}
	else if (text != NULL)
	{
		gchar *valid = g_utf8_make_valid (text, len);

		inline_markup (out, valid, strlen (valid), 0);
		g_free (valid);
	}
	return g_string_free (out, FALSE);
}

/* ---------------------------------------------------------------- check --- */

static gboolean
span_bytes (const ObsMdSpan *s, const gchar *text, gsize len, gsize *a, gsize *b)
{
	gsize line = 0;
	gsize i = 0;
	gsize sa = G_MAXSIZE;
	gsize sb = G_MAXSIZE;

	/* walk lines; fine for tests and the fuzzer */
	while (TRUE)
	{
		gsize e = i;

		while (e < len && text[e] != '\n' && text[e] != '\r')
		{
			e++;
		}
		if (line == s->start_line)
		{
			if (i + s->start_col > e)
			{
				return FALSE;
			}
			sa = i + s->start_col;
		}
		if (line == s->end_line)
		{
			if (i + s->end_col > e)
			{
				return FALSE;
			}
			sb = i + s->end_col;
			break;
		}
		if (e >= len)
		{
			return FALSE;
		}
		i = (text[e] == '\r' && e + 1 < len && text[e + 1] == '\n') ? e + 2 : e + 1;
		line++;
	}
	if (sa == G_MAXSIZE || sb < sa)
	{
		return FALSE;
	}
	*a = sa;
	*b = sb;
	return TRUE;
}

/* [a, b) is a whole line */
static gboolean
whole_line (const gchar *text, gsize len, gsize a, gsize b)
{
	return (a == 0 || text[a - 1] == '\n' || text[a - 1] == '\r') &&
	       (b == len || text[b] == '\n' || text[b] == '\r') &&
	       memchr (text + a, '\n', b - a) == NULL && memchr (text + a, '\r', b - a) == NULL;
}

static gboolean
no_newline (const gchar *text, gsize a, gsize b)
{
	return memchr (text + a, '\n', b - a) == NULL && memchr (text + a, '\r', b - a) == NULL;
}

static gboolean
markup_only_bytes (const ObsMdSpan *span,
                   const gchar     *text,
                   gsize            len,
                   gsize            a,
                   gsize            b)
{
	gsize k;

	if (span->kind == OBS_MD_SPAN_STYLE)
	{
		return TRUE;
	}
	if (span->kind == OBS_MD_SPAN_MARK)
	{
		/* a task box: "[", one state character (" ", "x" or one of
		 * Obsidian's alternative states such as "-" or "/"), "]" */
		if ((span->what == OBS_MD_CHECKBOX || span->what == OBS_MD_CHECKBOX_DONE) && b - a == 3 &&
		    text[a] == '[' && text[a + 2] == ']' && (text[a + 1] == ' ' || g_ascii_isgraph (text[a + 1])))
		{
			return TRUE;
		}
		for (k = a; k < b; k++)
		{
			if (text[k] == '\0' || strchr ("-+*_[]xX \t", text[k]) == NULL)
			{
				return FALSE;
			}
		}
		return TRUE;
	}
	if (span->kind == OBS_MD_SPAN_RENDER)
	{
		switch (span->what)
		{
			case OBS_MD_TABLE_ROW:
			case OBS_MD_FRONTMATTER_BLOCK:
			case OBS_MD_MATH_BLOCK:
			case OBS_MD_STYLESHEET:
				return whole_line (text, len, a, b);
			case OBS_MD_TABLE_DELIM:
				if (!whole_line (text, len, a, b))
				{
					return FALSE;
				}
				/* 1.6.0: a table in a quote or callout: its "> " markers
				 * come first */
				k = a;
				while (k < b && (text[k] == '>' || text[k] == ' ' || text[k] == '\t'))
				{
					k++;
				}
				for (; k < b; k++)
				{
					if (strchr ("|:- \t", text[k]) == NULL || text[k] == '\0')
					{
						return FALSE;
					}
				}
				return TRUE;
			case OBS_MD_MATH_INLINE:
				return b - a >= 3 && text[a] == '$' && text[b - 1] == '$' && no_newline (text, a, b);
			case OBS_MD_IMAGE:
				return b - a >= 4 && no_newline (text, a, b) &&
				       ((text[a] == '!' && text[a + 1] == '[' && (text[b - 1] == ')' || text[b - 1] == ']')) ||
				        (text[a] == '<' && text[b - 1] == '>'));
			case OBS_MD_CALLOUT_MARKER:
			{
				gsize e = b;

				while (e > a && (text[e - 1] == ' ' || text[e - 1] == '+' || text[e - 1] == '-'))
				{
					e--;
				}
				if (b - a < 4 || text[a] != '[' || text[a + 1] != '!' || text[e - 1] != ']' || e - a < 4)
				{
					return FALSE;
				}
				for (k = a + 2; k + 1 < e; k++)
				{
					if (!g_ascii_isalnum (text[k]) && text[k] != '-' && text[k] != '_')
					{
						return FALSE;
					}
				}
				return b - e <= 2;
			}
			default:
				return FALSE;
		}
	}
	switch (span->aux)
	{
		case MARKUP_DELIM:
			for (k = a; k < b; k++)
			{
				if (text[k] == '\0' || strchr ("#*_~`[]!<>=+-^: \t", text[k]) == NULL)
				{
					return FALSE;
				}
			}
			return TRUE;
		case MARKUP_LINK_TAIL:
			return b - a >= 2 && text[a] == ']' && (text[a + 1] == '(' || text[a + 1] == '[') &&
			       (text[b - 1] == ')' || text[b - 1] == ']') && no_newline (text, a, b);
		case MARKUP_FENCE:
			return b - a >= 3 && (text[a] == '`' || text[a] == '~') &&
			       text[a + 1] == text[a] && text[a + 2] == text[a] && no_newline (text, a, b);
		case MARKUP_WIKI_OPEN:
		{
			gsize o = (text[a] == '!') ? a + 1 : a;

			if (b - o < 2 || text[o] != '[' || text[o + 1] != '[' || !no_newline (text, a, b))
			{
				return FALSE;
			}
			if (b - o == 2)
			{
				return TRUE;
			}
			return text[b - 1] == '|' && g_strstr_len (text + o + 2, b - o - 2, "]]") == NULL;
		}
		case MARKUP_WIKI_CLOSE:
			return b - a == 2 && text[a] == ']' && text[a + 1] == ']';
		case MARKUP_HTML:
		{
			ObsHtmlTag tag;
			gsize tl;

			if (b - a < 3 || text[a] != '<' || text[b - 1] != '>' || !no_newline (text, a, b))
			{
				return FALSE;
			}
			tl = obs_html_parse_tag (text + a, b - a, &tag);
			obs_html_tag_clear (&tag);
			return tl == b - a;
		}
		case MARKUP_ESCAPE:
			return b - a == 1 && text[a] == '\\' && b < len && is_ascii_punct (text[b]);
		case MARKUP_HL_COLOR:
			return b - a == 6 && text[a] == '=' && text[a + 1] == '=' && hl_color_at (text, b, a + 2) != 0;
		default:
			return FALSE;
	}
}

gboolean
obs_md_live_span_is_markup_only (const ObsMdSpan *span,
                                 const gchar     *text,
                                 gsize            len)
{
	gsize a;
	gsize b;

	if (!span_bytes (span, text, len, &a, &b))
	{
		return FALSE;
	}
	return markup_only_bytes (span, text, len, a, b);
}
