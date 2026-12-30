/* test-motor-vehicle.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMotorVehicle: loads, brakes, bends, torque and the sharing of it, by hand; and that
 * a vehicle that was saved goes on as if it had not been.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define G 9.80665
#define STEP (1.0f / 60.0f)

typedef struct
{
	LrgDynamicsWorld *world;
	LrgMotorVehicle  *car;
	guint             ground;
	guint             body;
	gdouble           mass, ahead, high;
} Rig;

/* a body with its balance point @ahead and @high, over a plane that is ground */
static void
start_rig (Rig                       *rig,
           const LrgMotorVehicleSpec *spec,
           gdouble                    mass,
           gdouble                    ahead,
           gdouble                    high,
           const gfloat              *normal)
{
	const gfloat               gravity[3] = { 0.0f, (gfloat) -G, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat               at[3] = { 0.0f, 0.0f, 0.0f }, centre[3] = { (gfloat) ahead, (gfloat) high, 0.0f };
	const gdouble              length = spec->axles[0].along - spec->axles[spec->n_axles - 1].along + 1.2;
	gfloat                     turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat                     corners[24], inertia[9] = { 0.0f };
	g_autoptr(LrgPhysicsShape) shape = NULL;
	g_autoptr(GError)          error = NULL;
	guint                      i;

	memset (rig, 0, sizeof *rig);
	rig->mass = mass;
	rig->ahead = ahead;
	rig->high = high;
	rig->world = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_set_gravity (rig->world, gravity, NULL));
	g_assert_true (lrg_dynamics_world_add_plane (rig->world, normal != NULL ? normal : up, 0.0f, &rig->ground, NULL));
	for (i = 0; i < 8; i++)
	{
		corners[3 * i] = (gfloat) ((i & 1) != 0 ? 0.5 * length : -0.5 * length);
		corners[3 * i + 1] = (i & 2) != 0 ? 1.4f : 0.35f;
		corners[3 * i + 2] = (i & 4) != 0 ? 0.8f : -0.8f;
	}
	shape = lrg_physics_shape_new_convex_hull (corners, 24, 0, &error);
	g_assert_no_error (error);
	/* on a slope along X the body begins along it */
	if (normal != NULL)
	{
		const gdouble tilt = atan2 (-normal[0], normal[1]);

		turn[2] = (gfloat) sin (0.5 * tilt);
		turn[3] = (gfloat) cos (0.5 * tilt);
	}
	g_assert_true (lrg_dynamics_world_add_body (rig->world, shape, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) mass, at, turn, &rig->body, &error));
	g_assert_no_error (error);
	inertia[0] = (gfloat) (0.35 * mass);
	inertia[4] = inertia[8] = (gfloat) (mass * length * length / 12.0);
	g_assert_true (lrg_dynamics_world_set_mass_properties (rig->world, rig->body, (gfloat) mass, centre, inertia, &error));
	rig->car = lrg_motor_vehicle_new (spec, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_motor_vehicle_attach (rig->car, rig->world, rig->body, &error));
	g_assert_no_error (error);
}

static void
end_rig (Rig *rig)
{
	g_clear_object (&rig->car);
	g_clear_object (&rig->world);
}

static void
go (Rig    *rig,
    gdouble seconds)
{
	guint i, n = (guint) (seconds * 60.0 + 0.5);

	for (i = 0; i < n; i++)
		g_assert_true (lrg_dynamics_world_step (rig->world, STEP, NULL, NULL));
}

static void
hold (Rig    *rig,
      gdouble throttle,
      gdouble brake,
      gdouble steer,
      gdouble hand_brake)
{
	LrgMotorControls controls;

	memset (&controls, 0, sizeof controls);
	controls.ignition = TRUE;
	controls.throttle = throttle;
	controls.brake = brake;
	controls.steer = steer;
	controls.hand_brake = hand_brake;
	lrg_motor_vehicle_set_controls (rig->car, &controls);
}

static LrgMotorWheel
wheel (Rig  *rig,
       guint axle,
       guint side)
{
	LrgMotorWheel it;

	g_assert_true (lrg_motor_vehicle_get_wheel (rig->car, axle, side, &it));
	return it;
}

static LrgMotorReading
look (Rig *rig)
{
	LrgMotorReading it;

	lrg_motor_vehicle_read (rig->car, &it);
	return it;
}

/* how far it nods (back is positive) and leans (to the right is positive) */
static void
find_tilt (Rig     *rig,
           gdouble *nods,
           gdouble *leans)
{
	gfloat turn[4];

	g_assert_true (lrg_dynamics_world_get_orientation (rig->world, rig->body, turn, NULL));
	*nods = asin (2.0 * (turn[0] * turn[1] + turn[2] * turn[3]));
	*leans = asin (2.0 * (turn[3] * turn[0] - turn[1] * turn[2]));
}

static void
push_off (Rig    *rig,
          gdouble speed)
{
	const gfloat v[3] = { (gfloat) speed, 0.0f, 0.0f };

	g_assert_true (lrg_dynamics_world_set_linear_velocity (rig->world, rig->body, v, NULL));
	/* its wheels too: they would take speed out of it */
	lrg_motor_vehicle_settle (rig->car);
}

/* the car of spec_init() with an automatic gearbox */
static void
make_car (LrgMotorVehicleSpec *spec)
{
	lrg_motor_vehicle_spec_init (spec);
	lrg_gearbox_spec_init (&spec->gearbox, LRG_GEARBOX_KIND_AUTOMATIC);
	lrg_gearbox_spec_fit (&spec->gearbox, &spec->engine);
}

static void
drive_off (Rig *rig)
{
	g_assert_true (lrg_motor_vehicle_start (rig->car));
	lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (rig->car), LRG_GEARBOX_MODE_DRIVE);
}

/* a truck of 26 t with three axles, the last two on a walking beam and twin tires */
static void
make_truck (LrgMotorVehicleSpec *spec,
            gboolean             all)
{
	guint i;

	lrg_motor_vehicle_spec_init (spec);
	spec->n_axles = 3;
	for (i = 0; i < 3; i++)
	{
		LrgMotorAxleSpec *axle = &spec->axles[i];

		memset (axle, 0, sizeof *axle);
		axle->along = i == 0 ? 2.8 : i == 1 ? -1.1 : -2.5;
		g_assert_true (lrg_suspension_spec_init (&axle->suspension, LRG_SUSPENSION_KIND_SOLID, 35000.0, 1.7));
		axle->suspension.spring = LRG_SUSPENSION_SPRING_LEAF;
		axle->suspension.friction = 1500.0;
		axle->suspension.track = 2.0;
		axle->suspension.wheel_mass = i == 0 ? 350.0 : 550.0;
		g_assert_true (lrg_tire_spec_parse ("315/80R22.5", &axle->tire, NULL));
		axle->twin = i == 0 ? 0.0 : 0.35;
		axle->steer = i == 0 ? 0.7 : 0.0;
		axle->brake = 18000.0;
		axle->hand_brake = i == 0 ? 0.0 : 15000.0;
		axle->driven = all || i > 0;
		axle->ratio = 4.5;
		axle->roll_centre = 0.6;
	}
	spec->axles[1].paired = TRUE;
	g_assert_true (lrg_combustion_spec_from_peaks (&spec->engine, LRG_COMBUSTION_KIND_DIESEL, 12.8, 2500.0, 1300.0, 350000.0, 1800.0, NULL));
	lrg_gearbox_spec_init (&spec->gearbox, LRG_GEARBOX_KIND_AUTOMATIC);
	lrg_gearbox_spec_fit (&spec->gearbox, &spec->engine);
	spec->transverse = FALSE;
	spec->centre.kind = LRG_MOTOR_SPLIT_LOCKED;
	spec->low_ratio = 1.7;
	spec->drag_area = 6.0;
	spec->tank = 400.0;
	g_assert_true (lrg_motor_vehicle_spec_fit (spec, 26000.0, -0.6, 1.7, NULL));
}

/* ------------------------------------------------------------------------- */

static void
test_values (void)
{
	LrgMotorVehicleSpec        good, bad, was;
	g_autoptr(LrgMotorVehicle) car = NULL;
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(GError)          error = NULL;
	GEnumClass                *names;
	LrgDynamicsWorld          *there;
	LrgMotorWheel              one;

	lrg_motor_vehicle_spec_init (&good);
	g_assert_true (lrg_motor_vehicle_spec_check (&good, &error));
	g_assert_no_error (error);

#define REFUSED(change) G_STMT_START { \
		bad = good; change; \
		g_assert_null (lrg_motor_vehicle_new (&bad, &error)); \
		g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE); \
		g_clear_error (&error); } G_STMT_END
	REFUSED (bad.n_axles = 0);
	REFUSED (bad.n_axles = LRG_MOTOR_VEHICLE_AXLES + 1);
	REFUSED (bad.centre.kind = (LrgMotorSplit) 9);
	REFUSED (bad.low_ratio = 0.5);
	REFUSED (bad.shaft_inertia = -1.0);
	REFUSED (bad.steer_time = NAN);
	REFUSED (bad.ackermann = 2.0);
	REFUSED (bad.drag_area = -1.0);
	REFUSED (bad.lift_front = INFINITY);
	REFUSED (bad.lift_rear = NAN);
	REFUSED (bad.tank = -1.0);
	REFUSED (bad.axles[0].along = -3.0);
	REFUSED (bad.axles[0].along = NAN);
	REFUSED (bad.axles[1].height = -1.0);
	REFUSED (bad.axles[1].pressure = -1.0);
	REFUSED (bad.axles[1].twin = 3.0);
	REFUSED (bad.axles[1].wheel_inertia = -1.0);
	REFUSED (bad.axles[0].steer = 2.0);
	REFUSED (bad.axles[0].brake = -1.0);
	REFUSED (bad.axles[0].hand_brake = -1.0);
	REFUSED (bad.axles[0].ratio = 0.0);
	REFUSED (bad.axles[0].sharing.kind = LRG_MOTOR_SPLIT_COUPLING);
	REFUSED (bad.axles[0].roll_centre = 9.0);
