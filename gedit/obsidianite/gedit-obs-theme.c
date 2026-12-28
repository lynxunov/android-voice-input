/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#include "gedit-obs-theme.h"
#include <handy.h>
#include "gedit-obs-settings.h"
#include "gedit-settings.h"

#define CSS_RESOURCE_DIR "/org/example/GeditObsidianite/obsidianite/"

struct _GeditObsTheme
{
	GObject parent_instance;

	GSettings *settings;
	GSettings *ui_settings;
	GSettings *editor_settings;
	GtkCssProvider *css;
	GSList *buffers;           /* weak pointers to TeplBuffer */
	gchar *cur_light;          /* style scheme keys, as last seen */
	gchar *cur_dark;

	gint variant;              /* index into gedit_obs_variant_* (1.6.0) */
	gint css_variant;          /* variant of the loaded stylesheet */

	guint css_installed : 1;
	guint css_loaded : 1;
	guint obsidianite : 1;
	guint high_contrast : 1;
	guint syncing : 1;
};

#define EDITOR_SCHEMA         "org.example.GeditObsidianite.preferences.editor"
#define KEY_SCHEME_LIGHT      "style-scheme-for-light-theme-variant"
#define KEY_SCHEME_DARK       "style-scheme-for-dark-theme-variant"

enum
{
	SIGNAL_CHANGED,
	N_SIGNALS
};

static guint signals[N_SIGNALS];
static GeditObsTheme *singleton = NULL;

/* Theme-variant handling deferred while the Obsidianite theme is on (see
 * _gedit_obs_theme_handle_theme_variant()). */
static TeplSettings *deferred_tepl_settings = NULL;
static GSettings *deferred_variant_settings = NULL;
static gchar *deferred_variant_key = NULL;

static gboolean
hand_theme_variant_to_tepl (void)
{
	if (deferred_tepl_settings == NULL)
	{
		return FALSE;
	}

	/* Applies the configured variant and follows its changes from now on. */
	tepl_settings_handle_theme_variant (deferred_tepl_settings,
	                                    deferred_variant_settings,
	                                    deferred_variant_key);
	g_clear_object (&deferred_tepl_settings);
	g_clear_object (&deferred_variant_settings);
	g_clear_pointer (&deferred_variant_key, g_free);
	return TRUE;
}

G_DEFINE_TYPE (GeditObsTheme, gedit_obs_theme, G_TYPE_OBJECT)

/* 1.6.0: the variants of the theme (Obsidianite, Midnight, OLED Black) are
 * style schemes of their own; choosing any of them applies the theme with
 * that variant (D-THM-10) */
static gint
variant_of_scheme (const gchar *id)
{
	gint i;

	for (i = 0; id != NULL && i < GEDIT_OBS_N_VARIANTS; i++)
	{
		if (g_str_equal (id, gedit_obs_variant_scheme_ids[i]))
		{
			return i;
		}
	}
	return -1;
}

static gboolean
is_obs_scheme (const gchar *id)
{
	return variant_of_scheme (id) >= 0;
}

static gint
variant_setting (GSettings *settings)
{
	gchar *name = g_settings_get_string (settings, GEDIT_OBS_KEY_VARIANT);
	gint i;
	gint v = 0;

	for (i = 0; i < GEDIT_OBS_N_VARIANTS; i++)
	{
		if (g_strcmp0 (name, gedit_obs_variant_names[i]) == 0)
		{
			v = i;
		}
	}
	g_free (name);
	return v;
}

static const gchar *
current_scheme_id (GeditObsTheme *self)
{
	return gedit_obs_variant_scheme_ids[CLAMP (self->variant, 0, GEDIT_OBS_N_VARIANTS - 1)];
}

/* the variant of a scheme id known to be one of ours */
static gint
obs_variant (const gchar *id)
{
	gint v = variant_of_scheme (id);

	return CLAMP (v, 0, GEDIT_OBS_N_VARIANTS - 1);
}

/* The Obsidianite stylesheet is written against GTK's built-in Adwaita
 * theme. Desktop themes (e.g. Zorin, Yaru, Arc) style widgets with their own
 * images, borders and selectors that the stylesheet cannot fully override,
 * so while the theme is on this process uses Adwaita as base. With the native
 * colors in dark mode, a desktop theme without a dark variant would give a
 * light window around a dark text area: Adwaita is used then too. Otherwise
 * the desktop's theme is used (D-THM-4). */
static gboolean base_theme_forced = FALSE;
static gchar *desktop_theme_name = NULL;

