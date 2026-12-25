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

/* A scratched plate of 0.6 m by the sea for twenty years, with zinc under its paint and
 * without, in as many steps as a film has.  Far from the scratch it is as painted as sun
 * and rain leave it, however many steps that takes, and zinc that goes is no paint. */
static void
test_far_from_a_scratch (void)
{
	const gdouble side = 0.6;
	const gdouble coat = 160e-6 * 1400.0;            /* kg/m2 */
	const guint   steps = 375;
	gdouble       crept[2];
	guint         i, k;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
		g_autoptr(LrgConditionSurface) face = lrg_condition_surface_new_grid (120, 120, side, side);
		g_autoptr(LrgConditionHistory) weather = lrg_condition_history_new (0.0);
		g_autoptr(LrgAgeing)           plate = lrg_ageing_new_of (get ("mild-steel"), 0.003, 1);
		g_autoptr(LrgAgeing)           zinc = lrg_ageing_new_of (get ("zinc"), 85e-6, 1);
		g_autoptr(LrgAgeing)           paint = lrg_ageing_new_of (get ("paint"), 160e-6, 1);
		g_autoptr(LrgClimate)          sea = lrg_climate_new ("sea");
		const guint                    rust = (guint) lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_RUST);
		LrgCondition                  *condition = lrg_condition_new_on (kinds, face, 0.0);
		LrgConditionTraits             steel;
		LrgConditionWeather            air;
		gdouble                        stays;
		guint                          far = 0;

		lrg_condition_weather_init (&air);
		air.temperature = 284.0;
		air.humidity = 0.85;
		lrg_condition_history_set (weather, 0.0, &air);
		g_assert_true (lrg_condition_traits_init (&steel, NULL, (gpointer) "mild-steel", 0.003));
		if (i == 1)
			g_assert_true (lrg_ageing_add_coat (plate, zinc));
		g_assert_true (lrg_ageing_add_coat (plate, paint));
		lrg_ageing_set_climate (plate, sea);
		lrg_ageing_scratch (plate, 0.36 / (side * side), 3e-3);
		lrg_condition_add_layer (condition, (guint) lrg_condition_kinds_find_layer (kinds, "paint"), NULL, 0.0, coat * side * side, 0.0);
		for (k = 0; k <= 200; k++)
		{
			const gfloat at[3] = { (gfloat) (side * (0.2 + 0.6 * k / 200.0)), (gfloat) (-0.3 * side), 0.0f };

			(void) lrg_condition_wipe (condition, at, 0.0026, 10.0);
		}
		for (k = 0; k <= steps; k++)
			lrg_ageing_advance_condition (plate, condition, kinds, &steel, weather, 0.0, 20.0 * LRG_YEAR * k / steps, NULL);
		crept[i] = lrg_ageing_get_creep (plate);
		stays = lrg_ageing_get_mass (paint, NULL, NULL);
		for (k = 0; k < lrg_condition_surface_get_n_cells (face); k++)
		{
			gfloat middle[3];

			g_assert_true (lrg_condition_surface_get_cell (face, k, middle, NULL));
			/* six times as far as rust has crept without zinc */
			if (middle[1] > -0.3 * side - 0.15)
				continue;
			far++;
			g_assert_cmpfloat (lrg_condition_get_at (condition, rust, k), ==, 0.0);
			g_assert_cmpfloat_with_epsilon (lrg_condition_get_layer (condition, 0, (gint) k, NULL, NULL), stays, 0.002 * coat);
		}
		g_assert_cmpuint (far, >, 1000);
		lrg_condition_free (condition);
	}
	g_assert_cmpfloat (crept[1], <, 0.5 * crept[0]);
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
	guint                        i;
	g_autoptr(LrgClimate)        sea = lrg_climate_new ("sea");
	g_autoptr(LrgClimate)        indoors = lrg_climate_new ("indoors");
	g_autoptr(LrgAgeing)         plate = lrg_ageing_new_of (get ("mild-steel"), 0.006, 2);
	g_autoptr(LrgAgeing)         post = lrg_ageing_new_of (get ("pine"), 0.05, 2);
	g_autoptr(LrgHeating)        fire = lrg_heating_new_of (get ("pine"), LRG_HEAT_PLATE, 0.05, 0.0, 293.15);
	g_autoptr(LrgCondition)      rusty = NULL;
	g_autoptr(LrgCondition)      rotten = NULL;
	LrgConditionTraits           traits;
	LrgHeatFace                  f;
	LrgConditionWeather          damp;
	g_autoptr(LrgConditionHistory) air = lrg_condition_history_new (0.0);
	g_autoptr(LrgConditionHistory) dry = lrg_condition_history_new (0.0);

	rusty = lrg_condition_new (kinds, 2.0, 0.0);
	rotten = lrg_condition_new (kinds, 1.0, 0.0);
	lrg_condition_weather_init (&damp);
	damp.temperature = 285.0;
	damp.humidity = 0.9;
	lrg_condition_history_set (air, 0.0, &damp);

	/* how fast it rusts is said by salt and sulphur, whatever the traits had: a bare
	 * plate is as thin by its condition as by itself */
	g_assert_true (lrg_condition_traits_init (&traits, lrg_substance_ask, get ("mild-steel"), 0.006));
	lrg_ageing_set_climate (plate, sea);
	lrg_ageing_advance_condition (plate, rusty, kinds, &traits, air, 0.0, 6.0 * LRG_YEAR, NULL);
	physics_check ("ageing", "Rust of bare steel by the sea after 6 years, spot by spot", "ISO 9223 and 9224, by itself", "um",
	               1e6 * lrg_ageing_get_amount (plate, "corrosion", NULL), 1e6 * channel (kinds, rusty, "rust"),
	               0.05e6 * lrg_ageing_get_amount (plate, "corrosion", NULL));
	/* by the sea it rusts several times as fast as the file has it for the country, and
	 * copper with a power of time of its own */
	{
		g_autoptr(LrgAgeing) copper = lrg_ageing_new_of (get ("copper"), 0.001, 1);
		LrgConditionTraits   there = traits;

		lrg_ageing_fill_traits (plate, &there, air, 0.0, LRG_YEAR);
		g_assert_cmpfloat (there.corrosion, >, 1.5 * traits.corrosion);
		g_assert_cmpfloat_with_epsilon (there.corrosion_power, 0.523, 1e-6);
		g_assert_cmpfloat (there.thickness, ==, traits.thickness);
		lrg_ageing_fill_traits (copper, &there, NULL, 0.0, 0.0);
		g_assert_cmpfloat_with_epsilon (there.corrosion_power, 0.667, 1e-6);
	}
	lrg_ageing_take (plate, 5e-4);
	lrg_ageing_advance_condition (plate, rusty, kinds, &traits, air, 0.0, 6.1 * LRG_YEAR, NULL);
	g_assert_cmpfloat_with_epsilon (channel (kinds, rusty, "wear"), 5e-4, 1e-6);

	/* dry it does not rot, soaked it does */
	g_assert_true (lrg_condition_traits_init (&traits, lrg_substance_ask, get ("pine"), 0.05));
	lrg_condition_weather_init (&damp);
	damp.humidity = 0.4;
	lrg_condition_history_set (dry, 0.0, &damp);
	lrg_ageing_set_climate (post, indoors);
	lrg_ageing_advance_condition (post, rotten, kinds, &traits, dry, 1.0, 20.0 * LRG_YEAR, NULL);
	g_assert_cmpfloat (channel (kinds, rotten, "rot"), ==, 0.0);
	for (i = 1; i <= 15 * 365; i++)
	{
		/* somebody waters it every day */
		lrg_condition_set (rotten, (guint) lrg_condition_kinds_find_channel (kinds, "water"), 0.5 * 0.05 * 500.0);
		lrg_condition_set (rotten, (guint) lrg_condition_kinds_find_channel (kinds, "temperature"), 295.0);
		lrg_ageing_advance_condition (post, rotten, kinds, &traits, dry, 1.0, 20.0 * LRG_YEAR + i * 86400.0, NULL);
	}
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

