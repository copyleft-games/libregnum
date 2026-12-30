/* test-vehicle-setup.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What there is to set on a vehicle, its files, and that it arrives where it belongs.
 */

#include <math.h>
#include <string.h>

#include <glib/gstdio.h>
#include <libregnum.h>

#define NEAR_TO(a, b, slack) g_assert_cmpfloat (fabs ((gdouble) (a) - (gdouble) (b)), <=, (slack))

static LrgMotorVehicleDef *
load (const gchar *name)
{
	g_autofree gchar   *path = g_strdup_printf ("data/vehicles/%s/%s.vehicle.yaml", name, name);
	g_autofree gchar   *up = NULL;
	g_autoptr(GError)   error = NULL;
	LrgMotorVehicleDef *def;

	if (!g_file_test (path, G_FILE_TEST_EXISTS))
	{
		up = g_strconcat ("../", path, NULL);
		def = lrg_motor_vehicle_def_new_from_file (up, &error);
	}
	else
		def = lrg_motor_vehicle_def_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_nonnull (def);
	return def;
}

static void
set (LrgVehicleSetup *setup,
     const gchar     *name,
     gdouble          value)
{
	g_autoptr(GError) error = NULL;

	(void) lrg_vehicle_setup_set_value (setup, name, value, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_vehicle_setup_get_value (setup, name), ==, value);
}

static void
get_spec (LrgVehicleSetup     *setup,
          LrgMotorVehicleSpec *spec,
          LrgDriveAidsSpec    *aids)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = lrg_vehicle_setup_apply (setup, &error);

	g_assert_no_error (error);
	lrg_motor_vehicle_def_get_spec (def, spec);
	lrg_motor_vehicle_def_get_aids (def, aids);
}

/* every vehicle here has a list, and each item of it can go to both of its ends */
static void
test_items (void)
{
	static const gchar *const cars[] = { "coupe", "hatchback", "offroader", "dragster", "truck6x4", "truck6x6", "trailer-semi", "trailer-drawbar" };
	guint                     c, i, k;

	for (c = 0; c < G_N_ELEMENTS (cars); c++)
	{
		g_autoptr(LrgMotorVehicleDef) def = load (cars[c]);
		g_autoptr(LrgVehicleSetup)    setup = lrg_vehicle_setup_new (def);
		LrgVehicleSetupItem           item;

		g_assert_cmpuint (lrg_vehicle_setup_get_n_items (setup), >, 8);
		g_assert_false (lrg_vehicle_setup_get_item (setup, lrg_vehicle_setup_get_n_items (setup), &item));
		for (i = 0; i < lrg_vehicle_setup_get_n_items (setup); i++)
		{
			g_autofree gchar *text = NULL;

			g_assert_true (lrg_vehicle_setup_get_item (setup, i, &item));
			g_assert_cmpint (lrg_vehicle_setup_find (setup, item.name), ==, (gint) i);
			g_assert_nonnull (item.group);
			g_assert_nonnull (item.label);
			g_assert_nonnull (item.unit);
			g_assert_cmpfloat (item.least, <, item.most);
			g_assert_cmpfloat (item.step, >, 0.0);
			g_assert_cmpfloat (item.usual, >=, item.least);
			g_assert_cmpfloat (item.usual, <=, item.most);
			g_assert_cmpfloat (lrg_vehicle_setup_get_value (setup, item.name), ==, item.usual);
			g_assert_false (lrg_vehicle_setup_is_set (setup, item.name));
			text = lrg_vehicle_setup_get_text (setup, item.name);
			g_assert_true (lrg_vehicle_setup_set_text (setup, item.name, text, NULL));
			g_assert_false (lrg_vehicle_setup_is_set (setup, item.name));
			for (k = 0; k < 2; k++)
			{
				g_autoptr(GError)             error = NULL;
				g_autoptr(LrgMotorVehicleDef) makes = NULL;

				set (setup, item.name, k == 0 ? item.least : item.most);
				/* a gear alone may pass the next one, nothing else can go wrong */
				makes = lrg_vehicle_setup_apply (setup, &error);
				if (!g_str_has_prefix (item.name, "gearbox/ratio:"))
					g_assert_no_error (error);
				else if (error != NULL)
					g_assert_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_VEHICLE);
				if (makes != NULL)
				{
					g_autoptr(LrgMotorVehicle) car = NULL;
					LrgMotorVehicleSpec        spec;

					lrg_motor_vehicle_def_get_spec (makes, &spec);
					car = lrg_motor_vehicle_new (&spec, &error);
					g_assert_no_error (error);
				}
			}
			lrg_vehicle_setup_reset (setup, item.name);
			g_assert_cmpuint (lrg_vehicle_setup_get_n_set (setup), ==, 0);
		}
	}
}

