/* test-car-crumple.c - cars that run into things and are shorter afterwards
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "lrg-test-car.h"

/* the car of lrg-test-car.h is 3.8 m long */

/* It takes its body with the first step. */
static LrgDynamicsWorld *
get_physics (TestCar *car,
             guint   *body)
{
	LrgDynamicsWorld *physics = NULL;

	if (lrg_motor_vehicle_get_body (car->vehicle, NULL) == LRG_PHYSICS_NO_BODY)
		test_car_play (car, 1);
	*body = lrg_motor_vehicle_get_body (car->vehicle, &physics);
	g_assert_nonnull (physics);
	return physics;
}

static guint
add_block (LrgDynamicsWorld    *physics,
           LrgDynamicsBodyKind  kind,
           gfloat               mass,
           gfloat               x,
           gfloat               z,
           gfloat               half_x,
           gfloat               half_z)
{
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (half_x, 1.0f, half_z);
	const gfloat               at[3] = { x, 1.02f, z };
	g_autoptr(GError)          error = NULL;
	guint                      id = 0;

	(void) lrg_dynamics_world_add_body (physics, shape, kind, mass, at, NULL, &id, &error);
	g_assert_no_error (error);
	return id;
}

static gfloat
get_speed (TestCar *car)
{
	guint             body;
	LrgDynamicsWorld *physics = get_physics (car, &body);
	gfloat            speed[3];

	g_assert_true (lrg_dynamics_world_get_linear_velocity (physics, body, speed, NULL));
	return speed[0];
}

static void
push_off (TestCar *car,
          gfloat   speed)
{
	guint             body;
	LrgDynamicsWorld *physics = get_physics (car, &body);
	const gfloat      to[3] = { speed, 0.0f, 0.0f };

	g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, body, to, NULL));
}

/* How long it is now, by its shape. */
static gfloat
get_length (TestCar *car)
{
	guint             body;
	LrgDynamicsWorld *physics = get_physics (car, &body);
	gfloat            low[3], high[3];

	lrg_physics_shape_get_local_bounds (lrg_dynamics_world_get_shape (physics, body), low, high);
	return high[0] - low[0];
}

/* Where it is and how it moves. */
typedef struct
{
	gfloat at[3], turn[4], speed[3], spin[3];
} Motion;

static void
read_motion (TestCar *car,
             Motion  *out)
{
	guint             body;
	LrgDynamicsWorld *physics = get_physics (car, &body);

	memset (out, 0, sizeof *out);
	g_assert_true (lrg_dynamics_world_get_position (physics, body, out->at, NULL));
	g_assert_true (lrg_dynamics_world_get_orientation (physics, body, out->turn, NULL));
	g_assert_true (lrg_dynamics_world_get_linear_velocity (physics, body, out->speed, NULL));
	g_assert_true (lrg_dynamics_world_get_angular_velocity (physics, body, out->spin, NULL));
}

static void
put_motion (TestCar      *car,
            const Motion *is)
{
	guint             body;
	LrgDynamicsWorld *physics = get_physics (car, &body);

	g_assert_true (lrg_dynamics_world_set_pose (physics, body, is->at, is->turn, NULL));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, body, is->speed, NULL));
	g_assert_true (lrg_dynamics_world_set_angular_velocity (physics, body, is->spin, NULL));
}

typedef struct
{
	gfloat hardest;             /* m/s2 */
	gfloat time;                /* s until a twentieth of the speed is left */
	gfloat back;                /* m/s */
} Crash;

static void
crash_into (TestCar *car,
            gfloat   speed,
            Crash   *out)
{
	guint i;

	memset (out, 0, sizeof *out);
	test_car_play (car, 60);
	push_off (car, speed);
	for (i = 0; i < 120; i++)
	{
		const gfloat before = get_speed (car);
		gfloat       now;

		test_car_play (car, 1);
		now = get_speed (car);
		out->hardest = MAX (out->hardest, (before - now) / TEST_CAR_STEP);
		if (before < 0.95f * speed && now > 0.05f * speed)
			out->time += TEST_CAR_STEP;
		out->back = MIN (out->back, now);
	}
}