/* How far rust creeps under paint from a scratch: by itself and in a condition, against
 * six years outdoors at two places; and a map that is drawn from the condition. */
static void
test_creep (void)
{
	static const struct { const gchar *place; gdouble first, crept; } of[2] = { { "Brest", 660.0 / 7.85, 7.6 }, { "a ship", 1560.3 / 7.85, 11.3 } };
	const guint                    side = 240;
	guint                          i, k;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgSubstance)        steel = NULL;
		g_autoptr(LrgClimate)          place = lrg_climate_new ("country");
		g_autoptr(LrgAgeing)           plate = NULL;
		g_autoptr(LrgAgeing)           paint = lrg_ageing_new_of (get ("paint"), 3e-4, 1);
		g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
		g_autoptr(LrgConditionSurface) sheet = lrg_condition_surface_new_grid (160, 160, 0.16, 0.16);
		g_autoptr(LrgCondition)        condition = lrg_condition_new_on (kinds, sheet, 0.0);
		g_autoptr(LrgConditionHistory) air = lrg_condition_history_new (0.0);
		const guint                    layer = (guint) lrg_condition_kinds_find_layer (kinds, "paint");
		const gdouble                  seal = lrg_condition_kinds_get_layer (kinds, layer)->seal;
		g_autofree gchar              *data = g_strdup_printf ("type: material\nbased-on: mild-steel\ncorrosion-rate: %.3f um/year\n", of[i].first);
		g_autofree gfloat             *colors = g_new (gfloat, 3 * side * side);
		g_autofree gfloat             *crust = g_new (gfloat, side * side);
		LrgSurroundings                mean;
		LrgConditionWeather            weather;
		LrgConditionTraits             traits;
		gdouble                        open = 0.0, first = 0.0, rusty = 0.0;
		g_autoptr(GError)              error = NULL;

		/* steel that loses there what it lost there */
		steel = lrg_substance_new_from_data (lrg_substance_library_get_default (), "steel-there", data, -1, &error);
		g_assert_no_error (error);
		plate = lrg_ageing_new_of (steel, 0.004, 1);
		lrg_surroundings_init (&mean);
		mean.sun = mean.rain = 0.0;
		lrg_climate_set_mean (place, &mean, 0.0);
		lrg_climate_set_temperature (place, 283.15, 0.0, 0.0);
		lrg_ageing_set_climate (plate, place);
		g_assert_true (lrg_ageing_add_coat (plate, paint));
		lrg_ageing_scratch (plate, 1.0, 2e-3);

		lrg_condition_weather_init (&weather);
		weather.temperature = 285.0;
		weather.humidity = 0.9;
		lrg_condition_history_set (air, 0.0, &weather);
		lrg_condition_add_layer (condition, layer, NULL, 0.0, 2.0 * seal * 0.16 * 0.16, 0.0);
		for (k = 0; k < 160; k++)
		{
			const gfloat at[3] = { ((gfloat) k + 0.5f) * 1e-3f, -0.0805f, 0.0f };

			(void) lrg_condition_wipe (condition, at, 0.001, 10.0);
		}
		for (k = 0; k < lrg_condition_surface_get_n_cells (sheet); k++)
			first += lrg_condition_get_layer (condition, 0, (gint) k, NULL, NULL) < 0.5 * seal ? 1.0 : 0.0;
		g_assert_true (lrg_condition_traits_init (&traits, lrg_substance_ask, steel, 0.004));
		lrg_ageing_advance_condition (plate, condition, kinds, &traits, air, 1.0, 6.0 * LRG_YEAR, NULL);
		for (k = 0; k < lrg_condition_surface_get_n_cells (sheet); k++)
			open += lrg_condition_get_layer (condition, 0, (gint) k, NULL, NULL) < 0.5 * seal ? 1.0 : 0.0;
		physics_check ("ageing", physics_words ("Rust under epoxy without zinc after 6 years, %s", of[i].place), "Pelissier and others 2022, most", "mm",
		               of[i].crept, 1e3 * lrg_ageing_get_creep (plate), 0.35 * of[i].crept);
		physics_check ("ageing", physics_words ("The same spot by spot, in a condition, %s", of[i].place), "the same", "mm",
		               of[i].crept, 0.5 * (open - first) / 160.0, 0.45 * of[i].crept);
		/* drawn from there: as much of the picture is rusty as spots are open */
		lrg_ageing_fill_map (plate, condition, kinds, NULL, 0.16, side, side, 3, colors, NULL, crust);
		for (k = 0; k < side * side; k++)
			rusty += crust[k] > 0.7f ? 1.0 : 0.0;
		rusty /= side * side;
		g_test_message ("%.1f %% of the spots are open, %.1f %% of the picture is rusty", 100.0 * open / (160.0 * 160.0), 100.0 * rusty);
		g_assert_cmpfloat_with_epsilon (rusty, open / (160.0 * 160.0), 0.3 * open / (160.0 * 160.0));
	}
}

