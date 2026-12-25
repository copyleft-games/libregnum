/* test-depth.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Water with its depth, walls that bear it, and what flows when they do not:
 * against tables, tests in pressure tanks and laws of flow.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

/* ==========================================================================
 * Water
 * ========================================================================== */

/* Fofonoff and Millard, UNESCO technical papers in marine science 44 (1983),
 * pages 19, 28 and 48. */
static void
test_water (void)
{
	static const gdouble table[][4] = {
		{ 0, 5, 0, 999.96675 }, { 0, 5, 1e8, 1044.12802 }, { 0, 25, 0, 997.04796 }, { 0, 25, 1e8, 1037.90204 },
		{ 35, 5, 0, 1027.67547 }, { 35, 5, 1e8, 1069.48914 }, { 35, 25, 0, 1023.34306 }, { 35, 25, 1e8, 1062.53817 }
	};
	g_autoptr(LrgSeaColumn) cold = NULL;
	g_autoptr(LrgSeaColumn) warm = lrg_sea_column_new (35.0, 293.15, 276.15, 300.0, 101325.0, 9.81);
	LrgSeaState             s;
	guint                   i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		physics_check ("depth", physics_words ("Density, salinity %g, %g °C, %g MPa", table[i][0], table[i][1], table[i][2] * 1e-6),
		               "UNESCO 44, EOS-80", "kg/m3", table[i][3], lrg_sea_water_density (table[i][0], table[i][1] + 273.15, table[i][2]), 1e-4);
	physics_check ("depth", "Sound, salinity 40, 40 °C, 100 MPa", "UNESCO 44, Chen and Millero", "m/s", 1731.995,
	               lrg_sea_water_sound_speed (40.0, 313.15, 1e8), 0.002);
	/* the gravity of their formula at 30 degrees, in the middle of the way */
	cold = lrg_sea_column_new (35.0, 273.15, 273.15, 0.0, 101325.0, 9.780318 * (1.0 + 5.2788e-3 * 0.25 + 2.36e-5 * 0.0625) + 1.092e-6 * 1e4);
	physics_check ("depth", "Depth of 100 MPa, 30° north", "UNESCO 44, Saunders and Fofonoff", "m", 9712.653,
	               lrg_sea_column_get_depth (cold, 1e8 + 101325.0), 1.0);
	/* there and back */
	for (i = 0; i <= 12000; i += 37)
		g_assert_cmpfloat_with_epsilon (lrg_sea_column_get_depth (warm, lrg_sea_column_get_pressure (warm, i)), i, 1e-3 + 1e-6 * i);
	lrg_sea_column_sample (warm, 200.0, &s);
	g_assert_cmpfloat_with_epsilon (s.pressure, 101325.0 + 1026.0 * 9.81 * 200.0, 4e3);
	g_assert_cmpfloat (s.temperature, <, 283.15 + 3.0);
	/* no numbers and far too large ones */
	lrg_sea_column_sample (warm, NAN, &s);
	g_assert_cmpfloat (s.pressure, ==, 101325.0);
	lrg_sea_column_sample (warm, INFINITY, &s);
	g_assert_true (isfinite (s.pressure) && isfinite (s.density));
	lrg_sea_column_sample (warm, -5.0, &s);
	g_assert_cmpfloat (s.pressure, ==, 101325.0);
	g_assert_cmpfloat (lrg_sea_column_get_depth (warm, NAN), ==, 0.0);
}

/* ==========================================================================
 * Walls
 * ========================================================================== */

/* Timoshenko and Woinowsky-Krieger, Theory of Plates and Shells: moments at a
 * clamped edge 0.0513 and 0.0829 q a^2 (table 35), q R^2 / 8 for a disc, and
 * (3 + nu) q R^2 / 16 in the middle of one that lies on its edge. */
static void
test_plates (void)
{
	LrgHullWall     w;
	LrgHullStrength s;
	gdouble         q;

	lrg_hull_wall_init (&w, LRG_HULL_PLATE, 1.0, 0.01, "mild-steel");
	g_assert_true (lrg_hull_wall_get_strength (&w, &s));
	physics_check ("depth", "Steel plate 1 x 1 m, 10 mm, welded in, yields", "Timoshenko, table 35", "kPa", 250e3 * 1e-4 / (6.0 * 0.0513),
	               s.yield * 1e-3, 0.4);
	w.width = 2.0;
	g_assert_true (lrg_hull_wall_get_strength (&w, &s));
	physics_check ("depth", "The same, 2 x 1 m", "Timoshenko, table 35", "kPa", 250e3 * 1e-4 / (6.0 * 0.0829), s.yield * 1e-3, 0.4);
	lrg_hull_wall_init (&w, LRG_HULL_DISC, 0.5, 0.02, "mild-steel");
	g_assert_true (lrg_hull_wall_get_strength (&w, &s));
	physics_check ("depth", "Steel disc of 1 m, 20 mm, welded in, yields", "Timoshenko, q R² / 8", "kPa",
	               250e3 * 4e-4 / (6.0 * 0.25 / 8.0), s.yield * 1e-3, 1.0);
	q = 1e4;
	physics_check ("depth", "It goes in under 10 kPa", "Timoshenko, q R⁴ / 64 D", "µm",
	               1e6 * q * 0.0625 / 64.0 * 12.0 * 0.91 / (206e9 * 8e-6), 1e6 * lrg_hull_wall_get_deflection (&w, q), 0.02);
	/* a porthole of acrylic lies on its seat, and breaks where it would yield */
	lrg_hull_wall_init (&w, LRG_HULL_DISC, 0.2, 0.04, "acrylic");
	w.clamped = FALSE;
	g_assert_true (lrg_hull_wall_get_strength (&w, &s));
	physics_check ("depth", "Acrylic window of 40 cm, 40 mm, breaks", "Timoshenko, (3 + nu) q R² / 16", "MPa",
	               70.0 * 0.04 * 0.04 / (6.0 * 3.37 * 0.04 / 16.0), s.collapse * 1e-6, 0.01);
	/* with ribs it stays straight for longer */
	lrg_hull_wall_init (&w, LRG_HULL_PLATE, 2.0, 0.01, "mild-steel");
	g_assert_true (lrg_hull_wall_get_strength (&w, &s));
	q = s.yield;
	w.spacing = 0.5;
	w.rib_height = 0.1;
	w.rib_thickness = 0.01;
	g_assert_true (lrg_hull_wall_get_strength (&w, &s));
	g_assert_cmpfloat (s.yield, >, 2.0 * q);
	g_assert_cmpfloat (s.collapse, >=, s.overall);
	g_assert_cmpfloat (s.overall, >, 0.0);
	/* Leissa 1969: a clamped square, 35.99 */
	lrg_hull_wall_init (&w, LRG_HULL_PLATE, 1.0, 0.01, "mild-steel");
	physics_check ("depth", "Lowest note of that plate", "Leissa 1969, 35.99", "Hz",
	               35.99 / (2.0 * G_PI) * sqrt (206e9 * 1e-4 / (12.0 * 0.91 * 7850.0)), lrg_hull_wall_get_frequency (&w, 1, 1, 0.0, 0.0), 0.5);
	g_assert_cmpfloat (lrg_hull_wall_get_frequency (&w, 1, 1, 1025.0, 0.0), <, 0.6 * lrg_hull_wall_get_frequency (&w, 1, 1, 0.0, 0.0));
	/* DNV-RP-C203, curve D: two million swings of 90 MPa */
	physics_check ("depth", "Swings of 90 MPa a weld takes", "DNV-RP-C203, curve D", "million", 2.0,
	               1e-6 * lrg_hull_wall_get_cycles (&w, 90e6 / (0.3078 * 1e4)), 0.03);
}

/* Cho, Muttaqie, Do and others, Experimental investigations on the failure modes
 * of ring-stiffened cylinders under external hydrostatic pressure, Int. J. Naval
 * Architecture and Ocean Engineering 10 (2018), tables 2, 4 and 6: nine welded
 * steel models, mm and MPa. */
static void
test_cylinders (void)
{
	static const struct
	{
		const gchar *name;
		gdouble      r;
		gdouble      t;
		gdouble      d;
		gdouble      w;
		gdouble      l;
		gdouble      all;
		gdouble      yield;
		gdouble      e;
		gdouble      found;
	} tests[] = {
		{ "RS-4", 274.5, 2.38, 25, 3.88, 100, 950, 288.3, 218800, 1.844 },
		{ "RS-5", 274.5, 2.37, 25, 3.88, 120, 1140, 284.1, 209700, 1.815 },
		{ "RS-6", 274.5, 2.38, 30, 5.98, 100, 950, 288.3, 218800, 2.119 },
		{ "RS-7", 274.5, 2.37, 30, 5.98, 120, 1140, 284.1, 209700, 1.746 },
		{ "RS-8", 275.0, 2.37, 15, 3.87, 50, 860, 278.2, 204100, 2.943 },
		{ "RS-9", 274.8, 2.48, 15, 3.87, 60, 1040, 278.2, 204100, 2.531 },
		{ "RS-10", 604.3, 4.48, 30, 12.0, 110, 1750, 329.2, 216500, 2.630 },
		{ "RS-I", 400.0, 3.96, 35, 3.94, 200, 1060, 306.5, 206000, 2.160 },
		{ "RS-II", 550.0, 4.96, 40, 5.92, 150, 1060, 274.9, 202400, 2.409 }
	};
	/* Dow, NASA TN D-3111 (1965), tables I and II: skins of 2024-T3 that buckle
	 * between rings, r 14 in; thickness, spacing in inches, psi */
	static const gdouble dow[][3] = {
		{ 0.0332, 2.5, 13.8 }, { 0.0332, 3.75, 8.66 }, { 0.0335, 5.0, 7.17 }, { 0.0405, 2.5, 27.0 }, { 0.0402, 3.75, 15.9 },
		{ 0.0404, 5.0, 12.4 }, { 0.0534, 3.75, 37.2 }, { 0.0530, 5.0, 24.5 }, { 0.0334, 3.75, 9.62 }, { 0.0407, 3.75, 17.5 }
	};
	LrgHullWall     w;
	LrgHullStrength s;
	gdouble         sum = 0.0;
	guint           i;

	for (i = 0; i < G_N_ELEMENTS (tests); i++)
	{
		lrg_hull_wall_init (&w, LRG_HULL_CYLINDER, 1e-3 * tests[i].r, 1e-3 * tests[i].t, "mild-steel");
		w.width = 1e-3 * tests[i].all;
		w.spacing = 1e-3 * tests[i].l;
		w.rib_height = 1e-3 * tests[i].d;
		w.rib_thickness = 1e-3 * tests[i].w;
		w.material.yield = 1e6 * tests[i].yield;
		w.material.ultimate = 1.4e6 * tests[i].yield;
		w.material.modulus = 1e6 * tests[i].e;
		g_assert_true (lrg_hull_wall_get_strength (&w, &s));
		sum += s.collapse * 1e-6 / tests[i].found;
		/* they say 6 % of scatter for the rule this is, and 16 % for all rules */
		physics_check ("depth", physics_words ("Welded steel cylinder %s collapses", tests[i].name), "Cho et al. 2018, measured", "MPa",
		               tests[i].found, s.collapse * 1e-6, 0.16 * tests[i].found);
	}
	physics_check ("depth", "All nine, formula over measured", "Cho et al. 2018", "", 1.0, sum / G_N_ELEMENTS (tests), 0.08);

	sum = 0.0;
	for (i = 0; i < G_N_ELEMENTS (dow); i++)
	{
		lrg_hull_wall_init (&w, LRG_HULL_CYLINDER, 14.0 * 0.0254, dow[i][0] * 0.0254, "aluminium");
		w.width = dow[i][1] * 0.0254;
		w.material.modulus = 10.5e6 * 6894.76;
		w.material.poisson = 0.32;
		g_assert_true (lrg_hull_wall_get_strength (&w, &s));
		g_test_message ("Dow %u: %.1f kPa, measured %.1f", i + 1, s.buckling * 1e-3, dow[i][2] * 6.89476);
		sum += dow[i][2] * 6894.76 / s.buckling;
	}
	/* he found his tests 12 % below theory on average */
	physics_check ("depth", "Ten aluminium skins buckle, measured over von Mises", "Dow, NASA TN D-3111", "", 0.88, sum / G_N_ELEMENTS (dow), 0.03);
}

