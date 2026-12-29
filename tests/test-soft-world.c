/* test-soft-world.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftWorld: rods, soft bodies, cloth, ropes and bodies that touch each other; wind;
 * threads that change nothing; what is saved and goes on.
 */

#include "lrg-soft-test.h"

static gdouble
lowest (LrgSoftThing *thing)
{
	gfloat low[3], high[3];

	g_assert_true (lrg_soft_thing_get_bounds (thing, low, high));
	return low[1];
}

/* a rod slides down a slope, and holds on a gentler one */
static void
test_slope (void)
{
	guint i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgStuff)         stuff = soft_stuff (1000, 1e8, 0.3, 0.3);
		g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
		g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
		g_autoptr(LrgSoftRods)      rods = lrg_soft_rods_new (stuff);
		g_autoptr(LrgPhysicsShape)  slope = lrg_physics_shape_new_box (20, 0.5f, 5);
		const gdouble               tilt = i == 0 ? 0.6 : 0.3;
		const gfloat                turn[4] = { 0, 0, (gfloat) sin (-0.5 * tilt), (gfloat) cos (0.5 * tilt) };
		const gfloat                at[3] = { (gfloat) (-0.5 * sin (tilt)), (gfloat) (-0.5 * cos (tilt)), 0 };
		gfloat                      points[6 * 3], r = 0.01f, low[3], high[3];
		gdouble                     from, to;
		guint                       id, j;

		lrg_dynamics_world_add_body (physics, slope, LRG_DYNAMICS_BODY_STATIC, 0, at, turn, &id, NULL);
		lrg_soft_world_set_friction (world, 0.45, 0.4);
		/* along the slope, so that it does not roll */
		for (j = 0; j < 6; j++)
		{
			points[3 * j] = (gfloat) (0.1 * j * cos (tilt) + 0.0101 * sin (tilt));
			points[3 * j + 1] = (gfloat) (-0.1 * j * sin (tilt) + 0.0101 * cos (tilt));
			points[3 * j + 2] = 0;
		}
		lrg_soft_rods_add (rods, points, 6, &r, 1);
		lrg_soft_world_add (world, LRG_SOFT_THING (rods));
		lrg_soft_thing_get_bounds (LRG_SOFT_THING (rods), low, high);
		from = low[0];
		soft_run (world, physics, 1.0);
		lrg_soft_thing_get_bounds (LRG_SOFT_THING (rods), low, high);
		to = low[0];
		if (i == 0)
			physics_check ("soft", "a rod on a slope of 0.6 rad with 0.4 of friction: its way after a second", "g (sin a - f cos a) t^2 / 2", "m", 0.5 * 9.81 * (sin (tilt) - 0.4 * cos (tilt)), (to - from) / cos (tilt), 0.03);
		else
			physics_check ("soft", "and on one of 0.3 rad with 0.45 at rest", "it stays", "mm", 0.0, 1e3 * (to - from), 0.5);
	}
}

/* a crate on three rods that lie across two beams */
static void
test_crate_on_rods (void)
{
	g_autoptr(LrgStuff)         steel = soft_stuff (7850, 2.1e11, 0.29, 0.5);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	g_autoptr(LrgSoftRods)      rods = lrg_soft_rods_new (steel);
	const guint                 crate = soft_box (physics, 60, 0.15, 0.15, 0.3, 0.5, 0.72, 0);
	gfloat                      points[3 * 21], r = 0.006f, at[3], v[3];
	guint                       i, j;

	soft_box (physics, 0, 0.05, 0.25, 0.5, -0.0, 0.25, 0);
	soft_box (physics, 0, 0.05, 0.25, 0.5, 1.0, 0.25, 0);
	for (j = 0; j < 3; j++)
	{
		for (i = 0; i < 21; i++)
		{
			points[3 * i] = 0.055f * (gfloat) i - 0.05f;
			points[3 * i + 1] = 0.506f;
			points[3 * i + 2] = 0.2f * ((gfloat) j - 1.0f);
		}
		lrg_soft_rods_add (rods, points, 21, &r, 1);
	}
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	soft_run (world, physics, 5.0);
	soft_place (physics, crate, at);
	lrg_dynamics_world_get_linear_velocity (physics, crate, v, NULL);
	g_test_message ("60 kg on three rods of 12 mm over 0.9 m: they sag by %.1f mm, it moves at %.4f m/s", 1e3 * (0.512 - (at[1] - 0.15)), v[1]);
	/* between a load in the middle and one that is spread over 0.3 m: P L^3 / 48 E I */
	{
		const gdouble sag = 60 * 9.81 / 3 * pow (0.9, 3) / (48 * 2.1e11 * 0.25 * G_PI * pow (0.006, 4));

		g_assert_cmpfloat (0.512 - (at[1] - 0.15), <, 1.05 * sag);
		g_assert_cmpfloat (0.512 - (at[1] - 0.15), >, 0.5 * sag);
	}
	g_assert_cmpfloat (fabs (v[1]), <, 0.02);
}

