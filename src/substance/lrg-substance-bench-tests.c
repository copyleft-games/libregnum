/* lrg-substance-bench-tests.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The tests of the engine: pull, press, bend, drop, strike, shoot, soak, scratch.
 * (heat and age are in lrg-substance-bench-time.c.)
 *
 * Each sets up a small case for the module that does the same in a level and asks it;
 * what is here is the case, the picture and the words.  When a number looks wrong the
 * place to look is the module: lrg-section.c for pulling and bending, lrg-failure*.c for
 * blows and bullets, lrg-touch.c for bouncing and scratching, lrg-sounding-plate.c for
 * the sound, lrg-condition*.c for water.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-condition.h"
#include "lrg-failure.h"
#include "lrg-make-private.h"
#include "lrg-section.h"
#include "lrg-sounding-plate.h"
#include "lrg-stuff.h"
#include "lrg-substance-bench-private.h"
#include "lrg-substance-library.h"
#include "lrg-substance-private.h"
#include "lrg-touch.h"
#include "../physics/lrg-dynamics.h"

#define G         (9.80665)
#define KEEP      (0.05)        /* m of a pulled piece that is seen */
#define N_FRAMES  (60u)
#define BALL      (0.025)       /* m, radius of the ball that falls beside a plate */

/* ==========================================================================
 * What they share
 * ========================================================================== */

static gdouble
ask (LrgSubstance *s,
     const gchar  *name)
{
	return lrg_substance_ask (s, name, NAN, NAN, NAN);
}

static gdouble
say_number (LrgSubstanceBench *bench,
            LrgSubstanceTest  *test,
            const gchar       *option)
{
	if (strcmp (option, "temperature") == 0)
		return _lrg_substance_bench_get_warmth (bench, lrg_substance_test_get_kind (test), lrg_substance_test_get_substance (test), NULL);
	return lrg_substance_bench_get_number (bench, lrg_substance_test_get_kind (test), option);
}

/* the laws a section goes by: those nearest to life, or those of a game that has the part
 * "bending" off */
static LrgSectionLaws
laws_of (LrgSubstanceBench *bench,
         LrgSubstanceTest  *test)
{
	g_autofree gchar *word = lrg_substance_bench_get_word (bench, lrg_substance_test_get_kind (test), "laws");

	return g_strcmp0 (word, "simple") == 0 ? LRG_SECTION_LAWS_SIMPLE : LRG_SECTION_LAWS_REAL;
}

/* the material as warm and wet as the bench has it */
static LrgStuff *
stuff_of (LrgSubstanceBench *bench,
          LrgSubstanceTest  *test,
          LrgSubstance      *s)
{
	LrgStuff *stuff = lrg_stuff_new_asking (lrg_substance_ask, g_object_ref (s), g_object_unref);

	lrg_stuff_set_state (stuff, say_number (bench, test, "temperature"), say_number (bench, test, "wetness"), 0.0);
	return stuff;
}

static LrgLayers *
layers_of (LrgSubstance *s)
{
	LrgLayers *layers = lrg_layers_new ();

	/* without a thickness it is solid */
	lrg_layers_add_asking (layers, lrg_substance_get_name (s), 0.0, 1.0, lrg_substance_ask, g_object_ref (s), g_object_unref);
	return layers;
}

static gboolean
needs (LrgSubstance  *s,
       const gchar   *property,
       GError       **error)
{
	if (isfinite (ask (s, property)))
		return TRUE;
	g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s: nobody knows its %s", lrg_substance_get_title (s), property);
	return FALSE;
}

static void
say (LrgSubstanceTest *test,
     gboolean          held,
     const gchar      *format,
     ...) G_GNUC_PRINTF (3, 4);

static void
say (LrgSubstanceTest *test,
     gboolean          held,
     const gchar      *format,
     ...)
{
	va_list           args;
	g_autofree gchar *text = NULL;

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	lrg_substance_test_set_sentence (test, text, held);
}

static void
draw_box (LrgSubstanceTest *test,
          LrgSubstanceRole  role,
          gdouble           x0,
          gdouble           y0,
          gdouble           x1,
          gdouble           y1,
          gdouble           level)
{
	const LrgSubstancePoint p[4] = { { x0, y0 }, { x1, y0 }, { x1, y1 }, { x0, y1 } };

	lrg_substance_test_add_shape (test, role, LRG_SUBSTANCE_FORM_AREA, p, 4, 0.0, level);
}

static void
draw_line (LrgSubstanceTest *test,
           LrgSubstanceRole  role,
           LrgSubstanceForm  form,
           gdouble           x0,
           gdouble           y0,
           gdouble           x1,
           gdouble           y1,
           gdouble           size)
{
	const LrgSubstancePoint p[2] = { { x0, y0 }, { x1, y1 } };

	lrg_substance_test_add_shape (test, role, form, p, 2, size, 1.0);
}

static void
draw_ball (LrgSubstanceTest *test,
           LrgSubstanceRole  role,
           gdouble           x,
           gdouble           y,
           gdouble           radius,
           gdouble           level)
{
	const LrgSubstancePoint p = { x, y };

	lrg_substance_test_add_shape (test, role, LRG_SUBSTANCE_FORM_BALL, &p, 1, radius, level);
}

static void
common_options (const gchar *kind,
                gboolean     thickness)
{
	if (thickness)
		lrg_substance_test_register_option (kind, "thickness", "m", 0.01, 1e-4, 1.0, "how thick the piece is");
	lrg_substance_test_register_option (kind, "temperature", "K", 293.15, 20.0, 3000.0, "how warm it is");
	lrg_substance_test_register_option (kind, "wetness", "1", 0.0, 0.0, 10.0, "kg of water in it by kg of dry material");
}

static void
laws_option (const gchar *kind)
{
	lrg_substance_test_register_word (kind, "laws", "real", "real simple", "real: rubber stretches in a curve, wood crumples when pressed; simple: as in a game that has the part \"bending\" off");
}

/* ==========================================================================
 * Pull and press
 * ========================================================================== */

typedef struct
{
	gdouble strain;              /* where it is */
	gdouble force;
	gdouble area;                /* of its section, m2 */
	gdouble first;               /* strain from which on it stays longer, NaN: never */
	gdouble most;                /* largest force */
	gdouble most_at;
	gdouble broke;               /* strain, NaN: never */
	gdouble work;                /* J/m3 until then */
	gboolean springs;            /* let go just before, it is as long as it was */
	guint   n;
} Pulled;

/* Strains a strip further and further, @way 1 or -1, until it breaks. */
static void
pull_strip (LrgSubstanceTest *test,
            const LrgStuff   *stuff,
            gdouble           thickness,
            gdouble           width,
            gint              way,
            gdouble           last,
            LrgSectionLaws    laws,
            Pulled           *out)
{
	const gdouble         stiffness = lrg_stuff_ask (stuff, "stiffness");
	const gdouble         strength = lrg_stuff_ask_or (stuff, way > 0 ? "tensile-strength" : "compressive-strength", 1e6);
	const gdouble         yields = lrg_stuff_ask_or (stuff, "yield-strength", strength);
	g_autoptr(LrgSection) strip = lrg_section_new ();
	g_autoptr(LrgSection) let_go = NULL;
	gdouble               elastic = MIN (yields, strength) / stiffness;
	gdouble               strain = 0.0;
	gdouble               before = 0.0;
	guint                 i;

	memset (out, 0, sizeof *out);
	out->first = out->broke = NAN;
	out->area = thickness * width;
	lrg_section_set_laws (strip, laws);
	lrg_section_add_layer (strip, stuff, thickness, width, 0.0);
	let_go = lrg_section_copy (strip);
	lrg_substance_test_add_point (test, 0, 0.0, 0.0);
	elastic = CLAMP (elastic, 1e-9, 0.5 * last);
	/* fine steps while it is a spring, then wider ones up to where it tears */
	for (i = 1; i <= 260; i++)
	{
		const gdouble next = i <= 100 ? elastic * i * 0.02 : 2.0 * elastic * pow (MAX (last / (2.0 * elastic), 1.0 + 1e-9), (i - 100) / 160.0);
		gdouble       broken = 0.0;
		gdouble       force;
		g_autoptr(LrgSection) before_it = NULL;

		if (next <= strain)
			break;
		before_it = lrg_section_copy (strip);
		force = way * lrg_section_stretch (strip, way * next, &broken);
		if (broken > 0.5)
		{
			/* between two steps: how far it held there */
			gdouble low = strain;
			gdouble high = next;
			guint   k;

			for (k = 0; k < 16; k++)
			{
				g_autoptr(LrgSection) tried = lrg_section_copy (before_it);
				const gdouble         middle = 0.5 * (low + high);

				force = way * lrg_section_stretch (tried, way * middle, &broken);
				if (broken > 0.5)
				{
					high = middle;
					continue;
				}
				low = middle;
				out->force = force;
			}
			if (low > strain)
			{
				out->work += 0.5 * (before + out->force) / out->area * (low - strain);
				out->strain = low;
				out->n++;
				if (out->force >= out->most)
				{
					out->most = out->force;
					out->most_at = low;
				}
				lrg_substance_test_add_point (test, 0, 100.0 * low, out->force / out->area);
			}
			out->broke = high;
			lrg_substance_test_add_point (test, 0, 100.0 * high, 0.0);
			break;
		}
		out->work += 0.5 * (before + force) / out->area * (next - strain);
		/* off the line of the spring by a five-hundredth of a percent */
		if (isnan (out->first) && next - force / (out->area * stiffness) > MAX (2e-5, 0.02 * elastic))
			out->first = strain;
		strain = next;
		before = force;
		out->strain = strain;
		out->force = force;
		out->n++;
		if (force >= out->most)
		{
			out->most = force;
			out->most_at = strain;
		}
		lrg_substance_test_add_point (test, 0, 100.0 * strain, force / out->area);
	}
	/* a second one, stretched nearly as far and let go: what stayed longer pushes now */
	(void) lrg_section_stretch (let_go, way * 0.98 * out->strain, NULL);
	out->springs = fabs (lrg_section_stretch (let_go, 0.0, NULL)) < 0.01 * out->most && lrg_section_get_broken (let_go) <= 0.0;
}

/* The piece between two jaws, as it goes along the curve. */
static void
draw_pulled (LrgSubstanceTest *test,
             const Pulled     *pulled,
             gdouble           poisson,
             gint              way)
{
	const gdouble last = isfinite (pulled->broke) ? pulled->broke : pulled->strain;
	/* a stretch nobody would see is drawn larger */
	const gdouble grow = last < 0.12 ? 0.12 / MAX (last, 1e-12) : 1.0;
	const gdouble half = 0.12 * KEEP * 2.0;
	guint         i;

	for (i = 0; i <= N_FRAMES; i++)
	{
		const gdouble strain = last * i / N_FRAMES;
		const gdouble seen = grow * strain;
		const gdouble longer = MAX (1.0 + way * MIN (seen, way > 0 ? 6.0 : 0.6), 0.2);
		const gdouble high = KEEP * longer;
		const gdouble wide = half * CLAMP (1.0 - way * MIN (poisson, 0.5) * MIN (seen, 1.2), 0.25, 1.9);
		const gdouble jaw = 0.18 * KEEP;
		const gboolean gone = i == N_FRAMES && isfinite (pulled->broke);
		const gdouble load = lrg_substance_test_read_curve (test, 0, 100.0 * MIN (strain, pulled->strain)) * pulled->area / MAX (pulled->most, 1e-12);

		lrg_substance_test_begin_frame (test, 100.0 * strain);
		draw_box (test, LRG_SUBSTANCE_ROLE_BEFORE, -half, 0.0, half, KEEP, 1.0);
		if (gone && way > 0)
		{
			const gdouble gap = 0.05 * KEEP;
			const gdouble middle = 0.52 * high;

			draw_box (test, LRG_SUBSTANCE_ROLE_PIECE, -wide, 0.0, wide, middle - gap, 1.0);
			draw_box (test, LRG_SUBSTANCE_ROLE_PIECE, -wide, middle + gap, wide, high, 1.0);
		}
		else
		{
			draw_box (test, LRG_SUBSTANCE_ROLE_PIECE, -wide, 0.0, wide, high, 1.0);
			if (gone)
			{
				/* pressed things shear off aslant */
				draw_line (test, LRG_SUBSTANCE_ROLE_CRACK, LRG_SUBSTANCE_FORM_LINE, -wide, 0.15 * high, wide, 0.85 * high, 0.02 * KEEP);
				draw_line (test, LRG_SUBSTANCE_ROLE_CRACK, LRG_SUBSTANCE_FORM_LINE, -wide, 0.7 * high, 0.1 * wide, 0.52 * high, 0.015 * KEEP);
			}
		}
		draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, -1.7 * half, -jaw, 1.7 * half, 0.0, 1.0);
		draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, -1.7 * half, high, 1.7 * half, high + jaw, 1.0);
		if (load > 0.02 && isfinite (load) && !gone)
		{
			const gdouble long_way = 0.6 * KEEP * MIN (load, 1.0);

			if (way > 0)
				draw_line (test, LRG_SUBSTANCE_ROLE_FORCE, LRG_SUBSTANCE_FORM_ARROW, 0.0, high + jaw, 0.0, high + jaw + long_way, 0.05 * KEEP);
			else
				draw_line (test, LRG_SUBSTANCE_ROLE_FORCE, LRG_SUBSTANCE_FORM_ARROW, 0.0, high + jaw + long_way, 0.0, high + jaw, 0.05 * KEEP);
		}
	}
	if (grow > 1.5)
	{
		g_autofree gchar *times = _lrg_substance_say (grow, NULL);
		g_autofree gchar *note = g_strdup_printf ("drawn %s times as %s as in life", times, way > 0 ? "long" : "short");

		lrg_substance_test_set_note (test, note);
	}
}

