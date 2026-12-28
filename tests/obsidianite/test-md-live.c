/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * T-MD-1: Markdown live-preview model (obs-md-live): spans for each
 * construct, hidden ranges are markup only, positions stay inside the text,
 * CRLF input, link policy, pathological input.
 * T-MD-3: the Obsidian extensions (frontmatter, math, wikilinks, embeds,
 * highlights, tags, comments, callouts, escapes), tables as blocks, HTML and
 * CSS (obs-md-html). No display needed.
 */

#include <glib.h>
#include <string.h>
#include "obs-md-live.h"

typedef struct
{
	ObsMdSpanKind kind;
	ObsMdSpanWhat what;
	const gchar *text;   /* expected source text of the span (single line) */
	guint line;
} Want;

static gchar *
span_text (const gchar *md, const ObsMdSpan *s)
{
	gchar **lines = g_strsplit (md, "\n", -1);
	gchar *r = NULL;

	if (s->start_line == s->end_line && s->start_line < g_strv_length (lines))
	{
		const gchar *l = lines[s->start_line];
		gsize len = strlen (l);

		if (len > 0 && l[len - 1] == '\r')
		{
			len--;
		}
		if (s->end_col <= len && s->start_col <= s->end_col)
		{
			r = g_strndup (l + s->start_col, s->end_col - s->start_col);
		}
	}
	g_strfreev (lines);
	return r;
}

static void
check_invariants (const gchar *md, gsize len, ObsMdLive *live)
{
	guint i;

	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *s = &g_array_index (live->spans, ObsMdSpan, i);

		g_assert_cmpuint (s->start_line, <, live->n_lines);
		g_assert_cmpuint (s->end_line, <, live->n_lines);
		g_assert_true (s->start_line < s->end_line ||
		               (s->start_line == s->end_line && s->start_col <= s->end_col));
		g_assert_cmpuint (s->reveal_first, <=, s->start_line);
		g_assert_cmpuint (s->reveal_last, >=, s->end_line);
		g_assert_cmpuint (s->what, <, OBS_MD_N_WHATS);
		if (s->kind != OBS_MD_SPAN_STYLE)
		{
			/* the safety property: only markup is ever hidden or drawn over */
			g_assert_true (obs_md_live_span_is_markup_only (s, md, len));
		}
		if (s->what == OBS_MD_LINK || s->what == OBS_MD_LINK_BLOCKED || s->what == OBS_MD_WIKILINK)
		{
			g_assert_cmpuint (s->aux, <, live->links->len);
		}
		if (s->kind == OBS_MD_SPAN_RENDER || s->what == OBS_MD_CODE_BLOCK || s->what == OBS_MD_CALLOUT ||
		    s->what == OBS_MD_CALLOUT_TITLE || s->what == OBS_MD_MATH_SOURCE)
		{
			g_assert_cmpuint (s->aux, <, live->blocks->len);
		}
		if (s->what == OBS_MD_HTML_STYLE || s->what == OBS_MD_PARAGRAPH)
		{
			g_assert_cmpuint (s->aux, <, live->styles->len);
		}
	}
	for (i = 0; i < live->blocks->len; i++)
	{
		const ObsMdBlock *b = g_ptr_array_index (live->blocks, i);

		if (b->type == OBS_MD_BLOCK_TABLE)
		{
			g_assert_cmpuint (b->cells->len, ==, b->n_rows * b->n_cols);
			g_assert_cmpuint (strlen (b->align), ==, b->n_cols);
		}
		if (b->type == OBS_MD_BLOCK_FRONTMATTER)
		{
			g_assert_cmpuint (b->cells->len, ==, 2 * b->n_rows);
			g_assert_cmpuint (strlen (b->align), ==, b->n_rows);
		}
	}
}

static ObsMdLive *
compute_checked (const gchar *md)
{
	gsize len = strlen (md);
	ObsMdLive *live = obs_md_live_compute (md, len);

	g_assert_nonnull (live);
	check_invariants (md, len, live);
	return live;
}

static gboolean
has (const gchar *md, ObsMdLive *live, const Want *w)
{
	guint i;

	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *s = &g_array_index (live->spans, ObsMdSpan, i);
		gchar *t;
		gboolean ok;

		if (s->kind != w->kind || s->what != w->what || s->start_line != w->line)
		{
			continue;
		}
		t = span_text (md, s);
		ok = g_strcmp0 (t, w->text) == 0;
		g_free (t);
		if (ok)
		{
			return TRUE;
		}
	}
	return FALSE;
}

static void
expect (const gchar *md, const Want *wants, gsize n)
{
	ObsMdLive *live = compute_checked (md);
	gsize i;

	for (i = 0; i < n; i++)
	{
		if (!has (md, live, &wants[i]))
		{
			g_error ("missing span %d/%d '%s' on line %u in:\n%s",
			         wants[i].kind, wants[i].what, wants[i].text, wants[i].line, md);
		}
	}
	obs_md_live_free (live);
}

#define H OBS_MD_SPAN_HIDE
#define S OBS_MD_SPAN_STYLE
#define M OBS_MD_SPAN_MARK
#define R OBS_MD_SPAN_RENDER

static void
test_inline (void)
{
	const gchar *md = "# Title **b** #\n"
	                  "Some *e* and **s** and ~~d~~ and `c` x.\n";
	const Want w[] = {
		{ S, OBS_MD_H1, "# Title **b** #", 0 },
		{ H, OBS_MD_MARKUP, "# ", 0 },
		{ H, OBS_MD_MARKUP, " #", 0 },
		{ S, OBS_MD_STRONG, "b", 0 },
		{ S, OBS_MD_EMPH, "e", 1 },
		{ H, OBS_MD_MARKUP, "*", 1 },
		{ S, OBS_MD_STRONG, "s", 1 },
		{ H, OBS_MD_MARKUP, "**", 1 },
		{ S, OBS_MD_STRIKE, "d", 1 },
		{ H, OBS_MD_MARKUP, "~~", 1 },
		{ S, OBS_MD_CODE, "c", 1 },
		{ H, OBS_MD_MARKUP, "`", 1 },
	};
	expect (md, w, G_N_ELEMENTS (w));
}