/* what a trailer and a car with one driven axle do not have */
static void
test_what_there_is (void)
{
	g_autoptr(LrgMotorVehicleDef) coupe = load ("coupe"), trailer = load ("trailer-semi"), offroader = load ("offroader");
	g_autoptr(LrgVehicleSetup)    car = lrg_vehicle_setup_new (coupe);
	g_autoptr(LrgVehicleSetup)    towed = lrg_vehicle_setup_new (trailer);
	g_autoptr(LrgVehicleSetup)    four = lrg_vehicle_setup_new (offroader);

	g_assert_cmpint (lrg_vehicle_setup_find (car, "axle:1/sharing"), >=, 0);
	g_assert_cmpint (lrg_vehicle_setup_find (car, "axle:0/sharing"), ==, -1);
	g_assert_cmpint (lrg_vehicle_setup_find (car, "centre/sharing"), ==, -1);
	g_assert_cmpint (lrg_vehicle_setup_find (car, "motor/torque"), ==, -1);
	g_assert_cmpint (lrg_vehicle_setup_find (four, "centre/sharing"), >=, 0);
	g_assert_cmpint (lrg_vehicle_setup_find (towed, "engine/torque"), ==, -1);
	g_assert_cmpint (lrg_vehicle_setup_find (towed, "gearbox/final"), ==, -1);
	g_assert_cmpint (lrg_vehicle_setup_find (towed, "aids/launch"), ==, -1);
	g_assert_cmpint (lrg_vehicle_setup_find (towed, "axle:2/bar"), >=, 0);
	g_assert_null (lrg_vehicle_setup_get_text (car, "axle:7/bar"));
	g_assert_cmpfloat (lrg_vehicle_setup_get_value (car, "axle:7/bar"), ==, 0.0);
	g_assert_true (lrg_vehicle_setup_get_def (car) == coupe);
}

/* nothing set is the vehicle itself; one number changes that number and no other */
static void
test_apply (void)
{
	g_autoptr(LrgMotorVehicleDef) def = load ("coupe"), same = NULL, tuned = NULL;
	g_autoptr(LrgVehicleSetup)    setup = lrg_vehicle_setup_new (def), again = NULL;
	LrgMotorVehicleSpec           was, is;
	LrgDriveAidsSpec              had, aids;
	guint                         i;

	lrg_motor_vehicle_def_get_spec (def, &was);
	lrg_motor_vehicle_def_get_aids (def, &had);
	same = lrg_vehicle_setup_apply (setup, NULL);
	g_assert_true (same == def);

	set (setup, "axle:1/bar", 9.0);
	get_spec (setup, &is, &aids);
	NEAR_TO (is.axles[1].suspension.anti_roll, 9000.0, 1e-9);
	is.axles[1].suspension.anti_roll = was.axles[1].suspension.anti_roll;
	g_assert_cmpmem (&is, sizeof is, &was, sizeof was);
	g_assert_cmpmem (&aids, sizeof aids, &had, sizeof had);

	/* a setup of a tuned one starts at the file again, so that nothing adds up */
	tuned = lrg_vehicle_setup_apply (setup, NULL);
	again = lrg_vehicle_setup_new (tuned);
	g_assert_true (lrg_vehicle_setup_get_def (again) == def);
	g_assert_cmpfloat (lrg_vehicle_setup_get_value (again, "axle:1/bar"), ==, 18.0);

	lrg_vehicle_setup_reset (setup, NULL);
	set (setup, "engine/torque", 110.0);
	set (setup, "engine/low", 90.0);
	set (setup, "engine/high", 120.0);
	get_spec (setup, &is, &aids);
	g_assert_cmpuint (is.engine.n_points, ==, was.engine.n_points);
	NEAR_TO (is.engine.curve_torque[0], was.engine.curve_torque[0] * 1.1 * 0.9, 1e-6);
	i = is.engine.n_points - 1;
	NEAR_TO (is.engine.curve_torque[i], was.engine.curve_torque[i] * 1.1 * 1.2, 1e-6);
	g_assert_cmpfloat (is.gearbox.capacity, >, was.gearbox.capacity);

	lrg_vehicle_setup_reset (setup, NULL);
	set (setup, "engine/limiter", 6500.0);
	set (setup, "gearbox/final", 5.0);
	set (setup, "gearbox/ratio:1", 4.2);
	set (setup, "gearbox/shift-time", 0.1);
	get_spec (setup, &is, &aids);
	NEAR_TO (is.engine.limit_rpm, 6500.0, 1e-9);
	g_assert_cmpfloat (is.gearbox.limit_rpm, <, was.gearbox.limit_rpm);
	g_assert_cmpfloat (is.gearbox.up_rpm[1], <=, 0.961 * is.gearbox.limit_rpm);
	NEAR_TO (is.axles[1].ratio, 5.0, 1e-9);
	NEAR_TO (is.gearbox.forward[0], 4.2, 1e-9);
	NEAR_TO (is.gearbox.shift_time, 0.1, 1e-9);

	lrg_vehicle_setup_reset (setup, NULL);
	set (setup, "axle:0/spring", 40.0);
	set (setup, "axle:0/bump", 2000.0);
	set (setup, "axle:0/rebound", 5000.0);
	set (setup, "axle:0/camber", -3.0);
	set (setup, "axle:0/toe", -0.3);
	set (setup, "axle:0/pressure", 200.0);
	set (setup, "axle:0/height", -20.0);
	set (setup, "axle:1/sharing", 2.0);
	get_spec (setup, &is, &aids);
	NEAR_TO (is.axles[0].suspension.rate, 40000.0, 1e-6);
	NEAR_TO (is.axles[0].suspension.bump, 2000.0, 1e-9);
	NEAR_TO (is.axles[0].suspension.rebound, 5000.0, 1e-9);
	NEAR_TO (is.axles[0].suspension.camber, -3.0 * G_PI / 180.0, 1e-12);
	NEAR_TO (is.axles[0].suspension.toe, -0.3 * G_PI / 180.0, 1e-12);
	NEAR_TO (is.axles[0].pressure, 200.0, 1e-9);
	g_assert_cmpint (is.axles[1].sharing.kind, ==, LRG_MOTOR_SPLIT_LOCKED);
	{
		/* its hubs are 20 mm higher in the body than those of the file */
		g_autoptr(LrgMotorVehicle) plain = NULL, low = NULL;
		LrgMotorVehicleSpec        a, b;

		was.axles[0].pressure = 200.0;
		plain = lrg_motor_vehicle_new (&was, NULL);
		low = lrg_motor_vehicle_new (&is, NULL);
		lrg_motor_vehicle_get_spec (plain, &a);
		lrg_motor_vehicle_get_spec (low, &b);
		NEAR_TO (b.axles[0].height - a.axles[0].height, 0.02, 1e-9);
	}
}

