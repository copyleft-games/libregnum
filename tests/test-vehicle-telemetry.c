/* test-vehicle-telemetry.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The recorder of a vehicle: its rows, its ring, its files, and that nobody feels it.
 */

#include <math.h>
#include <string.h>

#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0 / 60.0)

typedef struct
{
	LrgDynamicsWorld *world;
	LrgMotorVehicle  *car;
	guint             body;
} Drive;

static void
begin (Drive       *drive,
       const gchar *name)
{
	const gfloat                  up[3] = { 0.0f, 1.0f, 0.0f }, middle[3] = { 0.0f, 0.0f, 0.0f }, straight[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const gfloat                  down[3] = { 0.0f, -9.81f, 0.0f };
	g_autofree gchar             *file = g_strconcat (name, ".vehicle.yaml", NULL);
	g_autofree gchar             *path = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", name, file, NULL);
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_file (path, &error);
	g_autoptr(LrgPhysicsShape)    shape = NULL;
	LrgMotorVehicleSpec           spec;
	gfloat                        corners[24];
	guint                         i, ground;

	g_assert_no_error (error);
	drive->world = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_set_gravity (drive->world, down, NULL));
	g_assert_true (lrg_dynamics_world_add_plane (drive->world, up, 0.0f, &ground, NULL));
	for (i = 0; i < 8; i++)
	{
		corners[3 * i] = (i & 1) != 0 ? 1.8f : -1.8f;
		corners[3 * i + 1] = (i & 2) != 0 ? 1.6f : 0.7f;
		corners[3 * i + 2] = (i & 4) != 0 ? 0.8f : -0.8f;
	}
	shape = lrg_physics_shape_new_convex_hull (corners, 24, 0, NULL);
	g_assert_true (lrg_dynamics_world_add_body (drive->world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 1000.0f, middle, straight, &drive->body, NULL));
	g_assert_true (lrg_motor_vehicle_def_prepare_body (def, drive->world, drive->body, NULL));
	lrg_motor_vehicle_def_get_spec (def, &spec);
	drive->car = lrg_motor_vehicle_new (&spec, NULL);
	g_assert_true (lrg_motor_vehicle_attach (drive->car, drive->world, drive->body, NULL));
	lrg_motor_vehicle_start (drive->car);
	lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (drive->car), LRG_GEARBOX_MODE_DRIVE);
}

static void
end (Drive *drive)
{
	g_clear_object (&drive->car);
	g_clear_object (&drive->world);
}

static void
go (Drive               *drive,
    LrgVehicleTelemetry *into,
    guint                steps)
{
	LrgMotorControls pedals;

	memset (&pedals, 0, sizeof pedals);
	pedals.ignition = TRUE;
	pedals.throttle = 0.375;
	pedals.steer = 0.1;
	lrg_motor_vehicle_set_controls (drive->car, &pedals);
	while (steps-- > 0)
	{
		g_assert_true (lrg_dynamics_world_step (drive->world, (gfloat) STEP, NULL, NULL));
		if (into != NULL)
			(void) lrg_vehicle_telemetry_record (into, drive->car, STEP);
	}
}

static gdouble
get_last (LrgVehicleTelemetry *from,
          const gchar         *name)
{
	const gint channel = lrg_vehicle_telemetry_find (from, name);

	g_assert_cmpint (channel, >=, 0);
	return lrg_vehicle_telemetry_get_value (from, lrg_vehicle_telemetry_get_n_rows (from) - 1, (guint) channel);
}

