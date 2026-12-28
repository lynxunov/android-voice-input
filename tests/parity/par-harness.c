/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Differential parity harness. Built twice from this one source: against the
 * unmodified gedit 51.1 install and against the fork install; outputs are
 * compared byte for byte (tests/parity/run-parity.sh).
 *
 *   par-harness search FILE        T-PAR-3: match sets and replace-all
 *   par-harness highlight OUTDIR   T-PAR-5: highlight tag ranges per language
 *   par-harness undo               T-PAR-4 (scripted part): undo/redo
 *
 * Only public libgedit API (GeditDocument) plus the GtkSourceView API that
 * gedit uses for these features.
 */

#include <gedit/gedit-document.h>
#include <tepl/tepl.h>
#include <string.h>
#include <stdio.h>

static GeditDocument *
new_doc_with (const gchar *text)
{
	GeditDocument *doc = gedit_document_new ();
	gtk_text_buffer_set_text (GTK_TEXT_BUFFER (doc), text, -1);
	return doc;
}

/* ---- T-PAR-3 --------------------------------------------------------------- */

static void
dump_matches (GtkSourceSearchContext *ctx,
              GtkTextBuffer          *buf,
              const gchar            *label)
{
	GtkTextIter it;
	GtkTextIter ms;
	GtkTextIter me;
	gboolean wrapped = FALSE;
	gint n = 0;
	gint first = -1;

	gtk_text_buffer_get_start_iter (buf, &it);
	printf ("[%s]", label);
	while (gtk_source_search_context_forward (ctx, &it, &ms, &me, &wrapped) && n < 2000)
	{
		gint o = gtk_text_iter_get_offset (&ms);

		if (wrapped || o == first)
		{
			break;
		}
		if (first < 0)
		{
			first = o;
		}
		printf (" %d-%d", o, gtk_text_iter_get_offset (&me));
		it = me;
		if (gtk_text_iter_equal (&ms, &me))
		{
			if (!gtk_text_iter_forward_char (&it))
			{
				break;
			}
		}
		n++;
	}
	printf (" (n=%d)\n", n);
}

static int
cmd_search (const gchar *path)
{
	static const struct
	{
		const gchar *label;
		const gchar *pattern;
		gboolean regex;
		gboolean case_sensitive;
		gboolean word;
		gboolean wrap;
		const gchar *replacement;
	} cases[] = {
		{ "plain", "the", FALSE, FALSE, FALSE, TRUE, "THE" },
		{ "plain-case", "The", FALSE, TRUE, FALSE, TRUE, "x" },
		{ "plain-word", "in", FALSE, FALSE, TRUE, TRUE, "IN" },
		{ "plain-nowrap", "a", FALSE, FALSE, FALSE, FALSE, "A" },
		{ "regex", "[a-z]+ing\\b", TRUE, FALSE, FALSE, TRUE, "<\\0>" },
		{ "regex-case", "^[A-Z].*$", TRUE, TRUE, FALSE, TRUE, "L:\\0" },
		{ "regex-group", "(\\w+)@(\\w+)", TRUE, FALSE, FALSE, TRUE, "\\2 at \\1" },
		{ "regex-escape", "\\t|\\\\n", TRUE, FALSE, FALSE, TRUE, "<tab>" },
		{ "unicode", "\xC3\xA9t\xC3\xA9", FALSE, FALSE, FALSE, TRUE, "ete" },
		{ "unicode-fold", "\xC3\x89T\xC3\x89", FALSE, FALSE, FALSE, TRUE, "E" },
		{ "empty-regex-match", "x*", TRUE, FALSE, FALSE, TRUE, "-" },
	};
	gchar *text = NULL;
	guint i;

	if (!g_file_get_contents (path, &text, NULL, NULL))
	{
		return 2;
	}

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		GeditDocument *doc = new_doc_with (text);
		GtkSourceSearchSettings *settings = gtk_source_search_settings_new ();
		GtkSourceSearchContext *ctx;
		GtkTextIter s;
		GtkTextIter e;
		gchar *after;
		guint replaced;
		GError *error = NULL;

		gtk_source_search_settings_set_search_text (settings, cases[i].pattern);
		gtk_source_search_settings_set_regex_enabled (settings, cases[i].regex);
		gtk_source_search_settings_set_case_sensitive (settings, cases[i].case_sensitive);
		gtk_source_search_settings_set_at_word_boundaries (settings, cases[i].word);
		gtk_source_search_settings_set_wrap_around (settings, cases[i].wrap);

		ctx = gtk_source_search_context_new (GTK_SOURCE_BUFFER (doc), settings);
		/* As gedit does for the search bar / replace dialog. */
		gedit_document_set_search_context (doc, ctx);

		dump_matches (ctx, GTK_TEXT_BUFFER (doc), cases[i].label);

		replaced = gtk_source_search_context_replace_all (ctx, cases[i].replacement, -1, &error);
		gtk_text_buffer_get_bounds (GTK_TEXT_BUFFER (doc), &s, &e);
		after = gtk_text_buffer_get_text (GTK_TEXT_BUFFER (doc), &s, &e, TRUE);
		printf ("[%s] replace-all=%u err=%s sha256=%s\n", cases[i].label, replaced,
		        error != NULL ? error->message : "none",
		        g_compute_checksum_for_string (G_CHECKSUM_SHA256, after, -1));
		g_clear_error (&error);
		g_free (after);

		gedit_document_set_search_context (doc, NULL);
		g_object_unref (ctx);
		g_object_unref (settings);
		g_object_unref (doc);
	}

	g_free (text);
	return 0;
}