static void
test_apply_rest (void)
{
	g_autoptr(LrgMotorVehicleDef) coupe = load ("coupe"), offroader = load ("offroader"), hatchback = load ("hatchback");
	g_autoptr(LrgVehicleSetup)    car = lrg_vehicle_setup_new (coupe);
	g_autoptr(LrgVehicleSetup)    four = lrg_vehicle_setup_new (offroader);
	g_autoptr(LrgVehicleSetup)    front = lrg_vehicle_setup_new (hatchback);
	LrgMotorVehicleSpec           was, is;
	LrgDriveAidsSpec              aids;
	gdouble                       all;

	lrg_motor_vehicle_def_get_spec (coupe, &was);
	all = was.axles[0].brake + was.axles[1].brake;
	set (car, "brakes/force", 80.0);
	set (car, "brakes/balance", 55.0);
	set (car, "axle:1/preload", 100.0);
	set (car, "axle:1/lock", 30.0);
	set (car, "axle:1/most", 2000.0);
	set (car, "steering/angle", 40.0);
	set (car, "steering/time", 1.5);
	set (car, "steering/ackermann", 20.0);
	set (car, "air/front", 0.5);
	set (car, "air/rear", 1.0);
	set (car, "air/drag", 0.8);
	set (car, "aids/anti-lock", 0.0);
	set (car, "aids/traction", 0.0);
	set (car, "aids/stability", 0.0);
	set (car, "aids/launch", 1.0);
	set (car, "aids/steer-help", 20.0);
	set (car, "aids/brake-slip", 14.0);
	set (car, "aids/drive-slip", 20.0);
	set (car, "aids/launch-rpm", 4000.0);
	get_spec (car, &is, &aids);
	NEAR_TO (is.axles[0].brake + is.axles[1].brake, 0.8 * all, 1e-6);
	NEAR_TO (is.axles[0].brake, 0.8 * all * 0.55, 1e-6);
	NEAR_TO (is.axles[1].sharing.preload, 100.0, 1e-9);
	NEAR_TO (is.axles[1].sharing.bias, 0.3, 1e-9);
	NEAR_TO (is.axles[1].sharing.most, 2000.0, 1e-9);
	NEAR_TO (is.axles[0].steer, 40.0 * G_PI / 180.0, 1e-9);
	NEAR_TO (is.steer_time, 1.5, 1e-9);
	NEAR_TO (is.ackermann, 0.2, 1e-9);
	NEAR_TO (is.lift_front, -0.5, 1e-9);
	NEAR_TO (is.lift_rear, -1.0, 1e-9);
	NEAR_TO (is.drag_area, 0.8, 1e-9);
	g_assert_false (aids.anti_lock);
	g_assert_false (aids.traction);
	g_assert_false (aids.stability);
	g_assert_true (aids.launch);
	NEAR_TO (aids.steer_help, 0.2, 1e-9);
	NEAR_TO (aids.brake_slip, 0.14, 1e-9);
	NEAR_TO (aids.drive_slip, 0.20, 1e-9);
	NEAR_TO (aids.launch_rpm, 4000.0, 1e-9);

	/* one final drive for all driven axles, and a coupling in the middle */
	lrg_motor_vehicle_def_get_spec (offroader, &was);
	set (four, "gearbox/final", lrg_vehicle_setup_get_value (four, "gearbox/final") * 1.25);
	set (four, "centre/sharing", 3.0);
	get_spec (four, &is, &aids);
	NEAR_TO (is.axles[0].ratio, was.axles[0].ratio * 1.25, 1e-9);
	NEAR_TO (is.axles[1].ratio, was.axles[1].ratio * 1.25, 1e-9);
	g_assert_cmpint (is.centre.kind, ==, LRG_MOTOR_SPLIT_COUPLING);
	g_assert_cmpfloat (is.centre.most, >, 0.0);

	/* an open one that becomes a limited one gets the numbers of the list */
	g_assert_true (lrg_vehicle_setup_set_text (front, "axle:0/sharing", "limited", NULL));
	get_spec (front, &is, &aids);
	g_assert_cmpint (is.axles[0].sharing.kind, ==, LRG_MOTOR_SPLIT_LIMITED);
	NEAR_TO (is.axles[0].sharing.bias, 0.01 * lrg_vehicle_setup_get_value (front, "axle:0/lock"), 1e-12);
	NEAR_TO (is.axles[0].sharing.preload, lrg_vehicle_setup_get_value (front, "axle:0/preload"), 1e-12);
	NEAR_TO (is.axles[0].sharing.most, lrg_vehicle_setup_get_value (front, "axle:0/most"), 1e-12);
}

