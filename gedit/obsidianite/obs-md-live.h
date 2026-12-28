/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Markdown live preview, model part (no GTK): parses a document with
 * cmark-gfm (plus the Obsidian extensions: frontmatter, math, wikilinks,
 * embeds, callouts, highlights, tags, comments, HTML and CSS) and returns
 * "spans" that say how each part of the source is shown in the editor itself.
 * The text is never changed.
 *
 * Every HIDE or MARK span has been checked against the text: it only covers
 * Markdown markup characters ('#', '*', '_', '~', '`', '[', ']', '(', ')',
 * '>', '-', '!', '=', a single backslash, a single HTML tag, wikilink targets,
 * link destinations and fence lines), never content. A RENDER span covers
 * content that the editor draws in another form (a table, a formula, the
 * properties of the frontmatter, an image, a callout title); its region has
 * been checked to have the shape of that construct.
 */

#ifndef OBS_MD_LIVE_H
#define OBS_MD_LIVE_H

#include <glib.h>
#include "obs-md-html.h"

G_BEGIN_DECLS

typedef enum
{
	OBS_MD_SPAN_STYLE = 0,  /* text style, always applied */
	OBS_MD_SPAN_HIDE,       /* markup collapsed unless its lines are active */
	OBS_MD_SPAN_MARK,       /* markup drawn over (bullet, checkbox, rule) unless active */
	OBS_MD_SPAN_RENDER      /* drawn as a block or an object unless active; aux = block */
} ObsMdSpanKind;

typedef enum
{
	/* styles */
	OBS_MD_H1 = 0, OBS_MD_H2, OBS_MD_H3, OBS_MD_H4, OBS_MD_H5, OBS_MD_H6,
	OBS_MD_EMPH,
	OBS_MD_STRONG,
	OBS_MD_STRIKE,
	OBS_MD_CODE,            /* inline code */
	OBS_MD_CODE_BLOCK,      /* whole lines; aux = block (OBS_MD_BLOCK_CODE) */
	OBS_MD_QUOTE,           /* whole lines; aux = nesting level (1..) */
	OBS_MD_LINK,            /* aux = index in ObsMdLive.links */
	OBS_MD_LINK_BLOCKED,    /* destination refused by the link policy */
	OBS_MD_IMAGE_ALT,
	OBS_MD_HTML,            /* HTML shown as source */
	OBS_MD_TABLE,           /* whole lines (source of a table) */
	OBS_MD_TABLE_HEADER,
	OBS_MD_MARKUP_DIM,      /* markup that stays visible but dimmed */
	OBS_MD_FOOTNOTE_REF,
	OBS_MD_TASK_DONE,       /* text of a completed task item */
	OBS_MD_HIGHLIGHT,       /* ==text== */
	OBS_MD_WIKILINK,        /* [[target|text]]: aux = link index */
	OBS_MD_TAG,             /* #tag */
	OBS_MD_COMMENT,         /* %%comment%% */
	OBS_MD_CALLOUT,         /* whole lines; aux = block (OBS_MD_BLOCK_CALLOUT) */
	OBS_MD_CALLOUT_TITLE,   /* title text; aux = block */
	OBS_MD_LIST_NUMBER,     /* "1." of an ordered item */
	OBS_MD_LIST_GUIDE,      /* lines of a nested item; aux = level, aux2 = column of the guide */
	OBS_MD_HEADING_MARK,    /* the '#' run of an ATX heading */
	OBS_MD_HTML_STYLE,      /* text inside HTML tags; aux = index in ObsMdLive.styles */
	OBS_MD_MATH_SOURCE,     /* source of a formula */
	OBS_MD_FRONTMATTER,     /* whole lines: source of the frontmatter */
	OBS_MD_FOOTNOTE_DEF,    /* "[^1]:" of a footnote definition */
	OBS_MD_REF_TEXT,        /* "[text]" that is no link, or the label of "[text]: url" */
	OBS_MD_REF_URL,         /* the destination of "[text]: url" */
	OBS_MD_REF_LABEL,       /* "label" of "[label]: …" at the start of a line (as a link) */
	OBS_MD_PARAGRAPH,       /* whole lines of a block whose alignment is set (aux = style) */
	OBS_MD_LIST_ITEM,       /* first line of a list item: aux2 = column of its content;
	                         * aux bit 31: a task box follows the marker, then bits
	                         * 0-15 = start and 16-30 = length of the hidden part of
	                         * the marker; the box is at start + length */
	/* hidden markup (kind HIDE) */
	OBS_MD_MARKUP,
	/* drawn markers (kind MARK) */
	OBS_MD_BULLET,          /* aux = nesting level (1..) */
	OBS_MD_CHECKBOX,
	OBS_MD_CHECKBOX_DONE,
	OBS_MD_RULE,
	/* rendered objects (kind RENDER) */
	OBS_MD_TABLE_ROW,       /* one line of a table; aux2 = row (0 = header) */
	OBS_MD_TABLE_DELIM,     /* the delimiter row of a table */
	OBS_MD_FRONTMATTER_BLOCK,
	OBS_MD_MATH_BLOCK,      /* $$ … $$ */
	OBS_MD_MATH_INLINE,     /* $ … $ */
	OBS_MD_IMAGE,           /* ![alt](src), ![[file]], <img> */
	OBS_MD_CALLOUT_MARKER,  /* "[!type]" of a callout */
	OBS_MD_STYLESHEET,      /* <style> … </style> (never shown) */
	OBS_MD_N_WHATS
} ObsMdSpanWhat;

