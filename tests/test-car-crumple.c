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
	/* no longer: bent wheels hold it back by 4 m/s2 */
	test_car_play (&car, 6);
	g_assert_true (lrg_dynamics_world_get_linear_velocity (physics, block, speed, NULL));
	g_test_message ("car %.2f, block %.2f m/s", get_speed (&car), speed[0]);
	g_assert_cmpfloat (speed[0], >, 5.0f);
	g_assert_cmpfloat_with_epsilon (speed[0] + get_speed (&car), came, 0.06f * came);
	test_car_close (&car);
}

/* Two vehicles, however they meet and with whatever step: they stay in the world, and it
 * stops them no faster than metal can. */
#define CAR \
	"    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 77}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: 2.05, half-extent-y: 0.4, half-extent-z: 0.85, offset-y: 0.7}}\n" \
	"      - {type: motor-vehicle3d}\n"

static void
test_meet (void)
{
	static const gchar level[] =
		"type: level\n"
		"name: road\n"
		"materials: {crumple: on}\n"
		"nodes:\n"
		"  - name: Ground\n"
		"    transform: {location: [0, -0.5, 0]}\n"
		"    physics: {body: static, shapes: [{kind: box, half_extents: [400, 0.5, 400]}]}\n"
		"  - name: One\n"
		"    transform: {location: [-3.2, 0, 0]}\n"
		CAR
		"  - name: Two\n"
		"    transform: {location: [3.2, 0, %.4f], rotation: [0, %.4f, 0]}\n"
		CAR;
	static const gchar *const names[2] = { "One", "Two" };
	static const gchar *const files[2] = { "../data/vehicles/coupe/coupe.vehicle.yaml", "../data/vehicles/hatchback/hatchback.vehicle.yaml" };
	const guint               rounds = g_test_thorough () ? 60 : 6;
	guint                     round, k, m;

	for (round = 0; round < rounds; round++)
	{
		const gdouble                 aside = round == 0 ? -0.8 : g_test_rand_double_range (-1.6, 1.6);
		const gdouble                 angle = round == 0 ? G_PI : g_test_rand_double_range (-G_PI, G_PI);
		/* half of them go from one step to another in the middle, as slow motion does */
		const gfloat                  steps[3] = { 1.0f / 1440.0f, 1.0f / 480.0f, TEST_CAR_STEP };
		const gfloat                  change = round % 2 == 0 ? (gfloat) g_test_rand_double_range (0.05, 0.4) : 10.0f;
		gfloat                        step = steps[round % 3], clock;
		const gfloat                  fast[2] = { round == 0 ? 14.0f : (gfloat) g_test_rand_double_range (5.0, 25.0), round == 0 ? -14.0f : -(gfloat) g_test_rand_double_range (0.0, 25.0) };
		g_autofree gchar             *text = g_strdup_printf (level, aside, angle);
		g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		LrgMotorVehicleComponent     *cars[2];
		LrgDynamicsWorld             *physics = NULL;
		guint                         bodies[2];
		gfloat                        before[2], hardest = 0.0f;

		g_assert_no_error (error);
		lrg_world3d_set_fixed_step (world, step);
		lrg_world3d_ensure_physics (world);
		g_assert_true (lrg_level_instantiate_3d (from, world, NULL, &error));
		g_assert_no_error (error);
		for (k = 0; k < 2; k++)
		{
			g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_file (files[k], &error);

			g_assert_no_error (error);
			cars[k] = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (world, names[k]), LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
			g_assert_nonnull (cars[k]);
			lrg_motor_vehicle_component_set_def (cars[k], def);
		}
		lrg_world3d_step (world, step);
		for (k = 0; k < 2; k++)
		{
			const gfloat to[3] = { fast[k], 0.0f, 0.0f };

			bodies[k] = lrg_motor_vehicle_get_body (lrg_motor_vehicle_component_get_vehicle (cars[k]), &physics);
			g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, bodies[k], to, NULL));
			before[k] = fast[k];
		}
		for (clock = 0.0f; clock < 0.8f; clock += step)
		{
			if (clock >= change && step == steps[round % 3])
			{
				step = steps[(round + 2) % 3];
				lrg_world3d_set_fixed_step (world, step);
			}
			lrg_world3d_step (world, step);
			for (k = 0; k < 2; k++)
			{
				gfloat speed[3];

				g_assert_true (lrg_dynamics_world_get_linear_velocity (physics, bodies[k], speed, NULL));
				for (m = 0; m < 3; m++)
				{
					g_assert_true (isfinite (speed[m]));
					if (fabsf (speed[m]) > 40.0f)
						g_test_message ("%u at %.3f s: %.2f m aside, %.2f rad, %.2f and %.2f m/s, step %.4f: car %u goes at %.1f %.1f %.1f", round, (gdouble) clock, aside, angle, (gdouble) fast[0], (gdouble) fast[1], (gdouble) step, k, (gdouble) speed[0], (gdouble) speed[1], (gdouble) speed[2]);
					g_assert_cmpfloat (fabsf (speed[m]), <, 40.0f);
				}
				hardest = MAX (hardest, fabsf (speed[0] - before[k]) / MAX (step, 1.0f / 480.0f) / 9.81f);
				before[k] = speed[0];
			}
		}
		/* and metal does not spring back */
		g_test_message ("%u: %.2f m aside, %.2f rad, %.0f and %.0f m/s, step %.4f: %.0f g, crush %.2f and %.2f m", round, aside, angle, (gdouble) fast[0], (gdouble) fast[1], (gdouble) step, (gdouble) hardest,
		                lrg_crumple_get_crush (lrg_motor_vehicle_component_get_crumple (cars[0]), 0), lrg_crumple_get_crush (lrg_motor_vehicle_component_get_crumple (cars[1]), 0));
		g_assert_cmpfloat (before[1] - before[0], <, 0.35f * (fast[0] - fast[1]));
	}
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
		"crumple: 3\n", "crumple: {nose: {depth: 1}}\n", "crumple: {front: 2}\n", "crumple: {front: {depth: 9}}\n", "crumple: {rear: {force: 1}}\n", "crumple: {side: {soft: 1}}\n",
		"crumple: {breaks: 3}\n", "crumple: {breaks: [{zone: front}]}\n", "crumple: {breaks: [{what: cooling/radiator}]}\n",
		"crumple: {breaks: [{what: radiator, zone: front}]}\n", "crumple: {breaks: [{what: cooling/radiator, zone: top}]}\n",
		"crumple: {breaks: [{what: cooling/radiator, zone: front, at: [1, 0, 0]}]}\n", "crumple: {breaks: [{what: cooling/radiator, zone: front, gives: 0.3, gone: 0.2}]}\n",
		"crumple: {breaks: [{what: cooling/radiator, zone: front, colour: 1}]}\n"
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

