/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#include "gedit-obs-large-view.h"
#include <string.h>
#include <math.h>
#include <glib/gi18n.h>
#include "obs-large-core.h"
#include <gtksourceview/gtksource.h>

#define LAYOUT_CACHE_MAX   512
#define COPY_MAX           ((guint64) 256 << 20)   /* clipboard copies up to this */
#define PRIMARY_MAX        ((guint64) 4 << 20)     /* middle-click paste up to this */
#define WARN_SIZE          ((guint64) 4 << 30)

typedef struct
{
	guint64 row;
	guint64 start;          /* raw byte range of the row */
	guint64 end;
	gboolean complete;      /* end found (not truncated by scan cap) */
	gchar *text;            /* UTF-8 */
	PangoLayout *layout;
	PangoAttrList *attrs;   /* syntax highlighting, for hl_serial */
	guint hl_serial;        /* 0: not highlighted */
	gboolean attrs_set;     /* attrs given to the layout */
	GList lru_link;         /* 1.6.0: in self->lru, data = this entry */
} RowEntry;

struct _GeditObsLargeView
{
	GtkBox parent_instance;

	/* 1.6.0: pointers and 64-bit fields first, then the 32-bit ones (no
	 * padding holes) */
	ObsSource *src;
	ObsLineIndex *idx;
	GThread *worker;
	GCancellable *cancellable;

	GtkWidget *info_bar;
	GtkWidget *info_label;
	GtkWidget *area;
	GtkAdjustment *vadj;
	GtkWidget *find_entry;
	GtkWidget *case_check;
	GtkWidget *status_label;
	GtkWidget *line_entry;

	PangoFontDescription *font;
	GHashTable *cache;         /* &RowEntry.row → RowEntry* */
	GQueue lru;                /* RowEntry links, most recently used at head (1.6.0: was FIFO) */
	guint64 n_rows;

	/* search */
	GCancellable *search_cancellable;
	guint64 match_off;
	guint64 match_len;

	gint64 created_us;
	gint64 first_paint_us;
	gint64 last_draw_us;

	/* windowed syntax highlighting (1.5.0, D-LAZY-6) */
	GtkSourceLanguage *hl_lang;
	GtkSourceStyleScheme *hl_scheme;
	GtkSourceBuffer *hl_buf;
	guint64 hl_start;          /* rows in the buffer: [hl_start, hl_end) */
	guint64 hl_end;
	PangoLayout *num_layout;
	GdkRGBA hl_fg;
	GdkRGBA hl_bg;

	/* 1.6.0 (D-LAZY-8): selection (source byte offsets), clipboard,
	 * horizontal scrolling */
	guint64 sel_anchor;
	guint64 sel_cursor;
	guint64 drag_lo;           /* the word/row clicked first (2, 3) */
	guint64 drag_hi;
	gdouble drag_x;
	gdouble drag_y;
	GCancellable *copy_cancellable;
	GtkAdjustment *hadj;
	GtkWidget *hscrollbar;
	GtkWidget *pos_label;
	GtkWidget *menu;
	GdkRGBA sel_bg;
	GdkRGBA sel_fg;
	GdkRGBA match_bg;

	gint progress_pending;     /* atomic */
	gint worker_done;          /* atomic */
	gint line_h;
	gint char_w;
	gboolean byte_mode;
	gboolean have_match;
	guint hl_serial;
	guint hl_buf_serial;       /* hl_serial of the buffer's content */
	guint hl_idle;
	gboolean hl_have_fg;
	gboolean hl_have_bg;
	gboolean have_sel;
	gboolean dragging;
	gint drag_click;           /* 1, 2 (words) or 3 (rows) */
	guint autoscroll_id;
	gint max_text_w;           /* widest row drawn (pixels) */
	gint gutter_w;
	guint hbar_idle;
	gboolean have_sel_color;
	gboolean have_match_color;
	gboolean disposed;
};

enum
{
	SIGNAL_OPEN_EDITABLE_COPY,
	N_SIGNALS
};

static guint signals[N_SIGNALS];

G_DEFINE_TYPE (GeditObsLargeView, gedit_obs_large_view, GTK_TYPE_BOX)

static void
row_entry_free (gpointer p)
{
	RowEntry *e = p;

	g_free (e->text);
	g_clear_object (&e->layout);
	g_clear_pointer (&e->attrs, pango_attr_list_unref);
	g_free (e);
}

static void
cache_clear (GeditObsLargeView *self)
{
	/* the links are embedded in the entries: unlink all, then free */
	g_queue_init (&self->lru);
	g_hash_table_remove_all (self->cache);
}

/* ---- geometry -------------------------------------------------------------- */

static guint
unit_of (GeditObsLargeView *self)
{
	return obs_encoding_unit (obs_source_get_encoding (self->src));
}

static void
update_rows (GeditObsLargeView *self)
{
	guint64 old_rows = self->n_rows;
	gboolean old_mode = self->byte_mode;
	guint64 payload = obs_source_get_size (self->src) - obs_source_get_bom_len (self->src);

	if (!self->byte_mode && obs_line_index_get_max_line_len (self->idx) > OBS_BYTE_MODE_LINE_LIMIT)
	{
		self->byte_mode = TRUE;
	}

	if (self->byte_mode)
	{
		self->n_rows = MAX ((guint64) 1, (payload + OBS_BYTE_ROW_WIDTH - 1) / OBS_BYTE_ROW_WIDTH);
	}
	else
	{
		self->n_rows = obs_line_index_estimate_n_lines (self->idx);
	}

	if (old_mode != self->byte_mode)
	{
		cache_clear (self);
		gtk_adjustment_set_value (self->vadj, 0);
	}

	if (old_rows != self->n_rows || old_mode != self->byte_mode)
	{
		gtk_adjustment_set_upper (self->vadj, (gdouble) self->n_rows);
	}
}

static gchar *group_digits (guint64 v);

static void
update_info (GeditObsLargeView *self)
{
	gchar *size = g_format_size (obs_source_get_size (self->src));
	gchar *lines;
	gchar *msg;

	if (self->byte_mode)
	{
		lines = g_strdup (_("very long lines: shown in fixed-width byte rows"));
	}
	else if (obs_line_index_is_complete (self->idx))
	{
		gchar *n = group_digits (obs_line_index_get_n_lines (self->idx));

		/* Translators: %s is a number of lines. */
		lines = g_strdup_printf (_("%s lines"), n);
		g_free (n);
	}
	else
	{
		guint64 done = obs_line_index_get_indexed_bytes (self->idx);
		guint64 total = MAX (obs_source_get_size (self->src), (guint64) 1);
		lines = g_strdup_printf (_("indexing lines… %u%%"), (guint) (done * 100 / total));
	}

	/* Translators: the first %s is a size, the second a number of lines, the
	 * third an encoding. */
	msg = g_strdup_printf (_("Large file (%s, %s, %s) in the fast read-only viewer"),
	                       size, lines, obs_encoding_to_charset (obs_source_get_encoding (self->src)));
	gtk_label_set_text (GTK_LABEL (self->info_label), msg);

	g_free (msg);
	g_free (lines);
	g_free (size);
}

/* ---- index worker ------------------------------------------------------------ */

static gboolean
progress_idle_cb (gpointer user_data)
{
	GeditObsLargeView *self = user_data;

	g_atomic_int_set (&self->progress_pending, 0);
	if (self->disposed)
	{
		return G_SOURCE_REMOVE;
	}
	update_rows (self);
	update_info (self);
	gtk_widget_queue_draw (self->area);
	return G_SOURCE_REMOVE;
}

static void
index_progress_cb (guint64  done,
                   guint64  total,
                   gpointer user_data)
{
	GeditObsLargeView *self = user_data;

	/* Coalesce: at most one pending main-loop update. */
	if (g_atomic_int_compare_and_exchange (&self->progress_pending, 0, 1))
	{
		g_idle_add_full (G_PRIORITY_DEFAULT_IDLE, progress_idle_cb,
		                 g_object_ref (self), g_object_unref);
	}
}

static gpointer
index_worker (gpointer user_data)
{
	GeditObsLargeView *self = user_data;

	obs_line_index_build (self->idx, self->cancellable, index_progress_cb, self);
	g_atomic_int_set (&self->worker_done, 1);
	index_progress_cb (0, 0, self);
	return NULL;
}

void
gedit_obs_large_view_wait_index (GeditObsLargeView *self)
{
	g_return_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self));

	if (self->worker != NULL)
	{
		g_thread_join (self->worker);
		self->worker = NULL;
	}
	update_rows (self);
	update_info (self);
}

/* ---- rows ---------------------------------------------------------------------- */

static guint64
align_forward (GeditObsLargeView *self,
               guint64            pos)
{
	guint64 size = obs_source_get_size (self->src);
	guint64 bom = obs_source_get_bom_len (self->src);

	if (pos >= size)
	{
		return size;
	}

	if (unit_of (self) == 2)
	{
		return ((pos - bom) % 2 == 0) ? pos : MIN (pos + 1, size);
	}

	if (obs_source_get_encoding (self->src) == OBS_ENC_UTF8)
	{
		guint i;
		guint8 b;

		/* Skip at most 3 continuation bytes. */
		for (i = 0; i < 3 && pos < size; i++)
		{
			if (obs_source_read (self->src, pos, &b, 1) != 1 || (b & 0xC0) != 0x80)
			{
				break;
			}
			pos++;
		}
	}

	return pos;
}

static RowEntry *
compute_row (GeditObsLargeView *self,
             guint64            row,
             const RowEntry    *prev)
{
	RowEntry *e = g_new0 (RowEntry, 1);
	guint64 size = obs_source_get_size (self->src);
	gboolean truncated = FALSE;
	const guint8 *ptr;
	gsize len;

	e->row = row;

	if (self->byte_mode)
	{
		guint64 bom = obs_source_get_bom_len (self->src);

		e->start = align_forward (self, bom + row * OBS_BYTE_ROW_WIDTH);
		e->end = align_forward (self, MIN (size, bom + (row + 1) * OBS_BYTE_ROW_WIDTH));
		e->complete = TRUE;
	}
	else
	{
		if (prev != NULL && prev->row + 1 == row && prev->complete)
		{
			e->start = prev->end + unit_of (self);
		}
		else if (!obs_line_index_line_to_offset (self->idx, row, &e->start))
		{
			g_free (e);
			return NULL;   /* not indexed yet */
		}

		e->complete = obs_line_end (self->src, e->start, OBS_RENDER_LINE_CAP + 4, &e->end);
		if (e->start > size)
		{
			e->start = size;
		}
	}

	len = (gsize) (e->end - e->start);
	ptr = obs_source_peek (self->src, e->start, len);
	e->text = ptr != NULL ? obs_row_to_utf8 (obs_source_get_encoding (self->src), ptr, len, &truncated)
	                      : g_strdup ("");

	if (!self->byte_mode && (!e->complete || truncated))
	{
		gchar *t = g_strconcat (e->text, _(" … [line truncated]"), NULL);
		g_free (e->text);
		e->text = t;
	}

	return e;
}

static RowEntry *
get_row (GeditObsLargeView *self,
         guint64            row,
         const RowEntry    *prev)
{
	RowEntry *e = g_hash_table_lookup (self->cache, &row);

	if (e != NULL)
	{
		/* least recently used order: a hit moves to the head */
		if (self->lru.head != &e->lru_link)
		{
			g_queue_unlink (&self->lru, &e->lru_link);
			g_queue_push_head_link (&self->lru, &e->lru_link);
		}
		return e;
	}

	e = compute_row (self, row, prev);
	if (e == NULL)
	{
		return NULL;
	}

	e->lru_link.data = e;
	g_hash_table_insert (self->cache, &e->row, e);
	g_queue_push_head_link (&self->lru, &e->lru_link);

	while (self->lru.length > LAYOUT_CACHE_MAX)
	{
		GList *old = g_queue_pop_tail_link (&self->lru);
		RowEntry *victim = old->data;

		if (victim == prev)
		{
			/* still needed by the caller: keep it, evict the next */
			g_queue_push_head_link (&self->lru, old);
			if (self->lru.length <= LAYOUT_CACHE_MAX + 1)
			{
				break;
			}
			continue;
		}
		g_hash_table_remove (self->cache, &victim->row);
	}

	return e;
}

