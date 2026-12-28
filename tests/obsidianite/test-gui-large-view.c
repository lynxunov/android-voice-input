/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Large-document view: behaviour checks, and the T-PERF probe.
 *
 *   test-gui-large-view                 behaviour checks on generated files
 *   test-gui-large-view --perf FILE     prints one JSON line of measurements:
 *     first_paint_ms, rss_first_paint_kib, rss_indexed_kib, index_s,
 *     key_p50/p99_ms (key event → handled + synchronous redraw),
 *     frame_p50/p95_ms (draw time per scroll step), end_to_end_p99_ms
 *     (key event → next frame drawn by GTK, includes frame-clock pacing).
 */

#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <gtksourceview/gtksource.h>
#include "gedit-obs-large-view.h"
#include "obs-large-core.h"

static gint fails = 0;

#define CHECK(cond, ...) G_STMT_START { if (!(cond)) { g_printerr ("FAIL: " __VA_ARGS__); g_printerr ("\n"); fails++; } } G_STMT_END

static void
pump (void)
{
	while (gtk_events_pending ())
	{
		gtk_main_iteration_do (FALSE);
	}
}

static glong
status_kib (const gchar *key)
{
	gchar *status = NULL;
	glong v = -1;

	if (g_file_get_contents ("/proc/self/status", &status, NULL, NULL))
	{
		const gchar *p = strstr (status, key);
		if (p != NULL)
		{
			v = strtol (p + strlen (key), NULL, 10);
		}
	}
	g_free (status);
	return v;
}

static GtkWidget *
open_in_window (const gchar *path,
                GtkWidget  **win_out)
{
	GError *error = NULL;
	GtkWidget *win = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	GtkWidget *view = gedit_obs_large_view_new (path, &error);

	g_assert_no_error (error);
	gtk_window_set_default_size (GTK_WINDOW (win), 1200, 800);
	gtk_container_add (GTK_CONTAINER (win), view);
	gtk_widget_show_all (win);
	*win_out = win;
	return view;
}

static guint n_draws = 0;

/* Emission hook: runs for every "draw" emission, even when a handler stops
 * the emission (the view's own draw handler returns TRUE). */
static gboolean
count_draw_hook (GSignalInvocationHint *ihint,
                 guint                  n_params,
                 const GValue          *params,
                 gpointer               data)
{
	if (g_value_get_object (&params[0]) == data)
	{
		n_draws++;
	}
	return TRUE;
}

static gint
cmp_i64 (gconstpointer a, gconstpointer b)
{
	gint64 x = *(const gint64 *) a;
	gint64 y = *(const gint64 *) b;
	return x < y ? -1 : x > y;
}

static gdouble
pct (GArray *a, gdouble p)
{
	guint i;

	g_array_sort (a, cmp_i64);
	i = (guint) MIN ((gdouble) a->len - 1, p * a->len);
	return g_array_index (a, gint64, i) / 1000.0;
}

static GtkWidget *
find_area (GtkWidget *w)
{
	GList *children;
	GList *l;
	GtkWidget *found = NULL;

	if (GTK_IS_DRAWING_AREA (w))
	{
		return w;
	}
	if (!GTK_IS_CONTAINER (w))
	{
		return NULL;
	}
	children = gtk_container_get_children (GTK_CONTAINER (w));
	for (l = children; l != NULL && found == NULL; l = l->next)
	{
		found = find_area (l->data);
	}
	g_list_free (children);
	return found;
}

