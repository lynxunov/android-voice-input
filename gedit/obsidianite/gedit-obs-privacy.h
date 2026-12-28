/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Privacy policy hooks: recently-used list (off by default, local only),
 * user state directories (0700) and files (0600), drop temp files in
 * $XDG_RUNTIME_DIR, and the build-time remote-URI switch.
 */

#ifndef GEDIT_OBS_PRIVACY_H
#define GEDIT_OBS_PRIVACY_H

#include <gio/gio.h>

G_BEGIN_DECLS

void      _gedit_obs_privacy_init                  (void);
void      _gedit_obs_privacy_shutdown              (void);
/* Call after the application has shut down (state files are written). */
void      _gedit_obs_privacy_secure_state_files    (void);

gboolean  gedit_obs_privacy_recent_enabled         (void);
/* Whether @location may be added to the recently-used list. */
gboolean  gedit_obs_privacy_recent_allowed         (GFile *location);
/* FALSE for non-native locations when built with -Dremote_uris=false. */
gboolean  gedit_obs_privacy_location_allowed       (GFile *location);
/* Private 0700 directory under $XDG_RUNTIME_DIR (fallback: tmp dir). */
gchar    *_gedit_obs_privacy_make_private_tmp_dir  (const gchar *prefix);

G_END_DECLS

#endif /* GEDIT_OBS_PRIVACY_H */
