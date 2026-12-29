/* test-soft-springs.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftSpring: how hard, how short, when it goes aside, keeps a set, tires and snaps;
 * between bodies; and against a wire that is wound to the same coil.
 */

#include "lrg-soft-test.h"

static LrgStuff *
spring_steel (void)
{
	LrgStuff *steel = soft_stuff (7850, 2.06e11, 0.29, 0.002);

	lrg_stuff_set_number (steel, "yield-strength", 1.2e9);
	lrg_stuff_set_number (steel, "tensile-strength", 1.6e9);
	lrg_stuff_set_number (steel, "fatigue-strength", 5.4e8);
	lrg_stuff_set_number (steel, "strain-at-break", 0.1);
	return steel;
}

#define SHEAR (2.06e11 / 2.58)

static void
test_coil (void)
{
	g_autoptr(LrgStuff)      steel = spring_steel ();
	g_autoptr(LrgSoftSpring) coil = lrg_soft_spring_new_coil (steel, 0.003, 0.03, 8, 0.1);
	g_autoptr(LrgSoftSpring) slender = lrg_soft_spring_new_coil (steel, 0.003, 0.02, 20, 0.2);
	const gdouble            rate = SHEAR * pow (0.003, 4) / (8 * pow (0.03, 3) * 8);
	gdouble                  slope = 0.0;

	g_assert_null (lrg_soft_spring_new_coil (steel, 0.003, 0.003, 8, 0.1));
	g_assert_null (lrg_soft_spring_new_coil (steel, -1, 0.03, 8, 0.1));
	g_assert_cmpint (lrg_soft_spring_get_kind (coil), ==, LRG_SOFT_SPRING_COIL);
	physics_check ("soft", "coil of 3 mm wire, 30 mm wide, 8 turns: its rate", "G d^4 / 8 D^3 n", "N/m", rate, lrg_soft_spring_get_rate (coil), 0.001 * rate);
	physics_check ("soft", "pressed by 20 mm", "k x", "N", 0.02 * rate, lrg_soft_spring_get_force (coil, 0.08, &slope), 0.001 * 0.02 * rate);
	g_assert_cmpfloat_with_epsilon (slope, rate, 1e-6 * rate);
	g_assert_cmpfloat (lrg_soft_spring_get_force (coil, 0.11, NULL), <, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_soft_spring_get_shortest (coil), 0.03, 1e-9);
	/* wire on wire */
	lrg_soft_spring_set_pace (coil, 1, 0, 1, 0);
	g_assert_cmpfloat (lrg_soft_spring_get_force (coil, 0.028, NULL), >, 0.072 * rate + 30 * 0.0019 * rate);
	/* never aside when L0 < 2.63 D / a, a = 0.5 with both ends level: 5.26 D for steel */
	g_assert_cmpfloat (lrg_soft_spring_get_buckling (coil), ==, 0.0);
	g_assert_cmpfloat (lrg_soft_spring_get_buckling (slender), >, 0.0);
	{
		/* the shortest that does, against the number of the books */
		gdouble low = 0.05, high = 0.2;
		guint   i;

		for (i = 0; i < 30; i++)
		{
			g_autoptr(LrgSoftSpring) one = lrg_soft_spring_new_coil (steel, 0.003, 0.02, 10, 0.5 * (low + high));

			if (lrg_soft_spring_get_buckling (one) > 0.0)
				high = 0.5 * (low + high);
			else
				low = 0.5 * (low + high);
		}
		physics_check ("soft", "the shortest steel coil that can go aside, by its width", "Gopinath and Mayuram: 2.63 / 0.5", "1", 5.26, low / 0.02, 0.05);
	}
	slope = lrg_soft_spring_get_force (slender, 0.2 - 1.5 * lrg_soft_spring_get_buckling (slender), NULL);
	lrg_soft_spring_set_guided (slender, TRUE);
	g_assert_cmpfloat (lrg_soft_spring_get_buckling (slender), ==, 0.0);
	g_assert_cmpfloat (lrg_soft_spring_get_force (slender, 0.2 - 1.5 * (0.2 - 0.12) / 1.5, NULL), >, slope * 0.9);
	/* 1/2 sqrt (k / m) of the turns that work */
	physics_check ("soft", "the first note of a coil itself", "1/2 sqrt (k / m)", "Hz", 0.5 * sqrt (rate / (7850 * G_PI * 0.0015 * 0.0015 * G_PI * 0.03 * 8)), lrg_soft_spring_get_note (coil), 1.0);
	g_assert_cmpfloat_with_epsilon (lrg_soft_spring_get_mass (coil), 7850 * G_PI * 0.0015 * 0.0015 * G_PI * 0.03 * 10, 1e-6);
}