static int
perf (const gchar *path)
{
	GtkWidget *win;
	GtkWidget *view;
	GtkWidget *area;
	gint64 t0 = g_get_monotonic_time ();
	gint64 t_index;
	glong rss_fp;
	glong rss_idx;
	GArray *keys = g_array_new (FALSE, FALSE, sizeof (gint64));
	GArray *frames = g_array_new (FALSE, FALSE, sizeof (gint64));
	GArray *e2e = g_array_new (FALSE, FALSE, sizeof (gint64));
	cairo_surface_t *surf;
	gint i;
	GStatBuf st;
	gint64 file_size = g_stat (path, &st) == 0 ? (gint64) st.st_size : -1;

	g_random_set_seed (20261212);
	view = open_in_window (path, &win);
	area = find_area (view);

	while (gedit_obs_large_view_get_first_paint_us (GEDIT_OBS_LARGE_VIEW (view)) < 0 &&
	       g_get_monotonic_time () - t0 < 30 * G_USEC_PER_SEC)
	{
		gtk_main_iteration_do (FALSE);
	}
	rss_fp = status_kib ("VmRSS:");

	gedit_obs_large_view_wait_index (GEDIT_OBS_LARGE_VIEW (view));
	t_index = g_get_monotonic_time () - t0;
	pump ();
	rss_idx = status_kib ("VmRSS:");

	surf = cairo_image_surface_create (CAIRO_FORMAT_ARGB32,
	                                   gtk_widget_get_allocated_width (area),
	                                   gtk_widget_get_allocated_height (area));

	/* Key handling + synchronous redraw, 300 steps through the file. */
	for (i = 0; i < 300; i++)
	{
		GdkEvent *ev = gdk_event_new (GDK_KEY_PRESS);
		gint64 k0;
		gint64 k1;
		cairo_t *cr;

		ev->key.window = g_object_ref (gtk_widget_get_window (area));
		ev->key.keyval = (i % 10 == 9) ? GDK_KEY_Page_Down : GDK_KEY_Down;
		ev->key.send_event = TRUE;
		gtk_widget_grab_focus (area);

		k0 = g_get_monotonic_time ();
		gtk_widget_event (area, ev);
		cr = cairo_create (surf);
		gtk_widget_draw (area, cr);
		cairo_destroy (cr);
		k1 = g_get_monotonic_time ();
		gdk_event_free (ev);

		{
			gint64 d = k1 - k0;
			gint64 f = gedit_obs_large_view_get_last_draw_us (GEDIT_OBS_LARGE_VIEW (view));
			g_array_append_val (keys, d);
			g_array_append_val (frames, f);
		}
	}

	/* Random jumps (scrollbar drags) */
	for (i = 0; i < 100; i++)
	{
		cairo_t *cr = cairo_create (surf);
		guint64 rows = gedit_obs_large_view_get_n_rows (GEDIT_OBS_LARGE_VIEW (view));
		gint64 f;

		gedit_obs_large_view_scroll_rows (GEDIT_OBS_LARGE_VIEW (view),
		                                  (gdouble) ((guint64) g_random_int () % MAX (rows, (guint64) 1)) -
		                                  (gdouble) gedit_obs_large_view_get_first_row (GEDIT_OBS_LARGE_VIEW (view)));
		gtk_widget_draw (area, cr);
		cairo_destroy (cr);
		f = gedit_obs_large_view_get_last_draw_us (GEDIT_OBS_LARGE_VIEW (view));
		g_array_append_val (frames, f);
	}

	/* End to end through the GTK frame clock: key event → next draw of the
	 * area (counted by a "draw" handler). */
	g_signal_add_emission_hook (g_signal_lookup ("draw", GTK_TYPE_WIDGET), 0,
	                            count_draw_hook, area, NULL);
	for (i = 0; i < 60; i++)
	{
		GdkEvent *ev = gdk_event_new (GDK_KEY_PRESS);
		guint before = n_draws;
		gint64 k0 = g_get_monotonic_time ();
		gint64 d;

		ev->key.window = g_object_ref (gtk_widget_get_window (area));
		ev->key.keyval = GDK_KEY_Down;
		ev->key.send_event = TRUE;
		gtk_widget_event (area, ev);
		gdk_event_free (ev);
		gtk_widget_queue_draw (area);
		/* wait for GTK to draw */
		g_object_set_data (G_OBJECT (area), "drawn", NULL);
		while (g_get_monotonic_time () - k0 < 500000)
		{
			gtk_main_iteration_do (FALSE);
			if (n_draws != before)
			{
				break;
			}
		}
		d = g_get_monotonic_time () - k0;
		g_array_append_val (e2e, d);
		(void) before;
	}

	/* windowed highlighting (1.5.0): files of a known language, classic
	 * scheme, 20 page jumps */
	{
		gchar *base = g_path_get_basename (path);
		GtkSourceLanguage *lang = gtk_source_language_manager_guess_language (
			gtk_source_language_manager_get_default (), base, NULL);
		GtkSourceStyleScheme *scheme = gtk_source_style_scheme_manager_get_scheme (
			gtk_source_style_scheme_manager_get_default (), "classic");

		if (lang != NULL && scheme != NULL && !gedit_obs_large_view_is_byte_mode (GEDIT_OBS_LARGE_VIEW (view)))
		{
			gint j;
			gdouble worst = 0;
			gdouble sum = 0;
			guint64 rows = gedit_obs_large_view_get_n_rows (GEDIT_OBS_LARGE_VIEW (view));

			gedit_obs_large_view_set_highlight (GEDIT_OBS_LARGE_VIEW (view), lang, scheme);
			pump ();
			/* 1.6.0: a jump is measured from the jump on (no event
			 * processing in between, so the idle highlighter cannot run
			 * first), and page-down scrolling separately */
			for (j = 0; j < 20; j++)
			{
				gint64 h0;
				gdouble d;

				h0 = g_get_monotonic_time ();
				gedit_obs_large_view_goto_line (GEDIT_OBS_LARGE_VIEW (view), rows / 21 * (guint64) (j + 1));
				gedit_obs_large_view_highlight_now (GEDIT_OBS_LARGE_VIEW (view));
				d = (g_get_monotonic_time () - h0) / 1000.0;
				worst = MAX (worst, d);
				sum += d;
				if (g_getenv ("LV_PERF_VERBOSE") != NULL)
				{
					g_print ("  jump %d: %.1f ms\n", j, d);
				}
				pump ();
			}
			{
				gdouble sworst = 0;
				gdouble ssum = 0;
				gint page = gtk_widget_get_allocated_height (view) / 18;

				gedit_obs_large_view_goto_line (GEDIT_OBS_LARGE_VIEW (view), rows / 3);
				gedit_obs_large_view_highlight_now (GEDIT_OBS_LARGE_VIEW (view));
				pump ();
				for (j = 0; j < 60; j++)
				{
					gint64 h0 = g_get_monotonic_time ();
					gdouble d;

					gedit_obs_large_view_scroll_rows (GEDIT_OBS_LARGE_VIEW (view), MAX (page, 10));
					gedit_obs_large_view_highlight_now (GEDIT_OBS_LARGE_VIEW (view));
					d = (g_get_monotonic_time () - h0) / 1000.0;
					sworst = MAX (sworst, d);
					ssum += d;
					pump ();
				}
				g_print ("highlight-scroll %s: mean %.2f ms, max %.2f ms per page down\n", base, ssum / 60, sworst);
			}
			g_print ("highlight %s: mean %.1f ms, max %.1f ms per screen\n", base, sum / 20, worst);
		}
		else
		{
			g_print ("highlight %s: not measured (language %s)\n", base,
			            lang != NULL ? gtk_source_language_get_id (lang) : "none");
		}
		g_free (base);
	}

	g_print ("{\"file\":\"%s\",\"size\":%" G_GUINT64_FORMAT ",\"rows\":%" G_GUINT64_FORMAT ",\"byte_mode\":%s,"
	         "\"first_paint_ms\":%.1f,\"rss_first_paint_kib\":%ld,\"index_s\":%.3f,\"rss_indexed_kib\":%ld,"
	         "\"key_p50_ms\":%.2f,\"key_p99_ms\":%.2f,\"frame_p50_ms\":%.2f,\"frame_p95_ms\":%.2f,"
	         "\"end_to_end_p50_ms\":%.2f,\"end_to_end_p99_ms\":%.2f,\"rss_peak_kib\":%ld}\n",
	         path, (guint64) file_size, gedit_obs_large_view_get_n_rows (GEDIT_OBS_LARGE_VIEW (view)),
	         gedit_obs_large_view_is_byte_mode (GEDIT_OBS_LARGE_VIEW (view)) ? "true" : "false",
	         gedit_obs_large_view_get_first_paint_us (GEDIT_OBS_LARGE_VIEW (view)) / 1000.0,
	         rss_fp, t_index / 1e6, rss_idx,
	         pct (keys, 0.50), pct (keys, 0.99), pct (frames, 0.50), pct (frames, 0.95),
	         pct (e2e, 0.50), pct (e2e, 0.99), status_kib ("VmHWM:"));

	cairo_surface_destroy (surf);
	gtk_widget_destroy (win);
	g_array_unref (keys);
	g_array_unref (frames);
	g_array_unref (e2e);
	return 0;
}