static void
test_spheres (void)
{
	LrgHullWall     w;
	LrgHullStrength s;
	gdouble         slim;

	/* Krenzke 1963: near-perfect ones hold 0.7 of Zoelly's pressure */
	lrg_hull_wall_init (&w, LRG_HULL_SPHERE, 1.0, 0.005, "hy-100");
	g_assert_true (lrg_hull_wall_get_strength (&w, &s));
	slim = 0.005 / 1.0025;
	physics_check ("depth", "Steel ball of 2 m, 5 mm, buckles in theory", "Zoelly 1915", "MPa",
	               1e-6 * 2.0 * 206e9 * slim * slim / sqrt (3.0 * 0.91), s.buckling * 1e-6, 1e-3);
	w.material.yield = w.material.ultimate = 1e12;
	g_assert_true (lrg_hull_wall_get_strength (&w, &s));
	physics_check ("depth", "It holds of that when it does not yield", "Krenzke 1963, 70 %", "", 0.70, s.collapse / s.buckling, 0.01);
	/* Alvin's ball of 2012: 171 cubic feet, 3 inches of titanium, made for
	 * 6500 m and tested at 8000 m, 82.7 MPa (WHOI) */
	lrg_hull_wall_init (&w, LRG_HULL_SPHERE, cbrt (0.75 * 171.0 * 0.0283168 / G_PI) + 0.0381, 0.0762, "titanium");
	g_assert_true (lrg_hull_wall_get_strength (&w, &s));
	g_test_message ("Alvin: %.1f MPa, tested to 82.7, dives to 66", s.collapse * 1e-6);
	g_assert_cmpfloat (s.collapse, >, 82.7e6);
	g_assert_cmpfloat (s.collapse, <, 2.0 * 82.7e6);
}

static void
test_wall_limits (void)
{
	static const gdouble bad[] = { 0.0, -1.0, NAN, INFINITY, 1e30, 1e-30 };
	LrgHullWall          w;
	LrgHullStrength      s;
	guint                shape;
	guint                i;

	for (shape = 0; shape < 4; shape++)
	{
		for (i = 0; i < G_N_ELEMENTS (bad); i++)
		{
			lrg_hull_wall_init (&w, (LrgHullShape) shape, 1.0, 0.01, NULL);
			w.thickness = bad[i];
			g_assert_false (lrg_hull_wall_get_strength (&w, &s));
			g_assert_cmpfloat (s.collapse, ==, 0.0);
			g_assert_cmpfloat (lrg_hull_wall_get_frequency (&w, 1, 1, 1000.0, 0.5), ==, 0.0);
			g_assert_cmpfloat (lrg_hull_wall_get_deflection (&w, 1e5), ==, 0.0);
			lrg_hull_wall_init (&w, (LrgHullShape) shape, 1.0, 0.01, NULL);
			w.material.modulus = bad[i] == 1e-30 ? 0.0 : bad[i];
			g_assert_false (lrg_hull_wall_get_strength (&w, &s));
			/* ribs that are none are no ribs */
			lrg_hull_wall_init (&w, (LrgHullShape) shape, 1.0, 0.01, NULL);
			w.spacing = bad[i];
			w.rib_height = 0.1;
			w.rib_thickness = 0.01;
			if (lrg_hull_wall_get_strength (&w, &s))
				g_assert_true (isfinite (s.collapse) && s.collapse > 0.0);
		}
		/* from foil to a solid ball, all of it finite */
		for (i = 0; i < 12; i++)
		{
			lrg_hull_wall_init (&w, (LrgHullShape) shape, 1.0, pow (10.0, -6.0 + 0.5 * i), NULL);
			g_assert_true (lrg_hull_wall_get_strength (&w, &s));
			g_assert_true (isfinite (s.collapse) && isfinite (s.burst) && s.opening > 0.0);
			g_assert_true (isfinite (lrg_hull_wall_get_deflection (&w, 1e9)));
			g_assert_true (isfinite (lrg_hull_wall_get_frequency (&w, 40, 40, 1000.0, 2.0)));
		}
	}
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*no material*");
	lrg_hull_wall_init (&w, LRG_HULL_PLATE, 1.0, 0.01, "cheese");
	g_test_assert_expected_messages ();
	g_assert_cmpfloat (w.material.modulus, ==, 206e9);
	for (i = 0; lrg_hull_material_list_presets ()[i] != NULL; i++)
	{
		LrgHullMaterial m;

		g_assert_true (lrg_hull_material_init_preset (&m, lrg_hull_material_list_presets ()[i]));
	}
}

/* ==========================================================================
 * Implosions
 * ========================================================================== */

static void
test_implosion (void)
{
	LrgImplosion       hole;
	g_autofree gfloat *wave = NULL;
	g_autofree gfloat *coarse = NULL;
	gdouble            push = 0.0;
	gdouble            push_coarse = 0.0;
	guint              n;
	guint              m;
	guint              i;

	/* Rayleigh 1917: an empty ball in water that cannot be pressed together */
	lrg_implosion_init (&hole, 4.0 / 3.0 * G_PI, 1e6, 0.0);
	hole.coherence = 1.0;
	hole.sound_speed = 9e5;
	wave = lrg_implosion_synthesize (&hole, 48000, &n);
	g_assert_nonnull (wave);
	physics_check ("depth", "Empty ball of 1 m under 1 MPa is gone after", "Rayleigh 1917, 0.915 R sqrt (rho / p)", "ms",
	               1e3 * 0.91468 * sqrt (1025.0 / 1e6), 1e3 * hole.collapse_time, 0.15);
	physics_check ("depth", "Its suction 1 m away as it begins", "Rayleigh 1917, p R", "kPa", 1000.0, -1e-3 * wave[0], 5.0);
	g_clear_pointer (&wave, g_free);

	/* Turner, J. Acoust. Soc. Am. 121 (2007): balls of glass of 7.62 cm break
	 * under 6.996 MPa, and 26.1 MPa pass 10.16 cm away.  How much of a real
	 * hollow meets at once is taken from this one: it is no proof but keeps it so */
	lrg_implosion_init (&hole, 4.0 / 3.0 * G_PI * pow (0.0381 - 0.000762, 3.0), 6.996e6, 101325.0);
	hole.distance = 0.1016;
	wave = lrg_implosion_synthesize (&hole, 192000, &n);
	g_test_message ("glass ball: %.1f MPa at 10.16 cm, %.0f %% of its energy leaves, smallest %.2f cm", 1e-6 * hole.peak / 0.1016,
	                100.0 * hole.radiated / hole.energy, 100.0 * hole.smallest);
	physics_check ("depth", "Glass ball of 7.6 cm under 7 MPa, peak at 10 cm", "Turner 2007, measured; the coherence is fitted to it", "MPa",
	               26.1, 1e-6 * hole.peak / 0.1016, 1.0);
	/* balls of 43 cm at 4280 and 4470 m, heard from the surface: Orr and Schoenberg
	 * (1976) found 21 % of their energy, Gorham et al. (arXiv 2309.15124) 45 %.
	 * Nothing is fitted to these.  A range, not a number: the middle of the two,
	 * and either of them just allowed */
	lrg_implosion_init (&hole, 4.0 / 3.0 * G_PI * pow (0.202, 3.0), 4.4e7, 101325.0);
	hole.distance = 4200.0;
	g_free (wave);
	wave = lrg_implosion_synthesize (&hole, 192000, &n);
	physics_check ("depth", "Glass ball of 43 cm at 4.3 km, energy that is heard above", "between Orr 1976, 21 %, and Gorham 2023, 45 %", "%", 33.0,
	               100.0 * hole.radiated / hole.energy, 12.0);
	/* the front loses height on its way, and never gains any */
	{
		const gdouble far = hole.peak;

		hole.distance = 1.0;
		g_free (wave);
		wave = lrg_implosion_synthesize (&hole, 192000, &n);
		g_assert_cmpfloat (far, <, hole.peak);
		g_assert_cmpfloat (hole.radiated, <=, hole.energy);
	}

	/* a small submarine of 6 m3 at 250 m: the push is the same at any rate */
	lrg_implosion_init (&hole, 6.0, 2.6e6, 101325.0);
	g_free (wave);
	wave = lrg_implosion_synthesize (&hole, 192000, &n);
	coarse = lrg_implosion_synthesize (&hole, 24000, &m);
	for (i = 0; i < n && i < (guint) (hole.collapse_time * 192000.0); i++)
		push += wave[i] / 192000.0;
	for (i = 0; i < m && i < (guint) (hole.collapse_time * 24000.0); i++)
		push_coarse += coarse[i] / 24000.0;
	g_test_message ("6 m3 at 250 m: %.1f ms, %.1f MPa m, push %.1f and %.1f Pa s", 1e3 * hole.collapse_time, 1e-6 * hole.peak, push, push_coarse);
	g_assert_cmpfloat (fabs (push - push_coarse), <, 0.05 * hole.peak * hole.collapse_time);

	/* nothing collapses that is as full as the water is heavy, or is no hollow */
	lrg_implosion_init (&hole, 1.0, 1e5, 1e5);
	g_assert_null (lrg_implosion_synthesize (&hole, 48000, &n));
	g_assert_cmpuint (n, ==, 0);
	lrg_implosion_init (&hole, NAN, 1e6, 1e5);
	g_assert_null (lrg_implosion_synthesize (&hole, 48000, &n));
	lrg_implosion_init (&hole, 1.0, INFINITY, 1e5);
	g_assert_null (lrg_implosion_synthesize (&hole, 48000, &n));
	lrg_implosion_init (&hole, 1e-6, 1e8, 0.0);
	g_free (lrg_implosion_synthesize (&hole, 48000, &n));
	lrg_implosion_init (&hole, 1e6, 2e5, 1e5);
	g_free (lrg_implosion_synthesize (&hole, 48000, &n));
	g_assert_cmpuint (n, <, 48000u * 21u);
}

/* ==========================================================================
 * Flows
 * ========================================================================== */

/* A box of the given size with its middle at the origin of the hull. */
static guint
add_box (LrgHull *hull,
         gfloat   x,
         gfloat   y,
         gfloat   z,
         gfloat   at_x,
         gdouble  water)
{
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (0.5f * x, 0.5f * y, 0.5f * z);
	gfloat                     m[16];

	lrg_math3d_identity (m);
	m[12] = at_x;
	return lrg_hull_add_room (hull, NULL, box, m, NULL, water);
}

static void
put_at (LrgHull *hull,
        gfloat   depth)
{
	gfloat m[16];

	lrg_math3d_identity (m);
	m[13] = -depth;
	lrg_hull_set_pose (hull, m, 0.0);
}

