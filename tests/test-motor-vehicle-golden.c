/* test-motor-vehicle-golden.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Four vehicles, driven by the same hands over the same ground, end in the same state to
 * the bit: today, when they are saved and loaded on the way, and as they did when the
 * sums below were written.  A change of a law changes them: "test-motor-vehicle-golden
 * --print" prints the new ones, and the commit says why.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

static const struct
{
	const gchar *name;
	const gchar *file;
	const gchar *sum;
} vehicles[] = {
	{ "front",
	  "version: 1\nmass: 1320\ncenter: [0.25, 0.55, 0]\nengine: {displacement: 1.5, peak_torque: [250, 1800], peak_power: [110, 5500]}\n"
	  "gearbox: {kind: automatic}\naxles:\n  - {along: 1.32, tire: 205/55R16, driven: true}\n  - {along: -1.32, tire: 205/55R16}\n",
	  "5d0de4653e072eda3f12faf40c92db6e7fe0c0b49a8c079a8360a0a0469e2e9f" },
	{ "hybrid",
	  "version: 1\nmass: 1500\ncenter: [0, 0.5, 0]\ntransverse: false\nengine: {displacement: 2.0, peak_torque: [300, 2500], peak_power: [140, 5500]}\n"
	  "motor: {peak_torque: 160, peak_power: 40, limit_rpm: 9000, battery: 1.5}\ngearbox: {kind: dual-clutch}\ncentre_split: {kind: coupling, most: 1200}\n"
	  "axles:\n  - {along: 1.35, tire: 225/45R17, driven: true}\n  - {along: -1.35, tire: 225/45R17, driven: true, sharing: {kind: limited}}\n",
	  "2297a030abde4a9df63c917108745efc2568a75fb5cc134cc0e1757e46a9213b" },
	{ "electric",
	  "version: 1\nmass: 1780\ncenter: [-0.08, 0.46, 0]\nmotor: {peak_torque: 310, peak_power: 150, limit_rpm: 16000, battery: 60}\n"
	  "axles:\n  - {along: 1.38, tire: 215/55R17}\n  - {along: -1.38, tire: 215/55R17, driven: true, ratio: 9.2}\n",
	  "0e206d20f4c34b09d148fa6b9f8930488ee3d9abbaef2ba3b6599f4e284a6b57" },
	{ "truck",
	  "version: 1\nmass: 16000\ncenter: [-0.4, 1.3, 0]\ntransverse: false\nlow_ratio: 2\n"
	  "engine: {kind: diesel, displacement: 11, peak_torque: [1900, 1200], peak_power: [290, 1800]}\ngearbox: {kind: sequential, shift_time: 0.5}\n"
	  "centre_split: {kind: locked}\naxles:\n  - {along: 2.6, tire: 14.00R20, driven: true, ratio: 5, suspension: {kind: solid, track: 2.0}}\n"
	  "  - {along: -1.3, tire: 14.00R20, driven: true, ratio: 5, paired: true, suspension: {kind: solid, track: 2.0}}\n"
	  "  - {along: -2.7, tire: 14.00R20, driven: true, ratio: 5, suspension: {kind: solid, track: 2.0}}\n",
	  "e1e2d0cdad8b91fba2d22be4618b8d0f07f20eb41938fcb8ad319b4bbd9596a4" }
};

/* wet in stripes, and one side worse than the other */
static void
under (LrgMotorVehicle *vehicle,
       const LrgRayHit *hit,
       LrgMotorGround  *ground,
       gpointer         user_data)
{
	const gint stripe = (gint) floorf (hit->point[0] / 7.0f);

	(void) vehicle;
	(void) user_data;
	ground->friction = stripe % 3 == 0 ? 0.35 : hit->point[2] > 0.0f ? 1.0 : 0.8;
	ground->wetness = stripe % 3 == 0 ? 0.6 : 0.0;
}

static LrgMotorVehicle *
make_vehicle (guint which)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (vehicles[which].file, -1, vehicles[which].name, &error);
	LrgMotorVehicle              *car;
	LrgMotorVehicleSpec           spec;
	LrgDriveAidsSpec              aids;

	g_assert_no_error (error);
	lrg_motor_vehicle_def_get_spec (def, &spec);
	lrg_motor_vehicle_def_get_aids (def, &aids);
	car = lrg_motor_vehicle_new (&spec, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_drive_aids_set_spec (lrg_motor_vehicle_get_aids (car), &aids, NULL));
	lrg_motor_vehicle_set_ground_func (car, under, NULL, NULL);
	return car;
}

/* The state of it after 24 s, and of its body.  With @again a second vehicle takes over
 * in the middle, from what the first one saved. */
