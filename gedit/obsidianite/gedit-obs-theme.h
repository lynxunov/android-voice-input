/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Optional Obsidianite theme: GTK CSS (GResource), style scheme and Markdown
 * tag palette, toggled by the ui-theme setting (system | obsidianite).
 */

#ifndef GEDIT_OBS_THEME_H
#define GEDIT_OBS_THEME_H

#include <gtk/gtk.h>
#include <tepl/tepl.h>
#include "gedit-obs-md-palette.h"

G_BEGIN_DECLS

#define GEDIT_TYPE_OBS_THEME (gedit_obs_theme_get_type ())
G_DECLARE_FINAL_TYPE (GeditObsTheme, gedit_obs_theme, GEDIT, OBS_THEME, GObject)

/* Singleton; created by _gedit_obs_theme_init(). Emits "changed". */
GeditObsTheme           *gedit_obs_theme_get_default        (void);

GtkSettings             *_gedit_obs_theme_begin_style_setup (void);
void                     _gedit_obs_theme_end_style_setup   (GtkSettings  *gtk_settings);
void                     _gedit_obs_theme_init              (void);
void                     _gedit_obs_theme_shutdown          (void);
void                     _gedit_obs_theme_handle_theme_variant (TeplSettings *tepl_settings,
                                                                GSettings    *variant_settings,
                                                                const gchar  *variant_key);

gboolean                 gedit_obs_theme_is_obsidianite     (GeditObsTheme *theme);
gboolean                 gedit_obs_theme_is_high_contrast     (GeditObsTheme *theme);

/* the logos (icon names): the dark one for light windows, the light one for
 * dark windows */
#define GEDIT_OBS_APP_ICON_DARK  "org.example.GeditObsidianite-dark"
#define GEDIT_OBS_APP_ICON_LIGHT "org.example.GeditObsidianite-light"
const gchar *            gedit_obs_theme_get_app_icon_name    (void);
const GeditObsMdPalette *gedit_obs_theme_get_md_palette     (GeditObsTheme *theme);
const GeditObsThemeColors *gedit_obs_theme_get_colors       (GeditObsTheme *theme);
const gchar *            gedit_obs_theme_get_scheme_id      (GeditObsTheme *theme);

/* Replaces tepl_buffer_connect_style_scheme_settings() for documents: applies
 * the Obsidianite scheme while the theme is on, the user's scheme otherwise.
 */
void                     _gedit_obs_theme_connect_buffer    (TeplBuffer    *buffer);

/* "app.theme" (string state): "obsidianite", or the native theme colors
 * "system" (follow the desktop), "light" or "dark". Sets ui-theme and the
 * theme-variant setting together. */
void                     _gedit_obs_theme_add_actions       (GActionMap    *app);

G_END_DECLS

#endif /* GEDIT_OBS_THEME_H */
