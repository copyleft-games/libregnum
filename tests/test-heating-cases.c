/* test-heating-cases.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Things nobody thought of when heat was written: a metal that burns and water on it, cold
 * water on what is hot, pools of melt, steps of a millisecond and of a hundred years, and
 * numbers that are none.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

static LrgSubstance *
get (const gchar *name)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstance      *s = lrg_substance_library_get (lrg_substance_library_get_default (), name, &error);

	g_assert_no_error (error);
	return s;
}

static LrgHeating *
plate (const gchar *name,
       gdouble      thickness,
       gdouble      temperature)
{
	return lrg_heating_new_of (get (name), LRG_HEAT_PLATE, thickness, 0.0, temperature);
}

/* every gram and joule is somewhere */
static void
assert_books (LrgHeating   *thing,
              gdouble       mass,
              gdouble       stored,
              LrgHeatBooks *b)
{
	gdouble scale;

	lrg_heating_get_books (thing, b);
	g_assert_cmpfloat_with_epsilon ((b->solid + b->char_left + b->ash + b->water + b->melt + b->slag + b->steam + b->smoke + b->burnt + b->char_burnt) / mass, 1.0, 1e-9);
	g_assert_cmpfloat_with_epsilon ((b->carbon_dioxide + b->carbon_monoxide + b->vapour + b->soot + b->oxide + b->oxide_smoke + 1e-9) /
	                                (b->burnt + b->char_burnt + b->oxygen + 1e-9), 1.0, 1e-9);
	scale = fabs (b->heat_in) + fabs (b->heat_glow) + fabs (b->heat_off) + mass * 100.0;
	g_assert_cmpfloat (fabs (stored + b->heat_in + b->heat_glow - b->heat_split - b->heat_off - b->heat_stored), <, 1e-9 * scale);
}

/* ==========================================================================
 * A metal that burns
 * ========================================================================== */

