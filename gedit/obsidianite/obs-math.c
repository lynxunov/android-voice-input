/* SPDX-FileCopyrightText: 2026 ledit contributors
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * TeX math typesetting, see obs-math.h. The layout follows The TeXbook,
 * appendix G, with the font parameters of KaTeX (fontMetricsData, σ and ξ
 * values for text style), in em of the current size.
 */

#include "config.h"
#include "obs-math.h"
#include <math.h>
#include <string.h>

/* ---------------------------------------------------------- parameters --- */

#define P_XHEIGHT        0.431
#define P_QUAD           1.0
#define P_NUM1           0.677
#define P_NUM2           0.394
#define P_NUM3           0.444
#define P_DENOM1         0.686
#define P_DENOM2         0.345
#define P_SUP1           0.413
#define P_SUP2           0.363
#define P_SUP3           0.289
#define P_SUB1           0.150
#define P_SUB2           0.247
#define P_SUPDROP        0.386
#define P_SUBDROP        0.050
#define P_AXIS           0.250
#define P_RULE           0.04
#define P_BIGOP1         0.111
#define P_BIGOP2         0.166
#define P_BIGOP3         0.2
#define P_BIGOP4         0.6
#define P_BIGOP5         0.1
#define P_SCRIPTSPACE    0.05
#define P_NULLDELIM      0.12
#define P_ARRAYCOLSEP    0.5
#define P_JOT            0.3
#define P_DELIMFACTOR    0.901
#define P_DELIMSHORTFALL 0.5
#define MATH_SCALE       1.21   /* KaTeX: math is 1.21× the text size */

typedef enum
{
	F_MAIN,
	F_MAIN_B,
	F_MAIN_I,
	F_MAIN_BI,
	F_MATH_I,
	F_MATH_BI,
	F_AMS,
	F_CAL,
	F_FRAK,
	F_SCRIPT,
	F_SANS,
	F_SANS_B,
	F_SANS_I,
	F_TT,
	F_SIZE1,
	F_SIZE2,
	F_SIZE3,
	F_SIZE4,
	F_TEXT,      /* \text{}: the main font, upright */
	N_FONTS
} Font;

/* CLAMP that maps NaN to @lo (CLAMP lets NaN through) */
static gdouble
finite_clamp (gdouble v,
              gdouble lo,
              gdouble hi)
{
	return isfinite (v) ? CLAMP (v, lo, hi) : (isnan (v) ? lo : (v > 0 ? hi : lo));
}