/* Stiff it stops at once, and with a frame as people can bear it. */
static void
test_wall (void)
{
	const gfloat speed = 56.0f / 3.6f;
	guint        i;

	for (i = 0; i < 2; i++)
	{
		TestCar      car;
		Crash        crash;
		guint        body;
		gfloat       length, at[3];

		test_car_open (&car, NULL, i == 0 ? NULL : "crumple");
		(void) add_block (get_physics (&car, &body), LRG_DYNAMICS_BODY_STATIC, 1.0f, 6.0f, 0.0f, 0.5f, 4.0f);
		crash_into (&car, speed, &crash);
		length = get_length (&car);
		g_assert_true (lrg_dynamics_world_get_position (get_physics (&car, &body), body, at, NULL));
		g_test_message ("%s: %.0f g, %.0f ms, back at %.1f m/s, %.2f m long, at %.2f", i == 0 ? "stiff" : "with a frame", crash.hardest / 9.81f, crash.time * 1000.0f, -crash.back, length, at[0]);
		if (i == 0)
		{
			g_assert_cmpfloat (crash.hardest, >, 60.0f * 9.81f);
			g_assert_cmpfloat_with_epsilon (length, 3.8f, 0.001f);
		}
		else
		{
			g_assert_cmpfloat (crash.hardest, <, 45.0f * 9.81f);
			g_assert_cmpfloat (crash.hardest, >, 18.0f * 9.81f);
			g_assert_cmpfloat (crash.time, >, 0.03f);
			g_assert_cmpfloat (length, <, 3.8f - 0.35f);
			g_assert_cmpfloat (length, >, 3.8f - 0.75f);
			g_assert_cmpfloat (crash.back, >, -0.2f * speed);
			/* it stands before the wall, not in it */
			g_assert_cmpfloat (at[0], <, 5.5f - 1.0f);
		}
		test_car_close (&car);
	}
}

/* A touch does nothing; and a car that never hits anything is the same to the bit. */
static void
test_untouched (void)
{
	Motion            motions[2];
	TestCar           car;
	Crash             crash;
	guint             i, body;

	test_car_open (&car, NULL, "crumple");
	(void) add_block (get_physics (&car, &body), LRG_DYNAMICS_BODY_STATIC, 1.0f, 4.0f, 0.0f, 0.5f, 4.0f);
	crash_into (&car, 1.8f, &crash);
	g_assert_cmpfloat_with_epsilon (get_length (&car), 3.8f, 0.001f);
	test_car_close (&car);

	for (i = 0; i < 2; i++)
	{
		test_car_open (&car, NULL, i == 0 ? NULL : "crumple");
		g_object_set (car.is, "throttle", 0.8f, "steer", 0.2f, NULL);
		test_car_play (&car, 300);
		read_motion (&car, &motions[i]);
		test_car_close (&car);
	}
	g_assert_cmpmem (&motions[0], sizeof (Motion), &motions[1], sizeof (Motion));
}

/* With half of its front it turns, and is shorter on one side. */
static void
test_half (void)
{
	TestCar     car;
	guint       body, i;
	gfloat      spin[3], most = 0.0f;
	LrgCrumple *frame;

	test_car_open (&car, NULL, "crumple");
	(void) add_block (get_physics (&car, &body), LRG_DYNAMICS_BODY_STATIC, 1.0f, 5.0f, 2.1f, 0.5f, 2.0f);
	test_car_play (&car, 60);
	push_off (&car, 14.0f);
	for (i = 0; i < 30; i++)
	{
		test_car_play (&car, 1);
		g_assert_true (lrg_dynamics_world_get_angular_velocity (get_physics (&car, &body), body, spin, NULL));
		most = MIN (most, spin[1]);
	}
	spin[1] = most;
	g_assert_cmpfloat (spin[1], <, -1.0f);
	frame = lrg_motor_vehicle_component_get_crumple (car.is);
	g_assert_nonnull (frame);
	{
		const gdouble left[3] = { 1.85, 0.6, -0.75 }, right[3] = { 1.85, 0.6, 0.75 };
		gdouble       moved[2][3];

		lrg_crumple_follow (frame, left, moved[0]);
		lrg_crumple_follow (frame, right, moved[1]);
		g_test_message ("left %.2f, right %.2f, spin %.1f", moved[0][0], moved[1][0], spin[1]);
		g_assert_cmpfloat (moved[1][0], <, moved[0][0] - 0.1);
	}
	test_car_close (&car);
}

