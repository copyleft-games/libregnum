/* test-effort.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgEffort: what walking and running cost beside published numbers, who lasts how long, and
 * its state.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

/* 1 kcal an hour for each kg */
#define MET (1.163)

/* The Compendium of Physical Activities (Ainsworth et al. 2011) was not what the laws were
 * made from. */
static void
test_published (void)
{
	static const struct { gdouble speed; gdouble met; const gchar *what; } known[] = {
		{ 1.118, 3.0, "Walking at 4.0 km/h" }, { 1.341, 3.5, "Walking at 4.8 km/h" }, { 1.565, 4.3, "Walking at 5.6 km/h" },
		{ 2.682, 9.8, "Running at 9.7 km/h" }, { 3.576, 11.8, "Running at 12.9 km/h" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (known); i++)
		physics_check ("walking", known[i].what, "Ainsworth et al. 2011", "W/kg", known[i].met * MET, lrg_effort_get_power (70.0, 0.0, 0.0, known[i].speed, 0.0, 1.0) / 70.0,
		               0.12 * known[i].met * MET);
}

static void
test_costs (void)
{
	const gdouble level = lrg_effort_get_power (80.0, 0.0, 0.0, 1.3, 0.0, 1.0);
	gdouble       last = 0.0, least = 1e9, where = 0.0, i;

	/* by hand: 1.5 W + 1.5 W V2 */
	g_assert_cmpfloat_with_epsilon (level, 1.5 * 80.0 + 1.5 * 80.0 * 1.69, 1e-9);
	/* boots on the feet cost five times what they do on the back */
	g_assert_cmpfloat_with_epsilon (lrg_effort_get_power (80.0, 0.0, 1.6, 1.3, 0.0, 1.0), lrg_effort_get_power (80.0, 8.0, 0.0, 1.3, 0.0, 1.0), 1e-9);
	g_assert_cmpfloat (lrg_effort_get_power (80.0, 20.0, 0.0, 1.3, 0.0, 1.0), >, 1.15 * level);
	/* ground */
	g_assert_cmpfloat (lrg_effort_get_terrain (LRG_FOOTSTEP_GROUND_STONE, 0.0), ==, 1.0);
	g_assert_cmpfloat (lrg_effort_get_terrain (LRG_FOOTSTEP_GROUND_SAND, 0.0), ==, 2.1);
	g_assert_cmpfloat_with_epsilon (lrg_effort_get_terrain (LRG_FOOTSTEP_GROUND_SNOW, 0.2), 2.94, 1e-9);
	g_assert_cmpfloat (lrg_effort_get_terrain (LRG_FOOTSTEP_GROUND_MUD, 0.0), >, lrg_effort_get_terrain (LRG_FOOTSTEP_GROUND_SOIL, 0.0));
	g_assert_cmpfloat (lrg_effort_get_terrain (LRG_FOOTSTEP_GROUND_SNOW, NAN), ==, 1.3);
	/* uphill costs more and more; the easiest way is down a little */
	for (i = 0.0; i < 0.4; i += 0.02)
	{
		const gdouble power = lrg_effort_get_power (80.0, 0.0, 0.0, 1.0, i, 1.0);

		g_assert_cmpfloat (power, >, last);
		last = power;
	}
	for (i = -0.4; i <= 0.1; i += 0.01)
	{
		const gdouble power = lrg_effort_get_power (80.0, 0.0, 0.0, 1.3, i, 1.0);

		if (power < least)
		{
			least = power;
			where = i;
		}
	}
	g_test_message ("least down %.0f %%: %.0f W, on the level %.0f", -100.0 * where, least, level);
	g_assert_cmpfloat (where, <, -0.05);
	g_assert_cmpfloat (where, >, -0.15);
	/* no jump where a walk becomes a run */
	for (i = 1.9; i < 2.5; i += 0.001)
		g_assert_cmpfloat (fabs (lrg_effort_get_power (80.0, 0.0, 0.0, i + 0.001, 0.0, 1.0) - lrg_effort_get_power (80.0, 0.0, 0.0, i, 0.0, 1.0)), <, 10.0);
	g_assert_true (isfinite (lrg_effort_get_power (80.0, NAN, NAN, NAN, NAN, NAN)));
}

/* s until somebody who wants to go at @speed goes slower */
static gdouble
last_for (gdouble fitness,
          gdouble speed,
          gdouble load,
          gdouble slope,
          gdouble terrain,
          gdouble most)
{
	g_autoptr(LrgEffort) who = lrg_effort_new (80.0, fitness);
	gdouble              t;

	for (t = 0.0; t < most; t += 1.0)
	{
		const gdouble now = lrg_effort_get_speed (who, speed, load, 0.7, slope, terrain);

		if (now < 0.97 * speed)
			return t;
		lrg_effort_step (who, lrg_effort_get_power (80.0, load, 0.7, now, slope, terrain), 1.0);
	}
	return most;
}

static void
test_tired (void)
{
	const gdouble walk = last_for (45.0, 1.3, 0.0, 0.0, 1.0, 7200.0), run = last_for (45.0, 4.0, 0.0, 0.0, 1.0, 7200.0);
	const gdouble hill = last_for (45.0, 1.3, 25.0, 0.15, 1.1, 7200.0), couch = last_for (30.0, 1.3, 25.0, 0.15, 1.1, 7200.0), athlete = last_for (70.0, 4.0, 0.0, 0.0, 1.0, 7200.0);

	g_test_message ("a walk lasts %.0f s, a run at 4 m/s %.0f, of an athlete %.0f; 25 kg up a hill %.0f, unfit %.0f", walk, run, athlete, hill, couch);
	g_assert_cmpfloat (walk, ==, 7200.0);
	g_assert_cmpfloat (athlete, ==, 7200.0);
	g_assert_cmpfloat (run, >, 180.0);
	g_assert_cmpfloat (run, <, 1800.0);
	g_assert_cmpfloat (couch, <, hill);
}

/* A sprint, and what is left after it; rest brings it back. */
static void
test_rest (void)
{
	g_autoptr(LrgEffort) who = lrg_effort_new (80.0, 45.0);
	LrgEffortReading     now, after;
	guint                t;

	lrg_effort_read (who, &now);
	g_assert_cmpfloat (now.reserve, ==, 1.0);
	g_assert_cmpfloat (now.pulse, <, 80.0);
	g_assert_cmpfloat (now.breath, >, 4.0);
	g_assert_cmpfloat (now.breath, <, 12.0);
	g_assert_cmpfloat (lrg_effort_get_speed (who, 6.0, 0.0, 0.7, 0.0, 1.0), >, 4.5);
	for (t = 0; t < 90 * 60; t++)
		lrg_effort_step (who, lrg_effort_get_power (80.0, 0.0, 0.7, lrg_effort_get_speed (who, 6.0, 0.0, 0.7, 0.0, 1.0), 0.0, 1.0), 1.0 / 60.0);
	lrg_effort_read (who, &after);
	g_test_message ("after 90 s: %.2f left, %.0f l/min in %.0f breaths, pulse %.0f, now %.1f m/s", after.reserve, after.breath, after.breaths, after.pulse,
	                lrg_effort_get_speed (who, 6.0, 0.0, 0.7, 0.0, 1.0));
	g_assert_cmpfloat (after.reserve, <, 0.7);
	g_assert_cmpfloat (after.breath, >, 60.0);
	g_assert_cmpfloat (after.breath, <, 170.0);
	g_assert_cmpfloat (after.pulse, >, 150.0);
	g_assert_cmpfloat (after.spent, >, 90.0 * 800.0);
	for (t = 0; t < 20 * 60; t++)
		lrg_effort_step (who, 0.0, 1.0);
	lrg_effort_read (who, &now);
	g_assert_cmpfloat (now.reserve, >, 0.95);
	g_assert_cmpfloat (now.pulse, <, 80.0);
	/* however steep, one gets on; and wrong numbers do nothing */
	g_assert_cmpfloat (lrg_effort_get_speed (who, 1.0, 100.0, 5.0, 0.45, 3.0), >=, 0.15);
	g_assert_cmpfloat (lrg_effort_get_speed (who, 0.05, 0.0, 0.0, 0.0, 1.0), ==, 0.05);
	g_assert_cmpfloat (lrg_effort_get_speed (who, NAN, 0.0, 0.0, 0.0, 1.0), ==, 0.0);
	lrg_effort_step (who, NAN, 1.0);
	lrg_effort_step (who, 500.0, -1.0);
	lrg_effort_read (who, &after);
	g_assert_cmpmem (&now, sizeof now, &after, sizeof after);
}

static void
test_state (void)
{
	g_autoptr(LrgEffort)      one = lrg_effort_new (80.0, 45.0), two = lrg_effort_new (60.0, 30.0);
	g_autoptr(LrgStateBuffer) a = lrg_state_buffer_new (), b = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;
	LrgEffortReading          x, y;
	guint                     i;

	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (one)), ==, "effort");
	lrg_effort_step (one, 1100.0, 60.0);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (one), a);
	bytes = lrg_state_buffer_to_bytes (a);
	b = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (two), b, &error));
	g_assert_no_error (error);
	for (i = 0; i < 1000; i++)
	{
		lrg_effort_step (one, 300.0 + i, 0.1);
		lrg_effort_step (two, 300.0 + i, 0.1);
	}
	lrg_effort_read (one, &x);
	lrg_effort_read (two, &y);
	g_assert_cmpmem (&x, sizeof x, &y, sizeof y);
	for (i = 0; i < g_bytes_get_size (bytes); i++)
	{
		g_autoptr(GBytes)         part = g_bytes_new_from_bytes (bytes, 0, i);
		g_autoptr(LrgStateBuffer) from = lrg_state_buffer_new_from_bytes (part);
		g_autoptr(GError)         wrong = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (two), from, &wrong));
		g_assert_nonnull (wrong);
	}
	lrg_effort_read (two, &y);
	g_assert_cmpmem (&x, sizeof x, &y, sizeof y);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/effort/published", test_published);
	g_test_add_func ("/effort/costs", test_costs);
	g_test_add_func ("/effort/tired", test_tired);
	g_test_add_func ("/effort/rest", test_rest);
	g_test_add_func ("/effort/state", test_state);
	return g_test_run ();
}
