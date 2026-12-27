/* test-outdoors.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <math.h>

#include "lrg-physics-check.h"

#define ICE 273.15

/* A wall along z at x = 0, @height tall, and perhaps a hut of 6 by 6 m around x = 100 with a
 * door to the east. */
typedef struct
{
	gdouble  height;
	gboolean hut;
	gboolean door;
	guint    asked;
	gboolean freed;
} Land;

static gdouble
look (const gdouble *from,
      const gdouble *way,
      gdouble        far,
      gpointer       user_data)
{
	Land   *land = user_data;
	gdouble least = far;
	guint   k;

	land->asked++;
	g_assert_cmpfloat_with_epsilon (way[0] * way[0] + way[1] * way[1] + way[2] * way[2], 1.0, 1e-9);
	if (from[1] < land->height && fabs (way[0]) > 1e-9 && -from[0] / way[0] > 0.0)
		least = MIN (least, -from[0] / way[0]);
	if (land->hut && fabs (from[0] - 100.0) < 3.0 && fabs (from[2]) < 3.0 && from[1] < 3.0)
	{
		if (way[1] > 0.5)
			least = MIN (least, 3.0 - from[1]);
		for (k = 0; k < 3; k += 2)
		{
			const gdouble at = from[k] - (k == 0 ? 100.0 : 0.0);

			if (fabs (way[k]) < 1e-9 || (k == 0 && way[0] > 0.9 && land->door))
				continue;
			least = MIN (least, ((way[k] > 0.0 ? 3.0 : -3.0) - at) / way[k]);
		}
	}
	return least;
}

static void
freed (gpointer user_data)
{
	((Land *) user_data)->freed = TRUE;
}

/* Hours and seasons are those of the climate, without its thaws. */
static void
test_climate (void)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(LrgOutdoors)   out = lrg_outdoors_new (clock);
	const gdouble            here[3] = { 0.0, 0.0, 0.0 };
	const gchar *const      *names = lrg_climate_list_names ();
	guint                    n;
	guint                    i;

	g_assert_true (lrg_outdoors_get_clock (out) == clock);
	g_assert_null (lrg_outdoors_get_weather (out));
	for (n = 0; names[n] != NULL; n++)
	{
		g_autoptr(LrgClimate) climate = lrg_climate_new (names[n]);

		lrg_outdoors_set_climate (out, climate);
		g_assert_true (lrg_outdoors_get_climate (out) == climate);
		for (i = 0; i < 365; i += 7)
		{
			const gdouble   hours = (gdouble) (i % 24);
			LrgSurroundings want;
			LrgConditions   is;

			g_assert_true (lrg_world_clock_set_date (clock, 1, 1, 1, 0.0));
			lrg_world_clock_skip (clock, (i * 24.0 + hours) * 3600.0);
			lrg_outdoors_sample (out, here, 1.0, &is);
			lrg_climate_sample (climate, (i * 24.0 + hours) * 3600.0, &want);
			/* the climate's year is a quarter of a day longer */
			g_assert_cmpfloat_with_epsilon (is.temperature, want.temperature, 0.05);
			g_assert_cmpfloat_with_epsilon (is.humidity, want.humidity, 1e-6);
			g_assert_cmpfloat_with_epsilon (is.sun, want.sun, 0.01 * want.sun + 1e-6);
			g_assert_cmpfloat (is.rain, ==, 0.0);
			g_assert_cmpfloat (is.clouds, ==, 0.0);
		}
	}
	lrg_outdoors_set_climate (out, NULL);
	g_assert_nonnull (lrg_outdoors_get_climate (out));
}

