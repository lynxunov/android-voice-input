/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * T-MATH-1: the TeX math engine (obs-math): parsing, layout (TeX rules of
 * appendix G: fractions, scripts, limits, radicals, delimiters, arrays),
 * errors, limits on input size and nesting, rendering. Uses the bundled
 * KaTeX fonts (GEDIT_OBSIDIANITE_FONTS_DIR). No display needed.
 */

#include <glib.h>
#include <string.h>
#include <math.h>
#include <fontconfig/fontconfig.h>
#include "obs-math.h"

static PangoContext *ctx;

static ObsMath *
lay (const gchar *tex,
     gboolean     display)
{
	ObsMath *m = obs_math_parse (tex, strlen (tex), display);

	obs_math_layout (m, ctx, 16);
	return m;
}

static void
extents (const gchar *tex,
         gboolean     display,
         gdouble     *w,
         gdouble     *a,
         gdouble     *d)
{
	ObsMath *m = lay (tex, display);

	obs_math_get_extents (m, w, a, d);
	obs_math_free (m);
}

static void
test_valid (void)
{
	static const gchar *valid[] = {
		"x", "x^2 + y^2 = z^2", "\\frac{a+b}{c-d}", "\\dfrac12", "\\tfrac{1}{2}", "\\sqrt{x}", "\\sqrt[3]{x}",
		"e^{i\\pi} + 1 = 0", "\\sum_{n=1}^{\\infty} \\frac{1}{n^2}", "\\int_0^1 f(x)\\,dx", "\\iint", "\\oint",
		"\\lim_{x \\to 0} \\frac{\\sin x}{x}", "\\left( \\frac{a}{b} \\right)", "\\left[ x \\middle| y \\right]",
		"\\left. \\frac{1}{2} \\right|_0^1", "\\bigl( x \\bigr)", "\\Bigg\\{",
		"\\begin{pmatrix} 1 & 0 \\\\ 0 & 1 \\end{pmatrix}", "\\begin{bmatrix} a \\\\ b \\end{bmatrix}",
		"\\begin{vmatrix} a & b \\\\ c & d \\end{vmatrix}", "\\begin{cases} 1 & x > 0 \\\\ 0 & \\text{else} \\end{cases}",
		"\\begin{aligned} a &= b \\\\ &= c \\end{aligned}", "\\begin{array}{lcr} a & b & c \\end{array}",
		"\\hat{x} \\bar{y} \\vec{v} \\tilde{n} \\dot{a} \\ddot{b} \\overline{AB} \\underline{x} \\widehat{xyz}",
		"\\overbrace{a+b}^{n} \\underbrace{c}_{m}", "\\overset{!}{=} \\underset{x}{\\max} \\stackrel{def}{=}",
		"\\xrightarrow[below]{above}", "\\mathbb{R} \\mathcal{L} \\mathfrak{g} \\mathbf{F} \\mathrm{d} \\mathsf{S} \\mathtt{t} \\mathscr{P}",
		"\\alpha\\beta\\gamma\\Gamma\\Delta\\Omega\\varphi\\vartheta", "\\leq \\geq \\neq \\approx \\equiv \\in \\notin \\subset",
		"\\to \\Rightarrow \\iff \\mapsto \\leftrightarrow", "\\text{if } x \\textbf{bold} \\textit{it}",
		"\\color{red} x", "\\textcolor{#00ff00}{y}", "\\boxed{E = mc^2}", "\\binom{n}{k}", "\\operatorname{rank} A",
		"\\operatorname*{argmax}_x f", "a \\quad b \\qquad c \\, d \\; e \\! f", "\\phantom{x} \\hphantom{y} \\vphantom{z}",
		"x'' \\prime", "a_{i,j}^{2}", "{a \\over b}", "\\not\\subset", "\\displaystyle\\sum_i", "\\pmod{n}",
		"\\cdots \\ldots \\vdots \\ddots", "\\langle x, y \\rangle", "\\lfloor x \\rfloor \\lceil y \\rceil",
		"\\hspace{1em} \\kern2mu", "\\rule{1em}{0.1em}", "\\tag{1} x", "f\\colon A \\to B", "|x| \\| y \\|",
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (valid); i++)
	{
		ObsMath *m = lay (valid[i], i % 2 == 0);
		gdouble w;
		gdouble a;
		gdouble d;

		obs_math_get_extents (m, &w, &a, &d);
		if (obs_math_get_error (m) != NULL)
		{
			g_error ("unexpected error '%s' for %s", obs_math_get_error (m), valid[i]);
		}
		g_assert_cmpfloat (w, >, 0);
		g_assert_cmpfloat (a + d, >, 0);
		g_assert_false (isnan (w) || isnan (a) || isnan (d) || isinf (w));
		obs_math_free (m);
	}
}