/* ---- T-PAR-5 --------------------------------------------------------------- */

static const gchar *sample_text =
	"#!/usr/bin/env tool\n"
	"# hash comment\n"
	"// line comment\n"
	"/* block\n   comment */\n"
	"-- sql comment\n"
	"; lisp comment\n"
	"% tex comment\n"
	"<!-- xml comment -->\n"
	"\"double string with \\\"escape\\\" and \\n\"\n"
	"'single string'\n"
	"`backtick string`\n"
	"r\"raw\" b'bytes' f\"fmt {x}\"\n"
	"123 0x1F 0b101 0o17 1.5e-3 42L 3.14f\n"
	"if else elif for while do return break continue switch case default\n"
	"function def class struct enum union interface module import from export\n"
	"public private protected static const let var val mut fn func sub proc\n"
	"true false null nil None TRUE FALSE NULL undefined self this\n"
	"int float double char bool string void long short unsigned\n"
	"#include <stdio.h>\n#define MACRO(x) ((x) + 1)\n"
	"<tag attr=\"value\" other='v'>text &amp; entity</tag>\n"
	"<?php echo $var; ?> {{ template }} {% block %} ${shell} $(cmd)\n"
	"key: value\n- item\n[section]\nname = value\n"
	"@decorator\n@media screen { .cls #id { color: #fff; } }\n"
	"\\begin{document} \\section{x} $math$ \\end{document}\n"
	"=head1 POD\n=cut\n"
	"diff --git a/x b/x\n+added\n-removed\n@@ -1 +1 @@\n"
	"SELECT * FROM t WHERE a = 1;\n"
	"    indented code\n\ttabbed\n"
	"# Heading\n*emph* **strong** [link](url)\n"
	"end\n";

static gchar *
tag_label (GtkTextTag *tag)
{
	gchar *name = NULL;

	g_object_get (tag, "name", &name, NULL);
	if (name != NULL)
	{
		return name;
	}
	return g_strdup_printf ("p%d", gtk_text_tag_get_priority (tag));
}

static gint
cmp_str (gconstpointer a,
         gconstpointer b)
{
	return strcmp (*(const gchar * const *) a, *(const gchar * const *) b);
}

static void
dump_highlight (GeditDocument *doc,
                FILE          *out)
{
	GtkTextBuffer *buf = GTK_TEXT_BUFFER (doc);
	GtkTextIter it;
	GtkTextIter start;
	GtkTextIter end;

	gtk_text_buffer_get_bounds (buf, &start, &end);
	gtk_source_buffer_ensure_highlight (GTK_SOURCE_BUFFER (doc), &start, &end);

	it = start;
	do
	{
		GSList *tags = gtk_text_iter_get_tags (&it);
		GPtrArray *labels = g_ptr_array_new_with_free_func (g_free);
		GSList *l;
		guint i;

		for (l = tags; l != NULL; l = l->next)
		{
			g_ptr_array_add (labels, tag_label (l->data));
		}
		g_ptr_array_sort (labels, cmp_str);

		fprintf (out, "%d:", gtk_text_iter_get_offset (&it));
		for (i = 0; i < labels->len; i++)
		{
			fprintf (out, " %s", (const gchar *) g_ptr_array_index (labels, i));
		}
		fputc ('\n', out);

		g_ptr_array_unref (labels);
		g_slist_free (tags);
	}
	while (gtk_text_iter_forward_to_tag_toggle (&it, NULL) && !gtk_text_iter_is_end (&it));
}

static int
cmd_languages (void)
{
	GtkSourceLanguageManager *lm = gtk_source_language_manager_get_default ();
	const gchar * const *ids = gtk_source_language_manager_get_language_ids (lm);

	for (; ids != NULL && *ids != NULL; ids++)
	{
		printf ("%s\n", *ids);
	}
	return 0;
}