/* What coatings did elsewhere, none of which the law was fitted to alone: scratched panels
 * by the sea in New Jersey, sprayed every day, two years (FHWA-RD-03-032, table 11): ten
 * without zinc and four with it; and how much slower it is over zinc after six years. */
static void
test_creep_elsewhere (void)
{
	static const gdouble     without[] = { 5.2, 6.9, 2.2, 3.0, 4.0, 3.2, 10.0, 3.0, 11.8, 6.0 };
	g_autoptr(LrgSubstance)  steel = NULL;
	g_autoptr(LrgClimate)    shore = lrg_climate_new ("country");
	g_autoptr(GError)        error = NULL;
	LrgSurroundings          mean;
	gdouble                  crept[4], bare[2], middle = 0.0, least = HUGE_VAL, most = 0.0;
	guint                    i;

	/* it is not said there what bare steel lost; as much as on the ship of Pelissier */
	steel = lrg_substance_new_from_data (lrg_substance_library_get_default (), "steel-shore",
	                                     "type: material\nbased-on: mild-steel\ncorrosion-rate: 199 um/year\n", -1, &error);
	g_assert_no_error (error);
	lrg_surroundings_init (&mean);
	mean.sun = mean.rain = 0.0;
	lrg_climate_set_mean (shore, &mean, 0.0);
	lrg_climate_set_temperature (shore, 283.15, 0.0, 0.0);
	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgAgeing)         plate = lrg_ageing_new_of (steel, 0.004, 1);
		g_autoptr(LrgAgeing)         zinc = lrg_ageing_new_of (get ("zinc"), 75e-6, 1);
		g_autoptr(LrgAgeing)         paint = lrg_ageing_new_of (get ("paint"), 3e-4, 1);
		g_autoptr(LrgAgeingSettings) own = lrg_ageing_settings_new (NULL);

		/* ordinary, over zinc, a good one, a poor one */
		lrg_ageing_settings_set (own, "decay", 1.0);
		if (i > 1)
			lrg_ageing_settings_set (own, "creep-quality", i == 2 ? 1.0 : 0.0);
		lrg_ageing_set_settings (plate, own);
		lrg_ageing_set_climate (plate, shore);
		if (i == 1)
			g_assert_true (lrg_ageing_add_coat (plate, zinc));
		g_assert_true (lrg_ageing_add_coat (plate, paint));
		lrg_ageing_scratch (plate, 1.0, 1e-3);
		lrg_ageing_look (plate, (i == 1 ? 6.0 : 2.0) * LRG_YEAR);
		crept[i] = 1e3 * lrg_ageing_get_creep (plate);
		if (i < 2)
		{
			(void) lrg_ageing_get_amount (plate, "corrosion", &bare[i]);
			/* where it is lifted off zinc, there is zinc */
			g_assert_cmpfloat_with_epsilon (lrg_ageing_get_bare_share (plate), 1e-3 + (i == 0 ? 2e-3 * crept[0] : 0.0), 2e-4);
		}
	}
	for (i = 0; i < G_N_ELEMENTS (without); i++)
	{
		middle += log (without[i]) / G_N_ELEMENTS (without);
		least = MIN (least, without[i]);
		most = MAX (most, without[i]);
	}
	middle = exp (middle);
	physics_check ("ageing", "Rust under ten coatings without zinc, 2 years by the sea, their middle", "FHWA-RD-03-032, table 11", "mm", middle, crept[0], 0.5 * middle);
	physics_check ("ageing", "What zinc under the paint leaves of that after 6 years", "Pelissier and others 2022, 0.28 and 0.43", "", 0.355,
	               crept[1] / (3.0 * crept[0]), 0.08);
	/* most of them are between a good one and a poor one */
	g_test_message ("%.1f mm, good %.1f, poor %.1f; measured %.1f to %.1f", crept[0], crept[2], crept[3], least, most);
	g_assert_cmpfloat_with_epsilon (crept[2], 0.5 * crept[0], 1e-6);
	g_assert_cmpfloat_with_epsilon (crept[3], 2.0 * crept[0], 1e-6);
	for (i = middle = 0; i < G_N_ELEMENTS (without); i++)
		middle += without[i] >= 0.9 * crept[2] && without[i] <= 1.1 * crept[3] ? 1.0 : 0.0;
	g_assert_cmpfloat (middle, >=, 7.0);
	/* steel in the scratch rusts without zinc and is spared with it */
	g_assert_cmpfloat (bare[1], <, 0.05 * bare[0]);
}