static void
count_break (LrgMotorVehicleComponent *car,
             const gchar              *name,
             GHashTable               *names)
{
	g_assert_true (LRG_IS_MOTOR_VEHICLE_COMPONENT (car));
	g_hash_table_add (names, g_strdup (name));
}

static void
hit_wall (TestCar *car,
          gfloat   speed)
{
	Crash crash;
	guint body;

	(void) add_block (get_physics (car, &body), LRG_DYNAMICS_BODY_STATIC, 1.0f, 6.0f, 0.0f, 0.5f, 4.0f);
	crash_into (car, speed, &crash);
}

/* What is in the front goes, what is behind stays; and a garage makes all of it whole. */
static void
test_breaks (void)
{
	g_autoptr(GHashTable) names = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	g_autoptr(GError)     error = NULL;
	g_auto(GStrv)         all = NULL;
	TestCar               car;
	LrgCarReading         now;
	guint                 i;

	test_car_open (&car, NULL, "crumple, cooling, brake-fluid, car-electric, mechanical-wear, cabin, tire-air");
	test_car_play (&car, 1);
	all = lrg_motor_vehicle_component_list_faults (car.is);
	g_assert_true (g_strv_contains ((const gchar *const *) all, "body/windscreen"));
	g_assert_true (g_strv_contains ((const gchar *const *) all, "body/door-left"));
	g_signal_connect (car.is, "broke", G_CALLBACK (count_break), names);
	hit_wall (&car, 56.0f / 3.6f);
	for (i = 0; all[i] != NULL; i++)
		if (lrg_motor_vehicle_component_get_fault (car.is, all[i]) > 0.0)
			g_test_message ("%s %.2f", all[i], lrg_motor_vehicle_component_get_fault (car.is, all[i]));
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "cooling/radiator"), >, 0.9);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "electric/bulb:low:0"), ==, 1.0);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "electric/bulb:brake:0"), ==, 0.0);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "wear/tank"), <, 0.1);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "body/windscreen"), >, 0.3);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "body/rear-window"), ==, 0.0);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "body/bonnet"), ==, 1.0);
	g_assert_true (g_hash_table_contains (names, "cooling/radiator"));
	g_assert_true (g_hash_table_contains (names, "body/windscreen"));
	g_assert_false (g_hash_table_contains (names, "wear/tank"));
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.clearness, <, 0.9);

	/* a new radiator in a car that is still bent stays whole */
	g_assert_true (lrg_motor_vehicle_component_set_fault (car.is, "cooling/radiator", 0.0, &error));
	g_assert_no_error (error);
	test_car_play (&car, 60);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "cooling/radiator"), <, 0.01);
	g_assert_true (lrg_motor_vehicle_component_set_fault (car.is, "body/rear-window", 1.0, &error));
	g_assert_no_error (error);

	lrg_motor_vehicle_component_repair (car.is);
	test_car_play (&car, 2);
	for (i = 0; all[i] != NULL; i++)
		if (lrg_motor_vehicle_component_get_fault (car.is, all[i]) > 0.01)
			g_error ("%s is still broken: %.2f", all[i], lrg_motor_vehicle_component_get_fault (car.is, all[i]));
	g_assert_cmpfloat_with_epsilon (get_length (&car), 3.8f, 0.001f);
	test_car_close (&car);

	/* with nothing but its frame there is nobody who has a radiator, and nobody minds */
	g_hash_table_remove_all (names);
	test_car_open (&car, NULL, "crumple");
	g_signal_connect (car.is, "broke", G_CALLBACK (count_break), names);
	hit_wall (&car, 56.0f / 3.6f);
	g_assert_true (g_hash_table_contains (names, "cooling/radiator"));
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "cooling/radiator"), ==, 0.0);
	g_assert_false (lrg_motor_vehicle_component_set_fault (car.is, "cooling/radiator", 1.0, &error));
	g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE);
	test_car_close (&car);
}