static void
test_layout_rules (void)
{
	gdouble w1, a1, d1, w2, a2, d2;

	/* a fraction is taller than its numerator alone */
	extents ("a", FALSE, &w1, &a1, &d1);
	extents ("\\frac{a}{b}", FALSE, &w2, &a2, &d2);
	g_assert_cmpfloat (a2 + d2, >, a1 + d1);
	/* display fractions are larger than text ones */
	extents ("\\frac{a}{b}", TRUE, &w1, &a1, &d1);
	g_assert_cmpfloat (a1 + d1, >, a2 + d2);
	/* a superscript raises above the base */
	extents ("x", FALSE, &w1, &a1, &d1);
	extents ("x^2", FALSE, &w2, &a2, &d2);
	g_assert_cmpfloat (a2, >, a1);
	g_assert_cmpfloat (w2, >, w1);
	/* limits above and below a display sum, beside a text one */
	extents ("\\sum_{i=0}^{n}", TRUE, &w1, &a1, &d1);
	extents ("\\sum_{i=0}^{n}", FALSE, &w2, &a2, &d2);
	g_assert_cmpfloat (a1 + d1, >, a2 + d2);
	g_assert_cmpfloat (w1, <, w2);
	/* delimiters grow with their content */
	extents ("\\left( x \\right)", FALSE, &w1, &a1, &d1);
	extents ("\\left( \\frac{\\frac{a}{b}}{\\frac{c}{d}} \\right)", FALSE, &w2, &a2, &d2);
	g_assert_cmpfloat (a2 + d2, >, 1.5 * (a1 + d1));
	/* a two-row matrix is taller than one row */
	extents ("\\begin{matrix} a \\end{matrix}", FALSE, &w1, &a1, &d1);
	extents ("\\begin{matrix} a \\\\ b \\end{matrix}", FALSE, &w2, &a2, &d2);
	g_assert_cmpfloat (a2 + d2, >, a1 + d1);
	/* spacing around a relation (thick) is wider than around nothing */
	extents ("ab", FALSE, &w1, &a1, &d1);
	extents ("a=b", FALSE, &w2, &a2, &d2);
	g_assert_cmpfloat (w2, >, w1 + 5);
}

static void
test_errors (void)
{
	static const gchar *bad[] = {
		"\\nosuchcommand{x}", "{", "}", "\\frac{a}", "\\left( x", "\\begin{nosuchenv} x \\end{nosuchenv}",
		"\\begin{matrix} a", "x_1_2", "\\sqrt[", "\\color{nosuchcolor}{x}",
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		ObsMath *m = lay (bad[i], FALSE);
		gdouble w;

		obs_math_get_extents (m, &w, NULL, NULL);
		/* still laid out: the source of the error is shown */
		g_assert_cmpfloat (w, >=, 0);
		obs_math_free (m);
	}
	{
		ObsMath *m = lay ("\\nosuchcommand", FALSE);
		g_assert_nonnull (obs_math_get_error (m));
		obs_math_free (m);
	}
}

static void
test_limits (void)
{
	GString *s = g_string_new (NULL);
	ObsMath *m;
	guint i;

	/* nesting deeper than OBS_MATH_MAX_DEPTH */
	for (i = 0; i < 500; i++)
	{
		g_string_append (s, "\\frac{");
	}
	m = lay (s->str, TRUE);
	g_assert_nonnull (obs_math_get_error (m));
	g_assert_cmpuint (obs_math_get_n_nodes (m), <=, OBS_MATH_MAX_NODES + 4);
	obs_math_free (m);

	/* more nodes than OBS_MATH_MAX_NODES */
	g_string_truncate (s, 0);
	for (i = 0; i < OBS_MATH_MAX_INPUT / 2; i++)
	{
		g_string_append (s, "x ");
	}
	m = lay (s->str, FALSE);
	g_assert_cmpuint (obs_math_get_n_nodes (m), <=, OBS_MATH_MAX_NODES + 4);
	obs_math_free (m);

	/* an unsupported command before a fatal limit: the message is
	 * replaced, not freed twice (clang-analyzer finding) */
	g_string_assign (s, "\\unknowncmd ");
	for (i = 0; i < 200; i++)
	{
		g_string_append (s, "\\left(");
	}
	m = lay (s->str, TRUE);
	g_assert_cmpstr (obs_math_get_error (m), ==, "formula too complex");
	obs_math_free (m);

	/* too long */
	g_string_truncate (s, 0);
	for (i = 0; i < OBS_MATH_MAX_INPUT + 10; i++)
	{
		g_string_append_c (s, 'x');
	}
	m = lay (s->str, FALSE);
	g_assert_nonnull (obs_math_get_error (m));
	obs_math_free (m);

	/* invalid UTF-8 */
	m = obs_math_parse ("x\xff\xfe", 3, FALSE);
	obs_math_layout (m, ctx, 16);
	g_assert_nonnull (obs_math_get_error (m));
	obs_math_free (m);
	g_string_free (s, TRUE);
}