/* Torricelli 1643: a tank of 1 m2 that is open above and has a hole below. */
static void
test_drain (void)
{
	const gfloat       low[3] = { 0.0f, -1.0f, 0.0f };
	const gfloat       high[3] = { 0.0f, 1.0f, 0.0f };
	g_autoptr(LrgHull) hull = lrg_hull_new ();
	LrgHullRoomState   s;
	gdouble            t = 0.0;
	gdouble            water;

	put_at (hull, -10.0f);                    /* in the air */
	g_assert_cmpuint (add_box (hull, 1.0f, 2.0f, 1.0f, 0.0f, 1.0), ==, 1);
	lrg_hull_set_opening (hull, lrg_hull_add_opening (hull, "hole", 1, 0, low, 0.002, 0.0), 1.0);
	lrg_hull_set_opening (hull, lrg_hull_add_opening (hull, "vent", 1, 0, high, 0.05, 0.0), 1.0);
	do
	{
		lrg_hull_step (hull, 1.0 / 60.0);
		t += 1.0 / 60.0;
		g_assert_true (lrg_hull_get_room (hull, 1, &s));
	} while (s.share > 0.5 && t < 1000.0);
	/* from 2 m to 1 m */
	physics_check ("depth", "Tank of 2 m half empty through a hole of 20 cm²", "Torricelli, 0.61", "s",
	               1.0 / (0.61 * 0.002) * sqrt (2.0 / 9.81) * (sqrt (2.0) - 1.0), t, 1.5);
	lrg_hull_get_total (hull, &water, NULL, NULL);
	g_assert_cmpfloat_with_epsilon (water, 2.0 * s.water, 0.02 * s.water);      /* all of it is in the books */
}

/* A hole of 1 cm2 at 200 m. */
static void
test_leak (void)
{
	g_autoptr(LrgHull) hull = lrg_hull_new ();
	g_autoptr(GArray)  jets = NULL;
	LrgHullWall        wall;
	LrgHullPartState   part;
	LrgHullRoomState   s;
	LrgSeaState        sea;
	gfloat             m[16];
	gdouble            drop;
	const LrgHullJet  *jet;

	put_at (hull, 200.0f);
	g_object_set (hull, "noise", 0.0, NULL);
	add_box (hull, 4.0f, 4.0f, 4.0f, 0.0f, 0.0);
	lrg_hull_wall_init (&wall, LRG_HULL_PLATE, 4.0, 0.2, "hy-80");
	lrg_math3d_identity (m);
	m[14] = -2.0f;
	g_assert_cmpuint (lrg_hull_add_part (hull, "side", &wall, m, LRG_HULL_SEA, 1, 0.0), ==, 1);
	lrg_hull_pierce (hull, 1, NULL, 1e-4);
	lrg_hull_step (hull, 1.0 / 60.0);
	lrg_sea_column_sample (lrg_hull_get_sea (hull), 200.0, &sea);
	drop = sea.pressure - 101325.0;
	g_assert_true (lrg_hull_get_part (hull, 1, &part));
	jets = lrg_hull_get_jets (hull);
	g_assert_cmpuint (jets->len, ==, 1);
	jet = &g_array_index (jets, LrgHullJet, 0);
	physics_check ("depth", "Hole of 1 cm² at 200 m lets in", "Torricelli, 0.61", "kg/s", 0.61e-4 * sqrt (2.0 * drop * 1026.95), part.flow, 0.01);
	physics_check ("depth", "The jet is", "Torricelli", "m/s", sqrt (2.0 * drop / 1026.95), jet->speed, 0.1);
	physics_check ("depth", "It pushes with", "momentum, 2 C A dp", "N", 2.0 * 0.61e-4 * drop, jet->force, 1.0);
	g_assert_cmpuint (jet->room, ==, 1);
	g_assert_cmpfloat (jet->direction[2], >, 0.99f);
	g_assert_false (jet->under);
	/* a patch holds what it holds */
	g_assert_true (lrg_hull_patch (hull, 1, 3e6));
	lrg_hull_step (hull, 1.0 / 60.0);
	g_assert_true (lrg_hull_get_part (hull, 1, &part));
	g_assert_cmpfloat (part.flow, ==, 0.0);
	g_assert_true (lrg_hull_patch (hull, 1, 1e6));
	lrg_hull_step (hull, 1.0 / 60.0);
	lrg_hull_step (hull, 1.0 / 60.0);
	g_assert_true (lrg_hull_get_part (hull, 1, &part));
	g_assert_cmpfloat (part.flow, >, 3.9);
	/* and a weld closes it */
	g_assert_cmpfloat (lrg_hull_weld (hull, 1, 0.1), ==, 1.0);
	lrg_hull_step (hull, 1.0 / 60.0);
	g_assert_true (lrg_hull_get_part (hull, 1, &part));
	g_assert_cmpfloat (part.flow, ==, 0.0);
	g_assert_true (lrg_hull_get_room (hull, 1, &s));
	g_assert_cmpfloat (s.water, >, 0.1);
}

/* A diving bell goes down to 30 m, slowly: Boyle.  And fast: the air gets as hot
 * as Poisson's law says. */
static void
test_bell (void)
{
	const gfloat       low[3] = { 0.0f, -1.0f, 0.0f };
	g_autoptr(LrgHull) hull = lrg_hull_new ();
	g_autoptr(LrgHull) quick = lrg_hull_new ();
	LrgHullRoomState   s;
	gdouble            dry;
	guint              i;

	add_box (hull, 1.0f, 2.0f, 1.0f, 0.0f, 0.0);
	lrg_hull_set_opening (hull, lrg_hull_add_opening (hull, "mouth", 1, 0, low, 1.0, 0.0), 1.0);
	g_object_set (hull, "wall-heat", 1000.0, NULL);
	for (i = 0; i <= 3000; i++)
	{
		put_at (hull, (gfloat) MIN (0.02 * i, 30.0));
		lrg_hull_step (hull, 0.1);
	}
	g_assert_true (lrg_hull_get_room (hull, 1, &s));
	dry = 1.0 - s.share;
	/* n R T kept but for the way from 20 °C to that of the sea */
	physics_check ("depth", "Air left in a bell of 2 m at 30 m", "Boyle, and Archimedes' level", "%",
	               100.0 * 101325.0 / 293.15 * s.air.temperature / lrg_sea_column_get_pressure (lrg_hull_get_sea (hull), -s.level), 100.0 * dry, 0.3);
	g_assert_cmpfloat (s.air.pressure, >, 3.8e5);

	/* closed below by water that comes at once */
	add_box (quick, 1.0f, 2.0f, 1.0f, 0.0f, 0.0);
	lrg_hull_set_opening (quick, lrg_hull_add_opening (quick, "mouth", 1, 0, low, 0.05, 0.0), 1.0);
	g_object_set (quick, "wall-heat", 0.0, NULL);
	put_at (quick, 100.0f);
	for (i = 0; i < 600; i++)
		lrg_hull_step (quick, 1.0 / 60.0);
	g_assert_true (lrg_hull_get_room (quick, 1, &s));
	physics_check ("depth", "Air pressed together at 100 m without losing heat", "Poisson, T V^0.4", "K",
	               293.15 * pow (s.air.pressure / 101325.0, 0.4 / 1.4), s.air.temperature, 6.0);
}

/* A bottle of 200 bar empties a ballast tank at 50 m through its flood port. */
static void
test_blow (void)
{
	const gfloat       low[3] = { 0.0f, -0.5f, 0.0f };
	const gfloat       high[3] = { 0.0f, 0.5f, 0.0f };
	g_autoptr(LrgHull) hull = lrg_hull_new ();
	LrgAirSample       air;
	LrgHullRoomState   s;
	gdouble            gas[LRG_AIR_N_SPECIES];
	gdouble            gas_after[LRG_AIR_N_SPECIES];
	gdouble            water;
	gdouble            water_after;
	guint              bottle;
	guint              valve;
	guint              i;

	put_at (hull, 50.0f);
	add_box (hull, 1.0f, 1.0f, 1.0f, 0.0f, 1.0);
	lrg_air_sample_init_standard (&air, 200e5, 283.15, 0.0);
	bottle = lrg_hull_add_bottle (hull, "air", high, 0.05, &air);
	g_assert_cmpuint (bottle, ==, 2);
	lrg_hull_set_opening (hull, lrg_hull_add_opening (hull, "flood port", 1, 0, low, 0.02, 0.0), 1.0);
	valve = lrg_hull_add_opening (hull, "blow", bottle, 1, high, 5e-5, 0.0);
	lrg_hull_step (hull, 0.1);
	g_assert_true (lrg_hull_get_room (hull, 1, &s));
	g_assert_cmpfloat (s.share, >, 0.99);
	lrg_hull_get_total (hull, &water, gas, NULL);
	lrg_hull_set_opening (hull, valve, 1.0);
	for (i = 0; i < 60 * 60; i++)
		lrg_hull_step (hull, 1.0 / 60.0);
	g_assert_true (lrg_hull_get_room (hull, 1, &s));
	g_test_message ("tank %.1f %% water after a minute, air at %.2f bar, %.1f K", 100.0 * s.share, 1e-5 * s.air.pressure, s.air.temperature);
	/* 50 l at 200 bar are 1.67 m3 at 6 bar: enough */
	g_assert_cmpfloat (s.share, <, 0.03);
	lrg_hull_get_total (hull, &water_after, gas_after, NULL);
	g_assert_cmpfloat_with_epsilon (water, water_after, 1e-9 * 1027.0);
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		g_assert_cmpfloat_with_epsilon (gas[i], gas_after[i], 1e-9 * 12.0);
}

/* Two rooms with a door between them, a hole in the first: the water gets as high
 * on both sides, the air is trapped above, and nobody loses anything, at any
 * length of the steps. */
static void
test_two_rooms (void)
{
	static const gdouble steps[] = { 0.001, 1.0 / 60.0, 0.1, 0.5 };
	gdouble              shares[G_N_ELEMENTS (steps)][2];
	guint                k;

	for (k = 0; k < G_N_ELEMENTS (steps); k++)
	{
		g_autoptr(LrgHull) hull = lrg_hull_new ();
		LrgHullWall        wall;
		LrgHullRoomState   s[2];
		gfloat             m[16];
		gdouble            water;
		gdouble            energy[2];
		gdouble            gas[2][LRG_AIR_N_SPECIES];
		gdouble            t;

		put_at (hull, 20.0f);
		g_object_set (hull, "noise", 0.0, "creep", 0.0, NULL);
		add_box (hull, 3.0f, 2.0f, 2.0f, -1.5f, 0.0);
		add_box (hull, 3.0f, 2.0f, 2.0f, 1.5f, 0.0);
		lrg_hull_wall_init (&wall, LRG_HULL_PLATE, 2.0, 0.05, "hy-80");
		wall.width = 3.0;
		/* the floor of the first, z going up through it */
		lrg_math3d_identity (m);
		m[0] = 1.0f; m[5] = 0.0f; m[6] = -1.0f; m[9] = 1.0f; m[10] = 0.0f;
		m[12] = -1.5f;
		m[13] = -1.0f;
		g_assert_cmpuint (lrg_hull_add_part (hull, "floor", &wall, m, LRG_HULL_SEA, 1, 0.0), ==, 1);
		/* a door of 1.6 x 0.7 m across x */
		lrg_hull_wall_init (&wall, LRG_HULL_PLATE, 0.7, 0.01, "mild-steel");
		wall.height = 1.6;
		memset (m, 0, sizeof m);
		m[2] = -1.0f; m[5] = 1.0f; m[8] = 1.0f; m[15] = 1.0f;
		g_assert_cmpuint (lrg_hull_add_part (hull, "door", &wall, m, 1, 2, 0.0), ==, 2);
		lrg_hull_set_door (hull, 2, 1.0);
		lrg_hull_pierce (hull, 1, NULL, 0.01);
		lrg_hull_get_total (hull, &water, gas[0], &energy[0]);
		for (t = 0.0; t < 100.0; t += steps[k])
			lrg_hull_step (hull, steps[k]);
		g_assert_true (lrg_hull_get_room (hull, 1, &s[0]) && lrg_hull_get_room (hull, 2, &s[1]));
		g_test_message ("steps of %g s: %.2f and %.2f %% full, %.0f and %.0f Pa", steps[k], 100.0 * s[0].share, 100.0 * s[1].share,
		                s[0].air.pressure, s[1].air.pressure);
		g_assert_cmpfloat_with_epsilon (s[0].level, s[1].level, 0.02);
		shares[k][0] = s[0].share;
		shares[k][1] = s[1].share;
		lrg_hull_get_total (hull, &water, gas[1], &energy[1]);
		g_assert_cmpfloat_with_epsilon (water, 0.0, 1e-6);
		g_assert_cmpfloat_with_epsilon (gas[1][LRG_AIR_OXYGEN], gas[0][LRG_AIR_OXYGEN], 1e-10);
		g_assert_cmpfloat_with_epsilon (energy[1], energy[0], 1e-6 * energy[0]);
	}
	for (k = 1; k < G_N_ELEMENTS (steps); k++)
	{
		g_assert_cmpfloat_with_epsilon (shares[k][0], shares[0][0], 0.01);
		g_assert_cmpfloat_with_epsilon (shares[k][1], shares[0][1], 0.01);
	}
}

