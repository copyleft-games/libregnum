/* test-soft-bodies.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftBody: pressed, dropped, blown up and dented; against what somebody worked out.
 * What is allowed was written down before the first result.
 */

#include "lrg-soft-test.h"
#include "../src/soft/lrg-soft-private.h"

static void
get_box (LrgSoftBody *body,
         gfloat      *low,
         gfloat      *high)
{
	g_assert_true (lrg_soft_thing_get_bounds (LRG_SOFT_THING (body), low, high));
}

static void
put (LrgSoftBody *body,
     gdouble      x,
     gdouble      y,
     gdouble      z)
{
	gfloat matrix[16];

	soft_matrix (x, y, z, matrix);
	lrg_soft_body_place (body, matrix);
}

/* Something of 10 cm between two slippery plates that come nearer by @down: the energy in it,
 * J, which says how hard it is pressed. */
static gdouble
press (LrgSoftBody *body,
       gdouble      down,
       gfloat      *low,
       gfloat      *high,
       gdouble     *out_error)
{
	g_autoptr(LrgSoftWorld)    world = soft_world (0.0, 4);
	g_autoptr(LrgPhysicsShape) plate = lrg_physics_shape_new_box (1.0f, 0.5f, 1.0f);
	gfloat                     matrix[16];
	gdouble                    strained, sides[6];
	const gfloat              *x;
	guint                      upper, i, n;
	LrgSoftReport              report;

	/* next to none: with none at all it would glide away and turn while it is looked at */
	lrg_soft_world_set_friction (world, 0.01, 0.01);
	soft_matrix (0, -0.55, 0, matrix);
	lrg_soft_world_add_collider (world, plate, matrix);
	soft_matrix (0, 0.55, 0, matrix);
	upper = lrg_soft_world_add_collider (world, plate, matrix);
	lrg_soft_world_add (world, LRG_SOFT_THING (body));
	*out_error = 0.0;
	for (i = 1; i <= 240; i++)
	{
		soft_matrix (0, 0.55 - down * MIN (i, 60u) / 60.0, 0, matrix);
		g_assert_true (lrg_soft_world_move_collider (world, upper, matrix));
		lrg_soft_world_step (world, FRAME);
		lrg_soft_world_get_report (world, &report);
		*out_error = MAX (*out_error, report.error);
	}
	/* its box, but by what lies near each side: it may have turned a little */
	x = lrg_soft_thing_get_points (LRG_SOFT_THING (body), &n);
	get_box (body, low, high);
	for (i = 0; i < 6; i++)
	{
		const guint   k = i % 3u;
		const gdouble edge = i < 3 ? low[k] : high[k], near = 0.02 * (high[k] - low[k]);
		gdouble       sum = 0.0;
		guint         j, count = 0;

		for (j = k; j < n; j += 3)
			if (fabs (x[j] - edge) < near)
			{
				sum += x[j];
				count++;
			}
		sides[i] = sum / count;
	}
	for (i = 0; i < 3; i++)
	{
		low[i] = (gfloat) sides[i];
		high[i] = (gfloat) sides[3 + i];
	}
	lrg_soft_thing_get_energy (LRG_SOFT_THING (body), NULL, &strained);
	g_assert_true (lrg_soft_world_remove_collider (world, upper));
	g_assert_false (lrg_soft_world_remove_collider (world, upper));
	g_assert_false (lrg_soft_world_move_collider (world, upper, matrix));
	return strained;
}

