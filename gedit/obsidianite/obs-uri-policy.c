/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 */

#include "obs-uri-policy.h"
#include <string.h>

gchar *
obs_uri_normalize (const gchar *url)
{
	GString *out;
	const guchar *p;
	const guchar *end;

	if (url == NULL)
	{
		return g_strdup ("");
	}

	p = (const guchar *) url;
	end = p + strlen (url);

	while (p < end && *p <= 0x20)
	{
		p++;
	}
	while (end > p && end[-1] <= 0x20)
	{
		end--;
	}

	out = g_string_sized_new ((gsize) (end - p));
	for (; p < end; p++)
	{
		if (*p == '\t' || *p == '\n' || *p == '\r')
		{
			continue;
		}
		g_string_append_c (out, (gchar) *p);
	}

	return g_string_free (out, FALSE);
}

gchar *
obs_uri_get_scheme (const gchar *s)
{
	const gchar *p = s;

	/* RFC 3986: scheme = ALPHA *( ALPHA / DIGIT / "+" / "-" / "." ) ":" */
	if (!g_ascii_isalpha (*p))
	{
		return NULL;
	}

	for (p++; *p != '\0'; p++)
	{
		if (*p == ':')
		{
			return g_ascii_strdown (s, p - s);
		}
		if (!g_ascii_isalnum (*p) && *p != '+' && *p != '-' && *p != '.')
		{
			return NULL;
		}
	}

	return NULL;
}

static gboolean
is_network_path (const gchar *s)
{
	/* "//host/x" and "\\host\x" resolve to another host. */
	return (s[0] == '/' || s[0] == '\\') && (s[1] == '/' || s[1] == '\\');
}

ObsLinkKind
obs_link_classify (const gchar *url)
{
	gchar *n = obs_uri_normalize (url);
	gchar *scheme = obs_uri_get_scheme (n);
	ObsLinkKind kind;

	if (scheme == NULL)
	{
		if (n[0] == '\0' || n[0] == '#')
		{
			kind = OBS_LINK_FRAGMENT;
		}
		else if (is_network_path (n))
		{
			kind = OBS_LINK_BLOCKED;
		}
		else
		{
			kind = OBS_LINK_RELATIVE;
		}
	}
	else if (g_str_equal (scheme, "https") || g_str_equal (scheme, "http"))
	{
		kind = OBS_LINK_WEB;
	}
	else if (g_str_equal (scheme, "mailto"))
	{
		kind = OBS_LINK_MAILTO;
	}
	else
	{
		kind = OBS_LINK_BLOCKED;
	}

	g_free (scheme);
	g_free (n);
	return kind;
}

ObsLinkKind
obs_image_classify (const gchar *url)
{
	gchar *n = obs_uri_normalize (url);
	gchar *scheme = obs_uri_get_scheme (n);
	ObsLinkKind kind = OBS_LINK_BLOCKED;

	if (scheme == NULL)
	{
		if (n[0] != '\0' && n[0] != '#' && !is_network_path (n))
		{
			kind = OBS_LINK_RELATIVE;
		}
	}
	else if (g_str_equal (scheme, "file"))
	{
		/* Only file:///path (empty or "localhost" authority). */
		if (g_str_has_prefix (n + 5, "///") ||
		    g_ascii_strncasecmp (n + 5, "//localhost/", 12) == 0)
		{
			kind = OBS_LINK_LOCAL_FILE;
		}
	}

	g_free (scheme);
	g_free (n);
	return kind;
}

const gchar *
obs_link_kind_to_string (ObsLinkKind kind)
{
	switch (kind)
	{
		case OBS_LINK_BLOCKED: return "blocked";
		case OBS_LINK_WEB: return "web";
		case OBS_LINK_MAILTO: return "mailto";
		case OBS_LINK_RELATIVE: return "relative";
		case OBS_LINK_FRAGMENT: return "fragment";
		case OBS_LINK_LOCAL_FILE: return "local-file";
		default: break;
	}
	return "blocked";
}
