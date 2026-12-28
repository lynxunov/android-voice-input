/* SPDX-License-Identifier: GPL-2.0-or-later
 *
 * The launcher icon follows the desktop's color scheme (1.3.0, D-ICON-3).
 *
 * Desktop files have one icon name and icon themes have no variants by
 * color scheme. The logos are installed under their own names,
 * org.example.GeditObsidianite-dark (dark logo, for dark desktops) and
 * -light (light logo, for light desktops; 1.3.4, D-ICON-7: the redrawn
 * logos are made for their own mode); the launcher's name,
 * org.example.GeditObsidianite, is a symbolic link per size to one of them.
 * install.sh points the links at the right logo after every installation;
 * the application does it again at start and whenever the desktop's color
 * scheme changes, then marks the icon theme as changed so that shells and
 * docks reload it. Regular files (an installation by a distribution, which
 * owns the icon) are never touched.
 */
#include "config.h"
#include "gedit-obs-launcher-icon.h"
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <fcntl.h>

#define ICON_NAME "org.example.GeditObsidianite"

/* the installed sizes (1.3.2: all of the hicolor theme); "scalable" for
 * links of older installations */
static const gchar *const sizes[] = { "16x16", "22x22", "24x24", "32x32", "36x36", "48x48", "64x64", "72x72",
                                      "96x96", "128x128", "192x192", "256x256", "512x512", "scalable" };

static GSettings *interface_settings;
static guint sync_idle_id;

/* is @link a link to one of the two logos (in the same folder, or by an
 * absolute path for a user override)? */
static gboolean
ours (const gchar *link)
{
	const gchar *base = strrchr (link, '/');

	base = base != NULL ? base + 1 : link;
	return g_str_has_prefix (base, ICON_NAME "-dark.") || g_str_has_prefix (base, ICON_NAME "-light.");
}

/* -1: the link cannot be changed; 0: unchanged or not a link of ours; 1.
 * With @create, a missing link is made (user overrides). */
static gint
relink (const gchar *path,
        const gchar *target,
        gboolean     create)
{
	GStatBuf st;
	gchar *current;
	gchar *tmp;
	gint ret = 0;

	if (g_lstat (path, &st) != 0)
	{
		if (!create || errno != ENOENT)
		{
			return 0;
		}
		current = NULL;
	}
	else if (!S_ISLNK (st.st_mode))
	{
		return 0;
	}
	else
	{
		current = g_file_read_link (path, NULL);
		/* only links to one of the two logos */
		if (current == NULL || !ours (current) || g_strcmp0 (current, target) == 0)
		{
			g_free (current);
			return 0;
		}
	}
	g_free (current);

	tmp = g_strdup_printf ("%s.obs-%d", path, (gint) getpid ());
	(void) g_unlink (tmp);
	if (symlink (target, tmp) != 0)
	{
		ret = -1;
	}
	else if (g_rename (tmp, path) != 0)
	{
		(void) g_unlink (tmp);
		ret = -1;
	}
	else
	{
		ret = 1;
	}
	g_free (tmp);
	return ret;
}

static void
theme_changed (const gchar *hicolor)
{
	gchar *cache = g_build_filename (hicolor, "icon-theme.cache", NULL);
	gchar *tool = g_find_program_in_path ("gtk-update-icon-cache");

	/* the icon themes of running programs look at the folder's time */
	(void) utimensat (AT_FDCWD, hicolor, NULL, 0);
	/* an outdated cache would be ignored (slower lookups): rebuild it as
	 * install.sh does, without a shell */
	if (tool != NULL && g_file_test (cache, G_FILE_TEST_EXISTS))
	{
		const gchar *argv[] = { tool, "-q", "-t", "-f", hicolor, NULL };

		/* "-q": nothing on stdout; stderr silenced (one flag: no flag
		 * combination the analyzer reads as an enum out of range) */
		g_spawn_async (NULL, (gchar **) argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, NULL, NULL);
	}
	g_free (tool);
	g_free (cache);
}

gint
_gedit_obs_launcher_icon_sync (const gchar *datadir,
                               gboolean     dark)
{
	gchar *hicolor;
	gint changed = 0;
	gboolean failed = FALSE;
	guint i;

	g_return_val_if_fail (datadir != NULL, 0);

	hicolor = g_build_filename (datadir, "icons", "hicolor", NULL);
	for (i = 0; i < G_N_ELEMENTS (sizes); i++)
	{
		gboolean svg = g_str_equal (sizes[i], "scalable");
		gchar *name = g_strconcat (ICON_NAME, svg ? ".svg" : ".png", NULL);
		gchar *target = g_strconcat (ICON_NAME, dark ? "-dark" : "-light", svg ? ".svg" : ".png", NULL);
		gchar *path = g_build_filename (hicolor, sizes[i], "apps", name, NULL);
		gint r = relink (path, target, FALSE);

		if (r < 0)
		{
			failed = TRUE;
		}
		else
		{
			changed += r;
		}
		g_free (path);
		g_free (target);
		g_free (name);
	}
	if (changed > 0)
	{
		theme_changed (hicolor);
	}
	g_free (hicolor);
	return failed && changed == 0 ? -1 : changed;
}