static void
test_others (void)
{
	g_autoptr(LrgStuff)      steel = spring_steel ();
	g_autoptr(LrgSoftSpring) leaf = lrg_soft_spring_new_leaf (steel, 0.5, 0.06, 0.006, 1, 0.1);
	g_autoptr(LrgSoftSpring) pack = lrg_soft_spring_new_leaf (steel, 0.5, 0.06, 0.006, 6, 0.1);
	g_autoptr(LrgSoftSpring) torsion = lrg_soft_spring_new_torsion (steel, 0.002, 0.016, 5, 1.5);

	g_assert_null (lrg_soft_spring_new_leaf (steel, 0.5, 0.06, 0.006, 0, 0.1));
	g_assert_null (lrg_soft_spring_new_torsion (steel, 0.002, 0.016, 0, 1.5));
	physics_check ("soft", "a leaf of 60 x 6 mm, 50 cm", "E b t^3 / 4 L^3", "N/m", 2.06e11 * 0.06 * 2.16e-7 / 0.5, lrg_soft_spring_get_rate (leaf), 5);
	physics_check ("soft", "six of them, cut to a triangle", "E n b t^3 / 6 L^3", "N/m", 2.06e11 * 6 * 0.06 * 2.16e-7 / 0.75, lrg_soft_spring_get_rate (pack), 25);
	physics_check ("soft", "a torsion spring of 2 mm wire, 16 mm, 5 turns", "E d^4 / 64 D n", "N m", 2.06e11 * 1.6e-11 / (64 * 0.016 * 5), lrg_soft_spring_get_rate (torsion), 1e-3);
	g_assert_cmpfloat (lrg_soft_spring_get_note (leaf), >, 0.0);
	g_assert_cmpfloat (lrg_soft_spring_get_note (torsion), >, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_soft_spring_get_length (torsion), 1.5, 1e-9);
}