static void
test_links (void)
{
	const gchar *md = "Intro line of the paragraph.\n"
	                  "A [t](https://e.org \"x\") and [r](n/a.md) and <https://a.org> and www.b.org.\n"
	                  "![alt](i.png) and [bad](javascript:alert(1)) and [ref][r] and [r].\n"
	                  "\n"
	                  "[r]: https://ref.example\n";
	const Want w[] = {
		{ S, OBS_MD_LINK, "t", 1 },
		{ H, OBS_MD_MARKUP, "[", 1 },
		{ H, OBS_MD_MARKUP, "](https://e.org \"x\")", 1 },
		{ S, OBS_MD_LINK, "r", 1 },
		{ H, OBS_MD_MARKUP, "](n/a.md)", 1 },
		{ S, OBS_MD_LINK, "https://a.org", 1 },
		{ H, OBS_MD_MARKUP, "<", 1 },
		{ H, OBS_MD_MARKUP, ">", 1 },
		{ S, OBS_MD_LINK, "www.b.org", 1 },
		{ S, OBS_MD_IMAGE_ALT, "alt", 2 },
		{ H, OBS_MD_MARKUP, "![", 2 },
		{ S, OBS_MD_LINK_BLOCKED, "bad", 2 },
		{ S, OBS_MD_LINK, "ref", 2 },
		{ H, OBS_MD_MARKUP, "][r]", 2 },
		{ S, OBS_MD_LINK, "r", 2 },
	};
	ObsMdLive *live;
	guint i;
	gboolean blocked_seen = FALSE;

	expect (md, w, G_N_ELEMENTS (w));

	live = compute_checked (md);
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *s = &g_array_index (live->spans, ObsMdSpan, i);

		if (s->what == OBS_MD_LINK_BLOCKED)
		{
			g_assert_cmpstr (g_ptr_array_index (live->links, s->aux), ==, "javascript:alert(1)");
			blocked_seen = TRUE;
		}
	}
	g_assert_true (blocked_seen);
	obs_md_live_free (live);
}

static void
test_blocks (void)
{
	const gchar *md = "> quote\n"
	                  "> > nested\n"
	                  "\n"
	                  "- item\n"
	                  "- [ ] todo\n"
	                  "- [x] done\n"
	                  "1. first\n"
	                  "\n"
	                  "---\n"
	                  "\n"
	                  "```c\n"
	                  "int x;\n"
	                  "```\n"
	                  "\n"
	                  "| a | b |\n"
	                  "|---|---|\n"
	                  "| 1 | 2 |\n"
	                  "\n"
	                  "Setext\n"
	                  "======\n"
	                  "\n"
	                  "Foot[^1] <b>h</b>\n"
	                  "\n"
	                  "[^1]: note\n";
	const Want w[] = {
		{ S, OBS_MD_QUOTE, "> quote", 0 },
		{ H, OBS_MD_MARKUP, "> ", 0 },
		{ H, OBS_MD_MARKUP, "> ", 1 },
		{ M, OBS_MD_BULLET, "-", 3 },
		{ H, OBS_MD_MARKUP, "- ", 4 },
		{ M, OBS_MD_CHECKBOX, "[ ]", 4 },
		{ M, OBS_MD_CHECKBOX_DONE, "[x]", 5 },
		{ S, OBS_MD_TASK_DONE, "done", 5 },
		{ S, OBS_MD_LIST_NUMBER, "1.", 6 },
		{ M, OBS_MD_RULE, "---", 8 },
		{ S, OBS_MD_CODE_BLOCK, "int x;", 11 },
		{ H, OBS_MD_MARKUP, "```c", 10 },
		{ H, OBS_MD_MARKUP, "```", 12 },
		{ S, OBS_MD_TABLE_HEADER, "| a | b |", 14 },
		{ R, OBS_MD_TABLE_ROW, "| a | b |", 14 },
		{ R, OBS_MD_TABLE_DELIM, "|---|---|", 15 },
		{ R, OBS_MD_TABLE_ROW, "| 1 | 2 |", 16 },
		{ S, OBS_MD_MARKUP_DIM, "|", 15 },
		{ S, OBS_MD_H1, "Setext", 18 },
		{ H, OBS_MD_MARKUP, "======", 19 },
		{ S, OBS_MD_FOOTNOTE_REF, "1", 21 },
		{ H, OBS_MD_MARKUP, "^", 21 },
		{ S, OBS_MD_MARKUP_DIM, "[", 21 },
		{ H, OBS_MD_MARKUP, "<b>", 21 },
		{ S, OBS_MD_HTML_STYLE, "h", 21 },
		{ H, OBS_MD_MARKUP, "</b>", 21 },
		{ S, OBS_MD_FOOTNOTE_DEF, "1", 23 },
		{ H, OBS_MD_MARKUP, "[^", 23 },
		{ H, OBS_MD_MARKUP, "]:", 23 },
	};
	ObsMdLive *live;
	guint i;
	gboolean nested = FALSE;

	expect (md, w, G_N_ELEMENTS (w));

	/* the fence spans reveal the whole block; the nested quote is level 2 */
	live = compute_checked (md);
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *s = &g_array_index (live->spans, ObsMdSpan, i);

		if (s->kind == OBS_MD_SPAN_HIDE && s->start_line == 10)
		{
			g_assert_cmpuint (s->reveal_first, ==, 10);
			g_assert_cmpuint (s->reveal_last, ==, 12);
		}
		if (s->what == OBS_MD_QUOTE && s->start_line == 1 && s->aux == 2)
		{
			nested = TRUE;
		}
	}
	g_assert_true (nested);
	obs_md_live_free (live);
}

static void
test_task_markers (void)
{
	const gchar *md = "+ [ ] plus\n* [x] star\n- [X] dash\n";
	const Want w[] = {
		{ H, OBS_MD_MARKUP, "+ ", 0 },
		{ M, OBS_MD_CHECKBOX, "[ ]", 0 },
		{ H, OBS_MD_MARKUP, "* ", 1 },
		{ M, OBS_MD_CHECKBOX_DONE, "[x]", 1 },
		{ H, OBS_MD_MARKUP, "- ", 2 },
		{ M, OBS_MD_CHECKBOX_DONE, "[X]", 2 },
	};
	expect (md, w, G_N_ELEMENTS (w));
}