static gchar *
make_file (const gchar *dir, const gchar *name, const gchar *data, gsize len)
{
	gchar *p = g_build_filename (dir, name, NULL);
	g_assert_true (g_file_set_contents (p, data, (gssize) len, NULL));
	return p;
}

/* ---- 1.6.0: selection and clipboard ---- */

static void
find_area_cb (GtkWidget *w, gpointer data)
{
	GtkWidget **out = data;

	if (*out != NULL)
	{
		return;
	}
	if (GTK_IS_DRAWING_AREA (w))
	{
		*out = w;
	}
	else if (GTK_IS_CONTAINER (w))
	{
		gtk_container_forall (GTK_CONTAINER (w), find_area_cb, data);
	}
}

static GtkWidget *
view_area (GtkWidget *view)
{
	GtkWidget *area = NULL;

	gtk_container_forall (GTK_CONTAINER (view), find_area_cb, &area);
	return area;
}

static void
send_button (GtkWidget *area, GdkEventType type, guint button, gdouble x, gdouble y, guint state)
{
	GdkEvent *ev = gdk_event_new (type);

	ev->button.window = g_object_ref (gtk_widget_get_window (area));
	ev->button.send_event = TRUE;
	ev->button.time = GDK_CURRENT_TIME;
	ev->button.x = x;
	ev->button.y = y;
	ev->button.button = button;
	ev->button.state = state;
	gdk_event_set_device (ev, gdk_seat_get_pointer (gdk_display_get_default_seat (gtk_widget_get_display (area))));
	gtk_widget_event (area, ev);
	gdk_event_free (ev);
}

