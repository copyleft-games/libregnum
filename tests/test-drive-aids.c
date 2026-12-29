/* test-drive-aids.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDriveAids by itself: off is what the driver wants, each does its own thing only, and
 * a saved one goes on the same.  What they do for a car is in test-motor-vehicle.c.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* a car that goes 20 m/s straight ahead, all wheels rolling */
static void
make_input (LrgDriveAidsInput *in)
{
	guint i;

	memset (in, 0, sizeof *in);
	in->most_steer = 0.6;
	in->wheelbase = 2.6;
	in->speed = 20.0;
	in->rpm = 3000.0;
	in->n_wheels = 4;
	for (i = 0; i < 4; i++)
	{
		in->wheels[i].on_ground = TRUE;
		in->wheels[i].driven = i < 2;
		in->wheels[i].over_ground = in->wheels[i].rolls = 20.0;
	}
}

static LrgDriveAids *
make_aids (gboolean anti_lock,
           gboolean traction,
           gboolean stability,
           gboolean launch,
           gdouble  steer_help)
{
	LrgDriveAids     *aids = lrg_drive_aids_new ();
	LrgDriveAidsSpec  spec;

	lrg_drive_aids_spec_init (&spec, FALSE);
	spec.anti_lock = anti_lock;
	spec.traction = traction;
	spec.stability = stability;
	spec.launch = launch;
	spec.steer_help = steer_help;
	g_assert_true (lrg_drive_aids_set_spec (aids, &spec, NULL));
	return aids;
}

static void
test_values (void)
{
	g_autoptr(LrgDriveAids) aids = lrg_drive_aids_new ();
	g_autoptr(GError)       error = NULL;
	LrgDriveAidsSpec        good, bad, is;

	lrg_drive_aids_get_spec (aids, &is);
	g_assert_false (is.anti_lock || is.traction || is.stability || is.launch);
	g_assert_cmpfloat (is.steer_help, ==, 0.0);
	lrg_drive_aids_spec_init (&good, TRUE);
	g_assert_true (good.anti_lock && good.traction && good.stability && good.launch);
	g_assert_true (lrg_drive_aids_spec_check (&good, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_drive_aids_set_spec (aids, &good, NULL));

#define REFUSED(change) G_STMT_START { \
		bad = good; change; \
		g_assert_false (lrg_drive_aids_set_spec (aids, &bad, &error)); \
		g_assert_error (error, LRG_DRIVE_AIDS_ERROR, LRG_DRIVE_AIDS_ERROR_VALUE); \
		g_clear_error (&error); } G_STMT_END
	REFUSED (bad.steer_help = 1.1);
	REFUSED (bad.steer_help = NAN);
	REFUSED (bad.brake_slip = 0.0);
	REFUSED (bad.drive_slip = 2.0);
	REFUSED (bad.strength = -1.0);
	REFUSED (bad.steady_speed = 0.0);
	REFUSED (bad.launch_rpm = INFINITY);
#undef REFUSED
	lrg_drive_aids_get_spec (aids, &is);
	g_assert_cmpfloat (is.steady_speed, ==, good.steady_speed);
}

static void
test_off (void)
{
	g_autoptr(LrgDriveAids) aids = lrg_drive_aids_new ();
	g_autoptr(GRand)        rand = g_rand_new_with_seed (3);
	guint                   i, k;

	for (i = 0; i < 1000; i++)
	{
		LrgDriveAidsInput  in;
		LrgDriveAidsOutput out;

		make_input (&in);
		in.throttle = g_rand_double (rand);
		in.brake = g_rand_double (rand);
		in.steer = g_rand_double_range (rand, -1.0, 1.0);
		in.speed = g_rand_double_range (rand, -20.0, 60.0);
		in.aside = g_rand_double_range (rand, -20.0, 20.0);
		in.turns = g_rand_double_range (rand, -3.0, 3.0);
		for (k = 0; k < 4; k++)
			in.wheels[k].rolls = g_rand_double_range (rand, -50.0, 50.0);
		lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_true (out.steer == in.steer);
		g_assert_cmpfloat (out.cut, ==, 0.0);
		for (k = 0; k < LRG_DRIVE_AIDS_WHEELS; k++)
			g_assert_true (out.share[k] == 1.0 && out.more[k] == 0.0);
		g_assert_false (out.anti_lock || out.traction || out.stability || out.launch);
	}
}

