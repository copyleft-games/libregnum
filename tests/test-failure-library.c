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

	physics_check ("bullets", "9 mm on 4.88 kg/m² of aramid cloth of the library, half get through", "US patent 7968475, measured (fitted to it)", "m/s", 483.0,
	               shoot ("aramid-cloth", 4.88 / lrg_substance_ask (get ("aramid-cloth"), "density", 293.15, 0.0, 0.0), 0.00804, 480.0).limit, 30.0);
	/* a laminate has as much fibre and is no cloth */
	mark = shoot ("carbon-fibre", 0.004, 0.008, 360.0);
	g_assert_cmpstr (mark.name, !=, "fibre");
	mark = shoot ("cotton", 0.004, 0.008, 360.0);
	g_assert_cmpstr (mark.name, ==, "fibre");
	{
		/* a shirt, jeans, a thick towel, a rug, a scarf: some joules.  No less than the patch
		 * that goes along with the bullet has then; and none stops what 5 kg/m2 of aramid just stops */
		static const struct { const gchar *of; gdouble thick; } worn[] = { { "cotton", 0.0003 }, { "denim", 0.0008 }, { "cotton", 0.002 }, { "wool", 0.004 }, { "silk", 0.0002 } };
		gdouble before;
		guint   i;

		for (i = 0; i < G_N_ELEMENTS (worn); i++)
		{
			const gdouble patch = 0.5 * lrg_substance_ask (get (worn[i].of), "density", 293.15, 0.0, 0.0) * worn[i].thick * 0.25 * G_PI * 0.009 * 0.009 * 360.0 * 360.0;
			gdouble       costs;

			mark = shoot (worn[i].of, worn[i].thick, 0.008, 360.0);
			costs = 0.5 * 0.008 * (360.0 * 360.0 - mark.speed_out * mark.speed_out);
			g_test_message ("%s, %.1f mm: %.1f J of 518", worn[i].of, 1000.0 * worn[i].thick, costs);
			g_assert_true (mark.through);
			g_assert_cmpfloat (costs, >, patch);
			g_assert_cmpfloat (costs, <, 20.0);
		}
		/* what is faster comes out faster, over the whole of it */
		for (i = 0, before = 0.0; i < 60; i++)
		{
			mark = shoot ("aramid-cloth", 0.003, 0.008, 100.0 + 15.0 * i);
			if (!mark.through)
				continue;
			g_assert_cmpfloat (mark.speed_out, >=, before);
			before = mark.speed_out;
		}
	}
}

/* a ball of steel, or a bullet that keeps its shape, on bone */
static LrgFailureMark
shoot_ball (gdouble thick,
            gdouble diameter,
            gdouble mass,
            gdouble speed)
{
	return fire ("bone", thick, LRG_LOAD_NOSE_ROUND, mass, diameter, diameter, speed, 2e9, 0.0);
}

/* The law that forensic medicine reckons with, and three shots at real ones. */
static void
test_bone (void)
{
	static const gdouble speeds[] = { 120.0, 200.0, 300.0, 360.0 };
	LrgFailureMark       mark;
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (speeds); i++)
	{
		const gdouble over = speeds[i] - 60.0;
		const gdouble deep = 0.44 * 8.0 * over * over / (100.0 * 81.0);

		mark = shoot_ball (0.2, 0.009, 0.008, speeds[i]);
		g_assert_cmpstr (mark.name, ==, "bone");
		g_assert_false (mark.through);
		physics_check ("bullets", physics_words ("9 mm that keeps its shape at %.0f m/s into thick bone", speeds[i]), "Di Mizio and others 2012, C by its square (two constants from it)", "mm", deep, 1000.0 * mark.depth, 0.25 * deep);
	}
	/* 61 m/s are enough to break into bone (Griffiths and Clasper, as PMC7295711 has it) */
	mark = shoot_ball (0.0075, 0.009, 0.008, 45.0);
	g_assert_cmpfloat (mark.depth, ==, 0.0);
	mark = shoot_ball (0.0095, 0.009, 0.008, 59.0);
	g_assert_cmpfloat (mark.depth, ==, 0.0);
	mark = shoot_ball (0.0095, 0.009, 0.008, 75.0);
	g_assert_cmpfloat (mark.depth, >, 0.0);
	g_assert_false (mark.through);
	/* a rifle ball's worth of steel, 10.3 mm and 4.5 g, left all of its 33 J in the end of a femur
	 * at 122 m/s (Huelke and others 1968): some millimetres of shell, and what is inside */
	mark = shoot_ball (0.003, 0.0103, 0.0045, 122.0);
	g_assert_false (mark.through);
	/* no shot of 99 m/s and more was stopped by a rib of a pig (PMC7295711); its shells are some
	 * tenths of a millimetre */
	mark = shoot_ball (0.0005, 0.0055, 0.00068, 99.0);
	g_assert_true (mark.through);
	/* 7.5 mm do not stop a pistol, and cost it a good part of its 518 J */
	mark = shoot ("bone", 0.0075, 0.008, 360.0);
	g_assert_true (mark.through);
	g_assert_cmpint (mark.way, ==, LRG_FAILURE_WAY_SPLINTER);
	g_test_message ("9 mm through 7.5 mm of bone: limit %.0f m/s, %.0f m/s left, %.0f J", mark.limit, mark.speed_out, 0.004 * (360.0 * 360.0 - mark.speed_out * mark.speed_out));
	g_assert_cmpfloat (mark.exit_radius, >, mark.radius);
	/* what is faster comes out faster */
	{
		gdouble before = 0.0;

		for (i = 0; i < 60; i++)
		{
			mark = shoot ("bone", 0.0075, 0.008, 100.0 + 15.0 * i);
			if (!mark.through)
			{
				g_assert_cmpfloat (before, ==, 0.0);
				continue;
			}
			g_assert_cmpfloat (mark.speed_out, >=, before);
			before = mark.speed_out;
		}
		g_assert_cmpfloat (before, >, 0.0);
	}
	/* and no metal, glass, wood or plastic of the library is taken for bone */
	{
		g_auto(GStrv) names = lrg_substance_library_list (lrg_substance_library_get_default ());

		for (i = 0; names[i] != NULL; i++)
		{
			mark = shoot (names[i], 0.004, 0.008, 360.0);
			if (g_str_equal (mark.name, "bone"))
				g_test_message ("goes by the law of bone: %s", names[i]);
			if (g_str_equal (mark.name, "bone"))
				g_assert_cmpstr (names[i], ==, "bone");
		}
	}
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

