/* test-strike.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One blow between two things, and nails that are driven: against what was measured,
 * and that the energy adds up, that nobody is first, and that no pair has a rule of its
 * own.  What each measurement may be off by was set before the first run, from the
 * scatter of the measurement; docs/modules/substance/striking.org says how.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define KGF 9.80665

static LrgSubstance *
of (const gchar *name)
{
	LrgSubstance *substance = lrg_substance_library_get (lrg_substance_library_get_default (), name, NULL);

	g_assert_nonnull (substance);
	return substance;
}

static gdouble
density_of (const gchar *name)
{
	return lrg_substance_ask (of (name), "density", NAN, 0.0, 0.0);
}

/* a hammer as heavy as it is large: 40 x 40 x 100 mm */
static void
hammer_of (LrgStriker  *hammer,
           const gchar *name)
{
	lrg_striker_init (hammer, LRG_STRIKER_LUMP, NULL, NULL, 0.04, 0.1, density_of (name) * 0.04 * 0.04 * 0.1);
	lrg_striker_set_substance (hammer, of (name));
}

static void
ball_of (LrgStriker  *ball,
         const gchar *name,
         gdouble      diameter,
         gdouble      temperature)
{
	lrg_striker_init (ball, LRG_STRIKER_LUMP, (LrgSubstanceAskFunc) lrg_substance_ask, of (name), diameter, diameter,
	                  density_of (name) * G_PI / 6.0 * diameter * diameter * diameter);
	ball->nose = LRG_LOAD_NOSE_ROUND;
	ball->temperature = temperature;
}

/* a nail in ponderosa pine, 80 x 3.1 mm */
static LrgDriven *
nail_of (const gchar *name,
         gdouble      depth)
{
	g_autoptr(LrgStuff) own = lrg_stuff_find (name);
	g_autoptr(LrgStuff) pine = lrg_stuff_find ("pine");
	LrgDriven          *nail = lrg_driven_new (own, 0.0031, 0.08);

	g_assert_true (lrg_driven_add_layer (nail, pine, 0.02, FALSE));
	g_assert_true (lrg_driven_add_layer (nail, pine, 0.1, FALSE));
	lrg_driven_set_depth (nail, depth);
	return nail;
}

/* what came is what went, to the last digits */
static void
adds_up (const LrgStrike *strike)
{
	gdouble parts[5];
	gdouble all = lrg_strike_get_energy (strike, &parts[0], &parts[1], &parts[2], &parts[3], &parts[4]);
	gdouble ways[2] = { 0.0, 0.0 };
	guint   i;

	for (i = 0; i < 5; i++)
		g_assert_cmpfloat (parts[i], >=, 0.0);
	g_assert_cmpfloat_with_epsilon (parts[0] + parts[1] + parts[2] + parts[3] + parts[4], all, 1e-9 * MAX (all, 1e-9));
	for (i = 0; i < lrg_strike_get_n_ways (strike); i++)
	{
		const LrgStrikeWay *way = lrg_strike_get_way (strike, i);

		g_assert_cmpuint (way->side, <, 2);
		g_assert_true (way->happened || way->took == 0.0);
		ways[way->side] += way->took;
	}
	g_assert_null (lrg_strike_get_way (strike, i));
	g_assert_cmpfloat_with_epsilon (ways[0], parts[1], 1e-9 * MAX (all, 1e-9));
	g_assert_cmpfloat_with_epsilon (ways[1], parts[2], 1e-9 * MAX (all, 1e-9));
	g_assert_cmpfloat (lrg_strike_get_force (strike), >=, 0.0);
	g_assert_cmpfloat (lrg_strike_get_time (strike), >=, 0.0);
	g_assert_cmpfloat (lrg_strike_get_radius (strike), >=, 0.0);
}

/* ==========================================================================
 * Measured
 * ========================================================================== */

/* Arima, Hayamura and Maruyama 1989: nails pressed slowly into hem-fir.  The two
 * constants are read off their figures 4 (N38) and 8 (CN50); these are other nails. */