/* four legs of a table that are bars, each clamped to the top */
static void
test_table (void)
{
	g_autoptr(LrgStuff)         wood = soft_stuff (600, 1e10, 0.3, 0.3);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	g_autoptr(LrgSoftRods)      legs = lrg_soft_rods_new (wood);
	const guint                 top = soft_box (physics, 200, 0.5, 0.02, 0.3, 0, 0.72, 0);
	const gfloat                push[3] = { 100, 0, 0 };
	gfloat                      at[3], r = 0.015f;
	guint                       i, j;
	LrgSoftReport               report;

	lrg_soft_world_add (world, LRG_SOFT_THING (legs));
	for (i = 0; i < 4; i++)
	{
		gfloat points[3 * 8];

		for (j = 0; j < 8; j++)
		{
			points[3 * j] = i % 2 == 0 ? -0.45f : 0.45f;
			points[3 * j + 1] = 0.1f * (gfloat) j;
			points[3 * j + 2] = i < 2 ? -0.25f : 0.25f;
		}
		lrg_soft_rods_add (legs, points, 8, &r, 1);
		lrg_soft_rods_hold (legs, i, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
		g_assert_true (lrg_soft_rods_hold_body (legs, i, LRG_SOFT_END_FAR, LRG_SOFT_HOLD_CLAMPED, top));
	}
	soft_run (world, physics, 2.0);
	lrg_soft_world_get_report (world, &report);
	g_assert_cmpuint (report.n_rounds, ==, 0);         /* strands on one body are solved at once */
	for (i = 0; i < 300; i++)
	{
		lrg_dynamics_world_apply_force (physics, top, push, NULL);
		soft_run (world, physics, FRAME);
	}
	soft_place (physics, top, at);
	{
		/* four bars held level at both ends give by F L^3 / 12 E I each, more by what they
		 * carry: 1 / (1 - P / P_critical) nearly, with pi^2 E I / L^2 for each */
		const gdouble stiff = 1e10 * 0.25 * G_PI * pow (0.015, 4);
		const gdouble way = 100 * pow (0.7, 3) / (4 * 12 * stiff) / (1 - 200 * 9.81 / (4 * G_PI * G_PI * stiff / 0.49));

		physics_check ("soft", "a table of 200 kg on four legs of 3 cm, pushed by 100 N", "F L^3 / 48 E I / (1 - P / Euler's load)", "mm", 1e3 * way, 1e3 * at[0], 0.05 * 1e3 * way);
	}
}

/* rods in a heap: none goes through another */
static void
test_heap (void)
{
	g_autoptr(LrgStuff)         stuff = soft_stuff (1000, 1e7, 0.3, 0.3);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	g_autoptr(LrgSoftRods)      rods = lrg_soft_rods_new (stuff);
	const gfloat                r = 0.02f;
	const gfloat               *x;
	guint                       i, j, first, n;
	gdouble                     upper = 0.0, lower = 0.0;

	soft_box (physics, 0, 5, 0.5, 5, 0, -0.5, 0);
	for (j = 0; j < 6; j++)
	{
		gfloat points[3 * 9];

		for (i = 0; i < 9; i++)
		{
			const gfloat along = 0.1f * ((gfloat) i - 4.0f);

			points[3 * i] = j % 2 == 0 ? along : 0.2f * (gfloat) (j / 2) - 0.2f;
			points[3 * i + 2] = j % 2 == 0 ? 0.2f * (gfloat) (j / 2) - 0.2f : along;
			points[3 * i + 1] = j % 2 == 0 ? 0.021f : 0.08f;
		}
		lrg_soft_rods_add (rods, points, 9, &r, 1);
	}
	lrg_soft_thing_set_touches (LRG_SOFT_THING (rods), TRUE, TRUE);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	soft_run (world, physics, 3.0);
	x = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), NULL);
	for (j = 0; j < 6; j++)
	{
		lrg_soft_rods_get_strand (rods, j, &first, &n);
		/* the middle, where they cross */
		if (j % 2 == 0)
			lower += x[3 * (first + n / 2) + 1] / 3;
		else
			upper += x[3 * (first + n / 2) + 1] / 3;
	}
	g_test_message ("the lower ones lie at %.1f mm, the upper ones at %.1f mm", 1e3 * lower, 1e3 * upper);
	g_assert_cmpfloat_with_epsilon (lower, 0.02, 0.002);
	g_assert_cmpfloat (upper, >, 0.055);
}

/* cloth on a soft ball, a rope over a rod, a rod on a cushion, a ball on a cushion */
static void
test_each_other (void)
{
	g_autoptr(LrgStuff)         foam = soft_stuff (50, 5e4, 0.2, 0.4);
	g_autoptr(LrgStuff)         steel = soft_stuff (7850, 2.1e11, 0.29, 0.5);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	const gfloat                half[3] = { 0.2f, 0.1f, 0.2f }, origin[3] = { -0.3f, 0.35f, -0.3f }, u[3] = { 0.04f, 0, 0 }, v[3] = { 0, 0, 0.04f };
	g_autoptr(LrgSoftBody)      cushion = lrg_soft_body_new_box (foam, half, 0.05);
	g_autoptr(LrgSoftBody)      ball = lrg_soft_body_new_ball (foam, 0.08, 0);
	g_autoptr(LrgSoftRods)      rods = lrg_soft_rods_new (steel);
	g_autoptr(LrgCloth)         cloth = lrg_cloth_new ();
	g_autoptr(LrgRope)          rope = lrg_rope_new (16, 1.2f);
	const gfloat                left[3] = { -0.4f, 1.0f, 2 }, right[3] = { 0.4f, 1.0f, 2 }, r = 0.01f;
	gfloat                      points[3 * 9], matrix[16], low[3], high[3];
	const gfloat               *x;
	guint                       i, n;

	soft_box (physics, 0, 5, 0.5, 5, 0, -0.5, 0);
	soft_matrix (0, 0.1, 0, matrix);
	lrg_soft_body_place (cushion, matrix);
	soft_matrix (1, 0.29, 0, matrix);
	lrg_soft_world_add (world, LRG_SOFT_THING (cushion));
	/* a rod across the rope, held at both ends */
	for (i = 0; i < 9; i++)
	{
		points[3 * i] = 0;
		points[3 * i + 1] = 0.85f;
		points[3 * i + 2] = 1.8f + 0.05f * (gfloat) i;
	}
	lrg_soft_rods_add (rods, points, 9, &r, 1);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_FAR, LRG_SOFT_HOLD_CLAMPED, 0);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	lrg_rope_set_anchors (rope, left, right);
	{
		/* begun above it */
		gfloat a[3] = { -0.4f, 1.6f, 2 }, b[3] = { 0.4f, 1.6f, 2 };

		lrg_rope_reset (rope);
		lrg_rope_set_anchors (rope, a, b);
	}
	g_assert_true (lrg_cloth_set_grid (cloth, 16, 16, origin, u, v, NULL));
	lrg_soft_world_add_cloth (world, cloth);
	lrg_soft_world_add_rope (world, rope, 0.2, 0.01);
	for (i = 0; i < 240; i++)
	{
		gfloat a[3] = { -0.4f, MAX (1.6f - 0.02f * (gfloat) i, 0.95f), 2 }, b[3] = { 0.4f, MAX (1.6f - 0.02f * (gfloat) i, 0.95f), 2 };

		lrg_rope_set_anchors (rope, a, b);
		soft_run (world, physics, FRAME);
		lrg_cloth_step (cloth, (gfloat) FRAME);
		lrg_rope_step (rope, (gfloat) FRAME);
	}
	x = lrg_cloth_get_positions (cloth, &n);
	{
		gdouble middle = x[3 * (16 * 8 + 8) + 1], edge = x[1];

		g_test_message ("the cloth lies at %.3f m on the cushion, its corner hangs at %.3f m", middle, edge);
		g_assert_cmpfloat (middle, >, 0.18);
		g_assert_cmpfloat (middle, <, 0.22);
		g_assert_cmpfloat (edge, <, middle);
	}
	x = lrg_rope_get_points (rope, &n);
	g_test_message ("the rope hangs at %.3f m on the rod at 0.85 m", x[3 * 8 + 1]);
	g_assert_cmpfloat (x[3 * 8 + 1], >, 0.84);
	g_assert_true (lrg_soft_world_remove_cloth (world, cloth));
	g_assert_false (lrg_soft_world_remove_cloth (world, cloth));
	g_assert_true (lrg_soft_world_remove_rope (world, rope));
	g_assert_false (lrg_soft_world_remove_rope (world, rope));
	/* a ball onto the cushion, both soft */
	soft_matrix (0, 0.3, 0, matrix);
	lrg_soft_body_place (ball, matrix);
	lrg_soft_world_add (world, LRG_SOFT_THING (ball));
	soft_run (world, physics, 4.0);
	lrg_soft_thing_get_bounds (LRG_SOFT_THING (ball), low, high);
	g_test_message ("the ball lies from %.3f to %.3f m", low[1], high[1]);
	g_assert_cmpfloat (low[1], >, 0.15);
	g_assert_cmpfloat (low[1], <, 0.21);
	/* and a rod, onto the cushion: shorter than that, for from its rim it slips and tips over */
	g_assert_true (lrg_soft_world_remove (world, LRG_SOFT_THING (ball)));
	for (i = 0; i < 9; i++)
	{
		points[3 * i] = 0;
		points[3 * i + 1] = 0.22f;
		points[3 * i + 2] = -0.12f + 0.03f * (gfloat) i;
	}
	n = lrg_soft_rods_add (rods, points, 9, &r, 1);
	soft_run (world, physics, 2.0);
	{
		guint first;

		lrg_soft_rods_get_strand (rods, n, &first, NULL);
		x = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), NULL);
		g_test_message ("the rod lies at %.3f m", x[3 * (first + 4) + 1]);
		g_assert_cmpfloat (x[3 * (first + 4) + 1], >, 0.20);
		g_assert_cmpfloat (x[3 * (first + 4) + 1], <, 0.215);
	}
}

