/* test-drive-train.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDriveTrain: by hand, by a motor's data sheet, by its energy, and against another
 * way to find the same speeds.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define RPM (2.0 * G_PI / 60.0)
#define DT  (1.0 / 60.0)

static guint
add_shaft (LrgDriveTrain *train,
           gdouble        inertia,
           gdouble        speed)
{
	g_autoptr(GError) error = NULL;
	LrgDriveShaft     shaft;
	guint             id;

	memset (&shaft, 0, sizeof shaft);
	shaft.inertia = inertia;
	shaft.speed = speed;
	id = lrg_drive_train_add_shaft (train, &shaft, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static guint
add_link (LrgDriveTrain    *train,
          LrgDriveLinkKind  kind,
          guint             a,
          guint             b,
          gdouble           ratio,
          gdouble           most)
{
	g_autoptr(GError) error = NULL;
	LrgDriveLink      link;
	guint             id;

	memset (&link, 0, sizeof link);
	link.kind = kind;
	link.a = a;
	link.b = b;
	link.ratio = ratio;
	link.most = most;
	link.engaged = 1.0;
	id = lrg_drive_train_add_link (train, &link, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static gdouble
speed_of (LrgDriveTrain *train,
          guint          id)
{
	LrgDriveReading now;

	g_assert_true (lrg_drive_train_read (train, id, &now));
	return now.speed;
}

static void
run (LrgDriveTrain *train,
     gdouble        seconds,
     guint          steps)
{
	guint i;

	for (i = 0; i < steps; i++)
		g_assert_true (lrg_drive_train_step (train, seconds / steps));
}

#define near(a, b, off) g_assert_cmpfloat_with_epsilon ((a), (b), (off))

/* what went in is what is anywhere; by the size of what went through */
static void
check_books (LrgDriveTrain *train,
             gdouble        turnover)
{
	LrgDriveLedger all;

	lrg_drive_train_get_ledger (train, &all);
	near (all.given, all.stored + all.used + all.heat, 1e-8 * (turnover + fabs (all.given) + fabs (all.stored) + fabs (all.heat)) + 1e-12);
	/* by the mean speed of a step, which is on the other side of 0 from the last where a
	 * shaft turns round: only the machines drawn by lot do that, and have a turnover */
	if (turnover <= 0.0)
		g_assert_cmpfloat (all.heat, >=, -1e-9 * all.heat - 1e-12);
}

/* ==========================================================================
 * By hand
 * ========================================================================== */

static void
test_shaft (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              id = add_shaft (train, 2.0, 0.0);
	LrgDriveShaft            shaft;
	LrgDriveReading          now;

	g_assert_true (lrg_drive_train_step (train, DT));
	g_assert_cmpfloat (speed_of (train, id), ==, 0.0);
	g_assert_true (lrg_drive_train_get_shaft (train, id, &shaft));
	shaft.torque = 6.0;
	g_assert_true (lrg_drive_train_set_shaft (train, id, &shaft));
	run (train, 2.0, 120);
	/* 3 rad/s2 for 2 s */
	g_assert_true (lrg_drive_train_read (train, id, &now));
	near (now.speed, 6.0, 1e-9);
	near (now.turned, 6.0, 1e-9);
	near (now.torque, 6.0, 1e-9);
	check_books (train, 0.0);
	/* a bearing that holds more than what turns it stops it, and it stands */
	g_assert_true (lrg_drive_train_get_shaft (train, id, &shaft));
	near (shaft.speed, 6.0, 1e-9);
	shaft.friction = 10.0;
	g_assert_true (lrg_drive_train_set_shaft (train, id, &shaft));
	run (train, 2.9, 174);
	near (speed_of (train, id), 6.0 - 2.0 * 2.9, 1e-6);
	run (train, 1.0, 60);
	near (speed_of (train, id), 0.0, 1e-6);
	check_books (train, 0.0);
	g_assert_true (lrg_drive_train_step (train, 0.0));
}

static void
test_gear (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              a = add_shaft (train, 1.0, 0.0);
	const guint              b = add_shaft (train, 4.0, 0.0);
	const guint              gear = add_link (train, LRG_DRIVE_LINK_GEAR, a, b, -0.5, 0.0);
	LrgDriveShaft            shaft;
	LrgDriveReading          now;

	g_assert_true (lrg_drive_train_get_shaft (train, a, &shaft));
	shaft.torque = 10.0;
	g_assert_true (lrg_drive_train_set_shaft (train, a, &shaft));
	run (train, 1.0, 60);
	/* the second is felt with the square of the ratio: 1 + 4 / 4 */
	near (speed_of (train, a), 5.0, 1e-5);
	near (speed_of (train, b), -2.5, 1e-5);
	g_assert_true (lrg_drive_train_read (train, gear, &now));
	near (now.torque, 5.0, 1e-5);
	g_assert_false (now.slips);
	near (now.speed, 0.0, 1e-5);
	check_books (train, 0.0);
	/* into another gear: the speeds jump by their momentum, and that is warm */
	g_assert_true (lrg_drive_train_set_ratio (train, gear, -1.0));
	shaft.torque = 0.0;
	shaft.speed = speed_of (train, a);
	g_assert_true (lrg_drive_train_set_shaft (train, a, &shaft));
	run (train, DT, 1);
	near (speed_of (train, a), (5.0 + 4.0 * 2.5) / 5.0, 1e-5);
	near (speed_of (train, b), -speed_of (train, a), 1e-5);
	check_books (train, 50.0);
	/* out of gear */
	g_assert_true (lrg_drive_train_set_engaged (train, gear, 0.0));
	g_assert_true (lrg_drive_train_get_shaft (train, a, &shaft));
	shaft.speed = 7.0;
	g_assert_true (lrg_drive_train_set_shaft (train, a, &shaft));
	run (train, DT, 1);
	near (speed_of (train, a), 7.0, 1e-9);
	near (speed_of (train, b), -3.0, 1e-5);
}

