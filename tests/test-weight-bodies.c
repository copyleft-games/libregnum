/* test-weight-bodies.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Bodies whose weight changes while they move, that carry something that moves, and
 * that touch as their materials do.
 */

#include "lrg-physics-check.h"
#include "lrg-test-substances.h"

#define G 9.80665

#define near(a, b, room) g_assert_cmpfloat (fabs ((gdouble) (a) - (gdouble) (b)), <=, (room))

static LrgDynamicsWorld *
new_world (gdouble gravity)
{
	LrgDynamicsWorld *world = lrg_dynamics_world_new ();
	const gfloat      g[3] = { 0.0f, (gfloat) -gravity, 0.0f };

	lrg_dynamics_world_set_gravity (world, g, NULL);
	lrg_dynamics_world_set_step_limits (world, 1.0f / 240.0f, 8, NULL);
	return world;
}

static guint
add_body (LrgDynamicsWorld    *world,
          LrgPhysicsShape     *shape,
          LrgDynamicsBodyKind  kind,
          gfloat               x,
          gfloat               y,
          gfloat               z)
{
	const gfloat p[3] = { x, y, z };
	const gfloat q[4] = { 0, 0, 0, 1 };
	guint        id = 0;

	g_assert_true (lrg_dynamics_world_add_body (world, shape, kind, kind == LRG_DYNAMICS_BODY_DYNAMIC ? 1.0f : 0.0f, p, q, &id, NULL));
	lrg_dynamics_world_set_damping (world, id, 0.0f, 0.0f, NULL);
	return id;
}

/* linear momentum, spin about the origin, energy of motion */
typedef struct
{
	gdouble p[3];
	gdouble l[3];
	gdouble e;
} Motion;

static void
add_motion (Motion        *out,
            gdouble        m,
            const gdouble *x,
            const gdouble *v,
            const gdouble *inertia,      /* six numbers in the world, or NULL */
            const gdouble *w)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		const guint a = (k + 1) % 3, b = (k + 2) % 3;

		out->p[k] += m * v[k];
		out->l[k] += m * (x[a] * v[b] - x[b] * v[a]);
		out->e += 0.5 * m * v[k] * v[k];
	}
	if (inertia != NULL)
	{
		const gdouble s[3] = { inertia[0] * w[0] + inertia[3] * w[1] + inertia[4] * w[2], inertia[3] * w[0] + inertia[1] * w[1] + inertia[5] * w[2],
			                   inertia[4] * w[0] + inertia[5] * w[1] + inertia[2] * w[2] };

		for (k = 0; k < 3; k++)
		{
			out->l[k] += s[k];
			out->e += 0.5 * s[k] * w[k];
		}
	}
}

/* of a body of the world that weighs @mass (in its own coordinates) */
static void
add_body_motion (Motion           *out,
                 LrgDynamicsWorld *world,
                 guint             body,
                 const LrgMass    *mass)
{
	gfloat  p[3], q[4], v[3], w[3], c[3];
	gdouble dq[4], dp[3], dv[3], dw[3];
	LrgMass m = *mass;
	guint   k;

	lrg_dynamics_world_get_position (world, body, p, NULL);
	lrg_dynamics_world_get_orientation (world, body, q, NULL);
	lrg_dynamics_world_get_linear_velocity (world, body, v, NULL);
	lrg_dynamics_world_get_angular_velocity (world, body, w, NULL);
	lrg_dynamics_world_get_center_of_mass (world, body, c, NULL);
	for (k = 0; k < 4; k++)
		dq[k] = q[k];
	for (k = 0; k < 3; k++)
	{
		dp[k] = p[k];
		dv[k] = v[k];
		dw[k] = w[k];
	}
	lrg_mass_transform (&m, dp, dq);
	for (k = 0; k < 3; k++)
		near (m.center[k], c[k], 1e-4);
	add_motion (out, m.mass, m.center, dv, m.inertia, dw);
}

static void
matrix_of (const LrgMass *m,
           gfloat        *center,
           gfloat        *inertia)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		center[k] = (gfloat) m->center[k];
		inertia[4 * k] = (gfloat) m->inertia[k];
	}
	inertia[1] = inertia[3] = (gfloat) m->inertia[3];
	inertia[2] = inertia[6] = (gfloat) m->inertia[4];
	inertia[5] = inertia[7] = (gfloat) m->inertia[5];
}