static void
send_motion (GtkWidget *area, gdouble x, gdouble y)
{
	GdkEvent *ev = gdk_event_new (GDK_MOTION_NOTIFY);

	ev->motion.window = g_object_ref (gtk_widget_get_window (area));
	ev->motion.send_event = TRUE;
	ev->motion.x = x;
	ev->motion.y = y;
	ev->motion.state = GDK_BUTTON1_MASK;
	gdk_event_set_device (ev, gdk_seat_get_pointer (gdk_display_get_default_seat (gtk_widget_get_display (area))));
	gtk_widget_event (area, ev);
	gdk_event_free (ev);
}

static void
send_key (GtkWidget *area, guint keyval, guint state)
{
	GdkEvent *ev = gdk_event_new (GDK_KEY_PRESS);

	ev->key.window = g_object_ref (gtk_widget_get_window (area));
	ev->key.send_event = TRUE;
	ev->key.keyval = keyval;
	ev->key.state = state;
	gdk_event_set_device (ev, gdk_seat_get_keyboard (gdk_display_get_default_seat (gtk_widget_get_display (area))));
	gtk_widget_event (area, ev);
	gdk_event_free (ev);
}

/* copies the selection and waits for the clipboard */
static gchar *
copy_and_read (GtkWidget *view)
{
	GtkClipboard *cb = gtk_clipboard_get (GDK_SELECTION_CLIPBOARD);
	gint64 end = g_get_monotonic_time () + 5 * G_USEC_PER_SEC;
	gchar *text = NULL;

	gtk_clipboard_set_text (cb, "\x01sentinel", -1);
	pump ();
	gedit_obs_large_view_copy (GEDIT_OBS_LARGE_VIEW (view));
	while (g_get_monotonic_time () < end)
	{
		gtk_main_iteration_do (FALSE);
		g_free (text);
		text = gtk_clipboard_wait_for_text (cb);
		if (text != NULL && g_strcmp0 (text, "\x01sentinel") != 0)
		{
			return text;
		}
		g_usleep (2000);
	}
	g_free (text);
	return NULL;
}