/* The last row says what the vehicle says. */
static void
test_values (void)
{
	g_autoptr(LrgVehicleTelemetry) into = lrg_vehicle_telemetry_new (60.0, 0);
	Drive                          drive;
	LrgMotorReading                is;
	LrgMotorWheel                  wheel;
	const gchar                   *unit;
	gfloat                         at[3];
	g_autofree gfloat             *speeds = NULL;
	guint                          i, n;

	g_assert_cmpuint (lrg_vehicle_telemetry_get_n_channels (into), ==, 0);
	g_assert_null (lrg_vehicle_telemetry_get_values (into, 0, &n));
	begin (&drive, "coupe");
	go (&drive, into, 300);
	g_assert_cmpuint (lrg_vehicle_telemetry_get_n_rows (into), ==, 300);
	g_assert_cmpuint (lrg_vehicle_telemetry_get_n_channels (into), ==, 20 + 4 * 12);
	g_assert_cmpstr (lrg_vehicle_telemetry_get_channel (into, 0, &unit), ==, "time");
	g_assert_cmpstr (unit, ==, "s");
	g_assert_null (lrg_vehicle_telemetry_get_channel (into, 999, &unit));
	g_assert_cmpstr (unit, ==, "");
	g_assert_cmpstr (lrg_vehicle_telemetry_get_channel (into, 1, NULL), ==, "way");
	g_assert_cmpint (lrg_vehicle_telemetry_find (into, "wings"), ==, -1);
	lrg_motor_vehicle_read (drive.car, &is);
	g_assert_true (lrg_motor_vehicle_get_wheel (drive.car, 1, 0, &wheel));
	g_assert_true (lrg_dynamics_world_get_position (drive.world, drive.body, at, NULL));
	g_assert_cmpfloat_with_epsilon (get_last (into, "time"), 5.0, 1e-5);
	g_assert_cmpfloat_with_epsilon (get_last (into, "speed"), is.speed * 3.6, 1e-3);
	g_assert_cmpfloat (is.speed, >, 5.0);
	g_assert_cmpfloat_with_epsilon (get_last (into, "rpm"), is.rpm, 1e-2);
	g_assert_cmpfloat (get_last (into, "gear"), ==, is.gear);
	g_assert_cmpfloat_with_epsilon (get_last (into, "forward"), is.forward / 9.81, 1e-5);
	g_assert_cmpfloat_with_epsilon (get_last (into, "aside"), is.aside / 9.81, 1e-5);
	g_assert_cmpfloat (get_last (into, "aside"), >, 0.02);
	g_assert_cmpfloat (get_last (into, "turning"), >, 0.5);
	g_assert_cmpfloat_with_epsilon (get_last (into, "engine-torque"), is.engine_torque, 1e-3);
	g_assert_cmpfloat (get_last (into, "motor-torque"), ==, 0.0);
	g_assert_cmpfloat (get_last (into, "throttle"), ==, 37.5);
	g_assert_cmpfloat (get_last (into, "brake"), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (get_last (into, "steer"), 10.0, 1e-5);
	g_assert_cmpfloat_with_epsilon (get_last (into, "fuel"), is.fuel, 1e-4);
	g_assert_cmpfloat (get_last (into, "x"), ==, at[0]);
	g_assert_cmpfloat (get_last (into, "z"), ==, at[2]);
	g_assert_cmpfloat_with_epsilon (get_last (into, "way"), hypot ((gdouble) at[0], (gdouble) at[2]), 1.0);
	g_assert_cmpfloat_with_epsilon (get_last (into, "axle:1/left/load"), wheel.load, 1e-2);
	g_assert_cmpfloat_with_epsilon (get_last (into, "axle:1/left/slip"), 100.0 * wheel.slip, 1e-4);
	g_assert_cmpfloat_with_epsilon (get_last (into, "axle:1/left/travel"), 1000.0 * wheel.height, 1e-3);
	g_assert_cmpfloat_with_epsilon (get_last (into, "axle:1/left/spin"), wheel.spin, 1e-3);
	g_assert_cmpfloat (get_last (into, "axle:0/right/temperature"), ==, 20.0);
	g_assert_cmpfloat (get_last (into, "axle:0/right/pressure"), >, 150.0);
	g_assert_cmpfloat (get_last (into, "axle:0/right/tread"), >, 5.0);
	g_assert_cmpfloat (get_last (into, "axle:0/right/steer"), >, 1.0);
	/* outside of a bend there is more on the tires */
	g_assert_cmpfloat (get_last (into, "axle:0/left/load"), >, get_last (into, "axle:0/right/load"));

	speeds = lrg_vehicle_telemetry_get_values (into, 5, &n);
	g_assert_cmpuint (n, ==, 300);
	for (i = 0; i < n; i++)
		g_assert_cmpfloat ((gdouble) speeds[i], ==, lrg_vehicle_telemetry_get_value (into, i, 5));
	g_assert_cmpfloat (lrg_vehicle_telemetry_get_value (into, 300, 5), ==, 0.0);
	g_assert_cmpfloat (lrg_vehicle_telemetry_get_value (into, 0, 999), ==, 0.0);
	lrg_vehicle_telemetry_clear (into);
	g_assert_cmpuint (lrg_vehicle_telemetry_get_n_rows (into), ==, 0);
	go (&drive, into, 1);
	g_assert_cmpfloat_with_epsilon (get_last (into, "time"), STEP, 1e-6);
	end (&drive);

	/* one with three axles begins anew */
	begin (&drive, "truck6x4");
	go (&drive, into, 2);
	g_assert_cmpuint (lrg_vehicle_telemetry_get_n_rows (into), ==, 2);
	g_assert_cmpuint (lrg_vehicle_telemetry_get_n_channels (into), ==, 20 + 6 * 12);
	end (&drive);
}

/* Rows as often as was asked for, and no more memory than was allowed. */
static void
test_rate (void)
{
	const gdouble rates[] = { 60.0, 30.0, 10.0, 7.0, 0.5, 1000.0 };
	Drive         drive;
	guint         r, i;

	begin (&drive, "hatchback");
	for (r = 0; r < G_N_ELEMENTS (rates); r++)
	{
		g_autoptr(LrgVehicleTelemetry) into = lrg_vehicle_telemetry_new (rates[r], 0);
		const gdouble                  most = MIN (rates[r], 60.0);

		go (&drive, into, 600);
		g_assert_cmpfloat (fabs (lrg_vehicle_telemetry_get_n_rows (into) - 10.0 * most), <=, 1.0);
		for (i = 1; i < lrg_vehicle_telemetry_get_n_rows (into); i++)
			g_assert_cmpfloat (fabs (lrg_vehicle_telemetry_get_value (into, i, 0) - lrg_vehicle_telemetry_get_value (into, i - 1, 0) - 1.0 / most), <=, 1.01 * STEP);
	}
	{
		g_autoptr(LrgVehicleTelemetry) small = lrg_vehicle_telemetry_new (60.0, 100 * 68 * sizeof (gfloat));

		go (&drive, small, 250);
		g_assert_cmpuint (lrg_vehicle_telemetry_get_n_rows (small), ==, 100);
		g_assert_cmpuint (lrg_vehicle_telemetry_get_n_lost (small), ==, 150);
		g_assert_cmpfloat_with_epsilon (lrg_vehicle_telemetry_get_value (small, 0, 0), 151.0 * STEP, 1e-5);
		g_assert_cmpfloat_with_epsilon (lrg_vehicle_telemetry_get_value (small, 99, 0), 250.0 * STEP, 1e-5);
	}
	end (&drive);
}

/* One that is recorded and one that is not are the same to the bit. */
static void
test_unfelt (void)
{
	g_autoptr(LrgVehicleTelemetry) into = lrg_vehicle_telemetry_new (60.0, 0);
	g_autoptr(LrgStateBuffer)      a = lrg_state_buffer_new (), b = lrg_state_buffer_new ();
	g_autoptr(GBytes)              one = NULL, other = NULL;
	Drive                          watched, alone;
	gfloat                         at[3], there[3];

	begin (&watched, "coupe");
	begin (&alone, "coupe");
	go (&watched, into, 400);
	go (&alone, NULL, 400);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (watched.car), a);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (alone.car), b);
	one = lrg_state_buffer_to_bytes (a);
	other = lrg_state_buffer_to_bytes (b);
	g_assert_true (g_bytes_equal (one, other));
	g_assert_true (lrg_dynamics_world_get_position (watched.world, watched.body, at, NULL));
	g_assert_true (lrg_dynamics_world_get_position (alone.world, alone.body, there, NULL));
	g_assert_cmpmem (at, sizeof at, there, sizeof there);
	end (&watched);
	end (&alone);
}

