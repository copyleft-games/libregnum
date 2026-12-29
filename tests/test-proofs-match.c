/* test-proofs-match.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The formulas of tests/proofs/ (Lean, real numbers) against the C (floats and doubles).  Each test
 * is named after the theorem.  /proofs/real: what a function of the library does, asked through its
 * public API.  /proofs/formula: only the formula, written down again in C from the source and put to random
 * numbers, for what is static: that says that the theorem was not misread, and nothing
 * about the function itself.  This does not prove that the C is the formula, it only looks at places.
 */

#include "lrg-soft-test.h"

#define G 9.81

static gdouble
dice (gdouble low,
      gdouble high)
{
	return g_test_rand_double_range (low, high);
}

/* ==== the library ==== */

static LrgSolverBody
random_body (gdouble *out_inertia)
{
	LrgSolverBody b = { 0 };
	guint         k;

	for (k = 0; k < 3; k++)
	{
		out_inertia[k] = dice (0.1, 5.0);
		b.position[k] = (gfloat) dice (-2.0, 2.0);
		b.linear_velocity[k] = (gfloat) dice (-3.0, 3.0);
		b.angular_velocity[k] = (gfloat) dice (-3.0, 3.0);
		b.inv_inertia[4 * k] = (gfloat) (1.0 / out_inertia[k]);
	}
	b.orientation[3] = 1.0f;
	b.inv_mass = (gfloat) (1.0 / dice (0.1, 10.0));
	return b;
}

static void
add_spin (const LrgSolverBody *b,
          const gdouble       *inertia,
          gdouble             *p,
          gdouble             *l)
{
	const gdouble m = 1.0 / b->inv_mass;
	guint         k;

	for (k = 0; k < 3; k++)
	{
		const guint i = (k + 1u) % 3u, j = (k + 2u) % 3u;

		p[k] += m * b->linear_velocity[k];
		l[k] += m * ((gdouble) b->position[i] * b->linear_velocity[j] - (gdouble) b->position[j] * b->linear_velocity[i]) + inertia[k] * b->angular_velocity[k];
	}
}

/* pair_keeps_momentum, pair_angular */
static void
test_pair (void)
{
	guint n, k;

	for (n = 0; n < 2000; n++)
	{
		gdouble       ia[3], ib[3], before[6] = { 0 }, after[6] = { 0 };
		LrgSolverBody a = random_body (ia), b = random_body (ib);
		gfloat        push[3], back[3], at_a[3], at_b[3];

		for (k = 0; k < 3; k++)
		{
			push[k] = (gfloat) dice (-5.0, 5.0);
			back[k] = -push[k];
			at_a[k] = (gfloat) dice (-1.0, 1.0);
			at_b[k] = n % 2u == 0 ? at_a[k] : (gfloat) dice (-1.0, 1.0);
		}
		add_spin (&a, ia, before, before + 3);
		add_spin (&b, ib, before, before + 3);
		lrg_solver_body_apply_impulse (&a, back, at_a);
		lrg_solver_body_apply_impulse (&b, push, at_b);
		add_spin (&a, ia, after, after + 3);
		add_spin (&b, ib, after, after + 3);
		for (k = 0; k < 3; k++)
		{
			const guint   i = (k + 1u) % 3u, j = (k + 2u) % 3u;
			const gdouble turns = ((gdouble) at_b[i] - at_a[i]) * push[j] - ((gdouble) at_b[j] - at_a[j]) * push[i];

			g_assert_cmpfloat_with_epsilon (after[k], before[k], 2e-4);
			g_assert_cmpfloat_with_epsilon (after[3 + k], before[3 + k] + turns, 1e-3);
		}
	}
}

/* keep_brakes, keep_takes_energy */
static void
test_keep (void)
{
	guint n;

	for (n = 0; n < 50; n++)
	{
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		const gdouble               dt = dice (0.002, 0.1), c = dice (0.0, 20.0), v = dice (0.1, 9.0);
		const gfloat                fast[3] = { (gfloat) v, 0.0f, 0.0f };
		const guint                 id = soft_box (world, 1.0, 0.1, 0.1, 0.1, 0.0, 0.0, 0.0);
		gfloat                      now[3];

		g_assert_true (lrg_dynamics_world_set_step_limits (world, (gfloat) dt, 1, NULL));
		g_assert_true (lrg_dynamics_world_set_damping (world, id, (gfloat) c, 0.0f, NULL));
		g_assert_true (lrg_dynamics_world_set_linear_velocity (world, id, fast, NULL));
		lrg_dynamics_world_step (world, (gfloat) dt, NULL, NULL);
		g_assert_true (lrg_dynamics_world_get_linear_velocity (world, id, now, NULL));
		g_assert_cmpfloat_with_epsilon (now[0], v * MAX (0.0, 1.0 - c * dt), 1e-4);
	}
}

/* rope_speed_jumps: a counterexample.  The middle of a slack rope of two pieces falls. */
static void
test_rope (void)
{
	g_autoptr(LrgRope) rope = lrg_rope_new (2, 4.0f);
	const gfloat       a[3] = { -0.5f, 0.0f, 0.0f }, b[3] = { 0.5f, 0.0f, 0.0f };
	const gfloat      *p;
	gfloat             was, way;

	lrg_rope_set_gravity (rope, 0.0f);
	lrg_rope_set_damping (rope, 1.0f);
	lrg_rope_set_iterations (rope, 1);
	lrg_rope_set_anchors (rope, a, b);
	/* its two pieces pull the middle into place: from there on it goes by itself */
	lrg_rope_step (rope, 0.04f);
	p = lrg_rope_get_points (rope, NULL);
	was = p[4];
	lrg_rope_step (rope, 0.04f);
	way = p[4] - was;
	was = p[4];
	lrg_rope_step (rope, 0.004f);
	g_test_message ("%.4f m/s in a step of 40 ms, %.4f m/s in the step of 4 ms after it", way / 0.04, (p[4] - was) / 0.004);
	g_assert_cmpfloat (fabsf (way), >, 1e-3f);
	/* the same way in a tenth of the time, but for what the pieces pull */
	g_assert_cmpfloat (fabs ((p[4] - was) / 0.004), >, 5.0 * fabs (way / 0.04));
}