#undef REFUSED
	/* its parts say what is wrong with them */
	bad = good;
	bad.axles[1].suspension.rate = 0.0;
	g_assert_false (lrg_motor_vehicle_spec_check (&bad, &error));
	g_assert_error (error, LRG_SUSPENSION_ERROR, LRG_SUSPENSION_ERROR_VALUE);
	g_assert_nonnull (strstr (error->message, "Axle 1"));
	g_clear_error (&error);

	bad = was = good;
	g_assert_false (lrg_motor_vehicle_spec_fit (&bad, 1300.0, 1.5, 1.3, &error));
	g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_BALANCE);
	g_clear_error (&error);
	g_assert_false (lrg_motor_vehicle_spec_fit (&bad, NAN, 0.0, 1.3, &error));
	g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE);
	g_clear_error (&error);
	g_assert_cmpmem (&bad, sizeof bad, &was, sizeof was);

	car = lrg_motor_vehicle_new (&good, NULL);
	g_assert_false (lrg_motor_vehicle_attach (car, world, 77, &error));
	g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_BODY);
	g_assert_cmpuint (lrg_motor_vehicle_get_body (car, &there), ==, G_MAXUINT);
	g_assert_null (there);
	lrg_motor_vehicle_get_spec (car, &bad);
	g_assert_cmpfloat (bad.axles[0].height, >, 0.28);
	g_assert_false (lrg_motor_vehicle_get_wheel (car, 2, 0, &one));
	g_assert_false (lrg_motor_vehicle_get_wheel (car, 0, 2, &one));
	g_assert_null (lrg_motor_vehicle_get_tire (car, 5, 0));
	g_assert_null (lrg_motor_vehicle_get_suspension (car, 5));
	g_assert_nonnull (lrg_motor_vehicle_get_tire (car, 1, 1));
	g_assert_nonnull (lrg_motor_vehicle_get_suspension (car, 1));
	g_assert_nonnull (lrg_motor_vehicle_get_engine (car));
	g_assert_nonnull (lrg_motor_vehicle_get_train (car));
	g_assert_false (lrg_motor_vehicle_set_locked (car, 0, TRUE));
	g_assert_false (lrg_motor_vehicle_set_locked (car, LRG_MOTOR_VEHICLE_CENTRE, TRUE));
	g_assert_false (lrg_motor_vehicle_get_locked (car, 0));
	g_assert_false (lrg_motor_vehicle_set_low (car, TRUE));
	g_assert_false (lrg_motor_vehicle_get_low (car));
	names = g_type_class_ref (LRG_TYPE_MOTOR_SPLIT);
	g_assert_cmpstr (g_enum_get_value (names, LRG_MOTOR_SPLIT_COUPLING)->value_nick, ==, "coupling");
	g_type_class_unref (names);
}

/* It stands where it was put, and each wheel bears its share. */
static void
test_stands (void)
{
	LrgMotorVehicleSpec spec;
	guint               truck, i, k;

	for (truck = 0; truck < 2; truck++)
	{
		gdouble  sum = 0.0, moment = 0.0;
		gfloat   place[3];
		gboolean sleeps = FALSE;
		Rig      rig;

		if (truck != 0)
			make_truck (&spec, FALSE);
		else
			lrg_motor_vehicle_spec_init (&spec);
		start_rig (&rig, &spec, truck != 0 ? 26000.0 : 1300.0, truck != 0 ? -0.6 : 0.26, truck != 0 ? 1.4 : 0.55, NULL);
		go (&rig, 6.0);
		for (i = 0; i < spec.n_axles; i++)
			for (k = 0; k < 2; k++)
			{
				const LrgMotorWheel it = wheel (&rig, i, k);

				g_assert_true (it.on_ground);
				g_assert_cmpuint (it.ground_body, ==, rig.ground);
				g_assert_cmpfloat (fabs (it.height), <, 0.004);
				g_assert_cmpfloat_with_epsilon (it.normal[1], 1.0f, 1e-4);
				g_assert_cmpfloat_with_epsilon (it.contact[1], 0.0f, 2e-3);
				sum += it.load;
				moment += it.load * spec.axles[i].along;
			}
		g_assert_cmpfloat_with_epsilon (sum, rig.mass * G, rig.mass * G * 0.002);
		g_assert_cmpfloat_with_epsilon (moment / sum, rig.ahead, 0.01);
		g_assert_true (lrg_dynamics_world_get_position (rig.world, rig.body, place, NULL));
		g_assert_cmpfloat (fabs (place[1]), <, 0.003);
		g_assert_cmpfloat (fabs (place[0]), <, 0.002);
		/* nobody in it: it sleeps, until somebody touches a pedal */
		g_assert_true (lrg_dynamics_world_get_sleeping (rig.world, rig.body, &sleeps, NULL));
		g_assert_true (sleeps);
		hold (&rig, 0.0, 1.0, 0.0, 0.0);
		g_assert_true (lrg_dynamics_world_get_sleeping (rig.world, rig.body, &sleeps, NULL));
		g_assert_false (sleeps);
		end_rig (&rig);
	}
}

/* On a slope of 20 % the hand brake holds, and without it the car rolls off. */
static void
test_slope (void)
{
	const gdouble       tilt = atan (0.2);
	const gfloat        normal[3] = { (gfloat) -sin (tilt), (gfloat) cos (tilt), 0.0f };
	LrgMotorVehicleSpec spec;
	gfloat              a[3], b[3];
	Rig                 rig;

	lrg_motor_vehicle_spec_init (&spec);
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, normal);
	hold (&rig, 0.0, 0.0, 0.0, 1.0);
	go (&rig, 3.0);
	g_assert_true (lrg_dynamics_world_get_position (rig.world, rig.body, a, NULL));
	(void) lrg_dynamics_world_set_allow_sleep (rig.world, rig.body, FALSE, NULL);
	go (&rig, 20.0);
	g_assert_true (lrg_dynamics_world_get_position (rig.world, rig.body, b, NULL));
	g_assert_cmpfloat (hypot (a[0] - b[0], a[1] - b[1]), <, 0.002);
	hold (&rig, 0.0, 0.0, 0.0, 0.0);
	go (&rig, 3.0);
	/* g by the sine, less what rolls and turns: 1.2 % and 4 % */
	g_assert_cmpfloat (look (&rig).speed, <, -3.0 * G * sin (tilt) * 0.85);
	g_assert_cmpfloat (look (&rig).speed, >, -3.0 * G * sin (tilt));
	end_rig (&rig);
}

/* The brakes take the car down as their torque says, and no faster than its tires can. */
static void
test_brakes (void)
{
	LrgMotorVehicleSpec spec;
	guint               hard;

	for (hard = 0; hard < 2; hard++)
	{
		LrgMotorReading before, after;
		LrgTireSpec     tire;
		gdouble         slows, asked;
		Rig             rig;

		lrg_motor_vehicle_spec_init (&spec);
		spec.drag_area = 0.0;
		spec.axles[0].driven = FALSE;
		start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
		go (&rig, 1.0);
		push_off (&rig, 27.8);
		go (&rig, 0.5);
		hold (&rig, 0.0, hard != 0 ? 1.0 : 0.3, 0.0, 0.0);
		go (&rig, 0.5);
		before = look (&rig);
		go (&rig, 1.0);
		after = look (&rig);
		slows = before.speed - after.speed;
		if (hard == 0)
		{
			/* pedal by torque over radius, and 1.1 % that rolling takes; the wheels turn with it */
			asked = 0.3 * 2.0 * (2200.0 + 1000.0) / lrg_tire_get_radius (lrg_motor_vehicle_get_tire (rig.car, 0, 0));
			g_assert_cmpfloat_with_epsilon (slows, asked / 1300.0 / 1.03 + 0.011 * G, 0.12);
			g_assert_cmpfloat (wheel (&rig, 0, 0).slip, >, -0.05);
		}
		else
		{
			lrg_tire_get_spec (lrg_motor_vehicle_get_tire (rig.car, 0, 0), &tire);
			g_assert_cmpfloat (slows, <, tire.friction * 1.1 * G);
			g_assert_cmpfloat (slows, >, 0.6 * G);
			g_assert_cmpfloat (wheel (&rig, 0, 0).slip, <, -0.9);
		}
		/* the nose goes down and the weight with it: M a h / wheelbase */
		{
			const gdouble more = wheel (&rig, 0, 0).load + wheel (&rig, 0, 1).load - 1300.0 * G * (1.3 + 0.26) / 2.6;

			gdouble sum = 0.0, nods, leans, by_hand;
			guint   i;

			for (i = 0; i < 4; i++)
				sum += wheel (&rig, i / 2, i % 2).load;
			g_assert_cmpfloat_with_epsilon (sum, 1300.0 * G, 100.0);
			/* and a nose that is down moves its weight ahead */
			find_tilt (&rig, &nods, &leans);
			by_hand = (1300.0 * slows - nods * 1300.0 * G) * 0.55 / 2.6;
			g_assert_cmpfloat_with_epsilon (more, by_hand, by_hand * 0.04);
		}
		go (&rig, 5.0);
		g_assert_cmpfloat (fabs (look (&rig).speed), <, 0.01);
		end_rig (&rig);
	}
}

