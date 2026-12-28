/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Unit and property tests for the large-document core (T-LAZY-3 and helpers).
 * OBS_PT_OPS sets the number of random piece-table operations (default 10^6).
 */

#include "obs-large-core.h"
#include <string.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <unistd.h>

static gchar *tmpdir;

static gchar *
write_tmp (const gchar *name,
           const guint8 *data,
           gsize len)
{
	gchar *path = g_build_filename (tmpdir, name, NULL);
	g_assert_true (g_file_set_contents (path, (const gchar *) data, (gssize) len, NULL));
	return path;
}

/* ---- encodings ----------------------------------------------------------- */

static void
test_detect (void)
{
	guint bom;

	g_assert_cmpint (obs_detect_encoding ((const guint8 *) "\xEF\xBB\xBFhi", 5, &bom), ==, OBS_ENC_UTF8);
	g_assert_cmpuint (bom, ==, 3);
	g_assert_cmpint (obs_detect_encoding ((const guint8 *) "\xFF\xFEh\0", 4, &bom), ==, OBS_ENC_UTF16LE);
	g_assert_cmpint (obs_detect_encoding ((const guint8 *) "\xFE\xFF\0h", 4, &bom), ==, OBS_ENC_UTF16BE);
	g_assert_cmpint (obs_detect_encoding ((const guint8 *) "caf\xC3\xA9", 5, &bom), ==, OBS_ENC_UTF8);
	g_assert_cmpuint (bom, ==, 0);
	g_assert_cmpint (obs_detect_encoding ((const guint8 *) "caf\xE9 au lait", 12, &bom), ==, OBS_ENC_LATIN1);
	g_assert_cmpint (obs_detect_encoding ((const guint8 *) "a\0b", 3, &bom), ==, OBS_ENC_UTF8);
}

static void
test_row_to_utf8 (void)
{
	gboolean trunc;
	gchar *s;
	guint8 big[OBS_RENDER_LINE_CAP + 100];

	s = obs_row_to_utf8 (OBS_ENC_UTF8, (const guint8 *) "ab\xFF" "c\r", 5, &trunc);
	g_assert_cmpstr (s, ==, "ab\xEF\xBF\xBD" "c");
	g_assert_false (trunc);
	g_free (s);

	s = obs_row_to_utf8 (OBS_ENC_UTF16LE, (const guint8 *) "h\0i\0\r\0", 6, &trunc);
	g_assert_cmpstr (s, ==, "hi");
	g_free (s);

	s = obs_row_to_utf8 (OBS_ENC_UTF8, (const guint8 *) "a\0b", 3, &trunc);
	g_assert_cmpstr (s, ==, "a\xE2\x90\x80" "b");
	g_free (s);

	memset (big, 'x', sizeof big);
	s = obs_row_to_utf8 (OBS_ENC_UTF8, big, sizeof big, &trunc);
	g_assert_true (trunc);
	g_assert_cmpuint (strlen (s), ==, OBS_RENDER_LINE_CAP);
	g_free (s);
}

/* 1.6.0: index <-> offset mapping agrees with obs_row_to_utf8 on every
 * character start, for random rows of every encoding (invalid bytes, NUL,
 * CR, LF in byte rows, multi-byte characters). */
static void
check_row_mapping (ObsEncoding enc, const guint8 *d, gsize len)
{
	gboolean t;
	gchar *full = obs_row_to_utf8 (enc, d, len, &t);
	gsize flen = strlen (full);
	gsize idx;
	gsize prev_off = 0;

	g_assert_cmpuint (obs_row_index_to_offset (enc, d, len, 0), ==, 0);
	for (idx = 0; idx <= flen + 3; idx++)
	{
		gsize off = obs_row_index_to_offset (enc, d, len, idx);
		gsize back = obs_row_offset_to_index (enc, d, len, off);

		g_assert_cmpuint (off, >=, prev_off);
		g_assert_cmpuint (back, <=, MAX (idx, back));
		if (idx < flen && (((guchar) full[idx]) & 0xC0) != 0x80)
		{
			/* a character start: exact round trip, and the prefix converts
			 * to exactly the display prefix */
			g_assert_cmpuint (back, ==, idx);
			if (off > 0 && d[off - 1] != '\r' && !(obs_encoding_unit (enc) == 2 && d[off - 2 + (enc == OBS_ENC_UTF16LE ? 0 : 1)] == '\r'))
			{
				gchar *pre = obs_row_to_utf8 (enc, d, off, &t);

				g_assert_cmpuint (strlen (pre), ==, idx);
				g_assert_true (memcmp (pre, full, idx) == 0);
				g_free (pre);
			}
		}
		prev_off = off;
	}
	g_free (full);
}

