/* test-motor-vehicle-def.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * *.vehicle.yaml: short keys make whole parts, single numbers have the last word, and
 * what is wrong is said with its place.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define SMALL "mass: 1200\ncenter: [0.2, 0.5, 0]\naxles:\n  - {along: 1.25, driven: true}\n  - {along: -1.25}\n"

static const gchar truck[] =
	"version: 1\n"
	"name: Truck\n"
	"mass: 18000\n"
	"center: [-0.4, 1.3, 0]\n"
	"hertz: 1.6\n"
	"transverse: false\n"
	"low_ratio: 1.8\n"
	"tank: 300\n"
	"engine:\n"
	"  limit_rpm: 2300.5\n"
	"  kind: diesel\n"
	"  displacement: 12.8\n"
	"  peak_torque: [2500, 1300]\n"
	"  peak_power: [350, 1800]\n"
	"gearbox: {kind: automatic, forward: [7, 4.5, 3, 2, 1.4, 1, 0.8], reverse: [6.5]}\n"
	"centre_split: {kind: locked}\n"
	"axles:\n"
	"  - along: 2.8\n"
	"    steer: 0.7\n"
	"    tire: 315/80R22.5\n"
	"    suspension: {track: 2.05, kind: solid, spring: leaf, friction: 1500, wheel_mass: 350}\n"
	"  - along: -1.1\n"
	"    paired: true\n"
	"    driven: true\n"
	"    twin: 0.35\n"
	"    tire: {friction: 0.7, size: 315/80R22.5}\n"
	"    sharing: {kind: limited, most: 9000, preload: 300, bias: 0.4}\n"
	"    suspension: {kind: solid, rate: 400000, wheel_mass: 550, track: 1.95}\n"
	"  - along: -2.5\n"
	"    driven: true\n"
	"    twin: 0.35\n"
	"    tire: 315/80R22.5\n"
	"    suspension: {kind: solid, wheel_mass: 550, track: 1.95}\n"
	"aids: {stability: false, steer_help: 0.25}\n";

static void
test_reads (void)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (truck, -1, "truck", &error);
	LrgMotorVehicleSpec           spec;
	LrgDriveAidsSpec              aids;
	LrgTireSpec                   tire;
	gfloat                        centre[3], inertia[3];
	guint                         i;

	g_assert_no_error (error);
	g_assert_cmpstr (lrg_motor_vehicle_def_get_name (def), ==, "Truck");
	g_assert_cmpfloat (lrg_motor_vehicle_def_get_mass (def, centre, inertia), ==, 18000.0);
	g_assert_cmpfloat (centre[1], ==, 1.3f);
	for (i = 0; i < 3; i++)
		g_assert_cmpfloat (inertia[i], >, 1000.0f);
	lrg_motor_vehicle_def_get_spec (def, &spec);
	g_assert_cmpuint (spec.n_axles, ==, 3);
	g_assert_cmpint (spec.engine.kind, ==, LRG_COMBUSTION_KIND_DIESEL);
	/* wherever it stands, a single number has the last word, and with all its digits */
	g_assert_cmpfloat (spec.engine.limit_rpm, ==, 2300.5);
	g_assert_cmpfloat_with_epsilon (lrg_combustion_spec_get_torque (&spec.engine, 1300.0), 2500.0, 25.0);
	g_assert_cmpint (spec.gearbox.kind, ==, LRG_GEARBOX_KIND_AUTOMATIC);
	g_assert_cmpuint (spec.gearbox.n_forward, ==, 7);
	g_assert_cmpfloat (spec.gearbox.forward[6], ==, 0.8);
	g_assert_cmpfloat (spec.gearbox.efficiency[6], >, 0.8);
	g_assert_cmpint (spec.centre.kind, ==, LRG_MOTOR_SPLIT_LOCKED);
	g_assert_false (spec.transverse);
	g_assert_cmpfloat (spec.low_ratio, ==, 1.8);
	g_assert_cmpfloat (spec.tank, ==, 300.0);
	g_assert_true (lrg_tire_spec_parse ("315/80R22.5", &tire, NULL));
	g_assert_cmpfloat (spec.axles[0].tire.width, ==, tire.width);
	g_assert_cmpfloat (spec.axles[0].tire.friction, ==, tire.friction);
	g_assert_cmpfloat (spec.axles[1].tire.friction, ==, 0.7);
	g_assert_cmpfloat (spec.axles[1].tire.width, ==, tire.width);
	g_assert_cmpint (spec.axles[0].suspension.spring, ==, LRG_SUSPENSION_SPRING_LEAF);
	g_assert_cmpfloat (spec.axles[0].suspension.friction, ==, 1500.0);
	g_assert_cmpfloat (spec.axles[0].suspension.track, ==, 2.05);
	/* one that is given stays, the others are fitted */
	g_assert_cmpfloat (spec.axles[1].suspension.rate, ==, 400000.0);
	g_assert_cmpfloat (spec.axles[2].suspension.rate, !=, 400000.0);
	g_assert_cmpfloat (spec.axles[0].steer, ==, 0.7);
	g_assert_cmpfloat (spec.axles[1].steer, ==, 0.0);
	g_assert_true (!spec.axles[0].driven && spec.axles[1].driven && spec.axles[1].paired);
	g_assert_cmpfloat (spec.axles[1].sharing.bias, ==, 0.4);
	lrg_motor_vehicle_def_get_aids (def, &aids);
	g_assert_true (aids.anti_lock && aids.traction && !aids.stability);
	g_assert_cmpfloat (aids.steer_help, ==, 0.25);
}