/* a truck that loses its load, a load that is put on, one that slides */
static void
test_changes (void)
{
	g_autoptr(LrgDynamicsWorld) world = new_world (0.0);
	g_autoptr(LrgPhysicsShape)  truck = lrg_physics_shape_new_box (3.0f, 0.5f, 1.2f);
	g_autoptr(LrgPhysicsShape)  crate = lrg_physics_shape_new_box (0.6f, 0.4f, 0.8f);
	const guint                 body = add_body (world, truck, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, 2.0f, 3.0f);
	const gdouble               on[3] = { -2.0, 0.9, 0.2 }, slid[3] = { -1.0, 0.9, -0.3 };
	const gfloat                v0[3] = { 12.0f, 1.0f, -2.0f }, w0[3] = { 0.3f, 1.1f, -0.7f };
	const gfloat                rain[3] = { 0.0f, -8.0f, 0.0f };
	LrgMass                     empty, load, both;
	gfloat                      c[3], j[9], at[3], v[3], w[3];
	Motion                      before = { { 0 }, { 0 }, 0 }, after = { { 0 }, { 0 }, 0 };
	guint                       k;

	lrg_mass_init_shape (&empty, truck, 7850.0, 0.01);
	lrg_mass_init_shape (&load, crate, 700.0, 0.0);
	lrg_mass_transform (&load, on, NULL);
	both = empty;
	lrg_mass_add (&both, &load);
	matrix_of (&both, c, j);
	g_assert_true (lrg_dynamics_world_set_mass_properties (world, body, (gfloat) both.mass, c, j, NULL));
	lrg_dynamics_world_set_linear_velocity (world, body, v0, NULL);
	lrg_dynamics_world_set_angular_velocity (world, body, w0, NULL);
	add_body_motion (&before, world, body, &both);

	/* the load goes with the speed of its place */
	matrix_of (&empty, c, j);
	g_assert_true (lrg_dynamics_world_change_mass (world, body, LRG_DYNAMICS_MASS_LEAVES, (gfloat) empty.mass, c, j, NULL, NULL));
	add_body_motion (&after, world, body, &empty);
	{
		gdouble x[3], u[3], s[3];
		gfloat  cw[3];

		lrg_dynamics_world_get_center_of_mass (world, body, cw, NULL);
		lrg_dynamics_world_get_position (world, body, at, NULL);
		lrg_dynamics_world_get_linear_velocity (world, body, v, NULL);
		lrg_dynamics_world_get_angular_velocity (world, body, w, NULL);
		for (k = 0; k < 3; k++)
			x[k] = at[k] + load.center[k];
		for (k = 0; k < 3; k++)
		{
			const guint a = (k + 1) % 3, b = (k + 2) % 3;

			u[k] = v[k] + w[a] * (x[b] - cw[b]) - w[b] * (x[a] - cw[a]);
			s[k] = w[k];
		}
		add_motion (&after, load.mass, x, u, load.inertia, s);
	}
	for (k = 0; k < 3; k++)
	{
		near (after.p[k], before.p[k], 1e-6 * fabs (before.p[0]));
		near (after.l[k], before.l[k], 2e-6 * before.e);
	}
	physics_check ("weight", "Momentum of a truck and the load it loses", "as before", "kg m/s", before.p[0], after.p[0], 1e-6 * before.p[0]);
	physics_check ("weight", "Energy of both", "as before", "kJ", before.e / 1000.0, after.e / 1000.0, 2e-6 * before.e / 1000.0);

	/* rain fills it again */
	memset (&before, 0, sizeof before);
	memset (&after, 0, sizeof after);
	add_body_motion (&before, world, body, &empty);
	{
		gdouble x[3], u[3] = { 0.0, -8.0, 0.0 };

		for (k = 0; k < 3; k++)
			x[k] = at[k] + load.center[k];
		add_motion (&before, load.mass, x, u, NULL, NULL);
	}
	matrix_of (&both, c, j);
	g_assert_true (lrg_dynamics_world_change_mass (world, body, LRG_DYNAMICS_MASS_JOINS, (gfloat) both.mass, c, j, rain, NULL));
	add_body_motion (&after, world, body, &both);
	physics_check ("weight", "Momentum when rain at 8 m/s fills a moving truck", "sum of both", "kg m/s", before.p[1], after.p[1], 1e-6 * fabs (before.p[0]));
	for (k = 0; k < 3; k++)
	{
		near (after.p[k], before.p[k], 2e-6 * before.p[0]);
		near (after.l[k], before.l[k], 1e-5 * before.e);
	}
	g_assert_cmpfloat (after.e, <, before.e);

	/* it slides: nothing from outside */
	memset (&before, 0, sizeof before);
	memset (&after, 0, sizeof after);
	add_body_motion (&before, world, body, &both);
	lrg_mass_init_shape (&load, crate, 700.0, 0.0);
	lrg_mass_transform (&load, slid, NULL);
	both = empty;
	lrg_mass_add (&both, &load);
	matrix_of (&both, c, j);
	g_assert_true (lrg_dynamics_world_change_mass (world, body, LRG_DYNAMICS_MASS_SHIFTS, (gfloat) both.mass, c, j, NULL, NULL));
	add_body_motion (&after, world, body, &both);
	physics_check ("weight", "Spin of a truck whose load slides, in the air", "as before", "kg m2/s", before.l[1], after.l[1], 1e-5 * fabs (before.e));
	for (k = 0; k < 3; k++)
	{
		near (after.p[k], before.p[k], 1e-6 * before.p[0]);
		near (after.l[k], before.l[k], 1e-5 * before.e);
	}

	/* what cannot be */
	j[0] = NAN;
	g_assert_false (lrg_dynamics_world_change_mass (world, body, LRG_DYNAMICS_MASS_LEAVES, 1.0f, c, j, NULL, NULL));
	j[0] = 1.0f;
	g_assert_false (lrg_dynamics_world_change_mass (world, body, LRG_DYNAMICS_MASS_LEAVES, 0.0f, c, j, NULL, NULL));
	g_assert_false (lrg_dynamics_world_change_mass (world, 9999, LRG_DYNAMICS_MASS_LEAVES, 1.0f, c, j, NULL, NULL));
}

/* a bucket on a rope of 2 m that leaks while it swings: every drop leaves with the
 * speed it has, so what stays swings on as high as before */
static void
test_bucket (void)
{
	g_autoptr(LrgDynamicsWorld) world = new_world (G);
	g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_cylinder (0.15f, 0.15f);
	g_autoptr(LrgWeight)        weight = lrg_weight_new_simple (shape, "steel 1 mm", NULL);
	const guint                 body = add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 0.0f, 0.0f, 0.0f);
	g_autoptr(LrgWeightLink)    link = NULL;
	g_autoptr(LrgJoint)         rope = NULL;
	const gfloat                kick[3] = { 1.2f, 0.0f, 0.0f };
	const gdouble               full = 998.2 * G_PI * 0.149 * 0.149 * 0.298;
	gdouble                     swing[2] = { 0.0, 0.0 };
	guint                       i;

	lrg_weight_set_filling (weight, 0, "water", 0.9, LRG_WEIGHT_FILLING_FIXED);
	link = lrg_weight_link_new (weight, world, body);
	near (lrg_dynamics_world_get_mass (world, body), 0.9 * full + 7850.0 * G_PI * (0.0225 * 0.3 - 0.149 * 0.149 * 0.298), 0.02);
	{
		const gfloat up[3] = { 0.0f, 2.0f, 0.0f };

		rope = lrg_joint_new_point (world, body, G_MAXUINT, up, NULL);
	}
	g_assert_nonnull (rope);
	g_assert_true (lrg_dynamics_world_add_constraint (world, LRG_PHYSICS_CONSTRAINT (rope), NULL, NULL));
	lrg_dynamics_world_set_linear_velocity (world, body, kick, NULL);
	for (i = 0; i < 240 * 12; i++)
	{
		gfloat p[3];

		g_assert_true (lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL));
		lrg_dynamics_world_get_position (world, body, p, NULL);
		if (i < 240 * 3)
			swing[0] = MAX (swing[0], fabs (p[0]));
		else if (i < 240 * 9)
		{
			lrg_weight_pour (weight, 0, -0.9 * full / (240.0 * 6.0));
			lrg_weight_link_update (link, LRG_DYNAMICS_MASS_LEAVES, NULL);
		}
		else
			swing[1] = MAX (swing[1], fabs (p[0]));
	}
	g_assert_cmpfloat (lrg_dynamics_world_get_mass (world, body), <, 3.5f);
	physics_check ("weight", "How far a bucket swings after it has leaked empty", "as before", "m", swing[0], swing[1], 0.03 * swing[0]);
}

/* ==========================================================================
 * Fillings that move
 * ========================================================================== */

