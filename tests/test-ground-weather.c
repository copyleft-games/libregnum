/* test-ground-weather.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Weather on ground that gives: mud, puddles, snow, ice and frost, and the books of it.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

/* what lies where; a slope along x */
typedef struct
{
	guint   n;
	guint   soils[4];
	gdouble thickness[4];
	gdouble slope;
} Bed;

static void
cover (gdouble         x,
       gdouble         z,
       LrgGroundCover *out,
       gpointer        user_data)
{
	const Bed *bed = user_data;
	guint      i;

	out->surface = bed->slope * x;
	out->n_layers = bed->n;
	for (i = 0; i < bed->n; i++)
	{
		out->soils[i] = bed->soils[i];
		out->thickness[i] = bed->thickness[i];
	}
}

/* Ground with all soils; @wet: and what water does to them */
static LrgGround *
make (gdouble  cell,
      Bed     *bed,
      gboolean wet)
{
	LrgGround        *ground = lrg_ground_new (cell);
	g_autoptr(GError) error = NULL;
	guint             i;

	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		LrgGroundSoil    soil;
		LrgGroundWetting wetting;

		lrg_ground_soil_init (&soil, i);
		g_assert_true (lrg_ground_add_soil (ground, &soil, NULL, &error));
		lrg_ground_wetting_init (&wetting, i);
		if (wet && i != LRG_GROUND_SOIL_SNOW)
			g_assert_true (lrg_ground_set_wetting (ground, i, &wetting, &error));
	}
	if (wet)
		g_assert_true (lrg_ground_set_snow (ground, LRG_GROUND_SOIL_SNOW, &error));
	g_assert_no_error (error);
	lrg_ground_set_cover_func (ground, cover, bed, NULL);
	return ground;
}

static LrgGroundWeather
sky (gdouble celsius,
     gdouble rain_mm_h,
     gdouble snow_mm_h,
     gdouble sun,
     gdouble wind)
{
	LrgGroundWeather weather;

	lrg_ground_weather_init (&weather);
	weather.temperature = 273.15 + celsius;
	weather.rain = rain_mm_h / 3.6e6;
	weather.snowfall = snow_mm_h / 3.6e6;
	weather.sun = sun;
	weather.wind = wind;
	return weather;
}

/* Hours of weather, a minute at a time, and all that waits for it */
static void
pass (LrgGround        *ground,
      LrgGroundWeather  weather,
      gdouble           hours)
{
	guint i;

	for (i = 0; i < (guint) (hours * 60.0 + 0.5); i++)
	{
		(void) lrg_ground_weather_step (ground, &weather, 60.0);
		while (lrg_ground_weather_step (ground, &weather, 0.0))
			;
	}
	g_assert_true (lrg_ground_balances (ground));
	g_assert_true (lrg_ground_water_balances (ground));
}

static GBytes *
state_of (LrgGround *ground)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (ground), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (LrgGround  *ground,
      GBytes     *bytes,
      GError    **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (ground), buffer, error);
}

static void
tire (gdouble   deflection,
      gdouble  *load_out,
      gdouble  *length,
      gdouble  *width,
      gpointer  user_data)
{
	*load_out = 200e3 * deflection;
	*width = 0.2;
	*length = *load_out / (220e3 * *width);
}

/* How a wheel stands under a load, pressed once.  Returns m that it is in. */
static gdouble
stand (LrgGround        *ground,
       gdouble           x,
       gdouble           z,
       gdouble           load_n,
       LrgGroundFooting *out)
{
	const gdouble    top = lrg_ground_get_height (ground, x, z);
	LrgGroundWheel   wheel = { { 0.0, 0.0, 0.0 }, { 1.0, 0.0 }, 0.33, 0.008, 0.0 };
	LrgGroundFooting is;
	gdouble          low = -1.0;
	gdouble          high = 1.0;
	guint            i;

	wheel.hub[0] = x;
	wheel.hub[2] = z;
	for (i = 0; i < 40u; i++)
	{
		wheel.hub[1] = top + 0.5 * (low + high);
		if (lrg_ground_feel_wheel (ground, &wheel, tire, NULL, &is) && is.load > load_n)
			low = 0.5 * (low + high);
		else
			high = 0.5 * (low + high);
	}
	wheel.hub[1] = top + low;
	g_assert_true (lrg_ground_feel_wheel (ground, &wheel, tire, NULL, &is));
	if (out != NULL)
		*out = is;
	return is.sunk;
}

/* ==== numbers ==== */

static void
test_values (void)
{
	Bed                  bed = { 1, { LRG_GROUND_SOIL_LOAM }, { 0.5 }, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &bed, FALSE);
	LrgGroundWeather     weather;
	LrgGroundWetting     wetting;
	LrgSurroundings      surroundings;
	gdouble             *numbers[13];
	guint                i;
	guint                k;

	/* a sky */
	lrg_ground_weather_init (&weather);
	g_assert_true (lrg_ground_weather_check (&weather, NULL));
	numbers[0] = &weather.temperature; numbers[1] = &weather.humidity; numbers[2] = &weather.rain;
	numbers[3] = &weather.snowfall; numbers[4] = &weather.sun; numbers[5] = &weather.wind;
	for (i = 0; i < 6u; i++)
		for (k = 0; k < 3u; k++)
		{
			const gdouble     bad[3] = { -1.0, NAN, 1e6 };
			const gdouble     was = *numbers[i];
			g_autoptr(GError) error = NULL;

			*numbers[i] = bad[k];
			g_assert_false (lrg_ground_weather_check (&weather, &error));
			g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE);
			/* and does nothing */
			g_assert_false (lrg_ground_weather_step (ground, &weather, 1.0));
			g_assert_false (lrg_ground_has_weather (ground));
			*numbers[i] = was;
		}
	g_assert_false (lrg_ground_weather_step (ground, &weather, NAN));
	g_assert_false (lrg_ground_weather_step (ground, &weather, -1.0));
	g_assert_false (lrg_ground_has_weather (ground));

	/* from a climate: rain, sleet, snow */
	lrg_surroundings_init (&surroundings);
	surroundings.rain = 1e-6;
	surroundings.sun = 100.0;
	for (i = 0; i < 3u; i++)
	{
		surroundings.temperature = 272.15 + 2.0 * i;
		lrg_ground_weather_init_from_surroundings (&weather, &surroundings, 4.0);
		g_assert_cmpfloat_with_epsilon (weather.rain, 0.5e-6 * i, 1e-12);
		g_assert_cmpfloat_with_epsilon (weather.rain + weather.snowfall, 1e-6, 1e-12);
		g_assert_cmpfloat (weather.wind, ==, 4.0);
		g_assert_cmpfloat (weather.sun, ==, 100.0);
		g_assert_true (lrg_ground_weather_check (&weather, NULL));
	}

	/* wettings */
	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		lrg_ground_wetting_init (&wetting, i);
		g_assert_true (lrg_ground_wetting_check (&wetting, NULL));
	}
	lrg_ground_wetting_init (&wetting, LRG_GROUND_SOIL_LOAM);
	numbers[0] = &wetting.natural; numbers[1] = &wetting.least; numbers[2] = &wetting.keeps; numbers[3] = &wetting.pores;
	numbers[4] = &wetting.soaks; numbers[5] = &wetting.drains; numbers[6] = &wetting.heaves; numbers[7] = &wetting.dry.k_phi;
	numbers[8] = &wetting.wet.n; numbers[9] = &wetting.sucks;
	for (i = 0; i < 10u; i++)
		for (k = 0; k < 2u; k++)
		{
			const gdouble     bad[2] = { -1.0, NAN };
			const gdouble     was = *numbers[i];
			g_autoptr(GError) error = NULL;

			*numbers[i] = bad[k];
			g_assert_false (lrg_ground_set_wetting (ground, LRG_GROUND_SOIL_LOAM, &wetting, &error));
			g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE);
			*numbers[i] = was;
		}
	/* no such soil */
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(GError) other = NULL;

		g_assert_false (lrg_ground_set_wetting (ground, 6, &wetting, &error));
		g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE);
		g_assert_false (lrg_ground_set_snow (ground, 6, &other));
		g_assert_error (other, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE);
	}
	g_assert_true (lrg_ground_set_snow (ground, G_MAXUINT, NULL));
	g_assert_true (lrg_ground_set_wetting (ground, LRG_GROUND_SOIL_LOAM, &wetting, NULL));
	g_assert_true (lrg_ground_set_wetting (ground, LRG_GROUND_SOIL_LOAM, NULL, NULL));
	/* too late */
	lrg_ground_weather_init (&weather);
	(void) lrg_ground_weather_step (ground, &weather, 1.0);
	g_assert_true (lrg_ground_has_weather (ground));
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(GError) other = NULL;

		g_assert_false (lrg_ground_set_wetting (ground, LRG_GROUND_SOIL_LOAM, &wetting, &error));
		g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE);
		g_assert_false (lrg_ground_set_snow (ground, 0, &other));
		g_assert_error (other, LRG_GROUND_ERROR, LRG_GROUND_ERROR_VALUE);
	}
}

