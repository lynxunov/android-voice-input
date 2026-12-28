/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Editor benchmark (1.5.0, D-PERF-7): one JSON line per file.
 *   editor-bench FILE [EDITS]
 * Markdown files get the live preview (as GeditView draws it); other files
 * the language GtkSourceView guesses. Measures, in milliseconds:
 *   load      set_text + language
 *   render    window shown → first preview refresh done (Markdown; the
 *             main thread is busy until then)
 *   first     window shown → first frame drawn (and, for Markdown, the
 *             first preview refresh done)
 *   edit_*    preview refresh after a one-line edit in the middle (Markdown)
 *   scroll_*  synchronous redraw after each page-down step (40 steps)
 *   type_*    typing (Markdown): 25 keys 120 ms apart; the longest stall of
 *             the main loop (a 4 ms ticker), and the time from the last key
 *             to the refreshed preview
 *   rss_mb    peak RSS
 */

/* synchronous redraws for timing */
#define GDK_DISABLE_DEPRECATION_WARNINGS
#include <gtk/gtk.h>
#include <gtksourceview/gtksource.h>
#include <handy.h>
#include <fontconfig/fontconfig.h>
#include <string.h>
#include <stdlib.h>
#include "gedit-obs-md-live.h"
#include "gedit-obs-settings.h"

#define TEST_TYPE_VIEW (test_view_get_type ())
G_DECLARE_FINAL_TYPE (TestView, test_view, TEST, VIEW, GtkSourceView)
struct _TestView { GtkSourceView parent_instance; };
G_DEFINE_TYPE (TestView, test_view, GTK_SOURCE_TYPE_VIEW)

static guint renders;

static void
test_view_draw_layer (GtkTextView *tv, GtkTextViewLayer layer, cairo_t *cr)
{
	GeditObsMdLive *live;

	GTK_TEXT_VIEW_CLASS (test_view_parent_class)->draw_layer (tv, layer, cr);
	live = gedit_obs_md_live_get_for_view (tv);
	if (live != NULL)
	{
		gedit_obs_md_live_draw_layer (live, layer, cr);
	}
}

static void test_view_class_init (TestViewClass *k) { GTK_TEXT_VIEW_CLASS (k)->draw_layer = test_view_draw_layer; }
static void test_view_init (TestView *v) { }
static gint64 first_render_us;
static void rendered_cb (GeditObsMdLive *l, gpointer d) { if (renders++ == 0) first_render_us = g_get_monotonic_time (); }

static void
drain (void)
{
	while (gtk_events_pending ())
	{
		gtk_main_iteration_do (FALSE);
	}
}

static gdouble
ms_since (gint64 t0)
{
	return (g_get_monotonic_time () - t0) / 1000.0;
}

static int
cmp_d (const void *a, const void *b)
{
	gdouble x = *(const gdouble *) a, y = *(const gdouble *) b;
	return x < y ? -1 : x > y;
}

static void
stats (gdouble *v, guint n, gdouble *p50, gdouble *p95, gdouble *max)
{
	qsort (v, n, sizeof (gdouble), cmp_d);
	*p50 = v[n / 2];
	*p95 = v[MIN (n - 1, (n * 95) / 100)];
	*max = v[n - 1];
}

typedef struct
{
	GtkTextBuffer *buf;
	guint keys;
	gint64 prev;
	gdouble *gaps;
	guint n;
	gboolean done;
} TypeState;

static gboolean
tick_cb (gpointer p)
{
	TypeState *ts = p;
	gint64 now = g_get_monotonic_time ();

	if (ts->done)
	{
		return G_SOURCE_REMOVE;
	}
	if (ts->n < 4096)
	{
		ts->gaps[ts->n++] = (now - ts->prev) / 1000.0;
	}
	ts->prev = now;
	return G_SOURCE_CONTINUE;
}

