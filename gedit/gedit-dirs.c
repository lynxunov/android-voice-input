/*
 * This file is part of gedit
 *
 * Copyright (C) 2008 Ignacio Casal Quinteiro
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
#include "gedit-dirs.h"

#include <glib/gstdio.h>

#if OS_MACOS
#include <gtkosxapplication.h>
#endif

static gchar *user_config_dir = NULL;
static gchar *user_data_dir = NULL;
static gchar *user_plugins_dir = NULL;
static gchar *gedit_locale_dir = NULL;
static gchar *gedit_lib_dir = NULL;
static gchar *gedit_plugins_dir = NULL;
static gchar *gedit_plugins_data_dir = NULL;

/* 1.4.0 (D-NAME-1): the user's files of "gedit-obsidianite" move to the
 * folders of "ledit" once: the configuration folder as a whole (accels and
 * the like) when "ledit" has none yet, and from the data folder the user's
 * own files (the document metadata, plugins the user added); the rest of
 * that folder belongs to an installation in ~/.local, which install.sh
 * removes. Nothing is overwritten. */
static void
migrate_user_dirs (void)
{
	gchar *old_config = g_build_filename (g_get_user_config_dir (), "gedit-obsidianite", NULL);
	gchar *new_config = g_build_filename (g_get_user_config_dir (), "ledit", NULL);
	gchar *old_data = g_build_filename (g_get_user_data_dir (), "gedit-obsidianite", NULL);
	gchar *new_data = g_build_filename (g_get_user_data_dir (), "ledit", NULL);
	static const gchar *const own[] = { "gedit-metadata.xml", "plugins" };
	guint i;

	if (g_file_test (old_config, G_FILE_TEST_IS_DIR) && !g_file_test (old_config, G_FILE_TEST_IS_SYMLINK) &&
	    !g_file_test (new_config, G_FILE_TEST_EXISTS))
	{
		(void) g_rename (old_config, new_config);
	}
	if (g_file_test (old_data, G_FILE_TEST_IS_DIR) && !g_file_test (old_data, G_FILE_TEST_IS_SYMLINK))
	{
		for (i = 0; i < G_N_ELEMENTS (own); i++)
		{
			gchar *from = g_build_filename (old_data, own[i], NULL);
			gchar *to = g_build_filename (new_data, own[i], NULL);

			if (g_file_test (from, G_FILE_TEST_EXISTS) && !g_file_test (from, G_FILE_TEST_IS_SYMLINK) &&
			    !g_file_test (to, G_FILE_TEST_EXISTS) && g_mkdir_with_parents (new_data, 0700) == 0)
			{
				(void) g_rename (from, to);
			}
			else if (g_file_test (from, G_FILE_TEST_IS_DIR) && !g_file_test (from, G_FILE_TEST_IS_SYMLINK) &&
			         g_file_test (to, G_FILE_TEST_IS_DIR))
			{
				/* plugins: the installation has its own folder there
				 * (data of bundled plugins); the user's entries join it */
				GDir *dir = g_dir_open (from, 0, NULL);
				const gchar *name;

				while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
				{
					gchar *f = g_build_filename (from, name, NULL);
					gchar *t = g_build_filename (to, name, NULL);

					if (!g_file_test (t, G_FILE_TEST_EXISTS) && !g_file_test (t, G_FILE_TEST_IS_SYMLINK))
					{
						(void) g_rename (f, t);
					}
					g_free (t);
					g_free (f);
				}
				if (dir != NULL)
				{
					g_dir_close (dir);
				}
				(void) g_rmdir (from);
			}
			g_free (to);
			g_free (from);
		}
		/* the old folder goes when nothing is left in it */
		(void) g_rmdir (old_data);
	}
	g_free (new_data);
	g_free (old_data);
	g_free (new_config);
	g_free (old_config);
}

void
gedit_dirs_init (void)
{
#ifdef G_OS_WIN32
	gchar *win32_dir;

	win32_dir = g_win32_get_package_installation_directory_of_module (NULL);

	gedit_locale_dir = g_build_filename (win32_dir,
					     "share",
					     "locale",
					     NULL);
	gedit_lib_dir = g_build_filename (win32_dir,
					  "lib",
					  "ledit",
					  NULL);
	gedit_plugins_data_dir = g_build_filename (win32_dir,
						   "share",
						   "ledit",
						   "plugins",
						   NULL);

	g_free (win32_dir);
#endif /* G_OS_WIN32 */

#if OS_MACOS
	if (gtkosx_application_get_bundle_id () != NULL)
	{
		const gchar *bundle_resource_dir = gtkosx_application_get_resource_path ();

		gedit_locale_dir = g_build_filename (bundle_resource_dir,
						     "share",
						     "locale",
						     NULL);
		gedit_lib_dir = g_build_filename (bundle_resource_dir,
						  "lib",
						  "ledit",
						  NULL);
		gedit_plugins_data_dir = g_build_filename (bundle_resource_dir,
							   "share",
							   "ledit",
							   "plugins",
							   NULL);
	}
#endif /* OS_MACOS */

	if (gedit_locale_dir == NULL)
	{
		gedit_locale_dir = g_strdup (GEDIT_CONFIG_LOCALE_DIR);
		gedit_lib_dir = g_build_filename (LIBDIR,
						  "ledit",
						  NULL);
		gedit_plugins_data_dir = g_build_filename (DATADIR,
							   "ledit",
							   "plugins",
							   NULL);
	}

	migrate_user_dirs ();

	user_config_dir = g_build_filename (g_get_user_config_dir (),
					    "ledit",
					    NULL);
	user_data_dir = g_build_filename (g_get_user_data_dir (),
					  "ledit",
					  NULL);
	user_plugins_dir = g_build_filename (user_data_dir,
					     "plugins",
					     NULL);
	gedit_plugins_dir = g_build_filename (gedit_lib_dir,
					      "plugins",
					      NULL);
}

void
gedit_dirs_shutdown (void)
{
	g_clear_pointer (&user_config_dir, g_free);
	g_clear_pointer (&user_data_dir, g_free);
	g_clear_pointer (&user_plugins_dir, g_free);
	g_clear_pointer (&gedit_locale_dir, g_free);
	g_clear_pointer (&gedit_lib_dir, g_free);
	g_clear_pointer (&gedit_plugins_dir, g_free);
	g_clear_pointer (&gedit_plugins_data_dir, g_free);
}

const gchar *
gedit_dirs_get_user_config_dir (void)
{
	return user_config_dir;
}

const gchar *
gedit_dirs_get_user_data_dir (void)
{
	return user_data_dir;
}

const gchar *
gedit_dirs_get_user_plugins_dir (void)
{
	return user_plugins_dir;
}

const gchar *
gedit_dirs_get_gedit_locale_dir (void)
{
	return gedit_locale_dir;
}

const gchar *
gedit_dirs_get_gedit_lib_dir (void)
{
	return gedit_lib_dir;
}

const gchar *
gedit_dirs_get_gedit_plugins_dir (void)
{
	return gedit_plugins_dir;
}

const gchar *
gedit_dirs_get_gedit_plugins_data_dir (void)
{
	return gedit_plugins_data_dir;
}

/* ex:set ts=8 noet: */