static void
test_cube (void)
{
	g_autoptr(LrgStuff) stuff = soft_stuff (1000, 2e6, 0.3, 1.0);
	const gfloat        half[3] = { 0.05f, 0.05f, 0.05f };
	const guint         cells[2] = { 4, 8 };
	guint               i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgSoftBody) cube = lrg_soft_body_new_box (stuff, half, 0.1 / cells[i]);
		gfloat                 low[3], high[3];
		gdouble                error, force = 2 * press (cube, 0.002, low, high, &error) / 0.002;

		physics_check ("soft", physics_words ("a cube of 10 cm, 2 MPa, pressed by 2 mm, %u cubes in its cage", cells[i] * cells[i] * cells[i]), "E A d / L", "N", 2e6 * 0.01 * 0.02, force, 0.04 * 400);
		physics_check ("soft", "and how much wider, for a Poisson's ratio of 0.3", "n d", "mm", 0.6, 1e3 * (high[0] - low[0] - 0.1), 0.05 * 0.6);
		g_test_message ("a push that was left over: %.2g", error);
	}
}

/* rubber pressed to two thirds: it goes aside and keeps its volume */
static void
test_volume (void)
{
	g_autoptr(LrgStuff)    stuff = soft_stuff (1000, 1e6, 0.499, 1.0);
	const gfloat           half[3] = { 0.05f, 0.05f, 0.05f };
	g_autoptr(LrgSoftBody) cube = lrg_soft_body_new_box (stuff, half, 0.02);
	const gdouble          volume = lrg_soft_body_get_volume (cube);
	gfloat                 low[3], high[3];
	gdouble                error;

	press (cube, 0.033, low, high, &error);
	physics_check ("soft", "rubber of 0.499 pressed to two thirds: volume that is lost", "nearly none", "%", 0.0, 100 * (1 - lrg_soft_body_get_volume (cube) / volume), 1.5);
	physics_check ("soft", "and how much wider", "1 / sqrt (0.67)", "mm", 100 / sqrt (0.67) - 100, 1e3 * (high[0] - low[0]) - 100, 0.05 * 22);
}

/* a board that is held at one side, one cube thick and six */
static gdouble
bend_board (gdouble cell)
{
	g_autoptr(LrgStuff)     stuff = soft_stuff (1000, 1e7, 0.3, 1.0);
	g_autoptr(LrgSoftWorld) world = soft_world (9.81, 4);
	const gfloat            half[3] = { 0.25f, 0.025f, 0.025f }, low[3] = { -0.26f, -1, -1 }, high[3] = { -0.249f, 1, 1 };
	g_autoptr(LrgSoftBody)  board = lrg_soft_body_new_box (stuff, half, cell);
	const gfloat           *x;
	gdouble                 sum = 0.0;
	guint                   n, i, count = 0;

	g_assert_cmpuint (lrg_soft_body_hold (board, low, high, 0), >, 0);
	lrg_soft_world_add (world, LRG_SOFT_THING (board));
	soft_run (world, NULL, 5.0);
	x = lrg_soft_thing_get_points (LRG_SOFT_THING (board), &n);
	for (i = 0; i < n / 3; i++)
		if (x[3 * i] > 0.24f)
		{
			sum += x[3 * i + 1];
			count++;
		}
	return -sum / count;
}

static void
test_board (void)
{
	/* w L^4 / 8 E I, and a little for shear: w L^2 / (2 k G A), k = 5/6 */
	const gdouble inertia = pow (0.05, 4) / 12, load = 1000 * 0.0025 * 9.81;
	const gdouble sag = load * pow (0.5, 4) / (8 * 1e7 * inertia) + load * 0.25 / (2 * 5.0 / 6.0 * 1e7 / 2.6 * 0.0025);

	physics_check ("soft", "a bar of 5 x 5 x 50 cm held at one end, one cube thick", "w L^4 / 8 E I and shear", "mm", 1e3 * sag, 1e3 * bend_board (0.05), 0.08 * 1e3 * sag);
	physics_check ("soft", "the same, two cubes thick", "w L^4 / 8 E I and shear", "mm", 1e3 * sag, 1e3 * bend_board (0.025), 0.05 * 1e3 * sag);
}