/* a strand falls in on itself and stays above itself */
static void
test_itself (void)
{
	g_autoptr(LrgStuff)    jelly = soft_stuff (1000, 2e4, 0.45, 0.4);
	g_autoptr(LrgSoftWorld) world = soft_world (9.81, 4);
	g_autoptr(LrgPhysicsShape) floor = lrg_physics_shape_new_box (5, 0.5f, 5);
	const gfloat           half[3] = { 0.05f, 0.05f, 0.05f };
	g_autoptr(LrgSoftBody) block = lrg_soft_body_new_box (jelly, half, 0);
	gfloat                 matrix[16];

	soft_matrix (0, -0.5, 0, matrix);
	lrg_soft_world_add_collider (world, floor, matrix);
	soft_matrix (0, 0.06, 0, matrix);
	lrg_soft_body_place (block, matrix);
	lrg_soft_thing_set_touches (LRG_SOFT_THING (block), TRUE, TRUE);
	lrg_soft_world_add (world, LRG_SOFT_THING (block));
	soft_run (world, NULL, 2.0);
	g_assert_cmpfloat (fabs (lowest (LRG_SOFT_THING (block))), <, 0.002);
	/* and one that touches nothing falls through */
	lrg_soft_thing_set_touches (LRG_SOFT_THING (block), FALSE, FALSE);
	lrg_soft_thing_wake (LRG_SOFT_THING (block));
	soft_run (world, NULL, 0.5);
	g_assert_cmpfloat (lowest (LRG_SOFT_THING (block)), <, -0.5);
}

/* height above 0 counts */
static gdouble
all_energy (LrgSoftThing *thing,
            gdouble       mass)
{
	const gfloat *x;
	gdouble       moving, strained, high = 0.0;
	guint         n, i;

	lrg_soft_thing_get_energy (thing, &moving, &strained);
	x = lrg_soft_thing_get_points (thing, &n);
	if (LRG_IS_SOFT_BODY (thing))
	{
		gfloat place[16];

		lrg_soft_body_get_place (LRG_SOFT_BODY (thing), place);
		return moving + strained + mass * 9.81 * place[13];
	}
	/* a bar of even pieces */
	for (i = 1; i < n; i += 3)
		high += x[i] * (i == 1 || i + 3 > n ? 0.5 : 1.0) / (n / 3 - 1.0);
	return moving + strained + mass * 9.81 * high;
}

/* A bar and a block fall askew onto the floor, bounce, slide and roll, with nothing that
 * takes their energy but the solver itself: they never have more than at first. */
static void
test_no_energy (void)
{
	const gdouble stiff[6] = { 1e6, 1e8, 2.1e11, 1e5, 2e6, 1e9 };
	const guint   steps[3] = { 1, 4, 16 };
	guint         e, s, f, i;
	gdouble       worst = 0.0;
	LrgSoftReport report;

	for (e = 0; e < 6; e++)
		for (s = 0; s < 3; s++)
			for (f = 0; f < 2; f++)
			{
				g_autoptr(LrgStuff)        stuff = soft_stuff (e < 3 ? 7850 : 1000, stiff[e], 0.3, 0.0);
				g_autoptr(LrgSoftWorld)    world = soft_world (9.81, steps[s]);
				g_autoptr(LrgPhysicsShape) floor = lrg_physics_shape_new_box (5, 0.5f, 5);
				g_autoptr(LrgSoftThing)    thing = NULL;
				gfloat                     matrix[16], points[27];
				const gfloat               r = 0.01f, half[3] = { 0.06f, 0.04f, 0.05f }, turn[4] = { 0.2f, 0.1f, 0.3f, 0.92736f }, one[3] = { 1, 1, 1 }, at[3] = { 0, 0.4f, 0 };
				gdouble                    first, most = 0.0, least = 1.0, mass;

				soft_matrix (0, -0.5, 0, matrix);
				lrg_soft_world_add_collider (world, floor, matrix);
				if (f == 1)
					lrg_soft_world_set_friction (world, 0, 0);
				if (e < 3)
				{
					thing = LRG_SOFT_THING (lrg_soft_rods_new (stuff));
					for (i = 0; i < 9; i++)
					{
						points[3 * i] = 0.045f * (gfloat) i;
						points[3 * i + 1] = 0.3f + 0.02f * (gfloat) i;
						points[3 * i + 2] = 0;
					}
					lrg_soft_rods_add (LRG_SOFT_RODS (thing), points, 9, &r, 1);
				}
				else
				{
					thing = LRG_SOFT_THING (lrg_soft_body_new_box (stuff, half, 0.03));
					lrg_math3d_compose_quat (at, turn, one, matrix);
					lrg_soft_body_place (LRG_SOFT_BODY (thing), matrix);
				}
				lrg_soft_world_add (world, thing);
				mass = lrg_soft_thing_get_mass (thing);
				lrg_soft_world_step (world, FRAME);
				first = all_energy (thing, mass);
				for (i = 0; i < 180; i++)
				{
					lrg_soft_world_step (world, FRAME);
					most = MAX (most, all_energy (thing, mass));
					lrg_soft_world_get_report (world, &report);
					least = MIN (least, report.stiffness);
				}
				worst = MAX (worst, most / first);
				/* it says when it takes something for softer than it is */
				g_assert_true (e == 5 ? least < 1.0 : least == 1.0);
				if (most > 1.005 * first)
					g_test_message ("stiffness %u, %u substeps, friction %u: %.4f J of %.4f J", e, steps[s], f, most, first);
				g_assert_cmpfloat (most, <, 1.02 * first);
			}
	physics_check ("soft", "bars and blocks that fall askew and tumble, undamped: the most they ever have, by what they had", "no more than at first", "1", 1.0, MAX (worst, 1.0), 0.01);
}