static void
test_file (void)
{
	g_autoptr(LrgVehicleTelemetry) into = lrg_vehicle_telemetry_new (20.0, 0), back = NULL, none = NULL;
	g_autoptr(GError)              error = NULL;
	g_autofree gchar              *dir = g_dir_make_tmp ("lrg-telemetry-XXXXXX", NULL);
	g_autofree gchar              *path = g_build_filename (dir, "run.csv", NULL);
	g_autofree gchar              *text = NULL, *again = NULL;
	Drive                          drive;
	guint                          i, c;

	begin (&drive, "coupe");
	go (&drive, into, 300);
	end (&drive);
	g_assert_true (lrg_vehicle_telemetry_save (into, path, &error));
	g_assert_no_error (error);
	back = lrg_vehicle_telemetry_new_from_file (path, 0, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_vehicle_telemetry_get_n_rows (back), ==, 101);
	g_assert_cmpuint (lrg_vehicle_telemetry_get_n_channels (back), ==, 68);
	for (c = 0; c < 68; c++)
	{
		const gchar *unit, *same;

		g_assert_cmpstr (lrg_vehicle_telemetry_get_channel (back, c, &same), ==, lrg_vehicle_telemetry_get_channel (into, c, &unit));
		g_assert_cmpstr (same, ==, unit);
		for (i = 0; i < 101; i++)
			g_assert_cmpfloat (lrg_vehicle_telemetry_get_value (back, i, c), ==, lrg_vehicle_telemetry_get_value (into, i, c));
	}
	text = lrg_vehicle_telemetry_write (into);
	again = lrg_vehicle_telemetry_write (back);
	g_assert_cmpstr (text, ==, again);
	g_assert_true (g_str_has_prefix (text, "time [s],way [m],"));
	g_assert_nonnull (strstr (text, ",gear,"));

	/* it has to fit */
	none = lrg_vehicle_telemetry_new_from_file (path, 50 * 68 * sizeof (gfloat), &error);
	g_assert_null (none);
	g_assert_error (error, LRG_VEHICLE_TELEMETRY_ERROR, LRG_VEHICLE_TELEMETRY_ERROR_SIZE);
	g_clear_error (&error);
	(void) g_remove (path);
	(void) g_rmdir (dir);
	none = lrg_vehicle_telemetry_new_from_file (path, 0, &error);
	g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
	g_clear_error (&error);
	g_assert_false (lrg_vehicle_telemetry_save (into, path, &error));
	g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
}

