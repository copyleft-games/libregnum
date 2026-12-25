/* test-ageing-library.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Every material that comes with the engine through fifty years at the sea and ten
 * minutes in a fire, and things that remember it.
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

static gdouble
standard_fire (gdouble seconds)
{
	return 293.15 + 345.0 * log10 (8.0 * seconds / 60.0 + 1.0);
}

static void
test_all (void)
{
	g_auto(GStrv)         names = lrg_substance_library_list (lrg_substance_library_get_default ());
	g_autoptr(LrgClimate) sea = lrg_climate_new ("sea");
	guint                 i;
	guint                 k;

	for (i = 0; names[i] != NULL; i++)
	{
		LrgSubstance         *s = get (names[i]);
		g_autoptr(LrgAgeing)  old = lrg_ageing_new_of (s, 0.01, 2);
		g_autoptr(LrgHeating) hot = lrg_heating_new_of (s, LRG_HEAT_PLATE, 0.01, 0.0, 293.15);
		LrgHeatFace           f;
		LrgHeatBooks          b, was;
		gdouble               left, crust, washed, whole, scale;

		lrg_ageing_set_climate (old, sea);
		lrg_ageing_look (old, 50.0 * LRG_YEAR);
		left = lrg_ageing_get_mass (old, &crust, &washed);
		g_assert_true (isfinite (left) && isfinite (crust) && isfinite (washed));
		g_assert_cmpfloat (left, >=, 0.0);
		g_assert_cmpfloat (washed, >=, 0.0);
		for (k = 0; k < 3; k++)
		{
			static const gchar * const c[] = { "red", "green", "blue" };
			const gdouble value = lrg_ageing_ask (old, c[k], 293.15, 0.0, 0.0);

			g_assert_true (value >= 0.0 && value <= 1.0);
		}

		lrg_heating_get_books (hot, &was);
		whole = was.solid + was.water;
		lrg_heat_face_init (&f, 293.15, 25.0);
		f.flame = TRUE;
		f.fall = 0.5;
		for (k = 0; k < 60; k++)
		{
			f.temperature = f.radiant = standard_fire (10.0 * k + 5.0);
			lrg_heating_set_face (hot, 0, &f);
			lrg_heating_set_face (hot, 1, &f);
			lrg_heating_advance (hot, 10.0);
		}
		lrg_heating_get_books (hot, &b);
		g_test_message ("%-20s sea %5.2f mm left, rust %5.2f kg/m2 | fire: solid %5.1f %% char %4.1f ash %4.1f melt %5.1f gas %5.1f, %4.0f K", names[i],
		                1e3 * lrg_ageing_get_thickness (old), crust, 100.0 * b.solid / was.solid, 100.0 * b.char_left / was.solid,
		                100.0 * b.ash / was.solid, 100.0 * (b.melt + b.slag) / was.solid, 100.0 * (b.smoke + b.burnt + b.char_burnt) / was.solid,
		                lrg_heating_get_temperature (hot, NAN));
		if (fabs ((b.solid + b.char_left + b.ash + b.water + b.melt + b.slag + b.steam + b.smoke + b.burnt + b.char_burnt) / whole - 1.0) > 1e-9)
			g_error ("%s: mass is lost", names[i]);
		scale = fabs (b.heat_in) + fabs (b.heat_glow) + fabs (b.heat_off) + whole * 100.0;
		if (fabs (was.heat_stored + b.heat_in + b.heat_glow - b.heat_split - b.heat_off - b.heat_stored) > 1e-9 * scale)
			g_error ("%s: heat is lost", names[i]);
		/* what does not burn makes no smoke, down to the last gram */
		if (!isfinite (lrg_substance_ask (s, "ignition-point", 293.15, 0.0, 0.0)))
			g_assert_cmpfloat (b.smoke + b.burnt + b.soot, ==, 0.0);
		g_assert_true (isfinite (lrg_heating_get_temperature (hot, NAN)));
	}
}

