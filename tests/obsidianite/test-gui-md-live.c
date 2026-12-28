/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * T-MD-2: Markdown live preview in the editor view: rendered on all lines
 * except the cursor/selection lines, debounce and latency (<= 250 ms after
 * typing stops), source mode, buffer text untouched, search still finds the
 * markup, decorations drawn, links.
 * T-MD-4: objects (tables, formulas, frontmatter, callouts, code blocks)
 * drawn and their room reserved, typed text styled at once (no flash), the
 * Markdown font, task checkboxes, code highlighting, incremental == full
 * with objects. Needs a display (xvfb-run).
 */

#include <gtk/gtk.h>
#include <handy.h>
#include <fontconfig/fontconfig.h>
#include <string.h>
#include "gedit-obs-md-live.h"
#include "gedit-obs-settings.h"

static guint renders;
static gint fails;
static gchar *opened;

#define CHECK(cond, ...) G_STMT_START { if (!(cond)) { g_printerr ("FAIL " __VA_ARGS__); g_printerr ("\n"); fails++; } } G_STMT_END

/* a view that draws the live preview's layers, as GeditView does */
#define TEST_TYPE_VIEW (test_view_get_type ())
G_DECLARE_FINAL_TYPE (TestView, test_view, TEST, VIEW, GtkSourceView)
struct _TestView { GtkSourceView parent_instance; };
G_DEFINE_TYPE (TestView, test_view, GTK_SOURCE_TYPE_VIEW)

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

static void
test_view_class_init (TestViewClass *klass)
{
	GTK_TEXT_VIEW_CLASS (klass)->draw_layer = test_view_draw_layer;
}

static void
test_view_init (TestView *v)
{
}

static void
rendered_cb (GeditObsMdLive *live, gpointer user_data)
{
	renders++;
}

static void
open_location_cb (GeditObsMdLive *live, const gchar *rel, gpointer user_data)
{
	g_free (opened);
	opened = g_strdup (rel);
}

static void
spin (guint ms)
{
	gint64 end = g_get_monotonic_time () + (gint64) ms * 1000;

	while (g_get_monotonic_time () < end)
	{
		while (gtk_events_pending ())
		{
			gtk_main_iteration_do (FALSE);
		}
		g_usleep (1000);
	}
}

static gboolean
wait_renders (guint target, guint timeout_ms)
{
	gint64 end = g_get_monotonic_time () + (gint64) timeout_ms * 1000;

	while (renders < target && g_get_monotonic_time () < end)
	{
		gtk_main_iteration_do (FALSE);
		g_usleep (200);
	}
	return renders >= target;
}

static GtkTextTag *
tag (GtkTextBuffer *buf, const gchar *name)
{
	return gtk_text_tag_table_lookup (gtk_text_buffer_get_tag_table (buf), name);
}

/* is the char at (line, byte col) collapsed? */
static gboolean
collapsed_at (GtkTextBuffer *buf, gint line, gint col)
{
	GtkTextIter it;
	GtkTextTag *t = tag (buf, "gedit-obs-md-collapse");

	gtk_text_buffer_get_iter_at_line_index (buf, &it, line, col);
	return t != NULL && gtk_text_iter_has_tag (&it, t);
}

/* is the char at (line, byte col) covered (drawn over: bullet, box)? */
static gboolean
covered_at (GtkTextBuffer *buf, gint line, gint col)
{
	GtkTextIter it;
	GtkTextTag *t = tag (buf, "gedit-obs-md-cover");

	gtk_text_buffer_get_iter_at_line_index (buf, &it, line, col);
	return t != NULL && gtk_text_iter_has_tag (&it, t);
}

static void
find_entry_cb (GtkWidget *w, gpointer data)
{
	GtkWidget **out = data;

	if (*out == NULL && GTK_IS_ENTRY (w) && g_strcmp0 (gtk_widget_get_name (w), "obs-table-cell") == 0)
	{
		*out = w;
	}
}

/* the table cell editor in the view, if any */
static GtkWidget *
find_cell_entry (GtkWidget *view)
{
	GtkWidget *e = NULL;

	gtk_container_forall (GTK_CONTAINER (view), find_entry_cb, &e);
	return e;
}

/* a key pressed and released, through GTK's dispatch (to the focus) */
static void
send_key (GtkWidget *widget, guint keyval, GdkModifierType state)
{
	GdkSeat *seat = gdk_display_get_default_seat (gtk_widget_get_display (widget));
	GdkKeymapKey *keys = NULL;
	gint n = 0;
	gint p;

	gdk_keymap_get_entries_for_keyval (gdk_keymap_get_for_display (gtk_widget_get_display (widget)), keyval, &keys, &n);
	for (p = 0; p < 2; p++)
	{
		GdkEvent *ev = gdk_event_new (p == 0 ? GDK_KEY_PRESS : GDK_KEY_RELEASE);

		ev->key.window = g_object_ref (gtk_widget_get_window (gtk_widget_get_toplevel (widget)));
		ev->key.keyval = keyval;
		ev->key.state = state;
		ev->key.time = GDK_CURRENT_TIME;
		ev->key.hardware_keycode = n > 0 ? keys[0].keycode : 0;
		gdk_event_set_device (ev, gdk_seat_get_keyboard (seat));
		gtk_main_do_event (ev);
		gdk_event_free (ev);
	}
	g_free (keys);
}

static void
place_cursor_at (GtkTextBuffer *buf, gint line, gint col)
{
	GtkTextIter it;

	gtk_text_buffer_get_iter_at_line_index (buf, &it, line, col);
	gtk_text_buffer_place_cursor (buf, &it);
}

/* a primary button press or release at (x, y) of the text window */
static void
send_button_at (GtkWidget *view, GdkEventType type, gdouble x, gdouble y)
{
	GdkEvent *ev = gdk_event_new (type);
	GdkSeat *seat = gdk_display_get_default_seat (gtk_widget_get_display (view));

	ev->button.window = g_object_ref (gtk_text_view_get_window (GTK_TEXT_VIEW (view), GTK_TEXT_WINDOW_TEXT));
	ev->button.button = GDK_BUTTON_PRIMARY;
	ev->button.x = x;
	ev->button.y = y;
	ev->button.time = GDK_CURRENT_TIME;
	gdk_event_set_device (ev, gdk_seat_get_pointer (seat));
	/* through GTK's dispatch, as a real click: grabs, gestures (the text
	 * view's own press handling), then the widget's signals */
	gtk_main_do_event (ev);
	gdk_event_free (ev);
}