static void
test_nail_force (void)
{
	static const struct
	{
		const gchar *name;
		gdouble      diameter;
		gdouble      point;
		gdouble      density;
		gdouble      depth;
		gdouble      kgf;
		const gchar *figure;
	} tests[] = {
		{ "CN75", 0.00376, 0.0065, 400.0, 0.06, 210.0, "figure 5" },
		{ "CN75", 0.00376, 0.0065, 500.0, 0.06, 345.0, "figure 5" },
		{ "CN75", 0.00376, 0.0065, 600.0, 0.06, 480.0, "figure 5" },
		{ "CN65", 0.00333, 0.006, 450.0, 0.047, 228.0, "figure 1" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (tests); i++)
	{
		g_autoptr(LrgStuff)  steel = lrg_stuff_find ("nail-wire");
		g_autoptr(LrgStuff)  fir = lrg_stuff_find ("pine");
		g_autoptr(LrgDriven) nail = lrg_driven_new (steel, tests[i].diameter, 0.09);
		g_autofree gchar    *what = g_strdup_printf ("Force to press a nail %s %.0f mm into hem-fir of %.2f kg/l", tests[i].name, 1e3 * tests[i].depth, 1e-3 * tests[i].density);
		g_autofree gchar    *source = g_strdup_printf ("Arima et al. 1989, %s, measured", tests[i].figure);

		lrg_stuff_set_number (fir, "density", tests[i].density);
		g_assert_true (lrg_driven_set_number (nail, "point", tests[i].point));
		g_assert_true (lrg_driven_add_layer (nail, fir, 0.2, FALSE));
		physics_check ("blows", what, source, "N", KGF * tests[i].kgf, lrg_driven_get_resistance (nail, tests[i].depth, 0.0), 0.15 * KGF * tests[i].kgf);
	}
}

/* Kirk, The Shot Peener, summer 2004: balls dropped on mild steel of 213.7 kg/mm2 */
static void
test_dent (void)
{
	LrgStriker          ball;
	LrgStriker          floor;
	gdouble             motion;
	gdouble             all;
	guint               i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgStrike) strike = NULL;

		ball_of (&ball, "hard-steel", i == 0 ? 0.01746 : 0.00194, 293.15);
		if (i == 0)
			ball.mass = 7860.0 * G_PI / 6.0 * pow (0.01746, 3.0);
		else
			ball.mass = 0.01795;
		lrg_striker_init (&floor, LRG_STRIKER_LUMP, NULL, NULL, 0.1, 0.05, 0.0);
		floor.backed = TRUE;
		{
			LrgStriker *copy = lrg_striker_copy (&floor);

			g_assert_cmpfloat (copy->width, ==, 0.1);
			lrg_striker_free (copy);
		}
		{
			/* 120 HB is what the library has; the plate of the test was harder */
			g_autoptr(LrgSubstance) harder = lrg_substance_new_from_data (lrg_substance_library_get_default (), "harder", "type: material\nbased-on: mild-steel\nhardness: 2095.7 MPa\n", -1, NULL);

			g_assert_nonnull (harder);
			lrg_striker_set_substance (&floor, harder);
			strike = lrg_strike_new (&ball, &floor, i == 0 ? 1.98 : 1.985, NULL);
		}
		adds_up (strike);
		g_assert_null (lrg_strike_find_way (strike, 0, "dent"));
		g_assert_nonnull (lrg_strike_find_way (strike, 1, "dent"));
		if (i == 0)
		{
			physics_check ("blows", "Dent a steel ball of 17.46 mm at 1.98 m/s leaves in mild steel", "Kirk 2004, measured", "mm", 1.064, 2e3 * lrg_strike_get_radius (strike), 0.25 * 1.064);
			all = lrg_strike_get_energy (strike, &motion, NULL, NULL, NULL, NULL);
			g_test_message ("the ball loses %.2f of its energy", 1.0 - motion / all);
			physics_off ("blows", "Share of its energy that ball loses", "Kirk 2004, measured", "1", 0.75, 1.0 - motion / all, 0.15, 0.4);
		}
		else
			/* he gets 0.691 by his own rule: under a heavy tup a third of the energy makes the dent */
			physics_off ("blows", "Dent of a ball of 1.94 mm under 18 g dropped 0.2 m on it", "Kirk 2004, measured", "mm", 0.523, 2e3 * lrg_strike_get_radius (strike), 0.35 * 0.523, 0.5 * 0.523);
	}
}

/* the slowest blow at which @seen says yes */
static gdouble
slowest (gdouble   diameter,
         gdouble   temperature,
         gboolean (*seen) (const LrgStrike *strike,
                           gdouble          diameter))
{
	gdouble low = 0.01;
	gdouble high = 100.0;
	guint   i;

	for (i = 0; i < 40; i++)
	{
		const gdouble        speed = sqrt (low * high);
		LrgStriker           ball;
		LrgStriker           block;
		g_autoptr(LrgStrike) strike = NULL;

		ball_of (&ball, "ice", diameter, temperature);
		lrg_striker_init (&block, LRG_STRIKER_LUMP, NULL, NULL, 0.12, 0.13, 1.293);
		lrg_striker_set_substance (&block, of ("ice"));
		block.temperature = temperature;
		strike = lrg_strike_new (&ball, &block, speed, NULL);
		if (seen (strike, diameter))
			high = speed;
		else
			low = speed;
	}
	return low;
}

static gboolean
is_cracked (const LrgStrike *strike,
            gdouble          diameter)
{
	(void) diameter;
	return lrg_strike_find_way (strike, 0, "crack") != NULL;
}

/* A twentieth of it comes off: a piece as wide as the root of that, to the third, of the ball */
static gboolean
is_chipped (const LrgStrike *strike,
            gdouble          diameter)
{
	LrgFailureMark mark;

	return lrg_strike_fill_mark (strike, 0, &mark) && mark.crack_length >= cbrt (0.05) * diameter;
}