/* A pump of 10 l/s against 100 m of water and more. */
static void
test_pump (void)
{
	const gfloat       low[3] = { 0.0f, -0.9f, 0.0f };
	g_autoptr(LrgHull) hull = lrg_hull_new ();
	LrgHullRoomState   s;
	gdouble            rate;
	gdouble            power;
	guint              pump;
	guint              i;

	put_at (hull, 100.0f);
	add_box (hull, 1.0f, 2.0f, 1.0f, 0.0f, 0.5);
	pump = lrg_hull_add_pump (hull, "bilge", 1, 0, low, 0.01, 4e6, FALSE);
	lrg_hull_set_pump (hull, pump, 1.0);
	lrg_hull_step (hull, 1.0 / 60.0);
	g_assert_cmpfloat (lrg_hull_get_pump (hull, pump, &rate, &power), ==, 1.0);
	physics_check ("depth", "Pump of 10 l/s and 40 bar at 100 m moves", "Q sqrt (1 - p / 40 bar)", "l/s", 10.0 * sqrt (1.0 - 1.01 / 4.0), 1e3 * rate, 0.03);
	g_assert_cmpfloat_with_epsilon (power, rate * 1.0e6, 0.02 * power + 200.0);
	for (i = 0; i < 60 * 200; i++)
		lrg_hull_step (hull, 1.0 / 60.0);
	g_assert_true (lrg_hull_get_room (hull, 1, &s));
	/* down to its mouth */
	g_assert_cmpfloat (s.share, <, 0.07);
	g_assert_cmpfloat (s.share, >, 0.03);
	/* too deep for it */
	put_at (hull, 500.0f);
	lrg_hull_set_water (hull, 1, 0.5);
	lrg_hull_step (hull, 1.0 / 60.0);
	(void) lrg_hull_get_pump (hull, pump, &rate, NULL);
	g_assert_cmpfloat (rate, ==, 0.0);
}

static guint counted[LRG_HULL_EVENT_JAM + 1];

static void
on_event (LrgHull            *hull,
          const LrgHullEvent *event,
          gpointer            data)
{
	g_assert_cmpuint (event->kind, <=, LRG_HULL_EVENT_JAM);
	g_assert_true (isfinite (event->energy) && isfinite (event->load));
	counted[event->kind]++;
	if (event->kind == LRG_HULL_EVENT_IMPLODE)
		*(LrgHullEvent *) data = *event;
	(void) hull;
}

/* A tube of 2 m with frames goes down until it folds: at the depth its formula
 * says, after it has creaked more and more. */
static void
test_crush (void)
{
	g_autoptr(LrgHull)         hull = lrg_hull_new ();
	g_autoptr(LrgPhysicsShape) tube = lrg_physics_shape_new_cylinder (1.0f, 2.0f);
	LrgHullWall                wall;
	LrgHullStrength            strength;
	LrgHullPartState           part;
	LrgHullRoomState           room;
	LrgHullEvent               end;
	gfloat                     m[16];
	gdouble                    depth;
	gdouble                    crush;
	guint                      early;

	memset (counted, 0, sizeof counted);
	memset (&end, 0, sizeof end);
	g_signal_connect (hull, "event", G_CALLBACK (on_event), &end);
	g_object_set (hull, "creep", 0.0, NULL);
	g_assert_cmpuint (lrg_hull_add_room (hull, "cabin", tube, NULL, NULL, 0.0), ==, 1);
	lrg_hull_wall_init (&wall, LRG_HULL_CYLINDER, 1.0, 0.01, "mild-steel");
	wall.width = 4.0;
	wall.spacing = 0.5;
	wall.rib_height = 0.08;
	wall.rib_thickness = 0.01;
	lrg_math3d_identity (m);
	g_assert_cmpuint (lrg_hull_add_part (hull, "tube", &wall, m, LRG_HULL_SEA, 1, 0.0), ==, 1);
	g_assert_true (lrg_hull_wall_get_strength (&wall, &strength));
	put_at (hull, 10.0f);
	lrg_hull_step (hull, 1.0 / 60.0);
	crush = lrg_hull_get_crush_depth (hull, NULL);
	g_test_message ("holds %.2f MPa, %.0f m", 1e-6 * strength.collapse, crush);
	for (depth = 0.0; depth < 0.6 * crush; depth += 0.05)
	{
		put_at (hull, (gfloat) depth);
		lrg_hull_step (hull, 1.0 / 60.0);
	}
	early = counted[LRG_HULL_EVENT_CREAK] + counted[LRG_HULL_EVENT_POP] + counted[LRG_HULL_EVENT_GROAN];
	g_assert_cmpuint (counted[LRG_HULL_EVENT_LEAK], ==, 0);
	for (; counted[LRG_HULL_EVENT_IMPLODE] == 0 && depth < 2.0 * crush; depth += 0.05)
	{
		put_at (hull, (gfloat) depth);
		lrg_hull_step (hull, 1.0 / 60.0);
	}
	physics_check ("depth", "Steel tube of 2 m, 10 mm, frames each 50 cm, folds at", "its collapse pressure; cracked welds take 4 % at most", "m", crush, depth, 0.04 * crush);
	g_test_message ("%u sounds to 60 %%, %u creaks, %u pops, %u groans and %u leaks in all", early, counted[LRG_HULL_EVENT_CREAK],
	                counted[LRG_HULL_EVENT_POP], counted[LRG_HULL_EVENT_GROAN], counted[LRG_HULL_EVENT_LEAK]);
	g_assert_cmpuint (early, >, 2);
	g_assert_cmpuint (counted[LRG_HULL_EVENT_CREAK] + counted[LRG_HULL_EVENT_POP] + counted[LRG_HULL_EVENT_GROAN], >, 2 * early);
	g_assert_cmpuint (counted[LRG_HULL_EVENT_LEAK], >=, 3);
	g_assert_cmpuint (end.part, ==, 1);
	g_assert_cmpfloat (end.volume, >, 10.0);
	g_assert_true (lrg_hull_get_part (hull, 1, &part));
	g_assert_true (part.broken);
	/* the sea is in within seconds, and what air there was is as pressed as it, and still hot */
	for (early = 0; early < 600; early++)
		lrg_hull_step (hull, 1.0 / 60.0);
	g_assert_true (lrg_hull_get_room (hull, 1, &room));
	g_assert_cmpfloat (room.share, >, 0.75);
	g_assert_cmpfloat_with_epsilon (room.air.pressure, strength.collapse, 0.1 * strength.collapse);
	g_assert_cmpuint (counted[LRG_HULL_EVENT_FLOODED], <=, 1);
	/* a new wall */
	g_assert_cmpfloat (lrg_hull_weld (hull, 1, 1.0), ==, 1.0);
	g_assert_true (lrg_hull_get_part (hull, 1, &part));
	g_assert_false (part.broken);
}

/* With creep a wall at nine tenths gives way after a while. */
static void
test_creep (void)
{
	g_autoptr(LrgHull) hull = lrg_hull_new ();
	LrgHullWall        wall;
	LrgHullPartState   part;
	gfloat             m[16];
	gdouble            t;

	add_box (hull, 10.0f, 4.0f, 10.0f, 0.0f, 0.0);
	lrg_hull_wall_init (&wall, LRG_HULL_DISC, 0.5, 0.02, "mild-steel");
	lrg_math3d_identity (m);
	g_assert_cmpuint (lrg_hull_add_part (hull, "hatch", &wall, m, LRG_HULL_SEA, 1, 2e6), ==, 1);
	put_at (hull, 179.0f);
	for (t = 0.0; t < 600.0; t += 1.0 / 30.0)
	{
		lrg_hull_step (hull, 1.0 / 30.0);
		lrg_hull_set_water (hull, 1, 0.0);
		g_assert_true (lrg_hull_get_part (hull, 1, &part));
		if (part.broken)
			break;
	}
	g_test_message ("nine tenths of its load for %.0f s", t);
	g_assert_cmpfloat (t, >, 8.0);
	g_assert_cmpfloat (t, <, 180.0);
}