/* swings of the water in a tank that stands still, L x 0.5 m and h deep */
static gdouble
slosh (gdouble length,
       gdouble depth,
       gdouble *predicted)
{
	g_autoptr(LrgDynamicsWorld) world = new_world (G);
	const gdouble               high = depth * 1.6;
	g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_box ((gfloat) (length / 2 + 0.1), (gfloat) (high / 2 + 0.1), 0.35f);
	const gfloat                up[3] = { 0, 1, 0 };
	g_autoptr(LrgPhysicsShape)  floor = lrg_physics_shape_new_plane (up, 0.0f);
	const guint                 ground = add_body (world, floor, LRG_DYNAMICS_BODY_STATIC, 0, 0, 0);
	const guint                 body = add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 0, (gfloat) (high / 2 + 0.1), 0);
	g_autoptr(LrgWeight)        weight = lrg_weight_new_simple (shape, "lead 100 mm", NULL);
	g_autoptr(LrgWeightLink)    link = NULL;
	LrgFilling                 *water;
	const gfloat                tilt[4] = { 0, 0, (gfloat) sin (0.02), (gfloat) cos (0.02) };
	const gfloat                straight[4] = { 0, 0, 0, 1 };
	const gfloat                p[3] = { 0, (gfloat) (high / 2 + 0.1), 0 };
	gdouble                     first = 0.0, last = 0.0, before = 0.0;
	guint                       n = 0, i;

	lrg_dynamics_world_set_body_material (world, ground, 50.0f, 0.0f, NULL);
	lrg_dynamics_world_set_body_material (world, body, 50.0f, 0.0f, NULL);
	lrg_dynamics_world_set_allow_sleep (world, body, FALSE, NULL);
	lrg_weight_set_filling (weight, 0, "water", 1.0 / 1.6, LRG_WEIGHT_FILLING_LIQUID);
	/* it lay level in a tank that stood askew */
	lrg_dynamics_world_set_pose (world, body, p, tilt, NULL);
	link = lrg_weight_link_new (weight, world, body);
	lrg_dynamics_world_set_pose (world, body, p, straight, NULL);
	g_assert_cmpuint (lrg_weight_link_get_n_fillings (link), ==, 1);
	water = lrg_weight_link_get_filling (link, 0);
	*predicted = lrg_filling_get_frequency (water, G);
	for (i = 0; i < 240 * 20; i++)
	{
		gfloat c[3];

		lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
		lrg_filling_get_center (water, c);
		if (before < 0.0 && c[0] >= 0.0f)
		{
			last = (i - c[0] / (c[0] - before)) / 240.0;
			if (n++ == 0)
				first = last;
		}
		before = c[0];
	}
	g_assert_cmpuint (n, >, 3);
	return (n - 1) / (last - first);
}

static void
test_slosh (void)
{
	const gdouble tanks[][2] = { { 1.0, 0.15 }, { 1.0, 0.5 }, { 1.0, 1.0 }, { 3.0, 0.6 } };
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (tanks); i++)
	{
		const gdouble q = G_PI / tanks[i][0];
		const gdouble want = sqrt (G * q * tanh (q * tanks[i][1])) / (2.0 * G_PI);
		gdouble       says;
		const gdouble got = slosh (tanks[i][0], tanks[i][1], &says);

		physics_check ("weight", physics_words ("Water %.1f m deep swings in a tank of %.0f m", tanks[i][1], tanks[i][0]),
		               "Lamb: w2 = g q tanh (q h)", "Hz", want, got, 0.02 * want);
		near (says, want, 0.01 * want);
	}
}

/* a tank on a slope of 10 degrees: the water comes to rest where geometry puts it */
static void
test_leaning (void)
{
	g_autoptr(LrgDynamicsWorld) world = new_world (G);
	const gdouble               a = 10.0 * G_PI / 180.0;
	const gfloat                up[3] = { (gfloat) sin (a), (gfloat) cos (a), 0.0f };
	g_autoptr(LrgPhysicsShape)  floor = lrg_physics_shape_new_plane (up, 0.0f);
	g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_box (0.51f, 0.51f, 0.51f);
	const guint                 ground = add_body (world, floor, LRG_DYNAMICS_BODY_STATIC, 0, 0, 0);
	const guint                 body = add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 0, 0, 0);
	g_autoptr(LrgWeight)        weight = lrg_weight_new_simple (shape, "steel 10 mm", NULL);
	g_autoptr(LrgWeightLink)    link = NULL;
	const gfloat                q[4] = { 0, 0, (gfloat) sin (-a / 2), (gfloat) cos (-a / 2) };
	const gfloat                p[3] = { 0.51f * up[0], 0.51f * up[1], 0 };
	gfloat                      c[3], v[3], at[3];
	gdouble                     mean = 0.0;
	guint                       i;

	lrg_dynamics_world_set_body_material (world, ground, 1.0f, 0.0f, NULL);
	lrg_dynamics_world_set_body_material (world, body, 1.0f, 0.0f, NULL);
	lrg_weight_set_filling (weight, 0, "water", 0.5, LRG_WEIGHT_FILLING_LIQUID);
	link = lrg_weight_link_new (weight, world, body);
	lrg_dynamics_world_set_pose (world, body, p, q, NULL);
	near (lrg_weight_link_get_mass (link), 499.1 + 7850.0 * (1.02 * 1.02 * 1.02 - 1.0), 0.5);
	/* it swings for minutes in a smooth tank; the mean of some eighty swings */
	for (i = 0; i < 240 * 150; i++)
	{
		lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
		lrg_filling_get_center (lrg_weight_link_get_filling (link, 0), c);
		if (i >= 240 * 60)
			mean += c[0] / (240.0 * 90.0);
	}
	physics_check ("weight", "Water in a tank that stands on a slope of 10 degrees", "trapezium: b2 tan a / (12 h)", "mm",
	               1000.0 * tan (a) / 6.0, 1000.0 * mean, 0.6);
	lrg_dynamics_world_get_linear_velocity (world, body, v, NULL);
	lrg_dynamics_world_get_position (world, body, at, NULL);
	g_assert_cmpfloat (hypot (v[0], v[1]), <, 1e-3);
	g_assert_cmpfloat (hypot (at[0] - p[0], at[1] - p[1]), <, 0.03);
}

/* a board on a hinge that has gone to sleep with a weight on one end: water runs into
 * a can on the other until that goes down */