static void
test_ice_balls (void)
{
	physics_check ("blows", "Speed at which a ball of ice of 2.8 mm cracks on ice at -12 C", "Higa et al. 1998, by Hill et al. 2015, fitted to it", "m/s",
	               1.24, slowest (0.0028, 261.0, is_cracked), 0.1);
	physics_check ("blows", "The same of a ball of 8 mm", "Higa et al. 1998, by Hill et al. 2015, measured", "m/s", 0.702, slowest (0.008, 261.0, is_cracked), 0.5 * 0.702);
	physics_check ("blows", "Speed at which a ball of ice of 20 mm loses a twentieth on ice at -17 C", "Deckers and Teiser 2016, measured", "m/s", 2.92, slowest (0.02, 255.8, is_chipped), 0.5 * 2.92);
}

/* ==========================================================================
 * Hammers and nails
 * ========================================================================== */

/* What the user of a hammer knows, without a word about any pair in the code. */
static void
test_hammers (void)
{
	static const gchar *const hammers[] = { "ice", "cast-iron", "beech", "rubber" };
	gdouble went[4];
	guint   i;

	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgDriven) nail = nail_of ("nail-wire", 0.02);
		g_autoptr(LrgStrike) strike = NULL;
		LrgStriker           hammer;

		hammer_of (&hammer, hammers[i]);
		strike = lrg_driven_strike (nail, &hammer, 5.0, 0.0, 0.0);
		adds_up (strike);
		went[i] = lrg_driven_get_depth (nail) - 0.02;
		g_test_message ("%s, %.2f kg: the nail goes %.1f mm, %.0f N, %s", hammers[i], hammer.mass, 1e3 * went[i], lrg_strike_get_force (strike),
		                lrg_strike_is_broken (strike, 0) ? "the hammer breaks" : "the hammer stays whole");
		g_assert_cmpint (lrg_strike_is_broken (strike, 0), ==, i == 0);
		g_assert_false (lrg_strike_is_broken (strike, 1));
		g_assert_cmpfloat (lrg_driven_get_bend (nail), ==, 0.0);
		g_assert_cmpuint (lrg_driven_get_blows (nail), ==, 1);
		if (i == 0)
		{
			LrgFailureMark mark;

			g_assert_true (lrg_strike_fill_mark (strike, 0, &mark));
			g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_SHATTER);
			g_assert_true (mark.through);
			g_assert_cmpfloat (mark.back_mass, >, 0.9 * hammer.mass);
			/* and what is left of it goes on */
			g_assert_cmpfloat (lrg_strike_get_speed_after (strike), >, 0.0);
		}
		else
			g_assert_cmpfloat (lrg_strike_get_speed_after (strike), <, 0.0);
	}
	g_assert_cmpfloat (went[0], <, 0.0005);
	g_assert_cmpfloat (went[1], >, 0.005);
	g_assert_cmpfloat (went[1], >, 5.0 * went[2]);
	g_assert_cmpfloat (went[2], >=, went[3]);
	g_assert_cmpfloat (went[3], <, 0.001);
}

/* and the other way round: an icicle under an iron hammer */
static void
test_ice_nail (void)
{
	g_autoptr(LrgStuff)  ice = lrg_stuff_find ("ice");
	g_autoptr(LrgStuff)  pine = lrg_stuff_find ("pine");
	g_autoptr(LrgDriven) nail = lrg_driven_new (ice, 0.0031, 0.08);
	g_autoptr(LrgStrike) strike = NULL;
	LrgStriker           hammer;

	lrg_driven_add_layer (nail, pine, 0.1, FALSE);
	lrg_driven_set_depth (nail, 0.02);
	hammer_of (&hammer, "cast-iron");
	strike = lrg_driven_strike (nail, &hammer, 5.0, 0.0, 0.0);
	adds_up (strike);
	g_assert_true (lrg_strike_is_broken (strike, 1));
	g_assert_false (lrg_strike_is_broken (strike, 0));
	g_assert_cmpfloat (lrg_driven_get_depth (nail) - 0.02, <, 0.001);
}

/* Aslant, a nail bends by what its steel bears. */
static void
test_aslant (void)
{
	static const gchar *const steels[] = { "mild-steel", "nail-wire", "hard-steel" };
	gdouble bends[3];
	gdouble straight[3];
	guint   i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgDriven) nail = nail_of (steels[i], 0.03);
		g_autoptr(LrgDriven) other = nail_of (steels[i], 0.03);
		g_autoptr(LrgStrike) strike = NULL;
		g_autoptr(LrgStrike) again = NULL;
		LrgStriker           hammer;
		LrgStriker           own;

		hammer_of (&hammer, "cast-iron");
		strike = lrg_driven_strike (other, &hammer, 4.5, 0.0, 0.0);
		adds_up (strike);
		straight[i] = lrg_driven_get_bend (other);
		lrg_driven_fill_striker (nail, 4.5, &own);
		g_assert_cmpint (own.form, ==, LRG_STRIKER_ROD);
		g_assert_cmpfloat (own.gives, >, 0.0);
		again = lrg_driven_strike (nail, &hammer, 4.5, 28.0 * G_PI / 180.0, 0.0);
		adds_up (again);
		bends[i] = lrg_driven_get_bend (nail);
		g_test_message ("%s: bent by %.0f degrees, in by %.1f mm, %s; straight by %.0f", steels[i], bends[i] * 180.0 / G_PI, 1e3 * (lrg_driven_get_depth (nail) - 0.03),
		                lrg_driven_is_snapped (nail) ? "snapped" : "whole", straight[i] * 180.0 / G_PI);
		/* mild steel is too soft for that much of it to stand out, straight or not */
		if (i > 0)
			g_assert_cmpfloat (straight[i], ==, 0.0);
	}
	g_assert_cmpfloat (bends[0], >=, bends[1]);
	g_assert_cmpfloat (bends[1], >, bends[2]);
}