/* free_turning_changes_spin: a counterexample.  A brick that tumbles. */
static void
test_tumble (void)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	const guint                 id = soft_box (world, 6.0, 0.5, 0.3, 0.1, 0.0, 0.0, 0.0);
	const gfloat                spin[3] = { 3.0f, 0.0f, 3.0f };
	const gdouble               inertia[3] = { 2.0 * (0.09 + 0.01), 2.0 * (0.25 + 0.01), 2.0 * (0.25 + 0.09) };
	gdouble                     worst = 0.0, first[3] = { 0.0 };
	guint                       i, j, k;

	g_assert_true (lrg_dynamics_world_set_inertia_diagonal (world, id, (gfloat) inertia[0], (gfloat) inertia[1], (gfloat) inertia[2], NULL));
	g_assert_true (lrg_dynamics_world_set_damping (world, id, 0.0f, 0.0f, NULL));
	g_assert_true (lrg_dynamics_world_set_angular_velocity (world, id, spin, NULL));
	for (i = 0; i < 60; i++)
	{
		gfloat  q[4], w[3];
		gdouble r[9], l[3] = { 0.0 }, off = 0.0;

		lrg_dynamics_world_get_orientation (world, id, q, NULL);
		lrg_dynamics_world_get_angular_velocity (world, id, w, NULL);
		for (k = 0; k < 3; k++)
			g_assert_cmpfloat_with_epsilon (w[k], spin[k], 1e-5);      /* that is what it keeps */
		{
			const gdouble x = q[0], y = q[1], z = q[2], s = q[3];
			const gdouble m[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y - z * s), 2 * (x * z + y * s), 2 * (x * y + z * s), 1 - 2 * (x * x + z * z), 2 * (y * z - x * s),
				                   2 * (x * z - y * s), 2 * (y * z + x * s), 1 - 2 * (x * x + y * y) };

			memcpy (r, m, sizeof r);
		}
		for (j = 0; j < 3; j++)
		{
			const gdouble own = r[j] * w[0] + r[3 + j] * w[1] + r[6 + j] * w[2];

			for (k = 0; k < 3; k++)
				l[k] += r[3 * k + j] * inertia[j] * own;
		}
		if (i == 0)
			memcpy (first, l, sizeof l);
		for (k = 0; k < 3; k++)
			off += (l[k] - first[k]) * (l[k] - first[k]);
		worst = MAX (worst, sqrt (off / (first[0] * first[0] + first[1] * first[1] + first[2] * first[2])));
		lrg_dynamics_world_step (world, (gfloat) FRAME, NULL, NULL);
	}
	g_test_message ("a brick that tumbles by itself: its spin is off by up to %.0f %% within a second", 100.0 * worst);
	g_assert_cmpfloat (worst, >, 0.3);
}

/* spin and energy of a body: Nms by three, J */
static gdouble
look_at_spin (LrgDynamicsWorld *world,
              guint             id,
              const gdouble    *inertia,
              gdouble          *l)
{
	gfloat  q[4], w[3];
	gdouble energy = 0.0;
	guint   j, k;

	lrg_dynamics_world_get_orientation (world, id, q, NULL);
	lrg_dynamics_world_get_angular_velocity (world, id, w, NULL);
	l[0] = l[1] = l[2] = 0.0;
	{
		const gdouble x = q[0], y = q[1], z = q[2], s = q[3];
		const gdouble r[9] = { 1 - 2 * (y * y + z * z), 2 * (x * y - z * s), 2 * (x * z + y * s), 2 * (x * y + z * s), 1 - 2 * (x * x + z * z), 2 * (y * z - x * s),
			                   2 * (x * z - y * s), 2 * (y * z + x * s), 1 - 2 * (x * x + y * y) };

		for (j = 0; j < 3; j++)
		{
			const gdouble own = r[j] * w[0] + r[3 + j] * w[1] + r[6 + j] * w[2];

			energy += 0.5 * inertia[j] * own * own;
			for (k = 0; k < 3; k++)
				l[k] += r[3 * k + j] * inertia[j] * own;
		}
	}
	return energy;
}

/* 600 steps of a brick of 6 kg that nobody touches: how far its spin was off, and its energy more, at most */
static void
spin_brick (const gdouble *half,
            const gdouble *fast,
            gdouble        dt,
            gdouble       *worst_spin,
            gdouble       *worst_energy)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	const gdouble               a = half[0], b = half[1], c = half[2];
	const gdouble               inertia[3] = { 2.0 * (b * b + c * c), 2.0 * (a * a + c * c), 2.0 * (a * a + b * b) };
	const gfloat                spin[3] = { (gfloat) fast[0], (gfloat) fast[1], (gfloat) fast[2] };
	const guint                 id = soft_box (world, 6.0, a, b, c, 0.0, 0.0, 0.0);
	gdouble                     first[3], now[3], had, has;
	guint                       i, k;

	g_assert_false (lrg_dynamics_world_get_keeps_spin (world));
	lrg_dynamics_world_set_keeps_spin (world, TRUE);
	g_assert_true (lrg_dynamics_world_set_step_limits (world, (gfloat) dt, 1, NULL));
	g_assert_true (lrg_dynamics_world_set_inertia_diagonal (world, id, (gfloat) inertia[0], (gfloat) inertia[1], (gfloat) inertia[2], NULL));
	g_assert_true (lrg_dynamics_world_set_damping (world, id, 0.0f, 0.0f, NULL));
	g_assert_true (lrg_dynamics_world_set_angular_velocity (world, id, spin, NULL));
	had = look_at_spin (world, id, inertia, first);
	for (i = 0; i < 600; i++)
	{
		gdouble off = 0.0;

		lrg_dynamics_world_step (world, (gfloat) dt, NULL, NULL);
		has = look_at_spin (world, id, inertia, now);
		for (k = 0; k < 3; k++)
			off += pow (now[k] - first[k], 2.0);
		*worst_spin = MAX (*worst_spin, sqrt (off / (first[0] * first[0] + first[1] * first[1] + first[2] * first[2])));
		*worst_energy = MAX (*worst_energy, has / had - 1.0);
	}
}

/* gyro_keeps_energy, gyro_keeps_spin: any brick, any spin, long steps and short ones; twenty seeds that
 * stay and one that does not.  A quarter of the bricks turn by up to eleven times in a step. */