/* What goes in and what comes out of a gear that turns evenly. */
static void
test_efficiency (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              a = add_shaft (train, 0.1, 0.0);
	const guint              b = add_shaft (train, 0.1, 0.0);
	LrgDriveLink             link;
	LrgDriveShaft            shaft;
	LrgDriveReading          in;
	LrgDriveReading          out;
	guint                    gear;

	memset (&link, 0, sizeof link);
	link.a = a;
	link.b = b;
	link.ratio = 0.25;
	link.efficiency = 0.9;
	link.engaged = 1.0;
	gear = lrg_drive_train_add_link (train, &link, NULL);
	g_assert_cmpuint (gear, !=, 0);
	g_assert_true (lrg_drive_train_get_link (train, gear, &link));
	g_assert_cmpfloat (link.efficiency, ==, 0.9);
	g_assert_true (lrg_drive_train_get_shaft (train, a, &shaft));
	shaft.drive = 5.0;
	shaft.drive_speed = 100.0;
	g_assert_true (lrg_drive_train_set_shaft (train, a, &shaft));
	g_assert_true (lrg_drive_train_get_shaft (train, b, &shaft));
	shaft.load = 9.0;
	g_assert_true (lrg_drive_train_set_shaft (train, b, &shaft));
	run (train, 60.0, 3600);
	/* 9 N m behind 1:4 and 0.9 are 2.5 before it: half of what turns it, so half its speed */
	near (speed_of (train, a), 50.0, 1e-3);
	near (speed_of (train, b), 12.5, 1e-3);
	g_assert_true (lrg_drive_train_read (train, gear, &in));
	g_assert_true (lrg_drive_train_read (train, b, &out));
	near (in.torque, 2.5, 1e-4);
	near (out.watts, 0.9 * in.watts, 1e-3);
	near (in.heat, 0.1 * in.watts, 1e-3);
	check_books (train, 0.0);
}

static void
test_clutch (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              a = add_shaft (train, 3.0, 100.0);
	const guint              b = add_shaft (train, 1.0, 0.0);
	const guint              clutch = add_link (train, LRG_DRIVE_LINK_CLUTCH, a, b, 1.0, 50.0);
	LrgDriveReading          now;
	LrgDriveLedger           all;

	run (train, 0.5, 30);
	/* 50 N m each way */
	near (speed_of (train, a), 100.0 - 50.0 / 3.0 * 0.5, 1e-9);
	near (speed_of (train, b), 25.0, 1e-9);
	g_assert_true (lrg_drive_train_read (train, clutch, &now));
	g_assert_true (now.slips);
	near (now.torque, 50.0, 1e-9);
	run (train, 3.0, 180);
	near (speed_of (train, a), 75.0, 1e-5);
	near (speed_of (train, b), 75.0, 1e-5);
	g_assert_true (lrg_drive_train_read (train, clutch, &now));
	g_assert_false (now.slips);
	/* half the lighter mass by the square of the difference is lost, however soft it is */
	lrg_drive_train_get_ledger (train, &all);
	near (all.heat, 0.5 * (3.0 * 1.0 / 4.0) * 1e4, 1e-2);
	near (all.stored, -all.heat, 1e-6);
	/* half way in it holds half */
	g_assert_true (lrg_drive_train_set_engaged (train, clutch, 0.5));
	{
		LrgDriveShaft shaft;

		g_assert_true (lrg_drive_train_get_shaft (train, a, &shaft));
		shaft.speed = 175.0;
		g_assert_true (lrg_drive_train_set_shaft (train, a, &shaft));
	}
	run (train, 1.0, 60);
	near (speed_of (train, b), 100.0, 1e-4);
}

static void
test_brake (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              a = add_shaft (train, 2.0, 30.0);
	const guint              brake = add_link (train, LRG_DRIVE_LINK_CLUTCH, a, LRG_DRIVE_TRAIN_HOUSING, 1.0, 20.0);
	LrgDriveShaft            shaft;

	run (train, 2.0, 120);
	near (speed_of (train, a), 10.0, 1e-9);
	run (train, 2.0, 120);
	near (speed_of (train, a), 0.0, 1e-5);
	/* it holds 19 N m and not 21 */
	g_assert_true (lrg_drive_train_get_shaft (train, a, &shaft));
	shaft.torque = 19.0;
	g_assert_true (lrg_drive_train_set_shaft (train, a, &shaft));
	run (train, 10.0, 600);
	near (speed_of (train, a), 0.0, 1e-5);
	g_assert_true (lrg_drive_train_get_shaft (train, a, &shaft));
	shaft.torque = 21.0;
	g_assert_true (lrg_drive_train_set_shaft (train, a, &shaft));
	run (train, 10.0, 600);
	near (speed_of (train, a), 5.0, 1e-4);
	g_assert_true (lrg_drive_train_set_engaged (train, brake, 0.0));
	run (train, 1.0, 60);
	near (speed_of (train, a), 15.5, 1e-4);
	check_books (train, 0.0);
}

static void
test_belt (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              a = add_shaft (train, 1.0, 0.0);
	const guint              b = add_shaft (train, 1.0, 0.0);
	const guint              belt = add_link (train, LRG_DRIVE_LINK_BELT, a, b, 0.5, 10.0);
	LrgDriveShaft            shaft;
	LrgDriveReading          now;

	g_assert_true (lrg_drive_train_get_shaft (train, a, &shaft));
	shaft.drive = 30.0;
	shaft.drive_speed = 200.0;
	g_assert_true (lrg_drive_train_set_shaft (train, a, &shaft));
	g_assert_true (lrg_drive_train_get_shaft (train, b, &shaft));
	/* 10 N m before it are 20 behind it */
	shaft.load = 19.0;
	g_assert_true (lrg_drive_train_set_shaft (train, b, &shaft));
	run (train, 300.0, 18000);
	g_assert_true (lrg_drive_train_read (train, belt, &now));
	g_assert_false (now.slips);
	near (speed_of (train, b), 0.5 * speed_of (train, a), 1e-3);
	near (now.torque, 9.5, 1e-3);
	g_assert_true (lrg_drive_train_get_shaft (train, b, &shaft));
	shaft.load = 21.0;
	g_assert_true (lrg_drive_train_set_shaft (train, b, &shaft));
	run (train, 200.0, 12000);
	g_assert_true (lrg_drive_train_read (train, belt, &now));
	g_assert_true (now.slips);
	near (now.torque, 10.0, 1e-9);
	near (speed_of (train, b), 0.0, 1e-4);
	/* and all of its 10 N m at 133 rad/s heat it */
	near (now.heat, 10.0 * speed_of (train, a), 1e-2);
	check_books (train, 0.0);
}