/* motors, from a file of its own as no vehicle here has one */
static void
test_electric (void)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	g_autoptr(LrgVehicleSetup)    setup = NULL;
	LrgMotorVehicleSpec           was, is;
	LrgDriveAidsSpec              aids;

	def = lrg_motor_vehicle_def_new_from_data ("mass: 1500\ncenter: [0, 0.5, 0]\nmotor: {peak_torque: 300, peak_power: 150, limit_rpm: 16000, battery: 60}\naxles:\n  - {along: 1.3, driven: true, ratio: 9.0}\n  - {along: -1.3}\n",
	                                           -1, "own", &error);
	g_assert_no_error (error);
	setup = lrg_vehicle_setup_new (def);
	g_assert_cmpint (lrg_vehicle_setup_find (setup, "engine/torque"), ==, -1);
	g_assert_cmpint (lrg_vehicle_setup_find (setup, "gearbox/ratio:1"), ==, -1);
	set (setup, "motor/torque", 120.0);
	set (setup, "motor/recover", 50.0);
	set (setup, "motor/coast", 10.0);
	set (setup, "gearbox/final", 10.0);
	lrg_motor_vehicle_def_get_spec (def, &was);
	get_spec (setup, &is, &aids);
	NEAR_TO (is.motor.peak_torque, 1.2 * was.motor.peak_torque, 1e-6);
	NEAR_TO (is.motor.peak_power, 1.2 * was.motor.peak_power, 1e-3);
	NEAR_TO (is.motor.recover, 0.5, 1e-12);
	NEAR_TO (is.motor.coast, 0.1, 1e-12);
	NEAR_TO (is.axles[0].ratio, 10.0, 1e-12);
}

static void
count (LrgVehicleSetup *setup,
       const gchar     *name,
       gpointer         data)
{
	guint *n = (guint *) data;

	(void) setup;
	(void) name;
	(*n)++;
}

static void
test_refused (void)
{
	g_autoptr(LrgMotorVehicleDef) def = load ("coupe");
	g_autoptr(LrgVehicleSetup)    setup = lrg_vehicle_setup_new (def);
	const struct
	{
		const gchar *name;
		const gchar *text;
		gint         code;
	} bad[] = {
		{ "axle:9/bar", "3", LRG_VEHICLE_SETUP_ERROR_KEY },
		{ "Engine/torque", "100", LRG_VEHICLE_SETUP_ERROR_KEY },
		{ "engine/torque", "900", LRG_VEHICLE_SETUP_ERROR_VALUE },
		{ "engine/torque", "nan", LRG_VEHICLE_SETUP_ERROR_VALUE },
		{ "engine/torque", "12 or so", LRG_VEHICLE_SETUP_ERROR_VALUE },
		{ "engine/torque", "", LRG_VEHICLE_SETUP_ERROR_VALUE },
		{ "axle:1/sharing", "welded", LRG_VEHICLE_SETUP_ERROR_VALUE },
		{ "aids/launch", "2", LRG_VEHICLE_SETUP_ERROR_VALUE }
	};
	guint i, n = 0;

	g_signal_connect (setup, "changed", G_CALLBACK (count), &n);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_vehicle_setup_set_text (setup, bad[i].name, bad[i].text, &error));
		g_assert_error (error, LRG_VEHICLE_SETUP_ERROR, bad[i].code);
		g_assert_nonnull (strstr (error->message, bad[i].name));
	}
	{
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_vehicle_setup_set_value (setup, "axle:1/sharing", 0.5, &error));
		g_assert_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_VALUE);
	}
	g_assert_cmpuint (n, ==, 0);
	g_assert_cmpuint (lrg_vehicle_setup_get_n_set (setup), ==, 0);
	g_assert_true (lrg_vehicle_setup_set_text (setup, "aids/launch", "no", NULL));
	g_assert_true (lrg_vehicle_setup_set_text (setup, "aids/launch", "off", NULL));
	g_assert_cmpuint (n, ==, 1);
	lrg_vehicle_setup_reset (setup, "aids/launch");
	lrg_vehicle_setup_reset (setup, NULL);
	g_assert_cmpuint (n, ==, 2);

	/* the second gear shorter than the first */
	{
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgMotorVehicleDef) none = NULL;
		LrgVehicleSetupItem           item;

		g_assert_true (lrg_vehicle_setup_get_item (setup, (guint) lrg_vehicle_setup_find (setup, "gearbox/ratio:2"), &item));
		set (setup, "gearbox/ratio:2", item.most);
		none = lrg_vehicle_setup_apply (setup, &error);
		g_assert_null (none);
		g_assert_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_VEHICLE);
	}
}