static void
test_wind (void)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(LrgOutdoors)   out = lrg_outdoors_new (clock);
	Land                     land = { 4.0, FALSE, FALSE, 0, FALSE };
	gdouble                  at[3] = { 0.0, 1.5, 0.0 };
	gdouble                  open;
	gdouble                  x, z;
	LrgConditions            is;

	lrg_outdoors_set_wind (out, 10.0, 0.0);
	lrg_outdoors_get_wind (out, &x, &z);
	g_assert_cmpfloat (x, ==, 10.0);
	g_assert_cmpfloat (z, ==, 0.0);
	at[1] = 10.0;
	lrg_outdoors_sample (out, at, 10.0, &is);
	g_assert_cmpfloat_with_epsilon (is.wind[0], 10.0, 1e-9);
	at[1] = 2.0;
	lrg_outdoors_sample (out, at, 2.0, &is);
	physics_check ("life", "wind 2 m over a field, of 10 m/s at 10 m", "the logarithmic wind profile, 3 cm rough (European Wind Atlas, class 1)", "m/s",
	               7.23, is.wind[0], 0.05);
	open = is.wind[0];

	lrg_outdoors_set_look (out, look, &land, freed);
	/* before the wall, just behind it, and far behind */
	at[0] = -10.0;
	lrg_outdoors_sample (out, at, 2.0, &is);
	g_assert_cmpfloat (is.wind[0], ==, open);
	at[0] = 10.0;
	lrg_outdoors_sample (out, at, 2.0, &is);
	physics_check ("life", "wind behind a dense windbreak, at 2.5 times its height", "Heisler and DeWalle 1988: 30 to 40 % is left", "%", 35.0,
	               100.0 * is.wind[0] / open, 5.0);
	at[0] = 40.0;
	lrg_outdoors_sample (out, at, 2.0, &is);
	g_assert_cmpfloat (is.wind[0], >, 0.5 * open);
	g_assert_cmpfloat (is.wind[0], <, 0.95 * open);
	at[0] = 100.0;
	lrg_outdoors_sample (out, at, 2.0, &is);
	g_assert_cmpfloat (is.wind[0], ==, open);
	/* the wind turns, and with it the lee */
	at[0] = 10.0;
	lrg_outdoors_set_wind (out, -10.0, 0.0);
	lrg_outdoors_sample (out, at, 2.0, &is);
	g_assert_cmpfloat (is.wind[0], ==, -open);
	lrg_outdoors_set_look (out, NULL, NULL, NULL);
	g_assert_true (land.freed);
}

static void
test_hut (void)
{
	g_autoptr(LrgWorldClock)   clock = lrg_world_clock_new ();
	g_autoptr(LrgOutdoors)     out = lrg_outdoors_new (clock);
	g_autoptr(LrgWeatherField) weather = lrg_weather_field_new (4, 4, 1);
	Land                       land = { 0.0, TRUE, TRUE, 0, FALSE };
	const gdouble              inside[3] = { 100.0, 1.0, 0.0 };
	const gdouble              outside[3] = { 120.0, 1.0, 0.0 };
	LrgConditions              in, is;
	guint                      x, y;

	for (x = 0; x < 4; x++)
		for (y = 0; y < 4; y++)
			lrg_weather_field_set_cell (weather, x, y, 1.0f, 1.0f);
	lrg_outdoors_set_weather (out, weather, -100.0, -100.0, 100.0);
	g_assert_true (lrg_outdoors_get_weather (out) == weather);
	lrg_outdoors_set_look (out, look, &land, NULL);
	lrg_outdoors_set_wind (out, 5.0, 0.0);
	/* a noon in July */
	g_assert_true (lrg_world_clock_set_date (clock, 1, 7, 15, 13.0));
	lrg_outdoors_sample (out, outside, 1.0, &is);
	lrg_outdoors_sample (out, inside, 1.0, &in);
	g_assert_cmpfloat (is.clouds, ==, 1.0);
	g_assert_cmpfloat_with_epsilon (is.rain, 0.05 / 3600.0, 1e-9);
	g_assert_cmpfloat (is.cover, ==, 0.0);
	g_assert_cmpfloat (in.cover, ==, 1.0);
	g_assert_cmpfloat (in.indoors, ==, 1.0);
	g_assert_cmpfloat (in.rain, ==, 0.0);
	g_assert_cmpfloat (in.wind[0], <, 0.05 * is.wind[0]);
	g_assert_cmpfloat (in.sun, <, 0.05 * is.sun);
	g_assert_cmpfloat (in.temperature, <, is.temperature);
	g_assert_cmpuint (land.asked, <=, 24);
	/* half the storm is a quarter of the rain; none of it clears the sky */
	lrg_outdoors_set_heaviest_rain (out, 1e-5);
	g_assert_cmpfloat (lrg_outdoors_get_heaviest_rain (out), ==, 1e-5);
	for (x = 0; x < 4; x++)
		for (y = 0; y < 4; y++)
			lrg_weather_field_set_cell (weather, x, y, 0.0f, 0.5f);
	lrg_outdoors_sample (out, outside, 1.0, &is);
	g_assert_cmpfloat_with_epsilon (is.rain, 0.25e-5, 1e-9);
	lrg_outdoors_set_weather (out, NULL, 0.0, 0.0, 1.0);
	lrg_outdoors_sample (out, outside, 1.0, &is);
	g_assert_cmpfloat (is.rain, ==, 0.0);
	g_assert_cmpfloat (is.sun, >, 0.0);
}

