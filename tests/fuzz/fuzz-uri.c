/* SPDX-License-Identifier: GPL-2.0-or-later
 * Fuzz: URI / link scheme policy. */
#include "obs-uri-policy.h"
#include <string.h>

int LLVMFuzzerTestOneInput (const guint8 *data, size_t size);

int
LLVMFuzzerTestOneInput (const guint8 *data, size_t size)
{
	gchar *s = g_strndup ((const gchar *) data, size);
	gchar *n = obs_uri_normalize (s);
	gchar *scheme = obs_uri_get_scheme (n);
	ObsLinkKind k = obs_link_classify (s);
	ObsLinkKind ik = obs_image_classify (s);

	/* Invariants of the allowlist. */
	if (k == OBS_LINK_WEB && !(g_strcmp0 (scheme, "http") == 0 || g_strcmp0 (scheme, "https") == 0))
	{
		__builtin_trap ();
	}
	if (k == OBS_LINK_MAILTO && g_strcmp0 (scheme, "mailto") != 0)
	{
		__builtin_trap ();
	}
	if ((k == OBS_LINK_RELATIVE || k == OBS_LINK_FRAGMENT) && scheme != NULL)
	{
		__builtin_trap ();
	}
	if (ik != OBS_LINK_BLOCKED && ik != OBS_LINK_RELATIVE && ik != OBS_LINK_LOCAL_FILE)
	{
		__builtin_trap ();
	}
	if (ik == OBS_LINK_LOCAL_FILE && g_strcmp0 (scheme, "file") != 0)
	{
		__builtin_trap ();
	}
	if (strchr (n, '\t') != NULL || strchr (n, '\n') != NULL || strchr (n, '\r') != NULL)
	{
		__builtin_trap ();
	}
	if (obs_link_classify (n) != k)
	{
		__builtin_trap ();
	}

	g_free (scheme);
	g_free (n);
	g_free (s);
	return 0;
}