/* ==== off ==== */

static void
work_on (LrgGround *ground)
{
	guint i;

	(void) lrg_ground_dig (ground, 0.0, 0.0, 0.6, -0.3, NULL);
	(void) lrg_ground_pour (ground, 1.5, 0.3, 0.5, LRG_GROUND_SOIL_GRAVEL, 200.0);
	for (i = 0; i < 10u; i++)
		(void) lrg_ground_press (ground, -1.0 + 0.2 * i, 1.0, 0.15, 0.1, 0.1 * i, 6000.0);
	for (i = 0; i < 100u; i++)
		(void) lrg_ground_step (ground, 1.0 / 60.0);
}

static void
test_off (void)
{
	Bed                          bed = { 2, { LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_LOAM }, { 0.3, 0.3 }, 0.1 };
	g_autoptr(LrgGround)         plain = make (0.1, &bed, FALSE);
	g_autoptr(LrgGround)         ready = make (0.1, &bed, TRUE);
	g_autoptr(GBytes)            a = NULL;
	g_autoptr(GBytes)            b = NULL;
	g_autoptr(GBytes)            stopped = NULL;
	g_autoptr(GBytes)            again = NULL;
	g_autoptr(LrgGround)         other = make (0.1, &bed, TRUE);
	LrgGroundWeather             weather = sky (-2.0, 0.0, 20.0, 0.0, 2.0);
	LrgGroundDamp                damp;
	LrgGroundWaterLedger         water;

	work_on (plain);
	work_on (ready);
	a = state_of (plain);
	b = state_of (ready);
	g_assert_true (g_bytes_equal (a, b));
	/* the first number is the version of before */
	g_assert_cmpuint (((const guint8 *) g_bytes_get_data (a, NULL))[0], ==, 1);
	g_assert_cmpuint (lrg_ground_get_work (plain), ==, lrg_ground_get_work (ready));
	g_assert_cmpuint (lrg_ground_get_weather_work (ready), ==, 0);
	g_assert_cmpuint (lrg_ground_get_weather_revision (ready, -1), ==, 0);
	g_assert_cmpuint (lrg_ground_get_weather_revision (ready, 0), ==, 0);
	g_assert_false (lrg_ground_has_weather (ready));
	g_assert_false (lrg_ground_get_damp (ready, 0.0, 0.0, &damp));
	g_assert_cmpfloat (damp.wetness, ==, 0.0);
	g_assert_cmpfloat (lrg_ground_get_water (ready, 0.0, 0.0), ==, 0.0);
	g_assert_false (lrg_ground_get_water_ledger (ready, &water));
	g_assert_true (lrg_ground_water_balances (ready));
	lrg_ground_stop_weather (ready);

	/* on and off again: snow stays where there are tiles, and the state is one without */
	pass (ready, weather, 1.0);
	g_assert_true (lrg_ground_get_damp (ready, 0.0, 0.0, &damp));
	g_assert_cmpfloat (damp.snow, >, 0.1);
	{
		const gdouble high = lrg_ground_get_height (ready, 0.0, 0.0);

		lrg_ground_stop_weather (ready);
		g_assert_cmpfloat (lrg_ground_get_height (ready, 0.0, 0.0), ==, high);
	}
	g_assert_false (lrg_ground_has_weather (ready));
	g_assert_true (lrg_ground_balances (ready));
	g_assert_cmpfloat (lrg_ground_get_height (ready, 500.0, 0.0), ==, lrg_ground_get_height (plain, 500.0, 0.0));
	stopped = state_of (ready);
	g_assert_cmpuint (((const guint8 *) g_bytes_get_data (stopped, NULL))[0], ==, 1);
	/* a state without weather ends the weather of who loads it */
	pass (other, weather, 0.5);
	g_assert_true (load (other, stopped, NULL));
	g_assert_false (lrg_ground_has_weather (other));
	again = state_of (other);
	g_assert_true (g_bytes_equal (stopped, again));
}

/* ==== the books ==== */