static void
test_freewheel (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              pedals = add_shaft (train, 1.0, 10.0);
	const guint              wheel = add_shaft (train, 1.0, 0.0);
	const guint              hoist = add_shaft (train, 1.0, 0.0);
	LrgDriveShaft            shaft;

	(void) add_link (train, LRG_DRIVE_LINK_FREEWHEEL, pedals, wheel, 1.0, 0.0);
	(void) add_link (train, LRG_DRIVE_LINK_FREEWHEEL, hoist, LRG_DRIVE_TRAIN_HOUSING, -1.0, 0.0);
	run (train, DT, 1);
	near (speed_of (train, pedals), 5.0, 1e-5);
	near (speed_of (train, wheel), 5.0, 1e-5);
	g_assert_true (lrg_drive_train_get_shaft (train, pedals, &shaft));
	shaft.friction = 5.0;
	g_assert_true (lrg_drive_train_set_shaft (train, pedals, &shaft));
	run (train, 3.0, 180);
	near (speed_of (train, pedals), 0.0, 1e-5);
	near (speed_of (train, wheel), 5.0, 1e-4);
	/* a pawl: a weight does not turn it back, and up it goes */
	g_assert_true (lrg_drive_train_get_shaft (train, hoist, &shaft));
	shaft.torque = -500.0;
	g_assert_true (lrg_drive_train_set_shaft (train, hoist, &shaft));
	run (train, 1.0, 60);
	near (speed_of (train, hoist), 0.0, 1e-3);
	g_assert_true (lrg_drive_train_get_shaft (train, hoist, &shaft));
	shaft.torque = 5.0;
	g_assert_true (lrg_drive_train_set_shaft (train, hoist, &shaft));
	run (train, 1.0, 60);
	near (speed_of (train, hoist), 5.0, 1e-3);
}

static void
test_differential (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              in = add_shaft (train, 0.5, 0.0);
	const guint              left = add_shaft (train, 1.0, 0.0);
	const guint              right = add_shaft (train, 1.0, 0.0);
	LrgDriveLink             link;
	LrgDriveShaft            shaft;

	memset (&link, 0, sizeof link);
	link.kind = LRG_DRIVE_LINK_DIFFERENTIAL;
	link.a = in;
	link.b = left;
	link.c = right;
	link.engaged = 1.0;
	g_assert_cmpuint (lrg_drive_train_add_link (train, &link, NULL), !=, 0);
	g_assert_true (lrg_drive_train_get_shaft (train, in, &shaft));
	shaft.torque = 5.0;
	g_assert_true (lrg_drive_train_set_shaft (train, in, &shaft));
	run (train, 1.0, 60);
	near (speed_of (train, in), 2.0, 1e-5);
	near (speed_of (train, left), 2.0, 1e-5);
	/* one wheel held: the other turns twice as fast as what drives them */
	g_assert_true (lrg_drive_train_get_shaft (train, left, &shaft));
	shaft.friction = 1000.0;
	g_assert_true (lrg_drive_train_set_shaft (train, left, &shaft));
	run (train, 1.0, 60);
	near (speed_of (train, left), 0.0, 1e-3);
	near (speed_of (train, right), 2.0 * speed_of (train, in), 1e-3);
	check_books (train, 0.0);
}

static void
test_loads (void)
{
	const LrgDriveLaw laws[] = { LRG_DRIVE_LAW_CONSTANT, LRG_DRIVE_LAW_LINEAR, LRG_DRIVE_LAW_FAN };
	/* torque of a load made for 10 N m at 100 rad/s, at half of that */
	const gdouble     half[] = { 10.0, 5.0, 2.5 };
	guint             k;

	for (k = 0; k < G_N_ELEMENTS (laws); k++)
	{
		g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
		const guint              id = add_shaft (train, 0.05, 50.0);
		LrgDriveShaft            shaft;
		LrgDriveReading          now;

		g_assert_true (lrg_drive_train_get_shaft (train, id, &shaft));
		shaft.load = 10.0;
		shaft.load_speed = 100.0;
		shaft.law = laws[k];
		shaft.torque = half[k];
		g_assert_true (lrg_drive_train_set_shaft (train, id, &shaft));
		run (train, 1.0, 60);
		g_assert_true (lrg_drive_train_read (train, id, &now));
		near (now.speed, 50.0, 1e-9);
		near (now.watts, half[k] * 50.0, 1e-6);
		check_books (train, 0.0);
	}
	/* a fan alone runs down as w0 / (1 + k w0 t / J) */
	{
		g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
		const guint              id = add_shaft (train, 0.5, 100.0);
		LrgDriveShaft            shaft;

		g_assert_true (lrg_drive_train_get_shaft (train, id, &shaft));
		shaft.load = 10.0;
		shaft.load_speed = 100.0;
		shaft.law = LRG_DRIVE_LAW_FAN;
		g_assert_true (lrg_drive_train_set_shaft (train, id, &shaft));
		run (train, 10.0, 6000);
		near (speed_of (train, id), 100.0 / 3.0, 0.05);
		/* and one step of an hour is no harm */
		g_assert_true (lrg_drive_train_step (train, 3600.0));
		g_assert_cmpfloat (speed_of (train, id), >, 0.0);
		g_assert_cmpfloat (speed_of (train, id), <, 3.0);
	}
}

/* A flywheel: 1/2 J w^2 against a steady friction. */
static void
test_flywheel (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              id = add_shaft (train, 0.5 * 1000.0 * 0.25, 3000.0 * RPM);
	LrgDriveShaft            shaft;
	LrgDriveLedger           all;
	guint                    steps;

	g_assert_true (lrg_drive_train_get_shaft (train, id, &shaft));
	shaft.friction = 20.0;
	g_assert_true (lrg_drive_train_set_shaft (train, id, &shaft));
	for (steps = 0; speed_of (train, id) > 1e-3; steps++)
		g_assert_true (lrg_drive_train_step (train, 0.1));
	near (steps * 0.1, 125.0 * 3000.0 * RPM / 20.0, 0.11);
	lrg_drive_train_get_ledger (train, &all);
	near (all.heat, 0.5 * 125.0 * (3000.0 * RPM) * (3000.0 * RPM), 1.0);
}

/* ==========================================================================
 * Motors
 * ========================================================================== */

/* maxon RE 40, 150 W, 24 V, no. 148867: k and R are of its sheet, and its bearings
 * from the current without load.  All else follows. */