static void
selection_tests (const gchar *dir)
{
	GString *s = g_string_new (NULL);
	gchar *path;
	GtkWidget *win;
	GtkWidget *view;
	GtkWidget *area;
	GeditObsLargeView *lv;
	guint64 a;
	guint64 b;
	gchar *text;
	guint i;

	for (i = 0; i < 5000; i++)
	{
		g_string_append_printf (s, "line %04u: the quick brown fox\n", i);
	}
	path = make_file (dir, "sel.txt", s->str, s->len);
	view = open_in_window (path, &win);
	lv = GEDIT_OBS_LARGE_VIEW (view);
	gedit_obs_large_view_wait_index (lv);
	pump ();
	area = view_area (view);
	CHECK (area != NULL, "drawing area found");
	gtk_widget_grab_focus (area);
	pump ();
	/* 31 bytes per line */
	CHECK (gedit_obs_large_view_select_range (lv, 31 * 5 + 5, 31 * 7 + 9), "select range");
	text = copy_and_read (view);
	CHECK (g_strcmp0 (text, "0005: the quick brown fox\nline 0006: the quick brown fox\nline 0007") == 0, "copy range: %s", text);
	g_free (text);

	/* clicks: rows are line_h high; x = 1 is in the gutter (index 0) */
	gedit_obs_large_view_goto_line (lv, 0);
	pump ();
	send_button (area, GDK_BUTTON_PRESS, 1, 1, 2, 0);
	send_button (area, GDK_2BUTTON_PRESS, 1, 1, 2, 0);
	send_button (area, GDK_BUTTON_RELEASE, 1, 1, 2, 0);
	pump ();
	CHECK (gedit_obs_large_view_get_selection (lv, &a, &b) && a == 0 && b == 4,
	       "double click selects the word: %" G_GUINT64_FORMAT "-%" G_GUINT64_FORMAT, a, b);
	send_button (area, GDK_BUTTON_PRESS, 1, 1, 2, 0);
	send_button (area, GDK_2BUTTON_PRESS, 1, 1, 2, 0);
	send_button (area, GDK_3BUTTON_PRESS, 1, 1, 2, 0);
	send_button (area, GDK_BUTTON_RELEASE, 1, 1, 2, 0);
	pump ();
	CHECK (gedit_obs_large_view_get_selection (lv, &a, &b) && a == 0 && b == 31,
	       "triple click selects the row: %" G_GUINT64_FORMAT "-%" G_GUINT64_FORMAT, a, b);
	/* drag from row 0 (x in the gutter) to far right of row 2 */
	send_button (area, GDK_BUTTON_PRESS, 1, 1, 2, 0);
	{
		gint row_h = 0;
		gint k;

		/* find the row height: the first y where the row under the
		 * pointer changes */
		for (k = 2; k < 200 && row_h == 0; k++)
		{
			send_motion (area, 1, k);
			if (gedit_obs_large_view_get_selection (lv, &a, &b) && b == 31)
			{
				row_h = k;
			}
		}
		CHECK (row_h > 4, "row height found: %d", row_h);
		send_motion (area, 3000, row_h * 2 + row_h / 2);
		send_button (area, GDK_BUTTON_RELEASE, 1, 3000, row_h * 2 + row_h / 2, 0);
		pump ();
		CHECK (gedit_obs_large_view_get_selection (lv, &a, &b) && a == 0 && b == 31 * 3 - 1,
		       "drag to the end of row 2: %" G_GUINT64_FORMAT "-%" G_GUINT64_FORMAT, a, b);
		/* Shift+Down: one row more, same column */
		send_key (area, GDK_KEY_Down, GDK_SHIFT_MASK);
		CHECK (gedit_obs_large_view_get_selection (lv, &a, &b) && a == 0 && b == 31 * 4 - 1,
		       "shift+down: %" G_GUINT64_FORMAT "-%" G_GUINT64_FORMAT, a, b);
		/* a right click opens the context menu (and keeps the selection) */
		send_button (area, GDK_BUTTON_PRESS, 3, 10, 2, 0);
		pump ();
		{
			GList *menus = gtk_menu_get_for_attach_widget (area);

			CHECK (menus != NULL && gtk_widget_get_visible (menus->data), "context menu shown");
			if (menus != NULL)
			{
				gtk_menu_popdown (GTK_MENU (menus->data));
			}
		}
		pump ();
		CHECK (gedit_obs_large_view_get_selection (lv, &a, &b) && b == 31 * 4 - 1, "selection kept by the menu");
	}
	gtk_widget_grab_focus (area);
	send_key (area, GDK_KEY_Escape, 0);
	CHECK (!gedit_obs_large_view_get_selection (lv, &a, &b), "escape clears the selection");
	send_key (area, GDK_KEY_a, GDK_CONTROL_MASK);
	CHECK (gedit_obs_large_view_get_selection (lv, &a, &b) && a == 0 && b == s->len, "ctrl+a");
	text = copy_and_read (view);
	CHECK (text != NULL && strlen (text) == s->len && memcmp (text, s->str, s->len) == 0, "copy all");
	g_free (text);
	/* search selects the match */
	gtk_widget_destroy (win);
	g_free (path);

	/* UTF-16LE with BOM: copied as UTF-8, BOM left out */
	{
		const gchar utf16[] = "\xFF\xFE" "a\0b\0\r\0\n\0" "c\0\xE9\0\r\0\n\0";

		path = make_file (dir, "u16sel.txt", utf16, sizeof utf16 - 1);
		view = open_in_window (path, &win);
		lv = GEDIT_OBS_LARGE_VIEW (view);
		gedit_obs_large_view_wait_index (lv);
		pump ();
		gedit_obs_large_view_select_all (lv);
		text = copy_and_read (view);
		/* GTK may hand clipboard text back with LF line ends */
		if (text != NULL)
		{
			gchar **parts = g_strsplit (text, "\r", -1);

			g_free (text);
			text = g_strjoinv ("", parts);
			g_strfreev (parts);
		}
		CHECK (g_strcmp0 (text, "ab\nc\xC3\xA9\n") == 0, "utf-16 copy: %s", text);
		g_free (text);
		gtk_widget_destroy (win);
		g_free (path);
	}
	g_string_free (s, TRUE);
}