static void
test_ledger (void)
{
	Bed                    beds[2] = { { 2, { LRG_GROUND_SOIL_GRAVEL, LRG_GROUND_SOIL_LOAM }, { 0.2, 0.15 }, 0.05 },
	                                   { 3, { LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_MUD, LRG_GROUND_SOIL_SNOW }, { 0.2, 0.3, 0.1 }, 0.0 } };
	guint                  b;

	for (b = 0; b < 2u; b++)
	{
		g_autoptr(LrgGround) ground = make (0.1, &beds[b], TRUE);
		g_autoptr(GRand)     rand = g_rand_new_with_seed (47 + b);
		LrgGroundWaterLedger books;
		guint                i;

		for (i = 0; i < 1000u; i++)
		{
			LrgGroundWeather weather = sky (g_rand_double_range (rand, -15.0, 25.0), 0.0, 0.0, g_rand_double_range (rand, 0.0, 800.0), g_rand_double_range (rand, 0.0, 12.0));
			const gdouble    seconds = i % 3u == 0 ? 1.0 / 60.0 : g_rand_double_range (rand, 0.0, 900.0);
			const gdouble    x = g_rand_double_range (rand, -2.0, 2.0);
			const gdouble    z = g_rand_double_range (rand, -2.0, 2.0);

			weather.humidity = g_rand_double (rand);
			if (g_rand_boolean (rand))
				weather.rain = g_rand_double_range (rand, 0.0, 1e-5);
			if (g_rand_boolean (rand))
				weather.snowfall = g_rand_double_range (rand, 0.0, 5e-6);
			switch (g_rand_int_range (rand, 0, 6))
			{
			case 0: (void) lrg_ground_dig (ground, x, z, 0.4, lrg_ground_get_height (ground, x, z) - 0.1, NULL); break;
			case 1: (void) lrg_ground_pour (ground, x, z, 0.4, (guint) g_rand_int_range (rand, 0, 6), 30.0); break;
			case 2: (void) lrg_ground_press (ground, x, z, 0.15, 0.1, 0.3, g_rand_double_range (rand, 100.0, 2e4)); break;
			case 3: if (i % 50u == 0) lrg_ground_reset (ground, x, z, 0.5, 0.5); break;
			default: break;
			}
			(void) lrg_ground_weather_step (ground, &weather, seconds);
			(void) lrg_ground_step (ground, 1.0 / 60.0);
			if (i % 10u == 0 || i > 990u)
			{
				g_assert_true (lrg_ground_balances (ground));
				g_assert_true (lrg_ground_water_balances (ground));
			}
		}
		g_assert_true (lrg_ground_get_water_ledger (ground, &books));
		g_assert_cmpfloat_with_epsilon (books.natural + books.rained + books.melted,
		                                books.present + books.frozen + books.dried + books.drained + books.ran + books.taken, 1e-6);
		g_assert_cmpfloat (books.rained, >, 0.0);
		g_assert_cmpfloat (books.melted, >, 0.0);
		g_assert_cmpfloat (books.frozen, >, 0.0);
		g_assert_cmpfloat (books.dried, >, 0.0);
		g_assert_cmpfloat (books.drained, >, 0.0);
		g_assert_cmpfloat (books.ran, >, 0.0);
		g_assert_cmpfloat (books.taken, >, 0.0);
		g_test_message ("%u tiles: %.0f natural, %.0f rained, %.0f melted; %.0f present, %.0f dried, %.0f drained, %.0f ran", lrg_ground_get_n_tiles (ground),
		                books.natural, books.rained, books.melted, books.present, books.dried, books.drained, books.ran);
		lrg_ground_clear (ground);
		g_assert_true (lrg_ground_get_water_ledger (ground, &books));
		g_assert_cmpfloat (books.present, ==, 0.0);
		g_assert_true (lrg_ground_water_balances (ground));
		g_assert_true (lrg_ground_balances (ground));
	}
}

/* Rain that comes in short steps is as much as in long ones, to the microgram of a column. */
static void
test_rain_is_all_there (void)
{
	Bed                  bed = { 1, { LRG_GROUND_SOIL_LOAM }, { 0.5 }, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &bed, TRUE);
	LrgGroundWeather     weather = sky (10.0, 3.6, 0.0, 0.0, 0.0);
	LrgGroundWaterLedger books;
	guint                i;

	(void) lrg_ground_press (ground, 1.5, 1.5, 0.1, 0.1, 0.0, 100.0);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 1);
	for (i = 0; i < 60u * 60u; i++)
		(void) lrg_ground_weather_step (ground, &weather, 1.0 / 60.0);
	(void) lrg_ground_weather_step (ground, &weather, 2.0);
	g_assert_true (lrg_ground_get_water_ledger (ground, &books));
	/* 1 mm in 1000 s: 62 s on 1024 columns of 0.01 m2 */
	g_assert_cmpfloat_with_epsilon (books.rained, 0.062 * 10.24, 2e-5);
}

/* ==== mud ==== */

static void
test_rain (void)
{
	const guint soils[3] = { LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_GRAVEL };
	guint       i;

	for (i = 0; i < 3u; i++)
	{
		Bed                  bed = { 1, { soils[i] }, { 0.5 }, 0.0 };
		g_autoptr(LrgGround) ground = make (0.1, &bed, TRUE);
		LrgGroundFooting     is[3];
		LrgGroundDamp        damp[3];
		gdouble              deep[3];

		pass (ground, sky (10.0, 0.0, 0.0, 0.0, 2.0), 0.1);
		deep[0] = stand (ground, 0.0, 0.0, 4000.0, &is[0]);
		g_assert_true (lrg_ground_get_damp (ground, 0.0, 0.0, &damp[0]));
		/* it was not touched: the same rain comes to all of it */
		g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
		pass (ground, sky (10.0, 8.0, 0.0, 0.0, 2.0), 24.0);
		deep[1] = stand (ground, 0.0, 0.0, 4000.0, &is[1]);
		g_assert_true (lrg_ground_get_damp (ground, 0.0, 0.0, &damp[1]));
		pass (ground, sky (25.0, 0.0, 0.0, 300.0, 4.0), 24.0 * 14.0);
		deep[2] = stand (ground, 0.0, 0.0, 4000.0, &is[2]);
		g_assert_true (lrg_ground_get_damp (ground, 0.0, 0.0, &damp[2]));
		g_test_message ("soil %u: %.0f mm at %.2f, after rain %.0f mm at %.2f, after two weeks of sun %.0f mm at %.2f; holds %.2f, %.2f, %.2f", soils[i],
		                1000.0 * deep[0], damp[0].wetness, 1000.0 * deep[1], damp[1].wetness, 1000.0 * deep[2], damp[2].wetness, is[0].shear, is[1].shear, is[2].shear);
		g_assert_cmpfloat (damp[2].wetness, <, damp[0].wetness);
		g_assert_cmpfloat (deep[2], <=, deep[0]);
		if (soils[i] == LRG_GROUND_SOIL_GRAVEL)
			g_assert_cmpfloat (deep[1], <, 1.15 * deep[0]);
		else
		{
			g_assert_cmpfloat (deep[1], >, 1.5 * deep[0]);
			g_assert_cmpfloat (is[1].shear, <, 0.8 * is[0].shear);
		}
	}
}

/* A rut that was pressed when it was dry gives again when it is wet, and is hard when dry. */
static void
test_rut_gets_wet (void)
{
	Bed                  bed = { 1, { LRG_GROUND_SOIL_LOAM }, { 0.5 }, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &bed, TRUE);
	gdouble              first;
	gdouble              second;
	gdouble              third;
	gdouble              fourth;

	pass (ground, sky (10.0, 0.0, 0.0, 0.0, 2.0), 0.1);
	first = lrg_ground_press (ground, 0.0, 0.0, 0.15, 0.15, 0.0, 9000.0);
	second = lrg_ground_press (ground, 0.0, 0.0, 0.15, 0.15, 0.0, 9000.0);
	pass (ground, sky (10.0, 10.0, 0.0, 0.0, 2.0), 12.0);
	third = lrg_ground_press (ground, 0.0, 0.0, 0.15, 0.15, 0.0, 9000.0);
	pass (ground, sky (25.0, 0.0, 0.0, 300.0, 4.0), 24.0 * 21.0);
	fourth = lrg_ground_press (ground, 0.0, 0.0, 0.15, 0.15, 0.0, 9000.0);
	g_test_message ("%.1f mm, again %.2f, wet %.1f more, dry %.2f", 1000.0 * first, 1000.0 * second, 1000.0 * third, 1000.0 * fourth);
	g_assert_cmpfloat (first, >, 0.005);
	g_assert_cmpfloat (second, <, 1e-4);
	g_assert_cmpfloat (third, >, first);
	g_assert_cmpfloat (fourth, <, 1e-3);
}

