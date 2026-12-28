/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Fuzz: the HTML tag tokenizer and the CSS whitelist of the Markdown live
 * preview (in-document <style> and style="…"). Traps when a tag length
 * leaves the input, a parsed style sets a value it may not (scale, family),
 * or a color does not round-trip. */
#include "obs-md-html.h"
#include <string.h>

int LLVMFuzzerTestOneInput (const guint8 *data, size_t size);

int
LLVMFuzzerTestOneInput (const guint8 *data, size_t size)
{
	gchar *text = g_malloc (size + 1);
	ObsHtmlTag tag;
	ObsMdTextStyle style;
	ObsCss *css;
	gsize i;
	guint32 rgba;
	gchar buf[32];

	memcpy (text, data, size);
	text[size] = '\0';

	/* CSS from the whole input, then every tag in it, styled with it */
	css = obs_css_new ();
	obs_css_add (css, text, size);
	for (i = 0; i < size; i++)
	{
		gsize n;

		if (text[i] != '<')
		{
			continue;
		}
		memset (&tag, 0, sizeof tag);
		n = obs_html_parse_tag (text + i, size - i, &tag);
		if (n > size - i)
		{
			__builtin_trap ();
		}
		if (n > 0)
		{
			memset (&style, 0, sizeof style);
			(void) obs_html_kind (tag.name != NULL ? tag.name : "");
			obs_html_tag_style (&tag, css, &style);
			if ((style.set & OBS_MD_STYLE_SCALE) && !(style.scale > 0.0 && style.scale <= 8.0))
			{
				__builtin_trap ();
			}
			(void) obs_md_text_style_hash (&style);
		}
		obs_html_tag_clear (&tag);
	}
	(void) obs_css_get_n_rules (css);
	memset (&style, 0, sizeof style);
	(void) obs_css_element_style (css, "h1", &style);
	obs_css_free (css);

	memset (&style, 0, sizeof style);
	obs_css_parse_declarations (text, size, &style);
	if ((style.set & OBS_MD_STYLE_SCALE) && !(style.scale > 0.0 && style.scale <= 8.0))
	{
		__builtin_trap ();
	}
	if (memchr (style.family, '\0', sizeof style.family) == NULL ||
	    strpbrk (style.family, "\"';{}<>&") != NULL)
	{
		__builtin_trap ();
	}

	if (size < 64 && obs_css_parse_color (text, &rgba))
	{
		guint32 again = 0;

		if (!obs_css_parse_color (obs_md_color_to_string (rgba, buf), &again) ||
		    ((again ^ rgba) & 0xffffff00u) != 0)
		{
			__builtin_trap ();
		}
	}
	g_free (text);
	return 0;
}