/* Slowly round a bend it goes where its wheels point, and bends lean it outward. */
static void
test_bend (void)
{
	LrgMotorVehicleSpec spec;
	gfloat              spin[3];
	gdouble             radius, load;
	guint               i;
	Rig                 rig;

	make_car (&spec);
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
	drive_off (&rig);
	hold (&rig, 0.0, 0.0, 0.5, 0.0);
	go (&rig, 6.0);
	g_assert_true (lrg_dynamics_world_get_angular_velocity (rig.world, rig.body, spin, NULL));
	radius = look (&rig).speed / fabs (spin[1]);
	/* to the right is about -Y; the wheelbase over the tangent */
	g_assert_cmpfloat (spin[1], <, 0.0f);
	g_assert_cmpfloat_with_epsilon (radius, 2.6 / tan (0.5 * 0.61), 0.35);
	/* the inner wheel turns further */
	g_assert_cmpfloat (wheel (&rig, 0, 1).steer, >, wheel (&rig, 0, 0).steer + 0.01);
	g_assert_cmpfloat (fabs (look (&rig).steer_torque), >, 0.0);
	hold (&rig, 0.45, 0.0, 0.25, 0.0);
	go (&rig, 6.0);
	load = 0.0;
	for (i = 0; i < 2; i++)
		load += wheel (&rig, i, 0).load - wheel (&rig, i, 1).load;
	/* M a h over the track, and as much as its weight moves outward when it leans */
	g_assert_cmpfloat (look (&rig).aside, >, 3.0);
	{
		gdouble nods, leans, by_hand;

		find_tilt (&rig, &nods, &leans);
		g_assert_cmpfloat (leans, <, -0.02);
		by_hand = 1300.0 * 0.55 * (look (&rig).aside - leans * G);
		g_assert_cmpfloat_with_epsilon (load * 0.75, by_hand, by_hand * 0.04);
	}
	end_rig (&rig);
}

/* What lifts a nose is what drives the back: loads by hand, and the wheelie where they
 * come to nothing. */
static void
test_wheelie (void)
{
	guint strong;

	for (strong = 0; strong < 2; strong++)
	{
		LrgMotorVehicleSpec spec;
		gdouble             highest = 0.0;
		guint               i, checked = 0;
		Rig                 rig;

		make_car (&spec);
		spec.transverse = FALSE;
		spec.axles[0].driven = FALSE;
		spec.axles[1].driven = TRUE;
		spec.axles[1].sharing.kind = LRG_MOTOR_SPLIT_LOCKED;
		spec.drag_area = spec.lift_front = spec.lift_rear = 0.0;
		if (strong != 0)
		{
			/* a slick on a strip that is prepared, and four times the engine */
			spec.axles[1].tire.friction = 2.6;
			g_assert_true (lrg_combustion_spec_from_peaks (&spec.engine, LRG_COMBUSTION_KIND_PETROL, 8.2, 1100.0, 5000.0, 700000.0, 7000.0, NULL));
			lrg_gearbox_spec_fit (&spec.gearbox, &spec.engine);
		}
		g_assert_true (lrg_motor_vehicle_spec_fit (&spec, 1300.0, -0.2, 1.5, NULL));
		start_rig (&rig, &spec, 1300.0, -0.2, 0.6, NULL);
		go (&rig, 1.0);
		drive_off (&rig);
		hold (&rig, 1.0, 0.0, 0.0, 0.0);
		for (i = 0; i < 120; i++)
		{
			LrgMotorReading is;
			gdouble         front, rear, lifts, nods, leans;

			go (&rig, 1.0 / 60.0);
			is = look (&rig);
			front = wheel (&rig, 0, 0).load + wheel (&rig, 0, 1).load;
			rear = wheel (&rig, 1, 0).force[0] + wheel (&rig, 1, 1).force[0];
			highest = MAX (highest, (gdouble) wheel (&rig, 0, 0).position[1]);
			/* when a pull has lasted: M g l - F h over the wheelbase, and what the tilt moves */
			find_tilt (&rig, &nods, &leans);
			lifts = (1300.0 * G * (1.3 - 0.2 - 0.6 * nods) - rear * 0.6) / 2.6;
			if (strong == 0 && i > 90 && is.gear == 1 && wheel (&rig, 1, 0).slip < 0.06)
			{
				g_assert_cmpfloat_with_epsilon (front, lifts, 100.0);
				checked++;
			}
		}
		if (strong == 0)
		{
			g_assert_cmpuint (checked, >, 0);
			g_assert_cmpfloat (highest, <, 0.36);
		}
		else
			g_assert_cmpfloat (highest, >, 0.45);
		end_rig (&rig);
	}
}

/* An engine that is revved leans the body, or nods it when it lies across. */
static void
test_rev (void)
{
	guint across;

	for (across = 0; across < 2; across++)
	{
		LrgMotorVehicleSpec spec;
		gdouble             leans = 0.0, nods = 0.0;
		guint               i;
		Rig                 rig;

		make_car (&spec);
		spec.transverse = across != 0;
		start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
		go (&rig, 1.0);
		g_assert_true (lrg_motor_vehicle_start (rig.car));
		lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (rig.car), LRG_GEARBOX_MODE_NEUTRAL);
		hold (&rig, 1.0, 0.0, 0.0, 0.0);
		for (i = 0; i < 30; i++)
		{
			gfloat turn[4];

			go (&rig, 1.0 / 60.0);
			g_assert_true (lrg_dynamics_world_get_orientation (rig.world, rig.body, turn, NULL));
			if (fabs (turn[0]) > fabs (leans))
				leans = turn[0];
			if (fabs (turn[2]) > fabs (nods))
				nods = turn[2];
		}
		if (across != 0)
			g_assert_cmpfloat (fabs (nods), >, 20.0 * fabs (leans));
		else
		{
			g_assert_cmpfloat (fabs (leans), >, 5.0 * fabs (nods));
			g_assert_cmpfloat (leans, >, 0.0);    /* to the right, as cars do */
		}
		end_rig (&rig);
	}
}

/* ice on the left, as a ground function says it */
static void
half_ice (LrgMotorVehicle *vehicle,
          const LrgRayHit *hit,
          LrgMotorGround  *ground,
          gpointer         user_data)
{
	g_assert_cmpfloat (ground->friction, ==, 1.0);
	(*(guint *) user_data)++;
	if (hit->point[2] < 0.0f)
		ground->friction = 0.05;
}

/* One wheel on ice: an open differential gives the other no more, a locked one does. */
static void
test_split (void)
{
	gdouble far[3];
	guint   kind;

	for (kind = LRG_MOTOR_SPLIT_OPEN; kind <= LRG_MOTOR_SPLIT_LOCKED; kind++)
	{
		LrgMotorVehicleSpec spec;
		guint               asked = 0;
		gfloat              place[3];
		Rig                 rig;

		make_car (&spec);
		spec.axles[0].sharing.kind = (LrgMotorSplit) kind;
		spec.axles[0].sharing.most = 1500.0;
		spec.axles[0].sharing.preload = 60.0;
		spec.axles[0].sharing.bias = 0.4;
		start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
		lrg_motor_vehicle_set_ground_func (rig.car, half_ice, &asked, NULL);
		drive_off (&rig);
		hold (&rig, 0.6, 0.0, 0.0, 0.0);
		go (&rig, 3.0);
		g_assert_cmpuint (asked, >=, 4 * 170);
		g_assert_true (lrg_dynamics_world_get_position (rig.world, rig.body, place, NULL));
		far[kind] = place[0];
		if (kind == LRG_MOTOR_SPLIT_OPEN)
			g_assert_cmpfloat (wheel (&rig, 0, 0).spin, >, 3.0 * wheel (&rig, 0, 1).spin);
		if (kind == LRG_MOTOR_SPLIT_LOCKED)
		{
			g_assert_cmpfloat_with_epsilon (wheel (&rig, 0, 0).spin, wheel (&rig, 0, 1).spin, 1e-6);
			end_rig (&rig);
			/* let go of while it still has a wheel on the road */
			start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
			lrg_motor_vehicle_set_ground_func (rig.car, half_ice, &asked, NULL);
			drive_off (&rig);
			hold (&rig, 0.6, 0.0, 0.0, 0.0);
			go (&rig, 0.7);
			g_assert_true (lrg_motor_vehicle_get_locked (rig.car, 0));
			g_assert_true (lrg_motor_vehicle_set_locked (rig.car, 0, FALSE));
			g_assert_false (lrg_motor_vehicle_get_locked (rig.car, 0));
			go (&rig, 0.5);
			g_assert_cmpfloat (wheel (&rig, 0, 0).spin, >, 2.0 * wheel (&rig, 0, 1).spin);
		}
		end_rig (&rig);
	}
	g_assert_cmpfloat (far[1], >, 1.3 * far[0]);
	/* locked it pulls no less, but to the side of the ice */
	g_assert_cmpfloat (far[2], >, 1.3 * far[0]);
}