/* What little a file has to say is enough for a car that stands on its springs. */
static void
test_small (void)
{
	const gfloat                  gravity[3] = { 0.0f, -9.80665f, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                  at[3] = { 0.0f, 0.0f, 0.0f }, turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (SMALL, -1, NULL, &error);
	g_autoptr(LrgDynamicsWorld)   world = lrg_dynamics_world_new ();
	g_autoptr(LrgPhysicsShape)    shape = NULL;
	g_autoptr(LrgMotorVehicle)    car = NULL;
	LrgMotorVehicleSpec           spec;
	LrgMotorWheel                 wheel;
	gfloat                        corners[24], place[3];
	gdouble                       load = 0.0;
	guint                         ground, body, i;

	g_assert_no_error (error);
	g_assert_null (lrg_motor_vehicle_def_get_name (def));
	g_assert_true (lrg_dynamics_world_set_gravity (world, gravity, NULL));
	g_assert_true (lrg_dynamics_world_add_plane (world, up, 0.0f, &ground, NULL));
	for (i = 0; i < 8; i++)
	{
		corners[3 * i] = (i & 1) != 0 ? 1.8f : -1.8f;
		corners[3 * i + 1] = (i & 2) != 0 ? 1.4f : 0.35f;
		corners[3 * i + 2] = (i & 4) != 0 ? 0.8f : -0.8f;
	}
	shape = lrg_physics_shape_new_convex_hull (corners, 24, 0, NULL);
	g_assert_true (lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, at, turn, &body, NULL));
	g_assert_true (lrg_motor_vehicle_def_prepare_body (def, world, body, &error));
	g_assert_no_error (error);
	lrg_motor_vehicle_def_get_spec (def, &spec);
	car = lrg_motor_vehicle_new (&spec, NULL);
	g_assert_true (lrg_motor_vehicle_attach (car, world, body, NULL));
	for (i = 0; i < 240; i++)
		g_assert_true (lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL));
	for (i = 0; i < 4; i++)
	{
		g_assert_true (lrg_motor_vehicle_get_wheel (car, i / 2, i % 2, &wheel));
		load += wheel.load;
	}
	g_assert_cmpfloat_with_epsilon (load, 1200.0 * 9.80665, 15.0);
	g_assert_true (lrg_dynamics_world_get_position (world, body, place, NULL));
	g_assert_cmpfloat (fabs (place[1]), <, 0.003);
	g_assert_false (lrg_motor_vehicle_def_prepare_body (def, world, 99, &error));
	g_assert_nonnull (error);
}