static void
test_driven_home (void)
{
	g_autoptr(LrgDriven)   nail = nail_of ("nail-wire", 0.0);
	g_autoptr(LrgFastened) none = lrg_driven_make_fastened (nail);
	g_autoptr(LrgFastened) joint = NULL;
	LrgStriker             hammer;
	gdouble                last = 0.0;
	gdouble                hold;
	guint                  i;

	g_assert_null (none);
	g_assert_cmpfloat (lrg_driven_get_hold (nail), ==, 0.0);
	hammer_of (&hammer, "cast-iron");
	hammer.mass = 0.5;
	for (i = 0; i < 40 && !lrg_driven_is_home (nail); i++)
	{
		g_autoptr(LrgStrike) strike = lrg_driven_strike (nail, &hammer, 5.0, 0.0, 0.0);
		const gdouble        depth = lrg_driven_get_depth (nail);

		adds_up (strike);
		g_test_message ("blow %u: %.1f mm, %.0f N to go on, %.0f N to pull it", i + 1, 1e3 * depth, lrg_driven_get_resistance (nail, depth, 0.0), lrg_driven_get_hold (nail));
		g_assert_cmpfloat (depth, >, last);
		last = depth;
	}
	g_assert_true (lrg_driven_is_home (nail));
	g_assert_cmpfloat (lrg_driven_get_free_length (nail), <, 1e-6);
	g_assert_cmpuint (lrg_driven_get_blows (nail), ==, i);
	g_assert_cmpuint (i, >, 4);
	g_assert_cmpuint (i, <, 40);
	g_assert_false (lrg_driven_is_split (nail));

	/* now it is a nail like any other, and holds as one */
	joint = lrg_driven_make_fastened (nail);
	g_assert_nonnull (joint);
	g_assert_cmpuint (lrg_fastened_get_count (joint), ==, 1);
	{
		g_autoptr(LrgFastening) usual = lrg_fastening_new ("nail");
		g_autoptr(LrgStuff)     pine = lrg_stuff_find ("pine");
		g_autoptr(LrgFastened)  same = lrg_fastened_new (usual, pine, 0.02, pine, 0.1);

		lrg_fastened_set_layout (same, 1, 1, 0.0124, 0.0124);
		g_assert_cmpfloat_with_epsilon (lrg_fastened_get_strength (joint, TRUE), lrg_fastened_get_strength (same, TRUE), 0.01 * lrg_fastened_get_strength (same, TRUE));
		g_assert_cmpfloat_with_epsilon (lrg_fastened_get_strength (joint, FALSE), lrg_fastened_get_strength (same, FALSE), 0.05 * lrg_fastened_get_strength (same, FALSE));
	}
	hold = lrg_driven_get_hold (nail);
	physics_check ("blows", "Force to pull a nail of 3.1 mm out of 80 mm of pine", "the rule itself: Wood Handbook 2010, eq. 8-1", "N", 54.12 * pow (0.448, 2.5) * 3.1 * 80.0, hold, 1.0);
	g_assert_cmpfloat (lrg_driven_pull (nail, 0.9 * hold), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_driven_pull (nail, 1.1 * hold), 0.08, 1e-6);
	g_assert_cmpfloat (lrg_driven_get_depth (nail), ==, 0.0);
}

