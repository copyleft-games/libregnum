/* test-shock.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What current does to somebody, against the numbers of IEC 60479-1.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define TICK (1.0 / 60.0)

static void
test_body (void)
{
	/* volts, then ohms that 5, 50 and 95 % do not reach */
	static const gdouble known[][4] = {
		{ 25.0, 1750.0, 3250.0, 6100.0 }, { 100.0, 1200.0, 1875.0, 3200.0 },
		{ 220.0, 1000.0, 1350.0, 2125.0 }, { 1000.0, 700.0, 1050.0, 1500.0 }
	};
	static const gdouble who[3] = { 0.05, 0.5, 0.95 };
	gdouble before = G_MAXDOUBLE;
	gdouble v;
	guint   i;
	guint   k;

	for (i = 0; i < G_N_ELEMENTS (known); i++)
		for (k = 0; k < 3; k++)
			physics_check ("electric", physics_words ("body at %.0f V, %.0f %% of people", known[i][0], 100.0 * who[k]),
			               "IEC 479-1, table I", "ohm", known[i][1 + k], lrg_shock_get_body_ohms (known[i][0], 0.0, who[k]), 0.5);
	/* less with each volt, less when wet, and never none */
	for (v = 0.0; v < 5000.0; v += 7.0)
	{
		const gdouble dry = lrg_shock_get_body_ohms (v, 0.0, 0.5);
		const gdouble wet = lrg_shock_get_body_ohms (v, 1.0, 0.5);

		g_assert_cmpfloat (dry, <=, before);
		g_assert_cmpfloat (wet, <=, dry);
		g_assert_cmpfloat (wet, >, 500.0);
		before = dry;
	}
	g_assert_cmpfloat_with_epsilon (lrg_shock_get_body_ohms (25.0, 1.0, 0.5), 1625.0, 1e-6);
	g_assert_cmpfloat (lrg_shock_get_body_ohms (NAN, NAN, NAN), >, 0.0);
	g_assert_cmpfloat (lrg_shock_get_body_ohms (-230.0, 0.0, 0.5), ==, lrg_shock_get_body_ohms (230.0, 0.0, 0.5));
}