/* Anything, in any order, for long: nothing is lost and nothing is no number. */
static void
test_books (void)
{
	g_autoptr(GRand)           rand = g_rand_new_with_seed (7);
	g_autoptr(LrgHull)         hull = lrg_hull_new ();
	g_autoptr(LrgPhysicsShape) ball = lrg_physics_shape_new_sphere (0.8f);
	g_autoptr(LrgPhysicsShape) tube = lrg_physics_shape_new_cylinder (0.7f, 1.0f);
	LrgHullWall                wall;
	LrgAirSample               air;
	gfloat                     m[16];
	gfloat                     at[3] = { 0.0f, 0.0f, 0.0f };
	gdouble                    water[2];
	gdouble                    energy[2];
	gdouble                    gas[2][LRG_AIR_N_SPECIES];
	guint                      i;
	guint                      k;

	g_object_set (hull, "noise", 5.0, NULL);
	for (i = 0; i < 6; i++)
	{
		lrg_math3d_identity (m);
		m[12] = 1.5f * (gfloat) i;
		if (i % 3 == 0)
			add_box (hull, 1.4f, 1.6f, 1.2f, m[12], 0.3);
		else
			g_assert_cmpuint (lrg_hull_add_room (hull, NULL, i % 3 == 1 ? ball : tube, m, NULL, 0.1 * i), ==, i + 1);
	}
	lrg_air_sample_init_standard (&air, 150e5, 290.0, 0.0);
	g_assert_cmpuint (lrg_hull_add_bottle (hull, NULL, at, 0.02, &air), ==, 7);
	lrg_hull_wall_init (&wall, LRG_HULL_DISC, 0.3, 0.02, "mild-steel");
	for (i = 0; i < 12; i++)
	{
		lrg_math3d_identity (m);
		m[12] = 1.5f * (gfloat) (i % 6);
		m[13] = i < 6 ? 0.5f : -0.4f;
		g_assert_cmpuint (lrg_hull_add_part (hull, NULL, &wall, m, i < 6 ? 0 : i - 5, i < 6 ? i + 1 : (i - 5) % 6 + 1, 0.0), ==, i + 1);
	}
	for (i = 0; i < 6; i++)
	{
		at[0] = 1.5f * (gfloat) i;
		at[1] = i & 1 ? 0.6f : -0.6f;
		g_assert_cmpuint (lrg_hull_add_opening (hull, NULL, i + 1, i & 1 ? 0 : (i + 1) % 6 + 1, at, 0.003 * (i + 1), 0.2 * (i % 3)), ==, i + 1);
		g_assert_cmpuint (lrg_hull_add_pump (hull, NULL, i + 1, i & 1 ? 0 : (i + 1) % 6 + 1, at, 0.01, 1e6, FALSE), ==, i + 1);
	}
	g_assert_cmpuint (lrg_hull_add_opening (hull, NULL, 7, 1, at, 1e-5, 0.0), ==, 7);
	g_assert_cmpuint (lrg_hull_add_pump (hull, NULL, 2, 7, at, 0.005, 2e7, TRUE), ==, 7);
	lrg_hull_get_total (hull, &water[0], gas[0], &energy[0]);
	for (i = 0; i < 1200; i++)
	{
		const gdouble dt = pow (10.0, g_rand_double_range (rand, -3.0, -0.3));

		if (i % 10 == 0)
		{
			const gfloat turn[3] = { (gfloat) g_rand_double_range (rand, -60, 60), 20.0f, (gfloat) g_rand_double_range (rand, -60, 60) };
			const gfloat place[3] = { 0.0f, (gfloat) g_rand_double_range (rand, -80.0, 2.0), 0.0f };
			const gfloat one[3] = { 1.0f, 1.0f, 1.0f };

			lrg_math3d_compose (place, turn, one, m);
			lrg_hull_set_pose (hull, m, 0.0);
			lrg_hull_set_opening (hull, g_rand_int_range (rand, 1, 8), g_rand_double_range (rand, -0.5, 1.5));
			lrg_hull_set_pump (hull, g_rand_int_range (rand, 1, 8), g_rand_double_range (rand, -0.5, 1.5));
			lrg_hull_set_door (hull, g_rand_int_range (rand, 1, 13), g_rand_double_range (rand, -1.5, 1.0));
		}
		if (i % 97 == 0)
			lrg_hull_pierce (hull, g_rand_int_range (rand, 1, 13), NULL, pow (10.0, g_rand_double_range (rand, -6.0, -2.0)));
		if (i % 89 == 0)
			(void) lrg_hull_weld (hull, g_rand_int_range (rand, 1, 13), 1.0);
		lrg_hull_step (hull, dt);
		for (k = 1; k <= 7; k++)
		{
			LrgHullRoomState s;

			g_assert_true (lrg_hull_get_room (hull, k, &s));
			g_assert_true (isfinite (s.air.pressure) && isfinite (s.air.temperature) && isfinite (s.level) && isfinite (s.water));
			g_assert_cmpfloat (s.water, >=, 0.0);
			g_assert_cmpfloat (s.air.pressure, >=, 0.0);
			g_assert_cmpfloat (s.air.pressure, <, 5e7);
			g_assert_cmpfloat (s.air.temperature, >, 1.0);
			g_assert_cmpfloat (s.air.temperature, <=, 3001.0);
		}
	}
	lrg_hull_get_total (hull, &water[1], gas[1], &energy[1]);
	g_test_message ("water %.3g kg off, oxygen %.3g kg, energy %.3g of %.3g J", water[1] - water[0],
	                gas[1][LRG_AIR_OXYGEN] - gas[0][LRG_AIR_OXYGEN], energy[1] - energy[0], energy[0]);
	physics_check ("depth", "Water lost in 1200 odd steps with 12 walls, 7 valves, 7 pumps", "the books", "g", 0.0, 1e3 * (water[1] - water[0]), 0.01);
	for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		g_assert_cmpfloat_with_epsilon (gas[1][k], gas[0][k], 1e-7);
	g_assert_cmpfloat_with_epsilon (energy[1], energy[0], 1e-3 * energy[0]);
}

/* Down at 1 m/s in a room that floods, with and without swallowing. */
static void
test_ears (void)
{
	LrgDepthEars                 calm = { 0.0, 0.0, 0.0, FALSE };
	LrgDepthEars                 scared = { 0.0, 0.0, 0.0, FALSE };
	LrgDepthEars                *other = NULL;
	gdouble                      hurt = 0.0;
	guint                        i;

	for (i = 0; i < 60 * 20; i++)
	{
		const gdouble p = 101325.0 + 1027.0 * 9.81 * i / 60.0;

		lrg_depth_ears_step (&calm, p, i % 60 < 40, 1.0 / 60.0);
		lrg_depth_ears_step (&scared, p, FALSE, 1.0 / 60.0);
		g_assert_cmpfloat (calm.pain, <, 0.2);
		if (hurt == 0.0 && scared.pain > 0.0)
			hurt = i / 60.0;
	}
	/* below a metre, as every swimmer knows */
	g_assert_cmpfloat (hurt, >, 0.5);
	g_assert_cmpfloat (hurt, <, 1.0);
	g_assert_false (calm.torn);
	g_assert_true (scared.torn);
	/* up again it clears by itself */
	for (i = 0; i < 600; i++)
		lrg_depth_ears_step (&calm, 101325.0, FALSE, 1.0 / 60.0);
	g_assert_cmpfloat (fabs (calm.squeeze), <, 2100.0);
	lrg_depth_ears_step (&calm, NAN, TRUE, 0.1);
	lrg_depth_ears_step (&calm, 1e5, TRUE, NAN);
	g_assert_true (isfinite (calm.squeeze));
	other = lrg_depth_ears_copy (&calm);
	g_assert_cmpfloat (other->middle, ==, calm.middle);
	lrg_depth_ears_free (other);
}

static void
test_hull_limits (void)
{
	g_autoptr(LrgHull)         hull = lrg_hull_new ();
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (1.0f, 1.0f, 1.0f);
	LrgHullWall                wall;
	LrgHullRoomState           s;
	LrgHullPartState           p;
	LrgAirSample               air;
	gfloat                     m[16];
	const gfloat               at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               none[3] = { NAN, 0.0f, 0.0f };
	gboolean                   under;
	guint                      i;

	/* without anything */
	lrg_hull_step (hull, 0.1);
	g_assert_false (lrg_hull_get_room (hull, 1, &s));
	g_assert_false (lrg_hull_get_part (hull, 0, &p));
	g_assert_cmpfloat (lrg_hull_get_crush_depth (hull, NULL), ==, 0.0);
	g_assert_cmpuint (lrg_hull_sample (hull, none, &air, &under), ==, 0);
	lrg_hull_wall_init (&wall, LRG_HULL_PLATE, 1.0, 0.01, NULL);
	lrg_math3d_identity (m);
	g_assert_cmpuint (lrg_hull_add_part (hull, NULL, &wall, m, 0, 1, 0.0), ==, 0);
	g_assert_cmpuint (lrg_hull_add_opening (hull, NULL, 0, 0, at, 1.0, 0.0), ==, 0);
	g_assert_cmpuint (lrg_hull_add_room (hull, "a", box, NULL, NULL, NAN), ==, 1);
	g_assert_cmpuint (lrg_hull_find_room (hull, "a"), ==, 1);
	g_assert_cmpuint (lrg_hull_find_part (hull, "a"), ==, 0);
	g_assert_cmpuint (lrg_hull_add_opening (hull, NULL, 0, 1, at, NAN, 0.0), ==, 0);
	g_assert_cmpuint (lrg_hull_add_opening (hull, NULL, 0, 1, none, 1.0, 0.0), ==, 0);
	g_assert_cmpuint (lrg_hull_add_pump (hull, NULL, 0, 1, at, INFINITY, 1.0, FALSE), ==, 0);
	g_assert_cmpuint (lrg_hull_add_part (hull, NULL, &wall, m, 0, 1, INFINITY), ==, 1);
	m[13] = NAN;
	lrg_hull_set_pose (hull, m, 0.0);
	lrg_math3d_identity (m);
	lrg_hull_set_pose (hull, m, INFINITY);
	lrg_hull_step (hull, NAN);
	lrg_hull_step (hull, -1.0);
	lrg_hull_step (hull, INFINITY);
	lrg_hull_set_door (hull, 1, NAN);
	lrg_hull_pierce (hull, 1, NULL, INFINITY);
	lrg_hull_hit (hull, 1, INFINITY, 1.0);
	lrg_hull_damage (hull, 1, NAN);
	g_assert_cmpfloat (lrg_hull_release (hull, 1, LRG_AIR_PROPANE, NAN, 300.0), ==, 0.0);
	g_assert_cmpfloat (lrg_hull_release (hull, 1, LRG_AIR_PROPANE, 0.1, 300.0), ==, 0.1);
	g_assert_cmpfloat (lrg_hull_release (hull, 1, LRG_AIR_OXYGEN, -1e9, 300.0), <, 0.0);
	lrg_hull_step (hull, 0.5);
	g_assert_true (lrg_hull_get_room (hull, 1, &s));
	g_assert_true (isfinite (s.air.pressure));
	/* at the bottom of the deepest sea, all of the wall open */
	put_at (hull, 11000.0f);
	for (i = 0; i < 100; i++)
	{
		lrg_hull_step (hull, 0.5);
		g_assert_true (lrg_hull_get_room (hull, 1, &s));
		g_assert_true (isfinite (s.air.pressure) && isfinite (s.air.temperature));
	}
	g_assert_cmpfloat (s.share, >, 0.98);
	/* and back in the air */
	put_at (hull, -100.0f);
	for (i = 0; i < 100; i++)
		lrg_hull_step (hull, 0.5);
	g_assert_true (lrg_hull_get_room (hull, 1, &s));
	g_assert_true (isfinite (s.air.pressure));
	g_assert_cmpfloat (s.air.pressure, <, 1.2e5);
	/* more rooms than there may be */
	for (i = 1; i < 100; i++)
		if (lrg_hull_add_room (hull, NULL, box, NULL, NULL, 0.0) == 0)
			break;
	g_assert_cmpuint (i, ==, 64);
}

/* ==========================================================================
 * What gives before anything breaks
 * ========================================================================== */

