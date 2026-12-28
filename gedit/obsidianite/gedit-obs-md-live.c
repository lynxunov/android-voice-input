/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Markdown live preview in the editor view. See gedit-obs-md-live.h.
 *
 * How markup is "hidden" without changing the text: a collapse tag gives the
 * characters a negligible font scale and a transparent color, so they take
 * no room but stay normal, visible-to-GTK text. Search, replace, copy, undo,
 * saving and accessibility therefore see exactly the document (the GTK
 * "invisible" property is not used: GtkSourceView's search skips invisible
 * text). Bullets, checkboxes and rules are drawn over transparent markup
 * characters, which keep their width.
 *
 * Objects (tables, formulas, the properties of the frontmatter, images,
 * callout titles) are drawn over their source, which is collapsed except for
 * one transparent character; that character carries the room the drawing
 * needs: a letter spacing for its width, a pixels-below-lines value for its
 * height (D-MD-10). Backgrounds (code, highlights, quotes, callouts, tags)
 * are drawn below the text, objects above it, from GeditView's draw_layer().
 */

#include "config.h"
#include "gedit-obs-md-live.h"
#include <math.h>
#include <string.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>
#include <tepl/tepl.h>
#include <fontconfig/fontconfig.h>
#include <pango/pangofc-fontmap.h>
#include "obs-md-live.h"
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include "obs-math.h"
#include "obs-uri-policy.h"
#include "gedit-obs-settings.h"
#include "gedit-obs-theme.h"

#define TAG_PREFIX        "gedit-obs-md-"
#define N_QUOTE_TAGS      6
#define QUOTE_INDENT      34
#define QUOTE_STEP        22
#define QUOTE_INDENT_OBS  14
#define LONG_LINE_CHARS   20000   /* see lines_renderer_draw */
#define MAX_HITS          20000   /* a bound on the clickable places kept */
#define CALLOUT_INDENT    26
#define CODE_PAD          16
#define TABLE_PAD_X       9
#define TABLE_PAD_Y       5
#define PROP_ROW_PAD      6
#define MATH_PAD          10
#define IMAGE_MAX_BYTES   (64 * 1024 * 1024)
#define IMAGE_MAX_PIXELS  (64 * 1024 * 1024)
#define MAX_LINE_SCAN     256
#define LIVE_DATA_KEY     "gedit-obs-md-live"

typedef struct
{
	GdkRGBA fg;
	GdkRGBA bg;
	GdkRGBA bg2;
	GdkRGBA accent;
	GdkRGBA line_num;
	GdkRGBA line_num_cur;
	GdkRGBA text;
	GdkRGBA h1;
	GdkRGBA heading;
	GdkRGBA heading_mark;
	GdkRGBA heading_rule;
	GdkRGBA strong_a;
	GdkRGBA strong_b;
	GdkRGBA em;
	GdkRGBA link;
	GdkRGBA link_band;
	GdkRGBA wikilink_band;
	GdkRGBA markup;
	GdkRGBA code_fg;
	GdkRGBA code_bg;
	GdkRGBA code_block_fg;
	GdkRGBA code_block_bg;
	GdkRGBA mark_fg;
	GdkRGBA mark_bg;
	GdkRGBA tag_fg;
	GdkRGBA tag_bg;
	GdkRGBA quote;
	GdkRGBA quote_border;
	GdkRGBA quote_bg;
	GdkRGBA quote_rule;
	GdkRGBA table_border;
	GdkRGBA hr;
	GdkRGBA hr_symbol;
	GdkRGBA bullet;
	GdkRGBA number;
	GdkRGBA guide;
	GdkRGBA checkbox;
	GdkRGBA checkbox_fill;
	GdkRGBA checkbox_tick;
	GdkRGBA task_done;
	GdkRGBA comment;
	GdkRGBA caption;
	GdkRGBA rawhtml;
	GdkRGBA blocked;
	GdkRGBA prop_key;
	GdkRGBA title;
	GdkRGBA math;
	GdkRGBA math_cmd;
	GdkRGBA bracket[3];
	GdkRGBA popup_bg;
	GdkRGBA popup_border;
	gboolean obsidianite;
} Pal;

/* a drawn object, cached by the hash of its block */
typedef struct
{
	guint      type;
	guint32    hash;
	gint       width_for;      /* text width the layout was made for */
	guint      generation;     /* refresh that last used it */
	gdouble    w;
	gdouble    h;
	gdouble    a;              /* math: ascent */
	gdouble    d;              /* math: descent */
	ObsMath   *math;
	/* tables */
	guint      nrows;
	guint      ncols;
	gdouble   *colw;
	gdouble   *rowh;
	PangoLayout **cells;
	gchar     *align;
	/* frontmatter: title, then key / value layouts */
	PangoLayout *ptitle;
	PangoLayout **keys;
	PangoLayout **vals;
	GPtrArray **items;         /* list values: PangoLayout * per item */
	gchar     *types;
	gdouble   *proph;
	/* images */
	GdkPixbuf *pixbuf;
	gchar     *message;        /* placeholder text */
	PangoLayout *msg_layout;
	/* callouts */
	PangoLayout *ctitle;
	GdkRGBA    ccolor;
	gchar      icon;
	/* code */
	PangoLayout *lang;
} Obj;

typedef enum
{
	HIT_LINK,
	HIT_CHECKBOX,
	HIT_COPY,
	HIT_CODEBOX,            /* a whole code block: the copy button shows while hovered */
	HIT_TABLE_ROW           /* a rendered table row: a click edits the cell (1.3.0) */
} HitKind;

typedef struct
{
	GdkRectangle rect;         /* buffer coordinates */
	HitKind kind;
	guint span;                /* span index, or block index for HIT_COPY */
} Hit;

struct _GeditObsMdLive
{
	GObject parent_instance;

	GtkSourceView *view;        /* weak */
	GtkTextBuffer *buffer;      /* ref */
	GSettings *settings;
	TeplFile *file;             /* weak */

	guint debounce_id;
	gint suspend_count;
	guint shown : 1;            /* tags currently applied */
	guint stale : 1;            /* buffer changed since the last refresh */
	guint view_saved : 1;
	guint in_toggle : 1;

	ObsMdLive *model;
	GArray *hm;                 /* guint: HIDE, MARK and RENDER span indexes */
	guint8 *collapsed;          /* per hm entry: tag currently applied */
	GtkTextTag **reserved;      /* per hm entry: 2 reserve tags applied with it */
	GPtrArray *gutter_saved;    /* GutterSaved: renderers realigned while shown */
	GArray *draw;               /* guint: spans to draw, by start line */
	GArray *link_spans;         /* guint: LINK / LINK_BLOCKED / WIKILINK span indexes */
	guint8 *dead;               /* per span: invalidated by an edit */
	guint8 *line_flags;         /* per line: LINE_* */
	guint n_line_flags;
	guint8 *quote_levels;       /* per line: quote level */
	guint n_quote_levels;
	GArray *hits;               /* Hit, from the last drawing */
	/* Places asked of the text view lay a line out again (GtkTextLayout
	 * keeps one line display): what the drawing needs is kept while the
	 * layout does not change (1.3.0, D-PERF-6) */
	guint layout_gen;           /* bumped by every change of the layout */

	/* table cell editing (1.3.0, D-MD-29): the cursor in a rendered table
	 * keeps it rendered; an entry over the cell edits the cell's source */
	gint ct_first;              /* lines of the table holding the cursor, -1: none */
	gint ct_last;
	GtkWidget *cell_entry;
	gint ce_table;              /* first line of the table edited, -1: none */
	gint ce_row;
	gint ce_col;
	gboolean ce_syncing;        /* the entry's text is set from the buffer */
	gboolean ce_writing;        /* the buffer is changed from the entry */
	gboolean ce_inserting;      /* the escaped text goes in */
	gint ce_caret;              /* where the caret goes when the entry shows */
	GdkRectangle ce_rect;       /* where the entry sits (buffer coordinates) */
	guint ce_place_id;
	guint ce_follow_id;
	guint ce_resync_id;
	GtkCssProvider *ce_css;
	GHashTable *rect_cache;     /* span index → RectCache */
	guint rect_cache_gen;

	gint act_first;
	gint act_last;
	gint sel_a;                 /* selection bounds (char offsets), sel_a <= sel_b */
	gint sel_b;
	gboolean dragging;          /* the primary button is down in the text */
	gint hover_code;            /* block index of the code block under the pointer, or -1 */
	guint drag_idle_id;
	guint drag_watch_id;        /* ends a drag whose release was not seen */
	gboolean realize_pending;   /* a refresh waits for the view's realize */
	/* model computed on a worker thread (long documents, D-PERF-7) */
	guint64 edit_serial;        /* buffer changes so far */
	guint64 applied_serial;     /* edit_serial of the text last refreshed */
	gboolean computing;         /* a worker computes a model */
	gboolean compute_again;     /* a refresh was due while it ran */
	GCancellable *compute_cancel;
	gint dirty_first;           /* lines edited since the last refresh, or -1 */
	gint dirty_last;

	gint64 change_time;
	gint64 last_latency;
	gint64 last_cost;
	guint n_marks_drawn;
	guint n_objects_drawn;
	guint max_marks_drawn;      /* the most in one drawing since the last refresh */
	guint max_objects_drawn;
	guint generation;

	GtkTextTag *tags[OBS_MD_N_WHATS];
	GtkTextTag *quote_tags[N_QUOTE_TAGS];
	GtkTextTag *tag_collapse;
	GtkTextTag *tag_cover;
	GtkTextTag *tag_pad;
	GtkTextTag *tag_tight;
	GtkTextTag *tag_link_open;  /* the text of a link shown with its markup */
	GtkTextTag *tag_link_url;   /* … and its destination */
	const GeditObsMdPalette *pal_src;   /* the palette the tags were styled with */
	gint lo_first;              /* the lines on which they are applied */
	gint lo_last;
	GtkTextTag *tag_syn_italic;
	GtkTextTag *tag_syn_bold;
	GHashTable *dyn;            /* name → GtkTextTag (owned by the tag table) */
	GPtrArray *dyn_list;

	Pal pal;
	PangoFontDescription *body_font;
	gdouble body_px;
	gdouble line_h0;            /* natural height of a body line, without spacing */
	gdouble line_h_mono;        /* … of a line of source (monospace) */
	gdouble body_descent;       /* below the baseline, body font */
	gdouble mono_ascent;        /* inline code (monospace at 0.875) */
	gdouble mono_descent;
	gdouble dollar_w;
	gdouble bracket_w;
	gint base_above;
	gint base_below;
	gint base_wrap;

	/* view state saved while shown */
	gint saved_above;
	gint saved_below;
	gint saved_wrap;
	gint saved_top;
	gboolean saved_highlight;
	GtkCssProvider *font_css;

	GHashTable *objs;           /* hash → Obj */
	gint text_width;

	GtkSourceBuffer *hl_buffer;

	GtkSourceGutterRenderer *lines;    /* ours, while shown */
	GtkSourceGutterRenderer *native_lines;  /* weak */

	gchar *title;
	PangoLayout *title_layout;
	gint title_space;
	guint width_idle_id;
	gdouble x0;                 /* left of the text area, while drawing */
};

enum
{
	LINE_NO_NUMBER = 1 << 0,
	LINE_QUOTE     = 1 << 1,
	LINE_CODE      = 1 << 2
};

enum
{
	SIGNAL_RENDERED,
	SIGNAL_OPEN_LOCATION,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_TYPE (GeditObsMdLive, gedit_obs_md_live, G_TYPE_OBJECT)

static void refresh (GeditObsMdLive *self);
static void clear_tags (GeditObsMdLive *self);
static gboolean drag_watch_cb (gpointer user_data);
static void lines_renderer_update (GeditObsMdLive *self);
static void update_link_open (GeditObsMdLive *self);
static void prune_hits (GeditObsMdLive *self, gint y0, gint y1);
static Obj *get_obj (GeditObsMdLive *self, guint block);
static gboolean table_at_line (GeditObsMdLive *self, gint line, gint *first, gint *last);
static void cell_edit_follow (GeditObsMdLive *self);
static void cell_edit_close (GeditObsMdLive *self, gboolean focus_view);
static void ce_update_css (GeditObsMdLive *self);
static void cell_edit_geometry (GeditObsMdLive *self, const ObsMdSpan *sp, gdouble x0, gint y, gint h, Obj *o);

/* ------------------------------------------------------------- helpers --- */

/* The start of @line. gtk_text_buffer_get_iter_at_line() checks the offset
 * against the line's length (walks to the line end, GTK >= 3.24.3x): a
 * third of a refresh of a long document went there (1.5.0, D-PERF-7). */
static void
line_iter (GeditObsMdLive *self,
           GtkTextIter    *iter,
           gint            line)
{
	gtk_text_buffer_get_start_iter (self->buffer, iter);
	if (line > 0)
	{
		gtk_text_iter_set_line (iter, line);
	}
}

static gboolean
iter_at (GeditObsMdLive *self,
         guint           line,
         guint           col,
         GtkTextIter    *iter)
{
	gint bytes;

	if ((gint) line >= gtk_text_buffer_get_line_count (self->buffer))
	{
		return FALSE;
	}
	line_iter (self, iter, (gint) line);
	if (col == 0)
	{
		return TRUE;
	}
	bytes = gtk_text_iter_get_bytes_in_line (iter);
	if ((gint) col > bytes)
	{
		return FALSE;
	}
	/* on the iterator of the line: a second search of the line (as
	 * gtk_text_buffer_get_iter_at_line_index does) cost half of a refresh */
	gtk_text_iter_set_line_index (iter, (gint) col);
	return gtk_text_iter_get_line (iter) == (gint) line;
}

static ObsMdSpan *
span (GeditObsMdLive *self,
      guint           i)
{
	return &g_array_index (self->model->spans, ObsMdSpan, i);
}

static gboolean
is_line_style (guint what)
{
	return what <= OBS_MD_H6 || what == OBS_MD_CODE_BLOCK || what == OBS_MD_QUOTE ||
	       what == OBS_MD_TABLE || what == OBS_MD_CALLOUT || what == OBS_MD_FRONTMATTER ||
	       what == OBS_MD_PARAGRAPH || what == OBS_MD_LIST_GUIDE || what == OBS_MD_LIST_ITEM;
}

static gboolean
span_iters (GeditObsMdLive  *self,
            const ObsMdSpan *s,
            GtkTextIter     *a,
            GtkTextIter     *b)
{
	if (!iter_at (self, s->start_line, s->start_col, a) ||
	    !iter_at (self, s->end_line, s->end_col, b))
	{
		return FALSE;
	}
	if (s->kind == OBS_MD_SPAN_STYLE && is_line_style (s->what))
	{
		/* paragraph attributes come from the line start; include the line
		 * end so that empty lines get them too */
		gtk_text_iter_set_line_offset (a, 0);
		if (!gtk_text_iter_ends_line (b))
		{
			gtk_text_iter_forward_to_line_end (b);
		}
		gtk_text_iter_forward_char (b);
	}
	return gtk_text_iter_compare (a, b) < 0;
}

static gboolean
is_markdown (GeditObsMdLive *self)
{
	GtkSourceLanguage *lang = gtk_source_buffer_get_language (GTK_SOURCE_BUFFER (self->buffer));

	return lang != NULL && g_strcmp0 (gtk_source_language_get_id (lang), "markdown") == 0;
}

static gboolean
want_shown (GeditObsMdLive *self)
{
	return OBS_ENABLE_MARKDOWN &&
	       self->view != NULL &&
	       self->suspend_count == 0 &&
	       is_markdown (self) &&
	       !g_settings_get_boolean (self->settings, GEDIT_OBS_KEY_MARKDOWN_SOURCE_MODE);
}

static void
active_lines (GeditObsMdLive *self,
              gint           *first,
              gint           *last)
{
	GtkTextIter ins;
	GtkTextIter sel;
	gint a;
	gint b;

	gtk_text_buffer_get_iter_at_mark (self->buffer, &ins, gtk_text_buffer_get_insert (self->buffer));
	gtk_text_buffer_get_iter_at_mark (self->buffer, &sel, gtk_text_buffer_get_selection_bound (self->buffer));
	a = gtk_text_iter_get_line (&ins);
	b = gtk_text_iter_get_line (&sel);
	*first = MIN (a, b);
	*last = MAX (a, b);
	a = gtk_text_iter_get_offset (&ins);
	b = gtk_text_iter_get_offset (&sel);
	self->sel_a = MIN (a, b);
	self->sel_b = MAX (a, b);

	/* a cursor (no selection) in a rendered table: the table stays drawn
	 * and its cell is edited in place, nothing in it is revealed; a
	 * selection shows the source as before (1.3.0, D-MD-29) */
	self->ct_first = -1;
	self->ct_last = -1;
	if (a == b && table_at_line (self, *first, &self->ct_first, &self->ct_last))
	{
		*first = -2;
		*last = -2;
	}
}

static gboolean
revealed (GeditObsMdLive  *self,
          const ObsMdSpan *s)
{
	GtkTextIter a;
	GtkTextIter b;

	if (!((gint) s->reveal_last >= self->act_first && (gint) s->reveal_first <= self->act_last))
	{
		return FALSE;
	}
	if ((s->kind != OBS_MD_SPAN_HIDE && s->kind != OBS_MD_SPAN_MARK &&
	     !(s->kind == OBS_MD_SPAN_STYLE && (s->what == OBS_MD_LINK || s->what == OBS_MD_REF_LABEL))) ||
	    (s->aux2 & OBS_MD_ELEMENT_REVEAL) == 0)
	{
		return TRUE;
	}
	/* a link or a list marker: shown while the cursor or the selection
	 * touches it */
	if (!iter_at (self, s->reveal_first, (s->aux2 >> 16) & 0x7fff, &a) ||
	    !iter_at (self, s->reveal_last, s->aux2 & 0xffff, &b))
	{
		return TRUE;
	}
	return self->sel_a <= gtk_text_iter_get_offset (&b) && self->sel_b >= gtk_text_iter_get_offset (&a);
}

static ObsMdBlock *
model_block (GeditObsMdLive *self,
             guint           i)
{
	return self->model != NULL ? obs_md_live_get_block (self->model, i) : NULL;
}

/* ------------------------------------------------------------- palette --- */

static void
parse_color (const gchar *spec,
             GdkRGBA     *rgba)
{
	if (spec == NULL || !gdk_rgba_parse (rgba, spec))
	{
		gdk_rgba_parse (rgba, "#808080");
	}
}

static GdkRGBA
mix (const GdkRGBA *a,
     const GdkRGBA *b,
     gdouble        t)
{
	GdkRGBA r = { a->red + (b->red - a->red) * t,
	              a->green + (b->green - a->green) * t,
	              a->blue + (b->blue - a->blue) * t,
	              a->alpha + (b->alpha - a->alpha) * t };
	return r;
}

/* @c with alpha flattened over @bg */
static GdkRGBA
over (const GdkRGBA *c,
      const GdkRGBA *bg)
{
	GdkRGBA r = { c->red * c->alpha + bg->red * (1 - c->alpha),
	              c->green * c->alpha + bg->green * (1 - c->alpha),
	              c->blue * c->alpha + bg->blue * (1 - c->alpha),
	              1.0 };
	return r;
}

static gboolean
scheme_style_colors (GeditObsMdLive *self,
                     const gchar    *id,
                     GdkRGBA        *fg,
                     GdkRGBA        *bg)
{
	GtkSourceStyleScheme *scheme = gtk_source_buffer_get_style_scheme (GTK_SOURCE_BUFFER (self->buffer));
	GtkSourceStyle *style = scheme != NULL ? gtk_source_style_scheme_get_style (scheme, id) : NULL;
	gboolean ok = FALSE;

	if (style == NULL)
	{
		return FALSE;
	}
	if (fg != NULL && style->use_foreground_color)
	{
		*fg = style->foreground_color;
		ok = TRUE;
	}
	if (bg != NULL && style->use_background_color)
	{
		*bg = style->background_color;
		ok = TRUE;
	}
	return ok;
}

static void
load_palette (GeditObsMdLive *self)
{
	GeditObsTheme *theme = gedit_obs_theme_get_default ();
	const GeditObsMdPalette *p = gedit_obs_theme_get_md_palette (theme);
	Pal *c = &self->pal;
	GdkRGBA fg;
	GdkRGBA bg;

	self->pal_src = p;
	c->obsidianite = gedit_obs_theme_is_obsidianite (theme);
	parse_color (p->md_text, &c->text);
	parse_color (p->md_h1, &c->h1);
	parse_color (p->md_heading, &c->heading);
	parse_color (p->md_heading_mark, &c->heading_mark);
	parse_color (p->md_heading_rule, &c->heading_rule);
	parse_color (p->md_strong_a, &c->strong_a);
	parse_color (p->md_strong_b, &c->strong_b);
	parse_color (p->md_em, &c->em);
	parse_color (p->md_link, &c->link);
	parse_color (p->md_link_band, &c->link_band);
	parse_color (p->md_wikilink_band, &c->wikilink_band);
	parse_color (p->md_markup, &c->markup);
	parse_color (p->md_code_fg, &c->code_fg);
	parse_color (p->md_code_bg, &c->code_bg);
	parse_color (p->md_code_block_fg, &c->code_block_fg);
	parse_color (p->md_code_block_bg, &c->code_block_bg);
	parse_color (p->md_mark_fg, &c->mark_fg);
	parse_color (p->md_mark_bg, &c->mark_bg);
	parse_color (p->md_tag_fg, &c->tag_fg);
	parse_color (p->md_tag_bg, &c->tag_bg);
	parse_color (p->md_quote, &c->quote);
	parse_color (p->md_quote_border, &c->quote_border);
	parse_color (p->md_quote_bg, &c->quote_bg);
	parse_color (p->md_quote_rule, &c->quote_rule);
	parse_color (p->md_table_border, &c->table_border);
	parse_color (p->md_hr, &c->hr);
	parse_color (p->md_hr_symbol, &c->hr_symbol);
	parse_color (p->md_bullet, &c->bullet);
	parse_color (p->md_number, &c->number);
	parse_color (p->md_guide, &c->guide);
	parse_color (p->md_checkbox, &c->checkbox);
	parse_color (p->md_checkbox_fill, &c->checkbox_fill);
	parse_color (p->md_checkbox_tick, &c->checkbox_tick);
	parse_color (p->md_task_done, &c->task_done);
	parse_color (p->md_comment, &c->comment);
	parse_color (p->md_caption, &c->caption);
	parse_color (p->md_rawhtml, &c->rawhtml);
	parse_color (p->md_blocked, &c->blocked);
	parse_color (p->md_prop_key, &c->prop_key);
	parse_color (p->md_title, &c->title);
	parse_color (p->md_math, &c->math);
	parse_color (p->md_math_cmd, &c->math_cmd);
	parse_color (p->md_bracket_1, &c->bracket[0]);
	parse_color (p->md_bracket_2, &c->bracket[1]);
	parse_color (p->md_bracket_3, &c->bracket[2]);
	parse_color (p->md_popup_bg, &c->popup_bg);
	parse_color (p->md_popup_border, &c->popup_border);

	/* the theme's text colors, for schemes without a "text" style (Tango,
	 * Classic): the view shows the theme's colors then */
	{
		GtkStyleContext *sc = gtk_widget_get_style_context (GTK_WIDGET (self->view));

		if (!gtk_style_context_lookup_color (sc, "theme_text_color", &c->fg))
		{
			gtk_style_context_get_color (sc, gtk_style_context_get_state (sc), &c->fg);
		}
		if (!gtk_style_context_lookup_color (sc, "theme_base_color", &c->bg))
		{
			parse_color ("#ffffff", &c->bg);
		}
	}
	if (c->obsidianite)
	{
		/* 1.6.0: the colors of the theme's variant */
		const GeditObsThemeColors *tc = gedit_obs_theme_get_colors (theme);

		parse_color (tc->fg, &c->fg);
		parse_color (tc->base, &c->bg);
		parse_color (tc->bg_secondary, &c->bg2);
		parse_color (tc->accent, &c->accent);
	}
	/* a scheme may set only one of the two */
	fg = c->fg;
	bg = c->bg;
	if (scheme_style_colors (self, "text", &fg, &bg))
	{
		c->fg = fg;
		c->bg = bg;
	}
	if (!c->obsidianite)
	{
		/* Native colors: the user's color scheme decides the text and
		 * background colors; the neutral preview colors follow them
		 * (D-MD-8). */
		c->text = c->fg;
		c->heading = c->fg;
		c->h1 = c->fg;
		c->strong_a = c->fg;
		c->strong_b = c->fg;
		c->em = c->fg;
		c->title = c->fg;
		c->math = c->fg;
		c->code_block_fg = c->fg;
		c->code_bg = mix (&c->bg, &c->fg, 0.08);
		c->code_block_bg = mix (&c->bg, &c->fg, 0.05);
		c->bg2 = c->code_block_bg;
		c->popup_bg = c->code_block_bg;
		c->quote = mix (&c->fg, &c->bg, 0.25);
		c->caption = mix (&c->fg, &c->bg, 0.35);
		c->prop_key = mix (&c->fg, &c->bg, 0.3);
		c->table_border = mix (&c->bg, &c->fg, 0.25);
		c->hr = mix (&c->bg, &c->fg, 0.35);
		c->guide = mix (&c->bg, &c->fg, 0.2);
		c->accent = c->link;
	}
	c->line_num = c->accent;
	c->line_num_cur = c->accent;
	if (!scheme_style_colors (self, "line-numbers", &c->line_num, NULL))
	{
		c->line_num = mix (&c->fg, &c->bg, 0.5);
	}
	if (!scheme_style_colors (self, "current-line-number", &c->line_num_cur, NULL))
	{
		c->line_num_cur = c->fg;
	}
}

/* ---------------------------------------------------------------- fonts --- */

static gdouble
context_dpi (PangoContext *ctx)
{
	gdouble dpi = pango_cairo_context_get_resolution (ctx);

	return dpi > 0 ? dpi : 96.0;
}

/* The fonts of the preview (Rubik, the KaTeX math fonts) are installed with
 * the application, not in the system. They are added to this process when
 * the first Markdown document is shown, not at startup: scanning them costs
 * about 15 ms (D-FONT-1). Pango is told that the configuration changed. */
static void
ensure_fonts (void)
{
	static gsize done = 0;

	if (g_once_init_enter (&done))
	{
		const gchar *dir = g_getenv ("GEDIT_OBSIDIANITE_FONTS_DIR");
		PangoFontMap *map = pango_cairo_font_map_get_default ();

		if (dir == NULL || !g_path_is_absolute (dir))
		{
			dir = GEDIT_OBS_FONTS_DIR;
		}
		if (g_file_test (dir, G_FILE_TEST_IS_DIR) &&
		    FcConfigAppFontAddDir (NULL, (const FcChar8 *) dir) && PANGO_IS_FC_FONT_MAP (map))
		{
			pango_fc_font_map_config_changed (PANGO_FC_FONT_MAP (map));
		}
		g_once_init_leave (&done, 1);
	}
}

static void
update_metrics (GeditObsMdLive *self)
{
	PangoContext *ctx;
	PangoLayout *layout;
	PangoRectangle log;
	gint size;
	gdouble desired;
	gdouble extra;

	if (self->view == NULL)
	{
		return;
	}
	ensure_fonts ();
	g_clear_pointer (&self->body_font, pango_font_description_free);
	if (g_settings_get_boolean (self->settings, GEDIT_OBS_KEY_MARKDOWN_FONT_CUSTOM))
	{
		gchar *s = g_settings_get_string (self->settings, GEDIT_OBS_KEY_MARKDOWN_FONT);

		self->body_font = pango_font_description_from_string (s != NULL && s[0] != '\0' ? s : "Rubik 13.5");
		g_free (s);
	}
	if (self->body_font == NULL || pango_font_description_get_size (self->body_font) <= 0)
	{
		GtkStyleContext *sc = gtk_widget_get_style_context (GTK_WIDGET (self->view));
		PangoFontDescription *fd = NULL;

		gtk_style_context_get (sc, gtk_style_context_get_state (sc), "font", &fd, NULL);
		if (self->body_font != NULL && fd != NULL)
		{
			pango_font_description_merge (self->body_font, fd, FALSE);
			pango_font_description_free (fd);
		}
		else
		{
			g_clear_pointer (&self->body_font, pango_font_description_free);
			self->body_font = fd != NULL ? fd : pango_font_description_from_string ("Sans 11");
		}
	}

	ctx = gtk_widget_get_pango_context (GTK_WIDGET (self->view));
	size = pango_font_description_get_size (self->body_font);
	if (pango_font_description_get_size_is_absolute (self->body_font))
	{
		self->body_px = size / (gdouble) PANGO_SCALE;
	}
	else
	{
		self->body_px = size / (gdouble) PANGO_SCALE * context_dpi (ctx) / 72.0;
	}
	self->body_px = CLAMP (self->body_px, 6.0, 96.0);

	layout = pango_layout_new (ctx);
	pango_layout_set_font_description (layout, self->body_font);
	pango_layout_set_text (layout, "Hg|", -1);
	pango_layout_get_pixel_extents (layout, NULL, &log);
	self->line_h0 = log.height;
	self->body_descent = log.height - pango_layout_get_baseline (layout) / (gdouble) PANGO_SCALE;
	pango_layout_set_text (layout, "[", -1);
	pango_layout_get_pixel_extents (layout, NULL, &log);
	self->bracket_w = log.width;
	{
		/* formula sources are shown in the monospace font at 0.875 */
		PangoFontDescription *mono = pango_font_description_from_string ("Monospace");

		pango_font_description_set_absolute_size (mono, self->body_px * 0.875 * PANGO_SCALE);
		pango_layout_set_font_description (layout, mono);
		pango_layout_set_text (layout, "$", -1);
		pango_layout_get_pixel_extents (layout, NULL, &log);
		self->dollar_w = log.width;
		pango_layout_set_text (layout, "Hg|", -1);
		pango_layout_get_pixel_extents (layout, NULL, &log);
		self->line_h_mono = log.height;
		self->mono_ascent = pango_layout_get_baseline (layout) / (gdouble) PANGO_SCALE;
		self->mono_descent = log.height - self->mono_ascent;
		pango_font_description_free (mono);
	}
	g_object_unref (layout);

	/* line height 1.5, as in Obsidian */
	desired = floor (self->body_px * 1.5 + 0.5);
	extra = MAX (0.0, desired - self->line_h0);
	self->base_above = (gint) floor (extra / 2);
	self->base_below = (gint) (extra - self->base_above);
	self->base_wrap = (gint) extra;
}

/* ---------------------------------------------------------------- tags --- */

static GtkTextTag *
ensure_tag (GeditObsMdLive *self,
            const gchar    *name)
{
	GtkTextTagTable *table = gtk_text_buffer_get_tag_table (self->buffer);
	gchar *full = g_strconcat (TAG_PREFIX, name, NULL);
	GtkTextTag *tag = gtk_text_tag_table_lookup (table, full);

	if (tag == NULL)
	{
		tag = gtk_text_buffer_create_tag (self->buffer, full, NULL);
	}
	g_free (full);
	return tag;
}

static void
raise_top_tags (GeditObsMdLive *self)
{
	GtkTextTagTable *table = gtk_text_buffer_get_tag_table (self->buffer);
	gint top = gtk_text_tag_table_get_size (table) - 1;

	gtk_text_tag_set_priority (self->tag_link_url, top);
	gtk_text_tag_set_priority (self->tag_link_open, top);
	gtk_text_tag_set_priority (self->tag_tight, top);
	gtk_text_tag_set_priority (self->tag_cover, top);
	gtk_text_tag_set_priority (self->tag_pad, top);
	gtk_text_tag_set_priority (self->tag_collapse, top);
}

/* a tag made on demand (colors, spacings, CSS styles); kept until the
 * preview is disposed */
static GtkTextTag *
dyn_tag (GeditObsMdLive *self,
         const gchar    *name,
         gboolean       *created)
{
	GtkTextTag *tag = g_hash_table_lookup (self->dyn, name);

	if (created != NULL)
	{
		*created = tag == NULL;
	}
	if (tag == NULL)
	{
		tag = ensure_tag (self, name);
		g_hash_table_insert (self->dyn, g_strdup (name), tag);
		g_ptr_array_add (self->dyn_list, tag);
		raise_top_tags (self);
	}
	return tag;
}

static GtkTextTag *
fg_tag (GeditObsMdLive *self,
        const GdkRGBA  *c)
{
	gchar name[32];
	gboolean created;
	GtkTextTag *tag;

	g_snprintf (name, sizeof name, "fg-%02x%02x%02x%02x",
	            (guint) (c->red * 255 + 0.5), (guint) (c->green * 255 + 0.5),
	            (guint) (c->blue * 255 + 0.5), (guint) (c->alpha * 255 + 0.5));
	tag = dyn_tag (self, name, &created);
	if (created)
	{
		g_object_set (tag, "foreground-rgba", c, NULL);
	}
	return tag;
}

static GtkTextTag *
int_tag (GeditObsMdLive *self,
         const gchar    *kind,
         gint            value)
{
	gchar name[32];
	gboolean created;
	GtkTextTag *tag;

	g_snprintf (name, sizeof name, "%s-%d", kind, value);
	tag = dyn_tag (self, name, &created);
	if (created)
	{
		if (strcmp (kind, "ls") == 0)
		{
			g_object_set (tag, "letter-spacing", value * PANGO_SCALE, NULL);
		}
		else if (strcmp (kind, "pb") == 0)
		{
			g_object_set (tag, "pixels-below-lines", value, NULL);
		}
		else if (strcmp (kind, "pa") == 0)
		{
			g_object_set (tag, "pixels-above-lines", value, NULL);
		}
		else if (strcmp (kind, "lm") == 0)
		{
			g_object_set (tag, "left-margin", value, NULL);
		}
		else if (strcmp (kind, "hl") == 0 && value >= 1 && value <= 6)
		{
			/* Obsidian's highlight colors (--color-red … --color-purple),
			 * translucent like its default highlight; the text keeps the
			 * highlight's color */
			static const gchar *const hl[] = { "rgba(251,70,76,0.38)", "rgba(233,151,63,0.38)",
			                                   "rgba(224,222,113,0.38)", "rgba(68,207,110,0.38)",
			                                   "rgba(2,122,255,0.38)", "rgba(168,130,255,0.38)" };
			GdkRGBA bg;

			if (gdk_rgba_parse (&bg, hl[value - 1]))
			{
				g_object_set (tag, "background-rgba", &bg, NULL);
			}
		}
	}
	return tag;
}

static GtkTextTag *
css_tag (GeditObsMdLive       *self,
         const ObsMdTextStyle *st)
{
	gchar name[32];
	gboolean created;
	GtkTextTag *tag;

	g_snprintf (name, sizeof name, "css-%08x", obs_md_text_style_hash (st));
	tag = dyn_tag (self, name, &created);
	if (created)
	{
		if (st->set & OBS_MD_STYLE_FG)
		{
			GdkRGBA c = { (st->fg >> 24) / 255.0, ((st->fg >> 16) & 0xff) / 255.0,
			              ((st->fg >> 8) & 0xff) / 255.0, (st->fg & 0xff) / 255.0 };
			g_object_set (tag, "foreground-rgba", &c, NULL);
		}
		else if (st->set & OBS_MD_STYLE_MARK)
		{
			g_object_set (tag, "foreground-rgba", &self->pal.mark_fg, NULL);
		}
		else if (st->set & OBS_MD_STYLE_LINK)
		{
			g_object_set (tag, "foreground-rgba", &self->pal.accent, NULL);
		}
		if (st->set & OBS_MD_STYLE_BG)
		{
			GdkRGBA c = { (st->bg >> 24) / 255.0, ((st->bg >> 16) & 0xff) / 255.0,
			              ((st->bg >> 8) & 0xff) / 255.0, (st->bg & 0xff) / 255.0 };
			g_object_set (tag, "background-rgba", &c, NULL);
		}
		else if (st->set & OBS_MD_STYLE_MARK)
		{
			g_object_set (tag, "background-rgba", &self->pal.mark_bg, NULL);
		}
		if (st->set & OBS_MD_STYLE_WEIGHT)
		{
			g_object_set (tag, "weight", (gint) st->weight, NULL);
		}
		if (st->set & OBS_MD_STYLE_ITALIC)
		{
			g_object_set (tag, "style", st->italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL, NULL);
		}
		if (st->set & OBS_MD_STYLE_UNDERLINE)
		{
			g_object_set (tag, "underline", st->underline ? PANGO_UNDERLINE_SINGLE : PANGO_UNDERLINE_NONE, NULL);
		}
		if (st->set & OBS_MD_STYLE_STRIKE)
		{
			g_object_set (tag, "strikethrough", (gboolean) st->strike, NULL);
		}
		if (st->set & OBS_MD_STYLE_FAMILY)
		{
			g_object_set (tag, "family", st->family, NULL);
		}
		else if (st->set & OBS_MD_STYLE_MONO)
		{
			g_object_set (tag, "family", "Monospace", NULL);
		}
		if (st->set & OBS_MD_STYLE_SCALE)
		{
			g_object_set (tag, "scale", st->scale, NULL);
		}
		if (st->set & OBS_MD_STYLE_RISE)
		{
			g_object_set (tag, "rise", (gint) (st->rise * self->body_px * 0.35 * PANGO_SCALE), NULL);
		}
		if (st->set & OBS_MD_STYLE_ALIGN)
		{
			GtkJustification j = st->align == 'c' ? GTK_JUSTIFY_CENTER :
			                     st->align == 'r' ? GTK_JUSTIFY_RIGHT :
			                     st->align == 'j' ? GTK_JUSTIFY_FILL : GTK_JUSTIFY_LEFT;
			g_object_set (tag, "justification", j, NULL);
		}
	}
	return tag;
}

static void
create_tags (GeditObsMdLive *self)
{
	guint i;

	for (i = 0; i < OBS_MD_N_WHATS; i++)
	{
		gchar *n = g_strdup_printf ("w%u", i);
		self->tags[i] = ensure_tag (self, n);
		g_free (n);
	}
	for (i = 0; i < N_QUOTE_TAGS; i++)
	{
		gchar *n = g_strdup_printf ("quote-%u", i + 1);
		self->quote_tags[i] = ensure_tag (self, n);
		g_free (n);
	}
	self->tag_syn_italic = ensure_tag (self, "syn-italic");
	self->tag_syn_bold = ensure_tag (self, "syn-bold");
	self->tag_link_open = ensure_tag (self, "link-open");
	self->tag_link_url = ensure_tag (self, "link-url");
	self->tag_tight = ensure_tag (self, "tight");
	self->tag_pad = ensure_tag (self, "pad");
	self->tag_cover = ensure_tag (self, "cover");
	self->tag_collapse = ensure_tag (self, "collapse");
}

static void
raise_tags (GeditObsMdLive *self)
{
	GtkTextTagTable *table = gtk_text_buffer_get_tag_table (self->buffer);
	gint top = gtk_text_tag_table_get_size (table) - 1;
	guint i;
	static const guint low[] = {
		OBS_MD_PARAGRAPH, OBS_MD_FRONTMATTER, OBS_MD_TABLE, OBS_MD_CODE_BLOCK, OBS_MD_CALLOUT,
		OBS_MD_QUOTE, OBS_MD_LIST_GUIDE
	};

	/* paragraph-level styles, then text styles above the syntax
	 * highlighting, then colors made on demand, then the tags that hide */
	for (i = 0; i < G_N_ELEMENTS (low); i++)
	{
		gtk_text_tag_set_priority (self->tags[low[i]], top);
	}
	for (i = 0; i < N_QUOTE_TAGS; i++)
	{
		gtk_text_tag_set_priority (self->quote_tags[i], top);
	}
	for (i = 0; i < OBS_MD_N_WHATS; i++)
	{
		guint k;
		gboolean is_low = FALSE;

		for (k = 0; k < G_N_ELEMENTS (low); k++)
		{
			is_low = is_low || low[k] == i;
		}
		if (!is_low)
		{
			gtk_text_tag_set_priority (self->tags[i], top);
		}
	}
	gtk_text_tag_set_priority (self->tag_syn_italic, top);
	gtk_text_tag_set_priority (self->tag_syn_bold, top);
	for (i = 0; i < self->dyn_list->len; i++)
	{
		gtk_text_tag_set_priority (g_ptr_array_index (self->dyn_list, i), top);
	}
	raise_top_tags (self);
}

static void
reset_tag (GtkTextTag *tag)
{
	g_object_set (tag,
	              "foreground-set", FALSE, "background-set", FALSE, "weight-set", FALSE,
	              "style-set", FALSE, "underline-set", FALSE, "strikethrough-set", FALSE,
	              "family-set", FALSE, "scale-set", FALSE, "rise-set", FALSE,
	              "left-margin-set", FALSE, "right-margin-set", FALSE,
	              "pixels-above-lines-set", FALSE, "pixels-below-lines-set", FALSE,
	              "paragraph-background-set", FALSE, "justification-set", FALSE,
	              "letter-spacing-set", FALSE, "wrap-mode-set", FALSE,
	              NULL);
}

static void
apply_element_style (GtkTextTag           *tag,
                     const ObsMdTextStyle *st)
{
	if (st == NULL)
	{
		return;
	}
	if (st->set & OBS_MD_STYLE_FG)
	{
		GdkRGBA c = { (st->fg >> 24) / 255.0, ((st->fg >> 16) & 0xff) / 255.0,
		              ((st->fg >> 8) & 0xff) / 255.0, (st->fg & 0xff) / 255.0 };
		g_object_set (tag, "foreground-rgba", &c, NULL);
	}
	if (st->set & OBS_MD_STYLE_BG)
	{
		GdkRGBA c = { (st->bg >> 24) / 255.0, ((st->bg >> 16) & 0xff) / 255.0,
		              ((st->bg >> 8) & 0xff) / 255.0, (st->bg & 0xff) / 255.0 };
		g_object_set (tag, "background-rgba", &c, NULL);
	}
	if (st->set & OBS_MD_STYLE_WEIGHT)
	{
		g_object_set (tag, "weight", (gint) st->weight, NULL);
	}
	if (st->set & OBS_MD_STYLE_ITALIC)
	{
		g_object_set (tag, "style", st->italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL, NULL);
	}
	if (st->set & OBS_MD_STYLE_UNDERLINE)
	{
		g_object_set (tag, "underline", st->underline ? PANGO_UNDERLINE_SINGLE : PANGO_UNDERLINE_NONE, NULL);
	}
	if (st->set & OBS_MD_STYLE_STRIKE)
	{
		g_object_set (tag, "strikethrough", (gboolean) st->strike, NULL);
	}
	if (st->set & OBS_MD_STYLE_FAMILY)
	{
		g_object_set (tag, "family", st->family, NULL);
	}
	if (st->set & OBS_MD_STYLE_SCALE)
	{
		g_object_set (tag, "scale", st->scale, NULL);
	}
}

/* A task box takes the same room whatever its source ("[ ]", "[x]"):
 * the box and a gap after it. Its first character is covered and widened by
 * letter-spacing, the other two collapsed. */
static gint
checkbox_room (GeditObsMdLive *self)
{
	return (gint) ceil (self->body_px * 1.05 + self->body_px * 0.5);
}

static GtkTextTag *
checkbox_ls_tag (GeditObsMdLive *self)
{
	return int_tag (self, "ls", MAX (1, checkbox_room (self) - (gint) floor (self->bracket_w)));
}

/* A list item hangs: its marker at the left, its wrapped lines under its
 * text, as in Obsidian. The tag is made for the width of the visible part
 * of the marker. */
static GtkTextTag *
list_item_tag (GeditObsMdLive  *self,
               const ObsMdSpan *sp,
               guint            quote_level)
{
	GtkTextIter a;
	GtkTextIter b;
	gchar *prefix;
	GString *visible;
	gboolean box = (sp->aux & 0x80000000u) != 0;
	guint hs = sp->aux & 0xffff;
	guint hl = (sp->aux >> 16) & 0x7fff;
	guint i;
	PangoLayout *layout;
	PangoRectangle log;
	gint indent;
	gint margin;
	gchar name[48];
	gboolean created;
	GtkTextTag *tag;

	if (!iter_at (self, sp->start_line, 0, &a) || !iter_at (self, sp->start_line, MIN (sp->aux2, sp->end_col), &b))
	{
		return NULL;
	}
	prefix = gtk_text_buffer_get_text (self->buffer, &a, &b, TRUE);
	visible = g_string_new (NULL);
	for (i = 0; prefix[i] != '\0'; i++)
	{
		if (hl > 0 && i >= hs && i < hs + hl)
		{
			continue;
		}
		if (box && i >= hs + hl && i < hs + hl + 3)
		{
			/* the task box: its room is added below */
			continue;
		}
		g_string_append_c (visible, prefix[i] == '\t' ? ' ' : prefix[i]);
	}
	layout = gtk_widget_create_pango_layout (GTK_WIDGET (self->view), visible->str);
	pango_layout_set_font_description (layout, self->body_font);
	pango_layout_get_pixel_extents (layout, NULL, &log);
	g_object_unref (layout);
	g_string_free (visible, TRUE);
	g_free (prefix);
	indent = log.width;
	if (box)
	{
		indent += checkbox_room (self);
	}
	if (quote_level > 100)
	{
		margin = CALLOUT_INDENT + (gint) (quote_level - 101) * QUOTE_STEP;
	}
	else
	{
		margin = quote_level > 0 ? (self->pal.obsidianite ? QUOTE_INDENT_OBS : QUOTE_INDENT) + (gint) (quote_level - 1) * QUOTE_STEP : 0;
	}
	/* Pango: a negative indent leaves the first line at the margin and
	 * indents the following ones by its amount */
	g_snprintf (name, sizeof name, "li-%d-%d", margin + 10, indent);
	tag = dyn_tag (self, name, &created);
	if (created)
	{
		g_object_set (tag, "left-margin", margin + 10, "indent", -indent, NULL);
	}
	return tag;
}

static const gchar *
mono_family (void)
{
	return "Monospace";
}

static void
style_tags (GeditObsMdLive *self)
{
	/* measured on Obsidian with Obsidianite (cap heights 18 17 16 13 12 12 px
	 * at a 12 px body cap) */
	static const gdouble scales[6] = { 1.5, 1.42, 1.33, 1.08, 1.0, 1.0 };
	Pal *c = &self->pal;
	GdkRGBA transparent = { 0, 0, 0, 0 };
	guint i;

	load_palette (self);
	update_metrics (self);

	for (i = 0; i < OBS_MD_N_WHATS; i++)
	{
		reset_tag (self->tags[i]);
	}

	for (i = 0; i < 6; i++)
	{
		g_object_set (self->tags[OBS_MD_H1 + i],
		              "weight", 600,
		              "scale", scales[i],
		              "foreground-rgba", i == 0 ? &c->h1 : &c->heading,
		              NULL);
	}
	g_object_set (self->tags[OBS_MD_HEADING_MARK], "foreground-rgba", &c->heading_mark, NULL);
	g_object_set (self->tags[OBS_MD_EMPH], "style", PANGO_STYLE_ITALIC, NULL);
	g_object_set (self->tags[OBS_MD_STRONG], "weight", PANGO_WEIGHT_BOLD, NULL);
	if (c->obsidianite)
	{
		g_object_set (self->tags[OBS_MD_EMPH], "foreground-rgba", &c->em, NULL);
		g_object_set (self->tags[OBS_MD_STRONG], "foreground-rgba", &c->strong_a, NULL);
	}
	g_object_set (self->tags[OBS_MD_STRIKE], "strikethrough", TRUE, NULL);
	g_object_set (self->tags[OBS_MD_CODE],
	              "family", mono_family (),
	              "scale", 0.875,
	              "foreground-rgba", &c->code_fg,
	              NULL);
	g_object_set (self->tags[OBS_MD_CODE_BLOCK],
	              "family", mono_family (),
	              "scale", 0.875,
	              "foreground-rgba", &c->code_block_fg,
	              "left-margin", CODE_PAD,
	              "right-margin", CODE_PAD,
	              NULL);
	g_object_set (self->tags[OBS_MD_QUOTE], "foreground-rgba", &c->quote, NULL);
	/* Obsidianite: every line of a quote is a padded row of its own,
	 * divided by a rule, with the text close to the border */
	g_object_set (self->tags[OBS_MD_QUOTE],
	              "pixels-above-lines", c->obsidianite ? (gint) (self->body_px * 0.9 + 0.5) : 0,
	              "pixels-below-lines", c->obsidianite ? (gint) (self->body_px * 0.9 + 0.5) : 0,
	              NULL);
	for (i = 0; i < N_QUOTE_TAGS; i++)
	{
		g_object_set (self->quote_tags[i], "left-margin",
		              (c->obsidianite ? QUOTE_INDENT_OBS : QUOTE_INDENT) + (gint) i * QUOTE_STEP, NULL);
	}
	g_object_set (self->tags[OBS_MD_CALLOUT], "right-margin", 12, NULL);
	g_object_set (self->tags[OBS_MD_LINK], "foreground-rgba", &c->link, NULL);
	if (!c->obsidianite)
	{
		g_object_set (self->tags[OBS_MD_LINK], "underline", PANGO_UNDERLINE_SINGLE, NULL);
		g_object_set (self->tags[OBS_MD_WIKILINK], "underline", PANGO_UNDERLINE_SINGLE, NULL);
	}
	g_object_set (self->tags[OBS_MD_WIKILINK], "foreground-rgba", &c->link, NULL);
	g_object_set (self->tags[OBS_MD_LINK_BLOCKED],
	              "foreground-rgba", &c->blocked,
	              "strikethrough", TRUE,
	              NULL);
	g_object_set (self->tags[OBS_MD_IMAGE_ALT],
	              "foreground-rgba", &c->caption,
	              "style", PANGO_STYLE_ITALIC,
	              NULL);
	g_object_set (self->tags[OBS_MD_HTML], "family", mono_family (), "scale", 0.875, "foreground-rgba", &c->rawhtml, NULL);
	g_object_set (self->tags[OBS_MD_TABLE], "family", mono_family (), "scale", 0.875, NULL);
	g_object_set (self->tags[OBS_MD_TABLE_HEADER], "weight", 600, NULL);
	g_object_set (self->tags[OBS_MD_MARKUP_DIM], "foreground-rgba", &c->markup, NULL);
	g_object_set (self->tags[OBS_MD_MARKUP], "foreground-rgba", &c->markup, NULL);
	/* footnotes as in Obsidian: "[1]" in the accent color; the label of a
	 * definition raised and small in the sub-accent */
	g_object_set (self->tags[OBS_MD_FOOTNOTE_REF], "foreground-rgba", &c->accent, NULL);
	g_object_set (self->tags[OBS_MD_FOOTNOTE_DEF],
	              "foreground-rgba", &c->heading_rule,
	              "scale", 0.7,
	              "rise", (gint) (self->body_px * 0.38) * PANGO_SCALE,
	              NULL);
	/* "[text]" that is no link yet, "[text]: url" */
	g_object_set (self->tags[OBS_MD_REF_TEXT], "foreground-rgba", &c->accent, NULL);
	/* a link shown with its markup (Obsidian: accent text, the
	 * destination dim and underlined) */
	g_object_set (self->tag_link_open,
	              "foreground-rgba", &c->accent,
	              "underline", PANGO_UNDERLINE_NONE,
	              NULL);
	g_object_set (self->tag_link_url, "underline", PANGO_UNDERLINE_SINGLE, NULL);
	g_object_set (self->tags[OBS_MD_REF_URL],
	              "foreground-rgba", &c->markup,
	              "underline", PANGO_UNDERLINE_SINGLE,
	              NULL);
	g_object_set (self->tags[OBS_MD_TASK_DONE],
	              "foreground-rgba", &c->task_done,
	              "strikethrough", TRUE,
	              NULL);
	g_object_set (self->tags[OBS_MD_HIGHLIGHT],
	              "foreground-rgba", &c->mark_fg,
	              "background-rgba", &c->mark_bg,
	              NULL);
	g_object_set (self->tags[OBS_MD_TAG],
	              "foreground-rgba", &c->tag_fg,
	              "style", PANGO_STYLE_ITALIC,
	              "scale", 0.86,
	              "weight", 500,
	              NULL);
	g_object_set (self->tags[OBS_MD_COMMENT], "foreground-rgba", &c->comment, NULL);
	g_object_set (self->tags[OBS_MD_CALLOUT_TITLE], "weight", 600, NULL);
	g_object_set (self->tags[OBS_MD_LIST_NUMBER], "foreground-rgba", &c->number, NULL);
	g_object_set (self->tags[OBS_MD_MATH_SOURCE],
	              "family", mono_family (),
	              "scale", 0.875,
	              "foreground-rgba", &c->math,
	              NULL);
	g_object_set (self->tags[OBS_MD_FRONTMATTER],
	              "family", mono_family (),
	              "scale", 0.875,
	              "foreground-rgba", &c->prop_key,
	              NULL);
	g_object_set (self->tag_syn_italic, "style", PANGO_STYLE_ITALIC, NULL);
	g_object_set (self->tag_syn_bold, "weight", PANGO_WEIGHT_BOLD, NULL);
	g_object_set (self->tag_collapse,
	              "scale", 0.001,
	              "foreground-rgba", &transparent,
	              NULL);
	g_object_set (self->tag_pad,
	              "scale", 0.001,
	              "foreground-rgba", &transparent,
	              "letter-spacing", 5 * PANGO_SCALE,
	              NULL);
	g_object_set (self->tag_cover, "foreground-rgba", &transparent, NULL);
	g_object_set (self->tag_tight,
	              "pixels-above-lines", 0,
	              "pixels-below-lines", 0,
	              "pixels-inside-wrap", 0,
	              NULL);

	/* <style> rules for Markdown elements */
	if (self->model != NULL)
	{
		for (i = 0; i < OBS_MD_N_WHATS; i++)
		{
			apply_element_style (self->tags[i], self->model->element_styles[i]);
		}
	}
}

/* ------------------------------------------------------ lines renderer --- */

/* The line numbers while the live preview is shown: a line number sits on
 * the baseline of the first visible character of its line (collapsed markup
 * has no height), in a smaller font, and lines drawn as part of an object
 * (frontmatter, the rows of a table after the first) have none. */

#define GEDIT_TYPE_OBS_LINES_RENDERER (gedit_obs_lines_renderer_get_type ())
G_DECLARE_FINAL_TYPE (GeditObsLinesRenderer, gedit_obs_lines_renderer, GEDIT, OBS_LINES_RENDERER, GtkSourceGutterRenderer)

struct _GeditObsLinesRenderer
{
	GtkSourceGutterRenderer parent_instance;
	GeditObsMdLive *live;   /* weak */
	PangoLayout *layout;
	gint digits;
	gint cursor_line;
	/* where the baseline of each line sits below its top, kept while
	 * nothing changes the layout: asking the text view lays the line out
	 * again (GtkTextLayout keeps one line display), for every line of the
	 * gutter at every frame of a scroll (1.3.0, D-PERF-6) */
	GArray *base_cache;      /* BaseCache, indexed by line */
	GHashTable *nums;        /* line + 1 → PangoLayout of its number (shaped once) */
};

typedef struct
{
	guint gen;               /* 0: unknown */
	gint dy;                 /* loc.y - line_y */
	gint h;                  /* loc.height */
} BaseCache;

G_DEFINE_TYPE (GeditObsLinesRenderer, gedit_obs_lines_renderer, GTK_SOURCE_TYPE_GUTTER_RENDERER)

static void layout_changed (GeditObsMdLive *self);

static void
lines_renderer_measure (GeditObsLinesRenderer *r)
{
	GeditObsMdLive *live = r->live;
	gint lines;
	gint digits = 1;
	PangoFontDescription *fd;
	PangoRectangle log;
	gchar *sample;

	if (live == NULL || live->view == NULL)
	{
		return;
	}
	lines = gtk_text_buffer_get_line_count (live->buffer);
	while (lines >= 10)
	{
		lines /= 10;
		digits++;
	}
	digits = MAX (digits, 2);
	g_clear_object (&r->layout);
	r->layout = gtk_widget_create_pango_layout (GTK_WIDGET (live->view), NULL);
	fd = pango_font_description_copy (live->body_font);
	pango_font_description_set_absolute_size (fd, MAX (live->body_px * 0.74, 8.0) * PANGO_SCALE);
	pango_layout_set_font_description (r->layout, fd);
	pango_font_description_free (fd);
	sample = g_strnfill (digits, '0');
	pango_layout_set_text (r->layout, sample, -1);
	g_free (sample);
	pango_layout_get_pixel_extents (r->layout, NULL, &log);
	r->digits = digits;
	g_hash_table_remove_all (r->nums);
	layout_changed (live);
	gtk_source_gutter_renderer_set_size (GTK_SOURCE_GUTTER_RENDERER (r), log.width + 2 * 10);
}

static gboolean
line_number_hidden (GeditObsMdLive *live,
                    gint            line)
{
	GtkTextIter it;

	if (live->line_flags == NULL || line < 0 || (guint) line >= live->n_line_flags ||
	    !(live->line_flags[line] & LINE_NO_NUMBER))
	{
		return FALSE;
	}
	/* hidden only while the object is drawn: a revealed block (cursor in
	 * the table, front matter, formula) shows its source with numbers */
	gtk_text_buffer_get_iter_at_line (live->buffer, &it, line);
	return gtk_text_iter_has_tag (&it, live->tag_collapse) || gtk_text_iter_has_tag (&it, live->tag_cover);
}

static void
lines_renderer_draw (GtkSourceGutterRenderer      *renderer,
                     cairo_t                      *cr,
                     GdkRectangle                 *background_area,
                     GdkRectangle                 *cell_area,
                     GtkTextIter                  *start,
                     GtkTextIter                  *end,
                     GtkSourceGutterRendererState  state)
{
	GeditObsLinesRenderer *r = GEDIT_OBS_LINES_RENDERER (renderer);
	GeditObsMdLive *live = r->live;
	GtkTextView *tv;
	GtkTextIter it;
	GdkRectangle loc;
	gint line;
	gint line_y;
	gint line_h;
	gint k;
	gchar num[16];
	PangoRectangle log;
	gint baseline;
	gint text_baseline;
	gboolean found = FALSE;
	PangoLayout *nl;

	GTK_SOURCE_GUTTER_RENDERER_CLASS (gedit_obs_lines_renderer_parent_class)->draw (renderer, cr, background_area,
	                                                                                cell_area, start, end, state);
	if (live == NULL || live->view == NULL || r->layout == NULL)
	{
		return;
	}
	tv = GTK_TEXT_VIEW (live->view);
	line = gtk_text_iter_get_line (start);
	gtk_text_view_get_line_yrange (tv, start, &line_y, &line_h);
	if (line_h < 6 || line_number_hidden (live, line))
	{
		return;
	}

	{
		BaseCache *bc = NULL;

		if (r->base_cache != NULL && line >= 0 && line < 4000000)
		{
			if ((guint) line >= r->base_cache->len)
			{
				g_array_set_size (r->base_cache, line + 256);
			}
			bc = &g_array_index (r->base_cache, BaseCache, line);
		}
		if (bc != NULL && bc->gen == live->layout_gen)
		{
			loc.y = line_y + bc->dy;
			loc.height = bc->h;
		}
		else
		{
			/* the first character that is not collapsed */
			it = *start;
			for (k = 0; k < MAX_LINE_SCAN && !gtk_text_iter_ends_line (&it); k++)
			{
				if (!gtk_text_iter_has_tag (&it, live->tag_collapse) && !gtk_text_iter_has_tag (&it, live->tag_pad))
				{
					found = TRUE;
					break;
				}
				gtk_text_iter_forward_char (&it);
			}
			if (!found)
			{
				it = *start;
			}
			/* GtkTextLayout keeps the display of one line only: asking
			 * for a place in a very long line here and for other lines
			 * elsewhere lays it out again at every redraw (a 500 KiB
			 * line: about a second each, at every blink of the cursor).
			 * Such a line gets its number at its top. */
			if (gtk_text_iter_get_chars_in_line (start) > LONG_LINE_CHARS)
			{
				loc.y = line_y;
				loc.height = 0;
			}
			else
			{
				gtk_text_view_get_iter_location (tv, &it, &loc);
			}
			if (bc != NULL)
			{
				bc->gen = live->layout_gen;
				bc->dy = loc.y - line_y;
				bc->h = loc.height;
			}
		}
	}
	if (loc.height < 4)
	{
		loc.y = line_y;
		loc.height = MIN (line_h, (gint) live->line_h0);
	}

	nl = g_hash_table_lookup (r->nums, GINT_TO_POINTER (line + 1));
	if (nl == NULL)
	{
		if (g_hash_table_size (r->nums) >= 1024)
		{
			g_hash_table_remove_all (r->nums);
		}
		nl = pango_layout_copy (r->layout);
		g_snprintf (num, sizeof num, "%d", line + 1);
		pango_layout_set_text (nl, num, -1);
		g_hash_table_insert (r->nums, GINT_TO_POINTER (line + 1), nl);
	}
	pango_layout_get_pixel_extents (nl, NULL, &log);
	baseline = pango_layout_get_baseline (nl) / PANGO_SCALE;
	/* the baseline of the text line: the bottom of its first display line
	 * less the descent of its font */
	text_baseline = loc.y + loc.height - (gint) (loc.height * 0.24);

	if (line >= live->act_first && line <= live->act_last)
	{
		gdk_cairo_set_source_rgba (cr, &live->pal.line_num_cur);
	}
	else
	{
		gdk_cairo_set_source_rgba (cr, &live->pal.line_num);
	}
	cairo_move_to (cr,
	               cell_area->x + cell_area->width - log.width - 8,
	               background_area->y + (text_baseline - line_y) - baseline);
	pango_cairo_show_layout (cr, nl);
}

static void
lines_renderer_dispose (GObject *object)
{
	GeditObsLinesRenderer *r = GEDIT_OBS_LINES_RENDERER (object);

	g_clear_object (&r->layout);
	g_clear_pointer (&r->base_cache, g_array_unref);
	g_clear_pointer (&r->nums, g_hash_table_unref);
	if (r->live != NULL)
	{
		g_object_remove_weak_pointer (G_OBJECT (r->live), (gpointer *) &r->live);
		r->live = NULL;
	}
	G_OBJECT_CLASS (gedit_obs_lines_renderer_parent_class)->dispose (object);
}

static void
gedit_obs_lines_renderer_class_init (GeditObsLinesRendererClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);
	GtkSourceGutterRendererClass *renderer_class = GTK_SOURCE_GUTTER_RENDERER_CLASS (klass);