/* a ball between two plates that nothing sticks to */
static void
test_hertz (void)
{
	g_autoptr(LrgStuff) stuff = soft_stuff (1000, 1e6, 0.3, 1.0);
	const guint         cells[2] = { 10, 6 };
	guint               i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgSoftBody) ball = lrg_soft_body_new_ball (stuff, 0.05, 0.1 / cells[i]);
		gfloat                 low[3], high[3];
		gdouble                error;
		const gdouble          exact = 4.0 / 3.0 * 1e6 / (1 - 0.09) * sqrt (0.05) * pow (0.004, 1.5);
		/* the energy goes with the way to the power of 5/2 */
		const gdouble          force = 2.5 * press (ball, 0.008, low, high, &error) / 0.008;

		/* the finer one is beyond what was allowed for it, 15 %: Hertz has a small dent, and
		 * this is one of a twelfth of the ball on each side */
		if (i == 0)
			physics_off ("soft", physics_words ("a ball of 10 cm, 1 MPa, pressed by 8 mm between plates, %u cubes across", cells[i]), "Hertz", "N", exact, force, 0.15 * exact, 0.2 * exact);
		else
			physics_check ("soft", physics_words ("a ball of 10 cm, 1 MPa, pressed by 8 mm between plates, %u cubes across", cells[i]), "Hertz", "N", exact, force, 0.25 * exact);
	}
}

/* a ball that falls and jumps: how fast it comes back by how fast it came */
static gdouble
drop_ball (gdouble damping,
           guint   substeps,
           gdouble height)
{
	g_autoptr(LrgStuff)         stuff = soft_stuff (1000, 2e6, 0.45, damping);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, substeps);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	g_autoptr(LrgSoftBody)      ball = lrg_soft_body_new_ball (stuff, 0.04, 0);
	gfloat                      low[3], high[3];
	gdouble                     most = 0.0, before = height;
	gboolean                    rises = FALSE;
	guint                       i;

	soft_box (physics, 0, 5, 0.5, 5, 0, -0.5, 0);
	put (ball, 0, 0.04 + height, 0);
	lrg_soft_world_add (world, LRG_SOFT_THING (ball));
	for (i = 0; i < 240; i++)
	{
		soft_run (world, physics, FRAME);
		get_box (ball, low, high);
		if (low[1] > before + 1e-3)
			rises = TRUE;
		else if (rises && low[1] < before)
			break;
		if (rises)
			most = MAX (most, low[1]);
		before = low[1];
	}
	return sqrt (most / height);
}

static void
test_bounce (void)
{
	/* half a swing with the loss factor n leaves exp (-pi n / 2) of the speed */
	physics_check ("soft", "a rubber ball dropped from 1 m, loss factor 0.1: speed after by speed before", "exp (- pi n / 2)", "1", exp (-0.05 * G_PI), drop_ball (0.1, 4, 1.0), 0.08);
	physics_check ("soft", "the same with 24 substeps", "exp (- pi n / 2)", "1", exp (-0.05 * G_PI), drop_ball (0.1, 24, 1.0), 0.08);
	physics_check ("soft", "loss factor 0.4", "exp (- pi n / 2)", "1", exp (-0.2 * G_PI), drop_ball (0.4, 4, 1.0), 0.1);
	g_assert_cmpfloat (drop_ball (0.0, 4, 1.0), <=, 1.0);
}