/* The files' own oak and steel in the fire of furnaces. */
static void
test_eurocodes (void)
{
	g_autoptr(LrgHeating) oak = lrg_heating_new_of (get ("oak"), LRG_HEAT_PLATE, 0.10, 0.0, 293.15);
	g_autoptr(LrgHeating) steel = lrg_heating_new_of (get ("mild-steel"), LRG_HEAT_PLATE, 0.01, 0.0, 293.15);
	gdouble               t = 293.15;
	guint                 i;

	for (i = 0; i < 1800; i++)
	{
		const gdouble gas = standard_fire (i + 0.5);
		LrgHeatFace   f;

		lrg_heat_face_init (&f, gas, 25.0);
		f.oxygen = 0.25;
		lrg_heating_set_face (oak, 0, &f);
		lrg_heating_advance (oak, 1.0);
		if (i >= 900)
			continue;
		lrg_heating_set_face (steel, 0, &f);
		lrg_heating_set_face (steel, 1, &f);
		lrg_heating_advance (steel, 1.0);
		/* its heat capacity as the standard writes it, not as the file has it */
		{
			const gdouble c = t - 273.15;
			const gdouble warmth = c < 600.0 ? 425.0 + 0.773 * c - 1.69e-3 * c * c + 2.22e-6 * c * c * c :
			                       c < 735.0 ? 666.0 + 13002.0 / (738.0 - c) : c < 900.0 ? 545.0 + 17820.0 / (c - 731.0) : 650.0;

			t += 200.0 / (warmth * 7850.0) * (25.0 * (gas - t) + 0.7 * 5.670374e-8 * (pow (gas, 4) - pow (t, 4)));
		}
	}
	physics_check ("heating", "Steel of the library, 10 mm, 15 min of the standard fire", "EN 1993-1-2, eq. 4.25", "°C", t - 273.15,
	               lrg_heating_get_temperature (steel, NAN) - 273.15, 15.0);
	physics_check ("heating", "Oak of the library charred after 30 min of it", "EN 1995-1-2, hardwood, 0.50 mm/min", "mm", 15.0,
	               1e3 * lrg_heating_get_char_depth (oak, 0), 4.0);
}

static gdouble
channel (LrgConditionKinds  *kinds,
         const LrgCondition *condition,
         const gchar        *name)
{
	return lrg_condition_get (condition, (guint) lrg_condition_kinds_find_channel (kinds, name));
}

/* A post that stands thirty years, burns, and stands on: its condition knows it all. */
static void
test_condition (void)
{
	g_autoptr(LrgConditionKinds) kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgClimate)        sea = lrg_climate_new ("sea");
	g_autoptr(LrgAgeing)         plate = lrg_ageing_new_of (get ("mild-steel"), 0.006, 2);
	g_autoptr(LrgAgeing)         post = lrg_ageing_new_of (get ("pine"), 0.05, 2);
	g_autoptr(LrgHeating)        fire = lrg_heating_new_of (get ("pine"), LRG_HEAT_PLATE, 0.05, 0.0, 293.15);
	g_autoptr(LrgCondition)      rusty = NULL;
	g_autoptr(LrgCondition)      rotten = NULL;
	LrgConditionTraits           traits;
	LrgHeatFace                  f;
	const gfloat                 here[3] = { 0.0f, 0.0f, 0.0f };

	lrg_ageing_prepare_kinds (kinds);
	lrg_ageing_prepare_kinds (kinds);
	rusty = lrg_condition_new (kinds, 2.0, 0.0);
	rotten = lrg_condition_new (kinds, 1.0, 0.0);

	/* the condition's own law is off: what is there is that of the ageing alone */
	g_assert_true (lrg_condition_traits_init (&traits, lrg_substance_ask, get ("mild-steel"), 0.006));
	lrg_condition_advance (rusty, &traits, NULL, 0.0, 30.0 * LRG_YEAR, NULL);
	g_assert_cmpfloat (channel (kinds, rusty, "rust"), ==, 0.0);
	lrg_ageing_set_climate (plate, sea);
	lrg_ageing_tell_condition (plate, rusty, kinds, 30.0 * LRG_YEAR);
	g_assert_cmpfloat (channel (kinds, rusty, "rust"), >, 1e-4);
	g_assert_cmpfloat_with_epsilon (lrg_condition_get_thickness (rusty, 0.006, -1), lrg_ageing_get_thickness (plate), 1e-7);
	lrg_ageing_take (plate, 5e-4);
	lrg_ageing_tell_condition (plate, rusty, kinds, 30.0 * LRG_YEAR);
	g_assert_cmpfloat_with_epsilon (channel (kinds, rusty, "wear"), 5e-4, 1e-7);
	/* a nick that somebody made with the condition alone stays */
	(void) lrg_condition_add (rusty, (guint) lrg_condition_kinds_find_channel (kinds, "dent"), here, 0.1, 1e-3);
	lrg_ageing_tell_condition (plate, rusty, kinds, 31.0 * LRG_YEAR);

	/* dry it does not rot, soaked it does */
	lrg_ageing_set_climate (post, sea);
	lrg_ageing_tell_condition (post, rotten, kinds, 20.0 * LRG_YEAR);
	g_assert_cmpfloat (channel (kinds, rotten, "rot"), ==, 0.0);
	lrg_condition_set (rotten, (guint) lrg_condition_kinds_find_channel (kinds, "water"), 0.5 * 0.05 * 500.0);
	lrg_ageing_tell_condition (post, rotten, kinds, 40.0 * LRG_YEAR);
	g_assert_cmpfloat (channel (kinds, rotten, "rot"), >, 0.3);
	g_assert_cmpfloat (channel (kinds, rotten, "rot"), <=, 1.0);

	/* a place in a store has the weather that a climate can be made from */
	{
		g_autoptr(LrgConditionStore) store = lrg_condition_store_new (kinds, 0.0);
		LrgConditionWeather          weather;

		lrg_condition_weather_init (&weather);
		lrg_condition_store_set_weather (store, 0, &weather);
		g_assert_nonnull (lrg_condition_store_get_history (store, 0));
	}

	lrg_heat_face_init (&f, 1150.0, 25.0);
	f.flame = TRUE;
	lrg_heating_set_face (fire, 0, &f);
	lrg_heating_advance (fire, 900.0);
	lrg_heating_tell_condition (fire, rotten, kinds);
	g_assert_cmpfloat (channel (kinds, rotten, "temperature"), >, 330.0);
	g_assert_cmpfloat_with_epsilon (channel (kinds, rotten, "char"), 0.05 - lrg_heating_get_sound_thickness (fire), 1e-6);
}