/* what warmth does to a property, when the material says anything of that */
static void
add_warmth (LrgSubstanceTest *test,
            LrgSubstance     *s,
            const gchar      *property,
            const gchar      *title,
            const gchar      *what)
{
	const guint handle = lrg_substance_property_find (property);
	const gdouble hottest = 1373.15;
	guint       curve;
	guint       i;

	if (handle == 0 || !lrg_substance_has_curve (s, handle, LRG_SUBSTANCE_AXIS_TEMPERATURE))
		return;
	curve = lrg_substance_test_add_curve (test, title, "warmth", "K", what, "Pa");
	for (i = 0; i <= 80; i++)
	{
		const gdouble warm = 253.15 + (hottest - 253.15) * i / 80.0;

		lrg_substance_test_add_point (test, curve, warm, lrg_substance_get_along (s, handle, LRG_SUBSTANCE_AXIS_TEMPERATURE, warm));
	}
}

static gboolean
test_pull (LrgSubstanceBench  *bench,
           LrgSubstance       *s,
           LrgSubstanceTest   *test,
           gpointer            user_data,
           GError            **error)
{
	const gint          way = GPOINTER_TO_INT (user_data);
	const gdouble       thickness = say_number (bench, test, "thickness");
	const gdouble       width = say_number (bench, test, "width");
	g_autoptr(LrgStuff) stuff = stuff_of (bench, test, s);
	const gdouble       stiffness = lrg_stuff_ask (stuff, "stiffness");
	const gdouble       tears = lrg_stuff_ask_or (stuff, "strain-at-break", 0.0);
	const gdouble       strength = lrg_stuff_ask_or (stuff, way > 0 ? "tensile-strength" : "compressive-strength", NAN);
	g_autofree gchar   *t_first = NULL;
	g_autofree gchar   *t_most = NULL;
	g_autofree gchar   *t_force = NULL;
	g_autofree gchar   *t_mass = NULL;
	g_autofree gchar   *t_strain = NULL;
	gdouble             last;
	gboolean            springs;
	Pulled              pulled;

	if (!needs (s, "stiffness", error) || !needs (s, way > 0 ? "tensile-strength" : "compressive-strength", error))
		return FALSE;
	if (!(stiffness > 0.0) || !(strength > 0.0))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "%s has no strength any more as warm and wet as this: there is nothing to %s",
		             lrg_substance_get_title (s), way > 0 ? "pull" : "press");
		return FALSE;
	}
	/* a machine presses until half is left */
	last = way > 0 ? MAX (1.3 * tears, 3.0 * strength / stiffness) : MIN (MAX (4.0 * strength / stiffness, 0.5), 0.6);
	if (way > 0 && tears >= 0.1 && laws_of (bench, test) != LRG_SECTION_LAWS_SIMPLE)
		last = 1.3 * tears;
	/* the law of a section knows a thing as far as it stretches, not beyond; and nothing
	 * gets shorter than it is */
	if (way < 0 && tears < 0.5)
		last = MIN (MAX (4.0 * strength / stiffness, tears >= 0.01 ? tears : 0.0), 0.6);
	(void) lrg_substance_test_add_curve (test, way > 0 ? "pull by stretch" : "pressure by squash", way > 0 ? "strain" : "squash", "%", "stress", "Pa");
	pull_strip (test, stuff, thickness, width, way, last, laws_of (bench, test), &pulled);
	springs = pulled.springs && pulled.strain > 0.05;
	if (pulled.n == 0 || !(pulled.most > 0.0))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "%s cannot be %s: its stiffness and strength do not go together",
		             lrg_substance_get_title (s), way > 0 ? "pulled" : "pressed");
		return FALSE;
	}
	lrg_substance_test_add_number (test, "strength", pulled.most / pulled.area, "Pa", way > 0 ? "the most it bears" : "the most it bears when pressed");
	if (!springs && isfinite (pulled.first) && pulled.first < 0.98 * pulled.most_at)
	{
		lrg_substance_test_add_number (test, "gives-at", lrg_substance_test_read_curve (test, 0, 100.0 * pulled.first), "Pa",
		                               way > 0 ? "from here on it stays longer" : "from here on it stays shorter");
		lrg_substance_test_add_mark (test, 0, 100.0 * pulled.first, lrg_substance_test_get_number (test, "gives-at"), "gives for good");
	}
	lrg_substance_test_add_number (test, "force", pulled.most, "N", "that on this piece");
	if (isfinite (pulled.broke))
	{
		lrg_substance_test_add_number (test, "breaks-at", 100.0 * pulled.strain, "%", way > 0 ? "how much longer it was when it tore" : "how much shorter it was when it broke");
		lrg_substance_test_add_mark (test, 0, 100.0 * pulled.strain, pulled.force / pulled.area, way > 0 ? "tears" : "breaks");
	}
	lrg_substance_test_add_number (test, "stiffness", stiffness, "Pa", "how steep the curve begins");
	lrg_substance_test_add_number (test, "work", pulled.work, "J/m3", "what it takes in on the way");

	t_first = _lrg_substance_say (lrg_substance_test_get_number (test, "gives-at"), "Pa");
	t_most = _lrg_substance_say (pulled.most / pulled.area, "Pa");
	t_force = _lrg_substance_say (pulled.most, "N");
	t_mass = _lrg_substance_say (pulled.most / G, "kg");
	t_strain = _lrg_substance_say (100.0 * pulled.strain, NULL);
	if (way > 0 && isfinite (pulled.first) && isfinite (lrg_substance_test_get_number (test, "gives-at")))
		say (test, FALSE, "Stays longer for good from %s on, and tears at %s, %s %% longer than it was. This piece holds %s, a weight of %s.", t_first, t_most, t_strain, t_force,
		     t_mass);
	else if (way > 0 && springs)
		say (test, FALSE, "Springs back from any stretch until it tears at %s, %s %% longer than it was. This piece holds %s, a weight of %s.", t_most, t_strain, t_force, t_mass);
	else if (way > 0)
	{
		const gdouble whole = lrg_stuff_ask_or (stuff, "tensile-strength", 0.0);
		const gboolean flawed = pulled.most / pulled.area < 0.9 * whole;

		say (test, FALSE, "Springs back until it snaps without a warning at %s, %s %% longer than it was%s. This piece holds %s, a weight of %s.", t_most, t_strain,
		     flawed ? "; the scratches in it make it that weak, not the material" : "", t_force, t_mass);
	}
	else if (isfinite (pulled.broke))
		say (test, FALSE, "Crushed at %s, a weight of %s on this piece.", t_most, t_mass);
	else if (springs && pulled.most / pulled.area < 1.05 * strength && strength < 0.5 * stiffness * pulled.strain)
		say (test, TRUE, "Gives way at %s and can be pressed together by %s %%; it comes back.", t_most, t_strain);
	else if (isfinite (lrg_substance_test_get_number (test, "gives-at")))
		say (test, FALSE, "Gives for good from %s on; at %s %% shorter it bears %s and has not come apart.", t_first, t_strain, t_most);
	else
		say (test, TRUE, "Can be pressed together by %s %% with %s, and comes back.", t_strain, t_most);
	draw_pulled (test, &pulled, lrg_stuff_ask_or (stuff, "poisson-ratio", 0.3), way);
	if (way > 0)
	{
		if (tears >= 0.01)
			add_warmth (test, s, "yield-strength", "where it gives, by warmth", "yield strength");
		add_warmth (test, s, "tensile-strength", "strength by warmth", "tensile strength");
		add_warmth (test, s, "stiffness", "stiffness by warmth", "stiffness");
	}
	return TRUE;
}

/* ==========================================================================
 * Bend
 * ========================================================================== */

typedef struct
{
	GArray *path;                /* LrgSubstancePoint: moment, curvature, rising */
	gdouble rigid;               /* N m2 */
	gdouble first;               /* N m at which something gives for good */
	gdouble most;                /* N m */
	gboolean snaps;              /* at its most it is gone at once */
} Bent;

static LrgSection *
new_strip (const LrgStuff *stuff,
           gdouble         thickness,
           gdouble         width,
           LrgSectionLaws  laws)
{
	LrgSection *strip = lrg_section_new ();

	lrg_section_set_laws (strip, laws);
	lrg_section_add_layer (strip, stuff, thickness, width, 0.0);
	return strip;
}

static gboolean
bend_strip (const LrgStuff *stuff,
            gdouble         thickness,
            gdouble         width,
            LrgSectionLaws  laws,
            Bent           *out)
{
	g_autoptr(LrgSection) strip = new_strip (stuff, thickness, width, laws);
	LrgSubstancePoint     at = { 0.0, 0.0 };
	gdouble               bend;
	guint                 i;

	out->path = g_array_new (FALSE, FALSE, sizeof (LrgSubstancePoint));
	out->rigid = lrg_section_get_stiffness (strip);
	out->most = 0.0;
	out->first = 0.0;
	out->snaps = FALSE;
	if (!(out->rigid > 0.0))
		return FALSE;
	(void) lrg_section_get_strength (strip, &out->first);
	if (!(out->first > 0.0) || !isfinite (out->first))
		return FALSE;
	g_array_append_val (out->path, at);
	at.x = 0.999 * out->first;
	at.y = at.x / out->rigid;
	{
		g_autoptr(LrgSection) tried = lrg_section_copy (strip);

		/* what is no straight line, as rubber, is walked along from the beginning */
		if (fabs (lrg_section_bend (tried, at.y, 0.0, NULL) - at.x) > 0.01 * at.x)
		{
			at.y *= 0.02;
			at.x = lrg_section_bend (strip, at.y, 0.0, NULL);
		}
	}
	g_array_append_val (out->path, at);
	out->most = at.x;
	bend = at.y;
	for (i = 0; i < 400 && bend * thickness < 1.5; i++)
	{
		gdouble moment;

		bend *= i < 20 ? 1.01 : 1.05;
		moment = lrg_section_bend (strip, bend, 0.0, NULL);
		if (moment < 0.6 * out->most)
		{
			out->snaps = TRUE;
			break;
		}
		if (moment <= out->most)
			continue;
		at.x = out->most = moment;
		at.y = bend;
		g_array_append_val (out->path, at);
	}
	return TRUE;
}

/* 1/m at a moment on the way up */
static gdouble
bend_at (const Bent *self,
         gdouble     moment)
{
	const LrgSubstancePoint *p = (const LrgSubstancePoint *) (gpointer) self->path->data;

	return moment >= self->most ? p[self->path->len - 1].y : _lrg_substance_points_read (p, self->path->len, MAX (moment, 0.0));
}