static void
test_crlf (void)
{
	const gchar *md = "# T\r\n**b** and `c`\r\n- i\r\n";
	ObsMdLive *live = compute_checked (md);
	guint i;
	guint hidden = 0;

	g_assert_cmpuint (live->n_lines, >=, 3);
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *s = &g_array_index (live->spans, ObsMdSpan, i);

		/* nothing reaches into the "\r" */
		if (s->start_line == 1 && s->kind == OBS_MD_SPAN_HIDE)
		{
			g_assert_cmpuint (s->end_col, <=, 13);
			hidden++;
		}
	}
	g_assert_cmpuint (hidden, ==, 4);
	obs_md_live_free (live);
}

static void
test_empty_and_plain (void)
{
	ObsMdLive *live = obs_md_live_compute ("", 0);

	g_assert_nonnull (live);
	g_assert_cmpuint (live->spans->len, ==, 0);
	obs_md_live_free (live);

	live = compute_checked ("just text\nand more\n");
	g_assert_cmpuint (live->spans->len, ==, 0);
	obs_md_live_free (live);
}

static void
test_pathological (void)
{
	GString *s = g_string_new (NULL);
	ObsMdLive *live;
	gint i;

	for (i = 0; i < 10000; i++)
	{
		g_string_append (s, "> ");
	}
	g_string_append (s, "x\n");
	for (i = 0; i < 10000; i++)
	{
		g_string_append (s, "*a ");
	}
	g_string_append (s, "\n");
	for (i = 0; i < 3000; i++)
	{
		g_string_append (s, "[");
	}
	g_string_append (s, "\n");
	for (i = 0; i < 2000; i++)
	{
		g_string_append_printf (s, "%*s- n\n", (i % 40) * 2, "");
	}
	live = compute_checked (s->str);
	obs_md_live_free (live);
	g_string_free (s, TRUE);
}

static void
test_random (void)
{
	static const gchar *atoms[] = {
		"#", "# ", "*", "**", "_", "~~", "`", "```", "\n", "\r\n", " ", "  ", "\t", "> ", "- ",
		"1. ", "[", "]", "(", ")", "<", ">", "!", "|", "---", "[ ]", "[x]", "a", "word",
		"https://x.org", "www.y.org", "[^1]", ":", "\\", "=", "\xc3\xa9", "\xe2\x80\x8b", "&amp;",
		"$", "$$", "==", "[[", "]]", "![[", "|", "%%", "#tag", "> [!note] ", "> [!tip]- ", "---\n",
		"<span style=\"color: red\">", "</span>", "<div align=\"center\">", "</div>", "<style>",
		"</style>", ".x { color: #f00 }", "<img src=\"a.png\">", "<br>", "<!-- c -->", "\\frac{a}{b}",
		"|:-:|", "tags: [a, b]\n", "key: value\n"
	};
	GRand *r = g_rand_new_with_seed (20261213);
	gint64 deadline = g_get_monotonic_time () + 3 * G_USEC_PER_SEC;
	guint runs = 0;

	while (g_get_monotonic_time () < deadline)
	{
		GString *s = g_string_new (NULL);
		gint n = g_rand_int_range (r, 1, 120);
		gint i;
		ObsMdLive *live;

		for (i = 0; i < n; i++)
		{
			g_string_append (s, atoms[g_rand_int_range (r, 0, G_N_ELEMENTS (atoms))]);
		}
		live = compute_checked (s->str);
		obs_md_live_free (live);
		g_string_free (s, TRUE);
		runs++;
	}
	g_test_message ("%u random documents", runs);
	g_assert_cmpuint (runs, >, 100);
	g_rand_free (r);
}

static void
test_obsidian (void)
{
	const gchar *md = "---\n"
	                  "title: \"Doc\"\n"
	                  "tags: [a, b]\n"
	                  "date: 2026-11-26\n"
	                  "---\n"
	                  "Hi ==mark== #tag [[Note|alias]] [[Plain]] %%c%% \\* $x^2$ end.\n"
	                  "\n"
	                  "$$\n"
	                  "\\frac{a}{b}\n"
	                  "$$\n"
	                  "\n"
	                  "> [!warning] Be careful\n"
	                  "> body\n"
	                  "\n"
	                  "![[pic.png|200]]\n"
	                  "Not $5 and $6 money; `$code$` here.\n";
	const Want w[] = {
		{ R, OBS_MD_FRONTMATTER_BLOCK, "---", 0 },
		{ R, OBS_MD_FRONTMATTER_BLOCK, "tags: [a, b]", 2 },
		{ S, OBS_MD_HIGHLIGHT, "mark", 5 },
		{ H, OBS_MD_MARKUP, "==", 5 },
		{ S, OBS_MD_TAG, "#tag", 5 },
		{ S, OBS_MD_WIKILINK, "alias", 5 },
		{ H, OBS_MD_MARKUP, "[[Note|", 5 },
		{ H, OBS_MD_MARKUP, "]]", 5 },
		{ S, OBS_MD_WIKILINK, "Plain", 5 },
		{ H, OBS_MD_MARKUP, "[[", 5 },
		{ S, OBS_MD_COMMENT, "%%c%%", 5 },
		{ H, OBS_MD_MARKUP, "\\", 5 },
		{ R, OBS_MD_MATH_INLINE, "$x^2$", 5 },
		{ S, OBS_MD_MATH_SOURCE, "$x^2$", 5 },
		{ R, OBS_MD_MATH_BLOCK, "$$", 7 },
		{ R, OBS_MD_MATH_BLOCK, "\\frac{a}{b}", 8 },
		{ R, OBS_MD_MATH_BLOCK, "$$", 9 },
		{ R, OBS_MD_CALLOUT_MARKER, "[!warning] ", 11 },
		{ S, OBS_MD_CALLOUT_TITLE, "Be careful", 11 },
		{ S, OBS_MD_CALLOUT, "> [!warning] Be careful", 11 },
		{ S, OBS_MD_CALLOUT, "> body", 12 },
		{ R, OBS_MD_IMAGE, "![[pic.png|200]]", 14 },
		{ S, OBS_MD_CODE, "$code$", 15 },
	};
	ObsMdLive *live;
	guint i;
	gboolean front = FALSE;
	gboolean money = FALSE;

	expect (md, w, G_N_ELEMENTS (w));
	live = compute_checked (md);
	for (i = 0; i < live->blocks->len; i++)
	{
		const ObsMdBlock *b = g_ptr_array_index (live->blocks, i);

		if (b->type == OBS_MD_BLOCK_FRONTMATTER)
		{
			g_assert_cmpuint (b->n_rows, ==, 3);
			g_assert_cmpstr (g_ptr_array_index (b->cells, 1), ==, "Doc");
			g_assert_cmpstr (g_ptr_array_index (b->cells, 3), ==, "a\x1f" "b");
			g_assert_cmpstr (b->align, ==, "tgd");
			front = TRUE;
		}
		if (b->type == OBS_MD_BLOCK_IMAGE)
		{
			g_assert_cmpstr (b->text, ==, "pic.png");
			g_assert_cmpuint (b->n_cols, ==, 200);
		}
		if (b->type == OBS_MD_BLOCK_CALLOUT)
		{
			g_assert_cmpstr (b->text, ==, "warning");
			g_assert_cmpstr (b->text2, ==, "Be careful");
		}
		if (b->type == OBS_MD_BLOCK_MATH_INLINE && strstr (b->text, "5") != NULL)
		{
			money = TRUE;   /* "$5 and $" is not a formula */
		}
	}
	g_assert_true (front);
	g_assert_false (money);
	for (i = 0; i < live->links->len; i++)
	{
		const gchar *u = g_ptr_array_index (live->links, i);

		g_assert_true (g_strcmp0 (u, "Note.md") == 0 || g_strcmp0 (u, "Plain.md") == 0);
	}
	/* nothing of the math is seen as Markdown */
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *s = &g_array_index (live->spans, ObsMdSpan, i);

		g_assert_false (s->what == OBS_MD_EMPH && s->start_line == 8);
	}
	obs_md_live_free (live);
}