/* a primary button press or release in the text window */
static void
send_button (GtkWidget *view, GdkEventType type)
{
	GdkEvent *ev = gdk_event_new (type);
	GdkSeat *seat = gdk_display_get_default_seat (gtk_widget_get_display (view));

	ev->button.window = g_object_ref (gtk_text_view_get_window (GTK_TEXT_VIEW (view), GTK_TEXT_WINDOW_TEXT));
	ev->button.button = GDK_BUTTON_PRIMARY;
	ev->button.x = 40;
	ev->button.y = 10;
	ev->button.time = GDK_CURRENT_TIME;
	gdk_event_set_device (ev, gdk_seat_get_pointer (seat));
	gtk_widget_event (view, ev);
	gdk_event_free (ev);
}

static gint
find_line (GtkTextBuffer *buf, const gchar *prefix)
{
	gint n = gtk_text_buffer_get_line_count (buf);
	gint l;

	for (l = 0; l < n; l++)
	{
		GtkTextIter s;
		GtkTextIter e;
		gchar *t;
		gboolean hit;

		gtk_text_buffer_get_iter_at_line (buf, &s, l);
		e = s;
		gtk_text_iter_forward_to_line_end (&e);
		t = gtk_text_buffer_get_text (buf, &s, &e, TRUE);
		hit = g_str_has_prefix (t, prefix);
		g_free (t);
		if (hit)
		{
			return l;
		}
	}
	return -1;
}

static gboolean
any_collapsed (GtkTextBuffer *buf)
{
	GtkTextIter it;
	GtkTextTag *t = tag (buf, "gedit-obs-md-collapse");

	gtk_text_buffer_get_start_iter (buf, &it);
	return t != NULL && (gtk_text_iter_has_tag (&it, t) || gtk_text_iter_forward_to_tag_toggle (&it, t));
}

static gchar *
all_text (GtkTextBuffer *buf, gboolean hidden)
{
	GtkTextIter s;
	GtkTextIter e;

	gtk_text_buffer_get_bounds (buf, &s, &e);
	return gtk_text_buffer_get_text (buf, &s, &e, hidden);
}

/* every range of every live-preview tag, as text */
static void
tag_ranges_cb (GtkTextTag *t,
               gpointer    data)
{
	gpointer *d = data;
	GtkTextBuffer *buf = d[0];
	GString *out = d[1];
	const gchar *name = NULL;
	GtkTextIter it;

	g_object_get (t, "name", &name, NULL);
	if (name == NULL || !g_str_has_prefix (name, "gedit-obs-md-"))
	{
		return;
	}
	g_string_append_printf (out, "[%s]", name);
	gtk_text_buffer_get_start_iter (buf, &it);
	if (gtk_text_iter_starts_tag (&it, t))
	{
		g_string_append_printf (out, " +%d", gtk_text_iter_get_offset (&it));
	}
	while (gtk_text_iter_forward_to_tag_toggle (&it, t))
	{
		g_string_append_printf (out, " %c%d", gtk_text_iter_starts_tag (&it, t) ? '+' : '-',
		                        gtk_text_iter_get_offset (&it));
	}
	g_string_append_c (out, '\n');
}

static gint
cmp_strp (gconstpointer a,
          gconstpointer b,
          gpointer      user_data)
{
	return g_strcmp0 (*(gchar * const *) a, *(gchar * const *) b);
}

static gchar *
tag_fingerprint (GtkTextBuffer *buf)
{
	GString *out = g_string_new (NULL);
	gpointer d[2] = { buf, out };
	gchar **lines;
	gchar *r;

	gtk_text_tag_table_foreach (gtk_text_buffer_get_tag_table (buf), tag_ranges_cb, d);
	lines = g_strsplit (out->str, "\n", -1);
	g_qsort_with_data (lines, g_strv_length (lines), sizeof (gchar *), cmp_strp, NULL);
	r = g_strjoinv ("\n", lines);
	g_strfreev (lines);
	g_string_free (out, TRUE);
	return r;
}

static void
place_cursor_line (GtkTextBuffer *buf, gint line)
{
	GtkTextIter it;

	gtk_text_buffer_get_iter_at_line (buf, &it, line);
	gtk_text_buffer_place_cursor (buf, &it);
}