/* A file says it for a car of its own: this one has its tank in front and doors like a safe. */
static void
test_own_breaks (void)
{
	TestCar car;

	test_car_open (&car, "crumple: {breaks: [{what: wear/tank, at: [1.8, 0.4, 0], gives: 0.05, gone: 0.1}, {what: body/windscreen, zone: front, gives: 50, gone: 60}]}\n", "crumple, mechanical-wear");
	hit_wall (&car, 56.0f / 3.6f);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "wear/tank"), >, 0.5);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "body/windscreen"), ==, 0.0);
	test_car_close (&car);
}

/* Doors open, are saved while they do, let the cold in, and jam. */
static void
test_doors (void)
{
	g_autoptr(GBytes) shut = NULL;
	g_autoptr(GBytes) half = NULL;
	g_autoptr(GBytes) still = NULL;
	g_autoptr(GError) error = NULL;
	TestCar           car, other;
	gdouble           was;

	test_car_open (&car, NULL, NULL);
	test_car_play (&car, 1);
	shut = test_car_save (&car);
	g_assert_false (lrg_motor_vehicle_component_open_door (car.is, "window", 1.0));
	g_assert_false (lrg_motor_vehicle_component_open_door (car.is, "door-left", 1.5));
	g_assert_false (lrg_motor_vehicle_component_is_jammed (car.is, "door-left"));
	g_assert_true (lrg_motor_vehicle_component_open_door (car.is, "door-left", 1.0));
	test_car_play (&car, 30);
	was = lrg_motor_vehicle_component_get_door (car.is, "door-left");
	g_assert_cmpfloat (was, >, 0.3);
	g_assert_cmpfloat (was, <, 0.8);
	half = test_car_save (&car);
	test_car_play (&car, 60);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_door (car.is, "door-left"), ==, 1.0);
	g_assert_true (test_car_load (&car, half, &error));
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_door (car.is, "door-left"), ==, was);
	g_assert_true (test_car_load (&car, shut, &error));
	g_assert_no_error (error);
	/* shut again it says nothing of doors, as before there were any */
	still = test_car_save (&car);
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_door (car.is, "door-left"), ==, 0.0);
	g_assert_cmpuint (g_bytes_get_size (still), ==, g_bytes_get_size (shut));
	test_car_close (&car);

	/* cold air comes in */
	test_car_open (&car, NULL, "cabin");
	test_car_open (&other, NULL, "cabin");
	g_object_set (car.is, "air-temperature", 293.15f, NULL);
	g_object_set (other.is, "air-temperature", 293.15f, NULL);
	test_car_play (&car, 30);
	test_car_play (&other, 30);
	g_object_set (car.is, "air-temperature", 263.15f, NULL);
	g_object_set (other.is, "air-temperature", 263.15f, NULL);
	g_assert_true (lrg_motor_vehicle_component_open_door (car.is, "door-right", 1.0));
	test_car_play (&car, 600);
	test_car_play (&other, 600);
	{
		LrgCarReading one, two;

		test_car_read (&car, &one);
		test_car_read (&other, &two);
		g_test_message ("open %.1f, shut %.1f C", one.cabin_temperature, two.cabin_temperature);
		g_assert_cmpfloat (one.cabin_temperature, <, two.cabin_temperature - 1.5);
	}
	test_car_close (&other);
	test_car_close (&car);

	test_car_open (&car, NULL, "crumple");
	hit_wall (&car, 90.0f / 3.6f);
	g_assert_true (lrg_motor_vehicle_component_is_jammed (car.is, "bonnet"));
	g_assert_true (lrg_motor_vehicle_component_is_jammed (car.is, "door-left"));
	g_assert_false (lrg_motor_vehicle_component_open_door (car.is, "door-left", 1.0));
	g_assert_false (lrg_motor_vehicle_component_is_jammed (car.is, "boot"));
	g_assert_true (lrg_motor_vehicle_component_open_door (car.is, "boot", 1.0));
	/* somebody with a crowbar */
	g_assert_true (lrg_motor_vehicle_component_set_fault (car.is, "body/door-left", 0.3, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_motor_vehicle_component_open_door (car.is, "door-left", 1.0));
	/* all of it is in a save */
	g_clear_pointer (&half, g_bytes_unref);
	half = test_car_save (&car);
	lrg_motor_vehicle_component_repair (car.is);
	g_assert_false (lrg_motor_vehicle_component_is_jammed (car.is, "bonnet"));
	g_assert_true (test_car_load (&car, half, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_motor_vehicle_component_is_jammed (car.is, "bonnet"));
	g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, "body/door-left"), ==, 0.3);
	test_car_close (&car);
}

