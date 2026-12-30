/* test-traction.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The law of an electric drive: its curve, where its watts go, and what its battery has
 * after.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define RPM (2.0 * G_PI / 60.0)

static LrgTractionSpec
make_drive (void)
{
	LrgTractionSpec   spec;
	g_autoptr(GError) error = NULL;

	g_assert_true (lrg_traction_spec_init (&spec, 310.0, 150e3, 16000.0, 60.0, &error));
	g_assert_no_error (error);
	return spec;
}

static LrgTractionOutput
work (const LrgTractionSpec *spec,
      gdouble                rpm,
      gdouble                throttle,
      gdouble                brake,
      gdouble                charge)
{
	LrgTractionInput  in;
	LrgTractionOutput out;

	memset (&in, 0, sizeof in);
	in.on = TRUE;
	in.speed = rpm * RPM;
	in.ahead = TRUE;
	in.throttle = throttle;
	in.brake = brake;
	in.charge = charge;
	lrg_traction_spec_work (spec, &in, &out);
	return out;
}

/* The same torque, then the same power, then nothing. */
static void
test_curve (void)
{
	const LrgTractionSpec spec = make_drive ();
	gdouble               rpm;

	g_assert_cmpfloat (lrg_traction_spec_get_torque (&spec, 0.0), ==, 310.0);
	g_assert_cmpfloat (lrg_traction_spec_get_torque (&spec, -4000.0), ==, 310.0);
	for (rpm = 5000.0; rpm <= 15000.0; rpm += 500.0)
		g_assert_cmpfloat_with_epsilon (lrg_traction_spec_get_torque (&spec, rpm) * rpm * RPM, 150e3, 1.0);
	g_assert_cmpfloat (lrg_traction_spec_get_torque (&spec, 15600.0), <, 60.0);
	g_assert_cmpfloat (lrg_traction_spec_get_torque (&spec, 16000.0), ==, 0.0);
	g_assert_cmpfloat (lrg_traction_spec_get_torque (&spec, 1e9), ==, 0.0);
	/* the slope is that of the curve */
	for (rpm = 200.0; rpm < 15900.0; rpm += 370.0)
	{
		const LrgTractionOutput is = work (&spec, rpm, 0.5, 0.0, 0.9);
		const LrgTractionOutput next = work (&spec, rpm + 0.01, 0.5, 0.0, 0.9);

		g_assert_cmpfloat (is.slope, <=, 0.0);
		if (fabs (rpm - 4620.0) > 20.0 && fabs (rpm - 15200.0) > 20.0)
			g_assert_cmpfloat_with_epsilon ((next.drive - is.drive) / (0.01 * RPM), is.slope, 1e-3);
	}
}

/* No watt is made or lost, whatever is asked; and where it is good it is as good as the
 * motors of cars are. */