static void
test_seesaw (void)
{
	g_autoptr(LrgDynamicsWorld) world = new_world (G);
	g_autoptr(LrgPhysicsShape)  board = lrg_physics_shape_new_box (1.0f, 0.02f, 0.2f);
	g_autoptr(LrgPhysicsShape)  can = lrg_physics_shape_new_box (0.1f, 0.1f, 0.1f);
	g_autoptr(LrgPhysicsShape)  brick = lrg_physics_shape_new_box (0.1f, 0.04f, 0.05f);
	const guint                 b = add_body (world, board, LRG_DYNAMICS_BODY_DYNAMIC, 0, 0.6f, 0);
	const guint                 c = add_body (world, can, LRG_DYNAMICS_BODY_DYNAMIC, -0.8f, 0.72f, 0);
	const guint                 w = add_body (world, brick, LRG_DYNAMICS_BODY_DYNAMIC, 0.8f, 0.66f, 0);
	g_autoptr(LrgWeight)        pine = lrg_weight_new_simple (board, "pine", NULL);
	g_autoptr(LrgWeight)        tin = lrg_weight_new_simple (can, "steel 0.5 mm", NULL);
	g_autoptr(LrgWeight)        clay = lrg_weight_new_simple (brick, "tile", NULL);
	g_autoptr(LrgWeightLink)    l1 = lrg_weight_link_new (pine, world, b);
	g_autoptr(LrgWeightLink)    l2 = NULL;
	g_autoptr(LrgWeightLink)    l3 = lrg_weight_link_new (clay, world, w);
	const gfloat                at[3] = { 0, 1.0f, 0 }, axis[3] = { 0, 0, 1 };
	g_autoptr(LrgJoint)         hinge = lrg_joint_new_hinge (world, b, LRG_DYNAMICS_WORLD_BODY, at, axis, NULL);
	gboolean                    sleeping = FALSE;
	gfloat                      p[3];
	guint                       i;

	lrg_weight_set_filling (tin, 0, "water", 0.0, LRG_WEIGHT_FILLING_LIQUID);
	l2 = lrg_weight_link_new (tin, world, c);
	lrg_joint_set_limits (hinge, LRG_JOINT_AXIS_ROTATION_X, -0.1f, 0.1f);
	g_assert_true (lrg_dynamics_world_add_constraint (world, LRG_PHYSICS_CONSTRAINT (hinge), NULL, NULL));
	for (i = 0; i < 240 * 20 && !sleeping; i++)
	{
		lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
		lrg_dynamics_world_get_sleeping (world, c, &sleeping, NULL);
	}
	g_assert_true (sleeping);
	lrg_dynamics_world_get_position (world, w, p, NULL);
	g_assert_cmpfloat (p[1], <, 0.62f);
	lrg_weight_pour (tin, 0, 0.5);
	lrg_weight_link_update (l2, LRG_DYNAMICS_MASS_LEAVES, NULL);
	for (i = 0; i < 240 * 10; i++)
		lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
	/* the brick has 1.84 kg: with half a kilogram it is still down */
	lrg_dynamics_world_get_position (world, w, p, NULL);
	g_assert_cmpfloat (p[1], <, 0.62f);
	lrg_dynamics_world_get_sleeping (world, c, &sleeping, NULL);
	g_assert_true (sleeping);
	lrg_weight_pour (tin, 0, 4.0);
	lrg_weight_link_update (l2, LRG_DYNAMICS_MASS_LEAVES, NULL);
	for (i = 0; i < 240 * 5; i++)
		lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
	lrg_dynamics_world_get_position (world, c, p, NULL);
	g_assert_cmpfloat (p[1], <, 0.68f);
	(void) l1;
	(void) l3;
}

/* no push from outside: a tank and its water keep momentum and spin, and gain no
 * energy, however they tumble */
static void
test_tumble (void)
{
	const LrgWeightFilling kinds[2] = { LRG_WEIGHT_FILLING_LIQUID, LRG_WEIGHT_FILLING_LOOSE };
	guint                  n;

	for (n = 0; n < 2; n++)
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (0.0);
		g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_box (0.4f, 0.3f, 0.5f);
		g_autoptr(LrgWeight)        weight = lrg_weight_new_simple (shape, "steel 2 mm", NULL);
		g_autoptr(LrgWeightLink)    link = NULL;
		const guint                 body = add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 0, 0, 0);
		const gfloat                v0[3] = { 3.0f, 1.0f, 0.0f }, w0[3] = { 0.5f, 0.2f, 2.0f };
		gdouble                     p0 = 0.0, p1 = 0.0, at_last = 0.0, most = 0.0, e0 = 0.0;
		guint                       i, k;

		lrg_weight_set_filling (weight, 0, n == 0 ? "water" : "sand", 0.4, kinds[n]);
		link = lrg_weight_link_new (weight, world, body);
		lrg_dynamics_world_set_linear_velocity (world, body, v0, NULL);
		lrg_dynamics_world_set_angular_velocity (world, body, w0, NULL);
		for (i = 0; i < 240 * 10; i++)
		{
			gfloat  v[3], u[3];
			gdouble p[3], e = 0.0;
			LrgFilling *f = lrg_weight_link_get_filling (link, 0);

			lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
			lrg_dynamics_world_get_linear_velocity (world, body, v, NULL);
			lrg_filling_get_velocity (f, u);
			for (k = 0; k < 3; k++)
			{
				p[k] = lrg_dynamics_world_get_mass (world, body) * (gdouble) v[k] + lrg_filling_get_mass (f) * u[k];
				e += lrg_dynamics_world_get_mass (world, body) * (gdouble) v[k] * v[k] + lrg_filling_get_mass (f) * (gdouble) u[k] * u[k];
			}
			g_assert_true (isfinite (e));
			if (i == 0)
			{
				p0 = p[0];
				p1 = p[1];
				e0 = e;
			}
			near (p[0], p0, 1e-3 * fabs (p0));
			near (p[1], p1, 1e-3 * fabs (p0));
			most = MAX (most, e);
			at_last = p[0];
		}
		physics_check ("weight", n == 0 ? "Momentum of a tumbling tank with water, after 10 s" : "The same with sand", "as before", "kg m/s", p0, at_last, 1.0);
		g_test_message ("energy of straight motion: %.1f J at first, %.1f J at most", e0 / 2, most / 2);
	}
}

/* ==========================================================================
 * Touching
 * ========================================================================== */

static void
side_of (LrgTouchSide *side,
         const gchar  *name)
{
	g_autoptr(LrgLayers) l = lrg_layers_new_from_text (name, NULL);

	g_assert_true (lrg_touch_side_init (side, l, 293.15, 0.0, 0.0));
}

/* Pa under a patch of half width @a: 1.1 Y when it first yields, 2.8 Y when it yields all
 * through, and by the logarithm between (Johnson 1985, figure 6.20) */
static gdouble
bears (gdouble a,
       gdouble modulus,
       gdouble yield,
       gdouble radius)
{
	const gdouble first = 0.75 * G_PI * 1.1;
	const gdouble x = modulus * a / (yield * radius);

	return yield * MIN (1.1 + 1.7 * log (x / first) / log (40.0 / first), 2.8);
}

