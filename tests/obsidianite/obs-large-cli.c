/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Command-line driver of the large-document core, used by tests/lazy/run-t-lazy.sh.
 *   obs-large-cli search FILE NEEDLE       byte offsets of all matches (one per line)
 *   obs-large-cli index FILE               newline count, line count, max line, seconds
 *   obs-large-cli save FILE [PREFIX]       open, insert PREFIX at 0 (optional), save over FILE
 *   obs-large-cli bench FILE NEEDLE        core timings (index, search) as one JSON line
 */
#include "obs-large-core.h"
#include <stdio.h>
#include <string.h>

int
main (int argc, char **argv)
{
	GError *error = NULL;
	ObsSource *src;

	if (argc < 3)
	{
		fprintf (stderr, "usage: %s search|index|save FILE [ARG]\n", argv[0]);
		return 2;
	}

	src = obs_source_open (argv[2], &error);
	if (src == NULL)
	{
		fprintf (stderr, "open: %s\n", error->message);
		return 1;
	}

	if (g_str_equal (argv[1], "search") && argc == 4)
	{
		guint64 from = 0;
		guint64 off;
		guint64 len;

		while (obs_search (src, argv[3], from, FALSE, FALSE, NULL, &off, &len))
		{
			printf ("%" G_GUINT64_FORMAT "\n", off);
			from = off + len;
		}
	}
	else if (g_str_equal (argv[1], "index"))
	{
		ObsLineIndex *idx = obs_line_index_new (src);
		gint64 t0 = g_get_monotonic_time ();

		obs_line_index_build (idx, NULL, NULL, NULL);
		printf ("lines=%" G_GUINT64_FORMAT " max_line=%" G_GUINT64_FORMAT " seconds=%.3f\n",
		        obs_line_index_get_n_lines (idx), obs_line_index_get_max_line_len (idx),
		        (g_get_monotonic_time () - t0) / 1e6);
		obs_line_index_free (idx);
	}
	else if (g_str_equal (argv[1], "bench") && argc == 4)
	{
		/* 1.6.0: core timings, one JSON line: index, absent-needle search
		 * forward (case-sensitive / -insensitive) and backward. */
		ObsLineIndex *idx = obs_line_index_new (src);
		guint64 size = obs_source_get_size (src);
		guint64 off;
		guint64 len;
		gint64 t0 = g_get_monotonic_time ();
		gdouble t_idx, t_cs, t_ci, t_bw;

		obs_line_index_build (idx, NULL, NULL, NULL);
		t_idx = (g_get_monotonic_time () - t0) / 1e6;
		t0 = g_get_monotonic_time ();
		(void) obs_search (src, argv[3], 0, FALSE, FALSE, NULL, &off, &len);
		t_cs = (g_get_monotonic_time () - t0) / 1e6;
		t0 = g_get_monotonic_time ();
		(void) obs_search (src, argv[3], 0, FALSE, TRUE, NULL, &off, &len);
		t_ci = (g_get_monotonic_time () - t0) / 1e6;
		t0 = g_get_monotonic_time ();
		(void) obs_search (src, argv[3], size, TRUE, FALSE, NULL, &off, &len);
		t_bw = (g_get_monotonic_time () - t0) / 1e6;
		printf ("{\"size\":%" G_GUINT64_FORMAT ",\"lines\":%" G_GUINT64_FORMAT
		        ",\"index_s\":%.3f,\"search_cs_s\":%.3f,\"search_ci_s\":%.3f,\"search_back_s\":%.3f}\n",
		        size, obs_line_index_get_n_lines (idx), t_idx, t_cs, t_ci, t_bw);
		obs_line_index_free (idx);
	}
	else if (g_str_equal (argv[1], "save"))
	{
		gchar *dir = g_path_get_dirname (argv[2]);
		ObsPieceTable *pt = obs_piece_table_new (src, dir, &error);
		gint64 t0 = g_get_monotonic_time ();

		g_free (dir);
		if (pt == NULL || (argc == 4 && !obs_piece_table_insert (pt, 0, (const guint8 *) argv[3], strlen (argv[3]), &error)) ||
		    !obs_piece_table_save_atomic (pt, argv[2], &error))
		{
			fprintf (stderr, "save: %s\n", error != NULL ? error->message : "?");
			return 1;
		}
		printf ("saved seconds=%.3f\n", (g_get_monotonic_time () - t0) / 1e6);
		obs_piece_table_free (pt);
	}
	else
	{
		return 2;
	}

	obs_source_unref (src);
	return 0;
}