static void
test_gyro (void)
{
	/* thin ones that turn by two or three radians in a step of 50 ms, by I and by w: no new spin was found
	 * for them at once, and they went on as if there were no such law */
	static const gdouble stubborn[4][6] = {
		{ 0.1207, 1.5703, 1.6787, 35.1, 39.2, 34.8 },
		{ 0.1213, 1.8169, 1.9162, -23.5, -39.9, 25.1 },
		{ 1.0015, 0.0945, 1.0680, 34.9, 39.4, 39.6 },
		{ 0.0400, 1.9000, 1.9300, 38.0, 39.0, 39.0 },
	};
	const guint32 other = g_random_int ();
	gdouble       worst_spin = 0.0, worst_energy = 0.0;
	guint         seed, n, k;

	for (n = 0; n < G_N_ELEMENTS (stubborn); n++)
	{
		const gdouble *it = stubborn[n], all = 0.25 * (it[0] + it[1] + it[2]);
		gdouble        half[3];

		for (k = 0; k < 3; k++)
			half[k] = sqrt (all - 0.5 * it[k]);
		spin_brick (half, it + 3, 0.05, &worst_spin, &worst_energy);
	}
	g_test_message ("thin and fast: spin off by %.2g at most, energy more by %.2g at most", worst_spin, worst_energy);
	g_assert_cmpfloat (worst_spin, <, 2e-3);
	g_assert_cmpfloat (worst_energy, <, 1e-4);
	for (seed = 1; seed <= 21; seed++)
	{
		GRand *dice_of = g_rand_new_with_seed (seed <= 20 ? seed : other);

		worst_spin = worst_energy = 0.0;
		for (n = 0; n < 60; n++)
		{
			const gdouble most = n % 4u == 3u ? 400.0 : n % 2u == 0 ? 5.0 : 40.0;
			gdouble       half[3], fast[3];

			for (k = 0; k < 3; k++)
				half[k] = exp (g_rand_double_range (dice_of, -3.0, 0.0));
			for (k = 0; k < 3; k++)
				fast[k] = g_rand_double_range (dice_of, -most, most);
			spin_brick (half, fast, n % 3u == 0 ? 0.05 : FRAME, &worst_spin, &worst_energy);
		}
		g_rand_free (dice_of);
		g_test_message ("seed %u: 60 bricks, 600 steps of 17 and 50 ms: spin off by %.2g at most, energy more by %.2g at most", seed <= 20 ? seed : other, worst_spin, worst_energy);
		g_assert_cmpfloat (worst_spin, <, 2e-3);
		g_assert_cmpfloat (worst_energy, <, 1e-4);
	}
}

/* a book that spins about its middle axis turns over (Dzhanibekov); a ball does as ever */
static void
test_turns_over (void)
{
	guint on;

	for (on = 0; on < 2; on++)
	{
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		const guint                 book = soft_box (world, 1.0, 0.15, 0.1, 0.02, 0.0, 0.0, 0.0);
		const gfloat                spin[3] = { 0.01f, 8.0f, 0.01f };
		gfloat                      w[3];
		gdouble                     least = 1.0;
		guint                       i;

		lrg_dynamics_world_set_keeps_spin (world, on == 1);
		g_assert_true (lrg_dynamics_world_set_inertia_diagonal (world, book, 1.0f, 2.0f, 3.0f, NULL));
		g_assert_true (lrg_dynamics_world_set_damping (world, book, 0.0f, 0.0f, NULL));
		g_assert_true (lrg_dynamics_world_set_angular_velocity (world, book, spin, NULL));
		for (i = 0; i < 300; i++)
		{
			gfloat       q[4], up[3];
			const gfloat axis[3] = { 0.0f, 1.0f, 0.0f };

			lrg_dynamics_world_step (world, (gfloat) FRAME, NULL, NULL);
			lrg_dynamics_world_get_orientation (world, book, q, NULL);
			lrg_math3d_quat_rotate_vector (q, axis, up);
			least = MIN (least, up[1]);
		}
		lrg_dynamics_world_get_angular_velocity (world, book, w, NULL);
		g_test_message ("%s: its middle axis gets to %.2f of where it was", on ? "keeps its spin" : "as ever", least);
		if (on)
			g_assert_cmpfloat (least, <, -0.9);
		else
			g_assert_cmpfloat (least, >, 0.99);
	}
}

/* rope_keeps_speed: the middle of a rope of two pieces swings in steps of 10 ms.  As it comes through
 * the lowest place they become @then.  How far it swings after that, by how far before */
static gdouble
swing_rope (gboolean keeps,
            gdouble  then)
{
	g_autoptr(LrgRope) rope = lrg_rope_new (2, 2.0f);
	gdouble            t = 0.0, before = 0.0, after = 0.0, dt = 0.01, was = 0.0;
	gboolean           changed = FALSE;

	g_assert_false (lrg_rope_get_keeps_speed (rope));
	lrg_rope_set_keeps_speed (rope, keeps);
	g_assert_true (lrg_rope_get_keeps_speed (rope) == keeps);
	lrg_rope_set_damping (rope, 1.0f);
	lrg_rope_set_iterations (rope, 60);
	while (t < 12.0)
	{
		/* what holds it is moved aside at first, and stays there */
		const gfloat z = 0.3f * (gfloat) MIN (t / 0.2, 1.0), from[3] = { -0.5f, 0.0f, z }, to[3] = { 0.5f, 0.0f, z };
		gdouble      off;

		lrg_rope_set_anchors (rope, from, to);
		lrg_rope_step (rope, (gfloat) dt);
		t += dt;
		off = lrg_rope_get_points (rope, NULL)[5] - z;
		if (t > 3.0 && !changed)
		{
			before = MAX (before, fabs (off));
			if (t > 6.0 && was * off <= 0.0)
			{
				changed = TRUE;
				dt = then;
				after = 0.0;
				t = 6.0;
			}
		}
		/* the first swing to one side */
		else if (changed && t < 6.6)
			after = MAX (after, fabs (off));
		was = off;
	}
	return after / before;
}

static void
test_rope_keeps (void)
{
	const gdouble even = swing_rope (FALSE, 0.01);
	guint         i;

	for (i = 0; i < 3; i++)
	{
		static const gdouble then[] = { 0.0025, 0.005, 0.02 };
		const gdouble        off = swing_rope (FALSE, then[i]), on = swing_rope (TRUE, then[i]);

		g_test_message ("steps of 10 ms and then %.1f: a rope swings on by %.2f of before, %.2f with the switch; %.2f in even steps", 1000.0 * then[i], off, on, even);
		g_assert_cmpfloat_with_epsilon (on, even, 0.1);
		g_assert_cmpfloat (fabs (off - even), >, 0.3);
	}
}