static gboolean
theme_has_dark_variant (const gchar *name)
{
	const gchar * const *data_dirs;
	gchar *path;
	gboolean found = FALSE;
	guint i;

	if (name == NULL || g_str_equal (name, "Adwaita") || g_str_equal (name, "HighContrast"))
	{
		return name != NULL;
	}
	path = g_build_filename (g_get_user_data_dir (), "themes", name, "gtk-3.0", "gtk-dark.css", NULL);
	found = g_file_test (path, G_FILE_TEST_EXISTS);
	g_free (path);
	if (!found)
	{
		path = g_build_filename (g_get_home_dir (), ".themes", name, "gtk-3.0", "gtk-dark.css", NULL);
		found = g_file_test (path, G_FILE_TEST_EXISTS);
		g_free (path);
	}
	data_dirs = g_get_system_data_dirs ();
	for (i = 0; !found && data_dirs[i] != NULL; i++)
	{
		path = g_build_filename (data_dirs[i], "themes", name, "gtk-3.0", "gtk-dark.css", NULL);
		found = g_file_test (path, G_FILE_TEST_EXISTS);
		g_free (path);
	}
	return found;
}

static gboolean base_theme_wanted = FALSE;
static gulong theme_name_handler = 0;

static void
apply_forced_theme_name (GtkSettings *gs)
{
	gchar *name = NULL;

	g_object_get (gs, "gtk-theme-name", &name, NULL);
	if (g_strcmp0 (name, "Adwaita") != 0)
	{
		g_free (desktop_theme_name);
		desktop_theme_name = name;
		name = NULL;
		base_theme_forced = TRUE;
		g_object_set (gs, "gtk-theme-name", "Adwaita", NULL);
	}
	g_free (name);
}

/* libhandy's style manager resets gtk-theme-name whenever it updates (to
 * undo its high-contrast theme), so the forced name is re-applied */
static void
theme_name_notify_cb (GtkSettings *gs,
                      GParamSpec  *pspec,
                      gpointer     user_data)
{
	if (base_theme_wanted)
	{
		apply_forced_theme_name (gs);
	}
}

static void
force_base_theme (gboolean on)
{
	GtkSettings *gs = gtk_settings_get_default ();

	if (gs == NULL || g_getenv ("GTK_THEME") != NULL)
	{
		return;
	}
	if (theme_name_handler == 0)
	{
		theme_name_handler = g_signal_connect (gs, "notify::gtk-theme-name",
		                                       G_CALLBACK (theme_name_notify_cb), NULL);
	}
	base_theme_wanted = on;
	if (on)
	{
		apply_forced_theme_name (gs);
	}
	else if (base_theme_forced)
	{
		base_theme_forced = FALSE;
		gtk_settings_reset_property (gs, "gtk-theme-name");
		g_clear_pointer (&desktop_theme_name, g_free);
	}
}

/* native colors: Adwaita only when dark is wanted and the desktop theme has
 * no dark variant */
static void
update_native_base_theme (void)
{
	GtkSettings *gs = gtk_settings_get_default ();
	gchar *name = NULL;
	gboolean need;

	if (gs == NULL)
	{
		return;
	}
	if (!hdy_style_manager_get_dark (hdy_style_manager_get_default ()))
	{
		force_base_theme (FALSE);
		return;
	}
	if (base_theme_forced)
	{
		name = g_strdup (desktop_theme_name);
	}
	else
	{
		g_object_get (gs, "gtk-theme-name", &name, NULL);
	}
	need = !theme_has_dark_variant (name);
	g_free (name);
	force_base_theme (need);
}

static void
gedit_obs_theme_dispose (GObject *object)
{
	GeditObsTheme *self = GEDIT_OBS_THEME (object);
	GSList *l;

	for (l = self->buffers; l != NULL; l = l->next)
	{
		if (l->data != NULL)
		{
			g_object_remove_weak_pointer (G_OBJECT (l->data), &l->data);
		}
	}
	g_clear_pointer (&self->buffers, g_slist_free);

	/* At shutdown the provider stays attached to the screen: removing it
	 * would restyle widgets that are being destroyed. The screen keeps its
	 * own reference.
	 */
	g_clear_object (&self->css);
	g_clear_object (&self->settings);
	g_clear_object (&self->ui_settings);
	g_clear_object (&self->editor_settings);
	g_clear_pointer (&self->cur_light, g_free);
	g_clear_pointer (&self->cur_dark, g_free);

	G_OBJECT_CLASS (gedit_obs_theme_parent_class)->dispose (object);
}