static void
test_each (void)
{
	LrgDriveAidsInput  in;
	LrgDriveAidsOutput out;
	guint              i;

	/* a wheel that locks is let go of, the others are not */
	{
		g_autoptr(LrgDriveAids) aids = make_aids (TRUE, FALSE, FALSE, FALSE, 0.0);

		make_input (&in);
		in.brake = 1.0;
		in.wheels[1].rolls = 5.0;
		for (i = 0; i < 20; i++)
			lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_cmpfloat (out.share[1], <, 0.05);
		g_assert_cmpfloat (out.share[0], ==, 1.0);
		g_assert_true (out.anti_lock);
		lrg_drive_aids_reset (aids);
		in.wheels[1].rolls = 20.0;
		lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_cmpfloat (out.share[1], ==, 1.0);
		/* nearly standing, it may lock */
		in.wheels[1].over_ground = 1.0;
		in.wheels[1].rolls = 0.0;
		for (i = 0; i < 20; i++)
			lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_cmpfloat (out.share[1], ==, 1.0);
	}
	/* one that spins is braked; two that spin take the engine back */
	{
		g_autoptr(LrgDriveAids) aids = make_aids (FALSE, TRUE, FALSE, FALSE, 0.0);

		make_input (&in);
		in.throttle = 1.0;
		in.wheels[0].rolls = 26.0;
		lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_cmpfloat (out.more[0], >, 0.1);
		g_assert_cmpfloat (out.more[1], ==, 0.0);
		g_assert_cmpfloat (out.cut, ==, 0.0);
		in.wheels[1].rolls = 26.0;
		for (i = 0; i < 100; i++)
			lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_cmpfloat (out.cut, >, 0.5);
		g_assert_true (out.traction);
		/* wheels that nobody drives are left alone */
		make_input (&in);
		in.throttle = 1.0;
		in.wheels[2].rolls = in.wheels[3].rolls = 40.0;
		for (i = 0; i < 1000; i++)
			lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_cmpfloat (out.cut, ==, 0.0);
	}
	/* turning to the right more than it is steered: the left front brake; less: the right
	 * one at the back; and the other way round to the left */
	{
		g_autoptr(LrgDriveAids) aids = make_aids (FALSE, FALSE, TRUE, FALSE, 0.0);
		static const struct { gdouble steer, turns; guint wheel; } cases[] = {
			{ 0.1, 1.2, 0 }, { 0.3, 0.0, 3 }, { -0.1, -1.2, 1 }, { -0.3, 0.0, 2 }
		};
		guint k;

		for (i = 0; i < G_N_ELEMENTS (cases); i++)
		{
			make_input (&in);
			in.steer = cases[i].steer;
			in.turns = cases[i].turns;
			in.pull = 6.0;
			lrg_drive_aids_step (aids, &in, 0.002, &out);
			for (k = 0; k < 4; k++)
				if (k == cases[i].wheel)
					g_assert_cmpfloat (out.more[k], >, 0.05);
				else
					g_assert_cmpfloat (out.more[k], ==, 0.0);
			g_assert_true (out.stability);
		}
		make_input (&in);
		in.speed = 3.0;
		in.turns = 3.0;
		lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_false (out.stability);
	}
	/* hands: into the slide, and not further than tires can use */
	{
		g_autoptr(LrgDriveAids) aids = make_aids (FALSE, FALSE, FALSE, FALSE, 1.0);

		make_input (&in);
		in.aside = -8.0;
		lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_cmpfloat (out.steer, <, -0.3);
		in.aside = 0.0;
		in.steer = 1.0;
		lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_cmpfloat_with_epsilon (out.steer, (0.15 + 2.6 * 9.80665 / 400.0) / 0.6, 1e-9);
		in.speed = 2.0;
		lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_cmpfloat (out.steer, ==, 1.0);
	}
	{
		g_autoptr(LrgDriveAids) aids = make_aids (FALSE, FALSE, FALSE, TRUE, 0.0);

		make_input (&in);
		in.speed = 0.0;
		in.throttle = in.brake = 1.0;
		lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_true (out.launch);
		g_assert_cmpfloat (out.cut, ==, 0.0);
		in.rpm = 4000.0;
		lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_cmpfloat (out.cut, ==, 1.0);
		in.brake = 0.0;
		lrg_drive_aids_step (aids, &in, 0.002, &out);
		g_assert_false (out.launch);
	}
}

static void
test_state (void)
{
	g_autoptr(LrgDriveAids)   aids = make_aids (TRUE, TRUE, TRUE, TRUE, 0.5);
	g_autoptr(LrgDriveAids)   other = lrg_drive_aids_new ();
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GBytes)         bytes = NULL;
	LrgDriveAidsInput         in;
	LrgDriveAidsOutput        a, b;
	guint                     i;

	make_input (&in);
	in.brake = 1.0;
	in.throttle = 0.5;
	in.wheels[2].rolls = 12.0;
	in.wheels[0].rolls = in.wheels[1].rolls = 26.0;
	for (i = 0; i < 9; i++)
		lrg_drive_aids_step (aids, &in, 0.002, &a);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (aids), buffer);
	bytes = g_bytes_new (lrg_state_buffer_get_data (buffer, NULL), lrg_state_buffer_get_size (buffer));
	for (i = 0; i <= g_bytes_get_size (bytes); i++)
	{
		g_autoptr(GBytes)         part = g_bytes_new_from_bytes (bytes, 0, i);
		g_autoptr(LrgStateBuffer) again = lrg_state_buffer_new_from_bytes (part);

		g_assert_cmpint (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), again, NULL), ==, i == g_bytes_get_size (bytes));
	}
	lrg_drive_aids_step (aids, &in, 0.002, &a);
	lrg_drive_aids_step (other, &in, 0.002, &b);
	g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
	/* a version that is not known */
	{
		g_autofree guint8        *copy = g_memdup2 (g_bytes_get_data (bytes, NULL), g_bytes_get_size (bytes));
		g_autoptr(GBytes)         bad = NULL;
		g_autoptr(LrgStateBuffer) again = NULL;
		g_autoptr(GError)         error = NULL;

		copy[0] ^= 0x40;
		bad = g_bytes_new (copy, g_bytes_get_size (bytes));
		again = lrg_state_buffer_new_from_bytes (bad);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), again, &error));
		g_assert_error (error, LRG_DRIVE_AIDS_ERROR, LRG_DRIVE_AIDS_ERROR_STATE);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/drive-aids/values", test_values);
	g_test_add_func ("/drive-aids/off", test_off);
	g_test_add_func ("/drive-aids/each", test_each);
	g_test_add_func ("/drive-aids/state", test_state);

	return g_test_run ();
}