static void
test_data_sheet (void)
{
	const gchar             *sheet = "maxon data sheet RE 40, 148867";
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              id = add_shaft (train, 142e-7, 0.0);
	LrgDriveMotor            motor;
	LrgDriveShaft            shaft;
	LrgDriveReading          now;
	guint                    m;
	guint                    steps;

	memset (&motor, 0, sizeof motor);
	motor.shaft = id;
	motor.volts_by_speed = 0.0302;
	motor.ohms = 0.299;
	m = lrg_drive_train_add_motor (train, &motor, NULL);
	g_assert_cmpuint (m, !=, 0);
	/* 63 % of its speed */
	g_assert_true (lrg_drive_train_set_supply (train, m, 24.0, 0.0));
	for (steps = 0; speed_of (train, id) < (1.0 - exp (-1.0)) * 24.0 / 0.0302; steps++)
		g_assert_true (lrg_drive_train_step (train, 1e-5));
	physics_check ("electric", "Mechanical time constant of a motor", sheet, "ms", 4.67, steps * 1e-2, 0.05);
	g_assert_true (lrg_drive_train_get_shaft (train, id, &shaft));
	shaft.friction = 0.0302 * 0.137;
	g_assert_true (lrg_drive_train_set_shaft (train, id, &shaft));
	run (train, 1.0, 60);
	g_assert_true (lrg_drive_train_read (train, m, &now));
	physics_check ("electric", "Speed of a motor without load", sheet, "rpm", 7580.0, now.speed / RPM, 15.0);
	physics_check ("electric", "Current of a motor without load", sheet, "A", 0.137, now.amps, 0.001);
	shaft.load = 0.177;
	g_assert_true (lrg_drive_train_set_shaft (train, id, &shaft));
	run (train, 1.0, 60);
	g_assert_true (lrg_drive_train_read (train, m, &now));
	physics_check ("electric", "Speed of a motor at 0.177 N m by its gradient", sheet, "rpm", 7580.0 - 3.14 * 177.0, now.speed / RPM, 15.0);
	/* the sheet gives 1 % less at the same torque than its own gradient does */
	physics_off ("electric", "Speed of a motor at 0.177 N m, as printed", sheet, "rpm", 6940.0, now.speed / RPM, 70.0, 85.0);
	physics_check ("electric", "Current of a motor at 0.177 N m", sheet, "A", 6.0, now.amps, 0.05);
	/* held fast */
	shaft.load = 100.0;
	shaft.speed = 0.0;
	g_assert_true (lrg_drive_train_set_shaft (train, id, &shaft));
	run (train, 1.0, 60);
	g_assert_true (lrg_drive_train_read (train, m, &now));
	near (now.speed, 0.0, 1e-3);
	physics_check ("electric", "Current of a motor that is held", sheet, "A", 80.2, now.amps, 0.1);
	physics_check ("electric", "Torque of a motor that is held", sheet, "N m", 2.42, now.torque, 0.01);
}

static void
test_plate (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              id = add_shaft (train, 0.01, 0.0);
	LrgDriveMotor            motor;
	LrgDriveShaft            shaft;
	LrgDriveReading          now;
	guint                    m;

	g_assert_true (lrg_drive_motor_init (&motor, id, 230.0, 1500.0, 2900.0, 0.85));
	m = lrg_drive_train_add_motor (train, &motor, NULL);
	g_assert_true (lrg_drive_train_set_supply (train, m, 230.0, 0.0));
	g_assert_true (lrg_drive_train_get_shaft (train, id, &shaft));
	shaft.load = 1500.0 / (2900.0 * RPM);
	g_assert_true (lrg_drive_train_set_shaft (train, id, &shaft));
	run (train, 5.0, 300);
	g_assert_true (lrg_drive_train_read (train, m, &now));
	near (now.speed / RPM, 2900.0, 0.01);
	near (now.watts, 1500.0, 0.01);
	near (now.amps * 230.0, 1500.0 / 0.85, 0.01);
	check_books (train, 0.0);

	g_assert_false (lrg_drive_motor_init (&motor, id, 0.0, 1500.0, 2900.0, 0.85));
	g_assert_false (lrg_drive_motor_init (&motor, id, 230.0, NAN, 2900.0, 0.85));
	g_assert_false (lrg_drive_motor_init (&motor, id, 230.0, 1500.0, 2900.0, 1.0));
}

/* Turned by something else the same motor feeds; and one drives the other. */
static void
test_generator (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              id = add_shaft (train, 0.2, 0.0);
	LrgDriveMotor            motor;
	LrgDriveShaft            shaft;
	LrgDriveReading          now;
	guint                    m;

	memset (&motor, 0, sizeof motor);
	motor.shaft = id;
	motor.volts_by_speed = 1.0;
	motor.ohms = 0.5;
	m = lrg_drive_train_add_motor (train, &motor, NULL);
	/* a heater of 9.5 ohms behind it: no volts of its own */
	g_assert_true (lrg_drive_train_set_supply (train, m, 0.0, 9.5));
	g_assert_true (lrg_drive_train_get_shaft (train, id, &shaft));
	shaft.torque = 5.0;
	g_assert_true (lrg_drive_train_set_shaft (train, id, &shaft));
	run (train, 60.0, 3600);
	g_assert_true (lrg_drive_train_read (train, m, &now));
	near (now.speed, 50.0, 1e-6);
	near (now.amps, -5.0, 1e-7);
	near (now.watts, -250.0, 1e-4);
	check_books (train, 0.0);
	/* faster than its volts it feeds them; what comes from a net of 40 V slows it */
	g_assert_true (lrg_drive_train_set_supply (train, m, 40.0, 0.5));
	run (train, 10.0, 600);
	near (speed_of (train, id), 45.0, 1e-6);
	/* switched off it has nothing to do with it */
	g_assert_true (lrg_drive_train_set_supply (train, m, 40.0, INFINITY));
	run (train, 1.0, 60);
	near (speed_of (train, id), 70.0, 1e-6);
	g_assert_true (lrg_drive_train_read (train, m, &now));
	g_assert_cmpfloat (now.amps, ==, 0.0);
	near (now.volts, 70.0, 1e-6);
	motor.volts_by_speed = 2.0;
	g_assert_true (lrg_drive_train_set_motor (train, m, &motor));
	run (train, 1.0, 60);
	g_assert_true (lrg_drive_train_read (train, m, &now));
	near (now.volts, 2.0 * now.speed, 1e-9);
}

/* ==========================================================================
 * Another way to the same
 * ========================================================================== */

#define MOST_SHAFTS 8
#define MOST_LINKS  12