static void
gedit_obs_theme_class_init (GeditObsThemeClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->dispose = gedit_obs_theme_dispose;

	signals[SIGNAL_CHANGED] =
		g_signal_new ("changed",
		              G_TYPE_FROM_CLASS (klass),
		              G_SIGNAL_RUN_LAST,
		              0, NULL, NULL, NULL,
		              G_TYPE_NONE, 0);
}

static void
gedit_obs_theme_init (GeditObsTheme *self)
{
}

static void
apply_buffer (GeditObsTheme *self,
              TeplBuffer    *buffer)
{
	if (self->obsidianite)
	{
		GtkSourceStyleSchemeManager *manager = gtk_source_style_scheme_manager_get_default ();
		GtkSourceStyleScheme *scheme = gtk_source_style_scheme_manager_get_scheme (manager, current_scheme_id (self));

		if (scheme != NULL)
		{
			/* Detach the buffer from the user's scheme setting while
			 * the theme is on; reconnected when it is turned off.
			 */
			g_signal_handlers_disconnect_matched (tepl_settings_get_singleton (),
			                                      G_SIGNAL_MATCH_DATA,
			                                      0, 0, NULL, NULL, buffer);
			gtk_source_buffer_set_style_scheme (GTK_SOURCE_BUFFER (buffer), scheme);
			return;
		}

		g_warning ("Obsidianite style scheme not found; using the configured scheme.");
	}

	tepl_buffer_connect_style_scheme_settings (buffer);
}

/* Tepl's own mapping of the theme-variant setting, used when the theme is off. */
static void
restore_color_scheme (GeditObsTheme *self)
{
	HdyStyleManager *sm = hdy_style_manager_get_default ();
	HdyColorScheme cs = HDY_COLOR_SCHEME_PREFER_LIGHT;

	switch (g_settings_get_enum (self->ui_settings, GEDIT_SETTINGS_THEME_VARIANT))
	{
		case TEPL_SETTINGS_THEME_VARIANT_SYSTEM:
			if (!hdy_style_manager_get_system_supports_color_schemes (sm))
			{
				cs = HDY_COLOR_SCHEME_FORCE_LIGHT;
			}
			break;
		case TEPL_SETTINGS_THEME_VARIANT_LIGHT:
			cs = HDY_COLOR_SCHEME_FORCE_LIGHT;
			break;
		case TEPL_SETTINGS_THEME_VARIANT_DARK:
			cs = HDY_COLOR_SCHEME_FORCE_DARK;
			break;
		default:
			break;
	}

	hdy_style_manager_set_color_scheme (sm, cs);
}

static void
apply (GeditObsTheme *self)
{
	GdkScreen *screen = gdk_screen_get_default ();
	GSList *l;

	self->obsidianite = g_settings_get_enum (self->settings, GEDIT_OBS_KEY_UI_THEME) == GEDIT_OBS_UI_THEME_OBSIDIANITE;
	self->variant = variant_setting (self->settings);
	{
		gboolean hc = g_settings_get_boolean (self->settings, GEDIT_OBS_KEY_HIGH_CONTRAST);

		/* the colors of the window: the variant, normal or high contrast */
		if (hc != self->high_contrast || self->variant != self->css_variant || !self->css_loaded)
		{
			gchar *res = g_strconcat (CSS_RESOURCE_DIR, current_scheme_id (self),
			                          hc ? "-hc.css" : ".css", NULL);

			gtk_css_provider_load_from_resource (self->css, res);
			g_free (res);
			self->high_contrast = hc;
			self->css_variant = self->variant;
			self->css_loaded = TRUE;
		}
	}

	if (self->obsidianite)
	{
		hdy_style_manager_set_color_scheme (hdy_style_manager_get_default (), HDY_COLOR_SCHEME_FORCE_DARK);
		force_base_theme (TRUE);

		if (!self->css_installed && screen != NULL)
		{
			gtk_style_context_add_provider_for_screen (screen,
			                                           GTK_STYLE_PROVIDER (self->css),
			                                           GTK_STYLE_PROVIDER_PRIORITY_APPLICATION + 1);
			self->css_installed = TRUE;
		}
	}
	else
	{
		if (self->css_installed && screen != NULL)
		{
			gtk_style_context_remove_provider_for_screen (screen, GTK_STYLE_PROVIDER (self->css));
			self->css_installed = FALSE;
		}
		force_base_theme (FALSE);
		if (!hand_theme_variant_to_tepl ())
		{
			restore_color_scheme (self);
		}
		update_native_base_theme ();
	}

	for (l = self->buffers; l != NULL; l = l->next)
	{
		if (l->data != NULL)
		{
			apply_buffer (self, l->data);
		}
	}

	g_signal_emit (self, signals[SIGNAL_CHANGED], 0);
}