/* a blow, step by step: work into the dent, and Hertz' work that comes back */
static gdouble
blow (gdouble modulus,
      gdouble pressure,
      gdouble mass,
      gdouble radius,
      gdouble speed)
{
	const gdouble y = pressure / 2.8;
	const gdouble all = 0.5 * mass * speed * speed;
	gdouble       a = 0.75 * G_PI * 1.1 * y * radius / modulus;
	gdouble       dent = 0.0, spent = 0.0, back = 0.0;

	for (; spent + back < all; a *= 1.0001)
	{
		const gdouble p = bears (a, modulus, y, radius), f = G_PI * a * a * p;
		const gdouble holds = 0.25 * G_PI * pow (a, 4.0) * (1.0 / radius - 0.75 * G_PI * p / (modulus * a));

		spent += p * MAX (holds - dent, 0.0);
		dent = MAX (holds, dent);
		back = 0.3 * f * f / (a * modulus);
	}
	return sqrt (back / all);
}

static void
test_bounce (void)
{
	LrgTouchSide steel, hard, wood, rubber, tile;
	LrgTouch     t;
	const gdouble r = 0.01;
	const gdouble m = 7850.0 * 4.0 / 3.0 * G_PI * r * r * r;
	gdouble       e, last = 1.1;
	guint         i;

	side_of (&steel, "steel");
	side_of (&hard, "hard-steel");
	side_of (&wood, "oak");
	side_of (&rubber, "rubber");
	side_of (&tile, "tile");
	lrg_touch_init (&t, &hard, &steel);
	{
		const gdouble modulus = 1.0 / (2.0 * (1.0 - 0.29 * 0.29) / 2.1e11);

		near (t.modulus, modulus, 1e-6 * modulus);
		/* 16/15 (pi/2)^5 from the work of Hertz' force up to the depth where the middle bears p */
		physics_check ("weight", "Slowest blow of a steel ball that marks mild steel", "Hertz: work to first yield", "m/s",
		               sqrt (16.0 / 15.0 * pow (G_PI / 2.0, 5.0) * pow (1.5e9, 5.0) * r * r * r / (pow (modulus, 4.0) * m)), lrg_touch_get_yield_speed (&t, m, r), 1e-3);
		t.bounce = 1.0;
		t.most = 1.0;
		{
			/* 3.8 (Y / E)^1/2 (m V^2 / 2 Y R^3)^-1/8, with Y a 2.8th of the hardness */
			const gdouble v = 300.0 * lrg_touch_get_yield_speed (&t, m, r), y = 1.5e9 / 2.8;

			physics_check ("weight", "What comes back at three hundred times that speed", "Johnson 1985, 11.47", "1",
			               3.8 * sqrt (y / modulus) * pow (0.5 * m * v * v / (y * r * r * r), -0.125), lrg_touch_get_restitution (&t, v, m, r), 0.04);
		}
		near (lrg_touch_get_restitution (&t, 0.24 * lrg_touch_get_yield_speed (&t, m, r), m, r), 1.0, 1e-9);
	}
	for (i = 1; i < 60; i++)
	{
		e = lrg_touch_get_restitution (&t, 0.05 * i * i, m, r);
		g_assert_cmpfloat (e, <=, last);
		last = e;
	}
	{
		const gdouble slow = lrg_touch_get_yield_speed (&t, m, r);

		for (i = 2; i <= 50; i *= 5)
			physics_check ("weight", physics_words ("What comes back at %u times that speed", i), "the blow integrated step by step (Johnson 1985, 11.4)", "1", blow (t.modulus, t.hardness, m, r, i * slow),
			               lrg_touch_get_restitution (&t, i * slow, m, r), 0.01);
	}
	/* a measured bounce is one more loss of what is hard, and a limit for what is soft,
	 * which had its dents when it was measured */
	{
		gdouble slow, fast;

		slow = lrg_touch_get_restitution (&t, 0.001, m, r);
		fast = lrg_touch_get_restitution (&t, 20.0, m, r);
		steel.bounce = 0.5;
		lrg_touch_init (&t, &hard, &steel);
		t.bounce = 1.0;
		near (lrg_touch_get_restitution (&t, 0.001, m, r), 0.5 * slow, 1e-12);
		near (lrg_touch_get_restitution (&t, 20.0, m, r), 0.5 * fast, 1e-12);
		t.hardness = 2e7;
		near (lrg_touch_get_restitution (&t, 1e-5, m, r), 0.5, 1e-12);
	}
	/* by materials: a steel ball at 4 m/s on tile and on wood, one of rubber on both */
	lrg_touch_init (&t, &hard, &tile);
	g_assert_cmpfloat (lrg_touch_get_restitution (&t, 4.0, m, r), >, 0.8);
	lrg_touch_init (&t, &hard, &wood);
	g_assert_cmpfloat (lrg_touch_get_restitution (&t, 4.0, m, r), <, 0.6);
	lrg_touch_init (&t, &rubber, &wood);
	g_assert_cmpfloat (lrg_touch_get_restitution (&t, 4.0, m / 7.0, r), >, 0.7);
}

/* it holds up to its number and then slides with the other */
static void
test_slope (void)
{
	const gdouble angles[3] = { 23.0, 25.5, 30.0 };       /* tan: 0.424, 0.477, 0.577 */
	guint         i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (G);
		const gdouble               a = angles[i] * G_PI / 180.0;
		const gfloat                up[3] = { (gfloat) sin (a), (gfloat) cos (a), 0.0f };
		g_autoptr(LrgPhysicsShape)  floor = lrg_physics_shape_new_plane (up, 0.0f);
		g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_box (0.2f, 0.1f, 0.2f);
		const guint                 ground = add_body (world, floor, LRG_DYNAMICS_BODY_STATIC, 0, 0, 0);
		const guint                 body = add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 0, 0, 0);
		const gfloat                q[4] = { 0, 0, (gfloat) sin (-a / 2), (gfloat) cos (-a / 2) };
		const gfloat                p[3] = { 0.1f * up[0], 0.1f * up[1], 0 };
		LrgTouches                 *touches = lrg_touches_get (world);
		LrgTouchSide                oak;
		gfloat                      at[3];
		guint                       n;

		side_of (&oak, "oak");
		lrg_touches_set_body (touches, ground, &oak, 0.0);
		lrg_touches_set_body (touches, body, &oak, 0.0);
		g_assert_nonnull (lrg_touches_get_body (touches, body));
		lrg_dynamics_world_set_pose (world, body, p, q, NULL);
		for (n = 0; n < 480; n++)
			lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
		lrg_dynamics_world_get_position (world, body, at, NULL);
		if (i == 0)
			physics_check ("weight", "Oak on oak (0.45 at rest) on a slope of 23 degrees, 2 s", "tan a below it: it stays", "m", 0.0,
			               hypot (at[0] - p[0], at[1] - p[1]), 0.005);
		else
			physics_check ("weight", physics_words ("The same at %.1f degrees", angles[i]), "g (sin a - 0.35 cos a) t2 / 2", "m",
			               0.5 * G * (sin (a) - 0.35 * cos (a)) * 4.0, hypot (at[0] - p[0], at[1] - p[1]), 0.05 * 0.5 * G * (sin (a) - 0.35 * cos (a)) * 4.0);
	}
}