static void
test_row_mapping (void)
{
	GRand *r = g_rand_new_with_seed (77);
	const guint8 pool8[] = { 'a', 'Z', ' ', '\t', 0, '\r', '\n', 0xC3, 0xA9, 0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x98, 0x80, 0xFF, 0x80 };
	guint k;

	for (k = 0; k < 3000; k++)
	{
		guint8 d[64];
		gsize len = (gsize) g_rand_int_range (r, 0, 40);
		gsize i;
		ObsEncoding enc = (ObsEncoding) (k % 3 == 0 ? OBS_ENC_UTF8 : k % 3 == 1 ? OBS_ENC_LATIN1 : (k & 1 ? OBS_ENC_UTF16LE : OBS_ENC_UTF16BE));

		if (enc == OBS_ENC_UTF16LE || enc == OBS_ENC_UTF16BE)
		{
			static const guint units[] = { 'a', 0xE9, 0x20AC, 0, '\r', '\n', 0xD83D, 0xDE00, 'x' };

			len &= ~(gsize) 1;
			for (i = 0; i + 1 < len; i += 2)
			{
				guint u = units[g_rand_int_range (r, 0, k % 7 == 0 ? 9 : 6)];

				/* mostly valid pairs */
				if (u == 0xD83D && i + 3 < len && k % 7 != 0)
				{
					u = 'q';
				}
				d[i + (enc == OBS_ENC_UTF16LE ? 0 : 1)] = (guint8) (u & 0xFF);
				d[i + (enc == OBS_ENC_UTF16LE ? 1 : 0)] = (guint8) (u >> 8);
			}
		}
		else
		{
			for (i = 0; i < len; i++)
			{
				d[i] = pool8[g_rand_int_range (r, 0, G_N_ELEMENTS (pool8))];
			}
		}
		check_row_mapping (enc, d, len);
	}

	/* explicit: "é€x" in UTF-8 */
	{
		const guint8 s[] = { 0xC3, 0xA9, 0xE2, 0x82, 0xAC, 'x', '\r' };

		g_assert_cmpuint (obs_row_index_to_offset (OBS_ENC_UTF8, s, 7, 2), ==, 2);
		g_assert_cmpuint (obs_row_index_to_offset (OBS_ENC_UTF8, s, 7, 3), ==, 2);
		g_assert_cmpuint (obs_row_index_to_offset (OBS_ENC_UTF8, s, 7, 5), ==, 5);
		g_assert_cmpuint (obs_row_index_to_offset (OBS_ENC_UTF8, s, 7, 99), ==, 6);
		g_assert_cmpuint (obs_row_offset_to_index (OBS_ENC_UTF8, s, 7, 5), ==, 5);
	}
	/* clipboard conversion */
	{
		gchar *c = obs_bytes_to_utf8 (OBS_ENC_UTF8, (const guint8 *) "a\0b\xFFz\r\n", 7);

		g_assert_cmpstr (c, ==, "a\xE2\x90\x80" "b\xEF\xBF\xBDz\r\n");
		g_free (c);
		c = obs_bytes_to_utf8 (OBS_ENC_LATIN1, (const guint8 *) "caf\xE9\n", 5);
		g_assert_cmpstr (c, ==, "caf\xC3\xA9\n");
		g_free (c);
		c = obs_bytes_to_utf8 (OBS_ENC_UTF16LE, (const guint8 *) "h\0\x3D\xD8i\0", 6);
		g_assert_cmpstr (c, ==, "h\xEF\xBF\xBDi");
		g_free (c);
	}
	g_rand_free (r);
}

/* ---- line index ------------------------------------------------------------ */