/* slope_rests, braked_never_rests: a rope between two points of the same height on a slope of 20
 * degrees, straight at first, with 0.6 m to spare.  Friction is 0.5, and tan 20 is 0.36.  How far its
 * points go in the last of six seconds, m; @out_most: by how much its energy ever grew once it lay, J by kg */
static gdouble
lie_on_slope (gboolean rests,
              gdouble  degrees,
              gdouble *out_most)
{
	g_autoptr(LrgRope) rope = lrg_rope_new (16, 1.6f);
	const gdouble      a = degrees * G_PI / 180.0;
	const gfloat       plane[4] = { 0.0f, (gfloat) cos (a), (gfloat) sin (a), 0.0f }, from[3] = { -0.5f, 0.0f, 0.0f }, to[3] = { 0.5f, 0.0f, 0.0f };
	gfloat             was[51];
	const gfloat      *p;
	gdouble            far_off = 0.0, before = 0.0;
	guint              i, k;

	g_assert_false (lrg_rope_get_rests (rope));
	lrg_rope_set_rests (rope, rests);
	g_assert_true (lrg_rope_get_rests (rope) == rests);
	lrg_rope_set_anchors (rope, from, to);
	*out_most = 0.0;
	for (i = 0; i < 360; i++)
	{
		gdouble high = 0.0, moving = 0.0;

		p = lrg_rope_get_points (rope, NULL);
		if (i == 300)
			memcpy (was, p, sizeof was);
		{
			gfloat step_was[51];

			memcpy (step_was, p, sizeof step_was);
			for (k = 1; k < 16; k++)
				g_assert_true (lrg_rope_set_point_plane (rope, k, plane, 0.5f));
			lrg_rope_step (rope, (gfloat) FRAME);
			p = lrg_rope_get_points (rope, NULL);
			for (k = 0; k < 51; k++)
				moving += 0.5 * pow ((p[k] - step_was[k]) / FRAME, 2.0);
		}
		for (k = 0; k < 17; k++)
			high += G * p[3 * k + 1];
		/* from when it has touched down: by the kg of each point */
		if (i > 60)
			*out_most = MAX (*out_most, high + moving - before);
		before = i <= 60 ? high + moving : MIN (before, high + moving);
	}
	for (k = 0; k < 51; k++)
		far_off = MAX (far_off, fabs (p[k] - was[k]));
	return far_off;
}

static void
test_rope_rests (void)
{
	gdouble       most, still;
	const gdouble off = lie_on_slope (FALSE, 20.0, &most), on = lie_on_slope (TRUE, 20.0, &still);

	g_test_message ("a rope on a slope of 20 degrees goes %.3f mm in the last of six seconds, %.3f mm with rests; energy more by %.2g J/kg at most", 1000.0 * off, 1000.0 * on, still);
	g_assert_cmpfloat (off, >, 1e-3);
	g_assert_cmpfloat (on, <, 1e-5);
	g_assert_cmpfloat (still, <, 1e-3);
}

/* old_stretch_fades, steady_stretch_is_the_same: how much cloth is too long, that hangs in @substeps */
static gdouble
hang_cloth (gboolean steady,
            guint    rows,
            guint    substeps,
            gdouble  dt)
{
	g_autoptr(LrgCloth) cloth = lrg_cloth_new_grid (6, rows, 0.5f, 0.1f * (rows - 1));
	const gfloat        down[3] = { 0.0f, (gfloat) -G, 0.0f };
	guint               i;

	lrg_cloth_set_gravity (cloth, down);
	lrg_cloth_set_compliance (cloth, 20.0f, 1e9f, 1e9f);
	lrg_cloth_set_substeps (cloth, substeps);
	g_object_set (cloth, "lra-mode", 0, "damping", 3.0f, "steady-compliance", steady, NULL);
	for (i = 0; i < 6; i++)
		g_assert_true (lrg_cloth_pin (cloth, i));
	for (i = 0; i * dt < 6.0; i++)
		lrg_cloth_step (cloth, (gfloat) dt);
	return lrg_cloth_get_max_stretch (cloth) - 1.0;
}

static void
test_cloth_steady (void)
{
	static const struct { guint substeps; gdouble dt; } ways[] = { { 4, FRAME }, { 8, FRAME }, { 16, FRAME }, { 32, FRAME }, { 8, 0.5 * FRAME } };
	static const guint                                  rows[] = { 2, 11 };
	guint                                               i, r;

	for (r = 0; r < 2; r++)
	{
		gdouble off[5], on[5];

		for (i = 0; i < 5; i++)
		{
			off[i] = hang_cloth (FALSE, rows[r], ways[i].substeps, ways[i].dt);
			on[i] = hang_cloth (TRUE, rows[r], ways[i].substeps, ways[i].dt);
			g_test_message ("%u rows, %2u substeps in %.1f ms: %.3f %% too long, and %.3f %% with steady-compliance", rows[r], ways[i].substeps, 1000.0 * ways[i].dt, 100.0 * off[i], 100.0 * on[i]);
		}
		/* with what it has at first nothing changes but digits */
		g_assert_cmpfloat_with_epsilon (on[1], off[1], 1e-2 * off[1] + 1e-5);
		g_assert_cmpfloat (off[0], >, 30.0 * off[3]);
		/* one row hangs as the theorem has it.  Where one hangs on the other, one round a substep
		 * is not all that it takes, and coarse steps leave them a little longer. */
		for (i = 0; i < 5; i++)
			g_assert_cmpfloat_with_epsilon (on[i], on[3], (r == 0 ? 0.05 : 0.25) * on[3]);
	}
}