static void
test_file (void)
{
	g_autoptr(LrgMotorVehicleDef) def = load ("coupe"), other = load ("hatchback");
	g_autoptr(LrgVehicleSetup)    setup = lrg_vehicle_setup_new (def), back = NULL, copy = NULL, none = NULL;
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *dir = g_dir_make_tmp ("lrg-setup-XXXXXX", NULL);
	g_autofree gchar             *path = g_build_filename (dir, "wet.setup.yaml", NULL);
	g_autofree gchar             *text = NULL, *again = NULL, *empty = NULL;
	LrgVehicleSetupItem           item;
	guint                         i;

	empty = lrg_vehicle_setup_write (setup);
	back = lrg_vehicle_setup_new_from_data (def, empty, -1, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_vehicle_setup_get_n_set (back), ==, 0);
	g_assert_null (lrg_vehicle_setup_get_name (back));
	g_clear_object (&back);

	/* every number comes back to the bit, also a crooked one */
	lrg_vehicle_setup_set_name (setup, "Rain, \"soft\"");
	for (i = 0; i < lrg_vehicle_setup_get_n_items (setup); i++)
	{
		g_assert_true (lrg_vehicle_setup_get_item (setup, i, &item));
		if (item.choices != NULL)
			set (setup, item.name, item.usual == 0.0 ? 1.0 : 0.0);
		else if (!g_str_has_prefix (item.name, "gearbox/ratio:"))
			set (setup, item.name, item.usual + (item.most - item.usual) / 7.0);
	}
	g_assert_true (lrg_vehicle_setup_save (setup, path, &error));
	g_assert_no_error (error);
	back = lrg_vehicle_setup_new_from_file (def, path, &error);
	g_assert_no_error (error);
	copy = lrg_vehicle_setup_copy (setup);
	g_assert_cmpstr (lrg_vehicle_setup_get_name (back), ==, "Rain, \"soft\"");
	g_assert_cmpstr (lrg_vehicle_setup_get_name (copy), ==, "Rain, \"soft\"");
	for (i = 0; i < lrg_vehicle_setup_get_n_items (setup); i++)
	{
		g_assert_true (lrg_vehicle_setup_get_item (setup, i, &item));
		g_assert_cmpfloat (lrg_vehicle_setup_get_value (back, item.name), ==, lrg_vehicle_setup_get_value (setup, item.name));
		g_assert_cmpfloat (lrg_vehicle_setup_get_value (copy, item.name), ==, lrg_vehicle_setup_get_value (setup, item.name));
	}
	text = lrg_vehicle_setup_write (setup);
	again = lrg_vehicle_setup_write (back);
	g_assert_cmpstr (text, ==, again);

	none = lrg_vehicle_setup_new_from_file (other, path, &error);
	g_assert_null (none);
	g_assert_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_VEHICLE);
	g_clear_error (&error);
	(void) g_remove (path);
	none = lrg_vehicle_setup_new_from_file (def, path, &error);
	g_assert_null (none);
	g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
	g_clear_error (&error);
	(void) g_rmdir (dir);
	g_assert_false (lrg_vehicle_setup_save (setup, path, &error));
	g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
}

static void
test_damaged (void)
{
	g_autoptr(LrgMotorVehicleDef) def = load ("coupe");
	const struct
	{
		const gchar *text;
		gint         code;
		const gchar *names;
	} bad[] = {
		{ "", LRG_VEHICLE_SETUP_ERROR_FILE, "own" },
		{ "- 1\n", LRG_VEHICLE_SETUP_ERROR_FILE, "own" },
		{ "version: 2\n", LRG_VEHICLE_SETUP_ERROR_FILE, "/version" },
		{ "version: 1\nwings: 3\n", LRG_VEHICLE_SETUP_ERROR_FILE, "/wings" },
		{ "version: 1\nvalues: 3\n", LRG_VEHICLE_SETUP_ERROR_FILE, "/values" },
		{ "version: 1\nvalues: {engine/torque: [1]}\n", LRG_VEHICLE_SETUP_ERROR_FILE, "/values/engine/torque" },
		{ "version: 1\nvalues: {engine/wings: 1}\n", LRG_VEHICLE_SETUP_ERROR_KEY, "/values/engine/wings" },
		{ "version: 1\nvalues: {engine/torque: 1}\n", LRG_VEHICLE_SETUP_ERROR_VALUE, "/values/engine/torque" },
		{ "version: 1\nvalues: {gearbox/ratio:1: 2.0, gearbox/ratio:2: 2.5}\n", LRG_VEHICLE_SETUP_ERROR_VEHICLE, "/values" },
		{ "version: 1\nvehicle: Barge\n", LRG_VEHICLE_SETUP_ERROR_VEHICLE, "/vehicle" },
		{ "version: [\n", LRG_VEHICLE_SETUP_ERROR_FILE, "own" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError)          error = NULL;
		g_autoptr(LrgVehicleSetup) none = lrg_vehicle_setup_new_from_data (def, bad[i].text, -1, "own", &error);

		g_test_message ("%u: %s", i, error != NULL ? error->message : "nothing");
		g_assert_null (none);
		g_assert_error (error, LRG_VEHICLE_SETUP_ERROR, bad[i].code);
		g_assert_nonnull (strstr (error->message, bad[i].names));
	}
}

/* ==========================================================================
 * On a vehicle in a level
 * ========================================================================== */

#define STEP (1.0f / 60.0f)

static const gchar level[] =
	"type: level\n"
	"name: road\n"
	"nodes:\n"
	"  - name: Ground\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 900, half-extent-y: 0.5, half-extent-z: 900}}\n"
	"  - name: Car\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 1400}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.8}}\n"
	"      - {type: motor-vehicle3d}\n";

typedef struct
{
	LrgWorld3D               *world;
	LrgMotorVehicleComponent *is;
} Road;

