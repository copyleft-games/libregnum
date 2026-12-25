/* test-failure-library.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Bullets on the materials of the library, against what was measured and what the
 * rules of others say.  Nothing here is fitted: the files were written without it.
 */

#include <math.h>

#include <libregnum.h>
#include "lrg-physics-check.h"

static LrgSubstance *
get (const gchar *name)
{
	g_autoptr(GError) error = NULL;
	LrgSubstance     *found = lrg_substance_library_get (lrg_substance_library_get_default (), name, &error);

	g_assert_no_error (error);
	g_assert_nonnull (found);
	return found;
}

static LrgFailureMark
shoot (const gchar *name,
       gdouble      thickness,
       gdouble      mass,
       gdouble      speed)
{
	g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (0.5, 0.5, TRUE);
	g_autoptr(GArray)          marks = NULL;
	LrgLoad                    load;

	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, mass, 0.009, speed, 100e6);
	(void) lrg_failure_panel_add_layer (panel, lrg_substance_ask, get (name), thickness, 0.0);
	marks = lrg_failure_panel_strike (panel, &load);
	return g_array_index (marks, LrgFailureMark, 0);
}

/* the thickness that just stops 9 mm of @speed, or with @scab nothing breaks off behind */
static gdouble
find_thickness (const gchar *name,
                gdouble      speed,
                gboolean     scab)
{
	gdouble low = 0.0005;
	gdouble high = 1.0;

	while (high - low > 1e-5)
	{
		const gdouble        h = 0.5 * (low + high);
		const LrgFailureMark mark = shoot (name, h, 0.008, speed);

		if (mark.through || (scab && mark.scab_depth > 0.0))
			low = h;
		else
			high = h;
	}
	return high;
}

static void
test_wood (void)
{
	LrgFailureMark mark;

	/* 33rd DAAAM Symposium (2022), 039: 9 x 19 of 8 g at 331 m/s.  Fir there is not in
	 * the library; spruce is its like. */
	g_assert_true (shoot ("spruce", 0.05, 0.008, 331.0).through);
	g_assert_true (shoot ("spruce", 0.1, 0.008, 331.0).through);
	g_assert_true (shoot ("european-oak", 0.05, 0.008, 331.0).through);
	mark = shoot ("european-oak", 0.1, 0.008, 331.0);
	g_assert_false (mark.through);
	physics_check ("bullets", "9 mm at 331 m/s into European oak", "33rd DAAAM Symposium (2022), measured", "mm", 68.5, 1e3 * mark.depth, 7.0);
	physics_check ("bullets", "9 mm at 312 m/s into spruce of the library", "cross-laminated panels, 120 to 160 mm, BioResources", "mm", 140.0,
	               1e3 * shoot ("spruce", 0.4, 0.008, 312.0).depth, 20.0);
}

static LrgFailureMark
fire (const gchar *name,
      gdouble      thickness,
      LrgLoadNose  nose,
      gdouble      mass,
      gdouble      diameter,
      gdouble      length,
      gdouble      speed,
      gdouble      strength,
      gdouble      degrees)
{
	g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (1.0, 1.0, TRUE);
	g_autoptr(GArray)          marks = NULL;
	LrgLoad                    load;

	lrg_load_init_projectile (&load, nose, mass, diameter, speed, strength);
	load.length = length;
	load.angle = degrees * G_PI / 180.0;
	(void) lrg_failure_panel_add_layer (panel, lrg_substance_ask, get (name), thickness, 0.0);
	marks = lrg_failure_panel_strike (panel, &load);
	return g_array_index (marks, LrgFailureMark, 0);
}