/* fuzz-math found NaN widths from \kern{nan}: every extent stays finite */
static void
test_non_finite (void)
{
	static const gchar *const cases[] = {
		"\\kern{nan}a", "\\kern{nanwl}\\big(", "\\hspace{inf}x", "\\mkern{-inf mu}x",
		"\\rule{nan}{inf}", "\\rule{1e999}{-1e999}", "\\hskip{1e308}y",
		"\\kern{nanwl\001\\ibiged}a(\\B", "\\!", "\\!\\!\\!",
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		ObsMath *m = lay (cases[i], (i & 1) != 0);
		gdouble w;
		gdouble a;
		gdouble d;

		obs_math_get_extents (m, &w, &a, &d);
		g_assert_true (isfinite (w) && isfinite (a) && isfinite (d));
		g_assert_cmpfloat (w, >=, 0);
		g_assert_cmpfloat (w, <, 1000);
		obs_math_free (m);
	}
}

static void
test_render (void)
{
	cairo_surface_t *surface = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, 300, 120);
	cairo_t *cr = cairo_create (surface);
	ObsMathColor fg = { 1, 1, 1, 1 };
	ObsMath *m = lay ("\\int_0^1 \\frac{x}{\\sqrt{1+x^2}}\\,dx", TRUE);
	guint32 *px;
	gint i;
	gint lit = 0;

	obs_math_render (m, cr, 10, 70, &fg);
	cairo_surface_flush (surface);
	px = (guint32 *) cairo_image_surface_get_data (surface);
	for (i = 0; i < 300 * 120; i++)
	{
		lit += (px[i] >> 24) > 0x80;
	}
	g_assert_cmpint (lit, >, 200);
	obs_math_free (m);
	cairo_destroy (cr);
	cairo_surface_destroy (surface);
}

static void
test_speed (void)
{
	gint64 t0 = g_get_monotonic_time ();
	guint i;

	for (i = 0; i < 500; i++)
	{
		ObsMath *m = lay ("\\sum_{k=0}^{n} \\binom{n}{k} x^k y^{n-k} = (x+y)^n", i % 2 == 0);
		obs_math_free (m);
	}
	g_test_message ("500 formulas: %.1f ms", (g_get_monotonic_time () - t0) / 1000.0);
	/* typing in a document with formulas must stay fluid */
	g_assert_cmpint (g_get_monotonic_time () - t0, <, 5 * G_USEC_PER_SEC);
}

int
main (int argc, char **argv)
{
	const gchar *fonts = g_getenv ("GEDIT_OBSIDIANITE_FONTS_DIR");
	PangoFontMap *map;
	gint ret;

	g_test_init (&argc, &argv, NULL);
	if (fonts != NULL)
	{
		FcConfigAppFontAddDir (NULL, (const FcChar8 *) fonts);
	}
	/* an own font map, freed at the end, so that LeakSanitizer (which runs
	 * this suite without suppressions) does not see pango's font caches */
	map = pango_cairo_font_map_new ();
	ctx = pango_font_map_create_context (map);
	g_test_add_func ("/math/valid", test_valid);
	g_test_add_func ("/math/layout-rules", test_layout_rules);
	g_test_add_func ("/math/errors", test_errors);
	g_test_add_func ("/math/limits", test_limits);
	g_test_add_func ("/math/non-finite", test_non_finite);
	g_test_add_func ("/math/render", test_render);
	g_test_add_func ("/math/speed", test_speed);
	ret = g_test_run ();
	g_object_unref (ctx);
	g_object_unref (map);
	FcFini ();
	return ret;
}