	object_class->dispose = lines_renderer_dispose;
	renderer_class->draw = lines_renderer_draw;
}

static void
gedit_obs_lines_renderer_init (GeditObsLinesRenderer *r)
{
	r->base_cache = g_array_new (FALSE, TRUE, sizeof (BaseCache));
	r->nums = g_hash_table_new_full (NULL, NULL, NULL, g_object_unref);
}

/* the native line numbers renderer of the view, if it has one */
static GtkSourceGutterRenderer *
find_native_lines (GeditObsMdLive *self)
{
	GtkSourceGutter *gutter = gtk_source_view_get_gutter (self->view, GTK_TEXT_WINDOW_LEFT);
	GdkWindow *win = gtk_text_view_get_window (GTK_TEXT_VIEW (self->view), GTK_TEXT_WINDOW_LEFT);
	gint width = win != NULL ? gdk_window_get_width (win) : 0;
	gint x;

	for (x = 0; x < width; x++)
	{
		GtkSourceGutterRenderer *r = gtk_source_gutter_get_renderer_at_pos (gutter, x, 0);

		if (r != NULL && g_strcmp0 (G_OBJECT_TYPE_NAME (r), "GtkSourceGutterRendererLines") == 0)
		{
			return r;
		}
	}
	return NULL;
}

static void
lines_renderer_update (GeditObsMdLive *self)
{
	gboolean want = self->shown && self->view != NULL &&
	                gtk_source_view_get_show_line_numbers (self->view) &&
	                gtk_widget_get_realized (GTK_WIDGET (self->view));
	GtkSourceGutter *gutter;

	if (self->view == NULL)
	{
		return;
	}
	gutter = gtk_source_view_get_gutter (self->view, GTK_TEXT_WINDOW_LEFT);
	if (want)
	{
		if (self->native_lines == NULL)
		{
			self->native_lines = find_native_lines (self);
			if (self->native_lines != NULL)
			{
				g_object_add_weak_pointer (G_OBJECT (self->native_lines), (gpointer *) &self->native_lines);
			}
		}
		if (self->native_lines != NULL)
		{
			gtk_source_gutter_renderer_set_visible (self->native_lines, FALSE);
		}
		if (self->lines == NULL)
		{
			GeditObsLinesRenderer *r = g_object_ref_sink (g_object_new (GEDIT_TYPE_OBS_LINES_RENDERER, NULL));

			r->live = self;
			g_object_add_weak_pointer (G_OBJECT (self), (gpointer *) &r->live);
			self->lines = GTK_SOURCE_GUTTER_RENDERER (r);
			gtk_source_gutter_insert (gutter, self->lines, GTK_SOURCE_VIEW_GUTTER_POSITION_LINES);
		}
		lines_renderer_measure (GEDIT_OBS_LINES_RENDERER (self->lines));
		gtk_source_gutter_renderer_set_visible (self->lines, TRUE);
		gtk_source_gutter_renderer_queue_draw (self->lines);
	}
	else
	{
		if (self->lines != NULL)
		{
			gtk_source_gutter_remove (gutter, self->lines);
			g_clear_object (&self->lines);
		}
		if (self->native_lines != NULL)
		{
			gtk_source_gutter_renderer_set_visible (self->native_lines,
			                                        gtk_source_view_get_show_line_numbers (self->view));
			g_object_remove_weak_pointer (G_OBJECT (self->native_lines), (gpointer *) &self->native_lines);
			self->native_lines = NULL;
		}
	}
}

/* The other renderers of the left gutter (marks) align on the top of the
 * line while shown, instead of its first character (D-MD-7). */
typedef struct
{
	GtkSourceGutterRenderer *renderer;   /* weak */
	GtkSourceGutterRendererAlignmentMode mode;
	gfloat xalign;
	gfloat yalign;
} GutterSaved;

static void
gutter_saved_free (gpointer data)
{
	GutterSaved *g = data;

	if (g->renderer != NULL)
	{
		g_object_remove_weak_pointer (G_OBJECT (g->renderer), (gpointer *) &g->renderer);
	}
	g_free (g);
}

static void
gutter_align (GeditObsMdLive *self)
{
	GtkSourceGutter *gutter;
	GdkWindow *win;
	gint width;
	gint x;

	if (self->view == NULL || !gtk_widget_get_realized (GTK_WIDGET (self->view)))
	{
		return;
	}
	lines_renderer_update (self);
	gutter = gtk_source_view_get_gutter (self->view, GTK_TEXT_WINDOW_LEFT);
	win = gtk_text_view_get_window (GTK_TEXT_VIEW (self->view), GTK_TEXT_WINDOW_LEFT);
	width = win != NULL ? gdk_window_get_width (win) : 0;
	if (self->gutter_saved == NULL)
	{
		self->gutter_saved = g_ptr_array_new_with_free_func (gutter_saved_free);
	}
	for (x = 0; x < width; x++)
	{
		GtkSourceGutterRenderer *r = gtk_source_gutter_get_renderer_at_pos (gutter, x, 0);
		GutterSaved *g;
		guint i;
		gboolean known = FALSE;

		if (r == NULL || r == self->lines || r == self->native_lines)
		{
			continue;
		}
		for (i = 0; i < self->gutter_saved->len && !known; i++)
		{
			known = ((GutterSaved *) g_ptr_array_index (self->gutter_saved, i))->renderer == r;
		}
		if (known)
		{
			continue;
		}
		g = g_new0 (GutterSaved, 1);
		g->renderer = r;
		g_object_add_weak_pointer (G_OBJECT (r), (gpointer *) &g->renderer);
		g->mode = gtk_source_gutter_renderer_get_alignment_mode (r);
		gtk_source_gutter_renderer_get_alignment (r, &g->xalign, &g->yalign);
		g_ptr_array_add (self->gutter_saved, g);
		gtk_source_gutter_renderer_set_alignment_mode (r, GTK_SOURCE_GUTTER_RENDERER_ALIGNMENT_MODE_CELL);
		gtk_source_gutter_renderer_set_alignment (r, g->xalign, 0.0);
	}
}

static void
gutter_restore (GeditObsMdLive *self)
{
	guint i;

	lines_renderer_update (self);
	if (self->gutter_saved == NULL)
	{
		return;
	}
	for (i = 0; i < self->gutter_saved->len; i++)
	{
		GutterSaved *g = g_ptr_array_index (self->gutter_saved, i);

		if (g->renderer != NULL)
		{
			gtk_source_gutter_renderer_set_alignment_mode (g->renderer, g->mode);
			gtk_source_gutter_renderer_set_alignment (g->renderer, g->xalign, g->yalign);
		}
	}
	g_ptr_array_set_size (self->gutter_saved, 0);
}

/* ---------------------------------------------------------- view state --- */

static void
update_title (GeditObsMdLive *self)
{
	gchar *name = NULL;
	gboolean want;

	g_clear_object (&self->title_layout);
	g_clear_pointer (&self->title, g_free);
	want = self->view_saved && self->view != NULL &&
	       g_settings_get_boolean (self->settings, GEDIT_OBS_KEY_MARKDOWN_INLINE_TITLE);
	if (want && self->file != NULL)
	{
		name = tepl_file_get_short_name (self->file);
	}
	if (name != NULL && name[0] != '\0')
	{
		gchar *dot = strrchr (name, '.');
		PangoFontDescription *fd;

		if (dot != NULL && dot != name &&
		    (g_ascii_strcasecmp (dot, ".md") == 0 || g_ascii_strcasecmp (dot, ".markdown") == 0))
		{
			*dot = '\0';
		}
		self->title = name;
		name = NULL;
		self->title_layout = gtk_widget_create_pango_layout (GTK_WIDGET (self->view), self->title);
		fd = pango_font_description_copy (self->body_font);
		pango_font_description_set_absolute_size (fd, self->body_px * (28.0 / 18) * PANGO_SCALE);
		pango_font_description_set_weight (fd, 700);
		pango_layout_set_font_description (self->title_layout, fd);
		pango_layout_set_ellipsize (self->title_layout, PANGO_ELLIPSIZE_END);
		pango_font_description_free (fd);
	}
	g_free (name);
	if (self->view != NULL && self->view_saved)
	{
		gint space = 0;

		if (self->title_layout != NULL)
		{
			PangoRectangle log;

			pango_layout_get_pixel_extents (self->title_layout, NULL, &log);
			space = log.height + (gint) (self->body_px * 1.6);
		}
		self->title_space = space;
		gtk_text_view_set_top_margin (GTK_TEXT_VIEW (self->view), self->saved_top + space);
	}
}

static void
view_state_apply (GeditObsMdLive *self)
{
	GtkTextView *tv;

	if (self->view == NULL)
	{
		return;
	}
	tv = GTK_TEXT_VIEW (self->view);
	if (!self->view_saved)
	{
		self->saved_above = gtk_text_view_get_pixels_above_lines (tv);
		self->saved_below = gtk_text_view_get_pixels_below_lines (tv);
		self->saved_wrap = gtk_text_view_get_pixels_inside_wrap (tv);
		self->saved_top = gtk_text_view_get_top_margin (tv);
		self->saved_highlight = gtk_source_buffer_get_highlight_syntax (GTK_SOURCE_BUFFER (self->buffer));
		self->view_saved = TRUE;
	}

	/* body_font comes from the settings (update_metrics): it must be
	 * current before the CSS is made (on the first show it was still
	 * NULL, and the view kept the editor font) */
	update_metrics (self);

	/* the Markdown font, for the text only (the gutter keeps the editor
	 * font); the source mode shows the editor font */
	if (self->font_css == NULL)
	{
		self->font_css = gtk_css_provider_new ();
		gtk_style_context_add_provider (gtk_widget_get_style_context (GTK_WIDGET (self->view)),
		                                GTK_STYLE_PROVIDER (self->font_css),
		                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 2);
	}
	{
		gchar *decl = g_settings_get_boolean (self->settings, GEDIT_OBS_KEY_MARKDOWN_FONT_CUSTOM) &&
		              self->body_font != NULL
		              ? tepl_pango_font_description_to_css (self->body_font) : g_strdup ("");
		/* the default attributes of a GtkTextView come from its own node
		 * (its gutters' nodes keep the editor font of Tepl's rule) */
		gchar *css = g_strdup_printf ("textview { %s }", decl);

		gtk_css_provider_load_from_data (self->font_css, css, -1, NULL);
		g_free (css);
		g_free (decl);
	}
	/* the font of the view may have changed the metrics */
	update_metrics (self);
	ce_update_css (self);
	gtk_text_view_set_pixels_above_lines (tv, self->base_above);
	gtk_text_view_set_pixels_below_lines (tv, self->base_below);
	gtk_text_view_set_pixels_inside_wrap (tv, self->base_wrap);
	/* the preview colors its markup itself */
	gtk_source_buffer_set_highlight_syntax (GTK_SOURCE_BUFFER (self->buffer), FALSE);
	update_title (self);
}

static void
view_state_restore (GeditObsMdLive *self)
{
	GtkTextView *tv;

	if (self->view == NULL || !self->view_saved)
	{
		return;
	}
	tv = GTK_TEXT_VIEW (self->view);
	if (self->font_css != NULL)
	{
		gtk_style_context_remove_provider (gtk_widget_get_style_context (GTK_WIDGET (self->view)),
		                                   GTK_STYLE_PROVIDER (self->font_css));
		g_clear_object (&self->font_css);
	}
	gtk_text_view_set_pixels_above_lines (tv, self->saved_above);
	gtk_text_view_set_pixels_below_lines (tv, self->saved_below);
	gtk_text_view_set_pixels_inside_wrap (tv, self->saved_wrap);
	gtk_text_view_set_top_margin (tv, self->saved_top);
	gtk_source_buffer_set_highlight_syntax (GTK_SOURCE_BUFFER (self->buffer), self->saved_highlight);
	self->view_saved = FALSE;
	g_clear_object (&self->title_layout);
	g_clear_pointer (&self->title, g_free);
	self->title_space = 0;
}