typedef struct
{
	guint         n;
	LrgDriveShaft shafts[MOST_SHAFTS];
	guint         n_links;
	LrgDriveLink  links[MOST_LINKS];    /* shafts from 1 on, 0 the housing */
	gdouble       before[MOST_LINKS];   /* torque in the last step */
	guint         n_motors;
	LrgDriveMotor motors[3];
	gdouble       supply[3];
	gdouble       ohms[3];
} Machine;

static gdouble
between (GRand   *rand,
         gdouble  low,
         gdouble  high)
{
	return low * pow (high / low, g_rand_double (rand));
}

static void
make_machine (Machine *is,
              GRand   *rand)
{
	guint i;

	memset (is, 0, sizeof *is);
	is->n = (guint) g_rand_int_range (rand, 1, MOST_SHAFTS + 1);
	for (i = 0; i < is->n; i++)
	{
		LrgDriveShaft *shaft = &is->shafts[i];

		shaft->inertia = between (rand, 0.05, 5.0);
		shaft->speed = g_rand_double_range (rand, -200.0, 200.0);
		shaft->friction = g_rand_boolean (rand) ? between (rand, 0.01, 10.0) : 0.0;
		shaft->drag = g_rand_boolean (rand) ? between (rand, 1e-4, 1.0) : 0.0;
		shaft->law = (LrgDriveLaw) g_rand_int_range (rand, 0, 3);
		shaft->load = g_rand_boolean (rand) ? between (rand, 0.1, 100.0) : 0.0;
		shaft->load_speed = between (rand, 10.0, 300.0);
		shaft->drive = g_rand_int_range (rand, 0, 3) == 0 ? g_rand_double_range (rand, -50.0, 50.0) : 0.0;
		shaft->drive_speed = g_rand_boolean (rand) ? between (rand, 10.0, 300.0) : 0.0;
		shaft->torque = g_rand_int_range (rand, 0, 3) == 0 ? g_rand_double_range (rand, -50.0, 50.0) : 0.0;
	}
	is->n_links = is->n > 1 ? (guint) g_rand_int_range (rand, 0, (gint) MIN (2 * is->n, MOST_LINKS) + 1) : 0;
	for (i = 0; i < is->n_links; i++)
	{
		LrgDriveLink *link = &is->links[i];
		const guint   next = i + 2;

		/* rigid ones only as a tree: what a ring of them does is for the one to
		 * say that breaks first */
		link->kind = next <= is->n ? (LrgDriveLinkKind) g_rand_int_range (rand, 0, 4) : LRG_DRIVE_LINK_CLUTCH;
		link->a = next <= is->n ? (guint) g_rand_int_range (rand, 1, (gint) next) : (guint) g_rand_int_range (rand, 1, (gint) is->n + 1);
		link->b = next <= is->n ? next : (guint) g_rand_int_range (rand, 0, (gint) is->n + 1);
		if (link->b == link->a)
			link->b = 0;
		link->ratio = between (rand, 0.3, 3.0) * (g_rand_boolean (rand) ? 1.0 : -1.0);
		link->efficiency = g_rand_boolean (rand) ? g_rand_double_range (rand, 0.7, 1.0) : 1.0;
		link->most = link->kind == LRG_DRIVE_LINK_GEAR ? 0.0 : between (rand, 0.5, 500.0);
		link->engaged = g_rand_boolean (rand) ? 1.0 : g_rand_double (rand);
	}
	is->n_motors = (guint) g_rand_int_range (rand, 0, 4);
	for (i = 0; i < is->n_motors; i++)
	{
		is->motors[i].shaft = (guint) g_rand_int_range (rand, 1, (gint) is->n + 1);
		is->motors[i].volts_by_speed = between (rand, 0.05, 2.0);
		is->motors[i].ohms = between (rand, 0.1, 10.0);
		is->supply[i] = g_rand_double_range (rand, -250.0, 250.0);
		is->ohms[i] = g_rand_int_range (rand, 0, 4) == 0 ? INFINITY : between (rand, 0.01, 10.0);
	}
}

/* Puts it into a train, the shafts from the last on if @turned. */
static LrgDriveTrain *
build (const Machine *is,
       gboolean       turned,
       guint         *shafts,
       guint         *links,
       guint         *motors)
{
	LrgDriveTrain *train = lrg_drive_train_new ();
	guint          i;

	for (i = 0; i < is->n; i++)
	{
		const guint k = turned ? is->n - 1 - i : i;

		shafts[k] = lrg_drive_train_add_shaft (train, &is->shafts[k], NULL);
		g_assert_cmpuint (shafts[k], !=, 0);
	}
	for (i = 0; i < is->n_links; i++)
	{
		const guint  k = turned ? is->n_links - 1 - i : i;
		LrgDriveLink link = is->links[k];

		link.a = shafts[link.a - 1];
		link.b = link.b != 0 ? shafts[link.b - 1] : 0;
		links[k] = lrg_drive_train_add_link (train, &link, NULL);
		g_assert_cmpuint (links[k], !=, 0);
	}
	for (i = 0; i < is->n_motors; i++)
	{
		LrgDriveMotor motor = is->motors[i];

		motor.shaft = shafts[motor.shaft - 1];
		motors[i] = lrg_drive_train_add_motor (train, &motor, NULL);
		g_assert_true (lrg_drive_train_set_supply (train, motors[i], is->supply[i], is->ohms[i]));
	}
	return train;
}

/* One torque by the speed that it acts on, more with more speed. */
typedef struct
{
	guint   at[2];     /* from 1 on, 0: none */
	gdouble by[2];
	gdouble steady;    /* against the turning when positive */
	gdouble drag;
	gdouble fan;
	gdouble dry;       /* rubs: up to so much, with no slip under it */
	gboolean one_way;
	gdouble torque;
} Act;

/* The torque T with T = law (slip) and slip = free - weight T. */
static gdouble
find_torque (const Act *act,
             gdouble    free,
             gdouble    weight)
{
	gdouble low = -1e9;
	gdouble high = 1e9;
	guint   i;

	if (act->dry > 0.0)
	{
		const gdouble hold = free / weight;

		return CLAMP (hold, act->one_way ? 0.0 : -act->dry, act->dry);
	}
	/* by halves on the slip */
	for (i = 0; i < 200; i++)
	{
		const gdouble slip = 0.5 * (low + high);
		const gdouble torque = act->steady + act->drag * slip + act->fan * slip * fabs (slip);

		if (slip + weight * torque > free)
			high = slip;
		else
			low = slip;
	}
	return act->steady + act->drag * low + act->fan * low * fabs (low);
}