/* Presses a rut along z that has the depth of @force.  Returns it. */
static gdouble
make_rut (LrgGround *ground,
          gdouble    force)
{
	const gdouble top = lrg_ground_get_height (ground, 0.0, 0.0);
	guint         i;

	for (i = 0; i < 20u; i++)
		(void) lrg_ground_press (ground, 0.0, -1.0 + 0.1 * i, 0.1, 0.1, 0.0, force);
	return top - lrg_ground_get_height (ground, 0.0, 0.0);
}

static void
test_ruts_close (void)
{
	Bed                  mud = { 1, { LRG_GROUND_SOIL_MUD }, { 0.5 }, 0.0 };
	Bed                  loam = { 1, { LRG_GROUND_SOIL_LOAM }, { 0.5 }, 0.0 };
	g_autoptr(LrgGround) soft = make (0.1, &mud, TRUE);
	g_autoptr(LrgGround) firm = make (0.1, &loam, TRUE);
	LrgGroundWeather     dull = sky (10.0, 0.0, 0.0, 0.0, 0.0);
	gdouble              was[2];
	gdouble              after[2];
	gdouble              later;
	guint                i;

	(void) lrg_ground_weather_step (soft, &dull, 1.0);
	(void) lrg_ground_weather_step (firm, &dull, 1.0);
	was[0] = make_rut (soft, 4000.0);
	was[1] = make_rut (firm, 40000.0);
	for (i = 0; i < 600u; i++)
	{
		(void) lrg_ground_weather_step (soft, &dull, 1.0);
		(void) lrg_ground_weather_step (firm, &dull, 1.0);
		/* what lies loose at its rim falls back at once; the rest takes minutes, not seconds */
		if (i == 5u)
			g_assert_cmpfloat (-lrg_ground_get_height (soft, 0.0, 0.0), >, 0.5 * was[0]);
	}
	after[0] = -lrg_ground_get_height (soft, 0.0, 0.0);
	after[1] = -lrg_ground_get_height (firm, 0.0, 0.0);
	for (i = 0; i < 3600u; i++)
		(void) lrg_ground_weather_step (soft, &dull, 1.0);
	later = -lrg_ground_get_height (soft, 0.0, 0.0);
	g_test_message ("mud %.0f mm, %.0f after ten minutes, %.0f after an hour; loam %.0f, %.0f", 1000.0 * was[0], 1000.0 * after[0], 1000.0 * later, 1000.0 * was[1], 1000.0 * after[1]);
	g_assert_cmpfloat (was[0], >, 0.1);
	g_assert_cmpfloat (was[1], >, 0.05);
	g_assert_cmpfloat (after[0], <, 0.6 * was[0]);
	/* it comes to rest at a slope that it holds */
	g_assert_cmpfloat (later, >, 0.01);
	g_assert_cmpfloat (after[0] - later, <, 0.25 * was[0]);
	g_assert_cmpfloat_with_epsilon (after[1], was[1], 1e-6);
	g_assert_true (lrg_ground_balances (soft));
	g_assert_true (lrg_ground_water_balances (soft));
}

/* ==== standing water ==== */

static void
test_puddles (void)
{
	Bed                  bed = { 1, { LRG_GROUND_SOIL_CLAY }, { 0.5 }, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &bed, TRUE);
	LrgGroundWaterLedger books;
	LrgGroundDamp        damp;
	LrgGroundTrack       track = { 0 };
	LrgGroundTrack       dry = { 0 };
	LrgGroundFooting     footing;
	LrgGroundWheel       wheel = { { 1.6, 0.0, 1.6 }, { 1.0, 0.0 }, 0.33, 0.008, 0.0 };
	LrgGroundWeather     dull = sky (10.0, 0.0, 0.0, 0.0, 0.0);
	gdouble              low = 1.0;
	gdouble              high = -1.0;
	gdouble              deep;
	guint                i;

	(void) lrg_ground_dig (ground, 1.6, 1.6, 0.5, -0.2, NULL);
	pass (ground, sky (10.0, 30.0, 0.0, 0.0, 0.0), 3.0);
	for (i = 0; i < 2000u; i++)
		(void) lrg_ground_weather_step (ground, &dull, 0.05);
	deep = lrg_ground_get_water (ground, 1.6, 1.6);
	g_assert_true (lrg_ground_get_damp (ground, 1.6, 1.6, &damp));
	g_assert_cmpfloat (damp.water, ==, deep);
	/* one level all over the hole */
	for (i = 0; i < 5u; i++)
	{
		const gdouble x = 1.4 + 0.1 * i;
		const gdouble y = lrg_ground_get_height (ground, x, 1.6) + lrg_ground_get_water (ground, x, 1.6);

		low = MIN (low, y);
		high = MAX (high, y);
	}
	g_assert_true (lrg_ground_get_water_ledger (ground, &books));
	g_test_message ("%.0f mm in the hole, even to %.2f mm, %.0f kg ran off", 1000.0 * deep, 1000.0 * (high - low), books.ran);
	/* more than fell there: it ran in */
	g_assert_cmpfloat (deep, >, 0.12);
	g_assert_cmpfloat (high - low, <, 0.004);
	g_assert_cmpfloat (books.ran, >, 0.0);
	g_assert_cmpfloat (lrg_ground_get_water (ground, 100.0, 100.0), <, 0.002);

	/* a wheel that goes through it is held back by it */
	(void) stand (ground, 1.6, 1.6, 3000.0, &footing);
	wheel.hub[1] = footing.height + 0.33 - footing.deflection;
	lrg_ground_roll_wheel (ground, &wheel, &footing, 0.0, 0.0, 0.01, &track);
	dry = track;
	wheel.hub[0] += 0.001;
	lrg_ground_roll_wheel (ground, &wheel, &footing, 0.0, 0.0, 0.01, &dry);
	wheel.hub[0] += 0.049;
	lrg_ground_roll_wheel (ground, &wheel, &footing, 0.0, 0.0, 0.01, &track);
	g_test_message ("at 0.1 m/s %.0f N, at 5 m/s %.0f N", dry.drag, track.drag);
	/* half of 1000 kg/m3 times 0.2 m times its depth times 25 */
	g_assert_cmpfloat (track.drag, >, 0.9 * 0.5 * 1000.0 * footing.width * deep * 25.0);
	g_assert_true (lrg_ground_water_balances (ground));
}

/* ==== snow ==== */