gchar *
gedit_obs_large_view_get_row_text (GeditObsLargeView *self,
                                   guint64            row)
{
	RowEntry *e = get_row (self, row, NULL);
	return e != NULL ? g_strdup (e->text) : NULL;
}

/* ---- syntax highlighting -------------------------------------------------------- */

/* 1.5.0 (D-LAZY-6): the rows on screen are highlighted with the
 * GtkSourceView engine gedit uses, on a window of HL_CONTEXT rows before
 * them (so that comments, strings and code blocks opened above are known)
 * and one page after. The engine has no state to resume from (D-LAZY-1):
 * a construct opened more than HL_CONTEXT rows above may be shown
 * differently than in the editor. Font sizes are left out (fixed rows). */
#define HL_CONTEXT 160
#define HL_BUF_MAX_ROWS 20000   /* forward scrolling appends up to this */
static gint visible_rows (GeditObsLargeView *self);
#define HL_MAX_ROW_BYTES 4096   /* longer rows (minified files) stay plain */

static void
tag_to_attrs (GtkTextTag    *tag,
              PangoAttrList *list,
              guint          a,
              guint          b)
{
	gboolean set;
	PangoAttribute *at;

	g_object_get (tag, "foreground-set", &set, NULL);
	if (set)
	{
		GdkRGBA *c = NULL;

		g_object_get (tag, "foreground-rgba", &c, NULL);
		if (c != NULL)
		{
			at = pango_attr_foreground_new ((guint16) (c->red * 65535), (guint16) (c->green * 65535),
			                                (guint16) (c->blue * 65535));
			at->start_index = a;
			at->end_index = b;
			pango_attr_list_change (list, at);
			gdk_rgba_free (c);
		}
	}
	g_object_get (tag, "background-set", &set, NULL);
	if (set)
	{
		GdkRGBA *c = NULL;

		g_object_get (tag, "background-rgba", &c, NULL);
		if (c != NULL)
		{
			at = pango_attr_background_new ((guint16) (c->red * 65535), (guint16) (c->green * 65535),
			                                (guint16) (c->blue * 65535));
			at->start_index = a;
			at->end_index = b;
			pango_attr_list_change (list, at);
			gdk_rgba_free (c);
		}
	}
	g_object_get (tag, "weight-set", &set, NULL);
	if (set)
	{
		gint w;

		g_object_get (tag, "weight", &w, NULL);
		at = pango_attr_weight_new ((PangoWeight) w);
		at->start_index = a;
		at->end_index = b;
		pango_attr_list_change (list, at);
	}
	g_object_get (tag, "style-set", &set, NULL);
	if (set)
	{
		PangoStyle st;

		g_object_get (tag, "style", &st, NULL);
		at = pango_attr_style_new (st);
		at->start_index = a;
		at->end_index = b;
		pango_attr_list_change (list, at);
	}
	g_object_get (tag, "underline-set", &set, NULL);
	if (set)
	{
		PangoUnderline u;

		g_object_get (tag, "underline", &u, NULL);
		at = pango_attr_underline_new (u);
		at->start_index = a;
		at->end_index = b;
		pango_attr_list_change (list, at);
	}
	g_object_get (tag, "strikethrough-set", &set, NULL);
	if (set)
	{
		gboolean on;

		g_object_get (tag, "strikethrough", &on, NULL);
		at = pango_attr_strikethrough_new (on);
		at->start_index = a;
		at->end_index = b;
		pango_attr_list_change (list, at);
	}
}

/* the attributes of @line of the highlighting buffer (its tags in order of
 * priority, the later ones win as in GtkTextView) */
static PangoAttrList *
line_attrs (GeditObsLargeView *self,
            gint               line)
{
	GtkTextBuffer *buf = GTK_TEXT_BUFFER (self->hl_buf);
	PangoAttrList *list = pango_attr_list_new ();
	GtkTextIter it;
	GtkTextIter end;

	gtk_text_buffer_get_iter_at_line (buf, &it, line);
	end = it;
	if (!gtk_text_iter_ends_line (&end))
	{
		gtk_text_iter_forward_to_line_end (&end);
	}
	while (gtk_text_iter_compare (&it, &end) < 0)
	{
		GtkTextIter next = it;
		GSList *tags;
		GSList *l;

		if (!gtk_text_iter_forward_to_tag_toggle (&next, NULL) || gtk_text_iter_compare (&next, &end) > 0)
		{
			next = end;
		}
		tags = gtk_text_iter_get_tags (&it);
		for (l = tags; l != NULL; l = l->next)
		{
			tag_to_attrs (l->data, list, (guint) gtk_text_iter_get_line_index (&it),
			              gtk_text_iter_get_line (&next) == line ? (guint) gtk_text_iter_get_line_index (&next)
			                                                     : G_MAXUINT);
		}
		g_slist_free (tags);
		if (gtk_text_iter_equal (&next, &it))
		{
			break;
		}
		it = next;
	}
	return list;
}

static gboolean
hl_active (GeditObsLargeView *self)
{
	return self->hl_lang != NULL && !self->byte_mode && !self->disposed;
}

/* highlights the rows from @first on (one page and a little more) */
/* appends rows [from, to) to @text, one line each (rows that are too long,
 * empty); returns the row it stopped at (rows not known yet) */
static guint64
append_rows (GeditObsLargeView *self,
             GString           *text,
             guint64            from,
             guint64            to,
             guint64            cache_from,
             gboolean           first_line)
{
	RowEntry *prev = NULL;
	RowEntry *own = NULL;
	guint64 r;

	for (r = from; r < to; r++)
	{
		RowEntry *e = g_hash_table_lookup (self->cache, &r);

		if (e == NULL && r >= cache_from)
		{
			e = get_row (self, r, prev);
		}
		else if (e == NULL)
		{
			/* context rows are not kept in the row cache; the previous one
			 * (prev) is freed only once the next is computed from it */
			RowEntry *next = compute_row (self, r, prev);

			g_clear_pointer (&own, row_entry_free);
			e = own = next;
		}
		if (e == NULL)
		{
			break;
		}
		if (!first_line || r > from)
		{
			g_string_append_c (text, '\n');
		}
		/* very long rows do not take the engine's time: shown plain */
		if (strlen (e->text) <= HL_MAX_ROW_BYTES)
		{
			gsize at = text->len;
			gsize k;

			g_string_append (text, e->text);
			/* one row is one line of the buffer: GtkTextBuffer also breaks
			 * lines at CR, U+2028 and U+2029 (same byte lengths kept) */
			for (k = at; k < text->len; k++)
			{
				guchar ch = (guchar) text->str[k];

				if (ch == '\r')
				{
					text->str[k] = ' ';
				}
				else if (ch == 0xE2 && k + 2 < text->len && (guchar) text->str[k + 1] == 0x80 &&
				         ((guchar) text->str[k + 2] == 0xA8 || (guchar) text->str[k + 2] == 0xA9))
				{
					text->str[k] = text->str[k + 1] = text->str[k + 2] = ' ';
				}
			}
		}
		prev = e;
	}
	g_clear_pointer (&own, row_entry_free);
	return r;
}

/* highlights the rows from @first on (two pages): rows following the
 * buffer's are appended to it (scrolling down costs only the new rows),
 * else the buffer is filled again from HL_CONTEXT rows above */
static void
highlight_window (GeditObsLargeView *self,
                  guint64            first)
{
	guint64 end = MIN (self->n_rows, first + (guint64) visible_rows (self) * 2 + 4);
	GtkTextBuffer *buf;
	GtkTextIter a;
	GtkTextIter b;
	guint64 r;
	gboolean valid;

	if (!hl_active (self) || first >= end)
	{
		return;
	}
	if (self->hl_buf == NULL)
	{
		self->hl_buf = gtk_source_buffer_new (NULL);
		gtk_source_buffer_set_highlight_matching_brackets (self->hl_buf, FALSE);
		self->hl_buf_serial = 0;
	}
	buf = GTK_TEXT_BUFFER (self->hl_buf);
	valid = self->hl_buf_serial == self->hl_serial;

	if (valid && first >= self->hl_start && end <= self->hl_end)
	{
		/* all in the buffer already */
	}
	else if (valid && first >= self->hl_start && first <= self->hl_end &&
	         end - self->hl_start <= HL_BUF_MAX_ROWS)
	{
		GString *text = g_string_new (NULL);
		gint at_line = gtk_text_buffer_get_line_count (buf);

		end = append_rows (self, text, self->hl_end, end, first, FALSE);
		gtk_text_buffer_get_end_iter (buf, &a);
		gtk_text_buffer_insert (buf, &a, text->str, (gint) text->len);
		g_string_free (text, TRUE);
		gtk_text_buffer_get_iter_at_line (buf, &a, at_line - 1);
		gtk_text_buffer_get_end_iter (buf, &b);
		gtk_source_buffer_ensure_highlight (self->hl_buf, &a, &b);
		self->hl_end = end;
	}
	else
	{
		GString *text = g_string_new (NULL);
		guint64 start = first > HL_CONTEXT ? first - HL_CONTEXT : 0;

		gtk_source_buffer_set_language (self->hl_buf, self->hl_lang);
		gtk_source_buffer_set_style_scheme (self->hl_buf, self->hl_scheme);
		end = append_rows (self, text, start, end, first, TRUE);
		gtk_text_buffer_set_text (buf, text->str, (gint) text->len);
		g_string_free (text, TRUE);
		gtk_text_buffer_get_bounds (buf, &a, &b);
		gtk_source_buffer_ensure_highlight (self->hl_buf, &a, &b);
		self->hl_start = start;
		self->hl_end = end;
		self->hl_buf_serial = self->hl_serial;
	}

	for (r = first; r < end; r++)
	{
		RowEntry *e = g_hash_table_lookup (self->cache, &r);

		if (e == NULL || e->hl_serial == self->hl_serial)
		{
			continue;
		}
		g_clear_pointer (&e->attrs, pango_attr_list_unref);
		if (strlen (e->text) <= HL_MAX_ROW_BYTES)
		{
			e->attrs = line_attrs (self, (gint) (r - self->hl_start));
		}
		e->hl_serial = self->hl_serial;
		e->attrs_set = FALSE;
	}
	gtk_widget_queue_draw (self->area);
}

static gboolean
hl_idle_cb (gpointer user_data)
{
	GeditObsLargeView *self = user_data;

	self->hl_idle = 0;
	highlight_window (self, (guint64) gtk_adjustment_get_value (self->vadj));
	return G_SOURCE_REMOVE;
}

void
gedit_obs_large_view_set_highlight (GeditObsLargeView    *self,
                                    GtkSourceLanguage    *lang,
                                    GtkSourceStyleScheme *scheme)
{
	GtkSourceStyle *style;

	g_return_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self));
	if (lang != NULL && scheme != NULL)
	{
		g_object_ref (lang);
		g_object_ref (scheme);
	}
	g_clear_object (&self->hl_lang);
	g_clear_object (&self->hl_scheme);
	if (lang != NULL && scheme != NULL)
	{
		self->hl_lang = lang;
		self->hl_scheme = scheme;
	}
	self->hl_serial++;
	if (self->hl_serial == 0)
	{
		self->hl_serial = 1;
	}
	self->hl_have_fg = FALSE;
	self->hl_have_bg = FALSE;
	/* libgedit-gtksourceview's GtkSourceStyle is a plain struct (not a
	 * GObject since 299.2) */
	style = scheme != NULL ? gtk_source_style_scheme_get_style (scheme, "text") : NULL;
	if (style != NULL)
	{
		self->hl_have_fg = style->use_foreground_color;
		self->hl_fg = style->foreground_color;
		self->hl_have_bg = style->use_background_color;
		self->hl_bg = style->background_color;
	}
	/* 1.6.0: selection and search matches in the scheme's colors too */
	style = scheme != NULL ? gtk_source_style_scheme_get_style (scheme, "selection") : NULL;
	self->have_sel_color = style != NULL && style->use_background_color;
	if (self->have_sel_color)
	{
		self->sel_bg = style->background_color;
	}
	style = scheme != NULL ? gtk_source_style_scheme_get_style (scheme, "search-match") : NULL;
	self->have_match_color = style != NULL && style->use_background_color;
	if (self->have_match_color)
	{
		self->match_bg = style->background_color;
		self->match_bg.alpha = 0.85;
	}
	gtk_widget_queue_draw (self->area);
}