static void
all_slick (LrgMotorVehicle *vehicle,
           const LrgRayHit *hit,
           LrgMotorGround  *ground,
           gpointer         user_data)
{
	ground->friction = 0.25;
}

/* Two and four driven wheels on snow, by a differential, a coupling and a locked shaft. */
static void
test_four (void)
{
	gdouble fast[4];
	guint   way;

	for (way = 0; way < 4; way++)
	{
		LrgMotorVehicleSpec spec;
		Rig                 rig;

		make_car (&spec);
		spec.transverse = FALSE;
		spec.axles[1].driven = TRUE;
		spec.axles[0].driven = way != 0;
		spec.centre.kind = way == 1 ? LRG_MOTOR_SPLIT_OPEN : way == 2 ? LRG_MOTOR_SPLIT_COUPLING : LRG_MOTOR_SPLIT_LOCKED;
		spec.centre.most = 1200.0;
		start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
		lrg_motor_vehicle_set_ground_func (rig.car, all_slick, NULL, NULL);
		drive_off (&rig);
		hold (&rig, 0.5, 0.0, 0.0, 0.0);
		go (&rig, 4.0);
		fast[way] = look (&rig).speed;
		if (way == 3)
		{
			g_assert_true (lrg_motor_vehicle_get_locked (rig.car, LRG_MOTOR_VEHICLE_CENTRE));
			g_assert_cmpfloat_with_epsilon (wheel (&rig, 0, 0).spin + wheel (&rig, 0, 1).spin, wheel (&rig, 1, 0).spin + wheel (&rig, 1, 1).spin, 1e-5);
			g_assert_true (lrg_motor_vehicle_set_locked (rig.car, LRG_MOTOR_VEHICLE_CENTRE, FALSE));
			g_assert_false (lrg_motor_vehicle_get_locked (rig.car, LRG_MOTOR_VEHICLE_CENTRE));
		}
		end_rig (&rig);
	}
	/* the rear axle bears two fifths */
	g_assert_cmpfloat (fast[1], >, 1.5 * fast[0]);
	g_assert_cmpfloat (fast[2], >, 1.5 * fast[0]);
	g_assert_cmpfloat (fast[3], >, 1.5 * fast[0]);
}

/* 26 t: they pull off, change down to the low range, climb a kerb and stop. */
static void
test_truck (void)
{
	LrgMotorVehicleSpec spec;
	guint               all;

	for (all = 0; all < 2; all++)
	{
		gdouble slow, high;
		Rig     rig;

		make_truck (&spec, all != 0);
		start_rig (&rig, &spec, 26000.0, -0.6, 1.4, NULL);
		go (&rig, 1.0);
		drive_off (&rig);
		hold (&rig, 1.0, 0.0, 0.0, 0.0);
		go (&rig, 15.0);
		g_assert_cmpfloat (look (&rig).speed, >, 7.0);
		g_assert_cmpfloat (look (&rig).speed, <, 25.0);
		g_assert_cmpuint (look (&rig).wheels_down, ==, 6);
		hold (&rig, 0.0, 1.0, 0.0, 0.0);
		go (&rig, 8.0);
		g_assert_cmpfloat (fabs (look (&rig).speed), <, 0.02);
		end_rig (&rig);

		/* both start alike, before a gear changes; the low range pulls harder */
		make_truck (&spec, all != 0);
		start_rig (&rig, &spec, 26000.0, -0.6, 1.4, NULL);
		drive_off (&rig);
		hold (&rig, 0.4, 0.0, 0.0, 0.0);
		go (&rig, 0.5);
		high = look (&rig).speed;
		end_rig (&rig);
		start_rig (&rig, &spec, 26000.0, -0.6, 1.4, NULL);
		g_assert_true (lrg_motor_vehicle_set_low (rig.car, TRUE));
		g_assert_true (lrg_motor_vehicle_get_low (rig.car));
		drive_off (&rig);
		hold (&rig, 0.4, 0.0, 0.0, 0.0);
		go (&rig, 0.5);
		slow = look (&rig).speed;
		g_assert_cmpfloat (slow, >, 1.2 * high);
		end_rig (&rig);
	}
}

/* Over a kerb: it climbs, nothing is thrown, and more feelers do it more softly. */
static void
test_kerb (void)
{
	const gfloat               at[3] = { 12.0f, 0.06f, 0.0f }, turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	const guint                feelers[] = { 1, 3, 5 };
	guint                      i, k;

	for (i = 0; i < G_N_ELEMENTS (feelers); i++)
	{
		g_autoptr(LrgPhysicsShape) step = lrg_physics_shape_new_box (6.0f, 0.06f, 5.0f);
		LrgMotorVehicleSpec        spec;
		gdouble                    most = 0.0;
		gfloat                     place[3];
		guint                      kerb;
		Rig                        rig;

		make_car (&spec);
		start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
		g_assert_true (lrg_dynamics_world_add_body (rig.world, step, LRG_DYNAMICS_BODY_STATIC, 0.0f, at, turn, &kerb, NULL));
		lrg_motor_vehicle_set_feelers (rig.car, feelers[i], 1 + i % 2, 0xffffffffu);
		go (&rig, 1.0);
		push_off (&rig, 5.0);
		for (k = 0; k < 120; k++)
		{
			go (&rig, 1.0 / 60.0);
			most = MAX (most, wheel (&rig, 0, 0).load);
		}
		g_assert_true (lrg_dynamics_world_get_position (rig.world, rig.body, place, NULL));
		g_assert_cmpfloat_with_epsilon (place[1], 0.12f, 0.03);
		g_assert_cmpuint (wheel (&rig, 0, 0).ground_body, ==, kerb);
		g_assert_cmpfloat (most, <, 40000.0);
		g_assert_cmpfloat (look (&rig).speed, >, 2.5);
		end_rig (&rig);
	}

	/* layers that are no ground are not felt */
	{
		LrgMotorVehicleSpec spec;
		Rig                 rig;

		make_car (&spec);
		start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
		lrg_motor_vehicle_set_feelers (rig.car, 5, 1, 0u);
		go (&rig, 0.1);
		g_assert_cmpuint (look (&rig).wheels_down, ==, 0);
		end_rig (&rig);
	}
}

/* A car that pulls off on a raft pushes the raft back: together they stay where they are. */
static void
test_raft (void)
{
	const gfloat               at[3] = { 0.0f, 0.25f, 0.0f }, turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f }, up[3] = { 0.0f, 0.5f, 0.0f };
	g_autoptr(LrgPhysicsShape) deck = lrg_physics_shape_new_box (15.0f, 0.25f, 4.0f);
	LrgMotorVehicleSpec        spec;
	gfloat                     a[3], b[3];
	guint                      raft;
	Rig                        rig;

	make_car (&spec);
	spec.drag_area = 0.0;
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
	g_assert_true (lrg_dynamics_world_add_body (rig.world, deck, LRG_DYNAMICS_BODY_DYNAMIC, 8000.0f, at, turn, &raft, NULL));
	g_assert_true (lrg_dynamics_world_set_body_material (rig.world, raft, 0.0f, 0.0f, NULL));
	g_assert_true (lrg_dynamics_world_set_damping (rig.world, raft, 0.0f, 0.0f, NULL));
	g_assert_true (lrg_dynamics_world_set_pose (rig.world, rig.body, up, turn, NULL));
	lrg_motor_vehicle_settle (rig.car);
	go (&rig, 1.0);
	drive_off (&rig);
	hold (&rig, 0.4, 0.0, 0.0, 0.0);
	go (&rig, 2.5);
	g_assert_cmpuint (wheel (&rig, 0, 0).ground_body, ==, raft);
	g_assert_true (lrg_dynamics_world_get_linear_velocity (rig.world, rig.body, a, NULL));
	g_assert_true (lrg_dynamics_world_get_linear_velocity (rig.world, raft, b, NULL));
	g_assert_cmpfloat (a[0], >, 1.5f);
	g_assert_cmpfloat_with_epsilon (1300.0 * a[0], -8000.0 * b[0], 1300.0 * a[0] * 0.02);
	end_rig (&rig);
}