static void
behaviour (void)
{
	gchar *dir = g_dir_make_tmp ("obs-lv-XXXXXX", NULL);
	GString *s = g_string_new (NULL);
	gchar *path;
	GtkWidget *win;
	GtkWidget *view;
	gchar *row;
	guint i;
	guint n_lines = 400000;

	/* 1. Line mode: content of rows, count, goto line */
	for (i = 0; i < n_lines; i++)
	{
		g_string_append_printf (s, "line %u: the quick brown fox\n", i);
	}
	g_string_append (s, "last line without newline");
	path = make_file (dir, "lines.txt", s->str, s->len);
	view = open_in_window (path, &win);
	gedit_obs_large_view_wait_index (GEDIT_OBS_LARGE_VIEW (view));
	pump ();
	CHECK (!gedit_obs_large_view_is_byte_mode (GEDIT_OBS_LARGE_VIEW (view)), "line mode");
	CHECK (gedit_obs_large_view_get_n_rows (GEDIT_OBS_LARGE_VIEW (view)) == n_lines + 1,
	       "rows %" G_GUINT64_FORMAT, gedit_obs_large_view_get_n_rows (GEDIT_OBS_LARGE_VIEW (view)));
	row = gedit_obs_large_view_get_row_text (GEDIT_OBS_LARGE_VIEW (view), 123456);
	CHECK (g_strcmp0 (row, "line 123456: the quick brown fox") == 0, "row text: %s", row);
	g_free (row);
	row = gedit_obs_large_view_get_row_text (GEDIT_OBS_LARGE_VIEW (view), n_lines);
	CHECK (g_strcmp0 (row, "last line without newline") == 0, "last row: %s", row);
	g_free (row);
	CHECK (gedit_obs_large_view_goto_line (GEDIT_OBS_LARGE_VIEW (view), 300000), "goto line");
	CHECK (gedit_obs_large_view_get_first_row (GEDIT_OBS_LARGE_VIEW (view)) == 300000, "first row after goto");
	CHECK (!gedit_obs_large_view_goto_line (GEDIT_OBS_LARGE_VIEW (view), n_lines + 10), "goto beyond end fails");
	/* 1.3.0: small pixel steps (touchpad) add up instead of being lost */
	{
		gint k;

		for (k = 0; k < 8; k++)
		{
			gedit_obs_large_view_scroll_rows (GEDIT_OBS_LARGE_VIEW (view), 0.25);
			pump ();
		}
		CHECK (gedit_obs_large_view_get_first_row (GEDIT_OBS_LARGE_VIEW (view)) == 300002,
		       "fractional scrolling: first row %" G_GUINT64_FORMAT,
		       gedit_obs_large_view_get_first_row (GEDIT_OBS_LARGE_VIEW (view)));
	}
	gtk_widget_destroy (win);
	g_free (path);

	/* 2. Byte mode for a pathological single line */
	g_string_truncate (s, 0);
	for (i = 0; i < 3u << 20; i++)
	{
		g_string_append_c (s, (gchar) ('a' + i % 26));
	}
	path = make_file (dir, "oneline.txt", s->str, s->len);
	view = open_in_window (path, &win);
	gedit_obs_large_view_wait_index (GEDIT_OBS_LARGE_VIEW (view));
	pump ();
	CHECK (gedit_obs_large_view_is_byte_mode (GEDIT_OBS_LARGE_VIEW (view)), "byte mode");
	CHECK (gedit_obs_large_view_get_n_rows (GEDIT_OBS_LARGE_VIEW (view)) == (3u << 20) / OBS_BYTE_ROW_WIDTH,
	       "byte rows %" G_GUINT64_FORMAT, gedit_obs_large_view_get_n_rows (GEDIT_OBS_LARGE_VIEW (view)));
	row = gedit_obs_large_view_get_row_text (GEDIT_OBS_LARGE_VIEW (view), 1);
	CHECK (row != NULL && strlen (row) == OBS_BYTE_ROW_WIDTH && row[0] == 'a' + (OBS_BYTE_ROW_WIDTH % 26), "byte row text");
	g_free (row);
	gtk_widget_destroy (win);
	g_free (path);

	/* 3. UTF-16LE with BOM and CRLF */
	{
		const gchar utf16[] = "\xFF\xFE" "a\0b\0\r\0\n\0" "c\0\xE9\0\r\0\n\0";
		path = make_file (dir, "u16.txt", utf16, sizeof utf16 - 1);
		view = open_in_window (path, &win);
		gedit_obs_large_view_wait_index (GEDIT_OBS_LARGE_VIEW (view));
		pump ();
		row = gedit_obs_large_view_get_row_text (GEDIT_OBS_LARGE_VIEW (view), 1);
		CHECK (g_strcmp0 (row, "c\xC3\xA9") == 0, "utf16 row: %s", row);
		g_free (row);
		CHECK (gedit_obs_large_view_get_n_rows (GEDIT_OBS_LARGE_VIEW (view)) == 3, "utf16 rows");
		gtk_widget_destroy (win);
		g_free (path);
	}

	/* 5. Syntax highlighting of the rows on screen (1.5.0, D-LAZY-6): a
	 * comment opened 100 rows above the first row shown is known */
	{
		GString *c = g_string_new (NULL);
		GtkSourceLanguage *lang = gtk_source_language_manager_get_language (
			gtk_source_language_manager_get_default (), "c");
		GtkSourceStyleScheme *scheme = gtk_source_style_scheme_manager_get_scheme (
			gtk_source_style_scheme_manager_get_default (), "classic");

		/* rows 0-299 code, 300 opens a comment, 301-700 in it, 701 closes
		 * it, then code */
		for (i = 0; i < 300; i++)
		{
			g_string_append_printf (c, "int g%u (void) { return %u; }\n", i, i);
		}
		g_string_append (c, "/* a long comment\n");
		for (i = 0; i < 400; i++)
		{
			g_string_append_printf (c, " * comment line %u\n", i);
		}
		g_string_append (c, " */\n");
		for (i = 0; i < 2000; i++)
		{
			g_string_append_printf (c, "int f%u (void) { return %u; } /* c */\n", i, i);
		}
		path = make_file (dir, "code.c", c->str, c->len);
		view = open_in_window (path, &win);
		gedit_obs_large_view_wait_index (GEDIT_OBS_LARGE_VIEW (view));
		pump ();
		CHECK (lang != NULL && scheme != NULL, "c language and classic scheme");
		gedit_obs_large_view_goto_line (GEDIT_OBS_LARGE_VIEW (view), 300);
		pump ();
		gedit_obs_large_view_highlight_now (GEDIT_OBS_LARGE_VIEW (view));
		CHECK (gedit_obs_large_view_get_row_n_attrs (GEDIT_OBS_LARGE_VIEW (view), 300) == 0,
		       "attributes without a language");
		gedit_obs_large_view_set_highlight (GEDIT_OBS_LARGE_VIEW (view), lang, scheme);
		{
			GdkRGBA code;
			GdkRGBA cm;
			GdkRGBA got;

			/* a code row, "int f798 (void) { return 798; } / * c * /": "int"
			 * (type) and the comment (byte 34) differ */
			gedit_obs_large_view_goto_line (GEDIT_OBS_LARGE_VIEW (view), 1500);
			pump ();
			gedit_obs_large_view_highlight_now (GEDIT_OBS_LARGE_VIEW (view));
			CHECK (gedit_obs_large_view_get_row_n_attrs (GEDIT_OBS_LARGE_VIEW (view), 1500) >= 3,
			       "code row highlighted: %u", gedit_obs_large_view_get_row_n_attrs (GEDIT_OBS_LARGE_VIEW (view), 1500));
			CHECK (gedit_obs_large_view_get_row_fg (GEDIT_OBS_LARGE_VIEW (view), 1500, 0, &code) &&
			       gedit_obs_large_view_get_row_fg (GEDIT_OBS_LARGE_VIEW (view), 1500, 34, &cm) &&
			       !gdk_rgba_equal (&code, &cm), "keyword and comment colors");
			/* "comment" of " * comment line 119": 120 rows below the opening,
			 * the window starting after row 0 */
			gedit_obs_large_view_goto_line (GEDIT_OBS_LARGE_VIEW (view), 420);
			pump ();
			gedit_obs_large_view_highlight_now (GEDIT_OBS_LARGE_VIEW (view));
			CHECK (gedit_obs_large_view_get_first_row (GEDIT_OBS_LARGE_VIEW (view)) > 200 &&
			       gedit_obs_large_view_get_row_fg (GEDIT_OBS_LARGE_VIEW (view), 420, 4, &got) &&
			       gdk_rgba_equal (&got, &cm), "comment row in the comment color");
			/* scrolling down appends to the window: still right */
			gedit_obs_large_view_goto_line (GEDIT_OBS_LARGE_VIEW (view), 480);
			pump ();
			gedit_obs_large_view_highlight_now (GEDIT_OBS_LARGE_VIEW (view));
			CHECK (gedit_obs_large_view_get_row_fg (GEDIT_OBS_LARGE_VIEW (view), 540, 4, &got) &&
			       gdk_rgba_equal (&got, &cm), "appended comment row");
		}
		/* also from the idle handler after a draw */
		gedit_obs_large_view_goto_line (GEDIT_OBS_LARGE_VIEW (view), 2200);
		{
			gint64 end = g_get_monotonic_time () + 2 * G_USEC_PER_SEC;
			while (gedit_obs_large_view_get_row_n_attrs (GEDIT_OBS_LARGE_VIEW (view), 2200) == 0 &&
			       g_get_monotonic_time () < end)
			{
				gtk_main_iteration_do (FALSE);
				g_usleep (1000);
			}
		}
		CHECK (gedit_obs_large_view_get_row_n_attrs (GEDIT_OBS_LARGE_VIEW (view), 2200) > 0, "idle highlighting");
		/* a scheme with its own text colors (1.5.0: the app crashed on
		 * those; GtkSourceStyle is a struct in libgedit-gtksourceview) */
		{
			GtkSourceStyleScheme *dark = gtk_source_style_scheme_manager_get_scheme (
				gtk_source_style_scheme_manager_get_default (), "oblivion");

			CHECK (dark != NULL && gtk_source_style_scheme_get_style (dark, "text") != NULL,
			       "oblivion scheme with a text style");
			gedit_obs_large_view_set_highlight (GEDIT_OBS_LARGE_VIEW (view), lang, dark);
			gtk_widget_queue_draw (view);
			pump ();
			gedit_obs_large_view_highlight_now (GEDIT_OBS_LARGE_VIEW (view));
			pump ();
			CHECK (gedit_obs_large_view_get_row_n_attrs (GEDIT_OBS_LARGE_VIEW (view), 2200) > 0,
			       "highlighted with a dark scheme");
		}
		gedit_obs_large_view_set_highlight (GEDIT_OBS_LARGE_VIEW (view), NULL, NULL);
		CHECK (gedit_obs_large_view_get_row_n_attrs (GEDIT_OBS_LARGE_VIEW (view), 2200) == 0, "turned off");
		gtk_widget_destroy (win);
		g_free (path);
		g_string_free (c, TRUE);
	}

	/* 6. selection, mouse, keys and clipboard (1.6.0) */
	selection_tests (dir);

	/* 4. Not a regular file is refused */
	{
		GError *error = NULL;
		GtkWidget *v = gedit_obs_large_view_new ("/dev/zero", &error);
		CHECK (v == NULL && error != NULL, "/dev/zero refused");
		g_clear_error (&error);
	}

	g_string_free (s, TRUE);
	{
		gchar *cmd = g_strdup_printf ("rm -rf '%s'", dir);
		if (system (cmd) != 0)
		{
			fails++;
		}
		g_free (cmd);
	}
	g_free (dir);
}