static void
check_index_against_naive (const guint8 *data,
                           gsize         len)
{
	ObsSource *src = obs_source_new_from_data (data, len);
	ObsLineIndex *idx = obs_line_index_new (src);
	guint unit = obs_encoding_unit (obs_source_get_encoding (src));
	guint bom = obs_source_get_bom_len (src);
	GArray *starts = g_array_new (FALSE, FALSE, sizeof (guint64));
	guint64 s = bom;
	guint64 i;

	obs_line_index_build (idx, NULL, NULL, NULL);
	g_assert_true (obs_line_index_is_complete (idx));

	g_array_append_val (starts, s);
	for (i = bom; i + unit <= len; i += unit)
	{
		gboolean nl = unit == 1 ? data[i] == '\n'
		            : obs_source_get_encoding (src) == OBS_ENC_UTF16LE ? (data[i] == '\n' && data[i + 1] == 0)
		            : (data[i] == 0 && data[i + 1] == '\n');
		if (nl)
		{
			guint64 st = i + unit;
			g_array_append_val (starts, st);
		}
	}

	g_assert_cmpuint (obs_line_index_get_n_lines (idx), ==, starts->len);

	for (i = 0; i < starts->len; i = (starts->len < 4096 || i < 2048 || i + 2048 > starts->len) ? i + 1 : i + 61)
	{
		guint64 off = 0;
		guint64 line = 0;
		guint64 expect = g_array_index (starts, guint64, i);

		g_assert_true (obs_line_index_line_to_offset (idx, i, &off));
		g_assert_cmpuint (off, ==, expect);
		g_assert_true (obs_line_index_offset_to_line (idx, expect, &line));
		g_assert_cmpuint (line, ==, i);
	}

	{
		guint64 off;
		g_assert_false (obs_line_index_line_to_offset (idx, starts->len, &off));
	}

	g_array_unref (starts);
	obs_line_index_free (idx);
	obs_source_unref (src);
}

static void
test_index_small (void)
{
	check_index_against_naive ((const guint8 *) "", 0);
	check_index_against_naive ((const guint8 *) "a", 1);
	check_index_against_naive ((const guint8 *) "\n", 1);
	check_index_against_naive ((const guint8 *) "a\nb\n", 4);
	check_index_against_naive ((const guint8 *) "a\r\nb\r\nc", 7);
	check_index_against_naive ((const guint8 *) "\xEF\xBB\xBF" "x\ny", 6);
	check_index_against_naive ((const guint8 *) "\xFF\xFE" "a\0\n\0b\0\n\0", 10);
	check_index_against_naive ((const guint8 *) "\xFE\xFF" "\0a\0\n\0b", 8);
	/* 0x0A inside a UTF-16 code unit is not a newline */
	check_index_against_naive ((const guint8 *) "\xFF\xFE" "\n\x01\n\0", 6);
}

static void
test_index_multi_block (void)
{
	GRand *r = g_rand_new_with_seed (1234);
	gsize len = 5 * OBS_CHECKPOINT_INTERVAL + 12345;
	guint8 *data = g_malloc (len);
	gsize i;

	for (i = 0; i < len; i++)
	{
		guint32 v = g_rand_int_range (r, 0, 100);
		data[i] = v < 3 ? '\n' : (guint8) ('a' + v % 26);
	}
	/* one line spanning > 1 block */
	memset (data + OBS_CHECKPOINT_INTERVAL - 10, 'z', OBS_CHECKPOINT_INTERVAL + 20);
	check_index_against_naive (data, len);

	/* UTF-16LE with BOM across blocks */
	data[0] = 0xFF;
	data[1] = 0xFE;
	for (i = 2; i + 1 < len; i += 2)
	{
		guint32 v = g_rand_int_range (r, 0, 100);
		data[i] = v < 3 ? '\n' : (guint8) ('a' + v % 26);
		data[i + 1] = v == 50 ? '\n' : 0;
	}
	check_index_against_naive (data, len & ~(gsize) 1);

	g_free (data);
	g_rand_free (r);
}

/* 1.6.0 (D-LAZY-7): >= 8 blocks, so the parallel indexer runs (meson also
 * runs this with OBS_LARGE_THREADS=5); every encoding, newlines on block
 * edges, a line longer than a block and a CRLF/0x0A-in-unit mix. */
static void
test_index_parallel (void)
{
	GRand *r = g_rand_new_with_seed (4321);
	gsize len = 21 * OBS_CHECKPOINT_INTERVAL + 777;
	guint8 *data = g_malloc (len);
	gsize i;
	guint k;

	for (i = 0; i < len; i++)
	{
		guint32 v = g_rand_int_range (r, 0, 100);
		data[i] = v < 2 ? '\n' : v == 2 ? '\r' : (guint8) ('a' + v % 26);
	}
	for (k = 1; k < 21; k += 3)
	{
		data[k * OBS_CHECKPOINT_INTERVAL - 1] = '\n';
		data[k * OBS_CHECKPOINT_INTERVAL] = '\n';
	}
	memset (data + 7 * OBS_CHECKPOINT_INTERVAL - 5, 'z', 2 * OBS_CHECKPOINT_INTERVAL);
	check_index_against_naive (data, len);

	/* UTF-8 BOM */
	memcpy (data, "\xEF\xBB\xBF", 3);
	check_index_against_naive (data, len);

	/* UTF-16LE and BE with BOM, stray 0x0A bytes inside other units */
	for (k = 0; k < 2; k++)
	{
		data[0] = k == 0 ? 0xFF : 0xFE;
		data[1] = k == 0 ? 0xFE : 0xFF;
		for (i = 2; i + 1 < len; i += 2)
		{
			guint32 v = g_rand_int_range (r, 0, 100);
			guint8 lo = v < 3 ? '\n' : (guint8) ('a' + v % 26);
			guint8 hi = v == 50 || v == 51 ? '\n' : 0;

			data[i + (k == 0 ? 0 : 1)] = lo;
			data[i + (k == 0 ? 1 : 0)] = hi;
		}
		check_index_against_naive (data, len & ~(gsize) 1);
	}

	g_free (data);
	g_rand_free (r);
}

