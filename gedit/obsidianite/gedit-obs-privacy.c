/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "config.h"
#include "gedit-obs-privacy.h"
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include "gedit-dirs.h"
#include "gedit-obs-settings.h"

static GSettings *settings = NULL;

static void
secure_dir (const gchar *path)
{
	GStatBuf st;

	if (path == NULL)
	{
		return;
	}
	if (g_mkdir_with_parents (path, 0700) != 0)
	{
		return;
	}
	if (g_stat (path, &st) == 0 && st.st_uid == getuid () && (st.st_mode & 0077) != 0)
	{
		g_chmod (path, 0700);
	}
}

void
_gedit_obs_privacy_init (void)
{
	/* The recent-files-enabled preference gates gedit's own additions to
	 * the recently-used list (gedit-recent.c). The GtkSettings property
	 * gtk-recent-files-enabled is deliberately NOT changed: when it is
	 * FALSE, GtkRecentManager rewrites the shared recently-used.xbel as an
	 * empty list, which would erase other applications' history
	 * (DECISIONS.md D-PRIV-2).
	 */
	if (settings == NULL)
	{
		settings = g_settings_new (GEDIT_OBS_SCHEMA);
	}

	secure_dir (gedit_dirs_get_user_config_dir ());
	secure_dir (gedit_dirs_get_user_data_dir ());
}

void
_gedit_obs_privacy_shutdown (void)
{
	g_clear_object (&settings);
}

static void
secure_files_in (const gchar *dir_path)
{
	GDir *dir;
	const gchar *name;

	if (dir_path == NULL || (dir = g_dir_open (dir_path, 0, NULL)) == NULL)
	{
		return;
	}

	while ((name = g_dir_read_name (dir)) != NULL)
	{
		gchar *path = g_build_filename (dir_path, name, NULL);
		GStatBuf st;

		if (g_lstat (path, &st) == 0 && S_ISREG (st.st_mode) &&
		    st.st_uid == getuid () && (st.st_mode & 0077) != 0)
		{
			g_chmod (path, st.st_mode & 0700);
		}
		g_free (path);
	}

	g_dir_close (dir);
}

void
_gedit_obs_privacy_secure_state_files (void)
{
	/* accels, gedit-metadata.xml: file paths of opened documents. */
	secure_files_in (gedit_dirs_get_user_config_dir ());
	secure_files_in (gedit_dirs_get_user_data_dir ());
}

gboolean
gedit_obs_privacy_recent_enabled (void)
{
	if (settings == NULL)
	{
		return FALSE;
	}
	return g_settings_get_boolean (settings, GEDIT_OBS_KEY_RECENT_FILES_ENABLED);
}

gboolean
gedit_obs_privacy_recent_allowed (GFile *location)
{
	return location != NULL &&
	       gedit_obs_privacy_recent_enabled () &&
	       g_file_is_native (location);
}

gboolean
gedit_obs_privacy_location_allowed (GFile *location)
{
#if OBS_ENABLE_REMOTE_URIS
	return TRUE;
#else
	return location != NULL && g_file_is_native (location);
#endif
}

gchar *
_gedit_obs_privacy_make_private_tmp_dir (const gchar *prefix)
{
	const gchar *runtime = g_get_user_runtime_dir ();
	gchar *tmpl;
	gchar *dir;

	/* g_mkdtemp_full() fills in @tmpl and returns it on success. */
	tmpl = g_strdup_printf ("%s/%s-XXXXXX", runtime, prefix);
	if (g_mkdtemp_full (tmpl, 0700) != NULL)
	{
		return tmpl;
	}
	g_free (tmpl);

	tmpl = g_strdup_printf ("%s-XXXXXX", prefix);
	dir = g_dir_make_tmp (tmpl, NULL);
	g_free (tmpl);
	return dir;
}