static void
test_html_css (void)
{
	const gchar *md = "<style>\n"
	                  ".warn { color: #ff8800; font-weight: bold }\n"
	                  "h1 { color: rgb(0, 128, 0) }\n"
	                  "p { background: url(http://evil.example/x.png) }\n"
	                  "</style>\n"
	                  "\n"
	                  "A <span class=\"warn\">w</span> <span style=\"color: red; font-style: italic\">r</span> <script>x</script> <u>u</u>\n"
	                  "\n"
	                  "<div align=\"right\">Right</div>\n";
	const Want w[] = {
		{ R, OBS_MD_STYLESHEET, "<style>", 0 },
		{ R, OBS_MD_STYLESHEET, "</style>", 4 },
		{ S, OBS_MD_HTML_STYLE, "w", 6 },
		{ S, OBS_MD_HTML_STYLE, "r", 6 },
		{ H, OBS_MD_MARKUP, "<span class=\"warn\">", 6 },
		{ S, OBS_MD_HTML, "<script>", 6 },
		{ S, OBS_MD_HTML_STYLE, "u", 6 },
		{ S, OBS_MD_HTML_STYLE, "Right", 8 },
		{ S, OBS_MD_PARAGRAPH, "<div align=\"right\">Right</div>", 8 },
	};
	ObsMdLive *live;
	guint i;
	guint found = 0;

	expect (md, w, G_N_ELEMENTS (w));
	live = compute_checked (md);
	g_assert_nonnull (live->element_styles[OBS_MD_H1]);
	g_assert_cmphex (live->element_styles[OBS_MD_H1]->fg, ==, 0x008000ff);
	/* url() is never taken */
	g_assert_null (live->element_styles[OBS_MD_N_WHATS]);
	for (i = 0; i < live->styles->len; i++)
	{
		const ObsMdTextStyle *st = g_ptr_array_index (live->styles, i);

		if ((st->set & OBS_MD_STYLE_FG) && st->fg == 0xff8800ff && st->weight == 700)
		{
			found |= 1;   /* the class rule */
		}
		if ((st->set & OBS_MD_STYLE_FG) && st->fg == 0xff0000ff && st->italic)
		{
			found |= 2;   /* the style attribute */
		}
		if ((st->set & OBS_MD_STYLE_ALIGN) && st->align == 'r')
		{
			found |= 4;
		}
		if ((st->set & OBS_MD_STYLE_UNDERLINE) && st->underline)
		{
			found |= 8;
		}
	}
	g_assert_cmpuint (found, ==, 15);
	obs_md_live_free (live);
}

static void
test_css_parser (void)
{
	ObsMdTextStyle st = { 0 };
	guint32 c = 0;
	ObsCss *css = obs_css_new ();
	ObsHtmlTag tag;
	gsize n;

	g_assert_true (obs_css_parse_color ("#abc", &c));
	g_assert_cmphex (c, ==, 0xaabbccff);
	g_assert_true (obs_css_parse_color ("rgba(255, 0, 0, 0.5)", &c));
	g_assert_cmphex (c, ==, 0xff000080);
	g_assert_true (obs_css_parse_color ("hsl(120, 100%, 25%)", &c));
	g_assert_cmphex (c, ==, 0x008000ff);
	g_assert_true (obs_css_parse_color ("RebeccaPurple", &c));
	g_assert_false (obs_css_parse_color ("url(x)", &c));
	g_assert_false (obs_css_parse_color ("#12345", &c));

	{
		const gchar *decl = "font-size: 1.5em; text-decoration: underline line-through; "
		                    "font-family: Fira Code, monospace; color: expression(alert(1))";

		obs_css_parse_declarations (decl, strlen (decl), &st);
	}
	g_assert_true (st.set & OBS_MD_STYLE_SCALE);
	g_assert_cmpfloat_with_epsilon (st.scale, 1.5, 0.001);
	g_assert_true (st.underline && st.strike && st.mono);
	g_assert_false (st.set & OBS_MD_STYLE_FG);

	{
		const gchar *rules = "/* c */ @media print { h1 { color: red } } div .note > b.x, i { color: blue } "
		                     "a:hover { color: red }";

		obs_css_add (css, rules, strlen (rules));
	}
	g_assert_cmpuint (obs_css_get_n_rules (css), ==, 2);
	{
		const gchar *t = "<b class=\"x\" data-a='1' hidden> tail";

		n = obs_html_parse_tag (t, strlen (t), &tag);
		g_assert_cmpuint (n, ==, strlen (t) - 5);
	}
	g_assert_cmpstr (tag.name, ==, "b");
	g_assert_cmpstr (obs_html_tag_get_attr (&tag, "data-a"), ==, "1");
	memset (&st, 0, sizeof st);
	obs_html_tag_style (&tag, css, &st);
	g_assert_cmphex (st.fg, ==, 0x0000ffff);
	g_assert_cmpuint (st.weight, ==, 700);
	obs_html_tag_clear (&tag);
	g_assert_cmpuint (obs_html_parse_tag ("<b", 2, &tag), ==, 0);
	g_assert_cmpuint (obs_html_parse_tag ("<1>", 3, &tag), ==, 0);
	g_assert_cmpuint (obs_html_parse_tag ("<!-- x -->", 10, &tag), ==, 10);
	g_assert_true (tag.comment);
	obs_html_tag_clear (&tag);
	obs_css_free (css);
}