/* ----------------------------------------- Obsidianite as a color scheme --- */

/* The Obsidianite theme is chosen like any color scheme (Preferences → Fonts
 * & Colors, or View → Theme). While it is on, both style scheme keys name
 * the "obsidianite" scheme; the schemes chosen before are kept in
 * native-style-scheme-light/dark and given back when another scheme or a
 * native theme is chosen (D-THM-6). */

static void
remember_native (GeditObsTheme *self,
                 gboolean       dark,
                 const gchar   *id)
{
	if (id != NULL && id[0] != '\0' && !is_obs_scheme (id))
	{
		g_settings_set_string (self->settings,
		                       dark ? GEDIT_OBS_KEY_NATIVE_SCHEME_DARK : GEDIT_OBS_KEY_NATIVE_SCHEME_LIGHT,
		                       id);
	}
}

static gchar *
native_scheme (GeditObsTheme *self,
               gboolean       dark)
{
	gchar *id = g_settings_get_string (self->settings,
	                                   dark ? GEDIT_OBS_KEY_NATIVE_SCHEME_DARK : GEDIT_OBS_KEY_NATIVE_SCHEME_LIGHT);
	GtkSourceStyleSchemeManager *manager = gtk_source_style_scheme_manager_get_default ();

	if (id == NULL || id[0] == '\0' || is_obs_scheme (id) ||
	    gtk_source_style_scheme_manager_get_scheme (manager, id) == NULL)
	{
		g_free (id);
		id = g_strdup (dark ? "solarized-dark" : "tango");
	}
	return id;
}

static void
set_scheme_key (GeditObsTheme *self,
                gboolean       dark,
                const gchar   *id)
{
	gchar **cur = dark ? &self->cur_dark : &self->cur_light;

	g_free (*cur);
	*cur = g_strdup (id);
	g_settings_set_string (self->editor_settings, dark ? KEY_SCHEME_DARK : KEY_SCHEME_LIGHT, id);
}

/* both keys to "obsidianite", the previous schemes remembered */
static void
schemes_to_obsidianite (GeditObsTheme *self)
{
	gboolean dark;

	if (self->editor_settings == NULL)
	{
		return;
	}
	self->syncing = TRUE;
	for (dark = FALSE; dark <= TRUE; dark++)
	{
		gchar *id = g_settings_get_string (self->editor_settings, dark ? KEY_SCHEME_DARK : KEY_SCHEME_LIGHT);

		if (g_strcmp0 (id, current_scheme_id (self)) != 0)
		{
			remember_native (self, dark, id);
			set_scheme_key (self, dark, current_scheme_id (self));
		}
		g_free (id);
	}
	self->syncing = FALSE;
}

/* keys that name "obsidianite" back to the remembered schemes */
static void
schemes_to_native (GeditObsTheme *self)
{
	gboolean dark;

	if (self->editor_settings == NULL)
	{
		return;
	}
	self->syncing = TRUE;
	for (dark = FALSE; dark <= TRUE; dark++)
	{
		gchar *id = g_settings_get_string (self->editor_settings, dark ? KEY_SCHEME_DARK : KEY_SCHEME_LIGHT);

		if (is_obs_scheme (id))
		{
			gchar *native = native_scheme (self, dark);

			set_scheme_key (self, dark, native);
			g_free (native);
		}
		g_free (id);
	}
	self->syncing = FALSE;
}

static void
scheme_key_changed_cb (GSettings     *settings,
                       const gchar   *key,
                       GeditObsTheme *self)
{
	gboolean dark = g_strcmp0 (key, KEY_SCHEME_DARK) == 0;
	gchar **cur = dark ? &self->cur_dark : &self->cur_light;
	gchar *val = g_settings_get_string (settings, key);
	gboolean was_obsidianite = is_obs_scheme (*cur);

	g_free (*cur);
	*cur = g_strdup (val);
	if (self->syncing)
	{
		g_free (val);
		return;
	}

	if (is_obs_scheme (val))
	{
		/* Obsidianite (one of its variants) chosen in a color scheme list */
		const gchar *vname = gedit_obs_variant_names[obs_variant (val)];
		gchar *cur_v = g_settings_get_string (self->settings, GEDIT_OBS_KEY_VARIANT);

		if (g_strcmp0 (cur_v, vname) != 0)
		{
			/* the variant handler moves both keys and applies it */
			self->variant = obs_variant (val);
			g_settings_set_string (self->settings, GEDIT_OBS_KEY_VARIANT, vname);
		}
		g_free (cur_v);
		if (!self->obsidianite)
		{
			g_settings_set_enum (self->settings, GEDIT_OBS_KEY_UI_THEME, GEDIT_OBS_UI_THEME_OBSIDIANITE);
		}
		else
		{
			schemes_to_obsidianite (self);
		}
	}
	else
	{
		remember_native (self, dark, val);
		if (was_obsidianite || self->obsidianite)
		{
			/* another scheme chosen: the native colors, with that
			 * scheme; chosen in the dark list, it is shown in dark */
			if (dark && g_settings_get_enum (self->ui_settings, GEDIT_SETTINGS_THEME_VARIANT) != TEPL_SETTINGS_THEME_VARIANT_DARK)
			{
				g_settings_set_enum (self->ui_settings, GEDIT_SETTINGS_THEME_VARIANT, TEPL_SETTINGS_THEME_VARIANT_DARK);
			}
			if (self->obsidianite)
			{
				g_settings_set_enum (self->settings, GEDIT_OBS_KEY_UI_THEME, GEDIT_OBS_UI_THEME_SYSTEM);
			}
			else
			{
				schemes_to_native (self);
			}
		}
	}
	g_free (val);
}


