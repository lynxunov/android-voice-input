/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * HTML tags and CSS for the Markdown live preview. See obs-md-html.h.
 */

#include "obs-md-html.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>

#define MAX_ATTRS      32
#define MAX_RULES      512
#define MAX_CSS_BYTES  (256 * 1024)

/* ----------------------------------------------------------------- tags --- */

/* atoi without undefined behaviour on overflow */
static gint64
safe_int (const gchar *s)
{
	return CLAMP (g_ascii_strtoll (s, NULL, 10), -1000000, 1000000);
}

static gboolean
is_name_char (gchar c)
{
	return g_ascii_isalnum (c) || c == '-' || c == '_' || c == ':' || c == '.';
}

void
obs_html_tag_clear (ObsHtmlTag *tag)
{
	g_clear_pointer (&tag->name, g_free);
	g_clear_pointer (&tag->attrs, g_ptr_array_unref);
	tag->closing = FALSE;
	tag->self_closing = FALSE;
	tag->comment = FALSE;
}

gsize
obs_html_parse_tag (const gchar *s,
                    gsize        len,
                    ObsHtmlTag  *tag)
{
	gsize i = 1;
	gsize start;

	memset (tag, 0, sizeof *tag);
	if (len < 3 || s[0] != '<')
	{
		return 0;
	}
	if (len >= 4 && strncmp (s, "<!--", 4) == 0)
	{
		const gchar *end = g_strstr_len (s + 4, len - 4, "-->");

		if (end == NULL)
		{
			return 0;
		}
		tag->comment = TRUE;
		tag->name = g_strdup ("!--");
		return (end + 3) - s;
	}
	if (s[i] == '/')
	{
		tag->closing = TRUE;
		i++;
	}
	if (i >= len || !g_ascii_isalpha (s[i]))
	{
		return 0;
	}
	start = i;
	while (i < len && is_name_char (s[i]))
	{
		i++;
	}
	tag->name = g_ascii_strdown (s + start, i - start);
	tag->attrs = g_ptr_array_new_with_free_func (g_free);

	while (i < len)
	{
		gsize ns;
		gchar *aname;
		gchar *aval = NULL;

		while (i < len && g_ascii_isspace (s[i]))
		{
			i++;
		}
		if (i >= len)
		{
			break;
		}
		if (s[i] == '>')
		{
			return i + 1;
		}
		if (s[i] == '/' && i + 1 < len && s[i + 1] == '>')
		{
			tag->self_closing = TRUE;
			return i + 2;
		}
		if (tag->closing || !is_name_char (s[i]))
		{
			break;
		}
		ns = i;
		while (i < len && is_name_char (s[i]))
		{
			i++;
		}
		aname = g_ascii_strdown (s + ns, i - ns);
		while (i < len && g_ascii_isspace (s[i]))
		{
			i++;
		}
		if (i < len && s[i] == '=')
		{
			i++;
			while (i < len && g_ascii_isspace (s[i]))
			{
				i++;
			}
			if (i < len && (s[i] == '"' || s[i] == '\''))
			{
				gchar q = s[i++];
				gsize vs = i;

				while (i < len && s[i] != q)
				{
					i++;
				}
				if (i >= len)
				{
					g_free (aname);
					break;
				}
				aval = g_strndup (s + vs, i - vs);
				i++;
			}
			else
			{
				gsize vs = i;

				while (i < len && !g_ascii_isspace (s[i]) && s[i] != '>' && s[i] != '"' && s[i] != '\'')
				{
					i++;
				}
				aval = g_strndup (s + vs, i - vs);
			}
		}
		if (tag->attrs->len < MAX_ATTRS * 2)
		{
			g_ptr_array_add (tag->attrs, aname);
			g_ptr_array_add (tag->attrs, aval != NULL ? aval : g_strdup (""));
		}
		else
		{
			g_free (aname);
			g_free (aval);
		}
	}
	obs_html_tag_clear (tag);
	return 0;
}

const gchar *
obs_html_tag_get_attr (const ObsHtmlTag *tag,
                       const gchar      *name)
{
	guint i;

	if (tag->attrs == NULL)
	{
		return NULL;
	}
	for (i = 0; i + 1 < tag->attrs->len; i += 2)
	{
		if (strcmp (g_ptr_array_index (tag->attrs, i), name) == 0)
		{
			return g_ptr_array_index (tag->attrs, i + 1);
		}
	}
	return NULL;
}