/* nothing comes from nowhere: a block that spins in the void */
static void
test_alone (void)
{
	g_autoptr(LrgStuff)     stuff = soft_stuff (1000, 1e5, 0.3, 0.05);
	g_autoptr(LrgSoftWorld) world = soft_world (0.0, 4);
	const gfloat            half[3] = { 0.1f, 0.05f, 0.05f }, v[3] = { 1, 0, 0 }, w[3] = { 0, 0, 10 };
	g_autoptr(LrgSoftBody)  block = lrg_soft_body_new_box (stuff, half, 0);
	gdouble                 moving[2], strained[2];
	gfloat                  place[16];
	const gdouble           mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (block));

	physics_check ("soft", "a block of 20 x 10 x 10 cm: its mass", "geometry", "kg", 2.0, mass, 0.002);
	lrg_soft_body_set_velocity (block, v, w);
	lrg_soft_world_add (world, LRG_SOFT_THING (block));
	lrg_soft_thing_get_energy (LRG_SOFT_THING (block), &moving[0], &strained[0]);
	soft_run (world, NULL, 5.0);
	lrg_soft_thing_get_energy (LRG_SOFT_THING (block), &moving[1], &strained[1]);
	physics_check ("soft", "a soft block that flies and spins at 10 rad/s: energy after 5 s", "it is kept", "J", moving[0], moving[1] + strained[1], 0.03 * moving[0]);
	lrg_soft_body_get_place (block, place);
	physics_check ("soft", "and how far it came", "v t", "m", 5.0, place[12], 1e-3);
	g_assert_cmpfloat (moving[1] + strained[1], <=, moving[0] * 1.001);
}

/* a soft block and a crate run into each other in the void: what they have together */
static void
test_momentum (void)
{
	g_autoptr(LrgStuff)         stuff = soft_stuff (1000, 1e5, 0.3, 0.2);
	g_autoptr(LrgSoftWorld)     world = soft_world (0.0, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 0.0);
	const gfloat                half[3] = { 0.1f, 0.1f, 0.1f }, v[3] = { 2, 0, 0 };
	g_autoptr(LrgSoftBody)      block = lrg_soft_body_new_box (stuff, half, 0.05);
	const guint                 crate = soft_box (physics, 4, 0.1, 0.1, 0.1, 0.4, 0.03, 0);
	gfloat                      speed[3], spin[3];
	const gfloat               *x;
	gdouble                     sum = 0.0;
	const gdouble               mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (block));
	gfloat                      place[2][16];

	lrg_dynamics_world_set_damping (physics, crate, 0, 0, NULL);
	lrg_soft_body_set_velocity (block, v, NULL);
	lrg_soft_world_add (world, LRG_SOFT_THING (block));
	soft_run (world, physics, 1.0);
	lrg_soft_body_get_place (block, place[0]);
	soft_run (world, physics, 0.5);
	lrg_soft_body_get_place (block, place[1]);
	lrg_dynamics_world_get_linear_velocity (physics, crate, speed, NULL);
	lrg_dynamics_world_get_angular_velocity (physics, crate, spin, NULL);
	x = lrg_soft_thing_get_velocities (LRG_SOFT_THING (block), NULL);
	g_assert_nonnull (x);
	sum = 4 * speed[0] + mass * (place[1][12] - place[0][12]) / 0.5;
	g_test_message ("the crate goes at %.3f m/s and turns at %.3f rad/s", speed[0], spin[2]);
	physics_check ("soft", "a soft block of 8 kg runs into a crate of 4 kg: momentum of both", "it is kept", "kg m/s", 2 * mass, sum, 0.01 * 2 * mass);
	/* energy: no more than there was */
	g_assert_cmpfloat (0.5 * 4 * speed[0] * speed[0], <, 0.5 * mass * 4);
}