/* The tank empties when it is asked to, and an empty one stops the engine. */
static void
test_fuel (void)
{
	LrgMotorVehicleSpec spec;
	gdouble             used;
	Rig                 rig;

	make_car (&spec);
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
	drive_off (&rig);
	hold (&rig, 1.0, 0.0, 0.0, 0.0);
	go (&rig, 5.0);
	g_assert_cmpfloat (look (&rig).fuel, ==, 50.0);
	g_assert_false (lrg_motor_vehicle_get_uses_fuel (rig.car));
	lrg_motor_vehicle_set_uses_fuel (rig.car, TRUE);
	g_assert_true (lrg_motor_vehicle_get_uses_fuel (rig.car));
	go (&rig, 10.0);
	used = 50.0 - look (&rig).fuel;
	/* 130 kW at 280 g/kWh for 10 s are 0.14 l */
	g_assert_cmpfloat (used, >, 0.06);
	g_assert_cmpfloat (used, <, 0.25);
	lrg_motor_vehicle_set_fuel (rig.car, 0.01);
	go (&rig, 4.0);
	g_assert_cmpfloat (look (&rig).fuel, ==, 0.0);
	g_assert_false (look (&rig).running);
	g_assert_false (lrg_motor_vehicle_start (rig.car));
	lrg_motor_vehicle_set_fuel (rig.car, 1e9);
	g_assert_cmpfloat (look (&rig).fuel, ==, 50.0);
	g_assert_true (lrg_motor_vehicle_start (rig.car));
	end_rig (&rig);
}

/* Air: at its fastest, what drives is what holds back; wind from ahead takes speed. */
static void
test_air (void)
{
	const gfloat        wind[3] = { -20.0f, 0.0f, 0.0f };
	LrgMotorVehicleSpec spec;
	gdouble             still, windy;
	Rig                 rig;

	lrg_motor_vehicle_spec_init (&spec);
	spec.axles[0].driven = FALSE;
	spec.lift_front = -1.0;
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
	go (&rig, 0.5);
	push_off (&rig, 40.0);
	go (&rig, 1.0);
	still = 40.0 - look (&rig).speed;
	/* 1/2 rho A v2 and what rolls */
	g_assert_cmpfloat_with_epsilon (still, 0.5 * 1.225 * 0.65 * 1580.0 / 1300.0 + 0.012 * G, 0.08);
	g_assert_cmpfloat (wheel (&rig, 0, 0).load, >, 3825.0 + 300.0);
	lrg_motor_vehicle_set_wind (rig.car, wind);
	push_off (&rig, 40.0);
	go (&rig, 1.0);
	windy = 40.0 - look (&rig).speed;
	g_assert_cmpfloat_with_epsilon (windy - still, 0.5 * 1.225 * 0.65 * (3540.0 - 1580.0) / 1300.0, 0.08);
	lrg_motor_vehicle_set_wind (rig.car, NULL);
	end_rig (&rig);
}

static void
switch_aids (Rig     *rig,
             gboolean anti_lock,
             gboolean traction,
             gboolean stability,
             gdouble  steer_help)
{
	LrgDriveAidsSpec spec;

	lrg_drive_aids_spec_init (&spec, FALSE);
	spec.anti_lock = anti_lock;
	spec.traction = traction;
	spec.stability = stability;
	spec.steer_help = steer_help;
	g_assert_true (lrg_drive_aids_set_spec (lrg_motor_vehicle_get_aids (rig->car), &spec, NULL));
}

/* The same car with and without each of them. */
static void
test_aids (void)
{
	gdouble far[2], aside[2], spins[2], fast[2], slid[2];
	guint   on;

	for (on = 0; on < 2; on++)
	{
		LrgMotorVehicleSpec spec;
		LrgDriveAidsOutput  aided;
		gfloat              place[3];
		guint               asked = 0, i;
		Rig                 rig;

		/* a full stop from 100 km/h while it is steered */
		lrg_motor_vehicle_spec_init (&spec);
		spec.axles[0].driven = FALSE;
		start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
		switch_aids (&rig, on != 0, FALSE, FALSE, 0.0);
		go (&rig, 1.0);
		push_off (&rig, 27.8);
		go (&rig, 0.2);
		hold (&rig, 0.0, 1.0, 0.15, 0.0);
		go (&rig, 1.0);
		lrg_motor_vehicle_get_aided (rig.car, &aided);
		g_assert_cmpint (aided.anti_lock, ==, on != 0);
		if (on != 0)
			g_assert_cmpfloat (wheel (&rig, 0, 0).slip, >, -0.4);
		go (&rig, 5.0);
		g_assert_cmpfloat (fabs (look (&rig).speed), <, 0.05);
		g_assert_true (lrg_dynamics_world_get_position (rig.world, rig.body, place, NULL));
		far[on] = place[0];
		aside[on] = place[2];
		end_rig (&rig);

		/* pulling off with one side on ice */
		make_car (&spec);
		start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
		switch_aids (&rig, FALSE, on != 0, FALSE, 0.0);
		lrg_motor_vehicle_set_ground_func (rig.car, half_ice, &asked, NULL);
		drive_off (&rig);
		hold (&rig, 0.6, 0.0, 0.0, 0.0);
		go (&rig, 3.0);
		spins[on] = wheel (&rig, 0, 0).spin;
		fast[on] = look (&rig).speed;
		end_rig (&rig);

		/* a flick of the wheel at 100 km/h, the back lighter than it should be */
		lrg_motor_vehicle_spec_init (&spec);
		spec.axles[0].driven = FALSE;
		spec.axles[1].tire.friction *= 0.85;
		start_rig (&rig, &spec, 1300.0, 0.0, 0.55, NULL);
		switch_aids (&rig, on != 0, FALSE, on != 0, 0.0);
		go (&rig, 0.5);
		push_off (&rig, 27.8);
		slid[on] = 0.0;
		for (i = 0; i < 240; i++)
		{
			gfloat  goes[3], turn[4];
			gdouble along, across;

			hold (&rig, 0.0, 0.0, i < 40 ? 0.25 : i < 80 ? -0.25 : 0.0, 0.0);
			go (&rig, 1.0 / 60.0);
			g_assert_true (lrg_dynamics_world_get_linear_velocity (rig.world, rig.body, goes, NULL));
			g_assert_true (lrg_dynamics_world_get_orientation (rig.world, rig.body, turn, NULL));
			along = (1.0 - 2.0 * turn[1] * turn[1]) * goes[0] - 2.0 * turn[1] * turn[3] * goes[2];
			across = 2.0 * turn[1] * turn[3] * goes[0] + (1.0 - 2.0 * turn[1] * turn[1]) * goes[2];
			if (hypot (along, across) > 5.0)
				slid[on] = MAX (slid[on], fabs (atan2 (across, along)));
		}
		end_rig (&rig);
	}
	g_test_message ("stop %.1f m and %.1f aside, without %.1f and %.1f; ice %.1f m/s at %.0f rad/s, without %.1f at %.0f; flick %.2f rad, without %.2f",
	                far[1], aside[1], far[0], aside[0], fast[1], spins[1], fast[0], spins[0], slid[1], slid[0]);
	g_assert_cmpfloat (far[1], <, far[0]);
	g_assert_cmpfloat (aside[1], >, aside[0] + 1.0);
	g_assert_cmpfloat (spins[1], <, 0.6 * spins[0]);
	g_assert_cmpfloat (fast[1], >, 1.2 * fast[0]);
	g_assert_cmpfloat (slid[1], <, 0.6 * slid[0]);
}

/* A brake that has nothing pulls the car to the other side. */
static void
test_brake_share (void)
{
	LrgMotorVehicleSpec spec;
	gfloat              spin[3];
	Rig                 rig;

	lrg_motor_vehicle_spec_init (&spec);
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
	go (&rig, 0.5);
	push_off (&rig, 20.0);
	lrg_motor_vehicle_set_brake_share (rig.car, 0, 0, 0.0);
	hold (&rig, 0.0, 0.4, 0.0, 0.0);
	go (&rig, 0.6);
	g_assert_cmpfloat (wheel (&rig, 0, 0).brake, ==, 0.0);
	g_assert_cmpfloat_with_epsilon (wheel (&rig, 0, 1).brake, 880.0, 1e-9);
	g_assert_true (lrg_dynamics_world_get_angular_velocity (rig.world, rig.body, spin, NULL));
	g_assert_cmpfloat (spin[1], <, -0.02f);
	end_rig (&rig);
}