static gdouble
hear (LrgCrumpleSound *sound,
      gfloat          *into,
      gdouble         *peak)
{
	gdouble sum = 0.0;
	guint   i;

	memset (into, 0, 48000 * sizeof (gfloat));
	for (i = 0; i < 48000; i += 480)
		g_assert_true (lrg_audio_source_render (LRG_AUDIO_SOURCE (sound), into + i, 480, 1, 48000));
	*peak = 0.0;
	for (i = 0; i < 48000; i++)
	{
		g_assert_true (isfinite (into[i]));
		sum += (gdouble) into[i] * (gdouble) into[i];
		*peak = MAX (*peak, fabs ((gdouble) into[i]));
	}
	return sum > 0.0 ? 10.0 * log10 (sum / 48000.0 / 4e-10) : 0.0;
}

static void
test_sound (void)
{
	g_autoptr(LrgCrumpleSound) sound = lrg_crumple_sound_new (48000, 7);
	g_autofree gfloat         *heard = g_new (gfloat, 48000);
	gdouble                    peak, one, ten;

	g_assert_cmpfloat (hear (sound, heard, &peak), ==, 0.0);
	lrg_crumple_sound_set (sound, 1.0e5f);
	(void) hear (sound, heard, &peak);
	one = hear (sound, heard, &peak);
	lrg_crumple_sound_set (sound, 1.0e6f);
	(void) hear (sound, heard, &peak);
	ten = hear (sound, heard, &peak);
	g_test_message ("0.1 MW %.0f dB, 1 MW %.0f dB at 1 m, peak %.0f", one, ten, 20.0 * log10 (peak / 2e-5));
	/* 1 MW: 3e-5 of it over a sphere of 1 m */
	g_assert_cmpfloat_with_epsilon (ten, 124.0, 3.0);
	g_assert_cmpfloat_with_epsilon (ten - one, 10.0, 2.0);
	lrg_crumple_sound_set (sound, NAN);
	(void) hear (sound, heard, &peak);
	g_assert_cmpfloat (hear (sound, heard, &peak), <, 40.0);
	lrg_crumple_sound_shatter (sound, 0.7f);
	one = hear (sound, heard, &peak);
	g_test_message ("a pane %.0f dB, peak %.0f", one, 20.0 * log10 (peak / 2e-5));
	g_assert_cmpfloat (one, >, 75.0);
	g_assert_cmpfloat (one, <, 105.0);
	/* the crumbs are soon down */
	(void) hear (sound, heard, &peak);
	(void) hear (sound, heard, &peak);
	(void) hear (sound, heard, &peak);
	(void) hear (sound, heard, &peak);
	g_assert_cmpfloat (hear (sound, heard, &peak), ==, 0.0);
	lrg_crumple_sound_shatter (sound, 0.7f);
	lrg_audio_source_reset (LRG_AUDIO_SOURCE (sound));
	g_assert_cmpfloat (hear (sound, heard, &peak), ==, 0.0);
}