/* the part "dynamics" of a level, and that a world somebody set by hand is left alone */
static void
test_part (void)
{
	g_autoptr(LrgWorld3D) level = lrg_world3d_new ();
	LrgDynamicsWorld     *physics = lrg_world3d_ensure_physics (level);
	LrgSubstanceParts    *parts = lrg_substance_parts_get_default ();

	lrg_world3d_step (level, (gfloat) FRAME);
	g_assert_false (lrg_dynamics_world_get_keeps_spin (physics));
	g_assert_false (lrg_dynamics_world_get_pushes_at_one_place (physics));
	lrg_dynamics_world_set_keeps_spin (physics, TRUE);
	lrg_substance_parts_set (parts, "soft", LRG_SUBSTANCE_SWITCH_ON);
	lrg_world3d_step (level, (gfloat) FRAME);
	g_assert_true (lrg_dynamics_world_get_keeps_spin (physics));
	g_assert_false (lrg_dynamics_world_get_pushes_at_one_place (physics));
	lrg_substance_parts_set (parts, "dynamics", LRG_SUBSTANCE_SWITCH_ON);
	lrg_world3d_step (level, (gfloat) FRAME);
	g_assert_true (lrg_dynamics_world_get_keeps_spin (physics));
	g_assert_true (lrg_dynamics_world_get_pushes_at_one_place (physics));
	lrg_substance_parts_set (parts, "dynamics", LRG_SUBSTANCE_SWITCH_UNSAID);
	lrg_substance_parts_set (parts, "soft", LRG_SUBSTANCE_SWITCH_UNSAID);
	lrg_world3d_step (level, (gfloat) FRAME);
	g_assert_false (lrg_dynamics_world_get_keeps_spin (physics));
	g_assert_false (lrg_dynamics_world_get_pushes_at_one_place (physics));
}

/* a rod of three nodes that is pushed evenly for one frame of @n1 substeps, and then goes on
 * with @n2: m/s, of 1 */
static gdouble
push_and_coast (guint n1,
                guint n2)
{
	g_autoptr(LrgStuff)     stuff = soft_stuff (1000.0, 1e8, 0.35, 0.0);
	g_autoptr(LrgSoftWorld) world = soft_world (0.0, n1);
	g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (stuff);
	gfloat                  force[15] = { 0.0f };
	guint                   i;

	(void) soft_bar (rods, 0.4, 0.01, 5);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	for (i = 0; i < 5; i++)
		force[3 * i + 2] = (gfloat) (lrg_soft_thing_get_mass (LRG_SOFT_THING (rods)) / 0.4 / FRAME);
	g_assert_true (lrg_soft_rods_set_force (rods, force, 15));
	lrg_soft_world_step (world, FRAME);
	g_assert_true (lrg_soft_rods_set_force (rods, NULL, 0));
	lrg_soft_world_set_quality (world, n2, 200);
	for (i = 0; i < 30; i++)
		lrg_soft_world_step (world, FRAME);
	return lrg_soft_thing_get_velocities (LRG_SOFT_THING (rods), NULL)[8];
}

/* A push is worth what it is, whatever the number of substeps after it.  Two steps back carried it
 * on by half of the next substep (coast_closed), up to a quarter here; since the solver begins
 * afresh where substeps change and after a blow, no more. */
static void
test_coast (void)
{
	guint i;

	for (i = 0; i < 12; i++)
	{
		const guint   n1 = (guint) g_test_rand_int_range (2, 33);
		guint         n2 = (guint) g_test_rand_int_range (2, 33);
		gdouble       got;

		if (n2 == n1)
			n2++;
		got = push_and_coast (n1, n2);
		g_test_message ("a push of 1 m/s in %u substeps, then %u: %.4f m/s; two steps back alone would have %.4f", n1, n2, got, 1.0 + 0.5 / n2);
		g_assert_cmpfloat_with_epsilon (got, 1.0, 1e-3);
	}
}

/* how fast a rod of @stiffness leaves a floor that it met flat with 1 m/s, @part of a step
 * after a step began; by its momentum.  @out_energy: by what it brought */