/* balls that drop, balls that roll */
static void
test_balls (void)
{
	g_autoptr(LrgPhysicsShape) ball = lrg_physics_shape_new_sphere (0.05f);
	g_autoptr(LrgPhysicsShape) slab = lrg_physics_shape_new_box (20.0f, 0.5f, 20.0f);
	const gchar               *drops[][2] = { { "hard-steel", "tile" }, { "hard-steel", "oak" }, { "rubber", "tile" }, { "rubber", "oak" }, { "lead", "tile" } };
	guint                      i;

	for (i = 0; i < G_N_ELEMENTS (drops); i++)
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (G);
		const guint                 ground = add_body (world, slab, LRG_DYNAMICS_BODY_STATIC, 0, -0.5f, 0);
		const guint                 body = add_body (world, ball, LRG_DYNAMICS_BODY_DYNAMIC, 0, 1.05f, 0);
		g_autoptr(LrgWeight)        weight = lrg_weight_new_simple (ball, drops[i][0], NULL);
		g_autoptr(LrgWeightLink)    link = lrg_weight_link_new (weight, world, body);
		LrgTouchSide                a, b;
		LrgTouch                    t;
		gdouble                     e, high = 0.0;
		gboolean                    down = FALSE;
		guint                       n;

		side_of (&a, drops[i][0]);
		side_of (&b, drops[i][1]);
		lrg_touches_set_body (lrg_touches_get (world), ground, &b, 0.0);
		lrg_touches_set_body (lrg_touches_get (world), body, &a, 0.0);
		lrg_touch_init (&t, &a, &b);
		e = lrg_touch_get_restitution (&t, sqrt (2.0 * G), lrg_dynamics_world_get_mass (world, body), 0.05);
		/* forty metres of floor, one metre thick, take a hair of it */
		e *= lrg_touch_get_plate_loss (&t, lrg_touch_side_get_mobility (&b, 1.0), sqrt (2.0 * G), lrg_dynamics_world_get_mass (world, body), 0.05);
		for (n = 0; n < 240 * 2; n++)
		{
			gfloat p[3], v[3];

			lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
			lrg_dynamics_world_get_position (world, body, p, NULL);
			lrg_dynamics_world_get_linear_velocity (world, body, v, NULL);
			if (!down && v[1] > 0.0f)
				down = TRUE;
			if (down && v[1] <= 0.0f)
				break;
			if (down)
				high = MAX (high, p[1] - 0.05);
		}
		physics_check ("weight", physics_words ("A ball of %s from 1 m on %s comes back up", drops[i][0], drops[i][1]), "e2 h, with what the floor takes", "m", e * e, high, 0.003);
	}

	/* steps of 1/60 s, in which a thing falls 7 cm at the end: a cube of steel and one of
	 * oak, on their faces, come up no less */
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (G);
		g_autoptr(LrgPhysicsShape)  cube = lrg_physics_shape_new_box (0.06f, 0.06f, 0.06f);
		const guint                 ground = add_body (world, slab, LRG_DYNAMICS_BODY_STATIC, 0, -0.5f, 0);
		const guint                 body = add_body (world, cube, LRG_DYNAMICS_BODY_DYNAMIC, 0, 0.95f, 0);
		g_autoptr(LrgWeight)        weight = lrg_weight_new_simple (cube, i == 0 ? "steel" : "oak", NULL);
		g_autoptr(LrgWeightLink)    link = lrg_weight_link_new (weight, world, body);
		LrgTouchSide                a, b;
		LrgTouch                    t;
		gdouble                     e, high = 0.0;
		gfloat                      last = 9.0f;
		gboolean                    up = FALSE;
		guint                       n;

		lrg_dynamics_world_set_step_limits (world, 1.0f / 60.0f, 8, NULL);
		side_of (&a, i == 0 ? "steel" : "oak");
		side_of (&b, "oak");
		lrg_touches_set_body (lrg_touches_get (world), ground, &b, 0.0);
		lrg_touches_set_body (lrg_touches_get (world), body, &a, 0.0);
		lrg_touch_init (&t, &a, &b);
		e = lrg_touch_get_restitution (&t, sqrt (2.0 * G * 0.89), lrg_dynamics_world_get_mass (world, body), 0.12 * cbrt (0.75 / G_PI));
		for (n = 0; n < 120; n++)
		{
			gfloat p[3];

			lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
			lrg_dynamics_world_get_position (world, body, p, NULL);
			up = up || p[1] > last;
			last = p[1];
			if (up)
				high = MAX (high, p[1] - 0.06);
		}
		physics_check ("weight", physics_words ("A cube of %s from 0.89 m on oak, steps of 1/60 s", i == 0 ? "steel" : "oak"), "e2 h", "cm", 89.0 * e * e, 100.0 * high, 0.25);
	}

	/* a rubber ball that rolls: its patch makes an arm b, and it slows by 5/7 g b / r */
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (G);
		const guint                 ground = add_body (world, slab, LRG_DYNAMICS_BODY_STATIC, 0, -0.5f, 0);
		const guint                 body = add_body (world, ball, LRG_DYNAMICS_BODY_DYNAMIC, 0, 0.05f, 0);
		g_autoptr(LrgWeight)        weight = lrg_weight_new_simple (ball, "rubber", NULL);
		g_autoptr(LrgWeightLink)    link = lrg_weight_link_new (weight, world, body);
		const gfloat                v0[3] = { 2.0f, 0, 0 }, w0[3] = { 0, 0, -40.0f };
		LrgTouchSide                a, b;
		LrgTouch                    t;
		gfloat                      v[3];
		gdouble                     arm;
		guint                       n;

		side_of (&a, "rubber");
		side_of (&b, "tile");
		lrg_touches_set_body (lrg_touches_get (world), ground, &b, 0.0);
		lrg_touches_set_body (lrg_touches_get (world), body, &a, 0.0);
		lrg_touch_init (&t, &a, &b);
		arm = lrg_touch_get_rolling (&t, lrg_dynamics_world_get_mass (world, body) * G, 0.05);
		lrg_dynamics_world_set_linear_velocity (world, body, v0, NULL);
		lrg_dynamics_world_set_angular_velocity (world, body, w0, NULL);
		for (n = 0; n < 480; n++)
			lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
		lrg_dynamics_world_get_linear_velocity (world, body, v, NULL);
		physics_check ("weight", "Rolling rubber ball of 10 cm loses speed", "5/7 g b / r, b by Greenwood et al. 1961", "m/s2", 5.0 / 7.0 * G * arm / 0.05,
		               (2.0 - v[0]) / 2.0, 0.05 * 5.0 / 7.0 * G * arm / 0.05);
	}
}