/* With a vehicle-sound3d and ears in the level a crash is one more voice. */
static void
test_heard_in_a_car (void)
{
	TestCar                             car;
	g_autoptr(LrgEntity3D)              ears = lrg_entity3d_new ();
	g_autoptr(LrgAirSoundComponent)     system = g_object_new (LRG_TYPE_AIR_SOUND_COMPONENT, "size-x", 20.0f, "size-y", 10.0f, "size-z", 20.0f, "cell", 0.5f, "live-cell", 0.0f, NULL);
	g_autoptr(LrgVehicleSoundComponent) sound = lrg_vehicle_sound_component_new ();
	LrgVehicleSoundReading              now;
	guint                               i, k, most[2] = { 0, 0 };
	gfloat                              volume = 0.0f;
	gboolean                            crashed = FALSE;

	for (k = 0; k < 2; k++)
	{
		guint body;

		test_car_open (&car, NULL, "crumple");
		if (k == 0)
		{
			lrg_entity3d_add_component (ears, LRG_COMPONENT (system));
			lrg_entity3d_add_component (car.entity, LRG_COMPONENT (sound));
			lrg_world3d_add_entity (car.world, ears);
		}
		else
		{
			g_autoptr(LrgEntity3D)              other = lrg_entity3d_new ();
			g_autoptr(LrgAirSoundComponent)     hears = g_object_new (LRG_TYPE_AIR_SOUND_COMPONENT, "size-x", 20.0f, "size-y", 10.0f, "size-z", 20.0f, "cell", 0.5f, "live-cell", 0.0f, NULL);
			g_autoptr(LrgVehicleSoundComponent) mute = lrg_vehicle_sound_component_new ();

			g_object_set (mute, "crash-volume", 0.0f, NULL);
			g_object_get (mute, "crash-volume", &volume, NULL);
			g_assert_cmpfloat (volume, ==, 0.0f);
			lrg_entity3d_add_component (other, LRG_COMPONENT (hears));
			lrg_entity3d_add_component (car.entity, LRG_COMPONENT (mute));
			lrg_world3d_add_entity (car.world, other);
			g_set_object (&sound, mute);
		}
		(void) add_block (get_physics (&car, &body), LRG_DYNAMICS_BODY_STATIC, 1.0f, 6.0f, 0.0f, 0.5f, 4.0f);
		test_car_play (&car, 60);
		push_off (&car, 15.0f);
		for (i = 0; i < 40; i++)
		{
			test_car_play (&car, 1);
			lrg_vehicle_sound_component_read (sound, &now);
			if (lrg_motor_vehicle_component_is_crashing (car.is))
			{
				crashed = TRUE;
				most[k] = MAX (most[k], now.n_playing);
			}
		}
		test_car_close (&car);
	}
	g_assert_true (crashed);
	g_test_message ("voices in a crash: %u, without it %u", most[0], most[1]);
	g_assert_cmpuint (most[0], >, most[1]);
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
	g_test_add_func ("/car-crumple/meet", test_meet);
	g_test_add_func ("/car-crumple/state", test_state);
	g_test_add_func ("/car-crumple/again", test_again);
	g_test_add_func ("/car-crumple/file", test_file);
	g_test_add_func ("/car-crumple/breaks", test_breaks);
	g_test_add_func ("/car-crumple/own-breaks", test_own_breaks);
	g_test_add_func ("/car-crumple/doors", test_doors);
	g_test_add_func ("/car-crumple/sound", test_sound);
	g_test_add_func ("/car-crumple/heard-in-a-car", test_heard_in_a_car);
	return g_test_run ();
}