/* --shot FILE OUT.png [SCHEME]: a picture of the view with rows 3-6 partly
 * selected and a search match (development aid for 1.6.0) */
static int
shot (const gchar *path, const gchar *out, const gchar *scheme_id)
{
	GtkWidget *win;
	GtkWidget *view = open_in_window (path, &win);
	GeditObsLargeView *lv = GEDIT_OBS_LARGE_VIEW (view);
	gchar *base = g_path_get_basename (path);
	GtkSourceLanguage *lang = gtk_source_language_manager_guess_language (
		gtk_source_language_manager_get_default (), base, NULL);
	GtkSourceStyleScheme *scheme = gtk_source_style_scheme_manager_get_scheme (
		gtk_source_style_scheme_manager_get_default (), scheme_id != NULL ? scheme_id : "obsidianite");
	cairo_surface_t *surf;
	cairo_t *cr;
	gchar *r3;

	gedit_obs_large_view_wait_index (lv);
	pump ();
	if (lang != NULL && scheme != NULL)
	{
		gedit_obs_large_view_set_highlight (lv, lang, scheme);
	}
	r3 = gedit_obs_large_view_get_row_text (lv, 2);
	{
		guint64 a = 0;
		guint64 b = 0;
		guint64 k;

		/* start 4 bytes into row 3 (index 2), end 6 bytes into row 6 */
		for (k = 0; k < 2; k++)
		{
			gchar *t = gedit_obs_large_view_get_row_text (lv, k);
			a += strlen (t) + 1;
			g_free (t);
		}
		b = a;
		for (k = 2; k < 5; k++)
		{
			gchar *t = gedit_obs_large_view_get_row_text (lv, k);
			b += strlen (t) + 1;
			g_free (t);
		}
		gedit_obs_large_view_select_range (lv, a + 4, b + 6);
	}
	g_free (r3);
	gtk_widget_grab_focus (view);
	pump ();
	gedit_obs_large_view_highlight_now (lv);
	gtk_widget_queue_draw (view);
	{
		gint k;

		for (k = 0; k < 30; k++)
		{
			pump ();
			g_usleep (10000);
		}
	}
	surf = cairo_image_surface_create (CAIRO_FORMAT_RGB24, gtk_widget_get_allocated_width (win),
	                                   gtk_widget_get_allocated_height (win));
	cr = cairo_create (surf);
	gtk_widget_draw (win, cr);
	cairo_surface_write_to_png (surf, out);
	cairo_destroy (cr);
	cairo_surface_destroy (surf);
	gtk_widget_destroy (win);
	g_free (base);
	return 0;
}

int
main (int argc, char **argv)
{
	gtk_init (&argc, &argv);

	if (argc >= 4 && g_str_equal (argv[1], "--shot"))
	{
		return shot (argv[2], argv[3], argc > 4 ? argv[4] : NULL);
	}
	if (argc == 3 && g_str_equal (argv[1], "--perf"))
	{
		return perf (argv[2]);
	}

	behaviour ();
	g_print ("large-view behaviour %s\n", fails == 0 ? "PASS" : "FAIL");
	return fails == 0 ? 0 : 1;
}
