/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * T-SEC-5 (catastrophic regex): runs the search the way gedit's search bar
 * does (GtkSourceSearchContext attached to a GeditDocument, regex enabled,
 * asynchronous forward search) with exponential-backtracking patterns over a
 * long non-matching line, and prints the elapsed time per pattern.
 *   sec-regex LENGTH
 */
#include <gedit/gedit-document.h>
#include <tepl/tepl.h>
#include <stdio.h>
#include <stdlib.h>

static GMainLoop *loop;
static gboolean found;
static gchar *err_msg;

static void
done_cb (GObject *obj, GAsyncResult *res, gpointer data)
{
	GtkTextIter s, e;
	GError *error = NULL;

	found = gtk_source_search_context_forward_finish (GTK_SOURCE_SEARCH_CONTEXT (obj), res, &s, &e, NULL, &error);
	if (error != NULL)
	{
		err_msg = g_strdup (error->message);
		g_error_free (error);
	}
	g_main_loop_quit (loop);
}

int
main (int argc, char **argv)
{
	static const gchar *patterns[] = { "a+!$" /* control: matches */, "(a+)+$", "(a|aa)+$", "(a|a?)+$", "(.*a){20}$", "^(\\w+\\s?)*$" };
	glong len = argc > 1 ? strtol (argv[1], NULL, 10) : 4096;
	GString *text = g_string_new (NULL);
	guint i;

	gtk_init (&argc, &argv);
	tepl_init ();
	for (i = 0; i < 50; i++)
	{
		glong j;
		for (j = 0; j < len; j++)
			g_string_append_c (text, 'a');
		g_string_append (text, "!\n");
	}

	for (i = 0; i < G_N_ELEMENTS (patterns); i++)
	{
		GeditDocument *doc = gedit_document_new ();
		GtkSourceSearchSettings *settings = gtk_source_search_settings_new ();
		GtkSourceSearchContext *ctx;
		GtkTextIter start;
		gint64 t0;

		gtk_text_buffer_set_text (GTK_TEXT_BUFFER (doc), text->str, -1);
		gtk_source_search_settings_set_search_text (settings, patterns[i]);
		gtk_source_search_settings_set_regex_enabled (settings, TRUE);
		gtk_source_search_settings_set_wrap_around (settings, TRUE);
		ctx = gtk_source_search_context_new (GTK_SOURCE_BUFFER (doc), settings);
		gedit_document_set_search_context (doc, ctx);
		gtk_text_buffer_get_start_iter (GTK_TEXT_BUFFER (doc), &start);

		loop = g_main_loop_new (NULL, FALSE);
		found = FALSE;
		g_clear_pointer (&err_msg, g_free);
		t0 = g_get_monotonic_time ();
		gtk_source_search_context_forward_async (ctx, &start, NULL, done_cb, NULL);
		g_main_loop_run (loop);
		printf ("pattern=%-14s line_len=%ld lines=50 found=%d error=%s seconds=%.3f\n", patterns[i], len,
		        found, err_msg != NULL ? err_msg : "none", (g_get_monotonic_time () - t0) / 1e6);
		fflush (stdout);
		g_main_loop_unref (loop);
		gedit_document_set_search_context (doc, NULL);
		g_object_unref (ctx);
		g_object_unref (settings);
		g_object_unref (doc);
	}
	tepl_finalize ();
	g_string_free (text, TRUE);
	return 0;
}