ObsHtmlKind
obs_html_kind (const gchar *name)
{
	static const gchar *inl[] = {
		"b", "strong", "i", "em", "u", "ins", "s", "strike", "del", "mark", "code", "kbd",
		"tt", "samp", "sub", "sup", "small", "big", "span", "font", "a", "abbr", "cite",
		"q", "var", "dfn", "label", "time", "bdi", "bdo", NULL
	};
	static const gchar *blk[] = {
		"div", "p", "center", "h1", "h2", "h3", "h4", "h5", "h6", "details", "summary",
		"blockquote", "section", "article", "aside", "header", "footer", "figure",
		"figcaption", "ul", "ol", "li", "dl", "dt", "dd", "pre", "table", "thead", "tbody",
		"tr", "td", "th", "nav", "main", "address", NULL
	};
	guint i;

	if (name == NULL)
	{
		return OBS_HTML_UNKNOWN;
	}
	for (i = 0; inl[i] != NULL; i++)
	{
		if (strcmp (inl[i], name) == 0)
		{
			return OBS_HTML_INLINE;
		}
	}
	for (i = 0; blk[i] != NULL; i++)
	{
		if (strcmp (blk[i], name) == 0)
		{
			return OBS_HTML_BLOCK;
		}
	}
	if (strcmp (name, "br") == 0 || strcmp (name, "wbr") == 0 || strcmp (name, "hr") == 0)
	{
		return OBS_HTML_VOID;
	}
	if (strcmp (name, "img") == 0)
	{
		return OBS_HTML_IMAGE;
	}
	if (strcmp (name, "style") == 0)
	{
		return OBS_HTML_STYLE;
	}
	return OBS_HTML_UNKNOWN;
}

/* ---------------------------------------------------------------- color --- */

static const struct
{
	const gchar *name;
	guint32 rgb;
} css_names[] = {
	{ "black", 0x000000 }, { "silver", 0xc0c0c0 }, { "gray", 0x808080 }, { "grey", 0x808080 },
	{ "white", 0xffffff }, { "maroon", 0x800000 }, { "red", 0xff0000 }, { "purple", 0x800080 },
	{ "fuchsia", 0xff00ff }, { "magenta", 0xff00ff }, { "green", 0x008000 }, { "lime", 0x00ff00 },
	{ "olive", 0x808000 }, { "yellow", 0xffff00 }, { "navy", 0x000080 }, { "blue", 0x0000ff },
	{ "teal", 0x008080 }, { "aqua", 0x00ffff }, { "cyan", 0x00ffff }, { "orange", 0xffa500 },
	{ "pink", 0xffc0cb }, { "hotpink", 0xff69b4 }, { "deeppink", 0xff1493 }, { "gold", 0xffd700 },
	{ "coral", 0xff7f50 }, { "tomato", 0xff6347 }, { "salmon", 0xfa8072 }, { "crimson", 0xdc143c },
	{ "violet", 0xee82ee }, { "orchid", 0xda70d6 }, { "plum", 0xdda0dd }, { "indigo", 0x4b0082 },
	{ "turquoise", 0x40e0d0 }, { "skyblue", 0x87ceeb }, { "steelblue", 0x4682b4 },
	{ "royalblue", 0x4169e1 }, { "dodgerblue", 0x1e90ff }, { "deepskyblue", 0x00bfff },
	{ "lightblue", 0xadd8e6 }, { "lightgreen", 0x90ee90 }, { "limegreen", 0x32cd32 },
	{ "seagreen", 0x2e8b57 }, { "forestgreen", 0x228b22 }, { "darkgreen", 0x006400 },
	{ "khaki", 0xf0e68c }, { "chocolate", 0xd2691e }, { "brown", 0xa52a2a }, { "tan", 0xd2b48c },
	{ "beige", 0xf5f5dc }, { "ivory", 0xfffff0 }, { "lavender", 0xe6e6fa }, { "darkred", 0x8b0000 },
	{ "darkorange", 0xff8c00 }, { "darkviolet", 0x9400d3 }, { "darkblue", 0x00008b },
	{ "darkcyan", 0x008b8b }, { "darkgray", 0xa9a9a9 }, { "darkgrey", 0xa9a9a9 },
	{ "lightgray", 0xd3d3d3 }, { "lightgrey", 0xd3d3d3 }, { "dimgray", 0x696969 },
	{ "slategray", 0x708090 }, { "rebeccapurple", 0x663399 }, { "mediumpurple", 0x9370db },
	{ "goldenrod", 0xdaa520 }, { "firebrick", 0xb22222 }, { "aquamarine", 0x7fffd4 },
};