static void
test_magnesium (void)
{
	const gdouble mass = 0.004 * 1738.0;
	gdouble       watts[2] = { 0.0, 0.0 };
	gdouble       lasted[2] = { 0.0, 0.0 };
	guint         wet;
	guint         i;

	for (wet = 0; wet < 2; wet++)
	{
		g_autoptr(LrgHeating) sheet = plate ("magnesium", 0.004, 293.15);
		LrgHeatFace           f;
		LrgHeatBooks          b;
		gdouble               before = 0.0, water = 0.0, stored = 0.0;

		lrg_heat_face_init (&f, 1200.0, 25.0);
		f.flame = TRUE;
		lrg_heating_set_face (sheet, 0, &f);
		lrg_heating_set_face (sheet, 1, &f);
		for (i = 0; i < 4000 && !lrg_heating_is_burning (sheet, 0, NULL); i++)
			lrg_heating_advance (sheet, 0.1);
		/* a solid piece lights where it is about to melt: 893 of 923 K */
		g_test_message ("lit after %.1f s at %.0f K", 0.1 * i, lrg_heating_get_face_temperature (sheet, 0));
		g_assert_cmpfloat (lrg_heating_get_face_temperature (sheet, 0), >, 880.0);
		/* taken out of the fire it goes on by itself */
		lrg_heat_face_init (&f, 293.15, 10.0);
		lrg_heating_set_face (sheet, 0, &f);
		lrg_heating_set_face (sheet, 1, &f);
		for (i = 0; i < 200; i++)
		{
			gdouble now;

			if (wet && i == 50)
			{
				/* half a litre on each square metre, and what is entered with it */
				LrgHeatBooks was;

				lrg_heating_get_books (sheet, &was);
				lrg_heating_splash (sheet, 0, 0.5, 293.15);
				water = 0.5;
				g_assert_cmpfloat_with_epsilon (lrg_heating_get_film (sheet, 0), 0.5, 1e-12);
			}
			lrg_heating_advance (sheet, 0.1);
			if (!lrg_heating_is_burning (sheet, 0, &now))
				continue;
			watts[wet] = MAX (watts[wet], now);
			lasted[wet] += 0.1;
			before = now;
		}
		assert_books (sheet, mass + water, stored, &b);
		g_test_message ("%s: at most %.0f kW/m2, burnt %.2f of %.2f kg/m2, %.2f kg of oxide left on it and %.2f as smoke, %.0f K, water left %.3f", wet ? "wet" : "dry",
		                1e-3 * watts[wet], b.burnt, mass, b.oxide, b.oxide_smoke, lrg_heating_get_temperature (sheet, NAN), lrg_heating_get_film (sheet, 0));
		g_assert_cmpfloat (before, >, 0.0);
		g_assert_cmpfloat (b.burnt, >, 0.0);
		/* no wood: no char, no soot, no gas of carbon */
		g_assert_cmpfloat (b.soot + b.carbon_dioxide + b.carbon_monoxide + b.vapour + b.smoke + b.char_left, ==, 0.0);
		if (wet)
			continue;
		physics_check ("heating", "Oxide of burning magnesium by the metal it was", "molar masses, MgO by Mg", "", 40.304 / 24.305, (b.oxide + b.oxide_smoke) / b.burnt, 1e-3);
		physics_check ("heating", "Heat of burning magnesium by the kilogram", "NIST WebBook, 601.6 kJ/mol", "MJ", 24.75, 1e-6 * b.heat_flame / b.burnt, 0.05);
		/* it is white with oxide */
		g_assert_cmpfloat (lrg_heating_ask (sheet, "red", 293.15, 0.0, 0.0), >, 0.8);
		g_assert_cmpfloat (lrg_heating_ask (sheet, "blue", 293.15, 0.0, 0.0), >, 0.8);
	}
	/* whoever pours water on it is sorry */
	g_assert_cmpfloat (watts[1], >, 2.0 * watts[0]);

	/* and it burns in air that wood goes out in, but not in none; steel never does */
	{
		static const struct { const gchar *of; gdouble oxygen; gboolean burns; } cases[] = {
			{ "magnesium", 0.4, TRUE }, { "magnesium", 0.0, FALSE }, { "pine", 0.4, FALSE }, { "mild-steel", 1.0, FALSE }, { "aluminium", 1.0, FALSE }
		};

		for (i = 0; i < G_N_ELEMENTS (cases); i++)
		{
			g_autoptr(LrgHeating) thing = plate (cases[i].of, 0.002, 293.15);
			LrgHeatFace           f;
			LrgHeatBooks          b;

			lrg_heat_face_init (&f, 1200.0, 25.0);
			f.flame = TRUE;
			f.oxygen = cases[i].oxygen;
			lrg_heating_set_face (thing, 0, &f);
			lrg_heating_set_face (thing, 1, &f);
			lrg_heating_advance (thing, 300.0);
			lrg_heating_get_books (thing, &b);
			g_assert_true ((b.burnt > 0.0) == cases[i].burns);
		}
	}
}

/* In a shut room: the oxygen is gone from it and the smoke is in it, to the gram. */
static void
test_magnesium_in_a_room (void)
{
	const gfloat              min[3] = { -2.0f, -2.0f, -2.0f };
	const gfloat              size[3] = { 8.0f, 8.0f, 8.0f };
	const gfloat              middle[3] = { 1.5f, 1.5f, 1.5f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirMaterial) brick = lrg_air_material_new_preset ("brick");
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgAirGas)      gas = NULL;
	g_autoptr(LrgHeating)     sheet = plate ("magnesium", 0.003, 900.0);
	const guint               solid = lrg_air_grid_add_material (grid, brick);
	gdouble                   had[LRG_AIR_N_SPECIES], has[LRG_AIR_N_SPECIES], before, after;
	LrgHeatFace               f;
	LrgHeatBooks              b;
	guint                     room, i, k;

	for (k = 0; k < 3; k++)
	{
		gfloat half[3] = { 2.0f, 2.0f, 2.0f };
		gfloat m[16];

		half[k] = 0.25f;
		lrg_math3d_identity (m);
		m[12] = m[13] = m[14] = 1.5f;
		m[12 + k] = -0.25f;
		lrg_air_grid_add_box (grid, half, m, solid);
		m[12 + k] = 3.25f;
		lrg_air_grid_add_box (grid, half, m, solid);
	}
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	room = lrg_air_snapshot_get_room_at (snap, middle);
	gas = lrg_air_gas_new (snap);
	lrg_air_gas_get_total (gas, had, &before);
	lrg_heat_face_init (&f, 293.15, 10.0);
	f.flame = TRUE;
	lrg_heating_set_face (sheet, 0, &f);
	lrg_heating_set_face (sheet, 1, &f);
	for (i = 0; i < 1200; i++)
	{
		lrg_heating_advance (sheet, 0.1);
		(void) lrg_heating_join_air (sheet, gas, room, 2.0);
	}
	lrg_heating_get_books (sheet, &b);
	lrg_air_gas_get_total (gas, has, &after);
	g_test_message ("%.2f kg burnt, %.2f kg of oxygen taken, %.2f kg of white smoke", 2.0 * b.burnt, 2.0 * b.oxygen, 2.0 * b.oxide_smoke);
	g_assert_cmpfloat (b.burnt, >, 0.5);
	g_assert_cmpfloat_with_epsilon (had[LRG_AIR_OXYGEN] - has[LRG_AIR_OXYGEN], 2.0 * b.oxygen, 1e-6 * had[LRG_AIR_OXYGEN]);
	g_assert_cmpfloat_with_epsilon (has[LRG_AIR_TRACER] - had[LRG_AIR_TRACER], 2.0 * b.oxide_smoke, 1e-9 + 1e-6 * b.oxide_smoke);
	g_assert_cmpfloat (has[LRG_AIR_SOOT], ==, had[LRG_AIR_SOOT]);
	g_assert_cmpfloat (after, >, before);
}