static void
blow (const gfloat *points,
      gfloat       *velocities,
      guint         n_floats,
      gpointer      user_data)
{
	guint i;

	(void) points;
	(*(guint *) user_data)++;
	for (i = 0; i < n_floats; i += 3)
		velocities[i] = 5.0f;
}

static void
rub (LrgSoftThing *thing,
     LrgSoftThing *other,
     guint         body,
     gdouble      *out_at_rest,
     gdouble      *out_sliding,
     gpointer      user_data)
{
	g_assert_nonnull (thing);
	g_assert_null (other);
	(void) body;
	*out_at_rest = *out_sliding = 0.0;
	(*(guint *) user_data)++;
}

static void
test_wind (void)
{
	g_autoptr(LrgStuff)        hair = soft_stuff (1320, 4e9, 0.35, 0.3);
	g_autoptr(LrgSoftWorld)    world = lrg_soft_world_new ();
	g_autoptr(LrgSoftRods)     rods = lrg_soft_rods_new (hair);
	g_autoptr(LrgPhysicsShape) head = lrg_physics_shape_new_capsule (0.1f, 0.05f);
	gfloat                     points[3 * 21] = { 0.0f }, r = 4e-5f, matrix[16], low[3], high[3];
	const gfloat               wind[3] = { 0, 0, 5 };
	guint                      i, asked = 0, rubbed = 0, substeps, rounds;

	lrg_soft_world_set_quality (world, 5, 70);
	lrg_soft_world_get_quality (world, &substeps, &rounds);
	g_assert_cmpuint (substeps, ==, 5);
	g_assert_cmpuint (rounds, ==, 70);
	lrg_soft_world_set_laws (world, 1.0, 0.0, 0.0);
	for (i = 0; i < 21; i++)
		points[3 * i + 1] = -0.01f * (gfloat) i;
	lrg_soft_rods_add (rods, points, 21, &r, 1);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	lrg_soft_world_set_air (world, 1.2, wind);
	soft_run (world, NULL, 2.0);
	lrg_soft_thing_get_bounds (LRG_SOFT_THING (rods), low, high);
	g_test_message ("a hair of 20 cm in a wind of 5 m/s goes aside by %.3f m", high[2]);
	g_assert_cmpfloat (high[2], >, 0.1f);
	lrg_soft_world_set_air_func (world, blow, &asked, NULL);
	soft_run (world, NULL, 2.0);
	g_assert_cmpuint (asked, ==, 120);
	lrg_soft_thing_get_bounds (LRG_SOFT_THING (rods), low, high);
	g_assert_cmpfloat (high[0], >, 0.1f);
	g_assert_cmpfloat (high[2], <, 0.05f);
	/* no air for it: it swings, less and less, and hangs */
	lrg_soft_rods_set_drag (rods, 0.0);
	soft_run (world, NULL, 6.0);
	lrg_soft_thing_get_bounds (LRG_SOFT_THING (rods), low, high);
	g_assert_cmpfloat (high[0], <, 0.05f);
	/* a head moves into it from the side, and it stays outside */
	lrg_soft_world_set_friction_func (world, rub, &rubbed, NULL);
	soft_matrix (-0.3, -0.15, 0, matrix);
	i = lrg_soft_world_add_collider (world, head, matrix);
	for (substeps = 1; substeps <= 60; substeps++)
	{
		soft_matrix (-0.3 + 0.004 * substeps, -0.15, 0, matrix);
		g_assert_true (lrg_soft_world_move_collider (world, i, matrix));
		lrg_soft_world_step (world, FRAME);
	}
	{
		const gfloat *x = lrg_soft_thing_get_points (LRG_SOFT_THING (rods), NULL);

		for (i = 1; i < 21; i++)
		{
			const gdouble y = MAX (fabs (x[3 * i + 1] + 0.15) - 0.05, 0.0);

			g_assert_cmpfloat (sqrt (pow (x[3 * i] + 0.06, 2) + y * y + pow (x[3 * i + 2], 2)), >, 0.0995);
		}
	}
	g_assert_cmpuint (rubbed, ==, 1);
}