static void
high_contrast_changed_cb (GSettings     *settings,
                          const gchar   *key,
                          GeditObsTheme *self)
{
	apply (self);
}

static void
variant_changed_cb (GSettings     *settings,
                    const gchar   *key,
                    GeditObsTheme *self)
{
	self->variant = variant_setting (self->settings);
	if (self->obsidianite)
	{
		schemes_to_obsidianite (self);
	}
	apply (self);
}

static void
ui_theme_changed_cb (GSettings     *settings,
                     const gchar   *key,
                     GeditObsTheme *self)
{
	if (g_settings_get_enum (self->settings, GEDIT_OBS_KEY_UI_THEME) == GEDIT_OBS_UI_THEME_OBSIDIANITE)
	{
		schemes_to_obsidianite (self);
	}
	else
	{
		schemes_to_native (self);
	}
	apply (self);
}

static void
theme_variant_changed_cb (GSettings     *settings,
                          const gchar   *key,
                          GeditObsTheme *self)
{
	if (!self->obsidianite)
	{
		return;
	}
	/* Obsidianite is dark: choosing the light variant chooses the native
	 * light colors */
	if (g_settings_get_enum (self->ui_settings, GEDIT_SETTINGS_THEME_VARIANT) == TEPL_SETTINGS_THEME_VARIANT_LIGHT)
	{
		g_settings_set_enum (self->settings, GEDIT_OBS_KEY_UI_THEME, GEDIT_OBS_UI_THEME_SYSTEM);
		return;
	}
	/* Tepl applies the variant on the same signal; keep dark while on. */
	hdy_style_manager_set_color_scheme (hdy_style_manager_get_default (), HDY_COLOR_SCHEME_FORCE_DARK);
}

/* The application's logo follows the windows' variant (1.2.1; 1.3.4,
 * D-ICON-7: the redrawn logos are made for their own mode): the dark logo
 * on dark windows, the light logo on light windows. The default icon
 * of GTK is used by every window without an icon of its own. */
static void
update_app_icon (void)
{
	/* 1.3.2 (D-ICON-5): a few sizes, each one exact, rather than the icon
	 * name: GTK would load every installed size (13 since 1.3.2) for the
	 * window's icon list. Window managers take the size nearest to theirs
	 * (Mutter: 96 px → from 128) and scale it. */
	static const gint sizes[] = { 16, 24, 32, 48, 64, 128, 256 };
	const gchar *name = gedit_obs_theme_get_app_icon_name ();
	GtkIconTheme *theme = gtk_icon_theme_get_default ();
	GList *list = NULL;
	guint i;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++)
	{
		GdkPixbuf *p = gtk_icon_theme_load_icon (theme, name, sizes[i], GTK_ICON_LOOKUP_FORCE_SIZE, NULL);

		if (p != NULL)
		{
			list = g_list_append (list, p);
		}
	}
	if (list != NULL)
	{
		gtk_window_set_default_icon_list (list);
		g_list_free_full (list, g_object_unref);
	}
	else
	{
		/* not installed (tests, a build tree): the name, as before */
		gtk_window_set_default_icon_name (name);
	}
}

static void
dark_notify_cb (HdyStyleManager *sm,
                GParamSpec      *pspec,
                GeditObsTheme   *self)
{
	if (!self->obsidianite)
	{
		update_native_base_theme ();
	}
	update_app_icon ();
	g_signal_emit (self, signals[SIGNAL_CHANGED], 0);
}