/* ==========================================================================
 * Cold water
 * ========================================================================== */

static void
test_splash (void)
{
	guint i;

	/* a window pane as hot as an oven: in cold air it holds, under cold water it does not */
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgHeating) pane = plate ("window-glass", 0.006, 573.15);
		LrgHeatFace           f;

		lrg_heat_face_init (&f, 293.15, 8.0);
		lrg_heating_set_face (pane, 0, &f);
		lrg_heating_set_face (pane, 1, &f);
		if (i == 1)
			lrg_heating_splash (pane, 0, 0.3, 285.0);
		lrg_heating_advance (pane, 20.0);
		g_test_message ("glass of 300 C %s: %s", i == 0 ? "in the air" : "under water", lrg_heating_is_cracked (pane) ? "cracks" : "holds");
		g_assert_cmpint (lrg_heating_is_cracked (pane), ==, i == 1);
	}
	/* water on steel: at 150 C it is gone in a moment, at 400 it dances on its steam
	 * (Leidenfrost), and at both the steel has lost what the steam has */
	{
		gdouble last[2];
		static const gdouble hot[2] = { 423.15, 573.15 };

		for (i = 0; i < 2; i++)
		{
			g_autoptr(LrgHeating) steel = plate ("mild-steel", 0.04, hot[i]);
			LrgHeatFace           f;
			LrgHeatBooks          was, b;
			gdouble               t;

			lrg_heat_face_init (&f, hot[i], 0.0);
			f.radiant = hot[i];
			lrg_heating_set_face (steel, 0, &f);
			lrg_heating_set_face (steel, 1, &f);
			lrg_heating_splash (steel, 0, 0.1, 373.15);
			lrg_heating_get_books (steel, &was);
			for (t = 0.0; lrg_heating_get_film (steel, 0) > 0.0 && t < 60.0; t += 0.02)
				lrg_heating_advance (steel, 0.02);
			last[i] = t;
			assert_books (steel, 0.04 * 7850.0 + 0.1, was.heat_stored, &b);
			g_assert_cmpfloat_with_epsilon (b.steam, 0.1, 1e-12);
			physics_check ("heating", physics_words ("Heat that 0.1 kg/m2 of water at 100 °C take from steel of %.0f °C", hot[i] - 273.15), "2257 kJ/kg, steam tables", "kJ/m2",
			               225.7, 1e-3 * (was.heat_stored - 0.1 * 4186.0 * 80.0 - b.heat_stored + b.heat_in), 0.3);
		}
		g_test_message ("a tenth of a millimetre lasts %.2f s at 150 C and %.2f s at 300 C", last[0], last[1]);
		g_assert_cmpfloat (last[1], >, 3.0 * last[0]);
	}
	/* a face that is cold keeps its water, and it says so */
	{
		g_autoptr(LrgHeating) stone = plate ("granite", 0.05, 293.15);

		lrg_heating_splash (stone, 1, 0.2, 293.15);
		lrg_heating_advance (stone, 100.0);
		g_assert_cmpfloat_with_epsilon (lrg_heating_get_film (stone, 1), 0.2, 1e-12);
		g_assert_cmpfloat (lrg_heating_get_film (stone, 0), ==, 0.0);
	}
}