/* everything at once, with a number of threads */
static guint64
play (guint            threads,
      guint            frames,
      gdouble         *out_ms,
      LrgStateBuffer  *keep,
      guint            keep_at)
{
	g_autoptr(LrgStuff)         foam = soft_stuff (50, 5e4, 0.2, 0.3);
	g_autoptr(LrgStuff)         hair = soft_stuff (1320, 4e9, 0.35, 0.3);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	g_autoptr(LrgSoftRods)      rods = lrg_soft_rods_new (hair);
	g_autoptr(LrgStateBuffer)   buffer = lrg_state_buffer_new ();
	const gfloat                half[3] = { 0.2f, 0.05f, 0.2f }, r = 1e-4f;
	LrgSoftBody                *cushions[4];
	guint                       crates[4], i, j;
	gint64                      before;
	guint64                     sum;

	lrg_soft_world_set_threads (world, threads);
	soft_box (physics, 0, 5, 0.5, 5, 0, -0.5, 0);
	for (i = 0; i < 4; i++)
	{
		gfloat matrix[16];

		cushions[i] = lrg_soft_body_new_box (foam, half, 0.1);
		soft_matrix (0.6 * i, 0.055, 0, matrix);
		lrg_soft_body_place (cushions[i], matrix);
		lrg_soft_world_add (world, LRG_SOFT_THING (cushions[i]));
		crates[i] = soft_box (physics, 2.0 + 3.0 * i, 0.1, 0.1, 0.1, 0.6 * i + 0.02, 0.4, 0.01);
	}
	for (i = 0; i < 60; i++)
	{
		gfloat points[3 * 12];

		for (j = 0; j < 12; j++)
		{
			points[3 * j] = 0.02f * (gfloat) i + 0.01f * sinf ((gfloat) j);
			points[3 * j + 1] = 1.0f - 0.02f * (gfloat) j;
			points[3 * j + 2] = 0.01f * cosf ((gfloat) j) + 0.001f * (gfloat) i;
		}
		lrg_soft_rods_add (rods, points, 12, &r, 1);
		lrg_soft_rods_hold (rods, i, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	}
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	before = g_get_monotonic_time ();
	for (i = 0; i < frames; i++)
	{
		if (keep != NULL && i == keep_at)
		{
			for (j = 0; j < 4; j++)
				lrg_soft_thing_save_state (LRG_SOFT_THING (cushions[j]), keep);
			lrg_soft_thing_save_state (LRG_SOFT_THING (rods), keep);
			lrg_state_buffer_rewind (keep);
			for (j = 0; j < 4; j++)
				g_assert_true (lrg_soft_thing_load_state (LRG_SOFT_THING (cushions[j]), keep, NULL));
			g_assert_true (lrg_soft_thing_load_state (LRG_SOFT_THING (rods), keep, NULL));
			g_assert_cmpuint (lrg_state_buffer_get_remaining (keep), ==, 0);
		}
		soft_run (world, physics, FRAME);
	}
	if (out_ms != NULL)
		*out_ms = (g_get_monotonic_time () - before) / 1e3 / frames;
	for (i = 0; i < 4; i++)
	{
		gfloat at[3];

		lrg_soft_thing_save_state (LRG_SOFT_THING (cushions[i]), buffer);
		soft_place (physics, crates[i], at);
		for (j = 0; j < 3; j++)
			lrg_state_buffer_write_float (buffer, at[j]);
		g_object_unref (cushions[i]);
	}
	lrg_soft_thing_save_state (LRG_SOFT_THING (rods), buffer);
	sum = lrg_state_buffer_checksum (buffer);
	return sum;
}

static void
test_threads (void)
{
	const guint64 one = play (1, 60, NULL, NULL, 0);
	gdouble       ms[2];

	g_assert_cmphex (play (1, 60, &ms[0], NULL, 0), ==, one);
	g_assert_cmphex (play (2, 60, NULL, NULL, 0), ==, one);
	g_assert_cmphex (play (3, 60, NULL, NULL, 0), ==, one);
	g_assert_cmphex (play (0, 60, &ms[1], NULL, 0), ==, one);
	g_test_message ("a frame takes %.2f ms on one thread and %.2f ms on many", ms[0], ms[1]);
}

/* saved and loaded in the middle it goes on to the same place, within what friction forgets */
static void
test_saved (void)
{
	g_autoptr(LrgStateBuffer) keep = lrg_state_buffer_new ();
	g_autoptr(LrgStuff)       stuff = soft_stuff (1000, 1e6, 0.3, 0.1);
	g_autoptr(LrgSoftRods)    a = lrg_soft_rods_new (stuff);
	g_autoptr(LrgSoftRods)    b = lrg_soft_rods_new (stuff);
	g_autoptr(LrgSoftBody)    ball = lrg_soft_body_new_ball (stuff, 0.1, 0);
	g_autoptr(LrgSoftWorld)   here = soft_world (9.81, 4);
	g_autoptr(LrgSoftWorld)   there = soft_world (9.81, 4);
	g_autoptr(LrgStateBuffer) junk = lrg_state_buffer_new ();
	GError                   *error = NULL;
	guint                     i, n;

	/* with a save and a load of all of it in the middle; the saved bytes say the same as those of a run
	 * that never stopped, but for what friction forgets, so only that it is the same each time */
	{
		g_autoptr(LrgStateBuffer) again = lrg_state_buffer_new ();

		g_assert_cmphex (play (0, 40, NULL, keep, 20), ==, play (0, 40, NULL, again, 20));
	}
	/* a strand that was cut goes on exactly, in another one */
	soft_bar (a, 1.0, 0.005, 11);
	lrg_soft_rods_hold (a, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	lrg_soft_world_add (here, LRG_SOFT_THING (a));
	soft_run (here, NULL, 0.3);
	lrg_soft_rods_cut (a, 0, 0.6);
	lrg_state_buffer_reset (keep);
	lrg_soft_thing_save_state (LRG_SOFT_THING (a), keep);
	lrg_state_buffer_rewind (keep);
	g_assert_true (lrg_soft_thing_load_state (LRG_SOFT_THING (b), keep, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_soft_rods_get_n_strands (b), ==, 2);
	lrg_soft_world_add (there, LRG_SOFT_THING (b));
	soft_run (here, NULL, 0.5);
	soft_run (there, NULL, 0.5);
	{
		const gfloat *x = lrg_soft_thing_get_points (LRG_SOFT_THING (a), &n), *y = lrg_soft_thing_get_points (LRG_SOFT_THING (b), NULL);

		g_assert_cmpmem (x, n * sizeof *x, y, n * sizeof *y);
	}
	/* nonsense is refused, and changes nothing */
	lrg_state_buffer_rewind (keep);
	g_assert_false (lrg_soft_thing_load_state (LRG_SOFT_THING (ball), keep, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_clear_error (&error);
	{
		gsize         size;
		const guint8 *data = lrg_state_buffer_get_data (keep, &size);

		for (i = 0; i < 40; i++)
		{
			g_autoptr(LrgStateBuffer) part = lrg_state_buffer_new_from_data (data, size * i / 40);

			g_assert_false (lrg_soft_thing_load_state (LRG_SOFT_THING (b), part, NULL));
		}
	}
	g_assert_cmpuint (lrg_soft_rods_get_n_strands (b), ==, 2);
}

static void
test_things (void)
{
	g_autoptr(LrgSoftWorld)     world = lrg_soft_world_new ();
	g_autoptr(LrgDynamicsWorld) physics = lrg_dynamics_world_new ();
	g_autoptr(LrgStuff)         stuff = soft_stuff (1000, 1e7, 0.3, 0.1);
	g_autoptr(LrgSoftRods)      rods = lrg_soft_rods_new (stuff);
	g_autoptr(LrgSoftReport)    copy = NULL;
	LrgSoftReport               report;
	gdouble                     mass;

	g_assert_cmpuint (lrg_soft_world_get_n_things (world), ==, 0);
	g_assert_null (lrg_soft_world_get_physics (world));
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	g_assert_cmpuint (lrg_soft_world_get_n_things (world), ==, 1);
	g_assert_true (lrg_soft_world_get_thing (world, 0) == LRG_SOFT_THING (rods));
	g_assert_null (lrg_soft_world_get_thing (world, 1));
	lrg_soft_world_step (world, FRAME);          /* nothing in it */
	lrg_soft_world_set_physics (world, physics, G_MAXUINT32);
	g_assert_true (lrg_soft_world_get_physics (world) == physics);
	soft_bar (rods, 1.0, 0.01, 5);
	mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (rods));
	lrg_soft_thing_set_state (LRG_SOFT_THING (rods), 300.0, 0.5);
	g_assert_cmpfloat_with_epsilon (lrg_soft_thing_get_mass (LRG_SOFT_THING (rods)), 1.5 * mass, 1e-6 * mass);
	soft_run (world, physics, 0.1);
	lrg_soft_world_get_report (world, &report);
	copy = lrg_soft_report_copy (&report);
	g_assert_cmpuint (copy->n_points, ==, 5);
	g_assert_true (lrg_soft_world_remove (world, LRG_SOFT_THING (rods)));
	g_assert_false (lrg_soft_world_remove (world, LRG_SOFT_THING (rods)));
	lrg_soft_world_set_physics (world, NULL, 0);
	g_assert_null (lrg_soft_world_get_physics (world));
}

/* A ball that sleeps between a table and a plate jumps up when the plate is taken away. */
static void
test_let_go (void)
{
	g_autoptr(LrgStuff)         rubber = soft_stuff (1000.0, 1e6, 0.45, 0.1);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	g_autoptr(LrgSoftBody)      ball = lrg_soft_body_new_ball (rubber, 0.1, 0.03);
	gfloat                      m[16];
	gdouble                     high = 0.0;
	guint                       plate, f;

	(void) soft_box (physics, 0.0, 1.0, 0.5, 1.0, 0.0, -0.5, 0.0);
	plate = soft_box (physics, 0.0, 0.2, 0.02, 0.2, 0.0, 0.17, 0.0);
	soft_matrix (0.0, 0.1, 0.0, m);
	lrg_soft_body_place (ball, m);
	lrg_soft_world_add (world, LRG_SOFT_THING (ball));
	soft_run (world, physics, 4.0);
	g_assert_true (lrg_soft_thing_is_asleep (LRG_SOFT_THING (ball)));
	g_assert_true (lrg_dynamics_world_remove_body (physics, plate, NULL));
	for (f = 0; f < 60; f++)
	{
		soft_run (world, physics, FRAME);
		lrg_soft_body_get_place (ball, m);
		high = MAX (high, m[13]);
	}
	g_test_message ("a ball pressed by a quarter jumps %.2f m", high - 0.1);
	g_assert_cmpfloat (high, >, 0.25);
}

/* Wherever on a floor it lies, a block lies still there: far from its middle and beside its
 * edge, straight and turned. */
static void
test_anywhere (void)
{
	static const gdouble places[5][3] = { { 0.0, 0.0, 0.0 }, { 2.0, 0.0, 0.0 }, { -1.3, 1.1, 0.0 }, { 4.6, -4.6, 0.0 }, { 0.7, -3.0, 0.5 } };
	g_autoptr(LrgStuff)  foam = lrg_stuff_find ("soft-foam");
	guint                i, k;

	for (i = 0; i < 10; i++)
	{
		g_autoptr(LrgStuff)         firm = soft_stuff (1000.0, 1e5, 0.3, 0.1);
		g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
		g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
		g_autoptr(LrgSoftBody)      block = NULL;
		const gfloat                half[3] = { 0.3f, 0.12f, 0.3f };
		const gdouble              *place = places[i / 2u];
		gfloat                      m[16];

		(void) soft_box (physics, 0.0, 5.0, 0.1, 5.0, 0.0, -0.1, 0.0);
		block = lrg_soft_body_new_box (i % 2u == 0 ? firm : foam, half, 0.06);
		soft_matrix (place[0], 0.125, place[1], m);
		m[0] = m[10] = (gfloat) cos (place[2]);
		m[8] = (gfloat) sin (place[2]);
		m[2] = -m[8];
		lrg_soft_body_place (block, m);
		lrg_soft_world_add (world, LRG_SOFT_THING (block));
		for (k = 0; k < 60; k++)
		{
			gdouble moving, bent;

			soft_run (world, physics, FRAME);
			lrg_soft_thing_get_energy (LRG_SOFT_THING (block), &moving, &bent);
			/* it falls by 5 mm and is bent by its own weight */
			g_assert_cmpfloat (moving + bent, <, 0.05 * 9.81 * lrg_soft_thing_get_mass (LRG_SOFT_THING (block)) * 0.24);
		}
		lrg_soft_body_get_place (block, m);
		g_assert_cmpfloat_with_epsilon (m[12], place[0], 1e-3);
		g_assert_cmpfloat_with_epsilon (m[14], place[1], 1e-3);
	}
}

/* Something that comes down slower than anything counts as moving: what sleeps under it wakes, and
 * is pressed, and is not gone through. */
static void
test_creeps (void)
{
	g_autoptr(LrgStuff)         stuff = soft_stuff (1000.0, 2.5e4, 0.45, 0.05);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	g_autoptr(LrgSoftBody)      block = NULL;
	g_autoptr(LrgPhysicsShape)  round = lrg_physics_shape_new_sphere (0.06f);
	const gfloat                half[3] = { 0.12f, 0.07f, 0.12f };
	gfloat                      m[16], push[3];
	gdouble                     y = 0.24;
	guint                       ball, f, woke = 0;

	(void) soft_box (physics, 0.0, 2.0, 0.5, 2.0, 0.0, -0.5, 0.0);
	block = lrg_soft_body_new_box (stuff, half, 0.03);
	soft_matrix (0.0, 0.0701, 0.0, m);
	lrg_soft_body_place (block, m);
	lrg_soft_world_add (world, LRG_SOFT_THING (block));
	soft_matrix (0.0, y, 0.0, m);
	ball = lrg_soft_world_add_collider (world, round, m);
	soft_run (world, physics, 6.0);
	g_assert_true (lrg_soft_thing_is_asleep (LRG_SOFT_THING (block)));
	/* 1 cm/s, to 4 cm below where the top was */
	for (f = 0; f < 840; f++)
	{
		y -= 0.01 * FRAME;
		soft_matrix (0.0, y, 0.0, m);
		g_assert_true (lrg_soft_world_move_collider (world, ball, m));
		soft_run (world, physics, FRAME);
		if (woke == 0 && !lrg_soft_thing_is_asleep (LRG_SOFT_THING (block)))
			woke = f + 1;
	}
	g_assert_true (lrg_soft_world_get_collider_push (world, ball, push));
	g_test_message ("woke after %u frames with the ball at %.3f m; pushes back with %.1f N", woke, y, push[1]);
	g_assert_cmpuint (woke, >, 0);
	g_assert_cmpfloat (push[1], >, 5.0);
}

/* What comes flying at something that lies still is met where it lies, and does not jump off
 * faster than it came. */
static void
test_fast (void)
{
	static const gdouble stiff[2] = { 1.8e6, 2.5e4 };
	static const gdouble speeds[2] = { 2.6, 12.0 };
	guint                i, j, f;

	for (i = 0; i < 2; i++)
		for (j = 0; j < 2; j++)
		{
			g_autoptr(LrgStuff)         stuff = soft_stuff (1000.0, stiff[i], 0.45, 0.05);
			g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
			g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
			g_autoptr(LrgSoftBody)      block = NULL;
			g_autoptr(LrgPhysicsShape)  round = lrg_physics_shape_new_sphere (0.04f);
			const gfloat                half[3] = { 0.12f, 0.07f, 0.12f };
			const gfloat                at[3] = { 0.0f, 1.0f, 0.0f };
			const gfloat                down[3] = { 0.0f, (gfloat) -speeds[j], 0.0f };
			gfloat                      m[16], v[3];
			gdouble                     came = 0.0, went = 0.0, mass = j == 0 ? 2.0 : 0.3;
			guint                       ball;

			(void) soft_box (physics, 0.0, 2.0, 0.5, 2.0, 0.0, -0.5, 0.0);
			block = lrg_soft_body_new_box (stuff, half, 0.03);
			soft_matrix (0.0, 0.0701, 0.0, m);
			lrg_soft_body_place (block, m);
			lrg_soft_world_add (world, LRG_SOFT_THING (block));
			/* it sleeps by then */
			soft_run (world, physics, 6.0);
			g_assert_true (lrg_soft_thing_is_asleep (LRG_SOFT_THING (block)));
			g_assert_true (lrg_dynamics_world_add_body (physics, round, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) mass, at, NULL, &ball, NULL));
			g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, ball, down, NULL));
			for (f = 0; f < 90; f++)
			{
				soft_run (world, physics, FRAME);
				g_assert_true (lrg_dynamics_world_get_linear_velocity (physics, ball, v, NULL));
				came = MAX (came, -v[1]);
				went = MAX (went, v[1]);
			}
			g_test_message ("a ball of %.1f kg on a block of %.0f kPa: comes with %.2f m/s, goes with %.2f", mass, 1e-3 * stiff[i], came, went);
			g_assert_cmpfloat (went, >, 0.05 * came);
			g_assert_cmpfloat (went, <, came);
		}
}

/* What a push gives does not hang on how the next frame is cut: by the two steps before, a push in
 * 32 parts was worth 1.125 in the 4 of the frame after. */
static void
test_cut (void)
{
	static const guint parts[3][2] = { { 32, 4 }, { 32, 2 }, { 24, 6 } };
	guint              n, i;

	for (n = 0; n < 3; n++)
	{
		g_autoptr(LrgStuff)     stuff = soft_stuff (1000.0, 1e8, 0.35, 0.0);
		g_autoptr(LrgSoftWorld) world = soft_world (0.0, parts[n][0]);
		g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (stuff);
		gfloat                  force[15] = { 0.0f };
		gdouble                 speed;

		(void) soft_bar (rods, 0.4, 0.01, 5);
		lrg_soft_world_add (world, LRG_SOFT_THING (rods));
		for (i = 0; i < 5; i++)
			force[3 * i + 2] = (gfloat) (lrg_soft_thing_get_mass (LRG_SOFT_THING (rods)) / 0.4 / FRAME);
		g_assert_true (lrg_soft_rods_set_force (rods, force, 15));
		lrg_soft_world_step (world, FRAME);
		g_assert_true (lrg_soft_rods_set_force (rods, NULL, 0));
		lrg_soft_world_set_quality (world, parts[n][1], 200);
		soft_run (world, NULL, 0.5);
		speed = lrg_soft_thing_get_velocities (LRG_SOFT_THING (rods), NULL)[8];
		g_test_message ("a push of 1 m/s in %u parts, then %u a frame: %.4f m/s", parts[n][0], parts[n][1], speed);
		g_assert_cmpfloat_with_epsilon (speed, 1.0, 0.01);
	}
}

/* What water brakes hard comes to rest and does not turn round. */
static void
test_braked (void)
{
	g_autoptr(LrgStuff)     stuff = soft_stuff (100.0, 1e8, 0.35, 0.0);
	g_autoptr(LrgSoftWorld) world = soft_world (0.0, 2);
	g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (stuff);
	gdouble                 mass, speed;
	guint                   i;

	(void) soft_bar (rods, 0.4, 0.002, 5);
	lrg_soft_world_set_air (world, 1000.0, NULL);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (rods));
	for (i = 0; i < 5; i++)
	{
		const gfloat push[3] = { 0.0f, 0.0f, (gfloat) (2.0 * mass * (i % 4u == 0 ? 0.125 : 0.25)) };

		g_assert_true (lrg_soft_thing_push (LRG_SOFT_THING (rods), i, push));
	}
	for (i = 0; i < 5; i++)
	{
		lrg_soft_world_step (world, FRAME);
		speed = lrg_soft_thing_get_velocities (LRG_SOFT_THING (rods), NULL)[8];
		g_test_message ("a thin rod at 2 m/s in water, after %u frames: %.5f m/s", i + 1u, speed);
		g_assert_cmpfloat (speed, >=, 0.0);
		g_assert_cmpfloat (speed, <, 0.5);
	}
}