/* Each is wrong in one place, and the message names that. */
/* A trailer has nothing that drives it, unless its file says so. */
static void
test_trailer (void)
{
#define TOWED "mass: 7000\ncenter: [2.1, 1, 0]\naxles: [{along: 1.3}, {along: 0}, {along: -1.3}]\ntowed: {hitch: [7.7, 1.25, 0], kind: fifth-wheel}\n"
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (TOWED, -1, "trailer", &error);
	g_autoptr(LrgMotorVehicleDef) goes = NULL;
	g_autoptr(LrgMotorVehicleDef) car = NULL;
	LrgMotorVehicleSpec           spec;

	g_assert_no_error (error);
	g_assert_true (lrg_motor_vehicle_def_get_towed (def, NULL, NULL));
	lrg_motor_vehicle_def_get_spec (def, &spec);
	g_assert_cmpint (spec.power, ==, LRG_MOTOR_POWER_NONE);
	g_assert_cmpfloat (spec.tank, ==, 0.0);
	g_assert_cmpfloat (spec.axles[0].steer, ==, 0.0);

	goes = lrg_motor_vehicle_def_new_from_data (TOWED "engine: {kind: diesel, displacement: 2, peak_torque: [200, 1800], peak_power: [50, 3000]}\n", -1, "mover", &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_def_get_spec (goes, &spec);
	g_assert_cmpint (spec.power, ==, LRG_MOTOR_POWER_COMBUSTION);

	car = lrg_motor_vehicle_def_new_from_data (SMALL, -1, "car", &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_def_get_spec (car, &spec);
	g_assert_cmpint (spec.power, ==, LRG_MOTOR_POWER_COMBUSTION);
	g_assert_cmpuint (lrg_motor_vehicle_def_get_legs (car, NULL, NULL), ==, 0);
	g_assert_cmpuint (lrg_motor_vehicle_def_get_legs (def, NULL, NULL), ==, 0);
	{
		static const gchar *const     wrong[] = {
			"3", "{}", "{shapes: [3]}", "{up: 0.3}", "{shapes: [], up: 0.3}", "{shapes: [1, 2, 3, 4, 5, 6, 7, 8, 9], up: 0.3}",
			"{shapes: [-1], up: 0.3}", "{shapes: [1.5], up: 0.3}", "{shapes: [1], up: 0}", "{shapes: [1], up: 6}", "{shapes: [1], up: 0.3, down: 1}"
		};
		g_autoptr(LrgMotorVehicleDef) stands = lrg_motor_vehicle_def_new_from_data (
			"mass: 7000\ncenter: [2.1, 1, 0]\naxles: [{along: 0}]\ntowed: {hitch: [7.7, 1.25, 0], legs: {shapes: [3, 4], up: 0.29}}\n", -1, "stands", &error);
		guint                         legs[LRG_MOTOR_VEHICLE_LEGS] = { 0 }, i;
		gfloat                        up = 0.0f;

		g_assert_no_error (error);
		g_assert_cmpuint (lrg_motor_vehicle_def_get_legs (stands, legs, &up), ==, 2);
		g_assert_cmpuint (legs[0], ==, 3);
		g_assert_cmpuint (legs[1], ==, 4);
		g_assert_cmpfloat_with_epsilon (up, 0.29f, 1e-6f);
		for (i = 0; i < G_N_ELEMENTS (wrong); i++)
		{
			g_autofree gchar *text = g_strdup_printf ("mass: 7000\ncenter: [2.1, 1, 0]\naxles: [{along: 0}]\ntowed: {hitch: [7.7, 1.25, 0], legs: %s}\n", wrong[i]);

			g_assert_null (lrg_motor_vehicle_def_new_from_data (text, -1, "wrong", &error));
			g_assert_nonnull (strstr (error->message, "legs"));
			g_clear_error (&error);
		}
	}
#undef TOWED
}

static void
test_wrong (void)
{
	static const struct { const gchar *text; const gchar *says; } cases[] = {
		{ "center: [0, 0.5, 0]\naxles: [{along: 1}]\n", "/mass" },
		{ "mass: 5\ncenter: [0, 0.5, 0]\naxles: [{along: 1}]\n", "/mass" },
		{ "mass: 1000\naxles: [{along: 1}]\n", "/center" },
		{ "mass: 1000\ncenter: [0, -1, 0]\naxles: [{along: 1}]\n", "/center" },
		{ "mass: 1000\ncenter: [0, 1]\naxles: [{along: 1}]\n", "/center" },
		{ "mass: 1000\ncenter: [0, 0.5, 0]\n", "/axles" },
		{ "mass: 1000\ncenter: [0, 0.5, 0]\naxles: []\n", "/axles" },
		{ "mass: 1000\ncenter: [0, 0.5, 0]\naxles: [{steer: 1}]\n", "/axles[0]" },
		{ "mass: 1000\ncenter: [3, 0.5, 0]\naxles: [{along: 1}, {along: -1}]\n", "/axles" },
		{ "mass: 1000\ncenter: [0, 0.5, 0]\naxles: [{along: 1}, {along: -1, tire: big}]\n", "/axles[1]/tire" },
		{ "mass: 1000\ncenter: [0, 0.5, 0]\naxles: [{along: 1, suspension: {kind: magic}}, {along: -1}]\n", "/axles[0]/suspension/kind" },
		{ "mass: 1000\ncenter: [0, 0.5, 0]\naxles: [{along: 1, suspension: {rat: 1}}, {along: -1}]\n", "/axles[0]/suspension/rat" },
		{ "mass: 1000\ncenter: [0, 0.5, 0]\naxles: [{along: 1, driven: maybe}, {along: -1}]\n", "/axles[0]/driven" },
		{ "mass: 1000\ncenter: [0, 0.5, 0]\naxles: [{along: -1}, {along: 1}]\n", "/" },
		{ SMALL "colour: red\n", "/colour" },
		{ SMALL "version: 2\n", "/version" },
		{ SMALL "tank: lots\n", "/tank" },
		{ SMALL "tank: .nan\n", "/tank" },
		{ SMALL "tank: -5\n", "/" },
		{ SMALL "inertia: [100, 100, 500]\n", "/inertia" },
		{ SMALL "aids: {steer_help: 3}\n", "/aids" },
		{ SMALL "engine: {peak_torque: [200, 4000]}\n", "/engine" },
		{ SMALL "engine: {displacement: 2, peak_torque: [200, 4000], peak_power: [1, 6000]}\n", "/engine" },
		{ SMALL "engine: {curve_rpm: [1000, 2000, 3000], curve_torque: [100, 200]}\n", "/engine/curve_torque" },
		{ SMALL "gearbox: {forward: [1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19]}\n", "/gearbox/forward" },
		{ SMALL "gearbox: {up_rpm: [1000]}\n", "/gearbox/up_rpm" },
		{ SMALL "gearbox: {kind: single}\n", "/gearbox/kind" },
		{ SMALL "motor: {peak_torque: 300, peak_power: 150, limit_rpm: 16000}\n", "/motor/battery" },
		{ SMALL "motor: {peak_torque: 300, peak_power: 150, limit_rpm: 100, battery: 60}\n", "/motor" },
		{ SMALL "motor: {peak_torque: 300, peak_power: 150, limit_rpm: 16000, battery: 60, colour: red}\n", "/motor/colour" },
		{ SMALL "motor: {peak_torque: 300, peak_power: 150, limit_rpm: 16000, battery: 60, coast: 2}\n", "/" },
		{ SMALL "motor: {peak_torque: 300, peak_power: 150, limit_rpm: 16000, battery: 60}\ngearbox: {kind: manual}\n", "/gearbox/kind" },
		{ SMALL "motor: {peak_torque: 300, peak_power: 150, limit_rpm: 16000, battery: 60}\nengine: {displacement: 2}\ngearbox: {kind: single}\n", "/gearbox/kind" },
		{ "- 1\n", "" },
		{ "mass: [\n", "" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_motor_vehicle_def_new_from_data (cases[i].text, -1, "wrong", &error));
		g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_FILE);
		g_test_message ("%s", error->message);
		if (strstr (error->message, "wrong") == NULL || strstr (error->message, cases[i].says) == NULL)
			g_error ("case %u: '%s' does not name '%s'", i, error->message, cases[i].says);
	}
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_motor_vehicle_def_new_from_file ("/no/such.vehicle.yaml", &error));
		g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
	}
}