static void
add_styles_search_path (void)
{
	GtkSourceStyleSchemeManager *manager = gtk_source_style_scheme_manager_get_default ();
	const gchar *override = g_getenv ("GEDIT_OBSIDIANITE_STYLES_DIR");

	gtk_source_style_scheme_manager_append_search_path (manager, GEDIT_OBS_STYLES_DIR);
	if (override != NULL && g_path_is_absolute (override))
	{
		gtk_source_style_scheme_manager_prepend_search_path (manager, override);
	}
}

void
_gedit_obs_theme_init (void)
{
	if (singleton != NULL)
	{
		return;
	}

	singleton = g_object_new (GEDIT_TYPE_OBS_THEME, NULL);
	singleton->settings = g_settings_new (GEDIT_OBS_SCHEMA);
	singleton->ui_settings = g_settings_new ("org.example.GeditObsidianite.preferences.ui");
	singleton->editor_settings = g_settings_new (EDITOR_SCHEMA);
	singleton->css = gtk_css_provider_new ();
	singleton->variant = variant_setting (singleton->settings);
	singleton->css_variant = -1;
	/* loaded by apply() (variant, normal or high contrast) */

	add_styles_search_path ();

	/* the scheme keys follow the theme setting (from 1.0.x, a key could
	 * name "obsidianite" with the theme off) */
	singleton->cur_light = g_settings_get_string (singleton->editor_settings, KEY_SCHEME_LIGHT);
	singleton->cur_dark = g_settings_get_string (singleton->editor_settings, KEY_SCHEME_DARK);
	if (g_settings_get_enum (singleton->settings, GEDIT_OBS_KEY_UI_THEME) == GEDIT_OBS_UI_THEME_OBSIDIANITE)
	{
		schemes_to_obsidianite (singleton);
	}
	else
	{
		schemes_to_native (singleton);
	}
	g_signal_connect (singleton->editor_settings, "changed::" KEY_SCHEME_LIGHT,
	                  G_CALLBACK (scheme_key_changed_cb), singleton);
	g_signal_connect (singleton->editor_settings, "changed::" KEY_SCHEME_DARK,
	                  G_CALLBACK (scheme_key_changed_cb), singleton);

	g_signal_connect (singleton->settings, "changed::" GEDIT_OBS_KEY_UI_THEME,
	                  G_CALLBACK (ui_theme_changed_cb), singleton);
	g_signal_connect (singleton->settings, "changed::" GEDIT_OBS_KEY_HIGH_CONTRAST,
	                  G_CALLBACK (high_contrast_changed_cb), singleton);
	g_signal_connect (singleton->settings, "changed::" GEDIT_OBS_KEY_VARIANT,
	                  G_CALLBACK (variant_changed_cb), singleton);
	g_signal_connect_after (singleton->ui_settings, "changed::" GEDIT_SETTINGS_THEME_VARIANT,
	                        G_CALLBACK (theme_variant_changed_cb), singleton);
	g_signal_connect_object (hdy_style_manager_get_default (), "notify::dark",
	                         G_CALLBACK (dark_notify_cb), singleton, 0);

	apply (singleton);
	update_app_icon ();
}

/**
 * gedit_obs_theme_get_app_icon_name:
 *
 * Returns: the icon name of the application's logo for the current
 * variant of the windows: the dark logo while they are dark, the light
 * logo while they are light (1.3.4, D-ICON-7).
 */
const gchar *
gedit_obs_theme_get_app_icon_name (void)
{
	return hdy_style_manager_get_dark (hdy_style_manager_get_default ()) ?
	       GEDIT_OBS_APP_ICON_DARK : GEDIT_OBS_APP_ICON_LIGHT;
}

void
_gedit_obs_theme_shutdown (void)
{
	g_clear_object (&singleton);
	g_clear_object (&deferred_tepl_settings);
	g_clear_object (&deferred_variant_settings);
	g_clear_pointer (&deferred_variant_key, g_free);
	/* the forced base theme is not reset here: the process is ending and
	 * GTK must not reload its theme while the application shuts down */
	g_clear_pointer (&desktop_theme_name, g_free);
	base_theme_forced = FALSE;
	base_theme_wanted = FALSE;
}

static gboolean
obsidianite_setting_on (void)
{
	GSettingsSchemaSource *source = g_settings_schema_source_get_default ();
	GSettingsSchema *schema = NULL;
	gboolean on = FALSE;

	if (source != NULL)
	{
		schema = g_settings_schema_source_lookup (source, GEDIT_OBS_SCHEMA, TRUE);
	}
	if (schema != NULL)
	{
		GSettings *settings = g_settings_new (GEDIT_OBS_SCHEMA);

		on = g_settings_get_enum (settings, GEDIT_OBS_KEY_UI_THEME) == GEDIT_OBS_UI_THEME_OBSIDIANITE;
		g_object_unref (settings);
		g_settings_schema_unref (schema);
	}
	return on;
}