/* Cancelling mid-build leaves an incomplete but consistent index. */
static gboolean cancel_after_cb_fired;
static void
cancel_progress (guint64 done, guint64 total, gpointer user_data)
{
	if (done >= 3 * OBS_CHECKPOINT_INTERVAL && !cancel_after_cb_fired)
	{
		cancel_after_cb_fired = TRUE;
		g_cancellable_cancel (G_CANCELLABLE (user_data));
	}
}

static void
test_index_cancel (void)
{
	gsize len = 40 * OBS_CHECKPOINT_INTERVAL;
	guint8 *data = g_malloc (len);
	GCancellable *c = g_cancellable_new ();
	ObsSource *src;
	ObsLineIndex *idx;
	guint64 off;
	gsize i;

	for (i = 0; i < len; i++)
	{
		data[i] = i % 100 == 99 ? '\n' : 'x';
	}
	src = obs_source_new_from_data (data, len);
	idx = obs_line_index_new (src);
	cancel_after_cb_fired = FALSE;
	obs_line_index_build (idx, c, cancel_progress, c);
	g_assert_true (cancel_after_cb_fired);
	g_assert_false (obs_line_index_is_complete (idx));
	g_assert_cmpuint (obs_line_index_get_indexed_bytes (idx), >=, 3 * OBS_CHECKPOINT_INTERVAL);
	g_assert_true (obs_line_index_line_to_offset (idx, 100, &off));
	g_assert_cmpuint (off, ==, 100 * 100);

	/* a second build completes it */
	obs_line_index_build (idx, NULL, NULL, NULL);
	g_assert_true (obs_line_index_is_complete (idx));
	g_assert_cmpuint (obs_line_index_get_n_lines (idx), ==, len / 100 + 1);

	obs_line_index_free (idx);
	obs_source_unref (src);
	g_object_unref (c);
	g_free (data);
}

static void
test_index_no_newline_long (void)
{
	gsize len = 3 * OBS_CHECKPOINT_INTERVAL;
	guint8 *data = g_malloc (len);
	ObsSource *src;
	ObsLineIndex *idx;

	memset (data, 'q', len);
	src = obs_source_new_from_data (data, len);
	idx = obs_line_index_new (src);
	obs_line_index_build (idx, NULL, NULL, NULL);
	g_assert_cmpuint (obs_line_index_get_n_lines (idx), ==, 1);
	g_assert_cmpuint (obs_line_index_get_max_line_len (idx), ==, len);
	g_assert_true (obs_line_index_get_max_line_len (idx) > OBS_BYTE_MODE_LINE_LIMIT);

	obs_line_index_free (idx);
	obs_source_unref (src);
	g_free (data);
}

/* Index built on a worker thread while readers query it (TSan target). */
static gpointer
build_thread (gpointer idx)
{
	obs_line_index_build (idx, NULL, NULL, NULL);
	return NULL;
}

static void
test_index_concurrent (void)
{
	gsize len = 12 * OBS_CHECKPOINT_INTERVAL;
	guint8 *data = g_malloc (len);
	ObsSource *src;
	ObsLineIndex *idx;
	GThread *t;
	gsize i;
	guint64 reads = 0;

	for (i = 0; i < len; i++)
	{
		data[i] = (i % 61 == 60) ? '\n' : 'x';
	}
	src = obs_source_new_from_data (data, len);
	idx = obs_line_index_new (src);
	t = g_thread_new ("idx", build_thread, idx);

	while (!obs_line_index_is_complete (idx))
	{
		guint64 est = obs_line_index_estimate_n_lines (idx);
		guint64 line = est / 2;
		guint64 off;

		if (obs_line_index_line_to_offset (idx, line, &off))
		{
			g_assert_cmpuint (off, ==, line * 61);
		}
		(void) obs_line_index_get_max_line_len (idx);
		reads++;
	}
	g_thread_join (t);

	g_assert_cmpuint (obs_line_index_get_n_lines (idx), ==, len / 61 + 1);
	g_test_message ("concurrent reads during build: %" G_GUINT64_FORMAT, reads);

	obs_line_index_free (idx);
	obs_source_unref (src);
	g_free (data);
}

