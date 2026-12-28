/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * T-THM-1: the Obsidianite toggle applies to the UI (GTK CSS), the style
 * scheme of documents and the Markdown palette, and reverts cleanly.
 * T-THM-2: Obsidianite is chosen like any color scheme: choosing the
 * "obsidianite" scheme turns the theme on, choosing another scheme (or the
 * light variant) turns it off and gives back the schemes chosen before.
 */

#include <gtk/gtk.h>
#include <math.h>
#include <handy.h>
#include <tepl/tepl.h>
#include <string.h>
#include "gedit-obs-theme.h"
#include "gedit-obs-settings.h"
#include "gedit-obs-md-palette.h"

static gint fails = 0;

#define CHECK(cond, ...) G_STMT_START { if (!(cond)) { g_printerr ("FAIL: " __VA_ARGS__); g_printerr ("\n"); fails++; } } G_STMT_END

static void
spin (void)
{
	gint i;

	for (i = 0; i < 50; i++)
	{
		while (gtk_events_pending ())
		{
			gtk_main_iteration_do (FALSE);
		}
		g_usleep (2000);
	}
}

/* The default window icon is the logo NAME: set by name when the icons are
 * not installed (build tree), else as a list of pixbufs loaded from the icon
 * theme (D-ICON-5); then the first one must equal NAME at that size. */
static gboolean
default_icon_is (const gchar *name)
{
	GList *list;
	GdkPixbuf *got;
	GdkPixbuf *want;
	gboolean same = FALSE;

	if (g_strcmp0 (gtk_window_get_default_icon_name (), name) == 0)
	{
		return TRUE;
	}
	list = gtk_window_get_default_icon_list ();
	if (list == NULL)
	{
		return FALSE;
	}
	got = list->data;
	want = gtk_icon_theme_load_icon (gtk_icon_theme_get_default (), name, gdk_pixbuf_get_width (got),
	                                 GTK_ICON_LOOKUP_FORCE_SIZE, NULL);
	if (want != NULL &&
	    gdk_pixbuf_get_width (want) == gdk_pixbuf_get_width (got) &&
	    gdk_pixbuf_get_height (want) == gdk_pixbuf_get_height (got) &&
	    gdk_pixbuf_get_rowstride (want) == gdk_pixbuf_get_rowstride (got) &&
	    gdk_pixbuf_get_n_channels (want) == gdk_pixbuf_get_n_channels (got))
	{
		same = memcmp (gdk_pixbuf_read_pixels (want), gdk_pixbuf_read_pixels (got),
		               gdk_pixbuf_get_byte_length (got)) == 0;
	}
	g_clear_object (&want);
	g_list_free (list);
	return same;
}

/* The palettes are static per compilation unit: compare values. */
/* palettes are static in the generated header: compare contents */
static gboolean
pal_eq (const GeditObsMdPalette *a, const GeditObsMdPalette *b)
{
	return g_strcmp0 (a->md_text, b->md_text) == 0 && g_strcmp0 (a->md_code_bg, b->md_code_bg) == 0 &&
	       g_strcmp0 (a->md_popup_bg, b->md_popup_bg) == 0 && g_strcmp0 (a->md_quote_bg, b->md_quote_bg) == 0 &&
	       g_strcmp0 (a->md_code_block_bg, b->md_code_block_bg) == 0;
}

static gboolean
is_obs_palette (void)
{
	const GeditObsMdPalette *p = gedit_obs_theme_get_md_palette (gedit_obs_theme_get_default ());
	return g_strcmp0 (p->md_link, gedit_obs_md_palette_obsidianite.md_link) == 0 &&
	       g_strcmp0 (p->md_code_bg, gedit_obs_md_palette_obsidianite.md_code_bg) == 0;
}

