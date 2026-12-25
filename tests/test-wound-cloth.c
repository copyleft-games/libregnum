/* test-wound-cloth.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Blood in cloth: how far it spreads, how it sets and dries.  Linked with the static
 * library: it looks at what is not public.
 */

#include <libregnum.h>
#include <string.h>

#include "../src/substance/lrg-wound-cloth-private.h"
#include "lrg-physics-check.h"

/* A piece hanging, 2 mm a spot. */
static WoundCloth *
piece (const gchar *layers,
       gdouble      side)
{
	const guint                    n = (guint) (side / 0.002);
	g_autoptr(LrgConditionSurface) surface = lrg_condition_surface_new_grid (n, n, side, side);
	g_autoptr(LrgLayers)           made = lrg_layers_new_from_text (layers, NULL);

	g_assert_nonnull (made);
	return _lrg_wound_cloth_new_on (surface, made, NULL);
}

static void
middle (gdouble  side,
        gfloat  *out)
{
	/* the grid begins at 0 and goes down */
	out[0] = (gfloat) (0.5 * side);
	out[1] = (gfloat) (-0.5 * side);
	out[2] = 0.0f;
}

/* 0.03 ml placed on woven cotton of 120 g/m2 */
static void
test_drop (void)
{
	WoundCloth      *cloth = piece ("cotton 0.216 mm", 0.10);
	const gdouble    mass = 0.03e-6 * 1060.0;
	gdouble          t = 0.0;
	gdouble          half = 0.0;
	gdouble          area;
	gdouble          off;
	gfloat           at[3];
	gfloat           from[3];
	WoundClothTotals totals;

	middle (0.10, from);
	g_assert_cmpfloat (fabs (_lrg_wound_cloth_add (cloth, from, 0.0042, mass, 0.0) - mass), <, 1e-9);
	while (t < 60.0)
	{
		_lrg_wound_cloth_advance (cloth, 0.05, 0.0, &off, at);
		g_assert_cmpfloat (off, <, 1e-9);
		t += 0.05;
		area = _lrg_wound_cloth_get_area (cloth, 0.03);
		if (half == 0.0 && area > 0.75 * 2.3e-4)
			half = t;
	}
	area = _lrg_wound_cloth_get_area (cloth, 0.03);
	_lrg_wound_cloth_get_totals (cloth, &totals);
	physics_check ("wounds", "stain of 0.03 ml of blood on woven cotton of 120 g/m2", "Michielsen et al. 2015 (NIJ 248671), figure III.58: 2.3 cm2 when placed, 1.2 when fallen", "cm2",
	               2.3, 1e4 * area, 0.8);
	physics_check ("wounds", "seconds until three quarters of it are there", "the same figure", "s", 1.5, half, 1.5);
	g_assert_cmpfloat (fabs (totals.wet + totals.solid + totals.dried - mass), <, 1e-3 * mass);
	_lrg_wound_cloth_free (cloth);
}

/* 0.08 ml dries within an hour or so, in a room */
static void
test_drying (void)
{
	WoundCloth      *cloth = piece ("cotton 0.216 mm", 0.12);
	const gdouble    mass = 0.08e-6 * 1060.0;
	gdouble          t = 0.0;
	gdouble          off;
	gdouble          gone = 0.0;
	gfloat           at[3];
	gfloat           from[3];
	WoundClothTotals totals;

	middle (0.12, from);
	_lrg_wound_cloth_add (cloth, from, 0.006, mass, 0.0);
	do
	{
		_lrg_wound_cloth_advance (cloth, 5.0, 2.9e-5, &off, at);
		gone += off;
		t += 5.0;
		_lrg_wound_cloth_get_totals (cloth, &totals);
	}
	while (totals.wet > 0.05 * mass && t < 1e5);
	physics_check ("wounds", "seconds until 0.08 ml of blood on cotton is dry", "Michielsen et al. 2015, 3500 to 4500 s", "s", 4000.0, t, 1500.0);
	_lrg_wound_cloth_advance (cloth, 1e5, 2.9e-5, &off, at);
	_lrg_wound_cloth_get_totals (cloth, &totals);
	g_assert_cmpfloat (totals.wet, <, 1e-9);
	g_assert_cmpfloat (fabs (totals.solid - 0.23 * mass), <, 0.01 * mass);
	g_assert_cmpfloat (fabs (totals.solid + totals.dried + gone - mass), <, 1e-3 * mass);
	_lrg_wound_cloth_free (cloth);
}