/* a body on a coil: it swings, and stands where its weight says */
static void
test_swing (void)
{
	g_autoptr(LrgStuff)         steel = spring_steel ();
	g_autoptr(LrgSoftSpring)    coil = lrg_soft_spring_new_coil (steel, 0.005, 0.05, 6, 0.3);
	g_autoptr(LrgSoftWorld)     world = soft_world (9.81, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 9.81);
	const gdouble               rate = lrg_soft_spring_get_rate (coil), mass = 20;
	const guint                 body = soft_box (physics, mass, 0.05, 0.05, 0.05, 0, 0.35, 0);
	const gfloat                low[3] = { 0, 0, 0 }, under[3] = { 0, -0.05f, 0 };
	gfloat                      at[3];
	gdouble                     before = 0.0, first = 0.0, last = 0.0, middle = 0.3 + 0.05 - mass * 9.81 / rate, high = 0.0, late = 0.0;
	guint                       i, times = 0;
	GError                     *error = NULL;

	lrg_soft_spring_set_guided (coil, TRUE);
	lrg_soft_spring_set_pace (coil, 0, 1, 1, 0);
	lrg_dynamics_world_set_damping (physics, body, 0, 0, NULL);
	g_assert_false (lrg_soft_spring_fit (coil, physics, 4711, low, body, under, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_true (lrg_soft_spring_fit (coil, physics, LRG_DYNAMICS_WORLD_BODY, low, body, under, &error));
	g_assert_no_error (error);
	for (i = 1; i <= 600; i++)
	{
		gdouble now;

		soft_run (world, physics, FRAME);
		soft_place (physics, body, at);
		now = at[1] - middle;
		if (i < 60)
			high = MAX (high, now);
		if (i > 540)
			late = MAX (late, now);
		if (before < 0.0 && now >= 0.0)
		{
			last = (i - now / (now - before)) * FRAME;
			if (times++ == 0)
				first = last;
		}
		before = now;
	}
	physics_check ("soft", "20 kg on a coil: how often it swings", "sqrt (k / m) / 2 pi", "Hz", sqrt (rate / mass) / (2 * G_PI), (times - 1) / (last - first), 0.01 * sqrt (rate / mass) / (2 * G_PI));
	physics_check ("soft", "and how much of that is left after 9 s without damping", "all of it", "1", 1.0, late / high, 0.1);
	/* with the damping of a car it comes to rest where its weight is borne */
	lrg_soft_spring_set_pace (coil, 200, 1, 1, 0);
	soft_run (world, physics, 6.0);
	soft_place (physics, body, at);
	physics_check ("soft", "and where it stands at last", "m g / k", "mm", 1e3 * mass * 9.81 / rate, 1e3 * (0.35 - at[1]), 0.01 * 1e3 * mass * 9.81 / rate);
	lrg_soft_spring_take_out (coil);
	soft_run (world, physics, 0.5);
	soft_place (physics, body, at);
	g_assert_cmpfloat (at[1], <, -0.5);
}

/* a lid on a torsion spring */
static void
test_torsion (void)
{
	g_autoptr(LrgStuff)         steel = spring_steel ();
	g_autoptr(LrgSoftSpring)    spring = lrg_soft_spring_new_torsion (steel, 0.004, 0.03, 6, 0.0);
	g_autoptr(LrgSoftWorld)     world = soft_world (0.0, 4);
	g_autoptr(LrgDynamicsWorld) physics = soft_bodies (world, 0.0);
	const guint                 body = soft_box (physics, 2, 0.2, 0.02, 0.2, 0, 0, 0);
	const gfloat                axis[3] = { 0, 1, 0 }, none[3] = { 0, 0, 0 }, torque[3] = { 0, 1.0f, 0 };
	const gdouble               rate = lrg_soft_spring_get_rate (spring);
	gfloat                      turn[4];
	guint                       i;

	lrg_soft_spring_set_pace (spring, 300, 1, 1, 0);
	g_assert_true (lrg_soft_spring_fit (spring, physics, LRG_DYNAMICS_WORLD_BODY, axis, body, none, NULL));
	for (i = 0; i < 600; i++)
	{
		lrg_dynamics_world_apply_torque (physics, body, torque, NULL);
		soft_run (world, physics, FRAME);
	}
	lrg_dynamics_world_get_orientation (physics, body, turn, NULL);
	physics_check ("soft", "a torsion spring under 1 N m: how far it turns", "M / k", "rad", 1.0 / rate, 2 * atan2 (turn[1], turn[3]), 0.02 / rate);
}

static void
hear (LrgSoftSpring *spring,
      guint         *n)
{
	g_assert_true (lrg_soft_spring_get_snapped (spring));
	(*n)++;
}

/* A load a little above what it bears at first makes it longer, and then hangs: the wire has got
 * harder.  One above what it breaks at does not. */
static void
test_harder (void)
{
	static const gdouble above[2] = { 1.05, 1.4 };
	guint                i, k;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgStuff)      steel = spring_steel ();
		g_autoptr(LrgSoftSpring) coil = NULL;
		gdouble                  x = 0.0, v = 0.0, load, was = 0.0;
		const gdouble            h = 1e-4;

		lrg_stuff_set_number (steel, "yield-strength", 1.2e9);
		lrg_stuff_set_number (steel, "tensile-strength", 1.5e9);
		lrg_stuff_set_number (steel, "strain-at-break", 0.1);
		coil = lrg_soft_spring_new_coil (steel, 0.003, 0.03, 8, 0.2);
		load = above[i] * lrg_soft_spring_get_most (coil);
		lrg_soft_spring_set_pace (coil, 1, 1, 0, 0);
		/* it is let down on it slowly, and hangs for 4 s */
		for (k = 0; k < 80000; k++)
		{
			const gdouble pull = -lrg_soft_spring_step (coil, 0.2 + x, h);

			v += h * (load * MIN (k / 40000.0, 1.0) - pull - 60.0 * v) / 10.0;
			x += h * v;
			if (k == 70000)
				was = x;
		}
		g_test_message ("%.2f times what it bears at first: %.0f mm longer for good%s", above[i], 1e3 * (lrg_soft_spring_get_length (coil) - 0.2), lrg_soft_spring_get_snapped (coil) ? ", snapped" : "");
		g_assert_true (lrg_soft_spring_get_snapped (coil) == (i == 1));
		if (i == 0)
		{
			g_assert_cmpfloat_with_epsilon (x, was, 1e-3);
			g_assert_cmpfloat (lrg_soft_spring_get_length (coil), >, 0.21);
		}
	}
}