/* What the middle of a bar on two supports goes down by with a weight on it: the
 * moment falls evenly to the supports, and what it is bent there adds up.  With
 * @left only what is still there when the weight has gone. */
static gdouble
sag_of (const Bent *self,
        gdouble     span,
        gdouble     moment,
        gdouble     from,
        gboolean    left)
{
	gdouble sum = 0.0;
	guint   i;

	/* seen from a support: m it is below the line at @from, 0 the support, 1 the middle */
	for (i = 0; i < 64; i++)
	{
		const gdouble s = (i + 0.5) / 64.0;
		const gdouble bent = bend_at (self, moment * s) - (left ? moment * s / self->rigid : 0.0);

		sum += bent * (s < from ? s : from) / 64.0;
	}
	return 0.25 * span * span * sum;
}

static void
draw_bent (LrgSubstanceTest *test,
           const Bent       *bent,
           gdouble           span,
           gdouble           thickness,
           gdouble           moment,
           gdouble           sag,
           gdouble           stays,
           gboolean          breaks)
{
	const gdouble grow = sag > 0.0 && sag < 0.09 * span ? MIN (0.09 * span / sag, 1e6) : 1.0;
	const gdouble thick = MAX (thickness, 0.012 * span);
	const gdouble post = 0.05 * span;
	guint         i;
	guint         k;

	for (i = 0; i <= N_FRAMES; i++)
	{
		/* on it goes, stands there, and is lifted off again */
		const gdouble    t = (gdouble) i / N_FRAMES;
		const gdouble    share = t < 0.6 ? t / 0.6 : t < 0.8 ? 1.0 : breaks ? 1.0 : 1.0 - (t - 0.8) / 0.2;
		const gboolean   going = t >= 0.8 && !breaks;
		const gboolean   broken = breaks && t >= 0.6;
		LrgSubstancePoint line[33];
		gdouble          middle = 0.0;

		for (k = 0; k <= 32; k++)
		{
			const gdouble x = k / 32.0;
			const gdouble from = 1.0 - fabs (2.0 * x - 1.0);
			gdouble       down;

			if (broken)
				/* two halves that fall between the supports */
				down = from * span * (0.09 + 0.22 * MIN ((t - 0.6) / 0.25, 1.0));
			else if (going)
				down = grow * (stays > 0.0 ? sag_of (bent, span, moment, from, TRUE) : 0.0) + grow * share * (sag_of (bent, span, moment, from, FALSE) - (stays > 0.0 ? sag_of (bent, span, moment, from, TRUE) : 0.0));
			else
				down = grow * sag_of (bent, span, share * moment, from, FALSE);
			line[k].x = (x - 0.5) * span;
			line[k].y = -down;
			if (k == 16)
				middle = -down;
		}
		lrg_substance_test_begin_frame (test, broken ? sag : (going ? stays + share * (sag - stays) : sag_of (bent, span, share * moment, 1.0, FALSE)));
		draw_line (test, LRG_SUBSTANCE_ROLE_BEFORE, LRG_SUBSTANCE_FORM_LINE, -0.5 * span, 0.0, 0.5 * span, 0.0, 0.004 * span);
		for (k = 0; k < 2; k++)
		{
			const gdouble           x = (k == 0 ? -0.5 : 0.5) * span;
			const LrgSubstancePoint foot[3] = { { x - 0.6 * post, -0.5 * thick - 1.6 * post }, { x + 0.6 * post, -0.5 * thick - 1.6 * post }, { x, -0.5 * thick } };

			lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_OTHER, LRG_SUBSTANCE_FORM_AREA, foot, 3, 0.0, 1.0);
		}
		if (broken)
		{
			/* what only folds up hangs together */
			lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_PIECE, LRG_SUBSTANCE_FORM_LINE, line, bent->snaps ? 16 : 17, thick, 1.0);
			lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_PIECE, LRG_SUBSTANCE_FORM_LINE, line + (bent->snaps ? 17 : 16), bent->snaps ? 16 : 17, thick, 1.0);
		}
		else
			lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_PIECE, LRG_SUBSTANCE_FORM_LINE, line, 33, thick, 1.0);
		{
			const gdouble size = 0.075 * span;
			const gdouble up = going ? 0.35 * span * (1.0 - share) : t < 0.08 ? 0.35 * span * (1.0 - t / 0.08) : 0.0;

			draw_box (test, LRG_SUBSTANCE_ROLE_FORCE, -size, middle + 0.5 * thick + up, size, middle + 0.5 * thick + 1.6 * size + up, 1.0);
		}
	}
	if (grow > 1.5)
	{
		g_autofree gchar *times = _lrg_substance_say (grow, NULL);
		g_autofree gchar *note = g_strdup_printf ("drawn bent %s times as far as in life", times);

		lrg_substance_test_set_note (test, note);
	}
}

static gboolean
test_bend (LrgSubstanceBench  *bench,
           LrgSubstance       *s,
           LrgSubstanceTest   *test,
           gpointer            user_data,
           GError            **error)
{
	const gdouble       thickness = say_number (bench, test, "thickness");
	const gdouble       width = say_number (bench, test, "width");
	const gdouble       span = say_number (bench, test, "span");
	const gdouble       mass = say_number (bench, test, "load");
	const gdouble       moment = mass * G * span / 4.0;
	g_autoptr(LrgStuff) stuff = stuff_of (bench, test, s);
	Bent                bent = { 0 };
	gdouble             sag;
	gdouble             stays = 0.0;
	gdouble             needed;
	gdouble             stress;
	gdouble             work = 0.0;
	const LrgSectionLaws laws = laws_of (bench, test);
	/* the side that gives way first: what is crushed sooner than torn gives above */
	const gboolean      above = lrg_stuff_ask_or (stuff, "compressive-strength", HUGE_VAL) < 0.95 * MIN (lrg_stuff_ask_or (stuff, "tensile-strength", 0.0), lrg_stuff_ask_or (stuff, "yield-strength", HUGE_VAL));
	const gchar        *fibre = above ? "upper" : "lowest";
	gboolean            breaks;
	gboolean            hangs;
	guint               i;
	g_autofree gchar   *t_mass = _lrg_substance_say (mass, "kg");
	g_autofree gchar   *t_sag = NULL;
	g_autofree gchar   *t_stays = NULL;
	g_autofree gchar   *t_needed = NULL;
	g_autofree gchar   *t_stress = NULL;
	g_autofree gchar   *t_most = NULL;

	if (!needs (s, "stiffness", error) || !needs (s, "tensile-strength", error))
		return FALSE;
	if (!bend_strip (stuff, thickness, width, laws, &bent))
	{
		g_clear_pointer (&bent.path, g_array_unref);
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "%s has no strength any more as warm and wet as this: there is nothing to bend",
		             lrg_substance_get_title (s));
		return FALSE;
	}
	(void) lrg_substance_test_add_curve (test, "weight by sag", "sag", "m", "load", "N");
	for (i = 0; i < bent.path->len; i++)
	{
		const LrgSubstancePoint p = g_array_index (bent.path, LrgSubstancePoint, i);

		lrg_substance_test_add_point (test, 0, sag_of (&bent, span, p.x, 1.0, FALSE), 4.0 * p.x / span);
	}
	{
		const LrgSubstancePoint *p;
		guint                    n;

		/* what is under that curve, by the piece between the supports */
		p = lrg_substance_test_get_curve (test, 0, &n);
		for (i = 1; i < n; i++)
			work += 0.5 * (p[i].y + p[i - 1].y) * (p[i].x - p[i - 1].x) / (span * width * thickness);
	}
	breaks = moment > bent.most;
	/* bent as far as that it slips from its supports, and the rule for a bar is no more */
	hangs = sag_of (&bent, span, MIN (moment, bent.most), 1.0, FALSE) > 0.25 * span;
	sag = sag_of (&bent, span, MIN (moment, bent.most), 1.0, FALSE);
	if (moment > bent.first && !breaks)
		stays = sag_of (&bent, span, moment, 1.0, TRUE);
	/* what a bar bears grows with the square of its thickness, a scratch apart */
	needed = thickness * sqrt (moment / bent.first);
	for (i = 0; i < 8 && needed < 5.0; i++)
	{
		g_autoptr(LrgSection) strip = new_strip (stuff, needed, width, laws);
		gdouble               first = 0.0;

		(void) lrg_section_get_strength (strip, &first);
		if (first >= moment)
			break;
		needed *= 1.02;
	}
	/* and it may be too soft: how far it sags goes with the third power */
	if (sag_of (&bent, span, MIN (moment, bent.first), 1.0, FALSE) * MAX (moment / bent.first, 1.0) * pow (thickness / needed, 3.0) > 0.1 * span)
		needed = thickness * cbrt (sag_of (&bent, span, MIN (moment, bent.first), 1.0, FALSE) * MAX (moment / bent.first, 1.0) / (0.1 * span));
	/* the pull in its lowest fibre, as long as it is a spring */
	stress = 6.0 * bent.first / (width * thickness * thickness);
	lrg_substance_test_add_number (test, "sag", breaks || hangs ? NAN : sag, "m", "how far the middle goes down under the weight");
	lrg_substance_test_add_number (test, "stays-bent", breaks || hangs ? NAN : stays, "m", "how far it still hangs without it");
	lrg_substance_test_add_number (test, "holds", 4.0 * bent.most / span / G, "kg", "the weight that breaks or folds it");
	lrg_substance_test_add_number (test, "springs-until", 4.0 * bent.first / span / G, "kg", "the heaviest it comes back from");
	lrg_substance_test_add_number (test, "gives-at", stress, "Pa", above ? "how hard its upper side is pressed then" : "the pull in its lowest fibre then");
	lrg_substance_test_add_number (test, "needs", needed, "m", "thickness that comes back from this weight");
	lrg_substance_test_add_number (test, "work", work, "J/m3", "what it takes in until it breaks, by its size");
	if (bent.most > 1.02 * bent.first)
		lrg_substance_test_add_mark (test, 0, sag_of (&bent, span, bent.first, 1.0, FALSE), 4.0 * bent.first / span, "bends for good");
	lrg_substance_test_add_mark (test, 0, sag_of (&bent, span, bent.most, 1.0, FALSE), 4.0 * bent.most / span, bent.snaps ? "breaks" : "folds");
	if (!breaks && !hangs)
		lrg_substance_test_add_mark (test, 0, sag, mass * G, "this weight");

	t_sag = _lrg_substance_say (sag, "m");
	t_stays = _lrg_substance_say (stays, "m");
	t_needed = _lrg_substance_say (needed, "m");
	t_stress = _lrg_substance_say (stress, "Pa");
	t_most = _lrg_substance_say (4.0 * bent.most / span / G, "kg");
	if (hangs && !(breaks && bent.snaps))
		say (test, FALSE, "Too soft to lie on two supports: under %s it hangs through and slips off. %s would carry it.", t_mass, t_needed);
	else if (breaks)
		say (test, FALSE, "%s under %s: it bears %s, for its %s %s at %s. %s would hold.", bent.snaps ? "Breaks" : "Folds up", t_mass, t_most,
		     above ? "upper side" : "lowest fibre", above ? "is crushed" : bent.snaps ? "tears" : "gives", t_stress, t_needed);
	else if (stays > 0.002 * sag)
		say (test, FALSE, "Bent for good, by %s: its %s %s gives at %s. %s would have held.", t_stays, fibre, above ? "side" : "fibre", t_stress, t_needed);
	else
		say (test, TRUE, "Sags by %s under %s and springs back; it bears %s before it %s.", t_sag, t_mass, t_most, bent.snaps ? "breaks" : "folds up");
	draw_bent (test, &bent, span, thickness, MIN (moment, bent.most), sag, stays, breaks || hangs);
	if (lrg_substance_has_curve (s, lrg_substance_property_find ("tensile-strength"), LRG_SUBSTANCE_AXIS_WETNESS))
	{
		/* the same bar, wetter and wetter; "modulus of rupture" is the stress a spring
		 * would have in its lowest fibre when it breaks */
		const guint curve = lrg_substance_test_add_curve (test, "bending strength by water", "water", "%", "bending strength", "Pa");

		for (i = 0; i <= 6; i++)
		{
			g_autoptr(LrgSection) wet = NULL;

			lrg_stuff_set_state (stuff, say_number (bench, test, "temperature"), 0.04 * i, 0.0);
			wet = new_strip (stuff, thickness, width, laws);
			lrg_substance_test_add_point (test, curve, 4.0 * i, 6.0 * lrg_section_get_strength (wet, NULL) / (width * thickness * thickness));
		}
	}
	g_array_unref (bent.path);
	return TRUE;
}