void
gedit_obs_large_view_highlight_now (GeditObsLargeView *self)
{
	g_return_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self));
	if (self->hl_idle != 0)
	{
		g_source_remove (self->hl_idle);
		self->hl_idle = 0;
	}
	highlight_window (self, (guint64) gtk_adjustment_get_value (self->vadj));
}

gboolean
gedit_obs_large_view_get_row_fg (GeditObsLargeView *self,
                                 guint64            row,
                                 guint              index,
                                 GdkRGBA           *rgba)
{
	RowEntry *e;
	PangoAttrIterator *it;
	gboolean found = FALSE;

	g_return_val_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self), FALSE);
	e = g_hash_table_lookup (self->cache, &row);
	if (e == NULL || e->attrs == NULL || e->hl_serial != self->hl_serial)
	{
		return FALSE;
	}
	it = pango_attr_list_get_iterator (e->attrs);
	do
	{
		gint a;
		gint b;

		pango_attr_iterator_range (it, &a, &b);
		if ((guint) a <= index && index < (guint) b)
		{
			PangoAttrColor *c = (PangoAttrColor *) pango_attr_iterator_get (it, PANGO_ATTR_FOREGROUND);

			if (c != NULL)
			{
				rgba->red = c->color.red / 65535.0;
				rgba->green = c->color.green / 65535.0;
				rgba->blue = c->color.blue / 65535.0;
				rgba->alpha = 1;
				found = TRUE;
			}
			break;
		}
	}
	while (pango_attr_iterator_next (it));
	pango_attr_iterator_destroy (it);
	return found;
}

guint
gedit_obs_large_view_get_row_n_attrs (GeditObsLargeView *self,
                                      guint64            row)
{
	RowEntry *e;
	GSList *l;
	guint n;

	g_return_val_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self), 0);
	e = g_hash_table_lookup (self->cache, &row);
	if (e == NULL || e->attrs == NULL || e->hl_serial != self->hl_serial)
	{
		return 0;
	}
	l = pango_attr_list_get_attributes (e->attrs);
	n = g_slist_length (l);
	g_slist_free_full (l, (GDestroyNotify) pango_attribute_destroy);
	return n;
}

/* ---- drawing ------------------------------------------------------------------- */

static void
ensure_metrics (GeditObsLargeView *self)
{
	PangoContext *ctx;
	PangoFontMetrics *m;

	if (self->line_h > 0)
	{
		return;
	}

	ctx = gtk_widget_get_pango_context (self->area);
	if (self->font != NULL)
	{
		pango_context_set_font_description (ctx, self->font);
	}
	m = pango_context_get_metrics (ctx, NULL, NULL);
	self->line_h = MAX (1, PANGO_PIXELS (pango_font_metrics_get_ascent (m) + pango_font_metrics_get_descent (m)) + 2);
	self->char_w = MAX (1, PANGO_PIXELS (pango_font_metrics_get_approximate_digit_width (m)));
	pango_font_metrics_unref (m);
}

static gint
visible_rows (GeditObsLargeView *self)
{
	ensure_metrics (self);
	return MAX (1, gtk_widget_get_allocated_height (self->area) / self->line_h);
}

static void
update_page_size (GeditObsLargeView *self)
{
	gint vis = visible_rows (self);

	gtk_adjustment_configure (self->vadj,
	                          gtk_adjustment_get_value (self->vadj),
	                          0, (gdouble) self->n_rows,
	                          1, MAX (1, vis - 1), vis);
}

/* ---- selection (1.6.0, D-LAZY-8) ------------------------------------------------ */

static void
ensure_layout (GeditObsLargeView *self,
               RowEntry          *e)
{
	if (e->layout == NULL)
	{
		e->layout = gtk_widget_create_pango_layout (self->area, e->text);
		if (self->font != NULL)
		{
			pango_layout_set_font_description (e->layout, self->font);
		}
		e->attrs_set = FALSE;
	}
}

/* the raw bytes of a row (NULL for an empty row) */
static const guint8 *
row_bytes (GeditObsLargeView *self,
           RowEntry          *e,
           gsize             *len)
{
	*len = (gsize) (e->end - e->start);
	return *len > 0 ? obs_source_peek (self->src, e->start, *len) : NULL;
}

/* index in e->text where the row's own text ends (a truncation note follows) */
static gsize
row_text_end (GeditObsLargeView *self,
              RowEntry          *e)
{
	gsize len;
	const guint8 *p = row_bytes (self, e, &len);

	return p != NULL ? MIN (strlen (e->text), obs_row_offset_to_index (obs_source_get_encoding (self->src), p, len, len)) : 0;
}

static guint64
row_index_to_abs (GeditObsLargeView *self,
                  RowEntry          *e,
                  gsize              index)
{
	gsize len;
	const guint8 *p = row_bytes (self, e, &len);

	return e->start + (p != NULL ? obs_row_index_to_offset (obs_source_get_encoding (self->src), p, len, index) : 0);
}

static gsize
row_abs_to_index (GeditObsLargeView *self,
                  RowEntry          *e,
                  guint64            abs)
{
	gsize len;
	const guint8 *p = row_bytes (self, e, &len);

	if (p == NULL || abs <= e->start)
	{
		return 0;
	}
	return obs_row_offset_to_index (obs_source_get_encoding (self->src), p, len, (gsize) (abs - e->start));
}

/* the offset just after a row: its line break included */
static guint64
row_after (GeditObsLargeView *self,
           RowEntry          *e)
{
	guint64 size = obs_source_get_size (self->src);

	if (self->byte_mode || !e->complete || e->end >= size)
	{
		return e->end;
	}
	return MIN (size, e->end + unit_of (self));
}

static gboolean
sel_bounds (GeditObsLargeView *self,
            guint64           *lo,
            guint64           *hi)
{
	if (!self->have_sel || self->sel_anchor == self->sel_cursor)
	{
		return FALSE;
	}
	*lo = MIN (self->sel_anchor, self->sel_cursor);
	*hi = MAX (self->sel_anchor, self->sel_cursor);
	return TRUE;
}

/* row under widget coordinate y (clamped to the document) */
static guint64
row_at_y (GeditObsLargeView *self,
          gdouble            y)
{
	gdouble value = gtk_adjustment_get_value (self->vadj);
	gdouble r;

	ensure_metrics (self);
	r = floor (value + y / self->line_h);
	if (r < 0 || self->n_rows == 0)
	{
		return 0;
	}
	return MIN ((guint64) r, self->n_rows - 1);
}

/* the display index under widget coordinate x in row @e */
static gsize
index_at_x (GeditObsLargeView *self,
            RowEntry          *e,
            gdouble            x)
{
	gdouble tx = x - (self->gutter_w + self->char_w) + gtk_adjustment_get_value (self->hadj);
	gint index = 0;
	gint trailing = 0;

	ensure_layout (self, e);
	if (tx <= 0)
	{
		return 0;
	}
	pango_layout_xy_to_index (e->layout, (gint) (tx * PANGO_SCALE), 0, &index, &trailing);
	if (trailing > 0 && e->text[index] != '\0')
	{
		index = (gint) (g_utf8_next_char (e->text + index) - e->text);
	}
	return MIN ((gsize) index, row_text_end (self, e));
}

static gboolean
point_to_offset (GeditObsLargeView *self,
                 gdouble            x,
                 gdouble            y,
                 guint64           *off,
                 RowEntry         **row)
{
	RowEntry *e = get_row (self, row_at_y (self, y), NULL);

	if (e == NULL)
	{
		return FALSE;
	}
	if (y < 0)
	{
		*off = e->start;
	}
	else if (y >= gtk_widget_get_allocated_height (self->area) && row_at_y (self, y) + 1 >= self->n_rows)
	{
		*off = row_index_to_abs (self, e, row_text_end (self, e));
	}
	else
	{
		*off = row_index_to_abs (self, e, index_at_x (self, e, x));
	}
	if (row != NULL)
	{
		*row = e;
	}
	return TRUE;
}

static gint
char_class (gunichar c)
{
	if (g_unichar_isspace (c))
	{
		return 0;
	}
	if (g_unichar_isalnum (c) || c == '_')
	{
		return 1;
	}
	return 2;
}

/* the run of same-class characters around display index @at */
static void
word_bounds (GeditObsLargeView *self,
             RowEntry          *e,
             gsize              at,
             guint64           *lo,
             guint64           *hi)
{
	gsize end = row_text_end (self, e);
	const gchar *t = e->text;
	gsize a = MIN (at, end);
	gsize b;
	gint cls;

	if (a == end && a > 0)
	{
		a = (gsize) (g_utf8_prev_char (t + a) - t);
	}
	if (end == 0)
	{
		*lo = *hi = e->start;
		return;
	}
	cls = char_class (g_utf8_get_char (t + a));
	b = (gsize) (g_utf8_next_char (t + a) - t);
	while (a > 0)
	{
		gsize p = (gsize) (g_utf8_prev_char (t + a) - t);

		if (char_class (g_utf8_get_char (t + p)) != cls)
		{
			break;
		}
		a = p;
	}
	while (b < end && char_class (g_utf8_get_char (t + b)) == cls)
	{
		b = (gsize) (g_utf8_next_char (t + b) - t);
	}
	*lo = row_index_to_abs (self, e, a);
	*hi = row_index_to_abs (self, e, MIN (b, end));
	if (*hi <= *lo)
	{
		*hi = MIN (row_after (self, e), *lo + 1);
	}
}

static void update_status (GeditObsLargeView *self);
static void claim_primary (GeditObsLargeView *self);

static void
selection_changed (GeditObsLargeView *self)
{
	update_status (self);
	gtk_widget_queue_draw (self->area);
}

/* the row that holds @off and the display index of @off in it */
static gboolean
offset_to_row (GeditObsLargeView *self,
               guint64            off,
               guint64           *row)
{
	if (self->byte_mode)
	{
		guint64 bom = obs_source_get_bom_len (self->src);

		*row = (off - MIN (off, bom)) / OBS_BYTE_ROW_WIDTH;
		*row = MIN (*row, self->n_rows > 0 ? self->n_rows - 1 : 0);
		return TRUE;
	}
	return obs_line_index_offset_to_line (self->idx, off, row);
}

static void
scroll_row_into_view (GeditObsLargeView *self,
                      guint64            row)
{
	gdouble v = gtk_adjustment_get_value (self->vadj);
	gdouble page = gtk_adjustment_get_page_size (self->vadj);

	if ((gdouble) row < v)
	{
		gtk_adjustment_set_value (self->vadj, (gdouble) row);
	}
	else if ((gdouble) row + 1 > v + page - 1)
	{
		gtk_adjustment_set_value (self->vadj, (gdouble) row + 2 - page);
	}
}

/* moves the selection's moving end by @rows rows (Shift+arrows) */
static void
extend_by_rows (GeditObsLargeView *self,
                gint64             rows)
{
	guint64 row;
	guint64 target;
	RowEntry *e;
	gsize col;

	if (!self->have_sel)
	{
		/* from the first row on screen */
		RowEntry *f = get_row (self, (guint64) gtk_adjustment_get_value (self->vadj), NULL);

		if (f == NULL)
		{
			return;
		}
		self->have_sel = TRUE;
		self->sel_anchor = self->sel_cursor = f->start;
	}
	if (!offset_to_row (self, self->sel_cursor, &row) || (e = get_row (self, row, NULL)) == NULL)
	{
		return;
	}
	col = row_abs_to_index (self, e, self->sel_cursor);
	if (rows < 0)
	{
		target = (guint64) -rows > row ? 0 : row - (guint64) -rows;
	}
	else
	{
		target = MIN (row + (guint64) rows, self->n_rows > 0 ? self->n_rows - 1 : 0);
	}
	if (target == row && rows != 0)
	{
		/* first or last row: to its start or end */
		self->sel_cursor = rows < 0 ? e->start : row_index_to_abs (self, e, row_text_end (self, e));
	}
	else if ((e = get_row (self, target, NULL)) != NULL)
	{
		self->sel_cursor = row_index_to_abs (self, e, MIN (col, row_text_end (self, e)));
	}
	scroll_row_into_view (self, target);
	claim_primary (self);
	selection_changed (self);
}

