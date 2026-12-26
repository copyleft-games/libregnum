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
#include "../src/substance/lrg-wound-world-private.h"
#include "lrg-physics-check.h"
#include "wound-street.h"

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
	g_assert_cmpfloat (fabs (_lrg_wound_cloth_add (cloth, from, 0.0042, mass) - mass), <, 1e-9);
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
	_lrg_wound_cloth_add (cloth, from, 0.006, mass);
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
		given += _lrg_wound_cloth_add (cloth, from, 0.01, 0.0002 / 60.0);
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
		_lrg_wound_cloth_add (wool, from, 0.01, 1e-5);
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
			_lrg_wound_cloth_add (cloth, from, 0.008, 6e-5 * steps[i]);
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

/* Blood on more floors than there may be: the one nobody came to for longest goes, and new
 * blood is not lost. */
static void
test_floors (void)
{
	g_autoptr(LrgWorld3D)             level = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)            entity = lrg_entity3d_new_with_name ("rules");
	g_autoptr(LrgWoundLevelComponent) rules = lrg_wound_level_component_new ();
	WoundWorld                       *world;
	guint                             i;
	guint                             n = 0;

	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (level)), "wounds", LRG_SUBSTANCE_SWITCH_ON);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (level)), "bleeding", LRG_SUBSTANCE_SWITCH_ON);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (rules));
	lrg_world3d_add_entity (level, entity);
	lrg_world3d_step (level, 1.0f / 60.0f);
	world = _lrg_wound_world_peek (level);
	g_assert_nonnull (world);
	for (i = 0; i < 80; i++)
	{
		const gfloat   high = 0.1f * (gfloat) i;
		const gfloat   from[3] = { 0.3f, high + 0.02f, 0.3f };
		const gfloat   to[3] = { 0.3f, high - 0.02f, 0.3f };
		const gfloat   fall[3] = { 0.0f, -3.0f, 0.0f };
		const gfloat   joints[2] = { 0.0f, 0.0f };
		LrgBloodFloor *floor = NULL;

		_lrg_wound_world_set_ground (world, "tile", high, joints, 0.0f);
		g_assert_true (_lrg_wound_world_land (world, from, to, fall, 1e-8, NULL, &floor));
		g_assert_nonnull (floor);
		g_assert_cmpuint (lrg_blood_floor_get_n_stains (floor), >, 0);
		/* a hundred tiles each are more than all may have together */
		if (i % 10 == 0)
		{
			guint k;

			for (k = 0; k < 120; k++)
			{
				const gfloat at[3] = { 1.28f * (gfloat) (k % 12) + 0.3f, high, 1.28f * (gfloat) (k / 12) + 0.3f };

				lrg_blood_floor_add_drop (floor, at, fall, 1e-8);
			}
		}
	}
	g_assert_cmpuint (_lrg_wound_world_get_n_floors (world), <=, 64);
	for (i = 0; i < 90; i++)
		lrg_world3d_step (level, 1.0f / 60.0f);
	for (i = 0; i < _lrg_wound_world_get_n_floors (world); i++)
		n += lrg_blood_floor_get_n_tiles (_lrg_wound_world_get_floor (world, i));
	g_test_message ("%u floors, %u tiles", _lrg_wound_world_get_n_floors (world), n);
	g_assert_cmpuint (n, <=, 512);
	g_assert_cmpuint (n, >, 256);
}

/* A cloth that was painted and then washed clean is painted once more: else its last stain
 * was seen for ever.  And where blood is switched off, only the hole is. */
static void
test_washed (void)
{
	g_autofree gchar     *path = NULL;
	g_autoptr(LrgPerson)  person = NULL;
	g_autoptr(LrgLayers)  layers = lrg_layers_new_from_text ("cotton 0.25 mm", NULL);
	g_autoptr(GError)     error = NULL;
	WoundCloth           *cloth;
	WoundClothTotals      t;
	const gfloat          from[3] = { 0.041f, 1.300f, -0.282f };
	gdouble               off;
	gfloat                at[3];
	guint                 i;
	guint                 n = 0;

	make_files ();
	write_person (TRUE);
	path = g_build_filename (folder, "somebody.person.yaml", NULL);
	person = lrg_person_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_person_build (person, &error));
	g_assert_no_error (error);
	cloth = _lrg_wound_cloth_new (person, 0, layers, NULL);
	g_assert_nonnull (cloth);
	g_assert_cmpfloat (_lrg_wound_cloth_add (cloth, from, 0.008, 1e-5), >, 0.0);
	_lrg_wound_cloth_advance (cloth, 0.1, 0.0, &off, at);
	for (i = 0; i < 50; i++)
		n += _lrg_wound_cloth_prepare (cloth, 256, 64);
	g_assert_cmpuint (n, >, 0);
	g_assert_cmpuint (_lrg_wound_cloth_prepare (cloth, 256, 64), ==, 0);
	/* switched off, it is painted without; and on again */
	for (i = 0; i < 2; i++)
	{
		_lrg_wound_cloth_set_bloody (cloth, i == 1);
		g_assert_cmpuint (_lrg_wound_cloth_prepare (cloth, 256, 64), >, 0);
		while (_lrg_wound_cloth_prepare (cloth, 256, 64) > 0)
			;
	}
	for (i = 0; i < 400; i++)
		(void) _lrg_wound_cloth_rain (cloth, 100.0);
	_lrg_wound_cloth_get_totals (cloth, &t);
	g_assert_cmpfloat (t.wet + t.solid, <, 1e-12);
	g_assert_cmpuint (_lrg_wound_cloth_prepare (cloth, 256, 64), >, 0);
	_lrg_wound_cloth_free (cloth);
	drop_files ();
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
	g_test_add_func ("/wound-cloth/floors", test_floors);
	g_test_add_func ("/wound-cloth/washed", test_washed);
	return g_test_run ();
}