/* ==========================================================================
 * Drop
 * ========================================================================== */

/* what a mark is called */
static const gchar *
way_words (const LrgFailureMark *mark)
{
	switch (mark->way)
	{
	case LRG_FAILURE_WAY_DENT: return "dented";
	case LRG_FAILURE_WAY_HOLE: return "holed";
	case LRG_FAILURE_WAY_CRACK: return "cracked";
	case LRG_FAILURE_WAY_SHATTER: return "in pieces";
	case LRG_FAILURE_WAY_CRATER: return "chipped";
	case LRG_FAILURE_WAY_SPLINTER: return "splintered";
	case LRG_FAILURE_WAY_TEAR: return "torn";
	case LRG_FAILURE_WAY_BUCKLE: return "buckled";
	case LRG_FAILURE_WAY_MELT: return "molten";
	case LRG_FAILURE_WAY_CHAR: return "charred";
	case LRG_FAILURE_WAY_OTHER: return "damaged";
	case LRG_FAILURE_WAY_NOTHING:
	default: return "whole";
	}
}

static gboolean
is_whole (const LrgFailureMark *mark)
{
	return mark->way == LRG_FAILURE_WAY_NOTHING || (mark->way == LRG_FAILURE_WAY_DENT && mark->dent_depth < 5e-5);
}

static LrgFailurePanel *
new_panel (LrgSubstanceBench *bench,
           LrgSubstanceTest  *test,
           LrgSubstance      *s,
           gdouble            size,
           gdouble            thickness,
           gboolean           held)
{
	LrgFailurePanel *panel = lrg_failure_panel_new (size, size, held);

	(void) lrg_failure_panel_add_layer (panel, lrg_substance_ask, s, thickness, 0.0);
	lrg_failure_panel_set_state (panel, 0, thickness, say_number (bench, test, "temperature"), say_number (bench, test, "wetness"));
	return panel;
}

static gboolean
strike_panel (const LrgFailurePanel *panel,
              const LrgLoad         *load,
              LrgFailureMark        *out)
{
	g_autoptr(GArray) marks = lrg_failure_panel_strike (panel, load);

	if (marks == NULL || marks->len == 0)
		return FALSE;
	*out = g_array_index (marks, LrgFailureMark, 0);
	return TRUE;
}

static gboolean
test_drop (LrgSubstanceBench  *bench,
           LrgSubstance       *s,
           LrgSubstanceTest   *test,
           gpointer            user_data,
           GError            **error)
{
	const gdouble                thickness = say_number (bench, test, "thickness");
	const gdouble                size = say_number (bench, test, "size");
	const gdouble                height = say_number (bench, test, "height");
	const gdouble                spot = MIN (say_number (bench, test, "spot"), size);
	const gdouble                temperature = say_number (bench, test, "temperature");
	const gdouble                density = lrg_substance_get_wet_density (s, say_number (bench, test, "wetness"));
	const gdouble                mass = density * size * size * thickness;
	const gdouble                speed = sqrt (2.0 * G * height);
	const gfloat                 half[3] = { (gfloat) (0.5 * size), (gfloat) (0.5 * thickness), (gfloat) (0.5 * size) };
	const gfloat                 turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const gfloat                 low[3] = { 0.0f, -0.5f, 0.0f };
	const gfloat                 up[3] = { 0.0f, (gfloat) (height + 0.5 * thickness), 0.0f };
	const gfloat                 down[3] = { 0.0f, -(gfloat) G, 0.0f };
	g_autofree gchar            *floor_name = lrg_substance_bench_get_word (bench, "drop", "floor");
	LrgSubstance                *ground = lrg_substance_library_get (lrg_substance_library_get_default (), floor_name, error);
	g_autoptr(LrgPhysicsShape)   plate = NULL;
	g_autoptr(LrgPhysicsShape)   slab = NULL;
	g_autoptr(LrgDynamicsWorld)  world = NULL;
	g_autoptr(LrgLayers)         ours = NULL;
	g_autoptr(LrgLayers)         theirs = NULL;
	g_autoptr(LrgFailurePanel)   panel = NULL;
	g_autoptr(GArray)            heights = NULL;
	LrgFailureMark               mark;
	LrgLoad                      load;
	g_autoptr(LrgPhysicsShape)   ball = NULL;
	g_autoptr(GArray)            of_ball = NULL;
	const gfloat                 beside[3] = { (gfloat) (0.5 * size + 0.2), (gfloat) (height + BALL), 0.0f };
	gdouble                      ball_back = 0.0;
	gdouble                      ball_before = 0.0;   /* m/s down, the fastest there was */
	gdouble                      ball_after = 0.0;    /* m/s up, when it came off */
	gboolean                     ball_rises = FALSE;
	gboolean                     ball_done = FALSE;
	guint                        round = 0;
	gdouble                      landed = -1.0;
	gdouble                      safe = NAN;
	gboolean                     whole;
	gboolean                     falls_apart;
	guint                        body = 0;
	guint                        below = 0;
	guint                        n;
	guint                        i;
	g_autofree gchar            *t_height = _lrg_substance_say (height, "m");
	g_autofree gchar            *t_back = NULL;
	g_autofree gchar            *t_safe = NULL;
	g_autofree gchar            *t_mass = _lrg_substance_say (mass, "kg");
	g_autofree gchar            *t_dent = NULL;

	if (ground == NULL || !needs (s, "density", error))
		return FALSE;
	/* how it falls and comes back: two bodies in a world, touching by their materials */
	world = lrg_dynamics_world_new ();
	(void) lrg_dynamics_world_set_gravity (world, down, NULL);
	plate = lrg_physics_shape_new_box (half[0], half[1], half[2]);
	slab = lrg_physics_shape_new_box (20.0f, 0.5f, 20.0f);
	if (!lrg_dynamics_world_add_body (world, slab, LRG_DYNAMICS_BODY_STATIC, 0.0f, low, turn, &below, error) ||
	    !lrg_dynamics_world_add_body (world, plate, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) CLAMP (mass, 1e-6, 1e7), up, turn, &body, error))
		return FALSE;
	/* A plate that lands flat hardly comes back: it bends away under itself.  A ball of
	 * the same falls beside it. */
	ball = lrg_physics_shape_new_sphere ((gfloat) BALL);
	if (!lrg_dynamics_world_add_body (world, ball, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) CLAMP (density * 4.0 / 3.0 * G_PI * BALL * BALL * BALL, 1e-6, 1e7), beside, turn, &round, error))
		return FALSE;
	(void) lrg_dynamics_world_set_damping (world, body, 0.0f, 0.0f, NULL);
	(void) lrg_dynamics_world_set_allow_sleep (world, body, FALSE, NULL);
	(void) lrg_dynamics_world_set_damping (world, round, 0.0f, 0.0f, NULL);
	(void) lrg_dynamics_world_set_allow_sleep (world, round, FALSE, NULL);
	ours = layers_of (s);
	theirs = layers_of (ground);
	(void) lrg_touches_set_body_layers (lrg_touches_get (world), body, ours, temperature, 0.0, 0.0);
	(void) lrg_touches_set_body_layers (lrg_touches_get (world), round, ours, temperature, 0.0, 0.0);
	(void) lrg_touches_set_body_layers (lrg_touches_get (world), below, theirs, 293.15, 0.0, 0.0);
	heights = g_array_new (FALSE, FALSE, sizeof (gdouble));
	of_ball = g_array_new (FALSE, FALSE, sizeof (gdouble));
	n = (guint) (240.0 * CLAMP (2.0 * speed / G + 0.3, 0.5, 6.0));
	(void) lrg_substance_test_add_curve (test, "height of a ball of it by time", "time", "s", "height", "m");
	(void) lrg_substance_test_add_curve (test, "height of the plate by time", "time", "s", "height", "m");
	for (i = 0; i <= n; i++)
	{
		gfloat  p[3] = { 0.0f, 0.0f, 0.0f };
		gfloat  v[3] = { 0.0f, 0.0f, 0.0f };
		gdouble high;

		(void) lrg_dynamics_world_get_position (world, body, p, NULL);
		(void) lrg_dynamics_world_get_linear_velocity (world, body, v, NULL);
		high = MAX (p[1] - 0.5 * thickness, 0.0);
		g_array_append_val (heights, high);
		if (landed < 0.0 && i > 0 && (v[1] >= 0.0f || high < 1e-3 * height))
			landed = i / 240.0;
		(void) lrg_dynamics_world_get_position (world, round, p, NULL);
		(void) lrg_dynamics_world_get_linear_velocity (world, round, v, NULL);
		high = MAX (p[1] - BALL, 0.0);
		g_array_append_val (of_ball, high);
		/* the world goes on in steps of its own, 1/60 s as in a level: one point for each */
		if (i == 0 || i == n || high != g_array_index (of_ball, gdouble, i - 1))
			lrg_substance_test_add_point (test, 0, i / 240.0, high);
		if (!ball_rises)
			ball_before = MAX (ball_before, -v[1]);
		/* the first time it comes up */
		if (v[1] > 0.0f && landed >= 0.0)
			ball_rises = TRUE;
		if (ball_rises && !ball_done)
		{
			ball_after = MAX (ball_after, v[1]);
			ball_done = v[1] <= 0.0f;
		}
		(void) lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
	}
	/* How high is told by its speeds.  In a step of 1/60 s it sinks into the floor by some
	 * centimetres, and what comes back slowly has not come out again when it falls. */
	if (ball_before > 0.0)
		ball_back = height * ball_after / ball_before * ball_after / ball_before;
	/* and what that does to it: its own weight, stopped by what sticks out of the floor */
	panel = new_panel (bench, test, s, size, thickness, FALSE);
	lrg_load_init (&load, LRG_LOAD_BLOW);
	load.mass = mass;
	load.diameter = spot;
	load.speed = speed;
	load.seed = 7;
	if (!strike_panel (panel, &load, &mark))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s: nobody knows what a blow does to it", lrg_substance_get_title (s));
		return FALSE;
	}
	whole = is_whole (&mark);
	falls_apart = mark.way == LRG_FAILURE_WAY_SHATTER || (mark.through && mark.way == LRG_FAILURE_WAY_SPLINTER);
	{
		/* from how high it would stay whole, 1 mm to 1 km */
		gdouble a = 1e-3;
		gdouble b = 1e3;

		for (i = 0; i < 40; i++)
		{
			const gdouble  middle = sqrt (a * b);
			LrgFailureMark tried;

			load.speed = sqrt (2.0 * G * middle);
			if (strike_panel (panel, &load, &tried) && is_whole (&tried))
				a = middle;
			else
				b = middle;
		}
		safe = b > 900.0 ? HUGE_VAL : a < 1.1e-3 ? 0.0 : a;
	}
	for (i = 0; i <= n; i++)
		if ((!falls_apart || i / 240.0 <= landed) && (i == 0 || i == n || g_array_index (heights, gdouble, i) != g_array_index (heights, gdouble, i - 1)))
			lrg_substance_test_add_point (test, 1, i / 240.0, g_array_index (heights, gdouble, i));
	lrg_substance_test_add_number (test, "bounces", ball_back, "m", "how high a ball of it, 5 cm wide, comes up again");
	lrg_substance_test_add_number (test, "bounce", sqrt (ball_back / height), NULL, "speed of that ball after the blow by that before");
	lrg_substance_test_add_number (test, "whole-from", safe, "m", "the greatest height it stays whole from");
	lrg_substance_test_add_number (test, "speed", speed, "m/s", "how fast it lands");
	lrg_substance_test_add_number (test, "mass", mass, "kg", "what it weighs");
	if (mark.dent_depth > 0.0)
		lrg_substance_test_add_number (test, "dent", mark.dent_depth, "m", "how deep it is bent in");
	if (landed >= 0.0)
		lrg_substance_test_add_mark (test, 1, landed, 0.0, whole ? "lands" : way_words (&mark));

	t_back = _lrg_substance_say (ball_back, "m");
	t_safe = _lrg_substance_say (safe, "m");
	t_dent = _lrg_substance_say (mark.dent_depth, "m");
	{
		g_autofree gchar *whole_from = isinf (safe) ? g_strdup ("It stays whole from any height.") :
		                               safe <= 0.0  ? g_strdup ("It would not stay whole from any height.") :
		                                              g_strdup_printf (whole ? "From more than %s it would not." : "From up to %s it stays whole.", t_safe);

		if (whole)
			say (test, TRUE, "The plate, %s, stays whole. %s A ball of it bounces %s high.", t_mass, whole_from, t_back);
		else if (mark.way == LRG_FAILURE_WAY_DENT)
			say (test, FALSE, "The plate, %s, gets a dent %s deep. %s A ball of it bounces %s high.", t_mass, t_dent, whole_from, t_back);
		else
			say (test, FALSE, "The plate, %s, %s from %s. %s A ball of it bounces %s high.", t_mass, falls_apart ? "falls to pieces" : mark.way == LRG_FAILURE_WAY_CRACK ? "cracks" : mark.way == LRG_FAILURE_WAY_TEAR ? "tears open where it lands" : "splinters",
			     t_height, whole_from, t_back);
	}
	{
		const gdouble deep = 0.12 * MAX (height, size);
		guint         k;

		for (i = 0; i <= N_FRAMES; i++)
		{
			const gdouble time = (gdouble) n / 240.0 * i / N_FRAMES;
			const guint   at = MIN ((guint) (time * 240.0 + 0.5), n);
			const gdouble high = falls_apart && time >= landed ? 0.0 : g_array_index (heights, gdouble, at);
			const gdouble flies = falls_apart && time > landed ? MIN ((time - landed) / 0.35, 1.0) : 0.0;
			const gdouble seen = MAX (thickness, 0.02 * MAX (height, size));

			lrg_substance_test_begin_frame (test, time);
			draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, -0.9 * MAX (size, 0.4 * height), -deep, MAX (0.9 * MAX (size, 0.4 * height), beside[0] + 0.1), 0.0, 1.0);
			{
				const gdouble r = MAX (BALL, 0.03 * MAX (height, size));

				draw_ball (test, LRG_SUBSTANCE_ROLE_PIECE, beside[0], g_array_index (of_ball, gdouble, MIN ((guint) ((gdouble) n * i / N_FRAMES), n)) + r, r, 1.0);
			}
			draw_line (test, LRG_SUBSTANCE_ROLE_BEFORE, LRG_SUBSTANCE_FORM_LINE, -0.5 * size, height + 0.5 * seen, 0.5 * size, height + 0.5 * seen, 0.004 * MAX (height, size));
			if (flies > 0.0)
			{
				/* its pieces lie down beside each other */
				for (k = 0; k < 7; k++)
				{
					const gdouble x = (k - 3.0) / 7.0 * size * (1.0 + 0.6 * flies);
					const gdouble y = 0.18 * size * (k % 2 == 0 ? 1.0 : 0.6) * 4.0 * flies * (1.0 - flies);
					const gdouble w = size / 14.0 * 0.92;

					draw_box (test, LRG_SUBSTANCE_ROLE_PIECE, x - w, y, x + w, y + seen, 1.0);
				}
				continue;
			}
			draw_box (test, LRG_SUBSTANCE_ROLE_PIECE, -0.5 * size, high, 0.5 * size, high + seen, 1.0);
			if (!whole && time >= landed)
			{
				if (mark.way == LRG_FAILURE_WAY_DENT)
					draw_ball (test, LRG_SUBSTANCE_ROLE_OPEN, 0.0, high, MIN (0.5 * seen, MAX (mark.dent_depth, 0.25 * seen)), 1.0);
				else
					for (k = 0; k < 2; k++)
						draw_line (test, LRG_SUBSTANCE_ROLE_CRACK, LRG_SUBSTANCE_FORM_LINE, (k == 0 ? -0.05 : 0.17) * size, high, (k == 0 ? 0.03 : 0.12) * size, high + seen,
						           0.12 * seen);
			}
		}
	}
	return TRUE;
}