/* a nail that is half in holds half as much */
static void
test_layers (void)
{
	g_autoptr(LrgStuff)  steel = lrg_stuff_find ("nail-wire");
	g_autoptr(LrgStuff)  sheet = lrg_stuff_find ("mild-steel");
	g_autoptr(LrgStuff)  pine = lrg_stuff_find ("pine");
	g_autoptr(LrgStuff)  brick = lrg_stuff_find ("brick");
	g_autoptr(LrgStuff)  soil = lrg_stuff_find ("soil");
	g_autoptr(LrgStuff)  oak = lrg_stuff_find ("oak");
	g_autoptr(LrgDriven) through = lrg_driven_new (steel, 0.0031, 0.08);
	g_autoptr(LrgDriven) end = lrg_driven_new (steel, 0.0031, 0.08);
	g_autoptr(LrgDriven) wall = lrg_driven_new (steel, 0.0031, 0.05);
	g_autoptr(LrgDriven) stake = lrg_driven_new (oak, 0.04, 0.6);
	g_autoptr(LrgDriven) drilled = nail_of ("nail-wire", 0.04);
	g_autoptr(LrgDriven) plain = nail_of ("nail-wire", 0.04);
	g_autoptr(LrgStrike) strike = NULL;
	LrgStriker           hammer;
	guint                i;

	/* a thin sheet, then wood: one blow gets into both */
	g_assert_true (lrg_driven_add_layer (through, sheet, 0.0008, FALSE));
	g_assert_true (lrg_driven_add_layer (through, pine, 0.1, FALSE));
	hammer_of (&hammer, "cast-iron");
	strike = lrg_driven_strike (through, &hammer, 5.0, 0.0, 0.0);
	adds_up (strike);
	g_assert_cmpfloat (lrg_driven_get_depth (through), >, 0.005);
	g_test_message ("through 0.8 mm of steel %.1f mm into pine", 1e3 * lrg_driven_get_depth (through));

	g_assert_true (lrg_driven_add_layer (end, pine, 0.1, TRUE));
	g_assert_cmpfloat (lrg_driven_get_resistance (end, 0.07, 0.0), <, 0.8 * lrg_driven_get_resistance (plain, 0.07, 0.0));
	g_assert_true (lrg_driven_set_number (drilled, "hole", 0.0025));
	g_assert_cmpfloat (lrg_driven_get_resistance (drilled, 0.04, 0.0), <, 0.5 * lrg_driven_get_resistance (plain, 0.04, 0.0));
	/* faster is harder */
	g_assert_cmpfloat (lrg_driven_get_resistance (plain, 0.04, 5.0), >, 1.1 * lrg_driven_get_resistance (plain, 0.04, 0.0));

	/* brick bends a wire nail that is struck hard, sooner than it lets it in */
	g_assert_true (lrg_driven_add_layer (wall, brick, 0.1, FALSE));
	g_assert_true (lrg_driven_add_layer (stake, soil, 1.0, FALSE));
	g_assert_cmpfloat (lrg_driven_get_resistance (wall, 0.03, 0.0), >, 0.0);
	g_assert_cmpfloat (lrg_driven_get_hold (stake), ==, 0.0);
	lrg_driven_set_depth (stake, 0.3);
	g_assert_cmpfloat (lrg_driven_get_hold (stake), >, 0.0);
	g_test_message ("a stake of 4 cm, 30 cm in soil: %.0f N to go on, %.0f N to come out", lrg_driven_get_resistance (stake, 0.3, 0.0), lrg_driven_get_hold (stake));
	for (i = 1; i < LRG_DRIVEN_MAX_LAYERS; i++)
		g_assert_true (lrg_driven_add_layer (stake, soil, 0.1, FALSE));
	g_assert_false (lrg_driven_add_layer (stake, soil, 0.1, FALSE));
}

static void
test_splits (void)
{
	g_autoptr(LrgDriven) near = nail_of ("nail-wire", 0.0);
	g_autoptr(LrgDriven) drilled = nail_of ("nail-wire", 0.0);
	LrgStriker           hammer;
	guint                i;

	hammer_of (&hammer, "cast-iron");
	g_assert_true (lrg_driven_set_number (near, "end-distance", 0.01));
	g_assert_true (lrg_driven_set_number (drilled, "end-distance", 0.01));
	g_assert_true (lrg_driven_set_number (drilled, "hole", 0.0025));
	for (i = 0; i < 4; i++)
	{
		lrg_strike_free (lrg_driven_strike (near, &hammer, 3.0, 0.0, 0.0));
		lrg_strike_free (lrg_driven_strike (drilled, &hammer, 3.0, 0.0, 0.0));
	}
	g_assert_true (lrg_driven_is_split (near));
	g_assert_false (lrg_driven_is_split (drilled));
}

static void
test_numbers (void)
{
	g_autoptr(LrgDriven) nail = nail_of ("nail-wire", 0.0);

	g_assert_cmpfloat (lrg_driven_get_number (nail, "diameter"), ==, 0.0031);
	g_assert_cmpfloat (lrg_driven_get_number (nail, "length"), ==, 0.08);
	g_assert_cmpfloat_with_epsilon (lrg_driven_get_number (nail, "head"), 0.007, 1e-9);
	g_assert_true (lrg_driven_set_number (nail, "head", 0.01));
	g_assert_cmpfloat (lrg_driven_get_number (nail, "head"), ==, 0.01);
	g_assert_true (lrg_driven_set_number (nail, "head", NAN));
	g_assert_cmpfloat_with_epsilon (lrg_driven_get_number (nail, "head"), 0.007, 1e-9);
	g_assert_false (lrg_driven_set_number (nail, "colour", 1.0));
	g_assert_true (isnan (lrg_driven_get_number (nail, "colour")));
	lrg_driven_set_bend (nail, 3.0);
	g_assert_cmpfloat (lrg_driven_get_bend (nail), ==, 0.5 * G_PI);
	lrg_driven_set_bend (nail, 0.1);
	g_assert_cmpfloat (lrg_driven_get_bend (nail), ==, 0.1);
	/* a setting of the game counts for it */
	{
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		const gdouble         before = lrg_driven_get_resistance (nail, 0.05, 0.0);

		g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (world)), "striking: {nail-rubs: 0}", NULL));
		lrg_driven_set_thing (nail, G_OBJECT (world));
		g_assert_cmpfloat (lrg_driven_get_resistance (nail, 0.05, 0.0), <, 0.6 * before);
	}
	g_assert_cmpfloat (lrg_driven_get_resistance (nail, 0.05, 0.0), >, 100.0);
}