static gint
text_width (GeditObsMdLive *self)
{
	GdkRectangle vis;

	if (self->view == NULL)
	{
		return 600;
	}
	gtk_text_view_get_visible_rect (GTK_TEXT_VIEW (self->view), &vis);
	return MAX (vis.width - gtk_text_view_get_left_margin (GTK_TEXT_VIEW (self->view)) -
	            gtk_text_view_get_right_margin (GTK_TEXT_VIEW (self->view)), 120);
}

/* -------------------------------------------------------------- objects --- */

static void
obj_free (gpointer data)
{
	Obj *o = data;
	guint i;

	if (o->math != NULL)
	{
		obs_math_free (o->math);
	}
	if (o->cells != NULL)
	{
		for (i = 0; i < o->nrows * o->ncols; i++)
		{
			g_clear_object (&o->cells[i]);
		}
		g_free (o->cells);
	}
	g_free (o->colw);
	g_free (o->rowh);
	g_free (o->align);
	if (o->keys != NULL)
	{
		for (i = 0; i < o->nrows; i++)
		{
			g_clear_object (&o->keys[i]);
			g_clear_object (&o->vals[i]);
			if (o->items[i] != NULL)
			{
				g_ptr_array_unref (o->items[i]);
			}
		}
		g_free (o->keys);
		g_free (o->vals);
		g_free (o->items);
	}
	g_free (o->types);
	g_free (o->proph);
	g_clear_object (&o->ptitle);
	g_clear_object (&o->pixbuf);
	g_free (o->message);
	g_clear_object (&o->msg_layout);
	g_clear_object (&o->ctitle);
	g_clear_object (&o->lang);
	g_free (o);
}

static PangoLayout *
body_layout (GeditObsMdLive *self,
             gdouble         scale,
             gint            weight)
{
	PangoLayout *layout = gtk_widget_create_pango_layout (GTK_WIDGET (self->view), NULL);
	PangoFontDescription *fd = pango_font_description_copy (self->body_font);

	pango_font_description_set_absolute_size (fd, self->body_px * scale * PANGO_SCALE);
	if (weight > 0)
	{
		pango_font_description_set_weight (fd, weight);
	}
	pango_layout_set_font_description (layout, fd);
	pango_font_description_free (fd);
	return layout;
}

static gchar *
color_hex (const GdkRGBA *c)
{
	return g_strdup_printf ("#%02x%02x%02x", (guint) (c->red * 255 + 0.5),
	                        (guint) (c->green * 255 + 0.5), (guint) (c->blue * 255 + 0.5));
}

/* replaces the model's color names (@code …) by colors of the theme */
static gchar *
resolve_markup_colors (GeditObsMdLive *self,
                       const gchar    *markup)
{
	const struct { const gchar *name; const GdkRGBA *c; gboolean bg; } map[] = {
		{ "\"@codebg\"", &self->pal.code_bg, TRUE },
		{ "\"@code\"", &self->pal.code_fg, FALSE },
		{ "\"@link\"", &self->pal.accent, FALSE },
		{ "\"@strong\"", &self->pal.strong_a, FALSE },
		{ "\"@em\"", &self->pal.em, FALSE },
		{ "\"@markbg\"", &self->pal.mark_bg, TRUE },
		{ "\"@mark\"", &self->pal.mark_fg, FALSE },
		{ "\"@tagbg\"", &self->pal.tag_bg, TRUE },
		{ "\"@tag\"", &self->pal.tag_fg, FALSE },
	};
	gchar *out = g_strdup (markup);
	guint i;

	for (i = 0; i < G_N_ELEMENTS (map); i++)
	{
		if (strstr (out, map[i].name) != NULL)
		{
			GdkRGBA c = map[i].bg ? over (map[i].c, &self->pal.bg) : *map[i].c;
			gchar *hex = color_hex (&c);
			gchar *q = g_strdup_printf ("\"%s\"", hex);
			gchar **parts = g_strsplit (out, map[i].name, -1);

			g_free (out);
			out = g_strjoinv (q, parts);
			g_strfreev (parts);
			g_free (q);
			g_free (hex);
		}
	}
	return out;
}

static void
layout_table (GeditObsMdLive *self,
              Obj            *o,
              ObsMdBlock     *b,
              gint            width)
{
	guint r;
	guint k;
	gdouble *natural;
	gdouble *minw;
	gdouble total = 0;
	gdouble avail = MAX (width - 4, 100);

	if (o->cells == NULL)
	{
		o->nrows = b->n_rows;
		o->ncols = b->n_cols;
		o->cells = g_new0 (PangoLayout *, o->nrows * o->ncols);
		o->align = g_strdup (b->align);
		for (r = 0; r < o->nrows; r++)
		{
			for (k = 0; k < o->ncols; k++)
			{
				const gchar *src = r * o->ncols + k < b->cells->len ? g_ptr_array_index (b->cells, r * o->ncols + k) : "";
				gchar *markup = resolve_markup_colors (self, src);
				PangoLayout *l = body_layout (self, 1.0, r == 0 ? 600 : 0);

				if (!pango_parse_markup (markup, -1, 0, NULL, NULL, NULL, NULL))
				{
					gchar *esc = g_markup_escape_text (src, -1);

					g_free (markup);
					markup = esc;
				}
				pango_layout_set_markup (l, markup, -1);
				pango_layout_set_wrap (l, PANGO_WRAP_WORD_CHAR);
				pango_layout_set_alignment (l, o->align[k] == 'c' ? PANGO_ALIGN_CENTER :
				                               o->align[k] == 'r' ? PANGO_ALIGN_RIGHT : PANGO_ALIGN_LEFT);
				o->cells[r * o->ncols + k] = l;
				g_free (markup);
			}
		}
	}
	g_free (o->colw);
	g_free (o->rowh);
	o->colw = g_new0 (gdouble, o->ncols);
	o->rowh = g_new0 (gdouble, o->nrows);
	natural = g_new0 (gdouble, o->ncols);
	minw = g_new0 (gdouble, o->ncols);
	for (k = 0; k < o->ncols; k++)
	{
		for (r = 0; r < o->nrows; r++)
		{
			PangoLayout *l = o->cells[r * o->ncols + k];
			PangoRectangle log;

			pango_layout_set_width (l, -1);
			pango_layout_get_pixel_extents (l, NULL, &log);
			natural[k] = MAX (natural[k], log.width + 2 * TABLE_PAD_X);
		}
		minw[k] = MIN (natural[k], 5 * self->body_px);
		total += natural[k];
	}
	if (total > avail)
	{
		/* shrink the wide columns first, never below their minimum */
		gdouble excess = total - avail;
		gdouble shrinkable = 0;

		for (k = 0; k < o->ncols; k++)
		{
			shrinkable += natural[k] - minw[k];
		}
		for (k = 0; k < o->ncols; k++)
		{
			gdouble cut = shrinkable > 0 ? excess * (natural[k] - minw[k]) / shrinkable : 0;

			o->colw[k] = MAX (minw[k], floor (natural[k] - cut));
		}
	}
	else
	{
		for (k = 0; k < o->ncols; k++)
		{
			o->colw[k] = natural[k];
		}
	}
	o->w = 0;
	for (k = 0; k < o->ncols; k++)
	{
		o->w += o->colw[k];
	}
	for (r = 0; r < o->nrows; r++)
	{
		gdouble h = self->line_h0;

		for (k = 0; k < o->ncols; k++)
		{
			PangoLayout *l = o->cells[r * o->ncols + k];
			PangoRectangle log;

			pango_layout_set_width (l, (gint) MAX (1, o->colw[k] - 2 * TABLE_PAD_X) * PANGO_SCALE);
			pango_layout_get_pixel_extents (l, NULL, &log);
			h = MAX (h, log.height);
		}
		o->rowh[r] = h + 2 * TABLE_PAD_Y;
	}
	g_free (natural);
	g_free (minw);
}

/* @n digits at @s, followed by @sep ('\0': anything or the end) */
static gboolean
parse_int_field (const gchar *s,
                 gint         n,
                 gchar        sep,
                 gint        *out)
{
	gint v = 0;
	gint i;

	for (i = 0; i < n; i++)
	{
		if (!g_ascii_isdigit (s[i]))
		{
			return FALSE;
		}
		v = v * 10 + (s[i] - '0');
	}
	if (sep != '\0' && s[n] != sep)
	{
		return FALSE;
	}
	*out = v;
	return TRUE;
}

static gchar *
format_date (const gchar *v,
             gboolean     with_time)
{
	gint y = 0;
	gint m = 0;
	gint d = 0;
	gint hh = 0;
	gint mm = 0;
	GDateTime *dt;
	gchar *out;

	/* YYYY-MM-DD[ THH:MM] */
	if (!parse_int_field (v, 4, '-', &y) || !parse_int_field (v + 5, 2, '-', &m) ||
	    !parse_int_field (v + 8, 2, '\0', &d))
	{
		return g_strdup (v);
	}
	if (with_time && strlen (v) >= 16 &&
	    (!parse_int_field (v + 11, 2, ':', &hh) || !parse_int_field (v + 14, 2, '\0', &mm)))
	{
		hh = mm = 0;
	}
	dt = g_date_time_new_local (y, m, d, hh, mm, 0);
	if (dt == NULL)
	{
		return g_strdup (v);
	}
	out = g_date_time_format (dt, with_time ? "%x %H:%M" : "%x");
	{
		/* the locale's date, with a four-digit year (the C locale has two) */
		gchar *year = g_strdup_printf ("%d", y);

		if (out != NULL && strstr (out, year) == NULL)
		{
			g_free (out);
			out = g_date_time_format (dt, with_time ? "%Y-%m-%d %H:%M" : "%Y-%m-%d");
		}
		g_free (year);
	}
	g_date_time_unref (dt);
	if (out == NULL)
	{
		out = g_strdup (v);
	}
	return out;
}

static void
layout_frontmatter (GeditObsMdLive *self,
                    Obj            *o,
                    ObsMdBlock     *b,
                    gint            width)
{
	guint r;
	gdouble key_w = 7.0 * self->body_px * 0.9;
	gdouble val_x = 24 + key_w + 11;
	gdouble val_w = MAX (width - val_x - 8, 80);

	if (o->keys == NULL)
	{
		o->nrows = b->n_rows;
		o->keys = g_new0 (PangoLayout *, o->nrows);
		o->vals = g_new0 (PangoLayout *, o->nrows);
		o->items = g_new0 (GPtrArray *, o->nrows);
		o->types = g_strdup (b->align != NULL ? b->align : "");
		o->ptitle = body_layout (self, 1.0, 500);
		/* Translators: heading of the frontmatter panel of the Markdown preview (as in Obsidian) */
		pango_layout_set_text (o->ptitle, _("Properties"), -1);
		for (r = 0; r < o->nrows; r++)
		{
			const gchar *key = g_ptr_array_index (b->cells, 2 * r);
			const gchar *val = g_ptr_array_index (b->cells, 2 * r + 1);
			gchar type = r < strlen (o->types) ? o->types[r] : OBS_MD_PROP_TEXT;

			o->keys[r] = body_layout (self, 0.9, 0);
			pango_layout_set_text (o->keys[r], key, -1);
			pango_layout_set_width (o->keys[r], (gint) key_w * PANGO_SCALE);
			pango_layout_set_ellipsize (o->keys[r], PANGO_ELLIPSIZE_END);
			if (type == OBS_MD_PROP_LIST || type == OBS_MD_PROP_TAGS)
			{
				gchar **items = g_strsplit (val, "\x1f", 256);
				guint i;

				o->items[r] = g_ptr_array_new_with_free_func (g_object_unref);
				for (i = 0; items[i] != NULL; i++)
				{
					PangoLayout *l = body_layout (self, 0.86, type == OBS_MD_PROP_TAGS ? 500 : 0);
					gchar *t = type == OBS_MD_PROP_TAGS && items[i][0] != '#' ? g_strconcat ("#", items[i], NULL)
					                                                            : g_strdup (items[i]);

					pango_layout_set_text (l, t, -1);
					g_ptr_array_add (o->items[r], l);
					g_free (t);
				}
				g_strfreev (items);
			}
			else
			{
				gchar *shown = type == OBS_MD_PROP_DATE || type == OBS_MD_PROP_DATETIME
				               ? format_date (val, type == OBS_MD_PROP_DATETIME) : g_strdup (val);

				o->vals[r] = body_layout (self, 0.9, 0);
				pango_layout_set_text (o->vals[r], type == OBS_MD_PROP_BOOL ? "" : shown, -1);
				pango_layout_set_wrap (o->vals[r], PANGO_WRAP_WORD_CHAR);
				g_free (shown);
			}
		}
	}
	g_free (o->proph);
	o->proph = g_new0 (gdouble, MAX (o->nrows, 1));
	{
		PangoRectangle log;

		pango_layout_get_pixel_extents (o->ptitle, NULL, &log);
		o->h = log.height + 14;
	}
	for (r = 0; r < o->nrows; r++)
	{
		PangoRectangle log;
		gdouble h = self->body_px * 1.25;

		if (o->vals[r] != NULL)
		{
			pango_layout_set_width (o->vals[r], (gint) val_w * PANGO_SCALE);
			pango_layout_get_pixel_extents (o->vals[r], NULL, &log);
			h = MAX (h, log.height);
		}
		else if (o->items[r] != NULL)
		{
			/* pills, wrapped */
			gdouble x = 0;
			gdouble rows = 1;
			guint i;

			for (i = 0; i < o->items[r]->len; i++)
			{
				pango_layout_get_pixel_extents (g_ptr_array_index (o->items[r], i), NULL, &log);
				if (x > 0 && x + log.width + 16 > val_w)
				{
					rows++;
					x = 0;
				}
				x += log.width + 16 + 6;
			}
			h = MAX (h, rows * (self->body_px * 1.25 + 6) - 6);
		}
		o->proph[r] = h + 2 * PROP_ROW_PAD;
		o->h += o->proph[r];
	}
	o->h += self->body_px;  /* space below the panel */
	o->w = width;
}

/* ---------------------------------------------------------------- images --- */

/* Images are found as Obsidian finds them: next to the note, from the vault
 * root (the folder holding ".obsidian"), in the vault's attachment folder
 * (".obsidian/app.json"), in the usual attachment folders, and at last by
 * their name anywhere in the vault. Only local files are read. */

#define VAULT_MAX_UP      16
#define VAULT_MAX_FILES   30000
#define VAULT_MAX_DEPTH   10
#define VAULT_INDEX_AGE   ((gint64) 30 * G_USEC_PER_SEC)

typedef struct
{
	GHashTable *by_name;        /* basename → path (first found) */
	GHashTable *by_lower;       /* lower-case basename → path */
	gint64      built;
} VaultIndex;

static GHashTable *vault_indexes;   /* vault path → VaultIndex */

static void
vault_index_free (gpointer data)
{
	VaultIndex *vi = data;

	g_hash_table_unref (vi->by_name);
	g_hash_table_unref (vi->by_lower);
	g_free (vi);
}

static void
vault_index_scan (VaultIndex  *vi,
                  const gchar *dir,
                  guint        depth,
                  guint       *count)
{
	GDir *d;
	const gchar *name;

	if (depth > VAULT_MAX_DEPTH || *count >= VAULT_MAX_FILES || (d = g_dir_open (dir, 0, NULL)) == NULL)
	{
		return;
	}
	while ((name = g_dir_read_name (d)) != NULL && *count < VAULT_MAX_FILES)
	{
		gchar *path;

		/* .obsidian, .git, .trash …; and node_modules */
		if (name[0] == '.' || strcmp (name, "node_modules") == 0)
		{
			continue;
		}
		path = g_build_filename (dir, name, NULL);
		(*count)++;
		if (g_file_test (path, G_FILE_TEST_IS_DIR))
		{
			if (!g_file_test (path, G_FILE_TEST_IS_SYMLINK))
			{
				vault_index_scan (vi, path, depth + 1, count);
			}
		}
		else
		{
			gchar *lower = g_utf8_strdown (name, -1);

			if (!g_hash_table_contains (vi->by_name, name))
			{
				g_hash_table_insert (vi->by_name, g_strdup (name), g_strdup (path));
			}
			if (!g_hash_table_contains (vi->by_lower, lower))
			{
				g_hash_table_insert (vi->by_lower, lower, g_strdup (path));
			}
			else
			{
				g_free (lower);
			}
		}
		g_free (path);
	}
	g_dir_close (d);
}

static gchar *
vault_find_by_name (const gchar *vault,
                    const gchar *rel)
{
	VaultIndex *vi;
	gchar *base = g_path_get_basename (rel);
	gchar *lower;
	const gchar *hit;
	gchar *found = NULL;
	guint pass;

	if (vault_indexes == NULL)
	{
		vault_indexes = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, vault_index_free);
	}
	lower = g_utf8_strdown (base, -1);
	for (pass = 0; pass < 2 && found == NULL; pass++)
	{
		vi = g_hash_table_lookup (vault_indexes, vault);
		/* a miss rebuilds an index older than 30 s (a file may have
		 * been added since) */
		if (vi == NULL || (pass == 1 && g_get_monotonic_time () - vi->built > VAULT_INDEX_AGE))
		{
			guint count = 0;

			vi = g_new0 (VaultIndex, 1);
			vi->by_name = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
			vi->by_lower = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, g_free);
			vault_index_scan (vi, vault, 0, &count);
			vi->built = g_get_monotonic_time ();
			g_hash_table_replace (vault_indexes, g_strdup (vault), vi);
		}
		else if (pass == 1)
		{
			break;
		}
		hit = g_hash_table_lookup (vi->by_name, base);
		if (hit == NULL)
		{
			hit = g_hash_table_lookup (vi->by_lower, lower);
		}
		if (hit != NULL && g_file_test (hit, G_FILE_TEST_IS_REGULAR))
		{
			found = g_strdup (hit);
		}
	}
	g_free (lower);
	g_free (base);
	return found;
}

/* the folder holding ".obsidian" above @dir, or NULL */
static gchar *
vault_root (const gchar *dir)
{
	gchar *d = g_strdup (dir);
	guint up;

	for (up = 0; up < VAULT_MAX_UP && d != NULL; up++)
	{
		gchar *marker = g_build_filename (d, ".obsidian", NULL);
		gchar *parent;
		gboolean is = g_file_test (marker, G_FILE_TEST_IS_DIR);

		g_free (marker);
		if (is)
		{
			return d;
		}
		parent = g_path_get_dirname (d);
		if (strcmp (parent, d) == 0)
		{
			g_free (parent);
			break;
		}
		g_free (d);
		d = parent;
	}
	g_free (d);
	return NULL;
}

/* "attachmentFolderPath" of .obsidian/app.json (a small JSON object) */
static gchar *
vault_attachment_folder (const gchar *vault)
{
	gchar *file = g_build_filename (vault, ".obsidian", "app.json", NULL);
	gchar *json = NULL;
	gsize len = 0;
	gchar *value = NULL;

	if (g_file_get_contents (file, &json, &len, NULL) && len < (gsize) 1024 * 1024)
	{
		const gchar *k = strstr (json, "\"attachmentFolderPath\"");

		if (k != NULL)
		{
			const gchar *q = strchr (k + 22, '"');

			if (q != NULL)
			{
				const gchar *e = strchr (q + 1, '"');

				if (e != NULL && e - q - 1 < 4096)
				{
					value = g_strndup (q + 1, e - q - 1);
				}
			}
		}
	}
	g_free (json);
	g_free (file);
	return value;
}

static gchar *
try_image (const gchar *dir,
           const gchar *sub,
           const gchar *rel)
{
	gchar *p;

	if (dir == NULL)
	{
		return NULL;
	}
	p = g_build_filename (dir, sub != NULL ? sub : "", rel, NULL);
	if (g_file_test (p, G_FILE_TEST_IS_REGULAR))
	{
		return p;
	}
	g_free (p);
	return NULL;
}

static gchar *
resolve_image_path (GeditObsMdLive *self,
                    const gchar    *src)
{
	static const gchar *subdirs[] = {
		"attachments", "Attachments", "assets", "Assets", "images", "Images", "img", "_resources",
		"media", "Media", "files", "Files", NULL
	};
	GFile *location = self->file != NULL ? tepl_file_get_location (self->file) : NULL;
	GFile *dirf = location != NULL ? g_file_get_parent (location) : NULL;
	gchar *rel = g_uri_unescape_string (src, NULL);
	gchar *path = NULL;
	gchar *dir = NULL;
	gchar *vault = NULL;
	gchar *cut;
	guint i;

	if (rel == NULL)
	{
		g_clear_object (&dirf);
		return NULL;
	}
	/* "<path with spaces>", "img.png#section", "img.png?x" */
	if (rel[0] == '<' && rel[strlen (rel) - 1] == '>')
	{
		memmove (rel, rel + 1, strlen (rel));
		rel[strlen (rel) - 1] = '\0';
	}
	if ((cut = strpbrk (rel, "#?")) != NULL && !g_file_test (rel, G_FILE_TEST_EXISTS))
	{
		*cut = '\0';
	}
	if (g_str_has_prefix (rel, "file://"))
	{
		path = g_filename_from_uri (src, NULL, NULL);
	}
	else if (g_path_is_absolute (rel))
	{
		path = g_strdup (rel);
	}
	else if (rel[0] != '\0' && dirf != NULL && g_file_is_native (dirf))
	{
		dir = g_file_get_path (dirf);
		vault = vault_root (dir);
		path = try_image (dir, NULL, rel);
		if (path == NULL && vault != NULL)
		{
			gchar *att = vault_attachment_folder (vault);

			path = try_image (vault, NULL, rel);
			if (path == NULL && att != NULL)
			{
				/* "./sub": below the note; "sub": below the vault root */
				path = g_str_has_prefix (att, "./") ? try_image (dir, att + 2, rel) : try_image (vault, att, rel);
			}
			g_free (att);
		}
		for (i = 0; subdirs[i] != NULL && path == NULL; i++)
		{
			path = try_image (dir, subdirs[i], rel);
			if (path == NULL && vault != NULL)
			{
				path = try_image (vault, subdirs[i], rel);
			}
		}
		/* by name anywhere in the vault (or below the note's folder) */
		if (path == NULL)
		{
			path = vault_find_by_name (vault != NULL ? vault : dir, rel);
		}
	}
	g_free (vault);
	g_free (dir);
	g_free (rel);
	g_clear_object (&dirf);
	return path;
}

static void
layout_image (GeditObsMdLive *self,
              Obj            *o,
              ObsMdBlock     *b,
              gint            width)
{
	gdouble maxw = MAX (width - 8, 60);

	if (o->pixbuf == NULL && o->message == NULL)
	{
		const gchar *src = b->text != NULL ? b->text : "";

		/* remote images are never loaded; a missing or remote image, or
		 * images turned off: the source stays (image_missing) */
		if (g_str_has_prefix (src, "http://") || g_str_has_prefix (src, "https://") ||
		    g_str_has_prefix (src, "//") || g_str_has_prefix (src, "ftp://") ||
		    !g_settings_get_boolean (self->settings, GEDIT_OBS_KEY_MARKDOWN_IMAGES))
		{
			o->message = g_strdup ("");
		}
		else
		{
			gchar *path = resolve_image_path (self, src);
			GStatBuf st;
			gint iw = 0;
			gint ih = 0;

			if (path != NULL && g_stat (path, &st) == 0 && st.st_size <= IMAGE_MAX_BYTES &&
			    gdk_pixbuf_get_file_info (path, &iw, &ih) != NULL &&
			    iw > 0 && ih > 0 && (gint64) iw * ih <= IMAGE_MAX_PIXELS)
			{
				gint want = (gint) MIN ((gdouble) iw, MAX (maxw, 1600));

				o->pixbuf = gdk_pixbuf_new_from_file_at_scale (path, want, -1, TRUE, NULL);
			}
			if (o->pixbuf == NULL)
			{
				o->message = g_strdup ("");
			}
			g_free (path);
		}
	}
	if (o->pixbuf != NULL)
	{
		gdouble iw = gdk_pixbuf_get_width (o->pixbuf);
		gdouble ih = gdk_pixbuf_get_height (o->pixbuf);
		gdouble w = b->n_cols > 0 ? MIN ((gdouble) b->n_cols, maxw) : MIN (iw, maxw);

		o->w = w;
		o->h = ih * w / iw;
	}
	else
	{
		PangoRectangle log;

		if (o->msg_layout == NULL)
		{
			o->msg_layout = body_layout (self, 0.85, 0);
			pango_layout_set_text (o->msg_layout, o->message, -1);
			pango_layout_set_ellipsize (o->msg_layout, PANGO_ELLIPSIZE_MIDDLE);
		}
		pango_layout_set_width (o->msg_layout, (gint) (maxw - 40) * PANGO_SCALE);
		pango_layout_get_pixel_extents (o->msg_layout, NULL, &log);
		o->w = MIN (log.width + 40, maxw);
		o->h = log.height + 16;
	}
}

static const struct
{
	const gchar *types;
	guint32 rgb;
	gchar icon;
} callout_kinds[] = {
	{ "note", 0x027aff, 'n' },
	{ "abstract summary tldr", 0x53dfdd, 'a' },
	{ "info", 0x027aff, 'i' },
	{ "todo", 0x027aff, 't' },
	{ "tip hint important", 0x53dfdd, 'f' },
	{ "success check done", 0x44cf6e, 'c' },
	{ "question help faq", 0xe9973f, 'q' },
	{ "warning caution attention", 0xe9973f, 'w' },
	{ "failure fail missing", 0xfb464c, 'x' },
	{ "danger error", 0xfb464c, 'z' },
	{ "bug", 0xfb464c, 'b' },
	{ "example", 0xa882ff, 'e' },
	{ "quote cite", 0x9e9e9e, '"' },
};

static void
callout_kind (const gchar *type,
              GdkRGBA     *color,
              gchar       *icon)
{
	guint i;
	guint32 rgb = 0x027aff;

	*icon = 'n';
	for (i = 0; i < G_N_ELEMENTS (callout_kinds); i++)
	{
		gchar **words = g_strsplit (callout_kinds[i].types, " ", -1);
		guint k;
		gboolean found = FALSE;

		for (k = 0; words[k] != NULL; k++)
		{
			found = found || g_strcmp0 (words[k], type) == 0;
		}
		g_strfreev (words);
		if (found)
		{
			rgb = callout_kinds[i].rgb;
			*icon = callout_kinds[i].icon;
			break;
		}
	}
	color->red = ((rgb >> 16) & 0xff) / 255.0;
	color->green = ((rgb >> 8) & 0xff) / 255.0;
	color->blue = (rgb & 0xff) / 255.0;
	color->alpha = 1.0;
}

static void
layout_callout (GeditObsMdLive *self,
                Obj            *o,
                ObsMdBlock     *b)
{
	PangoRectangle log;
	gdouble icon = self->body_px * 1.0;

	callout_kind (b->text, &o->ccolor, &o->icon);
	o->w = icon + self->body_px * 0.45;
	if (b->text2 == NULL)
	{
		gchar *t = g_strdup (b->text != NULL ? b->text : "note");

		t[0] = g_ascii_toupper (t[0]);
		o->ctitle = body_layout (self, 1.0, 600);
		pango_layout_set_text (o->ctitle, t, -1);
		pango_layout_get_pixel_extents (o->ctitle, NULL, &log);
		o->w += log.width;
		g_free (t);
	}
}

/* the object of a block, laid out for the current width */
static Obj *
get_obj (GeditObsMdLive *self,
         guint           block)
{
	ObsMdBlock *b = model_block (self, block);
	Obj *o;
	guint32 key;
	gint width = self->text_width > 0 ? self->text_width : text_width (self);

	if (b == NULL || self->view == NULL)
	{
		return NULL;
	}
	key = b->hash * 31u + b->type;
	o = g_hash_table_lookup (self->objs, GUINT_TO_POINTER (key));
	if (o == NULL)
	{
		o = g_new0 (Obj, 1);
		o->type = b->type;
		o->hash = key;
		o->width_for = -1;
		g_hash_table_insert (self->objs, GUINT_TO_POINTER (key), o);
	}
	o->generation = self->generation;
	switch (b->type)
	{
		case OBS_MD_BLOCK_MATH:
		case OBS_MD_BLOCK_MATH_INLINE:
			if (o->math == NULL)
			{
				PangoContext *ctx = gtk_widget_get_pango_context (GTK_WIDGET (self->view));

				o->math = obs_math_parse (b->text != NULL ? b->text : "", b->text != NULL ? strlen (b->text) : 0,
				                          b->type == OBS_MD_BLOCK_MATH || b->n_cols != 0);
				obs_math_layout (o->math, ctx, self->body_px);
				obs_math_get_extents (o->math, &o->w, &o->a, &o->d);
				o->h = o->a + o->d;
			}
			break;
		case OBS_MD_BLOCK_TABLE:
			if (o->width_for != width)
			{
				layout_table (self, o, b, width);
				o->width_for = width;
			}
			break;
		case OBS_MD_BLOCK_FRONTMATTER:
			if (o->width_for != width)
			{
				layout_frontmatter (self, o, b, width);
				o->width_for = width;
			}
			break;
		case OBS_MD_BLOCK_IMAGE:
			if (o->width_for != width)
			{
				layout_image (self, o, b, width);
				o->width_for = width;
			}
			break;
		case OBS_MD_BLOCK_CALLOUT:
			if (o->width_for < 0)
			{
				layout_callout (self, o, b);
				o->width_for = width;
			}
			break;
		case OBS_MD_BLOCK_CODE:
			if (o->lang == NULL && b->text2 != NULL && b->text2[0] != '\0')
			{
				/* Obsidianite's code-block flair: small, bold, upper case */
				gchar *up = g_utf8_strup (b->text2, -1);

				o->lang = body_layout (self, 0.6, 600);
				pango_layout_set_text (o->lang, up, -1);
				g_free (up);
			}
			break;
		default:
			break;
	}
	return o;
}

static void
objs_clear (GeditObsMdLive *self)
{
	g_hash_table_remove_all (self->objs);
}

static gboolean
obj_unused (gpointer key,
            gpointer value,
            gpointer user_data)
{
	GeditObsMdLive *self = user_data;
	Obj *o = value;

	return o->generation != self->generation;
}

/* -------------------------------------------------------- reservations --- */

/* the height a rendered line needs below its natural height, or 0 */
static gint
render_extra_height (GeditObsMdLive  *self,
                     const ObsMdSpan *sp,
                     Obj             *o)
{
	gdouble natural = MIN (self->line_h0, self->line_h_mono) + self->base_above + self->base_below;
	gdouble need = 0;

	if (o == NULL)
	{
		return 0;
	}
	switch (sp->what)
	{
		case OBS_MD_TABLE_ROW:
			if (sp->aux2 < o->nrows)
			{
				need = o->rowh[sp->aux2];
				/* the last row gets the space below the table */
				if (sp->aux2 + 1 == o->nrows)
				{
					need += self->body_px * 0.5;
				}
			}
			break;
		case OBS_MD_FRONTMATTER_BLOCK:
			need = sp->aux2 == 0 ? o->h : 0;
			break;
		case OBS_MD_MATH_BLOCK:
			need = sp->aux2 == 0 ? o->h + 2 * MATH_PAD : 0;
			break;
		case OBS_MD_IMAGE:
			need = o->h + 12;
			break;
		default:
			return 0;
	}
	return (gint) MAX (0, ceil (need - natural));
}

/* lines that are drawn whole and collapse entirely */
static gboolean
render_collapses_line (const ObsMdSpan *sp)
{
	return sp->what == OBS_MD_TABLE_DELIM || sp->what == OBS_MD_STYLESHEET ||
	       ((sp->what == OBS_MD_FRONTMATTER_BLOCK || sp->what == OBS_MD_MATH_BLOCK) && sp->aux2 > 0);
}

static void
reserve_tags (GeditObsMdLive  *self,
              const ObsMdSpan *sp,
              GtkTextTag     **pb,
              GtkTextTag     **ls)
{
	Obj *o;
	gint extra;

	*pb = NULL;
	*ls = NULL;
	if (render_collapses_line (sp))
	{
		return;
	}
	o = get_obj (self, sp->aux);
	if (o == NULL)
	{
		return;
	}
	switch (sp->what)
	{
		case OBS_MD_MATH_INLINE:
			*ls = int_tag (self, "ls", (gint) MAX (1, ceil (o->w + 3 - self->dollar_w)));
			break;
		case OBS_MD_CALLOUT_MARKER:
			*ls = int_tag (self, "ls", (gint) MAX (1, ceil (o->w - self->bracket_w)));
			break;
		default:
			extra = render_extra_height (self, sp, o);
			if (extra > 0)
			{
				*pb = int_tag (self, "pb", self->base_below + extra);
			}
			break;
	}
}

/* ---------------------------------------------------------------- apply --- */

static void
clear_range (GeditObsMdLive    *self,
             const GtkTextIter *s,
             const GtkTextIter *e)
{
	guint i;

	for (i = 0; i < OBS_MD_N_WHATS; i++)
	{
		gtk_text_buffer_remove_tag (self->buffer, self->tags[i], s, e);
	}
	for (i = 0; i < N_QUOTE_TAGS; i++)
	{
		gtk_text_buffer_remove_tag (self->buffer, self->quote_tags[i], s, e);
	}
	for (i = 0; i < self->dyn_list->len; i++)
	{
		gtk_text_buffer_remove_tag (self->buffer, g_ptr_array_index (self->dyn_list, i), s, e);
	}
	gtk_text_buffer_remove_tag (self->buffer, self->tag_syn_italic, s, e);
	gtk_text_buffer_remove_tag (self->buffer, self->tag_syn_bold, s, e);
	gtk_text_buffer_remove_tag (self->buffer, self->tag_collapse, s, e);
	gtk_text_buffer_remove_tag (self->buffer, self->tag_cover, s, e);
	gtk_text_buffer_remove_tag (self->buffer, self->tag_pad, s, e);
	gtk_text_buffer_remove_tag (self->buffer, self->tag_tight, s, e);
	gtk_text_buffer_remove_tag (self->buffer, self->tag_link_open, s, e);
	gtk_text_buffer_remove_tag (self->buffer, self->tag_link_url, s, e);
}

static void
clear_tags (GeditObsMdLive *self)
{
	GtkTextIter s;
	GtkTextIter e;

	/* the source is shown: no cell editor over it */
	cell_edit_close (self, TRUE);

	gtk_text_buffer_get_bounds (self->buffer, &s, &e);
	clear_range (self, &s, &e);
}

static void
drop_model (GeditObsMdLive *self)
{
	g_clear_pointer (&self->model, obs_md_live_free);
	g_clear_pointer (&self->hm, g_array_unref);
	g_clear_pointer (&self->draw, g_array_unref);
	g_clear_pointer (&self->link_spans, g_array_unref);
	g_clear_pointer (&self->collapsed, g_free);
	g_clear_pointer (&self->reserved, g_free);
	g_clear_pointer (&self->dead, g_free);
	g_clear_pointer (&self->line_flags, g_free);
	self->n_line_flags = 0;
	g_clear_pointer (&self->quote_levels, g_free);
	self->n_quote_levels = 0;
}

static void
hide_off (GeditObsMdLive *self)
{
	if (self->shown)
	{
		clear_tags (self);
		self->shown = FALSE;
	}
	view_state_restore (self);
	gutter_restore (self);
	drop_model (self);
	if (self->hits != NULL)
	{
		g_array_set_size (self->hits, 0);
	}
	if (self->view != NULL)
	{
		gtk_widget_queue_draw (GTK_WIDGET (self->view));
	}
}

/* [a, b) of a span, and the iter after the line end when the line is empty
 * (so that an empty line inside a collapsed block collapses too) */
static gboolean
render_iters (GeditObsMdLive  *self,
              const ObsMdSpan *s,
              GtkTextIter     *a,
              GtkTextIter     *b)
{
	if (!iter_at (self, s->start_line, s->start_col, a) || !iter_at (self, s->end_line, s->end_col, b))
	{
		return FALSE;
	}
	if (render_collapses_line (s) && gtk_text_iter_equal (a, b))
	{
		gtk_text_iter_forward_char (b);
	}
	return gtk_text_iter_compare (a, b) < 0;
}

static gboolean
image_missing (GeditObsMdLive  *self,
               const ObsMdSpan *s)
{
	Obj *o = get_obj (self, s->aux);

	return o == NULL || o->pixbuf == NULL;
}