static const struct
{
	const gchar *family;
	PangoStyle style;
	PangoWeight weight;
} font_table[N_FONTS] = {
	{ "KaTeX_Main", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Main", PANGO_STYLE_NORMAL, PANGO_WEIGHT_BOLD },
	{ "KaTeX_Main", PANGO_STYLE_ITALIC, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Main", PANGO_STYLE_ITALIC, PANGO_WEIGHT_BOLD },
	{ "KaTeX_Math", PANGO_STYLE_ITALIC, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Math", PANGO_STYLE_ITALIC, PANGO_WEIGHT_BOLD },
	{ "KaTeX_AMS", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Caligraphic", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Fraktur", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Script", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_SansSerif", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_SansSerif", PANGO_STYLE_NORMAL, PANGO_WEIGHT_BOLD },
	{ "KaTeX_SansSerif", PANGO_STYLE_ITALIC, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Typewriter", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Size1", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Size2", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Size3", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Size4", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
	{ "KaTeX_Main", PANGO_STYLE_NORMAL, PANGO_WEIGHT_NORMAL },
};

/* fallbacks when the bundled fonts are missing */
#define FALLBACK_FAMILIES ",Latin Modern Math,Latin Modern Roman,STIX Two Math,STIX Two Text,CMU Serif,DejaVu Serif,serif"

typedef enum
{
	C_ORD,
	C_OP,
	C_BIN,
	C_REL,
	C_OPEN,
	C_CLOSE,
	C_PUNCT,
	C_INNER,
	C_NONE      /* no spacing (spaces, kerns, phantoms…) */
} MClass;

typedef enum
{
	S_D,
	S_T,
	S_S,
	S_SS
} MStyle;

typedef enum
{
	N_LIST,
	N_SYM,       /* one glyph cluster in a font */
	N_FRAC,
	N_SQRT,
	N_SCRIPTS,   /* a: base, b: sup, c: sub */
	N_DELIMS,    /* \left…\right: a: body; text: left; text2: right; mid via kids */
	N_BIGDELIM,  /* \big( … : text, num = size in em */
	N_ACCENT,    /* a: body; text: accent glyph or path name */
	N_ARRAY,     /* kids: cells row-major; rows, cols */
	N_SPACE,     /* num: width in em */
	N_RULE,      /* \rule / \hline helpers */
	N_COLOR,     /* a: body */
	N_BOX,       /* \boxed: a: body */
	N_STACK,     /* \overset (b over a) / \underset (c under a) / \overbrace… */
	N_PHANTOM,   /* a: body; num: 1 h+w, 2 h only (vphantom), 3 w only */
	N_STYLE,     /* a: body in another style (num) */
	N_NOT,       /* a: body struck through */
	N_ERROR      /* text shown in the error color */
} NType;

typedef struct _Node Node;

struct _Node
{
	NType type;
	MClass cls;
	Font font;
	gchar *text;
	gchar *text2;
	Node *a;
	Node *b;
	Node *c;
	GPtrArray *kids;
	gdouble num;
	gint rows;
	gint cols;
	gchar *colalign;      /* N_ARRAY: one of 'l' 'c' 'r' per column */
	guint limits : 2;     /* 0 auto, 1 \limits, 2 \nolimits */
	guint bigop : 1;
	guint has_color : 1;
	guint display_env : 1;
	guint cases_gap : 1;
	guint align_pairs : 1;
	guint is_char : 1;    /* SYM from a single character (scripts rule) */
	guint stretch : 1;    /* SYM of a stretched delimiter: drawn as a path */
	guint middle : 1;     /* \middle: sized by the enclosing \left…\right */
	ObsMathColor color;

	/* layout */
	MStyle style;
	gdouble size;         /* font size in px of this node */
	gdouble w;
	gdouble h;
	gdouble d;
	gdouble ic;           /* italic correction */
	gdouble ox;           /* origin relative to the parent's origin */
	gdouble oy;           /* (y downwards) */
	gdouble baseline;     /* N_SYM: baseline of the layout */
	gdouble ink_x;
	gdouble ink_b;        /* ink bottom below the baseline (may be < 0) */
	PangoLayout *layout;
	gdouble rule_y;       /* N_FRAC: rule centre (relative, y down); N_SQRT: top */
	gdouble rule_t;
	gdouble aux_w;        /* N_SQRT: width of the radical sign */
	GArray *col_x;        /* N_ARRAY layout */
	GArray *row_y;
};

struct _ObsMath
{
	Node *root;
	gboolean display;
	gchar *error;
	gchar *source;
	GPtrArray *nodes;     /* every node, for freeing */
	gdouble width;
	gdouble ascent;
	gdouble descent;
	gdouble pad;          /* display math: none; inline: none */
};

/* ------------------------------------------------------------ symbols --- */

typedef struct
{
	const gchar *name;
	const gchar *text;
	Font font;
	MClass cls;
} Sym;

static const Sym symbols[] = {
	/* Greek */
	{ "alpha", "α", F_MATH_I, C_ORD }, { "beta", "β", F_MATH_I, C_ORD }, { "gamma", "γ", F_MATH_I, C_ORD },
	{ "delta", "δ", F_MATH_I, C_ORD }, { "epsilon", "ϵ", F_MATH_I, C_ORD }, { "varepsilon", "ε", F_MATH_I, C_ORD },
	{ "zeta", "ζ", F_MATH_I, C_ORD }, { "eta", "η", F_MATH_I, C_ORD }, { "theta", "θ", F_MATH_I, C_ORD },
	{ "vartheta", "ϑ", F_MATH_I, C_ORD }, { "iota", "ι", F_MATH_I, C_ORD }, { "kappa", "κ", F_MATH_I, C_ORD },
	{ "varkappa", "ϰ", F_AMS, C_ORD }, { "lambda", "λ", F_MATH_I, C_ORD }, { "mu", "μ", F_MATH_I, C_ORD },
	{ "nu", "ν", F_MATH_I, C_ORD }, { "xi", "ξ", F_MATH_I, C_ORD }, { "omicron", "ο", F_MATH_I, C_ORD },
	{ "pi", "π", F_MATH_I, C_ORD }, { "varpi", "ϖ", F_MATH_I, C_ORD }, { "rho", "ρ", F_MATH_I, C_ORD },
	{ "varrho", "ϱ", F_MATH_I, C_ORD }, { "sigma", "σ", F_MATH_I, C_ORD }, { "varsigma", "ς", F_MATH_I, C_ORD },
	{ "tau", "τ", F_MATH_I, C_ORD }, { "upsilon", "υ", F_MATH_I, C_ORD }, { "phi", "ϕ", F_MATH_I, C_ORD },
	{ "varphi", "φ", F_MATH_I, C_ORD }, { "chi", "χ", F_MATH_I, C_ORD }, { "psi", "ψ", F_MATH_I, C_ORD },
	{ "omega", "ω", F_MATH_I, C_ORD }, { "digamma", "ϝ", F_AMS, C_ORD },
	{ "Gamma", "Γ", F_MAIN, C_ORD }, { "Delta", "Δ", F_MAIN, C_ORD }, { "Theta", "Θ", F_MAIN, C_ORD },
	{ "Lambda", "Λ", F_MAIN, C_ORD }, { "Xi", "Ξ", F_MAIN, C_ORD }, { "Pi", "Π", F_MAIN, C_ORD },
	{ "Sigma", "Σ", F_MAIN, C_ORD }, { "Upsilon", "Υ", F_MAIN, C_ORD }, { "Phi", "Φ", F_MAIN, C_ORD },
	{ "Psi", "Ψ", F_MAIN, C_ORD }, { "Omega", "Ω", F_MAIN, C_ORD },
	{ "varGamma", "Γ", F_MATH_I, C_ORD }, { "varDelta", "Δ", F_MATH_I, C_ORD }, { "varTheta", "Θ", F_MATH_I, C_ORD },
	{ "varLambda", "Λ", F_MATH_I, C_ORD }, { "varXi", "Ξ", F_MATH_I, C_ORD }, { "varPi", "Π", F_MATH_I, C_ORD },
	{ "varSigma", "Σ", F_MATH_I, C_ORD }, { "varUpsilon", "Υ", F_MATH_I, C_ORD }, { "varPhi", "Φ", F_MATH_I, C_ORD },
	{ "varPsi", "Ψ", F_MATH_I, C_ORD }, { "varOmega", "Ω", F_MATH_I, C_ORD },
	/* binary operators */
	{ "pm", "±", F_MAIN, C_BIN }, { "mp", "∓", F_MAIN, C_BIN }, { "times", "×", F_MAIN, C_BIN },
	{ "div", "÷", F_MAIN, C_BIN }, { "cdot", "⋅", F_MAIN, C_BIN }, { "ast", "∗", F_MAIN, C_BIN },
	{ "star", "⋆", F_MAIN, C_BIN }, { "circ", "∘", F_MAIN, C_BIN }, { "bullet", "∙", F_MAIN, C_BIN },
	{ "oplus", "⊕", F_MAIN, C_BIN }, { "ominus", "⊖", F_MAIN, C_BIN }, { "otimes", "⊗", F_MAIN, C_BIN },
	{ "oslash", "⊘", F_MAIN, C_BIN }, { "odot", "⊙", F_MAIN, C_BIN }, { "cup", "∪", F_MAIN, C_BIN },
	{ "cap", "∩", F_MAIN, C_BIN }, { "sqcup", "⊔", F_MAIN, C_BIN }, { "sqcap", "⊓", F_MAIN, C_BIN },
	{ "vee", "∨", F_MAIN, C_BIN }, { "lor", "∨", F_MAIN, C_BIN }, { "wedge", "∧", F_MAIN, C_BIN },
	{ "land", "∧", F_MAIN, C_BIN }, { "setminus", "∖", F_MAIN, C_BIN }, { "wr", "≀", F_MAIN, C_BIN },
	{ "diamond", "⋄", F_MAIN, C_BIN }, { "bigtriangleup", "△", F_MAIN, C_BIN },
	{ "bigtriangledown", "▽", F_MAIN, C_BIN }, { "triangleleft", "◃", F_MAIN, C_BIN },
	{ "triangleright", "▹", F_MAIN, C_BIN }, { "uplus", "⊎", F_MAIN, C_BIN }, { "amalg", "⨿", F_MAIN, C_BIN },
	{ "dagger", "†", F_MAIN, C_BIN }, { "ddagger", "‡", F_MAIN, C_BIN }, { "cdotp", "⋅", F_MAIN, C_PUNCT },
	{ "ltimes", "⋉", F_AMS, C_BIN }, { "rtimes", "⋊", F_AMS, C_BIN }, { "boxplus", "⊞", F_AMS, C_BIN },
	{ "boxtimes", "⊠", F_AMS, C_BIN }, { "centerdot", "⋅", F_AMS, C_BIN },
	/* relations */
	{ "leq", "≤", F_MAIN, C_REL }, { "le", "≤", F_MAIN, C_REL }, { "geq", "≥", F_MAIN, C_REL },
	{ "ge", "≥", F_MAIN, C_REL }, 
	{ "equiv", "≡", F_MAIN, C_REL }, { "approx", "≈", F_MAIN, C_REL }, { "sim", "∼", F_MAIN, C_REL },
	{ "simeq", "≃", F_MAIN, C_REL }, { "cong", "≅", F_MAIN, C_REL }, { "propto", "∝", F_MAIN, C_REL },
	{ "in", "∈", F_MAIN, C_REL }, { "ni", "∋", F_MAIN, C_REL }, { "owns", "∋", F_MAIN, C_REL },
	{ "subset", "⊂", F_MAIN, C_REL }, { "supset", "⊃", F_MAIN, C_REL },
	{ "subseteq", "⊆", F_MAIN, C_REL }, { "supseteq", "⊇", F_MAIN, C_REL }, { "subsetneq", "⊊", F_AMS, C_REL },
	{ "supsetneq", "⊋", F_AMS, C_REL }, { "sqsubseteq", "⊑", F_MAIN, C_REL }, { "sqsupseteq", "⊒", F_MAIN, C_REL },
	{ "ll", "≪", F_MAIN, C_REL }, { "gg", "≫", F_MAIN, C_REL }, { "prec", "≺", F_MAIN, C_REL },
	{ "succ", "≻", F_MAIN, C_REL }, { "preceq", "⪯", F_MAIN, C_REL }, { "succeq", "⪰", F_MAIN, C_REL },
	{ "perp", "⊥", F_MAIN, C_REL }, { "parallel", "∥", F_MAIN, C_REL }, { "mid", "∣", F_MAIN, C_REL },
	{ "nmid", "∤", F_AMS, C_REL }, { "models", "⊨", F_MAIN, C_REL }, { "vdash", "⊢", F_MAIN, C_REL },
	{ "dashv", "⊣", F_MAIN, C_REL }, { "asymp", "≍", F_MAIN, C_REL }, { "doteq", "≐", F_MAIN, C_REL },
	{ "bowtie", "⋈", F_MAIN, C_REL }, { "smile", "⌣", F_MAIN, C_REL }, { "frown", "⌢", F_MAIN, C_REL },
	{ "to", "→", F_MAIN, C_REL }, { "rightarrow", "→", F_MAIN, C_REL }, { "leftarrow", "←", F_MAIN, C_REL },
	{ "gets", "←", F_MAIN, C_REL }, { "Rightarrow", "⇒", F_MAIN, C_REL }, { "Leftarrow", "⇐", F_MAIN, C_REL },
	{ "leftrightarrow", "↔", F_MAIN, C_REL }, { "Leftrightarrow", "⇔", F_MAIN, C_REL },
	{ "longrightarrow", "⟶", F_MAIN, C_REL }, { "longleftarrow", "⟵", F_MAIN, C_REL },
	{ "Longrightarrow", "⟹", F_MAIN, C_REL }, { "Longleftarrow", "⟸", F_MAIN, C_REL },
	{ "longleftrightarrow", "⟷", F_MAIN, C_REL }, { "Longleftrightarrow", "⟺", F_MAIN, C_REL },
	{ "mapsto", "↦", F_MAIN, C_REL }, { "longmapsto", "⟼", F_MAIN, C_REL },
	{ "uparrow", "↑", F_MAIN, C_REL }, { "downarrow", "↓", F_MAIN, C_REL }, { "Uparrow", "⇑", F_MAIN, C_REL },
	{ "Downarrow", "⇓", F_MAIN, C_REL }, { "updownarrow", "↕", F_MAIN, C_REL }, { "Updownarrow", "⇕", F_MAIN, C_REL },
	{ "nearrow", "↗", F_MAIN, C_REL }, { "searrow", "↘", F_MAIN, C_REL }, { "swarrow", "↙", F_MAIN, C_REL },
	{ "nwarrow", "↖", F_MAIN, C_REL }, { "hookrightarrow", "↪", F_MAIN, C_REL },
	{ "hookleftarrow", "↩", F_MAIN, C_REL }, { "rightharpoonup", "⇀", F_MAIN, C_REL },
	{ "leftharpoonup", "↼", F_MAIN, C_REL }, { "rightharpoondown", "⇁", F_MAIN, C_REL },
	{ "leftharpoondown", "↽", F_MAIN, C_REL }, { "rightleftharpoons", "⇌", F_MAIN, C_REL },
	{ "leftrightharpoons", "⇋", F_AMS, C_REL }, { "leadsto", "⇝", F_AMS, C_REL },
	{ "rightsquigarrow", "⇝", F_AMS, C_REL }, { "twoheadrightarrow", "↠", F_AMS, C_REL },
	{ "lesssim", "≲", F_AMS, C_REL }, { "gtrsim", "≳", F_AMS, C_REL }, { "lessgtr", "≶", F_AMS, C_REL },
	{ "leqslant", "⩽", F_AMS, C_REL }, { "geqslant", "⩾", F_AMS, C_REL }, { "nleq", "≰", F_AMS, C_REL },
	{ "ngeq", "≱", F_AMS, C_REL }, { "nless", "≮", F_AMS, C_REL }, { "ngtr", "≯", F_AMS, C_REL },
	{ "nsubseteq", "⊈", F_AMS, C_REL }, { "nsupseteq", "⊉", F_AMS, C_REL }, { "approxeq", "≊", F_AMS, C_REL },
	{ "triangleq", "≜", F_AMS, C_REL }, { "therefore", "∴", F_AMS, C_REL }, { "because", "∵", F_AMS, C_REL },
	{ "coloneqq", ":=", F_MAIN, C_REL }, { "eqqcolon", "=:", F_MAIN, C_REL }, { "nsim", "≁", F_AMS, C_REL },
	{ "vDash", "⊨", F_AMS, C_REL }, { "Vdash", "⊩", F_AMS, C_REL },
	{ "nexists", "∄", F_AMS, C_ORD }, { "implies", "⟹", F_MAIN, C_REL }, { "impliedby", "⟸", F_MAIN, C_REL },
	{ "iff", "⟺", F_MAIN, C_REL }, { "Join", "⋈", F_MAIN, C_REL },
	/* ordinary symbols */
	{ "infty", "∞", F_MAIN, C_ORD }, { "partial", "∂", F_MAIN, C_ORD }, { "nabla", "∇", F_MAIN, C_ORD },
	{ "forall", "∀", F_MAIN, C_ORD }, { "exists", "∃", F_MAIN, C_ORD }, { "emptyset", "∅", F_MAIN, C_ORD },
	{ "varnothing", "∅", F_AMS, C_ORD }, { "neg", "¬", F_MAIN, C_ORD }, { "lnot", "¬", F_MAIN, C_ORD },
	{ "hbar", "ℏ", F_MAIN, C_ORD }, { "hslash", "ℏ", F_AMS, C_ORD }, { "ell", "ℓ", F_MAIN, C_ORD },
	{ "Re", "ℜ", F_MAIN, C_ORD }, { "Im", "ℑ", F_MAIN, C_ORD }, { "wp", "℘", F_MAIN, C_ORD },
	{ "aleph", "ℵ", F_MAIN, C_ORD }, { "beth", "ℶ", F_AMS, C_ORD }, { "gimel", "ℷ", F_AMS, C_ORD },
	{ "angle", "∠", F_MAIN, C_ORD }, { "measuredangle", "∡", F_AMS, C_ORD }, { "triangle", "△", F_MAIN, C_ORD },
	{ "top", "⊤", F_MAIN, C_ORD }, { "bot", "⊥", F_MAIN, C_ORD }, { "prime", "′", F_MAIN, C_ORD },
	{ "surd", "√", F_MAIN, C_ORD }, { "flat", "♭", F_MAIN, C_ORD }, { "sharp", "♯", F_MAIN, C_ORD },
	{ "natural", "♮", F_MAIN, C_ORD }, { "clubsuit", "♣", F_MAIN, C_ORD }, { "diamondsuit", "♢", F_MAIN, C_ORD },
	{ "heartsuit", "♡", F_MAIN, C_ORD }, { "spadesuit", "♠", F_MAIN, C_ORD },
	{ "ldots", "…", F_MAIN, C_INNER }, { "dots", "…", F_MAIN, C_INNER }, { "dotsc", "…", F_MAIN, C_INNER },
	{ "dotsb", "⋯", F_MAIN, C_INNER }, { "cdots", "⋯", F_MAIN, C_INNER }, { "vdots", "⋮", F_MAIN, C_ORD },
	{ "ddots", "⋱", F_MAIN, C_INNER }, { "degree", "°", F_MAIN, C_ORD }, { "checkmark", "✓", F_AMS, C_ORD },
	{ "square", "□", F_AMS, C_ORD }, { "Box", "□", F_AMS, C_ORD }, { "blacksquare", "■", F_AMS, C_ORD },
	{ "lozenge", "◊", F_AMS, C_ORD }, { "complement", "∁", F_AMS, C_ORD }, { "mho", "℧", F_AMS, C_ORD },
	{ "imath", "ı", F_MAIN_I, C_ORD }, { "jmath", "ȷ", F_MAIN_I, C_ORD }, { "circledR", "®", F_AMS, C_ORD },
	{ "S", "§", F_MAIN, C_ORD }, { "P", "¶", F_MAIN, C_ORD }, { "dag", "†", F_MAIN, C_ORD },
	{ "ddag", "‡", F_MAIN, C_ORD }, { "backslash", "\\", F_MAIN, C_ORD }, { "vert", "∣", F_MAIN, C_ORD },
	{ "Vert", "∥", F_MAIN, C_ORD }, { "|", "∥", F_MAIN, C_ORD }, { "{", "{", F_MAIN, C_OPEN },
	{ "}", "}", F_MAIN, C_CLOSE }, { "lbrace", "{", F_MAIN, C_OPEN }, { "rbrace", "}", F_MAIN, C_CLOSE },
	{ "#", "#", F_MAIN, C_ORD }, { "$", "$", F_MAIN, C_ORD }, { "%", "%", F_MAIN, C_ORD },
	{ "&", "&", F_MAIN, C_ORD }, { "_", "_", F_MAIN, C_ORD }, { "langle", "⟨", F_MAIN, C_OPEN },
	{ "rangle", "⟩", F_MAIN, C_CLOSE }, { "lfloor", "⌊", F_MAIN, C_OPEN }, { "rfloor", "⌋", F_MAIN, C_CLOSE },
	{ "lceil", "⌈", F_MAIN, C_OPEN }, { "rceil", "⌉", F_MAIN, C_CLOSE }, { "lvert", "∣", F_MAIN, C_OPEN },
	{ "rvert", "∣", F_MAIN, C_CLOSE }, { "lVert", "∥", F_MAIN, C_OPEN }, { "rVert", "∥", F_MAIN, C_CLOSE },
	{ "lbrack", "[", F_MAIN, C_OPEN }, { "rbrack", "]", F_MAIN, C_CLOSE }, { "colon", ":", F_MAIN, C_PUNCT },
	{ "ldotp", ".", F_MAIN, C_PUNCT }, { "aleph", "ℵ", F_MAIN, C_ORD }, { "Finv", "Ⅎ", F_AMS, C_ORD },
	{ "eth", "ð", F_AMS, C_ORD }, { "infin", "∞", F_MAIN, C_ORD }, { "R", "R", F_AMS, C_ORD },
	{ "N", "N", F_AMS, C_ORD }, { "Z", "Z", F_AMS, C_ORD }, { "Q", "Q", F_AMS, C_ORD }, { "C", "C", F_AMS, C_ORD },
};

typedef struct
{
	const gchar *name;
	const gchar *text;
	gboolean limits;      /* limits in display style */
	gboolean integral;    /* larger slant, scripts to the side */
} BigOp;

static const BigOp bigops[] = {
	{ "sum", "∑", TRUE, FALSE }, { "prod", "∏", TRUE, FALSE }, { "coprod", "∐", TRUE, FALSE },
	{ "int", "∫", FALSE, TRUE }, { "iint", "∬", FALSE, TRUE }, { "iiint", "∭", FALSE, TRUE },
	{ "oint", "∮", FALSE, TRUE }, { "intop", "∫", TRUE, TRUE }, { "smallint", "∫", FALSE, TRUE },
	{ "bigcup", "⋃", TRUE, FALSE }, { "bigcap", "⋂", TRUE, FALSE }, { "bigvee", "⋁", TRUE, FALSE },
	{ "bigwedge", "⋀", TRUE, FALSE }, { "bigoplus", "⨁", TRUE, FALSE }, { "bigotimes", "⨂", TRUE, FALSE },
	{ "bigodot", "⨀", TRUE, FALSE }, { "biguplus", "⨄", TRUE, FALSE }, { "bigsqcup", "⨆", TRUE, FALSE },
};

typedef struct
{
	const gchar *name;
	gboolean limits;
} FuncName;

static const FuncName funcs[] = {
	{ "sin", FALSE }, { "cos", FALSE }, { "tan", FALSE }, { "cot", FALSE }, { "sec", FALSE }, { "csc", FALSE },
	{ "arcsin", FALSE }, { "arccos", FALSE }, { "arctan", FALSE }, { "sinh", FALSE }, { "cosh", FALSE },
	{ "tanh", FALSE }, { "coth", FALSE }, { "log", FALSE }, { "ln", FALSE }, { "lg", FALSE }, { "exp", FALSE },
	{ "deg", FALSE }, { "dim", FALSE }, { "hom", FALSE }, { "ker", FALSE }, { "arg", FALSE }, { "det", TRUE },
	{ "gcd", TRUE }, { "lim", TRUE }, { "liminf", TRUE }, { "limsup", TRUE }, { "max", TRUE }, { "min", TRUE },
	{ "sup", TRUE }, { "inf", TRUE }, { "Pr", TRUE }, { "argmax", TRUE }, { "argmin", TRUE }, { "sgn", FALSE },
	{ "tr", FALSE }, { "rank", FALSE }, { "mod", FALSE },
};

typedef struct
{
	const gchar *name;
	gdouble em;
} SpaceCmd;

static const SpaceCmd spaces[] = {
	{ ",", 3.0 / 18 }, { "thinspace", 3.0 / 18 }, { ":", 4.0 / 18 }, { ">", 4.0 / 18 }, { "medspace", 4.0 / 18 },
	{ ";", 5.0 / 18 }, { "thickspace", 5.0 / 18 }, { "!", -3.0 / 18 }, { "negthinspace", -3.0 / 18 },
	{ "quad", 1.0 }, { "qquad", 2.0 }, { "enspace", 0.5 }, { " ", 0.333 }, { "space", 0.333 },
	{ "nobreakspace", 0.333 },
};

typedef struct
{
	const gchar *name;
	const gchar *glyph;   /* NULL: drawn as a path (text names the path) */
	const gchar *path;
	gboolean below;
} AccentCmd;

static const AccentCmd accents[] = {
	{ "hat", "ˆ", NULL, FALSE }, { "check", "ˇ", NULL, FALSE }, { "tilde", "˜", NULL, FALSE },
	{ "acute", "ˊ", NULL, FALSE }, { "grave", "ˋ", NULL, FALSE }, { "dot", "˙", NULL, FALSE },
	{ "ddot", "¨", NULL, FALSE }, { "breve", "˘", NULL, FALSE }, { "bar", "ˉ", NULL, FALSE },
	{ "mathring", "˚", NULL, FALSE }, { "vec", NULL, "vec", FALSE },
	{ "widehat", NULL, "widehat", FALSE }, { "widetilde", NULL, "widetilde", FALSE },
	{ "overline", NULL, "overline", FALSE }, { "underline", NULL, "underline", TRUE },
	{ "overrightarrow", NULL, "rightarrow", FALSE }, { "overleftarrow", NULL, "leftarrow", FALSE },
	{ "overleftrightarrow", NULL, "leftrightarrow", FALSE }, { "underrightarrow", NULL, "rightarrow", TRUE },
	{ "underleftarrow", NULL, "leftarrow", TRUE }, { "overbrace", NULL, "overbrace", FALSE },
	{ "underbrace", NULL, "underbrace", TRUE }, { "utilde", NULL, "widetilde", TRUE },
};

/* ------------------------------------------------------------- parser --- */

typedef struct
{
	ObsMath *math;
	const gchar *s;
	const gchar *end;
	gint depth;
	gboolean failed;
	gboolean fatal;       /* too deep or too many nodes */
	Font font_override;   /* \mathbf{…} etc.: N_FONTS for none */
	gboolean upright_letters;
	gboolean bold;
} Parser;

static Node *
node_new (Parser *p,
          NType   type)
{
	Node *n = g_new0 (Node, 1);

	n->type = type;
	n->cls = C_ORD;
	n->font = F_MAIN;
	g_ptr_array_add (p->math->nodes, n);
	if (p->math->nodes->len > OBS_MATH_MAX_NODES)
	{
		p->failed = TRUE;
		p->fatal = TRUE;
	}
	return n;
}

static void
node_free (gpointer data)
{
	Node *n = data;

	g_free (n->text);
	g_free (n->text2);
	g_free (n->colalign);
	if (n->kids != NULL)
	{
		g_ptr_array_unref (n->kids);
	}
	if (n->col_x != NULL)
	{
		g_array_unref (n->col_x);
	}
	if (n->row_y != NULL)
	{
		g_array_unref (n->row_y);
	}
	g_clear_object (&n->layout);
	g_free (n);
}

static Node *
list_new (Parser *p)
{
	Node *n = node_new (p, N_LIST);

	n->kids = g_ptr_array_new ();
	n->cls = C_ORD;
	return n;
}

static void
skip_space (Parser *p)
{
	while (p->s < p->end && (*p->s == ' ' || *p->s == '\t' || *p->s == '\n' || *p->s == '\r'))
	{
		p->s++;
	}
}

/* reads a control sequence name after '\'; returns a new string */
static gchar *
read_cs (Parser *p)
{
	const gchar *start = p->s;

	if (p->s >= p->end)
	{
		return g_strdup ("");
	}
	if (g_ascii_isalpha (*p->s))
	{
		while (p->s < p->end && g_ascii_isalpha (*p->s))
		{
			p->s++;
		}
		/* \operatorname*: the star belongs to the name */
		if (p->s < p->end && *p->s == '*' && (p->s - start) >= 4 && strncmp (start, "operatorname", 12) == 0)
		{
			p->s++;
		}
		return g_strndup (start, p->s - start);
	}
	p->s = g_utf8_next_char (p->s);
	if (p->s > p->end)
	{
		p->s = p->end;
	}
	return g_strndup (start, p->s - start);
}

static Node *parse_list (Parser *p, const gchar *stop_env, gboolean in_group);
static Node *parse_atom (Parser *p);

/* {…} or a single token, as raw text */
static gchar *
read_raw_arg (Parser *p)
{
	const gchar *start;
	gint level = 0;

	skip_space (p);
	if (p->s >= p->end)
	{
		return g_strdup ("");
	}
	if (*p->s != '{')
	{
		start = p->s;
		if (*p->s == '\\')
		{
			p->s++;
			g_free (read_cs (p));
		}
		else
		{
			p->s = g_utf8_next_char (p->s);
		}
		if (p->s > p->end)
		{
			p->s = p->end;
		}
		return g_strndup (start, p->s - start);
	}
	p->s++;
	start = p->s;
	while (p->s < p->end)
	{
		if (*p->s == '\\' && p->s + 1 < p->end)
		{
			p->s += 2;
			continue;
		}
		if (*p->s == '{')
		{
			level++;
		}
		else if (*p->s == '}')
		{
			if (level == 0)
			{
				gchar *r = g_strndup (start, p->s - start);
				p->s++;
				return r;
			}
			level--;
		}
		p->s++;
	}
	p->failed = TRUE;
	return g_strndup (start, p->s - start);
}

/* [ … ] optional argument as raw text, or NULL */
static gchar *
read_opt_arg (Parser *p)
{
	const gchar *start;
	gint level = 0;

	skip_space (p);
	if (p->s >= p->end || *p->s != '[')
	{
		return NULL;
	}
	p->s++;
	start = p->s;
	while (p->s < p->end)
	{
		if (*p->s == '{')
		{
			level++;
		}
		else if (*p->s == '}')
		{
			level--;
		}
		else if (*p->s == ']' && level <= 0)
		{
			gchar *r = g_strndup (start, p->s - start);
			p->s++;
			return r;
		}
		p->s++;
	}
	p->failed = TRUE;
	return g_strndup (start, p->s - start);
}

/* parses a sub-formula from a raw string, in the same math */
static Node *
parse_sub (Parser      *p,
           const gchar *text)
{
	Parser sub = *p;
	Node *n;

	sub.s = text;
	sub.end = text + strlen (text);
	sub.depth = p->depth + 1;
	if (sub.depth > OBS_MATH_MAX_DEPTH)
	{
		p->failed = TRUE;
		p->fatal = TRUE;
		return list_new (p);
	}
	n = parse_list (&sub, NULL, FALSE);
	if (sub.failed)
	{
		p->failed = TRUE;
	}
	if (sub.fatal)
	{
		p->fatal = TRUE;
	}
	return n;
}

/* a required argument: {…} or one atom */
static Node *
parse_arg (Parser *p)
{
	gchar *raw;
	Node *n;

	skip_space (p);
	if (p->s >= p->end)
	{
		p->failed = TRUE;
		return list_new (p);
	}
	if (*p->s == '{')
	{
		raw = read_raw_arg (p);
		n = parse_sub (p, raw);
		g_free (raw);
		return n;
	}
	n = parse_atom (p);
	return n != NULL ? n : list_new (p);
}

static Node *
sym_new (Parser      *p,
         const gchar *text,
         Font         font,
         MClass       cls)
{
	Node *n = node_new (p, N_SYM);

	n->text = g_strdup (text);
	n->font = font;
	n->cls = cls;
	return n;
}

static Node *
error_new (Parser      *p,
           const gchar *text)
{
	Node *n = node_new (p, N_ERROR);

	n->text = g_strdup (text);
	n->font = F_MAIN;
	if (p->math->error == NULL)
	{
		p->math->error = g_strdup_printf ("unsupported: %s", text);
	}
	return n;
}

static Font
letter_font (Parser *p)
{
	if (p->font_override != N_FONTS)
	{
		return p->font_override;
	}
	return p->bold ? F_MATH_BI : F_MATH_I;
}

static Font
upright_font (Parser *p)
{
	if (p->font_override != N_FONTS)
	{
		switch (p->font_override)
		{
			case F_MATH_I:
				return F_MAIN;
			case F_MATH_BI:
				return F_MAIN_B;
			case F_AMS:
			case F_CAL:
			case F_SCRIPT:
				return F_MAIN;
			default:
				return p->font_override;
		}
	}
	return p->bold ? F_MAIN_B : F_MAIN;
}

/* the class of a plain character in math mode */
static Node *
char_atom (Parser   *p,
           gunichar  ch)
{
	gchar buf[8] = { 0 };
	Font font = upright_font (p);
	MClass cls = C_ORD;
	const gchar *text = buf;

	g_unichar_to_utf8 (ch, buf);

	if (g_unichar_isalpha (ch) && ch < 0x370)
	{
		font = letter_font (p);
	}
	else if (ch >= 0x3b1 && ch <= 0x3c9)
	{
		font = p->font_override != N_FONTS ? upright_font (p) : (p->bold ? F_MATH_BI : F_MATH_I);
	}
	else
	{
		switch (ch)
		{
			case '+':
			case '*':
				cls = C_BIN;
				text = ch == '*' ? "∗" : "+";
				break;
			case '-':
				cls = C_BIN;
				text = "−";
				break;
			case '=':
			case '<':
			case '>':
			case ':':
				cls = C_REL;
				break;
			case '(':
			case '[':
				cls = C_OPEN;
				break;
			case ')':
			case ']':
			case '!':
			case '?':
				cls = C_CLOSE;
				break;
			case ',':
			case ';':
				cls = C_PUNCT;
				break;
			case 0x2212:
			case 0xb1:
			case 0xd7:
			case 0xf7:
			case 0x22c5:
				cls = C_BIN;
				break;
			case 0x2264:
			case 0x2265:
			case 0x2260:
			case 0x2248:
			case 0x2261:
			case 0x2192:
			case 0x2190:
			case 0x21d2:
			case 0x2208:
				cls = C_REL;
				break;
			default:
				break;
		}
	}
	{
		Node *n = sym_new (p, text, font, cls);
		n->is_char = TRUE;
		return n;
	}
}

static const Sym *
find_sym (const gchar *name)
{
	guint i;

	for (i = 0; i < G_N_ELEMENTS (symbols); i++)
	{
		if (strcmp (symbols[i].name, name) == 0)
		{
			return &symbols[i];
		}
	}
	return NULL;
}

/* delimiter after \left, \right, \big…: returns the glyph, or NULL */
static const gchar *
read_delim (Parser *p)
{
	skip_space (p);
	if (p->s >= p->end)
	{
		return NULL;
	}
	if (*p->s == '\\')
	{
		gchar *cs;
		const Sym *sym;
		const gchar *r = NULL;

		p->s++;
		cs = read_cs (p);
		if (strcmp (cs, "{") == 0 || strcmp (cs, "lbrace") == 0)
		{
			r = "{";
		}
		else if (strcmp (cs, "}") == 0 || strcmp (cs, "rbrace") == 0)
		{
			r = "}";
		}
		else if (strcmp (cs, "|") == 0 || strcmp (cs, "Vert") == 0 || strcmp (cs, "lVert") == 0 || strcmp (cs, "rVert") == 0)
		{
			r = "∥";
		}
		else if (strcmp (cs, "vert") == 0 || strcmp (cs, "lvert") == 0 || strcmp (cs, "rvert") == 0 || strcmp (cs, "mid") == 0)
		{
			r = "∣";
		}
		else if ((sym = find_sym (cs)) != NULL)
		{
			r = sym->text;
		}
		g_free (cs);
		return r;
	}
	switch (*p->s)
	{
		case '(':
			p->s++;
			return "(";
		case ')':
			p->s++;
			return ")";
		case '[':
			p->s++;
			return "[";
		case ']':
			p->s++;
			return "]";
		case '|':
			p->s++;
			return "∣";
		case '/':
			p->s++;
			return "/";
		case '.':
			p->s++;
			return "";
		case '<':
			p->s++;
			return "⟨";
		case '>':
			p->s++;
			return "⟩";
		default:
			p->s = g_utf8_next_char (p->s);
			return NULL;
	}
}

static gboolean
parse_color (const gchar  *spec,
             ObsMathColor *c)
{
	static const struct { const gchar *name; guint32 rgb; } names[] = {
		{ "black", 0x000000 }, { "white", 0xffffff }, { "red", 0xff0000 }, { "green", 0x008000 },
		{ "blue", 0x0000ff }, { "cyan", 0x00ffff }, { "magenta", 0xff00ff }, { "yellow", 0xffff00 },
		{ "orange", 0xffa500 }, { "purple", 0x800080 }, { "gray", 0x808080 }, { "grey", 0x808080 },
		{ "brown", 0xa52a2a }, { "pink", 0xffc0cb }, { "lime", 0x00ff00 }, { "teal", 0x008080 },
		{ "violet", 0xee82ee }, { "olive", 0x808000 }, { "navy", 0x000080 }, { "maroon", 0x800000 },
		{ "darkgray", 0xa9a9a9 }, { "lightgray", 0xd3d3d3 }, { "gold", 0xffd700 }, { "silver", 0xc0c0c0 },
		{ "skyblue", 0x87ceeb }, { "salmon", 0xfa8072 }, { "indigo", 0x4b0082 }, { "crimson", 0xdc143c },
		{ "coral", 0xff7f50 }, { "turquoise", 0x40e0d0 }, { "tomato", 0xff6347 }, { "orchid", 0xda70d6 },
	};
	gchar *s = g_strstrip (g_ascii_strdown (spec, -1));
	guint32 rgb = 0;
	gboolean ok = FALSE;
	guint i;

	if (s[0] == '#' && (strlen (s) == 7 || strlen (s) == 4))
	{
		gchar *endp = NULL;
		guint64 v = g_ascii_strtoull (s + 1, &endp, 16);

		if (endp != NULL && *endp == '\0')
		{
			if (strlen (s) == 4)
			{
				rgb = ((v & 0xf00) << 12 | (v & 0xf00) << 8) | ((v & 0xf0) << 8 | (v & 0xf0) << 4) | ((v & 0xf) << 4 | (v & 0xf));
			}
			else
			{
				rgb = (guint32) v;
			}
			ok = TRUE;
		}
	}
	for (i = 0; !ok && i < G_N_ELEMENTS (names); i++)
	{
		if (strcmp (names[i].name, s) == 0)
		{
			rgb = names[i].rgb;
			ok = TRUE;
		}
	}
	g_free (s);
	if (ok)
	{
		c->r = ((rgb >> 16) & 0xff) / 255.0;
		c->g = ((rgb >> 8) & 0xff) / 255.0;
		c->b = (rgb & 0xff) / 255.0;
		c->a = 1.0;
	}
	return ok;
}

/* \text{…}: upright text, spaces kept */
static Node *
text_node (Parser      *p,
           const gchar *raw,
           Font         font)
{
	Node *list = list_new (p);
	GString *buf = g_string_new (NULL);
	const gchar *s;

	for (s = raw; *s != '\0'; s = g_utf8_next_char (s))
	{
		if (*s == '\\' && s[1] != '\0')
		{
			/* \{ \} \$ \% \& \# \_ \\ inside text */
			s++;
			if (strchr ("{}$%&#_ ", *s) != NULL)
			{
				g_string_append_c (buf, *s);
			}
			else if (*s == '\\')
			{
				g_string_append_c (buf, ' ');
			}
			else
			{
				/* an unsupported text command: keep its letters */
				while (g_ascii_isalpha (s[1]))
				{
					s++;
				}
			}
			continue;
		}
		if (*s == '{' || *s == '}')
		{
			continue;
		}
		if (*s == '~')
		{
			g_string_append_c (buf, ' ');
			continue;
		}
		g_string_append_unichar (buf, g_utf8_get_char (s));
	}
	if (buf->len > 0)
	{
		Node *t = sym_new (p, buf->str, font, C_ORD);
		g_ptr_array_add (list->kids, t);
	}
	g_string_free (buf, TRUE);
	return list;
}

static Node *
make_frac (Parser   *p,
           Node     *num,
           Node     *den,
           gdouble   rule,
           gint      style,
           const gchar *l,
           const gchar *r)
{
	Node *f = node_new (p, N_FRAC);

	f->a = num;
	f->b = den;
	f->num = rule;
	f->rows = style;          /* -1 auto, 0 display, 1 text */
	f->cls = C_INNER;
	if (l != NULL || r != NULL)
	{
		Node *d = node_new (p, N_DELIMS);
		d->a = f;
		d->text = g_strdup (l != NULL ? l : "");
		d->text2 = g_strdup (r != NULL ? r : "");
		d->cls = C_INNER;
		return d;
	}
	return f;
}

/* \begin{env} … \end{env} */
static Node *
parse_env (Parser      *p,
           const gchar *env)
{
	Node *arr = node_new (p, N_ARRAY);
	GPtrArray *cells = g_ptr_array_new ();
	const gchar *l = NULL;
	const gchar *r = NULL;
	gchar *spec = NULL;
	gint row_cols = 0;
	gint max_cols = 0;
	gint rows = 1;
	gboolean aligned = FALSE;
	gboolean small = FALSE;
	gboolean gathered = FALSE;
	guint i;

	arr->kids = g_ptr_array_new ();
	arr->cls = C_INNER;

	if (strcmp (env, "pmatrix") == 0 || strcmp (env, "pmatrix*") == 0)
	{
		l = "(";
		r = ")";
	}
	else if (strcmp (env, "bmatrix") == 0 || strcmp (env, "bmatrix*") == 0)
	{
		l = "[";
		r = "]";
	}
	else if (strcmp (env, "Bmatrix") == 0)
	{
		l = "{";
		r = "}";
	}
	else if (strcmp (env, "vmatrix") == 0)
	{
		l = "∣";
		r = "∣";
	}
	else if (strcmp (env, "Vmatrix") == 0)
	{
		l = "∥";
		r = "∥";
	}
	else if (strcmp (env, "cases") == 0 || strcmp (env, "dcases") == 0)
	{
		l = "{";
		r = "";
		arr->cases_gap = TRUE;
	}
	else if (strcmp (env, "rcases") == 0)
	{
		l = "";
		r = "}";
		arr->cases_gap = TRUE;
	}
	else if (strcmp (env, "aligned") == 0 || strcmp (env, "align") == 0 || strcmp (env, "align*") == 0 ||
	         strcmp (env, "split") == 0 || strcmp (env, "alignat") == 0 || strcmp (env, "alignat*") == 0 ||
	         strcmp (env, "eqnarray") == 0 || strcmp (env, "eqnarray*") == 0 || strcmp (env, "alignedat") == 0)
	{
		aligned = TRUE;
		arr->align_pairs = TRUE;
		arr->display_env = TRUE;
		if (strncmp (env, "alignat", 7) == 0 || strcmp (env, "alignedat") == 0)
		{
			g_free (read_raw_arg (p));
		}
	}
	else if (strcmp (env, "gathered") == 0 || strcmp (env, "gather") == 0 || strcmp (env, "gather*") == 0 ||
	         strcmp (env, "equation") == 0 || strcmp (env, "equation*") == 0 || strcmp (env, "multline") == 0 ||
	         strcmp (env, "multline*") == 0)
	{
		gathered = TRUE;
		arr->display_env = TRUE;
	}
	else if (strcmp (env, "array") == 0 || strcmp (env, "darray") == 0)
	{
		spec = read_raw_arg (p);
	}
	else if (strcmp (env, "smallmatrix") == 0)
	{
		small = TRUE;
	}
	else if (strcmp (env, "matrix") != 0 && strcmp (env, "matrix*") != 0 && strcmp (env, "subarray") != 0)
	{
		gchar *msg = g_strdup_printf ("\\begin{%s}", env);
		Node *e = error_new (p, msg);

		g_free (msg);
		g_ptr_array_unref (cells);
		/* skip to the matching \end */
		while (p->s < p->end)
		{
			if (strncmp (p->s, "\\end{", 5) == 0)
			{
				p->s += 5;
				g_free (read_raw_arg (p));
				break;
			}
			p->s++;
		}
		return e;
	}
	if (strncmp (env, "pmatrix*", 8) == 0 || strncmp (env, "bmatrix*", 8) == 0 || strcmp (env, "matrix*") == 0)
	{
		g_free (read_opt_arg (p));
	}

	/* cells: parse until & or \\ or \end */
	while (p->s < p->end && !p->failed)
	{
		Node *content;

		content = parse_list (p, env, FALSE);
		if (aligned && row_cols % 2 == 1)
		{
			/* "&= b": TeX puts an empty ord before the relation */
			g_ptr_array_insert (content->kids, 0, list_new (p));
		}
		g_ptr_array_add (cells, content);
		row_cols++;
		skip_space (p);
		if (p->s >= p->end)
		{
			p->failed = TRUE;
			break;
		}
		if (*p->s == '&')
		{
			p->s++;
			continue;
		}
		if (p->s + 1 < p->end && p->s[0] == '\\' && p->s[1] == '\\')
		{
			p->s += 2;
			g_free (read_opt_arg (p));
			max_cols = MAX (max_cols, row_cols);
			g_ptr_array_add (cells, NULL);   /* row break */
			row_cols = 0;
			rows++;
			continue;
		}
		if (strncmp (p->s, "\\end", 4) == 0)
		{
			gchar *name;

			p->s += 4;
			name = read_raw_arg (p);
			if (strcmp (name, env) != 0)
			{
				p->failed = TRUE;
			}
			g_free (name);
			break;
		}
		/* parse_list stopped on something else: avoid looping */
		p->s++;
	}
	max_cols = MAX (max_cols, row_cols);
	/* a trailing \\ makes an empty last row */
	if (cells->len > 0 && g_ptr_array_index (cells, cells->len - 1) == NULL)
	{
		g_ptr_array_set_size (cells, cells->len - 1);
		rows--;
	}
	max_cols = MAX (max_cols, 1);
	arr->rows = MAX (rows, 1);
	arr->cols = max_cols;
	/* row-major grid with empty cells filled in */
	{
		gint c = 0;

		for (i = 0; i <= cells->len; i++)
		{
			Node *n = i < cells->len ? g_ptr_array_index (cells, i) : NULL;

			if (i == cells->len || n == NULL)
			{
				while (c < max_cols)
				{
					g_ptr_array_add (arr->kids, list_new (p));
					c++;
				}
				c = 0;
				continue;
			}
			if (c < max_cols)
			{
				g_ptr_array_add (arr->kids, n);
				c++;
			}
		}
		while ((gint) arr->kids->len < arr->rows * arr->cols)
		{
			g_ptr_array_add (arr->kids, list_new (p));
		}
		g_ptr_array_set_size (arr->kids, arr->rows * arr->cols);
	}
	g_ptr_array_unref (cells);

	arr->colalign = g_malloc0 (max_cols + 1);
	for (i = 0; i < (guint) max_cols; i++)
	{
		arr->colalign[i] = 'c';
		if (aligned)
		{
			arr->colalign[i] = i % 2 == 0 ? 'r' : 'l';
		}
		else if (arr->cases_gap)
		{
			arr->colalign[i] = 'l';
		}
	}
	if (spec != NULL)
	{
		guint k = 0;
		const gchar *s;

		for (s = spec; *s != '\0' && k < (guint) max_cols; s++)
		{
			if (*s == 'l' || *s == 'c' || *s == 'r')
			{
				arr->colalign[k++] = *s;
			}
		}
		g_free (spec);
	}
	arr->num = small ? 1 : 0;
	(void) gathered;

	if (l != NULL || r != NULL)
	{
		Node *d = node_new (p, N_DELIMS);

		d->a = arr;
		d->text = g_strdup (l != NULL ? l : "");
		d->text2 = g_strdup (r != NULL ? r : "");
		d->cls = C_INNER;
		return d;
	}
	return arr;
}

static Node *
apply_font_group (Parser      *p,
                  Font         font,
                  gboolean     upright,
                  gboolean     bold)
{
	Font save_font = p->font_override;
	gboolean save_up = p->upright_letters;
	gboolean save_bold = p->bold;
	Node *n;

	p->font_override = font;
	p->upright_letters = upright;
	p->bold = bold;
	n = parse_arg (p);
	p->font_override = save_font;
	p->upright_letters = save_up;
	p->bold = save_bold;
	return n;
}

/* the part after '\' */
static Node *
parse_command (Parser *p)
{
	gchar *cs = read_cs (p);
	Node *n = NULL;
	guint i;

	/* negated relations the fonts do not have: a slash over the relation */
	if (strcmp (cs, "neq") == 0 || strcmp (cs, "ne") == 0 || strcmp (cs, "notin") == 0 || strcmp (cs, "ncong") == 0)
	{
		n = node_new (p, N_NOT);
		n->a = sym_new (p, cs[1] == 'e' ? "=" : cs[1] == 'o' ? "∈" : "≅", F_MAIN, C_REL);
		n->cls = C_REL;
		g_free (cs);
		return n;
	}

	/* symbols */
	if (n == NULL)
	{
		const Sym *sym = find_sym (cs);

		if (sym != NULL)
		{
			Font f = sym->font;

			if (f == F_MATH_I && p->font_override != N_FONTS)
			{
				f = upright_font (p);
			}
			else if (f == F_MATH_I && p->bold)
			{
				f = F_MATH_BI;
			}
			else if (f == F_MAIN && p->bold)
			{
				f = F_MAIN_B;
			}
			n = sym_new (p, sym->text, f, sym->cls);
		}
	}
	/* big operators */
	for (i = 0; n == NULL && i < G_N_ELEMENTS (bigops); i++)
	{
		if (strcmp (bigops[i].name, cs) == 0)
		{
			n = sym_new (p, bigops[i].text, F_MAIN, C_OP);
			n->bigop = TRUE;
			n->limits = bigops[i].limits ? 0 : 2;
			n->num = bigops[i].integral ? 1 : 0;
		}
	}
	/* function names */
	for (i = 0; n == NULL && i < G_N_ELEMENTS (funcs); i++)
	{
		if (strcmp (funcs[i].name, cs) == 0)
		{
			const gchar *t = funcs[i].name;

			if (strcmp (t, "argmax") == 0)
			{
				t = "arg max";
			}
			else if (strcmp (t, "argmin") == 0)
			{
				t = "arg min";
			}
			else if (strcmp (t, "liminf") == 0)
			{
				t = "lim inf";
			}
			else if (strcmp (t, "limsup") == 0)
			{
				t = "lim sup";
			}
			n = sym_new (p, t, F_MAIN, C_OP);
			n->limits = funcs[i].limits ? 0 : 2;
		}
	}
	/* spaces */
	for (i = 0; n == NULL && i < G_N_ELEMENTS (spaces); i++)
	{
		if (strcmp (spaces[i].name, cs) == 0)
		{
			n = node_new (p, N_SPACE);
			n->num = spaces[i].em;
			n->cls = C_NONE;
		}
	}
	/* accents */
	for (i = 0; n == NULL && i < G_N_ELEMENTS (accents); i++)
	{
		if (strcmp (accents[i].name, cs) == 0)
		{
			n = node_new (p, N_ACCENT);
			n->a = parse_arg (p);
			n->text = g_strdup (accents[i].glyph);
			n->text2 = g_strdup (accents[i].path);
			n->limits = accents[i].below ? 1 : 0;
		}
	}
	if (n != NULL)
	{
		g_free (cs);
		return n;
	}

	if (strcmp (cs, "frac") == 0 || strcmp (cs, "dfrac") == 0 || strcmp (cs, "tfrac") == 0 || strcmp (cs, "cfrac") == 0)
	{
		Node *num = parse_arg (p);
		Node *den = parse_arg (p);

		n = make_frac (p, num, den, 1.0, cs[0] == 'd' || cs[0] == 'c' ? 0 : cs[0] == 't' ? 1 : -1, NULL, NULL);
	}
	else if (strcmp (cs, "binom") == 0 || strcmp (cs, "dbinom") == 0 || strcmp (cs, "tbinom") == 0)
	{
		Node *num = parse_arg (p);
		Node *den = parse_arg (p);

		n = make_frac (p, num, den, 0.0, cs[0] == 'd' ? 0 : cs[0] == 't' ? 1 : -1, "(", ")");
	}
	else if (strcmp (cs, "sqrt") == 0)
	{
		gchar *idx = read_opt_arg (p);

		n = node_new (p, N_SQRT);
		n->a = parse_arg (p);
		if (idx != NULL)
		{
			n->b = parse_sub (p, idx);
			g_free (idx);
		}
	}
	else if (strcmp (cs, "left") == 0)
	{
		const gchar *ld = read_delim (p);
		Node *body;
		const gchar *rd = NULL;

		if (++p->depth > OBS_MATH_MAX_DEPTH)
		{
			p->failed = TRUE;
			p->fatal = TRUE;
			p->depth--;
			g_free (cs);
			return error_new (p, "\\left");
		}
		body = parse_list (p, "\\right", FALSE);
		p->depth--;
		if (p->s < p->end && strncmp (p->s, "\\right", 6) == 0)
		{
			p->s += 6;
			rd = read_delim (p);
		}
		else
		{
			p->failed = TRUE;
		}
		n = node_new (p, N_DELIMS);
		n->a = body;
		n->text = g_strdup (ld != NULL ? ld : "");
		n->text2 = g_strdup (rd != NULL ? rd : "");
		n->cls = C_INNER;
	}
	else if (strcmp (cs, "middle") == 0)
	{
		const gchar *md = read_delim (p);

		n = sym_new (p, md != NULL ? md : "|", F_MAIN, C_REL);
		n->middle = TRUE;      /* sized by the enclosing \left…\right */
	}
	else if (g_str_has_prefix (cs, "big") || g_str_has_prefix (cs, "Big"))
	{
		static const gchar *names[] = { "big", "Big", "bigg", "Bigg" };
		static const gdouble sizes[] = { 1.2, 1.8, 2.4, 3.0 };
		guint k;
		gint found = -1;
		MClass cls = C_ORD;

		for (k = 0; k < 4; k++)
		{
			gsize nl = strlen (names[k]);

			if (strncmp (cs, names[k], nl) == 0 && (cs[nl] == '\0' || ((cs[nl] == 'l' || cs[nl] == 'r' || cs[nl] == 'm') && cs[nl + 1] == '\0')))
			{
				found = k;
				cls = cs[nl] == 'l' ? C_OPEN : cs[nl] == 'r' ? C_CLOSE : cs[nl] == 'm' ? C_REL : C_ORD;
			}
		}
		if (found >= 0)
		{
			const gchar *d = read_delim (p);

			n = node_new (p, N_BIGDELIM);
			n->text = g_strdup (d != NULL ? d : "");
			n->num = sizes[found];
			n->cls = cls;
		}
	}
	else if (strcmp (cs, "text") == 0 || strcmp (cs, "textrm") == 0 || strcmp (cs, "mbox") == 0 ||
	         strcmp (cs, "textnormal") == 0 || strcmp (cs, "textup") == 0 || strcmp (cs, "hbox") == 0)
	{
		gchar *raw = read_raw_arg (p);
		n = text_node (p, raw, p->bold ? F_MAIN_B : F_TEXT);
		g_free (raw);
	}
	else if (strcmp (cs, "textbf") == 0)
	{
		gchar *raw = read_raw_arg (p);
		n = text_node (p, raw, F_MAIN_B);
		g_free (raw);
	}
	else if (strcmp (cs, "textit") == 0 || strcmp (cs, "emph") == 0)
	{
		gchar *raw = read_raw_arg (p);
		n = text_node (p, raw, F_MAIN_I);
		g_free (raw);
	}
	else if (strcmp (cs, "texttt") == 0)
	{
		gchar *raw = read_raw_arg (p);
		n = text_node (p, raw, F_TT);
		g_free (raw);
	}
	else if (strcmp (cs, "textsf") == 0)
	{
		gchar *raw = read_raw_arg (p);
		n = text_node (p, raw, F_SANS);
		g_free (raw);
	}
	else if (strcmp (cs, "operatorname") == 0 || strcmp (cs, "operatorname*") == 0 || strcmp (cs, "mathop") == 0)
	{
		gchar *raw = read_raw_arg (p);
		GString *t = g_string_new (NULL);
		const gchar *s;

		for (s = raw; *s != '\0'; s++)
		{
			if (*s != '{' && *s != '}' && *s != '\\')
			{
				g_string_append_c (t, *s);
			}
		}
		n = sym_new (p, t->str, F_MAIN, C_OP);
		n->limits = cs[strlen (cs) - 1] == '*' ? 0 : 2;
		g_string_free (t, TRUE);
		g_free (raw);
	}
	else if (strcmp (cs, "mathrm") == 0 || strcmp (cs, "rm") == 0 || strcmp (cs, "mathup") == 0)
	{
		n = apply_font_group (p, F_MAIN, TRUE, FALSE);
	}
	else if (strcmp (cs, "mathbf") == 0 || strcmp (cs, "bf") == 0)
	{
		n = apply_font_group (p, F_MAIN_B, TRUE, TRUE);
	}
	else if (strcmp (cs, "boldsymbol") == 0 || strcmp (cs, "bm") == 0 || strcmp (cs, "pmb") == 0)
	{
		n = apply_font_group (p, N_FONTS, FALSE, TRUE);
	}
	else if (strcmp (cs, "mathit") == 0 || strcmp (cs, "it") == 0)
	{
		n = apply_font_group (p, F_MAIN_I, FALSE, FALSE);
	}
	else if (strcmp (cs, "mathbb") == 0 || strcmp (cs, "Bbb") == 0)
	{
		n = apply_font_group (p, F_AMS, TRUE, FALSE);
	}
	else if (strcmp (cs, "mathcal") == 0 || strcmp (cs, "cal") == 0)
	{
		n = apply_font_group (p, F_CAL, TRUE, FALSE);
	}
	else if (strcmp (cs, "mathscr") == 0)
	{
		n = apply_font_group (p, F_SCRIPT, TRUE, FALSE);
	}
	else if (strcmp (cs, "mathfrak") == 0 || strcmp (cs, "frak") == 0)
	{
		n = apply_font_group (p, F_FRAK, TRUE, FALSE);
	}
	else if (strcmp (cs, "mathsf") == 0 || strcmp (cs, "sf") == 0)
	{
		n = apply_font_group (p, F_SANS, TRUE, FALSE);
	}
	else if (strcmp (cs, "mathtt") == 0 || strcmp (cs, "tt") == 0)
	{
		n = apply_font_group (p, F_TT, TRUE, FALSE);
	}
	else if (strcmp (cs, "color") == 0 || strcmp (cs, "textcolor") == 0 || strcmp (cs, "colorbox") == 0)
	{
		gchar *spec = read_raw_arg (p);
		ObsMathColor c;

		n = node_new (p, N_COLOR);
		if (strcmp (cs, "color") == 0)
		{
			/* \color{red} applies to the rest of the group */
			n->a = parse_list (p, NULL, TRUE);
		}
		else
		{
			n->a = parse_arg (p);
		}
		if (parse_color (spec, &c))
		{
			n->color = c;
			n->has_color = TRUE;
			n->num = strcmp (cs, "colorbox") == 0 ? 1 : 0;
		}
		g_free (spec);
	}
	else if (strcmp (cs, "boxed") == 0 || strcmp (cs, "fbox") == 0)
	{
		n = node_new (p, N_BOX);
		n->a = parse_arg (p);
	}
	else if (strcmp (cs, "phantom") == 0 || strcmp (cs, "vphantom") == 0 || strcmp (cs, "hphantom") == 0)
	{
		n = node_new (p, N_PHANTOM);
		n->a = parse_arg (p);
		n->num = cs[0] == 'v' ? 2 : cs[0] == 'h' ? 3 : 1;
		n->cls = C_NONE;
	}
	else if (strcmp (cs, "overset") == 0 || strcmp (cs, "stackrel") == 0 || strcmp (cs, "underset") == 0)
	{
		Node *top = parse_arg (p);
		Node *base = parse_arg (p);

		n = node_new (p, N_STACK);
		n->a = base;
		if (cs[0] == 'u')
		{
			n->c = top;
		}
		else
		{
			n->b = top;
		}
		n->cls = cs[1] == 't' ? C_REL : C_ORD;
	}
	else if (strcmp (cs, "xrightarrow") == 0 || strcmp (cs, "xleftarrow") == 0 ||
	         strcmp (cs, "xRightarrow") == 0 || strcmp (cs, "xLeftarrow") == 0 ||
	         strcmp (cs, "xleftrightarrow") == 0 || strcmp (cs, "xmapsto") == 0)
	{
		gchar *below = read_opt_arg (p);
		Node *above = parse_arg (p);
		Node *arrow = node_new (p, N_ACCENT);

		/* an arrow drawn as wide as the labels */
		arrow->a = node_new (p, N_SPACE);
		arrow->a->num = 1.2;
		arrow->text2 = g_strdup (strstr (cs, "eft") != NULL && strstr (cs, "ight") != NULL ? "leftrightarrow" :
		                         strstr (cs, "eft") != NULL ? "leftarrow" : "rightarrow");
		arrow->limits = 2;     /* the arrow is the body itself */
		n = node_new (p, N_STACK);
		n->a = arrow;
		n->b = above;
		if (below != NULL)
		{
			n->c = parse_sub (p, below);
			g_free (below);
		}
		n->cls = C_REL;
		n->num = 1;            /* stretch the arrow to the labels */
	}
	else if (strcmp (cs, "displaystyle") == 0 || strcmp (cs, "textstyle") == 0 ||
	         strcmp (cs, "scriptstyle") == 0 || strcmp (cs, "scriptscriptstyle") == 0)
	{
		n = node_new (p, N_STYLE);
		n->num = cs[0] == 'd' ? S_D : cs[0] == 't' ? S_T : strlen (cs) > 12 ? S_SS : S_S;
		n->a = parse_list (p, NULL, TRUE);
		n->cls = C_ORD;
	}
	else if (strcmp (cs, "not") == 0)
	{
		Node *body = parse_atom (p);

		{
			n = node_new (p, N_NOT);
			n->a = body != NULL ? body : list_new (p);
			n->cls = body != NULL ? body->cls : C_REL;
		}
	}
	else if (strcmp (cs, "begin") == 0)
	{
		gchar *env = read_raw_arg (p);

		if (++p->depth > OBS_MATH_MAX_DEPTH)
		{
			p->failed = TRUE;
			p->fatal = TRUE;
			n = error_new (p, "\\begin");
		}
		else
		{
			n = parse_env (p, env);
		}
		p->depth--;
		g_free (env);
	}
	else if (strcmp (cs, "pmod") == 0)
	{
		Node *body = parse_arg (p);
		Node *list = list_new (p);
		Node *sp = node_new (p, N_SPACE);

		sp->num = 1.0;
		sp->cls = C_NONE;
		g_ptr_array_add (list->kids, sp);
		g_ptr_array_add (list->kids, sym_new (p, "(", F_MAIN, C_OPEN));
		g_ptr_array_add (list->kids, sym_new (p, "mod", F_MAIN, C_OP));
		sp = node_new (p, N_SPACE);
		sp->num = 1.0 / 3;
		sp->cls = C_NONE;
		g_ptr_array_add (list->kids, sp);
		g_ptr_array_add (list->kids, body);
		g_ptr_array_add (list->kids, sym_new (p, ")", F_MAIN, C_CLOSE));
		n = list;
	}
	else if (strcmp (cs, "bmod") == 0)
	{
		n = sym_new (p, "mod", F_MAIN, C_BIN);
	}
	else if (strcmp (cs, "hspace") == 0 || strcmp (cs, "kern") == 0 || strcmp (cs, "mkern") == 0 ||
	         strcmp (cs, "mskip") == 0 || strcmp (cs, "hskip") == 0)
	{
		gchar *dim = read_raw_arg (p);
		gchar *unit = NULL;
		gdouble v = g_ascii_strtod (g_strstrip (dim), &unit);

		if (!isfinite (v))
		{
			/* "nan", "inf" */
			v = 0;
		}
		n = node_new (p, N_SPACE);
		n->cls = C_NONE;
		if (unit != NULL && g_str_has_prefix (unit, "mu"))
		{
			v /= 18.0;
		}
		else if (unit != NULL && g_str_has_prefix (unit, "pt"))
		{
			v /= 10.0;
		}
		else if (unit != NULL && g_str_has_prefix (unit, "ex"))
		{
			v *= P_XHEIGHT;
		}
		n->num = CLAMP (v, -10.0, 20.0);
		g_free (dim);
	}
	else if (strcmp (cs, "tag") == 0 || strcmp (cs, "tag*") == 0)
	{
		gchar *raw = read_raw_arg (p);
		gchar *t = g_strdup_printf ("(%s)", raw);

		/* placed at the right end by the caller (display math) */
		n = text_node (p, t, F_TEXT);
		n->cls = C_NONE;
		n->limits = 3;
		g_free (t);
		g_free (raw);
	}
	else if (strcmp (cs, "label") == 0 || strcmp (cs, "nonumber") == 0 || strcmp (cs, "notag") == 0 ||
	         strcmp (cs, "limits") == 0 || strcmp (cs, "nolimits") == 0 || strcmp (cs, "displaylimits") == 0 ||
	         strcmp (cs, "hline") == 0 || strcmp (cs, "relax") == 0 ||
	         strcmp (cs, "allowbreak") == 0 || strcmp (cs, "nobreak") == 0)
	{
		if (strcmp (cs, "label") == 0)
		{
			g_free (read_raw_arg (p));
		}
		n = node_new (p, N_SPACE);
		n->num = 0;
		n->cls = C_NONE;
		/* \limits / \nolimits: remembered on the space, read by the caller */
		n->limits = strcmp (cs, "limits") == 0 ? 1 : strcmp (cs, "nolimits") == 0 ? 2 : 0;
		n->rows = n->limits != 0 ? 1 : 0;
	}
	else if (strcmp (cs, "rule") == 0)
	{
		gchar *wd = read_raw_arg (p);
		gchar *ht = read_raw_arg (p);

		n = node_new (p, N_RULE);
		n->num = finite_clamp (g_ascii_strtod (wd, NULL), 0, 50);
		n->rule_t = finite_clamp (g_ascii_strtod (ht, NULL), 0, 50);
		g_free (wd);
		g_free (ht);
	}
	else
	{
		gchar *msg = g_strconcat ("\\", cs, NULL);

		n = error_new (p, msg);
		g_free (msg);
	}
	g_free (cs);
	return n;
}

/* one atom: a character, a command, a group */
static Node *
parse_atom (Parser *p)
{
	gunichar ch;

	skip_space (p);
	if (p->s >= p->end)
	{
		return NULL;
	}
	if (++p->depth > OBS_MATH_MAX_DEPTH)
	{
		p->failed = TRUE;
		p->fatal = TRUE;
		p->depth--;
		p->s = p->end;
		return NULL;
	}
	ch = g_utf8_get_char_validated (p->s, p->end - p->s);
	if (ch == (gunichar) -1 || ch == (gunichar) -2)
	{
		p->failed = TRUE;
		p->s++;
		p->depth--;
		return error_new (p, "?");
	}
	if (*p->s == '\\')
	{
		Node *n;

		p->s++;
		n = parse_command (p);
		p->depth--;
		return n;
	}
	if (*p->s == '{')
	{
		gchar *raw = read_raw_arg (p);
		Node *n = parse_sub (p, raw);

		g_free (raw);
		p->depth--;
		return n;
	}
	p->s = g_utf8_next_char (p->s);
	p->depth--;
	if (ch == '~')
	{
		Node *sp = node_new (p, N_SPACE);
		sp->num = 0.333;
		sp->cls = C_NONE;
		return sp;
	}
	if (ch == '}' )
	{
		p->failed = TRUE;
		return error_new (p, "}");
	}
	return char_atom (p, ch);
}

/* attaches ^ _ ' to the last atom of @list */
static gboolean
parse_script (Parser *p,
              Node   *list)
{
	Node *base;
	Node *s;
	gboolean sup;

	if (p->s >= p->end || (*p->s != '^' && *p->s != '_' && *p->s != '\''))
	{
		return FALSE;
	}
	if (list->kids->len > 0)
	{
		base = g_ptr_array_index (list->kids, list->kids->len - 1);
	}
	else
	{
		base = NULL;
	}
	if (base == NULL || base->type != N_SCRIPTS)
	{
		s = node_new (p, N_SCRIPTS);
		s->a = base != NULL ? base : list_new (p);
		s->cls = base != NULL ? base->cls : C_ORD;
		if (base != NULL)
		{
			g_ptr_array_index (list->kids, list->kids->len - 1) = s;
		}
		else
		{
			g_ptr_array_add (list->kids, s);
		}
	}
	else
	{
		s = base;
	}
	if (*p->s == '\'')
	{
		GString *primes = g_string_new (NULL);

		while (p->s < p->end && *p->s == '\'')
		{
			g_string_append (primes, "′");
			p->s++;
		}
		if (s->b == NULL)
		{
			s->b = sym_new (p, primes->str, F_MAIN, C_ORD);
		}
		else
		{
			Node *l = list_new (p);
			g_ptr_array_add (l->kids, sym_new (p, primes->str, F_MAIN, C_ORD));
			g_ptr_array_add (l->kids, s->b);
			s->b = l;
		}
		g_string_free (primes, TRUE);
		return TRUE;
	}
	sup = *p->s == '^';
	p->s++;
	if (sup)
	{
		Node *arg = parse_arg (p);

		if (s->b != NULL)
		{
			/* x'^2: primes then the superscript */
			Node *l = list_new (p);
			g_ptr_array_add (l->kids, s->b);
			g_ptr_array_add (l->kids, arg);
			s->b = l;
		}
		else
		{
			s->b = arg;
		}
	}
	else
	{
		if (s->c != NULL)
		{
			p->failed = TRUE;
		}
		s->c = parse_arg (p);
	}
	return TRUE;
}

/* a list up to the end, a closing \right / & / \\ / \end (of @stop_env) */
static Node *
parse_list (Parser      *p,
            const gchar *stop_env,
            gboolean     in_group)
{
	Node *list = list_new (p);

	while (p->s < p->end && !p->failed)
	{
		Node *atom;

		skip_space (p);
		if (p->s >= p->end)
		{
			break;
		}
		if (stop_env != NULL)
		{
			if (strcmp (stop_env, "\\right") == 0)
			{
				if (strncmp (p->s, "\\right", 6) == 0 && !g_ascii_isalpha (p->s[6]))
				{
					break;
				}
			}
			else if (*p->s == '&' || (p->s + 1 < p->end && p->s[0] == '\\' && p->s[1] == '\\') ||
			         (strncmp (p->s, "\\end", 4) == 0 && !g_ascii_isalpha (p->s[4])))
			{
				break;
			}
		}
		if (in_group && *p->s == '}')
		{
			break;
		}
		if (parse_script (p, list))
		{
			continue;
		}
		if (*p->s == '&' || (p->s + 1 < p->end && p->s[0] == '\\' && p->s[1] == '\\'))
		{
			/* outside an environment: & is ignored, \\ is a space */
			p->s += *p->s == '&' ? 1 : 2;
			continue;
		}
		if (*p->s == '}')
		{
			p->failed = TRUE;
			p->s++;
			continue;
		}
		if (strncmp (p->s, "\\over", 5) == 0 && !g_ascii_isalpha (p->s[5]))
		{
			/* {a \over b} */
			Node *num = list;
			Node *den;

			p->s += 5;
			den = parse_list (p, stop_env, in_group);
			list = list_new (p);
			g_ptr_array_add (list->kids, make_frac (p, num, den, 1.0, -1, NULL, NULL));
			break;
		}
		atom = parse_atom (p);
		if (atom == NULL)
		{
			break;
		}
		/* \limits / \nolimits apply to the operator before */
		if (atom->type == N_SPACE && atom->rows == 1 && list->kids->len > 0)
		{
			Node *prev = g_ptr_array_index (list->kids, list->kids->len - 1);

			if (prev->type == N_SYM && prev->cls == C_OP)
			{
				prev->limits = atom->limits;
			}
			continue;
		}
		g_ptr_array_add (list->kids, atom);
	}
	return list;
}

ObsMath *
obs_math_parse (const gchar *tex,
                gsize        len,
                gboolean     display)
{
	ObsMath *m = g_new0 (ObsMath, 1);
	Parser p = { 0 };

	m->display = display;
	m->nodes = g_ptr_array_new_with_free_func (node_free);
	m->source = g_strndup (tex, MIN (len, (gsize) OBS_MATH_MAX_INPUT + 16));

	if (len > OBS_MATH_MAX_INPUT || !g_utf8_validate (tex, len, NULL))
	{
		m->error = g_strdup (len > OBS_MATH_MAX_INPUT ? "formula too long" : "invalid UTF-8");
		p.math = m;
		m->root = error_new (&p, len > OBS_MATH_MAX_INPUT ? "formula too long" : "?");
		return m;
	}
	p.math = m;
	p.s = m->source;
	p.end = m->source + strlen (m->source);
	p.font_override = N_FONTS;
	m->root = parse_list (&p, NULL, FALSE);
	if (p.failed)
	{
		/* too deep, too many nodes or unbalanced: show the source.
		 * The earlier message is cleared first: error_new() keeps a
		 * message that is set (was a double free, clang-analyzer). */
		g_clear_pointer (&m->error, g_free);
		if (p.fatal)
		{
			g_ptr_array_set_size (m->nodes, 0);
			m->root = error_new (&p, m->source);
			g_free (m->error);
			m->error = g_strdup ("formula too complex");
		}
		else
		{
			m->error = g_strdup ("syntax error");
		}
	}
	return m;
}

/* ------------------------------------------------------------- layout --- */

typedef struct
{
	PangoContext *ctx;
	gdouble base;          /* size of S_T in px */
	gboolean have_fonts;
	PangoFontDescription *fd[N_FONTS];
} Lay;

static gdouble
style_scale (MStyle s)
{
	return s == S_S ? 0.7 : s == S_SS ? 0.5 : 1.0;
}

static MStyle
sup_style (MStyle s)
{
	return s == S_D || s == S_T ? S_S : S_SS;
}

static MStyle
num_style (MStyle s)
{
	return s == S_D ? S_T : s == S_T ? S_S : S_SS;
}

static void
measure_text (Lay        *l,
              Node       *n,
              Font        font,
              gdouble     size)
{
	PangoFontDescription *fd = pango_font_description_copy (l->fd[font]);
	PangoRectangle ink;
	PangoRectangle log;

	pango_font_description_set_absolute_size (fd, MAX (size, 1.0) * PANGO_SCALE);
	g_clear_object (&n->layout);
	n->layout = pango_layout_new (l->ctx);
	pango_layout_set_font_description (n->layout, fd);
	pango_layout_set_text (n->layout, n->text != NULL ? n->text : "", -1);
	pango_layout_get_extents (n->layout, &ink, &log);
	n->baseline = pango_layout_get_baseline (n->layout) / (gdouble) PANGO_SCALE;
	n->w = log.width / (gdouble) PANGO_SCALE;
	if (ink.width > 0)
	{
		n->h = MAX (0, n->baseline - ink.y / (gdouble) PANGO_SCALE);
		n->d = MAX (0, (ink.y + ink.height) / (gdouble) PANGO_SCALE - n->baseline);
		n->ic = MAX (0, (ink.x + ink.width - log.width) / (gdouble) PANGO_SCALE);
		n->ink_b = (ink.y + ink.height) / (gdouble) PANGO_SCALE - n->baseline;
	}
	else
	{
		n->h = 0;
		n->d = 0;
		n->ic = 0;
		n->ink_b = 0;
	}
	n->ink_x = 0;
	pango_font_description_free (fd);
}

static void lay_node (Lay *l, Node *n, MStyle style, gboolean cramped);

/* TeX inter-atom spacing in mu (thin 3, med 4, thick 5); -1: none */
static const gint8 space_table[8][8] = {
	/*         ord  op  bin  rel open close punct inner */
	/* ord */ { 0,  3, -4, -5,  0,   0,    0,   -3 },
	/* op  */ { 3,  3,  0, -5,  0,   0,    0,   -3 },
	/* bin */ {-4, -4,  0,  0, -4,   0,    0,   -4 },
	/* rel */ {-5, -5,  0,  0, -5,   0,    0,   -5 },
	/* open*/ { 0,  0,  0,  0,  0,   0,    0,    0 },
	/* clos*/ { 0,  3, -4, -5,  0,   0,    0,   -3 },
	/* punc*/ {-3, -3,  0, -3, -3,  -3,   -3,   -3 },
	/* innr*/ {-3,  3, -4, -5, -3,   0,   -3,   -3 },
};

static gdouble
mu_space (MClass  a,
          MClass  b,
          MStyle  style)
{
	gint v;

	if (a >= C_NONE || b >= C_NONE)
	{
		return 0;
	}
	v = space_table[a][b];
	if (v < 0)
	{
		/* only in display and text style */
		if (style == S_S || style == S_SS)
		{
			return 0;
		}
		v = -v;
	}
	return v / 18.0;
}

static void
lay_list (Lay      *l,
          Node     *n,
          MStyle    style,
          gboolean  cramped)
{
	gdouble x = 0;
	MClass prev = C_NONE;
	gdouble em = l->base * style_scale (style);
	guint i;
	GPtrArray *kids = n->kids;
	Node *tag = NULL;

	n->h = 0;
	n->d = 0;
	/* TeX rules 5 and 6: binary operators without operands become ordinary */
	for (i = 0; i < kids->len; i++)
	{
		Node *k = g_ptr_array_index (kids, i);
		Node *next = i + 1 < kids->len ? g_ptr_array_index (kids, i + 1) : NULL;

		if (k->cls == C_BIN)
		{
			if (prev == C_NONE || prev == C_BIN || prev == C_OP || prev == C_REL || prev == C_OPEN || prev == C_PUNCT)
			{
				k->cls = C_ORD;
			}
			else if (next != NULL && (next->cls == C_REL || next->cls == C_CLOSE || next->cls == C_PUNCT))
			{
				k->cls = C_ORD;
			}
			else if (next == NULL)
			{
				k->cls = C_ORD;
			}
		}
		if (k->cls != C_NONE)
		{
			prev = k->cls;
		}
	}
	prev = C_NONE;
	for (i = 0; i < kids->len; i++)
	{
		Node *k = g_ptr_array_index (kids, i);

		if (k->type == N_LIST && k->limits == 3)
		{
			/* \tag{}: right-aligned by the root */
			tag = k;
			lay_node (l, k, S_T, FALSE);
			continue;
		}
		lay_node (l, k, style, cramped);
		if (k->cls != C_NONE && prev != C_NONE)
		{
			x += mu_space (prev, k->cls, style) * em;
		}
		k->ox = x;
		k->oy = 0;
		x += k->w;
		n->h = MAX (n->h, k->h - k->oy);
		n->d = MAX (n->d, k->d + k->oy);
		if (k->cls != C_NONE)
		{
			prev = k->cls;
		}
	}
	n->w = x;
	/* the class of a list seen from outside: ord (TeX: a group is an ord) */
	if (tag != NULL)
	{
		tag->ox = x + 2 * em;
		tag->oy = 0;
		n->w = tag->ox + tag->w;
	}
	if (kids->len == 1 && n->cls == C_ORD)
	{
		Node *only = g_ptr_array_index (kids, 0);

		n->ic = only->ic;
	}
}

/* a stretched delimiter of total height @size around the axis */
static void
lay_delim (Lay         *l,
           Node        *n,
           const gchar *glyph,
           gdouble      target,
           MStyle       style)
{
	gdouble em = l->base * style_scale (style);
	gdouble axis = P_AXIS * em;
	static const Font sizes[] = { F_MAIN, F_SIZE1, F_SIZE2, F_SIZE3, F_SIZE4 };
	guint i;
	guint n_sizes;

	g_free (n->text);
	n->text = g_strdup (glyph);
	n->stretch = FALSE;
	if (glyph == NULL || glyph[0] == '\0')
	{
		g_clear_object (&n->layout);
		n->w = P_NULLDELIM * em;
		n->h = 0;
		n->d = 0;
		return;
	}
	/* the vertical bars exist only in Main and Size1, the rest in all */
	n_sizes = strcmp (glyph, "∣") == 0 || strcmp (glyph, "∥") == 0 ? 2 : G_N_ELEMENTS (sizes);
	for (i = 0; i < n_sizes; i++)
	{
		measure_text (l, n, sizes[i], em);
		if (n->h + n->d >= target * 0.98 || i == n_sizes - 1)
		{
			break;
		}
	}
	if (n->h + n->d < target * 0.98)
	{
		/* taller than the largest glyph: drawn as a path */
		n->stretch = TRUE;
		g_clear_object (&n->layout);
		n->w = MAX (n->w, 0.45 * em);
		n->h = target / 2 + axis;
		n->d = target / 2 - axis;
		return;
	}
	/* centre on the axis */
	{
		gdouble shift = (n->h - n->d) / 2 - axis;

		n->oy = 0;
		n->rule_y = shift;     /* drawn shifted down by this */
		n->h -= shift;
		n->d += shift;
	}
}

static void
lay_sym (Lay      *l,
         Node     *n,
         MStyle    style)
{
	gdouble em = l->base * style_scale (style);

	n->rule_y = 0;
	if (n->bigop)
	{
		Font f = style == S_D ? F_SIZE2 : F_SIZE1;
		gdouble axis = P_AXIS * em;
		gdouble shift;

		measure_text (l, n, f, em);
		shift = (n->h - n->d) / 2 - axis;
		n->rule_y = shift;
		n->h -= shift;
		n->d += shift;
		return;
	}
	measure_text (l, n, n->font, em);
	if (n->cls == C_OP && !n->bigop)
	{
		n->ic = 0;
	}
}

static void
lay_frac (Lay      *l,
          Node     *n,
          MStyle    style,
          gboolean  cramped)
{
	MStyle s = style;
	gdouble em;
	gdouble t;
	gdouble axis;
	gdouble u;
	gdouble v;
	gdouble clr;
	gdouble w;

	/* \dfrac: display style; \tfrac: text style at most */
	if (n->rows == 0)
	{
		s = S_D;
	}
	else if (n->rows == 1 && style == S_D)
	{
		s = S_T;
	}
	em = l->base * style_scale (s);
	t = n->num * P_RULE * em;
	axis = P_AXIS * em;
	lay_node (l, n->a, num_style (s), FALSE);
	lay_node (l, n->b, num_style (s), TRUE);
	if (s == S_D)
	{
		u = P_NUM1 * em;
		v = P_DENOM1 * em;
		clr = t > 0 ? 3 * t : 7 * P_RULE * em;
	}
	else
	{
		u = t > 0 ? P_NUM2 * em : P_NUM3 * em;
		v = P_DENOM2 * em;
		clr = t > 0 ? t : 3 * P_RULE * em;
	}
	if (t > 0)
	{
		if ((u - n->a->d) - (axis + t / 2) < clr)
		{
			u += clr - ((u - n->a->d) - (axis + t / 2));
		}
		if ((axis - t / 2) - (n->b->h - v) < clr)
		{
			v += clr - ((axis - t / 2) - (n->b->h - v));
		}
	}
	else
	{
		gdouble phi = (u - n->a->d) - (n->b->h - v);

		if (phi < clr)
		{
			u += (clr - phi) / 2;
			v += (clr - phi) / 2;
		}
	}
	w = MAX (n->a->w, n->b->w);
	n->a->ox = P_NULLDELIM * em + (w - n->a->w) / 2;
	n->a->oy = -u;
	n->b->ox = P_NULLDELIM * em + (w - n->b->w) / 2;
	n->b->oy = v;
	n->w = w + 2 * P_NULLDELIM * em;
	n->h = u + n->a->h;
	n->d = v + n->b->d;
	n->rule_y = -axis;
	n->rule_t = t;
	(void) cramped;
}

static void
lay_scripts (Lay      *l,
             Node     *n,
             MStyle    style,
             gboolean  cramped)
{
	Node *base = n->a;
	Node *sup = n->b;
	Node *sub = n->c;
	MStyle ss = sup_style (style);
	gdouble em = l->base * style_scale (style);
	gdouble sem = l->base * style_scale (ss);
	gdouble rule = P_RULE * em;
	gdouble u = 0;
	gdouble v = 0;
	gboolean limits;

	lay_node (l, base, style, cramped);
	if (sup != NULL)
	{
		lay_node (l, sup, ss, cramped);
	}
	if (sub != NULL)
	{
		lay_node (l, sub, ss, TRUE);
	}

	limits = (base->type == N_SYM && base->cls == C_OP &&
	          (base->limits == 1 || (base->limits == 0 && style == S_D))) ||
	         (base->type == N_ACCENT && base->text2 != NULL && g_str_has_suffix (base->text2, "brace"));
	if (limits)
	{
		gdouble w = base->w;
		gdouble y_top = -base->h;
		gdouble y_bot = base->d;

		if (sup != NULL)
		{
			w = MAX (w, sup->w);
		}
		if (sub != NULL)
		{
			w = MAX (w, sub->w);
		}
		base->ox = (w - base->w) / 2;
		base->oy = 0;
		n->h = base->h;
		n->d = base->d;
		if (sup != NULL)
		{
			gdouble k = MAX (P_BIGOP1 * em, P_BIGOP3 * em - sup->d);

			sup->ox = (w - sup->w) / 2 + base->ic / 2;
			sup->oy = y_top - k - sup->d;
			n->h = -sup->oy + sup->h + P_BIGOP5 * em;
		}
		if (sub != NULL)
		{
			gdouble k = MAX (P_BIGOP2 * em, P_BIGOP4 * em - sub->h);

			sub->ox = (w - sub->w) / 2 - base->ic / 2;
			sub->oy = y_bot + k + sub->h;
			n->d = sub->oy + sub->d + P_BIGOP5 * em;
		}
		n->w = w;
		return;
	}

	if (!(base->type == N_SYM && base->is_char))
	{
		u = base->h - P_SUPDROP * sem;
		v = base->d + P_SUBDROP * sem;
	}
	base->ox = 0;
	base->oy = 0;
	n->w = base->w;
	n->h = base->h;
	n->d = base->d;
	if (sup != NULL)
	{
		gdouble p = style == S_D ? P_SUP1 * em : cramped ? P_SUP3 * em : P_SUP2 * em;

		u = MAX (u, MAX (p, sup->d + 0.25 * P_XHEIGHT * em));
	}
	if (sub != NULL && sup == NULL)
	{
		v = MAX (v, MAX (P_SUB1 * em, sub->h - 0.8 * P_XHEIGHT * em));
	}
	if (sub != NULL && sup != NULL)
	{
		v = MAX (v, P_SUB2 * em);
		if ((u - sup->d) - (sub->h - v) < 4 * rule)
		{
			gdouble psi;

			v = 4 * rule - (u - sup->d) + sub->h;
			psi = 0.8 * P_XHEIGHT * em - (u - sup->d);
			if (psi > 0)
			{
				u += psi;
				v -= psi;
			}
		}
	}
	{
		gdouble ic = base->ic;
		gdouble wmax = 0;

		/* integrals: the superscript goes right of the slanted top */
		if (base->type == N_SYM && base->bigop && base->num == 1)
		{
			ic = MAX (ic, 0.3 * em);
		}
		if (sup != NULL)
		{
			sup->ox = base->w + ic;
			sup->oy = -u;
			wmax = MAX (wmax, sup->w + ic);
			n->h = MAX (n->h, u + sup->h);
		}
		if (sub != NULL)
		{
			gdouble off = base->type == N_SYM && base->bigop && base->num == 1 ? -0.1 * em : 0;

			sub->ox = base->w + off;
			sub->oy = v;
			wmax = MAX (wmax, sub->w + off);
			n->d = MAX (n->d, v + sub->d);
		}
		n->w = base->w + wmax + P_SCRIPTSPACE * em;
	}
}

static void
lay_sqrt (Lay      *l,
          Node     *n,
          MStyle    style)
{
	gdouble em = l->base * style_scale (style);
	gdouble t = P_RULE * em;
	gdouble phi = style == S_D ? P_XHEIGHT * em : t;
	gdouble psi = t + phi / 4;
	gdouble hh;
	gdouble sw;

	lay_node (l, n->a, style, TRUE);
	hh = n->a->h + n->a->d + psi + t;
	hh = MAX (hh, 1.0 * em);
	sw = 0.85 * em * (hh > 1.3 * em ? MIN (1.4, 0.8 + 0.2 * hh / em) : 1.0);
	n->aux_w = sw;
	n->rule_t = t;
	n->rule_y = -(n->a->h + psi + t);    /* top of the overbar */
	n->a->ox = sw;
	n->a->oy = 0;
	n->w = sw + n->a->w + 0.1 * em;
	n->h = n->a->h + psi + t + 0.05 * em;
	n->d = MAX (n->a->d, hh - (n->a->h + psi + t));
	if (n->b != NULL)
	{
		gdouble raise;

		lay_node (l, n->b, S_SS, FALSE);
		raise = 0.6 * (n->h + n->d) - n->d;
		n->b->ox = MAX (0, 0.3 * sw - n->b->w + 0.4 * em);
		n->b->oy = -raise - n->b->d;
		if (n->b->ox + n->b->w > 0.55 * sw)
		{
			gdouble extra = n->b->ox + n->b->w - 0.55 * sw;

			n->a->ox += extra;
			n->w += extra;
			n->ink_x = extra;      /* radical drawn shifted */
		}
		else
		{
			n->ink_x = 0;
		}
		n->h = MAX (n->h, -n->b->oy + n->b->h);
	}
	else
	{
		n->ink_x = 0;
	}
}

static void
lay_delims (Lay      *l,
            Node     *n,
            MStyle    style,
            gboolean  cramped)
{
	gdouble em = l->base * style_scale (style);
	gdouble axis = P_AXIS * em;
	gdouble delta;
	gdouble target;
	Node *ld;
	Node *rd;
	guint i;

	lay_node (l, n->a, style, cramped);
	delta = MAX (n->a->h - axis, n->a->d + axis);
	target = MAX (delta * 2 * P_DELIMFACTOR, 2 * delta - P_DELIMSHORTFALL * em);
	target = MAX (target, 1.0 * em);

	/* left and right delimiters as child nodes (b, c) */
	if (n->b == NULL)
	{
		n->b = g_new0 (Node, 1);
		n->b->type = N_SYM;
		n->c = g_new0 (Node, 1);
		n->c->type = N_SYM;
	}
	ld = n->b;
	rd = n->c;
	lay_delim (l, ld, n->text, target, style);
	lay_delim (l, rd, n->text2, target, style);
	/* \middle delimiters inside the body */
	if (n->a->type == N_LIST)
	{
		gboolean changed = FALSE;

		for (i = 0; i < n->a->kids->len; i++)
		{
			Node *k = g_ptr_array_index (n->a->kids, i);

			if (k->type == N_SYM && k->middle)
			{
				gchar *g = g_strdup (k->text);

				lay_delim (l, k, g, target, style);
				g_free (g);
				changed = TRUE;
			}
		}
		if (changed)
		{
			/* re-place the body with the resized middles */
			gdouble x = 0;

			for (i = 0; i < n->a->kids->len; i++)
			{
				Node *k = g_ptr_array_index (n->a->kids, i);

				k->ox = x;
				x += k->w + (k->type == N_SYM && k->cls == C_REL ? 0.2 * em : 0);
			}
			n->a->w = x;
		}
	}
	ld->ox = 0;
	n->a->ox = ld->w;
	n->a->oy = 0;
	rd->ox = ld->w + n->a->w;
	n->w = ld->w + n->a->w + rd->w;
	n->h = MAX (n->a->h, MAX (ld->h, rd->h));
	n->d = MAX (n->a->d, MAX (ld->d, rd->d));
}

static void
lay_accent (Lay      *l,
            Node     *n,
            MStyle    style,
            gboolean  cramped)
{
	gdouble em = l->base * style_scale (style);
	gdouble t = P_RULE * em;
	gboolean below = n->limits == 1;

	lay_node (l, n->a, style, TRUE);
	n->a->ox = 0;
	n->a->oy = 0;
	n->w = n->a->w;
	n->h = n->a->h;
	n->d = n->a->d;
	n->ic = n->a->ic;
	if (n->limits == 2)
	{
		/* \xrightarrow body: the arrow alone, laid by the stack */
		n->h = 0.35 * em;
		n->d = 0.05 * em;
		n->rule_y = -P_AXIS * em;
		return;
	}
	if (n->text != NULL)
	{
		/* glyph accent centred over the body (skewed for italic) */
		Node tmp = { 0 };
		gdouble gap = 0.05 * em;
		gdouble top = MAX (n->a->h, P_XHEIGHT * em);

		tmp.text = n->text;
		measure_text (l, &tmp, F_MAIN, em);
		g_clear_object (&n->layout);
		n->layout = tmp.layout;
		n->baseline = tmp.baseline;
		n->aux_w = tmp.w;
		/* the accent glyph's ink sits high in its box: put its ink bottom
		 * just above the body */
		n->rule_y = -(top + gap) - tmp.ink_b;
		n->ink_x = (n->a->w - tmp.w) / 2 + (n->a->type == N_SYM && (n->a->font == F_MATH_I || n->a->font == F_MATH_BI) ? 0.08 * em : 0);
		n->h = MAX (n->h, tmp.h - n->rule_y);
		return;
	}
	if (n->text2 != NULL)
	{
		gdouble gap = 3 * t;
		gdouble extra;

		if (g_str_has_suffix (n->text2, "brace"))
		{
			extra = 0.55 * em;
		}
		else if (strstr (n->text2, "arrow") != NULL)
		{
			extra = 0.45 * em;
		}
		else if (strcmp (n->text2, "widehat") == 0 || strcmp (n->text2, "widetilde") == 0)
		{
			extra = 0.35 * em;
		}
		else
		{
			extra = gap + t;
		}
		if (below)
		{
			n->rule_y = n->a->d + gap;
			n->d = n->a->d + gap + extra;
		}
		else
		{
			n->rule_y = -(n->a->h + gap);
			n->h = n->a->h + gap + extra;
		}
		n->rule_t = t;
		n->aux_w = extra;
		/* \overbrace{}^{label}: a following script is placed by the caller */
	}
}

static void
lay_array (Lay      *l,
           Node     *n,
           MStyle    style)
{
	gdouble em = l->base * style_scale (style);
	MStyle cs = n->num == 1 ? S_S : (n->display_env ? S_D : S_T);
	gint r;
	gint c;
	gdouble *colw = g_new0 (gdouble, n->cols);
	gdouble *rowh = g_new0 (gdouble, n->rows);
	gdouble *rowd = g_new0 (gdouble, n->rows);
	gdouble colsep = n->align_pairs ? 0 : (n->cases_gap ? 1.0 * em : 2 * P_ARRAYCOLSEP * em);
	gdouble strut_h = 0.7 * em * style_scale (cs) / style_scale (style);
	gdouble strut_d = 0.3 * em * style_scale (cs) / style_scale (style);
	gdouble rowsep = n->display_env ? P_JOT * em : 0.12 * em;
	gdouble total_h = 0;
	gdouble x;
	gdouble y;
	gdouble axis = P_AXIS * em;

	if (n->num == 1)
	{
		colsep = 0.6 * em;
	}
	for (r = 0; r < n->rows; r++)
	{
		rowh[r] = strut_h;
		rowd[r] = strut_d;
		for (c = 0; c < n->cols; c++)
		{
			Node *cell = g_ptr_array_index (n->kids, r * n->cols + c);

			lay_node (l, cell, cs, FALSE);
			colw[c] = MAX (colw[c], cell->w);
			rowh[r] = MAX (rowh[r], cell->h);
			rowd[r] = MAX (rowd[r], cell->d);
		}
	}
	if (n->col_x != NULL)
	{
		g_array_unref (n->col_x);
	}
	n->col_x = g_array_new (FALSE, TRUE, sizeof (gdouble));
	x = n->align_pairs ? 0 : (n->cases_gap ? 0 : P_ARRAYCOLSEP * em * 0.5);
	if (n->align_pairs || n->cases_gap)
	{
		x = 0;
	}
	for (c = 0; c < n->cols; c++)
	{
		g_array_append_val (n->col_x, x);
		x += colw[c];
		if (c + 1 < n->cols)
		{
			/* aligned: rl pairs touch, pairs separated by 2em */
			x += n->align_pairs ? (c % 2 == 1 ? 2.0 * em : 0) : colsep;
		}
	}
	n->w = x + (n->align_pairs || n->cases_gap ? 0 : P_ARRAYCOLSEP * em * 0.5);
	for (r = 0; r < n->rows; r++)
	{
		total_h += rowh[r] + rowd[r] + (r + 1 < n->rows ? rowsep : 0);
	}
	/* centre on the axis */
	y = -(total_h / 2 + axis);
	for (r = 0; r < n->rows; r++)
	{
		gdouble base = y + rowh[r];

		for (c = 0; c < n->cols; c++)
		{
			Node *cell = g_ptr_array_index (n->kids, r * n->cols + c);
			gdouble cx = g_array_index (n->col_x, gdouble, c);
			gchar a = n->colalign != NULL ? n->colalign[c] : 'c';

			if (a == 'r')
			{
				cell->ox = cx + colw[c] - cell->w;
			}
			else if (a == 'c')
			{
				cell->ox = cx + (colw[c] - cell->w) / 2;
			}
			else
			{
				cell->ox = cx;
			}
			/* aligned: the relation after & is spaced as in a list */
			if (n->align_pairs && c % 2 == 1 && cell->type == N_LIST && cell->kids->len > 0)
			{
				Node *first = g_ptr_array_index (cell->kids, 0);

				if (first->cls == C_REL || first->cls == C_BIN)
				{
					cell->ox += 0;
				}
			}
			cell->oy = base;
		}
		y = base + rowd[r] + rowsep;
	}
	n->h = total_h / 2 + axis;
	n->d = total_h / 2 - axis;
	g_free (colw);
	g_free (rowh);
	g_free (rowd);
}

static void
lay_stack (Lay      *l,
           Node     *n,
           MStyle    style,
           gboolean  cramped)
{
	gdouble em = l->base * style_scale (style);
	MStyle ss = sup_style (style);
	gdouble w;
	gdouble gap = 0.1 * em;

	lay_node (l, n->a, style, cramped);
	if (n->b != NULL)
	{
		lay_node (l, n->b, ss, FALSE);
	}
	if (n->c != NULL)
	{
		lay_node (l, n->c, ss, TRUE);
	}
	w = n->a->w;
	if (n->b != NULL)
	{
		w = MAX (w, n->b->w + (n->num == 1 ? 0.6 * em : 0));
	}
	if (n->c != NULL)
	{
		w = MAX (w, n->c->w + (n->num == 1 ? 0.6 * em : 0));
	}
	if (n->num == 1)
	{
		/* stretch the arrow */
		n->a->w = w;
	}
	n->a->ox = (w - n->a->w) / 2;
	n->a->oy = 0;
	n->w = w;
	n->h = n->a->h;
	n->d = n->a->d;
	if (n->b != NULL)
	{
		n->b->ox = (w - n->b->w) / 2;
		n->b->oy = -(n->a->h + gap + n->b->d);
		n->h = -n->b->oy + n->b->h;
	}
	if (n->c != NULL)
	{
		n->c->ox = (w - n->c->w) / 2;
		n->c->oy = n->a->d + gap + n->c->h;
		n->d = n->c->oy + n->c->d;
	}
}

static void
lay_node (Lay      *l,
          Node     *n,
          MStyle    style,
          gboolean  cramped)
{
	gdouble em = l->base * style_scale (style);

	if (n == NULL)
	{
		return;
	}
	n->style = style;
	n->size = em;
	n->ox = 0;
	n->oy = 0;
	switch (n->type)
	{
		case N_LIST:
			lay_list (l, n, style, cramped);
			break;
		case N_SYM:
			if (n->middle)
			{
				/* a \middle outside \left…\right */
				gchar *g = g_strdup (n->text);
				lay_delim (l, n, g, 1.2 * em, style);
				g_free (g);
			}
			else
			{
				lay_sym (l, n, style);
			}
			break;
		case N_ERROR:
			measure_text (l, n, F_TT, em * 0.9);
			break;
		case N_FRAC:
			lay_frac (l, n, style, cramped);
			break;
		case N_SQRT:
			lay_sqrt (l, n, style);
			break;
		case N_SCRIPTS:
			lay_scripts (l, n, style, cramped);
			break;
		case N_DELIMS:
			lay_delims (l, n, style, cramped);
			break;
		case N_BIGDELIM:
		{
			gchar *g = g_strdup (n->text);
			lay_delim (l, n, g, n->num * em, style);
			g_free (g);
			break;
		}
		case N_ACCENT:
			lay_accent (l, n, style, cramped);
			break;
		case N_ARRAY:
			lay_array (l, n, style);
			break;
		case N_SPACE:
			n->w = n->num * em;
			n->h = 0;
			n->d = 0;
			break;
		case N_RULE:
			n->w = n->num * em;
			n->h = n->rule_t * em;
			n->d = 0;
			break;
		case N_COLOR:
		case N_BOX:
		case N_NOT:
			lay_node (l, n->a, style, cramped);
			n->a->ox = n->type == N_BOX ? 0.3 * em : (n->type == N_COLOR && n->num == 1 ? 0.2 * em : 0);
			n->a->oy = 0;
			n->w = n->a->w + 2 * n->a->ox;
			n->h = n->a->h + (n->type == N_BOX ? 0.3 * em : n->num == 1 ? 0.15 * em : 0);
			n->d = n->a->d + (n->type == N_BOX ? 0.3 * em : n->num == 1 ? 0.15 * em : 0);
			n->ic = n->a->ic;
			break;
		case N_PHANTOM:
			lay_node (l, n->a, style, cramped);
			n->w = n->num == 2 ? 0 : n->a->w;
			n->h = n->num == 3 ? 0 : n->a->h;
			n->d = n->num == 3 ? 0 : n->a->d;
			break;
		case N_STYLE:
			lay_node (l, n->a, (MStyle) CLAMP ((gint) n->num, (gint) S_D, (gint) S_SS), cramped);
			n->w = n->a->w;
			n->h = n->a->h;
			n->d = n->a->d;
			break;
		case N_STACK:
			lay_stack (l, n, style, cramped);
			break;
		default:
			n->w = 0;
			n->h = 0;
			n->d = 0;
			break;
	}
}

static gboolean
family_present (PangoContext *ctx,
                const gchar  *family)
{
	PangoFontMap *map = pango_context_get_font_map (ctx);
	PangoFontFamily **fams = NULL;
	gint n = 0;
	gint i;
	gboolean found = FALSE;

	if (map == NULL)
	{
		return FALSE;
	}
	pango_font_map_list_families (map, &fams, &n);
	for (i = 0; i < n && !found; i++)
	{
		found = g_ascii_strcasecmp (pango_font_family_get_name (fams[i]), family) == 0;
	}
	g_free (fams);
	return found;
}

/* The answer is kept on the font map (fonts are registered at startup,
 * before the first map is made): listing the families for every formula
 * would cost an allocation of all family pointers each time. */
gboolean
obs_math_fonts_available (PangoContext *context)
{
	PangoFontMap *map = pango_context_get_font_map (context);
	gpointer cached;
	gboolean found;

	if (map == NULL)
	{
		return FALSE;
	}
	cached = g_object_get_data (G_OBJECT (map), "obs-math-fonts");
	if (cached != NULL)
	{
		return GPOINTER_TO_INT (cached) == 2;
	}
	found = family_present (context, "KaTeX_Main") && family_present (context, "KaTeX_Math");
	g_object_set_data (G_OBJECT (map), "obs-math-fonts", GINT_TO_POINTER (found ? 2 : 1));
	return found;
}

void
obs_math_layout (ObsMath      *math,
                 PangoContext *context,
                 gdouble       size_px)
{
	Lay l = { 0 };
	guint i;

	g_return_if_fail (math != NULL);
	g_return_if_fail (PANGO_IS_CONTEXT (context));

	l.ctx = context;
	l.base = MAX (size_px, 4.0) * MATH_SCALE;
	l.have_fonts = obs_math_fonts_available (context);
	for (i = 0; i < N_FONTS; i++)
	{
		gchar *fam = l.have_fonts ? g_strdup (font_table[i].family)
		                          : g_strconcat (font_table[i].family, FALLBACK_FAMILIES, NULL);

		l.fd[i] = pango_font_description_new ();
		pango_font_description_set_family (l.fd[i], fam);
		pango_font_description_set_style (l.fd[i], font_table[i].style);
		pango_font_description_set_weight (l.fd[i], font_table[i].weight);
		g_free (fam);
	}
	lay_node (&l, math->root, math->display ? S_D : S_T, FALSE);
	math->width = math->root->w;
	math->ascent = math->root->h;
	math->descent = math->root->d;
	for (i = 0; i < N_FONTS; i++)
	{
		pango_font_description_free (l.fd[i]);
	}
}

void
obs_math_get_extents (const ObsMath *math,
                      gdouble       *width,
                      gdouble       *ascent,
                      gdouble       *descent)
{
	g_return_if_fail (math != NULL);

	/* a formula of negative spaces only (\\!) would have a negative width;
	 * the room reserved in the text is never negative */
	if (width != NULL)
	{
		*width = isfinite (math->width) ? MAX (math->width, 0.0) : 0.0;
	}
	if (ascent != NULL)
	{
		*ascent = isfinite (math->ascent) ? math->ascent : 0.0;
	}
	if (descent != NULL)
	{
		*descent = isfinite (math->descent) ? math->descent : 0.0;
	}
}

/* ------------------------------------------------------------- render --- */

static void
set_color (cairo_t            *cr,
           const ObsMathColor *c)
{
	cairo_set_source_rgba (cr, c->r, c->g, c->b, c->a);
}

static void
draw_layout (cairo_t      *cr,
             Node         *n,
             gdouble       x,
             gdouble       y)
{
	if (n->layout == NULL)
	{
		return;
	}
	cairo_move_to (cr, x, y - n->baseline);
	pango_cairo_show_layout (cr, n->layout);
}

/* a delimiter taller than the largest glyph, from y0 (top) to y1 */
static void
draw_stretched (cairo_t     *cr,
                const gchar *g,
                gdouble      x,
                gdouble      y0,
                gdouble      y1,
                gdouble      w,
                gdouble      em)
{
	gdouble t = 0.06 * em;
	gdouble mid = (y0 + y1) / 2;
	gdouble cx = x + w / 2;

	cairo_save (cr);
	cairo_set_line_width (cr, t);
	cairo_set_line_cap (cr, CAIRO_LINE_CAP_ROUND);
	cairo_set_line_join (cr, CAIRO_LINE_JOIN_ROUND);
	if (strcmp (g, "(") == 0 || strcmp (g, ")") == 0)
	{
		gdouble dir = g[0] == '(' ? 1 : -1;
		gdouble xo = g[0] == '(' ? x + w * 0.85 : x + w * 0.15;
		gdouble xi = xo - dir * w * 0.65;

		cairo_move_to (cr, xo, y0);
		cairo_curve_to (cr, xi, y0 + (y1 - y0) * 0.2, xi, y1 - (y1 - y0) * 0.2, xo, y1);
		cairo_stroke (cr);
	}
	else if (strcmp (g, "[") == 0 || strcmp (g, "]") == 0 || strcmp (g, "⌊") == 0 || strcmp (g, "⌋") == 0 ||
	         strcmp (g, "⌈") == 0 || strcmp (g, "⌉") == 0)
	{
		gboolean left = strcmp (g, "[") == 0 || strcmp (g, "⌊") == 0 || strcmp (g, "⌈") == 0;
		gboolean top = strcmp (g, "[") == 0 || strcmp (g, "]") == 0 || strcmp (g, "⌈") == 0 || strcmp (g, "⌉") == 0;
		gboolean bot = strcmp (g, "[") == 0 || strcmp (g, "]") == 0 || strcmp (g, "⌊") == 0 || strcmp (g, "⌋") == 0;
		gdouble xv = left ? x + w * 0.35 : x + w * 0.65;
		gdouble xe = left ? x + w * 0.85 : x + w * 0.15;

		if (top)
		{
			cairo_move_to (cr, xe, y0);
			cairo_line_to (cr, xv, y0);
		}
		else
		{
			cairo_move_to (cr, xv, y0);
		}
		cairo_line_to (cr, xv, y1);
		if (bot)
		{
			cairo_line_to (cr, xe, y1);
		}
		cairo_stroke (cr);
	}
	else if (strcmp (g, "{") == 0 || strcmp (g, "}") == 0)
	{
		gdouble dir = g[0] == '{' ? 1 : -1;
		gdouble xo = g[0] == '{' ? x + w * 0.8 : x + w * 0.2;
		gdouble xm = xo - dir * w * 0.35;
		gdouble xt = xo - dir * w * 0.7;

		cairo_move_to (cr, xo, y0);
		cairo_curve_to (cr, xm, y0, xm, y0 + 0.05 * (y1 - y0), xm, y0 + 0.15 * (y1 - y0));
		cairo_line_to (cr, xm, mid - 0.1 * (y1 - y0));
		cairo_curve_to (cr, xm, mid - 0.02 * (y1 - y0), xt + dir * w * 0.1, mid, xt, mid);
		cairo_curve_to (cr, xt + dir * w * 0.1, mid, xm, mid + 0.02 * (y1 - y0), xm, mid + 0.1 * (y1 - y0));
		cairo_line_to (cr, xm, y1 - 0.15 * (y1 - y0));
		cairo_curve_to (cr, xm, y1 - 0.05 * (y1 - y0), xm, y1, xo, y1);
		cairo_stroke (cr);
	}
	else if (strcmp (g, "⟨") == 0 || strcmp (g, "⟩") == 0)
	{
		gdouble xo = g[0] == '\xe2' && strcmp (g, "⟨") == 0 ? x + w * 0.8 : x + w * 0.2;
		gdouble xi = strcmp (g, "⟨") == 0 ? x + w * 0.2 : x + w * 0.8;

		cairo_move_to (cr, xo, y0);
		cairo_line_to (cr, xi, mid);
		cairo_line_to (cr, xo, y1);
		cairo_stroke (cr);
	}
	else if (strcmp (g, "‖") == 0 || strcmp (g, "∥") == 0)
	{
		cairo_move_to (cr, cx - 0.1 * em, y0);
		cairo_line_to (cr, cx - 0.1 * em, y1);
		cairo_move_to (cr, cx + 0.1 * em, y0);
		cairo_line_to (cr, cx + 0.1 * em, y1);
		cairo_stroke (cr);
	}
	else if (strcmp (g, "/") == 0)
	{
		cairo_move_to (cr, x + w, y0);
		cairo_line_to (cr, x, y1);
		cairo_stroke (cr);
	}
	else
	{
		/* | and anything else: a vertical bar */
		cairo_move_to (cr, cx, y0);
		cairo_line_to (cr, cx, y1);
		cairo_stroke (cr);
	}
	cairo_restore (cr);
}

static void
draw_brace_h (cairo_t  *cr,
              gdouble   x0,
              gdouble   x1,
              gdouble   y,
              gdouble   hgt,
              gboolean  up,
              gdouble   t)
{
	gdouble dir = up ? 1 : -1;        /* the point goes away from the body */
	gdouble mid = (x0 + x1) / 2;
	gdouble yt = y;                   /* tips */
	gdouble ym = y - dir * hgt * 0.5;
	gdouble yp = y - dir * hgt;       /* point */

	cairo_save (cr);
	cairo_set_line_width (cr, t * 1.5);
	cairo_set_line_cap (cr, CAIRO_LINE_CAP_ROUND);
	cairo_move_to (cr, x0, yt);
	cairo_curve_to (cr, x0, ym, x0 + hgt * 0.3, ym, x0 + hgt * 0.6, ym);
	cairo_line_to (cr, mid - hgt * 0.6, ym);
	cairo_curve_to (cr, mid - hgt * 0.3, ym, mid, ym, mid, yp);
	cairo_curve_to (cr, mid, ym, mid + hgt * 0.3, ym, mid + hgt * 0.6, ym);
	cairo_line_to (cr, x1 - hgt * 0.6, ym);
	cairo_curve_to (cr, x1 - hgt * 0.3, ym, x1, ym, x1, yt);
	cairo_stroke (cr);
	cairo_restore (cr);
}

static void
draw_arrow_h (cairo_t     *cr,
              const gchar *kind,
              gdouble      x0,
              gdouble      x1,
              gdouble      y,
              gdouble      em)
{
	gdouble t = 0.045 * em;
	gdouble hs = 0.18 * em;
	gboolean right = strstr (kind, "right") != NULL;
	gboolean left = strstr (kind, "left") != NULL;

	cairo_save (cr);
	cairo_set_line_width (cr, t);
	cairo_set_line_cap (cr, CAIRO_LINE_CAP_ROUND);
	cairo_set_line_join (cr, CAIRO_LINE_JOIN_ROUND);
	cairo_move_to (cr, x0, y);
	cairo_line_to (cr, x1, y);
	cairo_stroke (cr);
	if (right)
	{
		cairo_move_to (cr, x1 - hs, y - hs * 0.7);
		cairo_line_to (cr, x1, y);
		cairo_line_to (cr, x1 - hs, y + hs * 0.7);
		cairo_stroke (cr);
	}
	if (left)
	{
		cairo_move_to (cr, x0 + hs, y - hs * 0.7);
		cairo_line_to (cr, x0, y);
		cairo_line_to (cr, x0 + hs, y + hs * 0.7);
		cairo_stroke (cr);
	}
	cairo_restore (cr);
}

static void render_node (cairo_t *cr, Node *n, gdouble x, gdouble y, const ObsMathColor *fg);

static void
render_delim_node (cairo_t            *cr,
                   Node               *d,
                   gdouble             x,
                   gdouble             y,
                   const ObsMathColor *fg)
{
	if (d == NULL || d->text == NULL || d->text[0] == '\0')
	{
		return;
	}
	set_color (cr, fg);
	if (d->stretch)
	{
		draw_stretched (cr, d->text, x, y - d->h, y + d->d, d->w, d->size);
	}
	else
	{
		draw_layout (cr, d, x, y + d->rule_y);
	}
}

static void
render_node (cairo_t            *cr,
             Node               *n,
             gdouble             x,
             gdouble             y,
             const ObsMathColor *fg)
{
	guint i;

	if (n == NULL)
	{
		return;
	}
	x += n->ox;
	y += n->oy;
	switch (n->type)
	{
		case N_LIST:
			for (i = 0; i < n->kids->len; i++)
			{
				render_node (cr, g_ptr_array_index (n->kids, i), x, y, fg);
			}
			break;
		case N_SYM:
			set_color (cr, fg);
			if (n->stretch && n->layout == NULL)
			{
				draw_stretched (cr, n->text, x, y - n->h, y + n->d, n->w, n->size);
			}
			else
			{
				draw_layout (cr, n, x, y + n->rule_y);
			}
			break;
		case N_ERROR:
		{
			ObsMathColor red = { 0.8, 0.1, 0.1, 1.0 };

			if (fg->r + fg->g + fg->b > 1.5)
			{
				red.r = 1.0;
				red.g = 0.42;
				red.b = 0.42;
			}
			set_color (cr, &red);
			draw_layout (cr, n, x, y);
			break;
		}
		case N_FRAC:
			render_node (cr, n->a, x, y, fg);
			render_node (cr, n->b, x, y, fg);
			if (n->rule_t > 0)
			{
				set_color (cr, fg);
				cairo_rectangle (cr, x + 0.0, y + n->rule_y - n->rule_t / 2, n->w, n->rule_t);
				cairo_fill (cr);
			}
			break;
		case N_SQRT:
		{
			gdouble em = n->size;
			gdouble sx = x + n->ink_x;
			gdouble top = y + n->rule_y;
			gdouble bot = y + n->d;
			gdouble sw = n->aux_w;
			gdouble t = n->rule_t;

			render_node (cr, n->a, x, y, fg);
			if (n->b != NULL)
			{
				render_node (cr, n->b, x, y, fg);
			}
			set_color (cr, fg);
			cairo_save (cr);
			cairo_set_line_join (cr, CAIRO_LINE_JOIN_MITER);
			cairo_set_line_cap (cr, CAIRO_LINE_CAP_BUTT);
			/* the tick, the thick down stroke, the thin up stroke, the bar */
			cairo_set_line_width (cr, t * 1.1);
			cairo_move_to (cr, sx + sw * 0.05, bot - (bot - top) * 0.42);
			cairo_line_to (cr, sx + sw * 0.22, bot - (bot - top) * 0.5);
			cairo_stroke (cr);
			cairo_set_line_width (cr, t * 2.2);
			cairo_move_to (cr, sx + sw * 0.22, bot - (bot - top) * 0.5);
			cairo_line_to (cr, sx + sw * 0.48, bot - t);
			cairo_stroke (cr);
			cairo_set_line_width (cr, t);
			cairo_move_to (cr, sx + sw * 0.48, bot - t * 0.5);
			cairo_line_to (cr, x + n->a->ox - 0.02 * em, top + t / 2);
			cairo_line_to (cr, x + n->w, top + t / 2);
			cairo_stroke (cr);
			cairo_restore (cr);
			break;
		}
		case N_SCRIPTS:
			render_node (cr, n->a, x, y, fg);
			render_node (cr, n->b, x, y, fg);
			render_node (cr, n->c, x, y, fg);
			break;
		case N_DELIMS:
			render_delim_node (cr, n->b, x + (n->b != NULL ? n->b->ox : 0), y, fg);
			render_node (cr, n->a, x, y, fg);
			render_delim_node (cr, n->c, x + (n->c != NULL ? n->c->ox : 0), y, fg);
			break;
		case N_BIGDELIM:
			render_delim_node (cr, n, x, y, fg);
			break;
		case N_ACCENT:
		{
			gdouble em = n->size;

			if (n->limits != 2)
			{
				render_node (cr, n->a, x, y, fg);
			}
			set_color (cr, fg);
			if (n->text != NULL && n->layout != NULL)
			{
				cairo_move_to (cr, x + n->ink_x, y + n->rule_y - n->baseline);
				pango_cairo_show_layout (cr, n->layout);
			}
			else if (n->text2 != NULL)
			{
				const gchar *k = n->text2;
				gdouble yl = y + n->rule_y;
				gboolean below = n->limits == 1;

				if (n->limits == 2)
				{
					draw_arrow_h (cr, k, x + 0.05 * em, x + n->w - 0.05 * em, yl, em);
				}
				else if (strcmp (k, "overline") == 0 || strcmp (k, "underline") == 0)
				{
					cairo_rectangle (cr, x, below ? yl : yl - n->rule_t, n->w, n->rule_t);
					cairo_fill (cr);
				}
				else if (strstr (k, "arrow") != NULL || strcmp (k, "vec") == 0)
				{
					gdouble ya = below ? yl + 0.2 * em : yl - 0.2 * em;
					gdouble x0 = strcmp (k, "vec") == 0 ? x + n->w * 0.15 : x;
					gdouble x1 = strcmp (k, "vec") == 0 ? x + n->w * 0.85 + 0.05 * em : x + n->w;

					draw_arrow_h (cr, strcmp (k, "vec") == 0 ? "rightarrow" : k, x0, x1, ya, em * (strcmp (k, "vec") == 0 ? 0.8 : 1.0));
				}
				else if (g_str_has_suffix (k, "brace"))
				{
					draw_brace_h (cr, x, x + n->w, yl, 0.4 * em, !below, n->rule_t);
				}
				else if (strcmp (k, "widehat") == 0)
				{
					cairo_save (cr);
					cairo_set_line_width (cr, n->rule_t * 1.2);
					cairo_move_to (cr, x, yl);
					cairo_line_to (cr, x + n->w / 2, yl - 0.28 * em);
					cairo_line_to (cr, x + n->w, yl);
					cairo_stroke (cr);
					cairo_restore (cr);
				}
				else if (strcmp (k, "widetilde") == 0)
				{
					gdouble yy = below ? yl + 0.15 * em : yl - 0.12 * em;

					cairo_save (cr);
					cairo_set_line_width (cr, n->rule_t * 1.2);
					cairo_move_to (cr, x, yy + 0.05 * em);
					cairo_curve_to (cr, x + n->w * 0.3, yy - 0.2 * em, x + n->w * 0.7, yy + 0.2 * em, x + n->w, yy - 0.05 * em);
					cairo_stroke (cr);
					cairo_restore (cr);
				}
			}
			break;
		}
		case N_ARRAY:
			for (i = 0; i < n->kids->len; i++)
			{
				render_node (cr, g_ptr_array_index (n->kids, i), x, y, fg);
			}
			break;
		case N_RULE:
			set_color (cr, fg);
			cairo_rectangle (cr, x, y - n->h, n->w, n->h);
			cairo_fill (cr);
			break;
		case N_COLOR:
			if (n->has_color && n->num == 1)
			{
				set_color (cr, &n->color);
				cairo_rectangle (cr, x, y - n->h, n->w, n->h + n->d);
				cairo_fill (cr);
				render_node (cr, n->a, x, y, fg);
			}
			else
			{
				render_node (cr, n->a, x, y, n->has_color ? &n->color : fg);
			}
			break;
		case N_BOX:
		{
			gdouble em = n->size;

			render_node (cr, n->a, x, y, fg);
			set_color (cr, fg);
			cairo_save (cr);
			cairo_set_line_width (cr, 0.04 * em);
			cairo_rectangle (cr, x + 0.02 * em, y - n->h + 0.02 * em, n->w - 0.04 * em, n->h + n->d - 0.04 * em);
			cairo_stroke (cr);
			cairo_restore (cr);
			break;
		}
		case N_NOT:
			render_node (cr, n->a, x, y, fg);
			set_color (cr, fg);
			cairo_save (cr);
			cairo_set_line_width (cr, 0.05 * n->size);
			cairo_move_to (cr, x + n->w * 0.75, y - n->h - 0.05 * n->size);
			cairo_line_to (cr, x + n->w * 0.25, y + n->d + 0.05 * n->size);
			cairo_stroke (cr);
			cairo_restore (cr);
			break;
		case N_STYLE:
			render_node (cr, n->a, x, y, fg);
			break;
		case N_STACK:
			render_node (cr, n->a, x, y, fg);
			render_node (cr, n->b, x, y, fg);
			render_node (cr, n->c, x, y, fg);
			break;
		case N_PHANTOM:
		case N_SPACE:
		default:
			break;
	}
}

void
obs_math_render (const ObsMath      *math,
                 cairo_t            *cr,
                 gdouble             x,
                 gdouble             baseline,
                 const ObsMathColor *foreground)
{
	ObsMathColor black = { 0, 0, 0, 1 };

	g_return_if_fail (math != NULL);
	g_return_if_fail (cr != NULL);

	cairo_save (cr);
	render_node (cr, math->root, x, baseline, foreground != NULL ? foreground : &black);
	cairo_restore (cr);
}

const gchar *
obs_math_get_error (const ObsMath *math)
{
	g_return_val_if_fail (math != NULL, NULL);
	return math->error;
}

guint
obs_math_get_n_nodes (const ObsMath *math)
{
	g_return_val_if_fail (math != NULL, 0);
	return math->nodes->len;
}

static void
free_delim_children (Node *n)
{
	/* N_DELIMS' b and c are allocated by the layout, not in the pool */
	if (n->type == N_DELIMS)
	{
		if (n->b != NULL)
		{
			g_free (n->b->text);
			g_clear_object (&n->b->layout);
			g_free (n->b);
			n->b = NULL;
		}
		if (n->c != NULL)
		{
			g_free (n->c->text);
			g_clear_object (&n->c->layout);
			g_free (n->c);
			n->c = NULL;
		}
	}
}

void
obs_math_free (ObsMath *math)
{
	guint i;

	if (math == NULL)
	{
		return;
	}
	for (i = 0; i < math->nodes->len; i++)
	{
		free_delim_children (g_ptr_array_index (math->nodes, i));
	}
	g_ptr_array_unref (math->nodes);
	g_free (math->error);
	g_free (math->source);
	g_free (math);
}