/* First years outdoors at places that nobody chose for the formula of ISO 9223 or for the
 * library: UN/ECE (Panchenko and Marshakov 2017, Materials 10, 422, table 2; Panchenko and
 * others 2018, AIMS Materials Science 5, 624, table 1), the first year at all that have the
 * three metals, and for aluminium twelve in the cold of Russia (there, table 3).  SO2 is
 * 0.8 mg/(m2 day) for each ug/m3 (ISO 9223).  The standard promises -33 to +50 %, and -50
 * to +100 % for aluminium. */
static void
test_places (void)
{
	static const struct { gdouble t, rh, so2, lost[3]; } europe[] = {
		{ 9.5, 79, 77.5, { 438, 14.89, 10.87 } }, { 7.0, 77, 19.7, { 224, 8.95, 15.04 } }, { 9.6, 73, 83.3, { 557, 16.41, 27.59 } },
		{ 3.1, 78, 6.3, { 132, 8.92, 11.87 } }, { 8.0, 82, 9.4, { 133, 8.35, 11.42 } }, { 9.9, 83, 10.1, { 232, 9.93, 13.37 } },
		{ 7.6, 78, 16.8, { 264, 10.36, 5.33 } }, { 7.6, 78, 19.6, { 263, 9.76, 4.40 } }, { 6.0, 83, 3.3, { 147, 8.31, 10.71 } },
		{ 14.1, 66, 18.4, { 222, 7.74, 3.12 } }, { 14.0, 64, 3.3, { 45, 3.37, 3.54 } }, { 5.5, 73, 19.2, { 181, 10.32, 4.14 } },
		{ 5.5, 83, 0.9, { 185, 7.18, 11.47 } }, { 5.5, 75, 3.3, { 149, 9.88, 14.68 } }, { 14.6, 69, 9.6, { 176, 10.72, 15.48 } },
		{ 12.3, 67, 58.1, { 214, 13.61, 18.96 } }
	};
	static const gdouble russia[][4] = {
		{ -12.2, 80, 3, 0.177 }, { -16.6, 71, 3, 0.189 }, { -11, 70, 5, 0.242 }, { -12, 72, 3, 0.164 }, { -13.2, 71, 10, 0.474 }, { -6.5, 72, 5, 0.280 },
		{ 1.4, 69, 3, 0.310 }, { -6.2, 72, 5, 0.205 }, { -0.9, 77, 3, 0.285 }, { 2.5, 70, 3, 0.259 }, { 3.6, 67, 3, 0.258 }, { -0.7, 76, 10, 0.285 }
	};
	static const gchar * const metals[] = { "mild-steel", "zinc", "copper", "aluminium" };
	guint                      m, i;

	for (m = 0; m < 4; m++)
	{
		const guint   n = m < 3 ? G_N_ELEMENTS (europe) : G_N_ELEMENTS (russia);
		LrgSubstance *metal = get (metals[m]);
		const gdouble density = lrg_substance_ask (metal, "density", 293.15, 0.0, 0.0);
		gdouble       mean = 0.0;

		for (i = 0; i < n; i++)
		{
			g_autoptr(LrgAgeing)  plate = lrg_ageing_new_of (metal, 0.01, 1);
			g_autoptr(LrgClimate) place = lrg_climate_new ("country");
			LrgSurroundings       s;
			gdouble               lost;

			lrg_surroundings_init (&s);
			s.temperature = 273.15 + (m < 3 ? europe[i].t : russia[i][0]);
			s.humidity = 0.01 * (m < 3 ? europe[i].rh : russia[i][1]);
			s.sulphur = 0.8 * MAX (m < 3 ? europe[i].so2 : russia[i][2], 1.0);
			/* inland, less than 1.5 */
			s.salt = 1.5;
			lrg_climate_set_mean (place, &s, 0.0);
			lrg_climate_set_temperature (place, s.temperature, 0.0, 0.0);
			lrg_ageing_set_climate (plate, place);
			lrg_ageing_look (plate, LRG_YEAR);
			lost = 1e3 * density * lrg_ageing_get_amount (plate, "corrosion", NULL);
			mean += log (lost / (m < 3 ? europe[i].lost[m] : russia[i][3])) / n;
			g_test_message ("%s at %.1f C: %.3g g/m2, measured %.3g", metals[m], s.temperature - 273.15, lost, m < 3 ? europe[i].lost[m] : russia[i][3]);
		}
		mean = exp (mean);
		physics_check ("ageing", physics_words ("%s, first years at %u places, lost by what was measured", metals[m], n),
		               m < 3 ? "UN/ECE; Panchenko and others 2017, 2018" : "Panchenko and others 2018, table 3", "", 1.0, mean, m < 3 ? 0.33 : 0.5);
	}
}