void
gedit_obs_large_view_select_all (GeditObsLargeView *self)
{
	g_return_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self));

	self->have_sel = TRUE;
	self->sel_anchor = obs_source_get_bom_len (self->src);
	self->sel_cursor = obs_source_get_size (self->src);
	claim_primary (self);
	selection_changed (self);
}

gboolean
gedit_obs_large_view_select_range (GeditObsLargeView *self,
                                   guint64            start,
                                   guint64            end)
{
	guint64 size;

	g_return_val_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self), FALSE);
	size = obs_source_get_size (self->src);
	if (start > size || end > size)
	{
		return FALSE;
	}
	self->have_sel = start != end;
	self->sel_anchor = start;
	self->sel_cursor = end;
	selection_changed (self);
	return TRUE;
}

gboolean
gedit_obs_large_view_get_selection (GeditObsLargeView *self,
                                    guint64           *start,
                                    guint64           *end)
{
	g_return_val_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self), FALSE);
	return sel_bounds (self, start, end);
}

/* ---- clipboard ---- */

/* the text of [lo, hi): NULL if it could not be read */
static gchar *
range_text (ObsSource    *src,
            guint64       lo,
            guint64       hi,
            GCancellable *cancellable)
{
	gsize len = (gsize) (hi - lo);
	guint8 *buf = g_try_malloc (len + 1);
	gchar *text;

	if (buf == NULL)
	{
		return NULL;
	}
	if (obs_source_read (src, lo, buf, len) != len || g_cancellable_is_cancelled (cancellable))
	{
		g_free (buf);
		return NULL;
	}
	text = obs_bytes_to_utf8 (obs_source_get_encoding (src), buf, len);
	g_free (buf);
	return text;
}

typedef struct
{
	ObsSource *src;
	guint64 lo;
	guint64 hi;
	gchar *text;
} CopyJob;

static void
copy_job_free (CopyJob *j)
{
	obs_source_unref (j->src);
	g_free (j->text);
	g_free (j);
}

static void
copy_thread (GTask        *task,
             gpointer      source_object,
             gpointer      task_data,
             GCancellable *cancellable)
{
	CopyJob *j = task_data;

	j->text = range_text (j->src, j->lo, j->hi, cancellable);
	g_task_return_boolean (task, j->text != NULL);
}

static void
copy_done_cb (GObject      *source_object,
              GAsyncResult *result,
              gpointer      user_data)
{
	GeditObsLargeView *self = GEDIT_OBS_LARGE_VIEW (source_object);
	CopyJob *j = g_task_get_task_data (G_TASK (result));
	GCancellable *c = g_task_get_cancellable (G_TASK (result));

	if (self->disposed || (c != NULL && g_cancellable_is_cancelled (c)))
	{
		return;
	}
	if (j->text != NULL)
	{
		gchar *size = g_format_size (j->hi - j->lo);
		gchar *msg;

		gtk_clipboard_set_text (gtk_widget_get_clipboard (GTK_WIDGET (self), GDK_SELECTION_CLIPBOARD), j->text, -1);
		/* Translators: %s is a size, e.g. "1.2 MB". */
		msg = g_strdup_printf (_("Copied %s"), size);
		gtk_label_set_text (GTK_LABEL (self->status_label), msg);
		g_free (msg);
		g_free (size);
	}
	else
	{
		gtk_label_set_text (GTK_LABEL (self->status_label), _("Could not copy: not enough memory"));
	}
}

void
gedit_obs_large_view_copy (GeditObsLargeView *self)
{
	guint64 lo;
	guint64 hi;
	CopyJob *j;
	GTask *task;

	g_return_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self));
	if (!sel_bounds (self, &lo, &hi))
	{
		return;
	}
	if (hi - lo > COPY_MAX)
	{
		gchar *size = g_format_size (hi - lo);
		gchar *max = g_format_size (COPY_MAX);
		/* Translators: both %s are sizes. */
		gchar *msg = g_strdup_printf (_("Selection too large to copy (%s; at most %s)"), size, max);

		gtk_label_set_text (GTK_LABEL (self->status_label), msg);
		g_free (msg);
		g_free (max);
		g_free (size);
		return;
	}

	if (self->copy_cancellable != NULL)
	{
		g_cancellable_cancel (self->copy_cancellable);
		g_object_unref (self->copy_cancellable);
	}
	self->copy_cancellable = g_cancellable_new ();
	j = g_new0 (CopyJob, 1);
	j->src = obs_source_ref (self->src);
	j->lo = lo;
	j->hi = hi;
	gtk_label_set_text (GTK_LABEL (self->status_label), _("Copying…"));
	task = g_task_new (self, self->copy_cancellable, copy_done_cb, NULL);
	g_task_set_task_data (task, j, (GDestroyNotify) copy_job_free);
	g_task_run_in_thread (task, copy_thread);
	g_object_unref (task);
}

static void
primary_get_cb (GtkClipboard     *clipboard,
                GtkSelectionData *data,
                guint             info,
                gpointer          owner)
{
	GeditObsLargeView *self = owner;
	guint64 lo;
	guint64 hi;
	gchar *text;

	if (self->disposed || !sel_bounds (self, &lo, &hi) || hi - lo > PRIMARY_MAX)
	{
		return;
	}
	text = range_text (self->src, lo, hi, NULL);
	if (text != NULL)
	{
		gtk_selection_data_set_text (data, text, -1);
		g_free (text);
	}
}

static void
primary_clear_cb (GtkClipboard *clipboard,
                  gpointer      owner)
{
}

static void
claim_primary (GeditObsLargeView *self)
{
	guint64 lo;
	guint64 hi;
	GtkTargetList *list;
	GtkTargetEntry *targets;
	gint n;

	if (!gtk_widget_get_realized (GTK_WIDGET (self)) || !sel_bounds (self, &lo, &hi) || hi - lo > PRIMARY_MAX)
	{
		return;
	}
	list = gtk_target_list_new (NULL, 0);
	gtk_target_list_add_text_targets (list, 0);
	targets = gtk_target_table_new_from_list (list, &n);
	gtk_clipboard_set_with_owner (gtk_widget_get_clipboard (GTK_WIDGET (self), GDK_SELECTION_PRIMARY),
	                              targets, (guint) n, primary_get_cb, primary_clear_cb, G_OBJECT (self));
	gtk_target_table_free (targets, n);
	gtk_target_list_unref (list);
}

/* ---- status ---- */

static gchar *
group_digits (guint64 v)
{
	gchar *raw = g_strdup_printf ("%" G_GUINT64_FORMAT, v);
	GString *out = g_string_new (NULL);
	gsize n = strlen (raw);
	gsize i;

	for (i = 0; i < n; i++)
	{
		if (i > 0 && (n - i) % 3 == 0)
		{
			g_string_append_unichar (out, 0x202F); /* narrow no-break space */
		}
		g_string_append_c (out, raw[i]);
	}
	g_free (raw);
	return g_string_free (out, FALSE);
}

static void
update_status (GeditObsLargeView *self)
{
	guint64 first = (guint64) gtk_adjustment_get_value (self->vadj);
	guint64 lo;
	guint64 hi;
	gchar *text;
	gchar *a;
	gchar *b;

	if (self->pos_label == NULL)
	{
		return;
	}
	a = group_digits (MIN (first + 1, MAX (self->n_rows, (guint64) 1)));
	b = group_digits (self->n_rows);
	if (self->byte_mode)
	{
		/* Translators: position in a file shown in byte rows; %s are numbers. */
		text = g_strdup_printf (_("Row %s of %s"), a, b);
	}
	else if (obs_line_index_is_complete (self->idx))
	{
		/* Translators: %s are line numbers. */
		text = g_strdup_printf (_("Line %s of %s"), a, b);
	}
	else
	{
		/* Translators: %s are line numbers; the total is an estimate. */
		text = g_strdup_printf (_("Line %s of ~%s"), a, b);
	}
	g_free (a);
	g_free (b);
	if (sel_bounds (self, &lo, &hi))
	{
		gchar *size = g_format_size (hi - lo);
		/* Translators: %s is a size, e.g. "4.1 kB". */
		gchar *t = g_strdup_printf (_("%s · %s selected"), text, size);

		g_free (text);
		g_free (size);
		text = t;
	}
	if (g_strcmp0 (gtk_label_get_text (GTK_LABEL (self->pos_label)), text) != 0)
	{
		gtk_label_set_text (GTK_LABEL (self->pos_label), text);
	}
	g_free (text);
}

/* ---- horizontal scrolling ---- */

static gboolean
hbar_idle_cb (gpointer user_data)
{
	GeditObsLargeView *self = user_data;
	gint w = gtk_widget_get_allocated_width (self->area);
	gdouble page = MAX (1, w - self->gutter_w - self->char_w);
	gdouble upper = MAX (page, (gdouble) self->max_text_w + 2 * self->char_w);

	self->hbar_idle = 0;
	gtk_adjustment_configure (self->hadj, MIN (gtk_adjustment_get_value (self->hadj), upper - page),
	                          0, upper, self->char_w * 3, page * 0.9, page);
	gtk_widget_set_visible (self->hscrollbar, upper > page + 1);
	return G_SOURCE_REMOVE;
}

static void
queue_hbar_update (GeditObsLargeView *self)
{
	if (self->hbar_idle == 0 && !self->disposed)
	{
		self->hbar_idle = g_idle_add (hbar_idle_cb, self);
	}
}

static void
hscroll_by (GeditObsLargeView *self,
            gdouble            px)
{
	gdouble upper = gtk_adjustment_get_upper (self->hadj) - gtk_adjustment_get_page_size (self->hadj);

	gtk_adjustment_set_value (self->hadj, CLAMP (gtk_adjustment_get_value (self->hadj) + px, 0, MAX (0, upper)));
}

/* ---- drawing ---- */

static void
x_range (GeditObsLargeView *self,
         RowEntry          *e,
         gsize              i0,
         gsize              i1,
         gint              *x0,
         gint              *x1)
{
	PangoRectangle r0;
	PangoRectangle r1;
	gsize n = strlen (e->text);

	pango_layout_index_to_pos (e->layout, (gint) MIN (i0, n), &r0);
	pango_layout_index_to_pos (e->layout, (gint) MIN (i1, n), &r1);
	*x0 = PANGO_PIXELS (r0.x);
	*x1 = PANGO_PIXELS (r1.x);
	if (i1 >= n && n > 0)
	{
		PangoRectangle ink;
		PangoRectangle logical;

		pango_layout_get_pixel_extents (e->layout, &ink, &logical);
		*x1 = MAX (*x1, logical.width);
	}
}

static void
match_x_range (GeditObsLargeView *self,
               RowEntry          *e,
               gint              *x0,
               gint              *x1)
{
	guint64 ms = MAX (self->match_off, e->start);
	guint64 me = self->match_off + self->match_len;
	gsize i0 = row_abs_to_index (self, e, ms);
	gsize i1 = me >= e->end ? row_text_end (self, e) : row_abs_to_index (self, e, me);

	x_range (self, e, i0, i1, x0, x1);
	if (*x1 <= *x0)
	{
		*x1 = *x0 + self->char_w;
	}
}