/* ---- search ---------------------------------------------------------------- */

static void
test_search (void)
{
	const gchar *text = "foo bar FOO foo\nbarfoo";
	ObsSource *src = obs_source_new_from_data ((const guint8 *) text, strlen (text));
	guint64 off;
	guint64 len;
	guint64 from = 0;
	GArray *hits = g_array_new (FALSE, FALSE, sizeof (guint64));

	while (obs_search (src, "foo", from, FALSE, FALSE, NULL, &off, &len))
	{
		g_array_append_val (hits, off);
		from = off + len;
	}
	g_assert_cmpuint (hits->len, ==, 3);
	g_assert_cmpuint (g_array_index (hits, guint64, 0), ==, 0);
	g_assert_cmpuint (g_array_index (hits, guint64, 1), ==, 12);
	g_assert_cmpuint (g_array_index (hits, guint64, 2), ==, 19);

	g_assert_true (obs_search (src, "foo", 12, TRUE, FALSE, NULL, &off, &len));
	g_assert_cmpuint (off, ==, 0);
	g_assert_true (obs_search (src, "foo", 5, FALSE, TRUE, NULL, &off, &len));
	g_assert_cmpuint (off, ==, 8);
	g_assert_false (obs_search (src, "zzz", 0, FALSE, FALSE, NULL, &off, &len));

	g_array_unref (hits);
	obs_source_unref (src);
}

static void
test_search_chunk_boundary (void)
{
	gsize len = (4u << 20) * 2 + 7;
	guint8 *data = g_malloc0 (len);
	ObsSource *src;
	guint64 off;
	guint64 mlen;
	gsize pos = (4u << 20) - 2;

	memset (data, '.', len);
	memcpy (data + pos, "NEEDLE", 6);
	src = obs_source_new_from_data (data, len);
	g_assert_true (obs_search (src, "NEEDLE", 0, FALSE, FALSE, NULL, &off, &mlen));
	g_assert_cmpuint (off, ==, pos);
	g_assert_true (obs_search (src, "NEEDLE", len, TRUE, FALSE, NULL, &off, &mlen));
	g_assert_cmpuint (off, ==, pos);
	obs_source_unref (src);
	g_free (data);
}

/* 1.6.0 (D-LAZY-7): forward and backward iteration over all matches of a
 * 40 MiB buffer (windows large enough for the parallel split) equals a naive
 * scan, case-sensitive and -insensitive, matches on window/segment edges. */
static gboolean
naive_eq (const guint8 *p, const gchar *n, gsize nl, gboolean fold)
{
	gsize i;

	for (i = 0; i < nl; i++)
	{
		if ((fold ? g_ascii_tolower (p[i]) : p[i]) != (fold ? g_ascii_tolower (n[i]) : n[i]))
		{
			return FALSE;
		}
	}
	return TRUE;
}