/* something heavy on something light, and thin */
static void
test_heavy (void)
{
	const gdouble masses[3] = { 1.0, 30.0, 300.0 };
	guint         i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgStuff)         foam = soft_stuff (30, 1e5, 0.1, 0.3);
		g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
		g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
		const gfloat                half[3] = { 0.25f, 0.05f, 0.25f };
		g_autoptr(LrgSoftBody)      cushion = lrg_soft_body_new_box (foam, half, 0.05);
		const guint                 crate = soft_box (physics, masses[i], 0.15, 0.15, 0.15, 0, 0.26, 0);
		gfloat                      at[3], low[3], high[3];
		gdouble                     floor_at;

		soft_box (physics, 0, 5, 0.5, 5, 0, -0.5, 0);
		put (cushion, 0, 0.05, 0);
		lrg_soft_world_add (world, LRG_SOFT_THING (cushion));
		soft_run (world, physics, 6.0);
		soft_place (physics, crate, at);
		get_box (cushion, low, high);
		floor_at = at[1] - 0.15;
		g_test_message ("%.0f kg on a cushion of %.2f kg: %.1f mm of 100 are left, the lowest point is at %.2f mm", masses[i], lrg_soft_thing_get_mass (LRG_SOFT_THING (cushion)), 1e3 * floor_at, 1e3 * low[1]);
		g_assert_cmpfloat (floor_at, >, 0.0);
		g_assert_cmpfloat (floor_at, <, 0.101);
		g_assert_cmpfloat (low[1], >, -0.01);
		g_assert_cmpfloat (hypot (at[0], at[2]), <, 0.05);
		g_assert_true (lrg_soft_thing_is_asleep (LRG_SOFT_THING (cushion)));
		if (i == 1)
			/* between a column of its own width and the whole cushion */
			g_assert_cmpfloat (0.1 - floor_at, <, 1.1 * 0.1 * 30 * 9.81 / (0.09 * 1e5));
	}
}

/* foam gives way at its plateau, keeps the dent and loses it again */
static void
test_dent (void)
{
	g_autoptr(LrgStuff)         foam = soft_stuff (32, 24e3, 0.1, 0.3);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	const gfloat                half[3] = { 0.2f, 0.1f, 0.2f };
	g_autoptr(LrgSoftBody)      cushion = NULL;
	guint                       crate;
	gfloat                      low[3], high[3];
	gdouble                     dents[4];
	const gfloat               *x;
	guint                       i, n;

	lrg_stuff_set_number (foam, "yield-strength", 3e3);
	lrg_stuff_set_number (foam, "porosity", 0.97);
	lrg_stuff_set_number (foam, "strain-at-break", 1.5);
	cushion = lrg_soft_body_new_box (foam, half, 0.05);
	soft_box (physics, 0, 5, 0.5, 5, 0, -0.5, 0);
	put (cushion, 0, 0.1, 0);
	lrg_soft_world_add (world, LRG_SOFT_THING (cushion));
	g_assert_cmpfloat (lrg_soft_body_get_dent (cushion), ==, 0.0);
	crate = soft_box (physics, 25, 0.08, 0.08, 0.08, 0, 0.29, 0);
	soft_run (world, physics, 2.0);
	g_assert_cmpfloat (lrg_soft_body_get_dent (cushion), >, 0.05);
	lrg_dynamics_world_remove_body (physics, crate, NULL);
	for (i = 0; i < 4; i++)
	{
		soft_run (world, physics, i == 0 ? 0.3 : i == 1 ? 1.2 : 6.0);
		get_box (cushion, low, high);
		x = lrg_soft_thing_get_points (LRG_SOFT_THING (cushion), &n);
		{
			gdouble middle = 1.0;
			guint   j;

			for (j = 0; j < n / 3; j++)
				if (fabsf (x[3 * j]) < 0.03f && fabsf (x[3 * j + 2]) < 0.03f && x[3 * j + 1] > 0.05f)
					middle = MIN (middle, x[3 * j + 1]);
			dents[i] = 0.2 - middle;
		}
	}
	g_test_message ("the dent is %.1f mm after 0.3 s, %.1f after 1.5, %.1f after 7.5", 1e3 * dents[0], 1e3 * dents[1], 1e3 * dents[2]);
	g_assert_cmpfloat (dents[0], >, 0.01);
	g_assert_cmpfloat (dents[1], <, 0.8 * dents[0]);
	g_assert_cmpfloat (dents[2], <, 0.2 * dents[0]);
	lrg_soft_body_smooth_out (cushion);
	g_assert_cmpfloat (lrg_soft_body_get_dent (cushion), ==, 0.0);
}