static void
test_wear (void)
{
	g_autoptr(LrgStuff)      steel = spring_steel ();
	g_autoptr(LrgSoftSpring) coil = lrg_soft_spring_new_coil (steel, 0.003, 0.03, 8, 0.2);
	g_autoptr(LrgSoftSpring) old = lrg_soft_spring_new_coil (steel, 0.003, 0.03, 8, 0.2);
	g_autoptr(LrgSoftSpring) fresh = lrg_soft_spring_new_coil (steel, 0.003, 0.03, 8, 0.2);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	const gdouble            most = lrg_soft_spring_get_most (coil), rate = lrg_soft_spring_get_rate (coil);
	guint                    i, snaps = 0;
	gdouble                  set;
	GError                  *error = NULL;

	/* 4/3 tau pi d^3 / 8 D over the direct shear, 21/20 at C = 10 */
	physics_check ("soft", "what that coil bears before it stays shorter", "all of the wire yields: 4/3 pi d^3 t / 8 D K", "N", 4.0 / 3.0 * 1.2e9 / sqrt (3) * G_PI * 2.7e-8 / (8 * 0.03) / 1.05, most, 1.0);
	/* all of them in a tube, or they would go aside first */
	lrg_soft_spring_set_guided (coil, TRUE);
	lrg_soft_spring_set_guided (old, TRUE);
	lrg_soft_spring_set_guided (fresh, TRUE);
	/* below that it comes back all the way */
	lrg_soft_spring_set_pace (coil, 1, 1, 1, 0);
	lrg_soft_spring_step (coil, 0.2 - 0.9 * most / rate, 0.1);
	lrg_soft_spring_step (coil, 0.2, 0.1);
	g_assert_cmpfloat (lrg_soft_spring_get_length (coil), ==, 0.2);
	/* 1 cm too far: 1 cm that is gone, but for what the wire has got harder by meanwhile */
	lrg_soft_spring_step (coil, 0.2 - most / rate - 0.01, 0.1);
	lrg_soft_spring_step (coil, 0.2, 0.1);
	set = most * (1.6 / 1.2 - 1.0) * 0.003 / (G_PI * 0.03 * 0.03 * 8.0) / 0.1;
	g_assert_cmpfloat_with_epsilon (lrg_soft_spring_get_length (coil), 0.2 - 0.01 * rate / (rate + set), 1e-9);
	/* a load that stays: a little for each ten times longer */
	set = lrg_soft_spring_get_length (old);
	for (i = 0; i < 100; i++)
		lrg_soft_spring_step (old, 0.2 - 0.8 * most / rate, 10.0);
	g_assert_cmpfloat (lrg_soft_spring_get_length (old), <, set);
	g_assert_cmpfloat (lrg_soft_spring_get_length (old), >, set - 0.1 * most / rate);
	/* tired: well below what it bears for ever, then well above */
	g_signal_connect (fresh, "snapped", G_CALLBACK (hear), &snaps);
	for (i = 0; i < 20000; i++)
		lrg_soft_spring_step (fresh, 0.2 - (i % 2 == 0 ? 0.3 : 0.1) * most / rate, 0.01);
	g_assert_cmpfloat (lrg_soft_spring_get_tired (fresh), ==, 0.0);
	for (i = 0; i < 200000 && snaps == 0; i++)
		lrg_soft_spring_step (fresh, 0.2 - (i % 2 == 0 ? 0.95 : -0.5) * most / rate, 0.01);
	g_test_message ("it snapped after %u swings", i / 2);
	g_assert_cmpuint (snaps, ==, 1);
	g_assert_cmpuint (i, >, 200);
	g_assert_cmpfloat (lrg_soft_spring_get_force (fresh, 0.1, NULL), ==, 0.0);
	g_assert_cmpfloat (lrg_soft_spring_get_tired (fresh), ==, 1.0);
	/* saved and loaded */
	lrg_soft_spring_save_state (coil, buffer);
	lrg_state_buffer_rewind (buffer);
	g_assert_true (lrg_soft_spring_load_state (old, buffer, NULL));
	g_assert_cmpfloat (lrg_soft_spring_get_length (old), ==, lrg_soft_spring_get_length (coil));
	lrg_state_buffer_reset (buffer);
	lrg_state_buffer_write_uint32 (buffer, 5);
	lrg_state_buffer_rewind (buffer);
	g_assert_false (lrg_soft_spring_load_state (old, buffer, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	g_clear_error (&error);
}

/* the wire it is made of, pressed in a world: the same rate, without any of the formulas */
static void
test_seen (void)
{
	g_autoptr(LrgStuff)      steel = spring_steel ();
	g_autoptr(LrgSoftSpring) coil = lrg_soft_spring_new_coil (steel, 0.003, 0.03, 8, 0.1);
	g_autoptr(LrgSoftSpring) leaf = lrg_soft_spring_new_leaf (steel, 0.5, 0.06, 0.006, 1, 0.1);
	const gfloat             low[3] = { 0, 0, 0 }, high[3] = { 0, 0.09f, 0 }, along[3] = { 0.5f, 0, 0 };
	g_autoptr(LrgSoftRods)   rods = lrg_soft_spring_make_rods (coil, low, high);
	g_autoptr(LrgSoftRods)   flat = lrg_soft_spring_make_rods (leaf, low, along);
	g_autoptr(LrgSoftWorld)  world = soft_world (0.0, 4);
	gdouble                  force[3];
	gfloat                   a[3], b[3];

	g_assert_cmpuint (lrg_soft_rods_get_n_strands (rods), ==, 1);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_START, LRG_SOFT_HOLD_CLAMPED, 0);
	lrg_soft_rods_hold (rods, 0, LRG_SOFT_END_FAR, LRG_SOFT_HOLD_CLAMPED, 0);
	lrg_soft_world_add (world, LRG_SOFT_THING (rods));
	soft_run (world, NULL, 3.0);
	lrg_soft_rods_get_load (rods, 0, 0.5 * lrg_soft_rods_get_length (rods, 0), force, NULL);
	/* its two flat turns give as well when nothing lies under them: 10 turns, not 8 */
	physics_check ("soft", "the wire of that coil in a world, pressed by 10 mm", "G d^4 / 8 D^3 n, 10 turns", "N", 0.8 * 0.01 * lrg_soft_spring_get_rate (coil), fabs (force[1]), 0.1 * 0.008 * lrg_soft_spring_get_rate (coil));
	g_assert_true (lrg_soft_thing_get_bounds (LRG_SOFT_THING (flat), a, b));
	g_assert_cmpfloat_with_epsilon (b[0], 0.5f, 0.01f);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/soft-springs/coil", test_coil);
	g_test_add_func ("/soft-springs/others", test_others);
	g_test_add_func ("/soft-springs/swing", test_swing);
	g_test_add_func ("/soft-springs/torsion", test_torsion);
	g_test_add_func ("/soft-springs/wear", test_wear);
	g_test_add_func ("/soft-springs/seen", test_seen);
	g_test_add_func ("/soft-springs/harder", test_harder);
	return g_test_run ();
}