static gboolean
parse_num (const gchar **p,
           gdouble      *v,
           gboolean     *percent)
{
	gchar *end = NULL;

	while (g_ascii_isspace (**p))
	{
		(*p)++;
	}
	*v = g_ascii_strtod (*p, &end);
	if (end == *p || !isfinite (*v))
	{
		return FALSE;
	}
	*p = end;
	*percent = FALSE;
	if (**p == '%')
	{
		*percent = TRUE;
		(*p)++;
	}
	while (g_ascii_isspace (**p) || **p == ',' || **p == '/')
	{
		(*p)++;
	}
	return TRUE;
}

gboolean
obs_css_parse_color (const gchar *text,
                     guint32     *rgba)
{
	gchar *s;
	gboolean ok = FALSE;
	guint i;

	if (text == NULL)
	{
		return FALSE;
	}
	s = g_ascii_strdown (text, -1);
	g_strstrip (s);
	if (s[0] == '#')
	{
		gsize n = strlen (s + 1);
		gboolean hex = TRUE;

		for (i = 1; s[i] != '\0'; i++)
		{
			hex = hex && g_ascii_isxdigit (s[i]);
		}
		if (hex && (n == 3 || n == 4 || n == 6 || n == 8))
		{
			guint64 v = g_ascii_strtoull (s + 1, NULL, 16);

			if (n == 3 || n == 4)
			{
				guint32 a = n == 4 ? (guint32) (v & 0xf) * 17 : 255;
				guint64 w = n == 4 ? v >> 4 : v;

				*rgba = (guint32) (((w >> 8) & 0xf) * 17) << 24 |
				        (guint32) (((w >> 4) & 0xf) * 17) << 16 |
				        (guint32) ((w & 0xf) * 17) << 8 | a;
			}
			else
			{
				*rgba = n == 8 ? (guint32) v : ((guint32) v << 8) | 0xff;
			}
			ok = TRUE;
		}
	}
	else if (g_str_has_prefix (s, "rgb") || g_str_has_prefix (s, "hsl"))
	{
		gboolean hsl = s[0] == 'h';
		const gchar *p = strchr (s, '(');
		gdouble v[4] = { 0, 0, 0, 1 };
		gboolean pc[4] = { FALSE, FALSE, FALSE, FALSE };
		gint n = 0;

		if (p != NULL)
		{
			p++;
			while (n < 4 && parse_num (&p, &v[n], &pc[n]))
			{
				n++;
			}
		}
		if (n >= 3 && p != NULL && *p == ')')
		{
			gdouble r;
			gdouble g;
			gdouble b;
			gdouble a = n == 4 ? (pc[3] ? v[3] / 100 : v[3]) : 1;

			if (hsl)
			{
				gdouble hh = fmod (v[0], 360.0) / 60.0;
				gdouble sat = CLAMP (v[1] / 100.0, 0, 1);
				gdouble lig = CLAMP (v[2] / 100.0, 0, 1);
				gdouble c = (1 - ABS (2 * lig - 1)) * sat;
				gdouble x = c * (1 - ABS (fmod (hh < 0 ? hh + 6 : hh, 2.0) - 1));
				gdouble m = lig - c / 2;
				gint sector = (gint) (hh < 0 ? hh + 6 : hh);

				r = g = b = 0;
				switch (sector % 6)
				{
					case 0: r = c; g = x; break;
					case 1: r = x; g = c; break;
					case 2: g = c; b = x; break;
					case 3: g = x; b = c; break;
					case 4: r = x; b = c; break;
					default: r = c; b = x; break;
				}
				r = (r + m) * 255;
				g = (g + m) * 255;
				b = (b + m) * 255;
			}
			else
			{
				r = pc[0] ? v[0] * 2.55 : v[0];
				g = pc[1] ? v[1] * 2.55 : v[1];
				b = pc[2] ? v[2] * 2.55 : v[2];
			}
			*rgba = (guint32) CLAMP (r + 0.5, 0, 255) << 24 |
			        (guint32) CLAMP (g + 0.5, 0, 255) << 16 |
			        (guint32) CLAMP (b + 0.5, 0, 255) << 8 |
			        (guint32) CLAMP (a * 255 + 0.5, 0, 255);
			ok = TRUE;
		}
	}
	else if (strcmp (s, "transparent") == 0)
	{
		*rgba = 0;
		ok = TRUE;
	}
	else
	{
		for (i = 0; i < G_N_ELEMENTS (css_names); i++)
		{
			if (strcmp (css_names[i].name, s) == 0)
			{
				*rgba = css_names[i].rgb << 8 | 0xff;
				ok = TRUE;
				break;
			}
		}
	}
	g_free (s);
	return ok;
}