static void
test_watts (void)
{
	const LrgTractionSpec spec = make_drive ();
	g_autoptr(GRand)      rand = g_rand_new_with_seed (46);
	LrgTractionOutput     is;
	gdouble               charge;
	guint                 i;

	for (i = 0; i < 100000; i++)
	{
		LrgTractionInput in;

		in.on = TRUE;
		in.speed = g_rand_double_range (rand, -1.1, 1.1) * 16000.0 * RPM;
		in.ahead = g_rand_boolean (rand);
		in.throttle = g_rand_double_range (rand, -0.2, 1.2);
		in.brake = g_rand_double_range (rand, -50.0, 400.0);
		in.charge = g_rand_double (rand);
		lrg_traction_spec_work (&spec, &in, &is);
		g_assert_cmpfloat_with_epsilon (is.battery_power, is.power + is.heat, 1e-6 * (1.0 + fabs (is.battery_power)));
		g_assert_cmpfloat_with_epsilon (is.power, is.torque * in.speed, 1e-6);
		g_assert_cmpfloat (is.heat, >, 0.0);
		g_assert_cmpfloat (fabs (is.drive), <=, 310.0);
		g_assert_cmpfloat (is.friction * fabs (in.speed), <=, spec.charge_power + 1e-6);
		g_assert_true (is.drive == 0.0 || (is.drive > 0.0) == in.ahead);
	}
	is = work (&spec, 6000.0, 0.4, 0.0, 0.5);
	g_assert_cmpfloat (is.power / is.battery_power, >, 0.87);
	g_assert_cmpfloat (is.power / is.battery_power, <, 0.97);
	/* its most power is the hardest on the battery, and little of it is bad */
	g_assert_cmpfloat (work (&spec, 6000.0, 1.0, 0.0, 0.5).heat, >, 2.0 * is.heat);
	is = work (&spec, 6000.0, 0.05, 0.0, 0.5);
	g_assert_cmpfloat (is.battery_power, >, 0.0);

	/* an hour at 6 kW out of 60 kWh is a tenth, and back in it is there again */
	charge = lrg_traction_spec_use (&spec, 0.5, 6000.0, 3600.0);
	g_assert_cmpfloat_with_epsilon (charge, 0.4, 1e-12);
	g_assert_cmpfloat_with_epsilon (lrg_traction_spec_use (&spec, charge, -6000.0, 3600.0), 0.5, 1e-12);
	g_assert_cmpfloat (lrg_traction_spec_use (&spec, 0.01, 1e9, 3600.0), ==, 0.0);
	g_assert_cmpfloat (lrg_traction_spec_use (&spec, 0.99, -1e9, 3600.0), ==, 1.0);
}

/* It brakes into the battery: not at standstill, not into a full one. */
static void
test_brakes (void)
{
	LrgTractionSpec   spec = make_drive ();
	LrgTractionOutput is = work (&spec, 4000.0, 0.0, 100.0, 0.5);
	LrgTractionInput  in;

	g_assert_cmpfloat_with_epsilon (is.friction, 100.0 + 0.15 * 310.0, 1e-9);
	g_assert_cmpfloat (is.battery_power, <, -0.7 * 146.5 * 4000.0 * RPM);
	g_assert_cmpfloat (is.battery_power, >, is.power);
	g_assert_cmpfloat (work (&spec, 0.0, 0.0, 100.0, 0.5).friction, ==, 0.0);
	g_assert_cmpfloat (work (&spec, 100.0, 0.0, 100.0, 0.5).friction, <, 50.0);
	g_assert_cmpfloat (work (&spec, 4000.0, 0.0, 100.0, 1.0).friction, ==, 0.0);
	/* a pedal that is down is no coasting */
	g_assert_cmpfloat (work (&spec, 4000.0, 0.1, 0.0, 0.5).friction, ==, 0.0);
	/* backward too */
	memset (&in, 0, sizeof in);
	in.on = TRUE;
	in.speed = -4000.0 * RPM;
	in.brake = 100.0;
	in.charge = 0.5;
	lrg_traction_spec_work (&spec, &in, &is);
	g_assert_cmpfloat (is.torque, >, 100.0);
	g_assert_cmpfloat (is.battery_power, <, 0.0);
	/* switched off it does nothing */
	in.on = FALSE;
	in.throttle = 1.0;
	lrg_traction_spec_work (&spec, &in, &is);
	g_assert_cmpfloat (is.torque, ==, 0.0);
	g_assert_cmpfloat (is.battery_power, ==, 0.0);
	/* an empty battery gives nothing */
	g_assert_cmpfloat (work (&spec, 1000.0, 1.0, 0.0, 0.0).drive, ==, 0.0);
	/* and one that is too small not all */
	spec.ohms = 0.5;
	is = work (&spec, 6000.0, 1.0, 0.0, 0.5);
	g_assert_cmpfloat (is.power, <, 370.0 * 370.0 / 2.0);
	g_assert_cmpfloat (is.power, >, 30e3);
}