static void
test_snow (void)
{
	Bed                  bed = { 1, { LRG_GROUND_SOIL_LOAM }, { 0.5 }, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &bed, TRUE);
	LrgGroundLayer       layers[LRG_GROUND_LAYERS];
	LrgGroundLedger      snow;
	LrgGroundDamp        damp;
	gdouble              fresh;
	gdouble              dense;
	guint                n;
	guint                revision;

	(void) lrg_ground_press (ground, 0.0, 0.0, 0.1, 0.1, 0.0, 10.0);
	/* 20 mm of water in four hours */
	pass (ground, sky (-3.0, 0.0, 5.0, 0.0, 2.0), 4.0);
	g_assert_true (lrg_ground_get_damp (ground, 1.0, 1.0, &damp));
	fresh = damp.snow;
	n = lrg_ground_get_layers (ground, 1.0, 1.0, layers);
	g_assert_cmpuint (n, >=, 2);
	g_assert_cmpuint (layers[n - 1u].soil, ==, LRG_GROUND_SOIL_SNOW);
	dense = 20.0 / fresh;
	g_test_message ("%.0f mm of snow, %.0f kg/m3", 1000.0 * fresh, dense);
	g_assert_cmpfloat (dense, >=, 99.0);
	g_assert_cmpfloat (dense, <, 130.0);
	/* where nothing was touched it is as high */
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 300.0, 300.0), lrg_ground_get_height (ground, 1.0, 1.0), 0.002);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 300.0, 300.0), fresh, 0.002);
	revision = lrg_ground_get_weather_revision (ground, 0);
	g_assert_cmpuint (revision, >, 0);

	/* a wheel presses it */
	g_assert_cmpfloat (stand (ground, 1.0, 1.0, 3000.0, NULL), >, 0.5 * fresh);

	/* it settles */
	pass (ground, sky (-3.0, 0.0, 0.0, 0.0, 2.0), 72.0);
	g_assert_true (lrg_ground_get_damp (ground, 1.0, 1.0, &damp));
	g_test_message ("after three days %.0f mm, %.0f kg/m3", 1000.0 * damp.snow, 20.0 / damp.snow);
	g_assert_cmpfloat (damp.snow, <, 0.85 * fresh);
	g_assert_cmpfloat (damp.snow, >, 0.25 * fresh);
	g_assert_cmpuint (lrg_ground_get_weather_revision (ground, 0), !=, revision);

	/* and melts into the ground: 0.05 mm in an hour for each degree */
	pass (ground, sky (4.0, 0.0, 0.0, 0.0, 2.0), 24.0);
	g_assert_true (lrg_ground_get_ledger (ground, LRG_GROUND_SOIL_SNOW, &snow));
	g_assert_cmpfloat_with_epsilon (snow.taken / (0.01 * 1024.0 * lrg_ground_get_n_tiles (ground)), 4.8, 0.05);
	pass (ground, sky (8.0, 0.0, 0.0, 200.0, 2.0), 48.0);
	g_assert_true (lrg_ground_get_damp (ground, 1.0, 1.0, &damp));
	g_assert_cmpfloat (damp.snow, ==, 0.0);
	g_assert_true (lrg_ground_get_ledger (ground, LRG_GROUND_SOIL_SNOW, &snow));
	g_assert_cmpfloat_with_epsilon (snow.present, 0.0, 1e-9);
	g_assert_cmpfloat (lrg_ground_get_height (ground, 300.0, 300.0), ==, 0.0);
}

/* A column holds four layers.  Snow finds room where two of them are of one soil, and what lies
 * there stays the same weight; where all four are others there is none, and the books say so. */
static void
test_snow_on_four (void)
{
	const guint soils[2][4] = {
		{ LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_MUD },
		{ LRG_GROUND_SOIL_SAND, LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_MUD }
	};
	guint which;

	for (which = 0; which < 2u; which++)
	{
		Bed                  bed = { 4, { 0, 0, 0, 0 }, { 0.2, 0.1, 0.05, 0.05 }, 0.0 };
		g_autoptr(LrgGround) ground = NULL;
		LrgGroundLayer       layers[4];
		gdouble              loam[2] = { 0.0, 0.0 };
		guint                n;
		guint                i;

		for (i = 0; i < 4u; i++)
			bed.soils[i] = soils[which][i];
		ground = make (0.1, &bed, TRUE);
		/* somebody drove here, so it is a column of its own */
		g_assert_cmpfloat (lrg_ground_dig (ground, 1.0, 1.0, 0.15, -0.01, NULL), >, 0.0);
		n = lrg_ground_get_layers (ground, 1.6, 1.6, layers);
		g_assert_cmpuint (n, ==, 4);
		for (i = 0; i < n; i++)
			loam[0] += layers[i].soil == LRG_GROUND_SOIL_LOAM ? layers[i].mass : 0.0;
		pass (ground, sky (-5.0, 0.0, 2.0, 0.0, 2.0), 1.0);
		n = lrg_ground_get_layers (ground, 1.6, 1.6, layers);
		for (i = 0; i < n; i++)
			loam[1] += layers[i].soil == LRG_GROUND_SOIL_LOAM ? layers[i].mass : 0.0;
		g_assert_cmpuint (n, ==, 4);
		g_assert_cmpfloat (fabs (loam[1] - loam[0]), <, 1e-6);
		if (which == 0)
			g_assert_cmpuint (layers[3].soil, ==, LRG_GROUND_SOIL_SNOW);
		else
			g_assert_cmpuint (layers[3].soil, ==, LRG_GROUND_SOIL_MUD);
	}
}

/* Snow that the cover brings melts too, also where nothing touched it. */
static void
test_cover_melts (void)
{
	Bed                  bed = { 2, { LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_SNOW }, { 0.4, 0.3 }, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &bed, TRUE);
	LrgGroundDamp        near_it;
	LrgGroundDamp        far_away;
	guint                i;

	(void) lrg_ground_press (ground, 0.0, 0.0, 0.1, 0.1, 0.0, 10.0);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (ground, 50.0, 0.0), 0.0, 1e-6);
	for (i = 0; i < 6u; i++)
	{
		pass (ground, sky (6.0, 0.0, 0.0, 0.0, 2.0), 24.0);
		(void) lrg_ground_get_damp (ground, 1.0, 1.0, &near_it);
		(void) lrg_ground_get_damp (ground, 50.0, 0.0, &far_away);
		g_test_message ("day %u: %.0f mm, far away %.0f; wet %.2f, %.2f", i + 1u, 1000.0 * near_it.snow, 1000.0 * far_away.snow, near_it.wetness, far_away.wetness);
		g_assert_cmpfloat_with_epsilon (near_it.snow, far_away.snow, 0.03);
	}
	/* 45 kg/m2 at 7.2 in a day */
	pass (ground, sky (6.0, 0.0, 0.0, 0.0, 2.0), 30.0);
	(void) lrg_ground_get_damp (ground, 1.0, 1.0, &near_it);
	(void) lrg_ground_get_damp (ground, 50.0, 0.0, &far_away);
	g_assert_cmpfloat (near_it.snow, ==, 0.0);
	g_assert_cmpfloat (far_away.snow, ==, 0.0);
	g_assert_cmpfloat (near_it.wetness, >, 0.45);
	g_assert_cmpfloat (far_away.wetness, >, 0.45);
}

/* ==== ice ==== */