static void
set_collapsed (GeditObsMdLive *self,
               guint           k,
               gboolean        on)
{
	guint i = g_array_index (self->hm, guint, k);
	ObsMdSpan *s = span (self, i);
	GtkTextTag *tag = (s->kind == OBS_MD_SPAN_HIDE) ? self->tag_collapse : self->tag_cover;
	GtkTextIter a;
	GtkTextIter b;

	/* an image that is not found (or remote) keeps its source */
	if (on && s->kind == OBS_MD_SPAN_RENDER && s->what == OBS_MD_IMAGE && image_missing (self, s))
	{
		on = FALSE;
	}
	if (self->dead[i] || (gboolean) self->collapsed[k] == on)
	{
		return;
	}

	if (s->kind == OBS_MD_SPAN_RENDER)
	{
		if (render_iters (self, s, &a, &b))
		{
			GtkTextIter a1 = a;
			GtkTextIter ls0;

			gtk_text_iter_forward_char (&a1);
			ls0 = a;
			gtk_text_iter_set_line_offset (&ls0, 0);
			if (on)
			{
				GtkTextTag *pb;
				GtkTextTag *lst;

				if (render_collapses_line (s))
				{
					gtk_text_buffer_apply_tag (self->buffer, self->tag_collapse, &a, &b);
					gtk_text_buffer_apply_tag (self->buffer, self->tag_tight, &a, &b);
				}
				else
				{
					GtkTextIter l1 = ls0;

					gtk_text_iter_forward_char (&l1);
					gtk_text_buffer_apply_tag (self->buffer, self->tag_cover, &a, &a1);
					if (gtk_text_iter_compare (&a1, &b) < 0)
					{
						gtk_text_buffer_apply_tag (self->buffer, self->tag_collapse, &a1, &b);
					}
					reserve_tags (self, s, &pb, &lst);
					if (pb != NULL)
					{
						gtk_text_buffer_apply_tag (self->buffer, pb, &ls0, &l1);
					}
					if (lst != NULL)
					{
						gtk_text_buffer_apply_tag (self->buffer, lst, &a, &a1);
					}
					self->reserved[2 * k] = pb;
					self->reserved[2 * k + 1] = lst;
				}
			}
			else
			{
				GtkTextIter l1 = ls0;

				gtk_text_iter_forward_char (&l1);
				gtk_text_buffer_remove_tag (self->buffer, self->tag_collapse, &a, &b);
				gtk_text_buffer_remove_tag (self->buffer, self->tag_cover, &a, &b);
				gtk_text_buffer_remove_tag (self->buffer, self->tag_tight, &a, &b);
				if (self->reserved[2 * k] != NULL)
				{
					gtk_text_buffer_remove_tag (self->buffer, self->reserved[2 * k], &ls0, &l1);
				}
				if (self->reserved[2 * k + 1] != NULL)
				{
					gtk_text_buffer_remove_tag (self->buffer, self->reserved[2 * k + 1], &a, &a1);
				}
				self->reserved[2 * k] = NULL;
				self->reserved[2 * k + 1] = NULL;
			}
		}
		self->collapsed[k] = on;
		return;
	}

	if (span_iters (self, s, &a, &b))
	{
		/* A line that is markup only (code fence, setext underline) keeps
		 * one transparent character, so that it keeps its height. */
		gboolean whole_line = s->kind == OBS_MD_SPAN_HIDE &&
		                      gtk_text_iter_starts_line (&a) && gtk_text_iter_ends_line (&b);
		/* the backticks of inline code keep a little room (padding) */
		gboolean pad = s->kind == OBS_MD_SPAN_HIDE && s->aux2 == 1;
		gboolean box = s->kind == OBS_MD_SPAN_MARK &&
		               (s->what == OBS_MD_CHECKBOX || s->what == OBS_MD_CHECKBOX_DONE);

		if (box)
		{
			GtkTextIter a1 = a;

			gtk_text_iter_forward_char (&a1);
			if (on)
			{
				gtk_text_buffer_apply_tag (self->buffer, self->tag_cover, &a, &a1);
				gtk_text_buffer_apply_tag (self->buffer, checkbox_ls_tag (self), &a, &a1);
				gtk_text_buffer_apply_tag (self->buffer, self->tag_collapse, &a1, &b);
			}
			else
			{
				gtk_text_buffer_remove_tag (self->buffer, self->tag_cover, &a, &a1);
				gtk_text_buffer_remove_tag (self->buffer, checkbox_ls_tag (self), &a, &a1);
				gtk_text_buffer_remove_tag (self->buffer, self->tag_collapse, &a1, &b);
			}
		}
		else if (on && whole_line)
		{
			GtkTextIter a1 = a;

			gtk_text_iter_forward_char (&a1);
			gtk_text_buffer_apply_tag (self->buffer, self->tag_cover, &a, &a1);
			gtk_text_buffer_apply_tag (self->buffer, tag, &a1, &b);
		}
		else if (on && pad)
		{
			GtkTextIter a1 = a;

			gtk_text_iter_forward_char (&a1);
			gtk_text_buffer_apply_tag (self->buffer, self->tag_pad, &a, &a1);
			if (gtk_text_iter_compare (&a1, &b) < 0)
			{
				gtk_text_buffer_apply_tag (self->buffer, tag, &a1, &b);
			}
		}
		else if (on)
		{
			gtk_text_buffer_apply_tag (self->buffer, tag, &a, &b);
		}
		else
		{
			gtk_text_buffer_remove_tag (self->buffer, tag, &a, &b);
			if (whole_line)
			{
				gtk_text_buffer_remove_tag (self->buffer, self->tag_cover, &a, &b);
			}
			if (pad)
			{
				gtk_text_buffer_remove_tag (self->buffer, self->tag_pad, &a, &b);
			}
		}
	}
	self->collapsed[k] = on;
}

/* new reservations after a change of width (tables, images, frontmatter) */
static void
update_reservations (GeditObsMdLive *self)
{
	guint k;

	if (!self->shown || self->hm == NULL || self->stale)
	{
		return;
	}
	for (k = 0; k < self->hm->len; k++)
	{
		guint i = g_array_index (self->hm, guint, k);
		ObsMdSpan *s = span (self, i);
		GtkTextTag *pb;
		GtkTextTag *ls;

		if (s->kind != OBS_MD_SPAN_RENDER || !self->collapsed[k] || self->dead[i] || render_collapses_line (s))
		{
			continue;
		}
		reserve_tags (self, s, &pb, &ls);
		if (pb != self->reserved[2 * k] || ls != self->reserved[2 * k + 1])
		{
			set_collapsed (self, k, FALSE);
			set_collapsed (self, k, TRUE);
		}
	}
}

static gint
cmp_draw (gconstpointer a,
          gconstpointer b,
          gpointer      user_data)
{
	GeditObsMdLive *self = user_data;
	const ObsMdSpan *x = span (self, *(const guint *) a);
	const ObsMdSpan *y = span (self, *(const guint *) b);

	return (x->start_line > y->start_line) - (x->start_line < y->start_line);
}

static gboolean
text_is_safe (const gchar *text)
{
	const gchar *l = text;

	/* GTK also breaks lines at U+2028/U+2029, cmark does not: line numbers
	 * would differ, so such documents are shown as source. */
	if (strstr (text, "\xe2\x80\xa8") != NULL || strstr (text, "\xe2\x80\xa9") != NULL)
	{
		return FALSE;
	}
	/* GTK lays out a line as one paragraph, again after every change of
	 * its font or tags; the preview changes both: a line of 500 KiB kept
	 * the window busy for 8 s (T-SEC-5 md-links-1.2), against 3 s as
	 * source. Documents with such a line are shown as source. */
	while (l != NULL && *l != '\0')
	{
		const gchar *nl = strchr (l, '\n');
		gsize n = nl != NULL ? (gsize) (nl - l) : strlen (l);

		if (n > GEDIT_OBS_MD_MAX_LINE_BYTES)
		{
			return FALSE;
		}
		l = nl != NULL ? nl + 1 : NULL;
	}
	return TRUE;
}

/* identity of a span for the incremental update: positions, kind and the
 * content it refers to (ident), not the index of a link or block */
static guint
span_hash (gconstpointer p)
{
	const ObsMdSpan *sp = p;
	guint h = 2166136261u;
	guint32 v[10] = { sp->start_line, sp->start_col, sp->end_line, sp->end_col,
	                  sp->reveal_first, sp->reveal_last, sp->kind, sp->what, sp->ident, sp->aux2 };
	guint k;

	for (k = 0; k < G_N_ELEMENTS (v); k++)
	{
		h = (h ^ v[k]) * 16777619u;
	}
	return h;
}

static gboolean
span_equal (gconstpointer pa,
            gconstpointer pb)
{
	const ObsMdSpan *a = pa;
	const ObsMdSpan *b = pb;

	return a->start_line == b->start_line && a->start_col == b->start_col &&
	       a->end_line == b->end_line && a->end_col == b->end_col &&
	       a->reveal_first == b->reveal_first && a->reveal_last == b->reveal_last &&
	       a->kind == b->kind && a->what == b->what && a->ident == b->ident && a->aux2 == b->aux2;
}

/* lines whose spans differ between the old (shifted) and the new model, or
 * that were edited: their tags are cleared and applied again; every other
 * line keeps its tags (D-MD-9) */
static guint8 *
changed_lines (GeditObsMdLive *self,
               ObsMdLive      *old,
               const guint8   *old_dead,
               guint           n)
{
	guint32 *sig_old = g_new0 (guint32, n);
	guint32 *sig_new = g_new0 (guint32, n);
	guint8 *changed = g_malloc0 (MAX (n, 1));
	guint i;
	guint l;

	for (i = 0; i < old->spans->len; i++)
	{
		const ObsMdSpan *sp = &g_array_index (old->spans, ObsMdSpan, i);
		guint h = span_hash (sp);

		for (l = sp->start_line; l <= sp->end_line && l < n; l++)
		{
			if (old_dead[i])
			{
				changed[l] = TRUE;
			}
			sig_old[l] = sig_old[l] * 31u + h;
		}
	}
	for (i = 0; i < self->model->spans->len; i++)
	{
		const ObsMdSpan *sp = span (self, i);
		guint h = span_hash (sp);

		for (l = sp->start_line; l <= sp->end_line && l < n; l++)
		{
			sig_new[l] = sig_new[l] * 31u + h;
		}
	}
	for (l = 0; l < n; l++)
	{
		if (sig_old[l] != sig_new[l])
		{
			changed[l] = TRUE;
		}
	}
	if (self->dirty_first >= 0)
	{
		for (l = (guint) self->dirty_first; l <= (guint) self->dirty_last && l < n; l++)
		{
			changed[l] = TRUE;
		}
	}
	/* blocks are applied whole: quotes and callouts (first and last line
	 * paddings), code blocks (highlighting), formulas */
	for (i = 0; i < self->model->spans->len; i++)
	{
		const ObsMdSpan *sp = span (self, i);
		gboolean any = FALSE;

		if (!(sp->kind == OBS_MD_SPAN_RENDER || sp->what == OBS_MD_CODE_BLOCK ||
		      sp->what == OBS_MD_QUOTE || sp->what == OBS_MD_CALLOUT || sp->what == OBS_MD_MATH_SOURCE))
		{
			continue;
		}
		for (l = sp->reveal_first; l <= sp->reveal_last && l < n && !any; l++)
		{
			any = changed[l];
		}
		if (any)
		{
			for (l = sp->reveal_first; l <= sp->reveal_last && l < n; l++)
			{
				changed[l] = TRUE;
			}
		}
	}
	g_free (sig_old);
	g_free (sig_new);
	return changed;
}

static void
clear_changed_lines (GeditObsMdLive *self,
                     const guint8   *changed,
                     guint           n)
{
	guint l = 0;

	while (l < n)
	{
		guint m;
		GtkTextIter a;
		GtkTextIter b;

		if (!changed[l])
		{
			l++;
			continue;
		}
		for (m = l; m + 1 < n && changed[m + 1]; m++)
		{
		}
		line_iter (self, &a, l);
		line_iter (self, &b, m);
		if (!gtk_text_iter_ends_line (&b))
		{
			gtk_text_iter_forward_to_line_end (&b);
		}
		gtk_text_iter_forward_char (&b);
		clear_range (self, &a, &b);
		l = m + 1;
	}
}

static gboolean
touches (const guint8    *changed,
         guint            n,
         const ObsMdSpan *sp)
{
	guint l;

	for (l = sp->start_line; l <= sp->end_line && l < n; l++)
	{
		if (changed[l])
		{
			return TRUE;
		}
	}
	return sp->end_line >= n;
}

/* strong text in a color gradient across the span (Obsidianite) */
static void
apply_gradient (GeditObsMdLive    *self,
                const GtkTextIter *a,
                const GtkTextIter *b)
{
	gint n = gtk_text_iter_get_offset (b) - gtk_text_iter_get_offset (a);
	gint steps;
	gint i;
	GtkTextIter s = *a;

	if (n <= 0)
	{
		return;
	}
	steps = MIN (n, 12);
	for (i = 0; i < steps; i++)
	{
		GtkTextIter e = s;
		gint len = (n * (i + 1)) / steps - (n * i) / steps;
		GdkRGBA col = mix (&self->pal.strong_a, &self->pal.strong_b, steps > 1 ? (gdouble) i / (steps - 1) : 0);

		gtk_text_iter_forward_chars (&e, len);
		if (gtk_text_iter_compare (&e, b) > 0)
		{
			e = *b;
		}
		gtk_text_buffer_apply_tag (self->buffer, fg_tag (self, &col), &s, &e);
		s = e;
	}
}

/* the language of a code block from its info string */
typedef struct
{
	const gchar *alias;
	const gchar *id;
} LangAlias;

static GtkSourceLanguage *code_language_lookup (GtkSourceLanguageManager *lm, const gchar *info,
                                                const LangAlias *aliases, guint n);

static GtkSourceLanguage *
code_language (const gchar *info)
{
	static const LangAlias aliases[] = {
		{ "py", "python3" }, { "python", "python3" }, { "js", "js" }, { "javascript", "js" },
		{ "ts", "typescript" }, { "sh", "sh" }, { "bash", "sh" }, { "shell", "sh" }, { "zsh", "sh" },
		{ "console", "sh" }, { "yml", "yaml" }, { "rs", "rust" }, { "rb", "ruby" }, { "md", "markdown" },
		{ "c++", "cpp" }, { "cs", "c-sharp" }, { "csharp", "c-sharp" }, { "kt", "kotlin" },
		{ "tex", "latex" }, { "latex", "latex" }, { "html", "html" }, { "xml", "xml" }, { "pl", "perl" },
		{ "hs", "haskell" }, { "docker", "dockerfile" }, { "make", "makefile" }, { "objc", "objc" },
		{ "golang", "go" }, { "ps1", "powershell" }, { "jsonc", "json" }, { "vue", "html" },
		{ "tsx", "typescript" }, { "mts", "typescript" }, { "cts", "typescript" }, { "jsx", "js" },
		{ "mjs", "js" }, { "cjs", "js" }, { "node", "js" }, { "py3", "python3" }, { "python2", "python" },
		{ "c#", "c-sharp" }, { "f#", "fsharp" }, { "fs", "fsharp" }, { "h", "chdr" }, { "hpp", "cpphdr" },
		{ "cc", "cpp" }, { "cxx", "cpp" }, { "kotlin", "kotlin" }, { "kts", "kotlin" }, { "ex", "elixir" },
		{ "toml", "toml" }, { "ini", "ini" }, { "conf", "ini" }, { "cfg", "ini" }, { "patch", "diff" },
		{ "svg", "xml" }, { "xhtml", "html" }, { "htm", "html" }, { "plaintext", "" }, { "text", "" },
		{ "txt", "" }, { "mermaid", "" }, { "math", "latex" }, { "pgsql", "sql" }, { "mysql", "sql" },
		{ "postgresql", "sql" }, { "sqlite", "sql" }, { "zig", "" }, { "nim", "" }, { "dart", "" },
	};
	static GtkSourceLanguageManager *lm;
	GtkSourceLanguage *lang;
	gchar *word;
	guint i;

	if (info == NULL || info[0] == '\0')
	{
		return NULL;
	}
	/* an own manager: the default one with the languages of the
	 * application (typescript.lang) added */
	if (lm == NULL)
	{
		const gchar * const *dirs = gtk_source_language_manager_get_search_path (gtk_source_language_manager_get_default ());
		GPtrArray *path = g_ptr_array_new ();
		const gchar *own = g_getenv ("GEDIT_OBSIDIANITE_LANGS_DIR");

		g_ptr_array_add (path, (gpointer) (own != NULL && g_path_is_absolute (own) ? own : GEDIT_OBS_LANGS_DIR));
		for (i = 0; dirs != NULL && dirs[i] != NULL; i++)
		{
			g_ptr_array_add (path, (gpointer) dirs[i]);
		}
		g_ptr_array_add (path, NULL);
		lm = gtk_source_language_manager_new ();
		gtk_source_language_manager_set_search_path (lm, (gchar **) path->pdata);
		g_ptr_array_free (path, TRUE);
	}
	/* "Python", "python title=…", "{.python}": the first word, lower case */
	word = g_ascii_strdown (info + (info[0] == '{' || info[0] == '.' ? 1 : 0), -1);
	g_strdelimit (word, " \t{}", '\0');
	if (word[0] == '.')
	{
		memmove (word, word + 1, strlen (word));
	}
	info = word;
	lang = code_language_lookup (lm, info, aliases, G_N_ELEMENTS (aliases));
	g_free (word);
	return lang;
}

static GtkSourceLanguage *
code_language_lookup (GtkSourceLanguageManager *lm,
                      const gchar              *info,
                      const LangAlias          *aliases,
                      guint                     n)
{
	GtkSourceLanguage *lang;
	gchar *fname;
	guint i;

	if (info[0] == '\0')
	{
		return NULL;
	}
	for (i = 0; i < n; i++)
	{
		if (strcmp (aliases[i].alias, info) == 0)
		{
			/* "" : plain text, on purpose */
			return aliases[i].id[0] != '\0' ? gtk_source_language_manager_get_language (lm, aliases[i].id) : NULL;
		}
	}
	lang = gtk_source_language_manager_get_language (lm, info);
	if (lang != NULL)
	{
		return lang;
	}
	fname = g_strconcat ("x.", info, NULL);
	lang = gtk_source_language_manager_guess_language (lm, fname, NULL);
	g_free (fname);
	return lang;
}

/* the syntax colors of a code block (lines @first+1 … @last-1 hold the
 * code when it is fenced), copied from a hidden buffer */
static void
highlight_code (GeditObsMdLive *self,
                ObsMdBlock     *b,
                guint           first,
                guint           last)
{
	GtkSourceLanguage *lang = code_language (b->text2);
	GtkTextIter a;
	GtkTextIter e;
	GtkTextIter it;
	gchar *code;
	guint cf = first + 1;
	guint cl = last > first ? last - 1 : last;

	if (lang == NULL || cl < cf || !iter_at (self, cf, 0, &a) || !iter_at (self, cl, 0, &e))
	{
		return;
	}
	if (!gtk_text_iter_ends_line (&e))
	{
		gtk_text_iter_forward_to_line_end (&e);
	}
	code = gtk_text_buffer_get_text (self->buffer, &a, &e, TRUE);
	if (self->hl_buffer == NULL)
	{
		self->hl_buffer = gtk_source_buffer_new (NULL);
		gtk_source_buffer_set_highlight_syntax (self->hl_buffer, TRUE);
	}
	gtk_source_buffer_set_style_scheme (self->hl_buffer,
	                                    gtk_source_buffer_get_style_scheme (GTK_SOURCE_BUFFER (self->buffer)));
	gtk_source_buffer_set_language (self->hl_buffer, lang);
	gtk_text_buffer_set_text (GTK_TEXT_BUFFER (self->hl_buffer), code, -1);
	{
		GtkTextIter hs;
		GtkTextIter he;

		gtk_text_buffer_get_bounds (GTK_TEXT_BUFFER (self->hl_buffer), &hs, &he);
		gtk_source_buffer_ensure_highlight (self->hl_buffer, &hs, &he);
		it = hs;
	}
	while (!gtk_text_iter_is_end (&it))
	{
		GtkTextIter next = it;
		GSList *tags;
		GSList *l;
		GdkRGBA *fg = NULL;
		gboolean italic = FALSE;
		gboolean bold = FALSE;

		if (!gtk_text_iter_forward_to_tag_toggle (&next, NULL))
		{
			gtk_text_iter_forward_to_end (&next);
		}
		tags = gtk_text_iter_get_tags (&it);   /* by ascending priority */
		for (l = tags; l != NULL; l = l->next)
		{
			gboolean fset = FALSE;
			gboolean sset = FALSE;
			gboolean wset = FALSE;

			g_object_get (l->data, "foreground-set", &fset, "style-set", &sset, "weight-set", &wset, NULL);
			if (fset)
			{
				if (fg != NULL)
				{
					gdk_rgba_free (fg);
				}
				g_object_get (l->data, "foreground-rgba", &fg, NULL);
			}
			if (sset)
			{
				PangoStyle st;

				g_object_get (l->data, "style", &st, NULL);
				italic = st == PANGO_STYLE_ITALIC;
			}
			if (wset)
			{
				gint w;

				g_object_get (l->data, "weight", &w, NULL);
				bold = w >= PANGO_WEIGHT_BOLD;
			}
		}
		g_slist_free (tags);
		if (fg != NULL || italic || bold)
		{
			gint sl = gtk_text_iter_get_line (&it);
			gint sc = gtk_text_iter_get_line_index (&it);
			gint el = gtk_text_iter_get_line (&next);
			gint ec = gtk_text_iter_get_line_index (&next);
			GtkTextIter ma;
			GtkTextIter mb;

			if (iter_at (self, cf + sl, sc, &ma) && iter_at (self, cf + el, ec, &mb))
			{
				if (fg != NULL)
				{
					gtk_text_buffer_apply_tag (self->buffer, fg_tag (self, fg), &ma, &mb);
				}
				if (italic)
				{
					gtk_text_buffer_apply_tag (self->buffer, self->tag_syn_italic, &ma, &mb);
				}
				if (bold)
				{
					gtk_text_buffer_apply_tag (self->buffer, self->tag_syn_bold, &ma, &mb);
				}
			}
		}
		if (fg != NULL)
		{
			gdk_rgba_free (fg);
		}
		it = next;
	}
	gtk_text_buffer_set_text (GTK_TEXT_BUFFER (self->hl_buffer), "", 0);
	g_free (code);
}

/* the source of a formula, as LaTeX Suite shows it: commands colored,
 * matching brackets in colors by depth */
static void
color_math_source (GeditObsMdLive  *self,
                   const ObsMdSpan *sp)
{
	GtkTextIter a;
	GtkTextIter b;
	GtkTextIter cur;
	gchar *src;
	const gchar *p;
	gint depth = 0;
	gint off;
	gint at = 0;

	if (!iter_at (self, sp->start_line, sp->start_col, &a) || !iter_at (self, sp->end_line, sp->end_col, &b))
	{
		return;
	}
	/* longer formulas are not rendered either (OBS_MATH_MAX_INPUT) */
	if (gtk_text_iter_get_offset (&b) - gtk_text_iter_get_offset (&a) > OBS_MATH_MAX_INPUT)
	{
		return;
	}
	src = gtk_text_buffer_get_text (self->buffer, &a, &b, TRUE);
	/* one iterator moved forward along the formula: linear, not a walk
	 * from its start for every token (T-SEC-5) */
	cur = a;
	off = 0;
	for (p = src; *p != '\0'; p = g_utf8_next_char (p), off++)
	{
		GtkTextIter e;

		if (*p == '\\' && g_ascii_isalpha (p[1]))
		{
			gint n = 1;
			const gchar *q = p + 1;

			while (g_ascii_isalpha (*q))
			{
				q++;
				n++;
			}
			gtk_text_iter_forward_chars (&cur, off - at);
			at = off;
			e = cur;
			gtk_text_iter_forward_chars (&e, n);
			gtk_text_buffer_apply_tag (self->buffer, fg_tag (self, &self->pal.math_cmd), &cur, &e);
			off += n - 1;
			p = q - 1;
			continue;
		}
		if (*p == '{' || *p == '(' || *p == '[' || *p == '}' || *p == ')' || *p == ']')
		{
			gboolean open = *p == '{' || *p == '(' || *p == '[';

			if (!open && depth > 0)
			{
				depth--;
			}
			gtk_text_iter_forward_chars (&cur, off - at);
			at = off;
			e = cur;
			gtk_text_iter_forward_char (&e);
			gtk_text_buffer_apply_tag (self->buffer, fg_tag (self, &self->pal.bracket[depth % 3]), &cur, &e);
			if (open)
			{
				depth++;
			}
		}
	}
	g_free (src);
}

static void
apply_line_start_tag (GeditObsMdLive *self,
                      GtkTextTag     *tag,
                      guint           line)
{
	GtkTextIter a;
	GtkTextIter b;

	if (!iter_at (self, line, 0, &a))
	{
		return;
	}
	b = a;
	if (!gtk_text_iter_forward_char (&b))
	{
		return;
	}
	gtk_text_buffer_apply_tag (self->buffer, tag, &a, &b);
}

/* paddings of quotes and callouts, room for inline formulas */
static void
apply_line_extras (GeditObsMdLive *self,
                   const guint8   *changed,
                   guint           n)
{
	guint nl = gtk_text_buffer_get_line_count (self->buffer);
	guint8 *kind = g_malloc0 (nl + 1);     /* 1 quote, 2 callout */
	gint *above = g_new0 (gint, nl + 1);
	gint *below = g_new0 (gint, nl + 1);
	guint i;
	guint l;

	for (i = 0; i < self->model->spans->len; i++)
	{
		ObsMdSpan *sp = span (self, i);

		if (sp->start_line >= nl)
		{
			continue;
		}
		if (sp->kind == OBS_MD_SPAN_STYLE && (sp->what == OBS_MD_QUOTE || sp->what == OBS_MD_CALLOUT))
		{
			/* outermost quotes only; nested ones share the box */
			if (kind[sp->start_line] == 0)
			{
				kind[sp->start_line] = sp->what == OBS_MD_CALLOUT ? 2 : 1;
			}
		}
		else if (sp->kind == OBS_MD_SPAN_RENDER && sp->what == OBS_MD_MATH_INLINE)
		{
			Obj *o = get_obj (self, sp->aux);

			if (o != NULL)
			{
				gint up = (gint) ceil (o->a - self->line_h0 * 0.8);
				gint down = (gint) ceil (o->d - self->line_h0 * 0.2);

				above[sp->start_line] = MAX (above[sp->start_line], up);
				below[sp->start_line] = MAX (below[sp->start_line], down);
			}
		}
	}
	for (l = 0; l < nl && l < n; l++)
	{
		gint pa = above[l] > 0 ? self->base_above + above[l] : 0;
		gint pb = below[l] > 0 ? self->base_below + below[l] : 0;

		if (changed != NULL && !changed[l])
		{
			continue;
		}
		if (kind[l] != 0)
		{
			gboolean first = l == 0 || kind[l - 1] == 0;
			gboolean last = l + 1 >= nl || kind[l + 1] == 0;
			gint pad = kind[l] == 2 ? 12 : 14;

			if (first)
			{
				pa = MAX (pa, self->base_above + pad);
			}
			if (last)
			{
				pb = MAX (pb, self->base_below + pad);
			}
		}
		if (pa > 0)
		{
			apply_line_start_tag (self, int_tag (self, "pa", pa), l);
		}
		if (pb > 0)
		{
			apply_line_start_tag (self, int_tag (self, "pb", pb), l);
		}
	}
	g_free (kind);
	g_free (above);
	g_free (below);
}

static void
build_line_flags (GeditObsMdLive *self)
{
	guint nl = gtk_text_buffer_get_line_count (self->buffer);
	guint i;

	g_free (self->line_flags);
	self->line_flags = g_malloc0 (nl + 1);
	self->n_line_flags = nl;
	for (i = 0; i < self->model->spans->len; i++)
	{
		ObsMdSpan *sp = span (self, i);
		guint l;

		if (sp->kind == OBS_MD_SPAN_STYLE && (sp->what == OBS_MD_QUOTE || sp->what == OBS_MD_CALLOUT) &&
		    sp->start_line < nl)
		{
			self->line_flags[sp->start_line] |= LINE_QUOTE;
		}
		if (sp->kind == OBS_MD_SPAN_RENDER &&
		    (sp->what == OBS_MD_FRONTMATTER_BLOCK || sp->what == OBS_MD_STYLESHEET ||
		     sp->what == OBS_MD_TABLE_DELIM ||
		     ((sp->what == OBS_MD_TABLE_ROW || sp->what == OBS_MD_MATH_BLOCK) && sp->aux2 > 0)))
		{
			for (l = sp->start_line; l <= sp->end_line && l < nl; l++)
			{
				self->line_flags[l] |= LINE_NO_NUMBER;
			}
		}
	}
}

/* the quote level of a line, from the model (0: none) */
static guint
quote_level_at (GeditObsMdLive *self,
                guint           line)
{
	return self->quote_levels != NULL && line < self->n_quote_levels ? self->quote_levels[line] : 0;
}

static void
build_quote_levels (GeditObsMdLive *self)
{
	guint i;

	g_free (self->quote_levels);
	self->n_quote_levels = self->model->n_lines;
	self->quote_levels = g_malloc0 (self->n_quote_levels + 1);
	for (i = 0; i < self->model->spans->len; i++)
	{
		ObsMdSpan *sp = span (self, i);

		if (sp->kind == OBS_MD_SPAN_STYLE && sp->what == OBS_MD_QUOTE && sp->start_line < self->n_quote_levels)
		{
			self->quote_levels[sp->start_line] = MAX (self->quote_levels[sp->start_line], MIN (sp->aux, 99));
		}
		else if (sp->kind == OBS_MD_SPAN_STYLE && sp->what == OBS_MD_CALLOUT && sp->start_line < self->n_quote_levels)
		{
			/* callouts: 100 + level */
			self->quote_levels[sp->start_line] = 100 + MIN (MAX (sp->aux2, 1), 99);
		}
	}
}

static void
refresh_with (GeditObsMdLive *self,
              gchar          *pre_text,
              gsize           pre_len,
              ObsMdLive      *pre_model);

static void
refresh (GeditObsMdLive *self)
{
	refresh_with (self, NULL, 0, NULL);
}

/* @pre_text and @pre_model (owned): the text of the buffer and its model,
 * computed by compute_thread() (NULL: computed here) */
static void
refresh_with (GeditObsMdLive *self,
              gchar          *pre_text,
              gsize           pre_len,
              ObsMdLive      *pre_model)
{
	GtkTextIter s;
	GtkTextIter e;
	gchar *text;
	gsize len;
	guint64 max_bytes;
	guint i;
	ObsMdLive *old = NULL;
	guint8 *old_dead = NULL;
	guint8 *old_collapsed = NULL;
	GtkTextTag **old_reserved = NULL;
	GArray *old_hm = NULL;
	GHashTable *old_index = NULL;
	guint8 *changed = NULL;
	guint n = 0;
	gint64 t0 = g_get_monotonic_time ();
	GHashTable *done_blocks;

	if (!want_shown (self))
	{
		g_free (pre_text);
		g_clear_pointer (&pre_model, obs_md_live_free);
		hide_off (self);
		return;
	}
	/* Not on screen yet: the fonts and widths are only known once the view
	 * is realized, which refreshes everything (view_realize_cb). One
	 * refresh instead of two at every Markdown open (1.5.0, D-PERF-7). */
	if (self->view != NULL && !gtk_widget_get_realized (GTK_WIDGET (self->view)))
	{
		g_free (pre_text);
		g_clear_pointer (&pre_model, obs_md_live_free);
		self->realize_pending = TRUE;
		return;
	}

	if (pre_text != NULL)
	{
		text = pre_text;
		len = pre_len;
	}
	else
	{
		gtk_text_buffer_get_bounds (self->buffer, &s, &e);
		text = gtk_text_buffer_get_text (self->buffer, &s, &e, TRUE);
		len = strlen (text);
	}
	self->applied_serial = self->edit_serial;
	max_bytes = g_settings_get_uint64 (self->settings, GEDIT_OBS_KEY_MARKDOWN_MAX_BYTES);

	if ((max_bytes > 0 && len > max_bytes) || (pre_model == NULL && !text_is_safe (text)))
	{
		g_free (text);
		g_clear_pointer (&pre_model, obs_md_live_free);
		hide_off (self);
		self->stale = FALSE;
		self->dirty_first = self->dirty_last = -1;
		return;
	}

	if (!self->view_saved)
	{
		view_state_apply (self);
		style_tags (self);
	}
	self->text_width = text_width (self);
	self->generation++;

	/* keep the previous model for the incremental update */
	if (self->shown && self->model != NULL && !self->model->truncated)
	{
		old = g_steal_pointer (&self->model);
		old_dead = g_steal_pointer (&self->dead);
		old_collapsed = g_steal_pointer (&self->collapsed);
		old_reserved = g_steal_pointer (&self->reserved);
		old_hm = g_steal_pointer (&self->hm);
	}
	else if (self->shown)
	{
		clear_tags (self);
		self->shown = FALSE;
	}
	drop_model (self);
	self->stale = FALSE;

	self->model = pre_model != NULL ? pre_model : obs_md_live_compute (text, len);
	layout_changed (self);
	g_free (text);

	/* <style> rules of the document change the element styles */
	{
		gboolean had = FALSE;
		gboolean has = FALSE;

		for (i = 0; i <= OBS_MD_N_WHATS; i++)
		{
			has = has || self->model->element_styles[i] != NULL;
			had = had || (old != NULL && old->element_styles[i] != NULL);
		}
		if (has || had)
		{
			style_tags (self);
		}
	}

	if (old != NULL)
	{
		n = gtk_text_buffer_get_line_count (self->buffer);
		changed = changed_lines (self, old, old_dead, n);
		clear_changed_lines (self, changed, n);
		old_index = g_hash_table_new (span_hash, span_equal);
		for (i = 0; i < old_hm->len; i++)
		{
			guint oi = g_array_index (old_hm, guint, i);
			ObsMdSpan *sp = &g_array_index (old->spans, ObsMdSpan, oi);

			if (!old_dead[oi] && old_collapsed[i])
			{
				g_hash_table_insert (old_index, sp, &old_reserved[2 * i]);
			}
		}
	}
	self->dirty_first = self->dirty_last = -1;

	self->hm = g_array_new (FALSE, FALSE, sizeof (guint));
	self->draw = g_array_new (FALSE, FALSE, sizeof (guint));
	self->link_spans = g_array_new (FALSE, FALSE, sizeof (guint));
	self->dead = g_malloc0 (MAX (self->model->spans->len, 1));
	active_lines (self, &self->act_first, &self->act_last);
	done_blocks = g_hash_table_new (NULL, NULL);
	build_quote_levels (self);

	for (i = 0; i < self->model->spans->len; i++)
	{
		ObsMdSpan *sp = span (self, i);
		gboolean apply = changed == NULL || touches (changed, n, sp);

		if (sp->kind == OBS_MD_SPAN_STYLE)
		{
			GtkTextIter a;
			GtkTextIter b;

			switch (sp->what)
			{
				case OBS_MD_QUOTE:
				case OBS_MD_CALLOUT:
				case OBS_MD_CODE_BLOCK:
				case OBS_MD_CODE:
				case OBS_MD_TAG:
				case OBS_MD_LIST_GUIDE:
				case OBS_MD_HTML_STYLE:
				case OBS_MD_CALLOUT_TITLE:
				case OBS_MD_H2:
				case OBS_MD_H3:
				case OBS_MD_H4:
				case OBS_MD_H5:
				case OBS_MD_H6:
					g_array_append_val (self->draw, i);
					break;
				case OBS_MD_LINK:
				case OBS_MD_LINK_BLOCKED:
				case OBS_MD_WIKILINK:
					g_array_append_val (self->link_spans, i);
					g_array_append_val (self->draw, i);
					break;
				case OBS_MD_REF_LABEL:
					/* drawn as a link (band), not clickable */
					g_array_append_val (self->draw, i);
					break;
				default:
					break;
			}
			if (!apply || !span_iters (self, sp, &a, &b))
			{
				continue;
			}
			if (sp->what == OBS_MD_LIST_ITEM)
			{
				GtkTextTag *li = list_item_tag (self, sp, quote_level_at (self, sp->start_line));

				if (li != NULL)
				{
					gtk_text_buffer_apply_tag (self->buffer, li, &a, &b);
				}
				continue;
			}
			if (sp->what == OBS_MD_HTML_STYLE || sp->what == OBS_MD_PARAGRAPH)
			{
				if (sp->aux < self->model->styles->len)
				{
					gtk_text_buffer_apply_tag (self->buffer,
					                           css_tag (self, g_ptr_array_index (self->model->styles, sp->aux)),
					                           &a, &b);
				}
				continue;
			}
			gtk_text_buffer_apply_tag (self->buffer, self->tags[sp->what], &a, &b);
			if (sp->what == OBS_MD_HIGHLIGHT && sp->aux >= 1 && sp->aux <= 6)
			{
				gtk_text_buffer_apply_tag (self->buffer, int_tag (self, "hl", (gint) sp->aux), &a, &b);
			}
			if (sp->what == OBS_MD_QUOTE)
			{
				guint lvl = CLAMP (sp->aux, 1, N_QUOTE_TAGS);
				gtk_text_buffer_apply_tag (self->buffer, self->quote_tags[lvl - 1], &a, &b);
			}
			else if (sp->what == OBS_MD_CALLOUT)
			{
				gtk_text_buffer_apply_tag (self->buffer,
				                           int_tag (self, "lm", CALLOUT_INDENT + (gint) (MAX (sp->aux2, 1) - 1) * QUOTE_STEP),
				                           &a, &b);
				/* Obsidian's callout box: room above the title, between
				 * the title and the content and below the content (only
				 * for the outermost callout: nested ones sit in it) */
				if (sp->aux2 <= 1)
				{
					if (sp->start_line == sp->reveal_first)
					{
						gtk_text_buffer_apply_tag (self->buffer,
						                           int_tag (self, "pa", (gint) (self->body_px * 0.6 + 0.5)),
						                           &a, &b);
						if (sp->reveal_last > sp->reveal_first)
						{
							gtk_text_buffer_apply_tag (self->buffer,
							                           int_tag (self, "pb", (gint) (self->body_px * 0.85 + 0.5)),
							                           &a, &b);
						}
					}
					if (sp->start_line == sp->reveal_last)
					{
						gtk_text_buffer_apply_tag (self->buffer,
						                           int_tag (self, "pb", (gint) (self->body_px * (sp->reveal_last > sp->reveal_first ? 1.6 : 0.6) + 0.5)),
						                           &a, &b);
					}
				}
			}
			else if (sp->what == OBS_MD_CALLOUT_TITLE)
			{
				Obj *o = get_obj (self, sp->aux);

				if (o != NULL)
				{
					gtk_text_buffer_apply_tag (self->buffer, fg_tag (self, &o->ccolor), &a, &b);
				}
			}
			else if (sp->what == OBS_MD_STRONG && self->pal.obsidianite)
			{
				apply_gradient (self, &a, &b);
			}
			else if (sp->what == OBS_MD_MATH_SOURCE)
			{
				color_math_source (self, sp);
			}
			else if (sp->what == OBS_MD_CODE_BLOCK && !g_hash_table_contains (done_blocks, GUINT_TO_POINTER (sp->aux + 1)))
			{
				ObsMdBlock *b2 = model_block (self, sp->aux);

				g_hash_table_add (done_blocks, GUINT_TO_POINTER (sp->aux + 1));
				if (b2 != NULL && b2->n_rows > 0)
				{
					highlight_code (self, b2, sp->start_line, sp->start_line + b2->n_rows - 1);
				}
			}
		}
		else
		{
			g_array_append_val (self->hm, i);
			if (sp->kind == OBS_MD_SPAN_MARK || sp->kind == OBS_MD_SPAN_RENDER)
			{
				g_array_append_val (self->draw, i);
			}
			else if (apply)
			{
				/* markup shown on the active line is dimmed */
				GtkTextIter a;
				GtkTextIter b;

				if (span_iters (self, sp, &a, &b))
				{
					gtk_text_buffer_apply_tag (self->buffer, self->tags[OBS_MD_MARKUP], &a, &b);
				}
			}
		}
	}
	g_hash_table_unref (done_blocks);
	apply_line_extras (self, changed, changed != NULL ? n : G_MAXUINT);

	/* collapse state: unchanged lines keep the tags of the previous model */
	self->collapsed = g_malloc0 (MAX (self->hm->len, 1));
	self->reserved = g_new0 (GtkTextTag *, 2 * MAX (self->hm->len, 1));
	for (i = 0; i < self->hm->len; i++)
	{
		ObsMdSpan *sp = span (self, g_array_index (self->hm, guint, i));
		GtkTextTag **prev;

		if (changed != NULL && !touches (changed, n, sp) &&
		    (prev = g_hash_table_lookup (old_index, sp)) != NULL)
		{
			self->collapsed[i] = TRUE;
			self->reserved[2 * i] = prev[0];
			self->reserved[2 * i + 1] = prev[1];
		}
		set_collapsed (self, i, !revealed (self, sp));
	}
	update_link_open (self);
	if (old != NULL)
	{
		g_hash_table_unref (old_index);
		obs_md_live_free (old);
		g_free (old_dead);
		g_free (old_collapsed);
		g_free (old_reserved);
		g_array_unref (old_hm);
		g_free (changed);
	}
	g_array_sort_with_data (self->draw, cmp_draw, self);
	build_line_flags (self);
	g_hash_table_foreach_remove (self->objs, obj_unused, self);

	raise_tags (self);
	self->shown = TRUE;
	gutter_align (self);
	if (self->lines != NULL)
	{
		lines_renderer_measure (GEDIT_OBS_LINES_RENDERER (self->lines));
	}

	self->last_cost = g_get_monotonic_time () - t0;
	self->max_marks_drawn = 0;
	self->max_objects_drawn = 0;
	if (self->change_time > 0)
	{
		self->last_latency = g_get_monotonic_time () - self->change_time;
		self->change_time = 0;
	}
	gtk_widget_queue_draw (GTK_WIDGET (self->view));
	g_signal_emit (self, signals[SIGNAL_RENDERED], 0);
}

