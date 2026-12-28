/* SPDX-License-Identifier: GPL-2.0-or-later
 * Fuzz: Markdown live-preview model (pre-pass, cmark-gfm AST walk, HTML/CSS,
 * span positions, blocks, link policy) and the Pango markup of table cells.
 * Traps when a span leaves the text, a hidden or drawn-over span covers
 * anything but markup, an index into links/blocks/styles is out of range,
 * a table or properties block is inconsistent, or the cell markup is not
 * well-formed. */
#include "obs-md-live.h"
#include "obs-uri-policy.h"
#include <string.h>

static void
nop_start (GMarkupParseContext *c, const gchar *n, const gchar **an, const gchar **av, gpointer u, GError **e)
{
	(void) c; (void) n; (void) an; (void) av; (void) u; (void) e;
}

/* the markup of a table cell must parse */
static void
check_cell_markup (const gchar *text, gsize len)
{
	static const GMarkupParser parser = { nop_start, NULL, NULL, NULL, NULL };
	gchar *markup = obs_md_inline_to_markup (text, len);
	gchar *doc = g_strconcat ("<markup>", markup, "</markup>", NULL);
	GMarkupParseContext *ctx = g_markup_parse_context_new (&parser, 0, NULL, NULL);

	if (!g_utf8_validate (markup, -1, NULL) ||
	    !g_markup_parse_context_parse (ctx, doc, -1, NULL) ||
	    !g_markup_parse_context_end_parse (ctx, NULL))
	{
		__builtin_trap ();
	}
	g_markup_parse_context_free (ctx);
	g_free (doc);
	g_free (markup);
}

int LLVMFuzzerTestOneInput (const guint8 *data, size_t size);

int
LLVMFuzzerTestOneInput (const guint8 *data, size_t size)
{
	gchar *text = g_malloc (size + 1);
	ObsMdLive *live;
	guint i;

	memcpy (text, data, size);
	text[size] = '\0';

	live = obs_md_live_compute (text, size);
	for (i = 0; i < live->spans->len; i++)
	{
		const ObsMdSpan *s = &g_array_index (live->spans, ObsMdSpan, i);

		if (s->start_line >= live->n_lines || s->end_line >= live->n_lines ||
		    s->start_line > s->end_line ||
		    (s->start_line == s->end_line && s->start_col > s->end_col) ||
		    s->reveal_first > s->start_line || s->reveal_last < s->end_line ||
		    s->what >= OBS_MD_N_WHATS)
		{
			__builtin_trap ();
		}
		if (s->kind != OBS_MD_SPAN_STYLE && !obs_md_live_span_is_markup_only (s, text, size))
		{
			__builtin_trap ();
		}
		if ((s->what == OBS_MD_LINK || s->what == OBS_MD_LINK_BLOCKED || s->what == OBS_MD_WIKILINK) &&
		    s->aux >= live->links->len)
		{
			__builtin_trap ();
		}
		if ((s->kind == OBS_MD_SPAN_RENDER || s->what == OBS_MD_CODE_BLOCK || s->what == OBS_MD_CALLOUT ||
		     s->what == OBS_MD_CALLOUT_TITLE || s->what == OBS_MD_MATH_SOURCE) &&
		    s->aux >= live->blocks->len)
		{
			__builtin_trap ();
		}
		if ((s->what == OBS_MD_HTML_STYLE || s->what == OBS_MD_PARAGRAPH) && s->aux >= live->styles->len)
		{
			__builtin_trap ();
		}
		if (s->what == OBS_MD_LINK &&
		    obs_link_classify (g_ptr_array_index (live->links, s->aux)) == OBS_LINK_BLOCKED)
		{
			__builtin_trap ();
		}
	}
	for (i = 0; i < live->blocks->len; i++)
	{
		const ObsMdBlock *b = g_ptr_array_index (live->blocks, i);
		guint k;

		if (b->type == OBS_MD_BLOCK_TABLE)
		{
			if (b->cells->len != b->n_rows * b->n_cols || strlen (b->align) != b->n_cols ||
			    b->n_rows > OBS_MD_TABLE_MAX_ROWS || b->n_cols > OBS_MD_TABLE_MAX_COLS)
			{
				__builtin_trap ();
			}
			for (k = 0; k < MIN (b->cells->len, 64u); k++)
			{
				const gchar *cell = g_ptr_array_index (b->cells, k);

				check_cell_markup (cell, strlen (cell));
			}
		}
		if (b->type == OBS_MD_BLOCK_FRONTMATTER &&
		    (b->cells->len != 2 * b->n_rows || strlen (b->align) != b->n_rows))
		{
			__builtin_trap ();
		}
		if (b->text != NULL && !g_utf8_validate (b->text, -1, NULL) && g_utf8_validate (text, size, NULL))
		{
			__builtin_trap ();
		}
	}
	if (size <= 4096 && g_utf8_validate (text, size, NULL))
	{
		check_cell_markup (text, size);
	}
	obs_md_live_free (live);
	g_free (text);
	return 0;
}