static void
test_ice (void)
{
	Bed                  bed = { 1, { LRG_GROUND_SOIL_SNOW }, { 0.3 }, 0.0 };
	Bed                  bare = { 0, { 0 }, { 0.0 }, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &bed, TRUE);
	g_autoptr(LrgGround) road = make (0.1, &bare, TRUE);
	LrgGroundWeather     cold = sky (-8.0, 0.0, 0.0, 0.0, 2.0);
	LrgGroundFooting     snow;
	LrgGroundFooting     ice;
	LrgGroundDamp        damp;
	guint                i;

	(void) lrg_ground_weather_step (ground, &cold, 1.0);
	/* a track that is driven on */
	for (i = 0; i < 20u; i++)
		(void) lrg_ground_press (ground, 0.0, -1.0 + 0.1 * i, 0.2, 0.2, 0.0, 30000.0);
	(void) stand (ground, 0.0, 0.0, 3000.0, &snow);
	{
		LrgGroundLayer layers[LRG_GROUND_LAYERS];

		i = lrg_ground_get_layers (ground, 0.0, 0.0, layers);
		g_test_message ("the track: %.0f mm of %.0f kg/m3", 1000.0 * layers[i - 1u].thickness, layers[i - 1u].density);
	}
	g_assert_true (lrg_ground_get_damp (ground, 0.0, 0.0, &damp));
	g_assert_cmpfloat (damp.ice, ==, 0.0);
	/* a mild day with drizzle, and a cold night */
	pass (ground, sky (2.0, 1.0, 0.0, 0.0, 2.0), 6.0);
	pass (ground, sky (-10.0, 0.0, 0.0, 0.0, 3.0), 14.0);
	g_assert_true (lrg_ground_get_damp (ground, 0.0, 0.0, &damp));
	(void) stand (ground, 0.0, 0.0, 3000.0, &ice);
	g_test_message ("%.1f mm of ice: holds %.2f, snow held %.2f; is in %.1f mm", 1000.0 * damp.ice, ice.shear, snow.shear, 1000.0 * ice.sunk);
	g_assert_cmpfloat (damp.ice, >, 0.0005);
	g_assert_cmpfloat (ice.shear, <, 0.16);
	g_assert_cmpfloat (snow.shear, >, 0.25);
	{
		/* the wheel goes through the crumbs that lie on it, and no further */
		LrgGroundLayer layers[LRG_GROUND_LAYERS];
		const guint    n = lrg_ground_get_layers (ground, 0.0, 0.0, layers);

		g_assert_cmpfloat (ice.sunk, <, (layers[n - 1u].density < 350.0 ? layers[n - 1u].thickness : 0.0) + 0.002);
	}
	g_assert_cmpuint (ice.soil, ==, LRG_GROUND_SOIL_SNOW);
	/* loose snow beside it is no ice */
	(void) stand (ground, 3.0, 0.0, 3000.0, &ice);

	/* freezing rain on the firm floor, which has no soil at all */
	pass (road, sky (-4.0, 1.0, 0.0, 0.0, 3.0), 3.0);
	(void) stand (road, 5.0, 5.0, 3000.0, &ice);
	g_assert_cmpfloat (ice.shear, <, 0.16);
	g_assert_cmpfloat (ice.shear, >, 0.0);
	g_assert_true (lrg_ground_get_damp (road, 5.0, 5.0, &damp));
	g_assert_cmpfloat (damp.ice, >, 0.0005);
	/* and it is gone when it is warm */
	pass (road, sky (8.0, 0.0, 0.0, 0.0, 3.0), 24.0);
	(void) stand (road, 5.0, 5.0, 3000.0, &ice);
	g_assert_cmpuint (ice.soil, ==, G_MAXUINT);
}

/* ==== frost ==== */

static void
test_frost (void)
{
	Bed                  bed = { 1, { LRG_GROUND_SOIL_MUD }, { 0.5 }, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &bed, TRUE);
	LrgGroundEdge        edge = { { 0.0, -0.1, 0.0 }, { 1.0, 0.0 }, 0.0, 1.0, 0.5, 0.5 * G_PI };
	LrgGroundHold        hold[2];
	LrgGroundDamp        damp;
	gdouble              wet;
	gdouble              hard;
	gdouble              thawed;
	gdouble              expect;

	(void) lrg_ground_get_height (ground, 0.0, 0.0);
	pass (ground, sky (5.0, 0.0, 0.0, 0.0, 2.0), 0.1);
	g_assert_true (lrg_ground_feel_edge (ground, &edge, &hold[0]));
	/* the wheel of a truck, 2.2 t */
	wet = stand (ground, 0.0, 0.0, 22000.0, NULL);
	pass (ground, sky (-12.0, 0.0, 0.0, 0.0, 2.0), 24.0 * 5.0);
	g_assert_true (lrg_ground_get_damp (ground, 0.0, 0.0, &damp));
	hard = stand (ground, 0.0, 0.0, 22000.0, NULL);
	g_assert_true (lrg_ground_feel_edge (ground, &edge, &hold[1]));
	/* Stefan by hand, through the air as well: h h / (2 k) + h R = T t / L */
	expect = 12.0 * 5.0 * 86400.0 / (0.43 * 3.34e8 + 5e6);
	expect = 2.2 * (sqrt (1.0 / 13.3 / 13.3 + 2.0 * expect / 2.2) - 1.0 / 13.3);
	g_test_message ("frost %.0f mm (%.0f by Stefan); in %.0f mm, frozen %.1f; a blade takes %.0f kN and %.0f kN", 1000.0 * damp.frost, 1000.0 * expect, 1000.0 * wet, 1000.0 * hard,
	                hold[0].back / 1000.0, hold[1].back / 1000.0);
	/* the mud has drained and dried a little on the first day */
	g_assert_cmpfloat_with_epsilon (damp.frost, expect, 0.03 * expect);
	g_assert_cmpfloat (damp.frozen, >, 0.99);
	g_assert_cmpfloat (wet, >, 0.15);
	g_assert_cmpfloat (hard, <, 0.01);
	g_assert_cmpfloat (hold[1].back, >, 5.0 * hold[0].back);
	/* thaws from above: soft again, over a plate that still bears */
	pass (ground, sky (8.0, 0.0, 0.0, 100.0, 3.0), 18.0);
	g_assert_true (lrg_ground_get_damp (ground, 0.0, 0.0, &damp));
	thawed = stand (ground, 0.0, 0.0, 22000.0, NULL);
	g_test_message ("%.0f mm have thawed of %.0f: in %.0f mm", 1000.0 * damp.thawed, 1000.0 * damp.frost, 1000.0 * thawed);
	g_assert_cmpfloat (damp.thawed, >, 0.02);
	g_assert_cmpfloat (damp.thawed, <, damp.frost);
	g_assert_cmpfloat (damp.frozen, <, 0.01);
	g_assert_cmpfloat (thawed, >, hard + 0.01);
	pass (ground, sky (12.0, 0.0, 0.0, 200.0, 3.0), 24.0 * 7.0);
	g_assert_true (lrg_ground_get_damp (ground, 0.0, 0.0, &damp));
	g_assert_cmpfloat (damp.frost, ==, 0.0);
	g_assert_cmpfloat (damp.thawed, ==, 0.0);
}

/* Loam that has thawed above frost is mud, though no rain fell; sand is not. */
static void
test_thaw_is_mud (void)
{
	const guint soils[2] = { LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_SAND };
	gdouble     more[2];
	gdouble     holds[2];
	guint       i;

	for (i = 0; i < 2u; i++)
	{
		Bed                  bed = { 1, { soils[i] }, { 0.5 }, 0.0 };
		g_autoptr(LrgGround) ground = make (0.1, &bed, TRUE);
		LrgGroundFooting     was;
		LrgGroundFooting     is;

		pass (ground, sky (5.0, 0.0, 0.0, 0.0, 2.0), 0.1);
		(void) stand (ground, 0.0, 0.0, 4000.0, &was);
		pass (ground, sky (-10.0, 0.0, 0.0, 0.0, 2.0), 24.0 * 6.0);
		pass (ground, sky (6.0, 0.0, 0.0, 0.0, 2.0), 30.0);
		(void) stand (ground, 0.0, 0.0, 4000.0, &is);
		more[i] = is.sunk / was.sunk;
		holds[i] = is.shear / was.shear;
		g_test_message ("soil %u: %.0f mm before, %.0f mm in the thaw; holds %.2f, %.2f", soils[i], 1000.0 * was.sunk, 1000.0 * is.sunk, was.shear, is.shear);
	}
	g_assert_cmpfloat (more[0], >, 1.1);
	g_assert_cmpfloat (holds[0], <, 0.7);
	g_assert_cmpfloat (more[1], <, 1.1);
	g_assert_cmpfloat (holds[1], >, 0.95);
}