static void
full_refresh (GeditObsMdLive *self)
{
	/* everything again: tags, objects (fonts or colors changed) */
	if (self->shown)
	{
		clear_tags (self);
		self->shown = FALSE;
	}
	drop_model (self);
	objs_clear (self);
	if (self->view_saved)
	{
		view_state_apply (self);
	}
	style_tags (self);
	refresh (self);
}

/* ------------------------------------------- refresh on a worker thread --- */

/* 1.5.0 (D-PERF-7): in long documents the model of an edit (cmark-gfm and
 * the Obsidian syntax, no GTK) is computed on a worker thread; the window
 * keeps taking keys meanwhile. Only the tags are changed on the main
 * thread, and only when the buffer did not change since the text was taken
 * (else the next refresh, already scheduled, starts over). */
#define ASYNC_MIN_CHARS (128 * 1024)

typedef struct
{
	gchar *text;
	gsize len;
	guint64 serial;
	ObsMdLive *model;          /* NULL: the text is shown as source */
} ComputeJob;

static void
compute_job_free (gpointer p)
{
	ComputeJob *j = p;

	g_free (j->text);
	g_clear_pointer (&j->model, obs_md_live_free);
	g_free (j);
}

static void
compute_thread (GTask        *task,
                gpointer      source,
                gpointer      task_data,
                GCancellable *cancellable)
{
	ComputeJob *j = task_data;

	if (!g_cancellable_is_cancelled (cancellable) && text_is_safe (j->text))
	{
		j->model = obs_md_live_compute (j->text, j->len);
#ifdef __GLIBC__
		/* 1.6.0 (D-PERF-8): the parse tree of a long document (100+ MB for
		 * 8 MB) was freed into this thread's arena and kept there */
		malloc_trim (0);
#endif
	}
	g_task_return_boolean (task, TRUE);
}

/**
 * gedit_obs_md_live_tune_memory:
 *
 * 1.6.0 (D-PERF-8): at most two malloc arenas (glibc), so that the memory
 * the preview's worker frees is reused instead of being held per thread
 * (peak RSS while typing in an 8 MB note: 888 → ~740 MB). Called once,
 * early in main().
 */
void
gedit_obs_md_live_tune_memory (void)
{
#ifdef __GLIBC__
	static gsize once = 0;

	if (g_once_init_enter (&once))
	{
		if (g_getenv ("MALLOC_ARENA_MAX") == NULL)
		{
			mallopt (M_ARENA_MAX, 2);
		}
		g_once_init_leave (&once, 1);
	}
#endif
}

static void start_compute (GeditObsMdLive *self);

static void
compute_done_cb (GObject      *source,
                 GAsyncResult *result,
                 gpointer      user_data)
{
	GeditObsMdLive *self = GEDIT_OBS_MD_LIVE (source);
	ComputeJob *j = g_task_get_task_data (G_TASK (result));

	if (!g_task_propagate_boolean (G_TASK (result), NULL) || self->compute_cancel == NULL ||
	    g_cancellable_is_cancelled (self->compute_cancel))
	{
		return;   /* disposed */
	}
	self->computing = FALSE;
	if (j->serial == self->edit_serial && j->serial != self->applied_serial && self->debounce_id == 0)
	{
		if (j->model == NULL)
		{
			/* not safe to show: refresh() hides the preview */
			refresh (self);
		}
		else
		{
			gchar *text = g_steal_pointer (&j->text);
			ObsMdLive *model = g_steal_pointer (&j->model);

			refresh_with (self, text, j->len, model);
		}
	}
	else if (self->compute_again && self->debounce_id == 0 && self->edit_serial != self->applied_serial)
	{
		start_compute (self);
	}
	self->compute_again = FALSE;
}

static void
start_compute (GeditObsMdLive *self)
{
	GTask *task;
	ComputeJob *j;
	GtkTextIter s;
	GtkTextIter e;

	if (self->computing)
	{
		self->compute_again = TRUE;
		return;
	}
	j = g_new0 (ComputeJob, 1);
	gtk_text_buffer_get_bounds (self->buffer, &s, &e);
	j->text = gtk_text_buffer_get_text (self->buffer, &s, &e, TRUE);
	j->len = strlen (j->text);
	j->serial = self->edit_serial;
	if (self->compute_cancel == NULL)
	{
		self->compute_cancel = g_cancellable_new ();
	}
	self->computing = TRUE;
	task = g_task_new (self, self->compute_cancel, compute_done_cb, NULL);
	g_task_set_task_data (task, j, compute_job_free);
	g_task_run_in_thread (task, compute_thread);
	g_object_unref (task);
}

/* incremental refreshes of long documents go to the worker */
static gboolean
use_worker (GeditObsMdLive *self)
{
	guint64 max_bytes = g_settings_get_uint64 (self->settings, GEDIT_OBS_KEY_MARKDOWN_MAX_BYTES);
	gint chars = gtk_text_buffer_get_char_count (self->buffer);

	return self->shown && self->model != NULL && !self->model->truncated && !self->realize_pending &&
	       chars >= ASYNC_MIN_CHARS && (max_bytes == 0 || (guint64) chars <= max_bytes) &&
	       want_shown (self);
}

static gboolean
debounce_cb (gpointer user_data)
{
	GeditObsMdLive *self = user_data;

	self->debounce_id = 0;
	if (use_worker (self))
	{
		start_compute (self);
	}
	else
	{
		refresh (self);
	}
	return G_SOURCE_REMOVE;
}

static void
schedule (GeditObsMdLive *self)
{
	guint delay;

	if (self->debounce_id != 0)
	{
		g_source_remove (self->debounce_id);
	}
	/* quick documents refresh sooner (D-MD-11) */
	delay = (guint) CLAMP (self->last_cost / 1000 * 2 + 10, GEDIT_OBS_MD_DEBOUNCE_MIN_MS, GEDIT_OBS_MD_DEBOUNCE_MS);
	self->debounce_id = g_timeout_add (delay, debounce_cb, self);
}

static void
reevaluate (GeditObsMdLive *self)
{
	if (want_shown (self))
	{
		refresh (self);
	}
	else
	{
		hide_off (self);
	}
}

/* ------------------------------------------------------- buffer events --- */

/* The links shown with their markup get the colors of Obsidian's source
 * mode: only on the active lines, so the old ones are cleared first. */
static void
update_link_open (GeditObsMdLive *self)
{
	GtkTextIter a;
	GtkTextIter b;
	guint k;

	if (self->lo_first >= 0)
	{
		line_iter (self, &a, self->lo_first);
		line_iter (self, &b, self->lo_last);
		if (!gtk_text_iter_ends_line (&b))
		{
			gtk_text_iter_forward_to_line_end (&b);
		}
		gtk_text_buffer_remove_tag (self->buffer, self->tag_link_open, &a, &b);
		gtk_text_buffer_remove_tag (self->buffer, self->tag_link_url, &a, &b);
		self->lo_first = -1;
	}
	if (self->stale || self->hm == NULL || self->act_first < 0)
	{
		return;
	}
	for (k = 0; k < self->hm->len; k++)
	{
		guint i = g_array_index (self->hm, guint, k);
		ObsMdSpan *sp = span (self, i);
		GtkTextIter es;

		if (sp->kind != OBS_MD_SPAN_HIDE || (sp->aux2 & OBS_MD_ELEMENT_REVEAL) == 0 ||
		    self->collapsed[k] || self->dead[i] ||
		    (gint) sp->reveal_last < self->act_first || (gint) sp->reveal_first > self->act_last ||
		    !span_iters (self, sp, &a, &b) || gtk_text_iter_get_char (&a) != ']' ||
		    !iter_at (self, sp->reveal_first, (sp->aux2 >> 16) & 0x7fff, &es))
		{
			continue;
		}
		/* "[" or "![": the text starts after the bracket */
		if (gtk_text_iter_get_char (&es) == '!')
		{
			gtk_text_iter_forward_char (&es);
		}
		if (gtk_text_iter_get_char (&es) != '[')
		{
			continue;
		}
		gtk_text_iter_forward_char (&es);
		if (gtk_text_iter_compare (&es, &a) < 0)
		{
			gtk_text_buffer_apply_tag (self->buffer, self->tag_link_open, &es, &a);
		}
		/* "](destination)" */
		if (gtk_text_iter_get_offset (&b) - gtk_text_iter_get_offset (&a) > 3)
		{
			GtkTextIter u0 = a;
			GtkTextIter u1 = b;

			gtk_text_iter_forward_char (&u0);
			if (gtk_text_iter_get_char (&u0) == '(')
			{
				gtk_text_iter_forward_char (&u0);
				gtk_text_iter_backward_char (&u1);
				gtk_text_buffer_apply_tag (self->buffer, self->tag_link_url, &u0, &u1);
			}
		}
	}
	self->lo_first = self->act_first;
	self->lo_last = self->act_last;
}

static void
update_active (GeditObsMdLive *self)
{
	gint first;
	gint last;
	guint k;

	if (!self->shown || self->model == NULL)
	{
		return;
	}
	/* while the mouse selects, nothing is revealed: the text would move
	 * under the pointer (button_release_cb reveals) */
	if (self->dragging)
	{
		return;
	}
	active_lines (self, &first, &last);
	if (first == self->act_first && last == self->act_last)
	{
		/* same lines: only links (shown while the cursor touches them)
		 * may change; not while an edit waits for its refresh (their
		 * columns are not current then) */
		if (!self->stale)
		{
			gboolean any = FALSE;

			for (k = 0; k < self->hm->len; k++)
			{
				ObsMdSpan *sp = span (self, g_array_index (self->hm, guint, k));

				if ((sp->kind == OBS_MD_SPAN_HIDE || sp->kind == OBS_MD_SPAN_MARK) &&
				    (sp->aux2 & OBS_MD_ELEMENT_REVEAL) != 0 &&
				    (gint) sp->reveal_last >= first && (gint) sp->reveal_first <= last)
				{
					gboolean want = !revealed (self, sp);

					if (want != self->collapsed[k])
					{
						set_collapsed (self, k, want);
						any = TRUE;
					}
				}
			}
			if (any)
			{
				update_link_open (self);
				gtk_widget_queue_draw (GTK_WIDGET (self->view));
			}
		}
		cell_edit_follow (self);
		return;
	}
	self->act_first = first;
	self->act_last = last;

	if (self->stale)
	{
		/* Spans may have moved: only reveal the new active lines now; the
		 * refresh after the edit hides the rest again. */
		GtkTextIter a;
		GtkTextIter b;

		if (first < 0)
		{
			/* the cursor is in a table edited in place: nothing shown */
			cell_edit_follow (self);
			return;
		}
		line_iter (self, &a, first);
		line_iter (self, &b, last);
		if (!gtk_text_iter_ends_line (&b))
		{
			gtk_text_iter_forward_to_line_end (&b);
		}
		gtk_text_buffer_remove_tag (self->buffer, self->tag_collapse, &a, &b);
		gtk_text_buffer_remove_tag (self->buffer, self->tag_cover, &a, &b);
		gtk_text_buffer_remove_tag (self->buffer, self->tag_pad, &a, &b);
		gtk_text_buffer_remove_tag (self->buffer, self->tag_tight, &a, &b);
		for (k = 0; k < self->hm->len; k++)
		{
			guint i = g_array_index (self->hm, guint, k);
			ObsMdSpan *sp = span (self, i);
			gboolean on_dirty = self->dirty_first >= 0 &&
			                    (gint) sp->end_line >= self->dirty_first &&
			                    (gint) sp->start_line <= self->dirty_last;

			if (!revealed (self, sp) || !self->collapsed[k])
			{
				continue;
			}
			if ((gint) sp->start_line >= first && (gint) sp->end_line <= last && sp->kind != OBS_MD_SPAN_RENDER)
			{
				self->collapsed[k] = FALSE;     /* removed just above */
			}
			else if (!on_dirty && !self->dead[i])
			{
				/* e.g. a code fence revealed by a cursor inside the
				 * block: its position is still exact */
				set_collapsed (self, k, FALSE);
			}
			/* on an edited line: cleared by the next refresh */
		}
		gtk_widget_queue_draw (GTK_WIDGET (self->view));
		return;
	}

	for (k = 0; k < self->hm->len; k++)
	{
		ObsMdSpan *sp = span (self, g_array_index (self->hm, guint, k));
		set_collapsed (self, k, !revealed (self, sp));
	}
	update_link_open (self);
	gtk_widget_queue_draw (GTK_WIDGET (self->view));
	cell_edit_follow (self);
}

static void
mark_set_cb (GtkTextBuffer  *buffer,
             GtkTextIter    *location,
             GtkTextMark    *mark,
             GeditObsMdLive *self)
{
	if (mark == gtk_text_buffer_get_insert (buffer) || mark == gtk_text_buffer_get_selection_bound (buffer))
	{
		update_active (self);
	}
}

static void
mark_dirty (GeditObsMdLive *self,
            gint            first,
            gint            last)
{
	if (self->dirty_first < 0)
	{
		self->dirty_first = first;
		self->dirty_last = last;
	}
	else
	{
		self->dirty_first = MIN (self->dirty_first, first);
		self->dirty_last = MAX (self->dirty_last, last);
	}
}

/* @nl line breaks were inserted on line @line (old coordinates): spans after
 * it move down, spans across it grow */
static void
spans_insert_lines (GeditObsMdLive *self,
                    guint           line,
                    guint           nl)
{
	guint i;

	if (self->dirty_first > (gint) line)
	{
		self->dirty_first += nl;
	}
	if (self->dirty_last > (gint) line)
	{
		self->dirty_last += nl;
	}
	if (self->model == NULL)
	{
		return;
	}
	for (i = 0; i < self->model->spans->len; i++)
	{
		ObsMdSpan *sp = span (self, i);

		if (sp->start_line > line)
		{
			sp->start_line += nl;
		}
		if (sp->end_line > line)
		{
			sp->end_line += nl;
		}
		if (sp->reveal_first > line)
		{
			sp->reveal_first += nl;
		}
		/* an element (link, bullet, box) keeps its columns: it is not
		 * stretched over the new lines (else a line break typed after a
		 * task box would reveal the box until the refresh) */
		if (sp->reveal_last > line ||
		    (sp->reveal_last == line && (sp->aux2 & OBS_MD_ELEMENT_REVEAL) == 0))
		{
			sp->reveal_last += nl;
		}
	}
}

/* lines @ls + 1 .. @le were joined into line @ls (old coordinates): spans on
 * the removed lines are dead, spans after move up */
static void
spans_delete_lines (GeditObsMdLive *self,
                    guint           ls,
                    guint           le)
{
	guint d = le - ls;
	guint i;

#define JOIN(l) ((l) > le ? (l) - d : MIN ((l), ls))
	if (self->dirty_first >= 0)
	{
		self->dirty_first = JOIN ((guint) self->dirty_first);
		self->dirty_last = JOIN ((guint) self->dirty_last);
	}
	if (self->model == NULL)
	{
		return;
	}
	for (i = 0; i < self->model->spans->len; i++)
	{
		ObsMdSpan *sp = span (self, i);

		if (sp->end_line > ls && sp->start_line <= le)
		{
			self->dead[i] = TRUE;
		}
		sp->start_line = JOIN (sp->start_line);
		sp->end_line = JOIN (sp->end_line);
		sp->reveal_first = JOIN (sp->reveal_first);
		sp->reveal_last = JOIN (sp->reveal_last);
	}
#undef JOIN
}

/* Text typed into styled text takes the styles of the character before it
 * at once, and a line that becomes an ATX heading gets its size at once, so
 * that no character is shown in the plain style until the next refresh. */
static void
inherit_styles (GeditObsMdLive    *self,
                const GtkTextIter *start,
                const GtkTextIter *end)
{
	GtkTextIter prev = *start;
	GSList *tags;
	GSList *l;
	GtkTextIter ls;
	gint level = 0;

	if (gtk_text_iter_backward_char (&prev) && gtk_text_iter_get_line (&prev) == gtk_text_iter_get_line (start))
	{
		tags = gtk_text_iter_get_tags (&prev);
		for (l = tags; l != NULL; l = l->next)
		{
			GtkTextTag *tag = l->data;
			guint i;
			gboolean ours = FALSE;

			if (tag == self->tag_collapse || tag == self->tag_cover || tag == self->tag_pad ||
			    tag == self->tag_tight || tag == self->tags[OBS_MD_MARKUP] ||
			    tag == self->tags[OBS_MD_HEADING_MARK])
			{
				continue;
			}
			for (i = 0; i < OBS_MD_N_WHATS && !ours; i++)
			{
				ours = self->tags[i] == tag;
			}
			for (i = 0; i < self->dyn_list->len && !ours; i++)
			{
				const gchar *name = NULL;

				if (g_ptr_array_index (self->dyn_list, i) == tag)
				{
					g_object_get (tag, "name", &name, NULL);
					/* colors and CSS styles, not the room of objects */
					ours = name != NULL && (strstr (name, "-fg-") != NULL || strstr (name, "-css-") != NULL);
					g_free ((gchar *) name);
				}
			}
			if (ours)
			{
				gtk_text_buffer_apply_tag (self->buffer, tag, start, end);
			}
		}
		g_slist_free (tags);
	}

	/* "# " … "###### ": a heading */
	ls = *start;
	gtk_text_iter_set_line_offset (&ls, 0);
	{
		GtkTextIter it = ls;

		while (level < 7 && gtk_text_iter_get_char (&it) == '#')
		{
			level++;
			gtk_text_iter_forward_char (&it);
		}
		if (level >= 1 && level <= 6 && (gtk_text_iter_get_char (&it) == ' ' || gtk_text_iter_ends_line (&it)))
		{
			GtkTextIter le = ls;
			guint k;
			gboolean has = FALSE;

			for (k = 0; k < 6; k++)
			{
				has = has || gtk_text_iter_has_tag (&ls, self->tags[OBS_MD_H1 + k]);
			}
			if (!has)
			{
				if (!gtk_text_iter_ends_line (&le))
				{
					gtk_text_iter_forward_to_line_end (&le);
				}
				gtk_text_iter_forward_char (&le);
				gtk_text_buffer_apply_tag (self->buffer, self->tags[OBS_MD_H1 + level - 1], &ls, &le);
			}
		}
	}
}

static void
insert_text_cb (GtkTextBuffer  *buffer,
                GtkTextIter    *location,
                gchar          *text,
                gint            len,
                GeditObsMdLive *self)
{
	/* connected after: @location is the end of the inserted text */
	gint nl = 0;
	gint i;
	gint end_line = gtk_text_iter_get_line (location);

	for (i = 0; i < len; i++)
	{
		if (text[i] == '\n' || (text[i] == '\r' && (i + 1 >= len || text[i + 1] != '\n')))
		{
			nl++;
		}
	}
	if (nl > 0)
	{
		spans_insert_lines (self, end_line - nl, nl);
	}
	mark_dirty (self, end_line - nl, end_line);

	if (self->shown && nl == 0 && len > 0 && !self->in_toggle)
	{
		GtkTextIter start = *location;

		gtk_text_iter_backward_chars (&start, g_utf8_strlen (text, len));
		inherit_styles (self, &start, location);
	}
}

static void
delete_range_cb (GtkTextBuffer  *buffer,
                 GtkTextIter    *start,
                 GtkTextIter    *end,
                 GeditObsMdLive *self)
{
	/* connected before */
	gint ls = gtk_text_iter_get_line (start);
	gint le = gtk_text_iter_get_line (end);

	if (le > ls)
	{
		spans_delete_lines (self, ls, le);
	}
	mark_dirty (self, ls, ls);
}

static void
changed_cb (GtkTextBuffer  *buffer,
            GeditObsMdLive *self)
{
	if (!want_shown (self))
	{
		return;
	}
	self->stale = TRUE;
	self->edit_serial++;
	if (self->change_time == 0)
	{
		self->change_time = g_get_monotonic_time ();
	}
	schedule (self);
}

static void
language_cb (GObject        *buffer,
             GParamSpec     *pspec,
             GeditObsMdLive *self)
{
	reevaluate (self);
}

static void
scheme_cb (GObject        *buffer,
           GParamSpec     *pspec,
           GeditObsMdLive *self)
{
	/* hidden: styled again when shown */
	if (self->shown)
	{
		full_refresh (self);
	}
}

static void
settings_cb (GSettings      *settings,
             const gchar    *key,
             GeditObsMdLive *self)
{
	reevaluate (self);
}

static void
font_settings_cb (GSettings      *settings,
                  const gchar    *key,
                  GeditObsMdLive *self)
{
	if (self->shown)
	{
		full_refresh (self);
	}
}

static void
theme_changed_cb (GeditObsTheme  *theme,
                  GeditObsMdLive *self)
{
	/* hidden: styled again when shown. With Obsidianite on, before and
	 * after, and the same palette (normal or high contrast), nothing the
	 * preview draws has changed: the theme also tells about changes of
	 * the dark variant and of the native schemes. */
	if (self->shown &&
	    !(self->pal.obsidianite && gedit_obs_theme_is_obsidianite (theme) &&
	      gedit_obs_theme_get_md_palette (theme) == self->pal_src))
	{
		full_refresh (self);
	}
}

static void
file_name_cb (GObject        *file,
              GParamSpec     *pspec,
              GeditObsMdLive *self)
{
	if (self->shown)
	{
		/* relative images may resolve differently */
		objs_clear (self);
		update_title (self);
		full_refresh (self);
	}
}

/* -------------------------------------------------------------- drawing --- */

static void
rounded_rect (cairo_t *cr,
              gdouble  x,
              gdouble  y,
              gdouble  w,
              gdouble  h,
              gdouble  r)
{
	r = MIN (r, MIN (w, h) / 2);
	cairo_new_sub_path (cr);
	cairo_arc (cr, x + w - r, y + r, r, -G_PI / 2, 0);
	cairo_arc (cr, x + w - r, y + h - r, r, 0, G_PI / 2);
	cairo_arc (cr, x + r, y + h - r, r, G_PI / 2, G_PI);
	cairo_arc (cr, x + r, y + r, r, G_PI, 3 * G_PI / 2);
	cairo_close_path (cr);
}

static void
line_yrange (GeditObsMdLive *self,
             guint           line,
             gint           *y,
             gint           *h)
{
	GtkTextIter it;

	*y = 0;
	*h = 0;
	if (iter_at (self, line, 0, &it))
	{
		gtk_text_view_get_line_yrange (GTK_TEXT_VIEW (self->view), &it, y, h);
	}
}

static gboolean
loc_at (GeditObsMdLive *self,
        guint           line,
        guint           col,
        GdkRectangle   *r)
{
	GtkTextIter it;

	if (!iter_at (self, line, col, &it))
	{
		return FALSE;
	}
	gtk_text_view_get_iter_location (GTK_TEXT_VIEW (self->view), &it, r);
	return TRUE;
}

static void
add_hit (GeditObsMdLive *self,
         gdouble         x,
         gdouble         y,
         gdouble         w,
         gdouble         h,
         HitKind         kind,
         guint           index)
{
	Hit hit;
	guint k;

	hit.rect.x = (gint) floor (x);
	hit.rect.y = (gint) floor (y);
	hit.rect.width = (gint) ceil (w);
	hit.rect.height = (gint) ceil (h);
	hit.kind = kind;
	hit.span = index;
	/* kept across partial redraws (prune_hits): an object reaching into
	 * the drawn area from far above is drawn again, but not recorded twice */
	for (k = self->hits->len; k > 0; k--)
	{
		const Hit *o = &g_array_index (self->hits, Hit, k - 1);

		if (o->kind == hit.kind && o->span == hit.span && o->rect.x == hit.rect.x && o->rect.y == hit.rect.y &&
		    o->rect.width == hit.rect.width && o->rect.height == hit.rect.height)
		{
			return;
		}
	}
	if (self->hits->len >= MAX_HITS)
	{
		g_array_set_size (self->hits, 0);
	}
	g_array_append_val (self->hits, hit);
}

static void
layout_changed (GeditObsMdLive *self)
{
	/* 0 marks an unknown entry: skip it on wrap-around */
	if (++self->layout_gen == 0)
	{
		self->layout_gen = 1;
	}
}

static void
layout_changed_alloc_cb (GtkWidget      *widget,
                         GdkRectangle   *alloc,
                         GeditObsMdLive *self)
{
	layout_changed (self);
}

static void
layout_tag_cb (GtkTextBuffer  *buffer,
               GtkTextTag     *tag,
               GtkTextIter    *start,
               GtkTextIter    *end,
               GeditObsMdLive *self)
{
	layout_changed (self);
}

typedef struct
{
	gint dy;          /* y below the top of the first line of the span */
	gint x;
	gint w;
	gint h;
} CachedRect;

/* iterates the rectangles of a span, one per display line */
typedef void (*SpanRectFunc) (GeditObsMdLive *self, cairo_t *cr, const GdkRectangle *r, gpointer data);

static void
foreach_span_rect (GeditObsMdLive  *self,
                   cairo_t         *cr,
                   const ObsMdSpan *sp,
                   SpanRectFunc     func,
                   gpointer         data)
{
	GtkTextView *tv = GTK_TEXT_VIEW (self->view);
	GtkTextIter a;
	GtkTextIter b;
	GtkTextIter it;
	gint guard = 0;

	GArray *cached = NULL;
	gint top = 0;
	gint top_h = 0;
	guint idx = (guint) (sp - &g_array_index (self->model->spans, ObsMdSpan, 0));

	if (!iter_at (self, sp->start_line, sp->start_col, &a) || !iter_at (self, sp->end_line, sp->end_col, &b))
	{
		return;
	}
	gtk_text_view_get_line_yrange (tv, &a, &top, &top_h);
	if (self->rect_cache_gen != self->layout_gen)
	{
		g_hash_table_remove_all (self->rect_cache);
		self->rect_cache_gen = self->layout_gen;
	}
	cached = g_hash_table_lookup (self->rect_cache, GUINT_TO_POINTER (idx + 1));
	if (cached != NULL)
	{
		guint k;

		for (k = 0; k < cached->len; k++)
		{
			const CachedRect *c = &g_array_index (cached, CachedRect, k);
			GdkRectangle out = { c->x, top + c->dy, c->w, c->h };

			func (self, cr, &out, data);
		}
		return;
	}
	cached = g_array_new (FALSE, FALSE, sizeof (CachedRect));
	g_hash_table_insert (self->rect_cache, GUINT_TO_POINTER (idx + 1), cached);
	it = a;
	while (gtk_text_iter_compare (&it, &b) < 0 && guard++ < 256)
	{
		GdkRectangle r1;
		GdkRectangle r2;
		GtkTextIter dl_end = it;
		GdkRectangle out;

		gtk_text_view_get_iter_location (tv, &it, &r1);
		if (!gtk_text_view_forward_display_line_end (tv, &dl_end) || gtk_text_iter_compare (&dl_end, &b) > 0)
		{
			dl_end = b;
		}
		gtk_text_view_get_iter_location (tv, &dl_end, &r2);
		out.x = r1.x;
		out.y = r1.y;
		out.width = MAX (r2.x - r1.x, 0);
		out.height = r1.height;
		if (out.width > 0)
		{
			CachedRect c = { out.y - top, out.x, out.width, out.height };

			g_array_append_val (cached, c);
			func (self, cr, &out, data);
		}
		if (gtk_text_iter_compare (&dl_end, &b) >= 0)
		{
			break;
		}
		it = dl_end;
		if (!gtk_text_view_forward_display_line (tv, &it))
		{
			break;
		}
	}
}

static void
draw_code_pill (GeditObsMdLive     *self,
                cairo_t            *cr,
                const GdkRectangle *r,
                gpointer            data)
{
	/* the box of the code font around its baseline, as a CSS inline
	 * background (Obsidian: padding 0 5px, radius 0.3rem) */
	gdouble base = r->y + r->height - self->body_descent;
	gdouble y = base - self->mono_ascent - 1;
	gdouble h = self->mono_ascent + self->mono_descent + 2;

	if (y < r->y || y + h > r->y + r->height + 2)
	{
		h = MIN (r->height, h);
		y = r->y + (r->height - h) / 2;
	}
	rounded_rect (cr, r->x - 5, y, r->width + 10, h, MIN (4.8, h / 2));
	gdk_cairo_set_source_rgba (cr, &self->pal.code_bg);
	cairo_fill (cr);
}

static void
draw_tag_pill (GeditObsMdLive     *self,
               cairo_t            *cr,
               const GdkRectangle *r,
               gpointer            data)
{
	gdouble h = MIN (r->height, self->body_px * 1.35);
	gdouble y = r->y + (r->height - h) / 2 + 1;

	rounded_rect (cr, r->x - 5, y, r->width + 10, h, h / 2);
	gdk_cairo_set_source_rgba (cr, &self->pal.tag_bg);
	cairo_fill (cr);
}

static void
draw_link_band (GeditObsMdLive     *self,
                cairo_t            *cr,
                const GdkRectangle *r,
                gpointer            data)
{
	const GdkRGBA *c = data;

	/* a 5 px band at the bottom of the text (Obsidianite) */
	cairo_rectangle (cr, r->x, r->y + r->height - 6, r->width, 5);
	gdk_cairo_set_source_rgba (cr, c);
	cairo_fill (cr);
}

static void
draw_kbd (GeditObsMdLive     *self,
          cairo_t            *cr,
          const GdkRectangle *r,
          gpointer            data)
{
	rounded_rect (cr, r->x - 4 + 0.5, r->y + 2.5, r->width + 8, r->height - 4, 3);
	gdk_cairo_set_source_rgba (cr, &self->pal.code_bg);
	cairo_fill_preserve (cr);
	gdk_cairo_set_source_rgba (cr, &self->pal.table_border);
	cairo_set_line_width (cr, 1);
	cairo_stroke (cr);
}

/* runs of consecutive lines with the same block style */
static void
draw_code_blocks (GeditObsMdLive *self,
                  cairo_t        *cr,
                  gint            text_w,
                  guint           first_line,
                  guint           last_line)
{
	guint k;

	for (k = 0; k < self->draw->len; k++)
	{
		guint i = g_array_index (self->draw, guint, k);
		ObsMdSpan *sp = span (self, i);
		ObsMdBlock *b;
		gint y0;
		gint h0;
		gint y1;
		gint h1;
		guint last;
		Obj *o;

		if (sp->kind != OBS_MD_SPAN_STYLE || sp->what != OBS_MD_CODE_BLOCK || self->dead[i])
		{
			continue;
		}
		b = model_block (self, sp->aux);
		if (b == NULL || b->n_rows == 0)
		{
			continue;
		}
		/* the first line of the block only */
		if (k > 0)
		{
			ObsMdSpan *prev = span (self, g_array_index (self->draw, guint, k - 1));

			if (prev->kind == OBS_MD_SPAN_STYLE && prev->what == OBS_MD_CODE_BLOCK && prev->aux == sp->aux &&
			    prev->start_line + 1 == sp->start_line)
			{
				continue;
			}
		}
		last = sp->start_line + b->n_rows - 1;
		if (last < first_line || sp->start_line > last_line)
		{
			continue;
		}
		line_yrange (self, sp->start_line, &y0, &h0);
		line_yrange (self, last, &y1, &h1);
		rounded_rect (cr, self->x0, y0 + 2, text_w, y1 + h1 - y0 - 4, 5);
		gdk_cairo_set_source_rgba (cr, &self->pal.code_block_bg);
		cairo_fill (cr);

		/* the language as a pill, top right; the copy button left of it
		 * while the pointer is over the block (as in Obsidian) */
		o = get_obj (self, sp->aux);
		add_hit (self, self->x0, y0 + 2, text_w, y1 + h1 - y0 - 4, HIT_CODEBOX, sp->aux);
		{
			gdouble bs = 22;
			gdouble right = self->x0 + text_w - 8;
			gdouble top = y0 + 8;
			gdouble bx;

			if (o != NULL && o->lang != NULL)
			{
				PangoRectangle log;
				gdouble px = self->body_px * 0.6 * 0.8;
				gdouble pw;
				gdouble ph;
				GdkRGBA pill = self->pal.bg;

				pango_layout_get_pixel_extents (o->lang, NULL, &log);
				pw = log.width + 2 * px;
				ph = log.height + 2;
				pill.alpha = 0.86;
				rounded_rect (cr, right - pw, top, pw, ph, MIN (8, ph / 2));
				gdk_cairo_set_source_rgba (cr, &pill);
				cairo_fill (cr);
				gdk_cairo_set_source_rgba (cr, &self->pal.accent);
				cairo_move_to (cr, right - pw + px, top + 1);
				pango_cairo_show_layout (cr, o->lang);
				right -= pw + 6;
				top += (ph - bs) / 2;
			}
			bx = right - bs;
			if (self->hover_code == (gint) sp->aux)
			{
				/* two overlapping sheets, as Obsidian's copy icon */
				rounded_rect (cr, bx, top, bs, bs, 4);
				gdk_cairo_set_source_rgba (cr, &self->pal.bg);
				cairo_fill (cr);
				cairo_set_line_width (cr, 1.4);
				gdk_cairo_set_source_rgba (cr, &self->pal.accent);
				rounded_rect (cr, bx + 8.5, top + 5.5, 8, 9, 1.5);
				cairo_stroke (cr);
				rounded_rect (cr, bx + 5.5, top + 8.5, 8, 9, 1.5);
				gdk_cairo_set_source_rgba (cr, &self->pal.bg);
				cairo_fill_preserve (cr);
				gdk_cairo_set_source_rgba (cr, &self->pal.accent);
				cairo_stroke (cr);
			}
			/* clickable also when not shown yet (the click is the hover) */
			add_hit (self, bx, top, bs, bs, HIT_COPY, sp->aux);
		}
		self->n_objects_drawn++;
	}
}