/* ==========================================================================
 * Strike and hear
 * ========================================================================== */

#define WINDOW (240u)            /* samples of a level: 5 ms */

/* As loud as an ear finds it: weighting A of IEC 61672-1, whose four corners are here a
 * chain of simple filters.  A plate of bread that swings twice in a second is not heard. */
static gfloat *
weigh_a (const gfloat *samples,
         guint         n)
{
	static const struct { gdouble corner; gboolean high; } corners[6] = {
		{ 20.598997, TRUE }, { 20.598997, TRUE }, { 107.65265, TRUE }, { 737.86223, TRUE }, { 12194.217, FALSE }, { 12194.217, FALSE }
	};
	gfloat  *out = g_memdup2 (samples, n * sizeof (gfloat));
	guint    c;
	guint    i;

	for (c = 0; c < G_N_ELEMENTS (corners); c++)
	{
		const gdouble k = tan (G_PI * corners[c].corner / LRG_AIR_PULSE_RATE);
		const gdouble back = (k - 1.0) / (k + 1.0);
		const gdouble gain = corners[c].high ? 1.0 / (k + 1.0) : k / (k + 1.0);
		gdouble       in = 0.0;
		gdouble       y = 0.0;

		for (i = 0; i < n; i++)
		{
			const gdouble x = out[i];

			y = gain * (corners[c].high ? x - in : x + in) - back * y;
			in = x;
			out[i] = (gfloat) y;
		}
	}
	/* 0 dB at 1 kHz */
	for (i = 0; i < n; i++)
		out[i] = (gfloat) (out[i] * 1.2589254);
	return out;
}

static gboolean
test_strike (LrgSubstanceBench  *bench,
             LrgSubstance       *s,
             LrgSubstanceTest   *test,
             gpointer            user_data,
             GError            **error)
{
	const gdouble         thickness = say_number (bench, test, "thickness");
	const gdouble         size = say_number (bench, test, "size");
	const gdouble         mass = say_number (bench, test, "hammer");
	const gdouble         speed = say_number (bench, test, "speed");
	const gdouble         temperature = say_number (bench, test, "temperature");
	g_autofree gchar     *held = lrg_substance_bench_get_word (bench, "strike", "held");
	const gfloat          nowhere[3] = { 0.0f, 0.0f, 0.0f };
	g_autofree gchar     *head = lrg_substance_bench_get_word (bench, "strike", "head");
	LrgSubstance         *hammer = lrg_substance_library_get (lrg_substance_library_get_default (), head, error);
	g_autoptr(LrgStuff)   stuff = NULL;
	g_autoptr(LrgLayers)  ours = NULL;
	g_autoptr(LrgLayers)  theirs = NULL;
	g_autoptr(LrgAirPulse) sound = NULL;
	g_autofree gfloat    *force = NULL;
	g_autofree gdouble   *level = NULL;
	g_autofree gfloat    *heard = NULL;
	const gfloat         *samples;
	LrgSoundingPlate      plate;
	LrgTouchSide          a;
	LrgTouchSide          b;
	LrgTouch              touch;
	gdouble               radius;
	gdouble               time;
	gdouble               push;
	gdouble               note;
	gdouble               loudest = 0.0;
	gdouble               rings = NAN;
	gdouble               sum[5] = { 0 };
	guint                 n_force;
	guint                 n;
	guint                 n_levels;
	guint                 loud_at = 0;
	guint                 i;
	guint                 k;
	g_autofree gchar     *t_note = NULL;
	g_autofree gchar     *t_rings = NULL;
	g_autofree gchar     *t_loud = NULL;

	if (hammer == NULL || !needs (s, "stiffness", error) || !needs (s, "density", error))
		return FALSE;
	stuff = stuff_of (bench, test, s);
	if (!(lrg_stuff_ask (stuff, "stiffness") > 0.0))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "%s is so soft as warm as this that nothing is heard", lrg_substance_get_title (s));
		return FALSE;
	}
	/* how hard and how long the two press on each other */
	ours = layers_of (s);
	theirs = layers_of (hammer);
	(void) lrg_touch_side_init (&a, theirs, 293.15, 0.0, 0.0);
	(void) lrg_touch_side_init (&b, ours, temperature, 0.0, 0.0);
	lrg_touch_init (&touch, &a, &b);
	radius = cbrt (3.0 * mass / (4.0 * G_PI * MAX (a.density, 1.0)));
	time = lrg_touch_get_time (&touch, speed, mass, radius);
	if (!isfinite (time))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s: nobody knows how hard it is", lrg_substance_get_title (s));
		return FALSE;
	}
	time = CLAMP (time, 2.0 / LRG_AIR_PULSE_RATE, 0.05);
	push = mass * speed * (1.0 + lrg_touch_get_restitution (&touch, speed, mass, radius) * lrg_touch_get_plate_loss (&touch, lrg_touch_side_get_mobility (&b, thickness), speed, mass, radius));
	n_force = MAX ((guint) ceil (time * LRG_AIR_PULSE_RATE), 2u) + 1u;
	force = g_new0 (gfloat, n_force);
	for (i = 0; i + 1 < n_force; i++)
		force[i] = (gfloat) (push * G_PI / (2.0 * time) * sin (G_PI * MIN ((i + 0.5) / (time * LRG_AIR_PULSE_RATE), 1.0)));
	lrg_sounding_plate_init (&plate, stuff, size, 0.7 * size, thickness);
	/* on a string it loses only what is lost in itself and to the air */
	if (strcmp (held, "hung") == 0)
		plate.damping = lrg_stuff_ask_or (stuff, "damping", 0.02);
	sound = lrg_sounding_plate_strike (&plate, force, n_force, nowhere, 0.0);
	lrg_substance_test_set_sound (test, sound);
	note = lrg_sounding_plate_get_note (&plate, 1, 1);

	samples = lrg_air_pulse_get_samples (sound, &n);
	heard = weigh_a (samples, n);
	n_levels = MAX (n / WINDOW, 1u);
	level = g_new0 (gdouble, n_levels);
	(void) lrg_substance_test_add_curve (test, "how loud by time", "time", "s", "level at 1 m", "dB(A)");
	for (i = 0; i < n_levels; i++)
	{
		gdouble square = 0.0;

		for (k = 0; k < WINDOW && i * WINDOW + k < n; k++)
			square += (gdouble) heard[i * WINDOW + k] * heard[i * WINDOW + k];
		level[i] = 10.0 * log10 (MAX (square / WINDOW, 1e-14) / 4e-10);
		if (level[i] > loudest)
		{
			loudest = level[i];
			loud_at = i;
		}
	}
	/* what is under the least one hears is nothing */
	for (i = 0; i < n_levels; i++)
		lrg_substance_test_add_point (test, 0, i * (gdouble) WINDOW / LRG_AIR_PULSE_RATE, MAX (level[i], 0.0));
	/* how long until it is 60 dB down, by the line through 5 to 30 of them */
	for (i = loud_at; i < n_levels && level[i] > loudest - 30.0; i++)
	{
		const gdouble x = i * (gdouble) WINDOW / LRG_AIR_PULSE_RATE;

		if (level[i] > loudest - 5.0)
			continue;
		sum[0] += 1.0;
		sum[1] += x;
		sum[2] += level[i];
		sum[3] += x * x;
		sum[4] += x * level[i];
	}
	if (sum[0] >= 3.0)
	{
		const gdouble slope = (sum[0] * sum[4] - sum[1] * sum[2]) / MAX (sum[0] * sum[3] - sum[1] * sum[1], 1e-18);

		rings = slope < 0.0 ? -60.0 / slope : NAN;
	}
	if (!isfinite (rings))
		rings = 0.02;
	(void) lrg_substance_test_add_curve (test, "the sound", "time", "s", "pressure at 1 m", "Pa");
	for (i = 0; i < MIN (n, 4800u); i += 2)
		lrg_substance_test_add_point (test, 1, (gdouble) i / LRG_AIR_PULSE_RATE, samples[i]);
	lrg_substance_test_add_number (test, "note", note, "Hz", "its lowest note");
	lrg_substance_test_add_number (test, "rings", rings, "s", "until it is a thousandth as loud (60 dB)");
	lrg_substance_test_add_number (test, "loudness", loudest, "dB(A)", "at its loudest, 1 m away, as an ear has it");
	lrg_substance_test_add_number (test, "touches", time, "s", "how long the hammer is on it");
	t_note = _lrg_substance_say (note, "Hz");
	t_rings = _lrg_substance_say (rings, "s");
	t_loud = _lrg_substance_say (loudest, NULL);
	{
		/* how often it swings until it is gone: a bell does so a thousand times */
		const gdouble swings = MAX (note, 60.0) == note ? note * rings : 0.0;

		say (test, TRUE, "%s Its lowest note is %s%s, it is gone after %s, and at its loudest it has %s dB(A) a metre away.",
		     loudest < 25.0 ? "Hardly to be heard." : swings > 250.0 && rings > 0.3 ? "Rings like a bell." : swings > 80.0 ? "Clinks." : "A dull knock.", t_note, note < 20.0 ? ", too low to be heard" : "", t_rings, t_loud);
	}
	for (i = 0; i <= N_FRAMES; i++)
	{
		/* a hammer comes, and the plate swings, slowly enough to be seen */
		const gdouble     t = (gdouble) i / N_FRAMES;
		const gdouble     wide = size;
		const gdouble     thick = MAX (thickness, 0.025 * size);
		const gdouble     ball = MAX (radius, 0.05 * size);
		const gdouble     away = t < 0.25 ? 1.0 - t / 0.25 : MIN ((t - 0.25) / 0.25, 1.0);
		const gdouble     after = MAX (t - 0.25, 0.0);
		const gdouble     swing = t > 0.25 ? 0.05 * size * sin (after * 50.0) * exp (-after * CLAMP (3.0 / MAX (rings, 0.05), 1.0, 30.0)) : 0.0;
		LrgSubstancePoint line[17];

		lrg_substance_test_begin_frame (test, t < 0.25 ? 0.0 : (t - 0.25) / 0.75 * n_levels * WINDOW / LRG_AIR_PULSE_RATE);
		for (k = 0; k <= 16; k++)
		{
			line[k].x = (k / 16.0 - 0.5) * wide;
			line[k].y = -swing * sin (G_PI * k / 16.0);
		}
		draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, -0.54 * wide, -0.12 * wide, -0.46 * wide, -0.5 * thick, 1.0);
		draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, 0.46 * wide, -0.12 * wide, 0.54 * wide, -0.5 * thick, 1.0);
		lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_PIECE, LRG_SUBSTANCE_FORM_LINE, line, 17, thick, 1.0);
		draw_ball (test, LRG_SUBSTANCE_ROLE_FORCE, -0.16 * wide, 0.5 * thick + ball + 0.32 * wide * away, ball, 1.0);
	}
	lrg_substance_test_set_note (test, "swings slower and further than in life");
	return TRUE;
}