/* The speeds after a step: one torque after the other is made right for the speeds that
 * the others leave, again and again.  What holds holds entirely, without the train's
 * stiffness.  FALSE when it creeps to its end too slowly to be of use. */
static gboolean
solve_plainly (const Machine *is,
               gdouble        seconds,
               gdouble       *out)
{
	Act     acts[5 * MOST_SHAFTS + 2 * MOST_LINKS + 3];
	guint   n = 0;
	guint   round;
	guint   i;
	guint   k;
	gdouble moved = 1.0;

	memset (acts, 0, sizeof acts);
	for (i = 0; i < is->n; i++)
	{
		const LrgDriveShaft *s = &is->shafts[i];
		Act                 *act = &acts[n++];

		out[i] = s->speed;
		act->at[0] = i + 1;
		act->by[0] = 1.0;
		act->steady = -s->torque - s->drive;
		act->drag = s->drag + (s->drive_speed > 0.0 ? fabs (s->drive) / s->drive_speed : 0.0) + (s->law == LRG_DRIVE_LAW_LINEAR ? s->load / s->load_speed : 0.0);
		act->fan = s->law == LRG_DRIVE_LAW_FAN ? s->load / (s->load_speed * s->load_speed) : 0.0;
		act = &acts[n];
		act->at[0] = i + 1;
		act->by[0] = 1.0;
		act->dry = s->friction + (s->law == LRG_DRIVE_LAW_CONSTANT ? s->load : 0.0);
		n += act->dry > 0.0 ? 1 : 0;
	}
	for (i = 0; i < is->n_links; i++)
	{
		const LrgDriveLink *link = &is->links[i];
		Act                *act = &acts[n];

		act->at[0] = link->a;
		act->by[0] = link->ratio;
		act->at[1] = link->b;
		act->by[1] = -1.0;
		act->dry = link->most > 0.0 ? link->engaged * link->most / fabs (link->ratio) : link->engaged > 0.0 ? INFINITY : 0.0;
		act->one_way = link->kind == LRG_DRIVE_LINK_FREEWHEEL;
		n += act->dry > 0.0 ? 1 : 0;
		if (link->b == 0 || link->engaged <= 0.0)
			continue;
		act = &acts[n];
		act->at[0] = link->b;
		act->by[0] = 1.0;
		act->dry = (1.0 - link->efficiency) * fabs (is->before[i]);
		n += act->dry > 0.0 ? 1 : 0;
	}
	for (i = 0; i < is->n_motors; i++)
	{
		const gdouble by = is->motors[i].volts_by_speed;
		const gdouble ohms = is->motors[i].ohms + is->ohms[i];
		Act          *act = &acts[n++];

		act->at[0] = is->motors[i].shaft;
		act->by[0] = 1.0;
		act->steady = -by * is->supply[i] / ohms;
		act->drag = by * by / ohms;
	}
	for (round = 0; round < 200000 && moved > 1e-12; round++)
	{
		moved = 0.0;
		for (i = 0; i < n; i++)
		{
			Act    *act = &acts[i];
			gdouble slip = 0.0;
			gdouble weight = 0.0;
			gdouble torque;

			for (k = 0; k < 2; k++)
				if (act->at[k] != 0)
				{
					slip += act->by[k] * out[act->at[k] - 1];
					weight += act->by[k] * act->by[k] * seconds / is->shafts[act->at[k] - 1].inertia;
				}
			torque = find_torque (act, slip + weight * act->torque, weight);
			for (k = 0; k < 2; k++)
				if (act->at[k] != 0)
				{
					const gdouble by = act->by[k] * (act->torque - torque) * seconds / is->shafts[act->at[k] - 1].inertia;

					out[act->at[k] - 1] += by;
					moved = MAX (moved, fabs (by));
				}
			act->torque = torque;
		}
	}
	return moved <= 1e-12;
}

static void
test_random (void)
{
	const guint32    seed = (guint32) g_test_rand_int ();
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	guint            round;
	guint            unknown = 0;

	g_test_message ("seed %u", seed);
	for (round = 0; round < 1000; round++)
	{
		Machine                  is;
		guint                    shafts[MOST_SHAFTS];
		guint                    links[MOST_LINKS];
		guint                    motors[3];
		guint                    shafts2[MOST_SHAFTS];
		guint                    links2[MOST_LINKS];
		guint                    motors2[3];
		g_autoptr(LrgDriveTrain) train = NULL;
		g_autoptr(LrgDriveTrain) turned = NULL;
		const gdouble            seconds = between (rand, 1e-3, 0.5);
		guint                    step;
		guint                    i;

		make_machine (&is, rand);
		train = build (&is, FALSE, shafts, links, motors);
		turned = build (&is, TRUE, shafts2, links2, motors2);
		for (step = 0; step < 4; step++)
		{
			gdouble plain[MOST_SHAFTS];
			gdouble most = 1.0;
			gdouble turnover = 0.0;
			gboolean known;

			known = solve_plainly (&is, seconds, plain);
			unknown += known ? 0 : 1;
			g_assert_true (lrg_drive_train_step (train, seconds));
			g_assert_true (lrg_drive_train_step (turned, seconds));
			for (i = 0; i < is.n; i++)
			{
				most = MAX (most, fabs (is.shafts[i].speed));
				turnover += is.shafts[i].inertia * is.shafts[i].speed * is.shafts[i].speed;
			}
			for (i = 0; i < is.n; i++)
			{
				if (known && fabs (speed_of (train, shafts[i]) - plain[i]) > 1e-8 * most)
					g_error ("seed %u round %u step %u: shaft %u turns with %.9g and not %.9g", seed, round, step, i, speed_of (train, shafts[i]), plain[i]);
				near (speed_of (turned, shafts2[i]), speed_of (train, shafts[i]), 1e-8 * most);
				is.shafts[i].speed = speed_of (train, shafts[i]);
			}
			for (i = 0; i < is.n_links; i++)
			{
				LrgDriveReading now;

				g_assert_true (lrg_drive_train_read (train, links[i], &now));
				is.before[i] = now.torque / is.links[i].ratio;
			}
			check_books (train, turnover);
		}
	}
	g_test_message ("%u of 4000 steps the plain way did not get to the end of", unknown);
	g_assert_cmpuint (unknown, <=, 40);
}

/* ==========================================================================
 * State and faults
 * ========================================================================== */