static void
test_saved (void)
{
	g_autoptr(LrgDriven)      nail = nail_of ("nail-wire", 0.03);
	g_autoptr(LrgDriven)      other = nail_of ("nail-wire", 0.0);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) read = NULL;
	g_autoptr(LrgStateBuffer) torn = NULL;
	g_autoptr(GError)         error = NULL;
	const guint8             *data;
	gsize                     size;
	LrgStriker                hammer;

	hammer_of (&hammer, "cast-iron");
	lrg_strike_free (lrg_driven_strike (nail, &hammer, 1.7, 0.0, 0.003));
	g_assert_cmpfloat (lrg_driven_get_bend (nail), >, 0.0);
	lrg_driven_save_state (nail, buffer);
	data = lrg_state_buffer_get_data (buffer, &size);
	torn = lrg_state_buffer_new_from_data (data, size / 2);
	g_assert_false (lrg_driven_load_state (other, torn, &error));
	g_assert_nonnull (error);
	g_assert_cmpfloat (lrg_driven_get_depth (other), ==, 0.0);
	g_clear_error (&error);
	read = lrg_state_buffer_new_from_data (data, size);
	g_assert_true (lrg_driven_load_state (other, read, &error));
	g_assert_no_error (error);
	/* and from there on both are the same to the bit */
	{
		g_autoptr(LrgStrike) a = lrg_driven_strike (nail, &hammer, 2.0, 0.0, 0.001);
		g_autoptr(LrgStrike) b = lrg_driven_strike (other, &hammer, 2.0, 0.0, 0.001);

		g_assert_cmpfloat (lrg_strike_get_force (a), ==, lrg_strike_get_force (b));
		g_assert_cmpfloat (lrg_driven_get_depth (nail), ==, lrg_driven_get_depth (other));
		g_assert_cmpfloat (lrg_driven_get_bend (nail), ==, lrg_driven_get_bend (other));
	}
}

/* ==========================================================================
 * Any two
 * ========================================================================== */

/* Whoever is asked first, it is the same to the bit; and all of it adds up. */
static void
test_pairs (void)
{
	static const gchar *const all[] = { "ice", "cast-iron", "mild-steel", "hard-steel", "pine", "oak", "rubber", "brick", "granite", "window-glass", "tempered-glass", "porcelain", "lead", "cork", "polystyrene", "concrete" };
	static const gdouble speeds[] = { 0.0, 0.2, 3.0, 40.0 };
	guint i;
	guint j;
	guint k;
	guint s;

	for (i = 0; i < G_N_ELEMENTS (all); i++)
		for (j = 0; j < G_N_ELEMENTS (all); j++)
			for (k = 0; k < 9; k++)
				for (s = 0; s < G_N_ELEMENTS (speeds); s++)
				{
					LrgStriker           a;
					LrgStriker           b;
					g_autoptr(LrgStrike) one = NULL;
					g_autoptr(LrgStrike) two = NULL;
					gdouble              first[4];

					lrg_striker_init (&a, LRG_STRIKER_LUMP, NULL, NULL, 0.06, 0.08, 0.7);
					lrg_striker_set_substance (&a, of (all[i]));
					a.nose = (LrgLoadNose) (k % 3);
					lrg_striker_init (&b, (LrgStrikerForm) (k / 3), NULL, NULL, k / 3 == 2 ? 0.01 : 0.4, k / 3 == 1 ? 0.004 : 0.1, k == 4 ? 2.0 : 0.0);
					lrg_striker_set_substance (&b, of (all[j]));
					b.held = k % 2 == 0;
					one = lrg_strike_new (&a, &b, speeds[s], NULL);
					two = lrg_strike_new (&b, &a, speeds[s], NULL);
					adds_up (one);
					g_assert_cmpfloat (lrg_strike_get_force (one), ==, lrg_strike_get_force (two));
					g_assert_cmpfloat (lrg_strike_get_speed_after (one), ==, lrg_strike_get_speed_after (two));
					g_assert_cmpfloat (lrg_strike_get_energy (one, &first[0], &first[1], &first[2], NULL, NULL), ==, lrg_strike_get_energy (two, &first[0], &first[3], NULL, NULL, NULL));
					g_assert_cmpfloat (first[2], ==, first[3]);
					g_assert_cmpint (lrg_strike_is_broken (one, 0), ==, lrg_strike_is_broken (two, 1));
					g_assert_cmpint (lrg_strike_is_broken (one, 1), ==, lrg_strike_is_broken (two, 0));
					{
						LrgFailureMark mark;
						LrgFailureMark other;

						if (lrg_strike_fill_mark (one, 1, &mark))
						{
							g_assert_true (lrg_strike_fill_mark (two, 0, &other));
							g_assert_cmpstr (mark.name, ==, other.name);
							g_assert_cmpfloat (mark.dent_depth, ==, other.dent_depth);
							g_assert_cmpfloat (mark.crack_length, ==, other.crack_length);
							g_assert_cmpfloat_with_epsilon (mark.energy_layer + mark.energy_projectile + mark.energy_pieces + mark.energy_out, mark.energy_in, 1e-9 * MAX (mark.energy_in, 1e-9));
						}
					}
				}
}