static gdouble
drop_flat (gdouble  stiffness,
           guint    substeps,
           gdouble  part,
           gdouble *out_energy)
{
	static const gdouble       share[3] = { 0.25, 0.5, 0.25 };
	g_autoptr(LrgStuff)        stuff = soft_stuff (1000.0, stiffness, 0.35, 0.0);
	g_autoptr(LrgSoftWorld)    world = soft_world (0.0, substeps);
	g_autoptr(LrgSoftRods)     rods = lrg_soft_rods_new (stuff);
	g_autoptr(LrgPhysicsShape) box = lrg_physics_shape_new_box (1.0f, 0.5f, 1.0f);
	const gfloat               r = 0.01f;
	const gfloat              *v;
	gfloat                     points[9] = { 0.0f }, m[16];
	gdouble                    speed = 0.0, energy = 0.0, mass;
	guint                      i;

	for (i = 0; i < 3; i++)
	{
		points[3 * i] = 0.05f * i;
		points[3 * i + 1] = (gfloat) (r + 6.0 * FRAME + part * FRAME / substeps);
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
	for (i = 0; i < 40; i++)
		lrg_soft_world_step (world, FRAME);
	v = lrg_soft_thing_get_velocities (LRG_SOFT_THING (rods), NULL);
	for (i = 0; i < 3; i++)
	{
		speed += share[i] * v[3 * i + 1];
		energy += share[i] * v[3 * i + 1] * v[3 * i + 1];
	}
	*out_energy = energy;
	return speed;
}

/* touching_step_gives_no_more: a touch gives back no more than it got, wherever in a step it is met.
 * With two steps back it left with up to 5/4 of its speed (touch_throws_iff). */
static void
test_leaves (void)
{
	guint n, i;

	for (n = 1; n <= 16; n *= 4)
	{
		gdouble most = 0.0, fastest = 0.0;

		for (i = 0; i < 40; i++)
		{
			gdouble energy, speed = drop_flat (i % 2u == 0 ? 1e9 : 1e-3, n, i / 40.0, &energy);

			most = MAX (most, energy);
			fastest = MAX (fastest, speed);
		}
		g_test_message ("%u substeps, 40 rods that met it anywhere in a step: leave with %.4f of their speed and %.4f of their energy at most", n, fastest, most);
		g_assert_cmpfloat (most, <=, 1.0 + 1e-4);
	}
}

/* first_step_brakes: damping turns nothing round, however strong.  Two steps back do
 * (soft_damping_reverses_iff).  A rod that flies through water
 * that stands still, in one frame of two substeps. */
static void
test_reverse (void)
{
	gdouble after[2];
	guint   n, i;

	for (n = 1; n <= 2; n++)
	{
		g_autoptr(LrgStuff)     stuff = soft_stuff (100.0, 1e8, 0.35, 0.0);
		g_autoptr(LrgSoftWorld) world = soft_world (0.0, n);
		g_autoptr(LrgSoftRods)  rods = lrg_soft_rods_new (stuff);
		gdouble                 mass;

		(void) soft_bar (rods, 0.4, 0.002, 5);
		lrg_soft_world_set_air (world, 1000.0, NULL);
		lrg_soft_world_add (world, LRG_SOFT_THING (rods));
		mass = lrg_soft_thing_get_mass (LRG_SOFT_THING (rods));
		for (i = 0; i < 5; i++)
		{
			const gfloat push[3] = { 0.0f, 0.0f, (gfloat) (2.0 * mass * (i % 4u == 0 ? 0.125 : 0.25)) };

			g_assert_true (lrg_soft_thing_push (LRG_SOFT_THING (rods), i, push));
		}
		lrg_soft_world_step (world, FRAME);
		after[n - 1u] = lrg_soft_thing_get_velocities (LRG_SOFT_THING (rods), NULL)[8] / 2.0;
	}
	{
		/* what brakes is the same for all of a frame: from one long step to two short ones */
		const gdouble z = 0.5 * (1.0 / after[0] - 1.0), said = (4.0 / 3.0 / (1.0 + z) - 1.0 / 3.0) / (1.0 + 2.0 * z / 3.0);

		g_test_message ("c h / m = %.2f: after two steps %.4f of its speed, two steps back would have %.4f", z, after[1], said);
		/* two steps back would turn it round there; the solver goes one step back for what is braked so hard */
		g_assert_cmpfloat (z, >, 3.0);
		g_assert_cmpfloat (said, <, 0.0);
		g_assert_cmpfloat (after[1], >=, 0.0);
		g_assert_cmpfloat (after[1], <=, 1.0);
	}
}

/* friction_pair_can_turn, pair_angular: a counterexample.  A ball slides over a free block in empty
 * space, @deep in it.  Friction takes hold of each at its own surface. */
static void
test_friction_turns (void)
{
	const gdouble deep[3] = { 0.0, 0.015, 0.015 };
	gdouble       off[3];
	guint         n;

	for (n = 0; n < 3; n++)
	{
		g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
		g_autoptr(LrgPhysicsShape)  round = lrg_physics_shape_new_sphere (0.2f);
		const gfloat                at[3] = { 0.0f, (gfloat) (0.3 - deep[n]), 0.0f }, fast[3] = { 2.0f, -0.2f, 0.0f };
		guint                       ids[2], s, i;
		gdouble                     l[2], slid = 0.0;

		lrg_dynamics_world_set_pushes_at_one_place (world, n == 2);
		ids[0] = soft_box (world, 5.0, 0.5, 0.1, 0.5, 0.0, 0.0, 0.0);
		g_assert_true (lrg_dynamics_world_add_body (world, round, LRG_DYNAMICS_BODY_DYNAMIC, 2.0f, at, NULL, &ids[1], NULL));
		for (i = 0; i < 2; i++)
		{
			g_assert_true (lrg_dynamics_world_set_damping (world, ids[i], 0.0f, 0.0f, NULL));
			g_assert_true (lrg_dynamics_world_set_body_material (world, ids[i], 0.5f, 0.0f, NULL));
		}
		g_assert_true (lrg_dynamics_world_set_linear_velocity (world, ids[1], fast, NULL));
		for (s = 0; s < 2; s++)
		{
			l[s] = 0.0;
			for (i = 0; i < 2; i++)
			{
				LrgSolverBody b;

				g_assert_true (lrg_dynamics_world_get_solver_body (world, ids[i], &b, NULL));
				l[s] += ((gdouble) b.position[0] * b.linear_velocity[1] - (gdouble) b.position[1] * b.linear_velocity[0]) / b.inv_mass + b.angular_velocity[2] / b.inv_inertia[8];
				if (i == 1)
					slid = 2.0 * (2.0 - b.linear_velocity[0]);
			}
			if (s == 0)
				lrg_dynamics_world_step (world, (gfloat) FRAME, NULL, NULL);
		}
		off[n] = l[1] - l[0];
		g_test_message ("%.3f m deep%s: friction gave %.4f N s, the two got %.6f kg m2/s of spin from nowhere; the formula has %.6f", deep[n], n == 2 ? ", pushed at one place" : "", slid, off[n], n == 2 ? 0.0 : deep[n] * slid);
		if (n == 1)
		{
			g_assert_cmpfloat (slid, >, 0.01);
			g_assert_cmpfloat_with_epsilon (fabs (off[n]), deep[n] * slid, 0.1 * deep[n] * slid);
		}
	}
	g_assert_cmpfloat (fabs (off[1]), >, 5.0 * fabs (off[0]));
	g_assert_cmpfloat (fabs (off[2]), <, 1e-3 * fabs (off[1]));
}

/* edge_keeps_centre: a cloth that nobody holds; and edge_compliance_fades: a counterexample, one
 * that hangs, whose edges give the less the more substeps it has */
static void
test_cloth (void)
{
	gdouble stretch[2];
	guint   s, i, k, n;

	{
		g_autoptr(LrgCloth) cloth = lrg_cloth_new_grid (4, 4, 0.3f, 0.3f);
		const gfloat        none[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat       *p;
		gdouble             now[3] = { 0.0 };

		lrg_cloth_set_gravity (cloth, none);
		g_object_set (cloth, "damping", 0.0f, "drag", 0.0f, NULL);
		/* its masses are by area; a grid of one size pushed at one inner corner */
		{
			const gfloat push[3] = { 0.002f, 0.003f, 0.001f };

			g_assert_true (lrg_cloth_apply_impulse (cloth, 5, push));
		}
		for (s = 0; s < 40; s++)
			lrg_cloth_step (cloth, (gfloat) FRAME);
		p = lrg_cloth_get_velocities (cloth, &n);
		{
			/* momentum by the masses of the library: a third of each triangle */
			const guint32 *t = lrg_cloth_get_indices (cloth, &i);
			const gdouble  third = lrg_cloth_get_total_mass (cloth) / i;
			guint          j;

			for (j = 0; j < i; j++)
				for (k = 0; k < 3; k++)
					now[k] += third * p[3 * t[j] + k];
		}
		g_assert_cmpfloat_with_epsilon (now[0], 0.002, 2e-6);
		g_assert_cmpfloat_with_epsilon (now[1], 0.003, 2e-6);
		g_assert_cmpfloat_with_epsilon (now[2], 0.001, 2e-6);
	}
	for (s = 0; s < 2; s++)
	{
		g_autoptr(LrgCloth) cloth = lrg_cloth_new_grid (6, 12, 0.5f, 1.0f);
		const gfloat        down[3] = { 0.0f, (gfloat) -G, 0.0f };

		lrg_cloth_set_gravity (cloth, down);
		lrg_cloth_set_compliance (cloth, 1.0f, 1.0f, 1.0f);
		lrg_cloth_set_substeps (cloth, s == 0 ? 4 : 32);
		g_object_set (cloth, "lra-mode", 0, "damping", 3.0f, NULL);
		for (i = 0; i < 6; i++)
			g_assert_true (lrg_cloth_pin (cloth, i));
		for (i = 0; i < 300; i++)
			lrg_cloth_step (cloth, (gfloat) FRAME);
		stretch[s] = lrg_cloth_get_max_stretch (cloth);
	}
	g_test_message ("one compliance, 4 and 32 substeps: longest edge %.4f and %.4f of its length", stretch[0], stretch[1]);
	g_assert_cmpfloat (stretch[0] - 1.0, >, 3.0 * (stretch[1] - 1.0));
}

/* moves_keep, runs_keep, soaks_keep: the water of a coat */
static void
test_water (void)
{
	static const gchar *const all[] = { "sheep-fleece", "dog-coat", "human-hair" };
	guint                     n, i;

	for (n = 0; n < 3; n++)
	{
		g_autoptr(LrgConditionSurface) skin = lrg_condition_surface_new_grid (12, 12, 0.4, 0.4);
		g_autoptr(LrgCoatWater)        coat = NULL;
		LrgCoatTraits                  traits;
		LrgCoatTotals                  first, t;

		g_assert_true (lrg_coat_traits_init (&traits, NULL, (gpointer) all[n]));
		coat = lrg_coat_water_new (skin, &traits);
		lrg_coat_water_get_totals (coat, &first);
		for (i = 0; i < 200; i++)
		{
			if (g_test_rand_int_range (0, 8) == 0)
				(void) lrg_coat_water_splash (coat, NULL, 0.0, dice (0.01, 0.3), dice (0.0, 5.0));
			if (g_test_rand_int_range (0, 40) == 0)
				(void) lrg_coat_water_shake (coat, dice (10.0, 200.0));
			lrg_coat_water_advance (coat, dice (0.005, 0.5));
		}
		lrg_coat_water_get_totals (coat, &t);
		g_assert_cmpfloat (t.arrived, >, 0.01);
		g_assert_cmpfloat_with_epsilon (t.fibre + t.between + t.dripped + t.shaken + t.dried, first.fibre + first.between + t.arrived, 1e-4 * t.arrived);
	}
}

/* take_and_add, mixing_keeps */
static void
test_filling (void)
{
	guint n;

	for (n = 0; n < 200; n++)
	{
		g_autoptr(LrgStuff)       wool = lrg_stuff_find ("wool-filling");
		const gdouble             mass = dice (0.1, 3.0);
		g_autoptr(LrgSoftFilling) all = lrg_soft_filling_new (wool, mass), part = NULL;
		gdouble                   whole, sum;

		whole = lrg_soft_filling_get_mass (all);
		(void) lrg_soft_filling_press (all, 0.5 * lrg_soft_filling_get_room (all), 0.1);
		sum = whole * lrg_soft_filling_get_flat (all);
		part = lrg_soft_filling_take (all, dice (0.01, 4.0));
		g_assert_nonnull (part);
		g_assert_cmpfloat (lrg_soft_filling_get_mass (all), >=, 0.0);
		g_assert_cmpfloat_with_epsilon (lrg_soft_filling_get_mass (all) + lrg_soft_filling_get_mass (part), whole, 1e-12);
		lrg_soft_filling_shake (part, 0.5);
		sum = lrg_soft_filling_get_mass (all) * lrg_soft_filling_get_flat (all) + lrg_soft_filling_get_mass (part) * lrg_soft_filling_get_flat (part);
		g_assert_true (lrg_soft_filling_add (all, part));
		g_assert_cmpfloat_with_epsilon (lrg_soft_filling_get_mass (all), whole, 1e-12);
		g_assert_cmpfloat_with_epsilon (whole * lrg_soft_filling_get_flat (all), sum, 1e-9);
	}
}

/* ==== the formulas alone ==== */

/* lrg_dyn_manifold_solve_velocity (): static in all but name, no symbol of the library */
static void
test_friction (void)
{
	gdouble most_gain = 0.0;
	guint   n;

	for (n = 0; n < 20000; n++)
	{
		const gdouble k0 = exp (dice (-3.0, 3.0)), k1 = exp (dice (-3.0, 3.0)), c = dice (-1.0, 1.0) * sqrt (k0 * k1), most = dice (0.01, 2.0);
		const gdouble v0 = dice (-3.0, 3.0), v1 = dice (-3.0, 3.0), a = dice (0.0, 2.0 * G_PI), r = n % 2u == 0 ? 0.0 : most * dice (0.0, 1.0);
		const gdouble t0 = r * cos (a), t1 = r * sin (a);
		gdouble       n0 = t0 - v0 / k0, n1 = t1 - v1 / k1, size = n0 * n0 + n1 * n1, gain;

		if (size > most * most)
		{
			n0 *= most / sqrt (size);
			n1 *= most / sqrt (size);
		}
		/* friction_in_cone */
		g_assert_cmpfloat (n0 * n0 + n1 * n1, <=, most * most * (1.0 + 1e-12));
		n0 -= t0;
		n1 -= t1;
		gain = v0 * n0 + v1 * n1 + 0.5 * (k0 * n0 * n0 + 2.0 * c * n0 * n1 + k1 * n1 * n1);
		/* fresh_friction_takes_energy, and later_friction_can_add_energy */
		if (n % 2u == 0)
			g_assert_cmpfloat (gain, <=, 1e-12);
		most_gain = MAX (most_gain, gain);
	}
	g_test_message ("friction that goes on from the round before adds up to %.3g J here", most_gain);
	g_assert_cmpfloat (most_gain, >, 0.0);
}

/* normal_only_pushes, normal_takes_energy, bounce_takes_energy; press and friction of look_at_touch () */
static void
test_normal (void)
{
	guint n;

	for (n = 0; n < 20000; n++)
	{
		const gdouble k = exp (dice (-3.0, 3.0)), v = dice (-3.0, 3.0), old = dice (0.0, 2.0), e = dice (0.0, 1.0);
		const gdouble next = MAX (old + (0.0 - v) / k, 0.0), l = next - old, j = (e + 1.0) * fabs (v) / k;
		const gdouble firm = dice (0.1, 100.0), slide = dice (0.0, 1.0), hold = slide + dice (0.0, 1.0), press = dice (-1.0, 5.0), size = dice (0.0, 2.0);
		const gdouble rub = firm * size > hold * MAX (press, 0.0) ? slide * MAX (press, 0.0) / size * size : firm * size;

		g_assert_cmpfloat (next, >=, 0.0);
		g_assert_cmpfloat (v * l + 0.5 * k * l * l, <=, 1e-12);
		g_assert_cmpfloat (-fabs (v) * j + 0.5 * k * j * j, <=, 1e-12);
		g_assert_cmpfloat (rub, <=, hold * MAX (press, 0.0) + 1e-12);
	}
}

/* spring_step_is_stable, soft_damping_takes, safe_step_takes, euler_keeps, implicit_spring_takes_energy;
 * joint_is_implicit for axis_solve_velocity () of lrg-joint.c */
static void
test_steps (void)
{
	guint n;

	for (n = 0; n < 20000; n++)
	{
		const gdouble m = exp (dice (-2.0, 2.0)), k = exp (dice (-3.0, 6.0)), c = dice (0.0, 5.0), h = exp (dice (-4.0, 1.0)), b = 2.0 * h / 3.0;
		const gdouble x1 = dice (-1.0, 1.0), v1 = dice (-1.0, 1.0), x = dice (-1.0, 1.0), v = dice (-1.0, 1.0);
		const gdouble xs = x + (x - x1) / 3.0, vh = v + (v - v1) / 3.0;
		const gdouble v2 = (m * vh - b * k * xs) / (m + b * c + b * b * k), x2 = xs + b * v2;
		const gdouble was = m * (v * v + pow (2.0 * v - v1, 2.0)) + k * (x * x + pow (2.0 * x - x1, 2.0));
		const gdouble now = m * (v2 * v2 + pow (2.0 * v2 - v, 2.0)) + k * (x2 * x2 + pow (2.0 * x2 - x, 2.0));
		const gdouble t = dice (0.5, 1.0);
		gdouble       y, w, soft, bias, imp;

		g_assert_cmpfloat (now, <=, was * (1.0 + 1e-12));
		/* against a touch: pushed only below 0 */
		y = x + h * v;
		w = v;
		if (y < 0.0)
		{
			w = (m * v - h * k * (x + h * (1.0 - t) * v)) / (m + h * h * k * t);
			y = x + h * ((1.0 - t) * v + t * w);
			/* parts within the step: the push would have been a pull, so there is none */
			if (y > 0.0)
				continue;
		}
		g_assert_cmpfloat (m * w * w + k * pow (MIN (y, 0.0), 2.0), <=, (m * v * v + k * pow (MIN (x, 0.0), 2.0)) * (1.0 + 1e-12));
		w = (m * v - h * k * x) / (m + h * h * k);
		y = x + h * w;
		g_assert_cmpfloat_with_epsilon ((m * w * w + k * y * y) * (1.0 + h * h * k / m), m * v * v + k * x * x, 1e-9 * (m * v * v + k * x * x));
		/* a joint: @x too far, that gets less with @v */
		soft = 1.0 / (h * (c + h * k));
		bias = h * k * soft * x;
		imp = (v - bias) / (1.0 / m + soft);
		g_assert_cmpfloat_with_epsilon (imp, h * (c * (v - imp / m) - k * (x - h * (v - imp / m))), 1e-8 * (1.0 + fabs (imp)) * (1.0 + h * h * k + h * c));
	}
}

/* expected_solves, without_step_runs_away: aim_step () of lrg-living-balance.c, against small steps
 * of the weight on its leg, pressed somewhere within the feet */
static void
test_capture (void)
{
	guint n, i;

	for (n = 0; n < 50; n++)
	{
		const gdouble w = sqrt (G / dice (0.7, 1.2)), edge = 0.1, time = dice (0.1, 0.6), dt = time / 20000.0;
		gdouble       x = dice (-0.1, 0.1), v, y, u;
		const gdouble out = dice (0.001, 0.1);

		v = (edge + out - x) * w;
		y = x;
		u = v;
		for (i = 0; i < 20000; i++)
		{
			/* once at the edge all the time, once anywhere */
			v += dt * w * w * (x - edge);
			x += dt * v;
			u += dt * w * w * (y - (n % 2u == 0 ? edge * sin (0.01 * i) : -edge));
			y += dt * u;
		}
		g_assert_cmpfloat_with_epsilon (x + v / w, edge + out * exp (w * time), 1e-3);
		g_assert_cmpfloat (y + u / w, >=, edge + out * exp (w * time) - 1e-3);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/proofs/real/pair", test_pair);
	g_test_add_func ("/proofs/real/keep", test_keep);
	g_test_add_func ("/proofs/real/rope-speed-jumps", test_rope);
	g_test_add_func ("/proofs/real/free-turning-changes-spin", test_tumble);
	g_test_add_func ("/proofs/real/coast", test_coast);
	g_test_add_func ("/proofs/real/touch-throws", test_leaves);
	g_test_add_func ("/proofs/real/damping-reverses", test_reverse);
	g_test_add_func ("/proofs/real/friction-turns", test_friction_turns);
	g_test_add_func ("/proofs/switch/gyro", test_gyro);
	g_test_add_func ("/proofs/switch/turns-over", test_turns_over);
	g_test_add_func ("/proofs/switch/rope", test_rope_keeps);
	g_test_add_func ("/proofs/switch/rope-rests", test_rope_rests);
	g_test_add_func ("/proofs/switch/cloth", test_cloth_steady);
	g_test_add_func ("/proofs/switch/part", test_part);
	g_test_add_func ("/proofs/real/cloth-edges", test_cloth);
	g_test_add_func ("/proofs/real/water", test_water);
	g_test_add_func ("/proofs/real/filling", test_filling);
	g_test_add_func ("/proofs/formula/friction", test_friction);
	g_test_add_func ("/proofs/formula/normal", test_normal);
	g_test_add_func ("/proofs/formula/steps", test_steps);
	g_test_add_func ("/proofs/formula/capture", test_capture);
	return g_test_run ();
}