static gchar *
drive (guint    which,
       gboolean again)
{
	const gfloat                  gravity[3] = { 0.0f, -9.81f, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f }, middle[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  straight[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, kerb[3] = { 22.0f, 0.0f, 3.0f };
	g_autoptr(LrgDynamicsWorld)   world = lrg_dynamics_world_new ();
	g_autoptr(LrgPhysicsShape)    box = NULL;
	g_autoptr(LrgPhysicsShape)    step = lrg_physics_shape_new_box (1.5f, 0.06f, 3.0f);
	g_autoptr(LrgMotorVehicle)    car = make_vehicle (which);
	g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (vehicles[which].file, -1, NULL, NULL);
	g_autoptr(LrgStateBuffer)     state = NULL;
	g_autoptr(GRand)              rand = g_rand_new_with_seed (1000 + which);
	g_autoptr(GError)             error = NULL;
	gfloat                        corners[24], at[3], turn[4], speed[3], spin[3];
	LrgMotorControls              hands;
	GChecksum                    *sum = g_checksum_new (G_CHECKSUM_SHA256);
	gchar                        *text;
	guint                         ground, body, i;

	for (i = 0; i < 8; i++)
	{
		corners[3 * i] = (i & 1) != 0 ? 1.8f : -1.8f;
		corners[3 * i + 1] = (i & 2) != 0 ? 1.6f : 0.9f;
		corners[3 * i + 2] = (i & 4) != 0 ? 0.8f : -0.8f;
	}
	box = lrg_physics_shape_new_convex_hull (corners, 24, 0, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_dynamics_world_set_gravity (world, gravity, NULL));
	g_assert_true (lrg_dynamics_world_add_plane (world, up, 0.0f, &ground, NULL));
	g_assert_true (lrg_dynamics_world_add_body (world, step, LRG_DYNAMICS_BODY_STATIC, 0.0f, kerb, NULL, &ground, NULL));
	g_assert_true (lrg_dynamics_world_add_body (world, box, LRG_DYNAMICS_BODY_DYNAMIC, 1000.0f, middle, straight, &body, NULL));
	g_assert_true (lrg_motor_vehicle_def_prepare_body (def, world, body, &error));
	g_assert_true (lrg_motor_vehicle_attach (car, world, body, &error));
	lrg_motor_vehicle_set_uses_fuel (car, TRUE);
	lrg_motor_vehicle_set_charge (car, 0.6);
	(void) lrg_motor_vehicle_start (car);
	lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (car), LRG_GEARBOX_MODE_DRIVE);
	memset (&hands, 0, sizeof hands);
	hands.ignition = TRUE;
	for (i = 0; i < 24 * 60; i++)
	{
		if (i % 40 == 0)
		{
			hands.throttle = g_rand_double (rand) > 0.25 ? g_rand_double_range (rand, 0.2, 1.0) : 0.0;
			hands.brake = hands.throttle > 0.0 ? 0.0 : g_rand_double (rand);
			hands.steer = g_rand_double_range (rand, -0.5, 0.5);
			hands.hand_brake = g_rand_double (rand) > 0.93 ? 1.0 : 0.0;
			lrg_motor_vehicle_set_controls (car, &hands);
		}
		if (again && i == 700)
		{
			g_autoptr(LrgStateBuffer) saved = lrg_state_buffer_new ();
			LrgMotorVehicle          *next = make_vehicle (which);

			lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (car), saved);
			lrg_motor_vehicle_detach (car);
			g_assert_true (lrg_motor_vehicle_attach (next, world, body, &error));
			lrg_state_buffer_rewind (saved);
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (next), saved, &error));
			g_assert_no_error (error);
			g_object_unref (car);
			car = next;
		}
		g_assert_true (lrg_dynamics_world_step (world, STEP, NULL, NULL));
	}
	g_assert_true (lrg_dynamics_world_get_position (world, body, at, NULL));
	g_assert_true (lrg_dynamics_world_get_orientation (world, body, turn, NULL));
	g_assert_true (lrg_dynamics_world_get_linear_velocity (world, body, speed, NULL));
	g_assert_true (lrg_dynamics_world_get_angular_velocity (world, body, spin, NULL));
	/* it went somewhere, and is on its wheels */
	g_test_message ("%s: at %.1f, %.2f, %.1f m", vehicles[which].name, (gdouble) at[0], (gdouble) at[1], (gdouble) at[2]);
	g_assert_cmpfloat (hypotf (at[0], at[2]), >, 15.0f);
	g_assert_cmpfloat (fabsf (at[1]), <, 0.3f);
	state = lrg_state_buffer_new ();
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (car), state);
	g_checksum_update (sum, (const guchar *) at, sizeof at);
	g_checksum_update (sum, (const guchar *) turn, sizeof turn);
	g_checksum_update (sum, (const guchar *) speed, sizeof speed);
	g_checksum_update (sum, (const guchar *) spin, sizeof spin);
	g_checksum_update (sum, lrg_state_buffer_get_data (state, NULL), (gssize) lrg_state_buffer_get_size (state));
	text = g_strdup (g_checksum_get_string (sum));
	g_checksum_free (sum);
	return text;
}

static void
test_golden (gconstpointer data)
{
	const guint       which = GPOINTER_TO_UINT (data);
	g_autofree gchar *once = drive (which, FALSE);
	g_autofree gchar *again = drive (which, TRUE);

	g_assert_cmpstr (once, ==, again);
	g_assert_cmpstr (once, ==, vehicles[which].sum);
}

int
main (int   argc,
      char *argv[])
{
	const gboolean print = argc > 1 && g_str_equal (argv[1], "--print");
	guint          i;

	g_test_init (&argc, &argv, NULL);
	for (i = 0; i < G_N_ELEMENTS (vehicles); i++)
	{
		g_autofree gchar *path = g_strconcat ("/motor-vehicle-golden/", vehicles[i].name, NULL);

		if (print)
			g_print ("%s %s\n", vehicles[i].name, drive (i, FALSE));
		g_test_add_data_func (path, GUINT_TO_POINTER (i), test_golden);
	}
	return print ? 0 : g_test_run ();
}