static gboolean
key_cb (gpointer p)
{
	TypeState *ts = p;
	GtkTextIter it;

	gtk_text_buffer_get_iter_at_line (ts->buf, &it, gtk_text_buffer_get_line_count (ts->buf) / 2);
	gtk_text_buffer_insert (ts->buf, &it, "x", 1);
	return ++ts->keys < 25 ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

static glong
rss_hwm_kb (void)
{
	gchar *s = NULL;
	glong kb = 0;

	if (g_file_get_contents ("/proc/self/status", &s, NULL, NULL))
	{
		const gchar *p = strstr (s, "VmHWM:");
		if (p != NULL)
		{
			kb = (glong) g_ascii_strtoll (p + 6, NULL, 10);
		}
	}
	g_free (s);
	return kb;
}

int
main (int argc, char **argv)
{
	GtkWidget *win, *sw;
	GtkSourceView *view;
	GtkSourceBuffer *sbuf;
	GtkTextBuffer *buf;
	GeditObsMdLive *live = NULL;
	GtkSourceLanguage *lang;
	GtkAdjustment *vadj;
	gchar *text = NULL, *ctype;
	gsize len;
	gint64 t0;
	gdouble load_ms, first_ms, render_ms;
	gdouble ed[64], sc[64];
	guint n_ed = 0, n_sc = 0, edits, i;
	gboolean md;
	gdouble a, b, c, d2, e, f;
	gdouble type_p50 = 0, type_p95 = 0, type_max = 0, type_latency = 0;
	gboolean have_type = FALSE;

	gedit_obs_md_live_tune_memory ();   /* as ledit's main() */

	if (argc < 2)
	{
		g_printerr ("usage: editor-bench FILE [EDITS]\n");
		return 2;
	}
	edits = argc > 2 ? (guint) g_ascii_strtoull (argv[2], NULL, 10) : 20;
	edits = MIN (edits, 64);
	if (g_getenv ("GEDIT_OBSIDIANITE_FONTS_DIR") != NULL)
	{
		FcConfigAppFontAddDir (NULL, (const FcChar8 *) g_getenv ("GEDIT_OBSIDIANITE_FONTS_DIR"));
	}
	gtk_init (&argc, &argv);
	hdy_init ();
	{
		GSettings *s = g_settings_new (GEDIT_OBS_SCHEMA);
		g_settings_set_boolean (s, GEDIT_OBS_KEY_MARKDOWN_SOURCE_MODE, FALSE);
		g_object_unref (s);
	}
	if (!g_file_get_contents (argv[1], &text, &len, NULL))
	{
		return 2;
	}
	ctype = g_content_type_guess (argv[1], (const guchar *) text, MIN (len, 4096), NULL);
	lang = gtk_source_language_manager_guess_language (gtk_source_language_manager_get_default (), argv[1], ctype);
	md = lang != NULL && g_str_equal (gtk_source_language_get_id (lang), "markdown");

	sbuf = gtk_source_buffer_new (NULL);
	buf = GTK_TEXT_BUFFER (sbuf);
	t0 = g_get_monotonic_time ();
	gtk_text_buffer_set_text (buf, text, (gint) len);
	{
		GtkTextIter it;
		gtk_text_buffer_get_start_iter (buf, &it);
		gtk_text_buffer_place_cursor (buf, &it);
	}
	gtk_source_buffer_set_language (sbuf, lang);
	load_ms = ms_since (t0);

	view = GTK_SOURCE_VIEW (g_object_new (TEST_TYPE_VIEW, "buffer", sbuf, NULL));
	gtk_source_view_set_show_line_numbers (view, TRUE);
	gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (view), GTK_WRAP_WORD);
	win = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	gtk_window_set_default_size (GTK_WINDOW (win), 1000, 760);
	sw = gtk_scrolled_window_new (NULL, NULL);
	gtk_container_add (GTK_CONTAINER (sw), GTK_WIDGET (view));
	gtk_container_add (GTK_CONTAINER (win), sw);

	t0 = g_get_monotonic_time ();
	if (md)
	{
		live = gedit_obs_md_live_new (view);
		g_signal_connect (live, "rendered", G_CALLBACK (rendered_cb), NULL);
	}
	gtk_widget_show_all (win);
	drain ();
	if (md)
	{
		gint64 end = g_get_monotonic_time () + 60 * G_USEC_PER_SEC;
		while (renders == 0 && g_get_monotonic_time () < end)
		{
			gtk_main_iteration_do (TRUE);
		}
	}
	gdk_window_process_updates (gtk_widget_get_window (win), TRUE);
	drain ();
	first_ms = ms_since (t0);
	render_ms = first_render_us > 0 ? (first_render_us - t0) / 1000.0 : 0;

	/* edits in the middle, refresh measured synchronously */
	if (md && gedit_obs_md_live_is_shown (live))
	{
		gint lines = gtk_text_buffer_get_line_count (buf);
		for (i = 0; i < edits; i++)
		{
			GtkTextIter it;
			gtk_text_buffer_get_iter_at_line (buf, &it, lines / 2 + (gint) i * 3);
			gtk_text_buffer_insert (buf, &it, "Some **new** text\n\n", -1);
			t0 = g_get_monotonic_time ();
			gedit_obs_md_live_refresh_now (live);
			ed[n_ed++] = ms_since (t0);
			drain ();
		}
	}

	/* typing: keys from a timer, stalls measured by a ticker (any file;
	 * the latency to the refreshed preview for Markdown) */
	{
		TypeState ts = { buf, 0, 0, g_new0 (gdouble, 4096), 0 };
		guint r0;
		gint64 last_key;

		ts.prev = g_get_monotonic_time ();
		g_timeout_add (4, tick_cb, &ts);
		g_timeout_add (120, key_cb, &ts);
		while (ts.keys < 25)
		{
			gtk_main_iteration_do (TRUE);
		}
		last_key = g_get_monotonic_time ();
		r0 = renders;
		while (md && renders == r0 && g_get_monotonic_time () - last_key < 20 * G_USEC_PER_SEC)
		{
			gtk_main_iteration_do (TRUE);
		}
		type_latency = md ? ms_since (last_key) : 0;
		ts.done = TRUE;
		drain ();
		if (ts.n > 0)
		{
			stats (ts.gaps, ts.n, &type_p50, &type_p95, &type_max);
		}
		g_free (ts.gaps);
		have_type = TRUE;
	}

	/* scroll: page steps from the top, each redrawn synchronously */
	vadj = gtk_scrollable_get_vadjustment (GTK_SCROLLABLE (view));
	for (i = 0; i < 40; i++)
	{
		gdouble v = gtk_adjustment_get_value (vadj) + gtk_adjustment_get_page_size (vadj) * 0.9;
		t0 = g_get_monotonic_time ();
		gtk_adjustment_set_value (vadj, MIN (v, gtk_adjustment_get_upper (vadj) - gtk_adjustment_get_page_size (vadj)));
		gdk_window_process_updates (gtk_widget_get_window (win), TRUE);
		sc[n_sc++] = ms_since (t0);
		drain ();
	}

	g_print ("{\"file\":\"%s\",\"bytes\":%zu,\"lang\":\"%s\",\"preview\":%s,\"load_ms\":%.1f,\"render_ms\":%.1f,\"first_ms\":%.1f",
	         g_path_get_basename (argv[1]), len, lang != NULL ? gtk_source_language_get_id (lang) : "none",
	         live != NULL && gedit_obs_md_live_is_shown (live) ? "true" : "false", load_ms, render_ms, first_ms);
	if (n_ed > 0)
	{
		stats (ed, n_ed, &a, &b, &c);
		g_print (",\"edit_p50\":%.1f,\"edit_p95\":%.1f,\"edit_max\":%.1f", a, b, c);
	}
	if (have_type)
	{
		g_print (",\"type_stall_p95\":%.1f,\"type_stall_max\":%.1f,\"type_latency\":%.1f",
		         type_p95, type_max, type_latency);
	}
	stats (sc, n_sc, &d2, &e, &f);
	g_print (",\"scroll_p50\":%.2f,\"scroll_p95\":%.2f,\"scroll_max\":%.2f,\"rss_mb\":%.1f}\n",
	         d2, e, f, rss_hwm_kb () / 1024.0);
	g_free (text);
	g_free (ctype);
	return 0;
}