static void
test_zones (void)
{
	/* mA, ms, zone */
	static const gdouble known[][3] = {
		{ 0.3, 10000.0, 1.0 }, { 5.0, 10000.0, 2.0 }, { 20.0, 10000.0, 3.0 }, { 60.0, 10000.0, 4.0 },
		{ 100.0, 20.0, 2.0 }, { 300.0, 50.0, 3.0 }, { 30.0, 200.0, 2.0 }, { 1000.0, 100.0, 4.0 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (known); i++)
		physics_check ("electric", physics_words ("zone of %g mA for %g ms", known[i][0], known[i][1]), "IEC 60479-1, figure 20", "",
		               known[i][2], lrg_shock_get_zone (1e-3 * known[i][0], 1e-3 * known[i][1]), 0.0);
	g_assert_cmpuint (lrg_shock_get_zone (NAN, 1.0), ==, 1);
	g_assert_cmpuint (lrg_shock_get_zone (1.0, 0.0), ==, 1);
}

static void
test_chance (void)
{
	gdouble t;
	gdouble a;

	physics_check ("electric", "fibrillation at 500 mA for 100 ms", "IEC 479-1, figure 5, note 2", "%", 0.14, 100.0 * lrg_shock_get_chance (0.5, 0.1), 0.01);
	physics_check ("electric", "fibrillation at 600 mA for 200 ms", "EN 50522 / IEC 60479-1, curve c2", "%", 5.0, 100.0 * lrg_shock_get_chance (0.6, 0.2), 0.05);
	physics_check ("electric", "fibrillation at 80 mA for 1 s", "EN 50522 / IEC 60479-1, curve c2", "%", 5.0, 100.0 * lrg_shock_get_chance (0.08, 1.0), 0.05);
	physics_check ("electric", "fibrillation at 80 mA for 10 s", "IEC 60479-1, curve c3 as drawn", "%", 50.0, 100.0 * lrg_shock_get_chance (0.08, 10.0), 10.0);
	/* more current and more time are never better */
	for (t = 0.01; t < 20.0; t *= 1.3)
		for (a = 0.001; a < 10.0; a *= 1.2)
		{
			const gdouble p = lrg_shock_get_chance (a, t);

			g_assert_cmpfloat (p, >=, 0.0);
			g_assert_cmpfloat (p, <=, 1.0);
			g_assert_cmpfloat (lrg_shock_get_chance (a * 1.1, t), >=, p);
			g_assert_cmpfloat (lrg_shock_get_chance (a, t * 1.1), >=, p);
			g_assert_cmpuint (lrg_shock_get_zone (a, t * 1.1), >=, lrg_shock_get_zone (a, t));
		}
	g_assert_cmpfloat (lrg_shock_get_chance (NAN, 1.0), ==, 0.0);
}

static void
test_paths (void)
{
	g_autoptr(GEnumClass) paths = g_type_class_ref (LRG_TYPE_SHOCK_PATH);

	g_assert_cmpuint (paths->n_values, ==, 10);
	g_assert_cmpfloat (lrg_shock_path_get_factor (LRG_SHOCK_PATH_LEFT_HAND_TO_FEET), ==, 1.0);
	g_assert_cmpfloat (lrg_shock_path_get_factor (LRG_SHOCK_PATH_HAND_TO_HAND), ==, 0.4);
	g_assert_cmpfloat (lrg_shock_path_get_factor (LRG_SHOCK_PATH_CHEST_TO_LEFT_HAND), ==, 1.5);
	g_assert_cmpfloat (lrg_shock_path_get_factor (LRG_SHOCK_PATH_FOOT_TO_FOOT), ==, 0.04);
	g_assert_cmpfloat (lrg_shock_path_get_factor ((LrgShockPath) 99), ==, 1.0);
}

/* Seconds until the heart gives in, or -1 after @most. */
static gdouble
fall (gdouble amps,
      gdouble resilience,
      gdouble most)
{
	LrgShock body = { 0 };
	gdouble  t;

	for (t = TICK; t < most; t += TICK)
		if (lrg_shock_step (&body, amps, 230.0, LRG_SHOCK_PATH_LEFT_HAND_TO_FEET, resilience, TICK))
			return t;
	return -1.0;
}

static void
test_time (void)
{
	g_autoptr(LrgShock) body = lrg_shock_new ();
	g_autoptr(LrgShock) twin = NULL;
	guint               i;

	/* 230 V through the middle one of us: some tenths of a second; a residual-current
	 * device is faster than that */
	g_assert_cmpfloat (fall (0.170, 0.5, 10.0), >, 0.3);
	g_assert_cmpfloat (fall (0.170, 0.5, 10.0), <, 1.5);
	g_assert_cmpfloat (fall (0.170, 0.05, 10.0), <, fall (0.170, 0.5, 10.0));
	g_assert_cmpfloat (fall (0.030, 0.05, 60.0), <, 0.0);

	/* a hand that holds on, and lets go */
	(void) lrg_shock_step (body, 0.015, 40.0, LRG_SHOCK_PATH_HAND_TO_HAND, 0.5, TICK);
	g_assert_true (body->held);
	(void) lrg_shock_step (body, 0.005, 15.0, LRG_SHOCK_PATH_HAND_TO_HAND, 0.5, TICK);
	g_assert_false (body->held);
	g_assert_cmpuint (body->zone, ==, 2);
	/* no breath, for a minute */
	for (i = 0; i < 61 * 60; i++)
	{
		(void) lrg_shock_step (body, 0.025, 60.0, LRG_SHOCK_PATH_HAND_TO_HAND, 0.5, TICK);
		if (i == 30 * 60)
			g_assert_true (lrg_shock_is_awake (body));
	}
	g_assert_false (lrg_shock_is_awake (body));
	g_assert_false (body->fibrillating);
	(void) lrg_shock_step (body, 0.0, 0.0, LRG_SHOCK_PATH_HAND_TO_HAND, 0.5, TICK);
	g_assert_true (lrg_shock_is_awake (body));
	g_assert_cmpfloat_with_epsilon (body->joules, 0.025 * 60.0 * 61.0 + (0.6 + 0.075) * TICK, 1e-6);

	/* a long tingle does not soften a blow */
	for (i = 0; i < 600; i++)
		(void) lrg_shock_step (body, 0.001, 5.0, LRG_SHOCK_PATH_LEFT_HAND_TO_FEET, 0.5, TICK);
	for (i = 0; i < 120 && !body->fibrillating; i++)
		(void) lrg_shock_step (body, 0.170, 230.0, LRG_SHOCK_PATH_LEFT_HAND_TO_FEET, 0.5, TICK);
	g_assert_cmpfloat_with_epsilon ((i + 0.0) * TICK, fall (0.170, 0.5, 10.0), 0.03);
	twin = lrg_shock_copy (body);
	g_assert_cmpmem (twin, sizeof *twin, body, sizeof *body);
	for (i = 0; i < 11 * 60; i++)
		(void) lrg_shock_step (body, 0.0, 0.0, LRG_SHOCK_PATH_LEFT_HAND_TO_FEET, 0.5, TICK);
	g_assert_true (body->fibrillating);          /* never stops by itself */
	g_assert_false (lrg_shock_is_awake (body));
	lrg_shock_revive (body);
	g_assert_true (lrg_shock_is_awake (body));
	g_assert_false (body->fibrillating);
	g_assert_cmpuint (body->worst, ==, 4);
	g_assert_false (lrg_shock_step (body, NAN, NAN, LRG_SHOCK_PATH_HAND_TO_HAND, NAN, TICK));
	g_assert_false (lrg_shock_step (body, 1.0, 230.0, LRG_SHOCK_PATH_HAND_TO_HAND, 0.5, NAN));
	g_assert_null (lrg_shock_copy (NULL));
	lrg_shock_free (NULL);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/shock/body", test_body);
	g_test_add_func ("/shock/zones", test_zones);
	g_test_add_func ("/shock/chance", test_chance);
	g_test_add_func ("/shock/paths", test_paths);
	g_test_add_func ("/shock/time", test_time);
	return g_test_run ();
}