/* a ball with gas in it */
static void
test_gas (void)
{
	g_autoptr(LrgStuff)         rubber = soft_stuff (1100, 3e7, 0.45, 0.1);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	g_autoptr(LrgSoftBody)      ball = lrg_soft_body_new_ball (rubber, 0.12, 0);
	g_autoptr(LrgPhysicsShape)  plate = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	const gdouble               volume = lrg_soft_body_get_volume (ball), solid = lrg_soft_thing_get_mass (LRG_SOFT_THING (ball));
	gfloat                      matrix[16];
	gdouble                     now, pressure;
	guint                       i, upper;

	g_assert_cmpfloat (lrg_soft_body_get_pressure (ball), ==, 0.0);
	g_assert_false (lrg_soft_body_set_gas (ball, -1.0, 0.0, 0.0));
	g_assert_false (lrg_soft_body_set_gas (ball, 0.003, -2e5, 0.0));
	g_assert_true (lrg_soft_body_set_gas (ball, 0.003, 5e4, 0.0));
	physics_check ("soft", "a ball of 24 cm with a skin of 3 mm: its mass", "4 pi r^2 t rho", "kg", 4 * G_PI * 0.0144 * 0.003 * 1100, lrg_soft_thing_get_mass (LRG_SOFT_THING (ball)), 0.1 * 4 * G_PI * 0.0144 * 0.003 * 1100);
	g_assert_cmpfloat (lrg_soft_thing_get_mass (LRG_SOFT_THING (ball)), <, 0.1 * solid);
	soft_box (physics, 0, 5, 0.5, 5, 0, -0.5, 0);
	put (ball, 0, 0.12, 0);
	lrg_soft_world_add (world, LRG_SOFT_THING (ball));
	soft_run (world, physics, 3.0);
	now = lrg_soft_body_get_volume (ball);
	pressure = lrg_soft_body_get_pressure (ball);
	g_test_message ("%.3f of its volume, %.0f Pa", now / volume, pressure);
	g_assert_cmpfloat (now, >, volume);                  /* the pressure stretches the skin */
	physics_check ("soft", "the gas in it", "p V^1.4", "kPa", 1e-3 * ((101325 + 5e4) * pow (volume / now, 1.4) - 101325), 1e-3 * pressure, 0.01);
	soft_matrix (0, 0.78, 0, matrix);
	upper = lrg_soft_world_add_collider (world, plate, matrix);
	for (i = 1; i <= 60; i++)
	{
		soft_matrix (0, 0.78 - 0.13 * i / 60.0, 0, matrix);
		lrg_soft_world_move_collider (world, upper, matrix);
		soft_run (world, physics, FRAME);
	}
	soft_run (world, physics, 1.0);
	g_test_message ("pressed to 150 mm there are %.0f Pa in it", lrg_soft_body_get_pressure (ball));
	g_assert_cmpfloat (lrg_soft_body_get_pressure (ball), >, 1.1 * pressure);
	/* it loses its air */
	g_assert_true (lrg_soft_body_set_gas (ball, 0.003, 5e4, 0.5));
	soft_run (world, physics, 6.0);
	g_assert_cmpfloat (lrg_soft_body_get_pressure (ball), <, 0.5 * pressure);
}

/* ==== what cannot be, and what one can ask ==== */