/* What is braked is counted, as much as the car had, and a worn lining brakes less. */
static void
test_worn (void)
{
	LrgMotorVehicleSpec spec;
	LrgMotorReading     now;
	Rig                 rig;
	gdouble             whole, work, had;
	guint               i;

	lrg_motor_vehicle_spec_init (&spec);
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
	go (&rig, 0.5);
	push_off (&rig, 20.0);
	hold (&rig, 0.0, 0.2, 0.0, 0.0);
	lrg_motor_vehicle_forget_work (rig.car);
	had = 0.5 * 1300.0 * look (&rig).speed * look (&rig).speed;
	go (&rig, 1.0);
	whole = wheel (&rig, 0, 0).brake;
	now = look (&rig);
	work = lrg_motor_vehicle_get_brake_work (rig.car, 0) + lrg_motor_vehicle_get_brake_work (rig.car, 1);
	had -= 0.5 * 1300.0 * now.speed * now.speed;
	g_test_message ("lost %.1f kJ, the brakes took %.1f", had / 1e3, work / 1e3);
	/* the air and the tires have the rest */
	g_assert_cmpfloat (work, <, had);
	g_assert_cmpfloat (work, >, 0.75 * had);
	lrg_motor_vehicle_set_brake_lining (rig.car, 0, 0.4);
	go (&rig, 0.1);
	g_assert_cmpfloat_with_epsilon (wheel (&rig, 0, 0).brake / whole, 0.4, 1e-9);
	lrg_motor_vehicle_set_brake_lining (rig.car, 0, 1.0);
	go (&rig, 0.1);
	g_assert_cmpfloat_with_epsilon (wheel (&rig, 0, 0).brake / whole, 1.0, 1e-9);
	lrg_motor_vehicle_forget_work (rig.car);
	g_assert_cmpfloat (lrg_motor_vehicle_get_brake_work (rig.car, 0), ==, 0.0);
	g_assert_cmpfloat (lrg_motor_vehicle_get_clutch_work (rig.car), ==, 0.0);
	end_rig (&rig);

	/* a clutch that slips: slower, and hot */
	{
		gdouble far[2], hot[2];

		for (i = 0; i < 2; i++)
		{
			lrg_motor_vehicle_spec_init (&spec);
			lrg_gearbox_spec_init (&spec.gearbox, LRG_GEARBOX_KIND_DUAL_CLUTCH);
			lrg_gearbox_spec_fit (&spec.gearbox, &spec.engine);
			start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
			lrg_motor_vehicle_set_clutch_strength (rig.car, i == 0 ? 1.0 : 0.2);
			hold (&rig, 0.0, 0.0, 0.0, 0.0);
			go (&rig, 0.5);
			drive_off (&rig);
			hold (&rig, 1.0, 0.0, 0.0, 0.0);
			go (&rig, 5.0);
			far[i] = look (&rig).speed;
			hot[i] = lrg_motor_vehicle_get_clutch_work (rig.car);
			end_rig (&rig);
		}
		g_test_message ("clutch: %.1f m/s and %.0f kJ, worn %.1f and %.0f", far[0], hot[0] / 1e3, far[1], hot[1] / 1e3);
		g_assert_cmpfloat (far[1], <, 0.7 * far[0]);
		g_assert_cmpfloat (hot[1], >, 3.0 * hot[0]);
	}
}

static GBytes *
save (gpointer it)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (it), buffer);
	return g_bytes_new (lrg_state_buffer_get_data (buffer, NULL), lrg_state_buffer_get_size (buffer));
}

static gboolean
load (gpointer it,
      GBytes  *bytes,
      GError **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (it), buffer, error);
}

/* @to is where @from is, and as fast */
static void
same_place (Rig *to,
            Rig *from)
{
	gfloat place[3], turn[4], goes[3], spins[3];

	g_assert_true (lrg_dynamics_world_get_position (from->world, from->body, place, NULL));
	g_assert_true (lrg_dynamics_world_get_orientation (from->world, from->body, turn, NULL));
	g_assert_true (lrg_dynamics_world_get_linear_velocity (from->world, from->body, goes, NULL));
	g_assert_true (lrg_dynamics_world_get_angular_velocity (from->world, from->body, spins, NULL));
	g_assert_true (lrg_dynamics_world_set_pose (to->world, to->body, place, turn, NULL));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (to->world, to->body, goes, NULL));
	g_assert_true (lrg_dynamics_world_set_angular_velocity (to->world, to->body, spins, NULL));
}

/* A bent mount pulls the car to a side, stays so in a saved state, and zeros mend it. */
static void
test_bent (void)
{
	const gdouble       back[3] = { -0.08, 0.02, 0.03 }, wild[3] = { -9.0, NAN, 9.0 };
	LrgMotorVehicleSpec spec;
	gdouble             aside[3], place[3], camber, toe;
	guint               i;

	lrg_motor_vehicle_spec_init (&spec);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(GBytes) state = NULL;
		g_autoptr(GError) error = NULL;
		gfloat            at[3];
		Rig               rig, other;

		start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
		go (&rig, 0.5);
		lrg_motor_vehicle_bend_wheel (rig.car, 0, 0, i > 0 ? back : NULL, 0.0, i > 0 ? 0.05 : 0.0);
		if (i == 2)
			lrg_motor_vehicle_bend_wheel (rig.car, 0, 0, NULL, 0.0, 0.0);
		lrg_motor_vehicle_get_bent (rig.car, 0, 0, place, &camber, &toe);
		g_assert_cmpfloat (place[0], ==, i == 1 ? back[0] : 0.0);
		g_assert_cmpfloat (toe, ==, i == 1 ? 0.05 : 0.0);
		push_off (&rig, 15.0);
		go (&rig, 3.0);
		g_assert_true (lrg_dynamics_world_get_position (rig.world, rig.body, at, NULL));
		aside[i] = (gdouble) at[2];

		state = save (rig.car);
		start_rig (&other, &spec, 1300.0, 0.26, 0.55, NULL);
		g_assert_true (load (other.car, state, &error));
		g_assert_no_error (error);
		lrg_motor_vehicle_get_bent (other.car, 0, 0, place, &camber, &toe);
		g_assert_cmpfloat (place[2], ==, i == 1 ? back[2] : 0.0);
		g_assert_cmpfloat (toe, ==, i == 1 ? 0.05 : 0.0);
		end_rig (&other);
		if (i == 1)
		{
			lrg_motor_vehicle_bend_wheel (rig.car, 1, 1, wild, -5.0, NAN);
			lrg_motor_vehicle_get_bent (rig.car, 1, 1, place, &camber, &toe);
			g_assert_cmpfloat (place[0], ==, -2.0);
			g_assert_true (isfinite (place[1]) && isfinite (toe));
			g_assert_cmpfloat (place[2], ==, 2.0);
			g_assert_cmpfloat (camber, ==, -0.8);
			lrg_motor_vehicle_get_bent (rig.car, 1, 1, NULL, NULL, NULL);
		}
		end_rig (&rig);
	}
	g_test_message ("after 45 m: %.2f m aside, bent %.2f m, mended %.2f m", aside[0], aside[1], aside[2]);
	/* a left wheel that points in points to the right */
	g_assert_cmpfloat (fabs (aside[0]), <, 0.05);
	g_assert_cmpfloat (aside[1], >, 0.5);
	g_assert_cmpfloat (aside[2], ==, aside[0]);
}

/* Saved while it drives a bend, it goes on to the bit; what is damaged is refused whole. */
static void
test_state (void)
{
	g_autoptr(GRand)    rand = g_rand_new_with_seed (17);
	g_autoptr(GBytes)   car = NULL;
	g_autoptr(GBytes)   one = NULL;
	g_autoptr(GBytes)   two = NULL;
	LrgMotorVehicleSpec spec;
	guint               i;
	gsize               size;
	Rig                 rig, twin;

	make_truck (&spec, TRUE);
	start_rig (&rig, &spec, 26000.0, -0.6, 1.4, NULL);
	drive_off (&rig);
	lrg_motor_vehicle_set_uses_fuel (rig.car, TRUE);
	hold (&rig, 0.8, 0.0, 0.3, 0.0);
	go (&rig, 6.0);
	car = save (rig.car);
	/* a second one, which did something else before: both go on from one place */
	start_rig (&twin, &spec, 26000.0, -0.6, 1.4, NULL);
	drive_off (&twin);
	hold (&twin, 0.0, 1.0, -1.0, 1.0);
	g_assert_true (lrg_motor_vehicle_set_low (twin.car, TRUE));
	go (&twin, 1.0);
	same_place (&rig, &rig);
	same_place (&twin, &rig);
	g_assert_true (load (twin.car, car, NULL));
	g_assert_false (lrg_motor_vehicle_get_low (twin.car));
	g_assert_true (lrg_motor_vehicle_get_uses_fuel (twin.car));
	go (&rig, 3.0);
	go (&twin, 3.0);
	one = save (rig.car);
	two = save (twin.car);
	g_assert_true (g_bytes_equal (one, two));
	end_rig (&twin);

	size = g_bytes_get_size (car);
	for (i = 0; i < size; i += 7)
	{
		g_autoptr(GBytes) part = g_bytes_new_from_bytes (car, 0, i);
		g_autoptr(GBytes) after = NULL;

		g_assert_false (load (rig.car, part, NULL));
		after = save (rig.car);
		g_assert_true (g_bytes_equal (after, two));
	}
	for (i = 0; i < 2000; i++)
	{
		g_autofree guint8 *copy = g_memdup2 (g_bytes_get_data (car, NULL), size);
		g_autoptr(GBytes)  bad = NULL;
		g_autoptr(GError)  error = NULL;

		copy[g_rand_int_range (rand, 0, (gint) size)] ^= (guint8) (1 << g_rand_int_range (rand, 0, 8));
		bad = g_bytes_new_take (g_steal_pointer (&copy), size);
		if (load (rig.car, bad, &error))
			go (&rig, 1.0 / 60.0);
		else
			g_assert_nonnull (error);
	}
	/* that of a car is not that of a truck */
	{
		g_autoptr(LrgMotorVehicle) other = NULL;
		g_autoptr(GError)          error = NULL;

		lrg_motor_vehicle_spec_init (&spec);
		other = lrg_motor_vehicle_new (&spec, NULL);
		g_assert_false (load (other, car, &error));
		g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE);
	}
	end_rig (&rig);
}

/* The same car with an electric motor of 150 kW, and its mass as it was. */
static void
make_electric (LrgMotorVehicleSpec *spec)
{
	g_autoptr(GError) error = NULL;

	make_car (spec);
	spec->power = LRG_MOTOR_POWER_ELECTRIC;
	g_assert_true (lrg_traction_spec_init (&spec->motor, 310.0, 150e3, 16000.0, 60.0, &error));
	lrg_gearbox_spec_init (&spec->gearbox, LRG_GEARBOX_KIND_SINGLE);
	spec->axles[0].driven = FALSE;
	spec->axles[1].driven = TRUE;
	spec->axles[1].ratio = 9.0;
	g_assert_true (lrg_motor_vehicle_spec_check (spec, &error));
	g_assert_no_error (error);
}