static void
open_road (Road               *road,
           LrgMotorVehicleDef *def,
           LrgVehiclePreset    systems)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, level, -1, &error);
	LrgEntity3D                  *entity;

	g_assert_no_error (error);
	road->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (road->world);
	g_assert_true (lrg_level_instantiate_3d (from, road->world, NULL, &error));
	g_assert_no_error (error);
	entity = lrg_world3d_find_by_name (road->world, "Car");
	road->is = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	g_object_set (road->is, "systems", systems, NULL);
	if (def != NULL)
		lrg_motor_vehicle_component_set_def (road->is, def);
}

static void
play (Road  *road,
      guint  steps)
{
	while (steps-- > 0)
		lrg_world3d_step (road->world, STEP);
}

static gfloat
get_number (Road        *road,
            const gchar *name)
{
	gfloat out;

	g_object_get (road->is, name, &out, NULL);
	return out;
}

static GBytes *
get_state (Road *road)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (road->is), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
put_state (Road    *road,
           GBytes  *state,
           GError **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (state);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (road->is), buffer, error);
}

/* What is put in is what is driven, and all that the car did it goes on with. */
static void
test_live (void)
{
	const LrgVehiclePreset presets[] = { LRG_VEHICLE_PRESET_SIMPLE, LRG_VEHICLE_PRESET_FULL };
	guint                  p;

	for (p = 0; p < G_N_ELEMENTS (presets); p++)
	{
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgMotorVehicleDef) def = load ("coupe");
		g_autoptr(LrgVehicleSetup)    setup = lrg_vehicle_setup_new (def);
		g_autoptr(GBytes)             before = NULL, after = NULL, a = NULL, b = NULL;
		LrgMotorVehicleSpec           spec;
		LrgMotorVehicle              *was;
		Road                          road, twin, cold;
		gfloat                        speed, rpm, fuel, next;
		gint                          gear, now;

		open_road (&road, def, presets[p]);
		open_road (&twin, def, presets[p]);
		play (&road, 60);
		play (&twin, 60);
		g_object_set (road.is, "throttle", 1.0f, NULL);
		g_object_set (twin.is, "throttle", 1.0f, NULL);
		play (&road, 360);
		play (&twin, 360);
		speed = get_number (&road, "speed");
		rpm = get_number (&road, "rpm");
		fuel = get_number (&road, "fuel");
		g_object_get (road.is, "gear", &gear, NULL);
		g_assert_cmpfloat (speed, >, 25.0f);

		/* one that sets nothing leaves even the vehicle where it is */
		before = get_state (&road);
		was = lrg_motor_vehicle_component_get_vehicle (road.is);
		g_assert_null (lrg_motor_vehicle_component_get_setup (road.is));
		g_assert_true (lrg_motor_vehicle_component_set_setup (road.is, NULL, &error));
		g_assert_true (lrg_motor_vehicle_component_get_vehicle (road.is) == was);
		g_assert_true (lrg_motor_vehicle_component_set_setup (road.is, setup, &error));
		g_assert_no_error (error);
		after = get_state (&road);
		g_assert_true (g_bytes_equal (before, after));

		set (setup, "axle:1/bar", 9.0);
		set (setup, "axle:0/pressure", 200.0);
		set (setup, "axle:1/camber", -2.0);
		set (setup, "brakes/balance", 60.0);
		set (setup, "aids/stability", 0.0);
		g_assert_true (lrg_motor_vehicle_component_set_setup (road.is, setup, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_vehicle_setup_get_n_set (lrg_motor_vehicle_component_get_setup (road.is)), ==, 5);
		g_assert_true (lrg_motor_vehicle_component_get_setup (road.is) != setup);
		lrg_motor_vehicle_get_spec (lrg_motor_vehicle_component_get_vehicle (road.is), &spec);
		NEAR_TO (spec.axles[1].suspension.anti_roll, 9000.0, 1e-6);
		/* its speed is read anew from the body, whose numbers are floats */
		g_assert_cmpfloat_with_epsilon (get_number (&road, "speed"), speed, 1e-4f);
		g_assert_cmpfloat_with_epsilon (get_number (&road, "rpm"), rpm, 1e-2f);
		g_assert_cmpfloat (get_number (&road, "fuel"), ==, fuel);
		g_object_get (road.is, "gear", &now, NULL);
		g_assert_cmpint (now, ==, gear);
		play (&road, 1);
		play (&twin, 1);
		/* no jerk: what one step adds is what it adds to one that nobody has touched */
		next = get_number (&road, "speed");
		g_test_message ("preset %d: %.3f m/s, then %.4f and %.4f", (gint) presets[p], (gdouble) speed, (gdouble) next, (gdouble) get_number (&twin, "speed"));
		g_assert_cmpfloat_with_epsilon (next, get_number (&twin, "speed"), 0.01f);
		NEAR_TO (lrg_tire_get_pressure (lrg_motor_vehicle_get_tire (lrg_motor_vehicle_component_get_vehicle (road.is), 0, 0)), 200.0, 12.0);
		play (&road, 60);
		play (&twin, 60);
		g_assert_cmpfloat_with_epsilon (get_number (&road, "speed"), get_number (&twin, "speed"), 0.5f);

		/* another car gets the setup with the state, and drives the same to the bit */
		g_clear_pointer (&before, g_bytes_unref);
		before = get_state (&road);
		open_road (&cold, def, presets[p]);
		play (&cold, 2);
		g_assert_true (put_state (&cold, before, &error));
		g_assert_no_error (error);
		g_assert_cmpuint (lrg_vehicle_setup_get_n_set (lrg_motor_vehicle_component_get_setup (cold.is)), ==, 5);
		g_clear_pointer (&after, g_bytes_unref);
		after = get_state (&cold);
		g_assert_true (g_bytes_equal (before, after));

		/* and the state of one without takes it out again */
		b = get_state (&twin);
		g_assert_true (put_state (&cold, b, &error));
		g_assert_no_error (error);
		g_assert_null (lrg_motor_vehicle_component_get_setup (cold.is));
		a = get_state (&cold);
		g_assert_true (g_bytes_equal (a, b));
		g_object_unref (road.world);
		g_object_unref (twin.world);
		g_object_unref (cold.world);
	}
}