/* ==========================================================================
 * Shoot
 * ========================================================================== */

static const struct
{
	const gchar *name;
	const gchar *title;
	LrgLoadNose  nose;
	gdouble      mass;
	gdouble      diameter;
	gdouble      length;
	gdouble      speed;
	gdouble      strength;
} bullets[] = {
	/* those the checks of lrg-failure.c are made with: tests/test-failure-library.c */
	{ "9mm", "a 9 mm pistol bullet", LRG_LOAD_NOSE_ROUND, 0.008, 0.009, 0.0, 360.0, 1e8 },
	{ "45", "a .45 pistol bullet", LRG_LOAD_NOSE_ROUND, 0.0149, 0.01145, 0.0, 260.0, 1e8 },
	{ "7.62mm", "a 7.62 mm rifle bullet", LRG_LOAD_NOSE_POINTED, 0.00965, 0.00782, 0.0286, 845.0, 1e8 },
	{ "7.62mm-steel-core", "a 7.62 mm bullet with a core of hard steel", LRG_LOAD_NOSE_POINTED, 0.00975, 0.00782, 0.035, 843.0, 1.9e9 },
	{ "steel-ball", "a ball of steel of 1 g", LRG_LOAD_NOSE_ROUND, 0.001, 0.00626, 0.00626, 300.0, 2e9 }
};

static gboolean
test_shoot (LrgSubstanceBench  *bench,
            LrgSubstance       *s,
            LrgSubstanceTest   *test,
            gpointer            user_data,
            GError            **error)
{
	const gdouble              thickness = say_number (bench, test, "thickness");
	const gdouble              given = say_number (bench, test, "speed");
	g_autofree gchar          *word = lrg_substance_bench_get_word (bench, "shoot", "bullet");
	g_autoptr(LrgFailurePanel) panel = NULL;
	LrgFailureMark             mark;
	LrgLoad                    load;
	gdouble                    speed;
	gdouble                    out;
	gdouble                    stops = NAN;
	gdouble                    most;
	guint                      b;
	guint                      i;
	g_autofree gchar          *t_stops = NULL;
	g_autofree gchar          *t_out = NULL;
	g_autofree gchar          *t_depth = NULL;
	g_autofree gchar          *t_share = NULL;

	if (!needs (s, "density", error))
		return FALSE;
	for (b = 0; b + 1 < G_N_ELEMENTS (bullets) && strcmp (bullets[b].name, word) != 0; b++)
		;
	speed = given > 0.0 ? given : bullets[b].speed;
	lrg_load_init_projectile (&load, bullets[b].nose, bullets[b].mass, bullets[b].diameter, speed, bullets[b].strength);
	load.length = bullets[b].length;
	load.seed = 7;
	panel = new_panel (bench, test, s, 1.0, thickness, TRUE);
	if (!strike_panel (panel, &load, &mark))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND, "%s: nobody knows what a bullet does to it", lrg_substance_get_title (s));
		return FALSE;
	}
	out = mark.through ? mark.speed_out : 0.0;
	{
		/* the thickness that just stops it, 0.1 mm to 10 m */
		gdouble low = 1e-4;
		gdouble high = 10.0;

		for (i = 0; i < 40; i++)
		{
			const gdouble  middle = sqrt (low * high);
			LrgFailureMark tried;

			lrg_failure_panel_set_state (panel, 0, middle, say_number (bench, test, "temperature"), say_number (bench, test, "wetness"));
			if (strike_panel (panel, &load, &tried) && tried.through)
				low = middle;
			else
				high = middle;
		}
		stops = high > 9.9 ? HUGE_VAL : high;
	}
	(void) lrg_substance_test_add_curve (test, "speed behind it by thickness", "thickness", "m", "speed behind", "m/s");
	most = isfinite (stops) ? MAX (1.25 * stops, 1.25 * thickness) : 10.0;
	for (i = 0; i <= 80; i++)
	{
		const gdouble  thick = MAX (most * i / 80.0, 1e-5);
		LrgFailureMark tried;

		lrg_failure_panel_set_state (panel, 0, thick, say_number (bench, test, "temperature"), say_number (bench, test, "wetness"));
		if (strike_panel (panel, &load, &tried))
			lrg_substance_test_add_point (test, 0, thick, i == 0 ? speed : tried.through ? tried.speed_out : 0.0);
	}
	lrg_substance_test_add_number (test, "speed-behind", out, "m/s", "how fast the bullet is behind it");
	lrg_substance_test_add_number (test, "stops", stops, "m", "thickness that stops it");
	lrg_substance_test_add_number (test, "depth", mark.through ? thickness : MAX (mark.depth, mark.crater_depth), "m", "how deep it gets");
	lrg_substance_test_add_number (test, "hole", 2.0 * mark.radius, "m", "how wide the hole is in front");
	lrg_substance_test_add_number (test, "takes", mark.energy_in > 0.0 ? 100.0 * (1.0 - CLAMP (mark.energy_out / mark.energy_in, 0.0, 1.0)) : NAN, "%", "share of its energy that is gone behind it");
	if (mark.dent_depth > 0.0)
		lrg_substance_test_add_number (test, "dent", mark.dent_depth, "m", "how deep it is bent in");
	lrg_substance_test_add_number (test, "splinters", mark.front_mass + mark.back_mass, "kg", "what flies off");
	lrg_substance_test_add_mark (test, 0, thickness, out, "this one");
	if (isfinite (stops))
		lrg_substance_test_add_mark (test, 0, stops, 0.0, "stops it");

	t_stops = _lrg_substance_say (stops, "m");
	t_out = _lrg_substance_say (out, "m/s");
	t_depth = _lrg_substance_say (MAX (MAX (mark.depth, mark.crater_depth), mark.dent_depth), "m");
	t_share = _lrg_substance_say (mark.energy_in > 0.0 ? 100.0 * (1.0 - CLAMP (mark.energy_out / mark.energy_in, 0.0, 1.0)) : 0.0, NULL);
	if (mark.through)
	{
		g_autofree gchar *enough = isfinite (stops) ? g_strdup_printf ("%s of it would stop it.", t_stops) : g_strdup ("Not even 10 m of it would stop it.");

		say (test, FALSE, "%c%s goes through and flies on at %s; that took %s %% of its energy. The plate is %s. %s", g_ascii_toupper (*bullets[b].title), bullets[b].title + 1,
		     t_out, t_share, is_whole (&mark) ? "closed again" : way_words (&mark), enough);
	}
	else if (is_whole (&mark))
		say (test, TRUE, "Stops %s and has no mark; %s would do.", bullets[b].title, t_stops);
	else
		say (test, FALSE, "Stops %s and is %s, %s deep; %s would do.", bullets[b].title, way_words (&mark), t_depth, t_stops);
	{
		const gdouble half = MAX (2.2 * thickness, 5.0 * bullets[b].diameter);
		const gdouble r = 0.5 * bullets[b].diameter;
		const gdouble way = 1.2 * half;
		const gdouble deep = mark.through ? thickness : CLAMP (MAX (mark.depth, mark.crater_depth), 0.0, thickness);

		for (i = 0; i <= N_FRAMES; i++)
		{
			/* from the left; the plate stands from 0 to its thickness */
			const gdouble t = (gdouble) i / N_FRAMES;
			const gboolean hit = t >= 0.4;
			const gdouble flight = (t - 0.4) / 0.6;
			gdouble       x;

			if (!hit)
				x = -way * (1.0 - t / 0.4) - r;
			else if (mark.through)
				x = -r + (thickness + way) * MIN (flight * (0.35 + 0.65 * out / speed) * 1.6, 1.0);
			else if (mark.stuck)
				x = MIN (-r + 4.0 * flight * (deep + r), deep - r);
			else
				x = -r - 0.35 * way * flight;
			lrg_substance_test_begin_frame (test, !hit ? 0.0 : thickness * MIN (4.0 * flight, 1.0));
			draw_box (test, LRG_SUBSTANCE_ROLE_PIECE, 0.0, -half, thickness, half, 1.0);
			if (hit)
			{
				if (mark.crater_depth > 0.0)
				{
					const LrgSubstancePoint cone[3] = { { -1e-6, -mark.crater_radius }, { -1e-6, mark.crater_radius }, { MIN (mark.crater_depth, thickness), 0.0 } };

					lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_OPEN, LRG_SUBSTANCE_FORM_AREA, cone, 3, 0.0, 1.0);
				}
				if (mark.scab_depth > 0.0 && mark.scab_radius > 0.0 && (mark.through || mark.way != LRG_FAILURE_WAY_SPLINTER))
				{
					const LrgSubstancePoint cone[4] = { { thickness * 1.001, -MIN (mark.scab_radius, half) }, { thickness * 1.001, MIN (mark.scab_radius, half) }, { thickness - MIN (mark.scab_depth, thickness), r }, { thickness - MIN (mark.scab_depth, thickness), -r } };

					lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_OPEN, LRG_SUBSTANCE_FORM_AREA, cone, 4, 0.0, 1.0);
				}
				if (mark.open_radius > 0.0 && mark.through)
				{
					const gdouble           in = MIN (MAX (mark.radius, mark.open_radius), half);
					const gdouble           behind = MIN (MAX (mark.exit_radius, mark.open_radius), half);
					const LrgSubstancePoint tube[4] = { { -1e-6, -in }, { -1e-6, in }, { thickness * 1.001, behind }, { thickness * 1.001, -behind } };

					lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_OPEN, LRG_SUBSTANCE_FORM_AREA, tube, 4, 0.0, 1.0);
				}
				else if (mark.stuck)
					draw_box (test, LRG_SUBSTANCE_ROLE_OPEN, -1e-6, -r, deep, r, 1.0);
				if (mark.cracks > 0)
				{
					guint c;

					for (c = 0; c < 4; c++)
						draw_line (test, LRG_SUBSTANCE_ROLE_CRACK, LRG_SUBSTANCE_FORM_LINE, 0.0, (c < 2 ? -1.0 : 1.0) * half * (c % 2 == 0 ? 0.35 : 0.7), thickness,
						           (c < 2 ? -1.0 : 1.0) * half * (c % 2 == 0 ? 0.42 : 0.62), 0.04 * half);
				}
				if (mark.back_mass > 0.0 || mark.front_mass > 0.0)
				{
					guint c;

					/* the lighter share is drawn as fewer chips */
					for (c = 0; c < 10; c++)
					{
						const gboolean behind = c < (guint) (10.0 * mark.back_mass / (mark.back_mass + mark.front_mass) + 0.5);
						const gdouble  off = (c % 5 - 2.0) * 0.16 * half;
						const gdouble  far = (0.25 + 0.12 * (c * 7 % 5)) * way * flight;

						draw_ball (test, LRG_SUBSTANCE_ROLE_PIECE, behind ? thickness + far : -0.6 * far, off * (1.0 + flight), CLAMP (0.5 * mark.piece_size, 0.012 * half, 0.05 * half), 1.0);
					}
				}
			}
			draw_ball (test, LRG_SUBSTANCE_ROLE_FORCE, x, 0.0, hit && mark.diameter_out > 0.0 ? MIN (0.5 * mark.diameter_out, 2.0 * r) : r, 1.0);
		}
	}
	return TRUE;
}

