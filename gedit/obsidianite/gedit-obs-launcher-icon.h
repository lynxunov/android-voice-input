/* SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef GEDIT_OBS_LAUNCHER_ICON_H
#define GEDIT_OBS_LAUNCHER_ICON_H

#include <glib.h>

G_BEGIN_DECLS

/* Watches the desktop's color scheme and keeps the launcher icon (the icon
 * name of the desktop file) on the matching logo. */
void     _gedit_obs_launcher_icon_init (void);

/* For tests and install.sh's logic: points the launcher icon of the icon
 * theme below @datadir (…/share) at the dark logo when @dark, else at the
 * light logo (1.3.4). Only the symbolic links installed for it are changed. Returns
 * the number of links changed; -1 when they are there but cannot be changed. */
gint     _gedit_obs_launcher_icon_sync (const gchar *datadir,
                                        gboolean     dark);

/* Is the desktop (not this application) in a dark style? */
gboolean _gedit_obs_launcher_icon_desktop_is_dark (void);

G_END_DECLS

#endif