static gboolean
area_draw_cb (GtkWidget         *widget,
              cairo_t           *cr,
              GeditObsLargeView *self)
{
	gint64 t0 = g_get_monotonic_time ();
	GtkStyleContext *sc = gtk_widget_get_style_context (widget);
	gint w = gtk_widget_get_allocated_width (widget);
	gint h = gtk_widget_get_allocated_height (widget);
	gdouble value = gtk_adjustment_get_value (self->vadj);
	gdouble hvalue = gtk_adjustment_get_value (self->hadj);
	guint64 first = (guint64) value;
	gint vis = visible_rows (self) + 2;
	/* the value is fractional while scrolling by pixels (touchpads, smooth
	 * wheels, the scrollbar): the first row is drawn partly (1.3.0) */
	gint yoff = (gint) ((value - (gdouble) first) * self->line_h);
	GdkRGBA fg;
	GdkRGBA sel_bg;
	gint gutter;
	gint digits;
	gint text_x;
	gint widest = self->max_text_w;
	gboolean all_ready = TRUE;
	gboolean need_hl = FALSE;
	gboolean have_sel;
	guint64 sel_lo = 0;
	guint64 sel_hi = 0;
	RowEntry *prev = NULL;
	RowEntry **rows = g_newa (RowEntry *, vis);
	gint i;

	gtk_render_background (sc, cr, 0, 0, w, h);
	gtk_style_context_get_color (sc, gtk_style_context_get_state (sc), &fg);
	if (hl_active (self))
	{
		/* the colors of the editor's style scheme */
		if (self->hl_have_bg)
		{
			gdk_cairo_set_source_rgba (cr, &self->hl_bg);
			cairo_paint (cr);
		}
		if (self->hl_have_fg)
		{
			fg = self->hl_fg;
		}
	}

	if (self->have_sel_color && hl_active (self))
	{
		sel_bg = self->sel_bg;
	}
	else
	{
		GdkRGBA *c = NULL;

		gtk_style_context_save (sc);
		gtk_style_context_set_state (sc, GTK_STATE_FLAG_SELECTED);
		gtk_style_context_get (sc, GTK_STATE_FLAG_SELECTED, "background-color", &c, NULL);
		gtk_style_context_restore (sc);
		sel_bg = c != NULL && c->alpha > 0 ? *c : (GdkRGBA) { 0.21, 0.52, 0.89, 1 };
		if (c != NULL)
		{
			gdk_rgba_free (c);
		}
	}
	if (!gtk_widget_has_focus (widget))
	{
		sel_bg.alpha *= 0.6;
	}
	have_sel = sel_bounds (self, &sel_lo, &sel_hi);

	{
		guint64 last = MAX (first + (guint64) vis, (guint64) 1);
		guint64 v = self->byte_mode ? obs_source_get_size (self->src) : last;

		digits = 1;
		while (v >= 10)
		{
			v /= 10;
			digits++;
		}
	}
	gutter = (digits + 2) * self->char_w;
	if (gutter != self->gutter_w)
	{
		self->gutter_w = gutter;
		queue_hbar_update (self);
	}
	text_x = gutter + self->char_w - (gint) hvalue;

	/* rows: text area, clipped right of the gutter */
	cairo_save (cr);
	cairo_rectangle (cr, gutter, 0, w - gutter, h);
	cairo_clip (cr);
	for (i = 0; i < vis; i++)
	{
		guint64 row = first + (guint64) i;
		RowEntry *e;
		gint y = i * self->line_h - yoff;

		rows[i] = NULL;
		if (row >= self->n_rows)
		{
			break;
		}

		e = get_row (self, row, prev);
		prev = e;
		rows[i] = e;

		if (e == NULL)
		{
			all_ready = FALSE;
			continue;
		}

		ensure_layout (self, e);
		if (hl_active (self))
		{
			if (e->hl_serial != self->hl_serial)
			{
				need_hl = TRUE;
			}
			if (!e->attrs_set && e->hl_serial != 0)
			{
				pango_layout_set_attributes (e->layout, e->attrs);
				e->attrs_set = TRUE;
			}
		}
		{
			gint lw;

			pango_layout_get_pixel_size (e->layout, &lw, NULL);
			widest = MAX (widest, lw);
		}

		/* selection: behind the text; a selected line break shows as one
		 * more character width */
		if (have_sel && sel_lo < row_after (self, e) && sel_hi > e->start)
		{
			gint x0;
			gint x1;
			gsize i0 = row_abs_to_index (self, e, MAX (sel_lo, e->start));
			gsize i1 = sel_hi >= e->end ? strlen (e->text) : row_abs_to_index (self, e, sel_hi);

			x_range (self, e, i0, i1, &x0, &x1);
			if (sel_hi > e->end && row_after (self, e) > e->end)
			{
				x1 += self->char_w;
			}
			if (x1 > x0)
			{
				gdk_cairo_set_source_rgba (cr, &sel_bg);
				cairo_rectangle (cr, text_x + x0, y, x1 - x0, self->line_h);
				cairo_fill (cr);
			}
		}

		if (self->have_match &&
		    self->match_off < e->end && self->match_off + self->match_len > e->start)
		{
			gint x0;
			gint x1;

			match_x_range (self, e, &x0, &x1);
			if (self->have_match_color && hl_active (self))
			{
				gdk_cairo_set_source_rgba (cr, &self->match_bg);
			}
			else
			{
				cairo_set_source_rgba (cr, 0.90, 0.79, 0.48, 0.85);
			}
			cairo_rectangle (cr, text_x + x0, y, x1 - x0, self->line_h);
			cairo_fill (cr);
		}

		gdk_cairo_set_source_rgba (cr, &fg);
		cairo_move_to (cr, text_x, y + 1);
		pango_cairo_show_layout (cr, e->layout);
	}
	cairo_restore (cr);

	/* gutter: opaque, over text scrolled to the left */
	cairo_save (cr);
	cairo_rectangle (cr, 0, 0, gutter, h);
	cairo_clip (cr);
	gtk_render_background (sc, cr, 0, 0, w, h);
	if (hl_active (self) && self->hl_have_bg)
	{
		gdk_cairo_set_source_rgba (cr, &self->hl_bg);
		cairo_paint (cr);
	}
	cairo_set_source_rgba (cr, fg.red, fg.green, fg.blue, 0.06);
	cairo_paint (cr);
	cairo_restore (cr);

	if (self->num_layout == NULL)
	{
		/* one layout for the numbers (1.5.0: was one per row and frame) */
		self->num_layout = gtk_widget_create_pango_layout (widget, NULL);
	}
	pango_layout_set_font_description (self->num_layout, self->font);
	for (i = 0; i < vis; i++)
	{
		RowEntry *e = rows[i];
		gchar num[32];
		gint nw;
		gboolean in_sel;

		if (first + (guint64) i >= self->n_rows)
		{
			break;
		}
		if (e == NULL)
		{
			continue;
		}
		g_snprintf (num, sizeof num, "%" G_GUINT64_FORMAT, self->byte_mode ? e->start : first + (guint64) i + 1);
		pango_layout_set_text (self->num_layout, num, -1);
		pango_layout_get_pixel_size (self->num_layout, &nw, NULL);
		in_sel = have_sel && sel_lo < row_after (self, e) && sel_hi > e->start;
		/* right-aligned; rows with selected text stand out */
		cairo_set_source_rgba (cr, fg.red, fg.green, fg.blue, in_sel ? 0.95 : 0.55);
		cairo_move_to (cr, gutter - self->char_w - nw, i * self->line_h - yoff + 1);
		pango_cairo_show_layout (cr, self->num_layout);
	}
	/* a hairline between numbers and text */
	cairo_set_source_rgba (cr, fg.red, fg.green, fg.blue, 0.12);
	cairo_rectangle (cr, gutter - 1, 0, 1, h);
	cairo_fill (cr);

	if (widest > self->max_text_w)
	{
		self->max_text_w = widest;
		queue_hbar_update (self);
	}
	if (need_hl && self->hl_idle == 0)
	{
		self->hl_idle = g_idle_add_full (G_PRIORITY_DEFAULT_IDLE, hl_idle_cb, self, NULL);
	}
	update_status (self);
	self->last_draw_us = g_get_monotonic_time () - t0;
	if (all_ready && self->first_paint_us < 0)
	{
		self->first_paint_us = g_get_monotonic_time () - self->created_us;
	}

	return GDK_EVENT_STOP;
}

static void
area_size_allocate_cb (GtkWidget         *widget,
                       GdkRectangle      *alloc,
                       GeditObsLargeView *self)
{
	update_page_size (self);
	queue_hbar_update (self);
}

static void
vadj_value_changed_cb (GtkAdjustment     *adj,
                       GeditObsLargeView *self)
{
	gtk_widget_queue_draw (self->area);
}

void
gedit_obs_large_view_scroll_rows (GeditObsLargeView *self,
                                  gdouble            rows)
{
	gdouble upper = gtk_adjustment_get_upper (self->vadj) - gtk_adjustment_get_page_size (self->vadj);
	gdouble v = CLAMP (gtk_adjustment_get_value (self->vadj) + rows, 0, MAX (0, upper));

	/* not rounded to rows: a touchpad's small steps add up (they were
	 * lost one by one before 1.3.0) */
	gtk_adjustment_set_value (self->vadj, v);
}

static gboolean
area_scroll_cb (GtkWidget         *widget,
                GdkEventScroll    *event,
                GeditObsLargeView *self)
{
	gdouble dx = 0;
	gdouble dy = 0;

	switch (event->direction)
	{
		case GDK_SCROLL_UP: dy = -3; break;
		case GDK_SCROLL_DOWN: dy = 3; break;
		case GDK_SCROLL_LEFT: dx = -3; break;
		case GDK_SCROLL_RIGHT: dx = 3; break;
		case GDK_SCROLL_SMOOTH: dx = event->delta_x * 3; dy = event->delta_y * 3; break;
		default: break;
	}
	/* Shift + wheel scrolls sideways */
	if ((event->state & GDK_SHIFT_MASK) != 0 && dx == 0)
	{
		dx = dy;
		dy = 0;
	}
	if (dx != 0)
	{
		hscroll_by (self, dx * 3 * self->char_w);
	}
	if (dy != 0)
	{
		gedit_obs_large_view_scroll_rows (self, dy);
	}
	return GDK_EVENT_STOP;
}

/* ---- mouse ---- */

static void
drag_update (GeditObsLargeView *self,
             gdouble            x,
             gdouble            y)
{
	guint64 off;
	RowEntry *e;
	guint64 lo;
	guint64 hi;

	if (!point_to_offset (self, x, y, &off, &e))
	{
		return;
	}
	if (self->drag_click == 1)
	{
		self->sel_cursor = off;
	}
	else
	{
		if (self->drag_click == 2)
		{
			word_bounds (self, e, row_abs_to_index (self, e, off), &lo, &hi);
		}
		else
		{
			lo = e->start;
			hi = row_after (self, e);
		}
		if (lo < self->drag_lo)
		{
			self->sel_anchor = self->drag_hi;
			self->sel_cursor = lo;
		}
		else
		{
			self->sel_anchor = self->drag_lo;
			self->sel_cursor = MAX (hi, self->drag_hi);
		}
	}
	self->have_sel = TRUE;
	selection_changed (self);
}

static gboolean
autoscroll_cb (gpointer user_data)
{
	GeditObsLargeView *self = user_data;
	gint h = gtk_widget_get_allocated_height (self->area);
	gdouble d = self->drag_y < 0 ? self->drag_y : self->drag_y > h ? self->drag_y - h : 0;

	if (!self->dragging || d == 0)
	{
		self->autoscroll_id = 0;
		return G_SOURCE_REMOVE;
	}
	gedit_obs_large_view_scroll_rows (self, CLAMP (d / MAX (self->line_h, 1), -40, 40));
	drag_update (self, self->drag_x, self->drag_y);
	return G_SOURCE_CONTINUE;
}

static void popup_menu (GeditObsLargeView *self, const GdkEvent *event);