static void
test_squeeze (void)
{
	LrgHullWall     w;
	LrgHullStrength s;
	gdouble         radius;
	gdouble         length;
	gdouble         volume;
	gdouble         p;
	gdouble         low;
	gdouble         high;
	gdouble         off;
	guint           i;

	/* Lame's thin tube with closed ends: hoop p r / t, along it half as much */
	lrg_hull_wall_init (&w, LRG_HULL_CYLINDER, 1.0, 0.01, "mild-steel");
	w.width = 3.0;
	volume = lrg_hull_wall_get_squeeze (&w, 1.5e6, &radius, &length);
	physics_check ("depth", "Steel tube of 2 m, 10 mm, 15 bar: its radius shrinks", "thin tube, p r² (1 - nu / 2) / E t", "mm",
	               1e3 * 1.5e6 * 0.85 / (206e9 * 0.01), 1e3 * radius, 1e-3);
	physics_check ("depth", "The same, 3 m long: it gets shorter", "thin tube, p r l (1 - 2 nu) / 2 E t", "mm",
	               1e3 * 1.5e6 * 3.0 * 0.4 / (2.0 * 206e9 * 0.01), 1e3 * length, 1e-3);
	physics_check ("depth", "The same: volume and lift it loses", "thin tube, V p r (5 - 4 nu) / 2 E t", "l",
	               1e3 * G_PI * 3.0 * 1.5e6 * (5.0 - 1.2) / (2.0 * 206e9 * 0.01), 1e3 * volume, 0.01);
	/* frames hold it */
	w.spacing = 0.5;
	w.rib_height = 0.06;
	w.rib_thickness = 0.008;
	g_assert_cmpfloat (lrg_hull_wall_get_squeeze (&w, 1.5e6, NULL, NULL), <, volume);
	lrg_hull_wall_init (&w, LRG_HULL_SPHERE, 1.0, 0.05, "titanium");
	physics_check ("depth", "Titanium ball of 2 m, 50 mm, 40 MPa: its radius shrinks", "thin ball, p r² (1 - nu) / 2 E t", "mm",
	               1e3 * 40e6 * 0.66 / (2.0 * 114e9 * 0.05), 1e3 * lrg_hull_wall_get_deflection (&w, 40e6), 1e-3);
	/* small loads, where bending alone carries: tables 8 and 35 */
	lrg_hull_wall_init (&w, LRG_HULL_PLATE, 1.0, 0.02, "mild-steel");
	physics_check ("depth", "Plate of 1 x 1 m, 20 mm, welded in, bows under 20 kPa", "Timoshenko, 0.0138 q a⁴ / E t³", "mm",
	               1e3 * 0.0138 * 2e4 / (206e9 * 8e-6), 1e3 * lrg_hull_wall_get_deflection (&w, 2e4), 0.002);

	/* Out of round: it grows by 1 / (1 - p / buckling) */
	lrg_hull_wall_init (&w, LRG_HULL_CYLINDER, 1.0, 0.01, "mild-steel");
	w.width = 4.0;
	w.out_of_round = 0.012;
	g_assert_true (lrg_hull_wall_get_strength (&w, &s));
	physics_check ("depth", "Tube 12 mm out of round, at half its buckling pressure", "Timoshenko, w / (1 - p / p_cr)", "mm", 24.0,
	               1e3 * lrg_hull_wall_get_ovality (&w, 0.5 * s.buckling), 0.01);
	/* The outermost fibre yields where hoop and bending are the yield stress:
	 * looked for by halves here, solved in the library */
	{
		gdouble found[2];

		for (i = 0; i < 2; i++)
		{
			off = i == 0 ? 0.005 : 0.012;
			low = 0.0;
			high = s.buckling;
			while (high - low > 1.0)
			{
				gdouble stress;

				p = 0.5 * (low + high);
				stress = p / 0.01 + 6.0 * p * off / (1.0 - p / s.buckling) / 1e-4;
				/* the library takes the yield pressure of the skin for p r / t */
				if (stress > s.yield / 0.01)
					high = p;
				else
					low = p;
			}
			found[i] = low;
		}
		off = s.collapse;
		w.out_of_round = 0.0;
		g_assert_true (lrg_hull_wall_get_strength (&w, &s));
		physics_check ("depth", "What 12 instead of 5 mm out of round leave of its strength", "Timoshenko and Gere, 7.5: the fibre yields", "",
		               found[1] / found[0], off / s.collapse, 0.005);
	}
	/* nonsense */
	g_assert_cmpfloat (lrg_hull_wall_get_squeeze (&w, NAN, &radius, &length), ==, 0.0);
	g_assert_cmpfloat (radius, ==, 0.0);
	w.thickness = 0.0;
	g_assert_cmpfloat (lrg_hull_wall_get_squeeze (&w, 1e6, NULL, NULL), ==, 0.0);
	g_assert_cmpfloat (lrg_hull_wall_get_ovality (&w, 1e6), ==, 0.0);
	g_assert_cmpfloat (lrg_hull_wall_get_tension (&w, 1e6), ==, 0.0);
}

/* ==========================================================================
 * Cracks
 * ========================================================================== */

static void
test_cracks (void)
{
	static const gdouble steps[] = { 1e-3, 1.0 / 60.0, 0.5 };
	static const gdouble bad[] = { 0.0, -1.0, NAN, INFINITY, 1e30 };
	LrgHullMaterial      steel;
	LrgHullMaterial      glass;
	LrgHullWall          w;
	gdouble              critical;
	gdouble              until;
	gdouble              start;
	gdouble              length;
	gboolean             runs;
	guint                i;
	guint                k;

	g_assert_true (lrg_hull_material_init_preset (&steel, "mild-steel"));
	g_assert_true (lrg_hull_material_init_preset (&glass, "glass"));
	critical = lrg_hull_material_get_crack_size (&steel, 200e6);
	physics_check ("depth", "Crack in mild steel, 140 MPa m½, that runs under 200 MPa", "Griffith and Irwin, 2 (K / s)² / pi", "m",
	               2.0 / G_PI * 0.49, critical, 1e-6);
	physics_check ("depth", "Crack in glass that runs under 45 MPa", "Griffith and Irwin, 0.75 MPa m½", "mm", 1e3 * 2.0 / G_PI * pow (0.75 / 45.0, 2.0),
	               1e3 * lrg_hull_material_get_crack_size (&glass, 45e6), 1e-6);
	physics_check ("depth", "Crack of 20 cm under 200 MPa gapes", "Griffith, 4 s a / E", "mm", 1e3 * 4.0 * 200e6 * 0.1 / 206e9,
	               1e3 * lrg_hull_material_get_crack_gap (&steel, 200e6, 0.2), 1e-6);

	/* Below that it creeps, da/dt = c (K / K_c)^n: Evans' integral for the time it has
	 * left, 2 / (n - 2) (a_c / c) ((a_c / a)^(n/2 - 1) - 1), at any step */
	start = 0.3 * critical;
	until = 2.0 / (steel.crack_exponent - 2.0) * 0.5 * critical / steel.crack_creep * (pow (critical / start, 0.5 * steel.crack_exponent - 1.0) - 1.0);
	for (i = 0; i < G_N_ELEMENTS (steps); i++)
	{
		gdouble t = 0.0;

		for (length = start, runs = FALSE; !runs && t < 10.0 * until; t += steps[i])
			length = lrg_hull_material_grow_crack (&steel, 200e6, length, steps[i], 10.0, &runs);
		physics_check ("depth", physics_words ("Time that is left to a crack, in steps of %.3g s", steps[i]), "Evans 1974, the power law summed up", "s", until, t,
		               steps[i] + 1e-3 * until);
	}
	/* it runs, and never faster than it can: Mott's v (1 - critical / length) */
	length = lrg_hull_material_grow_crack (&steel, 200e6, 4.0 * critical, 1e-4, 100.0, &runs);
	g_assert_true (runs);
	physics_check ("depth", "Speed of one four times as long as critical", "Mott 1948, v (1 - a_c / a)", "m/s", 0.75 * steel.crack_speed,
	               0.5 * (length - 4.0 * critical) / 1e-4, 1.5);
	g_assert_cmpfloat (lrg_hull_material_grow_crack (&steel, 200e6, 4.0 * critical, 10.0, 2.0, &runs), <=, 2.0);
	/* thirty times a longer life for a fifth less stress: static fatigue of glass, n = 16 */
	{
		gdouble life[2];

		for (k = 0; k < 2; k++)
		{
			const gdouble stress = k == 0 ? 20e6 : 16e6;

			length = 2.75e-4;
			runs = FALSE;
			for (life[k] = 0.0; !runs && life[k] < 1e9; life[k] += 0.01 * (k == 0 ? 1.0 : 35.0))
				length = lrg_hull_material_grow_crack (&glass, stress, length, 0.01 * (k == 0 ? 1.0 : 35.0), 1.0, &runs);
			g_test_message ("a scratch of 0.3 mm in glass under %.0f MPa: %.4g s", 1e-6 * stress, life[k]);
			if (life[k] > 1e6)
				break;
		}
		physics_check ("depth", "A pane under 16 instead of 20 MPa lasts longer by", "static fatigue of glass, 1.25^16 (Wiederhorn)", "times", pow (1.25, 16.0),
		               life[1] / life[0], 1.5);
	}

	/* a leak before a break: where the critical length is more than twice the plate */
	lrg_hull_wall_init (&w, LRG_HULL_CYLINDER, 1.0, 0.01, "mild-steel");
	g_assert_cmpfloat (lrg_hull_material_get_crack_size (&w.material, w.material.yield), >, 2.0 * w.thickness);
	lrg_hull_wall_init (&w, LRG_HULL_DISC, 0.2, 0.04, "acrylic");
	g_assert_cmpfloat (lrg_hull_material_get_crack_size (&w.material, w.material.ultimate), <, 2.0 * w.thickness);

	/* Glued layers, NTSB MIR-25-36: five of 25 mm, the joints 1-2 and 3-4 open.  Three
	 * packs of 1, 2 and 2 resist as the cubes of their thickness */
	lrg_hull_wall_init (&w, LRG_HULL_CYLINDER, 0.775, 0.127, "carbon-fibre");
	w.width = 2.4;
	{
		LrgHullStrength s;

		g_assert_true (lrg_hull_wall_get_strength (&w, &s));
		physics_check ("depth", "Titan's second tube, sound, collapses at", "its makers' analysis: 7500 m (NTSB); the material is fitted to it", "MPa",
		               76.0, 1e-6 * s.collapse, 2.0);
		/* it went at 3363 m, 34 MPa */
		g_assert_cmpfloat (lrg_hull_wall_get_split_strength (&w, 1u | 4u, 1.0), <, 34e6);
		g_assert_cmpfloat (lrg_hull_wall_get_split_strength (&w, 1u | 4u, 0.3), >, 40e6);
		g_assert_cmpfloat (lrg_hull_wall_get_split_strength (&w, 0, 1.0), ==, s.collapse);
	}

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		for (k = 0; k < G_N_ELEMENTS (bad); k++)
		{
			(void) lrg_hull_material_grow_crack (&steel, bad[i], bad[k], 0.1, 1.0, &runs);
			(void) lrg_hull_material_grow_crack (&steel, 1e8, bad[i], bad[k], 1.0, &runs);
			length = lrg_hull_material_grow_crack (&steel, bad[i], 0.1, bad[k], 1.0, &runs);
			g_assert_true (length >= 0.1 && length <= 1.0);
		}
		g_assert_true (lrg_hull_material_get_crack_size (&steel, bad[i]) >= 0.0);
	}
}

/* ==========================================================================
 * How long it takes
 * ========================================================================== */