typedef struct
{
	/* 0-based line and byte offset in that line; end is exclusive */
	guint32 start_line;
	guint32 start_col;
	guint32 end_line;
	guint32 end_col;
	/* lines that reveal the markup when the cursor or selection is on them */
	guint32 reveal_first;
	guint32 reveal_last;
	guint16 kind;
	guint16 what;
	guint32 aux;
	guint32 aux2;
	/* identity for incremental updates: equal spans have equal idents (the
	 * content of the link, block or style they refer to, not its index) */
	guint32 ident;
} ObsMdSpan;

typedef enum
{
	OBS_MD_BLOCK_TABLE = 0,
	OBS_MD_BLOCK_FRONTMATTER,
	OBS_MD_BLOCK_MATH,          /* display formula */
	OBS_MD_BLOCK_MATH_INLINE,
	OBS_MD_BLOCK_CODE,          /* fenced code: text = code, text2 = language */
	OBS_MD_BLOCK_IMAGE,         /* text = source, text2 = alt; width in n_cols (0: natural) */
	OBS_MD_BLOCK_CALLOUT,       /* text = type (lower case), text2 = title; n_rows = fold (0, '+', '-') */
	OBS_MD_BLOCK_STYLESHEET
} ObsMdBlockType;

/* Frontmatter value types (ObsMdBlock.align for OBS_MD_BLOCK_FRONTMATTER) */
#define OBS_MD_PROP_TEXT     't'
#define OBS_MD_PROP_LIST     'l'
#define OBS_MD_PROP_TAGS     'g'
#define OBS_MD_PROP_DATE     'd'
#define OBS_MD_PROP_DATETIME 'D'
#define OBS_MD_PROP_BOOL     'b'
#define OBS_MD_PROP_NUMBER   'n'

typedef struct
{
	guint      type;        /* ObsMdBlockType */
	gchar     *text;
	gchar     *text2;
	guint      n_rows;
	guint      n_cols;
	/* table: Pango markup of each cell, row-major, header row first (with
	 * the color names "@code", "@codebg", "@link", "@strong", "@em", "@mark",
	 * "@markbg" and "@tag" in place of colors);
	 * frontmatter: key, value, key, value … (list items separated by
	 * U+001F) */
	GPtrArray *cells;
	gchar     *align;       /* table: 'l' 'c' 'r' per column; frontmatter: type per row */
	guint32    hash;        /* of the content */
} ObsMdBlock;

typedef struct
{
	GArray    *spans;       /* ObsMdSpan */
	GPtrArray *links;       /* gchar *: link destinations, OBS_MD_LINK / WIKILINK aux */
	GPtrArray *blocks;      /* ObsMdBlock * */
	GPtrArray *styles;      /* ObsMdTextStyle *: OBS_MD_HTML_STYLE / PARAGRAPH aux */
	/* styles of <style> rules for Markdown elements (NULL when unset), by
	 * ObsMdSpanWhat: headings, emphasis, strong, strike, code, code block,
	 * quote, link, highlight, tag; and OBS_MD_N_WHATS for the body */
	ObsMdTextStyle *element_styles[OBS_MD_N_WHATS + 1];
	guint      n_lines;
	gboolean   truncated;   /* span limit reached; the rest is shown as source */
} ObsMdLive;

#define OBS_MD_LIVE_MAX_SPANS 2000000
/* aux2 of a span revealed only while the cursor touches its element (the
 * markup of a link and its text, a bullet, a task box): bit 31, then the
 * element's first column (bits 16-30) on reveal_first and its end column
 * (bits 0-15) on reveal_last */
#define OBS_MD_ELEMENT_REVEAL 0x80000000u
#define OBS_MD_TABLE_MAX_ROWS 4096
#define OBS_MD_TABLE_MAX_COLS 64
#define OBS_MD_TABLE_MAX_CELLS 8192   /* larger tables stay source */
#define OBS_MD_MAX_SPANS_PER_LINE 1500  /* denser lines stay source */

ObsMdLive *obs_md_live_compute (const gchar *text,
                                gsize        len);
void       obs_md_live_free    (ObsMdLive   *live);

ObsMdBlock *obs_md_live_get_block (ObsMdLive *live,
                                   guint      index);

/* What a HIDE, MARK or RENDER span may cover (for tests and the fuzzer). */
gboolean   obs_md_live_span_is_markup_only (const ObsMdSpan *span,
                                            const gchar     *text,
                                            gsize            len);

/* Pango markup for inline Markdown (used for table cells; exported for the
 * tests): emphasis, strong, code, strike, highlight, links, wikilinks, math
 * (as source), escapes and a few HTML tags. */
gchar     *obs_md_inline_to_markup (const gchar *text,
                                    gsize        len);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (ObsMdLive, obs_md_live_free)

G_END_DECLS

#endif /* OBS_MD_LIVE_H */