static gchar *
scheme_id (TeplBuffer *b)
{
	GtkSourceStyleScheme *s = gtk_source_buffer_get_style_scheme (GTK_SOURCE_BUFFER (b));
	return g_strdup (s != NULL ? gtk_source_style_scheme_get_id (s) : "(none)");
}

static gchar *
window_fg (GtkWidget *win)
{
	GtkStyleContext *sc = gtk_widget_get_style_context (win);
	GdkRGBA c;

	gtk_style_context_get_color (sc, gtk_style_context_get_state (sc), &c);
	return g_strdup_printf ("#%02x%02x%02x", (int) (c.red * 255 + .5), (int) (c.green * 255 + .5), (int) (c.blue * 255 + .5));
}

static gchar *
window_bg (GtkWidget *win)
{
	GtkStyleContext *sc = gtk_widget_get_style_context (win);
	GdkRGBA c;
	G_GNUC_BEGIN_IGNORE_DEPRECATIONS
	gtk_style_context_get_background_color (sc, gtk_style_context_get_state (sc), &c);
	G_GNUC_END_IGNORE_DEPRECATIONS
	return g_strdup_printf ("#%02x%02x%02x", (int) (c.red * 255 + .5), (int) (c.green * 255 + .5), (int) (c.blue * 255 + .5));
}

/* ---- 1.3.0: contrast of the text actually drawn (the CSS cascade decides
 * it, not only the tokens: 1.2.x drew the labels of info bar buttons in the
 * dark note color on dark buttons) */

static gdouble
lum (const GdkRGBA *c)
{
	gdouble v[3] = { c->red, c->green, c->blue };
	guint i;

	for (i = 0; i < 3; i++)
	{
		v[i] = v[i] <= 0.03928 ? v[i] / 12.92 : pow ((v[i] + 0.055) / 1.055, 2.4);
	}
	return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2];
}

static gdouble
ratio (const GdkRGBA *a, const GdkRGBA *b)
{
	gdouble x = lum (a);
	gdouble y = lum (b);

	return (MAX (x, y) + 0.05) / (MIN (x, y) + 0.05);
}

/* the color behind w: the first ancestor (w included) with an opaque enough
 * background; translucent ones are blended over it */
static GdkRGBA
background_of (GtkWidget *w)
{
	GdkRGBA stack[32];
	guint n = 0;
	GdkRGBA bg = { 0, 0, 0, 1 };
	GtkWidget *p;

	for (p = w; p != NULL && n < G_N_ELEMENTS (stack); p = gtk_widget_get_parent (p))
	{
		GtkStyleContext *sc = gtk_widget_get_style_context (p);
		GdkRGBA *c = NULL;

		gtk_style_context_get (sc, gtk_style_context_get_state (sc), "background-color", &c, NULL);
		if (c != NULL && c->alpha > 0.01)
		{
			stack[n++] = *c;
			if (c->alpha > 0.99)
			{
				gdk_rgba_free (c);
				break;
			}
		}
		g_clear_pointer (&c, gdk_rgba_free);
	}
	while (n > 0)
	{
		const GdkRGBA *c = &stack[--n];

		bg.red = c->red * c->alpha + bg.red * (1 - c->alpha);
		bg.green = c->green * c->alpha + bg.green * (1 - c->alpha);
		bg.blue = c->blue * c->alpha + bg.blue * (1 - c->alpha);
	}
	return bg;
}

static guint contrast_checked;
static guint contrast_failed;

