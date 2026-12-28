/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Fuzz: the TeX math engine of the Markdown live preview (parser, layout
 * after TeXbook appendix G, cairo drawing). Traps when the node limit is
 * exceeded or an extent is not finite or absurd. The first input byte
 * selects inline or display style. */
#include "obs-math.h"
#include <math.h>
#include <string.h>

int LLVMFuzzerTestOneInput (const guint8 *data, size_t size);

static PangoContext *context;
static cairo_surface_t *surface;
static cairo_t *cr;

int
LLVMFuzzerTestOneInput (const guint8 *data, size_t size)
{
	static const ObsMathColor fg = { 0.9, 0.9, 0.9, 1.0 };
	ObsMath *math;
	gdouble w;
	gdouble a;
	gdouble d;

	if (size < 1)
	{
		return 0;
	}
	if (context == NULL)
	{
		PangoFontMap *map = pango_cairo_font_map_get_default ();

		context = pango_font_map_create_context (map);
		surface = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 64, 64);
		cr = cairo_create (surface);
	}
	math = obs_math_parse ((const gchar *) data + 1, size - 1, (data[0] & 1) != 0);
	if (obs_math_get_n_nodes (math) > OBS_MATH_MAX_NODES + 64)
	{
		__builtin_trap ();
	}
	obs_math_layout (math, context, 16.0 + (data[0] >> 4));
	obs_math_get_extents (math, &w, &a, &d);
	if (!isfinite (w) || !isfinite (a) || !isfinite (d) || w < 0 || w > 1e7 || fabs (a) > 1e7 || fabs (d) > 1e7)
	{
		__builtin_trap ();
	}
	/* drawing is clipped to the small surface, so it stays cheap */
	obs_math_render (math, cr, 0, 32, &fg);
	obs_math_free (math);
	return 0;
}