/* Startup style setup (D-PERF-3). Every GtkSettings property that libhandy's
 * style manager sets makes GTK re-parse its theme, and switching to dark
 * after the light variant was applied doubles that work (about 30 ms). The
 * caller brackets the creation of the style manager and the theme-variant
 * setup with these two calls, so GTK handles the property changes once.
 * While the queued notifications are delivered, libhandy's own handlers on
 * GtkSettings are blocked, as libhandy blocks them around its own changes;
 * otherwise it would warn about a foreign change of
 * gtk-application-prefer-dark-theme and update a second time.
 */
GtkSettings *
_gedit_obs_theme_begin_style_setup (void)
{
	GtkSettings *gtk_settings = gtk_settings_get_default ();

	if (gtk_settings != NULL)
	{
		g_object_freeze_notify (G_OBJECT (gtk_settings));
	}
	return gtk_settings;
}

void
_gedit_obs_theme_end_style_setup (GtkSettings *gtk_settings)
{
	GdkDisplay *display;
	HdyStyleManager *manager = NULL;
	guint n_blocked = 0;

	if (gtk_settings == NULL)
	{
		return;
	}

	display = gdk_display_get_default ();
	if (display != NULL)
	{
		manager = hdy_style_manager_get_for_display (display);
	}
	if (manager != NULL)
	{
		n_blocked = g_signal_handlers_block_matched (gtk_settings, G_SIGNAL_MATCH_DATA,
		                                             0, 0, NULL, NULL, manager);
	}

	g_object_thaw_notify (G_OBJECT (gtk_settings));

	if (n_blocked > 0)
	{
		g_signal_handlers_unblock_matched (gtk_settings, G_SIGNAL_MATCH_DATA,
		                                   0, 0, NULL, NULL, manager);
	}
}

/* Replaces the call to tepl_settings_handle_theme_variant() at startup. With
 * the Obsidianite theme on, the variant setting does not apply (the theme is
 * dark), so the Tepl handler is only installed when the theme is turned
 * off. Called between _gedit_obs_theme_begin_style_setup() and
 * _gedit_obs_theme_end_style_setup() (D-PERF-3).
 */
void
_gedit_obs_theme_handle_theme_variant (TeplSettings *tepl_settings,
                                       GSettings    *variant_settings,
                                       const gchar  *variant_key)
{
	if (!obsidianite_setting_on () || deferred_tepl_settings != NULL)
	{
		tepl_settings_handle_theme_variant (tepl_settings, variant_settings, variant_key);
		return;
	}

	hdy_init ();
	hdy_style_manager_set_color_scheme (hdy_style_manager_get_default (), HDY_COLOR_SCHEME_FORCE_DARK);
	force_base_theme (TRUE);

	deferred_tepl_settings = g_object_ref (tepl_settings);
	deferred_variant_settings = g_object_ref (variant_settings);
	deferred_variant_key = g_strdup (variant_key);
}

GeditObsTheme *
gedit_obs_theme_get_default (void)
{
	return singleton;
}

gboolean
gedit_obs_theme_is_obsidianite (GeditObsTheme *theme)
{
	return theme != NULL && theme->obsidianite;
}

gboolean
gedit_obs_theme_is_high_contrast (GeditObsTheme *theme)
{
	return theme != NULL && theme->obsidianite && theme->high_contrast;
}

const GeditObsMdPalette *
gedit_obs_theme_get_md_palette (GeditObsTheme *theme)
{
	if (theme != NULL && theme->obsidianite)
	{
		return gedit_obs_variant_palettes[CLAMP (theme->variant, 0, GEDIT_OBS_N_VARIANTS - 1) * 2 + (theme->high_contrast ? 1 : 0)];
	}
	if (hdy_style_manager_get_dark (hdy_style_manager_get_default ()))
	{
		return &gedit_obs_md_palette_system_dark;
	}
	return &gedit_obs_md_palette_system_light;
}

/**
 * gedit_obs_theme_get_colors:
 *
 * Returns: the window colors of the theme's variant (normal or high
 * contrast), as strings for gdk_rgba_parse() (1.6.0).
 */
const GeditObsThemeColors *
gedit_obs_theme_get_colors (GeditObsTheme *theme)
{
	gint v = theme != NULL ? CLAMP (theme->variant, 0, GEDIT_OBS_N_VARIANTS - 1) : 0;

	return &gedit_obs_variant_colors[v * 2 + (theme != NULL && theme->high_contrast ? 1 : 0)];
}