/* The deepest pits, against depths that were measured in the sea and beside it. */
static void
test_pits (void)
{
	static const struct { const gchar *of; const gchar *where; gdouble days, deepest, allowed; const gchar *what, *source; } pits[] = {
		{ "stainless-steel", "under-sea", 320.0, 0.56, 0.35, "Pits of stainless 304 after 320 days in the sea", "Nickel Institute 1259: 0.89 at most, 0.56 the mean" },
		{ "aluminium", "sea", 7.0 * 365.25, 0.132, 0.06, "Pits of aluminium 6061 after 7 years by the sea", "Kure Beach and Corpus Christi, 5.2 mil" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (pits); i++)
	{
		g_autoptr(LrgAgeing)  plate = lrg_ageing_new_of (get (pits[i].of), 0.01, 1);
		g_autoptr(LrgClimate) place = lrg_climate_new (pits[i].where);

		lrg_ageing_set_climate (plate, place);
		lrg_ageing_look (plate, pits[i].days * 86400.0);
		physics_check ("ageing", pits[i].what, pits[i].source, "mm", pits[i].deepest, 1e3 * lrg_ageing_ask (plate, "pit-depth", 293.15, 0.0, 0.0), pits[i].allowed);
	}
}

/* Wood and cloth where nobody looked: in the earth, under a roof, in the desert, in the sea
 * and at the bottom of it. */
static void
test_places_of_rot (void)
{
	static const struct { const gchar *name; gdouble celsius, humidity, wetness, oxygen, immersion, salinity; } places[] = {
		{ "in the earth", 12, 0.99, 0.6, 1.0, 0, 0 }, { "under a roof", 10, 0.80, NAN, 1.0, 0, 0 }, { "in the desert", 26, 0.20, NAN, 1.0, 0, 0 },
		{ "in the Black Sea", 15.2, 1.0, 1.0, 1.0, 1, 0.018 }, { "in the Baltic", 9, 1.0, 1.0, 1.0, 1, 0.006 }, { "in the deep", 4, 1.0, 1.0, 0.02, 1, 0.035 }
	};
	static const gchar * const things[] = { "pine", "oak", "cotton" };
	gdouble                    left[3][6];
	guint                      i, k;

	for (k = 0; k < 6; k++)
	{
		g_autoptr(LrgClimate) place = lrg_climate_new ("country");
		LrgSurroundings       s;

		lrg_surroundings_init (&s);
		s.temperature = 273.15 + places[k].celsius;
		s.humidity = places[k].humidity;
		s.wetness = places[k].wetness;
		s.oxygen = places[k].oxygen;
		s.immersion = places[k].immersion;
		s.salinity = places[k].salinity;
		s.rain = 0.0;
		lrg_climate_set_mean (place, &s, 0.0);
		lrg_climate_set_temperature (place, s.temperature, k < 3 ? 7.0 : 0.0, 0.0);
		for (i = 0; i < 3; i++)
		{
			g_autoptr(LrgAgeing) thing = lrg_ageing_new_of (get (things[i]), i == 2 ? 5e-4 : 0.1, 2);
			const gdouble        was = lrg_ageing_ask (thing, "density", 293.15, 0.0, 0.0);

			lrg_ageing_set_climate (thing, place);
			lrg_ageing_look (thing, (k == 3 ? 7.0 / 12.0 : i == 2 && k == 0 ? 4.0 / 12.0 : 15.0) * LRG_YEAR);
			left[i][k] = 100.0 * lrg_ageing_ask (thing, "density", 293.15, 0.0, 0.0) / was;
		}
		g_test_message ("%-16s pine %.0f %%, oak %.0f %%, cotton %.0f %% of the mass is left", places[k].name, left[0][k], left[1][k], left[2][k]);
	}
	physics_check ("ageing", "Pine after 7 months in the Black Sea, lost to shipworms", "Can and Sivrikaya 2020: more than half", "%", 53.0, 100.0 - left[0][3], 5.0);
	/* four months began in January: at 5 degrees it hardly rots */
	g_assert_cmpfloat (left[2][0], <, 90.0);
	/* sapwood of pine is class 5 of EN 350, less than five years in the ground until a post
	 * is useless, and oak class 2, 15 to 25 */
	g_assert_cmpfloat (left[0][0], <, 60.0);
	g_assert_cmpfloat (left[1][0], >, 70.0);
	/* dry it keeps for centuries, and so do ships in the Baltic and in the deep */
	for (k = 1; k < 3; k++)
		for (i = 0; i < 3; i++)
			g_assert_cmpfloat (left[i][k], >, 99.9);
	for (k = 4; k < 6; k++)
		for (i = 0; i < 2; i++)
			g_assert_cmpfloat (left[i][k], >, 97.0);
	/* cotton in warm earth, as it was buried in summer */
	{
		g_autoptr(LrgClimate) earth = lrg_climate_new ("country");
		g_autoptr(LrgAgeing)  shirt = lrg_ageing_new_of (get ("cotton"), 5e-4, 2);
		const gdouble         was = lrg_ageing_ask (shirt, "density", 293.15, 0.0, 0.0);
		LrgSurroundings       s;

		lrg_surroundings_init (&s);
		s.humidity = 0.99;
		s.wetness = 0.6;
		lrg_climate_set_mean (earth, &s, 0.0);
		lrg_climate_set_temperature (earth, 293.15, 0.0, 0.0);
		lrg_ageing_set_climate (shirt, earth);
		lrg_ageing_look (shirt, LRG_YEAR / 3.0);
		physics_check ("ageing", "A cotton shirt four months in the earth has lost", "Sular and Devrim 2019: close to 90", "%", 90.0,
		               100.0 * (1.0 - lrg_ageing_ask (shirt, "density", 293.15, 0.0, 0.0) / was), 5.0);
	}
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
		lrg_ageing_fill_map (plate, NULL, NULL, off, 0.4, w, h, 7, colors, relief, crust);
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
	lrg_ageing_fill_map (again, NULL, NULL, off, 0.4, w, h, 7, second, NULL, NULL);
	g_assert_cmpmem (colors, 3 * w * h * sizeof (gfloat), second, 3 * w * h * sizeof (gfloat));
	/* no scratches told, nothing to draw, no size */
	lrg_ageing_fill_map (again, NULL, NULL, NULL, NAN, w, h, 7, second, NULL, NULL);
	lrg_ageing_fill_map (again, NULL, NULL, NULL, 0.4, 0, 0, 7, second, NULL, NULL);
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
	g_test_add_func ("/ageing-library/creep", test_creep);
	g_test_add_func ("/ageing-library/creep-elsewhere", test_creep_elsewhere);
	g_test_add_func ("/ageing-library/far-from-a-scratch", test_far_from_a_scratch);
	g_test_add_func ("/ageing-library/places", test_places);
	g_test_add_func ("/ageing-library/pits", test_pits);
	g_test_add_func ("/ageing-library/places-of-rot", test_places_of_rot);
	g_test_add_func ("/ageing-library/map", test_map);
	return g_test_run ();
}