/* ==========================================================================
 * Soak and dry
 * ========================================================================== */

static gdouble
strength_at (LrgSubstance *s,
             gdouble       wetness)
{
	const gdouble tensile = lrg_substance_ask (s, "tensile-strength", NAN, wetness, NAN);
	const gdouble pressed = lrg_substance_ask (s, "compressive-strength", NAN, wetness, NAN);

	return isfinite (tensile) ? tensile : pressed;
}

static gboolean
test_soak (LrgSubstanceBench  *bench,
           LrgSubstance       *s,
           LrgSubstanceTest   *test,
           gpointer            user_data,
           GError            **error)
{
	const gdouble                  thickness = say_number (bench, test, "thickness");
	const gdouble                  soaked = say_number (bench, test, "under-water");
	const gdouble                  density = ask (s, "density");
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	const gint                     water = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_WATER);
	const gint                     film = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_FILM);
	g_autoptr(LrgCondition)        thing = NULL;
	g_autoptr(LrgConditionHistory) air = NULL;
	LrgConditionTraits             traits;
	LrgConditionWeather            weather;
	gdouble                        most;
	gdouble                        full;
	gdouble                        dry = NAN;
	gdouble                        half = NAN;
	gdouble                        drying = 0.0;
	gdouble                        wetness;
	gdouble                        weaker;
	guint                          n = 0;
	guint                          i;
	gdouble                        times[2 * N_FRAMES + 2];
	gdouble                        amounts[2 * N_FRAMES + 2];
	g_autofree gchar              *t_time = _lrg_substance_say (soaked, "s");
	g_autofree gchar              *t_most = NULL;
	g_autofree gchar              *t_share = NULL;
	g_autofree gchar              *t_dry = NULL;
	g_autofree gchar              *t_half = NULL;
	g_autofree gchar              *t_weaker = NULL;

	if (!needs (s, "density", error))
		return FALSE;
	(void) lrg_condition_traits_init (&traits, lrg_substance_ask, s, thickness);
	lrg_condition_weather_init (&weather);
	weather.temperature = say_number (bench, test, "temperature");
	weather.humidity = say_number (bench, test, "humidity") / 100.0;
	weather.wind = say_number (bench, test, "wind");
	air = lrg_condition_history_new (0.0);
	lrg_condition_history_set (air, 0.0, &weather);
	thing = lrg_condition_new (kinds, 1.0, 0.0);
	(void) lrg_substance_test_add_curve (test, "water in it by time", "time", "s", "water", "kg/m2");
	{
		/* under water: as much stands before it as it can drink */
		LrgConditionTraits under = traits;

		under.film = under.puddle = 1e4;
		for (i = 0; i <= N_FRAMES; i++)
		{
			const gdouble time = soaked * (i / (gdouble) N_FRAMES) * (i / (gdouble) N_FRAMES);

			if (i > 0)
			{
				lrg_condition_set (thing, (guint) film, 1e3);
				lrg_condition_advance (thing, &under, air, 1.0, time, NULL);
			}
			times[n] = time;
			amounts[n] = lrg_condition_get (thing, (guint) water);
			lrg_substance_test_add_point (test, 0, times[n], amounts[n]);
			n++;
		}
	}
	most = amounts[n - 1];
	full = MAX (traits.capacity, 0.0);
	/* taken out, it is shaken off, and hangs in the air */
	lrg_condition_set (thing, (guint) film, 0.0);
	{
		/* until a twentieth is left, at most three years: found by doubling */
		gdouble step = 60.0;
		gdouble time = soaked;

		while (time - soaked < 1e8 && most > 1e-4)
		{
			g_autoptr(LrgCondition) tried = lrg_condition_copy (thing);

			lrg_condition_advance (tried, &traits, air, 1.0, soaked + step, NULL);
			time = soaked + step;
			if (lrg_condition_get (tried, (guint) water) <= 0.05 * most)
			{
				drying = step;
				break;
			}
			step *= 1.3;
		}
		if (drying <= 0.0)
			drying = most > 1e-4 ? step : soaked;
	}
	for (i = 1; i <= N_FRAMES; i++)
	{
		const gdouble time = soaked + 1.1 * drying * i / N_FRAMES;

		lrg_condition_advance (thing, &traits, air, 1.0, time, NULL);
		times[n] = time;
		amounts[n] = lrg_condition_get (thing, (guint) water);
		lrg_substance_test_add_point (test, 0, times[n], amounts[n]);
		if (isnan (half) && amounts[n] <= 0.5 * most)
			half = time - soaked;
		if (isnan (dry) && amounts[n] <= 0.05 * most)
			dry = time - soaked;
		n++;
	}
	wetness = most / (density * thickness);
	weaker = strength_at (s, wetness) / strength_at (s, 0.0);
	lrg_substance_test_add_number (test, "takes-up", most, "kg/m2", "water in it when it comes out");
	lrg_substance_test_add_number (test, "heavier", 100.0 * wetness, "%", "how much heavier that makes it");
	lrg_substance_test_add_number (test, "full", full > 0.0 ? 100.0 * MIN (most / full, 1.0) : NAN, "%", "of what it can hold");
	lrg_substance_test_add_number (test, "dries", most > 1e-4 ? dry : 0.0, "s", "until a twentieth of it is left");
	lrg_substance_test_add_number (test, "half-dry", most > 1e-4 ? half : 0.0, "s", "until half of it is left");
	lrg_substance_test_add_number (test, "strength-wet", 100.0 * weaker, "%", "strength when wet by that when dry");
	lrg_substance_test_add_number (test, "swells", 100.0 * MIN (most / MAX (full, 1e-12), 1.0) * ask (s, "swelling"), "%", "how much larger it gets");
	lrg_substance_test_add_mark (test, 0, soaked, most, "taken out");
	t_most = _lrg_substance_say (most, "kg/m2");
	t_share = _lrg_substance_say (100.0 * wetness, NULL);
	t_dry = _lrg_substance_say (dry, "s");
	t_weaker = _lrg_substance_say (100.0 * fabs (1.0 - weaker), NULL);
	if (most < 1e-3)
		say (test, TRUE, "Takes up nothing in %s: water only stands on it.", t_time);
	else
		say (test, !(weaker < 0.98), "Takes up %s in %s, %s %% of its weight%s%s%s%s; it is dry again after %s.", t_most, t_time, t_share,
		     isfinite (weaker) && fabs (1.0 - weaker) > 0.02 ? ", and is " : "", isfinite (weaker) && fabs (1.0 - weaker) > 0.02 ? t_weaker : "",
		     isfinite (weaker) && fabs (1.0 - weaker) > 0.02 ? " % " : "", isfinite (weaker) && fabs (1.0 - weaker) > 0.02 ? (weaker < 1.0 ? "weaker" : "stronger") : "",
		     isfinite (dry) ? t_dry : "more than three years");
	for (i = 0; i < n; i++)
	{
		const gboolean in = times[i] < soaked || i == 0;
		const gdouble  level = full > 0.0 ? MIN (amounts[i] / full, 1.0) : 0.0;
		const gdouble  wide = 0.4;
		const gdouble  thick = 0.09;
		const gdouble  y = in ? -0.02 : 0.26;

		lrg_substance_test_begin_frame (test, times[i]);
		draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, -0.34, -0.17, 0.34, -0.14, 1.0);
		draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, -0.34, -0.17, -0.31, 0.14, 1.0);
		draw_box (test, LRG_SUBSTANCE_ROLE_OTHER, 0.31, -0.17, 0.34, 0.14, 1.0);
		draw_box (test, LRG_SUBSTANCE_ROLE_WATER, -0.31, -0.14, 0.31, 0.1, 0.35);
		draw_box (test, LRG_SUBSTANCE_ROLE_PIECE, -0.5 * wide, y - 0.5 * thick, 0.5 * wide, y + 0.5 * thick, 1.0);
		if (level > 0.0)
			draw_box (test, LRG_SUBSTANCE_ROLE_WATER, -0.5 * wide, y - 0.5 * thick, 0.5 * wide, y - 0.5 * thick + thick * level, 0.75);
	}
	return TRUE;
}

/* ==========================================================================
 * Scratch
 * ========================================================================== */

/* what of a groove stays when the point has gone: more than a spring gives */
static gdouble
groove (const LrgTouch *touch,
        gdouble         load,
        gdouble         radius)
{
	LrgTouch      soft = *touch;
	const gdouble deep = lrg_touch_get_depth (touch, load, radius);

	soft.hardness = 1e18;
	return isfinite (deep) ? MAX (deep - lrg_touch_get_depth (&soft, load, radius), 0.0) : NAN;
}

/* what rubbing takes off; a thing is no hundred metres thick, so when it is much the way
 * to a millimetre is said */
static gchar *
rubbed_words (gdouble worn,
              gdouble way)
{
	g_autofree gchar *t_worn = _lrg_substance_say (worn, "m");
	g_autofree gchar *t_way = _lrg_substance_say (way, "m");
	g_autofree gchar *t_short = _lrg_substance_say (1e-3 * way / MAX (worn, 1e-30), "m");

	return worn > 0.01 ? g_strdup_printf (" Rubbed, it loses a millimetre in every %s.", t_short) : g_strdup_printf (" Rubbed over %s it loses %s.", t_way, t_worn);
}

