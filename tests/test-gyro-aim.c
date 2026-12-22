/* test-gyro-aim.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Unit tests for LrgGyroAim: rate times time, sensitivity, the dead band,
 * the ratchet, inversion, local against player space, and the timestamp
 * driven update.
 */

#include <glib.h>
#include <libregnum.h>

#define EPSILON (0.0001f)

/* a motion sample: gyro in degrees per second, the pad flat (1 g up) */
static LrgControllerMotion
flat_sample (gfloat gyro_x,
             gfloat gyro_y,
             gfloat gyro_z,
             gint64 timestamp_us)
{
	LrgControllerMotion motion;

	motion.gyro_x = gyro_x;
	motion.gyro_y = gyro_y;
	motion.gyro_z = gyro_z;
	motion.accel_x = 0.0f;
	motion.accel_y = 0.0f;
	motion.accel_z = 1.0f;
	motion.timestamp_us = timestamp_us;

	return motion;
}

static void
test_defaults_and_properties (void)
{
	g_autoptr(LrgGyroAim) aim = NULL;
	gboolean invert_yaw = TRUE;
	gboolean invert_pitch = TRUE;
	LrgGyroAimSpace space;

	aim = lrg_gyro_aim_new ();
	g_assert_cmpfloat_with_epsilon (lrg_gyro_aim_get_sensitivity (aim), 1.0f, EPSILON);
	g_assert_cmpfloat_with_epsilon (lrg_gyro_aim_get_dead_band (aim), 1.0f, EPSILON);
	g_assert_cmpint (lrg_gyro_aim_get_space (aim), ==, LRG_GYRO_AIM_SPACE_LOCAL);
	lrg_gyro_aim_get_invert (aim, &invert_yaw, &invert_pitch);
	g_assert_false (invert_yaw);
	g_assert_false (invert_pitch);

	/* properties and setters agree; negatives clamp to 0 */
	g_object_set (aim, "sensitivity", 2.5f, "dead-band", 3.0f, "space", LRG_GYRO_AIM_SPACE_PLAYER,
	              "invert-pitch", TRUE, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_gyro_aim_get_sensitivity (aim), 2.5f, EPSILON);
	g_assert_cmpfloat_with_epsilon (lrg_gyro_aim_get_dead_band (aim), 3.0f, EPSILON);
	g_object_get (aim, "space", &space, NULL);
	g_assert_cmpint (space, ==, LRG_GYRO_AIM_SPACE_PLAYER);
	lrg_gyro_aim_get_invert (aim, &invert_yaw, &invert_pitch);
	g_assert_false (invert_yaw);
	g_assert_true (invert_pitch);
	lrg_gyro_aim_set_sensitivity (aim, -1.0f);
	g_assert_cmpfloat (lrg_gyro_aim_get_sensitivity (aim), ==, 0.0f);
	lrg_gyro_aim_set_dead_band (aim, -1.0f);
	g_assert_cmpfloat (lrg_gyro_aim_get_dead_band (aim), ==, 0.0f);
	{
		g_autofree gchar *nick = NULL;

		nick = g_enum_to_string (LRG_TYPE_GYRO_AIM_SPACE, LRG_GYRO_AIM_SPACE_PLAYER);
		g_assert_cmpstr (nick, ==, "LRG_GYRO_AIM_SPACE_PLAYER");
	}
}

