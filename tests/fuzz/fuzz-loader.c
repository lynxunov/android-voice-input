/* SPDX-License-Identifier: GPL-2.0-or-later
 * Fuzz: charset detection, sparse line index, row conversion, search;
 * 1.6.0: display index <-> offset mapping and clipboard conversion. */
#include "obs-large-core.h"
#include <string.h>

int LLVMFuzzerTestOneInput (const guint8 *data, size_t size);

int
LLVMFuzzerTestOneInput (const guint8 *data, size_t size)
{
	ObsSource *src = obs_source_new_from_data (data, size);
	ObsLineIndex *idx = obs_line_index_new (src);
	guint64 n;
	guint64 i;
	guint64 off;
	guint64 mlen;

	obs_line_index_build (idx, NULL, NULL, NULL);
	n = obs_line_index_get_n_lines (idx);

	for (i = 0; i < n && i < 64; i++)
	{
		guint64 start;
		guint64 end;
		guint64 line;

		if (!obs_line_index_line_to_offset (idx, i, &start))
		{
			__builtin_trap ();
		}
		if (!obs_line_index_offset_to_line (idx, start, &line) || line != i)
		{
			__builtin_trap ();
		}
		obs_line_end (src, start, OBS_RENDER_LINE_CAP + 4, &end);
		if (end < start || end > size)
		{
			__builtin_trap ();
		}
		if (end > start)
		{
			gboolean t;
			ObsEncoding enc = obs_source_get_encoding (src);
			gchar *s = obs_row_to_utf8 (enc, data + start, end - start, &t);
			gsize sl;
			gsize k;
			gsize prev = 0;
			gchar *c;

			if (!g_utf8_validate (s, -1, NULL))
			{
				__builtin_trap ();
			}
			/* the mapping is monotonic, inside the row, and round-trips
			 * on character starts */
			sl = strlen (s);
			for (k = 0; k <= sl + 1 && k < 4096; k++)
			{
				gsize o = obs_row_index_to_offset (enc, data + start, end - start, k);

				if (o < prev || o > end - start)
				{
					__builtin_trap ();
				}
				if (k < sl && ((guchar) s[k] & 0xC0) != 0x80 &&
				    obs_row_offset_to_index (enc, data + start, end - start, o) > k)
				{
					__builtin_trap ();
				}
				prev = o;
			}
			c = obs_bytes_to_utf8 (enc, data + start, end - start);
			if (c == NULL || !g_utf8_validate (c, -1, NULL))
			{
				__builtin_trap ();
			}
			g_free (c);
			g_free (s);
		}
	}

	if (obs_line_index_line_to_offset (idx, n, &off))
	{
		__builtin_trap ();
	}

	if (size > 4)
	{
		gchar needle[4];

		memcpy (needle, data + size - 3, 3);
		needle[3] = '\0';
		if (g_utf8_validate (needle, -1, NULL) && needle[0] != '\0')
		{
			if (obs_search (src, needle, 0, FALSE, size & 1, NULL, &off, &mlen) && off + mlen > size)
			{
				__builtin_trap ();
			}
			obs_search (src, needle, size, TRUE, FALSE, NULL, &off, &mlen);
		}
	}

	obs_line_index_free (idx);
	obs_source_unref (src);
	return 0;
}