const gchar *
gedit_obs_theme_get_scheme_id (GeditObsTheme *theme)
{
	return gedit_obs_variant_scheme_ids[theme != NULL ? CLAMP (theme->variant, 0, GEDIT_OBS_N_VARIANTS - 1) : 0];
}

/* ------------------------------------------------------- app.theme --- */

static const gchar *
current_theme_name (GeditObsTheme *self)
{
	if (g_settings_get_enum (self->settings, GEDIT_OBS_KEY_UI_THEME) == GEDIT_OBS_UI_THEME_OBSIDIANITE)
	{
		gint v = variant_setting (self->settings);

		return gedit_obs_variant_scheme_ids[CLAMP (v, 0, GEDIT_OBS_N_VARIANTS - 1)];
	}
	switch (g_settings_get_enum (self->ui_settings, GEDIT_SETTINGS_THEME_VARIANT))
	{
		case TEPL_SETTINGS_THEME_VARIANT_LIGHT:
			return "light";
		case TEPL_SETTINGS_THEME_VARIANT_DARK:
			return "dark";
		default:
			return "system";
	}
}

static void
theme_action_sync_cb (GSettings     *settings,
                      const gchar   *key,
                      GSimpleAction *action)
{
	if (singleton != NULL)
	{
		g_simple_action_set_state (action, g_variant_new_string (current_theme_name (singleton)));
	}
}

static void
theme_action_change_state_cb (GSimpleAction *action,
                              GVariant      *value,
                              gpointer       user_data)
{
	const gchar *name = g_variant_get_string (value, NULL);
	gint variant;

	if (singleton == NULL)
	{
		return;
	}
	if (is_obs_scheme (name))
	{
		g_settings_set_string (singleton->settings, GEDIT_OBS_KEY_VARIANT,
		                       gedit_obs_variant_names[obs_variant (name)]);
		g_settings_set_enum (singleton->settings, GEDIT_OBS_KEY_UI_THEME, GEDIT_OBS_UI_THEME_OBSIDIANITE);
		return;
	}
	if (g_strcmp0 (name, "light") == 0)
	{
		variant = TEPL_SETTINGS_THEME_VARIANT_LIGHT;
	}
	else if (g_strcmp0 (name, "dark") == 0)
	{
		variant = TEPL_SETTINGS_THEME_VARIANT_DARK;
	}
	else if (g_strcmp0 (name, "system") == 0)
	{
		variant = TEPL_SETTINGS_THEME_VARIANT_SYSTEM;
	}
	else
	{
		return;
	}
	/* variant first: when the theme goes off, Tepl applies the new one */
	g_settings_set_enum (singleton->ui_settings, GEDIT_SETTINGS_THEME_VARIANT, variant);
	g_settings_set_enum (singleton->settings, GEDIT_OBS_KEY_UI_THEME, GEDIT_OBS_UI_THEME_SYSTEM);
}

void
_gedit_obs_theme_add_actions (GActionMap *app)
{
	GSimpleAction *action;

	g_return_if_fail (singleton != NULL);

	action = g_simple_action_new_stateful ("theme", G_VARIANT_TYPE_STRING,
	                                       g_variant_new_string (current_theme_name (singleton)));
	g_signal_connect (action, "change-state", G_CALLBACK (theme_action_change_state_cb), NULL);
	g_signal_connect_object (singleton->settings, "changed::" GEDIT_OBS_KEY_UI_THEME,
	                         G_CALLBACK (theme_action_sync_cb), action, 0);
	g_signal_connect_object (singleton->settings, "changed::" GEDIT_OBS_KEY_VARIANT,
	                         G_CALLBACK (theme_action_sync_cb), action, 0);
	g_signal_connect_object (singleton->ui_settings, "changed::" GEDIT_SETTINGS_THEME_VARIANT,
	                         G_CALLBACK (theme_action_sync_cb), action, 0);
	g_action_map_add_action (app, G_ACTION (action));
	g_object_unref (action);
}

void
_gedit_obs_theme_connect_buffer (TeplBuffer *buffer)
{
	g_return_if_fail (TEPL_IS_BUFFER (buffer));

	if (singleton == NULL)
	{
		tepl_buffer_connect_style_scheme_settings (buffer);
		return;
	}

	singleton->buffers = g_slist_prepend (singleton->buffers, buffer);
	g_object_add_weak_pointer (G_OBJECT (buffer), &singleton->buffers->data);

	/* Drop entries of finalized buffers. */
	singleton->buffers = g_slist_remove_all (singleton->buffers, NULL);

	apply_buffer (singleton, buffer);
}