/* More than it holds goes down, wets what is below, and drips; nothing is lost. */
static void
test_running (void)
{
	WoundCloth      *cloth = piece ("cotton 0.216 mm", 0.20);
	gdouble          given = 0.0;
	gdouble          dripped = 0.0;
	gdouble          off;
	gfloat           at[3] = { 0.0f, 0.0f, 0.0f };
	gfloat           from[3];
	WoundClothTotals totals;
	guint            i;

	middle (0.20, from);
	for (i = 0; i < 60 * 40; i++)
	{
		given += _lrg_wound_cloth_add (cloth, from, 0.01, 0.0002 / 60.0, 0.0);
		_lrg_wound_cloth_advance (cloth, 1.0 / 60.0, 2.9e-5, &off, at);
		dripped += off;
	}
	_lrg_wound_cloth_get_totals (cloth, &totals);
	g_test_message ("%.2f g came, %.2f dripped, %.2f are in it, on %.0f cm2", 1e3 * given, 1e3 * dripped, 1e3 * (totals.wet + totals.solid),
	                1e4 * _lrg_wound_cloth_get_area (cloth, 0.03));
	g_assert_cmpfloat (fabs (given - dripped - totals.wet - totals.solid - totals.dried), <, 2e-3 * given);
	g_assert_cmpfloat (dripped, >, 0.1 * given);
	/* from the lowest edge */
	g_assert_cmpfloat (at[1], <, -0.19f);
	_lrg_wound_cloth_free (cloth);
}

/* Wool under a waxed jacket: the jacket stays clean outside; cotton would not. */
static void
test_layers (void)
{
	WoundCloth      *wool = piece ("wool 3 mm", 0.10);
	WoundCloth      *waxed = piece ("waxed-cotton 0.5 mm", 0.10);
	WoundCloth      *cotton = piece ("cotton 0.3 mm", 0.10);
	WoundClothTotals totals;
	gdouble          off;
	gfloat           at[3];
	gfloat           from[3];
	guint            i;

	middle (0.10, from);
	g_assert_false (_lrg_wound_cloth_drinks (waxed));
	g_assert_true (_lrg_wound_cloth_drinks (wool));
	for (i = 0; i < 600; i++)
	{
		_lrg_wound_cloth_add (wool, from, 0.01, 1e-5, 0.0);
		_lrg_wound_cloth_advance (wool, 0.1, 0.0, &off, at);
		_lrg_wound_cloth_pass (wool, waxed, 0.1);
		_lrg_wound_cloth_pass (wool, cotton, 0.1);
		_lrg_wound_cloth_advance (cotton, 0.1, 0.0, &off, at);
	}
	_lrg_wound_cloth_get_totals (waxed, &totals);
	g_assert_cmpfloat (totals.wet + totals.solid, ==, 0.0);
	_lrg_wound_cloth_get_totals (cotton, &totals);
	g_assert_cmpfloat (totals.wet + totals.solid, >, 1e-5);
	_lrg_wound_cloth_free (wool);
	_lrg_wound_cloth_free (waxed);
	_lrg_wound_cloth_free (cotton);
}

/* 1 ms and half a second come to about the same; saves go on where they were. */
static void
test_steps (void)
{
	static const gdouble steps[3] = { 0.001, 1.0 / 60.0, 0.5 };
	gdouble              area[3];
	guint                i;

	for (i = 0; i < 3; i++)
	{
		WoundCloth *cloth = piece ("cotton 0.216 mm", 0.10);
		gdouble     t;
		gdouble     off;
		gfloat      at[3];
		gfloat      from[3];

		middle (0.10, from);
		for (t = 0.0; t < 5.0 - 1e-9; t += steps[i])
		{
			_lrg_wound_cloth_add (cloth, from, 0.008, 6e-5 * steps[i], 0.0);
			_lrg_wound_cloth_advance (cloth, steps[i], 2.9e-5, &off, at);
		}
		area[i] = _lrg_wound_cloth_get_area (cloth, 0.03);
		g_test_message ("step %g s: %.1f cm2", steps[i], 1e4 * area[i]);
		if (i == 1)
		{
			g_autoptr(GVariant) saved = g_variant_ref_sink (_lrg_wound_cloth_save (cloth));
			WoundCloth         *again = piece ("cotton 0.216 mm", 0.10);

			g_test_message ("%" G_GSIZE_FORMAT " bytes", g_variant_get_size (saved));
			g_assert_true (_lrg_wound_cloth_load (again, saved));
			g_assert_cmpfloat (fabs (_lrg_wound_cloth_get_area (again, 0.03) - area[i]), <, 0.05 * area[i]);
			_lrg_wound_cloth_free (again);
		}
		_lrg_wound_cloth_free (cloth);
	}
	g_assert_cmpfloat (fabs (area[0] - area[1]), <, 0.2 * area[1]);
	g_assert_cmpfloat (fabs (area[2] - area[1]), <, 0.2 * area[1]);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/wound-cloth/drop", test_drop);
	g_test_add_func ("/wound-cloth/drying", test_drying);
	g_test_add_func ("/wound-cloth/running", test_running);
	g_test_add_func ("/wound-cloth/layers", test_layers);
	g_test_add_func ("/wound-cloth/steps", test_steps);
	return g_test_run ();
}