/* What the laws were not made with. */
static void
test_others (void)
{
	LrgFailureMark mark;

	/* pistol bullets of middle calibres lose 40 to 50 ft/s in half an inch of it */
	mark = shoot ("gypsum-board", 0.0127, 0.008, 360.0);
	physics_check ("bullets", "What 9 mm at 360 m/s loses in 12.7 mm of gypsum board", "AFTE, Drywall: 12 to 15 m/s", "m/s", 13.5, 360.0 - mark.speed_out, 2.0);
	mark = fire ("gypsum-board", 0.0127, LRG_LOAD_NOSE_ROUND, 0.0149, 0.01145, 0.0, 260.0, 1e8, 0.0);
	physics_check ("bullets", "What .45 at 260 m/s loses in it", "AFTE, Drywall: 12 to 15 m/s", "m/s", 13.5, 260.0 - mark.speed_out, 2.0);
	/* Materials 13 (2020) 5243: 7.62 mm at 845 m/s into a box of sand */
	mark = fire ("sand", 1.0, LRG_LOAD_NOSE_POINTED, 0.00965, 0.00782, 0.0286, 845.0, 1e8, 0.0);
	physics_check ("bullets", "7.62 mm M80 at 845 m/s into sand", "Materials 13 (2020) 5243, measured", "mm", 126.0, 1e3 * mark.depth, 35.0);
	mark = fire ("sand", 1.0, LRG_LOAD_NOSE_POINTED, 0.00975, 0.00782, 0.035, 843.0, 1.9e9, 0.0);
	physics_check ("bullets", "7.62 mm M61 with a core of steel, the same", "Materials 13 (2020) 5243, measured", "mm", 199.0, 1e3 * mark.depth, 55.0);
	/* aslant the way through is longer, and a flat hit slides off */
	g_assert_cmpfloat (fire ("spruce", 0.05, LRG_LOAD_NOSE_ROUND, 0.008, 0.009, 0.0, 360.0, 1e8, 60.0).speed_out, <,
	                   fire ("spruce", 0.05, LRG_LOAD_NOSE_ROUND, 0.008, 0.009, 0.0, 360.0, 1e8, 0.0).speed_out);
	mark = fire ("mild-steel", 0.004, LRG_LOAD_NOSE_ROUND, 0.008, 0.009, 0.0, 360.0, 1e8, 80.0);
	g_assert_false (mark.through);
	g_assert_cmpfloat (mark.speed_out, >, 200.0);
	/* what nobody shoots at: a loaf, a pillow, a gold bar, a sandbag, a snowdrift */
	mark = shoot ("bread", 0.1, 0.008, 360.0);
	g_assert_true (mark.through);
	g_assert_cmpfloat (mark.speed_out, >, 280.0);
	mark = shoot ("down", 0.15, 0.008, 360.0);
	g_assert_true (mark.through);
	g_assert_cmpfloat (mark.speed_out, >, 350.0);
	mark = shoot ("gold", 0.02, 0.008, 360.0);
	g_assert_false (mark.through);
	mark = shoot ("sand", 0.3, 0.008, 360.0);
	g_assert_false (mark.through);
	mark = shoot ("ice", 0.3, 0.013, 260.0);
	g_assert_false (mark.through);
	g_assert_cmpfloat (mark.depth, >, 0.03);
}

static void
test_steel (void)
{
	/* UFC 4-023-07, equation 5-4 with 130 Brinell: 1.1275 (t / D)^0.8 D^1.5 log BHN / m^0.5 */
	static const gdouble thick[] = { 0.002, 0.003, 0.004, 0.006 };
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (thick); i++)
	{
		const gdouble rule = 1.1275 * pow (thick[i] / 0.009, 0.8) * 27.0 * log10 (130.0) / sqrt (0.008);

		physics_check ("bullets", physics_words ("Limit of 9 mm on %.0f mm of S235", 1e3 * thick[i]), "UFC 4-023-07, equation 5-4", "m/s", rule,
		               shoot ("mild-steel", thick[i], 0.008, 360.0).limit, 0.1 * rule);
	}
}

static void
test_concrete (void)
{
	/* UFC 4-023-07, equations 5-5, 5-7 and 5-8, stones of 19 mm, a year old */
	const gdouble strength = 1e-6 * lrg_substance_ask (get ("concrete"), "compressive-strength", 293.15, 0.0, 0.0);
	const gdouble depth = 56.6 * pow (0.008 / 729.0, 0.075) * 0.91 * 0.008 * pow (360.0, 1.8) / (81.0 * sqrt (strength)) * pow (9.0 / 19.0, 0.15) + 9.0;

	physics_check ("bullets", "Concrete that stops 9 mm at 360 m/s", "UFC 4-023-07, equation 5-7", "mm", 9.0 * (1.239 * depth / 9.0 + 1.132),
	               1e3 * find_thickness ("concrete", 360.0, FALSE), 6.0);
	physics_check ("bullets", "Concrete that does not break off behind", "UFC 4-023-07, equation 5-8", "mm", 9.0 * (1.375 * depth / 9.0 + 2.0),
	               1e3 * find_thickness ("concrete", 360.0, TRUE), 9.0);
}