static void
test_clouds (void)
{
	g_autoptr(LrgWorldClock)   clock = lrg_world_clock_new ();
	g_autoptr(LrgOutdoors)     out = lrg_outdoors_new (clock);
	g_autoptr(LrgWeatherField) weather = lrg_weather_field_new (1, 1, 1);
	const gdouble              at[3] = { 0.5, 0.0, 0.5 };
	const gdouble              nowhere[3] = { NAN, 0.0, 0.0 };
	LrgConditions              clear, grey;
	g_autoptr(LrgConditions)   copy = NULL;

	g_assert_true (lrg_world_clock_set_date (clock, 1, 6, 21, 12.0));
	lrg_outdoors_sample (out, at, 1.0, &clear);
	lrg_weather_field_set_cell (weather, 0, 0, 1.0f, 0.0f);
	lrg_outdoors_set_weather (out, weather, 0.0, 0.0, 1.0);
	lrg_outdoors_sample (out, at, 1.0, &grey);
	physics_check ("life", "sunlight through a covered sky", "= Kasten and Czeplak 1980", "%", 25.0, 100.0 * grey.sun / clear.sun, 0.1);
	g_assert_cmpfloat (grey.rain, ==, 0.0);
	g_assert_cmpfloat (grey.temperature, <, clear.temperature);
	lrg_conditions_free (lrg_conditions_copy (&grey));
	copy = lrg_conditions_copy (&grey);
	g_assert_cmpfloat (copy->sun, ==, grey.sun);
	g_assert_null (lrg_conditions_copy (NULL));
	/* a place that is none is an ordinary one */
	lrg_outdoors_sample (out, nowhere, 1.0, &grey);
	g_assert_cmpfloat (grey.temperature, ==, ICE + 10.0);
}

/* The quick way to the wind over open land gives what the long one does. */
static void
test_open_wind (void)
{
	g_autoptr(LrgWorldClock) clock = lrg_world_clock_new ();
	g_autoptr(LrgOutdoors)   outdoors = lrg_outdoors_new (clock);
	guint                    i;

	lrg_outdoors_set_wind (outdoors, 5.0, -3.0);
	for (i = 1; i < 40; i++)
	{
		const gdouble point[3] = { (gdouble) i * 7.0, 0.5 * (gdouble) i, -3.0 };
		LrgConditions all;
		gdouble       wind[3];

		lrg_outdoors_sample (outdoors, point, point[1], &all);
		lrg_outdoors_sample_wind (outdoors, point, point[1], wind);
		g_assert_cmpfloat_with_epsilon (wind[0], all.wind[0], 1e-9);
		g_assert_cmpfloat_with_epsilon (wind[1], all.wind[1], 1e-9);
		g_assert_cmpfloat_with_epsilon (wind[2], all.wind[2], 1e-9);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/outdoors/climate", test_climate);
	g_test_add_func ("/outdoors/wind", test_wind);
	g_test_add_func ("/outdoors/hut", test_hut);
	g_test_add_func ("/outdoors/clouds", test_clouds);
	g_test_add_func ("/outdoors/open-wind", test_open_wind);
	return g_test_run ();
}