const gchar *
obs_md_color_to_string (guint32  rgba,
                        gchar   *buf)
{
	guint a = rgba & 0xff;

	if (a == 0xff)
	{
		g_snprintf (buf, 32, "#%02x%02x%02x", rgba >> 24, (rgba >> 16) & 0xff, (rgba >> 8) & 0xff);
	}
	else
	{
		gchar alpha[G_ASCII_DTOSTR_BUF_SIZE];

		g_ascii_formatd (alpha, sizeof alpha, "%.3f", a / 255.0);
		g_snprintf (buf, 32, "rgba(%u,%u,%u,%s)", rgba >> 24, (rgba >> 16) & 0xff, (rgba >> 8) & 0xff, alpha);
	}
	return buf;
}

/* --------------------------------------------------------- declarations --- */

static gboolean
parse_length (const gchar *v,
              gdouble     *scale)
{
	gchar *end = NULL;
	gdouble n;

	if (strcmp (v, "small") == 0 || strcmp (v, "smaller") == 0)
	{
		*scale = 0.85;
		return TRUE;
	}
	if (strcmp (v, "x-small") == 0)
	{
		*scale = 0.7;
		return TRUE;
	}
	if (strcmp (v, "large") == 0 || strcmp (v, "larger") == 0)
	{
		*scale = 1.2;
		return TRUE;
	}
	if (strcmp (v, "x-large") == 0)
	{
		*scale = 1.5;
		return TRUE;
	}
	if (strcmp (v, "xx-large") == 0)
	{
		*scale = 2.0;
		return TRUE;
	}
	if (strcmp (v, "medium") == 0)
	{
		*scale = 1.0;
		return TRUE;
	}
	n = g_ascii_strtod (v, &end);
	if (end == v || !(n > 0))
	{
		return FALSE;
	}
	if (g_str_has_prefix (end, "em") || g_str_has_prefix (end, "rem"))
	{
		*scale = n;
	}
	else if (*end == '%')
	{
		*scale = n / 100;
	}
	else if (g_str_has_prefix (end, "px"))
	{
		*scale = n / 16.0;
	}
	else if (g_str_has_prefix (end, "pt"))
	{
		*scale = n / 12.0;
	}
	else
	{
		return FALSE;
	}
	*scale = CLAMP (*scale, 0.4, 4.0);
	return TRUE;
}

static void
set_family (ObsMdTextStyle *style,
            const gchar    *v)
{
	GString *out = g_string_new (NULL);
	const gchar *p;

	for (p = v; *p != '\0' && out->len < sizeof style->family - 1; p++)
	{
		if (g_ascii_isalnum (*p) || *p == ' ' || *p == '-' || *p == '_' || *p == ',')
		{
			g_string_append_c (out, *p);
		}
	}
	g_strstrip (out->str);
	if (out->str[0] != '\0')
	{
		g_strlcpy (style->family, out->str, sizeof style->family);
		style->set |= OBS_MD_STYLE_FAMILY;
		if (strstr (out->str, "monospace") != NULL || strstr (out->str, "Mono") != NULL)
		{
			style->mono = TRUE;
			style->set |= OBS_MD_STYLE_MONO;
		}
	}
	g_string_free (out, TRUE);
}