/* m that it takes to stop from @speed, with this much in the battery */
static gdouble
stop_from (Rig    *rig,
           gdouble speed,
           gdouble pedal,
           gdouble charge)
{
	gfloat  from[3], to[3];
	guint   i;

	lrg_motor_vehicle_set_charge (rig->car, charge);
	hold (rig, 0.0, 0.0, 0.0, 0.0);
	push_off (rig, (gfloat) speed);
	go (rig, 0.2);
	g_assert_true (lrg_dynamics_world_get_position (rig->world, rig->body, from, NULL));
	hold (rig, 0.0, pedal, 0.0, 0.0);
	for (i = 0; i < 1200 && look (rig).speed > 0.1; i++)
		go (rig, 1.0 / 60.0);
	g_assert_true (lrg_dynamics_world_get_position (rig->world, rig->body, to, NULL));
	return to[0] - from[0];
}

/* An electric car: pulls as by hand, brakes as far with its motor as without and gets
 * most of it back, goes backward, and stands when its battery is empty. */
static void
test_electric (void)
{
	g_autoptr(GBytes)   was = NULL;
	g_autoptr(GBytes)   one = NULL;
	g_autoptr(GBytes)   two = NULL;
	LrgMotorVehicleSpec spec;
	gdouble             full, half, moves, got;
	Rig                 rig, twin;

	make_electric (&spec);
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
	g_assert_cmpfloat (look (&rig).charge, ==, 1.0);
	g_assert_true (lrg_motor_vehicle_start (rig.car));
	lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (rig.car), LRG_GEARBOX_MODE_DRIVE);
	go (&rig, 1.0);
	/* no creeping, no idling */
	g_assert_cmpfloat (fabs (look (&rig).speed), <, 0.02);
	g_assert_cmpfloat (look (&rig).rpm, <, 2.0);
	g_assert_true (look (&rig).running);

	/* 0.4 of 310 N m by 9 at 0.31 m push 1300 kg, and what turns: 52 kg for the rotor and
	 * 45 for the wheels; 150 N go for rolling */
	hold (&rig, 0.4, 0.0, 0.0, 0.0);
	go (&rig, 2.0);
	g_assert_cmpfloat_with_epsilon (look (&rig).forward, (0.4 * 310.0 * 9.0 * 0.96 / 0.31 - 150.0) / 1397.0, 0.15);
	g_assert_cmpfloat (look (&rig).motor_torque, ==, look (&rig).engine_torque);
	/* it does not use its battery until it is told to */
	g_assert_cmpfloat (look (&rig).battery_power, >, 1000.0);
	g_assert_cmpfloat (look (&rig).charge, ==, 1.0);

	/* into a full battery it cannot brake: then the brakes do it all */
	full = stop_from (&rig, 25.0, 0.3, 1.0);
	half = stop_from (&rig, 25.0, 0.3, 0.5);
	g_test_message ("stops from 90 km/h in %.1f m without its motor, in %.1f m with it", full, half);
	/* coasting is on top of the pedal, so somewhat shorter */
	g_assert_cmpfloat (half, <, full);
	spec.motor.coast = 0.0;
	end_rig (&rig);
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
	g_assert_true (lrg_motor_vehicle_start (rig.car));
	lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (rig.car), LRG_GEARBOX_MODE_DRIVE);
	go (&rig, 1.0);
	full = stop_from (&rig, 25.0, 0.3, 1.0);
	half = stop_from (&rig, 25.0, 0.3, 0.5);
	g_assert_cmpfloat_with_epsilon (half, full, 0.02 * full);

	/* half its brakes sit on driven wheels here; of what it moved with that much and
	 * less what is lost on the way comes back */
	lrg_motor_vehicle_set_uses_fuel (rig.car, TRUE);
	(void) stop_from (&rig, 25.0, 0.3, 0.5);
	moves = 0.5 * 1300.0 * 25.0 * 25.0;
	got = (look (&rig).charge - 0.5) * 60.0 * 3.6e6;
	g_test_message ("gets back %.0f %% of what it moved with", 100.0 * got / moves);
	g_assert_cmpfloat (got, >, 0.15 * moves);
	g_assert_cmpfloat (got, <, 0.4 * moves);

	/* backward the motor turns the other way */
	lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (rig.car), LRG_GEARBOX_MODE_REVERSE);
	hold (&rig, 0.3, 0.0, 0.0, 0.0);
	go (&rig, 2.0);
	g_assert_cmpint (look (&rig).gear, ==, -1);
	g_assert_cmpfloat (look (&rig).speed, <, -3.0);
	g_assert_cmpfloat (look (&rig).rpm, >, 500.0);

	/* saved on the way it goes on to the bit */
	was = save (rig.car);
	start_rig (&twin, &spec, 1300.0, 0.26, 0.55, NULL);
	go (&twin, 0.5);
	same_place (&rig, &rig);
	same_place (&twin, &rig);
	g_assert_true (load (twin.car, was, NULL));
	go (&rig, 2.0);
	go (&twin, 2.0);
	one = save (rig.car);
	two = save (twin.car);
	g_assert_true (g_bytes_equal (one, two));
	end_rig (&twin);

	/* empty */
	lrg_motor_vehicle_set_charge (rig.car, 0.0);
	hold (&rig, 1.0, 1.0, 0.0, 0.0);
	go (&rig, 4.0);
	hold (&rig, 1.0, 0.0, 0.0, 0.0);
	go (&rig, 2.0);
	g_assert_cmpfloat (fabs (look (&rig).speed), <, 0.05);
	g_assert_false (look (&rig).running);
	g_assert_false (lrg_motor_vehicle_start (rig.car));
	/* its fuel is no matter of it */
	lrg_motor_vehicle_set_charge (rig.car, 7.0);
	g_assert_cmpfloat (look (&rig).charge, ==, 1.0);
	end_rig (&rig);

	/* what does not go together */
	lrg_gearbox_spec_init (&spec.gearbox, LRG_GEARBOX_KIND_AUTOMATIC);
	g_assert_false (lrg_motor_vehicle_spec_check (&spec, NULL));
	spec.power = LRG_MOTOR_POWER_HYBRID;
	g_assert_true (lrg_motor_vehicle_spec_check (&spec, NULL));
	spec.motor.energy = -1.0;
	g_assert_false (lrg_motor_vehicle_spec_check (&spec, NULL));
}

/* A heater takes from the drive battery what it is worth, also at a stand, and nothing when
 * the car does not use its battery. */
static void
test_battery_load (void)
{
	LrgMotorVehicleSpec spec;
	gdouble             was;
	Rig                 rig;

	make_electric (&spec);
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
	g_assert_true (lrg_motor_vehicle_start (rig.car));
	go (&rig, 1.0);
	lrg_motor_vehicle_set_charge (rig.car, 0.5);
	lrg_motor_vehicle_set_battery_load (rig.car, 6000.0);
	go (&rig, 10.0);
	g_assert_cmpfloat (look (&rig).charge, ==, 0.5);
	lrg_motor_vehicle_set_uses_fuel (rig.car, TRUE);
	lrg_motor_vehicle_set_battery_load (rig.car, 0.0);
	go (&rig, 60.0);
	was = look (&rig).charge;
	lrg_motor_vehicle_set_battery_load (rig.car, 6000.0);
	go (&rig, 60.0);
	g_assert_cmpfloat_with_epsilon ((was - look (&rig).charge) * 60.0 * 3.6e6, 6000.0 * 60.0, 0.01 * 6000.0 * 60.0);
	/* less than nothing is nothing */
	was = look (&rig).charge;
	lrg_motor_vehicle_set_battery_load (rig.car, -5000.0);
	go (&rig, 10.0);
	g_assert_cmpfloat (look (&rig).charge, <=, was);
	g_assert_cmpfloat_with_epsilon (look (&rig).charge, was, 1e-6);
	end_rig (&rig);
}

/* A weak battery turns the starter with less, and an empty one not at all. */
static void
test_starter_strength (void)
{
	LrgMotorControls    controls;
	LrgMotorVehicleSpec spec;
	LrgCombustion      *engine;
	Rig                 rig;

	make_car (&spec);
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
	engine = lrg_motor_vehicle_get_engine (rig.car);
	lrg_motor_vehicle_get_controls (rig.car, &controls);
	lrg_motor_vehicle_set_starter_strength (rig.car, 0.0);
	g_assert_cmpfloat (lrg_combustion_get_cranking (engine), ==, 0.0);
	controls.starter = TRUE;
	controls.clutch = 1.0;
	lrg_motor_vehicle_set_controls (rig.car, &controls);
	go (&rig, 2.0);
	g_assert_cmpfloat (look (&rig).rpm, <, 1.0);
	g_assert_false (look (&rig).running);
	/* it counts while the key is held */
	lrg_motor_vehicle_set_starter_strength (rig.car, 0.4);
	g_assert_cmpfloat (lrg_combustion_get_cranking (engine), ==, 0.4);
	lrg_motor_vehicle_set_starter_strength (rig.car, 7.0);
	g_assert_cmpfloat (lrg_combustion_get_cranking (engine), ==, 1.0);
	go (&rig, 2.0);
	g_assert_true (look (&rig).running);
	controls.starter = FALSE;
	lrg_motor_vehicle_set_controls (rig.car, &controls);
	g_assert_cmpfloat (lrg_combustion_get_cranking (engine), ==, 0.0);
	end_rig (&rig);
}