/* One language per process: a library abort on one language must not hide
 * the others (run-parity.sh records the exit status of each).
 */
static int
cmd_highlight (const gchar *outdir,
               const gchar *only)
{
	GtkSourceLanguageManager *lm = gtk_source_language_manager_get_default ();
	const gchar * const *ids = gtk_source_language_manager_get_language_ids (lm);
	guint n = 0;

	g_mkdir_with_parents (outdir, 0755);

	for (; ids != NULL && *ids != NULL; ids++)
	{
		if (only != NULL && !g_str_equal (only, *ids))
		{
			continue;
		}
		{
		GtkSourceLanguage *lang = gtk_source_language_manager_get_language (lm, *ids);
		GeditDocument *doc = new_doc_with (sample_text);
		gchar *path = g_strdup_printf ("%s/%s.txt", outdir, *ids);
		FILE *f = fopen (path, "w");

		gtk_source_buffer_set_language (GTK_SOURCE_BUFFER (doc), lang);
		gtk_source_buffer_set_highlight_syntax (GTK_SOURCE_BUFFER (doc), TRUE);
		if (f != NULL)
		{
			dump_highlight (doc, f);
			fclose (f);
			n++;
		}
		g_free (path);
		g_object_unref (doc);
		}
	}

	printf ("languages=%u\n", n);
	return 0;
}

/* ---- T-PAR-4 scripted undo/redo ---------------------------------------------- */

static gchar *
doc_text (GeditDocument *doc)
{
	GtkTextIter s;
	GtkTextIter e;

	gtk_text_buffer_get_bounds (GTK_TEXT_BUFFER (doc), &s, &e);
	return gtk_text_buffer_get_text (GTK_TEXT_BUFFER (doc), &s, &e, TRUE);
}

static int
cmd_undo (void)
{
	GeditDocument *doc = gedit_document_new ();
	GtkTextBuffer *b = GTK_TEXT_BUFFER (doc);
	GtkTextIter it;
	gint i;
	gchar *t;

	for (i = 0; i < 50; i++)
	{
		gchar *w = g_strdup_printf ("w%d ", i);

		gtk_text_buffer_get_end_iter (b, &it);
		gtk_text_buffer_begin_user_action (b);
		gtk_text_buffer_insert (b, &it, w, -1);
		gtk_text_buffer_end_user_action (b);
		g_free (w);
	}
	for (i = 0; i < 20; i++)
	{
		GtkTextIter s;
		GtkTextIter e;

		gtk_text_buffer_get_iter_at_offset (b, &s, i * 3);
		gtk_text_buffer_get_iter_at_offset (b, &e, i * 3 + 2);
		gtk_text_buffer_begin_user_action (b);
		gtk_text_buffer_delete (b, &s, &e);
		gtk_text_buffer_end_user_action (b);
	}

	t = doc_text (doc);
	printf ("after-edits sha256=%s\n", g_compute_checksum_for_string (G_CHECKSUM_SHA256, t, -1));
	g_free (t);

	for (i = 0; i < 30 && gtk_source_buffer_can_undo (GTK_SOURCE_BUFFER (doc)); i++)
	{
		gtk_source_buffer_undo (GTK_SOURCE_BUFFER (doc));
	}
	t = doc_text (doc);
	printf ("after-30-undo sha256=%s can_redo=%d\n", g_compute_checksum_for_string (G_CHECKSUM_SHA256, t, -1),
	        gtk_source_buffer_can_redo (GTK_SOURCE_BUFFER (doc)));
	g_free (t);

	for (i = 0; i < 10; i++)
	{
		gtk_source_buffer_redo (GTK_SOURCE_BUFFER (doc));
	}
	t = doc_text (doc);
	printf ("after-10-redo sha256=%s modified=%d\n", g_compute_checksum_for_string (G_CHECKSUM_SHA256, t, -1),
	        gtk_text_buffer_get_modified (b));
	g_free (t);

	g_object_unref (doc);
	return 0;
}

int
main (int argc, char **argv)
{
	gtk_init (&argc, &argv);
	tepl_init ();

	if (argc == 3 && g_str_equal (argv[1], "search"))
	{
		return cmd_search (argv[2]);
	}
	if (argc >= 3 && g_str_equal (argv[1], "highlight"))
	{
		return cmd_highlight (argv[2], argc >= 4 ? argv[3] : NULL);
	}
	if (argc == 2 && g_str_equal (argv[1], "languages"))
	{
		return cmd_languages ();
	}
	if (argc == 2 && g_str_equal (argv[1], "undo"))
	{
		return cmd_undo ();
	}

	fprintf (stderr, "usage: %s search FILE | highlight OUTDIR | undo\n", argv[0]);
	return 2;
}