static void
apply_declaration (ObsMdTextStyle *style,
                   const gchar    *prop,
                   const gchar    *val)
{
	guint32 c;
	gdouble sc;

	if (strcmp (prop, "color") == 0 || strcmp (prop, "-webkit-text-fill-color") == 0)
	{
		if (obs_css_parse_color (val, &c))
		{
			style->fg = c;
			style->set |= OBS_MD_STYLE_FG;
		}
	}
	else if (strcmp (prop, "background-color") == 0 || strcmp (prop, "background") == 0)
	{
		/* "background" only when it is a plain color */
		if (obs_css_parse_color (val, &c))
		{
			style->bg = c;
			style->set |= OBS_MD_STYLE_BG;
		}
	}
	else if (strcmp (prop, "font-weight") == 0)
	{
		gint w = 0;

		if (strcmp (val, "bold") == 0 || strcmp (val, "bolder") == 0)
		{
			w = 700;
		}
		else if (strcmp (val, "normal") == 0 || strcmp (val, "lighter") == 0)
		{
			w = 400;
		}
		else
		{
			w = (gint) safe_int (val);
		}
		if (w >= 100 && w <= 1000)
		{
			style->weight = w;
			style->set |= OBS_MD_STYLE_WEIGHT;
		}
	}
	else if (strcmp (prop, "font-style") == 0)
	{
		style->italic = strcmp (val, "italic") == 0 || strcmp (val, "oblique") == 0;
		style->set |= OBS_MD_STYLE_ITALIC;
	}
	else if (strcmp (prop, "text-decoration") == 0 || strcmp (prop, "text-decoration-line") == 0)
	{
		style->underline = strstr (val, "underline") != NULL;
		style->strike = strstr (val, "line-through") != NULL;
		style->set |= OBS_MD_STYLE_UNDERLINE | OBS_MD_STYLE_STRIKE;
	}
	else if (strcmp (prop, "font-size") == 0)
	{
		if (parse_length (val, &sc))
		{
			style->scale = sc;
			style->set |= OBS_MD_STYLE_SCALE;
		}
	}
	else if (strcmp (prop, "font-family") == 0)
	{
		set_family (style, val);
	}
	else if (strcmp (prop, "text-align") == 0)
	{
		gchar a = 0;

		if (strcmp (val, "center") == 0)
		{
			a = 'c';
		}
		else if (strcmp (val, "right") == 0 || strcmp (val, "end") == 0)
		{
			a = 'r';
		}
		else if (strcmp (val, "left") == 0 || strcmp (val, "start") == 0)
		{
			a = 'l';
		}
		else if (strcmp (val, "justify") == 0)
		{
			a = 'j';
		}
		if (a != 0)
		{
			style->align = a;
			style->set |= OBS_MD_STYLE_ALIGN;
		}
	}
	else if (strcmp (prop, "vertical-align") == 0)
	{
		if (strcmp (val, "super") == 0 || strcmp (val, "sub") == 0)
		{
			style->rise = val[1] == 'u' && val[2] == 'p' ? 1 : -1;
			style->set |= OBS_MD_STYLE_RISE;
		}
	}
}

void
obs_css_parse_declarations (const gchar    *text,
                            gsize           len,
                            ObsMdTextStyle *style)
{
	gchar *copy = g_strndup (text, MIN (len, (gsize) 8192));
	gchar **decls = g_strsplit (copy, ";", 64);
	guint i;

	for (i = 0; decls[i] != NULL; i++)
	{
		gchar *colon = strchr (decls[i], ':');
		gchar *prop;
		gchar *val;
		gchar *imp;

		if (colon == NULL)
		{
			continue;
		}
		*colon = '\0';
		prop = g_ascii_strdown (g_strstrip (decls[i]), -1);
		val = g_strstrip (colon + 1);
		imp = strstr (val, "!important");
		if (imp != NULL)
		{
			*imp = '\0';
			g_strstrip (val);
		}
		/* never anything that loads a resource or runs an expression */
		if (strstr (val, "url(") == NULL && strstr (val, "expression") == NULL &&
		    strstr (val, "var(") == NULL)
		{
			gchar *lower = g_ascii_strdown (val, -1);

			apply_declaration (style, prop, strcmp (prop, "font-family") == 0 ? val : lower);
			g_free (lower);
		}
		g_free (prop);
	}
	g_strfreev (decls);
	g_free (copy);
}