static void
test_search_parallel (void)
{
	GRand *r = g_rand_new_with_seed (99);
	gsize len = 40u << 20;
	guint8 *data = g_malloc (len);
	const gchar *needles[] = { "Needle", "q", "abcabc", "x\ny" };
	ObsSource *src;
	gsize i;
	guint k;

	for (i = 0; i < len; i++)
	{
		data[i] = (guint8) "abcxyz\n "[g_rand_int_range (r, 0, 8)];
	}
	for (k = 0; k < 60; k++)
	{
		gsize pos = k < 30 ? (gsize) g_rand_int_range (r, 0, (gint32) (len - 8))
		                   : ((gsize) (k - 29) << 20) - 3 + k % 5;

		memcpy (data + pos, k % 2 ? "NEEDLE" : "needle", 6);
		data[(gsize) g_rand_int_range (r, 0, (gint32) len)] = k % 2 ? 'Q' : 'q';
	}
	memcpy (data + len - 6, "Needle", 6);
	src = obs_source_new_from_data (data, len);

	for (k = 0; k < G_N_ELEMENTS (needles) * 2; k++)
	{
		const gchar *n = needles[k / 2];
		gboolean fold = k % 2;
		gsize nl = strlen (n);
		GArray *expect = g_array_new (FALSE, FALSE, sizeof (guint64));
		guint64 from = 0;
		guint64 off;
		guint64 mlen;
		guint j = 0;

		for (i = 0; i + nl <= len;)
		{
			if (naive_eq (data + i, n, nl, fold))
			{
				guint64 v = i;
				g_array_append_val (expect, v);
				i += nl;
			}
			else
			{
				i++;
			}
		}
		/* dense needles: check only a prefix and the last match */
		while (j < MIN (expect->len, 2000u) && obs_search (src, n, from, FALSE, fold, NULL, &off, &mlen))
		{
			g_assert_cmpuint (off, ==, g_array_index (expect, guint64, j));
			g_assert_cmpuint (mlen, ==, nl);
			from = off + mlen;
			j++;
		}
		g_assert_cmpuint (j, ==, MIN (expect->len, 2000u));
		if (expect->len <= 2000)
		{
			g_assert_false (obs_search (src, n, from, FALSE, fold, NULL, &off, &mlen));
		}

		/* backward from the end: the last non-overlapping-from-start match
		 * may differ for self-overlapping needles, so compare with the
		 * last start position instead */
		{
			gssize last = -1;

			for (i = len - nl + 1; i > 0; i--)
			{
				if (naive_eq (data + i - 1, n, nl, fold))
				{
					last = (gssize) (i - 1);
					break;
				}
			}
			g_assert_true (obs_search (src, n, len, TRUE, fold, NULL, &off, &mlen));
			g_assert_cmpint ((gssize) off, ==, last);
			/* and from just after the first expected match */
			g_assert_true (obs_search (src, n, g_array_index (expect, guint64, 0) + 1, TRUE, fold, NULL, &off, &mlen));
			g_assert_cmpuint (off, ==, g_array_index (expect, guint64, 0));
		}
		g_array_unref (expect);
	}

	obs_source_unref (src);
	g_free (data);
	g_rand_free (r);
}

static void
test_search_utf16 (void)
{
	const guint8 d[] = { 0xFF, 0xFE, 'a', 0, 'b', 0, 'c', 0, 'b', 0, 'c', 0 };
	ObsSource *src = obs_source_new_from_data (d, sizeof d);
	guint64 off;
	guint64 len;

	g_assert_true (obs_search (src, "bc", 0, FALSE, FALSE, NULL, &off, &len));
	g_assert_cmpuint (off, ==, 4);
	g_assert_cmpuint (len, ==, 4);
	g_assert_true (obs_search (src, "bc", 6, FALSE, FALSE, NULL, &off, &len));
	g_assert_cmpuint (off, ==, 8);
	obs_source_unref (src);
}

/* ---- piece table ------------------------------------------------------------ */

static void
model_insert (GByteArray   *a,
              guint         pos,
              const guint8 *data,
              guint         n)
{
	guint old = a->len;

	g_byte_array_set_size (a, old + n);
	memmove (a->data + pos + n, a->data + pos, old - pos);
	memcpy (a->data + pos, data, n);
}

static void
assert_pt_equals (ObsPieceTable *pt,
                  GByteArray    *model)
{
	guint8 *buf = g_malloc (model->len + 1);
	gsize n;

	g_assert_cmpuint (obs_piece_table_get_length (pt), ==, model->len);
	n = obs_piece_table_read (pt, 0, buf, model->len);
	g_assert_cmpuint (n, ==, model->len);
	g_assert_true (memcmp (buf, model->data, model->len) == 0);
	g_free (buf);
}

static void
test_piece_table_basic (void)
{
	const gchar *orig = "Hello world";
	ObsSource *src = obs_source_new_from_data ((const guint8 *) orig, strlen (orig));
	ObsPieceTable *pt = obs_piece_table_new (src, tmpdir, NULL);
	guint8 buf[64];
	gsize n;

	g_assert_nonnull (pt);
	g_assert_true (obs_piece_table_insert (pt, 5, (const guint8 *) ",", 1, NULL));
	g_assert_true (obs_piece_table_delete (pt, 0, 1));
	g_assert_true (obs_piece_table_insert (pt, 0, (const guint8 *) "J", 1, NULL));
	n = obs_piece_table_read (pt, 0, buf, sizeof buf);
	g_assert_cmpmem (buf, n, "Jello, world", 12);

	g_assert_true (obs_piece_table_undo (pt));
	g_assert_true (obs_piece_table_undo (pt));
	n = obs_piece_table_read (pt, 0, buf, sizeof buf);
	g_assert_cmpmem (buf, n, "Hello, world", 12);
	g_assert_true (obs_piece_table_redo (pt));
	n = obs_piece_table_read (pt, 0, buf, sizeof buf);
	g_assert_cmpmem (buf, n, "ello, world", 11);
	g_assert_true (obs_piece_table_undo (pt));
	g_assert_true (obs_piece_table_undo (pt));
	n = obs_piece_table_read (pt, 0, buf, sizeof buf);
	g_assert_cmpmem (buf, n, orig, strlen (orig));
	g_assert_false (obs_piece_table_undo (pt));

	obs_piece_table_free (pt);
	obs_source_unref (src);
}