/* A block that is free goes along, and none of the momentum is lost. */
static void
test_block (void)
{
	TestCar           car;
	guint             body, block, i;
	gfloat            came;
	LrgDynamicsWorld *physics;
	gfloat            speed[3];

	test_car_open (&car, NULL, "crumple");
	physics = get_physics (&car, &body);
	block = add_block (physics, LRG_DYNAMICS_BODY_DYNAMIC, 1200.0f, 5.0f, 0.0f, 0.5f, 1.0f);
	/* the road takes nothing from it */
	g_assert_true (lrg_dynamics_world_set_body_material (physics, block, 0.0f, 0.0f, NULL));
	test_car_play (&car, 60);
	push_off (&car, 12.0f);
	for (i = 0; i < 40 && !lrg_motor_vehicle_component_is_crashing (car.is); i++)
		test_car_play (&car, 1);
	/* its wheels took some to turn */
	came = get_speed (&car);
	test_car_play (&car, 12);
	g_assert_true (lrg_dynamics_world_get_linear_velocity (physics, block, speed, NULL));
	g_test_message ("car %.2f, block %.2f m/s", get_speed (&car), speed[0]);
	g_assert_cmpfloat (speed[0], >, 5.0f);
	g_assert_cmpfloat_with_epsilon (speed[0] + get_speed (&car), came, 0.06f * came);
	test_car_close (&car);
}

/* Saved in the middle, and gone on in another world; and what is damaged is refused. */
static void
test_state (void)
{
	g_autoptr(GBytes) own = NULL;
	Motion            is;
	TestCar           car, other;
	guint             body, i;

	test_car_open (&car, NULL, "crumple");
	test_car_open (&other, NULL, "crumple");
	(void) add_block (get_physics (&car, &body), LRG_DYNAMICS_BODY_STATIC, 1.0f, 5.0f, 0.4f, 0.5f, 1.0f);
	(void) add_block (get_physics (&other, &body), LRG_DYNAMICS_BODY_STATIC, 1.0f, 5.0f, 0.4f, 0.5f, 1.0f);
	test_car_play (&car, 60);
	push_off (&car, 14.0f);
	for (i = 0; i < 60 && !lrg_motor_vehicle_component_is_crashing (car.is); i++)
		test_car_play (&car, 1);
	g_assert_cmpuint (i, <, 60);
	test_car_play (&car, 2);
	{
		g_autoptr(GError) error = NULL;

		read_motion (&car, &is);
		put_motion (&other, &is);
		own = test_car_save (&car);
		g_assert_true (test_car_load (&other, own, &error));
		g_assert_no_error (error);
	}
	g_assert_true (lrg_motor_vehicle_component_is_crashing (other.is));
	test_car_play (&car, 150);
	test_car_play (&other, 150);
	g_assert_false (lrg_motor_vehicle_component_is_crashing (car.is));
	g_assert_cmpfloat (get_length (&car), <, 3.7f);
	g_assert_cmpfloat_with_epsilon (get_length (&car), get_length (&other), 0.01f);
	/* back to before the crash: whole again */
	{
		g_autoptr(GError) error = NULL;
		TestCar           fresh;
		g_autoptr(GBytes) new_one = NULL;

		test_car_open (&fresh, NULL, "crumple");
		new_one = test_car_save (&fresh);
		g_assert_true (test_car_load (&car, new_one, &error));
		g_assert_no_error (error);
		test_car_play (&car, 1);
		g_assert_cmpfloat_with_epsilon (get_length (&car), 3.8f, 0.001f);
		test_car_close (&fresh);
	}
	test_car_close (&car);
	test_car_close (&other);
}