static void
test_table_block (void)
{
	const gchar *md = "| L | **C** | R |\n"
	                  "|:--|:-:|--:|\n"
	                  "| `x` | $y$ | [l](u) \\| p |\n"
	                  "| <b>&</b> |\n";
	ObsMdLive *live = compute_checked (md);
	const ObsMdBlock *b = NULL;
	guint i;

	for (i = 0; i < live->blocks->len; i++)
	{
		if (((ObsMdBlock *) g_ptr_array_index (live->blocks, i))->type == OBS_MD_BLOCK_TABLE)
		{
			b = g_ptr_array_index (live->blocks, i);
		}
	}
	g_assert_nonnull (b);
	g_assert_cmpuint (b->n_rows, ==, 3);
	g_assert_cmpuint (b->n_cols, ==, 3);
	g_assert_cmpstr (b->align, ==, "lcr");
	g_assert_cmpstr (g_ptr_array_index (b->cells, 1), ==, "<span weight=\"bold\" foreground=\"@strong\">C</span>");
	g_assert_nonnull (strstr (g_ptr_array_index (b->cells, 3), "@codebg"));
	/* an escaped pipe stays in its cell */
	g_assert_nonnull (strstr (g_ptr_array_index (b->cells, 5), "| p"));
	g_assert_cmpstr (g_ptr_array_index (b->cells, 6), ==, "&amp;");
	g_assert_cmpstr (g_ptr_array_index (b->cells, 8), ==, "");
	/* no formula inside a table line: the table draws it */
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *s = &g_array_index (live->spans, ObsMdSpan, i);

		g_assert_false (s->kind == OBS_MD_SPAN_RENDER && s->what == OBS_MD_MATH_INLINE);
	}
	obs_md_live_free (live);
}

static void
test_inline_markup (void)
{
	static const gchar *inputs[] = {
		"**b** *i* `c` ~~s~~ ==m== [[n|a]] [t](u) ![i](p) $x<y$ #tag <br> a&b <x",
		"***", "`", "[[", "$", "**unclosed", "\\*esc\\*", "\xc3\xa9\xff\xfe", "<b>x</b>",
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (inputs); i++)
	{
		gchar *m = obs_md_inline_to_markup (inputs[i], strlen (inputs[i]));
		gchar *wrapped = g_strconcat ("<markup>", m, "</markup>", NULL);
		GMarkupParser parser = { 0 };
		GMarkupParseContext *ctx = g_markup_parse_context_new (&parser, 0, NULL, NULL);
		GError *error = NULL;

		/* well-formed markup, whatever the input */
		g_assert_true (g_markup_parse_context_parse (ctx, wrapped, -1, &error));
		g_assert_true (g_markup_parse_context_end_parse (ctx, &error));
		g_assert_no_error (error);
		g_markup_parse_context_free (ctx);
		g_free (wrapped);
		g_free (m);
	}
}

/* 1.2.0: Obsidian's rendering of markers being typed, brackets, footnotes,
 * links revealed per element, emphasis across lines */