static void
test_damaged (void)
{
	const struct
	{
		const gchar *text;
		const gchar *line;
	} bad[] = {
		{ "", "line 1" },
		{ "\n1\n", "line 1" },
		{ "time [s],,x\n", "line 1" },
		{ "a,b,a\n", "line 1" },
		{ "\"a\",b\n", "line 1" },
		{ "a,b\n1,2\n1\n", "line 3" },
		{ "a,b\n1,2,3\n", "line 2" },
		{ "a,b\n1,\n", "line 2" },
		{ "a,b\n1,two\n", "line 2" },
		{ "a,b\n1;2\n", "line 2" },
		{ "a,b\n1,nan\n", "line 2" },
		{ "a,b\n1,1e99\n", "line 2" },
		{ "a,\xff\n", "line 1" }
	};
	g_autoptr(LrgVehicleTelemetry) good = NULL;
	g_autoptr(GError)              error = NULL;
	const gchar                   *unit;
	guint                          i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgVehicleTelemetry) none = lrg_vehicle_telemetry_new_from_data (bad[i].text, -1, 0, "own", &error);

		g_test_message ("%u: %s", i, error != NULL ? error->message : "nothing");
		g_assert_null (none);
		g_assert_error (error, LRG_VEHICLE_TELEMETRY_ERROR, LRG_VEHICLE_TELEMETRY_ERROR_FILE);
		g_assert_nonnull (strstr (error->message, bad[i].line));
		g_clear_error (&error);
	}
	/* from somebody else's table, with their line ends and an empty line */
	good = lrg_vehicle_telemetry_new_from_data ("t [s], v [km/h]\r\n0, 1.5\r\n\r\n1,-2e1\r\n", -1, 0, NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_vehicle_telemetry_get_n_rows (good), ==, 2);
	g_assert_cmpstr (lrg_vehicle_telemetry_get_channel (good, 1, &unit), ==, "v");
	g_assert_cmpstr (unit, ==, "km/h");
	g_assert_cmpfloat (lrg_vehicle_telemetry_get_value (good, 1, 1), ==, -20.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/vehicle-telemetry/values", test_values);
	g_test_add_func ("/vehicle-telemetry/rate", test_rate);
	g_test_add_func ("/vehicle-telemetry/unfelt", test_unfelt);
	g_test_add_func ("/vehicle-telemetry/file", test_file);
	g_test_add_func ("/vehicle-telemetry/damaged", test_damaged);
	return g_test_run ();
}
