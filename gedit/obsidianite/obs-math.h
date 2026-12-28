/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * TeX math typesetting for the Markdown live preview ($…$ and $$…$$):
 * a parser for the LaTeX math subset that Obsidian (MathJax) renders, and a
 * box layout after the rules of TeX (The TeXbook, appendix G) drawn with
 * Pango and cairo in the KaTeX fonts (Computer Modern shapes). No network,
 * no external programs.
 */

#pragma once

#include <glib.h>
#include <pango/pangocairo.h>

G_BEGIN_DECLS

/* limits: longer input or deeper nesting is shown as an error */
#define OBS_MATH_MAX_INPUT   8192
#define OBS_MATH_MAX_NODES   20000
#define OBS_MATH_MAX_DEPTH   48

typedef struct _ObsMath ObsMath;

typedef struct
{
	gdouble r;
	gdouble g;
	gdouble b;
	gdouble a;
} ObsMathColor;

/* Parses @tex (@len bytes, need not be NUL-terminated). Never fails: input
 * that cannot be parsed gives a formula that shows the source in the error
 * color (obs_math_get_error() is then non-NULL). */
ObsMath     *obs_math_parse        (const gchar        *tex,
                                    gsize               len,
                                    gboolean            display);

/* Lays the formula out for @size_px (the size of the surrounding text). */
void         obs_math_layout       (ObsMath            *math,
                                    PangoContext       *context,
                                    gdouble             size_px);

void         obs_math_get_extents  (const ObsMath      *math,
                                    gdouble            *width,
                                    gdouble            *ascent,
                                    gdouble            *descent);

/* Draws with the left end of the baseline at (@x, @baseline). */
void         obs_math_render       (const ObsMath      *math,
                                    cairo_t            *cr,
                                    gdouble             x,
                                    gdouble             baseline,
                                    const ObsMathColor *foreground);

const gchar *obs_math_get_error    (const ObsMath      *math);
guint        obs_math_get_n_nodes  (const ObsMath      *math);
void         obs_math_free         (ObsMath            *math);

/* The font families the renderer asks for (bundled, see data/fonts). */
gboolean     obs_math_fonts_available (PangoContext    *context);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (ObsMath, obs_math_free)

G_END_DECLS
