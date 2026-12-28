/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Development tool (not a test): prints the live preview's spans of a
 * Markdown file (or stdin) as "line:col-line:col KIND what 'text'".
 */
#include <stdio.h>
#include <string.h>
#include "obs-md-live.h"

static const char *kinds[] = { "STYLE", "HIDE", "MARK", "RENDER" };
static const char *what_names[] = {
	"H1", "H2", "H3", "H4", "H5", "H6", "EMPH", "STRONG", "STRIKE", "CODE", "CODE_BLOCK", "QUOTE",
	"LINK", "LINK_BLOCKED", "IMAGE_ALT", "HTML", "TABLE", "TABLE_HEADER", "MARKUP_DIM", "FOOTNOTE_REF",
	"TASK_DONE", "HIGHLIGHT", "WIKILINK", "TAG", "COMMENT", "CALLOUT", "CALLOUT_TITLE", "LIST_NUMBER",
	"LIST_GUIDE", "HEADING_MARK", "HTML_STYLE", "MATH_SOURCE", "FRONTMATTER", "FOOTNOTE_DEF", "REF_TEXT",
	"REF_URL", "REF_LABEL", "PARAGRAPH", "LIST_ITEM", "MARKUP", "BULLET", "CHECKBOX", "CHECKBOX_DONE",
	"RULE", "TABLE_ROW", "TABLE_DELIM", "FRONTMATTER_BLOCK", "MATH_BLOCK", "MATH_INLINE", "IMAGE",
	"CALLOUT_MARKER", "STYLESHEET"
};

int
main (int argc, char **argv)
{
	gchar *md = NULL;
	gsize len;
	gchar **lines;
	ObsMdLive *live;
	guint i;

	G_STATIC_ASSERT (G_N_ELEMENTS (what_names) == OBS_MD_N_WHATS);
	if (argc > 1 ? !g_file_get_contents (argv[1], &md, &len, NULL)
	             : !g_io_channel_read_to_end (g_io_channel_unix_new (0), &md, &len, NULL))
	{
		return 2;
	}
	live = obs_md_live_compute (md, len);
	lines = g_strsplit (md, "\n", -1);
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *s = &g_array_index (live->spans, ObsMdSpan, i);
		GString *t = g_string_new (NULL);
		guint l;

		for (l = s->start_line; l <= s->end_line && lines[l] != NULL; l++)
		{
			gsize a = l == s->start_line ? s->start_col : 0;
			gsize b = l == s->end_line ? s->end_col : strlen (lines[l]);
			if (l > s->start_line)
			{
				g_string_append (t, "\\n");
			}
			if (a <= b && b <= strlen (lines[l]))
			{
				g_string_append_len (t, lines[l] + a, (gssize) (b - a));
			}
		}
		printf ("%u:%u-%u:%u %s %s aux=%u '%s'\n", s->start_line, s->start_col, s->end_line, s->end_col,
		        kinds[s->kind], what_names[s->what], s->aux, t->str);
		g_string_free (t, TRUE);
	}
	g_strfreev (lines);
	obs_md_live_free (live);
	g_free (md);
	return 0;
}
