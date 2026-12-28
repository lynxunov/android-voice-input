/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Gate D1 spike: can syntax highlighting of a large document be done per
 * chunk with the GtkSourceView engine used by gedit, without carrying the
 * engine's parser state across chunk boundaries? Highlights FILE once as a
 * whole and once in independent chunks of N lines, and counts the lines
 * whose styling differs. The engine has no API to seed or export its
 * context state, so any difference means chunked highlighting cannot reach
 * T-PAR-5 parity.
 *
 *   spike-d1-highlight FILE LANG_ID CHUNK_LINES
 */

#include <gtksourceview/gtksource.h>
#include <string.h>
#include <stdio.h>

/* Per-line signature: (column, foreground, weight, style) at each toggle. */
static GPtrArray *
line_signatures (GtkSourceBuffer *buf)
{
	GtkTextBuffer *tb = GTK_TEXT_BUFFER (buf);
	GPtrArray *sigs = g_ptr_array_new_with_free_func (g_free);
	GtkTextIter s;
	GtkTextIter e;
	gint lines = gtk_text_buffer_get_line_count (tb);
	gint l;

	gtk_text_buffer_get_bounds (tb, &s, &e);
	gtk_source_buffer_ensure_highlight (buf, &s, &e);

	for (l = 0; l < lines; l++)
	{
		GString *sig = g_string_new (NULL);
		GtkTextIter it;
		GtkTextIter end;

		gtk_text_buffer_get_iter_at_line (tb, &it, l);
		end = it;
		gtk_text_iter_forward_to_line_end (&end);

		while (TRUE)
		{
			GSList *tags = gtk_text_iter_get_tags (&it);
			GSList *t;

			g_string_append_printf (sig, "%d:", gtk_text_iter_get_line_offset (&it));
			for (t = tags; t != NULL; t = t->next)
			{
				GdkRGBA *fg = NULL;
				gboolean fg_set = FALSE;
				gint weight = 0;
				gchar *name = NULL;

				g_object_get (t->data, "foreground-rgba", &fg, "foreground-set", &fg_set,
				              "weight", &weight, "name", &name, NULL);
				if (name != NULL)
				{
					g_string_append_printf (sig, "[%s]", name);
				}
				else if (fg_set && fg != NULL)
				{
					g_string_append_printf (sig, "[%.2f,%.2f,%.2f,%d]", fg->red, fg->green, fg->blue, weight);
				}
				g_free (name);
				if (fg != NULL)
				{
					gdk_rgba_free (fg);
				}
			}
			g_string_append_c (sig, ' ');
			g_slist_free (tags);

			if (!gtk_text_iter_forward_to_tag_toggle (&it, NULL) || gtk_text_iter_compare (&it, &end) >= 0)
			{
				break;
			}
		}
		g_ptr_array_add (sigs, g_string_free (sig, FALSE));
	}

	return sigs;
}

static GtkSourceBuffer *
make_buffer (GtkSourceLanguage    *lang,
             GtkSourceStyleScheme *scheme,
             const gchar          *text,
             gssize                len)
{
	GtkSourceBuffer *b = gtk_source_buffer_new_with_language (lang);

	gtk_source_buffer_set_style_scheme (b, scheme);
	gtk_source_buffer_set_highlight_syntax (b, TRUE);
	gtk_text_buffer_set_text (GTK_TEXT_BUFFER (b), text, (gint) len);
	return b;
}

int
main (int argc, char **argv)
{
	GtkSourceLanguage *lang;
	GtkSourceStyleScheme *scheme;
	GtkSourceBuffer *whole;
	GPtrArray *ref;
	gchar *text = NULL;
	gsize len;
	gchar **lines;
	guint n_lines;
	guint chunk;
	guint start;
	guint mismatched = 0;
	guint boundary_mismatch = 0;

	gtk_init (&argc, &argv);
	gtk_source_init ();

	if (argc != 4 || !g_file_get_contents (argv[1], &text, &len, NULL))
	{
		fprintf (stderr, "usage: %s FILE LANG_ID CHUNK_LINES\n", argv[0]);
		return 2;
	}

	lang = gtk_source_language_manager_get_language (gtk_source_language_manager_get_default (), argv[2]);
	scheme = gtk_source_style_scheme_manager_get_scheme (gtk_source_style_scheme_manager_get_default (), "classic");
	chunk = (guint) g_ascii_strtoull (argv[3], NULL, 10);
	if (lang == NULL || scheme == NULL || chunk == 0)
	{
		fprintf (stderr, "language, scheme or chunk size invalid\n");
		return 2;
	}

	whole = make_buffer (lang, scheme, text, (gssize) len);
	ref = line_signatures (whole);
	lines = g_strsplit (text, "\n", -1);
	n_lines = g_strv_length (lines);

	for (start = 0; start < n_lines; start += chunk)
	{
		guint end = MIN (start + chunk, n_lines);
		gchar *part;
		GtkSourceBuffer *b;
		GPtrArray *sigs;
		guint i;
		gchar *saved = lines[end];

		lines[end] = NULL;
		part = g_strjoinv ("\n", lines + start);
		lines[end] = saved;

		b = make_buffer (lang, scheme, part, -1);
		sigs = line_signatures (b);

		for (i = 0; i < sigs->len && start + i < ref->len; i++)
		{
			if (g_strcmp0 (g_ptr_array_index (sigs, i), g_ptr_array_index (ref, start + i)) != 0)
			{
				mismatched++;
				if (i == 0)
				{
					boundary_mismatch++;
				}
			}
		}

		g_ptr_array_unref (sigs);
		g_object_unref (b);
		g_free (part);
	}

	printf ("D1-SPIKE lang=%s lines=%u chunk=%u mismatched_lines=%u chunks_with_first_line_mismatch=%u result=%s\n",
	        argv[2], n_lines, chunk, mismatched, boundary_mismatch, mismatched == 0 ? "MATCH" : "DIVERGES");

	g_strfreev (lines);
	g_ptr_array_unref (ref);
	g_object_unref (whole);
	g_free (text);
	return mismatched == 0 ? 0 : 1;
}