static void
test_rate_sensitivity_and_dead_band (void)
{
	g_autoptr(LrgGyroAim) aim = NULL;
	LrgControllerMotion motion;
	gfloat yaw = 0.0f;
	gfloat pitch = 0.0f;

	aim = lrg_gyro_aim_new ();
	lrg_gyro_aim_set_dead_band (aim, 0.0f);

	/* chunk 1: 90 deg/s of yaw (around Z, counter-clockwise: turning left)
	 * for half a second is 45 degrees left */
	motion = flat_sample (0.0f, 0.0f, 90.0f, 0);
	lrg_gyro_aim_apply (aim, &motion, FALSE, 0.5f, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon (yaw, -45.0f, EPSILON);
	g_assert_cmpfloat_with_epsilon (pitch, 0.0f, EPSILON);

	/* chunk 2: pitch up around X, at twice the sensitivity */
	lrg_gyro_aim_set_sensitivity (aim, 2.0f);
	motion = flat_sample (30.0f, 0.0f, 0.0f, 0);
	lrg_gyro_aim_apply (aim, &motion, FALSE, 0.1f, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon (yaw, 0.0f, EPSILON);
	g_assert_cmpfloat_with_epsilon (pitch, 6.0f, EPSILON);

	/* local space ignores roll (around Y) */
	motion = flat_sample (0.0f, 500.0f, 0.0f, 0);
	lrg_gyro_aim_apply (aim, &motion, FALSE, 0.1f, &yaw, &pitch);
	g_assert_cmpfloat (yaw, ==, 0.0f);
	g_assert_cmpfloat (pitch, ==, 0.0f);

	/* chunk 3: a dead band of 5 deg/s swallows a hand at rest, and is
	 * subtracted (no jump) above it: 3-4-5 rates make 10 deg/s */
	lrg_gyro_aim_set_sensitivity (aim, 1.0f);
	lrg_gyro_aim_set_dead_band (aim, 5.0f);
	motion = flat_sample (3.0f, 0.0f, -4.0f, 0);
	lrg_gyro_aim_apply (aim, &motion, FALSE, 1.0f, &yaw, &pitch);
	g_assert_cmpfloat (yaw, ==, 0.0f);
	g_assert_cmpfloat (pitch, ==, 0.0f);
	motion = flat_sample (6.0f, 0.0f, -8.0f, 0);
	lrg_gyro_aim_apply (aim, &motion, FALSE, 1.0f, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon (yaw, 4.0f, EPSILON);
	g_assert_cmpfloat_with_epsilon (pitch, 3.0f, EPSILON);

	/* no time, no movement; NULL outs are fine */
	lrg_gyro_aim_apply (aim, &motion, FALSE, 0.0f, &yaw, &pitch);
	g_assert_cmpfloat (yaw, ==, 0.0f);
	lrg_gyro_aim_apply (aim, &motion, FALSE, 1.0f, NULL, NULL);
}

static void
test_ratchet_and_invert (void)
{
	g_autoptr(LrgGyroAim) aim = NULL;
	LrgControllerMotion motion;
	gfloat yaw = 1.0f;
	gfloat pitch = 1.0f;

	aim = lrg_gyro_aim_new ();
	lrg_gyro_aim_set_dead_band (aim, 0.0f);
	motion = flat_sample (10.0f, 0.0f, 20.0f, 0);

	/* held ratchet: the pad turns, the camera does not */
	lrg_gyro_aim_apply (aim, &motion, TRUE, 1.0f, &yaw, &pitch);
	g_assert_cmpfloat (yaw, ==, 0.0f);
	g_assert_cmpfloat (pitch, ==, 0.0f);

	/* inverted both ways */
	lrg_gyro_aim_set_invert (aim, TRUE, TRUE);
	lrg_gyro_aim_apply (aim, &motion, FALSE, 1.0f, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon (yaw, 20.0f, EPSILON);
	g_assert_cmpfloat_with_epsilon (pitch, -10.0f, EPSILON);
}

static void
test_player_space (void)
{
	g_autoptr(LrgGyroAim) aim = NULL;
	LrgControllerMotion motion;
	gfloat yaw = 0.0f;
	gfloat pitch = 0.0f;

	aim = lrg_gyro_aim_new ();
	lrg_gyro_aim_set_dead_band (aim, 0.0f);
	lrg_gyro_aim_set_space (aim, LRG_GYRO_AIM_SPACE_PLAYER);

	/* chunk 1: flat, player space is local space */
	motion = flat_sample (0.0f, 0.0f, 60.0f, 0);
	lrg_gyro_aim_apply (aim, &motion, FALSE, 1.0f, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon (yaw, -60.0f, EPSILON);

	/*
	 * chunk 2: the pad stood up on its back (Y up): turning left around
	 * the room's vertical is now rotation around the pad's Y axis.  Local
	 * space sees no yaw; player space sees the full turn.
	 */
	motion.gyro_x = 0.0f;
	motion.gyro_y = 60.0f;
	motion.gyro_z = 0.0f;
	motion.accel_x = 0.0f;
	motion.accel_y = 1.0f;
	motion.accel_z = 0.0f;
	lrg_gyro_aim_apply (aim, &motion, FALSE, 1.0f, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon (yaw, -60.0f, EPSILON);
	lrg_gyro_aim_set_space (aim, LRG_GYRO_AIM_SPACE_LOCAL);
	lrg_gyro_aim_apply (aim, &motion, FALSE, 1.0f, &yaw, &pitch);
	g_assert_cmpfloat (yaw, ==, 0.0f);

	/* chunk 3: in free fall (no gravity to go by) player space falls back
	 * to local */
	lrg_gyro_aim_set_space (aim, LRG_GYRO_AIM_SPACE_PLAYER);
	motion = flat_sample (0.0f, 0.0f, 30.0f, 0);
	motion.accel_z = 0.0f;
	lrg_gyro_aim_apply (aim, &motion, FALSE, 1.0f, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon (yaw, -30.0f, EPSILON);
}

static void
test_update_timestamps (void)
{
	g_autoptr(LrgGyroAim) aim = NULL;
	LrgControllerMotion motion;
	gfloat yaw = 9.0f;
	gfloat pitch = 9.0f;

	aim = lrg_gyro_aim_new ();
	lrg_gyro_aim_set_dead_band (aim, 0.0f);

	/* chunk 1: the first sample only starts the clock */
	motion = flat_sample (0.0f, 0.0f, -100.0f, 1000000);
	lrg_gyro_aim_update (aim, &motion, FALSE, &yaw, &pitch);
	g_assert_cmpfloat (yaw, ==, 0.0f);
	g_assert_cmpfloat (pitch, ==, 0.0f);

	/* chunk 2: 16 ms later: 100 deg/s right is 1.6 degrees */
	motion.timestamp_us = 1016000;
	lrg_gyro_aim_update (aim, &motion, FALSE, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon (yaw, 1.6f, EPSILON);

	/* chunk 3: no new sample since the last frame: nothing again */
	lrg_gyro_aim_update (aim, &motion, FALSE, &yaw, &pitch);
	g_assert_cmpfloat (yaw, ==, 0.0f);

	/* chunk 4: a long gap (the pad went quiet) is a pause, not a spin */
	motion.timestamp_us = 3000000;
	lrg_gyro_aim_update (aim, &motion, FALSE, &yaw, &pitch);
	g_assert_cmpfloat (yaw, ==, 0.0f);
	motion.timestamp_us = 3010000;
	lrg_gyro_aim_update (aim, &motion, FALSE, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon (yaw, 1.0f, EPSILON);

	/* chunk 5: the ratchet still advances the clock */
	motion.timestamp_us = 3020000;
	lrg_gyro_aim_update (aim, &motion, TRUE, &yaw, &pitch);
	g_assert_cmpfloat (yaw, ==, 0.0f);
	motion.timestamp_us = 3030000;
	lrg_gyro_aim_update (aim, &motion, FALSE, &yaw, &pitch);
	g_assert_cmpfloat_with_epsilon (yaw, 1.0f, EPSILON);

	/* chunk 6: a reset starts afresh; time going backwards is ignored */
	lrg_gyro_aim_reset (aim);
	motion.timestamp_us = 3040000;
	lrg_gyro_aim_update (aim, &motion, FALSE, &yaw, &pitch);
	g_assert_cmpfloat (yaw, ==, 0.0f);
	motion.timestamp_us = 100;
	lrg_gyro_aim_update (aim, &motion, FALSE, &yaw, &pitch);
	g_assert_cmpfloat (yaw, ==, 0.0f);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/gyro-aim/defaults-and-properties", test_defaults_and_properties);
	g_test_add_func ("/gyro-aim/rate-sensitivity-dead-band", test_rate_sensitivity_and_dead_band);
	g_test_add_func ("/gyro-aim/ratchet-and-invert", test_ratchet_and_invert);
	g_test_add_func ("/gyro-aim/player-space", test_player_space);
	g_test_add_func ("/gyro-aim/update-timestamps", test_update_timestamps);

	return g_test_run ();
}