static GBytes *
save (LrgDriveTrain *train)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (train), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (LrgDriveTrain  *train,
      GBytes         *bytes,
      GError        **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (train), buffer, error);
}

/* One that is saved and loaded at every step stays the same as one that never was. */
static void
test_state (void)
{
	const guint32            seed = (guint32) g_test_rand_int ();
	g_autoptr(GRand)         rand = g_rand_new_with_seed (seed);
	guint                    round;

	g_test_message ("seed %u", seed);
	for (round = 0; round < 50; round++)
	{
		Machine                  is;
		guint                    shafts[MOST_SHAFTS];
		guint                    links[MOST_LINKS];
		guint                    motors[3];
		g_autoptr(LrgDriveTrain) train = NULL;
		g_autoptr(LrgDriveTrain) loaded = lrg_drive_train_new ();
		guint                    step;

		make_machine (&is, rand);
		train = build (&is, FALSE, shafts, links, motors);
		(void) add_shaft (loaded, 1.0, 5.0);
		for (step = 0; step < 20; step++)
		{
			g_autoptr(GError) error = NULL;
			g_autoptr(GBytes) one = NULL;
			g_autoptr(GBytes) two = NULL;
			LrgDriveReading   now;
			LrgDriveReading   then;

			if (step == 10 && is.n_links > 0)
			{
				g_autoptr(GBytes) bytes = NULL;

				/* with a hole in its numbers */
				g_assert_true (lrg_drive_train_remove (train, links[0]));
				bytes = save (train);
				g_assert_true (load (loaded, bytes, NULL));
			}
			(void) lrg_drive_train_step (train, DT);
			if (step > 0)
			{
				g_autoptr(GBytes) back = NULL;

				(void) lrg_drive_train_step (loaded, DT);
				one = save (train);
				back = save (loaded);
				g_assert_cmpmem (g_bytes_get_data (one, NULL), g_bytes_get_size (one), g_bytes_get_data (back, NULL), g_bytes_get_size (back));
			}
			two = save (train);
			g_assert_true (load (loaded, two, &error));
			g_assert_no_error (error);
			g_assert_true (lrg_drive_train_read (train, shafts[0], &now));
			g_assert_true (lrg_drive_train_read (loaded, shafts[0], &then));
			g_assert_cmpfloat (now.turned, ==, then.turned);
			g_assert_cmpfloat (now.watts, ==, then.watts);
		}
	}
}

/* Something light that nothing holds: it comes to an end, can be ruled and saved there,
 * and what would have made it faster is heat. */
static void
test_fastest (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	g_autoptr(LrgDriveTrain) other = lrg_drive_train_new ();
	g_autoptr(GBytes)        bytes = NULL;
	g_autoptr(GError)        error = NULL;
	LrgDriveShaft            is = { 0 };
	LrgDriveLedger           books;
	guint                    id;
	guint                    i;

	is.inertia = 0.001;
	is.drive = 100.0;
	id = lrg_drive_train_add_shaft (train, &is, &error);
	g_assert_no_error (error);
	for (i = 0; i < 900; i++)
		g_assert_true (lrg_drive_train_step (train, 1.0 / 60.0));
	g_assert_true (lrg_drive_train_get_shaft (train, id, &is));
	g_assert_cmpfloat (is.speed, ==, 1e6);
	lrg_drive_train_get_ledger (train, &books);
	g_assert_cmpfloat (books.heat, >, 0.0);
	g_assert_cmpfloat_with_epsilon (books.stored, 0.5 * 0.001 * 1e12, 1.0);
	g_assert_cmpfloat_with_epsilon (books.given, books.stored + books.used + books.heat, 1e-9 * books.given);
	bytes = save (train);
	g_assert_true (load (other, bytes, &error));
	g_assert_no_error (error);
	is.drive = 0.0;
	is.friction = 1000.0;
	g_assert_true (lrg_drive_train_set_shaft (train, id, &is));
	for (i = 0; i < 120; i++)
		(void) lrg_drive_train_step (train, 1.0 / 60.0);
	g_assert_true (lrg_drive_train_get_shaft (train, id, &is));
	g_assert_cmpfloat (is.speed, ==, 0.0);
}

static void
test_damaged (void)
{
	g_autoptr(GRand)         rand = g_rand_new_with_seed (42);
	g_autoptr(LrgDriveTrain) train = NULL;
	g_autoptr(GBytes)        bytes = NULL;
	g_autoptr(GBytes)        before = NULL;
	g_autoptr(LrgDriveTrain) other = lrg_drive_train_new ();
	Machine                  is;
	guint                    shafts[MOST_SHAFTS];
	guint                    links[MOST_LINKS];
	guint                    motors[3];
	guint                    i;
	gsize                    size;

	do
		make_machine (&is, rand);
	while (is.n < 4 || is.n_links < 4 || is.n_motors < 2);
	train = build (&is, FALSE, shafts, links, motors);
	bytes = save (train);
	size = g_bytes_get_size (bytes);
	(void) add_shaft (other, 1.0, 5.0);
	before = save (other);
	for (i = 0; i < size; i++)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (bytes, 0, i);
		g_autoptr(GBytes) after = NULL;
		g_autoptr(GError) error = NULL;

		g_assert_false (load (other, part, &error));
		g_assert_nonnull (error);
		after = save (other);
		g_assert_true (g_bytes_equal (before, after));
	}
	for (i = 0; i < 60000; i++)
	{
		g_autofree guint8       *copy = g_memdup2 (g_bytes_get_data (bytes, NULL), size);
		g_autoptr(GBytes)        bad = NULL;
		g_autoptr(GError)        error = NULL;
		g_autoptr(LrgDriveTrain) third = lrg_drive_train_new ();

		copy[g_rand_int_range (rand, 0, (gint) size)] ^= (guint8) (1 << g_rand_int_range (rand, 0, 8));
		bad = g_bytes_new_take (g_steal_pointer (&copy), size);
		if (load (third, bad, &error))
		{
			g_autoptr(GBytes)        again = NULL;
			g_autoptr(LrgDriveTrain) fourth = lrg_drive_train_new ();

			/* what was let in stays something that can be saved */
			(void) lrg_drive_train_step (third, DT);
			again = save (third);
			g_assert_true (load (fourth, again, &error));
			g_assert_no_error (error);
		}
		else
			g_assert_nonnull (error);
	}
	{
		g_autofree guint8 *copy = g_memdup2 (g_bytes_get_data (bytes, NULL), size);
		g_autoptr(GBytes)  bad = NULL;
		g_autoptr(GError)  error = NULL;

		copy[0] ^= 0x40;
		bad = g_bytes_new_take (g_steal_pointer (&copy), size);
		g_assert_false (load (other, bad, &error));
		g_assert_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_STATE);
	}
}