static void
check_labels (GtkWidget *w,
              gpointer   data)
{
	const gchar *where = data;

	if (!gtk_widget_get_visible (w))
	{
		return;
	}
	if (GTK_IS_LABEL (w) && gtk_widget_is_sensitive (w) &&
	    *gtk_label_get_text (GTK_LABEL (w)) != '\0')
	{
		GtkStyleContext *sc = gtk_widget_get_style_context (w);
		GdkRGBA fg;
		GdkRGBA bg = background_of (w);
		gdouble r;

		gtk_style_context_get_color (sc, gtk_style_context_get_state (sc), &fg);
		r = ratio (&fg, &bg);
		contrast_checked++;
		if (r < 4.5)
		{
			contrast_failed++;
			g_printerr ("FAIL: contrast %.2f:1 < 4.5 for \"%s\" in %s (fg #%02x%02x%02x on #%02x%02x%02x)\n",
			            r, gtk_label_get_text (GTK_LABEL (w)), where,
			            (int) (fg.red * 255), (int) (fg.green * 255), (int) (fg.blue * 255),
			            (int) (bg.red * 255), (int) (bg.green * 255), (int) (bg.blue * 255));
		}
	}
	if (GTK_IS_CONTAINER (w))
	{
		gtk_container_forall (GTK_CONTAINER (w), check_labels, data);
	}
}

static GtkWidget *
contrast_window (void)
{
	static const GtkMessageType types[] = { GTK_MESSAGE_INFO, GTK_MESSAGE_WARNING, GTK_MESSAGE_QUESTION,
	                                        GTK_MESSAGE_ERROR, GTK_MESSAGE_OTHER };
	GtkWidget *win = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	GtkWidget *hb = gtk_header_bar_new ();
	GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
	GtkWidget *nb = gtk_notebook_new ();
	GtkWidget *sb = gtk_statusbar_new ();
	GtkWidget *lb = gtk_list_box_new ();
	guint i;

	gtk_header_bar_set_title (GTK_HEADER_BAR (hb), "DEVICE-TEST.md");
	gtk_header_bar_set_subtitle (GTK_HEADER_BAR (hb), "~/Documents/docs");
	gtk_header_bar_pack_start (GTK_HEADER_BAR (hb), gtk_button_new_with_label ("Open"));
	gtk_header_bar_pack_end (GTK_HEADER_BAR (hb), gtk_button_new_with_label ("Save"));
	gtk_window_set_titlebar (GTK_WINDOW (win), hb);
	for (i = 0; i < G_N_ELEMENTS (types); i++)
	{
		GtkWidget *bar = gtk_info_bar_new_with_buttons ("_Reload", 1, "_Ignore", 2, NULL);

		gtk_info_bar_set_message_type (GTK_INFO_BAR (bar), types[i]);
		gtk_container_add (GTK_CONTAINER (gtk_info_bar_get_content_area (GTK_INFO_BAR (bar))),
		                   gtk_label_new ("The file changed on disk."));
		gtk_box_pack_start (GTK_BOX (box), bar, FALSE, FALSE, 0);
	}
	gtk_notebook_append_page (GTK_NOTEBOOK (nb), gtk_label_new ("page"), gtk_label_new ("flake.nix"));
	gtk_notebook_append_page (GTK_NOTEBOOK (nb), gtk_label_new ("page 2"), gtk_label_new ("DEVICE-TEST.md"));
	gtk_box_pack_start (GTK_BOX (box), nb, TRUE, TRUE, 0);
	gtk_box_pack_start (GTK_BOX (box), gtk_button_new_with_label ("Button"), FALSE, FALSE, 0);
	gtk_box_pack_start (GTK_BOX (box), gtk_check_button_new_with_label ("Check"), FALSE, FALSE, 0);
	gtk_container_add (GTK_CONTAINER (lb), gtk_label_new ("Row"));
	gtk_box_pack_start (GTK_BOX (box), lb, FALSE, FALSE, 0);
	gtk_statusbar_push (GTK_STATUSBAR (sb), 0, "Ln 1, Col 1");
	gtk_box_pack_start (GTK_BOX (box), sb, FALSE, FALSE, 0);
	gtk_container_add (GTK_CONTAINER (win), box);
	gtk_widget_show_all (win);
	return win;
}