/* ==========================================================================
 * Pools
 * ========================================================================== */

static void
test_pool (void)
{
	/* Huppert: 3 l of thick oil that is poured out at once is so wide after a while.  Wax of
	 * that viscosity, in a warm room where it stays molten */
	{
		g_autoptr(GError)       error = NULL;
		g_autoptr(LrgSubstance) thick = lrg_substance_new_from_data (lrg_substance_library_get_default (), "thick",
		                                "type: material\nbased-on: wax\nmelt-viscosity: 50\nmelt-density: 900\ndensity: 900\nmelt-tension: 0.0001\n", -1, &error);
		g_autoptr(LrgMeltPool)  pool = NULL;
		LrgHeatFace             f;
		static const gdouble    times[] = { 2.0, 10.0, 60.0 };
		gdouble                 t = 0.0;
		guint                   i;

		g_assert_no_error (error);
		pool = lrg_melt_pool_new (thick, 0.0);
		lrg_heat_face_init (&f, 353.15, 5.0);
		f.radiant = 353.15;
		lrg_melt_pool_set_around (pool, &f, 353.15, 0.0);
		lrg_melt_pool_add (pool, 0.003 * 900.0, 353.15, FALSE);
		for (i = 0; i < 3; i++)
		{
			for (; t < times[i] - 1e-9; t += 0.05)
				lrg_melt_pool_advance (pool, 0.05);
			physics_check ("heating", physics_words ("Radius of 3 l of 50 Pa s that run apart for %g s", times[i]), "Huppert 1982, 0.894 (g V³ t / 3 ν)^(1/8)", "m",
			               0.894 * pow (9.80665 * 2.7e-8 * times[i] / (3.0 * 50.0 / 900.0), 0.125), sqrt (lrg_melt_pool_get_area (pool) / G_PI), 0.02);
		}
	}
	/* aluminium stands as high as its surface holds it, and sets */
	{
		g_autoptr(LrgMeltPool) pool = lrg_melt_pool_new (get ("aluminium"), 0.0);
		g_autoptr(LrgMeltPool) again = lrg_melt_pool_new (get ("aluminium"), 0.0);
		g_autofree gchar      *text = NULL;
		g_autofree gchar      *text2 = NULL;
		LrgHeatFace            f;
		gdouble                poured;
		guint                  i;

		g_assert_cmpfloat (lrg_melt_pool_get_area (pool), ==, 0.0);
		g_assert_null (lrg_melt_pool_get_heating (pool));
		lrg_heat_face_init (&f, 293.15, 8.0);
		lrg_melt_pool_set_around (pool, &f, 293.15, 50.0);
		for (i = 0; i < 100; i++)
		{
			lrg_melt_pool_add (pool, 0.02, 900.0, FALSE);
			lrg_melt_pool_advance (pool, 0.1);
		}
		g_test_message ("2 kg of aluminium: %.3f m2, %.1f mm, %.0f K, %.0f %% molten", lrg_melt_pool_get_area (pool), 1e3 * lrg_melt_pool_get_depth (pool),
		                lrg_heating_get_temperature (lrg_melt_pool_get_heating (pool), NAN), 100.0 * lrg_heating_get_molten_share (lrg_melt_pool_get_heating (pool)));
		g_assert_cmpfloat_with_epsilon (lrg_melt_pool_get_mass (pool, &poured), 2.0, 1e-9);
		g_assert_cmpfloat_with_epsilon (poured, 2.0, 1e-9);
		physics_check ("heating", "Depth of a pool of aluminium", "√(2 σ / ρ g), 0.9 N/m", "mm", 8.8, 1e3 * lrg_melt_pool_get_depth (pool), 2.0);
		text = lrg_melt_pool_save (pool);
		g_assert_true (lrg_melt_pool_load (again, text));
		text2 = lrg_melt_pool_save (again);
		g_assert_cmpstr (text, ==, text2);
		g_assert_false (lrg_melt_pool_load (again, "nonsense"));
		g_assert_false (lrg_melt_pool_load (again, NULL));
		lrg_melt_pool_advance (pool, 3600.0);
		g_assert_cmpfloat (lrg_heating_get_molten_share (lrg_melt_pool_get_heating (pool)), ==, 0.0);
		g_assert_cmpfloat_with_epsilon (lrg_melt_pool_get_mass (pool, NULL), 2.0, 1e-9);
	}
	/* plastic that comes down burning burns on, and a pool in a tray is no wider than that */
	{
		g_autoptr(LrgMeltPool) pool = lrg_melt_pool_new (get ("polypropylene"), 0.09);
		LrgHeatFace            f;
		LrgHeatBooks           b;
		gdouble                watts, most = 0.0, later = 0.0, area;
		guint                  i;

		lrg_heat_face_init (&f, 293.15, 8.0);
		lrg_melt_pool_set_around (pool, &f, 293.15, 10.0);
		for (i = 0; i < 12000; i++)
		{
			if (i < 200)
				lrg_melt_pool_add (pool, 0.005, 620.0, TRUE);
			lrg_melt_pool_advance (pool, 0.1);
			if (lrg_heating_is_burning (lrg_melt_pool_get_heating (pool), 0, &watts))
				most = MAX (most, watts);
			else
				watts = 0.0;
			if (i == 3000)
				later = watts;
		}
		area = lrg_melt_pool_get_area (pool);
		lrg_heating_get_books (lrg_melt_pool_get_heating (pool), &b);
		g_test_message ("1 kg of polypropylene in a tray of 0.09 m2: %.0f kW/m2 at most, %.2f kg burnt, %.2f kg left, %.3f m2", 1e-3 * most, area * b.burnt, lrg_melt_pool_get_mass (pool, NULL), area);
		g_assert_cmpfloat (area, <=, 0.09 + 1e-12);
		g_assert_cmpfloat (area * b.burnt, >, 0.3);
		g_assert_cmpfloat_with_epsilon (area * (b.solid + b.char_left + b.ash + b.water + b.smoke + b.burnt + b.char_burnt), 1.0, 1e-9);
		/* a large pool of it gives 778 kW/m2 (Babrauskas: 18 g/(m2 s) of 43.2 MJ/kg); a small
		 * one, which hardly shines at itself, less */
		g_test_message ("after five minutes %.0f kW/m2", 1e-3 * later);
		g_assert_cmpfloat (later, >, 50e3);
		g_assert_cmpfloat (later, <, 778e3);
	}
}