/* ==== state ==== */

/* Weather, wheels and digging, the same for the same number */
static void
live (LrgGround *ground,
      guint      from,
      guint      to)
{
	guint i;

	for (i = from; i < to; i++)
	{
		g_autoptr(GRand) rand = g_rand_new_with_seed (1000u + i);
		const gdouble    x = g_rand_double_range (rand, -3.0, 3.0);
		const gdouble    z = g_rand_double_range (rand, -3.0, 3.0);
		LrgGroundWeather weather = sky (10.0 * lrg_easing_interpolate (LRG_EASING_LINEAR, 0.0f, 1.0f, (i % 40u) / 20.0f) - 8.0, i % 7u == 0 ? 20.0 : 0.0, i % 5u == 0 ? 8.0 : 0.0, 100.0, 3.0);

		if (i % 4u == 0)
			(void) lrg_ground_press (ground, x, z, 0.15, 0.1, 0.0, 8000.0);
		if (i % 9u == 0)
			(void) lrg_ground_dig (ground, x, z, 0.4, lrg_ground_get_height (ground, x, z) - 0.15, NULL);
		(void) lrg_ground_weather_step (ground, &weather, i % 3u == 0 ? 0.3 : 300.0);
		(void) lrg_ground_step (ground, 1.0 / 60.0);
	}
}

static void
test_state (void)
{
	Bed                  bed = { 2, { LRG_GROUND_SOIL_MUD, LRG_GROUND_SOIL_SNOW }, { 0.4, 0.05 }, 0.02 };
	g_autoptr(LrgGround) one = make (0.1, &bed, TRUE);
	g_autoptr(LrgGround) two = make (0.1, &bed, TRUE);
	g_autoptr(LrgGround) dry = make (0.1, &bed, FALSE);
	g_autoptr(GBytes)    middle = NULL;
	g_autoptr(GBytes)    again = NULL;
	g_autoptr(GBytes)    a = NULL;
	g_autoptr(GBytes)    b = NULL;
	g_autoptr(GError)    error = NULL;

	live (one, 0, 120);
	middle = state_of (one);
	g_assert_true (load (two, middle, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_ground_has_weather (two));
	again = state_of (two);
	g_assert_true (g_bytes_equal (middle, again));
	g_assert_true (lrg_ground_balances (two));
	g_assert_true (lrg_ground_water_balances (two));
	/* and both go on the same way, to the bit */
	live (one, 120, 300);
	live (two, 120, 300);
	a = state_of (one);
	b = state_of (two);
	g_assert_true (g_bytes_equal (a, b));
	g_test_message ("%u tiles, %" G_GSIZE_FORMAT " bytes", lrg_ground_get_n_tiles (one), g_bytes_get_size (a));
	/* ground that knows nothing of water does not take it */
	g_assert_false (load (dry, a, &error));
	g_assert_error (error, LRG_GROUND_ERROR, LRG_GROUND_ERROR_STATE);
	g_assert_false (lrg_ground_has_weather (dry));
}

static void
test_damaged (void)
{
	Bed                  bed = { 1, { LRG_GROUND_SOIL_MUD }, { 0.4 }, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &bed, TRUE);
	g_autoptr(LrgGround) other = make (0.1, &bed, TRUE);
	g_autoptr(GRand)     rand = g_rand_new_with_seed (5);
	g_autoptr(GBytes)    good = NULL;
	g_autoptr(GBytes)    before = NULL;
	const guint8        *data;
	gsize                size;
	guint                refused = 0;
	guint                i;

	live (ground, 0, 30);
	good = state_of (ground);
	live (other, 50, 60);
	before = state_of (other);
	data = g_bytes_get_data (good, &size);
	for (i = 0; i < 400u; i++)
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		gsize              length = size;
		g_autoptr(GBytes)  bytes = NULL;
		g_autoptr(GBytes)  after = NULL;
		g_autoptr(GError)  error = NULL;

		if (i % 4u == 0)
			length = (gsize) g_rand_double_range (rand, 0.0, (gdouble) size);
		else
			/* most of them where the head is */
			bad[(gsize) g_rand_double_range (rand, 0.0, i % 4u == 1u ? (gdouble) size : 1500.0)] ^= (guint8) (1u << g_rand_int_range (rand, 0, 8));
		bytes = g_bytes_new (bad, length);
		if (load (other, bytes, &error))
		{
			/* a number that may be: then the books are right */
			g_assert_true (lrg_ground_balances (other));
			g_assert_true (lrg_ground_water_balances (other));
			live (other, 0, 3);
			g_assert_true (load (other, before, NULL));
			continue;
		}
		g_assert_nonnull (error);
		refused++;
		after = state_of (other);
		g_assert_true (g_bytes_equal (before, after));
	}
	g_test_message ("%u of 400 refused", refused);
	g_assert_cmpuint (refused, >, 200);
}

/* ==== work ==== */

static void
test_caps (void)
{
	Bed                  bed = { 1, { LRG_GROUND_SOIL_LOAM }, { 0.4 }, 0.0 };
	g_autoptr(LrgGround) ground = make (0.1, &bed, TRUE);
	LrgGroundWeather     rain = sky (10.0, 20.0, 0.0, 0.0, 2.0);
	guint64              was;
	guint                i;
	guint                waits = 0;

	/* a field that nothing touched: 34 columns in a second at most */
	for (i = 0; i < 600u; i++)
		(void) lrg_ground_weather_step (ground, &rain, 1.0 / 60.0);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 0);
	g_assert_cmpuint (lrg_ground_get_weather_work (ground), <=, 34u * 10u);
	g_assert_cmpuint (lrg_ground_get_weather_work (ground), >, 0);

	for (i = 0; i < 100u; i++)
		(void) lrg_ground_press (ground, 3.2 * (i % 10u) + 1.6, 3.2 * (i / 10u) + 1.6, 0.1, 0.1, 0.0, 9000.0);
	g_assert_cmpuint (lrg_ground_get_n_tiles (ground), ==, 100);
	for (i = 0; i < 300u; i++)
	{
		was = lrg_ground_get_weather_work (ground);
		waits += lrg_ground_weather_step (ground, &rain, i % 2u == 0 ? 1.0 / 60.0 : 3600.0) ? 1u : 0u;
		/* four tiles with their mud, a field, and what runs */
		g_assert_cmpuint (lrg_ground_get_weather_work (ground) - was, <, 4u * 1024u * 8u * 2u + 8u * 34u + 4096u + 1024u);
	}
	g_assert_cmpuint (waits, >, 0);
	/* what waited loses nothing */
	while (lrg_ground_weather_step (ground, &rain, 0.0))
		;
	g_assert_true (lrg_ground_water_balances (ground));
	{
		LrgGroundWaterLedger books;

		g_assert_true (lrg_ground_get_water_ledger (ground, &books));
		/* 150 hours at 20 mm */
		g_assert_cmpfloat_with_epsilon (books.rained / (100.0 * 10.24), 3000.0, 1.0);
	}
	/* at rest nothing changes for who draws */
	{
		g_autoptr(LrgGround) still = make (0.1, &bed, TRUE);
		LrgGroundWeather     dull = sky (1.0, 0.0, 0.0, 0.0, 0.0);
		guint                revisions[2];

		dull.humidity = 1.0;
		(void) lrg_ground_press (still, 1.6, 1.6, 0.1, 0.1, 0.0, 9000.0);
		(void) lrg_ground_weather_step (still, &dull, 1.0);
		revisions[0] = lrg_ground_get_weather_revision (still, 0);
		revisions[1] = lrg_ground_get_weather_revision (still, -1);
		for (i = 0; i < 1000u; i++)
			(void) lrg_ground_weather_step (still, &dull, 0.1);
		g_assert_cmpuint (lrg_ground_get_weather_revision (still, 0), ==, revisions[0]);
		g_assert_cmpuint (lrg_ground_get_weather_revision (still, -1), ==, revisions[1]);
	}
	g_assert_cmpuint (lrg_ground_get_weather_revision (ground, 100), ==, 0);
	g_assert_cmpuint (lrg_ground_get_weather_revision (ground, -2), ==, 0);
	g_assert_cmpuint (lrg_ground_get_weather_revision (ground, -1), >, 0);
}