static void
test_cloth (void)
{
	LrgFailureMark mark;

	physics_check ("bullets", "9 mm on 4.88 kg/m² of aramid cloth of the library, half get through", "US patent 7968475, measured", "m/s", 483.0,
	               shoot ("aramid-cloth", 4.88 / lrg_substance_ask (get ("aramid-cloth"), "density", 293.15, 0.0, 0.0), 0.00804, 480.0).limit, 30.0);
	/* a laminate has as much fibre and is no cloth */
	mark = shoot ("carbon-fibre", 0.004, 0.008, 360.0);
	g_assert_cmpstr (mark.name, !=, "fibre");
	mark = shoot ("cotton", 0.004, 0.008, 360.0);
	g_assert_cmpstr (mark.name, ==, "fibre");
}

/* What each of them does is what it would in life, by its numbers alone. */
static void
test_kinds (void)
{
	LrgFailureMark mark;

	mark = shoot ("pine", 0.02, 0.008, 360.0);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_SPLINTER);
	g_assert_true (mark.through);
	mark = shoot ("mild-steel", 0.006, 0.008, 360.0);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_DENT);
	g_assert_false (mark.through);
	mark = shoot ("concrete", 0.1, 0.008, 360.0);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_CRATER);
	g_assert_cmpfloat (mark.scab_depth, ==, 0.0);
	mark = shoot ("window-glass", 0.004, 0.008, 360.0);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_CRACK);
	g_assert_true (mark.through);
	mark = shoot ("tempered-glass", 0.004, 0.008, 360.0);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_SHATTER);
	mark = shoot ("rubber", 0.02, 0.008, 360.0);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_HOLE);
	/* it closes again */
	g_assert_cmpfloat (mark.open_radius, <, 0.2 * 0.0045);
	mark = shoot ("aramid-cloth", 0.008, 0.008, 360.0);
	g_assert_false (mark.through);
	/* cold steel parts, warm steel dents */
	{
		g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (0.5, 0.5, TRUE);
		g_autoptr(GArray)          warm = NULL;
		g_autoptr(GArray)          cold = NULL;
		LrgLoad                    load;

		lrg_load_init (&load, LRG_LOAD_BLOW);
		load.mass = 20.0;
		load.diameter = 0.05;
		load.speed = 15.0;
		(void) lrg_failure_panel_add_layer (panel, lrg_substance_ask, get ("mild-steel"), 0.004, 0.0);
		warm = lrg_failure_panel_strike (panel, &load);
		lrg_failure_panel_set_state (panel, 0, 0.004, 77.0, 0.0);
		cold = lrg_failure_panel_strike (panel, &load);
		g_assert_cmpint (g_array_index (warm, LrgFailureMark, 0).way, ==, LRG_FAILURE_WAY_DENT);
		g_assert_true (g_array_index (cold, LrgFailureMark, 0).way == LRG_FAILURE_WAY_CRACK
		               || g_array_index (cold, LrgFailureMark, 0).way == LRG_FAILURE_WAY_SHATTER);
	}
}

/* Every material there is, thin and thick, slow and fast: nothing odd comes out, and no
 * energy from nowhere. */
static void
test_all (void)
{
	g_auto(GStrv) names = lrg_substance_library_list (lrg_substance_library_get_default ());
	guint         n = 0;
	guint         i;
	guint         k;

	for (i = 0; names[i] != NULL; i++)
		for (k = 0; k < 9; k++)
		{
			static const gdouble thick[] = { 0.0005, 0.01, 0.2 };
			static const gdouble speed[] = { 3.0, 360.0, 1500.0 };
			const LrgFailureMark mark = shoot (names[i], thick[k % 3], 0.008, speed[k / 3]);
			const gdouble        sum = mark.energy_layer + mark.energy_projectile + mark.energy_pieces + mark.energy_out;

			if (fabs (sum - mark.energy_in) > 1e-6 * mark.energy_in)
				g_error ("%s of %g mm at %g m/s: %g J of %g", names[i], 1e3 * thick[k % 3], speed[k / 3], sum, mark.energy_in);
			g_assert_true (isfinite (mark.speed_out) && mark.speed_out <= speed[k / 3] * (1.0 + 1e-9));
			g_assert_true (isfinite (mark.dent_depth) && isfinite (mark.crack_length) && isfinite (mark.front_mass) && isfinite (mark.back_mass));
			n++;
		}
	g_test_message ("%u cases of %u materials", n, i);
	g_assert_cmpuint (i, >, 100);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/failure-library/wood", test_wood);
	g_test_add_func ("/failure-library/others", test_others);
	g_test_add_func ("/failure-library/steel", test_steel);
	g_test_add_func ("/failure-library/concrete", test_concrete);
	g_test_add_func ("/failure-library/cloth", test_cloth);
	g_test_add_func ("/failure-library/kinds", test_kinds);
	g_test_add_func ("/failure-library/all", test_all);
	return g_test_run ();
}