static void
test_obsidian_1_2 (void)
{
	const gchar *md = "1.\n"                       /* 0: no space yet */
	                  "\n"
	                  "-\n"                        /* 2 */
	                  "\n"
	                  "- [ ]\n"                    /* 4: a bullet, no box yet */
	                  "\n"
	                  "- [ ] open\n"               /* 6 */
	                  "\n"
	                  "[Other] [Test]\n"           /* 8: "[Test]" is a link (defined below) */
	                  "\n"
	                  "[Test]: https://x.org\n"    /* 10: a definition */
	                  "\n"
	                  "See [site](https://x.org) and [[Note]].\n"   /* 12 */
	                  "\n"
	                  "**bold that starts here\n"  /* 14 */
	                  "and ends here**\n";
	static const Want w[] = {
		{ M, OBS_MD_BULLET, "-", 4 },
		{ M, OBS_MD_CHECKBOX, "[ ]", 6 },
		{ S, OBS_MD_REF_TEXT, "Other", 8 },
		{ S, OBS_MD_MARKUP_DIM, "[", 8 },
		{ S, OBS_MD_LINK, "Test", 8 },
		{ S, OBS_MD_REF_LABEL, "Test", 10 },
		{ H, OBS_MD_MARKUP, "]:", 10 },
		{ S, OBS_MD_REF_URL, "https://x.org", 10 },
		{ S, OBS_MD_LINK, "site", 12 },
		{ S, OBS_MD_WIKILINK, "Note", 12 },
		{ H, OBS_MD_MARKUP, "**", 14 },
		{ H, OBS_MD_MARKUP, "**", 15 },
	};
	ObsMdLive *live;
	guint i;
	guint elements = 0;
	gboolean strong = FALSE;

	expect (md, w, G_N_ELEMENTS (w));
	live = compute_checked (md);
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *sp = &g_array_index (live->spans, ObsMdSpan, i);

		/* nothing rendered for "1." and "-" without a space, no box on 4 */
		g_assert_false (sp->start_line == 0 && sp->what == OBS_MD_LIST_NUMBER);
		g_assert_false (sp->start_line == 2 && sp->what == OBS_MD_BULLET);
		g_assert_false (sp->start_line == 4 && sp->what == OBS_MD_CHECKBOX);
		if (sp->what == OBS_MD_STRONG && sp->start_line == 14 && sp->start_col == 2 &&
		    sp->end_line == 15 && sp->end_col == 13)
		{
			strong = TRUE;
		}
		/* the link and wikilink markup is revealed by the element */
		if (sp->start_line == 12 && sp->kind == OBS_MD_SPAN_HIDE)
		{
			g_assert_true ((sp->aux2 & OBS_MD_ELEMENT_REVEAL) != 0);
			elements++;
		}
		/* the definition's "[" and "]:" are revealed by the element */
		if (sp->start_line == 10 && sp->kind == OBS_MD_SPAN_HIDE)
		{
			g_assert_true ((sp->aux2 & OBS_MD_ELEMENT_REVEAL) != 0);
		}
		/* plain brackets keep no hidden part */
		g_assert_false (sp->start_line == 8 && sp->kind == OBS_MD_SPAN_HIDE && sp->start_col < 7);
	}
	g_assert_cmpuint (elements, ==, 4);
	g_assert_true (strong);
	obs_md_live_free (live);

	/* inlines in lazy continuation lines and lines indented more (cmark
	 * gives their columns as if the line started like the first one) */
	{
		const gchar *md2 = "- c\n"
		                   "**bold** x *em* [l](u)\n"      /* 1: lazy */
		                   "\n"
		                   "> a\n"
		                   "**b**\n"                      /* 4: lazy in a quote */
		                   "\n"
		                   "> - c\n"
		                   "> **q**\n"                    /* 7 */
		                   "\n"
		                   "- c\n"
		                   "     **far**\n"               /* 10: indented more */
		                   "\n"
		                   "1. c\n"
		                   "**multi\n"                    /* 13 */
		                   "line** end\n";
		static const Want w2[] = {
			{ S, OBS_MD_STRONG, "bold", 1 },
			{ H, OBS_MD_MARKUP, "**", 1 },
			{ S, OBS_MD_EMPH, "em", 1 },
			{ S, OBS_MD_LINK, "l", 1 },
			{ S, OBS_MD_STRONG, "b", 4 },
			{ S, OBS_MD_STRONG, "q", 7 },
			{ S, OBS_MD_STRONG, "far", 10 },
			{ H, OBS_MD_MARKUP, "**", 13 },
			{ H, OBS_MD_MARKUP, "**", 14 },
		};

		expect (md2, w2, G_N_ELEMENTS (w2));
	}

	/* 1.2.1: "[LABEL]: text" (no definition: a paragraph) as Obsidian:
	 * the label as a link, "[" and "]:" hidden, the rest plain text with
	 * its own formatting, no URL style */
	{
		const gchar *md3 = "[BUG/ISSUE]: Automatic test of `EuroMoE i1` is *faster*.\n"
		                   "\n"
		                   "[IMPROVE]: make it higher\n";
		static const Want w3[] = {
			{ S, OBS_MD_REF_LABEL, "BUG/ISSUE", 0 },
			{ H, OBS_MD_MARKUP, "[", 0 },
			{ H, OBS_MD_MARKUP, "]:", 0 },
			{ S, OBS_MD_CODE, "EuroMoE i1", 0 },
			{ S, OBS_MD_EMPH, "faster", 0 },
			{ S, OBS_MD_REF_LABEL, "IMPROVE", 2 },
			{ H, OBS_MD_MARKUP, "]:", 2 },
		};
		ObsMdLive *l3;
		guint k;

		expect (md3, w3, G_N_ELEMENTS (w3));
		l3 = compute_checked (md3);
		for (k = 0; k < l3->spans->len; k++)
		{
			const ObsMdSpan *sp = &g_array_index (l3->spans, ObsMdSpan, k);

			g_assert_cmpint (sp->what, !=, OBS_MD_REF_URL);
		}
		obs_md_live_free (l3);
	}
}

/* 1.3.0: inline syntax over two lines of a paragraph, as in Obsidian:
 * cmark-gfm's positions of multi-line strikethrough and links are wrong,
 * ==highlight== and %%comments%% are found by the scanner */