/* A pool goes by settings of its own, and does nothing where heat is off. */
static void
test_pool_settings (void)
{
	guint i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgMeltPool)       pool = lrg_melt_pool_new (get ("polypropylene"), 0.0);
		g_autoptr(LrgAgeingSettings) own = lrg_ageing_settings_new (NULL);
		LrgHeatBooks                 b;
		LrgHeatFace                  f;

		lrg_ageing_settings_set (own, "heat", i == 2 ? 0.0 : 1.0);
		if (i == 1)
			lrg_ageing_settings_set (own, "burning", 0.0);
		lrg_melt_pool_set_settings (pool, own);
		lrg_heat_face_init (&f, 1200.0, 25.0);
		f.flame = TRUE;
		lrg_melt_pool_set_around (pool, &f, 293.15, 10.0);
		lrg_melt_pool_add (pool, 0.1, 620.0, TRUE);
		lrg_melt_pool_advance (pool, 30.0);
		lrg_heating_get_books (lrg_melt_pool_get_heating (pool), &b);
		g_assert_true ((b.burnt > 0.0) == (i == 0));
		g_assert_true (i == 0 || (b.smoke > 0.0) == (i == 1));
		g_assert_cmpfloat_with_epsilon (lrg_melt_pool_get_mass (pool, NULL) + lrg_melt_pool_get_area (pool) * (b.burnt + b.smoke), 0.1, 1e-9);
		/* the ones of the game again */
		lrg_melt_pool_set_settings (pool, NULL);
	}
}

/* ==========================================================================
 * Limits
 * ========================================================================== */