/* On a shaft: it gets as fast as its watts say, and no faster than it can. */
static void
test_shaft (void)
{
	const LrgTractionSpec    spec = make_drive ();
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	LrgDriveShaft            shaft;
	LrgDriveReading          now;
	LrgTractionInput         in;
	LrgTractionOutput        is;
	guint                    rotor, i;

	memset (&shaft, 0, sizeof shaft);
	shaft.inertia = 2.0;
	rotor = lrg_drive_train_add_shaft (train, &shaft, NULL);
	memset (&in, 0, sizeof in);
	in.on = in.ahead = TRUE;
	in.throttle = 1.0;
	in.charge = 0.9;
	for (i = 0; i < 480 * 30; i++)
	{
		g_assert_true (lrg_drive_train_read (train, rotor, &now));
		in.speed = now.speed;
		lrg_traction_spec_work (&spec, &in, &is);
		g_assert_true (lrg_drive_train_get_shaft (train, rotor, &shaft));
		shaft.friction = 0.0;
		g_assert_true (lrg_drive_train_set_shaft (train, rotor, &shaft));
		g_assert_true (lrg_traction_output_feed (&is, train, rotor));
		g_assert_true (lrg_drive_train_step (train, 1.0 / 480.0));
		if (i == 479)
			/* 310 N m on 2 kg m2 for a second */
			g_assert_cmpfloat_with_epsilon (now.speed, 155.0, 1.0);
	}
	g_assert_cmpfloat (now.speed, >, 15900.0 * RPM);
	g_assert_cmpfloat (now.speed, <=, 16000.0 * RPM);
	g_assert_false (lrg_traction_output_feed (&is, train, 12345));
}

static void
test_values (void)
{
	const struct
	{
		gsize   at;
		gdouble bad;
	} wrong[] = {
		{ G_STRUCT_OFFSET (LrgTractionSpec, peak_torque), 0.0 }, { G_STRUCT_OFFSET (LrgTractionSpec, peak_power), -1.0 },
		{ G_STRUCT_OFFSET (LrgTractionSpec, limit_rpm), 4000.0 }, { G_STRUCT_OFFSET (LrgTractionSpec, inertia), 0.0 },
		{ G_STRUCT_OFFSET (LrgTractionSpec, loss_torque), -1.0 }, { G_STRUCT_OFFSET (LrgTractionSpec, loss_speed), -1.0 },
		{ G_STRUCT_OFFSET (LrgTractionSpec, loss_wind), -1.0 }, { G_STRUCT_OFFSET (LrgTractionSpec, loss_still), -1.0 },
		{ G_STRUCT_OFFSET (LrgTractionSpec, coast), 1.1 }, { G_STRUCT_OFFSET (LrgTractionSpec, recover), -0.1 },
		{ G_STRUCT_OFFSET (LrgTractionSpec, energy), 0.0 }, { G_STRUCT_OFFSET (LrgTractionSpec, volts), 0.0 },
		{ G_STRUCT_OFFSET (LrgTractionSpec, ohms), -1.0 }, { G_STRUCT_OFFSET (LrgTractionSpec, charge_power), -1.0 }
	};
	LrgTractionSpec spec;
	guint           i, k;

	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
		for (k = 0; k < 2; k++)
		{
			g_autoptr(GError) error = NULL;

			spec = make_drive ();
			G_STRUCT_MEMBER (gdouble, &spec, wrong[i].at) = k == 0 ? wrong[i].bad : NAN;
			g_assert_false (lrg_traction_spec_check (&spec, &error));
			g_assert_error (error, LRG_TRACTION_ERROR, LRG_TRACTION_ERROR_VALUE);
		}
	g_assert_false (lrg_traction_spec_init (&spec, 0.0, 0.0, 0.0, 0.0, NULL));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/traction/curve", test_curve);
	g_test_add_func ("/traction/watts", test_watts);
	g_test_add_func ("/traction/brakes", test_brakes);
	g_test_add_func ("/traction/shaft", test_shaft);
	g_test_add_func ("/traction/values", test_values);
	return g_test_run ();
}