/* Spread over many calls: the same comes of it, no call is long, and a state in the middle of
 * a turn goes on as if there had been none */
static void
test_budget (void)
{
	Bed                  bed = { 1, { LRG_GROUND_SOIL_LOAM }, { 0.4 }, 0.0 };
	g_autoptr(LrgGround) whole = make (0.1, &bed, TRUE);
	g_autoptr(LrgGround) spread = make (0.1, &bed, TRUE);
	g_autoptr(LrgGround) other = make (0.1, &bed, TRUE);
	LrgGroundWeather     rain = sky (4.0, 12.0, 0.0, 0.0, 2.0);
	LrgGroundWeather     snow = sky (-6.0, 0.0, 8.0, 0.0, 4.0);
	LrgGroundWaterLedger one, two;
	guint                i, k;
	guint                between = 0;

	g_assert_cmpuint (lrg_ground_get_weather_budget (spread), ==, 0);
	lrg_ground_set_weather_budget (spread, 100);
	lrg_ground_set_weather_budget (other, 100);
	g_assert_cmpuint (lrg_ground_get_weather_budget (spread), ==, 100);
	for (i = 0; i < 60u; i++)
	{
		(void) lrg_ground_press (whole, 0.1 * i, 1.0, 0.1, 0.1, 0.0, 60e3);
		(void) lrg_ground_press (spread, 0.1 * i, 1.0, 0.1, 0.1, 0.0, 60e3);
	}
	for (i = 0; i < 4000u; i++)
	{
		const LrgGroundWeather *now = i < 2000u ? &rain : &snow;
		const guint64           was = lrg_ground_get_weather_work (spread);

		(void) lrg_ground_weather_step (whole, now, 2.0);
		(void) lrg_ground_weather_step (spread, now, 2.0);
		(void) lrg_ground_step (whole, 1.0 / 60.0);
		(void) lrg_ground_step (spread, 1.0 / 60.0);
		/* the rest of a row, the field, and a tile of mud and one of water at the most */
		g_assert_cmpuint (lrg_ground_get_weather_work (spread) - was, <, 100u + 32u * 8u + 8u * 34u + 2u * 1024u);
		if (i % 401u == 17u)
		{
			g_autoptr(GBytes) bytes = state_of (spread);
			g_autoptr(GBytes) back = NULL;

			g_assert_true (load (other, bytes, NULL));
			back = state_of (other);
			g_assert_true (g_bytes_equal (bytes, back));
			for (k = 0; k < 7u; k++)
			{
				(void) lrg_ground_weather_step (spread, now, 2.0);
				(void) lrg_ground_weather_step (other, now, 2.0);
				(void) lrg_ground_step (spread, 1.0 / 60.0);
				(void) lrg_ground_step (other, 1.0 / 60.0);
				(void) lrg_ground_weather_step (whole, now, 2.0);
				(void) lrg_ground_step (whole, 1.0 / 60.0);
			}
			g_clear_pointer (&bytes, g_bytes_unref);
			g_clear_pointer (&back, g_bytes_unref);
			bytes = state_of (spread);
			back = state_of (other);
			g_assert_true (g_bytes_equal (bytes, back));
			between++;
		}
		if (i % 500u == 0)
		{
			g_assert_true (lrg_ground_balances (spread));
			g_assert_true (lrg_ground_water_balances (spread));
		}
	}
	g_assert_cmpuint (between, >, 5);
	while (lrg_ground_weather_step (whole, &snow, 0.0))
		;
	while (lrg_ground_weather_step (spread, &snow, 0.0))
		;
	g_assert_true (lrg_ground_get_water_ledger (whole, &one));
	g_assert_true (lrg_ground_get_water_ledger (spread, &two));
	g_test_message ("rained %.0f and %.0f kg; %.3f and %.3f m high beside the rut", one.rained, two.rained,
	                lrg_ground_get_height (whole, 2.0, 2.5), lrg_ground_get_height (spread, 2.0, 2.5));
	g_assert_cmpfloat_with_epsilon (one.rained, two.rained, 0.02 * one.rained);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (whole, 2.0, 2.5), lrg_ground_get_height (spread, 2.0, 2.5), 0.01);
	g_assert_cmpfloat_with_epsilon (lrg_ground_get_height (whole, 2.0, 1.0), lrg_ground_get_height (spread, 2.0, 1.0), 0.02);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ground-weather/values", test_values);
	g_test_add_func ("/ground-weather/off", test_off);
	g_test_add_func ("/ground-weather/ledger", test_ledger);
	g_test_add_func ("/ground-weather/rain-is-all-there", test_rain_is_all_there);
	g_test_add_func ("/ground-weather/rain", test_rain);
	g_test_add_func ("/ground-weather/rut-gets-wet", test_rut_gets_wet);
	g_test_add_func ("/ground-weather/ruts-close", test_ruts_close);
	g_test_add_func ("/ground-weather/puddles", test_puddles);
	g_test_add_func ("/ground-weather/snow", test_snow);
	g_test_add_func ("/ground-weather/snow-on-four-layers", test_snow_on_four);
	g_test_add_func ("/ground-weather/cover-melts", test_cover_melts);
	g_test_add_func ("/ground-weather/ice", test_ice);
	g_test_add_func ("/ground-weather/frost", test_frost);
	g_test_add_func ("/ground-weather/thaw-is-mud", test_thaw_is_mud);
	g_test_add_func ("/ground-weather/state", test_state);
	g_test_add_func ("/ground-weather/damaged", test_damaged);
	g_test_add_func ("/ground-weather/caps", test_caps);
	g_test_add_func ("/ground-weather/budget", test_budget);
	return g_test_run ();
}