static void
test_collapse_time (void)
{
	LrgHullWall w;
	gdouble     seen;
	gdouble     speed;
	gdouble     t;

	/* a ball that weighs next to nothing is Rayleigh's hollow */
	lrg_hull_wall_init (&w, LRG_HULL_SPHERE, 1.0, 1e-3, "glass");
	w.material.density = 1.0;
	t = lrg_hull_wall_get_collapse_time (&w, 1e6, 0.0, 1000.0, &seen, &speed);
	physics_check ("depth", "A ball of 2 m that shatters under 1 MPa is gone after", "Rayleigh 1917, 0.915 R sqrt (rho / p)", "ms", 28.92, 1e3 * t, 0.6);
	/* J. Mar. Sci. Eng. 13 (2025) 1180, figure 4b: a tube of 6061-T6, 38.1 x 0.89 mm,
	 * 254 mm long, free under 2.6 MPa: its middle is faster than 1 m/s from 0.7 to
	 * 1.8 ms, and at 28 m/s in the end */
	lrg_hull_wall_init (&w, LRG_HULL_CYLINDER, 0.0186, 0.00089, "aluminium");
	w.width = 0.254;
	w.material.yield = 276e6;
	w.material.ultimate = 310e6;
	(void) lrg_hull_wall_get_collapse_time (&w, 2.6e6 + 101325.0, 101325.0, 998.0, &seen, &speed);
	physics_check ("depth", "Aluminium tube of 38 mm under 2.6 MPa, in motion until its walls meet", "J. Mar. Sci. Eng. 13 (2025) 1180, measured", "ms",
	               1.1, 1e3 * seen, 0.2);
	physics_check ("depth", "Its walls get as fast as", "the same, measured", "m/s", 28.0, speed, 10.0);
	/* the boat of the example, and one like Titan at 3363 m */
	lrg_hull_wall_init (&w, LRG_HULL_CYLINDER, 1.0, 0.01, "mild-steel");
	w.width = 3.0;
	t = lrg_hull_wall_get_collapse_time (&w, 1.6e6, 1e5, 1027.0, &seen, &speed);
	g_test_message ("a cabin of 2 x 3 m at 150 m: %.0f ms, %.0f m/s", 1e3 * t, speed);
	g_assert_cmpfloat (t, >, 0.02);
	g_assert_cmpfloat (t, <, 0.08);
	lrg_hull_wall_init (&w, LRG_HULL_CYLINDER, 0.775, 0.127, "carbon-fibre");
	w.width = 2.4;
	t = lrg_hull_wall_get_collapse_time (&w, 34.5e6, 1e5, 1047.0, &seen, &speed);
	physics_check ("depth", "One like Titan at 3363 m falls in within", "\"a few milliseconds\"; Rayleigh 5.2 with pieces that weigh nothing", "ms", 5.2, 1e3 * t, 1.5);
	/* nothing collapses */
	g_assert_cmpfloat (lrg_hull_wall_get_collapse_time (&w, 1e5, 1e5, 1000.0, NULL, NULL), ==, 0.0);
	g_assert_cmpfloat (lrg_hull_wall_get_collapse_time (&w, NAN, 1e5, 1000.0, NULL, NULL), ==, 0.0);
	g_assert_cmpfloat (lrg_hull_wall_get_collapse_time (&w, 1e6, 1e5, 0.0, NULL, NULL), ==, 0.0);
	lrg_hull_wall_init (&w, LRG_HULL_PLATE, 1.0, 0.01, NULL);
	g_assert_cmpfloat (lrg_hull_wall_get_collapse_time (&w, 1e6, 1e5, 1000.0, NULL, NULL), ==, 0.0);
}

static void
test_jet_breakup (void)
{
	LrgHullJet jet;

	memset (&jet, 0, sizeof jet);
	jet.width = 1e-3f;
	jet.speed = 52.0f;
	lrg_hull_jet_break_up (&jet, 1.2);
	physics_check ("depth", "Jet from a slit of 1 mm at 140 m holds together for", "Levich, Reitz and Bracco: 7 d sqrt (rho / rho_air)", "cm",
	               0.7 * sqrt (1025.0 / 1.2), 100.0 * jet.breakup, 0.05);
	physics_check ("depth", "Its drops are then", "Pilch and Erdman 1987, We = 12", "mm", 1e3 * 12.0 * 0.074 / (1.2 * 2704.0), 1e3 * jet.drops, 0.002);
	jet.speed = 1.0f;
	lrg_hull_jet_break_up (&jet, 1.2);
	physics_check ("depth", "A slow one of 1 m/s", "Weber 1931, 13 d sqrt (We)", "cm", 1.3 * sqrt (1025.0 * 1e-3 / 0.074), 100.0 * jet.breakup, 0.05);
	jet.speed = NAN;
	lrg_hull_jet_break_up (&jet, 1.2);
	g_assert_cmpfloat (jet.breakup, ==, 0.0f);
	jet.speed = 10.0f;
	lrg_hull_jet_break_up (&jet, 0.0);
	g_assert_cmpfloat (jet.breakup, ==, 0.0f);
}

/* Two cabins of steel with a bulkhead that goes down and is lost. */
static LrgHull *
make_boat (guint         seed,
           const gchar  *material,
           LrgHullEvent *last)
{
	LrgHull                   *hull = lrg_hull_new ();
	g_autoptr(LrgPhysicsShape) tube = lrg_physics_shape_new_cylinder (1.0f, 1.5f);
	LrgHullWall                wall;
	gfloat                     m[16];
	guint                      i;

	g_object_set (hull, "seed", seed, NULL);
	if (last != NULL)
		g_signal_connect (hull, "event", G_CALLBACK (on_event), last);
	lrg_math3d_identity (m);
	for (i = 0; i < 2; i++)
	{
		m[13] = i == 0 ? -1.5f : 1.5f;
		g_assert_cmpuint (lrg_hull_add_room (hull, i == 0 ? "lower" : "upper", tube, m, NULL, 0.0), ==, i + 1u);
	}
	for (i = 0; i < 2; i++)
	{
		m[13] = i == 0 ? -1.5f : 1.5f;
		lrg_hull_wall_init (&wall, LRG_HULL_CYLINDER, 1.0, 0.01, material);
		wall.width = 3.0;
		wall.spacing = 0.5;
		wall.rib_height = 0.06;
		wall.rib_thickness = 0.008;
		wall.quality = i == 0 ? 1.0 : 0.9;
		g_assert_cmpuint (lrg_hull_add_part (hull, "tube", &wall, m, LRG_HULL_SEA, i + 1u, 0.0), ==, i + 1u);
	}
	{
		const gfloat across[16] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, -1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f };

		lrg_hull_wall_init (&wall, LRG_HULL_DISC, 1.0, 0.02, "mild-steel");
		g_assert_cmpuint (lrg_hull_add_part (hull, "bulkhead", &wall, across, 1, 2, 0.0), ==, 3);
		lrg_hull_wall_init (&wall, LRG_HULL_DISC, 0.45, 0.03, "mild-steel");
		wall.clamped = FALSE;
		g_assert_cmpuint (lrg_hull_add_part (hull, "hatch", &wall, across, 1, 2, 4e6), ==, 4);
	}
	return hull;
}

/* The whole way: signs, a leak, more of them, one that runs, the end; the same at any
 * step. */
static void
test_loss (void)
{
	static const gdouble steps[] = { 2e-3, 1.0 / 60.0, 0.5 };
	gdouble              ends[G_N_ELEMENTS (steps)];
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (steps); i++)
	{
		LrgHullEvent       last;
		g_autoptr(LrgHull) hull = NULL;
		LrgHullPartState   part;
		LrgHullRoomState   room;
		gdouble            t;
		gdouble            leak = 0.0;
		gdouble            most = 0.0;
		gdouble            squeezed = 0.0;
		gdouble            water;
		gdouble            energy;
		gdouble            gas[LRG_AIR_N_SPECIES];
		gdouble            before[2];
		guint              k;

		memset (counted, 0, sizeof counted);
		memset (&last, 0, sizeof last);
		hull = make_boat (3, "mild-steel", &last);
		lrg_hull_get_total (hull, &before[0], gas, &before[1]);
		for (t = 0.0; t < 400.0 && counted[LRG_HULL_EVENT_IMPLODE] == 0; t += steps[i])
		{
			put_at (hull, (gfloat) (60.0 + 0.5 * t));
			lrg_hull_step (hull, steps[i]);
			if (leak <= 0.0 && counted[LRG_HULL_EVENT_LEAK] > 0)
				leak = t;
			if (t < 60.0)
				squeezed = lrg_hull_get_squeeze (hull);
			g_assert_true (lrg_hull_get_part (hull, 2, &part));
			if (part.crack > most + 0.1)
			{
				/* its way is as long as it says, or a little longer for it wanders */
				guint c;
				gdouble all = 0.0;

				for (c = 1; c <= 5; c++)
				{
					g_autoptr(GArray) way = lrg_hull_get_crack (hull, 2, c);
					guint             n;

					g_assert_cmpuint (way->len % 3u, ==, 0);
					for (n = 3; n + 2u < way->len; n += 3)
					{
						const gfloat *p = &g_array_index (way, gfloat, n);

						all += sqrt (pow (p[0] - p[-3], 2.0) + pow (p[1] - p[-2], 2.0) + pow (p[2] - p[-1], 2.0));
						g_assert_cmpfloat_with_epsilon (hypot (p[0], p[2]), 1.0, 0.02);
					}
				}
				g_assert_cmpfloat (all, >, 0.9 * part.crack);
				g_assert_cmpfloat (all, <, 1.8 * part.crack);
				most = part.crack;
			}
		}
		ends[i] = 60.0 + 0.5 * t;
		g_test_message ("steps of %.3g s: first leak at %.1f m, lost at %.1f m; %u leaks, %u runs, warned for %.0f s, %.1f ms", steps[i], 60.0 + 0.5 * leak,
		                ends[i], counted[LRG_HULL_EVENT_LEAK], counted[LRG_HULL_EVENT_CRACK], last.warning, 1e3 * last.duration);
		g_assert_cmpuint (counted[LRG_HULL_EVENT_IMPLODE], ==, 1);
		g_assert_cmpuint (counted[LRG_HULL_EVENT_LEAK], >=, 2);
		g_assert_cmpuint (counted[LRG_HULL_EVENT_CRACK], >=, 1);
		g_assert_cmpfloat (leak, >, 10.0);
		g_assert_cmpfloat (t, >, leak + 5.0);
		g_assert_cmpfloat (most, >, 0.3);
		g_assert_cmpfloat (squeezed, >, 5e-3);
		/* it says how long it takes, and it does take so long */
		g_assert_cmpfloat (last.duration, >, 0.01);
		g_assert_cmpfloat (last.duration, <, 0.1);
		g_assert_cmpfloat (last.warning, >, 20.0);
		if (i == 0)
		{
			gdouble took = 0.0;

			while (took < 0.2)
			{
				g_assert_true (lrg_hull_get_part (hull, last.part, &part));
				if (part.fold > 0.6)
					break;
				lrg_hull_step (hull, 1e-3);
				took += 1e-3;
			}
			physics_check ("depth", "A cabin falls in, step by step, as long as it said", "lrg_hull_wall_get_collapse_time()", "ms", 1e3 * last.duration, 1e3 * took, 6.0);
		}
		{
			g_autoptr(GArray) none = lrg_hull_get_crack (hull, 99, 1);
			g_autoptr(GArray) no_such = lrg_hull_get_crack (hull, 2, 0);

			g_assert_cmpuint (none->len + no_such->len, ==, 0);
		}
		for (k = 0; k < 400; k++)
			lrg_hull_step (hull, 1.0 / 60.0);
		g_assert_true (lrg_hull_get_part (hull, 2, &part));
		g_assert_true (part.broken);
		g_assert_cmpfloat (part.fold, >, 0.5);
		/* the bulkhead could not bear it, and the other cabin is lost as well */
		g_assert_true (lrg_hull_get_part (hull, 3, &part));
		g_assert_true (part.broken);
		for (k = 1; k <= 2; k++)
		{
			g_assert_true (lrg_hull_get_room (hull, k, &room));
			g_assert_true (isfinite (room.air.pressure) && isfinite (room.level) && room.share >= 0.0 && room.share <= 1.0);
			g_assert_cmpfloat (room.share, >, 0.5);
		}
		/* the books are right through all of it */
		lrg_hull_get_total (hull, &water, gas, &energy);
		g_assert_cmpfloat_with_epsilon (water, before[0], 1e-3);
		g_assert_cmpfloat_with_epsilon (energy, before[1], 1e-6 * fabs (before[1]));
	}
	/* seconds, for it goes down half a metre in one, and a step is half a second */
	g_assert_cmpfloat_with_epsilon (ends[0], ends[1], 0.5);
	g_assert_cmpfloat_with_epsilon (ends[1], ends[2], 1.5);
}