int
main (int argc, char **argv)
{
	GtkWidget *win;
	GtkWidget *sw;
	GtkSourceView *view;
	GtkSourceBuffer *sbuf;
	GtkTextBuffer *buf;
	GeditObsMdLive *live;
	GSettings *settings;
	GString *md = g_string_new (NULL);
	gint64 max_latency = 0;
	gint i;
	gint l;
	gchar *text;

	if (g_getenv ("GEDIT_OBSIDIANITE_FONTS_DIR") != NULL)
	{
		/* as the application does at startup */
		FcConfigAppFontAddDir (NULL, (const FcChar8 *) g_getenv ("GEDIT_OBSIDIANITE_FONTS_DIR"));
	}
	gtk_init (&argc, &argv);
	hdy_init ();
	settings = g_settings_new (GEDIT_OBS_SCHEMA);
	g_settings_set_boolean (settings, GEDIT_OBS_KEY_MARKDOWN_SOURCE_MODE, FALSE);

	g_string_append (md, "# Notes\n\nSee [the notes](notes/a.md) and <https://example.org>.\n\n");
	for (i = 0; i < 300; i++)
	{
		g_string_append_printf (md, "## Section %d\n\nParagraph %d with *emphasis*, **strong** and `code`.\n"
		                        "Second line of paragraph %d.\n\n", i, i, i);
		if (i % 10 == 0)
		{
			g_string_append_printf (md, "- item a %d\n- [x] done %d\n\n```\ncode %d\n```\n\n---\n\n", i, i, i);
		}
	}

	sbuf = gtk_source_buffer_new (NULL);
	buf = GTK_TEXT_BUFFER (sbuf);
	gtk_text_buffer_set_text (buf, md->str, -1);
	place_cursor_line (buf, 0);
	gtk_source_buffer_set_language (sbuf, gtk_source_language_manager_get_language (
		gtk_source_language_manager_get_default (), "markdown"));
	CHECK (gtk_source_buffer_get_language (sbuf) != NULL, "markdown language spec not found");

	view = GTK_SOURCE_VIEW (g_object_new (TEST_TYPE_VIEW, "buffer", sbuf, NULL));
	gtk_source_view_set_show_line_numbers (view, TRUE);
	gtk_text_view_set_wrap_mode (GTK_TEXT_VIEW (view), GTK_WRAP_WORD);
	win = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	gtk_window_set_default_size (GTK_WINDOW (win), 900, 700);
	sw = gtk_scrolled_window_new (NULL, NULL);
	gtk_container_add (GTK_CONTAINER (sw), GTK_WIDGET (view));
	gtk_container_add (GTK_CONTAINER (win), sw);
	gtk_widget_show_all (win);

	live = gedit_obs_md_live_new (view);
	g_signal_connect (live, "rendered", G_CALLBACK (rendered_cb), NULL);
	g_signal_connect (live, "open-location", G_CALLBACK (open_location_cb), NULL);
	spin (300);

	/* Shown right away, in the same view; markup collapsed. */
	CHECK (gedit_obs_md_live_is_shown (live), "not shown for a Markdown document");
	/* … in the Markdown font from the first show on (1.1.0 showed the
	 * first document in the monospace font) */
	{
		GtkStyleContext *sc0 = gtk_widget_get_style_context (GTK_WIDGET (view));
		PangoFontDescription *fd0 = NULL;

		gtk_style_context_get (sc0, gtk_style_context_get_state (sc0), "font", &fd0, NULL);
		CHECK (fd0 != NULL && g_strcmp0 (pango_font_description_get_family (fd0), "Rubik") == 0,
		       "markdown font not applied on the first show: %s",
		       fd0 != NULL ? pango_font_description_get_family (fd0) : "-");
		g_clear_pointer (&fd0, pango_font_description_free);
	}
	CHECK (gedit_obs_md_live_get_n_collapsed (live) > 1000, "n_collapsed=%u", gedit_obs_md_live_get_n_collapsed (live));

	/* Cursor line raw, other lines rendered. */
	l = find_line (buf, "Paragraph 7 ");
	CHECK (collapsed_at (buf, l, 17), "'*' of line %d not collapsed", l);            /* "*emphasis*" */
	CHECK (!collapsed_at (buf, l, 18), "text of line %d collapsed", l);
	place_cursor_line (buf, l);
	spin (20);
	CHECK (!collapsed_at (buf, l, 17), "cursor line %d still collapsed", l);
	CHECK (collapsed_at (buf, l - 2, 0), "heading markup above the cursor not collapsed");

	/* A selection over several lines shows all of them raw. */
	{
		GtkTextIter a;
		GtkTextIter b;

		gtk_text_buffer_get_iter_at_line (buf, &a, l - 2);
		gtk_text_buffer_get_iter_at_line (buf, &b, l);
		gtk_text_buffer_select_range (buf, &a, &b);
		spin (20);
		CHECK (!collapsed_at (buf, l - 2, 0), "selected heading still collapsed");
		CHECK (!collapsed_at (buf, l, 17), "selected line still collapsed");
		place_cursor_line (buf, 0);
		spin (20);
		CHECK (collapsed_at (buf, l - 2, 0) && collapsed_at (buf, l, 17), "lines not collapsed again");
	}

	/* The buffer text is the document, visible to every consumer. */
	text = all_text (buf, FALSE);
	CHECK (strcmp (text, md->str) == 0, "buffer text changed");
	g_free (text);
	text = all_text (buf, TRUE);
	CHECK (strcmp (text, md->str) == 0, "hidden-inclusive text differs");
	g_free (text);

	/* Search finds collapsed markup (no invisible text). */
	{
		GtkSourceSearchSettings *ss = gtk_source_search_settings_new ();
		GtkSourceSearchContext *sc;
		GtkTextIter it;
		GtkTextIter ms;
		GtkTextIter me;
		guint hits = 0;

		gtk_source_search_settings_set_search_text (ss, "**strong**");
		sc = gtk_source_search_context_new (sbuf, ss);
		gtk_text_buffer_get_start_iter (buf, &it);
		while (gtk_source_search_context_forward (sc, &it, &ms, &me, NULL) &&
		       gtk_text_iter_compare (&me, &it) > 0)
		{
			hits++;
			it = me;
		}
		g_print ("T-MD-2 search hits=%u (expected 300)\n", hits);
		CHECK (hits == 300, "search hits=%u", hits);
		g_object_unref (sc);
		g_object_unref (ss);
	}

	/* Decorations (bullets, checkboxes, rules) drawn in the visible area. */
	{
		GtkTextIter it;

		gtk_text_buffer_get_iter_at_line (buf, &it, find_line (buf, "- item a 0"));
		gtk_text_view_scroll_to_iter (GTK_TEXT_VIEW (view), &it, 0.0, TRUE, 0.0, 0.3);
		spin (300);
		gtk_widget_queue_draw (GTK_WIDGET (view));
		spin (200);
		g_print ("T-MD-2 marks_drawn=%u\n", gedit_obs_md_live_get_n_marks_drawn (live));
		CHECK (gedit_obs_md_live_get_n_marks_drawn (live) >= 3, "marks drawn=%u", gedit_obs_md_live_get_n_marks_drawn (live));
	}

	/* Links: Ctrl+click target resolution. */
	{
		GtkTextIter it;

		l = find_line (buf, "See [the notes]");
		gtk_text_buffer_get_iter_at_line_index (buf, &it, l, 7);
		CHECK (gedit_obs_md_live_open_link_at (live, &it), "relative link not handled");
		CHECK (g_strcmp0 (opened, "notes/a.md") == 0, "opened=%s", opened);
		gtk_text_buffer_get_iter_at_line_index (buf, &it, l, 1);
		CHECK (!gedit_obs_md_live_open_link_at (live, &it), "plain text handled as link");
	}

	/* Debounce: a burst of 10 edits 20 ms apart yields one render (+1 per
	 * main-loop stall longer than the debounce). */
	{
		gint64 last = 0;
		guint long_gaps = 0;
		guint before = renders;

		for (i = 0; i < 10; i++)
		{
			GtkTextIter end;
			gint64 now = g_get_monotonic_time ();

			if (i > 0 && now - last >= GEDIT_OBS_MD_DEBOUNCE_MS * 1000)
			{
				long_gaps++;
			}
			last = now;
			gtk_text_buffer_get_end_iter (buf, &end);
			gtk_text_buffer_insert (buf, &end, "x", 1);
			spin (20);
		}
		wait_renders (before + 1, 2000);
		spin (400);
		g_print ("T-MD-2 debounce renders_after_burst=%u gaps_over_debounce=%u\n", renders - before, long_gaps);
		CHECK (renders - before >= 1 && renders - before <= 1 + long_gaps, "debounce renders=%u", renders - before);
	}

	/* Latency: 20 single edits in the middle, rendered <= 250 ms after. */
	for (i = 0; i < 20; i++)
	{
		GtkTextIter it;
		guint before = renders;
		gint64 lat;

		gtk_text_buffer_get_iter_at_line (buf, &it, 40 + i * 30);
		gtk_text_buffer_insert (buf, &it, "**new** text\n\n", -1);
		wait_renders (before + 1, 2000);
		lat = gedit_obs_md_live_get_last_latency_us (live);
		max_latency = MAX (max_latency, lat);
		spin (10);
	}
	g_print ("T-MD-2 latency max_ms=%.1f (limit 250)\n", max_latency / 1000.0);
	CHECK (max_latency > 0 && max_latency <= 250 * 1000, "latency %" G_GINT64_FORMAT " us", max_latency);

	/* Edits keep the spans in place: an inserted line above shifts them. */
	l = find_line (buf, "## Section 200");
	place_cursor_line (buf, 0);
	{
		GtkTextIter it;
		guint before = renders;

		gtk_text_buffer_get_iter_at_line (buf, &it, 2);
		gtk_text_buffer_insert (buf, &it, "line\nline\n", -1);
		spin (5);
		CHECK (collapsed_at (buf, l + 2, 0), "span not shifted while stale");
		wait_renders (before + 1, 2000);
		CHECK (collapsed_at (buf, l + 2, 0) && !collapsed_at (buf, l + 2, 3), "after refresh");
	}

	/* Native colors follow the color scheme (no crash, still shown). */
	gtk_source_buffer_set_style_scheme (sbuf, gtk_source_style_scheme_manager_get_scheme (
		gtk_source_style_scheme_manager_get_default (), "classic"));
	spin (20);
	CHECK (gedit_obs_md_live_is_shown (live), "not shown after a scheme change");

	/* Gutter: the preview's line numbers (on the baseline of the first
	 * visible character, none on lines drawn as objects) replace the native
	 * ones while shown; the other renderers align on the line top; all
	 * restored otherwise (D-MD-7). */
	{
		GtkSourceGutter *gutter = gtk_source_view_get_gutter (view, GTK_TEXT_WINDOW_LEFT);
		gboolean ours = FALSE;
		gboolean native = FALSE;
		gint x;

		for (x = 0; x < 200; x++)
		{
			GtkSourceGutterRenderer *r = gtk_source_gutter_get_renderer_at_pos (gutter, x, 0);

			ours = ours || (r != NULL && g_strcmp0 (G_OBJECT_TYPE_NAME (r), "GeditObsLinesRenderer") == 0);
			native = native || (r != NULL && g_strcmp0 (G_OBJECT_TYPE_NAME (r), "GtkSourceGutterRendererLines") == 0);
		}
		CHECK (ours && !native, "line numbers while shown: ours=%d native=%d", ours, native);
		g_settings_set_boolean (settings, GEDIT_OBS_KEY_MARKDOWN_SOURCE_MODE, TRUE);
		spin (80);
		ours = native = FALSE;
		for (x = 0; x < 200; x++)
		{
			GtkSourceGutterRenderer *r = gtk_source_gutter_get_renderer_at_pos (gutter, x, 0);

			ours = ours || (r != NULL && g_strcmp0 (G_OBJECT_TYPE_NAME (r), "GeditObsLinesRenderer") == 0);
			native = native || (r != NULL && g_strcmp0 (G_OBJECT_TYPE_NAME (r), "GtkSourceGutterRendererLines") == 0);
		}
		CHECK (!ours && native, "line numbers in source mode: ours=%d native=%d", ours, native);
		g_settings_set_boolean (settings, GEDIT_OBS_KEY_MARKDOWN_SOURCE_MODE, FALSE);
		spin (80);
	}

	/* Incremental updates leave the same tags as a full render, after edits
	 * that change structure (fence opened and closed, list, quote, joins). */
	{
		static const gchar *edits[] = { "```\n", "> quoted **x**\n", "- [ ] t\n", "# h\n", "x" };
		GtkTextIter it;
		GtkTextIter it2;
		gchar *inc;
		gchar *full;
		guint k;

		for (k = 0; k < 60; k++)
		{
			guint before = renders;

			gtk_text_buffer_get_iter_at_line (buf, &it, 30 + (k * 37) % 400);
			if (k % 5 == 4 && gtk_text_iter_get_chars_in_line (&it) > 4)
			{
				/* inside a line, possibly inside markup */
				gtk_text_iter_set_line_offset (&it, 1 + k % 3);
				gtk_text_buffer_insert (buf, &it, k % 2 ? "**" : "`\n", -1);
			}
			else if (k % 4 == 3)
			{
				it2 = it;
				gtk_text_iter_forward_lines (&it2, 2);
				gtk_text_buffer_delete (buf, &it, &it2);
			}
			else
			{
				gtk_text_buffer_insert (buf, &it, edits[k % G_N_ELEMENTS (edits)], -1);
			}
			place_cursor_line (buf, (k * 53) % 300);
			wait_renders (before + 1, 2000);
		}
		spin (50);
		inc = tag_fingerprint (buf);
		gedit_obs_md_live_suspend (live);
		gedit_obs_md_live_resume (live);
		full = tag_fingerprint (buf);
		CHECK (strcmp (inc, full) == 0, "incremental tags differ from a full render");
		if (strcmp (inc, full) != 0 && g_getenv ("OBS_TEST_DUMP") != NULL)
		{
			g_file_set_contents ("/tmp/obs-inc.txt", inc, -1, NULL);
			g_file_set_contents ("/tmp/obs-full.txt", full, -1, NULL);
			{
				gchar *t = all_text (buf, TRUE);
				g_file_set_contents ("/tmp/obs-text.txt", t, -1, NULL);
				g_free (t);
			}
		}
		g_print ("T-MD-2 incremental==full %s (%zu bytes of tag ranges)\n", strcmp (inc, full) == 0 ? "yes" : "no", strlen (full));
		g_free (inc);
		g_free (full);
	}

	/* T-MD-4: objects. */
	{
		static const gchar *doc =
			"---\ntitle: Doc\ntags: [a, b]\n---\n"
			"# Objects\n\n"
			"| A | B |\n|---|:-:|\n| 1 | **2** |\n| 3 | $x$ |\n\n"
			"$$\n\\sum_{i=1}^n i = \\frac{n(n+1)}{2}\n$$\n\n"
			"Inline $e^{i\\pi}$ and ==mark== and [[Note]].\n\n"
			"> [!tip] Hint\n> body\n\n"
			"```c\nint main (void) { return 0; }\n```\n\n"
			"- [ ] task\n";
		GtkTextIter it;
		GtkTextTag *mono;
		gint table_line;
		gint task_line;
		gint y1;
		gint h1;
		gint y2;
		gint h2;
		guint before = renders;
		gchar *inc;
		gchar *full;
		PangoFontDescription *fd = NULL;
		GtkStyleContext *sc;

		gtk_text_buffer_set_text (buf, doc, -1);
		place_cursor_line (buf, gtk_text_buffer_get_line_count (buf) - 1);
		wait_renders (before + 1, 3000);
		gtk_text_buffer_get_start_iter (buf, &it);
		gtk_text_view_scroll_to_iter (GTK_TEXT_VIEW (view), &it, 0.0, TRUE, 0.0, 0.0);
		spin (300);
		gtk_widget_queue_draw (GTK_WIDGET (view));
		spin (300);
		g_print ("T-MD-4 objects_drawn=%u\n", gedit_obs_md_live_get_n_objects_drawn (live));
		CHECK (gedit_obs_md_live_get_n_objects_drawn (live) >= 6, "objects drawn=%u",
		       gedit_obs_md_live_get_n_objects_drawn (live));

		/* the room of the table rows: taller than a plain line */
		table_line = find_line (buf, "| A | B |");
		gtk_text_buffer_get_iter_at_line (buf, &it, table_line);
		gtk_text_view_get_line_yrange (GTK_TEXT_VIEW (view), &it, &y1, &h1);
		gtk_text_buffer_get_iter_at_line (buf, &it, table_line + 1);
		gtk_text_view_get_line_yrange (GTK_TEXT_VIEW (view), &it, &y2, &h2);
		CHECK (h2 <= 4, "delimiter row not collapsed (h=%d)", h2);
		CHECK (collapsed_at (buf, table_line, 2), "table row not collapsed");
		/* frontmatter: one panel, the other lines collapsed */
		gtk_text_buffer_get_iter_at_line (buf, &it, 1);
		gtk_text_view_get_line_yrange (GTK_TEXT_VIEW (view), &it, &y2, &h2);
		CHECK (h2 <= 4, "frontmatter line not collapsed (h=%d)", h2);
		gtk_text_buffer_get_iter_at_line (buf, &it, 0);
		gtk_text_view_get_line_yrange (GTK_TEXT_VIEW (view), &it, &y2, &h2);
		CHECK (h2 > 3 * h1, "frontmatter panel room h=%d", h2);

		/* 1.3.0: a cursor in the table keeps it drawn; its cell is edited
		 * in an entry over the cell (D-MD-29) */
		{
			GtkWidget *entry;
			gint rl = table_line + 2;          /* "| 1 | **2** |" */
			gint lines0 = gtk_text_buffer_get_line_count (buf);
			gint pos = 1;
			GtkTextIter ins;

			place_cursor_at (buf, rl, 2);
			spin (80);
			CHECK (collapsed_at (buf, table_line, 2) && collapsed_at (buf, rl, 2), "table source shown for a cursor in it");
			entry = find_cell_entry (GTK_WIDGET (view));
			CHECK (entry != NULL && gtk_widget_get_visible (entry), "no cell editor");
			if (entry != NULL)
			{
				CHECK (gtk_widget_has_focus (entry), "cell editor not focused");
				CHECK (g_strcmp0 (gtk_entry_get_text (GTK_ENTRY (entry)), "1") == 0, "cell text [%s]",
				       gtk_entry_get_text (GTK_ENTRY (entry)));
				/* typed: written into the cell's source, a pipe escaped */
				gtk_editable_insert_text (GTK_EDITABLE (entry), "0|x", -1, &pos);
				spin (30);
				CHECK (find_line (buf, "| 10\\|x | **2** |") == rl, "cell not written");
				CHECK (collapsed_at (buf, rl, 2), "row source shown while typing");
				wait_renders (renders + 1, 2000);
				spin (60);
				CHECK (collapsed_at (buf, rl, 2) && collapsed_at (buf, table_line, 2), "table source shown after the refresh");
				/* Tab: the next cell, the next row, a new row after the last */
				send_key (GTK_WIDGET (view), GDK_KEY_Tab, 0);
				spin (60);
				entry = find_cell_entry (GTK_WIDGET (view));
				CHECK (entry != NULL && g_strcmp0 (gtk_entry_get_text (GTK_ENTRY (entry)), "**2**") == 0,
				       "Tab: not the next cell [%s]", entry != NULL ? gtk_entry_get_text (GTK_ENTRY (entry)) : "-");
				send_key (GTK_WIDGET (view), GDK_KEY_Tab, 0);
				spin (60);
				entry = find_cell_entry (GTK_WIDGET (view));
				CHECK (entry != NULL && g_strcmp0 (gtk_entry_get_text (GTK_ENTRY (entry)), "3") == 0,
				       "Tab: not the next row [%s]", entry != NULL ? gtk_entry_get_text (GTK_ENTRY (entry)) : "-");
				send_key (GTK_WIDGET (view), GDK_KEY_Tab, 0);
				spin (60);
				send_key (GTK_WIDGET (view), GDK_KEY_Tab, 0);
				spin (60);
				CHECK (gtk_text_buffer_get_line_count (buf) == lines0 + 1, "Tab in the last cell: no row added");
				entry = find_cell_entry (GTK_WIDGET (view));
				CHECK (entry != NULL && gtk_widget_has_focus (entry), "no editor in the added row");
				/* Escape: out of the table, below it */
				if (entry != NULL)
				{
					send_key (GTK_WIDGET (view), GDK_KEY_Escape, 0);
					spin (60);
				}
				CHECK (find_cell_entry (GTK_WIDGET (view)) == NULL, "editor left after Escape");
				gtk_text_buffer_get_iter_at_mark (buf, &ins, gtk_text_buffer_get_insert (buf));
				CHECK (gtk_text_iter_get_line (&ins) == table_line + 5, "Escape: cursor on line %d",
				       gtk_text_iter_get_line (&ins));
				CHECK (gtk_widget_has_focus (GTK_WIDGET (view)), "Escape: focus not back in the text");
			}
			/* a selection over the table shows its source */
			{
				GtkTextIter a;
				GtkTextIter b;

				gtk_text_buffer_get_iter_at_line (buf, &a, table_line - 1);
				gtk_text_buffer_get_iter_at_line (buf, &b, table_line + 1);
				gtk_text_buffer_select_range (buf, &a, &b);
				spin (60);
				CHECK (!collapsed_at (buf, table_line, 2), "selection over the table: source not shown");
				CHECK (find_cell_entry (GTK_WIDGET (view)) == NULL, "editor with a selection");
			}
			wait_renders (renders + 1, 1500);
		}
		place_cursor_line (buf, gtk_text_buffer_get_line_count (buf) - 1);
		spin (30);

		/* code highlighting: a color tag on "int" */
		l = find_line (buf, "int main");
		gtk_text_buffer_get_iter_at_line (buf, &it, l);
		{
			GSList *tags = gtk_text_iter_get_tags (&it);
			GSList *t;
			gboolean colored = FALSE;

			for (t = tags; t != NULL; t = t->next)
			{
				gchar *name = NULL;

				g_object_get (t->data, "name", &name, NULL);
				colored = colored || (name != NULL && g_str_has_prefix (name, "gedit-obs-md-fg-"));
				g_free (name);
			}
			g_slist_free (tags);
			CHECK (colored, "code block not highlighted");
		}

		/* the Markdown font for the text, not for the source mode */
		sc = gtk_widget_get_style_context (GTK_WIDGET (view));
		gtk_style_context_get (sc, gtk_style_context_get_state (sc), "font", &fd, NULL);
		CHECK (fd != NULL && g_strcmp0 (pango_font_description_get_family (fd), "Rubik") == 0,
		       "markdown font not applied: %s", fd != NULL ? pango_font_description_get_family (fd) : "-");
		g_clear_pointer (&fd, pango_font_description_free);

		/* task checkbox: toggled as an edit, undoable */
		task_line = find_line (buf, "- [ ] task");
		before = renders;
		CHECK (gedit_obs_md_live_toggle_task (live, task_line), "task not toggled");
		CHECK (find_line (buf, "- [x] task") == task_line, "task text not [x]");
		wait_renders (before + 1, 2000);

		/* no flash: text typed at the end of a heading line (the end of
		 * the buffer) takes the heading style at once */
		gtk_text_buffer_get_end_iter (buf, &it);
		gtk_text_buffer_place_cursor (buf, &it);
		gtk_text_buffer_insert_at_cursor (buf, "## Typed", -1);
		mono = tag (buf, "gedit-obs-md-w1");   /* OBS_MD_H2 */
		gtk_text_buffer_get_end_iter (buf, &it);
		gtk_text_iter_backward_char (&it);
		CHECK (mono != NULL && gtk_text_iter_has_tag (&it, mono), "typed heading not styled at once");
		gtk_text_buffer_insert_at_cursor (buf, "X", -1);
		gtk_text_buffer_get_end_iter (buf, &it);
		gtk_text_iter_backward_char (&it);
		CHECK (mono != NULL && gtk_text_iter_has_tag (&it, mono), "char typed into a heading not styled at once");
		before = renders;
		wait_renders (before + 1, 2000);

		/* a narrower view: rooms follow, no crash */
		gtk_window_resize (GTK_WINDOW (win), 500, 700);
		spin (400);
		CHECK (gedit_obs_md_live_is_shown (live), "not shown after resize");

		/* incremental == full with objects */
		for (i = 0; i < 12; i++)
		{
			before = renders;
			gtk_text_buffer_get_iter_at_line (buf, &it, (i * 5) % 20);
			gtk_text_buffer_insert (buf, &it, i % 3 == 0 ? "| 5 | 6 |\n" : i % 3 == 1 ? "$y$ x\n" : "> q\n", -1);
			place_cursor_line (buf, gtk_text_buffer_get_line_count (buf) - 1);
			wait_renders (before + 1, 2000);
		}
		spin (50);
		inc = tag_fingerprint (buf);
		gedit_obs_md_live_suspend (live);
		gedit_obs_md_live_resume (live);
		full = tag_fingerprint (buf);
		CHECK (strcmp (inc, full) == 0, "incremental tags with objects differ from a full render");
		if (strcmp (inc, full) != 0 && g_getenv ("OBS_TEST_DUMP") != NULL)
		{
			g_file_set_contents ("/tmp/obs-inc2.txt", inc, -1, NULL);
			g_file_set_contents ("/tmp/obs-full2.txt", full, -1, NULL);
		}
		g_print ("T-MD-4 incremental==full %s\n", strcmp (inc, full) == 0 ? "yes" : "no");
		g_free (inc);
		g_free (full);
	}

	/* 1.2: elements revealed by the cursor (a link, a bullet, a task box),
	 * nothing revealed while the mouse selects, images not found keep
	 * their source */
	{
		static const gchar *doc =
			"# Head\n\n"
			"See [site](https://x.org) here.\n\n"   /* 2 */
			"- item\n"                                /* 4 */
			"- [ ] box\n\n"                          /* 5 */
			"Para with *em* text.\n\n"               /* 7 */
			"![](missing-image-1-2.png)\n\n"         /* 9 */
			"end\n";
		GtkTextIter a;
		GtkTextIter b;
		guint before = renders;

		gtk_text_buffer_set_text (buf, doc, -1);
		place_cursor_line (buf, 11);
		wait_renders (before + 1, 3000);
		spin (50);

		/* the link: its markup shown only while the cursor touches it */
		place_cursor_at (buf, 2, 0);
		spin (20);
		CHECK (collapsed_at (buf, 2, 4) && collapsed_at (buf, 2, 10), "link markup shown, cursor elsewhere on the line");
		place_cursor_at (buf, 2, 7);
		spin (20);
		CHECK (!collapsed_at (buf, 2, 4) && !collapsed_at (buf, 2, 10), "link markup hidden, cursor in the link");
		place_cursor_at (buf, 2, 30);
		spin (20);
		CHECK (collapsed_at (buf, 2, 4), "link markup shown after the cursor left it");

		/* the bullet and the box: drawn on the cursor line too */
		place_cursor_at (buf, 4, 6);
		spin (20);
		CHECK (covered_at (buf, 4, 0), "bullet not drawn on the cursor line");
		place_cursor_at (buf, 4, 0);
		spin (20);
		CHECK (!covered_at (buf, 4, 0), "bullet drawn, cursor on the marker");
		place_cursor_at (buf, 5, 9);
		spin (20);
		CHECK (collapsed_at (buf, 5, 0) && covered_at (buf, 5, 2), "task box not drawn on the cursor line");

		/* an image that is not found: its source stays */
		CHECK (!collapsed_at (buf, 9, 0) && !collapsed_at (buf, 9, 3), "missing image collapsed");

		/* a selection by the mouse: line 7 is not revealed while the
		 * button is down; on release it is, and the selection ends on
		 * visible text */
		place_cursor_line (buf, 11);
		spin (20);
		send_button (GTK_WIDGET (view), GDK_BUTTON_PRESS);
		gtk_text_buffer_get_iter_at_line_index (buf, &a, 7, 10);   /* on the collapsed '*' */
		gtk_text_buffer_get_iter_at_line_index (buf, &b, 7, 14);   /* after the closing '*' */
		gtk_text_buffer_select_range (buf, &a, &b);
		spin (30);
		CHECK (collapsed_at (buf, 7, 10), "revealed while the mouse selects");
		send_button (GTK_WIDGET (view), GDK_BUTTON_RELEASE);
		spin (60);
		/* GtkTextView's own press and release may have moved the selection:
		 * select again as a drag would have, then end that drag */
		if (!gtk_text_buffer_get_selection_bounds (buf, &a, &b) ||
		    gtk_text_iter_get_line (&a) != 7)
		{
			send_button (GTK_WIDGET (view), GDK_BUTTON_PRESS);
			gtk_text_buffer_get_iter_at_line_index (buf, &a, 7, 10);
			gtk_text_buffer_get_iter_at_line_index (buf, &b, 7, 14);
			gtk_text_buffer_select_range (buf, &a, &b);
			spin (30);
			send_button (GTK_WIDGET (view), GDK_BUTTON_RELEASE);
			spin (60);
		}
		CHECK (!collapsed_at (buf, 7, 10), "not revealed after the mouse selection");
		CHECK (gtk_text_buffer_get_selection_bounds (buf, &a, &b) &&
		       gtk_text_iter_get_line_index (&a) == 11 && gtk_text_iter_get_line_index (&b) == 13,
		       "selection not on the visible text: %d-%d",
		       gtk_text_iter_get_line_index (&a), gtk_text_iter_get_line_index (&b));
		/* the watchdog ends a drag whose release is never seen */
		place_cursor_line (buf, 11);
		send_button (GTK_WIDGET (view), GDK_BUTTON_PRESS);
		place_cursor_at (buf, 7, 12);
		spin (900);
		CHECK (!collapsed_at (buf, 7, 10), "drag without release never ended");
	}

	/* 1.2: the copy button of a code block of several lines copies the
	 * whole code (a press on the button, as a user's click) */
	{
		static const gchar *doc =
			"Code:\n\n"
			"**a**\n**b**\nc\nd\ne\nf\ng\nh\ni\nj\nk\nl\nm\nn\no\np\nq\nr\ns\nt\n"   /* 2-21 */
			"```python\n"
			"print(1)\n"
			"print(2)\n"
			"x = 3\n"
			"```\n\n"
			"```\n"
			"plain a\n"
			"plain b\n"
			"```\n\n"
			"end\n";
		GtkClipboard *cb = gtk_widget_get_clipboard (GTK_WIDGET (view), GDK_SELECTION_CLIPBOARD);
		GdkRectangle r;
		gint wx;
		gint wy;
		gchar *got;
		guint before = renders;
		guint n;

		gtk_text_buffer_set_text (buf, doc, -1);
		place_cursor_line (buf, 34);
		wait_renders (before + 1, 3000);
		spin (80);
		for (n = 0; n < 2; n++)
		{
			const gchar *want = n == 0 ? "print(1)\nprint(2)\nx = 3\n" : "plain a\nplain b\n";

			gtk_clipboard_set_text (cb, "-", -1);
			spin (20);
			/* the cursor moves above the blocks first: GTK redraws only the
			 * lines whose markup is shown or hidden again, and 1.1.0 forgot
			 * every clickable place below them */
			place_cursor_at (buf, 2, 1);
			spin (40);
			place_cursor_at (buf, 3, 1);
			spin (40);
			/* … as GTK's pixel cache does on a real screen: the layers drawn
			 * for lines 2-3 only (Xvfb redraws more) */
			{
				GtkTextIter e;
				gint ly;
				gint lh;
				cairo_surface_t *surf = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 800, 600);
				cairo_t *pcr = cairo_create (surf);

				gtk_text_buffer_get_iter_at_line (buf, &e, 2);
				gtk_text_view_get_line_yrange (GTK_TEXT_VIEW (view), &e, &ly, &lh);
				cairo_rectangle (pcr, 0, ly, 400, 2 * lh);
				cairo_clip (pcr);
				gedit_obs_md_live_draw_layer (live, GTK_TEXT_VIEW_LAYER_BELOW_TEXT, pcr);
				gedit_obs_md_live_draw_layer (live, GTK_TEXT_VIEW_LAYER_ABOVE_TEXT, pcr);
				cairo_destroy (pcr);
				cairo_surface_destroy (surf);
			}
			CHECK (gedit_obs_md_live_get_copy_button (live, n, &r), "no copy button for code block %u", n);
			gtk_text_view_buffer_to_window_coords (GTK_TEXT_VIEW (view), GTK_TEXT_WINDOW_TEXT,
			                                       r.x + r.width / 2, r.y + r.height / 2, &wx, &wy);
			send_button_at (GTK_WIDGET (view), GDK_BUTTON_PRESS, wx, wy);
			send_button_at (GTK_WIDGET (view), GDK_BUTTON_RELEASE, wx, wy);
			spin (60);
			got = gtk_clipboard_wait_for_text (cb);
			CHECK (g_strcmp0 (got, want) == 0, "copy of code block %u: [%s]", n, got != NULL ? got : "(null)");
			g_free (got);
		}
	}

	/* Source mode: raw Markdown in the same view, and back. */
	g_settings_set_boolean (settings, GEDIT_OBS_KEY_MARKDOWN_SOURCE_MODE, TRUE);
	spin (50);
	CHECK (!gedit_obs_md_live_is_shown (live), "shown in source mode");
	CHECK (!any_collapsed (buf), "collapsed text in source mode");
	{
		GtkTextIter end;
		guint before = renders;

		gtk_text_buffer_get_end_iter (buf, &end);
		gtk_text_buffer_insert (buf, &end, "y", 1);
		spin (GEDIT_OBS_MD_DEBOUNCE_MS + 200);
		CHECK (renders == before, "rendered in source mode");
	}
	g_settings_set_boolean (settings, GEDIT_OBS_KEY_MARKDOWN_SOURCE_MODE, FALSE);
	spin (50);
	CHECK (gedit_obs_md_live_is_shown (live) && any_collapsed (buf), "not shown after source mode");

	/* Suspend (printing) and other languages. */
	gedit_obs_md_live_suspend (live);
	CHECK (!gedit_obs_md_live_is_shown (live) && !any_collapsed (buf), "shown while suspended");
	gedit_obs_md_live_resume (live);
	CHECK (gedit_obs_md_live_is_shown (live), "not shown after resume");
	gtk_source_buffer_set_language (sbuf, NULL);
	CHECK (!gedit_obs_md_live_is_shown (live) && !any_collapsed (buf), "shown for plain text");
	gtk_source_buffer_set_language (sbuf, gtk_source_language_manager_get_language (
		gtk_source_language_manager_get_default (), "markdown"));
	CHECK (gedit_obs_md_live_is_shown (live), "not shown after language back to Markdown");

	/* 1.5.0 (D-PERF-7): long documents are refreshed from a model computed
	 * on a worker thread; edits made meanwhile win (the stale result is
	 * dropped and computed again) */
	{
		GString *big = g_string_new (NULL);
		guint before;
		gint k;
		gint line;

		for (k = 0; big->len < 200 * 1024; k++)
		{
			g_string_append_printf (big, "## S %d\n\nText *e* **s** `c` %d.\n\n", k, k);
		}
		before = renders;
		gtk_text_buffer_set_text (buf, big->str, -1);
		place_cursor_line (buf, 0);
		CHECK (wait_renders (before + 1, 20000), "long document not refreshed");
		spin (50);
		line = find_line (buf, "Text *e* **s** `c` 500.");
		CHECK (line > 0 && collapsed_at (buf, line, 5) && !collapsed_at (buf, line, 6), "long document rendered");
		for (k = 0; k < 6; k++)
		{
			GtkTextIter it;
			gchar *ins = g_strdup_printf ("**k%d**\n\n", k);

			gtk_text_buffer_get_iter_at_line (buf, &it, 20);
			gtk_text_buffer_insert (buf, &it, ins, -1);
			g_free (ins);
			spin (k % 2 == 0 ? 2 : 60);
		}
		before = renders;
		CHECK (wait_renders (before + 1, 20000), "edits not refreshed");
		spin (400);
		line = find_line (buf, "**k5**");
		CHECK (line == 20 && collapsed_at (buf, line, 0) && !collapsed_at (buf, line, 2),
		       "last edit not rendered (line %d)", line);
		line = find_line (buf, "Text *e* **s** `c` 500.");
		CHECK (line > 0 && collapsed_at (buf, line, 5), "rest not rendered after the edits");
		g_string_free (big, TRUE);
	}

	g_object_unref (live);
	CHECK (!any_collapsed (buf), "tags left after dispose");
	gtk_widget_destroy (win);
	g_object_unref (sbuf);
	g_object_unref (settings);
	g_string_free (md, TRUE);
	g_free (opened);

	g_print ("T-MD-2 %s\n", fails == 0 ? "PASS" : "FAIL");
	return fails == 0 ? 0 : 1;
}