/* Gears: the wheels go on turning as fast as they did, and what is ahead of them follows. */
static void
test_live_gears (void)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = load ("offroader");
	g_autoptr(LrgVehicleSetup)    setup = lrg_vehicle_setup_new (def);
	Road                          road;
	gfloat                        speed, rpm;

	open_road (&road, def, LRG_VEHICLE_PRESET_SIMPLE);
	play (&road, 60);
	g_object_set (road.is, "throttle", 0.6f, NULL);
	play (&road, 600);
	speed = get_number (&road, "speed");
	rpm = get_number (&road, "rpm");
	set (setup, "gearbox/final", 1.1 * lrg_vehicle_setup_get_value (setup, "gearbox/final"));
	set (setup, "centre/sharing", 1.0);
	g_assert_true (lrg_motor_vehicle_component_set_setup (road.is, setup, &error));
	g_assert_no_error (error);
	g_assert_cmpfloat_with_epsilon (get_number (&road, "speed"), speed, 1e-4f);
	play (&road, 30);
	g_test_message ("%.2f m/s at %.0f rpm, then %.2f at %.0f", (gdouble) speed, (gdouble) rpm, (gdouble) get_number (&road, "speed"), (gdouble) get_number (&road, "rpm"));
	g_assert_cmpfloat_with_epsilon (get_number (&road, "speed"), speed, 1.0f);
	/* taken out while it drives */
	g_assert_true (lrg_motor_vehicle_component_set_setup (road.is, NULL, &error));
	g_assert_null (lrg_motor_vehicle_component_get_setup (road.is));
	play (&road, 30);
	g_assert_cmpfloat_with_epsilon (get_number (&road, "speed"), speed, 2.0f);
	g_object_unref (road.world);
}

/* A state that ends too early, wherever that is, changes nothing. */
static void
test_damaged_state (void)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = load ("coupe");
	g_autoptr(LrgVehicleSetup)    setup = lrg_vehicle_setup_new (def);
	g_autoptr(GBytes)             with = NULL, without = NULL;
	Road                          road, other;
	gsize                         size, cut;

	open_road (&road, def, LRG_VEHICLE_PRESET_SIMPLE);
	open_road (&other, def, LRG_VEHICLE_PRESET_SIMPLE);
	set (setup, "axle:0/bar", 40.0);
	g_assert_true (lrg_motor_vehicle_component_set_setup (road.is, setup, &error));
	play (&road, 100);
	play (&other, 60);
	with = get_state (&road);
	without = get_state (&other);
	size = g_bytes_get_size (with);
	for (cut = 1; cut < size; cut += size / 40)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (with, 0, cut);
		g_autoptr(GBytes) now = NULL;

		g_assert_false (put_state (&other, part, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		now = get_state (&other);
		g_assert_true (g_bytes_equal (now, without));
	}
	g_object_unref (road.world);
	g_object_unref (other.world);
}

static void
test_save (void)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = load ("coupe");
	g_autoptr(LrgVehicleSetup)    setup = lrg_vehicle_setup_new (def);
	g_autoptr(LrgSaveContext)     context = lrg_save_context_new_for_save (), from = NULL;
	g_autofree gchar             *text = NULL;
	Road                          road, next;

	open_road (&road, def, LRG_VEHICLE_PRESET_STANDARD);
	open_road (&next, def, LRG_VEHICLE_PRESET_STANDARD);
	set (setup, "axle:0/bar", 40.0);
	g_assert_true (lrg_motor_vehicle_component_set_setup (road.is, setup, &error));
	g_object_set (road.is, "throttle", 0.7f, NULL);
	play (&road, 200);
	lrg_save_context_begin_section (context, "car");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (road.is), context, &error));
	lrg_save_context_end_section (context);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	from = lrg_save_context_new_for_load (text, &error);
	g_assert_true (lrg_save_context_enter_section (from, "car"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (next.is), from, &error));
	g_assert_no_error (error);
	play (&next, 1);
	play (&road, 1);
	g_assert_nonnull (lrg_motor_vehicle_component_get_setup (next.is));
	g_assert_cmpfloat (lrg_vehicle_setup_get_value (lrg_motor_vehicle_component_get_setup (next.is), "axle:0/bar"), ==, 40.0);
	g_assert_cmpfloat_with_epsilon (get_number (&next, "speed"), get_number (&road, "speed"), 1e-3f);
	g_object_unref (road.world);
	g_object_unref (next.world);
}