static void
draw_quotes (GeditObsMdLive *self,
             cairo_t        *cr,
             gint            text_w,
             guint           first_line,
             guint           last_line)
{
	guint k;

	for (k = 0; k < self->draw->len; k++)
	{
		guint i = g_array_index (self->draw, guint, k);
		ObsMdSpan *sp = span (self, i);
		gint y;
		gint h;
		gboolean first;
		gboolean last;
		guint l = sp->start_line;
		guint lvl;
		guint b;

		if (sp->kind != OBS_MD_SPAN_STYLE || (sp->what != OBS_MD_QUOTE && sp->what != OBS_MD_CALLOUT) ||
		    self->dead[i] || l < first_line || l > last_line)
		{
			continue;
		}
		line_yrange (self, l, &y, &h);
		/* first / last line of the outermost quote */
		first = l == 0 || l - 1 >= self->n_line_flags || !(self->line_flags[l - 1] & LINE_QUOTE);
		last = l + 1 >= self->n_line_flags || !(self->line_flags[l + 1] & LINE_QUOTE);
		if (sp->what == OBS_MD_CALLOUT)
		{
			Obj *o = get_obj (self, sp->aux);
			GdkRGBA bgc;
			gdouble top = first ? y + 3 : y;
			gdouble bot = last ? y + h - 3 : y + h;
			gdouble x0 = self->x0 + (MAX (sp->aux2, 1) - 1) * QUOTE_STEP;

			if (o == NULL)
			{
				continue;
			}
			bgc = o->ccolor;
			bgc.alpha = 0.1;
			gdk_cairo_set_source_rgba (cr, &bgc);
			/* rounded at the box's corners (radius 4, as in Obsidian) */
			{
				gdouble rr = 4;
				gdouble x1 = text_w;

				cairo_new_path (cr);
				if (first)
				{
					cairo_arc (cr, x0 + rr, top + rr, rr, G_PI, 1.5 * G_PI);
					cairo_arc (cr, x1 - rr, top + rr, rr, 1.5 * G_PI, 2 * G_PI);
				}
				else
				{
					cairo_move_to (cr, x0, top);
					cairo_line_to (cr, x1, top);
				}
				if (last)
				{
					cairo_arc (cr, x1 - rr, bot - rr, rr, 0, 0.5 * G_PI);
					cairo_arc (cr, x0 + rr, bot - rr, rr, 0.5 * G_PI, G_PI);
				}
				else
				{
					cairo_line_to (cr, x1, bot);
					cairo_line_to (cr, x0, bot);
				}
				cairo_close_path (cr);
			}
			cairo_fill (cr);
			self->n_objects_drawn += first ? 1 : 0;
			continue;
		}

		lvl = CLAMP (sp->aux, 1, N_QUOTE_TAGS);
		if (lvl == 1)
		{
			/* background: a soft gradient, as in Obsidianite */
			cairo_pattern_t *pat = cairo_pattern_create_linear (self->x0, y, self->x0 + text_w, y + h);
			GdkRGBA a = self->pal.quote_bg;
			GdkRGBA z = self->pal.bg;

			z.alpha = 0;
			cairo_pattern_add_color_stop_rgba (pat, 0, a.red, a.green, a.blue, a.alpha);
			cairo_pattern_add_color_stop_rgba (pat, 1, z.red, z.green, z.blue, 0);
			cairo_rectangle (cr, self->x0, y, text_w, h);
			cairo_set_source (cr, pat);
			cairo_fill (cr);
			cairo_pattern_destroy (pat);
			/* a rule above every row (shorter between rows), one below the last */
			for (b = 0; b < 2; b++)
			{
				gboolean top = b == 0;
				gdouble ww = text_w * (top ? (first ? 0.6 : 0.4) : 0.25);
				gdouble ly = top ? y : y + h - 2;
				GdkRGBA r = self->pal.quote_rule;

				if (!top && !last)
				{
					continue;
				}
				if (top && !first)
				{
					r.alpha *= 0.8;
				}
				pat = cairo_pattern_create_linear (self->x0, 0, self->x0 + ww, 0);
				cairo_pattern_add_color_stop_rgba (pat, 0, r.red, r.green, r.blue, r.alpha);
				cairo_pattern_add_color_stop_rgba (pat, 1, r.red, r.green, r.blue, 0);
				cairo_rectangle (cr, self->x0, ly, ww, top && !first ? 1.5 : 2);
				cairo_set_source (cr, pat);
				cairo_fill (cr);
				cairo_pattern_destroy (pat);
			}
		}
		gdk_cairo_set_source_rgba (cr, &self->pal.quote_border);
		for (b = 0; b < lvl; b++)
		{
			cairo_rectangle (cr, self->x0 + (gint) b * QUOTE_STEP, y, 3, h);
		}
		cairo_fill (cr);
	}
}

static void
draw_below (GeditObsMdLive *self,
            cairo_t        *cr,
            guint           first_line,
            guint           last_line,
            gint            text_w)
{
	guint k;

	draw_quotes (self, cr, text_w, first_line, last_line);
	draw_code_blocks (self, cr, text_w, first_line, last_line);

	for (k = 0; k < self->draw->len; k++)
	{
		guint i = g_array_index (self->draw, guint, k);
		ObsMdSpan *sp = span (self, i);

		if (sp->end_line < first_line || self->dead[i])
		{
			continue;
		}
		if (sp->start_line > last_line)
		{
			break;
		}
		if (sp->kind != OBS_MD_SPAN_STYLE)
		{
			continue;
		}
		switch (sp->what)
		{
			case OBS_MD_CODE:
				foreach_span_rect (self, cr, sp, draw_code_pill, NULL);
				break;
			case OBS_MD_TAG:
				foreach_span_rect (self, cr, sp, draw_tag_pill, NULL);
				break;
			case OBS_MD_LINK:
			case OBS_MD_REF_LABEL:
				if (self->pal.obsidianite && !revealed (self, sp))
				{
					foreach_span_rect (self, cr, sp, draw_link_band, &self->pal.link_band);
				}
				break;
			case OBS_MD_WIKILINK:
				if (self->pal.obsidianite)
				{
					foreach_span_rect (self, cr, sp, draw_link_band, &self->pal.wikilink_band);
				}
				break;
			case OBS_MD_HTML_STYLE:
				if (sp->aux < self->model->styles->len &&
				    (((ObsMdTextStyle *) g_ptr_array_index (self->model->styles, sp->aux))->set & OBS_MD_STYLE_KBD))
				{
					foreach_span_rect (self, cr, sp, draw_kbd, NULL);
				}
				break;
			case OBS_MD_LIST_GUIDE:
			{
				GdkRectangle r;
				gint y;
				gint h;

				if (!loc_at (self, sp->start_line, MIN (sp->aux2, sp->end_col), &r))
				{
					break;
				}
				line_yrange (self, sp->start_line, &y, &h);
				gdk_cairo_set_source_rgba (cr, &self->pal.guide);
				cairo_rectangle (cr, r.x + self->body_px * 0.2, y, 1.5, h);
				cairo_fill (cr);
				break;
			}
			case OBS_MD_H2:
			case OBS_MD_H3:
			case OBS_MD_H4:
			case OBS_MD_H5:
			case OBS_MD_H6:
				if (self->pal.obsidianite)
				{
					/* a pink rule that fades out (Obsidianite) */
					GdkRectangle r;
					cairo_pattern_t *pat;
					GdkRGBA c = self->pal.heading_rule;
					gdouble ww = text_w * 0.35;
					gdouble x0;

					if (!loc_at (self, sp->start_line, 0, &r))
					{
						break;
					}
					x0 = r.x;
					{
						GtkTextIter it;
						GdkRectangle r2;
						gint guard = 0;

						/* the start of the heading text: after collapsed markup */
						if (iter_at (self, sp->start_line, 0, &it))
						{
							while (gtk_text_iter_has_tag (&it, self->tag_collapse) && guard++ < 16)
							{
								gtk_text_iter_forward_char (&it);
							}
							gtk_text_view_get_iter_location (GTK_TEXT_VIEW (self->view), &it, &r2);
							x0 = r2.x;
							r = r2;
						}
					}
					pat = cairo_pattern_create_linear (x0, 0, x0 + ww, 0);
					cairo_pattern_add_color_stop_rgba (pat, 0, c.red, c.green, c.blue, 1);
					cairo_pattern_add_color_stop_rgba (pat, 1, c.red, c.green, c.blue, 0);
					cairo_rectangle (cr, x0, r.y + r.height + 1, ww, 1.5);
					cairo_set_source (cr, pat);
					cairo_fill (cr);
					cairo_pattern_destroy (pat);
				}
				break;
			default:
				break;
		}
	}
}

static void
draw_checkbox (GeditObsMdLive *self,
               cairo_t        *cr,
               gdouble         x,
               gdouble         cy,
               gdouble         side,
               gboolean        done)
{
	gdouble y = cy - side / 2;

	rounded_rect (cr, x + 1, y + 1, side - 2, side - 2, 3);
	if (done)
	{
		gdk_cairo_set_source_rgba (cr, &self->pal.checkbox_fill);
		cairo_fill_preserve (cr);
		gdk_cairo_set_source_rgba (cr, &self->pal.checkbox_fill);
		cairo_set_line_width (cr, 2);
		cairo_stroke (cr);
		gdk_cairo_set_source_rgba (cr, &self->pal.checkbox_tick);
		cairo_set_line_width (cr, MAX (1.6, side / 9.0));
		cairo_set_line_cap (cr, CAIRO_LINE_CAP_ROUND);
		cairo_set_line_join (cr, CAIRO_LINE_JOIN_ROUND);
		cairo_move_to (cr, x + side * 0.27, y + side * 0.52);
		cairo_line_to (cr, x + side * 0.43, y + side * 0.68);
		cairo_line_to (cr, x + side * 0.74, y + side * 0.34);
		cairo_stroke (cr);
	}
	else
	{
		gdk_cairo_set_source_rgba (cr, &self->pal.checkbox);
		cairo_set_line_width (cr, 2);
		cairo_stroke (cr);
	}
}

/* The callout icons are Lucide's (lucide-static 1.91.0, ISC license, see
 * data/licenses/LICENSE-Lucide.txt), the set Obsidian uses: SVG path data
 * in a 24×24 box, stroked 2 units wide with round ends ('|' separates the
 * path elements; <circle> and <rect> are written as paths). */
static const struct
{
	gchar icon;
	const gchar *d;
} callout_icons[] = {
	/* pencil */
	{ 'n', "M21.174 6.812a1 1 0 0 0-3.986-3.987L3.842 16.174a2 2 0 0 0-.5.83l-1.321 4.352a.5.5 0 0 0 .623.622l4.353-1.32a2 2 0 0 0 .83-.497z"
	       "|m15 5 4 4" },
	/* clipboard-list */
	{ 'a', "M9 2h6a1 1 0 0 1 1 1v2a1 1 0 0 1-1 1H9a1 1 0 0 1-1-1V3a1 1 0 0 1 1-1z|"
	       "M16 4h2a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2h2|M12 11h4|"
	       "M12 16h4|M8 11h.01|M8 16h.01" },
	/* info */
	{ 'i', "M22 12a10 10 0 1 1-20 0a10 10 0 1 1 20 0z|M12 16v-4|M12 8h.01" },
	/* circle-check */
	{ 't', "M22 12a10 10 0 1 1-20 0a10 10 0 1 1 20 0z|m16 9-5.5 5.5L8 12" },
	/* flame */
	{ 'f', "M12 3q1 4 4 6.5t3 5.5a1 1 0 0 1-14 0 5 5 0 0 1 1-3 1 1 0 0 0 5 0c0-2-1.5-3-1.5-5q0-2 2.5-4" },
	/* check */
	{ 'c', "M20 6 9 17l-5-5" },
	/* circle-help */
	{ 'q', "M22 12a10 10 0 1 1-20 0a10 10 0 1 1 20 0z|M9 9.5a3 2.5 0 0 1 6 0c0 2-2 2-3 3.5|"
	       "M12 17h.01" },
	/* triangle-alert */
	{ 'w', "m21.73 18-8-14a2 2 0 0 0-3.48 0l-8 14A2 2 0 0 0 4 21h16a2 2 0 0 0 1.73-3|M12 9v4|"
	       "M12 17h.01" },
	/* x */
	{ 'x', "M18 6 6 18|m6 6 12 12" },
	/* zap */
	{ 'z', "M15.914 4a1.5 1.5 0 0 0-2.474-1.561l-9 9A1.5 1.5 0 0 0 5.5 14h4.002a.5.5 0 0 1 .471.666L8.086 20a1.5 1.5 0 0 0 2.475 1.56l9-9A1.5 1.5 0 0 0 18.5 10h-3.997a.5.5 0 0 1-.472-.667z" },
	/* bug */
	{ 'b', "M12 20v-9|M14 7a4 4 0 0 1 4 4v3a6 6 0 0 1-12 0v-3a4 4 0 0 1 4-4z|M14.12 3.88 16 2|"
	       "M21 21a4 4 0 0 0-3.81-4|M21 5a4 4 0 0 1-3.55 3.97|M22 13h-4|M3 21a4 4 0 0 1 3.81-4|"
	       "M3 5a4 4 0 0 0 3.55 3.97|M6 13H2|m8 2 1.88 1.88|M9 7.13V6a3 3 0 1 1 6 0v1.13" },
	/* list */
	{ 'e', "M3 5h.01|M3 12h.01|M3 19h.01|M8 5h13|M8 12h13|M8 19h13" },
	/* quote */
	{ '\"', "M16 3a2 2 0 0 0-2 2v6a2 2 0 0 0 2 2 1 1 0 0 1 1 1v1a2 2 0 0 1-2 2 1 1 0 0 0-1 1v2a1 1 0 0 0 1 1 6 6 0 0 0 6-6V5a2 2 0 0 0-2-2z"
	       "|"
	       "M5 3a2 2 0 0 0-2 2v6a2 2 0 0 0 2 2 1 1 0 0 1 1 1v1a2 2 0 0 1-2 2 1 1 0 0 0-1 1v2a1 1 0 0 0 1 1 6 6 0 0 0 6-6V5a2 2 0 0 0-2-2z" },
};

static gboolean
svg_number (const gchar **p,
            gdouble      *v)
{
	const gchar *q = *p;
	gchar *end;

	while (*q == ' ' || *q == ',')
	{
		q++;
	}
	if (!(g_ascii_isdigit (*q) || *q == '-' || *q == '+' || *q == '.'))
	{
		return FALSE;
	}
	*v = g_ascii_strtod (q, &end);
	if (end == q)
	{
		return FALSE;
	}
	*p = end;
	return TRUE;
}

/* an arc flag: one digit, which may stand right before the next number */
static gboolean
svg_flag (const gchar **p,
          gboolean     *v)
{
	const gchar *q = *p;

	while (*q == ' ' || *q == ',')
	{
		q++;
	}
	if (*q != '0' && *q != '1')
	{
		return FALSE;
	}
	*v = *q == '1';
	*p = q + 1;
	return TRUE;
}

/* SVG's endpoint arc (F.6.5 of the SVG 1.1 implementation notes) */
static void
svg_arc (cairo_t *cr,
         gdouble  x1,
         gdouble  y1,
         gdouble  rx,
         gdouble  ry,
         gdouble  phi_deg,
         gboolean large,
         gboolean sweep,
         gdouble  x2,
         gdouble  y2)
{
	gdouble phi = phi_deg * G_PI / 180.0;
	gdouble cp = cos (phi);
	gdouble sp = sin (phi);
	gdouble dx = (x1 - x2) / 2;
	gdouble dy = (y1 - y2) / 2;
	gdouble x1p = cp * dx + sp * dy;
	gdouble y1p = -sp * dx + cp * dy;
	gdouble lam;
	gdouble num;
	gdouble den;
	gdouble co;
	gdouble cxp;
	gdouble cyp;
	gdouble t1;
	gdouble t2;

	rx = fabs (rx);
	ry = fabs (ry);
	if (rx < 1e-9 || ry < 1e-9)
	{
		cairo_line_to (cr, x2, y2);
		return;
	}
	lam = (x1p * x1p) / (rx * rx) + (y1p * y1p) / (ry * ry);
	if (lam > 1)
	{
		rx *= sqrt (lam);
		ry *= sqrt (lam);
	}
	num = rx * rx * ry * ry - rx * rx * y1p * y1p - ry * ry * x1p * x1p;
	den = rx * rx * y1p * y1p + ry * ry * x1p * x1p;
	co = den > 0 ? sqrt (MAX (0, num / den)) : 0;
	if (large == sweep)
	{
		co = -co;
	}
	cxp = co * rx * y1p / ry;
	cyp = -co * ry * x1p / rx;
	t1 = atan2 ((y1p - cyp) / ry, (x1p - cxp) / rx);
	t2 = atan2 ((-y1p - cyp) / ry, (-x1p - cxp) / rx);

	cairo_save (cr);
	cairo_translate (cr, cp * cxp - sp * cyp + (x1 + x2) / 2, sp * cxp + cp * cyp + (y1 + y2) / 2);
	cairo_rotate (cr, phi);
	cairo_scale (cr, rx, ry);
	if (sweep)
	{
		cairo_arc (cr, 0, 0, 1, t1, t2);
	}
	else
	{
		cairo_arc_negative (cr, 0, 0, 1, t1, t2);
	}
	cairo_restore (cr);
}

/* Adds the path data d (absolute and relative M L H V C S Q T A Z; '|'
 * starts a new path element) to the current path. Malformed data ends
 * the path; the data is fixed (above), so it is only a safeguard. */
static void
svg_path (cairo_t     *cr,
          const gchar *d)
{
	gdouble cx = 0;
	gdouble cy = 0;
	gdouble sx = 0;
	gdouble sy = 0;
	gdouble lcx = 0;   /* the last control point, for S */
	gdouble lcy = 0;
	gchar cmd = 0;
	gchar prev = 0;
	const gchar *p = d;

	while (*p != '\0')
	{
		gdouble a[6];
		gboolean f1;
		gboolean f2;
		gboolean rel;
		gchar up;

		while (*p == ' ' || *p == ',')
		{
			p++;
		}
		if (*p == '\0')
		{
			break;
		}
		if (*p == '|')
		{
			/* a path element of its own: a first "m" is absolute */
			cairo_new_sub_path (cr);
			prev = cmd = 0;
			cx = cy = sx = sy = 0;
			p++;
			continue;
		}
		if (g_ascii_isalpha (*p))
		{
			cmd = *p++;
		}
		else if (cmd == 0)
		{
			return;
		}
		rel = g_ascii_islower (cmd);
		up = g_ascii_toupper (cmd);
		switch (up)
		{
			case 'Z':
				cairo_close_path (cr);
				cx = sx;
				cy = sy;
				cmd = 0;
				break;
			case 'M':
			case 'L':
				if (!svg_number (&p, &a[0]) || !svg_number (&p, &a[1]))
				{
					return;
				}
				if (rel)
				{
					a[0] += cx;
					a[1] += cy;
				}
				if (up == 'M')
				{
					cairo_move_to (cr, a[0], a[1]);
					sx = a[0];
					sy = a[1];
					/* more pairs after M are lines */
					cmd = rel ? 'l' : 'L';
				}
				else
				{
					cairo_line_to (cr, a[0], a[1]);
				}
				cx = a[0];
				cy = a[1];
				break;
			case 'H':
			case 'V':
				if (!svg_number (&p, &a[0]))
				{
					return;
				}
				if (up == 'H')
				{
					cx = rel ? cx + a[0] : a[0];
				}
				else
				{
					cy = rel ? cy + a[0] : a[0];
				}
				cairo_line_to (cr, cx, cy);
				break;
			case 'C':
			case 'S':
			{
				guint k;
				guint n = up == 'C' ? 6 : 4;

				for (k = 0; k < n; k++)
				{
					if (!svg_number (&p, &a[k]))
					{
						return;
					}
					if (rel)
					{
						a[k] += (k % 2 == 0) ? cx : cy;
					}
				}
				if (up == 'S')
				{
					/* the first control point mirrors the last one */
					a[4] = a[2];
					a[5] = a[3];
					a[2] = a[0];
					a[3] = a[1];
					if (prev == 'C' || prev == 'S')
					{
						a[0] = 2 * cx - lcx;
						a[1] = 2 * cy - lcy;
					}
					else
					{
						a[0] = cx;
						a[1] = cy;
					}
				}
				cairo_curve_to (cr, a[0], a[1], a[2], a[3], a[4], a[5]);
				lcx = a[2];
				lcy = a[3];
				cx = a[4];
				cy = a[5];
				break;
			}
			case 'Q':
			case 'T':
			{
				/* quadratic: as a cubic with the control points 2/3 of
				 * the way to the quadratic one */
				guint k;
				guint nq = up == 'Q' ? 4 : 2;
				gdouble qx;
				gdouble qy;

				for (k = 0; k < nq; k++)
				{
					if (!svg_number (&p, &a[k]))
					{
						return;
					}
					if (rel)
					{
						a[k] += (k % 2 == 0) ? cx : cy;
					}
				}
				if (up == 'T')
				{
					a[2] = a[0];
					a[3] = a[1];
					qx = (prev == 'Q' || prev == 'T') ? 2 * cx - lcx : cx;
					qy = (prev == 'Q' || prev == 'T') ? 2 * cy - lcy : cy;
				}
				else
				{
					qx = a[0];
					qy = a[1];
				}
				cairo_curve_to (cr, cx + 2.0 / 3 * (qx - cx), cy + 2.0 / 3 * (qy - cy),
				                a[2] + 2.0 / 3 * (qx - a[2]), a[3] + 2.0 / 3 * (qy - a[3]), a[2], a[3]);
				lcx = qx;
				lcy = qy;
				cx = a[2];
				cy = a[3];
				break;
			}
			case 'A':
				if (!svg_number (&p, &a[0]) || !svg_number (&p, &a[1]) || !svg_number (&p, &a[2]) ||
				    !svg_flag (&p, &f1) || !svg_flag (&p, &f2) ||
				    !svg_number (&p, &a[3]) || !svg_number (&p, &a[4]))
				{
					return;
				}
				if (rel)
				{
					a[3] += cx;
					a[4] += cy;
				}
				svg_arc (cr, cx, cy, a[0], a[1], a[2], f1, f2, a[3], a[4]);
				cx = a[3];
				cy = a[4];
				break;
			default:
				return;
		}
		prev = up;
	}
}

static void
draw_callout_icon (cairo_t       *cr,
                   gchar          icon,
                   gdouble        x,
                   gdouble        y,
                   gdouble        s,
                   const GdkRGBA *c)
{
	guint i;
	const gchar *d = callout_icons[0].d;

	for (i = 0; i < G_N_ELEMENTS (callout_icons); i++)
	{
		if (callout_icons[i].icon == icon)
		{
			d = callout_icons[i].d;
			break;
		}
	}
	cairo_save (cr);
	cairo_new_path (cr);
	cairo_translate (cr, x, y);
	cairo_scale (cr, s / 24.0, s / 24.0);
	svg_path (cr, d);
	cairo_restore (cr);
	gdk_cairo_set_source_rgba (cr, c);
	cairo_set_line_width (cr, MAX (1.2, s / 12.0));
	cairo_set_line_cap (cr, CAIRO_LINE_CAP_ROUND);
	cairo_set_line_join (cr, CAIRO_LINE_JOIN_ROUND);
	cairo_stroke (cr);
}