static void
test_multiline_1_3 (void)
{
	const gchar *md = "A ==highlight that\n"        /* 0 */
	                  "spans lines== here.\n"
	                  "\n"
	                  "A %%comment that\n"          /* 3 */
	                  "spans lines%% here.\n"
	                  "\n"
	                  "A ~~strike that\n"           /* 6 */
	                  "spans~~ here.\n"
	                  "\n"
	                  "A [link that\n"              /* 9 */
	                  "spans](https://x.org) here.\n"
	                  "\n"
	                  "Not ==closed\n"              /* 12 */
	                  "\n"
	                  "x== after a blank line.\n";  /* 14 */
	ObsMdLive *live = compute_checked (md);
	gboolean hl = FALSE;
	gboolean comment = FALSE;
	gboolean strike = FALSE;
	gboolean link = FALSE;
	guint hides_7 = 0;
	guint i;

	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *sp = &g_array_index (live->spans, ObsMdSpan, i);

		if (sp->what == OBS_MD_HIGHLIGHT)
		{
			g_assert_true (sp->start_line == 0 && sp->start_col == 4 && sp->end_line == 1 && sp->end_col == 11);
			hl = TRUE;
		}
		comment = comment || (sp->what == OBS_MD_COMMENT && sp->start_line == 3 && sp->start_col == 2 &&
		                      sp->end_line == 4 && sp->end_col == 13);
		strike = strike || (sp->what == OBS_MD_STRIKE && sp->start_line == 6 && sp->start_col == 4 &&
		                    sp->end_line == 7 && sp->end_col == 5);
		link = link || (sp->what == OBS_MD_LINK && sp->start_line == 9 && sp->start_col == 3 &&
		                sp->end_line == 10 && sp->end_col == 5);
		if (sp->kind == OBS_MD_SPAN_HIDE && sp->start_line == 7 && sp->start_col == 5 && sp->end_col == 7)
		{
			hides_7++;
		}
	}
	g_assert_true (hl);
	g_assert_true (comment);
	g_assert_true (strike);
	g_assert_true (link);
	g_assert_cmpuint (hides_7, ==, 1);
	obs_md_live_free (live);

	/* "***x***": cmark-gfm gives the inner node the outer one's place;
	 * every star is hidden, the text is bold and italic */
	{
		const gchar *md2 = "B ***one*** x\n";
		gboolean hidden[16] = { FALSE };
		gboolean strong_ok = FALSE;
		guint k;

		live = compute_checked (md2);
		for (i = 0; i < live->spans->len; i++)
		{
			const ObsMdSpan *sp = &g_array_index (live->spans, ObsMdSpan, i);

			if (sp->kind == OBS_MD_SPAN_HIDE)
			{
				for (k = sp->start_col; k < sp->end_col && k < 16; k++)
				{
					hidden[k] = TRUE;
				}
			}
			strong_ok = strong_ok || (sp->what == OBS_MD_STRONG && sp->kind == OBS_MD_SPAN_STYLE &&
			                          sp->start_col == 5 && sp->end_col == 8);
		}
		for (k = 2; k <= 10; k++)
		{
			g_assert_true (hidden[k] == (k < 5 || k >= 8));
		}
		g_assert_true (strong_ok);
		obs_md_live_free (live);
	}
	/* Obsidian: ~~two~~ tildes strike through, ~one~ is text */
	{
		gboolean one = FALSE;
		gboolean two = FALSE;

		live = compute_checked ("One ~tilde~ two ~~tildes~~.\n");
		for (i = 0; i < live->spans->len; i++)
		{
			const ObsMdSpan *sp = &g_array_index (live->spans, ObsMdSpan, i);

			one = one || (sp->what == OBS_MD_STRIKE && sp->start_col < 12);
			two = two || (sp->what == OBS_MD_STRIKE && sp->start_col == 18);
		}
		g_assert_false (one);
		g_assert_true (two);
		obs_md_live_free (live);
	}
	/* Obsidian's highlight colors: "==🔴" hidden, the highlight red (1) */
	{
		gboolean style = FALSE;
		gboolean hide = FALSE;

		live = compute_checked ("A ==\xf0\x9f\x94\xb4Important== x\n");
		for (i = 0; i < live->spans->len; i++)
		{
			const ObsMdSpan *sp = &g_array_index (live->spans, ObsMdSpan, i);

			style = style || (sp->what == OBS_MD_HIGHLIGHT && sp->start_col == 8 && sp->end_col == 17 && sp->aux == 1);
			hide = hide || (sp->kind == OBS_MD_SPAN_HIDE && sp->start_col == 2 && sp->end_col == 8);
		}
		g_assert_true (style);
		g_assert_true (hide);
		obs_md_live_free (live);
	}
}

/* T-SEC-5 (1.1.0) findings: linear time on lines with thousands of inline
 * nodes, very dense lines and very large tables stay source */
static void
test_limits_1_1 (void)
{
	GString *s = g_string_new ("# Title\n\n");
	ObsMdLive *live;
	gint64 t0;
	guint i;
	guint dense_line = 2;
	gboolean heading = FALSE;

	for (i = 0; i < 5000; i++)
	{
		g_string_append_printf (s, "<span class=\"c%u\">s</span>", i);
	}
	g_string_append (s, "\n\n|");
	for (i = 0; i < 100; i++)
	{
		g_string_append (s, " h |");
	}
	g_string_append (s, "\n|");
	for (i = 0; i < 100; i++)
	{
		g_string_append (s, "---|");
	}
	g_string_append_c (s, '\n');
	for (i = 0; i < 200; i++)
	{
		guint k;

		g_string_append_c (s, '|');
		for (k = 0; k < 100; k++)
		{
			g_string_append (s, " c |");
		}
		g_string_append_c (s, '\n');
	}
	t0 = g_get_monotonic_time ();
	live = compute_checked (s->str);
	/* was 4 s (a scan of the whole line per inline node) */
	g_assert_cmpint (g_get_monotonic_time () - t0, <, 2 * G_USEC_PER_SEC);
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *sp = &g_array_index (live->spans, ObsMdSpan, i);

		/* the dense line keeps no inline span */
		g_assert_false (sp->start_line == dense_line && sp->kind != OBS_MD_SPAN_STYLE);
		g_assert_false (sp->start_line == dense_line && sp->what == OBS_MD_HTML_STYLE);
		heading = heading || sp->what == OBS_MD_H1;
		/* 100 × 201 cells: more than OBS_MD_TABLE_MAX_COLS, no grid */
		g_assert_false (sp->what == OBS_MD_TABLE_ROW || sp->what == OBS_MD_TABLE_DELIM);
	}
	g_assert_true (heading);
	for (i = 0; i < live->blocks->len; i++)
	{
		g_assert_cmpint (((ObsMdBlock *) g_ptr_array_index (live->blocks, i))->type, !=, OBS_MD_BLOCK_TABLE);
	}
	obs_md_live_free (live);

	/* a table just under the limits is still a grid */
	g_string_assign (s, "| a | b |\n|---|---|\n");
	for (i = 0; i < 4000; i++)
	{
		g_string_append (s, "| x | y |\n");
	}
	live = compute_checked (s->str);
	g_assert_cmpuint (live->blocks->len, ==, 1);
	g_assert_cmpint (((ObsMdBlock *) g_ptr_array_index (live->blocks, 0))->type, ==, OBS_MD_BLOCK_TABLE);
	obs_md_live_free (live);
	g_string_free (s, TRUE);
}

/* 1.5.0 edge cases: partly used delimiter runs, inline footnotes,
 * Obsidian's alternative task states, block identifiers, e-mail autolinks */
/* 1.6.0 (D-MD-31): tables in quotes are grids (rows found from the
 * delimiter row, cells without the "> " markers); in callouts they stay
 * source; a paragraph line before a quoted table is not its header */
