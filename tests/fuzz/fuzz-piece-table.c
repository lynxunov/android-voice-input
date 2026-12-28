/* SPDX-License-Identifier: GPL-2.0-or-later
 * Fuzz: piece table operations against a naive model. */
#include "obs-large-core.h"
#include <string.h>

int LLVMFuzzerTestOneInput (const guint8 *data, size_t size);

int
LLVMFuzzerTestOneInput (const guint8 *data, size_t size)
{
	gsize orig_len;
	ObsSource *src;
	ObsPieceTable *pt;
	GByteArray *model;
	gsize p;
	guint8 *buf;

	if (size < 2)
	{
		return 0;
	}

	orig_len = MIN ((gsize) data[0] * 4, size - 1);
	src = obs_source_new_from_data (data + 1, orig_len);
	pt = obs_piece_table_new (src, NULL, NULL);
	model = g_byte_array_new ();
	g_byte_array_append (model, data + 1, (guint) orig_len);

	for (p = 1 + orig_len; p + 3 <= size; p += 3)
	{
		guint8 op = data[p] % 4;
		guint64 pos = model->len > 0 ? ((guint64) data[p + 1] * 257u + data[p + 2]) % (model->len + 1) : 0;

		if (op == 0)
		{
			guint n = (data[p + 1] % 8) + 1;
			guint old = model->len;

			if (!obs_piece_table_insert (pt, pos, data + p, MIN (n, 3), NULL))
			{
				__builtin_trap ();
			}
			n = MIN (n, 3);
			g_byte_array_set_size (model, old + n);
			memmove (model->data + pos + n, model->data + pos, old - pos);
			memcpy (model->data + pos, data + p, n);
		}
		else if (op == 1 && model->len > 0)
		{
			guint64 want = (data[p + 2] % 16) + 1;
			guint64 n;

			pos = pos % model->len;
			n = MIN (want, model->len - pos);
			if (!obs_piece_table_delete (pt, pos, n))
			{
				__builtin_trap ();
			}
			g_byte_array_remove_range (model, (guint) pos, (guint) n);
		}
		else if (op == 2)
		{
			if (obs_piece_table_undo (pt))
			{
				obs_piece_table_redo (pt);
			}
		}
		else
		{
			/* out-of-range requests must fail cleanly */
			if (obs_piece_table_delete (pt, model->len + 1, 1))
			{
				__builtin_trap ();
			}
		}
	}

	if (obs_piece_table_get_length (pt) != model->len)
	{
		__builtin_trap ();
	}
	buf = g_malloc (model->len + 1);
	/* memcmp() with a NULL pointer is undefined even for length 0 */
	if (obs_piece_table_read (pt, 0, buf, model->len) != model->len ||
	    (model->len > 0 && memcmp (buf, model->data, model->len) != 0))
	{
		__builtin_trap ();
	}
	g_free (buf);

	g_byte_array_unref (model);
	obs_piece_table_free (pt);
	obs_source_unref (src);
	return 0;
}