void
obs_md_text_style_merge (ObsMdTextStyle       *dst,
                         const ObsMdTextStyle *src)
{
	if (src->set & OBS_MD_STYLE_FG)
	{
		dst->fg = src->fg;
	}
	if (src->set & OBS_MD_STYLE_BG)
	{
		dst->bg = src->bg;
	}
	if (src->set & OBS_MD_STYLE_WEIGHT)
	{
		dst->weight = src->weight;
	}
	if (src->set & OBS_MD_STYLE_ITALIC)
	{
		dst->italic = src->italic;
	}
	if (src->set & OBS_MD_STYLE_UNDERLINE)
	{
		dst->underline = src->underline;
	}
	if (src->set & OBS_MD_STYLE_STRIKE)
	{
		dst->strike = src->strike;
	}
	if (src->set & OBS_MD_STYLE_MONO)
	{
		dst->mono = src->mono;
	}
	if (src->set & OBS_MD_STYLE_SCALE)
	{
		dst->scale = (dst->set & OBS_MD_STYLE_SCALE) ? CLAMP (dst->scale * src->scale, 0.4, 4.0) : src->scale;
	}
	if (src->set & OBS_MD_STYLE_RISE)
	{
		dst->rise = src->rise;
	}
	if (src->set & OBS_MD_STYLE_ALIGN)
	{
		dst->align = src->align;
	}
	if (src->set & OBS_MD_STYLE_FAMILY)
	{
		g_strlcpy (dst->family, src->family, sizeof dst->family);
	}
	dst->set |= src->set;
}

guint32
obs_md_text_style_hash (const ObsMdTextStyle *s)
{
	guint32 h = 2166136261u;
	guint32 v[11] = { s->set, s->fg, s->bg, s->weight, s->italic, s->underline,
	                  s->strike, s->mono, (guint32) (s->rise + 2), (guint32) s->align,
	                  (guint32) (s->scale * 1000) };
	guint i;
	const gchar *f;

	for (i = 0; i < G_N_ELEMENTS (v); i++)
	{
		h = (h ^ v[i]) * 16777619u;
	}
	for (f = s->family; *f != '\0'; f++)
	{
		h = (h ^ (guchar) *f) * 16777619u;
	}
	return h;
}

/* ------------------------------------------------------------ elements --- */

static void
element_default (const gchar    *name,
                 ObsMdTextStyle *s)
{
	if (strcmp (name, "b") == 0 || strcmp (name, "strong") == 0)
	{
		s->weight = 700;
		s->set |= OBS_MD_STYLE_WEIGHT;
	}
	else if (strcmp (name, "i") == 0 || strcmp (name, "em") == 0 || strcmp (name, "cite") == 0 ||
	         strcmp (name, "var") == 0 || strcmp (name, "dfn") == 0 || strcmp (name, "q") == 0)
	{
		s->italic = TRUE;
		s->set |= OBS_MD_STYLE_ITALIC;
	}
	else if (strcmp (name, "u") == 0 || strcmp (name, "ins") == 0)
	{
		s->underline = TRUE;
		s->set |= OBS_MD_STYLE_UNDERLINE;
	}
	else if (strcmp (name, "s") == 0 || strcmp (name, "strike") == 0 || strcmp (name, "del") == 0)
	{
		s->strike = TRUE;
		s->set |= OBS_MD_STYLE_STRIKE;
	}
	else if (strcmp (name, "mark") == 0)
	{
		s->set |= OBS_MD_STYLE_MARK;
	}
	else if (strcmp (name, "code") == 0 || strcmp (name, "tt") == 0 || strcmp (name, "samp") == 0)
	{
		s->mono = TRUE;
		s->set |= OBS_MD_STYLE_MONO;
	}
	else if (strcmp (name, "kbd") == 0)
	{
		s->mono = TRUE;
		s->set |= OBS_MD_STYLE_MONO | OBS_MD_STYLE_KBD;
	}
	else if (strcmp (name, "sub") == 0 || strcmp (name, "sup") == 0)
	{
		s->rise = name[2] == 'p' ? 1 : -1;
		s->scale = 0.75;
		s->set |= OBS_MD_STYLE_RISE | OBS_MD_STYLE_SCALE;
	}
	else if (strcmp (name, "small") == 0)
	{
		s->scale = 0.85;
		s->set |= OBS_MD_STYLE_SCALE;
	}
	else if (strcmp (name, "big") == 0)
	{
		s->scale = 1.2;
		s->set |= OBS_MD_STYLE_SCALE;
	}
	else if (strcmp (name, "a") == 0)
	{
		s->set |= OBS_MD_STYLE_LINK;
	}
	else if (strcmp (name, "center") == 0)
	{
		s->align = 'c';
		s->set |= OBS_MD_STYLE_ALIGN;
	}
	else if (strcmp (name, "summary") == 0 || strcmp (name, "th") == 0 || strcmp (name, "dt") == 0)
	{
		s->weight = 700;
		s->set |= OBS_MD_STYLE_WEIGHT;
	}
	else if (name[0] == 'h' && name[1] >= '1' && name[1] <= '6' && name[2] == '\0')
	{
		static const gdouble sizes[6] = { 1.889, 1.444, 1.222, 1.0, 1.0, 1.0 };

		s->weight = 600;
		s->scale = sizes[name[1] - '1'];
		s->set |= OBS_MD_STYLE_WEIGHT | OBS_MD_STYLE_SCALE;
	}
}

