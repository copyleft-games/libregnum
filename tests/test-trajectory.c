/* test-trajectory.c - bullets in the air, beside printed tables
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define YARD  (0.9144)
#define INCH  (0.0254)
#define FPS   (0.3048)
#define GRAIN (64.79891e-6)

/* Flies until @distance and tells where it is then. */
static void
fly_to (LrgTrajectory           *now,
        const LrgTrajectoryBody *body,
        const LrgTrajectoryAir  *air,
        gdouble                  distance)
{
	while (now->position[0] < distance)
		lrg_trajectory_step (now, body, air, 1e-4);
}

static gdouble
speed_of (const LrgTrajectory *now)
{
	return sqrt (now->velocity[0] * now->velocity[0] + now->velocity[1] * now->velocity[1] + now->velocity[2] * now->velocity[2]);
}

/* A .308 bullet of 168 grains, zeroed at 100 yards: makers print 2460, 2280 and 2100 feet a
 * second and 0, -4.4 and -16 inches at 100, 200 and 300. */
static void
test_table (void)
{
	const LrgTrajectoryBody body = { 168.0 * GRAIN, 0.308 * INCH, 1.215 * INCH, LRG_DRAG_CURVE_G7, 0.218, 0.0, 0.0, 0.0 };
	static const gdouble    speeds[] = { 2460.0, 2280.0, 2100.0 };
	static const gdouble    drops[] = { 0.0, -4.4, -16.0 };
	LrgTrajectoryAir        air;
	LrgTrajectory           now;
	gdouble                 left;
	gdouble                 up;
	guint                   i;

	lrg_trajectory_air_init (&air);
	g_assert_cmpfloat_with_epsilon (air.density, 1.225, 1e-3);
	g_assert_cmpfloat_with_epsilon (air.sound, 340.3, 0.1);
	up = lrg_trajectory_find_elevation (&body, &air, 2650.0 * FPS, 12.0 * INCH, 1.5 * INCH, 100.0 * YARD, &left);
	g_assert_cmpfloat (up, >, 0.8e-3);
	g_assert_cmpfloat (up, <, 1.5e-3);
	g_assert_cmpfloat (fabs (left), <, 1e-4);
	{
		const gdouble at[3] = { 0.0, -1.5 * INCH, 0.0 };
		const gdouble way[3] = { 2650.0 * FPS * cos (up), 2650.0 * FPS * sin (up), 0.0 };

		lrg_trajectory_init (&now, &body, at, way, 12.0 * INCH);
	}
	g_assert_cmpfloat (lrg_trajectory_get_stability (&now, &body, &air), >, 1.4);
	g_assert_cmpfloat (lrg_trajectory_get_stability (&now, &body, &air), <, 2.2);
	for (i = 0; i < 3u; i++)
	{
		fly_to (&now, &body, &air, 100.0 * YARD * (i + 1u));
		g_test_message ("%u yards: %.0f feet a second, %.1f inches", 100u * (i + 1u), speed_of (&now) / FPS, now.position[1] / INCH);
		physics_check ("firearms", physics_words ("168 grains of .308 after %u yards", 100u * (i + 1u)), "tables of makers for 2650 feet a second", "ft/s", speeds[i], speed_of (&now) / FPS, 45.0);
		physics_check ("firearms", physics_words ("their fall at %u yards", 100u * (i + 1u)), "the same, zeroed at 100", "in", drops[i], now.position[1] / INCH, 0.8);
	}
	/* it drifts to the right, as its spin goes: 7 to 10 inches at 1000 yards */
	fly_to (&now, &body, &air, 1000.0 * YARD);
	g_test_message ("1000 yards: %.1f inches of drift, Mach %.2f", now.position[2] / INCH, lrg_trajectory_get_mach (&now, &air));
	g_assert_cmpfloat (now.position[2] / INCH, >, 5.0);
	g_assert_cmpfloat (now.position[2] / INCH, <, 13.0);
}

/* The wind blows it aside by the time that drag has cost it (Didion), not by its flight. */
static void
test_wind (void)
{
	const LrgTrajectoryBody body = { 55.0 * GRAIN, 0.224 * INCH, 0.0, LRG_DRAG_CURVE_G1, 0.243, 0.0, 0.0, 0.0 };
	const gdouble           at[3] = { 0.0, 0.0, 0.0 };
	const gdouble           way[3] = { 990.0, 0.0, 0.0 };
	LrgTrajectoryAir        air;
	LrgTrajectory           now;

	lrg_trajectory_air_init (&air);
	air.wind[2] = 4.4704;
	lrg_trajectory_init (&now, &body, at, way, 0.0);
	fly_to (&now, &body, &air, 300.0);
	g_test_message ("%.3f m aside, by the rule %.3f", now.position[2], 4.4704 * (now.time - 300.0 / 990.0));
	physics_check ("firearms", "3.6 g of 5.56 in 4.5 m/s of wind, at 300 m", "Didion's rule", "m", 4.4704 * (now.time - 300.0 / 990.0), now.position[2], 0.01);
	/* cold air is thicker */
	{
		LrgTrajectoryAir cold;
		LrgTrajectory    other;

		lrg_trajectory_air_init (&cold);
		lrg_trajectory_air_set_weather (&cold, -20.0, 101325.0, 0.0);
		g_assert_cmpfloat (cold.density, >, 1.38);
		g_assert_cmpfloat (cold.sound, <, 320.0);
		lrg_trajectory_init (&other, &body, at, way, 0.0);
		fly_to (&other, &body, &cold, 300.0);
		g_assert_cmpfloat (speed_of (&other), <, speed_of (&now));
	}
}