static gboolean
area_button_press_cb (GtkWidget         *widget,
                      GdkEventButton    *event,
                      GeditObsLargeView *self)
{
	guint64 off;
	RowEntry *e;

	gtk_widget_grab_focus (widget);

	if (gdk_event_triggers_context_menu ((GdkEvent *) event))
	{
		popup_menu (self, (GdkEvent *) event);
		return GDK_EVENT_STOP;
	}
	if (event->button != GDK_BUTTON_PRIMARY || !point_to_offset (self, event->x, event->y, &off, &e))
	{
		return GDK_EVENT_PROPAGATE;
	}

	self->drag_x = event->x;
	self->drag_y = event->y;
	switch (event->type)
	{
		case GDK_2BUTTON_PRESS:
			self->drag_click = 2;
			word_bounds (self, e, row_abs_to_index (self, e, off), &self->drag_lo, &self->drag_hi);
			self->sel_anchor = self->drag_lo;
			self->sel_cursor = self->drag_hi;
			break;
		case GDK_3BUTTON_PRESS:
			self->drag_click = 3;
			self->drag_lo = self->sel_anchor = e->start;
			self->drag_hi = self->sel_cursor = row_after (self, e);
			break;
		default:
			self->drag_click = 1;
			if ((event->state & GDK_SHIFT_MASK) != 0 && self->have_sel)
			{
				self->sel_cursor = off;
			}
			else
			{
				self->sel_anchor = self->sel_cursor = off;
			}
			break;
	}
	self->have_sel = TRUE;
	self->dragging = TRUE;
	selection_changed (self);
	return GDK_EVENT_STOP;
}

static gboolean
area_motion_cb (GtkWidget         *widget,
                GdkEventMotion    *event,
                GeditObsLargeView *self)
{
	gint h = gtk_widget_get_allocated_height (widget);

	if (!self->dragging)
	{
		return GDK_EVENT_PROPAGATE;
	}
	self->drag_x = event->x;
	self->drag_y = event->y;
	drag_update (self, event->x, event->y);
	if ((event->y < 0 || event->y > h) && self->autoscroll_id == 0)
	{
		self->autoscroll_id = g_timeout_add (40, autoscroll_cb, self);
	}
	return GDK_EVENT_STOP;
}

static gboolean
area_button_release_cb (GtkWidget         *widget,
                        GdkEventButton    *event,
                        GeditObsLargeView *self)
{
	if (event->button == GDK_BUTTON_PRIMARY && self->dragging)
	{
		self->dragging = FALSE;
		if (self->autoscroll_id != 0)
		{
			g_source_remove (self->autoscroll_id);
			self->autoscroll_id = 0;
		}
		claim_primary (self);
		return GDK_EVENT_STOP;
	}
	return GDK_EVENT_PROPAGATE;
}

static void
area_realize_cb (GtkWidget         *widget,
                 GeditObsLargeView *self)
{
	GdkCursor *cursor = gdk_cursor_new_from_name (gtk_widget_get_display (widget), "text");

	if (cursor != NULL)
	{
		gdk_window_set_cursor (gtk_widget_get_window (widget), cursor);
		g_object_unref (cursor);
	}
}

static void
area_focus_cb (GtkWidget         *widget,
               GdkEvent          *event,
               GeditObsLargeView *self)
{
	gtk_widget_queue_draw (widget);
}

/* ---- context menu ---- */

static void
find_selection (GeditObsLargeView *self)
{
	guint64 lo;
	guint64 hi;
	gchar *text;

	if (!sel_bounds (self, &lo, &hi) || hi - lo > 1024)
	{
		return;
	}
	text = range_text (self->src, lo, hi, NULL);
	if (text != NULL && strchr (text, '\n') == NULL)
	{
		gtk_entry_set_text (GTK_ENTRY (self->find_entry), text);
		self->have_match = TRUE;
		self->match_off = lo;
		self->match_len = hi - lo;
		gedit_obs_large_view_find_next (self, FALSE);
	}
	g_free (text);
}

static void menu_copy_cb (GtkMenuItem *i, GeditObsLargeView *self) { gedit_obs_large_view_copy (self); }
static void menu_select_all_cb (GtkMenuItem *i, GeditObsLargeView *self) { gedit_obs_large_view_select_all (self); }
static void menu_find_sel_cb (GtkMenuItem *i, GeditObsLargeView *self) { find_selection (self); }
static void menu_find_cb (GtkMenuItem *i, GeditObsLargeView *self) { gedit_obs_large_view_focus_find (self); }
static void menu_goto_cb (GtkMenuItem *i, GeditObsLargeView *self) { gedit_obs_large_view_focus_goto_line (self); }
static void menu_editable_cb (GtkMenuItem *i, GeditObsLargeView *self) { g_signal_emit (self, signals[SIGNAL_OPEN_EDITABLE_COPY], 0); }

static GtkWidget *
menu_item (GtkWidget   *menu,
           const gchar *label,
           const gchar *accel,
           GCallback    cb,
           gpointer     data,
           gboolean     sensitive)
{
	GtkWidget *item = gtk_menu_item_new_with_mnemonic (label);

	if (accel != NULL)
	{
		guint key;
		GdkModifierType mods;

		gtk_accelerator_parse (accel, &key, &mods);
		if (key != 0)
		{
			gtk_accel_label_set_accel (GTK_ACCEL_LABEL (gtk_bin_get_child (GTK_BIN (item))), key, mods);
		}
	}
	gtk_widget_set_sensitive (item, sensitive);
	g_signal_connect (item, "activate", cb, data);
	gtk_menu_shell_append (GTK_MENU_SHELL (menu), item);
	return item;
}

static void
popup_menu (GeditObsLargeView *self,
            const GdkEvent    *event)
{
	guint64 lo;
	guint64 hi;
	gboolean sel = sel_bounds (self, &lo, &hi);

	if (self->menu != NULL)
	{
		gtk_widget_destroy (self->menu);
	}
	self->menu = gtk_menu_new ();
	gtk_menu_attach_to_widget (GTK_MENU (self->menu), self->area, NULL);
	menu_item (self->menu, _("_Copy"), "<Control>c", G_CALLBACK (menu_copy_cb), self, sel);
	menu_item (self->menu, _("Select _All"), "<Control>a", G_CALLBACK (menu_select_all_cb), self, TRUE);
	gtk_menu_shell_append (GTK_MENU_SHELL (self->menu), gtk_separator_menu_item_new ());
	menu_item (self->menu, _("Find _Selection"), NULL, G_CALLBACK (menu_find_sel_cb), self, sel && hi - lo <= 1024);
	menu_item (self->menu, _("_Find…"), "<Control>f", G_CALLBACK (menu_find_cb), self, TRUE);
	menu_item (self->menu, _("Go to _Line…"), "<Control>i", G_CALLBACK (menu_goto_cb), self, TRUE);
	gtk_menu_shell_append (GTK_MENU_SHELL (self->menu), gtk_separator_menu_item_new ());
	menu_item (self->menu, _("Open _Editable Copy"), NULL, G_CALLBACK (menu_editable_cb), self, TRUE);
	gtk_widget_show_all (self->menu);
	if (event != NULL)
	{
		gtk_menu_popup_at_pointer (GTK_MENU (self->menu), event);
	}
	else
	{
		gtk_menu_popup_at_widget (GTK_MENU (self->menu), self->area, GDK_GRAVITY_CENTER, GDK_GRAVITY_NORTH_WEST, NULL);
	}
}

static gboolean
area_popup_menu_cb (GtkWidget         *widget,
                    GeditObsLargeView *self)
{
	popup_menu (self, NULL);
	return TRUE;
}

/* ---- keys ---- */

static gboolean
area_key_press_cb (GtkWidget         *widget,
                   GdkEventKey       *event,
                   GeditObsLargeView *self)
{
	gboolean ctrl = (event->state & GDK_CONTROL_MASK) != 0;
	gboolean shift = (event->state & GDK_SHIFT_MASK) != 0;
	gdouble page = gtk_adjustment_get_page_size (self->vadj);
	gint64 page_rows = (gint64) MAX (1, page - 1);

	/* Shift: the keys that scroll extend the selection by rows */
	if (shift && widget == self->area)
	{
		switch (event->keyval)
		{
			case GDK_KEY_Up: case GDK_KEY_KP_Up: extend_by_rows (self, -1); return GDK_EVENT_STOP;
			case GDK_KEY_Down: case GDK_KEY_KP_Down: extend_by_rows (self, 1); return GDK_EVENT_STOP;
			case GDK_KEY_Page_Up: case GDK_KEY_KP_Page_Up: extend_by_rows (self, -page_rows); return GDK_EVENT_STOP;
			case GDK_KEY_Page_Down: case GDK_KEY_KP_Page_Down: extend_by_rows (self, page_rows); return GDK_EVENT_STOP;
			case GDK_KEY_Home: case GDK_KEY_KP_Home:
				if (ctrl) { extend_by_rows (self, G_MININT64 / 2); return GDK_EVENT_STOP; }
				break;
			case GDK_KEY_End: case GDK_KEY_KP_End:
				if (ctrl) { extend_by_rows (self, G_MAXINT64 / 2); return GDK_EVENT_STOP; }
				break;
			case GDK_KEY_F10:
				popup_menu (self, NULL); return GDK_EVENT_STOP;
			default:
				break;
		}
	}

	switch (event->keyval)
	{
		case GDK_KEY_Up: case GDK_KEY_KP_Up:
			gedit_obs_large_view_scroll_rows (self, -1); return GDK_EVENT_STOP;
		case GDK_KEY_Down: case GDK_KEY_KP_Down:
			gedit_obs_large_view_scroll_rows (self, 1); return GDK_EVENT_STOP;
		case GDK_KEY_Left: case GDK_KEY_KP_Left:
			hscroll_by (self, -4 * self->char_w); return GDK_EVENT_STOP;
		case GDK_KEY_Right: case GDK_KEY_KP_Right:
			hscroll_by (self, 4 * self->char_w); return GDK_EVENT_STOP;
		case GDK_KEY_Page_Up: case GDK_KEY_KP_Page_Up:
			gedit_obs_large_view_scroll_rows (self, -MAX (1, page - 1)); return GDK_EVENT_STOP;
		case GDK_KEY_Page_Down: case GDK_KEY_KP_Page_Down:
			gedit_obs_large_view_scroll_rows (self, MAX (1, page - 1)); return GDK_EVENT_STOP;
		case GDK_KEY_Home: case GDK_KEY_KP_Home:
			if (ctrl) { gtk_adjustment_set_value (self->vadj, 0); }
			gtk_adjustment_set_value (self->hadj, 0);
			return GDK_EVENT_STOP;
		case GDK_KEY_End: case GDK_KEY_KP_End:
			if (ctrl) { gedit_obs_large_view_scroll_rows (self, (gdouble) self->n_rows); return GDK_EVENT_STOP; }
			hscroll_by (self, gtk_adjustment_get_upper (self->hadj));
			return GDK_EVENT_STOP;
		case GDK_KEY_a: case GDK_KEY_A:
			if (ctrl && widget == self->area) { gedit_obs_large_view_select_all (self); return GDK_EVENT_STOP; }
			break;
		case GDK_KEY_c: case GDK_KEY_C: case GDK_KEY_Insert: case GDK_KEY_KP_Insert:
			if (ctrl && widget == self->area) { gedit_obs_large_view_copy (self); return GDK_EVENT_STOP; }
			break;
		case GDK_KEY_Escape:
			if (widget == self->area && self->have_sel)
			{
				self->have_sel = FALSE;
				selection_changed (self);
				return GDK_EVENT_STOP;
			}
			break;
		case GDK_KEY_f: case GDK_KEY_F:
			if (ctrl) { gedit_obs_large_view_focus_find (self); return GDK_EVENT_STOP; }
			break;
		case GDK_KEY_g: case GDK_KEY_G:
			if (ctrl) { gedit_obs_large_view_find_next (self, shift); return GDK_EVENT_STOP; }
			break;
		case GDK_KEY_i: case GDK_KEY_I: case GDK_KEY_l: case GDK_KEY_L:
			if (ctrl) { gedit_obs_large_view_focus_goto_line (self); return GDK_EVENT_STOP; }
			break;
		default:
			break;
	}

	return GDK_EVENT_PROPAGATE;
}