/* "setup-path": before there is a vehicle, while there is one, and one that is wrong */
static void
test_path (void)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = load ("coupe"), other = load ("hatchback");
	g_autoptr(LrgVehicleSetup)    setup = lrg_vehicle_setup_new (def), foreign = lrg_vehicle_setup_new (other);
	g_autofree gchar             *dir = g_dir_make_tmp ("lrg-setup-XXXXXX", NULL);
	g_autofree gchar             *path = g_build_filename (dir, "soft.setup.yaml", NULL);
	g_autofree gchar             *is = NULL;
	LrgMotorVehicleSpec           spec;
	Road                          road;

	set (setup, "axle:1/bar", 9.0);
	g_assert_true (lrg_vehicle_setup_save (setup, path, &error));
	open_road (&road, NULL, LRG_VEHICLE_PRESET_SIMPLE);
	g_assert_false (lrg_motor_vehicle_component_set_setup (road.is, setup, &error));
	g_assert_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_VEHICLE);
	g_clear_error (&error);

	lrg_motor_vehicle_component_set_def (road.is, def);
	g_object_set (road.is, "setup-path", path, NULL);
	g_object_get (road.is, "setup-path", &is, NULL);
	g_assert_cmpstr (is, ==, path);
	lrg_motor_vehicle_def_get_spec (lrg_motor_vehicle_component_get_def (road.is), &spec);
	NEAR_TO (spec.axles[1].suspension.anti_roll, 9000.0, 1e-6);
	play (&road, 30);
	g_object_set (road.is, "setup-path", NULL, NULL);
	g_assert_true (lrg_motor_vehicle_component_get_def (road.is) == def);
	g_assert_null (lrg_motor_vehicle_component_get_setup (road.is));
	g_object_set (road.is, "setup-path", path, NULL);
	g_assert_nonnull (lrg_motor_vehicle_component_get_setup (road.is));

	/* one that is not there leaves what there is */
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*nothing.setup.yaml*");
	g_object_set (road.is, "setup-path", "./nothing.setup.yaml", NULL);
	g_test_assert_expected_messages ();
	g_assert_nonnull (lrg_motor_vehicle_component_get_setup (road.is));

	/* and the setup of a car that is driven by the wheels ahead does not fit */
	g_assert_true (lrg_vehicle_setup_set_text (foreign, "axle:0/sharing", "locked", NULL));
	g_assert_false (lrg_motor_vehicle_component_set_setup (road.is, foreign, &error));
	g_assert_error (error, LRG_VEHICLE_SETUP_ERROR, LRG_VEHICLE_SETUP_ERROR_KEY);
	g_object_unref (road.world);
	(void) g_remove (path);
	(void) g_rmdir (dir);
}

/* The one that comes with the coupe, by its name, and its number in tuning.org. */
static void
test_shipped (void)
{
	g_autofree gchar              *folder = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", NULL);
	g_autofree gchar              *file = g_build_filename (folder, "coupe", "coupe.vehicle.yaml", NULL);
	g_autoptr(GError)              error = NULL;
	g_autoptr(LrgMotorVehicleDef)  def = lrg_motor_vehicle_def_new_from_file (file, &error);
	LrgVehicleBenchSetup           wants;
	LrgVehicleBenchResult          is[2];
	Road                           road;
	guint                          i;

	g_assert_no_error (error);
	g_setenv ("LRG_VEHICLE_PATH", folder, TRUE);
	open_road (&road, NULL, LRG_VEHICLE_PRESET_SIMPLE);
	g_object_set (road.is, "vehicle-path", "coupe", "setup-path", "circuit", NULL);
	play (&road, 2);
	g_assert_nonnull (lrg_motor_vehicle_component_get_setup (road.is));
	g_assert_cmpstr (lrg_vehicle_setup_get_name (lrg_motor_vehicle_component_get_setup (road.is)), ==, "Circuit");
	lrg_vehicle_bench_setup_init (&wants);
	wants.tests = LRG_VEHICLE_BENCH_SKID_PAD;
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgVehicleBench) bench = lrg_vehicle_bench_new (i == 0 ? def : lrg_motor_vehicle_component_get_def (road.is));

		g_assert_true (lrg_vehicle_bench_run (bench, &wants, &error));
		lrg_vehicle_bench_get_result (bench, &is[i]);
	}
	NEAR_TO (is[0].grip, 0.861, 0.01);
	NEAR_TO (is[1].grip, 0.910, 0.01);
	g_object_unref (road.world);
}

int
main (int   argc,
      char *argv[])
{
	gint out;

	g_test_init (&argc, &argv, NULL);
	/* levels need the types that an engine knows */
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	g_test_add_func ("/vehicle-setup/items", test_items);
	g_test_add_func ("/vehicle-setup/what-there-is", test_what_there_is);
	g_test_add_func ("/vehicle-setup/apply", test_apply);
	g_test_add_func ("/vehicle-setup/apply-rest", test_apply_rest);
	g_test_add_func ("/vehicle-setup/electric", test_electric);
	g_test_add_func ("/vehicle-setup/refused", test_refused);
	g_test_add_func ("/vehicle-setup/file", test_file);
	g_test_add_func ("/vehicle-setup/damaged", test_damaged);
	g_test_add_func ("/vehicle-setup/live", test_live);
	g_test_add_func ("/vehicle-setup/live-gears", test_live_gears);
	g_test_add_func ("/vehicle-setup/damaged-state", test_damaged_state);
	g_test_add_func ("/vehicle-setup/save", test_save);
	g_test_add_func ("/vehicle-setup/path", test_path);
	g_test_add_func ("/vehicle-setup/shipped", test_shipped);
	out = g_test_run ();
	lrg_engine_shutdown (lrg_engine_get_default ());
	return out;
}