/* In town, there and to a stand again and again: l that it burnt, and its charge */
static gdouble
drive_in_town (const LrgMotorVehicleSpec *spec,
               gdouble                   *charge,
               gdouble                   *metres)
{
	gdouble used;
	gfloat  at[3];
	guint   i, k;
	Rig     rig;

	start_rig (&rig, spec, 1300.0, 0.26, 0.55, NULL);
	drive_off (&rig);
	lrg_motor_vehicle_set_charge (rig.car, 0.6);
	lrg_motor_vehicle_set_uses_fuel (rig.car, TRUE);
	for (i = 0; i < 6; i++)
	{
		/* to 50 km/h, and hold that: both cars drive the same */
		for (k = 0; k < 15 * 60; k++)
		{
			hold (&rig, CLAMP ((MIN (1.5 * k / 60.0, 14.0) - look (&rig).speed) * 0.4 + 0.12, 0.0, 1.0), 0.0, 0.0, 0.0);
			go (&rig, 1.0 / 60.0);
		}
		hold (&rig, 0.0, 0.2, 0.0, 0.0);
		go (&rig, 9.0);
		g_assert_cmpfloat (fabs (look (&rig).speed), <, 0.1);
	}
	used = 50.0 - look (&rig).fuel;
	*charge = look (&rig).charge;
	g_assert_true (lrg_dynamics_world_get_position (rig.world, rig.body, at, NULL));
	*metres = at[0];
	end_rig (&rig);
	return used;
}

/* A hybrid pulls harder and burns less in town, also when what its battery gave is
 * counted as fuel.  It is not much: its engine never stops. */
static void
test_hybrid (void)
{
	LrgMotorVehicleSpec plain, helped;
	gdouble             burnt, less, charge, none, far, as_far, slow, fast;
	Rig                 rig;

	make_car (&plain);
	helped = plain;
	helped.power = LRG_MOTOR_POWER_HYBRID;
	g_assert_true (lrg_traction_spec_init (&helped.motor, 160.0, 40e3, 9000.0, 1.5, NULL));
	start_rig (&rig, &plain, 1300.0, 0.26, 0.55, NULL);
	drive_off (&rig);
	g_assert_cmpfloat (look (&rig).charge, ==, 0.0);
	lrg_motor_vehicle_set_charge (rig.car, 0.5);
	g_assert_cmpfloat (look (&rig).charge, ==, 0.0);
	hold (&rig, 0.5, 0.0, 0.0, 0.0);
	go (&rig, 6.0);
	slow = look (&rig).speed;
	end_rig (&rig);
	start_rig (&rig, &helped, 1300.0, 0.26, 0.55, NULL);
	drive_off (&rig);
	hold (&rig, 0.5, 0.0, 0.0, 0.0);
	go (&rig, 6.0);
	fast = look (&rig).speed;
	end_rig (&rig);

	burnt = drive_in_town (&plain, &none, &far);
	less = drive_in_town (&helped, &charge, &as_far);
	/* 1.5 kWh, by an engine that burns 260 g for each, 745 g to the liter */
	less += (0.6 - charge) * 1.5 * 260.0 / 745.0;
	g_test_message ("half a pedal for 6 s: %.0f km/h, %.0f with its motor; in town %.1f and %.1f l/100 km, charge 0.60 to %.2f", slow * 3.6, fast * 3.6,
	                burnt / far * 1e5, less / as_far * 1e5, charge);
	g_assert_cmpfloat (fast, >, 1.1 * slow);
	g_assert_cmpfloat_with_epsilon (as_far, far, 0.05 * far);
	g_assert_cmpfloat (less / as_far, <, 0.97 * burnt / far);
	g_assert_cmpfloat (charge, >, 0.3);
}

/* Anything a driver can do, for minutes: it stays in the world. */
static void
test_wild (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (23);
	guint            round;

	for (round = 0; round < 12; round++)
	{
		LrgMotorVehicleSpec spec;
		LrgMotorControls    controls;
		guint               i;
		Rig                 rig;

		if (round % 3 == 0)
			make_truck (&spec, TRUE);
		else
			make_car (&spec);
		start_rig (&rig, &spec, round % 3 == 0 ? 26000.0 : 1300.0, round % 3 == 0 ? -0.6 : 0.26, round % 3 == 0 ? 1.4 : 0.55, NULL);
		drive_off (&rig);
		for (i = 0; i < 60 * 20; i++)
		{
			gfloat v[3], w[3], place[3];

			if (i % 20 == 0)
			{
				memset (&controls, 0, sizeof controls);
				controls.throttle = i % 700 == 0 ? NAN : g_rand_double_range (rand, -0.5, 1.5);
				controls.brake = g_rand_boolean (rand) ? 0.0 : g_rand_double (rand);
				controls.steer = i % 500 == 0 ? INFINITY : g_rand_double_range (rand, -1.5, 1.5);
				controls.hand_brake = g_rand_int_range (rand, 0, 5) == 0 ? 1.0 : 0.0;
				controls.ignition = g_rand_int_range (rand, 0, 20) != 0;
				controls.starter = g_rand_int_range (rand, 0, 4) == 0;
				lrg_motor_vehicle_set_controls (rig.car, &controls);
				lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (rig.car), (LrgGearboxMode) g_rand_int_range (rand, 0, 4));
			}
			go (&rig, 1.0 / 60.0);
			g_assert_true (lrg_dynamics_world_get_position (rig.world, rig.body, place, NULL));
			g_assert_true (lrg_dynamics_world_get_linear_velocity (rig.world, rig.body, v, NULL));
			g_assert_true (lrg_dynamics_world_get_angular_velocity (rig.world, rig.body, w, NULL));
			g_assert_cmpfloat (fabs (place[1]), <, 4.0);
			g_assert_cmpfloat (hypot (v[0], v[2]), <, 60.0);
			g_assert_cmpfloat (fabs (v[1]), <, 6.0);
			g_assert_cmpfloat (fabs (w[0]) + fabs (w[1]) + fabs (w[2]), <, 15.0);
		}
		end_rig (&rig);
	}
}

/* Its wheels off, the body is one of many again. */
static void
test_detach (void)
{
	LrgMotorVehicleSpec spec;
	LrgMotorControls    controls;
	gfloat              place[3];
	Rig                 rig;

	make_car (&spec);
	start_rig (&rig, &spec, 1300.0, 0.26, 0.55, NULL);
	go (&rig, 0.5);
	hold (&rig, 0.3, 2.0, -3.0, 0.0);
	lrg_motor_vehicle_get_controls (rig.car, &controls);
	g_assert_cmpfloat (controls.brake, ==, 1.0);
	g_assert_cmpfloat (controls.steer, ==, -1.0);
	lrg_motor_vehicle_detach (rig.car);
	lrg_motor_vehicle_detach (rig.car);
	go (&rig, 2.0);
	g_assert_true (lrg_dynamics_world_get_position (rig.world, rig.body, place, NULL));
	g_assert_cmpfloat (place[1], <, -0.3f);
	end_rig (&rig);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/motor-vehicle/values", test_values);
	g_test_add_func ("/motor-vehicle/stands", test_stands);
	g_test_add_func ("/motor-vehicle/slope", test_slope);
	g_test_add_func ("/motor-vehicle/brakes", test_brakes);
	g_test_add_func ("/motor-vehicle/bend", test_bend);
	g_test_add_func ("/motor-vehicle/wheelie", test_wheelie);
	g_test_add_func ("/motor-vehicle/rev", test_rev);
	g_test_add_func ("/motor-vehicle/split", test_split);
	g_test_add_func ("/motor-vehicle/four", test_four);
	g_test_add_func ("/motor-vehicle/truck", test_truck);
	g_test_add_func ("/motor-vehicle/kerb", test_kerb);
	g_test_add_func ("/motor-vehicle/raft", test_raft);
	g_test_add_func ("/motor-vehicle/fuel", test_fuel);
	g_test_add_func ("/motor-vehicle/air", test_air);
	g_test_add_func ("/motor-vehicle/brake-share", test_brake_share);
	g_test_add_func ("/motor-vehicle/worn", test_worn);
	g_test_add_func ("/motor-vehicle/bent", test_bent);
	g_test_add_func ("/motor-vehicle/aids", test_aids);
	g_test_add_func ("/motor-vehicle/state", test_state);
	g_test_add_func ("/motor-vehicle/wild", test_wild);
	g_test_add_func ("/motor-vehicle/detach", test_detach);

	g_test_add_func ("/motor-vehicle/electric", test_electric);
	g_test_add_func ("/motor-vehicle/battery-load", test_battery_load);
	g_test_add_func ("/motor-vehicle/starter-strength", test_starter_strength);
	g_test_add_func ("/motor-vehicle/hybrid", test_hybrid);
	return g_test_run ();
}