/* Long steps go the way of short ones, without drag it is a parabola, and what cannot reach
 * says so. */
static void
test_steps (void)
{
	const LrgTrajectoryBody body = { 14.9e-3, 11.48e-3, 16.5e-3, LRG_DRAG_CURVE_G1, 0.195, 0.0, 0.0, 0.0 };
	const gdouble           at[3] = { 0.0, 0.0, 0.0 };
	const gdouble           way[3] = { 250.0, 30.0, 0.0 };
	LrgTrajectoryAir        air;
	LrgTrajectory           rough, fine;
	guint                   i;

	lrg_trajectory_air_init (&air);
	lrg_trajectory_init (&rough, &body, at, way, 0.406);
	fine = rough;
	for (i = 0; i < 120u; i++)
		lrg_trajectory_step (&rough, &body, &air, 1.0 / 60.0);
	for (i = 0; i < 20000u; i++)
		lrg_trajectory_step (&fine, &body, &air, 1e-4);
	for (i = 0; i < 3u; i++)
		g_assert_cmpfloat_with_epsilon (rough.position[i], fine.position[i], 1e-3);
	air.density = 0.0;
	lrg_trajectory_init (&fine, &body, at, way, 0.0);
	for (i = 0; i < 60u; i++)
		lrg_trajectory_step (&fine, &body, &air, 1.0 / 60.0);
	g_assert_cmpfloat_with_epsilon (fine.position[0], 250.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (fine.position[1], 30.0 - 0.5 * 9.80665, 1e-9);
	lrg_trajectory_air_init (&air);
	g_assert_true (isnan (lrg_trajectory_find_elevation (&body, &air, 250.0, 0.4, 0.0, 9000.0, NULL)));
}

static void
test_tracer (void)
{
	LrgTrajectoryBody body = { 4.2e-3, 5.69e-3, 29e-3, LRG_DRAG_CURVE_G7, 0.15, 0.3e-3, 1.2, 0.05 };
	const gdouble     at[3] = { 0.0, 0.0, 0.0 };
	const gdouble     way[3] = { 930.0, 0.0, 0.0 };
	LrgTrajectoryAir  air;
	LrgTrajectory     now, plain;
	gdouble           lit = 0.0;
	guint             i;

	lrg_trajectory_air_init (&air);
	lrg_trajectory_init (&now, &body, at, way, 0.178);
	g_assert_false (lrg_trajectory_step (&now, &body, &air, 0.01));
	for (i = 0; i < 200u; i++)
		lit += lrg_trajectory_step (&now, &body, &air, 0.01) ? 0.01 : 0.0;
	g_assert_cmpfloat_with_epsilon (lit, 1.2, 0.03);
	g_assert_cmpfloat_with_epsilon (now.mass, 3.9e-3, 2e-6);
	body.tracer = 0.0;
	lrg_trajectory_init (&plain, &body, at, way, 0.178);
	for (i = 0; i < 201u; i++)
		g_assert_false (lrg_trajectory_step (&plain, &body, &air, 0.01));
	/* so it does not go the way of the others */
	g_assert_cmpfloat (fabs (now.position[0] - plain.position[0]), >, 1.0);
}

static void
test_curves (void)
{
	guint i;

	/* the tables of the standard projectiles */
	g_assert_cmpfloat_with_epsilon (lrg_drag_curve_get (LRG_DRAG_CURVE_G1, 1.4), 0.6625, 1e-6);
	g_assert_cmpfloat_with_epsilon (lrg_drag_curve_get (LRG_DRAG_CURVE_G7, 1.05), 0.4043, 1e-6);
	g_assert_cmpfloat_with_epsilon (lrg_drag_curve_get (LRG_DRAG_CURVE_G7, 2.025), 0.5 * (0.2980 + 0.2951), 1e-6);
	for (i = 0; i <= (guint) LRG_DRAG_CURVE_ROUGH; i++)
	{
		g_assert_cmpfloat (lrg_drag_curve_get ((LrgDragCurve) i, -1.0), >, 0.1);
		g_assert_cmpfloat (lrg_drag_curve_get ((LrgDragCurve) i, NAN), >, 0.1);
		g_assert_cmpfloat (lrg_drag_curve_get ((LrgDragCurve) i, 99.0), >, 0.1);
		g_assert_cmpfloat (lrg_drag_curve_get ((LrgDragCurve) i, 1.2), >, lrg_drag_curve_get ((LrgDragCurve) i, 0.5));
	}
	g_assert_cmpuint (LRG_TYPE_DRAG_CURVE, !=, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/trajectory/curves", test_curves);
	g_test_add_func ("/trajectory/table", test_table);
	g_test_add_func ("/trajectory/wind", test_wind);
	g_test_add_func ("/trajectory/steps", test_steps);
	g_test_add_func ("/trajectory/tracer", test_tracer);
	return g_test_run ();
}