/* ---- search ---------------------------------------------------------------------- */

typedef struct
{
	gchar *needle;
	guint64 from;
	gboolean backward;
	gboolean fold;
	gboolean found;
	gboolean wrapped;
	guint64 off;
	guint64 len;
} SearchJob;

static void
search_job_free (SearchJob *j)
{
	g_free (j->needle);
	g_free (j);
}

static void
search_thread (GTask        *task,
               gpointer      source_object,
               gpointer      task_data,
               GCancellable *cancellable)
{
	GeditObsLargeView *self = source_object;
	SearchJob *j = task_data;

	j->found = obs_search (self->src, j->needle, j->from, j->backward, j->fold,
	                       cancellable, &j->off, &j->len);
	if (!j->found && !g_cancellable_is_cancelled (cancellable))
	{
		/* wrap around like the standard search */
		guint64 from = j->backward ? obs_source_get_size (self->src) : 0;

		j->found = obs_search (self->src, j->needle, from, j->backward, j->fold,
		                       cancellable, &j->off, &j->len);
		j->wrapped = j->found;
	}
	g_task_return_boolean (task, TRUE);
}

static void
scroll_to_offset (GeditObsLargeView *self,
                  guint64            off)
{
	guint64 row;
	gdouble page = gtk_adjustment_get_page_size (self->vadj);

	if (self->byte_mode)
	{
		row = (off - MIN (off, (guint64) obs_source_get_bom_len (self->src))) / OBS_BYTE_ROW_WIDTH;
	}
	else if (!obs_line_index_offset_to_line (self->idx, off, &row))
	{
		gtk_label_set_text (GTK_LABEL (self->status_label), _("Found (still indexing lines)"));
		return;
	}

	gtk_adjustment_set_value (self->vadj, MAX (0, floor ((gdouble) row - page / 3)));

	/* 1.6.0: and sideways when the match is out of sight */
	{
		RowEntry *e = get_row (self, row, NULL);

		if (e != NULL && self->char_w > 0)
		{
			gint x0;
			gint x1;
			gdouble hv = gtk_adjustment_get_value (self->hadj);
			gdouble hp = gtk_adjustment_get_page_size (self->hadj);

			ensure_layout (self, e);
			x_range (self, e, row_abs_to_index (self, e, MAX (off, e->start)),
			         row_abs_to_index (self, e, MAX (off, e->start)) + 1, &x0, &x1);
			if (x0 < hv || x1 > hv + hp)
			{
				gint lw;

				pango_layout_get_pixel_size (e->layout, &lw, NULL);
				self->max_text_w = MAX (self->max_text_w, lw);
				hbar_idle_cb (self);
				gtk_adjustment_set_value (self->hadj, MAX (0, x0 - hp / 3));
			}
		}
	}
}

static void
search_done_cb (GObject      *source_object,
                GAsyncResult *result,
                gpointer      user_data)
{
	GeditObsLargeView *self = GEDIT_OBS_LARGE_VIEW (source_object);
	SearchJob *j = g_task_get_task_data (G_TASK (result));

	if (self->disposed)
	{
		return;
	}

	if (g_task_get_cancellable (G_TASK (result)) != NULL &&
	    g_cancellable_is_cancelled (g_task_get_cancellable (G_TASK (result))))
	{
		return;
	}

	if (j->found)
	{
		guint64 line;
		gchar *off;
		gchar *msg;

		if (!self->byte_mode && obs_line_index_offset_to_line (self->idx, j->off, &line))
		{
			off = group_digits (line + 1);
			/* Translators: %s is a line number. */
			msg = g_strdup_printf (j->wrapped ? _("Found on line %s (wrapped around)") : _("Found on line %s"), off);
		}
		else
		{
			off = group_digits (j->off);
			/* Translators: %s is a byte offset in the file. */
			msg = g_strdup_printf (j->wrapped ? _("Found at byte %s (wrapped around)") : _("Found at byte %s"), off);
		}
		g_free (off);
		self->have_match = TRUE;
		self->match_off = j->off;
		self->match_len = j->len;
		/* the match is selected too: Ctrl+C copies it */
		self->have_sel = TRUE;
		self->sel_anchor = j->off;
		self->sel_cursor = j->off + j->len;
		gtk_label_set_text (GTK_LABEL (self->status_label), msg);
		g_free (msg);
		scroll_to_offset (self, j->off);
	}
	else
	{
		self->have_match = FALSE;
		gtk_label_set_text (GTK_LABEL (self->status_label), _("No match"));
	}

	gtk_widget_queue_draw (self->area);
}

static guint64
first_visible_offset (GeditObsLargeView *self)
{
	guint64 first = (guint64) gtk_adjustment_get_value (self->vadj);
	guint64 off = 0;

	if (self->byte_mode)
	{
		return obs_source_get_bom_len (self->src) + first * OBS_BYTE_ROW_WIDTH;
	}
	if (obs_line_index_line_to_offset (self->idx, first, &off))
	{
		return off;
	}
	return 0;
}

void
gedit_obs_large_view_find_next (GeditObsLargeView *self,
                                gboolean           backward)
{
	const gchar *text = gtk_entry_get_text (GTK_ENTRY (self->find_entry));
	SearchJob *j;
	GTask *task;

	g_return_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self));

	if (text == NULL || text[0] == '\0')
	{
		gedit_obs_large_view_focus_find (self);
		return;
	}

	if (self->search_cancellable != NULL)
	{
		g_cancellable_cancel (self->search_cancellable);
		g_object_unref (self->search_cancellable);
	}
	self->search_cancellable = g_cancellable_new ();

	j = g_new0 (SearchJob, 1);
	j->needle = g_strdup (text);
	j->backward = backward;
	j->fold = !gtk_toggle_button_get_active (GTK_TOGGLE_BUTTON (self->case_check));
	if (self->have_match)
	{
		j->from = backward ? self->match_off : self->match_off + MAX (self->match_len, (guint64) 1);
	}
	else
	{
		j->from = first_visible_offset (self);
	}

	gtk_label_set_text (GTK_LABEL (self->status_label), _("Searching…"));

	task = g_task_new (self, self->search_cancellable, search_done_cb, NULL);
	g_task_set_task_data (task, j, (GDestroyNotify) search_job_free);
	g_task_run_in_thread (task, search_thread);
	g_object_unref (task);
}

static void
find_activate_cb (GtkEntry          *entry,
                  GeditObsLargeView *self)
{
	gedit_obs_large_view_find_next (self, FALSE);
}

static void
find_changed_cb (GtkSearchEntry    *entry,
                 GeditObsLargeView *self)
{
	self->have_match = FALSE;
	gtk_widget_queue_draw (self->area);
}

static void
prev_clicked_cb (GtkButton         *b,
                 GeditObsLargeView *self)
{
	gedit_obs_large_view_find_next (self, TRUE);
}

static void
next_clicked_cb (GtkButton         *b,
                 GeditObsLargeView *self)
{
	gedit_obs_large_view_find_next (self, FALSE);
}

void
gedit_obs_large_view_focus_find (GeditObsLargeView *self)
{
	gtk_widget_grab_focus (self->find_entry);
}

/* ---- go to line ------------------------------------------------------------------- */

gboolean
gedit_obs_large_view_goto_line (GeditObsLargeView *self,
                                guint64            line)
{
	guint64 off;

	g_return_val_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self), FALSE);

	if (!self->byte_mode)
	{
		if (line >= self->n_rows)
		{
			return FALSE;
		}
		gtk_adjustment_set_value (self->vadj, (gdouble) line);
		return TRUE;
	}

	if (!obs_line_index_line_to_offset (self->idx, line, &off))
	{
		return FALSE;
	}
	scroll_to_offset (self, off);
	return TRUE;
}

static void
line_activate_cb (GtkEntry          *entry,
                  GeditObsLargeView *self)
{
	const gchar *t = gtk_entry_get_text (entry);
	guint64 line = 0;

	if (g_ascii_string_to_unsigned (t, 10, 1, G_MAXUINT64, &line, NULL) &&
	    gedit_obs_large_view_goto_line (self, line - 1))
	{
		gtk_label_set_text (GTK_LABEL (self->status_label), "");
		gtk_widget_grab_focus (self->area);
	}
	else
	{
		gtk_label_set_text (GTK_LABEL (self->status_label), _("No such line (yet)"));
	}
}

void
gedit_obs_large_view_focus_goto_line (GeditObsLargeView *self)
{
	gtk_widget_grab_focus (self->line_entry);
}

static gboolean
entry_key_press_cb (GtkWidget         *widget,
                    GdkEventKey       *event,
                    GeditObsLargeView *self)
{
	if (event->keyval == GDK_KEY_Escape)
	{
		gtk_widget_grab_focus (self->area);
		return GDK_EVENT_STOP;
	}
	if ((event->state & GDK_CONTROL_MASK) != 0)
	{
		switch (event->keyval)
		{
			case GDK_KEY_f: case GDK_KEY_F:
			case GDK_KEY_g: case GDK_KEY_G:
			case GDK_KEY_i: case GDK_KEY_I:
			case GDK_KEY_l: case GDK_KEY_L:
				return area_key_press_cb (widget, event, self);
			default:
				break;
		}
	}
	return GDK_EVENT_PROPAGATE;
}

static void
info_bar_response_cb (GtkInfoBar        *bar,
                      gint               response,
                      GeditObsLargeView *self)
{
	if (response == GTK_RESPONSE_ACCEPT)
	{
		g_signal_emit (self, signals[SIGNAL_OPEN_EDITABLE_COPY], 0);
	}
}

/* ---- construction ------------------------------------------------------------------ */

static void
set_accessible_name (GtkWidget   *w,
                     const gchar *name)
{
	AtkObject *acc = gtk_widget_get_accessible (w);

	if (acc != NULL)
	{
		atk_object_set_name (acc, name);
	}
}

static void
gedit_obs_large_view_dispose (GObject *object)
{
	GeditObsLargeView *self = GEDIT_OBS_LARGE_VIEW (object);

	self->disposed = TRUE;

	if (self->hl_idle != 0)
	{
		g_source_remove (self->hl_idle);
		self->hl_idle = 0;
	}
	g_clear_object (&self->hl_buf);
	g_clear_object (&self->hl_lang);
	g_clear_object (&self->hl_scheme);
	g_clear_object (&self->num_layout);
	if (self->autoscroll_id != 0)
	{
		g_source_remove (self->autoscroll_id);
		self->autoscroll_id = 0;
	}
	if (self->hbar_idle != 0)
	{
		g_source_remove (self->hbar_idle);
		self->hbar_idle = 0;
	}
	if (self->copy_cancellable != NULL)
	{
		g_cancellable_cancel (self->copy_cancellable);
		g_clear_object (&self->copy_cancellable);
	}
	if (self->menu != NULL)
	{
		gtk_widget_destroy (self->menu);
		self->menu = NULL;
	}

	if (self->search_cancellable != NULL)
	{
		g_cancellable_cancel (self->search_cancellable);
		g_clear_object (&self->search_cancellable);
	}
	if (self->cancellable != NULL)
	{
		g_cancellable_cancel (self->cancellable);
	}
	if (self->worker != NULL)
	{
		g_thread_join (self->worker);
		self->worker = NULL;
	}

	G_OBJECT_CLASS (gedit_obs_large_view_parent_class)->dispose (object);
}

static void
gedit_obs_large_view_finalize (GObject *object)
{
	GeditObsLargeView *self = GEDIT_OBS_LARGE_VIEW (object);

	cache_clear (self);
	g_hash_table_unref (self->cache);
	g_clear_object (&self->cancellable);
	g_clear_pointer (&self->idx, obs_line_index_free);
	g_clear_pointer (&self->src, obs_source_unref);
	g_clear_pointer (&self->font, pango_font_description_free);
	g_clear_object (&self->vadj);
	g_clear_object (&self->hadj);

	G_OBJECT_CLASS (gedit_obs_large_view_parent_class)->finalize (object);
}