/* A hatch in a frame that has moved does not turn. */
static void
test_jam (void)
{
	LrgHullEvent       last;
	g_autoptr(LrgHull) hull = NULL;
	LrgHullPartState   part;
	guint              i;

	memset (counted, 0, sizeof counted);
	hull = make_boat (3, "mild-steel", &last);
	g_object_set (hull, "creep", 0.0, "clearance", 0.0015, NULL);
	put_at (hull, 20.0f);
	lrg_hull_step (hull, 0.1);
	lrg_hull_set_door (hull, 4, 1.0);
	lrg_hull_set_door (hull, 4, 0.0);
	g_assert_true (lrg_hull_get_part (hull, 4, &part));
	g_assert_false (part.jammed);
	put_at (hull, 115.0f);
	lrg_hull_step (hull, 0.1);
	g_assert_cmpuint (counted[LRG_HULL_EVENT_JAM], ==, 1);
	lrg_hull_set_door (hull, 4, 1.0);
	g_assert_true (lrg_hull_get_part (hull, 4, &part));
	g_assert_true (part.jammed);
	g_assert_cmpfloat (part.open, ==, 0.0);
	/* further up it is round again */
	for (i = 0; i < 10; i++)
	{
		put_at (hull, 5.0f);
		lrg_hull_step (hull, 0.1);
	}
	lrg_hull_set_door (hull, 4, 1.0);
	g_assert_true (lrg_hull_get_part (hull, 4, &part));
	g_assert_cmpfloat (part.open, ==, 1.0);
}

/* A tube of glued fibre: sound for a dive, and worse with each. */
static void
test_layers (void)
{
	g_autoptr(LrgHull)         hull = lrg_hull_new ();
	g_autoptr(LrgPhysicsShape) tube = lrg_physics_shape_new_cylinder (0.71f, 1.2f);
	LrgHullEvent               last;
	LrgHullWall                wall;
	gfloat                     m[16];
	guint                      dive;

	memset (counted, 0, sizeof counted);
	memset (&last, 0, sizeof last);
	g_signal_connect (hull, "event", G_CALLBACK (on_event), &last);
	g_object_set (hull, "fatigue", TRUE, "seed", 2, NULL);
	lrg_math3d_identity (m);
	g_assert_cmpuint (lrg_hull_add_room (hull, "cabin", tube, m, NULL, 0.0), ==, 1);
	lrg_hull_wall_init (&wall, LRG_HULL_CYLINDER, 0.775, 0.127, "carbon-fibre");
	wall.width = 2.4;
	g_assert_cmpuint (lrg_hull_add_part (hull, "tube", &wall, m, LRG_HULL_SEA, 1, 0.0), ==, 1);
	for (dive = 1; dive < 60 && counted[LRG_HULL_EVENT_IMPLODE] == 0; dive++)
	{
		gdouble depth;

		for (depth = 0.0; depth < 7600.0 && counted[LRG_HULL_EVENT_IMPLODE] == 0; depth += 10.0)
		{
			put_at (hull, (gfloat) (depth < 3800.0 ? depth : 7600.0 - depth));
			lrg_hull_step (hull, 0.5);
		}
		if (dive == 1)
			g_assert_cmpuint (counted[LRG_HULL_EVENT_DELAMINATE], ==, 0);
	}
	g_test_message ("lost on dive %u, after %u bangs and %u pops", dive - 1u, counted[LRG_HULL_EVENT_DELAMINATE], counted[LRG_HULL_EVENT_POP]);
	g_assert_cmpuint (counted[LRG_HULL_EVENT_IMPLODE], ==, 1);
	g_assert_cmpuint (counted[LRG_HULL_EVENT_DELAMINATE], >=, 1);
	g_assert_cmpuint (counted[LRG_HULL_EVENT_LEAK], ==, 0);
	g_assert_cmpfloat (last.duration, <, 0.012);
	g_assert_cmpuint (dive, >, 3);
}

/* Lost in the middle of nonsense: steps of a hundred thousandth of a second to half
 * of one, no numbers, and nothing that goes on for ever. */
static void
test_breaking_limits (void)
{
	static const gdouble bad[] = { 0.0, -1.0, NAN, INFINITY, 1e30 };
	g_autoptr(GRand)     rand = g_rand_new_with_seed (11);
	guint                round;

	for (round = 0; round < 12; round++)
	{
		g_autoptr(LrgHull) hull = make_boat (round, round % 3u == 2u ? "carbon-fibre" : round % 3u == 1u ? "acrylic" : "mild-steel", NULL);
		guint              i;
		guint              k;

		g_object_set (hull, "creep", round % 4u == 0 ? 1000.0 : 1.0, "fatigue", TRUE, "fatigue-rate", 1000.0, NULL);
		for (i = 0; i < 400; i++)
		{
			const gdouble any = bad[i % G_N_ELEMENTS (bad)];

			put_at (hull, (gfloat) (round * 40.0 + i * (1.0 + round)));
			lrg_hull_step (hull, i % 7u == 0 ? any : pow (10.0, g_rand_double_range (rand, -5.0, -0.3)));
			if (i % 50u == 49u)
			{
				lrg_hull_hit (hull, 1 + i % 4u, any, 100.0);
				lrg_hull_pierce (hull, 1 + i % 4u, NULL, any < 1.0 ? any : 1e-4);
				lrg_hull_damage (hull, 2, any);
				(void) lrg_hull_weld (hull, 1, i % 100u == 99u ? 0.3 : any);
			}
			for (k = 1; k <= 4; k++)
			{
				LrgHullPartState part;

				g_assert_true (lrg_hull_get_part (hull, k, &part));
				g_assert_true (isfinite (part.load) && isfinite (part.crack) && isfinite (part.dent) && isfinite (part.oval) && isfinite (part.tension));
				g_assert_true (part.fold >= 0.0 && part.fold <= 1.0 && part.split >= 0.0 && part.split <= 1.0 && part.health >= 0.0);
			}
			for (k = 1; k <= 2; k++)
			{
				LrgHullRoomState room;

				g_assert_true (lrg_hull_get_room (hull, k, &room));
				g_assert_true (isfinite (room.air.pressure) && isfinite (room.level) && isfinite (room.water) && room.share >= 0.0 && room.share <= 1.0);
			}
			g_assert_true (isfinite (lrg_hull_get_squeeze (hull)));
		}
	}
}

/* A door between two cabins at the same pressure, carbon dioxide in one: it runs out at the
 * bottom and air comes in at the top.  Two openings of height h that a density difference
 * drives let C / 3 A sqrt (g' h) through each way (Brown and Solvason 1962), which empties
 * the lower room by a known share while little has come back. */
static void
test_door_mixes (void)
{
	g_autoptr(LrgHull)         hull = lrg_hull_new ();
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (1.0f, 1.0f, 1.0f);
	LrgAirSample               heavy;
	LrgHullRoomState           room[2];
	gdouble                    before[LRG_AIR_N_SPECIES];
	gdouble                    after[LRG_AIR_N_SPECIES];
	gdouble                    was;
	gdouble                    light;
	gdouble                    flow;
	gfloat                     at[16];
	guint                      door;
	guint                      i;

	g_object_set (hull, "wall-heat", 0.0, NULL);
	lrg_math3d_identity (at);
	at[12] = -1.0f;
	g_assert_cmpuint (lrg_hull_add_room (hull, "left", box, at, NULL, 0.0), ==, 1);
	at[12] = 1.0f;
	g_assert_cmpuint (lrg_hull_add_room (hull, "right", box, at, NULL, 0.0), ==, 2);
	at[12] = 0.0f;
	door = lrg_hull_add_opening (hull, "door", 1, 2, at + 12, 0.5, 1.0);
	/* a tenth of its molecules are carbon dioxide, at the pressure of the other */
	g_assert_true (lrg_hull_get_room (hull, 2, &room[1]));
	heavy = room[1].air;
	light = heavy.density;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		heavy.content[i] *= 0.9f;
	heavy.content[LRG_AIR_CARBON_DIOXIDE] += (gfloat) (0.1 * heavy.pressure * 44.01 / (8314.46 * heavy.temperature));
	lrg_hull_set_air (hull, 1, &heavy);
	lrg_hull_step (hull, 1.0 / 60.0);
	g_assert_true (lrg_hull_get_room (hull, 1, &room[0]));
	was = room[0].air.content[LRG_AIR_CARBON_DIOXIDE];
	lrg_hull_get_total (hull, NULL, before, NULL);
	lrg_hull_set_opening (hull, door, 1.0);
	for (i = 0; i < 60; i++)
		lrg_hull_step (hull, 1.0 / 60.0);
	g_assert_true (lrg_hull_get_room (hull, 1, &room[0]));
	g_assert_true (lrg_hull_get_room (hull, 2, &room[1]));
	/* m3 each way in the first second, of 8 */
	flow = 0.61 / 3.0 * 0.5 * sqrt (9.81 * (room[0].air.density + room[1].air.density - 2.0 * light) / light);
	g_test_message ("%.4f of the gas went over in a second, %.4f by the law", 1.0 - room[0].air.content[LRG_AIR_CARBON_DIOXIDE] / was, flow / 8.0);
	g_assert_cmpfloat_with_epsilon (1.0 - room[0].air.content[LRG_AIR_CARBON_DIOXIDE] / was, flow / 8.0, 0.1 * flow / 8.0);
	for (i = 0; i < 60 * 300; i++)
		lrg_hull_step (hull, 1.0 / 60.0);
	g_assert_true (lrg_hull_get_room (hull, 1, &room[0]));
	g_assert_true (lrg_hull_get_room (hull, 2, &room[1]));
	g_assert_cmpfloat (room[1].air.content[LRG_AIR_CARBON_DIOXIDE], >, 0.4 * was);
	lrg_hull_get_total (hull, NULL, after, NULL);
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		g_assert_cmpfloat (fabs (after[i] - before[i]), <, 1e-9);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/depth/water", test_water);
	g_test_add_func ("/depth/plates", test_plates);
	g_test_add_func ("/depth/cylinders", test_cylinders);
	g_test_add_func ("/depth/spheres", test_spheres);
	g_test_add_func ("/depth/wall-limits", test_wall_limits);
	g_test_add_func ("/depth/implosion", test_implosion);
	g_test_add_func ("/depth/drain", test_drain);
	g_test_add_func ("/depth/leak", test_leak);
	g_test_add_func ("/depth/bell", test_bell);
	g_test_add_func ("/depth/blow", test_blow);
	g_test_add_func ("/depth/two-rooms", test_two_rooms);
	g_test_add_func ("/depth/pump", test_pump);
	g_test_add_func ("/depth/door-mixes", test_door_mixes);
	g_test_add_func ("/depth/crush", test_crush);
	g_test_add_func ("/depth/creep", test_creep);
	g_test_add_func ("/depth/books", test_books);
	g_test_add_func ("/depth/ears", test_ears);
	g_test_add_func ("/depth/hull-limits", test_hull_limits);
	g_test_add_func ("/depth/squeeze", test_squeeze);
	g_test_add_func ("/depth/cracks", test_cracks);
	g_test_add_func ("/depth/collapse-time", test_collapse_time);
	g_test_add_func ("/depth/jet-breakup", test_jet_breakup);
	g_test_add_func ("/depth/loss", test_loss);
	g_test_add_func ("/depth/jam", test_jam);
	g_test_add_func ("/depth/layers", test_layers);
	g_test_add_func ("/depth/breaking-limits", test_breaking_limits);
	return g_test_run ();
}