/* A rod that falls flat on something hard: it left with up to 1.25 of its speed. */
static void
test_flat (void)
{
	static const gdouble share[3] = { 0.25, 0.5, 0.25 };
	guint                n, i;

	for (n = 1; n <= 16; n *= 4)
	{
		g_autoptr(LrgStuff)        stuff = soft_stuff (1000.0, 1e9, 0.35, 0.0);
		g_autoptr(LrgSoftWorld)    world = soft_world (0.0, n);
		g_autoptr(LrgSoftRods)     rods = lrg_soft_rods_new (stuff);
		g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (1.0f, 0.5f, 1.0f);
		const gfloat               r = 0.01f, *v;
		gfloat                     points[9] = { 0.0f }, m[16];
		gdouble                    mass, energy = 0.0;

		for (i = 0; i < 3; i++)
		{
			points[3 * i] = 0.05f * i;
			points[3 * i + 1] = (gfloat) (r + 6.0 * FRAME);
		}
		(void) lrg_soft_rods_add (rods, points, 3, &r, 1);
		soft_matrix (0.0, -0.5, 0.0, m);
		(void) lrg_soft_world_add_collider (world, box, m);
		lrg_soft_world_set_friction (world, 0.0, 0.0);
		lrg_soft_world_add (world, LRG_SOFT_THING (rods));
		mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (rods));
		for (i = 0; i < 3; i++)
		{
			const gfloat push[3] = { 0.0f, (gfloat) (-mass * share[i]), 0.0f };

			g_assert_true (lrg_soft_thing_push (LRG_SOFT_THING (rods), i, push));
		}
		soft_run (world, NULL, 0.7);
		v = lrg_soft_thing_get_velocities (LRG_SOFT_THING (rods), NULL);
		for (i = 0; i < 3; i++)
			energy += share[i] * v[3 * i + 1] * v[3 * i + 1];
		g_test_message ("%u parts a frame: it keeps %.4f of its energy", n, energy);
		g_assert_cmpfloat (energy, <=, 1.0 + 1e-6);
	}
}