static void
gedit_obs_large_view_class_init (GeditObsLargeViewClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = gedit_obs_large_view_dispose;
	object_class->finalize = gedit_obs_large_view_finalize;

	signals[SIGNAL_OPEN_EDITABLE_COPY] =
		g_signal_new ("open-editable-copy", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL, G_TYPE_NONE, 0);
}

static void
gedit_obs_large_view_init (GeditObsLargeView *self)
{
	GtkWidget *hbox;
	GtkWidget *scrollbar;
	GtkWidget *bar;
	GtkWidget *prev;
	GtkWidget *next;
	GtkWidget *line_label;
	GtkWidget *content;
	GtkStyleContext *sc;

	self->created_us = g_get_monotonic_time ();
	self->first_paint_us = -1;
	self->last_draw_us = -1;
	self->cache = g_hash_table_new_full (g_int64_hash, g_int64_equal, NULL, row_entry_free);
	g_queue_init (&self->lru);
	self->cancellable = g_cancellable_new ();

	gtk_orientable_set_orientation (GTK_ORIENTABLE (self), GTK_ORIENTATION_VERTICAL);

	/* info bar */
	self->info_bar = gtk_info_bar_new ();
	gtk_info_bar_set_message_type (GTK_INFO_BAR (self->info_bar), GTK_MESSAGE_INFO);
	self->info_label = gtk_label_new (NULL);
	gtk_label_set_line_wrap (GTK_LABEL (self->info_label), TRUE);
	gtk_label_set_xalign (GTK_LABEL (self->info_label), 0);
	content = gtk_info_bar_get_content_area (GTK_INFO_BAR (self->info_bar));
	gtk_container_add (GTK_CONTAINER (content), self->info_label);
	gtk_info_bar_add_button (GTK_INFO_BAR (self->info_bar), _("Open _Editable Copy"), GTK_RESPONSE_ACCEPT);
	g_signal_connect (self->info_bar, "response", G_CALLBACK (info_bar_response_cb), self);
	gtk_box_pack_start (GTK_BOX (self), self->info_bar, FALSE, FALSE, 0);

	/* viewport + scrollbars */
	hbox = gtk_grid_new ();
	self->vadj = g_object_ref_sink (gtk_adjustment_new (0, 0, 1, 1, 10, 10));
	self->hadj = g_object_ref_sink (gtk_adjustment_new (0, 0, 1, 10, 100, 100));
	self->area = gtk_drawing_area_new ();
	gtk_widget_set_can_focus (self->area, TRUE);
	gtk_widget_set_hexpand (self->area, TRUE);
	gtk_widget_set_vexpand (self->area, TRUE);
	gtk_widget_add_events (self->area, GDK_SCROLL_MASK | GDK_SMOOTH_SCROLL_MASK |
	                                   GDK_KEY_PRESS_MASK | GDK_BUTTON_PRESS_MASK |
	                                   GDK_BUTTON_RELEASE_MASK | GDK_BUTTON1_MOTION_MASK |
	                                   GDK_FOCUS_CHANGE_MASK);
	sc = gtk_widget_get_style_context (self->area);
	gtk_style_context_add_class (sc, GTK_STYLE_CLASS_VIEW);
	gtk_style_context_add_class (sc, "obsidianite-large-view");
	set_accessible_name (self->area, _("Large file content"));
	g_signal_connect (self->area, "draw", G_CALLBACK (area_draw_cb), self);
	g_signal_connect (self->area, "size-allocate", G_CALLBACK (area_size_allocate_cb), self);
	g_signal_connect (self->area, "scroll-event", G_CALLBACK (area_scroll_cb), self);
	g_signal_connect (self->area, "key-press-event", G_CALLBACK (area_key_press_cb), self);
	g_signal_connect (self->area, "button-press-event", G_CALLBACK (area_button_press_cb), self);
	g_signal_connect (self->area, "button-release-event", G_CALLBACK (area_button_release_cb), self);
	g_signal_connect (self->area, "motion-notify-event", G_CALLBACK (area_motion_cb), self);
	g_signal_connect (self->area, "realize", G_CALLBACK (area_realize_cb), self);
	g_signal_connect (self->area, "focus-in-event", G_CALLBACK (area_focus_cb), self);
	g_signal_connect (self->area, "focus-out-event", G_CALLBACK (area_focus_cb), self);
	g_signal_connect (self->area, "popup-menu", G_CALLBACK (area_popup_menu_cb), self);
	g_signal_connect (self->vadj, "value-changed", G_CALLBACK (vadj_value_changed_cb), self);
	g_signal_connect (self->hadj, "value-changed", G_CALLBACK (vadj_value_changed_cb), self);

	scrollbar = gtk_scrollbar_new (GTK_ORIENTATION_VERTICAL, self->vadj);
	set_accessible_name (scrollbar, _("Scroll position"));
	self->hscrollbar = gtk_scrollbar_new (GTK_ORIENTATION_HORIZONTAL, self->hadj);
	gtk_widget_set_no_show_all (self->hscrollbar, TRUE);
	set_accessible_name (self->hscrollbar, _("Horizontal scroll position"));
	gtk_grid_attach (GTK_GRID (hbox), self->area, 0, 0, 1, 1);
	gtk_grid_attach (GTK_GRID (hbox), scrollbar, 1, 0, 1, 1);
	gtk_grid_attach (GTK_GRID (hbox), self->hscrollbar, 0, 1, 1, 1);
	gtk_box_pack_start (GTK_BOX (self), hbox, TRUE, TRUE, 0);

	/* find / go-to-line bar */
	bar = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 6);
	g_object_set (bar, "margin", 6, NULL);
	self->find_entry = gtk_search_entry_new ();
	gtk_entry_set_placeholder_text (GTK_ENTRY (self->find_entry), _("Find (Ctrl+F)"));
	gtk_entry_set_width_chars (GTK_ENTRY (self->find_entry), 24);
	set_accessible_name (self->find_entry, _("Find text"));
	prev = gtk_button_new_from_icon_name ("go-up-symbolic", GTK_ICON_SIZE_BUTTON);
	next = gtk_button_new_from_icon_name ("go-down-symbolic", GTK_ICON_SIZE_BUTTON);
	gtk_widget_set_tooltip_text (prev, _("Find previous"));
	gtk_widget_set_tooltip_text (next, _("Find next"));
	set_accessible_name (prev, _("Find previous"));
	set_accessible_name (next, _("Find next"));
	self->case_check = gtk_check_button_new_with_mnemonic (_("_Match case"));
	self->status_label = gtk_label_new (NULL);
	gtk_label_set_ellipsize (GTK_LABEL (self->status_label), PANGO_ELLIPSIZE_END);
	gtk_label_set_xalign (GTK_LABEL (self->status_label), 0);
	line_label = gtk_label_new_with_mnemonic (_("_Line:"));
	self->line_entry = gtk_entry_new ();
	gtk_entry_set_width_chars (GTK_ENTRY (self->line_entry), 10);
	gtk_entry_set_placeholder_text (GTK_ENTRY (self->line_entry), _("Ctrl+I"));
	gtk_entry_set_input_purpose (GTK_ENTRY (self->line_entry), GTK_INPUT_PURPOSE_DIGITS);
	gtk_label_set_mnemonic_widget (GTK_LABEL (line_label), self->line_entry);
	set_accessible_name (self->line_entry, _("Go to line"));
	gtk_widget_set_tooltip_text (self->line_entry, _("Go to line (Ctrl+I)"));
	gtk_widget_set_tooltip_text (self->find_entry, _("Find text: Enter for the next match, Shift+Enter or Ctrl+Shift+G for the previous one"));

	g_signal_connect (self->find_entry, "activate", G_CALLBACK (find_activate_cb), self);
	g_signal_connect (self->find_entry, "search-changed", G_CALLBACK (find_changed_cb), self);
	g_signal_connect (self->find_entry, "key-press-event", G_CALLBACK (entry_key_press_cb), self);
	g_signal_connect (self->line_entry, "activate", G_CALLBACK (line_activate_cb), self);
	g_signal_connect (self->line_entry, "key-press-event", G_CALLBACK (entry_key_press_cb), self);
	g_signal_connect (prev, "clicked", G_CALLBACK (prev_clicked_cb), self);
	g_signal_connect (next, "clicked", G_CALLBACK (next_clicked_cb), self);

	gtk_box_pack_start (GTK_BOX (bar), self->find_entry, FALSE, FALSE, 0);
	gtk_box_pack_start (GTK_BOX (bar), prev, FALSE, FALSE, 0);
	gtk_box_pack_start (GTK_BOX (bar), next, FALSE, FALSE, 0);
	gtk_box_pack_start (GTK_BOX (bar), self->case_check, FALSE, FALSE, 0);
	gtk_box_pack_start (GTK_BOX (bar), self->status_label, TRUE, TRUE, 0);
	gtk_box_pack_end (GTK_BOX (bar), self->line_entry, FALSE, FALSE, 0);
	gtk_box_pack_end (GTK_BOX (bar), line_label, FALSE, FALSE, 0);
	/* 1.6.0: where the view is, and the size of the selection */
	self->pos_label = gtk_label_new (NULL);
	gtk_style_context_add_class (gtk_widget_get_style_context (self->pos_label), "dim-label");
	gtk_label_set_xalign (GTK_LABEL (self->pos_label), 1);
	gtk_box_pack_end (GTK_BOX (bar), self->pos_label, FALSE, FALSE, 6);
	gtk_style_context_add_class (gtk_widget_get_style_context (bar), "obsidianite-large-view-bar");
	gtk_box_pack_end (GTK_BOX (self), bar, FALSE, FALSE, 0);
	gtk_box_pack_end (GTK_BOX (self), gtk_separator_new (GTK_ORIENTATION_HORIZONTAL), FALSE, FALSE, 0);

	gtk_widget_show_all (GTK_WIDGET (self));
}

GtkWidget *
gedit_obs_large_view_new (const gchar  *path,
                          GError      **error)
{
	GeditObsLargeView *self;
	ObsSource *src;

	g_return_val_if_fail (path != NULL, NULL);

	src = obs_source_open (path, error);
	if (src == NULL)
	{
		return NULL;
	}

	self = g_object_new (GEDIT_TYPE_OBS_LARGE_VIEW, NULL);
	self->src = src;
	self->idx = obs_line_index_new (src);

	if (obs_source_get_size (src) >= WARN_SIZE)
	{
		gtk_info_bar_set_message_type (GTK_INFO_BAR (self->info_bar), GTK_MESSAGE_WARNING);
	}

	update_rows (self);
	update_info (self);

	self->worker = g_thread_new ("obs-line-index", index_worker, self);

	return GTK_WIDGET (self);
}

const gchar *
gedit_obs_large_view_get_path (GeditObsLargeView *self)
{
	return obs_source_get_path (self->src);
}

void
gedit_obs_large_view_set_font (GeditObsLargeView          *self,
                               const PangoFontDescription *font)
{
	g_return_if_fail (GEDIT_IS_OBS_LARGE_VIEW (self));

	g_clear_pointer (&self->font, pango_font_description_free);
	self->font = font != NULL ? pango_font_description_copy (font) : NULL;
	self->line_h = 0;
	cache_clear (self);
	update_page_size (self);
	gtk_widget_queue_draw (self->area);
}

gboolean gedit_obs_large_view_is_byte_mode (GeditObsLargeView *self) { return self->byte_mode; }
gboolean gedit_obs_large_view_is_index_complete (GeditObsLargeView *self) { return obs_line_index_is_complete (self->idx); }
guint64 gedit_obs_large_view_get_n_rows (GeditObsLargeView *self) { return self->n_rows; }
guint64 gedit_obs_large_view_get_first_row (GeditObsLargeView *self) { return (guint64) gtk_adjustment_get_value (self->vadj); }
gint64 gedit_obs_large_view_get_last_draw_us (GeditObsLargeView *self) { return self->last_draw_us; }
gint64 gedit_obs_large_view_get_first_paint_us (GeditObsLargeView *self) { return self->first_paint_us; }