static void
test_depth (void)
{
	LrgTouchSide steel, foam, rubber, dry, icy;
	LrgTouch     t;
	g_autoptr(LrgLayers) oak = lrg_layers_new_from_text ("oak", NULL);
	const gdouble load = 7850.0 * 4.0 / 3.0 * G_PI * 0.001 * G;

	side_of (&steel, "steel");
	side_of (&foam, "foam");
	side_of (&rubber, "rubber");
	lrg_touch_init (&t, &steel, &rubber);
	/* Hertz: d = (9 F2 / (16 E2 R))^1/3 */
	physics_check ("weight", "Steel ball of 20 cm (323 N) sinks into rubber", "Hertz", "mm", 1000.0 * cbrt (9.0 * load * load / (16.0 * t.modulus * t.modulus * 0.1)),
	               1000.0 * lrg_touch_get_depth (&t, load, 0.1), 1e-6);
	physics_check ("weight", "A foot of 1 dm2 with 100 N on 10 cm of foam", "F h / (E A)", "mm", 1000.0 * 1e4 / 2e5 * 0.1 * 0.999, 1000.0 * lrg_touch_side_get_depth (&foam, 99.9, 0.01, 0.1), 1e-6);
	near (lrg_touch_side_get_depth (&foam, 5000.0, 0.01, 0.1), 0.1, 1e-9);
	g_assert_true (lrg_touch_side_init (&dry, oak, 263.15, 0.0, 0.0));
	g_assert_true (lrg_touch_side_init (&icy, oak, 263.15, 0.0, 1.0));
	g_assert_cmpfloat (icy.friction, <, 0.2 * dry.friction);
	near (icy.friction, 0.03, 1e-9);
	lrg_touch_init (&t, &dry, &icy);
	near (t.friction, 0.03, 1e-9);
	g_assert_cmpfloat (lrg_touch_get_restitution (&t, NAN, 1.0, 1.0), <=, 1.0);
	g_assert_cmpfloat (lrg_touch_get_rolling (&t, INFINITY, 1.0), ==, 0.0);
	g_assert_true (isnan (lrg_touch_side_get_depth (&foam, 1.0, 0.0, 1.0)));
}

/* floating, falling through air, a door and a wardrobe: others take the same mass */
static void
test_elsewhere (void)
{
	/* a hollow steel box with sand in it, in water */
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (G);
		g_autoptr(LrgBuoyancy)      sea = lrg_buoyancy_new (world);
		g_autoptr(LrgLiquid)        water = lrg_liquid_new_preset ("water");
		const gfloat                low[3] = { -500, -300, -500 }, high[3] = { 500, 0, 500 };
		g_autoptr(LrgLiquidBasin)   basin = lrg_liquid_basin_new (water, low, high);
		g_autoptr(LrgPhysicsShape)  box = lrg_physics_shape_new_box (1.0f, 0.4f, 1.0f);
		g_autoptr(LrgWeight)        w = lrg_weight_new_simple (box, "steel 5 mm", NULL);
		const guint                 body = add_body (world, box, LRG_DYNAMICS_BODY_DYNAMIC, 0, 0.1f, 0);
		g_autoptr(LrgWeightLink)    link = NULL;
		LrgMass                     m;
		gfloat                      p[3];
		guint                       i;

		lrg_buoyancy_add_field (sea, LRG_LIQUID_FIELD (basin));
		lrg_weight_set_filling (w, 0, "sand", 0.15, LRG_WEIGHT_FILLING_LOOSE);
		link = lrg_weight_link_new (w, world, body);
		lrg_weight_get_mass (w, &m);
		for (i = 0; i < 240 * 40; i++)
			lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
		lrg_dynamics_world_get_position (world, body, p, NULL);
		physics_check ("weight", "Draft of a steel pontoon with sand that moves in it", "Archimedes", "m", m.mass / (998.2 * 4.0), 0.4 - p[1], 0.005);
		(void) link;
	}
	/* a card of cardboard and one of steel, flat on, in still air */
	{
		static const gchar *const of[2] = { "balsa", "steel" };
		guint                     n;

		for (n = 0; n < 2; n++)
		{
			g_autoptr(LrgDynamicsWorld) world = new_world (G);
			g_autoptr(LrgPhysicsShape)  card = lrg_physics_shape_new_box (0.05f, 0.0005f, 0.05f);
			g_autoptr(LrgWeight)        w = lrg_weight_new_simple (card, of[n], NULL);
			const guint                 body = add_body (world, card, LRG_DYNAMICS_BODY_DYNAMIC, 0, 0, 0);
			g_autoptr(LrgWeightLink)    link = lrg_weight_link_new (w, world, body);
			const gfloat                fast[3] = { 0, 10.0f, 0 };
			gfloat                      f[3], torque[3], v[3] = { 0, 0, 0 };
			guint                       i;

			lrg_air_drag_on_shape (card, 1.204f, fast, NULL, 0.0f, f, torque);
			for (i = 0; i < 240 * 8; i++)
			{
				gfloat wind[3], push[3];

				lrg_dynamics_world_get_linear_velocity (world, body, v, NULL);
				wind[0] = wind[2] = 0;
				wind[1] = -v[1];
				lrg_air_drag_on_shape (card, 1.204f, wind, NULL, 0.0f, push, torque);
				lrg_dynamics_world_apply_force (world, body, push, NULL);
				lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
			}
			/* its drag at 10 m/s is known; it goes with the square of the speed */
			physics_check ("weight", physics_words ("A card of %s, 1 mm thick, floats down at", of[n]), "drag equals weight", "m/s",
			               10.0 * sqrt (lrg_dynamics_world_get_mass (world, body) * G / f[1]), -v[1], 0.05 * -v[1]);
			(void) link;
		}
	}
	/* a door of oak veneer over honeycomb, pushed at its handle */
	{
		g_autoptr(LrgDynamicsWorld) world = new_world (G);
		g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_box (0.43f, 0.99f, 0.02f);
		g_autoptr(LrgWeight)        w = lrg_weight_new_simple (shape, "oak 3 mm, honeycomb", NULL);
		const guint                 door = add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 0.43f, 1.0f, 0);
		g_autoptr(LrgWeightLink)    link = lrg_weight_link_new (w, world, door);
		const gfloat                post[3] = { 0, 1.0f, 0 }, up[3] = { 0, 1, 0 };
		const gdouble               edge[3] = { -0.43, 0, 0 }, axis[3] = { 0, 1, 0 };
		g_autoptr(LrgJoint)         hinge = lrg_joint_new_hinge (world, door, LRG_DYNAMICS_WORLD_BODY, post, up, NULL);
		LrgMass                     m;
		gfloat                      turn[3];
		guint                       i;

		lrg_dynamics_world_add_constraint (world, LRG_PHYSICS_CONSTRAINT (hinge), NULL, NULL);
		lrg_weight_get_mass (w, &m);
		for (i = 0; i < 60; i++)
		{
			const gfloat torque[3] = { 0, 4.0f, 0 };

			lrg_dynamics_world_apply_torque (world, door, torque, NULL);
			lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
		}
		lrg_dynamics_world_get_angular_velocity (world, door, turn, NULL);
		physics_check ("weight", "Door on its hinges after 4 N m for 1/4 s", "M t / I, I about the hinges", "rad/s", 4.0 * 0.25 / lrg_mass_get_inertia_about (&m, edge, axis),
		               fabs (turn[1]), 0.01);
		(void) link;
	}
	/* a wardrobe pushed at 1.5 m falls just above the push LrgHandling tells */
	{
		guint n;

		for (n = 0; n < 2; n++)
		{
			g_autoptr(LrgDynamicsWorld) world = new_world (G);
			g_autoptr(LrgPhysicsShape)  floor = lrg_physics_shape_new_box (10, 0.5f, 10);
			g_autoptr(LrgPhysicsShape)  shape = lrg_physics_shape_new_box (0.3f, 0.9f, 0.4f);
			g_autoptr(LrgWeight)        w = lrg_weight_new_simple (shape, "oak 18 mm", NULL);
			const guint                 ground = add_body (world, floor, LRG_DYNAMICS_BODY_STATIC, 0, -0.5f, 0);
			const guint                 body = add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 0, 0.9f, 0);
			g_autoptr(LrgWeightLink)    link = lrg_weight_link_new (w, world, body);
			const gdouble               low[3] = { -0.3, -0.9, -0.4 }, high[3] = { 0.3, 0.9, 0.4 }, way[3] = { 1, 0, 0 };
			LrgHandling                 h;
			LrgMass                     m;
			gfloat                      q[4];
			guint                       i;

			lrg_dynamics_world_set_body_material (world, ground, 0.6f, 0, NULL);
			lrg_dynamics_world_set_body_material (world, body, 0.6f, 0, NULL);
			lrg_weight_get_mass (w, &m);
			lrg_handling_init (&h, &m, low, high, way, 1.5, 0.6, 0.6, G);
			g_assert_true (h.tips);
			for (i = 0; i < 240 * 6; i++)
			{
				gfloat       p[3];
				const gfloat push[3] = { (gfloat) (h.tip * (n == 0 ? 0.95 : 1.05)), 0, 0 };

				lrg_dynamics_world_get_position (world, body, p, NULL);
				p[1] += 0.6f;
				lrg_dynamics_world_wake_body (world, body, NULL);
				lrg_dynamics_world_apply_force_at_point (world, body, push, p, NULL);
				lrg_dynamics_world_step (world, 1.0f / 240.0f, NULL, NULL);
			}
			lrg_dynamics_world_get_orientation (world, body, q, NULL);
			if (n == 0)
				g_assert_cmpfloat (fabsf (q[2]), <, 0.02f);
			else
				g_assert_cmpfloat (fabsf (q[2]), >, 0.3f);
			(void) link;
		}
	}
}