static void
test_refused (void)
{
	g_autoptr(LrgDriveTrain) train = lrg_drive_train_new ();
	const guint              a = add_shaft (train, 1.0, 0.0);
	const guint              b = add_shaft (train, 1.0, 0.0);
	const guint              gear = add_link (train, LRG_DRIVE_LINK_GEAR, a, b, 1.0, 0.0);
	LrgDriveShaft            shaft;
	LrgDriveLink             link;
	LrgDriveMotor            motor;
	LrgDriveReading          now;
	guint                    m;
	guint                    i;

	/* numbers that cannot be */
	memset (&shaft, 0, sizeof shaft);
	{
		g_autoptr(GError) error = NULL;

		g_assert_cmpuint (lrg_drive_train_add_shaft (train, &shaft, &error), ==, 0);
		g_assert_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_VALUE);
	}
	shaft.inertia = 1.0;
	shaft.friction = NAN;
	g_assert_false (lrg_drive_train_set_shaft (train, a, &shaft));
	shaft.friction = -1.0;
	g_assert_false (lrg_drive_train_set_shaft (train, a, &shaft));
	g_assert_true (lrg_drive_train_get_link (train, gear, &link));
	link.engaged = 2.0;
	{
		g_autoptr(GError) error = NULL;

		g_assert_cmpuint (lrg_drive_train_add_link (train, &link, &error), ==, 0);
		g_assert_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_VALUE);
	}
	/* ends that cannot be */
	link.engaged = 1.0;
	for (i = 0; i < 5; i++)
	{
		g_autoptr(GError) error = NULL;
		LrgDriveLink      bad = link;

		if (i == 0)
			bad.b = bad.a;
		else if (i == 1)
			bad.a = 0;
		else if (i == 2)
			bad.b = gear;
		else if (i == 3)
			bad.c = b;
		else
		{
			bad.kind = LRG_DRIVE_LINK_DIFFERENTIAL;
			bad.c = b;
		}
		g_assert_cmpuint (lrg_drive_train_add_link (train, &bad, &error), ==, 0);
		g_assert_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_SHAFT);
	}
	memset (&motor, 0, sizeof motor);
	motor.shaft = gear;
	motor.ohms = 1.0;
	{
		g_autoptr(GError) error = NULL;

		g_assert_cmpuint (lrg_drive_train_add_motor (train, &motor, &error), ==, 0);
		g_assert_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_SHAFT);
	}
	motor.shaft = b;
	motor.ohms = 0.0;
	{
		g_autoptr(GError) error = NULL;

		g_assert_cmpuint (lrg_drive_train_add_motor (train, &motor, &error), ==, 0);
		g_assert_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_VALUE);
	}
	motor.ohms = 1.0;
	m = lrg_drive_train_add_motor (train, &motor, NULL);
	g_assert_cmpuint (m, !=, 0);
	motor.ohms = -1.0;
	g_assert_false (lrg_drive_train_set_motor (train, m, &motor));
	g_assert_false (lrg_drive_train_set_supply (train, m, NAN, 1.0));
	g_assert_false (lrg_drive_train_set_supply (train, m, 1.0, -1.0));
	g_assert_false (lrg_drive_train_set_supply (train, a, 1.0, 1.0));
	g_assert_false (lrg_drive_train_set_engaged (train, gear, NAN));
	g_assert_false (lrg_drive_train_set_engaged (train, a, 1.0));
	g_assert_false (lrg_drive_train_set_ratio (train, gear, 0.0));
	g_assert_false (lrg_drive_train_get_shaft (train, gear, &shaft));
	g_assert_false (lrg_drive_train_get_link (train, m, &link));
	/* with a shaft goes what is on it, and its number means nothing any more */
	g_assert_true (lrg_drive_train_remove (train, b));
	g_assert_false (lrg_drive_train_read (train, gear, &now));
	g_assert_false (lrg_drive_train_read (train, m, &now));
	g_assert_false (lrg_drive_train_remove (train, b));
	g_assert_cmpuint (add_shaft (train, 1.0, 0.0), !=, b);
	g_assert_false (lrg_drive_train_read (train, b, &now));
	g_assert_true (lrg_drive_train_step (train, DT));
	for (i = 2; i < LRG_DRIVE_TRAIN_MOST; i++)
		(void) add_shaft (train, 1.0, 0.0);
	{
		g_autoptr(GError) error = NULL;

		memset (&shaft, 0, sizeof shaft);
		shaft.inertia = 1.0;
		g_assert_cmpuint (lrg_drive_train_add_shaft (train, &shaft, &error), ==, 0);
		g_assert_error (error, LRG_DRIVE_TRAIN_ERROR, LRG_DRIVE_TRAIN_ERROR_FULL);
	}
	g_assert_cmpuint (LRG_TYPE_DRIVE_LAW, !=, 0);
	g_assert_cmpuint (LRG_TYPE_DRIVE_LINK_KIND, !=, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/drive-train/shaft", test_shaft);
	g_test_add_func ("/drive-train/gear", test_gear);
	g_test_add_func ("/drive-train/efficiency", test_efficiency);
	g_test_add_func ("/drive-train/clutch", test_clutch);
	g_test_add_func ("/drive-train/brake", test_brake);
	g_test_add_func ("/drive-train/belt", test_belt);
	g_test_add_func ("/drive-train/freewheel", test_freewheel);
	g_test_add_func ("/drive-train/differential", test_differential);
	g_test_add_func ("/drive-train/loads", test_loads);
	g_test_add_func ("/drive-train/flywheel", test_flywheel);
	g_test_add_func ("/drive-train/data-sheet", test_data_sheet);
	g_test_add_func ("/drive-train/plate", test_plate);
	g_test_add_func ("/drive-train/generator", test_generator);
	g_test_add_func ("/drive-train/random", test_random);
	g_test_add_func ("/drive-train/state", test_state);
	g_test_add_func ("/drive-train/fastest", test_fastest);
	g_test_add_func ("/drive-train/damaged", test_damaged);
	g_test_add_func ("/drive-train/refused", test_refused);
	return g_test_run ();
}