/* Two soft balls that meet at 2 m/s, not quite head on: neither goes into the other, and with finer
 * cubes no more than with coarse ones.  They were seen when they were in each other. */
static void
test_meet (void)
{
	static const gdouble cubes[3] = { 0.05, 0.025, 0.0125 };
	gdouble              leaves[3];
	guint                n, i, k, f, count;

	for (n = 0; n < 3; n++)
	{
		g_autoptr(LrgStuff)     stuff = soft_stuff (1000.0, 5e4, 0.4, 0.2);
		g_autoptr(LrgSoftWorld) world = soft_world (0.0, 4);
		g_autoptr(LrgSoftBody)  left = lrg_soft_body_new_ball (stuff, 0.1, cubes[n]), right = lrg_soft_body_new_ball (stuff, 0.1, cubes[n]);
		LrgSoftBody            *balls[2] = { left, right };
		gdouble                 most = 0.0;

		for (i = 0; i < 2; i++)
		{
			const gfloat fast[3] = { i == 0 ? 1.0f : -1.0f, 0.0f, 0.0f };
			gfloat       m[16];

			soft_matrix (i == 0 ? -0.2 : 0.2, i == 0 ? -0.03 : 0.03, 0.0, m);
			lrg_soft_body_place (balls[i], m);
			lrg_soft_body_set_velocity (balls[i], fast, NULL);
			lrg_soft_world_add (world, LRG_SOFT_THING (balls[i]));
		}
		for (f = 0; f < 18; f++)
		{
			gdouble middle[2][3] = { { 0.0 } }, way[3], size = 0.0, side[2] = { -1.0, 1.0 };

			lrg_soft_world_step (world, FRAME);
			for (i = 0; i < 2; i++)
			{
				const gfloat *p = lrg_soft_thing_get_points (LRG_SOFT_THING (balls[i]), &count);

				for (k = 0; k < count; k++)
					middle[i][k % 3u] += 3.0 * p[k] / count;
			}
			for (k = 0; k < 3; k++)
				way[k] = middle[1][k] - middle[0][k];
			size = sqrt (way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
			/* how far each reaches along the line between them, near that */
			for (i = 0; i < 2; i++)
			{
				const gfloat *p = lrg_soft_thing_get_points (LRG_SOFT_THING (balls[i]), &count);

				for (k = 0; k < count; k += 3)
				{
					const gdouble off[3] = { p[k] - middle[0][0], p[k + 1] - middle[0][1], p[k + 2] - middle[0][2] };
					const gdouble along = (off[0] * way[0] + off[1] * way[1] + off[2] * way[2]) / size;

					if (off[0] * off[0] + off[1] * off[1] + off[2] * off[2] - along * along < 0.015 * 0.015)
						side[i] = i == 0 ? MAX (side[i], along) : MIN (side[i], along);
				}
			}
			most = MAX (most, side[0] - side[1]);
		}
		{
			const gfloat *v = lrg_soft_thing_get_velocities (LRG_SOFT_THING (balls[0]), &count);

			for (k = 0, leaves[n] = 0.0; k < count; k += 3)
				leaves[n] -= 3.0 * v[k] / count;
		}
		g_test_message ("cubes of %.1f mm: %.1f mm in each other at most, leave at %.3f m/s", 1000.0 * cubes[n], 1000.0 * most, leaves[n]);
		g_assert_cmpfloat (most, <, 0.004);
		g_assert_cmpfloat_with_epsilon (leaves[n], leaves[0], 0.05);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/soft-world/slope", test_slope);
	g_test_add_func ("/soft-world/crate-on-rods", test_crate_on_rods);
	g_test_add_func ("/soft-world/table", test_table);
	g_test_add_func ("/soft-world/heap", test_heap);
	g_test_add_func ("/soft-world/each-other", test_each_other);
	g_test_add_func ("/soft-world/itself", test_itself);
	g_test_add_func ("/soft-world/no-energy", test_no_energy);
	g_test_add_func ("/soft-world/wind", test_wind);
	g_test_add_func ("/soft-world/threads", test_threads);
	g_test_add_func ("/soft-world/saved", test_saved);
	g_test_add_func ("/soft-world/things", test_things);
	g_test_add_func ("/soft-world/anywhere", test_anywhere);
	g_test_add_func ("/soft-world/let-go", test_let_go);
	g_test_add_func ("/soft-world/fast", test_fast);
	g_test_add_func ("/soft-world/creeps", test_creeps);
	g_test_add_func ("/soft-world/cut", test_cut);
	g_test_add_func ("/soft-world/braked", test_braked);
	g_test_add_func ("/soft-world/flat", test_flat);
	g_test_add_func ("/soft-world/meet", test_meet);
	return g_test_run ();
}