static void
test_quoted_tables_1_6 (void)
{
	const gchar *md = "> | a | b |\n"
	                  "> |---|---|\n"
	                  "> | 1 | 2 |\n"
	                  "\n"
	                  "> lead\n"
	                  "> | x | y |\n"
	                  "> | - | - |\n"
	                  "> | 3 | 4 |\n"
	                  "\n"
	                  "> [!note] Title\n"
	                  "> | p | q |\n"
	                  "> | - | - |\n"
	                  "> | 5 | 6 |\n";
	const Want w[] = {
		{ R, OBS_MD_TABLE_ROW, "> | a | b |", 0 },
		{ R, OBS_MD_TABLE_DELIM, "> |---|---|", 1 },
		{ R, OBS_MD_TABLE_ROW, "> | 1 | 2 |", 2 },
		{ S, OBS_MD_TABLE_HEADER, "| a | b |", 0 },
		{ R, OBS_MD_TABLE_ROW, "> | x | y |", 5 },
		{ R, OBS_MD_TABLE_DELIM, "> | - | - |", 6 },
		{ S, OBS_MD_TABLE_HEADER, "| x | y |", 5 },
	};
	ObsMdLive *live;
	guint i;
	guint tables = 0;

	expect (md, w, G_N_ELEMENTS (w));
	live = compute_checked (md);
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *sp = &g_array_index (live->spans, ObsMdSpan, i);

		/* the lead line and the callout keep no grid */
		g_assert_false (sp->kind == OBS_MD_SPAN_RENDER && sp->what == OBS_MD_TABLE_ROW &&
		                (sp->start_line == 4 || sp->start_line >= 9));
		g_assert_false (sp->what == OBS_MD_TABLE_HEADER && sp->start_line == 4);
	}
	for (i = 0; i < live->blocks->len; i++)
	{
		ObsMdBlock *b = g_ptr_array_index (live->blocks, i);

		if (b->type == OBS_MD_BLOCK_TABLE)
		{
			/* cells without the quote markers */
			g_assert_cmpuint (b->n_cols, ==, 2);
			g_assert_true (strstr (g_ptr_array_index (b->cells, 0), ">") == NULL);
			g_assert_true (strstr (g_ptr_array_index (b->cells, 0), "a") != NULL ||
			               strstr (g_ptr_array_index (b->cells, 0), "x") != NULL);
			tables++;
		}
	}
	g_assert_cmpuint (tables, ==, 2);
	obs_md_live_free (live);
}

static void
test_edge_1_5 (void)
{
	const gchar *md = "**bold* end\n"
	                  "Note^[inline text] end.\n"
	                  "\n"
	                  "- [-] cancelled\n"
	                  "- [/] half\n"
	                  "1. [>] moved\n"
	                  "\n"
	                  "Paragraph ^blk-1\n"
	                  "\n"
	                  "Mail a@b.org and a@b.org.\n";
	const Want w[] = {
		{ S, OBS_MD_EMPH, "bold", 0 },
		{ H, OBS_MD_MARKUP, "*", 0 },
		{ H, OBS_MD_MARKUP, "^", 1 },
		{ S, OBS_MD_FOOTNOTE_REF, "inline text", 1 },
		{ M, OBS_MD_CHECKBOX_DONE, "[-]", 3 },
		{ S, OBS_MD_TASK_DONE, "cancelled", 3 },
		{ M, OBS_MD_CHECKBOX_DONE, "[/]", 4 },
		{ M, OBS_MD_CHECKBOX_DONE, "[>]", 5 },
		{ S, OBS_MD_MARKUP_DIM, "^blk-1", 7 },
		{ S, OBS_MD_LINK, "a@b.org", 9 },
	};
	ObsMdLive *live;
	guint i;
	guint links = 0;
	guint hidden_first = 0;

	expect (md, w, G_N_ELEMENTS (w));
	live = compute_checked (md);
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *sp = &g_array_index (live->spans, ObsMdSpan, i);

		links += sp->what == OBS_MD_LINK && sp->start_line == 9;
		/* the literal "*" of "**bold*" (column 0) stays visible */
		hidden_first += sp->kind == OBS_MD_SPAN_HIDE && sp->start_line == 0 && sp->start_col == 0;
	}
	g_assert_cmpuint (links, ==, 2);
	g_assert_cmpuint (hidden_first, ==, 0);
	obs_md_live_free (live);

	/* no block id inside a paragraph, no task box for a link */
	live = compute_checked ("a ^x\nb\n\n- [a](b) c\n");
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *sp = &g_array_index (live->spans, ObsMdSpan, i);

		g_assert_true (sp->what != OBS_MD_MARKUP_DIM || sp->start_line != 0);
		g_assert_true (sp->what != OBS_MD_CHECKBOX && sp->what != OBS_MD_CHECKBOX_DONE);
	}
	obs_md_live_free (live);
}

int
main (int argc, char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/md-live/inline", test_inline);
	g_test_add_func ("/md-live/links", test_links);
	g_test_add_func ("/md-live/blocks", test_blocks);
	g_test_add_func ("/md-live/task-markers", test_task_markers);
	g_test_add_func ("/md-live/crlf", test_crlf);
	g_test_add_func ("/md-live/empty-and-plain", test_empty_and_plain);
	g_test_add_func ("/md-live/pathological", test_pathological);
	g_test_add_func ("/md-live/random", test_random);
	g_test_add_func ("/md-live/obsidian", test_obsidian);
	g_test_add_func ("/md-live/html-css", test_html_css);
	g_test_add_func ("/md-live/css-parser", test_css_parser);
	g_test_add_func ("/md-live/table-block", test_table_block);
	g_test_add_func ("/md-live/inline-markup", test_inline_markup);
	g_test_add_func ("/md-live/limits-1.1", test_limits_1_1);
	g_test_add_func ("/md-live/obsidian-1.2", test_obsidian_1_2);
	g_test_add_func ("/md-live/multiline-1.3", test_multiline_1_3);
	g_test_add_func ("/md-live/edge-1.5", test_edge_1_5);
	g_test_add_func ("/md-live/quoted-tables-1.6", test_quoted_tables_1_6);
	return g_test_run ();
}