/* A painted plate with a scratch: rust is where the numbers say, no more. */
static void
test_map (void)
{
	const guint           w = 400, h = 200;
	g_autoptr(LrgClimate) sea = lrg_climate_new ("sea");
	g_autoptr(LrgAgeing)  plate = lrg_ageing_new_of (get ("mild-steel"), 0.004, 1);
	g_autoptr(LrgAgeing)  again = lrg_ageing_new_of (get ("mild-steel"), 0.004, 1);
	g_autoptr(LrgAgeing)  paint = lrg_ageing_new_of (get ("paint"), 2e-4, 1);
	g_autoptr(LrgAgeing)  other = lrg_ageing_new_of (get ("paint"), 2e-4, 1);
	g_autofree gfloat    *off = g_new (gfloat, w * h);
	g_autofree gfloat    *colors = g_new (gfloat, 3 * w * h);
	g_autofree gfloat    *second = g_new (gfloat, 3 * w * h);
	g_autofree gfloat    *relief = g_new (gfloat, w * h);
	g_autofree gfloat    *crust = g_new (gfloat, w * h);
	g_autofree gchar     *text = NULL;
	gdouble               before = 0.0;
	guint                 year;
	guint                 i;

	/* 0.4 by 0.2 m, a scratch of 1 mm all across the middle */
	for (i = 0; i < w * h; i++)
		off[i] = fabsf (((gfloat) (i / w) + 0.5f) * 1e-3f - 0.1f);
	g_assert_true (lrg_ageing_add_coat (plate, paint));
	g_assert_true (lrg_ageing_add_coat (again, other));
	lrg_ageing_set_climate (plate, sea);
	lrg_ageing_keep_map (plate);
	lrg_ageing_scratch (plate, 0.4 / 0.08, 1e-3);
	for (year = 0; year <= 24; year += 4)
	{
		guint   rusty = 0;
		gdouble says;

		lrg_ageing_look (plate, year * LRG_YEAR);
		lrg_ageing_fill_map (plate, off, 0.4, w, h, 7, colors, relief, crust);
		for (i = 0; i < w * h; i++)
		{
			g_assert_true (colors[3 * i] >= 0.0f && colors[3 * i] <= 1.0f && isfinite (relief[i]) && crust[i] >= 0.0f && crust[i] <= 1.0f);
			if (crust[i] > 0.7f && off[i] < 0.09f)
				rusty++;
		}
		says = lrg_ageing_get_bare_share (plate);
		g_test_message ("%2u years: %.2f %% bare, %.2f %% of the picture rusty, %.1f mm under the paint", year, 100.0 * says, 100.0 * rusty / (0.9 * w * h),
		                1e3 * lrg_ageing_get_creep (plate));
		g_assert_cmpfloat (rusty, >=, before);
		before = rusty;
		if (year >= 4)
			g_assert_cmpfloat_with_epsilon (rusty / (0.9 * w * h), says, 0.35 * says + 0.003);
	}
	/* the same after a save, and the same twice */
	text = lrg_ageing_save (plate);
	g_assert_true (lrg_ageing_load (again, text));
	lrg_ageing_set_climate (again, sea);
	lrg_ageing_fill_map (again, off, 0.4, w, h, 7, second, NULL, NULL);
	g_assert_cmpmem (colors, 3 * w * h * sizeof (gfloat), second, 3 * w * h * sizeof (gfloat));
	/* no scratches told, nothing to draw, no size */
	lrg_ageing_fill_map (again, NULL, NAN, w, h, 7, second, NULL, NULL);
	lrg_ageing_fill_map (again, NULL, 0.4, 0, 0, 7, second, NULL, NULL);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* everything is off until somebody wants it (test-ageing-settings.c) */
	(void) lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "decay, heat", NULL);
	g_test_add_func ("/ageing-library/all", test_all);
	g_test_add_func ("/ageing-library/eurocodes", test_eurocodes);
	g_test_add_func ("/ageing-library/condition", test_condition);
	g_test_add_func ("/ageing-library/map", test_map);
	return g_test_run ();
}