/* ----------------------------------------------------------------- rules --- */

typedef struct
{
	gchar *element;      /* NULL: any */
	gchar *klass;        /* NULL: none */
	ObsMdTextStyle style;
} Rule;

struct _ObsCss
{
	GArray *rules;       /* Rule */
	gsize bytes;
};

ObsCss *
obs_css_new (void)
{
	ObsCss *css = g_new0 (ObsCss, 1);

	css->rules = g_array_new (FALSE, TRUE, sizeof (Rule));
	return css;
}

void
obs_css_free (ObsCss *css)
{
	guint i;

	if (css == NULL)
	{
		return;
	}
	for (i = 0; i < css->rules->len; i++)
	{
		Rule *r = &g_array_index (css->rules, Rule, i);

		g_free (r->element);
		g_free (r->klass);
	}
	g_array_unref (css->rules);
	g_free (css);
}

guint
obs_css_get_n_rules (const ObsCss *css)
{
	return css != NULL ? css->rules->len : 0;
}

/* the last compound selector of a complex selector: "div .x h1" → "h1" */
static void
add_selector (ObsCss               *css,
              const gchar          *sel,
              const ObsMdTextStyle *style)
{
	gchar *s = g_strstrip (g_strdup (sel));
	gchar *last = s;
	gchar *p;
	Rule *nr;
	gchar *dot;

	for (p = s; *p != '\0'; p++)
	{
		if (*p == ' ' || *p == '>' || *p == '+' || *p == '~')
		{
			last = p + 1;
		}
	}
	while (*last == ' ')
	{
		last++;
	}
	/* pseudo classes and attribute selectors: not supported */
	if (*last == '\0' || strchr (last, ':') != NULL || strchr (last, '[') != NULL ||
	    strchr (last, '#') != NULL || strchr (last, '*') != NULL || css->rules->len >= MAX_RULES)
	{
		g_free (s);
		return;
	}
	dot = strchr (last, '.');
	if (dot != NULL)
	{
		gchar *dot2 = strchr (dot + 1, '.');

		if (dot2 != NULL)
		{
			*dot2 = '\0';   /* first class only */
		}
		*dot = '\0';
	}
	/* the strings are owned by the array (freed in obs_css_free) */
	g_array_set_size (css->rules, css->rules->len + 1);
	nr = &g_array_index (css->rules, Rule, css->rules->len - 1);
	nr->klass = dot != NULL ? g_strdup (dot + 1) : NULL;
	nr->element = *last != '\0' ? g_ascii_strdown (last, -1) : NULL;
	nr->style = *style;
	g_free (s);
}

void
obs_css_add (ObsCss      *css,
             const gchar *text,
             gsize        len)
{
	GString *clean;
	gsize i = 0;
	gchar *p;
	gint depth = 0;

	if (css == NULL || css->bytes + len > MAX_CSS_BYTES)
	{
		return;
	}
	css->bytes += len;

	/* drop comments */
	clean = g_string_sized_new (len);
	while (i < len)
	{
		if (i + 1 < len && text[i] == '/' && text[i + 1] == '*')
		{
			const gchar *e = g_strstr_len (text + i + 2, len - i - 2, "*/");

			i = e != NULL ? (gsize) (e - text) + 2 : len;
			continue;
		}
		g_string_append_c (clean, text[i] == '\0' ? ' ' : text[i]);
		i++;
	}

	p = clean->str;
	while (*p != '\0')
	{
		gchar *open = strchr (p, '{');
		gchar *close;

		if (open == NULL)
		{
			break;
		}
		close = strchr (open + 1, '}');
		if (close == NULL)
		{
			break;
		}
		/* @media / @supports blocks: skip the whole block */
		{
			gchar *at = p;

			while (g_ascii_isspace (*at))
			{
				at++;
			}
			if (*at == '@')
			{
				gchar *q = open + 1;

				depth = 1;
				while (*q != '\0' && depth > 0)
				{
					depth += *q == '{' ? 1 : *q == '}' ? -1 : 0;
					q++;
				}
				p = q;
				continue;
			}
		}
		{
			gchar *sels = g_strndup (p, open - p);
			gchar **list = g_strsplit (sels, ",", 32);
			ObsMdTextStyle style = { 0 };
			guint k;

			obs_css_parse_declarations (open + 1, close - open - 1, &style);
			if (style.set != 0)
			{
				for (k = 0; list[k] != NULL; k++)
				{
					add_selector (css, list[k], &style);
				}
			}
			g_strfreev (list);
			g_free (sels);
		}
		p = close + 1;
	}
	g_string_free (clean, TRUE);
}

