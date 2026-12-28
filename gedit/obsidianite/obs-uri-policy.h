/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Link and image destination policy for the Markdown preview.
 * Links: https, http, mailto and relative references only.
 * Images: local only (relative references and file: URIs).
 */

#ifndef OBS_URI_POLICY_H
#define OBS_URI_POLICY_H

#include <glib.h>

G_BEGIN_DECLS

typedef enum
{
	OBS_LINK_BLOCKED = 0,
	OBS_LINK_WEB,        /* http, https */
	OBS_LINK_MAILTO,
	OBS_LINK_RELATIVE,   /* relative reference, resolved against the document */
	OBS_LINK_FRAGMENT,   /* "#anchor" or empty */
	OBS_LINK_LOCAL_FILE  /* file: URI (images only) */
} ObsLinkKind;

/* Returns a newly allocated copy of @url with C0 controls and spaces stripped
 * at both ends and ASCII tab/CR/LF removed everywhere (WHATWG URL parsing
 * behavior), so that "java\tscript:" is classified as "javascript:".
 */
gchar       *obs_uri_normalize       (const gchar *url);

/* Lowercased scheme of a normalized URL, or NULL if it has none. */
gchar       *obs_uri_get_scheme      (const gchar *normalized);

ObsLinkKind  obs_link_classify       (const gchar *url);
ObsLinkKind  obs_image_classify      (const gchar *url);
const gchar *obs_link_kind_to_string (ObsLinkKind  kind);

G_END_DECLS

#endif /* OBS_URI_POLICY_H */