/* T-LAZY-3: random insert/delete (+undo/redo) vs a naive byte-array model. */
static void
test_piece_table_property (void)
{
	const gchar *env = g_getenv ("OBS_PT_OPS");
	guint64 ops = env != NULL ? g_ascii_strtoull (env, NULL, 10) : 1000000;
	guint64 sample_every = MAX (ops / 100, 1);
	GRand *r = g_rand_new_with_seed (20261212);
	gsize orig_len = 64 * 1024;
	guint8 *orig = g_malloc (orig_len);
	GByteArray *model = g_byte_array_new ();
	GPtrArray *history = g_ptr_array_new_with_free_func ((GDestroyNotify) g_byte_array_unref);
	ObsSource *src;
	ObsPieceTable *pt;
	guint64 i;
	guint64 samples = 0;
	gsize k;
	guint64 undos = 0;

	for (k = 0; k < orig_len; k++)
	{
		orig[k] = (guint8) g_rand_int_range (r, 0, 256);
	}
	g_byte_array_append (model, orig, (guint) orig_len);

	src = obs_source_new_from_data (orig, orig_len);
	pt = obs_piece_table_new (src, tmpdir, NULL);
	g_assert_nonnull (pt);

	for (i = 0; i < ops; i++)
	{
		guint32 op = g_rand_int_range (r, 0, 100);

		if (op < 48 || model->len == 0)
		{
			guint8 ins[16];
			guint n = g_rand_int_range (r, 1, 17);
			guint64 pos = g_rand_int_range (r, 0, (gint32) model->len + 1);
			guint j;

			for (j = 0; j < n; j++)
			{
				ins[j] = (guint8) g_rand_int_range (r, 0, 256);
			}
			g_assert_true (obs_piece_table_insert (pt, pos, ins, n, NULL));
			model_insert (model, (guint) pos, ins, n);
		}
		else if (op < 96)
		{
			guint64 pos = g_rand_int_range (r, 0, (gint32) model->len);
			guint64 want = (guint64) g_rand_int_range (r, 1, 17);
			guint64 n = MIN (want, model->len - pos);

			g_assert_true (obs_piece_table_delete (pt, pos, n));
			g_byte_array_remove_range (model, (guint) pos, (guint) n);
		}
		else
		{
			/* undo then redo: content must be back to the current model */
			if (obs_piece_table_can_undo (pt))
			{
				g_assert_true (obs_piece_table_undo (pt));
				g_assert_true (obs_piece_table_redo (pt));
				undos++;
			}
		}

		/* local window check after every op */
		if (model->len > 0)
		{
			guint64 p = g_rand_int_range (r, 0, (gint32) model->len);
			guint8 w[32];
			gsize n = obs_piece_table_read (pt, p, w, sizeof w);

			g_assert_cmpuint (n, ==, MIN (sizeof w, model->len - p));
			g_assert_true (memcmp (w, model->data + p, n) == 0);
		}

		if ((i + 1) % sample_every == 0)
		{
			assert_pt_equals (pt, model);
			samples++;
		}
	}

	assert_pt_equals (pt, model);

	/* Full undo back to the original, then full redo. */
	{
		GByteArray *final = g_byte_array_new ();
		g_byte_array_append (final, model->data, model->len);

		while (obs_piece_table_undo (pt))
			;
		g_byte_array_set_size (model, 0);
		g_byte_array_append (model, orig, (guint) orig_len);
		assert_pt_equals (pt, model);

		while (obs_piece_table_redo (pt))
			;
		assert_pt_equals (pt, final);
		g_byte_array_unref (final);
	}

	g_test_message ("T-LAZY-3: ops=%" G_GUINT64_FORMAT " full-compare-samples=%" G_GUINT64_FORMAT
	                " undo/redo-pairs=%" G_GUINT64_FORMAT " pieces=%u",
	                ops, samples, undos, obs_piece_table_get_n_pieces (pt));
	g_print ("T-LAZY-3 RESULT ops=%" G_GUINT64_FORMAT " samples=%" G_GUINT64_FORMAT " status=PASS\n",
	         ops, samples);

	obs_piece_table_free (pt);
	obs_source_unref (src);
	g_byte_array_unref (model);
	g_ptr_array_unref (history);
	g_rand_free (r);
	g_free (orig);
}