/* The same fire in steps of a millisecond, of a frame, of a second and at once. */
static void
test_steps (void)
{
	static const gchar * const things[] = { "pine", "polyethylene", "aluminium", "magnesium", "bread", "gypsum-board" };
	static const gdouble       step[] = { 0.001, 1.0 / 60.0, 1.0, 60.0 };
	guint                      i, k;

	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		gdouble left[4], warm[4], total = 0.0;

		for (k = 0; k < G_N_ELEMENTS (step); k++)
		{
			g_autoptr(LrgHeating) thing = plate (things[i], 0.01, 293.15);
			LrgHeatFace           f;
			LrgHeatBooks          b, was;
			const guint           n = (guint) rint (60.0 / step[k]);
			guint                 j;

			lrg_heat_face_init (&f, 1100.0, 25.0);
			f.flame = TRUE;
			f.fall = 0.1;
			lrg_heating_get_books (thing, &was);
			lrg_heating_set_face (thing, 0, &f);
			for (j = 0; j < n; j++)
				lrg_heating_advance (thing, step[k]);
			total = was.solid + was.water;
			assert_books (thing, total, was.heat_stored, &b);
			left[k] = b.solid + b.char_left + b.ash + b.water;
			warm[k] = lrg_heating_get_temperature (thing, NAN);
		}
		g_test_message ("%-14s a minute in the fire: %.2f %.2f %.2f %.2f %% left, %.0f %.0f %.0f %.0f K", things[i], 100.0 * left[0] / total, 100.0 * left[1] / total,
		                100.0 * left[2] / total, 100.0 * left[3] / total, warm[0], warm[1], warm[2], warm[3]);
		for (k = 1; k < G_N_ELEMENTS (step); k++)
		{
			g_assert_cmpfloat_with_epsilon (left[k] / total, left[0] / total, 0.05);
			g_assert_cmpfloat_with_epsilon (warm[k], warm[0], 25.0);
		}
	}
}

/* No numbers, nothing, far too much, a hundred years. */
static void
test_nonsense (void)
{
	static const gdouble bad[] = { NAN, HUGE_VAL, -HUGE_VAL, 0.0, -1.0, 1e300, 1e-300 };
	static const gchar * const things[] = { "magnesium", "pine", "ice", "mild-steel" };
	guint i, k, j;

	for (j = 0; j < G_N_ELEMENTS (things); j++)
		for (i = 0; i < G_N_ELEMENTS (bad); i++)
		{
			g_autoptr(LrgHeating)  thing = lrg_heating_new_of (get (things[j]), LRG_HEAT_PLATE, bad[i], bad[i], bad[i]);
			g_autoptr(LrgMeltPool) pool = lrg_melt_pool_new (get (things[j]), bad[i]);
			LrgHeatFace            f;
			LrgHeatBooks           b;

			memset (&f, 0, sizeof f);
			f.temperature = f.transfer = f.radiant = f.flux = f.touching = f.touch = f.oxygen = f.fall = bad[i];
			f.flame = TRUE;
			for (k = 0; k < 4; k++)
			{
				lrg_heating_set_face (thing, k % 2, &f);
				lrg_heating_splash (thing, k % 2, bad[i], bad[i]);
				lrg_heating_add (thing, k % 2, bad[i], bad[i]);
				lrg_heating_advance (thing, bad[i]);
				lrg_heating_advance (thing, 0.1);
				lrg_melt_pool_add (pool, bad[i], bad[i], TRUE);
				lrg_melt_pool_set_around (pool, &f, bad[i], bad[i]);
				lrg_melt_pool_advance (pool, bad[i]);
				lrg_melt_pool_advance (pool, 0.1);
			}
			lrg_heating_get_books (thing, &b);
			g_assert_true (isfinite (b.solid + b.water + b.melt + b.oxide + b.heat_in + b.heat_stored));
			g_assert_true (isfinite (lrg_heating_get_temperature (thing, NAN)));
			g_assert_true (isfinite (lrg_melt_pool_get_mass (pool, NULL)));
		}
	/* a thing that lies in its room for a hundred years, looked at once */
	{
		g_autoptr(LrgHeating) steel = plate ("mild-steel", 0.01, 900.0);
		LrgHeatFace           f;

		lrg_heat_face_init (&f, 293.15, 5.0);
		lrg_heating_set_face (steel, 0, &f);
		lrg_heating_set_face (steel, 1, &f);
		lrg_heating_advance (steel, 100.0 * LRG_YEAR);
		g_assert_cmpfloat_with_epsilon (lrg_heating_get_temperature (steel, NAN), 293.15, 0.1);
	}
}