/* The next wall finds what is left of it. */
static void
test_again (void)
{
	TestCar           car;
	Crash             crash;
	guint             body;
	LrgDynamicsWorld *physics;
	Motion            start;
	gfloat            first, second;

	test_car_open (&car, NULL, "crumple");
	physics = get_physics (&car, &body);
	(void) add_block (physics, LRG_DYNAMICS_BODY_STATIC, 1.0f, 6.0f, 0.0f, 0.5f, 4.0f);
	read_motion (&car, &start);
	crash_into (&car, 9.0f, &crash);
	first = get_length (&car);
	put_motion (&car, &start);
	crash_into (&car, 14.0f, &crash);
	second = get_length (&car);
	g_test_message ("3.80, then %.2f, then %.2f m", first, second);
	g_assert_cmpfloat (first, <, 3.7f);
	g_assert_cmpfloat (second, <, first - 0.1f);
	/* switched off it is as it was made */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car.entity)), LRG_VEHICLE_SYSTEM_CRUMPLE, LRG_SUBSTANCE_SWITCH_OFF);
	test_car_play (&car, 2);
	g_assert_cmpfloat_with_epsilon (get_length (&car), 3.8f, 0.001f);
	g_assert_null (lrg_motor_vehicle_component_get_crumple (car.is));
	test_car_close (&car);
}

static void
test_file (void)
{
	static const gchar *const wrong[] = {
		"crumple: 3\n", "crumple: {nose: {depth: 1}}\n", "crumple: {front: 2}\n", "crumple: {front: {depth: 9}}\n", "crumple: {rear: {force: 1}}\n", "crumple: {side: {soft: 1}}\n"
	};
	TestCar car;
	Crash   crash;
	guint   i, body;
	gfloat  soft;

	test_car_open (&car, "crumple: {front: {depth: 1.2, force: 200000}}\n", "crumple");
	(void) add_block (get_physics (&car, &body), LRG_DYNAMICS_BODY_STATIC, 1.0f, 6.0f, 0.0f, 0.5f, 4.0f);
	crash_into (&car, 12.0f, &crash);
	soft = get_length (&car);
	test_car_close (&car);
	test_car_open (&car, NULL, "crumple");
	(void) add_block (get_physics (&car, &body), LRG_DYNAMICS_BODY_STATIC, 1.0f, 6.0f, 0.0f, 0.5f, 4.0f);
	crash_into (&car, 12.0f, &crash);
	g_test_message ("soft %.2f, usual %.2f m", soft, get_length (&car));
	g_assert_cmpfloat (soft, <, get_length (&car) - 0.1f);
	test_car_close (&car);
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autofree gchar *text = g_strconcat ("name: x\nmass: 1000\naxles: [{along: 1}, {along: -1}]\n", wrong[i], NULL);
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_motor_vehicle_def_new_from_data (text, -1, NULL, &error));
		g_assert_nonnull (error);
	}
}

int
main (int    argc,
      char **argv)
{
	g_autoptr(GError) error = NULL;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_assert_no_error (error);
	g_test_add_func ("/car-crumple/wall", test_wall);
	g_test_add_func ("/car-crumple/untouched", test_untouched);
	g_test_add_func ("/car-crumple/half", test_half);
	g_test_add_func ("/car-crumple/block", test_block);
	g_test_add_func ("/car-crumple/state", test_state);
	g_test_add_func ("/car-crumple/again", test_again);
	g_test_add_func ("/car-crumple/file", test_file);
	return g_test_run ();
}