gboolean
_gedit_obs_launcher_icon_desktop_is_dark (void)
{
	gboolean dark = FALSE;

	if (interface_settings != NULL)
	{
		GSettingsSchema *schema = NULL;
		gchar *theme;

		g_object_get (interface_settings, "settings-schema", &schema, NULL);
		if (schema != NULL && g_settings_schema_has_key (schema, "color-scheme"))
		{
			gchar *scheme = g_settings_get_string (interface_settings, "color-scheme");

			dark = g_strcmp0 (scheme, "prefer-dark") == 0;
			g_free (scheme);
		}
		/* older desktops (and themes set by hand): "…-dark" */
		if (!dark && schema != NULL && g_settings_schema_has_key (schema, "gtk-theme"))
		{
			gchar *lower;

			theme = g_settings_get_string (interface_settings, "gtk-theme");
			lower = g_ascii_strdown (theme, -1);
			dark = strstr (lower, "dark") != NULL;
			g_free (lower);
			g_free (theme);
		}
		g_clear_pointer (&schema, g_settings_schema_unref);
	}
	return dark;
}

/* An installation for all users (install.sh --system) cannot be changed by
 * the user: the user's own icon folder, which icon themes read first, gets
 * links to the logo that suits the desktop. Made only where the installed
 * links exist and cannot be changed. */
static void
sync_user_override (const gchar *datadir,
                    gboolean     dark,
                    gboolean     create)
{
	gchar *user_hicolor = g_build_filename (g_get_user_data_dir (), "icons", "hicolor", NULL);
	gint changed = 0;
	guint i;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++)
	{
		gboolean svg = g_str_equal (sizes[i], "scalable");
		const gchar *ext = svg ? ".svg" : ".png";
		gchar *name = g_strconcat (ICON_NAME, ext, NULL);
		gchar *variant = g_strconcat (ICON_NAME, dark ? "-dark" : "-light", ext, NULL);
		gchar *target = g_build_filename (datadir, "icons", "hicolor", sizes[i], "apps", variant, NULL);
		gchar *dir = g_build_filename (user_hicolor, sizes[i], "apps", NULL);
		gchar *path = g_build_filename (dir, name, NULL);

		if (g_file_test (target, G_FILE_TEST_IS_REGULAR) && (!create || g_mkdir_with_parents (dir, 0755) == 0))
		{
			gint r = relink (path, target, create);

			changed += MAX (r, 0);
		}
		else if (!g_file_test (target, G_FILE_TEST_EXISTS) && g_file_test (path, G_FILE_TEST_IS_SYMLINK))
		{
			/* an override of a size no longer installed (the scalable
			 * icon before 1.3.2): only a link of ours into @datadir */
			gchar *cur = g_file_read_link (path, NULL);
			gchar *prefix = g_build_filename (datadir, "icons", "hicolor", NULL);

			if (cur != NULL && ours (cur) && g_str_has_prefix (cur, prefix) && g_unlink (path) == 0)
			{
				changed++;
			}
			g_free (prefix);
			g_free (cur);
		}
		g_free (path);
		g_free (dir);
		g_free (target);
		g_free (variant);
		g_free (name);
	}
	if (changed > 0)
	{
		theme_changed (user_hicolor);
	}
	g_free (user_hicolor);
}

static gboolean
sync_idle_cb (gpointer user_data)
{
	gboolean dark = _gedit_obs_launcher_icon_desktop_is_dark ();
	gchar *own = g_build_filename (g_get_user_data_dir (), NULL);
	gint r;

	sync_idle_id = 0;
	r = _gedit_obs_launcher_icon_sync (DATADIR, dark);
	/* overrides made earlier are kept in step too */
	if (g_strcmp0 (own, DATADIR) != 0)
	{
		sync_user_override (DATADIR, dark, r < 0);
	}
	g_free (own);
	return G_SOURCE_REMOVE;
}

static void
desktop_changed_cb (GSettings   *settings,
                    const gchar *key,
                    gpointer     user_data)
{
	if (sync_idle_id == 0)
	{
		sync_idle_id = g_idle_add (sync_idle_cb, NULL);
	}
}

void
_gedit_obs_launcher_icon_init (void)
{
	GSettingsSchemaSource *source = g_settings_schema_source_get_default ();
	GSettingsSchema *schema;

	if (interface_settings != NULL)
	{
		return;
	}
	/* org.gnome.desktop.interface is the desktop's, not ours: only when
	 * it is installed (looking it up never aborts) */
	schema = source != NULL ? g_settings_schema_source_lookup (source, "org.gnome.desktop.interface", TRUE) : NULL;
	if (schema != NULL)
	{
		interface_settings = g_settings_new_full (schema, NULL, NULL);
		g_settings_schema_unref (schema);
		g_signal_connect (interface_settings, "changed::color-scheme", G_CALLBACK (desktop_changed_cb), NULL);
		g_signal_connect (interface_settings, "changed::gtk-theme", G_CALLBACK (desktop_changed_cb), NULL);
	}
	/* off the start's critical path */
	sync_idle_id = g_idle_add_full (G_PRIORITY_LOW, sync_idle_cb, NULL, NULL);
}
