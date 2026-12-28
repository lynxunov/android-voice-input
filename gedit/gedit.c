/*
 * This file is part of gedit
 *
 * Copyright (C) 2005 - Paolo Maggi
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://www.gnu.org/licenses/>.
 */

#include "config.h"
#include "gedit-app.h"

#if OS_MACOS
#include "gedit-app-osx.h"
#endif

#ifdef G_OS_WIN32
#include "gedit-app-win32.h"
#endif

#include <locale.h>
#include <libintl.h>
#include <tepl/tepl.h>

#include "gedit-dirs.h"
#include "obsidianite/gedit-obs-privacy.h"
#include "obsidianite/gedit-obs-md-live.h"
#include "gedit-debug.h"
#include "gedit-factory.h"
#include "gedit-settings.h"

/* ledit: the pinned libgedit-* libraries may be installed in a
 * private prefix (ci/build-deps.sh). Their data (Markdown and other language
 * definitions, color schemes) is found through XDG_DATA_DIRS, which the
 * desktop does not set for that prefix (D-BUILD-12). */
static void
obs_setup_data_dirs (void)
{
	const gchar *deps = OBS_DEPS_DATADIR;
	const gchar *cur = g_getenv ("XDG_DATA_DIRS");
	gchar **dirs;
	gboolean present = FALSE;
	gchar *value;
	guint i;

	if (deps[0] == '\0')
	{
		return;
	}
	if (cur == NULL || cur[0] == '\0')
	{
		cur = "/usr/local/share:/usr/share";
	}
	dirs = g_strsplit (cur, G_SEARCHPATH_SEPARATOR_S, -1);
	for (i = 0; dirs[i] != NULL && !present; i++)
	{
		gchar *a = g_canonicalize_filename (dirs[i], "/");
		gchar *b = g_canonicalize_filename (deps, "/");

		present = g_strcmp0 (a, b) == 0;
		g_free (a);
		g_free (b);
	}
	g_strfreev (dirs);
	if (present)
	{
		return;
	}
	value = g_strconcat (deps, G_SEARCHPATH_SEPARATOR_S, cur, NULL);
	g_setenv ("XDG_DATA_DIRS", value, TRUE);
	g_free (value);
}

/* ledit binary packages (D-PKG-7): on systems with GLib older than 2.80 the
 * /usr/bin/ledit launcher puts a private GLib in front of LD_LIBRARY_PATH and
 * names that folder in LEDIT_GLIB_COMPAT. The libraries are loaded by now;
 * take the folder out again so that programs started from ledit (external
 * tools, "Open with") use the system's libraries. */
static void
obs_restore_library_path (void)
{
	const gchar *compat = g_getenv ("LEDIT_GLIB_COMPAT");
	const gchar *cur = g_getenv ("LD_LIBRARY_PATH");
	gchar **parts;
	GPtrArray *keep;
	gboolean removed = FALSE;
	guint i;

	if (compat == NULL)
	{
		return;
	}
	if (cur != NULL && compat[0] != '\0')
	{
		parts = g_strsplit (cur, G_SEARCHPATH_SEPARATOR_S, -1);
		keep = g_ptr_array_new ();
		for (i = 0; parts[i] != NULL; i++)
		{
			if (!removed && g_strcmp0 (parts[i], compat) == 0)
			{
				removed = TRUE;
				continue;
			}
			g_ptr_array_add (keep, parts[i]);
		}
		g_ptr_array_add (keep, NULL);
		if (keep->len <= 1)
		{
			g_unsetenv ("LD_LIBRARY_PATH");
		}
		else
		{
			gchar *value = g_strjoinv (G_SEARCHPATH_SEPARATOR_S, (gchar **) keep->pdata);

			g_setenv ("LD_LIBRARY_PATH", value, TRUE);
			g_free (value);
		}
		g_ptr_array_free (keep, TRUE);
		g_strfreev (parts);
	}
	g_unsetenv ("LEDIT_GLIB_COMPAT");
}

static void
setup_i18n (void)
{
	const gchar *dir;

	setlocale (LC_ALL, "");

	dir = gedit_dirs_get_gedit_locale_dir ();
	bindtextdomain (GETTEXT_PACKAGE, dir);

	bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
	textdomain (GETTEXT_PACKAGE);
}

#if 0
static void
setup_gdk_backends (void)
{
	/* Disable Wayland because there are annoying bugs. Rely on XWayland for
	 * Wayland sessions.
	 * "wayland" or "*" is _not_ included in the list, to ensure that users
	 * reporting bugs are effectively using X11 on Linux.
	 * https://gitlab.gnome.org/World/gedit/gedit/-/issues/620
	 */
	gdk_set_allowed_backends ("x11,win32,quartz");
}
#endif

static void
setup_pango (void)
{
#ifdef G_OS_WIN32
	PangoFontMap *font_map;

	/* Prefer the fontconfig backend of pangocairo. The win32 backend gives
	 * ugly fonts. The fontconfig backend is what is used on Linux.
	 * Another way would be to set the environment variable:
	 * PANGOCAIRO_BACKEND=fontconfig
	 * See also the documentation of pango_cairo_font_map_new().
	 */
	font_map = pango_cairo_font_map_new_for_font_type (CAIRO_FONT_TYPE_FT);

	if (font_map != NULL)
	{
		pango_cairo_font_map_set_default (PANGO_CAIRO_FONT_MAP (font_map));
		g_object_unref (font_map);
	}
#endif
}

int
main (int argc, char *argv[])
{
	GType type;
	GeditFactory *factory;
	GeditApp *app;
	gint status;

#if OS_MACOS
	type = GEDIT_TYPE_APP_OSX;
#elif defined G_OS_WIN32
	type = GEDIT_TYPE_APP_WIN32;
#else
	type = GEDIT_TYPE_APP;
#endif

	/* 1.4.0 (D-NAME-1): the program is "ledit" (window class, process
	 * name) also when started by its former name */
	g_set_prgname ("ledit");
	gedit_obs_md_live_tune_memory ();
	obs_restore_library_path ();
	obs_setup_data_dirs ();
	gedit_dirs_init ();
	setup_i18n ();
	/*setup_gdk_backends ();*/
	setup_pango ();
	tepl_init ();

	factory = gedit_factory_new ();
	tepl_abstract_factory_set_singleton (TEPL_ABSTRACT_FACTORY (factory));

	app = g_object_new (type,
	                    "application-id", "org.example.GeditObsidianite",
	                    "flags", G_APPLICATION_HANDLES_COMMAND_LINE | G_APPLICATION_HANDLES_OPEN,
	                    NULL);

	status = g_application_run (G_APPLICATION (app), argc, argv);

	gedit_settings_unref_singleton ();

	/* Break reference cycles caused by the PeasExtensionSet
	 * for GeditAppActivatable which holds a ref on the GeditApp
	 */
	g_object_run_dispose (G_OBJECT (app));

	g_object_add_weak_pointer (G_OBJECT (app), (gpointer *) &app);
	g_object_unref (app);

	if (app != NULL)
	{
		gedit_debug_message (DEBUG_APP, "Leaking with %i refs",
		                     G_OBJECT (app)->ref_count);
	}

	tepl_finalize ();

	/* ledit: state files (metadata, accels) are written by now. */
	_gedit_obs_privacy_secure_state_files ();

	gedit_dirs_shutdown ();

	return status;
}

/* ex:set ts=8 noet: */