static void
test_save_atomic (void)
{
	const gchar *content = "line1\nline2\n";
	gchar *path = write_tmp ("save.txt", (const guint8 *) content, strlen (content));
	ObsSource *src;
	ObsPieceTable *pt;
	gchar *out = NULL;
	gsize out_len;
	GStatBuf st;

	g_chmod (path, 0640);
	src = obs_source_open (path, NULL);
	g_assert_nonnull (src);
	pt = obs_piece_table_new (src, tmpdir, NULL);

	/* unmodified save: identical bytes */
	g_assert_true (obs_piece_table_save_atomic (pt, path, NULL));
	g_assert_true (g_file_get_contents (path, &out, &out_len, NULL));
	g_assert_cmpmem (out, out_len, content, strlen (content));
	g_free (out);
	g_assert_cmpint (g_stat (path, &st), ==, 0);
	g_assert_cmpuint (st.st_mode & 07777, ==, 0640);

	g_assert_true (obs_piece_table_insert (pt, 6, (const guint8 *) "new\n", 4, NULL));
	g_assert_true (obs_piece_table_save_atomic (pt, path, NULL));
	g_assert_true (g_file_get_contents (path, &out, &out_len, NULL));
	g_assert_cmpmem (out, out_len, "line1\nnew\nline2\n", 16);
	g_free (out);

	/* the source mapping still reads the old inode */
	{
		guint8 b[5];
		g_assert_cmpuint (obs_source_read (src, 0, b, 5), ==, 5);
		g_assert_cmpmem (b, 5, "line1", 5);
	}

	obs_piece_table_free (pt);
	obs_source_unref (src);
	g_free (path);
}

static void
test_open_not_regular (void)
{
	GError *error = NULL;
	ObsSource *src = obs_source_open ("/dev/zero", &error);
	gchar *link = g_build_filename (tmpdir, "zero-link", NULL);

	g_assert_null (src);
	g_assert_error (error, OBS_ERROR, OBS_ERROR_NOT_REGULAR);
	g_clear_error (&error);

	g_assert_cmpint (symlink ("/dev/zero", link), ==, 0);
	src = obs_source_open (link, &error);
	g_assert_null (src);
	g_assert_error (error, OBS_ERROR, OBS_ERROR_NOT_REGULAR);
	g_clear_error (&error);
	g_free (link);
}

int
main (int argc, char **argv)
{
	int ret;

	g_test_init (&argc, &argv, NULL);
	tmpdir = g_dir_make_tmp ("obs-test-XXXXXX", NULL);

	g_test_add_func ("/large/detect", test_detect);
	g_test_add_func ("/large/row-to-utf8", test_row_to_utf8);
	g_test_add_func ("/large/row-mapping", test_row_mapping);
	g_test_add_func ("/large/index/small", test_index_small);
	g_test_add_func ("/large/index/multi-block", test_index_multi_block);
	g_test_add_func ("/large/index/parallel", test_index_parallel);
	g_test_add_func ("/large/index/cancel", test_index_cancel);
	g_test_add_func ("/large/index/no-newline", test_index_no_newline_long);
	g_test_add_func ("/large/index/concurrent", test_index_concurrent);
	g_test_add_func ("/large/search/basic", test_search);
	g_test_add_func ("/large/search/chunk-boundary", test_search_chunk_boundary);
	g_test_add_func ("/large/search/parallel", test_search_parallel);
	g_test_add_func ("/large/search/utf16", test_search_utf16);
	g_test_add_func ("/large/piece-table/basic", test_piece_table_basic);
	g_test_add_func ("/large/piece-table/property", test_piece_table_property);
	g_test_add_func ("/large/save/atomic", test_save_atomic);
	g_test_add_func ("/large/open/not-regular", test_open_not_regular);

	ret = g_test_run ();

	{
		gchar *cmd = g_strdup_printf ("rm -rf '%s'", tmpdir);
		ret |= system (cmd) != 0;
		g_free (cmd);
	}
	g_free (tmpdir);
	return ret;
}