gboolean
obs_css_element_style (const ObsCss   *css,
                       const gchar    *element,
                       ObsMdTextStyle *style)
{
	gboolean found = FALSE;
	guint i;

	if (css == NULL)
	{
		return FALSE;
	}
	for (i = 0; i < css->rules->len; i++)
	{
		const Rule *r = &g_array_index (css->rules, Rule, i);

		if (r->klass == NULL && r->element != NULL && strcmp (r->element, element) == 0)
		{
			obs_md_text_style_merge (style, &r->style);
			found = TRUE;
		}
	}
	return found;
}

static gboolean
has_class (const gchar *classes,
           const gchar *klass)
{
	gchar **list = g_strsplit_set (classes, " \t", 32);
	gboolean found = FALSE;
	guint i;

	for (i = 0; list[i] != NULL && !found; i++)
	{
		found = strcmp (list[i], klass) == 0;
	}
	g_strfreev (list);
	return found;
}

void
obs_html_tag_style (const ObsHtmlTag *tag,
                    const ObsCss     *css,
                    ObsMdTextStyle   *style)
{
	const gchar *v;

	element_default (tag->name, style);

	/* presentational attributes */
	v = obs_html_tag_get_attr (tag, "align");
	if (v != NULL)
	{
		ObsMdTextStyle a = { 0 };
		gchar *decl = g_strdup_printf ("text-align: %s", v);

		obs_css_parse_declarations (decl, strlen (decl), &a);
		obs_md_text_style_merge (style, &a);
		g_free (decl);
	}
	if (strcmp (tag->name, "font") == 0)
	{
		guint32 c;

		v = obs_html_tag_get_attr (tag, "color");
		if (v != NULL && obs_css_parse_color (v, &c))
		{
			style->fg = c;
			style->set |= OBS_MD_STYLE_FG;
		}
		v = obs_html_tag_get_attr (tag, "face");
		if (v != NULL)
		{
			set_family (style, v);
		}
		v = obs_html_tag_get_attr (tag, "size");
		if (v != NULL)
		{
			static const gdouble sizes[8] = { 1.0, 0.63, 0.82, 1.0, 1.13, 1.5, 2.0, 3.0 };
			gint n = (gint) safe_int (v);

			if (v[0] == '+' || v[0] == '-')
			{
				n = 3 + n;
			}
			if (n >= 1 && n <= 7)
			{
				style->scale = sizes[n];
				style->set |= OBS_MD_STYLE_SCALE;
			}
		}
	}

	/* class rules: element.class and .class */
	v = obs_html_tag_get_attr (tag, "class");
	if (css != NULL)
	{
		guint i;

		for (i = 0; i < css->rules->len; i++)
		{
			const Rule *r = &g_array_index (css->rules, Rule, i);
			gboolean elem_ok = r->element == NULL || strcmp (r->element, tag->name) == 0;
			gboolean class_ok = r->klass == NULL ? r->element != NULL : (v != NULL && has_class (v, r->klass));

			if (elem_ok && class_ok)
			{
				obs_md_text_style_merge (style, &r->style);
			}
		}
	}

	v = obs_html_tag_get_attr (tag, "style");
	if (v != NULL)
	{
		ObsMdTextStyle inl = { 0 };

		obs_css_parse_declarations (v, strlen (v), &inl);
		obs_md_text_style_merge (style, &inl);
	}
}