/* Any material, any load, any numbers: energy is what came, no more flies off than there
 * is, nothing goes faster than it came. */
static void
test_anything (void)
{
	g_auto(GStrv) names = lrg_substance_library_list (lrg_substance_library_get_default ());
	const guint   n = g_strv_length (names);
	guint         round;

	for (round = 0; round < 6000; round++)
	{
		g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (g_test_rand_double_range (0.05, 5.0), g_test_rand_double_range (0.05, 5.0), round % 2u == 0);
		g_autoptr(GArray)          marks = NULL;
		gdouble                    weights[3];
		LrgLoad                    load;
		guint                      i;

		lrg_load_init (&load, (LrgLoadKind) g_test_rand_int_range (0, 6));
		load.nose = (LrgLoadNose) g_test_rand_int_range (0, 3);
		load.mass = pow (10.0, g_test_rand_double_range (-5.0, 4.0));
		load.diameter = pow (10.0, g_test_rand_double_range (-3.5, 0.5));
		load.length = round % 3u == 0 ? 0.0 : load.diameter * g_test_rand_double_range (0.3, 8.0);
		load.speed = pow (10.0, g_test_rand_double_range (-2.0, 3.6));
		load.angle = g_test_rand_double_range (0.0, 1.6);
		load.strength = round % 4u == 0 ? 0.0 : pow (10.0, g_test_rand_double_range (6.0, 10.0));
		load.pressure = pow (10.0, g_test_rand_double_range (0.0, 9.0));
		load.duration = pow (10.0, g_test_rand_double_range (-6.0, 3.0));
		load.flux = pow (10.0, g_test_rand_double_range (0.0, 7.0));
		load.force = pow (10.0, g_test_rand_double_range (0.0, 9.0));
		load.seed = round;
		lrg_failure_panel_set_backed (panel, round % 5u == 0);
		for (i = 0; i < 3; i++)
		{
			const gdouble thick = pow (10.0, g_test_rand_double_range (-4.5, 0.3));
			LrgSubstance *made = get (names[g_test_rand_int_range (0, (gint) n)]);

			(void) lrg_failure_panel_add_layer (panel, lrg_substance_ask, made, thick, round % 7u == 0 ? 0.1 : 0.0);
			lrg_failure_panel_set_state (panel, i, thick, g_test_rand_double_range (50.0, 2000.0), g_test_rand_double_range (0.0, 1.0));
			weights[i] = thick;
		}
		marks = lrg_failure_panel_strike (panel, &load);
		g_assert_cmpuint (marks->len, >=, 1);
		for (i = 0; i < marks->len; i++)
		{
			const LrgFailureMark *mark = &g_array_index (marks, LrgFailureMark, i);
			const gdouble         sum = mark->energy_layer + mark->energy_projectile + mark->energy_pieces + mark->energy_out;

			if (fabs (sum - mark->energy_in) > 1e-6 * MAX (mark->energy_in, 1e-12))
				g_error ("round %u, layer %u: %s has %g J of %g", round, i, mark->name, sum, mark->energy_in);
			g_assert_true (isfinite (mark->front_mass + mark->back_mass + mark->dent_depth + mark->crater_radius + mark->scab_radius + mark->push + mark->limit));
			g_assert_cmpfloat (mark->front_mass + mark->back_mass, >=, 0.0);
			g_assert_cmpfloat (mark->crater_depth, <=, weights[i] * (1.0 + 1e-9));
			g_assert_cmpfloat (mark->speed_out, <=, load.speed * (1.0 + 1e-9));
			g_assert_cmpfloat (mark->mass_out, <=, load.mass * (1.0 + 1e-9));
		}
	}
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
	g_test_add_func ("/failure-library/bone", test_bone);
	g_test_add_func ("/failure-library/kinds", test_kinds);
	g_test_add_func ("/failure-library/all", test_all);
	g_test_add_func ("/failure-library/anything", test_anything);
	return g_test_run ();
}