/* Damaged text is refused or read; nothing else happens. */
static void
test_damaged (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (5);
	guint            i, k;

	for (i = 0; i < 3000; i++)
	{
		g_autofree gchar             *text = g_strdup (truck);
		g_autoptr(LrgMotorVehicleDef) def = NULL;
		g_autoptr(GError)             error = NULL;

		for (k = 0; k < 1 + i % 3; k++)
			text[g_rand_int_range (rand, 0, sizeof truck - 1)] = (gchar) g_rand_int_range (rand, 9, 127);
		def = lrg_motor_vehicle_def_new_from_data (text, sizeof truck - 1, NULL, &error);
		g_assert_true ((def == NULL) == (error != NULL));
		if (def != NULL)
		{
			g_autoptr(LrgMotorVehicle) car = NULL;
			LrgMotorVehicleSpec        spec;

			lrg_motor_vehicle_def_get_spec (def, &spec);
			car = lrg_motor_vehicle_new (&spec, &error);
			g_assert_no_error (error);
		}
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/motor-vehicle-def/reads", test_reads);
	g_test_add_func ("/motor-vehicle-def/small", test_small);
	g_test_add_func ("/motor-vehicle-def/trailer", test_trailer);
	g_test_add_func ("/motor-vehicle-def/wrong", test_wrong);
	g_test_add_func ("/motor-vehicle-def/damaged", test_damaged);

	return g_test_run ();
}