/* Water in things: a wet beam, a potato, a board of gypsum stand at 100 C until it is gone. */
static void
test_water_in_things (void)
{
	static const struct { const gchar *of; gdouble wet, water; } things[] = {
		{ "potato", 0.0, 79.0 }, { "gypsum-board", 0.0, 16.7 }, { "oak", 0.0, 10.7 }, { "oak", 0.6, 41.9 }, { "bread", 0.0, 36.4 }
	};
	gdouble after[G_N_ELEMENTS (things)];
	guint   i;

	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		g_autoptr(LrgHeating) thing = lrg_heating_new_of (get (things[i].of), LRG_HEAT_PLATE, 0.02, things[i].wet, 293.15);
		LrgHeatFace           f;
		LrgHeatBooks          b;

		lrg_heating_get_books (thing, &b);
		physics_check ("heating", physics_words ("Water in %s%s", things[i].of, things[i].wet > 0.0 ? ", soaked" : ""), "its file: kg by kg of the whole", "%", things[i].water,
		               100.0 * b.water / (b.water + b.solid), 0.2);
		lrg_heat_face_init (&f, 900.0, 25.0);
		lrg_heating_set_face (thing, 0, &f);
		/* how long until the back is 140 K warmer (EN 13501-2, what walls are judged by) */
		for (after[i] = 0.0; lrg_heating_get_face_temperature (thing, 1) < 433.15 && after[i] < 36000.0; after[i] += 5.0)
			lrg_heating_advance (thing, 5.0);
		g_test_message ("%s, %g wet: %.0f s until its back is 140 K warmer", things[i].of, things[i].wet, after[i]);
	}
	/* what is soaked holds longer */
	g_assert_cmpfloat (after[3], >, 1.5 * after[2]);
}

/* How long boards keep a wall together: until the back is 140 K warmer in the standard
 * fire, against the times that EN 1995-1-2 (table E.1) gives by thickness alone. */
static void
test_boards (void)
{
	static const struct { const gchar *of; gdouble mm, by, allowed; } boards[] = {
		{ "plywood", 18.0, 0.95, 4.0 }, { "chipboard", 19.0, 1.1, 5.0 }, { "plywood", 25.0, 0.95, 5.0 },
		/* it goes early; what the standard has is for boards on a frame, by thickness alone */
		{ "gypsum-board", 12.5, 1.4, 7.0 }, { "gypsum-board", 20.0, 1.4, 8.0 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (boards); i++)
	{
		g_autoptr(LrgHeating) board = plate (boards[i].of, 1e-3 * boards[i].mm, 293.15);
		LrgHeatFace           f;
		gdouble               t;

		lrg_heat_face_init (&f, 293.15, 4.0);
		lrg_heating_set_face (board, 1, &f);
		for (t = 0.0; t < 7200.0 && lrg_heating_get_face_temperature (board, 1) < 433.15; t += 2.0)
		{
			lrg_heat_face_init (&f, 293.15 + 345.0 * log10 (8.0 * t / 60.0 + 1.0), 25.0);
			f.oxygen = 0.3;
			lrg_heating_set_face (board, 0, &f);
			lrg_heating_advance (board, 2.0);
		}
		physics_check ("heating", physics_words ("%s, %g mm, keeps the fire off its back for", boards[i].of, boards[i].mm), "EN 1995-1-2, table E.1", "min",
		               boards[i].by * boards[i].mm, t / 60.0, boards[i].allowed);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "heat", NULL);
	g_test_add_func ("/heating-cases/magnesium", test_magnesium);
	g_test_add_func ("/heating-cases/magnesium-in-a-room", test_magnesium_in_a_room);
	g_test_add_func ("/heating-cases/splash", test_splash);
	g_test_add_func ("/heating-cases/pool", test_pool);
	g_test_add_func ("/heating-cases/pool-settings", test_pool_settings);
	g_test_add_func ("/heating-cases/steps", test_steps);
	g_test_add_func ("/heating-cases/nonsense", test_nonsense);
	g_test_add_func ("/heating-cases/water-in-things", test_water_in_things);
	g_test_add_func ("/heating-cases/boards", test_boards);
	return g_test_run ();
}
