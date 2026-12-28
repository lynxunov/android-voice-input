/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * HTML and CSS inside Markdown, for the live preview (GLib only).
 *
 * Nothing here is ever executed or fetched: tags are only read to style the
 * text between them (b, i, span style="color: …", div align, …), and CSS from
 * <style> blocks is reduced to a small whitelist of text properties (colors,
 * weight, style, decoration, size, family, alignment). url(), @import and
 * everything else is ignored.
 */

#ifndef OBS_MD_HTML_H
#define OBS_MD_HTML_H

#include <glib.h>

G_BEGIN_DECLS

enum
{
	OBS_MD_STYLE_FG        = 1 << 0,
	OBS_MD_STYLE_BG        = 1 << 1,
	OBS_MD_STYLE_WEIGHT    = 1 << 2,
	OBS_MD_STYLE_ITALIC    = 1 << 3,
	OBS_MD_STYLE_UNDERLINE = 1 << 4,
	OBS_MD_STYLE_STRIKE    = 1 << 5,
	OBS_MD_STYLE_MONO      = 1 << 6,
	OBS_MD_STYLE_SCALE     = 1 << 7,
	OBS_MD_STYLE_RISE      = 1 << 8,
	OBS_MD_STYLE_ALIGN     = 1 << 9,
	OBS_MD_STYLE_FAMILY    = 1 << 10,
	OBS_MD_STYLE_KBD       = 1 << 11,
	OBS_MD_STYLE_MARK      = 1 << 12,
	OBS_MD_STYLE_LINK      = 1 << 13
};

typedef struct
{
	guint32 set;          /* OBS_MD_STYLE_* */
	guint32 fg;           /* 0xRRGGBBAA */
	guint32 bg;
	guint16 weight;       /* 100 … 900 */
	guint8  italic;
	guint8  underline;
	guint8  strike;
	guint8  mono;
	gint8   rise;         /* -1 subscript, 1 superscript */
	gchar   align;        /* 'l' 'c' 'r' 'j' */
	gdouble scale;        /* relative font size */
	gchar   family[48];   /* sanitized family list */
} ObsMdTextStyle;

typedef struct
{
	gchar   *name;        /* lower case */
	gboolean closing;
	gboolean self_closing;
	gboolean comment;     /* <!-- … --> */
	GPtrArray *attrs;     /* name, value, name, value … (names lower case) */
} ObsHtmlTag;

typedef struct _ObsCss ObsCss;

/* Parses one tag at @s (which starts with '<'). Returns the length of the tag
 * in bytes, or 0 when @s does not start with a well-formed tag. */
gsize        obs_html_parse_tag      (const gchar     *s,
                                      gsize            len,
                                      ObsHtmlTag      *tag);
void         obs_html_tag_clear      (ObsHtmlTag      *tag);
const gchar *obs_html_tag_get_attr   (const ObsHtmlTag *tag,
                                      const gchar     *name);

/* Kinds of elements the preview knows. */
typedef enum
{
	OBS_HTML_UNKNOWN = 0,   /* shown as source */
	OBS_HTML_INLINE,        /* styles the text up to its closing tag */
	OBS_HTML_BLOCK,         /* div, p, center, h1-h6, details, summary … */
	OBS_HTML_VOID,          /* br, wbr, hr: hidden */
	OBS_HTML_IMAGE,         /* img */
	OBS_HTML_STYLE          /* <style>: stylesheet, never shown */
} ObsHtmlKind;

ObsHtmlKind  obs_html_kind           (const gchar     *name);

/* The style of an element: its default style (b, i, mark …), its class
 * rules from @css (may be NULL), then its style attribute. */
void         obs_html_tag_style      (const ObsHtmlTag *tag,
                                      const ObsCss    *css,
                                      ObsMdTextStyle  *style);

ObsCss      *obs_css_new             (void);
void         obs_css_add             (ObsCss          *css,
                                      const gchar     *text,
                                      gsize            len);
void         obs_css_free            (ObsCss          *css);
/* Style of rules whose last simple selector is @element (e.g. "h1",
 * "strong", "code"); FALSE when there is none. */
gboolean     obs_css_element_style   (const ObsCss    *css,
                                      const gchar     *element,
                                      ObsMdTextStyle  *style);
guint        obs_css_get_n_rules     (const ObsCss    *css);

void         obs_css_parse_declarations (const gchar    *text,
                                         gsize           len,
                                         ObsMdTextStyle *style);
gboolean     obs_css_parse_color     (const gchar     *text,
                                      guint32         *rgba);

void         obs_md_text_style_merge (ObsMdTextStyle       *dst,
                                      const ObsMdTextStyle *src);
guint32      obs_md_text_style_hash  (const ObsMdTextStyle *style);
/* "#rrggbb" or "rgba(…)" for GTK; @buf holds at least 32 bytes */
const gchar *obs_md_color_to_string  (guint32          rgba,
                                      gchar           *buf);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (ObsCss, obs_css_free)

G_END_DECLS

#endif /* OBS_MD_HTML_H */