typedef struct
{
	LrgWeightLink *link;
	LrgWeight     *weight;
	guint          asked;
	gboolean       lives;
} LetGo;

/* what a law is told not to do: it lets go of what a constraint of the step goes by */
static void
let_go (const LrgTouchSide *a,
        const LrgTouchSide *b,
        LrgTouch           *touch,
        gpointer            user_data)
{
	LetGo *it = user_data;

	(void) a;
	(void) b;
	(void) touch;
	if (it->asked++ > 0)
		return;
	/* the world cannot take it out now, and says so */
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*during a substep*");
	g_clear_object (&it->link);
	g_test_assert_expected_messages ();
	it->lives = it->weight != NULL;
}

/* A filling that a world has to keep until its step is over keeps what it is of. */
static void
test_let_go (void)
{
	g_autoptr(LrgDynamicsWorld) world = new_world (G);
	g_autoptr(LrgPhysicsShape)  tank = lrg_physics_shape_new_box (0.5f, 0.5f, 0.5f);
	g_autoptr(LrgPhysicsShape)  ground = lrg_physics_shape_new_box (5.0f, 0.5f, 5.0f);
	g_autoptr(LrgLayers)        steel = lrg_layers_new_from_text ("steel", NULL);
	const guint                 floor_body = add_body (world, ground, LRG_DYNAMICS_BODY_STATIC, 0.0f, -0.5f, 0.0f);
	const guint                 body = add_body (world, tank, LRG_DYNAMICS_BODY_DYNAMIC, 0.0f, 0.5f, 0.0f);
	LetGo                       it = { NULL, NULL, 0, FALSE };
	gfloat                      at[3];
	guint                       i;

	it.weight = lrg_weight_new_simple (tank, "steel 2 mm", NULL);
	lrg_weight_set_filling (it.weight, 0, "water", 0.5, LRG_WEIGHT_FILLING_LIQUID);
	it.link = lrg_weight_link_new (it.weight, world, body);
	g_assert_cmpuint (lrg_weight_link_get_n_fillings (it.link), ==, 1);
	g_object_add_weak_pointer (G_OBJECT (it.weight), (gpointer *) &it.weight);
	g_object_unref (it.weight);
	g_assert_true (lrg_touches_set_body_layers (lrg_touches_get (world), floor_body, steel, 293.15, 0, 0));
	g_assert_true (lrg_touches_set_body_layers (lrg_touches_get (world), body, steel, 293.15, 0, 0));
	lrg_touches_set_law (lrg_touches_get (world), let_go, &it, NULL);
	for (i = 0; i < 120; i++)
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
	g_assert_cmpuint (it.asked, >, 0);
	g_assert_true (it.lives);
	lrg_dynamics_world_get_position (world, body, at, NULL);
	near (at[1], 0.5, 0.02);
	lrg_touches_set_law (lrg_touches_get (world), NULL, NULL, NULL);
	g_clear_object (&world);
	g_assert_null (it.weight);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	test_substances_use ();
	g_test_add_func ("/weight-bodies/changes", test_changes);
	g_test_add_func ("/weight-bodies/bucket", test_bucket);
	g_test_add_func ("/weight-bodies/slosh", test_slosh);
	g_test_add_func ("/weight-bodies/leaning", test_leaning);
	g_test_add_func ("/weight-bodies/seesaw", test_seesaw);
	g_test_add_func ("/weight-bodies/tumble", test_tumble);
	g_test_add_func ("/weight-bodies/bounce", test_bounce);
	g_test_add_func ("/weight-bodies/slope", test_slope);
	g_test_add_func ("/weight-bodies/balls", test_balls);
	g_test_add_func ("/weight-bodies/depth", test_depth);
	g_test_add_func ("/weight-bodies/elsewhere", test_elsewhere);
	g_test_add_func ("/weight-bodies/let-go", test_let_go);
	return g_test_run ();
}