static gboolean
test_scratch (LrgSubstanceBench  *bench,
              LrgSubstance       *s,
              LrgSubstanceTest   *test,
              gpointer            user_data,
              GError            **error)
{
	const gdouble               load = say_number (bench, test, "press");
	const gdouble               radius = say_number (bench, test, "point");
	const gdouble               way = say_number (bench, test, "way");
	g_autofree gchar           *word = lrg_substance_bench_get_word (bench, "scratch", "against");
	LrgSubstance               *other = lrg_substance_library_get (lrg_substance_library_get_default (), word, error);
	g_autoptr(LrgSubstancePair) pair = NULL;
	g_autoptr(LrgLayers)        ours = NULL;
	g_autoptr(LrgLayers)        theirs = NULL;
	LrgTouchSide                a;
	LrgTouchSide                b;
	LrgTouch                    touch;
	const gdouble               patch = 1e-4;        /* m2: a cube of a centimetre rubs */
	gdouble                     deep;
	gdouble                     ratio;
	gdouble                     friction;
	gdouble                     worn[2];
	gboolean                    threads;
	gboolean                    gives;
	guint                       i;
	g_autofree gchar           *t_load = _lrg_substance_say (load, "N");
	g_autofree gchar           *t_deep = NULL;
	g_autofree gchar           *t_ratio = NULL;
	g_autofree gchar           *t_friction = NULL;

	if (other == NULL || !needs (s, "hardness", error) || !needs (other, "hardness", error))
		return FALSE;
	ours = layers_of (s);
	theirs = layers_of (other);
	(void) lrg_touch_side_init (&a, ours, say_number (bench, test, "temperature"), 0.0, 0.0);
	(void) lrg_touch_side_init (&b, theirs, 293.15, 0.0, 0.0);
	if (!(a.hardness > 0.0) || !(b.hardness > 0.0) || !isfinite (a.hardness) || !isfinite (b.hardness))
	{
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "%s is not hard any more as warm as this: there is nothing to scratch", lrg_substance_get_title (s));
		return FALSE;
	}
	lrg_touch_init (&touch, &a, &b);
	pair = lrg_substance_library_get_pair (lrg_substance_library_get_default (), s, other);
	friction = lrg_substance_pair_get_friction (pair, 0.0, say_number (bench, test, "temperature"));
	worn[0] = lrg_substance_pair_get_wear (pair, FALSE) * load * way / patch;
	worn[1] = lrg_substance_pair_get_wear (pair, TRUE) * load * way / patch;
	/* the softer one gets the groove, unless it gives like rubber and comes back, or is a
	 * cloth, between whose threads a point goes: as the ways to fail have it */
	ratio = a.hardness / b.hardness;
	{
		LrgSubstance *softer = ratio < 1.0 ? s : other;

		threads = lrg_substance_ask (softer, "fibre-share", NAN, NAN, NAN) >= 0.5;
		gives = !threads && lrg_substance_ask (softer, "tensile-strength", NAN, NAN, NAN) > 0.05 * lrg_substance_ask (softer, "stiffness", NAN, NAN, NAN);
	}
	(void) lrg_substance_test_add_curve (test, ratio < 1.0 ? "its groove by load" : "the groove in the other by load", "press", "N", "depth", "m");
	for (i = 0; i <= 60; i++)
		lrg_substance_test_add_point (test, 0, 2.0 * load * i / 60.0, i == 0 || threads || gives ? 0.0 : groove (&touch, 2.0 * load * i / 60.0, radius));
	deep = threads || gives ? 0.0 : groove (&touch, load, radius);
	lrg_substance_test_add_mark (test, 0, load, deep, "this load");
	lrg_substance_test_add_number (test, "scratched", ratio < 1.0 ? deep : 0.0, "m", "how deep the groove in it is");
	lrg_substance_test_add_number (test, "scratches", ratio < 1.0 ? 0.0 : deep, "m", "how deep the groove in the other is");
	lrg_substance_test_add_number (test, "harder", ratio, NULL, "its hardness by that of the other");
	lrg_substance_test_add_number (test, "worn", worn[0], "m", "what it loses when a square centimetre is rubbed that far");
	lrg_substance_test_add_number (test, "wears", worn[1], "m", "what the other loses");
	lrg_substance_test_add_number (test, "friction", friction, NULL, "force along by force across while it slides");
	lrg_substance_test_add_number (test, "friction-at-rest", lrg_substance_pair_get_friction_at_rest (pair, 0.0, say_number (bench, test, "temperature")), NULL, "until it slides");
	t_deep = _lrg_substance_say (deep, "m");
	t_ratio = _lrg_substance_say (ratio < 1.0 ? 1.0 / ratio : ratio, NULL);
	{
		g_autofree gchar *number = _lrg_substance_say (friction, NULL);

		t_friction = isfinite (friction) ? g_strdup_printf (" Friction %s.", number) : g_strdup ("");
	}
	{
		const gboolean   marks = deep > 1e-7;
		g_autofree gchar *title = g_strdup (lrg_substance_get_title (other));
		g_autofree gchar *rub = isfinite (worn[0]) ? rubbed_words (worn[0], way) : g_strdup ("");

		if (threads || gives)
		{
			g_autofree gchar *who = ratio < 1.0 ? g_strdup ("It") : g_steal_pointer (&title);

			say (test, TRUE, "%s %s.%s%s", who, threads ? "has threads, and a point that goes between them leaves no groove" : "gives way under a point and comes back; no groove stays", rub, t_friction);
		}
		else if (fabs (ratio - 1.0) < 0.05)
			say (test, !marks, "As hard as %s: they scratch each other, %s deep with %s.%s%s", title, t_deep, t_load, rub, t_friction);
		else if (ratio < 1.0)
			say (test, !marks, "%s, %s times as hard, %s with %s.%s%s", title, t_ratio, deep > 5e-3 ? "sinks into it" : marks ? "scratches it" : "leaves no mark on it", t_load, rub, t_friction);
		else
			say (test, TRUE, "Is %s times as hard as %s and %s with %s.%s%s", t_ratio, title, marks ? "scratches it" : "leaves no mark on it", t_load, rub, t_friction);
	}
	for (i = 0; i <= N_FRAMES; i++)
	{
		/* a point goes along, and its groove stays behind it */
		const gdouble  t = (gdouble) i / N_FRAMES;
		const gdouble  x = -0.4 + 0.8 * t;
		const gdouble  high = 0.18;
		const gdouble  cut = deep > 1e-7 ? 0.05 * CLAMP (0.35 + 0.25 * log10 (deep / 1e-6), 0.2, 1.0) : 0.0;
		const gboolean below = ratio < 1.0;       /* it lies below, the other one draws */
		const LrgSubstancePoint tip[3] = { { x, -cut }, { x + 0.07, 0.2 }, { x - 0.07, 0.2 } };

		lrg_substance_test_begin_frame (test, load);
		draw_box (test, below ? LRG_SUBSTANCE_ROLE_PIECE : LRG_SUBSTANCE_ROLE_OTHER, -0.5, -high, 0.5, 0.0, 1.0);
		if (cut > 0.0 && t > 0.0)
		{
			const LrgSubstancePoint furrow[4] = { { -0.4, 1e-4 }, { x + 0.01, 1e-4 }, { x, -cut }, { -0.38, -cut } };

			lrg_substance_test_add_shape (test, LRG_SUBSTANCE_ROLE_OPEN, LRG_SUBSTANCE_FORM_AREA, furrow, 4, 0.0, 1.0);
		}
		lrg_substance_test_add_shape (test, below ? LRG_SUBSTANCE_ROLE_OTHER : LRG_SUBSTANCE_ROLE_PIECE, LRG_SUBSTANCE_FORM_AREA, tip, 3, 0.0, 1.0);
		draw_line (test, LRG_SUBSTANCE_ROLE_FORCE, LRG_SUBSTANCE_FORM_ARROW, x, 0.38, x, 0.22, 0.02);
	}
	if (deep > 0.0)
		lrg_substance_test_set_note (test, "the groove is drawn deeper than in life");
	return TRUE;
}

/* ==========================================================================
 * Which there are
 * ========================================================================== */

void
_lrg_substance_bench_register_tests (void)
{
	lrg_substance_test_register ("pull", "Pull", "A strip is stretched in a machine until it tears.", test_pull, GINT_TO_POINTER (1), NULL);
	common_options ("pull", TRUE);
	lrg_substance_test_register_option ("pull", "width", "m", 0.02, 1e-4, 1.0, "how wide the strip is");
	laws_option ("pull");

	lrg_substance_test_register ("press", "Press", "A block is squashed in a machine until it breaks or is half as high.", test_pull, GINT_TO_POINTER (-1), NULL);
	common_options ("press", TRUE);
	lrg_substance_test_register_option ("press", "width", "m", 0.02, 1e-4, 1.0, "how wide the block is");
	laws_option ("press");

	lrg_substance_test_register ("bend", "Bend", "A bar lies on two supports, a weight is set on its middle and taken off again.", test_bend, NULL, NULL);
	common_options ("bend", TRUE);
	lrg_substance_test_register_option ("bend", "load", "kg", 20.0, 0.001, 1e6, "the weight");
	lrg_substance_test_register_option ("bend", "span", "m", 0.5, 0.01, 50.0, "from support to support");
	lrg_substance_test_register_option ("bend", "width", "m", 0.1, 1e-3, 10.0, "how wide the bar is");
	laws_option ("bend");

	lrg_substance_test_register ("drop", "Drop", "A square plate falls flat on a floor, on which something small sticks out; a ball of 5 cm falls beside it.", test_drop, NULL, NULL);
	common_options ("drop", TRUE);
	lrg_substance_test_register_word ("drop", "floor", "concrete", NULL, "what it falls on; counts for how it comes back");
	lrg_substance_test_register_option ("drop", "height", "m", 1.0, 0.01, 100.0, "how far it falls");
	lrg_substance_test_register_option ("drop", "size", "m", 0.3, 0.01, 5.0, "how long the plate is on each side");
	lrg_substance_test_register_option ("drop", "spot", "m", 0.02, 1e-3, 5.0, "how wide the spot is it lands on: no floor is even");

	lrg_substance_test_register ("strike", "Strike", "A plate is struck with a round hammer. It can be heard.", test_strike, NULL, NULL);
	common_options ("strike", TRUE);
	lrg_substance_test_register_word ("strike", "head", "hard-steel", NULL, "what the hammer is made of");
	lrg_substance_test_register_option ("strike", "hammer", "kg", 0.05, 1e-4, 10.0, "how heavy the hammer is");
	lrg_substance_test_register_option ("strike", "speed", "m/s", 1.0, 0.01, 20.0, "how fast it comes");
	lrg_substance_test_register_word ("strike", "held", "hung", "hung edges", "whether it hangs on a string or is held at its edges, which takes much of the sound");
	lrg_substance_test_register_option ("strike", "size", "m", 0.4, 0.05, 5.0, "how long the plate is; it is 0.7 times as wide");

	lrg_substance_test_register ("shoot", "Shoot", "A bullet hits a plate of a square metre.", test_shoot, NULL, NULL);
	common_options ("shoot", TRUE);
	lrg_substance_test_register_word ("shoot", "bullet", "9mm", "9mm 45 7.62mm 7.62mm-steel-core steel-ball", "which bullet");
	lrg_substance_test_register_option ("shoot", "speed", "m/s", 0.0, 0.0, 2000.0, "how fast it comes; 0: as from its gun");

	lrg_substance_test_register ("soak", "Soak and dry", "A plate lies under water and hangs in the air afterwards.", test_soak, NULL, NULL);
	lrg_substance_test_register_option ("soak", "thickness", "m", 0.01, 1e-4, 1.0, "how thick the piece is");
	lrg_substance_test_register_option ("soak", "under-water", "s", 3600.0, 1.0, 3.2e7, "how long it lies in water");
	lrg_substance_test_register_option ("soak", "temperature", "K", 293.15, 274.0, 340.0, "of the air it dries in");
	lrg_substance_test_register_option ("soak", "humidity", "%", 50.0, 0.0, 95.0, "of that air");
	lrg_substance_test_register_option ("soak", "wind", "m/s", 0.2, 0.0, 40.0, "of that air");

	lrg_substance_test_register ("scratch", "Scratch", "The harder one of two is drawn over the other with its point, then they are rubbed on each other.", test_scratch, NULL, NULL);
	lrg_substance_test_register_word ("scratch", "against", "hard-steel", NULL, "the other material");
	lrg_substance_test_register_option ("scratch", "press", "N", 10.0, 0.01, 1e4, "how hard it is pressed on");
	lrg_substance_test_register_option ("scratch", "point", "m", 1e-4, 1e-6, 0.01, "how round its point is");
	lrg_substance_test_register_option ("scratch", "way", "m", 1000.0, 0.1, 1e6, "how far they are rubbed");
	lrg_substance_test_register_option ("scratch", "temperature", "K", 293.15, 20.0, 3000.0, "how warm it is");

	_lrg_substance_bench_register_time ();
	_lrg_soft_bench_register ();
}