static void
draw_hr (GeditObsMdLive *self,
         cairo_t        *cr,
         gdouble         y,
         gint            text_w)
{
	cairo_pattern_t *pat;
	GdkRGBA c = self->pal.hr;
	gdouble mid = text_w / 2.0;
	gdouble gap = self->body_px * 1.4;
	cairo_text_extents_t ext;

	pat = cairo_pattern_create_linear (self->x0, 0, self->x0 + text_w, 0);
	cairo_pattern_add_color_stop_rgba (pat, 0, c.red, c.green, c.blue, 0);
	cairo_pattern_add_color_stop_rgba (pat, 0.5, c.red, c.green, c.blue, c.alpha);
	cairo_pattern_add_color_stop_rgba (pat, 1, c.red, c.green, c.blue, 0);
	cairo_set_source (cr, pat);
	cairo_rectangle (cr, self->x0 + 2, floor (y), mid - gap - 2, 1);
	cairo_rectangle (cr, self->x0 + mid + gap, floor (y), text_w - mid - gap - 2, 1);
	cairo_fill (cr);
	cairo_pattern_destroy (pat);

	if (self->pal.obsidianite)
	{
		/* "§" turned by 60°, in the sub accent */
		cairo_save (cr);
		cairo_translate (cr, self->x0 + mid, y);
		cairo_rotate (cr, G_PI / 3);
		cairo_select_font_face (cr, "Rubik", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
		cairo_set_font_size (cr, self->body_px * 1.0);
		cairo_text_extents (cr, "§", &ext);
		gdk_cairo_set_source_rgba (cr, &self->pal.hr_symbol);
		cairo_move_to (cr, -ext.width / 2 - ext.x_bearing, -ext.height / 2 - ext.y_bearing);
		cairo_show_text (cr, "§");
		cairo_restore (cr);
	}
}

static void
draw_table (GeditObsMdLive  *self,
            cairo_t         *cr,
            const ObsMdSpan *sp,
            Obj             *o)
{
	guint r = sp->aux2;
	guint k;
	gint y;
	gint h;
	gdouble x;
	gdouble x0 = 1;
	GdkRectangle lr;

	if (o == NULL || r >= o->nrows)
	{
		return;
	}
	line_yrange (self, sp->start_line, &y, &h);
	if (loc_at (self, sp->start_line, 0, &lr))
	{
		x0 = lr.x + 1;
	}
	/* the header row reaches down to the first body row (over the
	 * delimiter row); the last row ends above the space below the table */
	if (r == 0 && o->nrows > 1)
	{
		guint m;

		for (m = 0; m < self->draw->len; m++)
		{
			ObsMdSpan *n2 = span (self, g_array_index (self->draw, guint, m));

			if (n2->kind == OBS_MD_SPAN_RENDER && n2->what == OBS_MD_TABLE_ROW && n2->aux == sp->aux && n2->aux2 == 1)
			{
				gint y2;
				gint h2;

				line_yrange (self, n2->start_line, &y2, &h2);
				h = y2 - y;
				break;
			}
		}
	}
	if (r + 1 == o->nrows)
	{
		h = (gint) MAX (o->rowh[r], h - self->body_px * 0.5);
	}

	add_hit (self, x0, y, o->w, h, HIT_TABLE_ROW, (guint) (sp - &g_array_index (self->model->spans, ObsMdSpan, 0)));
	cell_edit_geometry (self, sp, x0, y, h, o);
	x = x0;
	for (k = 0; k < o->ncols; k++)
	{
		PangoLayout *l = o->cells[r * o->ncols + k];
		PangoRectangle log;

		pango_layout_get_pixel_extents (l, NULL, &log);
		gdk_cairo_set_source_rgba (cr, &self->pal.text);
		cairo_move_to (cr, x + TABLE_PAD_X, y + TABLE_PAD_Y);
		pango_cairo_show_layout (cr, l);
		x += o->colw[k];
	}

	/* borders */
	gdk_cairo_set_source_rgba (cr, &self->pal.table_border);
	cairo_set_line_width (cr, 1);
	cairo_rectangle (cr, floor (x0) + 0.5, floor (y) + 0.5, floor (o->w) - 1, h);
	x = x0;
	for (k = 0; k + 1 < o->ncols; k++)
	{
		x += o->colw[k];
		cairo_move_to (cr, floor (x) + 0.5, y);
		cairo_line_to (cr, floor (x) + 0.5, y + h);
	}
	cairo_stroke (cr);
	self->n_objects_drawn++;
}

static void
draw_frontmatter (GeditObsMdLive  *self,
                  cairo_t         *cr,
                  const ObsMdSpan *sp,
                  Obj             *o,
                  gint             text_w)
{
	gint y;
	gint h;
	gdouble yy;
	guint r;
	gdouble key_w = 7.0 * self->body_px * 0.9;
	gdouble val_x = 24 + key_w + 11;
	PangoRectangle log;

	if (o == NULL || sp->aux2 != 0)
	{
		return;
	}
	line_yrange (self, sp->start_line, &y, &h);
	yy = y + 4;
	cairo_save (cr);
	cairo_translate (cr, self->x0, 0);
	gdk_cairo_set_source_rgba (cr, &self->pal.title);
	cairo_move_to (cr, 0, yy);
	pango_cairo_show_layout (cr, o->ptitle);
	pango_layout_get_pixel_extents (o->ptitle, NULL, &log);
	yy += log.height + 10;

	for (r = 0; r < o->nrows; r++)
	{
		gchar type = r < strlen (o->types) ? o->types[r] : OBS_MD_PROP_TEXT;
		gdouble rh = o->proph[r];
		gdouble cy = yy + PROP_ROW_PAD + self->body_px * 0.62;
		gdouble ix = 2;
		gdouble is = self->body_px * 0.8;

		/* icon */
		gdk_cairo_set_source_rgba (cr, &self->pal.prop_key);
		cairo_set_line_width (cr, 1.3);
		if (type == OBS_MD_PROP_DATE || type == OBS_MD_PROP_DATETIME)
		{
			rounded_rect (cr, ix + 0.5, cy - is / 2 + 0.5, is, is, 2);
			cairo_move_to (cr, ix, cy - is / 2 + is * 0.3);
			cairo_line_to (cr, ix + is, cy - is / 2 + is * 0.3);
			cairo_stroke (cr);
		}
		else if (type == OBS_MD_PROP_LIST || type == OBS_MD_PROP_TAGS)
		{
			gint q;

			for (q = 0; q < 3; q++)
			{
				cairo_arc (cr, ix + 1.5, cy - is * 0.33 + q * is * 0.33, 1.2, 0, 2 * G_PI);
				cairo_fill (cr);
				cairo_move_to (cr, ix + 5, cy - is * 0.33 + q * is * 0.33);
				cairo_line_to (cr, ix + is, cy - is * 0.33 + q * is * 0.33);
				cairo_stroke (cr);
			}
		}
		else if (type == OBS_MD_PROP_BOOL)
		{
			rounded_rect (cr, ix + 0.5, cy - is / 2 + 0.5, is, is, 2);
			cairo_stroke (cr);
			cairo_move_to (cr, ix + is * 0.25, cy);
			cairo_line_to (cr, ix + is * 0.45, cy + is * 0.2);
			cairo_line_to (cr, ix + is * 0.78, cy - is * 0.2);
			cairo_stroke (cr);
		}
		else
		{
			gint q;

			for (q = 0; q < 3; q++)
			{
				cairo_move_to (cr, ix, cy - is * 0.3 + q * is * 0.3);
				cairo_line_to (cr, ix + (q == 2 ? is * 0.65 : is), cy - is * 0.3 + q * is * 0.3);
			}
			cairo_stroke (cr);
		}

		/* key */
		pango_layout_get_pixel_extents (o->keys[r], NULL, &log);
		gdk_cairo_set_source_rgba (cr, &self->pal.prop_key);
		cairo_move_to (cr, 24, cy - log.height / 2.0);
		pango_cairo_show_layout (cr, o->keys[r]);

		/* value */
		if (o->items[r] != NULL)
		{
			gdouble x = val_x;
			gdouble py = yy + PROP_ROW_PAD;
			guint i;
			gdouble val_w = MAX (text_w - val_x - 8, 80);

			for (i = 0; i < o->items[r]->len; i++)
			{
				PangoLayout *l = g_ptr_array_index (o->items[r], i);
				gdouble ph = self->body_px * 1.25;

				pango_layout_get_pixel_extents (l, NULL, &log);
				if (x > val_x && x + log.width + 16 > val_x + val_w)
				{
					x = val_x;
					py += ph + 6;
				}
				rounded_rect (cr, x, py, log.width + 16, ph, type == OBS_MD_PROP_TAGS ? ph / 2 : 4);
				gdk_cairo_set_source_rgba (cr, type == OBS_MD_PROP_TAGS ? &self->pal.tag_bg : &self->pal.code_bg);
				cairo_fill (cr);
				gdk_cairo_set_source_rgba (cr, type == OBS_MD_PROP_TAGS ? &self->pal.tag_fg : &self->pal.text);
				cairo_move_to (cr, x + 8, py + (ph - log.height) / 2);
				pango_cairo_show_layout (cr, l);
				x += log.width + 16 + 6;
			}
		}
		else if (type == OBS_MD_PROP_BOOL)
		{
			ObsMdBlock *mb = model_block (self, sp->aux);
			const gchar *v = mb != NULL && mb->cells != NULL && 2 * r + 1 < mb->cells->len
			                 ? g_ptr_array_index (mb->cells, 2 * r + 1) : NULL;

			draw_checkbox (self, cr, val_x, cy, self->body_px * 0.95,
			               v != NULL && g_ascii_strcasecmp (v, "true") == 0);
		}
		else if (o->vals[r] != NULL)
		{
			gdouble vx = val_x;

			pango_layout_get_pixel_extents (o->vals[r], NULL, &log);
			gdk_cairo_set_source_rgba (cr, &self->pal.text);
			cairo_move_to (cr, vx, yy + PROP_ROW_PAD + (self->body_px * 1.25 - MIN (log.height, self->body_px * 1.25)) / 2);
			pango_cairo_show_layout (cr, o->vals[r]);
		}
		yy += rh;
	}
	cairo_restore (cr);
	self->n_objects_drawn++;
}

static void
draw_math_popup (GeditObsMdLive *self,
                 cairo_t        *cr,
                 gint            text_w)
{
	guint k;

	/* LaTeX Suite: while a formula is edited, its rendering below it */
	for (k = 0; k < self->draw->len; k++)
	{
		guint i = g_array_index (self->draw, guint, k);
		ObsMdSpan *sp = span (self, i);
		Obj *o;
		gint y;
		gint h;
		gdouble bw;
		gdouble bh;
		gdouble bx;
		gdouble by;
		GtkTextIter ins;
		guint line;
		gint col;
		ObsMathColor fg;

		if (sp->kind != OBS_MD_SPAN_RENDER || (sp->what != OBS_MD_MATH_INLINE && sp->what != OBS_MD_MATH_BLOCK) ||
		    self->dead[i] || self->stale || !revealed (self, sp))
		{
			continue;
		}
		if (sp->what == OBS_MD_MATH_BLOCK && sp->aux2 != 0)
		{
			continue;
		}
		gtk_text_buffer_get_iter_at_mark (self->buffer, &ins, gtk_text_buffer_get_insert (self->buffer));
		line = gtk_text_iter_get_line (&ins);
		col = gtk_text_iter_get_line_index (&ins);
		if (sp->what == OBS_MD_MATH_INLINE &&
		    (line != sp->start_line || col < (gint) sp->start_col || col > (gint) sp->end_col))
		{
			continue;
		}
		if (sp->what == OBS_MD_MATH_BLOCK && (line < sp->reveal_first || line > sp->reveal_last))
		{
			continue;
		}
		o = get_obj (self, sp->aux);
		if (o == NULL || o->math == NULL || o->w <= 0)
		{
			continue;
		}
		line_yrange (self, sp->what == OBS_MD_MATH_BLOCK ? sp->reveal_last : sp->start_line, &y, &h);
		bw = o->w + 24;
		bh = o->h + 16;
		by = y + h + 4;
		if (sp->what == OBS_MD_MATH_INLINE)
		{
			GdkRectangle r;

			bx = loc_at (self, sp->start_line, sp->start_col, &r) ? r.x : self->x0;
		}
		else
		{
			bx = self->x0 + (text_w - bw) / 2;
		}
		bx = CLAMP (bx, self->x0, self->x0 + MAX (text_w - bw, 0));
		rounded_rect (cr, bx, by, bw, bh, 6);
		gdk_cairo_set_source_rgba (cr, &self->pal.popup_bg);
		cairo_fill_preserve (cr);
		gdk_cairo_set_source_rgba (cr, &self->pal.popup_border);
		cairo_set_line_width (cr, 1);
		cairo_stroke (cr);
		fg.r = self->pal.math.red;
		fg.g = self->pal.math.green;
		fg.b = self->pal.math.blue;
		fg.a = 1;
		obs_math_render (o->math, cr, bx + 12, by + 8 + o->a, &fg);
	}
}

static void
draw_above (GeditObsMdLive *self,
            cairo_t        *cr,
            guint           first_line,
            guint           last_line,
            gint            text_w)
{
	guint k;
	ObsMathColor mfg = { self->pal.math.red, self->pal.math.green, self->pal.math.blue, 1 };

	for (k = 0; k < self->draw->len; k++)
	{
		guint i = g_array_index (self->draw, guint, k);
		ObsMdSpan *sp = span (self, i);
		GdkRectangle r;
		GdkRectangle r2;
		Obj *o;
		gint y;
		gint h;

		if (sp->end_line < first_line || self->dead[i])
		{
			continue;
		}
		if (sp->start_line > last_line)
		{
			break;
		}
		if (sp->kind == OBS_MD_SPAN_STYLE)
		{
			if (sp->what == OBS_MD_LINK || sp->what == OBS_MD_WIKILINK || sp->what == OBS_MD_LINK_BLOCKED)
			{
				GdkRectangle a;
				GdkRectangle b;

				if (!revealed (self, sp) && loc_at (self, sp->start_line, sp->start_col, &a) &&
				    loc_at (self, sp->end_line, sp->end_col, &b) && sp->start_line == sp->end_line)
				{
					add_hit (self, a.x, a.y, MAX (b.x - a.x, 1), a.height, HIT_LINK, i);
				}
			}
			continue;
		}
		if (revealed (self, sp))
		{
			continue;
		}
		if (!loc_at (self, sp->start_line, sp->start_col, &r) || !loc_at (self, sp->end_line, sp->end_col, &r2))
		{
			continue;
		}

		switch (sp->what)
		{
			case OBS_MD_BULLET:
			{
				gdouble cx = r.x + MAX (r2.x - r.x, 4) / 2.0;
				gdouble cy = r.y + r.height / 2.0;
				gdouble rad = MAX (2.2, self->body_px * 0.14);

				gdk_cairo_set_source_rgba (cr, &self->pal.bullet);
				if (sp->aux >= 2)
				{
					cairo_set_line_width (cr, 1.3);
					cairo_arc (cr, cx, cy, rad, 0, 2 * G_PI);
					/* Obsidian (Obsidianite): filled dots on every level */
					if (sp->aux == 2 && !self->pal.obsidianite)
					{
						cairo_stroke (cr);
					}
					else
					{
						cairo_fill (cr);
					}
				}
				else
				{
					cairo_arc (cr, cx, cy, rad, 0, 2 * G_PI);
					cairo_fill (cr);
				}
				self->n_marks_drawn++;
				break;
			}
			case OBS_MD_CHECKBOX:
			case OBS_MD_CHECKBOX_DONE:
			{
				gdouble side = MIN (self->body_px * 1.05, r.height * 0.8);
				gdouble w = MAX (r2.x - r.x, side);

				/* revealed (source shown): centered over "[ ]"; else at the
				 * start of the room set by checkbox_room() */
				draw_checkbox (self, cr, revealed (self, sp) ? r.x + (w - side) / 2 : r.x + 1,
				               r.y + r.height / 2.0, side, sp->what == OBS_MD_CHECKBOX_DONE);
				add_hit (self, r.x, r.y, w, r.height, HIT_CHECKBOX, i);
				self->n_marks_drawn++;
				break;
			}
			case OBS_MD_RULE:
				draw_hr (self, cr, r.y + r.height / 2.0, text_w);
				self->n_marks_drawn++;
				break;
			case OBS_MD_TABLE_ROW:
				draw_table (self, cr, sp, get_obj (self, sp->aux));
				break;
			case OBS_MD_FRONTMATTER_BLOCK:
				draw_frontmatter (self, cr, sp, get_obj (self, sp->aux), text_w);
				break;
			case OBS_MD_MATH_BLOCK:
				o = get_obj (self, sp->aux);
				if (o != NULL && sp->aux2 == 0 && o->math != NULL)
				{
					line_yrange (self, sp->start_line, &y, &h);
					obs_math_render (o->math, cr, self->x0 + MAX ((text_w - o->w) / 2, 0),
					                 y + MAX (h - o->h, 0) / 2 + o->a, &mfg);
					self->n_objects_drawn++;
				}
				break;
			case OBS_MD_MATH_INLINE:
				o = get_obj (self, sp->aux);
				if (o != NULL && o->math != NULL)
				{
					/* on the baseline of the text */
					gdouble base = r.y + r.height - r.height * 0.24;
					GtkTextIter it;

					if (iter_at (self, sp->start_line, sp->start_col, &it))
					{
						GdkRectangle lr;

						gtk_text_view_get_iter_location (GTK_TEXT_VIEW (self->view), &it, &lr);
						base = lr.y + lr.height - MIN (lr.height * 0.24, self->line_h0 * 0.24);
					}
					obs_math_render (o->math, cr, r.x + 1.5, base, &mfg);
					self->n_objects_drawn++;
				}
				break;
			case OBS_MD_IMAGE:
				o = get_obj (self, sp->aux);

				if (o != NULL)
				{
					line_yrange (self, sp->start_line, &y, &h);
					if (o->pixbuf == NULL)
					{
						break;   /* not found: its source is shown */
					}
					{
						gdouble sc = o->w / gdk_pixbuf_get_width (o->pixbuf);

						cairo_save (cr);
						rounded_rect (cr, r.x, y + 6, o->w, o->h, 8);
						cairo_clip (cr);
						cairo_translate (cr, r.x, y + 6);
						cairo_scale (cr, sc, sc);
						gdk_cairo_set_source_pixbuf (cr, o->pixbuf, 0, 0);
						cairo_pattern_set_filter (cairo_get_source (cr), CAIRO_FILTER_GOOD);
						cairo_paint (cr);
						cairo_restore (cr);
					}
					self->n_objects_drawn++;
				}
				break;
			case OBS_MD_CALLOUT_MARKER:
				o = get_obj (self, sp->aux);
				if (o != NULL)
				{
					gdouble s = self->body_px * 1.0;

					draw_callout_icon (cr, o->icon, r.x, r.y + (r.height - s) / 2, s, &o->ccolor);
					if (o->ctitle != NULL)
					{
						PangoRectangle log;

						pango_layout_get_pixel_extents (o->ctitle, NULL, &log);
						gdk_cairo_set_source_rgba (cr, &o->ccolor);
						cairo_move_to (cr, r.x + s + self->body_px * 0.45, r.y + (r.height - log.height) / 2);
						pango_cairo_show_layout (cr, o->ctitle);
					}
					self->n_objects_drawn++;
				}
				break;
			default:
				break;
		}
	}
	draw_math_popup (self, cr, text_w);

	/* the inline title, above the first line */
	if (self->title_layout != NULL && self->title_space > 0)
	{
		PangoRectangle log;

		/* the top margin is above buffer line 0: negative y */
		pango_layout_set_width (self->title_layout, text_w * PANGO_SCALE);
		pango_layout_get_pixel_extents (self->title_layout, NULL, &log);
		gdk_cairo_set_source_rgba (cr, &self->pal.title);
		cairo_move_to (cr, gtk_text_view_get_left_margin (GTK_TEXT_VIEW (self->view)),
		               -self->title_space + (self->title_space - log.height) / 2.0 - self->body_px * 0.2);
		pango_cairo_show_layout (cr, self->title_layout);
	}
}

static gboolean
width_idle_cb (gpointer user_data)
{
	GeditObsMdLive *self = user_data;

	self->width_idle_id = 0;
	if (self->shown && self->view != NULL)
	{
		self->text_width = text_width (self);
		update_reservations (self);
		gtk_widget_queue_draw (GTK_WIDGET (self->view));
	}
	return G_SOURCE_REMOVE;
}

void
gedit_obs_md_live_draw_layer (GeditObsMdLive   *self,
                              GtkTextViewLayer  layer,
                              cairo_t          *cr)
{
	GtkTextView *tv;
	GdkRectangle vis;
	GtkTextIter it;
	gint ty;
	guint first_line;
	guint last_line;
	gint text_w;
	gint lm;

	g_return_if_fail (GEDIT_IS_OBS_MD_LIVE (self));

	if (!self->shown || self->draw == NULL || self->view == NULL || self->model == NULL)
	{
		return;
	}
	tv = GTK_TEXT_VIEW (self->view);
	gtk_text_view_get_visible_rect (tv, &vis);
	{
		/* the lines of the area being drawn: GtkTextView draws more than
		 * the visible area into its pixel cache, reused when scrolling */
		gdouble cx1;
		gdouble cy1;
		gdouble cx2;
		gdouble cy2;

		cairo_clip_extents (cr, &cx1, &cy1, &cx2, &cy2);
		gtk_text_view_get_line_at_y (tv, &it, (gint) floor (cy1), &ty);
		first_line = gtk_text_iter_get_line (&it);
		gtk_text_view_get_line_at_y (tv, &it, (gint) ceil (cy2), &ty);
		last_line = gtk_text_iter_get_line (&it);
		/* a block that starts above the area may reach into it */
		first_line = first_line > 64 ? first_line - 64 : 0;
		/* Before the layout is validated (the first draws of a document)
		 * the lines have no height yet and the area seems to hold all of
		 * them: placing decorations would lay out every line (20 000
		 * lines with links: seconds). The area is limited to one line per
		 * pixel of the visible height, at least 600 lines. */
		last_line = MIN (last_line, first_line + 64 + (guint) MAX (600, vis.height));
	}
	lm = gtk_text_view_get_left_margin (tv);
	text_w = MAX (vis.width - lm - gtk_text_view_get_right_margin (tv) - 2, 40);

	if (self->text_width != text_w + 2 && self->width_idle_id == 0)
	{
		/* tables, images and the frontmatter follow the width: their
		 * room is updated after this drawing */
		self->width_idle_id = g_idle_add (width_idle_cb, self);
	}

	cairo_save (cr);
	self->x0 = lm;
	if (layer == GTK_TEXT_VIEW_LAYER_BELOW_TEXT)
	{
		gint y0;
		gint h0;
		gint y1;
		gint h1;

		/* GTK redraws only what changed (the cursor's line at every blink,
		 * a code block when the pointer enters it): only the hits of the
		 * lines drawn now are replaced. 1.1.0 dropped all of them, so a
		 * click on a copy button, a box or a link outside the last
		 * redrawn area did nothing. */
		line_yrange (self, first_line, &y0, &h0);
		line_yrange (self, last_line, &y1, &h1);
		prune_hits (self, y0, y1 + h1);
		self->n_objects_drawn = 0;
		draw_below (self, cr, first_line, last_line, text_w);
	}
	else if (layer == GTK_TEXT_VIEW_LAYER_ABOVE_TEXT)
	{
		/* hits are recorded in buffer coordinates */
		self->n_marks_drawn = 0;
		draw_above (self, cr, first_line, last_line, text_w);
		self->max_marks_drawn = MAX (self->max_marks_drawn, self->n_marks_drawn);
		self->max_objects_drawn = MAX (self->max_objects_drawn, self->n_objects_drawn);
	}
	cairo_restore (cr);
}

/* ---------------------------------------------------------------- links --- */

static gint
link_at (GeditObsMdLive    *self,
         const GtkTextIter *iter)
{
	guint line = gtk_text_iter_get_line (iter);
	guint col = gtk_text_iter_get_line_index (iter);
	guint k;

	if (!self->shown || self->link_spans == NULL || self->stale)
	{
		return -1;
	}
	for (k = 0; k < self->link_spans->len; k++)
	{
		guint i = g_array_index (self->link_spans, guint, k);
		ObsMdSpan *sp = span (self, i);
		gboolean after_start = line > sp->start_line || (line == sp->start_line && col >= sp->start_col);
		gboolean before_end = line < sp->end_line || (line == sp->end_line && col < sp->end_col);

		if (after_start && before_end)
		{
			return i;
		}
	}
	return -1;
}

gboolean
gedit_obs_md_live_open_link_at (GeditObsMdLive    *self,
                                const GtkTextIter *iter)
{
	gint i;
	ObsMdSpan *sp;
	const gchar *url;
	gchar *norm;
	GtkWidget *toplevel;

	g_return_val_if_fail (GEDIT_IS_OBS_MD_LIVE (self), FALSE);

	i = link_at (self, iter);
	if (i < 0)
	{
		return FALSE;
	}
	sp = span (self, i);
	if ((sp->what != OBS_MD_LINK && sp->what != OBS_MD_WIKILINK) || sp->aux >= self->model->links->len)
	{
		return TRUE;  /* blocked: swallow the click, open nothing */
	}
	url = g_ptr_array_index (self->model->links, sp->aux);
	norm = obs_uri_normalize (url);

	switch (obs_link_classify (url))
	{
		case OBS_LINK_WEB:
		case OBS_LINK_MAILTO:
			toplevel = gtk_widget_get_toplevel (GTK_WIDGET (self->view));
			gtk_show_uri_on_window (GTK_IS_WINDOW (toplevel) ? GTK_WINDOW (toplevel) : NULL,
			                        norm, GDK_CURRENT_TIME, NULL);
			break;
		case OBS_LINK_RELATIVE:
			/* resolved against the document's folder by the tab */
			g_signal_emit (self, signals[SIGNAL_OPEN_LOCATION], 0, norm);
			break;
		default:
			break;
	}
	g_free (norm);
	return TRUE;
}

gboolean
gedit_obs_md_live_get_copy_button (GeditObsMdLive *self,
                                   guint           n,
                                   GdkRectangle   *rect)
{
	guint h;

	g_return_val_if_fail (GEDIT_IS_OBS_MD_LIVE (self), FALSE);
	g_return_val_if_fail (rect != NULL, FALSE);

	for (h = 0; self->hits != NULL && h < self->hits->len; h++)
	{
		const Hit *hit = &g_array_index (self->hits, Hit, h);

		if (hit->kind == HIT_COPY && n-- == 0)
		{
			*rect = hit->rect;
			return TRUE;
		}
	}
	return FALSE;
}

gboolean
gedit_obs_md_live_toggle_task (GeditObsMdLive *self,
                               gint            line)
{
	guint k;

	g_return_val_if_fail (GEDIT_IS_OBS_MD_LIVE (self), FALSE);
	if (!self->shown || self->draw == NULL || self->stale)
	{
		return FALSE;
	}
	for (k = 0; k < self->draw->len; k++)
	{
		guint i = g_array_index (self->draw, guint, k);
		ObsMdSpan *sp = span (self, i);
		GtkTextIter a;
		GtkTextIter b;

		if ((sp->what != OBS_MD_CHECKBOX && sp->what != OBS_MD_CHECKBOX_DONE) || (gint) sp->start_line != line ||
		    self->dead[i])
		{
			continue;
		}
		/* "[ ]" ↔ "[x]": the middle character, as one undoable edit */
		if (!iter_at (self, sp->start_line, sp->start_col + 1, &a) ||
		    !iter_at (self, sp->start_line, sp->start_col + 2, &b) ||
		    !gtk_text_view_get_editable (GTK_TEXT_VIEW (self->view)))
		{
			return FALSE;
		}
		self->in_toggle = TRUE;
		gtk_text_buffer_begin_user_action (self->buffer);
		gtk_text_buffer_delete (self->buffer, &a, &b);
		gtk_text_buffer_insert (self->buffer, &a, sp->what == OBS_MD_CHECKBOX ? "x" : " ", 1);
		gtk_text_buffer_end_user_action (self->buffer);
		self->in_toggle = FALSE;
		return TRUE;
	}
	return FALSE;
}

/* drops the hits that reach into [y0, y1) (buffer coordinates) */
static void
prune_hits (GeditObsMdLive *self,
            gint            y0,
            gint            y1)
{
	guint h;
	guint keep = 0;

	for (h = 0; h < self->hits->len; h++)
	{
		const Hit *hit = &g_array_index (self->hits, Hit, h);

		if (hit->rect.y + hit->rect.height <= y0 || hit->rect.y >= y1)
		{
			g_array_index (self->hits, Hit, keep++) = *hit;
		}
	}
	g_array_set_size (self->hits, keep);
}

static void
copy_code (GeditObsMdLive *self,
           guint           block)
{
	ObsMdBlock *b = model_block (self, block);
	GtkClipboard *cb;

	if (b == NULL || b->text == NULL || self->view == NULL)
	{
		return;
	}
	cb = gtk_widget_get_clipboard (GTK_WIDGET (self->view), GDK_SELECTION_CLIPBOARD);
	gtk_clipboard_set_text (cb, b->text, -1);
}

/* ------------------------------------------------- table cell editing --- */

/* As in Obsidian, a cursor in a rendered table does not show the table's
 * source: an entry over the cell edits the cell's source (between its
 * pipes), the table stays drawn and follows the edit. Tab/Shift+Tab go to
 * the next/previous cell (Tab in the last cell adds a row), Enter and the
 * arrows move between rows and out of the table, Escape leaves it. A
 * selection over the table, and the source mode, show its source
 * (1.3.0, D-MD-29). GFM rows are consecutive lines: header, delimiter row,
 * body rows. */

static gboolean
table_at_line (GeditObsMdLive *self,
               gint            line,
               gint           *first,
               gint           *last)
{
	guint i;

	if (!self->shown || self->model == NULL || line < 0)
	{
		return FALSE;
	}
	for (i = 0; i < self->model->spans->len; i++)
	{
		const ObsMdSpan *sp = span (self, i);

		if (sp->kind == OBS_MD_SPAN_RENDER && sp->what == OBS_MD_TABLE_DELIM &&
		    (gint) sp->reveal_first <= line && (gint) sp->reveal_last >= line)
		{
			*first = (gint) sp->reveal_first;
			*last = (gint) sp->reveal_last;
			return TRUE;
		}
	}
	return FALSE;
}

static gchar *
buffer_line_text (GeditObsMdLive *self,
                  gint            line)
{
	GtkTextIter a;
	GtkTextIter b;

	if (line < 0 || line >= gtk_text_buffer_get_line_count (self->buffer))
	{
		return NULL;
	}
	line_iter (self, &a, line);
	b = a;
	if (!gtk_text_iter_ends_line (&b))
	{
		gtk_text_iter_forward_to_line_end (&b);
	}
	return gtk_text_buffer_get_text (self->buffer, &a, &b, TRUE);
}

static gboolean
pipe_at (const gchar *t,
         gsize        j)
{
	return t[j] == '|' && (j == 0 || t[j - 1] != '\\');
}

/* the cells of a row: the content (trimmed) of cell @k in bytes, and the
 * number of cells; FALSE: no cell @k */
static gboolean
row_cell (const gchar *t,
          gint         k,
          gint        *cs,
          gint        *ce,
          gint        *n_cells)
{
	gsize n = strlen (t);
	gsize start = 0;
	gsize end = n;
	gsize seg = 0;
	gsize j;
	gint idx = 0;
	gboolean found = FALSE;

	while (start < n && (t[start] == ' ' || t[start] == '\t'))
	{
		start++;
	}
	if (start < n && t[start] == '|')
	{
		start++;
	}
	else
	{
		start = 0;
	}
	while (end > start && (t[end - 1] == ' ' || t[end - 1] == '\t'))
	{
		end--;
	}
	if (end > start && pipe_at (t, end - 1))
	{
		end--;
	}
	seg = start;
	for (j = start; j <= end; j++)
	{
		if (j == end || pipe_at (t, j))
		{
			if (idx == k)
			{
				gsize a = seg;
				gsize b = j;

				while (a < b && (t[a] == ' ' || t[a] == '\t'))
				{
					a++;
				}
				while (b > a && (t[b - 1] == ' ' || t[b - 1] == '\t'))
				{
					b--;
				}
				if (a == b)
				{
					/* empty: after one space, if there is one */
					a = b = (seg < j && t[seg] == ' ') ? seg + 1 : seg;
				}
				*cs = (gint) a;
				*ce = (gint) b;
				found = TRUE;
			}
			idx++;
			seg = j + 1;
		}
	}
	if (n_cells != NULL)
	{
		*n_cells = idx;
	}
	return found;
}

/* the cell of a byte index in a row */
static gint
row_col_at (const gchar *t,
            gint         index)
{
	gsize n = strlen (t);
	gsize j = 0;
	gint k = 0;

	while (j < n && (t[j] == ' ' || t[j] == '\t'))
	{
		j++;
	}
	if (j < n && t[j] == '|')
	{
		j++;
	}
	for (; j < n && (gint) j < index; j++)
	{
		if (pipe_at (t, j))
		{
			k++;
		}
	}
	return k;
}

/* the line of row @r (0: header) of the table starting at @tfirst */
static gint
ce_row_line (gint tfirst,
             gint r)
{
	return r == 0 ? tfirst : tfirst + r + 1;
}

/* rows of the table: from the buffer (an added row has no span before the
 * next refresh) */
static gint
ce_n_rows (GeditObsMdLive *self,
           gint            tfirst)
{
	gint lines = gtk_text_buffer_get_line_count (self->buffer);
	gint l;

	for (l = tfirst + 2; l < lines && l - tfirst < OBS_MD_TABLE_MAX_ROWS + 2; l++)
	{
		gchar *t = buffer_line_text (self, l);
		gboolean row = t != NULL && strchr (t, '|') != NULL && g_strstrip (t)[0] != '\0';

		g_free (t);
		if (!row)
		{
			break;
		}
	}
	return MAX (1, l - tfirst - 1);
}

static gint
ce_n_cols (GeditObsMdLive *self,
           gint            tfirst)
{
	gchar *t = buffer_line_text (self, tfirst);
	gint cs;
	gint ce;
	gint n = 0;

	if (t != NULL)
	{
		row_cell (t, 0, &cs, &ce, &n);
	}
	g_free (t);
	return MAX (1, MIN (n, OBS_MD_TABLE_MAX_COLS));
}

/* iters around the content of the cell being edited; the row gets the
 * cells it lacks */
static gboolean
ce_cell_iters (GeditObsMdLive *self,
               GtkTextIter    *a,
               GtkTextIter    *b,
               gboolean        grow)
{
	gint line = ce_row_line (self->ce_table, self->ce_row);
	gchar *t = buffer_line_text (self, line);
	gint cs;
	gint ce;
	gint n = 0;

	if (t == NULL)
	{
		return FALSE;
	}
	if (!row_cell (t, self->ce_col, &cs, &ce, &n) && !grow)
	{
		/* a short row, only looked at: its end */
		line_iter (self, a, line);
		if (!gtk_text_iter_ends_line (a))
		{
			gtk_text_iter_forward_to_line_end (a);
		}
		*b = *a;
		g_free (t);
		return TRUE;
	}
	if (!row_cell (t, self->ce_col, &cs, &ce, &n))
	{
		/* a short row written to: it gets the empty cells it lacks */
		GString *add = g_string_new (NULL);
		gsize len = strlen (t);
		GtkTextIter e;

		while (len > 0 && (t[len - 1] == ' ' || t[len - 1] == '\t'))
		{
			len--;
		}
		if (len == 0 || !pipe_at (t, len - 1))
		{
			g_string_append (add, " |");
		}
		for (; n <= self->ce_col; n++)
		{
			g_string_append (add, "  |");
		}
		line_iter (self, &e, line);
		if (!gtk_text_iter_ends_line (&e))
		{
			gtk_text_iter_forward_to_line_end (&e);
		}
		self->ce_writing = TRUE;
		gtk_text_buffer_insert (self->buffer, &e, add->str, -1);
		self->ce_writing = FALSE;
		g_string_free (add, TRUE);
		g_free (t);
		t = buffer_line_text (self, line);
		if (t == NULL || !row_cell (t, self->ce_col, &cs, &ce, NULL))
		{
			g_free (t);
			return FALSE;
		}
	}
	gtk_text_buffer_get_iter_at_line_index (self->buffer, a, line, cs);
	gtk_text_buffer_get_iter_at_line_index (self->buffer, b, line, ce);
	g_free (t);
	return TRUE;
}

static void
ce_load (GeditObsMdLive *self,
         gint            caret)
{
	GtkTextIter a;
	GtkTextIter b;
	gchar *text;

	if (self->cell_entry == NULL || !ce_cell_iters (self, &a, &b, FALSE))
	{
		return;
	}
	text = gtk_text_buffer_get_text (self->buffer, &a, &b, TRUE);
	if (g_strcmp0 (text, gtk_entry_get_text (GTK_ENTRY (self->cell_entry))) != 0)
	{
		gint keep = gtk_editable_get_position (GTK_EDITABLE (self->cell_entry));

		self->ce_syncing = TRUE;
		gtk_entry_set_text (GTK_ENTRY (self->cell_entry), text);
		self->ce_syncing = FALSE;
		if (caret == -2)
		{
			gtk_editable_set_position (GTK_EDITABLE (self->cell_entry), MIN (keep, (gint) g_utf8_strlen (text, -1)));
		}
	}
	if (caret >= -1)
	{
		gtk_editable_set_position (GTK_EDITABLE (self->cell_entry), caret);
	}
	g_free (text);
}

static void
ce_update_css (GeditObsMdLive *self)
{
	PangoFontDescription *fd;
	gchar *font;
	gchar *bg;
	gchar *fg;
	gchar *ac;
	gchar *css;

	if (self->ce_css == NULL || self->view == NULL)
	{
		return;
	}
	fd = self->body_font != NULL ? pango_font_description_copy (self->body_font)
	                             : pango_font_description_copy (pango_context_get_font_description (
	                                       gtk_widget_get_pango_context (GTK_WIDGET (self->view))));
	/* the font of the drawn cells (body_layout): family and size in px */
	font = g_strdup_printf ("font-family: \"%s\"; font-size: %.2fpx; font-style: %s;",
	                        pango_font_description_get_family (fd) != NULL ? pango_font_description_get_family (fd) : "sans",
	                        self->body_px > 0 ? self->body_px : 14.0,
	                        pango_font_description_get_style (fd) == PANGO_STYLE_ITALIC ? "italic" : "normal");
	pango_font_description_free (fd);
	bg = gdk_rgba_to_string (&self->pal.bg);
	fg = gdk_rgba_to_string (&self->pal.text);
	ac = gdk_rgba_to_string (&self->pal.accent);
	css = g_strdup_printf ("entry.obs-cell { %s background-color: %s; background-image: none; color: %s;"
	                       " border: none; border-radius: 0; box-shadow: inset 0 0 0 2px %s;"
	                       " padding: 0 %dpx; margin: 0; min-height: 0; caret-color: %s; outline: none; }"
	                       " entry.obs-cell.header { font-weight: 600; }",
	                       font, bg, fg, ac, TABLE_PAD_X, ac);
	gtk_css_provider_load_from_data (self->ce_css, css, -1, NULL);
	g_free (css);
	g_free (font);
	g_free (bg);
	g_free (fg);
	g_free (ac);
}

static void cell_edit_open (GeditObsMdLive *self, gint tfirst, gint row, gint col, gint caret);

/* the cursor out of the table: before it (@after FALSE) or after it */
static void
ce_leave (GeditObsMdLive *self,
          gboolean        after)
{
	gint tfirst = self->ce_table;
	gint n = ce_n_rows (self, tfirst);
	GtkTextIter it;

	cell_edit_close (self, TRUE);
	if (!after)
	{
		if (tfirst == 0)
		{
			return;
		}
		line_iter (self, &it, tfirst - 1);
		if (!gtk_text_iter_ends_line (&it))
		{
			gtk_text_iter_forward_to_line_end (&it);
		}
	}
	else
	{
		gint next = tfirst + n + 1;

		if (next >= gtk_text_buffer_get_line_count (self->buffer))
		{
			gtk_text_buffer_get_end_iter (self->buffer, &it);
			gtk_text_buffer_insert (self->buffer, &it, "\n", -1);
			gtk_text_buffer_get_end_iter (self->buffer, &it);
		}
		else
		{
			line_iter (self, &it, next);
		}
	}
	gtk_text_buffer_place_cursor (self->buffer, &it);
	gtk_text_view_scroll_mark_onscreen (GTK_TEXT_VIEW (self->view), gtk_text_buffer_get_insert (self->buffer));
}

static void
ce_add_row (GeditObsMdLive *self)
{
	gint n = ce_n_rows (self, self->ce_table);
	gint cols = ce_n_cols (self, self->ce_table);
	GString *row = g_string_new ("\n|");
	GtkTextIter e;
	gint k;

	for (k = 0; k < cols; k++)
	{
		g_string_append (row, "   |");
	}
	line_iter (self, &e, ce_row_line (self->ce_table, n - 1));
	if (!gtk_text_iter_ends_line (&e))
	{
		gtk_text_iter_forward_to_line_end (&e);
	}
	gtk_text_buffer_begin_user_action (self->buffer);
	gtk_text_buffer_insert (self->buffer, &e, row->str, -1);
	gtk_text_buffer_end_user_action (self->buffer);
	g_string_free (row, TRUE);
}

static gboolean
ce_key_press_cb (GtkWidget      *widget,
                 GdkEventKey    *event,
                 GeditObsMdLive *self)
{
	GdkModifierType mods = event->state & gtk_accelerator_get_default_mod_mask ();
	gint pos = gtk_editable_get_position (GTK_EDITABLE (widget));
	gint len = gtk_entry_get_text_length (GTK_ENTRY (widget));
	gboolean sel = gtk_editable_get_selection_bounds (GTK_EDITABLE (widget), NULL, NULL);
	gint rows = ce_n_rows (self, self->ce_table);
	gint cols = ce_n_cols (self, self->ce_table);
	gint r = self->ce_row;
	gint c = self->ce_col;

	switch (event->keyval)
	{
		case GDK_KEY_Up:
		case GDK_KEY_KP_Up:
		case GDK_KEY_Down:
		case GDK_KEY_KP_Down:
			if (mods == GDK_SHIFT_MASK)
			{
				/* select to the start or the end of the cell */
				gint to = event->keyval == GDK_KEY_Up || event->keyval == GDK_KEY_KP_Up ? 0 : len;
				gint other = pos;
				gint sa;
				gint sb;

				if (gtk_editable_get_selection_bounds (GTK_EDITABLE (widget), &sa, &sb))
				{
					other = pos == sa ? sb : sa;
				}
				gtk_editable_select_region (GTK_EDITABLE (widget), other, to);
				return TRUE;
			}
			if (mods != 0)
			{
				/* never the window's focus movement */
				return TRUE;
			}
			break;
		case GDK_KEY_Page_Up:
		case GDK_KEY_KP_Page_Up:
			ce_leave (self, FALSE);
			return TRUE;
		case GDK_KEY_Page_Down:
		case GDK_KEY_KP_Page_Down:
			ce_leave (self, TRUE);
			return TRUE;
		default:
			break;
	}
	if ((mods & ~GDK_SHIFT_MASK) != 0)
	{
		return FALSE;
	}
	switch (event->keyval)
	{
		case GDK_KEY_Tab:
		case GDK_KEY_KP_Tab:
			if (mods & GDK_SHIFT_MASK)
			{
				break;
			}
			if (c + 1 < cols)
			{
				cell_edit_open (self, self->ce_table, r, c + 1, -1);
			}
			else
			{
				if (r + 1 >= rows)
				{
					ce_add_row (self);
				}
				cell_edit_open (self, self->ce_table, r + 1, 0, -1);
			}
			return TRUE;
		case GDK_KEY_ISO_Left_Tab:
			if (c > 0)
			{
				cell_edit_open (self, self->ce_table, r, c - 1, -1);
			}
			else if (r > 0)
			{
				cell_edit_open (self, self->ce_table, r - 1, cols - 1, -1);
			}
			return TRUE;
		case GDK_KEY_Return:
		case GDK_KEY_KP_Enter:
		case GDK_KEY_Down:
		case GDK_KEY_KP_Down:
			if (mods != 0)
			{
				return FALSE;
			}
			if (r + 1 < rows)
			{
				cell_edit_open (self, self->ce_table, r + 1, c, -1);
			}
			else
			{
				ce_leave (self, TRUE);
			}
			return TRUE;
		case GDK_KEY_Up:
		case GDK_KEY_KP_Up:
			if (mods != 0)
			{
				return FALSE;
			}
			if (r > 0)
			{
				cell_edit_open (self, self->ce_table, r - 1, c, -1);
			}
			else
			{
				ce_leave (self, FALSE);
			}
			return TRUE;
		case GDK_KEY_Left:
		case GDK_KEY_KP_Left:
			if (mods != 0 || sel || pos > 0)
			{
				return FALSE;
			}
			if (c > 0)
			{
				cell_edit_open (self, self->ce_table, r, c - 1, -1);
			}
			else if (r > 0)
			{
				cell_edit_open (self, self->ce_table, r - 1, cols - 1, -1);
			}
			else
			{
				ce_leave (self, FALSE);
			}
			return TRUE;
		case GDK_KEY_Right:
		case GDK_KEY_KP_Right:
			if (mods != 0 || sel || pos < len)
			{
				return FALSE;
			}
			if (c + 1 < cols)
			{
				cell_edit_open (self, self->ce_table, r, c + 1, 0);
			}
			else if (r + 1 < rows)
			{
				cell_edit_open (self, self->ce_table, r + 1, 0, 0);
			}
			else
			{
				ce_leave (self, TRUE);
			}
			return TRUE;
		case GDK_KEY_Escape:
			ce_leave (self, TRUE);
			return TRUE;
		default:
			break;
	}
	return FALSE;
}

/* a pipe typed in a cell would split it: it is escaped */
static void
ce_insert_text_cb (GtkEditable    *editable,
                   const gchar    *text,
                   gint            length,
                   gint           *position,
                   GeditObsMdLive *self)
{
	GString *s;
	gint i;
	const gchar *cur;

	if (self->ce_syncing || self->ce_inserting || length == 0 || memchr (text, '|', length < 0 ? strlen (text) : (gsize) length) == NULL)
	{
		return;
	}
	if (length < 0)
	{
		length = (gint) strlen (text);
	}
	cur = gtk_entry_get_text (GTK_ENTRY (editable));
	s = g_string_new (NULL);
	for (i = 0; i < length; i++)
	{
		gboolean escaped = i > 0 ? text[i - 1] == '\\'
		                         : (*position > 0 && g_utf8_offset_to_pointer (cur, *position)[-1] == '\\');

		if (text[i] == '|' && !escaped)
		{
			g_string_append_c (s, '\\');
		}
		g_string_append_c (s, text[i]);
	}
	/* newlines cannot be in a cell */
	for (i = 0; i < (gint) s->len; i++)
	{
		if (s->str[i] == '\n' || s->str[i] == '\r')
		{
			s->str[i] = ' ';
		}
	}
	self->ce_inserting = TRUE;
	gtk_editable_insert_text (editable, s->str, (gint) s->len, position);
	self->ce_inserting = FALSE;
	g_signal_stop_emission_by_name (editable, "insert-text");
	g_string_free (s, TRUE);
}

/* the entry's text into the cell's source */
static void
ce_changed_cb (GtkEditable    *editable,
               GeditObsMdLive *self)
{
	GtkTextIter a;
	GtkTextIter b;
	GSList *tags;
	GSList *t;
	gchar *cur;
	const gchar *text = gtk_entry_get_text (GTK_ENTRY (editable));
	gint off;
	gint len;

	if (self->ce_syncing || self->ce_table < 0 || !ce_cell_iters (self, &a, &b, TRUE))
	{
		return;
	}
	cur = gtk_text_buffer_get_text (self->buffer, &a, &b, TRUE);
	if (g_strcmp0 (cur, text) == 0)
	{
		g_free (cur);
		return;
	}
	g_free (cur);
	off = gtk_text_iter_get_offset (&a);
	tags = gtk_text_iter_get_tags (&a);
	self->ce_writing = TRUE;
	gtk_text_buffer_begin_user_action (self->buffer);
	gtk_text_buffer_delete (self->buffer, &a, &b);
	gtk_text_buffer_insert (self->buffer, &a, text, -1);
	len = (gint) g_utf8_strlen (text, -1);
	gtk_text_buffer_get_iter_at_offset (self->buffer, &a, off);
	gtk_text_buffer_get_iter_at_offset (self->buffer, &b, off + len);
	/* the hidden source stays hidden until the refresh */
	for (t = tags; t != NULL; t = t->next)
	{
		gtk_text_buffer_apply_tag (self->buffer, t->data, &a, &b);
	}
	gtk_text_buffer_end_user_action (self->buffer);
	gtk_text_buffer_place_cursor (self->buffer, &a);
	self->ce_writing = FALSE;
	g_slist_free (tags);
}

/* the buffer changed by other means (undo, replace): the entry follows */
static gboolean
ce_resync_cb (gpointer user_data)
{
	GeditObsMdLive *self = user_data;
	gint first;
	gint last;

	self->ce_resync_id = 0;
	if (self->cell_entry == NULL)
	{
		return G_SOURCE_REMOVE;
	}
	if (!table_at_line (self, self->ce_table, &first, &last) || first != self->ce_table ||
	    self->ce_row >= ce_n_rows (self, self->ce_table))
	{
		cell_edit_close (self, TRUE);
		return G_SOURCE_REMOVE;
	}
	ce_load (self, -2);
	return G_SOURCE_REMOVE;
}

static void
ce_buffer_changed_cb (GtkTextBuffer  *buffer,
                      GeditObsMdLive *self)
{
	if (self->cell_entry != NULL && !self->ce_writing && self->ce_resync_id == 0)
	{
		self->ce_resync_id = g_idle_add_full (G_PRIORITY_DEFAULT_IDLE + 20, ce_resync_cb, self, NULL);
	}
}

/* focus without selecting the text (GTK selects all on focus); the
 * caret: -1 at the end, -2 where it is, else at that character */
static void
ce_focus (GeditObsMdLive *self,
          gint            caret)
{
	gtk_entry_grab_focus_without_selecting (GTK_ENTRY (self->cell_entry));
	if (caret >= -1)
	{
		gtk_editable_set_position (GTK_EDITABLE (self->cell_entry), caret);
	}
}

/* where the edited cell is drawn (buffer coordinates), as draw_table
 * places its row; FALSE: the row is not drawn (yet) */
static gboolean
ce_compute_rect (GeditObsMdLive *self,
                 GdkRectangle   *out)
{
	const ObsMdSpan *row = NULL;
	const ObsMdSpan *next = NULL;
	Obj *o;
	GdkRectangle lr;
	gdouble x0 = 1;
	gdouble x;
	gint y;
	gint h;
	gint k;
	guint i;

	if (self->model == NULL || self->ce_table < 0)
	{
		return FALSE;
	}
	for (i = 0; i < self->model->spans->len; i++)
	{
		const ObsMdSpan *sp = span (self, i);

		if (sp->kind == OBS_MD_SPAN_RENDER && sp->what == OBS_MD_TABLE_ROW && (gint) sp->reveal_first == self->ce_table)
		{
			if ((gint) sp->aux2 == self->ce_row)
			{
				row = sp;
			}
			else if ((gint) sp->aux2 == self->ce_row + 1)
			{
				next = sp;
			}
		}
	}
	if (row == NULL || (o = get_obj (self, row->aux)) == NULL || o->colw == NULL || self->ce_col >= o->ncols ||
	    self->ce_row >= o->nrows)
	{
		return FALSE;
	}
	line_yrange (self, row->start_line, &y, &h);
	if (loc_at (self, row->start_line, 0, &lr))
	{
		x0 = lr.x + 1;
	}
	if (self->ce_row == 0 && next != NULL)
	{
		gint y2;
		gint h2;

		line_yrange (self, next->start_line, &y2, &h2);
		h = y2 - y;
	}
	x = x0;
	for (k = 0; k < self->ce_col; k++)
	{
		x += o->colw[k];
	}
	out->x = (gint) floor (x);
	out->y = y;
	out->width = (gint) floor (x + o->colw[self->ce_col]) - out->x + 1;
	out->height = (gint) MIN (h, o->rowh[self->ce_row]) + 1;
	/* the text where the cell's own text is (":--:", "--:") */
	if (self->cell_entry != NULL && o->align != NULL)
	{
		gtk_entry_set_alignment (GTK_ENTRY (self->cell_entry),
		                         o->align[self->ce_col] == 'r' ? 1.0f : o->align[self->ce_col] == 'c' ? 0.5f : 0.0f);
	}
	return TRUE;
}

/* the entry over its cell; shown (and focused) once its place is known */
static void
ce_place_now (GeditObsMdLive *self)
{
	GdkRectangle r;

	if (self->cell_entry == NULL || self->view == NULL || !ce_compute_rect (self, &r))
	{
		return;
	}
	if (r.x != self->ce_rect.x || r.y != self->ce_rect.y || r.width != self->ce_rect.width ||
	    r.height != self->ce_rect.height)
	{
		self->ce_rect = r;
		gtk_widget_set_size_request (self->cell_entry, MAX (r.width, 8), MAX (r.height, 8));
		gtk_text_view_move_child (GTK_TEXT_VIEW (self->view), self->cell_entry, r.x, r.y);
	}
	if (!gtk_widget_get_visible (self->cell_entry))
	{
		gtk_widget_show (self->cell_entry);
		ce_focus (self, self->ce_caret);
	}
}

static gboolean
ce_place_cb (gpointer user_data)
{
	GeditObsMdLive *self = user_data;

	self->ce_place_id = 0;
	ce_place_now (self);
	return G_SOURCE_REMOVE;
}

/* from the drawing of a table row: the edited cell may have moved (a new
 * layout after an edit) */
static void
cell_edit_geometry (GeditObsMdLive  *self,
                    const ObsMdSpan *sp,
                    gdouble          x0,
                    gint             y,
                    gint             h,
                    Obj             *o)
{
	if (self->cell_entry == NULL || (gint) sp->reveal_first != self->ce_table || (gint) sp->aux2 != self->ce_row)
	{
		return;
	}
	if (self->ce_place_id == 0)
	{
		self->ce_place_id = g_idle_add_full (G_PRIORITY_HIGH_IDLE + 15, ce_place_cb, self, NULL);
	}
}

/* edit cell (@row, @col) of the table at @tfirst; @caret: -1 at the end,
 * else at that character */
static void
cell_edit_open (GeditObsMdLive *self,
                gint            tfirst,
                gint            row,
                gint            col,
                gint            caret)
{
	GtkTextIter a;
	GtkTextIter b;
	GtkStyleContext *sc;

	if (self->view == NULL || !self->shown)
	{
		return;
	}
	row = CLAMP (row, 0, ce_n_rows (self, tfirst) - 1);
	col = CLAMP (col, 0, ce_n_cols (self, tfirst) - 1);
	if (self->cell_entry == NULL)
	{
		self->cell_entry = gtk_entry_new ();
		/* destroyed with the view */
		g_object_add_weak_pointer (G_OBJECT (self->cell_entry), (gpointer *) &self->cell_entry);
		gtk_entry_set_has_frame (GTK_ENTRY (self->cell_entry), FALSE);
		/* as narrow as the cell (the default asks for ~20 characters) */
		gtk_entry_set_width_chars (GTK_ENTRY (self->cell_entry), 1);
		gtk_widget_set_name (self->cell_entry, "obs-table-cell");
		sc = gtk_widget_get_style_context (self->cell_entry);
		gtk_style_context_add_class (sc, "obs-cell");
		if (self->ce_css == NULL)
		{
			self->ce_css = gtk_css_provider_new ();
		}
		gtk_style_context_add_provider (sc, GTK_STYLE_PROVIDER (self->ce_css),
		                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 3);
		ce_update_css (self);
		g_signal_connect (self->cell_entry, "key-press-event", G_CALLBACK (ce_key_press_cb), self);
		g_signal_connect (self->cell_entry, "insert-text", G_CALLBACK (ce_insert_text_cb), self);
		g_signal_connect (self->cell_entry, "changed", G_CALLBACK (ce_changed_cb), self);
		gtk_text_view_add_child_in_window (GTK_TEXT_VIEW (self->view), self->cell_entry,
		                                   GTK_TEXT_WINDOW_TEXT, 0, 0);
		self->ce_rect.width = -1;
	}
	sc = gtk_widget_get_style_context (self->cell_entry);
	if (row == 0)
	{
		gtk_style_context_add_class (sc, "header");
	}
	else
	{
		gtk_style_context_remove_class (sc, "header");
	}
	self->ce_table = tfirst;
	self->ce_row = row;
	self->ce_col = col;
	self->ce_caret = caret;
	ce_load (self, caret);
	/* the cursor at the cell's source: the table stays locked */
	if (ce_cell_iters (self, &a, &b, FALSE))
	{
		GtkTextIter ins;

		gtk_text_buffer_get_iter_at_mark (self->buffer, &ins, gtk_text_buffer_get_insert (self->buffer));
		if (!gtk_text_iter_equal (&ins, &a) || gtk_text_buffer_get_has_selection (self->buffer))
		{
			gtk_text_buffer_place_cursor (self->buffer, &a);
		}
	}
	/* over the new cell now: keys typed right after Tab are not lost; a row
	 * just added has no place before the refresh (the entry waits where it
	 * is, keeping the focus) */
	ce_place_now (self);
	if (gtk_widget_get_visible (self->cell_entry))
	{
		ce_focus (self, caret);
	}
	gtk_widget_queue_draw (GTK_WIDGET (self->view));
}

static void
cell_edit_close (GeditObsMdLive *self,
                 gboolean        focus_view)
{
	gboolean had_focus;

	if (self->ce_place_id != 0)
	{
		g_source_remove (self->ce_place_id);
		self->ce_place_id = 0;
	}
	if (self->ce_resync_id != 0)
	{
		g_source_remove (self->ce_resync_id);
		self->ce_resync_id = 0;
	}
	self->ce_table = -1;
	self->ce_row = -1;
	self->ce_col = -1;
	if (self->cell_entry == NULL)
	{
		return;
	}
	had_focus = gtk_widget_has_focus (self->cell_entry);
	{
		GtkWidget *e = self->cell_entry;

		g_object_remove_weak_pointer (G_OBJECT (e), (gpointer *) &self->cell_entry);
		self->cell_entry = NULL;
		gtk_widget_destroy (e);
	}
	if (focus_view && had_focus && self->view != NULL)
	{
		gtk_widget_grab_focus (GTK_WIDGET (self->view));
	}
}

static gboolean
ce_follow_cb (gpointer user_data)
{
	GeditObsMdLive *self = user_data;
	GtkTextIter ins;
	gint line;
	gint first;
	gint last;
	gint row;
	gint col;
	gchar *t;

	self->ce_follow_id = 0;
	if (self->view == NULL)
	{
		return G_SOURCE_REMOVE;
	}
	if (self->ct_first < 0 || !self->shown)
	{
		cell_edit_close (self, TRUE);
		return G_SOURCE_REMOVE;
	}
	gtk_text_buffer_get_iter_at_mark (self->buffer, &ins, gtk_text_buffer_get_insert (self->buffer));
	line = gtk_text_iter_get_line (&ins);
	if (!table_at_line (self, line, &first, &last))
	{
		cell_edit_close (self, TRUE);
		return G_SOURCE_REMOVE;
	}
	row = line == first ? 0 : line == first + 1 ? 1 : line - first - 1;
	t = buffer_line_text (self, line);
	col = line == first + 1 ? MAX (self->ce_col, 0) : row_col_at (t != NULL ? t : "", gtk_text_iter_get_line_index (&ins));
	g_free (t);
	if (self->cell_entry == NULL || self->ce_table != first || self->ce_row != row || self->ce_col != col)
	{
		cell_edit_open (self, first, row, col, -1);
	}
	else if (!gtk_widget_has_focus (self->cell_entry) && gtk_widget_has_focus (GTK_WIDGET (self->view)) &&
	         gtk_widget_get_visible (self->cell_entry))
	{
		/* typing goes to the cell, never to the hidden source */
		ce_focus (self, -2);
	}
	return G_SOURCE_REMOVE;
}

static void
cell_edit_follow (GeditObsMdLive *self)
{
	if (self->ce_follow_id == 0 && (self->ct_first >= 0 || self->cell_entry != NULL))
	{
		self->ce_follow_id = g_idle_add_full (G_PRIORITY_HIGH_IDLE + 5, ce_follow_cb, self, NULL);
	}
}

static gboolean
ce_view_focus_in_cb (GtkWidget      *widget,
                     GdkEventFocus  *event,
                     GeditObsMdLive *self)
{
	if (self->cell_entry != NULL)
	{
		cell_edit_follow (self);
	}
	return FALSE;
}

static gboolean
button_press_cb (GtkWidget      *widget,
                 GdkEventButton *event,
                 GeditObsMdLive *self)
{
	GtkTextIter it;
	gint bx;
	gint by;
	guint h;
	gboolean ctrl;

	if (event->button == GDK_BUTTON_PRIMARY && self->shown &&
	    event->window == gtk_text_view_get_window (GTK_TEXT_VIEW (widget), GTK_TEXT_WINDOW_TEXT) &&
	    (event->state & GDK_SHIFT_MASK) == 0)
	{
		/* a selection by mouse begins (or a click): reveal on release */
		self->dragging = TRUE;
		if (self->drag_watch_id == 0)
		{
			self->drag_watch_id = g_timeout_add (400, drag_watch_cb, self);
		}
	}
	if (event->type != GDK_BUTTON_PRESS || event->button != GDK_BUTTON_PRIMARY ||
	    event->window != gtk_text_view_get_window (GTK_TEXT_VIEW (widget), GTK_TEXT_WINDOW_TEXT) ||
	    !self->shown)
	{
		return FALSE;
	}
	ctrl = (event->state & gtk_accelerator_get_default_mod_mask ()) == GDK_CONTROL_MASK;
	if ((event->state & gtk_accelerator_get_default_mod_mask ()) != 0 && !ctrl)
	{
		return FALSE;
	}
	gtk_text_view_window_to_buffer_coords (GTK_TEXT_VIEW (widget), GTK_TEXT_WINDOW_TEXT,
	                                       event->x, event->y, &bx, &by);
	if (!ctrl && self->hits != NULL)
	{
		gint rx = bx;

		for (h = 0; h < self->hits->len; h++)
		{
			Hit *hit = &g_array_index (self->hits, Hit, h);
			GdkRectangle r = hit->rect;

			if (rx < r.x || rx >= r.x + r.width || by < r.y || by >= r.y + r.height)
			{
				continue;
			}
			switch (hit->kind)
			{
				case HIT_COPY:
					copy_code (self, hit->span);
					return TRUE;
				case HIT_CHECKBOX:
					return gedit_obs_md_live_toggle_task (self, span (self, hit->span)->start_line);
				case HIT_LINK:
					/* a click places the cursor in the link and shows its
					 * source; Ctrl+click opens it */
					break;
				case HIT_TABLE_ROW:
				{
					/* the cell under the pointer is edited in place */
					const ObsMdSpan *tsp = span (self, hit->span);
					Obj *o = get_obj (self, tsp->aux);
					gdouble cx = r.x;
					gint col = 0;

					if (o == NULL || o->colw == NULL)
					{
						break;
					}
					while (col + 1 < o->ncols && bx >= cx + o->colw[col])
					{
						cx += o->colw[col];
						col++;
					}
					self->dragging = FALSE;
					cell_edit_open (self, (gint) tsp->reveal_first, (gint) tsp->aux2, col, -1);
					return TRUE;
				}
				default:
					break;
			}
		}
		return FALSE;
	}
	if (!ctrl || !gtk_text_view_get_iter_at_location (GTK_TEXT_VIEW (widget), &it, bx, by))
	{
		return FALSE;
	}
	return gedit_obs_md_live_open_link_at (self, &it);
}

/* After a selection by mouse: its ends move off hidden markup, so that the
 * markup, now shown, is not selected; then the lines are revealed. */
static void
trim_selection_to_visible (GeditObsMdLive *self)
{
	GtkTextIter a;
	GtkTextIter b;
	GtkTextIter a0;
	GtkTextIter b0;
	gint guard;

	if (!gtk_text_buffer_get_selection_bounds (self->buffer, &a, &b))
	{
		return;
	}
	a0 = a;
	b0 = b;
	for (guard = 0; guard < 64 && gtk_text_iter_compare (&a, &b) < 0 &&
	     gtk_text_iter_has_tag (&a, self->tag_collapse); guard++)
	{
		gtk_text_iter_forward_char (&a);
	}
	for (guard = 0; guard < 64 && gtk_text_iter_compare (&a, &b) < 0; guard++)
	{
		GtkTextIter p = b;

		if (!gtk_text_iter_backward_char (&p) || !gtk_text_iter_has_tag (&p, self->tag_collapse))
		{
			break;
		}
		b = p;
	}
	if (gtk_text_iter_compare (&a, &b) < 0 && (!gtk_text_iter_equal (&a, &a0) || !gtk_text_iter_equal (&b, &b0)))
	{
		GtkTextIter ins;

		/* keep the direction of the selection */
		gtk_text_buffer_get_iter_at_mark (self->buffer, &ins, gtk_text_buffer_get_insert (self->buffer));
		if (gtk_text_iter_equal (&ins, &a0))
		{
			gtk_text_buffer_select_range (self->buffer, &a, &b);
		}
		else
		{
			gtk_text_buffer_select_range (self->buffer, &b, &a);
		}
	}
}

static void
set_hover_code (GeditObsMdLive *self,
                gint            block)
{
	if (self->hover_code != block)
	{
		self->hover_code = block;
		gtk_widget_queue_draw (GTK_WIDGET (self->view));
	}
}

static gboolean
motion_cb (GtkWidget      *widget,
           GdkEventMotion *event,
           GeditObsMdLive *self)
{
	gint bx;
	gint by;
	gint found = -1;
	guint h;

	if (!self->shown || self->hits == NULL ||
	    event->window != gtk_text_view_get_window (GTK_TEXT_VIEW (widget), GTK_TEXT_WINDOW_TEXT))
	{
		return FALSE;
	}
	gtk_text_view_window_to_buffer_coords (GTK_TEXT_VIEW (widget), GTK_TEXT_WINDOW_TEXT,
	                                       event->x, event->y, &bx, &by);
	for (h = 0; h < self->hits->len; h++)
	{
		Hit *hit = &g_array_index (self->hits, Hit, h);

		if (hit->kind == HIT_CODEBOX && bx >= hit->rect.x && bx < hit->rect.x + hit->rect.width &&
		    by >= hit->rect.y && by < hit->rect.y + hit->rect.height)
		{
			found = (gint) hit->span;
			break;
		}
	}
	set_hover_code (self, found);
	return FALSE;
}

static gboolean
leave_cb (GtkWidget        *widget,
          GdkEventCrossing *event,
          GeditObsMdLive   *self)
{
	if (self->shown)
	{
		set_hover_code (self, -1);
	}
	return FALSE;
}

static gboolean
drag_ended_cb (gpointer user_data)
{
	GeditObsMdLive *self = user_data;

	self->drag_idle_id = 0;
	if (self->drag_watch_id != 0)
	{
		g_source_remove (self->drag_watch_id);
		self->drag_watch_id = 0;
	}
	self->dragging = FALSE;
	if (self->shown)
	{
		trim_selection_to_visible (self);
		update_active (self);
	}
	return G_SOURCE_REMOVE;
}

/* A release outside of every window of the application (or eaten by a
 * grab) is never seen: the pointer's state is looked at now and then
 * while a drag lasts. */
static gboolean
drag_watch_cb (gpointer user_data)
{
	GeditObsMdLive *self = user_data;
	GdkWindow *win = gtk_widget_get_window (GTK_WIDGET (self->view));
	GdkSeat *seat = gdk_display_get_default_seat (gtk_widget_get_display (GTK_WIDGET (self->view)));
	GdkDevice *pointer = seat != NULL ? gdk_seat_get_pointer (seat) : NULL;
	gboolean pressed = FALSE;

	if (!self->dragging)
	{
		self->drag_watch_id = 0;
		return G_SOURCE_REMOVE;
	}
	if (win != NULL && pointer != NULL)
	{
		GdkModifierType mask;

		gdk_window_get_device_position (win, pointer, NULL, NULL, &mask);
		pressed = (mask & GDK_BUTTON1_MASK) != 0;
	}
	if (!pressed && self->drag_idle_id == 0)
	{
		self->drag_watch_id = 0;
		self->drag_idle_id = g_idle_add (drag_ended_cb, self);
		return G_SOURCE_REMOVE;
	}
	return G_SOURCE_CONTINUE;
}

static gboolean
button_release_cb (GtkWidget      *widget,
                   GdkEventButton *event,
                   GeditObsMdLive *self)
{
	/* GtkTextView ends its selection in its own handler, which stops the
	 * emission: the reveal runs in an idle after it */
	if (event->button == GDK_BUTTON_PRIMARY && self->dragging && self->drag_idle_id == 0)
	{
		self->drag_idle_id = g_idle_add (drag_ended_cb, self);
	}
	return FALSE;
}

static gboolean
focus_out_cb (GtkWidget      *widget,
              GdkEventFocus  *event,
              GeditObsMdLive *self)
{
	if (self->dragging && self->drag_idle_id == 0)
	{
		self->drag_idle_id = g_idle_add (drag_ended_cb, self);
	}
	return FALSE;
}

static gboolean
query_tooltip_cb (GtkWidget      *widget,
                  gint            x,
                  gint            y,
                  gboolean        keyboard,
                  GtkTooltip     *tooltip,
                  GeditObsMdLive *self)
{
	gint bx;
	gint by;
	gint i = -1;
	guint h;
	ObsMdSpan *sp;
	gchar *markup;
	const gchar *url;

	if (keyboard || !self->shown || self->hits == NULL)
	{
		return FALSE;
	}
	/* the links drawn (not revealed) record where they are: no layout of
	 * the line under the pointer (a line of 500 KiB took seconds, at every
	 * tooltip query) */
	gtk_text_view_window_to_buffer_coords (GTK_TEXT_VIEW (widget), GTK_TEXT_WINDOW_WIDGET, x, y, &bx, &by);
	for (h = 0; h < self->hits->len && i < 0; h++)
	{
		const Hit *hit = &g_array_index (self->hits, Hit, h);
		GdkRectangle pt = { bx, by, 1, 1 };

		if (hit->kind == HIT_LINK && gdk_rectangle_intersect (&hit->rect, &pt, NULL) &&
		    hit->span < self->model->spans->len)
		{
			i = (gint) hit->span;
		}
	}
	if (i < 0)
	{
		return FALSE;
	}
	sp = span (self, i);
	url = sp->aux < self->model->links->len ? g_ptr_array_index (self->model->links, sp->aux) : "";
	if (sp->what == OBS_MD_LINK || sp->what == OBS_MD_WIKILINK)
	{
		gchar *shown = g_uri_unescape_string (url, NULL);

		/* Translators: tooltip of a link in the Markdown live preview */
		markup = g_markup_printf_escaped ("%s\n<small>%s</small>", shown != NULL ? shown : url,
		                                  _("Ctrl+click to open"));
		g_free (shown);
	}
	else
	{
		/* Translators: tooltip of a refused link in the Markdown live preview */
		markup = g_markup_printf_escaped ("%s\n<small>%s</small>", url, _("This link is blocked"));
	}
	gtk_tooltip_set_markup (tooltip, markup);
	g_free (markup);
	return TRUE;
}

/* --------------------------------------------------------------- object --- */

static void
view_realize_cb (GtkWidget      *widget,
                 GeditObsMdLive *self)
{
	if (self->shown || self->realize_pending)
	{
		self->realize_pending = FALSE;
		full_refresh (self);
	}
}

static void
view_size_allocate_cb (GtkWidget      *widget,
                       GdkRectangle   *allocation,
                       GeditObsMdLive *self)
{
	if (self->shown)
	{
		gutter_align (self);
	}
}

static void
view_gutter_notify_cb (GObject        *view,
                       GParamSpec     *pspec,
                       GeditObsMdLive *self)
{
	if (self->shown)
	{
		gutter_align (self);
	}
}

static void
view_style_updated_cb (GtkWidget      *widget,
                       GeditObsMdLive *self)
{
	/* the editor font changed (or the theme) */
	if (self->shown && !g_settings_get_boolean (self->settings, GEDIT_OBS_KEY_MARKDOWN_FONT_CUSTOM))
	{
		gdouble px = self->body_px;

		update_metrics (self);
		if (ABS (px - self->body_px) > 0.01)
		{
			full_refresh (self);
		}
	}
}

static void
view_destroyed_cb (gpointer  data,
                   GObject  *where_the_object_was)
{
	GeditObsMdLive *self = data;

	self->view = NULL;
	self->view_saved = FALSE;
	g_clear_object (&self->font_css);
	if (self->lines != NULL)
	{
		g_clear_object (&self->lines);
	}
	if (self->debounce_id != 0)
	{
		g_source_remove (self->debounce_id);
		self->debounce_id = 0;
	}
	if (self->width_idle_id != 0)
	{
		g_source_remove (self->width_idle_id);
		self->width_idle_id = 0;
	}
}

static void
gedit_obs_md_live_dispose (GObject *object)
{
	GeditObsMdLive *self = GEDIT_OBS_MD_LIVE (object);

	if (self->compute_cancel != NULL)
	{
		/* a running worker finishes on its own copy of the text */
		g_cancellable_cancel (self->compute_cancel);
		g_clear_object (&self->compute_cancel);
	}
	if (self->drag_watch_id != 0)
	{
		g_source_remove (self->drag_watch_id);
		self->drag_watch_id = 0;
	}
	if (self->drag_idle_id != 0)
	{
		g_source_remove (self->drag_idle_id);
		self->drag_idle_id = 0;
	}
	if (self->debounce_id != 0)
	{
		g_source_remove (self->debounce_id);
		self->debounce_id = 0;
	}
	if (self->width_idle_id != 0)
	{
		g_source_remove (self->width_idle_id);
		self->width_idle_id = 0;
	}
	if (self->ce_follow_id != 0)
	{
		g_source_remove (self->ce_follow_id);
		self->ce_follow_id = 0;
	}
	cell_edit_close (self, FALSE);
	g_clear_object (&self->ce_css);
	if (self->view != NULL)
	{
		if (self->shown)
		{
			clear_tags (self);
			self->shown = FALSE;
		}
		view_state_restore (self);
		gutter_restore (self);
		g_signal_handlers_disconnect_by_data (self->view, self);
		g_object_set_data (G_OBJECT (self->view), LIVE_DATA_KEY, NULL);
		g_object_weak_unref (G_OBJECT (self->view), view_destroyed_cb, self);
		self->view = NULL;
	}
	if (self->buffer != NULL)
	{
		if (self->shown)
		{
			clear_tags (self);
			self->shown = FALSE;
		}
		g_signal_handlers_disconnect_by_data (self->buffer, self);
		g_signal_handlers_disconnect_by_data (gtk_text_buffer_get_tag_table (self->buffer), self);
		g_clear_object (&self->buffer);
	}
	if (self->file != NULL)
	{
		g_signal_handlers_disconnect_by_data (self->file, self);
		g_object_remove_weak_pointer (G_OBJECT (self->file), (gpointer *) &self->file);
		self->file = NULL;
	}
	if (self->settings != NULL)
	{
		g_signal_handlers_disconnect_by_data (self->settings, self);
		g_clear_object (&self->settings);
	}
	if (gedit_obs_theme_get_default () != NULL)
	{
		g_signal_handlers_disconnect_by_data (gedit_obs_theme_get_default (), self);
	}
	drop_model (self);
	g_clear_pointer (&self->gutter_saved, g_ptr_array_unref);
	g_clear_pointer (&self->objs, g_hash_table_unref);
	g_clear_pointer (&self->dyn, g_hash_table_unref);
	g_clear_pointer (&self->dyn_list, g_ptr_array_unref);
	g_clear_pointer (&self->hits, g_array_unref);
	g_clear_pointer (&self->rect_cache, g_hash_table_unref);
	g_clear_pointer (&self->body_font, pango_font_description_free);
	g_clear_object (&self->hl_buffer);
	g_clear_object (&self->font_css);
	g_clear_object (&self->title_layout);
	g_clear_pointer (&self->title, g_free);
	g_clear_object (&self->lines);

	G_OBJECT_CLASS (gedit_obs_md_live_parent_class)->dispose (object);
}

static void
gedit_obs_md_live_class_init (GeditObsMdLiveClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = gedit_obs_md_live_dispose;

	signals[SIGNAL_RENDERED] =
		g_signal_new ("rendered", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 0);
	signals[SIGNAL_OPEN_LOCATION] =
		g_signal_new ("open-location", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 1, G_TYPE_STRING);
}

static void
gedit_obs_md_live_init (GeditObsMdLive *self)
{
	self->act_first = -1;
	self->lo_first = -1;
	self->hover_code = -1;
	self->act_last = -1;
	self->dirty_first = -1;
	self->dirty_last = -1;
	self->dyn = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	self->dyn_list = g_ptr_array_new ();
	self->objs = g_hash_table_new_full (NULL, NULL, NULL, obj_free);
	self->hits = g_array_new (FALSE, FALSE, sizeof (Hit));
	self->rect_cache = g_hash_table_new_full (NULL, NULL, NULL, (GDestroyNotify) g_array_unref);
	self->ct_first = -1;
	self->ct_last = -1;
	self->ce_table = -1;
	self->ce_row = -1;
	self->ce_col = -1;
	self->layout_gen = 1;
}

GeditObsMdLive *
gedit_obs_md_live_get_for_view (GtkTextView *view)
{
	g_return_val_if_fail (GTK_IS_TEXT_VIEW (view), NULL);
	return g_object_get_data (G_OBJECT (view), LIVE_DATA_KEY);
}

GeditObsMdLive *
gedit_obs_md_live_new (GtkSourceView *view)
{
	GeditObsMdLive *self;

	g_return_val_if_fail (GTK_SOURCE_IS_VIEW (view), NULL);

	self = g_object_new (GEDIT_TYPE_OBS_MD_LIVE, NULL);
	self->view = view;
	g_object_weak_ref (G_OBJECT (view), view_destroyed_cb, self);
	g_object_set_data (G_OBJECT (view), LIVE_DATA_KEY, self);
	self->buffer = g_object_ref (gtk_text_view_get_buffer (GTK_TEXT_VIEW (view)));
	self->settings = g_settings_new (GEDIT_OBS_SCHEMA);
	if (TEPL_IS_BUFFER (self->buffer))
	{
		self->file = tepl_buffer_get_file (TEPL_BUFFER (self->buffer));
		g_object_add_weak_pointer (G_OBJECT (self->file), (gpointer *) &self->file);
		g_signal_connect (self->file, "notify::short-name", G_CALLBACK (file_name_cb), self);
		g_signal_connect (self->file, "notify::location", G_CALLBACK (file_name_cb), self);
	}

	/* The tags get their colors and sizes when the preview is first shown
	 * (refresh → style_tags): a view of any other language never loads the
	 * preview's palette and fonts (startup time, D-PERF-5). */
	create_tags (self);

	g_signal_connect_after (self->buffer, "insert-text", G_CALLBACK (insert_text_cb), self);
	g_signal_connect (self->buffer, "delete-range", G_CALLBACK (delete_range_cb), self);
	g_signal_connect (self->buffer, "changed", G_CALLBACK (changed_cb), self);
	g_signal_connect_swapped (self->buffer, "changed", G_CALLBACK (layout_changed), self);
	g_signal_connect (self->buffer, "changed", G_CALLBACK (ce_buffer_changed_cb), self);
	g_signal_connect_after (self->buffer, "apply-tag", G_CALLBACK (layout_tag_cb), self);
	g_signal_connect_after (self->buffer, "remove-tag", G_CALLBACK (layout_tag_cb), self);
	g_signal_connect_swapped (gtk_text_buffer_get_tag_table (self->buffer), "tag-changed",
	                          G_CALLBACK (layout_changed), self);
	g_signal_connect (self->buffer, "mark-set", G_CALLBACK (mark_set_cb), self);
	g_signal_connect (self->buffer, "notify::language", G_CALLBACK (language_cb), self);
	g_signal_connect (self->buffer, "notify::style-scheme", G_CALLBACK (scheme_cb), self);
	g_signal_connect (self->settings, "changed::" GEDIT_OBS_KEY_MARKDOWN_SOURCE_MODE, G_CALLBACK (settings_cb), self);
	g_signal_connect (self->settings, "changed::" GEDIT_OBS_KEY_MARKDOWN_MAX_BYTES, G_CALLBACK (settings_cb), self);
	g_signal_connect (self->settings, "changed::" GEDIT_OBS_KEY_MARKDOWN_FONT, G_CALLBACK (font_settings_cb), self);
	g_signal_connect (self->settings, "changed::" GEDIT_OBS_KEY_MARKDOWN_FONT_CUSTOM, G_CALLBACK (font_settings_cb), self);
	g_signal_connect (self->settings, "changed::" GEDIT_OBS_KEY_MARKDOWN_INLINE_TITLE, G_CALLBACK (font_settings_cb), self);
	g_signal_connect (self->settings, "changed::" GEDIT_OBS_KEY_MARKDOWN_IMAGES, G_CALLBACK (font_settings_cb), self);
	if (gedit_obs_theme_get_default () != NULL)
	{
		g_signal_connect (gedit_obs_theme_get_default (), "changed", G_CALLBACK (theme_changed_cb), self);
	}
	g_signal_connect_after (view, "realize", G_CALLBACK (view_realize_cb), self);
	g_signal_connect_after (view, "size-allocate", G_CALLBACK (view_size_allocate_cb), self);
	g_signal_connect (view, "size-allocate", G_CALLBACK (layout_changed_alloc_cb), self);
	g_signal_connect_swapped (view, "style-updated", G_CALLBACK (layout_changed), self);
	g_signal_connect_after (view, "style-updated", G_CALLBACK (view_style_updated_cb), self);
	g_signal_connect_after (view, "notify::show-line-numbers", G_CALLBACK (view_gutter_notify_cb), self);
	g_signal_connect_after (view, "notify::show-line-marks", G_CALLBACK (view_gutter_notify_cb), self);
	g_signal_connect (view, "button-press-event", G_CALLBACK (button_press_cb), self);
	g_signal_connect (view, "focus-in-event", G_CALLBACK (ce_view_focus_in_cb), self);
	g_signal_connect (view, "button-release-event", G_CALLBACK (button_release_cb), self);
	g_signal_connect (view, "focus-out-event", G_CALLBACK (focus_out_cb), self);
	g_signal_connect (view, "motion-notify-event", G_CALLBACK (motion_cb), self);
	g_signal_connect (view, "leave-notify-event", G_CALLBACK (leave_cb), self);
	gtk_widget_set_has_tooltip (GTK_WIDGET (view), TRUE);
	g_signal_connect (view, "query-tooltip", G_CALLBACK (query_tooltip_cb), self);

	reevaluate (self);
	return self;
}

gboolean
gedit_obs_md_live_is_shown (GeditObsMdLive *self)
{
	g_return_val_if_fail (GEDIT_IS_OBS_MD_LIVE (self), FALSE);
	return self->shown;
}

void
gedit_obs_md_live_suspend (GeditObsMdLive *self)
{
	g_return_if_fail (GEDIT_IS_OBS_MD_LIVE (self));
	if (self->suspend_count++ == 0)
	{
		hide_off (self);
	}
}

void
gedit_obs_md_live_resume (GeditObsMdLive *self)
{
	g_return_if_fail (GEDIT_IS_OBS_MD_LIVE (self));
	g_return_if_fail (self->suspend_count > 0);
	if (--self->suspend_count == 0)
	{
		reevaluate (self);
	}
}

void
gedit_obs_md_live_refresh_now (GeditObsMdLive *self)
{
	g_return_if_fail (GEDIT_IS_OBS_MD_LIVE (self));
	if (self->debounce_id != 0)
	{
		g_source_remove (self->debounce_id);
		self->debounce_id = 0;
	}
	refresh (self);
}

gint64
gedit_obs_md_live_get_last_latency_us (GeditObsMdLive *self)
{
	g_return_val_if_fail (GEDIT_IS_OBS_MD_LIVE (self), -1);
	return self->last_latency;
}

guint
gedit_obs_md_live_get_n_collapsed (GeditObsMdLive *self)
{
	guint k;
	guint n = 0;

	g_return_val_if_fail (GEDIT_IS_OBS_MD_LIVE (self), 0);
	if (self->hm == NULL)
	{
		return 0;
	}
	for (k = 0; k < self->hm->len; k++)
	{
		n += self->collapsed[k] ? 1 : 0;
	}
	return n;
}

guint
gedit_obs_md_live_get_n_marks_drawn (GeditObsMdLive *self)
{
	g_return_val_if_fail (GEDIT_IS_OBS_MD_LIVE (self), 0);
	return self->max_marks_drawn;
}

guint
gedit_obs_md_live_get_n_objects_drawn (GeditObsMdLive *self)
{
	g_return_val_if_fail (GEDIT_IS_OBS_MD_LIVE (self), 0);
	return self->max_objects_drawn;
}