int
main (int argc, char **argv)
{
	GSettings *obs;
	GSettings *editor;
	TeplBuffer *b1;
	TeplBuffer *b2;
	GtkWidget *win;
	gchar *s;
	gchar *bg_system;
	gchar *bg;
	const gchar *user_scheme;
	gchar *user_scheme_copy;

	gtk_init (&argc, &argv);
	hdy_init ();
	tepl_init ();

	obs = g_settings_new (GEDIT_OBS_SCHEMA);
	editor = g_settings_new ("org.example.GeditObsidianite.preferences.editor");
	tepl_settings_provide_style_scheme_settings (tepl_settings_get_singleton (), editor,
	                                             "style-scheme-for-light-theme-variant",
	                                             "style-scheme-for-dark-theme-variant");

	g_settings_set_string (obs, GEDIT_OBS_KEY_UI_THEME, "system");
	/* explicit light variant: "system" follows the desktop, which may be dark */
	{
		GSettings *ui = g_settings_new ("org.example.GeditObsidianite.preferences.ui");

		g_settings_set_string (ui, "theme-variant", "light");
		g_object_unref (ui);
	}
	_gedit_obs_theme_init ();

	win = gtk_window_new (GTK_WINDOW_TOPLEVEL);
	gtk_widget_show (win);
	spin ();
	bg_system = window_bg (win);

	b1 = tepl_buffer_new ();
	_gedit_obs_theme_connect_buffer (b1);
	s = scheme_id (b1);
	user_scheme = gtk_source_style_scheme_get_id (gtk_source_buffer_get_style_scheme (GTK_SOURCE_BUFFER (b1)));
	user_scheme_copy = g_strdup (user_scheme);
	CHECK (g_strcmp0 (s, GEDIT_OBS_STYLE_SCHEME_ID) != 0, "system theme uses the user scheme, got %s", s);
	g_print ("system: scheme=%s window-bg=%s\n", s, bg_system);
	g_free (s);
	CHECK (!is_obs_palette (),
	       "system theme must not use the obsidianite markdown palette");

	/* Toggle on */
	g_settings_set_string (obs, GEDIT_OBS_KEY_UI_THEME, "obsidianite");
	spin ();
	s = scheme_id (b1);
	CHECK (g_strcmp0 (s, GEDIT_OBS_STYLE_SCHEME_ID) == 0, "obsidianite scheme applied, got %s", s);
	g_free (s);
	bg = window_bg (win);
	CHECK (g_strcmp0 (bg, GEDIT_OBS_COLOR_BASE) == 0, "obsidianite window bg, got %s", bg);
	g_print ("obsidianite: window-bg=%s\n", bg);
	g_free (bg);
	CHECK (is_obs_palette (),
	       "obsidianite markdown palette");
	CHECK (hdy_style_manager_get_dark (hdy_style_manager_get_default ()), "dark variant forced");
	/* 1.3.0: every label drawn under Obsidianite (and high contrast) is
	 * readable: ≥ 4.5:1 against what is behind it */
	{
		GtkWidget *cw = contrast_window ();
		guint pass;

		for (pass = 0; pass < 2; pass++)
		{
			g_settings_set_boolean (obs, GEDIT_OBS_KEY_HIGH_CONTRAST, pass == 1);
			spin ();
			contrast_checked = contrast_failed = 0;
			check_labels (gtk_window_get_titlebar (GTK_WINDOW (cw)), (gpointer) (pass ? "header bar (hc)" : "header bar"));
			check_labels (cw, (gpointer) (pass ? "window (hc)" : "window"));
			g_print ("contrast: %u labels checked, %u below 4.5:1%s\n", contrast_checked, contrast_failed,
			         pass ? " (high contrast)" : "");
			CHECK (contrast_checked >= 20 && contrast_failed == 0, "unreadable labels: %u of %u", contrast_failed, contrast_checked);
		}
		g_settings_set_boolean (obs, GEDIT_OBS_KEY_HIGH_CONTRAST, FALSE);
		spin ();
		gtk_widget_destroy (cw);
	}

	/* 1.3.4 (D-ICON-7): the dark logo on dark windows */
	CHECK (default_icon_is (GEDIT_OBS_APP_ICON_DARK),
	       "logo on dark windows: %s", gtk_window_get_default_icon_name ());

	/* 1.2: the UI text in its own (brighter) white; the high-contrast
	 * setting switches the whole theme to the brighter set */
	bg = window_fg (win);
	CHECK (g_strcmp0 (bg, GEDIT_OBS_COLOR_UI_FG) == 0, "obsidianite window fg, got %s", bg);
	g_free (bg);
	g_settings_set_boolean (obs, GEDIT_OBS_KEY_HIGH_CONTRAST, TRUE);
	spin ();
	bg = window_fg (win);
	CHECK (g_strcmp0 (bg, GEDIT_OBS_COLOR_UI_FG_HC) == 0, "high-contrast window fg, got %s", bg);
	g_free (bg);
	CHECK (gedit_obs_theme_is_high_contrast (gedit_obs_theme_get_default ()), "high contrast not on");
	{
		const GeditObsMdPalette *p = gedit_obs_theme_get_md_palette (gedit_obs_theme_get_default ());

		CHECK (g_strcmp0 (p->md_text, gedit_obs_md_palette_obsidianite_hc.md_text) == 0, "high-contrast markdown palette");
	}
	g_settings_set_boolean (obs, GEDIT_OBS_KEY_HIGH_CONTRAST, FALSE);
	spin ();
	bg = window_fg (win);
	CHECK (g_strcmp0 (bg, GEDIT_OBS_COLOR_UI_FG) == 0, "window fg after high contrast off, got %s", bg);
	g_free (bg);
	CHECK (is_obs_palette (), "obsidianite palette after high contrast off");

	b2 = tepl_buffer_new ();
	_gedit_obs_theme_connect_buffer (b2);
	s = scheme_id (b2);
	CHECK (g_strcmp0 (s, GEDIT_OBS_STYLE_SCHEME_ID) == 0, "new buffer gets obsidianite, got %s", s);
	g_free (s);

	/* While on, both scheme keys name the Obsidianite scheme. */
	s = g_settings_get_string (editor, "style-scheme-for-light-theme-variant");
	CHECK (g_strcmp0 (s, GEDIT_OBS_STYLE_SCHEME_ID) == 0, "light key while on: %s", s);
	g_free (s);
	s = g_settings_get_string (editor, "style-scheme-for-dark-theme-variant");
	CHECK (g_strcmp0 (s, GEDIT_OBS_STYLE_SCHEME_ID) == 0, "dark key while on: %s", s);
	g_free (s);

	/* Choosing another scheme (here in the dark list) turns the theme off:
	 * the native colors with that scheme, in the dark variant (T-THM-2). */
	g_settings_set_string (editor, "style-scheme-for-dark-theme-variant", "oblivion");
	spin ();
	CHECK (g_settings_get_enum (obs, GEDIT_OBS_KEY_UI_THEME) == GEDIT_OBS_UI_THEME_SYSTEM, "theme off after choosing a scheme");
	s = scheme_id (b1);
	CHECK (g_strcmp0 (s, "oblivion") == 0, "chosen scheme applied, got %s", s);
	g_free (s);
	CHECK (hdy_style_manager_get_dark (hdy_style_manager_get_default ()), "chosen in the dark list: dark variant");
	s = g_settings_get_string (editor, "style-scheme-for-light-theme-variant");
	CHECK (g_strcmp0 (s, user_scheme_copy) == 0, "light key restored to %s, got %s", user_scheme_copy, s);
	g_free (s);
	CHECK (!is_obs_palette (), "markdown palette reverted after choosing a scheme");

	/* Choosing the Obsidianite scheme (here in the light list) turns it on */
	g_settings_set_string (editor, "style-scheme-for-light-theme-variant", GEDIT_OBS_STYLE_SCHEME_ID);
	spin ();
	CHECK (g_settings_get_enum (obs, GEDIT_OBS_KEY_UI_THEME) == GEDIT_OBS_UI_THEME_OBSIDIANITE, "theme on after choosing obsidianite");
	CHECK (is_obs_palette (), "obsidianite palette after choosing obsidianite");
	s = g_settings_get_string (editor, "style-scheme-for-dark-theme-variant");
	CHECK (g_strcmp0 (s, GEDIT_OBS_STYLE_SCHEME_ID) == 0, "both keys obsidianite, dark is %s", s);
	g_free (s);
	s = g_settings_get_string (obs, GEDIT_OBS_KEY_NATIVE_SCHEME_DARK);
	CHECK (g_strcmp0 (s, "oblivion") == 0, "native dark scheme remembered: %s", s);
	g_free (s);

	/* 1.6.0 (D-THM-10): the variants are schemes of their own; choosing
	 * one applies the theme in that variant (window, text, Markdown) */
	{
		static const struct { const gchar *id; const gchar *name; const gchar *base; } vs[] = {
			{ "obsidianite-oled", "oled", "#000000" },
			{ "obsidianite-midnight", "midnight", "#0b0b10" },
			{ "obsidianite", "obsidianite", NULL },
		};
		guint k;

		for (k = 0; k < G_N_ELEMENTS (vs); k++)
		{
			const GeditObsThemeColors *tc;
			GtkWidget *cw;
			guint pass;

			g_settings_set_string (editor, "style-scheme-for-dark-theme-variant", vs[k].id);
			spin ();
			s = g_settings_get_string (obs, GEDIT_OBS_KEY_VARIANT);
			CHECK (g_strcmp0 (s, vs[k].name) == 0, "variant %s set, got %s", vs[k].name, s);
			g_free (s);
			CHECK (g_settings_get_enum (obs, GEDIT_OBS_KEY_UI_THEME) == GEDIT_OBS_UI_THEME_OBSIDIANITE, "theme stays on (%s)", vs[k].name);
			s = g_settings_get_string (editor, "style-scheme-for-light-theme-variant");
			CHECK (g_strcmp0 (s, vs[k].id) == 0, "both keys %s, light is %s", vs[k].id, s);
			g_free (s);
			s = scheme_id (b1);
			CHECK (g_strcmp0 (s, vs[k].id) == 0, "buffer scheme %s, got %s", vs[k].id, s);
			g_free (s);
			tc = gedit_obs_theme_get_colors (gedit_obs_theme_get_default ());
			bg = window_bg (win);
			CHECK (g_strcmp0 (bg, tc->base) == 0 && (vs[k].base == NULL || g_strcmp0 (bg, vs[k].base) == 0),
			       "%s window bg %s, got %s", vs[k].name, tc->base, bg);
			g_free (bg);
			CHECK (pal_eq (gedit_obs_theme_get_md_palette (gedit_obs_theme_get_default ()), gedit_obs_variant_palettes[k == 0 ? 4 : k == 1 ? 2 : 0]),
			       "%s markdown palette", vs[k].name);
			s = g_settings_get_string (obs, GEDIT_OBS_KEY_NATIVE_SCHEME_DARK);
			CHECK (g_strcmp0 (s, "oblivion") == 0, "native dark scheme kept (%s): %s", vs[k].name, s);
			g_free (s);
			/* every label readable in the variant, normal and high contrast */
			cw = contrast_window ();
			for (pass = 0; pass < 2; pass++)
			{
				g_settings_set_boolean (obs, GEDIT_OBS_KEY_HIGH_CONTRAST, pass == 1);
				spin ();
				contrast_checked = contrast_failed = 0;
				check_labels (gtk_window_get_titlebar (GTK_WINDOW (cw)), (gpointer) vs[k].name);
				check_labels (cw, (gpointer) vs[k].name);
				CHECK (contrast_checked >= 20 && contrast_failed == 0, "%s%s: unreadable labels: %u of %u",
				       vs[k].name, pass ? " (hc)" : "", contrast_failed, contrast_checked);
			}
			CHECK (pal_eq (gedit_obs_theme_get_md_palette (gedit_obs_theme_get_default ()), gedit_obs_variant_palettes[(k == 0 ? 2 : k == 1 ? 1 : 0) * 2 + 1]),
			       "%s high-contrast palette", vs[k].name);
			g_settings_set_boolean (obs, GEDIT_OBS_KEY_HIGH_CONTRAST, FALSE);
			spin ();
			gtk_widget_destroy (cw);
		}
	}

	/* The light variant turns it off: reverts cleanly to the user's
	 * schemes (here the light one). */
	{
		GSettings *ui = g_settings_new ("org.example.GeditObsidianite.preferences.ui");

		g_settings_set_string (ui, "theme-variant", "light");
		spin ();
		g_object_unref (ui);
	}
	CHECK (g_settings_get_enum (obs, GEDIT_OBS_KEY_UI_THEME) == GEDIT_OBS_UI_THEME_SYSTEM, "theme off with the light variant");
	s = scheme_id (b1);
	CHECK (g_strcmp0 (s, user_scheme_copy) == 0, "reverted to user scheme %s, got %s", user_scheme_copy, s);
	g_print ("reverted: scheme=%s\n", s);
	g_free (s);
	s = scheme_id (b2);
	CHECK (g_strcmp0 (s, GEDIT_OBS_STYLE_SCHEME_ID) != 0, "second buffer reverted, got %s", s);
	g_free (s);
	s = g_settings_get_string (editor, "style-scheme-for-dark-theme-variant");
	CHECK (g_strcmp0 (s, "oblivion") == 0, "dark key restored: %s", s);
	g_free (s);
	CHECK (!is_obs_palette (), "markdown palette reverted");
	CHECK (!hdy_style_manager_get_dark (hdy_style_manager_get_default ()), "light variant restored");
	/* 1.3.4 (D-ICON-7): the light logo on light windows */
	CHECK (default_icon_is (GEDIT_OBS_APP_ICON_LIGHT),
	       "logo on light windows: %s", gtk_window_get_default_icon_name ());
	bg = window_bg (win);
	CHECK (g_strcmp0 (bg, bg_system) == 0, "window bg reverted: %s vs %s", bg, bg_system);
	g_free (bg);

	(void) user_scheme;
	g_free (user_scheme_copy);
	g_object_unref (b1);
	g_object_unref (b2);
	_gedit_obs_theme_shutdown ();

	/* Startup with the theme on: Tepl's theme-variant handling is deferred
	 * (one theme switch instead of two, D-PERF-3) and installed when the
	 * theme is turned off. */
	{
		GSettings *ui = g_settings_new ("org.example.GeditObsidianite.preferences.ui");

		g_settings_set_string (ui, "theme-variant", "system");
		g_settings_set_string (obs, GEDIT_OBS_KEY_UI_THEME, "obsidianite");
		_gedit_obs_theme_handle_theme_variant (tepl_settings_get_singleton (), ui, "theme-variant");
		CHECK (hdy_style_manager_get_dark (hdy_style_manager_get_default ()), "startup: dark before init");
		_gedit_obs_theme_init ();
		spin ();
		CHECK (hdy_style_manager_get_dark (hdy_style_manager_get_default ()), "startup: dark after init");
		g_settings_set_string (ui, "theme-variant", "dark");
		spin ();
		CHECK (hdy_style_manager_get_dark (hdy_style_manager_get_default ()) &&
		       g_settings_get_enum (obs, GEDIT_OBS_KEY_UI_THEME) == GEDIT_OBS_UI_THEME_OBSIDIANITE,
		       "startup: dark variant keeps the theme");
		/* the light variant chooses the native light colors */
		g_settings_set_string (ui, "theme-variant", "light");
		spin ();
		CHECK (g_settings_get_enum (obs, GEDIT_OBS_KEY_UI_THEME) == GEDIT_OBS_UI_THEME_SYSTEM, "startup: light variant turns the theme off");
		CHECK (!hdy_style_manager_get_dark (hdy_style_manager_get_default ()), "startup: light variant after off");
		g_settings_set_string (ui, "theme-variant", "dark");
		spin ();
		CHECK (hdy_style_manager_get_dark (hdy_style_manager_get_default ()), "startup: Tepl follows the variant after off");
		g_settings_set_string (ui, "theme-variant", "system");
		spin ();
		_gedit_obs_theme_shutdown ();
		g_object_unref (ui);
	}

	/* app.theme: Obsidianite or the native colors (follow system, light, dark) */
	{
		GSettings *ui = g_settings_new ("org.example.GeditObsidianite.preferences.ui");
		GSimpleActionGroup *group = g_simple_action_group_new ();
		GVariant *state;
		gchar *v;

		g_settings_set_string (ui, "theme-variant", "light");
		g_settings_set_string (obs, GEDIT_OBS_KEY_UI_THEME, "system");
		_gedit_obs_theme_init ();
		_gedit_obs_theme_add_actions (G_ACTION_MAP (group));
		state = g_action_group_get_action_state (G_ACTION_GROUP (group), "theme");
		CHECK (g_strcmp0 (g_variant_get_string (state, NULL), "light") == 0, "action: initial state %s",
		       g_variant_get_string (state, NULL));
		g_variant_unref (state);

		g_action_group_change_action_state (G_ACTION_GROUP (group), "theme", g_variant_new_string ("dark"));
		spin ();
		CHECK (hdy_style_manager_get_dark (hdy_style_manager_get_default ()) && !is_obs_palette (), "action: native dark");
		v = g_settings_get_string (ui, "theme-variant");
		CHECK (g_strcmp0 (v, "dark") == 0, "action: variant %s", v);
		g_free (v);

		g_action_group_change_action_state (G_ACTION_GROUP (group), "theme", g_variant_new_string ("obsidianite"));
		spin ();
		CHECK (is_obs_palette () && hdy_style_manager_get_dark (hdy_style_manager_get_default ()), "action: obsidianite");

		g_action_group_change_action_state (G_ACTION_GROUP (group), "theme", g_variant_new_string ("light"));
		spin ();
		CHECK (!is_obs_palette () && !hdy_style_manager_get_dark (hdy_style_manager_get_default ()), "action: native light");

		/* the state follows the settings (Preferences dialog) */
		g_settings_set_string (obs, GEDIT_OBS_KEY_UI_THEME, "obsidianite");
		spin ();
		state = g_action_group_get_action_state (G_ACTION_GROUP (group), "theme");
		CHECK (g_strcmp0 (g_variant_get_string (state, NULL), "obsidianite") == 0, "action: state follows setting");
		g_variant_unref (state);

		g_action_group_change_action_state (G_ACTION_GROUP (group), "theme", g_variant_new_string ("system"));
		spin ();
		v = g_settings_get_string (ui, "theme-variant");
		CHECK (g_strcmp0 (v, "system") == 0 && !is_obs_palette (), "action: follow system (%s)", v);
		g_free (v);
		g_print ("action: obsidianite/system/light/dark ok=%s\n", fails == 0 ? "yes" : "no");

		_gedit_obs_theme_shutdown ();
		g_object_unref (group);
		g_object_unref (ui);
	}

	gtk_widget_destroy (win);
	g_object_unref (obs);
	g_object_unref (editor);
	g_free (bg_system);

	g_print ("T-THM-1 %s\n", fails == 0 ? "PASS" : "FAIL");
	return fails == 0 ? 0 : 1;
}