/* The harder a blow, the more force and the more damage: nothing jumps back. */
static void
test_grows (void)
{
	LrgStriker a;
	LrgStriker b;
	gdouble    last = 0.0;
	guint      i;

	hammer_of (&a, "cast-iron");
	lrg_striker_init (&b, LRG_STRIKER_LUMP, NULL, NULL, 0.2, 0.2, 0.0);
	lrg_striker_set_substance (&b, of ("mild-steel"));
	a.nose = LRG_LOAD_NOSE_ROUND;
	for (i = 1; i < 200; i++)
	{
		g_autoptr(LrgStrike) strike = lrg_strike_new (&a, &b, 0.05 * i, NULL);

		g_assert_cmpfloat (lrg_strike_get_force (strike), >=, last * (1.0 - 1e-9));
		last = lrg_strike_get_force (strike);
	}
}

/* what one would say without a table: pots, bottles, bricks */
static void
test_what_breaks (void)
{
	static const struct
	{
		const gchar *plate;
		gdouble      thick;
		const gchar *comes;
		gdouble      speed;
		gboolean     breaks;
	} tests[] = {
		{ "window-glass", 0.004, "cast-iron", 5.0, TRUE },
		{ "bottle-glass", 0.003, "pine", 6.0, TRUE },
		{ "window-glass", 0.004, "rubber", 0.3, FALSE },
		{ "tile", 0.006, "cast-iron", 5.0, TRUE },
		{ "tempered-glass", 0.006, "pine", 1.0, FALSE },
		{ "pine", 0.02, "ice", 3.0, FALSE },
		{ "mild-steel", 0.002, "brick", 5.0, FALSE }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (tests); i++)
	{
		LrgStriker           plate;
		LrgStriker           comes;
		g_autoptr(LrgStrike) strike = NULL;

		lrg_striker_init (&plate, LRG_STRIKER_PLATE, NULL, NULL, 0.2, tests[i].thick, 0.0);
		lrg_striker_set_substance (&plate, of (tests[i].plate));
		hammer_of (&comes, tests[i].comes);
		comes.nose = LRG_LOAD_NOSE_ROUND;
		strike = lrg_strike_new (&plate, &comes, tests[i].speed, NULL);
		adds_up (strike);
		g_test_message ("%s on %.0f mm of %s at %.1f m/s: %.0f N, %s", tests[i].comes, 1e3 * tests[i].thick, tests[i].plate, tests[i].speed, lrg_strike_get_force (strike),
		                lrg_strike_is_broken (strike, 0) ? "it breaks" : "it holds");
		g_assert_cmpint (lrg_strike_is_broken (strike, 0), ==, tests[i].breaks);
	}
}

/* ==========================================================================
 * A game's own
 * ========================================================================== */

static gboolean
rings (const LrgStrikeCase *about,
       LrgStrikeWay        *way,
       gpointer             user_data)
{
	guint *asked = user_data;

	(*asked)++;
	g_assert_cmpfloat (about->radius, >, 0.0);
	g_assert_cmpfloat (lrg_strike_case_get_pressure (about), >, 0.0);
	g_assert_cmpfloat (lrg_strike_case_get_pressure (about), ==, about->pressure);
	{
		/* a binding copies what it is given */
		LrgStrikeCase *copy = g_boxed_copy (LRG_TYPE_STRIKE_CASE, about);

		g_assert_cmpfloat (lrg_strike_case_get_pressure (copy), ==, about->pressure);
		g_boxed_free (LRG_TYPE_STRIKE_CASE, copy);
	}
	g_assert_cmpfloat (lrg_strike_case_ask (about, "no-such-thing", 0.0, 7.0), ==, 7.0);
	if (!(lrg_strike_case_ask (about, "density", 0.0, 0.0) > 7000.0))
		return FALSE;
	way->way = LRG_FAILURE_WAY_OTHER;
	way->force = 10.0;
	way->travel = 1.0;
	return TRUE;
}

static void
forget (gpointer data)
{
	*(guint *) data = 1000;
}

static void
test_own_way (void)
{
	guint                asked = 0;
	LrgStriker           a;
	LrgStriker           b;
	g_auto(GStrv)        before = lrg_strike_list ();
	g_auto(GStrv)        with = NULL;
	g_autoptr(LrgStrike) strike = NULL;
	g_autoptr(LrgStrike) copy = NULL;
	const LrgStrikeWay  *way;

	g_assert_true (g_strv_contains ((const gchar *const *) before, "buckle"));
	lrg_strike_register ("rings", rings, &asked, forget);
	with = lrg_strike_list ();
	g_assert_cmpuint (g_strv_length (with), ==, g_strv_length (before) + 1);
	hammer_of (&a, "ice");
	hammer_of (&b, "cast-iron");
	strike = lrg_strike_new (&a, &b, 1.0, NULL);
	g_assert_cmpuint (asked, ==, 2);
	copy = lrg_strike_copy (strike);
	way = lrg_strike_find_way (copy, 1, "rings");
	g_assert_nonnull (way);
	g_assert_cmpfloat (lrg_strike_get_force (copy), ==, 10.0);
	g_assert_cmpfloat_with_epsilon (way->took, lrg_strike_get_energy (copy, NULL, NULL, NULL, NULL, NULL), 0.01);
	adds_up (copy);
	g_assert_true (lrg_strike_unregister ("rings"));
	g_assert_false (lrg_strike_unregister ("rings"));
	g_assert_cmpuint (asked, ==, 1000);
	g_assert_true (lrg_strike_unregister ("split"));
	lrg_strike_restore ();
	{
		g_auto(GStrv) after = lrg_strike_list ();

		g_assert_true (g_strv_equal ((const gchar *const *) before, (const gchar *const *) after));
	}
}