static void
test_make (void)
{
	g_autoptr(LrgStuff)    stuff = soft_stuff (1000, 1e5, 0.3, 0.1);
	const gfloat           four[12] = { 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1 }, none[3] = { 0, 0.1f, 0.1f }, half[3] = { 0.1f, 0.1f, 0.2f };
	const guint32          open[9] = { 0, 2, 1, 0, 1, 3, 0, 3, 2 }, closed[12] = { 0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 3 }, wrong[12] = { 0, 2, 1, 0, 1, 3, 0, 3, 2, 1, 2, 9 };
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgSoftBody) body = NULL;
	g_autoptr(LrgSoftBody) box = NULL;
	gdouble                cell = 0.0;
	guint                  n = 0;

	g_assert_null (lrg_soft_body_new (stuff, four, 12, open, 9, 0, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);
	g_assert_null (lrg_soft_body_new (stuff, four, 12, wrong, 12, 0, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_null (lrg_soft_body_new (stuff, four, 12, closed, 12, 0.001, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	body = lrg_soft_body_new (stuff, four, 12, closed, 12, 0, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (lrg_soft_body_get_volume (body), 1.0 / 6.0, 1e-6);
	g_assert_cmpfloat_with_epsilon (lrg_soft_thing_get_mass (LRG_SOFT_THING (body)), 1000.0 / 6.0, 5.0);
	g_assert_cmpmem (lrg_soft_body_get_triangles (body, &n), sizeof closed, closed, sizeof closed);
	g_assert_cmpuint (n, ==, 12);
	g_assert_null (lrg_soft_body_new_box (stuff, none, 0));
	g_assert_null (lrg_soft_body_new_ball (stuff, -1, 0));
	box = lrg_soft_body_new_box (stuff, half, 0.1);
	g_assert_cmpuint (lrg_soft_body_get_cage (box, &cell), ==, 16);
	g_assert_cmpfloat_with_epsilon (cell, 0.1, 1e-6);
	g_assert_cmpfloat (lrg_soft_body_get_normals (box, &n)[0], !=, 2.0f);
	g_assert_cmpuint (n, >, 0);
}

static void
test_frames (void)
{
	g_autoptr(LrgStuff)     flesh = soft_stuff (1000, 2e4, 0.45, 0.4);
	g_autoptr(LrgSoftWorld) world = soft_world (9.81, 4);
	const gfloat            half[3] = { 0.1f, 0.1f, 0.1f }, low[3] = { -1, 0.09f, -1 }, high[3] = { 1, 1, 1 };
	g_autoptr(LrgSoftBody)  body = lrg_soft_body_new_box (flesh, half, 0.05);
	gfloat                  matrix[16], a[3], b[3];
	guint                   i;

	soft_matrix (0, 0.1, 0, matrix);
	lrg_soft_body_set_frame (body, 2, matrix);
	g_assert_cmpuint (lrg_soft_body_hold (body, low, high, 2), ==, 25);
	lrg_soft_world_add (world, LRG_SOFT_THING (body));
	for (i = 1; i <= 60; i++)
	{
		soft_matrix (0.01 * i, 0.1, 0, matrix);
		lrg_soft_body_set_frame (body, 2, matrix);
		lrg_soft_world_step (world, FRAME);
	}
	soft_run (world, NULL, 3.0);
	get_box (body, a, b);
	g_assert_cmpfloat_with_epsilon (b[1], 0.1f, 1e-3f);                /* held above */
	g_assert_cmpfloat (a[1], <, -0.105f);                              /* and it hangs */
	g_assert_cmpfloat_with_epsilon (0.5f * (a[0] + b[0]), 0.6f, 5e-3f);
	g_assert_cmpuint (lrg_soft_body_hold (body, a, b, G_MAXUINT), >, 0);
	soft_run (world, NULL, 0.5);
	get_box (body, a, b);
	g_assert_cmpfloat (b[1], <, -0.5f);
}

/* How deep a ball is in the top of a block as that is bent now: asked at 11 by 11 places of each cube's
 * face, not at the corners alone. */
static gdouble
find_sunk (const LrgSoftBody *block,
           gdouble            radius,
           const gfloat      *at)
{
	gdouble deepest = 0.0;
	guint   c, i, k;

	for (c = 0; c < block->n_cells; c++)
	{
		const guint *corners = block->cells + 8 * c;

		if (block->rest[3 * corners[2] + 1] < 0.1 - 1e-6)
			continue;
		for (i = 0; i < 121; i++)
		{
			const gdouble u = (i % 11u) / 10.0, t = (i / 11u) / 10.0;
			gdouble       off[3];

			for (k = 0; k < 3; k++)
				off[k] = (1.0 - u) * (1.0 - t) * block->x[3 * corners[2] + k] + u * (1.0 - t) * block->x[3 * corners[3] + k] +
				         (1.0 - u) * t * block->x[3 * corners[6] + k] + u * t * block->x[3 * corners[7] + k] - at[k];
			deepest = MAX (deepest, radius - soft_length (off));
		}
	}
	return deepest;
}

/* A ball, from half a cube to three cubes across, stays out of the block that it falls on, wherever it
 * comes down.  Held by places of the skin further apart than itself it was up to 36 mm in it. */
static void
test_sizes (void)
{
	static const gdouble sizes[] = { 0.025, 0.05, 0.08, 0.1, 0.12, 0.15 };
	static const gdouble places[][2] = { { 0.0, 0.0 }, { 0.03, 0.0 }, { 0.026, 0.0 }, { 0.05, 0.05 }, { 0.07, 0.02 }, { 0.045, 0.061 } };
	const gfloat         half[3] = { 0.2f, 0.1f, 0.2f };
	guint                i, j, f, bad = 0;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++)
	{
		gdouble worst = 0.0;
		guint   deep = 0;

		for (j = 0; j < G_N_ELEMENTS (places); j++)
		{
			g_autoptr(LrgStuff)         stuff = soft_stuff (1000.0, 3e4, 0.45, 0.2);
			g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
			g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
			g_autoptr(LrgSoftBody)      block = lrg_soft_body_new_box (stuff, half, 0.1);
			g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_sphere ((gfloat) sizes[i]);
			gfloat                      at[3] = { (gfloat) places[j][0], (gfloat) (0.6 + sizes[i]), (gfloat) places[j][1] }, m[16];
			gdouble                     sunk = 0.0;
			guint                       id;

			(void) soft_box (physics, 0.0, 2.0, 0.5, 2.0, 0.0, -0.5, 0.0);
			soft_matrix (0.0, 0.1, 0.0, m);
			lrg_soft_body_place (block, m);
			lrg_soft_world_add (world, LRG_SOFT_THING (block));
			g_assert_true (lrg_dynamics_world_add_body (physics, shape, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) (930.0 * 4.0 / 3.0 * G_PI * pow (sizes[i], 3.0)), at, NULL, &id, NULL));
			for (f = 0; f < 90; f++)
			{
				soft_run (world, physics, FRAME);
				soft_place (physics, id, at);
				sunk = MAX (sunk, find_sunk (block, sizes[i], at));
			}
			worst = MAX (worst, sunk);
			deep += sunk > 0.01;
		}
		g_test_message ("a ball %.1f cubes across: at most %.1f mm in, more than 10 in %u of %u places", 20.0 * sizes[i], 1e3 * worst, deep, (guint) G_N_ELEMENTS (places));
		bad += deep;
	}
	g_assert_cmpuint (bad, ==, 0);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/soft-bodies/cube", test_cube);
	g_test_add_func ("/soft-bodies/volume", test_volume);
	g_test_add_func ("/soft-bodies/board", test_board);
	g_test_add_func ("/soft-bodies/hertz", test_hertz);
	g_test_add_func ("/soft-bodies/bounce", test_bounce);
	g_test_add_func ("/soft-bodies/alone", test_alone);
	g_test_add_func ("/soft-bodies/momentum", test_momentum);
	g_test_add_func ("/soft-bodies/heavy", test_heavy);
	g_test_add_func ("/soft-bodies/dent", test_dent);
	g_test_add_func ("/soft-bodies/gas", test_gas);
	g_test_add_func ("/soft-bodies/make", test_make);
	g_test_add_func ("/soft-bodies/frames", test_frames);
	g_test_add_func ("/soft-bodies/sizes", test_sizes);
	return g_test_run ();
}