/* the factor of the part: harder blows, by their energy */
static void
test_factor (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(LrgStrike)  one = NULL;
	g_autoptr(LrgStrike)  two = NULL;
	LrgStriker            a;
	LrgStriker            b;
	guint                 i;

	hammer_of (&a, "cast-iron");
	lrg_striker_init (&b, LRG_STRIKER_LUMP, NULL, NULL, 0.2, 0.2, 0.0);
	lrg_striker_set_substance (&b, of ("pine"));
	lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (world)), "striking", 2.0);
	one = lrg_strike_new (&a, &b, 2.0, NULL);
	two = lrg_strike_new (&a, &b, 2.0, G_OBJECT (world));
	g_assert_cmpfloat_with_epsilon (lrg_strike_get_energy (two, NULL, NULL, NULL, NULL, NULL), 2.0 * lrg_strike_get_energy (one, NULL, NULL, NULL, NULL, NULL), 1e-9);
	adds_up (two);
	/* it is a part like the others: known, off, with a cost and settings that say what they are */
	g_assert_false (lrg_substance_part_is_on (G_OBJECT (world), "striking"));
	{
		g_autofree gchar *cost = lrg_substance_part_describe_cost ("striking");

		g_assert_nonnull (cost);
	}
	{
		g_auto(GStrv) settings = lrg_substance_part_list_settings ("striking");

		g_assert_cmpuint (g_strv_length (settings), >, 20);
		for (i = 0; settings[i] != NULL; i++)
		{
			g_autofree gchar *says = lrg_substance_part_describe ("striking", settings[i]);

			g_assert_nonnull (says);
		}
	}
	g_assert_cmpstr (g_type_name (LRG_TYPE_STRIKER_FORM), ==, "LrgStrikerForm");
	g_assert_true (G_TYPE_IS_BOXED (LRG_TYPE_STRIKER) && G_TYPE_IS_BOXED (LRG_TYPE_STRIKE) && G_TYPE_IS_BOXED (LRG_TYPE_STRIKE_WAY) && G_TYPE_IS_BOXED (LRG_TYPE_STRIKE_CASE));
}

/* nonsense does no harm */
static void
test_nonsense (void)
{
	static const gdouble odd[] = { NAN, -1.0, 0.0, 1e300, INFINITY };
	guint i;
	guint k;

	for (i = 0; i < G_N_ELEMENTS (odd); i++)
		for (k = 0; k < 14; k++)
		{
			LrgStriker           a;
			LrgStriker           b;
			g_autoptr(LrgStrike) strike = NULL;
			gdouble             *numbers[] = { &a.width, &a.height, &a.thickness, &a.radius, &a.mass, &a.temperature, &a.wetness, &a.free_length, &a.lean, &a.offset, &a.gives, &a.gives_rise, &a.seat, &a.loose };

			lrg_striker_init (&a, (LrgStrikerForm) (k % 3), NULL, NULL, 0.01, 0.1, 1.0);
			lrg_striker_set_substance (&a, of (k % 2 == 0 ? "ice" : "mild-steel"));
			hammer_of (&b, "cast-iron");
			*numbers[k] = odd[i];
			strike = lrg_strike_new (&a, &b, 5.0, NULL);
			adds_up (strike);
		}
	{
		/* nobody knows what it is of */
		LrgStriker           a;
		g_autoptr(LrgStrike) strike = NULL;

		lrg_striker_init (&a, LRG_STRIKER_LUMP, NULL, NULL, 0.1, 0.1, 1.0);
		strike = lrg_strike_new (&a, &a, NAN, NULL);
		adds_up (strike);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/strike/nail-force", test_nail_force);
	g_test_add_func ("/strike/dent", test_dent);
	g_test_add_func ("/strike/ice-balls", test_ice_balls);
	g_test_add_func ("/strike/hammers", test_hammers);
	g_test_add_func ("/strike/ice-nail", test_ice_nail);
	g_test_add_func ("/strike/aslant", test_aslant);
	g_test_add_func ("/strike/driven-home", test_driven_home);
	g_test_add_func ("/strike/layers", test_layers);
	g_test_add_func ("/strike/splits", test_splits);
	g_test_add_func ("/strike/numbers", test_numbers);
	g_test_add_func ("/strike/saved", test_saved);
	g_test_add_func ("/strike/pairs", test_pairs);
	g_test_add_func ("/strike/grows", test_grows);
	g_test_add_func ("/strike/what-breaks", test_what_breaks);
	g_test_add_func ("/strike/own-way", test_own_way);
	g_test_add_func ("/strike/factor", test_factor);
	g_test_add_func ("/strike/nonsense", test_nonsense);
	return g_test_run ();
}
