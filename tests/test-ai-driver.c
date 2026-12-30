/* test-ai-driver.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody who drives the shipped vehicles with pedals and a steering wheel.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

typedef struct
{
	LrgDynamicsWorld *world;
	guint             ground;
	gdouble           friction;     /* of all of it */
	gdouble           ice;          /* m: from here on in x it is ice on the left side; 0: nowhere */
} Field;

typedef struct
{
	LrgMotorVehicleDef *def;
	LrgMotorVehicle    *vehicle;
	guint               body;
	gfloat              q[4];
} Rig;

static void
make_field (Field *field)
{
	const gfloat gravity[3] = { 0.0f, -9.80665f, 0.0f }, up[3] = { 0.0f, 1.0f, 0.0f };

	memset (field, 0, sizeof *field);
	field->friction = 1.0;
	field->world = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_set_gravity (field->world, gravity, NULL));
	g_assert_true (lrg_dynamics_world_add_plane (field->world, up, 0.0f, &field->ground, NULL));
}

static void
feel (LrgMotorVehicle *vehicle,
      const LrgRayHit *hit,
      LrgMotorGround  *ground,
      gpointer         user_data)
{
	const Field *field = (const Field *) user_data;

	(void) vehicle;
	(void) hit;
	ground->friction = field->friction;
}

/* a vehicle from data/vehicles at @x and @z, that points @yaw rad to the right of +X */
static void
put (Field       *field,
     Rig         *rig,
     const gchar *name,
     gdouble      x,
     gdouble      z,
     gdouble      yaw)
{
	const gfloat               at[3] = { (gfloat) x, 0.0f, (gfloat) z };
	g_autofree gchar          *file = g_strdup_printf ("%s/%s/%s.vehicle.yaml", g_getenv ("LRG_VEHICLE_PATH"), name, name);
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgPhysicsShape) hull = NULL;
	LrgMotorVehicleSpec        spec;
	LrgDriveAidsSpec           aids;
	gfloat                     corners[24], centre[3];
	guint                      i;

	rig->def = lrg_motor_vehicle_def_new_from_file (file, &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_def_get_spec (rig->def, &spec);
	(void) lrg_motor_vehicle_def_get_mass (rig->def, centre, NULL);
	for (i = 0; i < 8; i++)
	{
		corners[3 * i] = centre[0] + ((i & 1) != 0 ? 1.5f : -1.5f);
		corners[3 * i + 1] = (i & 2) != 0 ? 1.8f : 0.7f;
		corners[3 * i + 2] = (i & 4) != 0 ? 0.8f : -0.8f;
	}
	hull = lrg_physics_shape_new_convex_hull (corners, 24, 0, &error);
	g_assert_no_error (error);
	rig->q[0] = rig->q[2] = 0.0f;
	rig->q[1] = (gfloat) -sin (0.5 * yaw);
	rig->q[3] = (gfloat) cos (0.5 * yaw);
	g_assert_true (lrg_dynamics_world_add_body (field->world, hull, LRG_DYNAMICS_BODY_DYNAMIC, 1000.0f, at, rig->q, &rig->body, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_motor_vehicle_def_prepare_body (rig->def, field->world, rig->body, &error));
	rig->vehicle = lrg_motor_vehicle_new (&spec, &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_def_get_aids (rig->def, &aids);
	(void) lrg_drive_aids_set_spec (lrg_motor_vehicle_get_aids (rig->vehicle), &aids, NULL);
	lrg_motor_vehicle_set_ground_func (rig->vehicle, feel, field, NULL);
	g_assert_true (lrg_motor_vehicle_attach (rig->vehicle, field->world, rig->body, &error));
	g_assert_no_error (error);
	(void) lrg_motor_vehicle_start (rig->vehicle);
}

static void
drop (Rig *rig)
{
	lrg_motor_vehicle_detach (rig->vehicle);
	g_clear_object (&rig->vehicle);
	g_clear_object (&rig->def);
}

static void
use (Rig            *rig,
     LrgMotorDriver *driver)
{
	LrgMotorControls hands;
	LrgGearboxMode   mode;

	lrg_motor_vehicle_get_controls (rig->vehicle, &hands);
	hands.ignition = TRUE;
	g_assert_true (lrg_motor_driver_step (driver, rig->vehicle, (gdouble) STEP, &hands, &mode));
	lrg_motor_vehicle_set_controls (rig->vehicle, &hands);
	if (lrg_gearbox_get_mode (lrg_motor_vehicle_get_gearbox (rig->vehicle)) != mode)
		lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (rig->vehicle), mode);
}

static void
step (Field *field)
{
	g_assert_true (lrg_dynamics_world_step (field->world, STEP, NULL, NULL));
}

/* a course: straights, an S, a hairpin and a wide bend; +X ahead at its beginning */
static LrgDriveLine *
make_course (gdouble width)
{
	static const gfloat points[] = {
		0, 0, 0, 40, 0, 0, 80, 0, 0, 120, 0, 0, 150, 0, 12, 180, 0, 12, 215, 0, 0, 245, 0, 8, 255, 0, 30, 243, 0, 52,
		215, 0, 58, 180, 0, 50, 140, 0, 50, 100, 0, 62, 60, 0, 70, 10, 0, 72, -30, 0, 62, -50, 0, 36, -36, 0, 8
	};
	g_autoptr(GError)   error = NULL;
	LrgDriveLine       *line = lrg_drive_line_new (points, G_N_ELEMENTS (points), TRUE, width, &error);

	g_assert_no_error (error);
	return line;
}

typedef struct
{
	gdouble off;            /* m beside the line at most */
	gdouble time;           /* s for the last round */
	gdouble fastest;
	gdouble jerks;          /* of the wheel: how much it is turned in all, a second */
} Lap;

static void
lap (const gchar              *name,
     LrgDriveLine             *line,
     const LrgMotorDriverSpec *spec,
     gdouble                   friction,
     Lap                      *out)
{
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgMotorDriver) driver = lrg_motor_driver_new (spec, &error);
	LrgMotorDriverReading     reading;
	Field                     field;
	Rig                       rig;
	gdouble                   before = 0.0, last = 0.0;
	guint                     i, laps = 0;

	g_assert_no_error (error);
	memset (out, 0, sizeof *out);
	make_field (&field);
	field.friction = friction;
	put (&field, &rig, name, 0.0, 0.0, 0.0);
	lrg_motor_driver_set_line (driver, line);
	lrg_motor_driver_set_job (driver, LRG_MOTOR_DRIVER_JOB_FOLLOW);
	for (i = 0; i < 60u * 300u && laps < 2u; i++)
	{
		LrgMotorControls hands;
		LrgMotorReading  is;

		use (&rig, driver);
		step (&field);
		lrg_motor_driver_read (driver, &reading);
		lrg_motor_vehicle_get_controls (rig.vehicle, &hands);
		lrg_motor_vehicle_read (rig.vehicle, &is);
		if (g_getenv ("DRIVER_LOG") != NULL && i % 30u == 0)
			g_print ("%s %5.1f at %5.1f right %5.2f goal %5.1f is %5.1f steer %5.2f thr %.2f brk %.2f gear %d rpm %.0f state %d\n", name, i / 60.0, reading.distance, reading.right, reading.goal,
			         is.speed, hands.steer, hands.throttle, hands.brake, is.gear, is.rpm, (gint) reading.state);
		/* it begins beside a racing line */
		if (i > 60u * 8u)
			out->off = MAX (out->off, fabs (reading.right));
		out->fastest = MAX (out->fastest, is.speed);
		out->jerks += fabs (hands.steer - before);
		before = hands.steer;
		if (reading.laps > laps)
		{
			laps = reading.laps;
			out->time = i / 60.0 - last;
			last = i / 60.0;
		}
	}
	g_test_message ("%s: round in %.1f s (%.1f planned), at most %.2f m beside its line, up to %.1f m/s, wheel %.2f a second", name, out->time,
	                lrg_drive_line_get_time (lrg_motor_driver_get_line (driver)), out->off, out->fastest, out->jerks * 60.0 / i);
	out->jerks *= 60.0 / i;
	g_assert_cmpuint (laps, ==, 2u);
	drop (&rig);
	g_object_unref (field.world);
}

/* every car gets round, calmly, on its line */
static void
test_laps (void)
{
	static const gchar *const names[] = { "hatchback", "coupe", "offroader", "truck6x6" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autoptr(LrgDriveLine) course = make_course (8.0);
		LrgMotorDriverSpec      spec;
		Lap                     done;

		lrg_motor_driver_spec_init (&spec);
		lap (names[i], course, &spec, 1.0, &done);
		g_assert_cmpfloat (done.off, <, 1.0);
		g_assert_cmpfloat (done.jerks, <, 0.6);
	}
}

/* close to what the tires hold, on the racing line */
static void
test_race (void)
{
	static const struct { const gchar *name; gdouble aside, faster; } cars[] = { { "hatchback", 7.0, 4.0 }, { "coupe", 8.0, 6.0 } };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cars); i++)
	{
		g_autoptr(LrgDriveLine) course = make_course (10.0);
		g_autoptr(LrgDriveLine) race = lrg_drive_line_new_racing (course, 1.6);
		LrgMotorDriverSpec      spec;
		Lap                     calm, fast;

		lrg_motor_driver_spec_init (&spec);
		lap (cars[i].name, course, &spec, 1.0, &calm);
		spec.aside = cars[i].aside;
		spec.faster = cars[i].faster;
		spec.slower = 7.5;
		spec.most = 60.0;
		lap (cars[i].name, race, &spec, 1.0, &fast);
		g_assert_cmpfloat (fast.time, <, 0.7 * calm.time);
		/* the racing line has 1.6 m to the edge */
		g_assert_cmpfloat (fast.off, <, 1.6);
	}
}

/* a slide through a hairpin: sideways, on its line, and straight again behind it */
static void
test_drift (void)
{
	static const gdouble radii[] = { 20.0, 25.0, 32.0 };
	guint                k, turn;

	for (k = 0; k < G_N_ELEMENTS (radii); k++)
		for (turn = 0; turn < 2u; turn++)
		{
			const gdouble             r = radii[k], side = turn == 0 ? -1.0 : 1.0;
			g_autoptr(LrgDriveLine)   line = NULL;
			g_autoptr(LrgMotorDriver) driver = NULL;
			LrgMotorDriverSpec        spec;
			LrgMotorDriverReading     reading;
			LrgDriveAidsSpec          aids;
			gfloat                    points[3 * 24];
			Field                     field;
			Rig                       rig;
			guint                     i, n = 0, bends = 0, slides = 0, spun = 0;
			gdouble                   off = 0.0, sum = 0.0;

			memset (points, 0, sizeof points);
			for (i = 0; i < 4; i++, n++)
				points[3 * n] = 15.0f * (gfloat) i;
			for (i = 0; i <= 8; i++, n++)
			{
				points[3 * n] = (gfloat) (60.0 + r * sin (G_PI * i / 8.0));
				points[3 * n + 2] = (gfloat) (side * r * (1.0 - cos (G_PI * i / 8.0)));
			}
			for (i = 1; i < 4; i++, n++)
			{
				points[3 * n] = 60.0f - 15.0f * (gfloat) i;
				points[3 * n + 2] = (gfloat) (side * 2.0 * r);
			}
			for (i = 0; i < 8; i++, n++)
			{
				points[3 * n] = (gfloat) (-r * sin (G_PI * i / 8.0));
				points[3 * n + 2] = (gfloat) (side * r * (1.0 + cos (G_PI * i / 8.0)));
			}
			line = lrg_drive_line_new (points, 3u * n, TRUE, 14.0, NULL);
			lrg_motor_driver_spec_init (&spec);
			spec.aside = 7.0;
			spec.faster = 5.0;
			spec.slower = 6.0;
			spec.most = 16.0;
			driver = lrg_motor_driver_new (&spec, NULL);
			lrg_motor_driver_set_line (driver, line);
			lrg_motor_driver_set_job (driver, LRG_MOTOR_DRIVER_JOB_DRIFT);
			make_field (&field);
			put (&field, &rig, "coupe", 0.0, 0.0, 0.0);
			lrg_drive_aids_spec_init (&aids, FALSE);
			g_assert_true (lrg_drive_aids_set_spec (lrg_motor_vehicle_get_aids (rig.vehicle), &aids, NULL));
			for (i = 0; i < 60u * 45u; i++)
			{
				LrgDriveLinePoint place;
				gfloat            v[3], q[4];
				gdouble           way[2], slip;

				use (&rig, driver);
				step (&field);
				lrg_motor_driver_read (driver, &reading);
				if (g_getenv ("DRIVER_LOG") != NULL && i % 15u == 0)
				{
					LrgMotorControls hands;
					LrgMotorReading  car;
					gfloat           spin[3];

					lrg_motor_vehicle_get_controls (rig.vehicle, &hands);
					lrg_motor_vehicle_read (rig.vehicle, &car);
					g_assert_true (lrg_dynamics_world_get_angular_velocity (field.world, rig.body, spin, NULL));
					g_print ("d %5.2f at %5.1f right %5.2f goal %4.1f is %4.1f steer %5.2f thr %.2f brk %.2f hand %.0f turn %5.2f gear %d rpm %.0f\n", i / 60.0, reading.distance, reading.right, reading.goal,
					         car.speed, hands.steer, hands.throttle, hands.brake, hands.hand_brake, -(gdouble) spin[1], car.gear, car.rpm);
				}
				if (i < 60u * 10u)
					continue;
				lrg_drive_line_sample (line, reading.distance, &place);
				g_assert_true (lrg_dynamics_world_get_linear_velocity (field.world, rig.body, v, NULL));
				g_assert_true (lrg_dynamics_world_get_orientation (field.world, rig.body, q, NULL));
				way[0] = 1.0 - 2.0 * (gdouble) (q[1] * q[1] + q[2] * q[2]);
				way[1] = 2.0 * (gdouble) (q[0] * q[2] - q[1] * q[3]);
				slip = -side * atan2 (-(gdouble) v[0] * way[1] + (gdouble) v[2] * way[0], (gdouble) v[0] * way[0] + (gdouble) v[2] * way[1]);
				off = MAX (off, fabs (reading.right));
				spun += fabs (slip) > 1.2;
				/* the middle of the bends */
				if (fabs (place.position[2] - side * r) < 0.75 * r)
				{
					bends++;
					slides += slip > 0.3;
					sum += slip;
				}
			}
			g_test_message ("radius %.0f to the %s: %.0f degrees sideways for %.0f %% of the bends, at most %.1f m off, %u steps spun, %u rounds", r, turn == 0 ? "left" : "right",
			                sum / MAX (bends, 1u) * 57.3, 100.0 * slides / MAX (bends, 1u), off, spun, reading.laps);
			g_assert_cmpuint (spun, ==, 0);
			g_assert_cmpfloat (off, <, 6.5);
			g_assert_cmpuint (bends, >, 500u);
			g_assert_cmpfloat ((gdouble) slides / bends, >, 0.75);
			g_assert_cmpuint (reading.laps, >, 1u);
			drop (&rig);
			g_object_unref (field.world);
		}
}

/* three in a row: the first one stops, waits and goes on, and nobody touches */
static void
test_convoy (void)
{
	static const gchar *const names[3] = { "truck6x6", "offroader", "hatchback" };
	static const gfloat       points[] = { -60, 0, 0, 100, 0, 0, 200, 0, 30, 300, 0, 30, 500, 0, 0 };
	g_autoptr(LrgDriveLine)   line = lrg_drive_line_new (points, G_N_ELEMENTS (points), FALSE, 8.0, NULL);
	LrgMotorDriver           *drivers[3];
	LrgMotorDriverReading     is[3];
	LrgMotorDriverSpec        spec;
	Field                     field;
	Rig                       rigs[3];
	gdouble                   least = 1e9, waits = 1e9;
	gboolean                  waited = FALSE;
	guint                     creeps = 0;
	guint                     i, k;

	make_field (&field);
	memset (is, 0, sizeof is);
	lrg_motor_driver_spec_init (&spec);
	for (k = 0; k < 3; k++)
	{
		put (&field, &rigs[k], names[k], -12.0 * k, 0.0, 0.0);
		spec.most = k == 0 ? 12.0 : 25.0;
		drivers[k] = lrg_motor_driver_new (&spec, NULL);
		lrg_motor_driver_set_line (drivers[k], line);
		lrg_motor_driver_set_job (drivers[k], LRG_MOTOR_DRIVER_JOB_FOLLOW);
	}
	for (i = 0; i < 60u * 100u; i++)
	{
		/* a gate that is shut for a while */
		lrg_motor_driver_set_ahead (drivers[0], i > 60u * 10u && i < 60u * 40u ? 200.0 - MAX (is[0].distance, 0.0) : -1.0, 0.0);
		for (k = 0; k < 3; k++)
		{
			if (k > 0 && i > 0)
			{
				LrgMotorReading ahead;

				/* 5 m from the middle of one to that of the other are cars */
				lrg_motor_vehicle_read (rigs[k - 1].vehicle, &ahead);
				lrg_motor_driver_set_ahead (drivers[k], MAX (is[k - 1].distance - is[k].distance - 5.0, 0.0), ahead.speed);
				least = MIN (least, is[k - 1].distance - is[k].distance - 5.0);
			}
			use (&rigs[k], drivers[k]);
			/* who waits stands on the brake, and does not creep up by the hand's breadth */
			if (i > 60u * 32u && i < 60u * 39u)
			{
				LrgMotorControls hands;

				lrg_motor_vehicle_get_controls (rigs[k].vehicle, &hands);
				creeps += hands.throttle > 0.0 || hands.brake <= 0.0 ? 1u : 0u;
			}
		}
		step (&field);
		for (k = 0; k < 3; k++)
			lrg_motor_driver_read (drivers[k], &is[k]);
		if (g_getenv ("DRIVER_LOG") != NULL && i % 60u == 0)
		{
			LrgMotorControls hands;
			LrgMotorReading  car;

			lrg_motor_vehicle_get_controls (rigs[0].vehicle, &hands);
			lrg_motor_vehicle_read (rigs[0].vehicle, &car);
			g_print ("truck thr %.2f brk %.2f is %.2f gear %d rpm %.0f low %d\n", hands.throttle, hands.brake, car.speed, car.gear, car.rpm, lrg_motor_vehicle_get_low (rigs[0].vehicle));
			g_print ("c %3u: %5.1f %5.1f %5.1f goal %4.1f %4.1f %4.1f state %d %d %d\n", i / 60u, is[0].distance, is[1].distance, is[2].distance, is[0].goal, is[1].goal, is[2].goal, (gint) is[0].state, (gint) is[1].state, (gint) is[2].state);
		}
		if (i == 60u * 39u)
		{
			waited = is[0].state == LRG_MOTOR_DRIVER_STATE_WAITS && is[1].state == LRG_MOTOR_DRIVER_STATE_WAITS && is[2].state == LRG_MOTOR_DRIVER_STATE_WAITS;
			waits = is[1].distance - is[2].distance - 5.0;
		}
	}
	g_test_message ("least gap %.1f m, %.1f m while they wait; at the end %.0f, %.0f and %.0f m of %.0f", least, waits, is[0].distance, is[1].distance, is[2].distance, lrg_drive_line_get_length (line));
	g_assert_cmpfloat (least, >, 2.0);
	g_assert_true (waited);
	g_assert_cmpuint (creeps, ==, 0);
	g_assert_cmpfloat (waits, <, 9.0);
	g_assert_cmpint (is[0].state, ==, LRG_MOTOR_DRIVER_STATE_ARRIVED);
	g_assert_cmpfloat (is[2].distance, >, is[0].distance - 40.0);
	for (k = 0; k < 3; k++)
	{
		g_object_unref (drivers[k]);
		drop (&rigs[k]);
	}
	g_object_unref (field.world);
}

/* snow: a driver who knows of it gets round */
static void
test_slippery (void)
{
	g_autoptr(LrgDriveLine) course = make_course (8.0);
	LrgMotorDriverSpec      spec;
	Lap                     done;

	lrg_motor_driver_spec_init (&spec);
	spec.aside = 1.4;
	spec.faster = 1.2;
	spec.slower = 1.4;
	spec.most = 15.0;
	lap ("hatchback", course, &spec, 0.25, &done);
	g_assert_cmpfloat (done.off, <, 1.2);
}

static void
park (const gchar *name,
      gdouble      yaw)
{
	/* out of a lane and round into a gap on the left of who drives backward */
	static const gfloat       points[] = { 0, 0, 0, -6, 0, 0, -12, 0, 1.5f, -17, 0, 6, -19, 0, 12, -19, 0, 22 };
	g_autoptr(LrgDriveLine)   line = lrg_drive_line_new (points, G_N_ELEMENTS (points), FALSE, 4.0, NULL);
	g_autoptr(LrgMotorDriver) driver = NULL;
	LrgMotorDriverSpec        spec;
	LrgMotorDriverReading     reading;
	Field                     field;
	Rig                       rig;
	gfloat                    at[3], v[3];
	gdouble                   off = 0.0;
	guint                     i;

	lrg_motor_driver_spec_init (&spec);
	driver = lrg_motor_driver_new (&spec, NULL);
	lrg_motor_driver_set_line (driver, line);
	lrg_motor_driver_set_job (driver, LRG_MOTOR_DRIVER_JOB_REVERSE);
	make_field (&field);
	put (&field, &rig, name, 1.3, 0.0, yaw);
	for (i = 0; i < 60u * 60u; i++)
	{
		use (&rig, driver);
		step (&field);
		lrg_motor_driver_read (driver, &reading);
		if (g_getenv ("DRIVER_LOG") != NULL && i % 30u == 0)
		{
			LrgMotorControls hands;
			LrgMotorReading  car;

			lrg_motor_vehicle_get_controls (rig.vehicle, &hands);
			lrg_motor_vehicle_read (rig.vehicle, &car);
			g_print ("p %5.2f at %5.1f right %5.2f goal %4.1f is %4.1f steer %5.2f thr %.2f state %d gear %d\n", i / 60.0, reading.distance, reading.right, reading.goal, car.speed, hands.steer, hands.throttle, (gint) reading.state, car.gear);
		}
		if (reading.distance > 4.0)
			off = MAX (off, fabs (reading.right));
	}
	g_assert_true (lrg_dynamics_world_get_position (field.world, rig.body, at, NULL));
	g_assert_true (lrg_dynamics_world_get_linear_velocity (field.world, rig.body, v, NULL));
	g_test_message ("%s parks at %.2f %.2f, at most %.2f m off", name, (gdouble) at[0], (gdouble) at[2], off);
	g_assert_cmpint (reading.state, ==, LRG_MOTOR_DRIVER_STATE_ARRIVED);
	g_assert_cmpfloat (off, <, 0.6);
	g_assert_cmpfloat (fabs ((gdouble) v[0]) + fabs ((gdouble) v[2]), <, 0.02);
	drop (&rig);
	g_object_unref (field.world);
}

static void
test_reverse (void)
{
	park ("hatchback", 0.0);
	park ("hatchback", 0.15);
	park ("truck6x4", 0.0);
}

/* backing a semi-trailer, and one on a drawbar far behind the axles of its truck, round a bend
 * and to a ramp */
static void
test_trailer (void)
{
	static const struct { const gchar *truck, *trailer; } pairs[] = { { "truck6x4", "trailer-semi" }, { "truck6x6", "trailer-drawbar" } };
	static const struct { const gchar *name; gfloat points[18]; gdouble yaw; gdouble most; } ways[] = {
		{ "straight", { -13, 0, 0, -30, 0, 0, -45, 0, 0, -60, 0, 0, -75, 0, 0, -90, 0, 0 }, 0.0, 0.5 },
		{ "beside", { -13, 0, 0, -30, 0, 1, -45, 0, 3, -60, 0, 4, -75, 0, 4, -90, 0, 4 }, 0.0, 0.8 },
		{ "bend", { -13, 0, 0, -30, 0, 0, -47, 0, 5, -59, 0, 17, -64, 0, 34, -64, 0, 60 }, 0.0, 1.5 },
		{ "crooked", { -13, 0, 0, -30, 0, 0, -45, 0, 0, -60, 0, 0, -75, 0, 0, -90, 0, 0 }, 0.35, 1.5 }
	};
	guint all;

	for (all = 0; all < G_N_ELEMENTS (pairs) * G_N_ELEMENTS (ways); all++)
	{
		const guint               k = all % G_N_ELEMENTS (ways), pair = all / G_N_ELEMENTS (ways);
		g_autoptr(LrgDriveLine)   line = lrg_drive_line_new (ways[k].points, 18, FALSE, 5.0, NULL);
		g_autoptr(LrgMotorDriver) driver = NULL;
		g_autoptr(LrgCoupling)    coupling = NULL;
		g_autoptr(GError)         error = NULL;
		LrgMotorDriverSpec        spec;
		LrgMotorDriverReading     reading;
		LrgCouplingSpec           joint;
		LrgCouplingKind           kind;
		Field                     field;
		Rig                       truck, trailer;
		gfloat                    ball[3], pin[3];
		gdouble                   off = 0.0, fold = 0.0;
		guint                     i, shunts = 0;

		make_field (&field);
		put (&field, &truck, pairs[pair].truck, 0.0, 0.0, ways[k].yaw);
		g_assert_true (lrg_motor_vehicle_def_get_tows (truck.def, ball, &kind));
		put (&field, &trailer, pairs[pair].trailer, 0.0, 0.0, 0.0);
		g_assert_true (lrg_motor_vehicle_def_get_towed (trailer.def, pin, &joint));
		{
			/* so that the pin is over the plate */
			const gfloat at[3] = { (gfloat) (cos (ways[k].yaw) * (gdouble) ball[0]) - pin[0], 0.0f, (gfloat) (sin (ways[k].yaw) * (gdouble) ball[0]) };

			g_assert_true (lrg_dynamics_world_set_pose (field.world, trailer.body, at, trailer.q, NULL));
			lrg_motor_vehicle_settle (trailer.vehicle);
		}
		lrg_motor_vehicle_set_feels_others (truck.vehicle, TRUE);
		lrg_motor_vehicle_set_feels_others (trailer.vehicle, TRUE);
		coupling = lrg_coupling_new (&joint, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_coupling_lock (coupling, field.world, truck.body, ball, trailer.body, pin, &error));
		g_assert_no_error (error);
		lrg_motor_driver_spec_init (&spec);
		driver = lrg_motor_driver_new (&spec, NULL);
		lrg_motor_driver_set_line (driver, line);
		lrg_motor_driver_set_trailer (driver, trailer.vehicle, (gdouble) ball[0], (gdouble) pin[0]);
		lrg_motor_driver_set_job (driver, LRG_MOTOR_DRIVER_JOB_REVERSE);
		for (i = 0; i < 60u * 150u; i++)
		{
			LrgMotorControls hands, led;

			use (&truck, driver);
			lrg_motor_vehicle_get_controls (truck.vehicle, &hands);
			memset (&led, 0, sizeof led);
			lrg_coupling_step (coupling, hands.brake, hands.hand_brake, (gdouble) STEP);
			led.brake = lrg_coupling_get_brake (coupling);
			lrg_motor_vehicle_set_controls (trailer.vehicle, &led);
			step (&field);
			lrg_motor_driver_read (driver, &reading);
			if (g_getenv ("DRIVER_LOG") != NULL && i % 60u == 0)
				g_print ("%s %3u at %5.1f right %5.2f fold %5.2f steer %5.2f state %d goal %.1f\n", ways[k].name, i / 60u, reading.distance, reading.right, reading.fold, hands.steer, (gint) reading.state, reading.goal);
			if (reading.distance > 15.0)
				off = MAX (off, fabs (reading.right));
			fold = MAX (fold, fabs (reading.fold));
			shunts += reading.state == LRG_MOTOR_DRIVER_STATE_SHUNTS;
			if (reading.state == LRG_MOTOR_DRIVER_STATE_ARRIVED)
				break;
		}
		g_test_message ("%s: at the ramp after %.0f s, at most %.2f m off, folded %.0f degrees at most, %u steps ahead", ways[k].name, i / 60.0, off, fold * 57.3, shunts);
		g_assert_cmpint (reading.state, ==, LRG_MOTOR_DRIVER_STATE_ARRIVED);
		g_assert_cmpfloat (fabs (reading.right), <, 0.5);
		g_assert_cmpfloat (off, <, ways[k].most);
		g_assert_cmpfloat (fold, <, 1.0);
		drop (&truck);
		drop (&trailer);
		g_clear_object (&coupling);
		g_object_unref (field.world);
	}
}

/* no grip at all: it locks, rocks, and gives up at last */
static void
test_stuck (void)
{
	static const gfloat       points[] = { 0, 0, 0, 100, 0, 0 };
	g_autoptr(LrgDriveLine)   line = lrg_drive_line_new (points, 6, FALSE, 8.0, NULL);
	g_autoptr(LrgMotorDriver) driver = NULL;
	LrgMotorDriverSpec        spec;
	LrgMotorDriverReading     reading;
	Field                     field;
	Rig                       rig;
	gboolean                  locked = FALSE, freed = FALSE;
	guint                     i;

	lrg_motor_driver_spec_init (&spec);
	spec.tries = 2u;
	driver = lrg_motor_driver_new (&spec, NULL);
	lrg_motor_driver_set_line (driver, line);
	lrg_motor_driver_set_job (driver, LRG_MOTOR_DRIVER_JOB_FOLLOW);
	make_field (&field);
	field.friction = 0.002;
	put (&field, &rig, "offroader", 0.0, 0.0, 0.0);
	(void) lrg_motor_vehicle_set_locked (rig.vehicle, 0, FALSE);
	(void) lrg_motor_vehicle_set_locked (rig.vehicle, 1, FALSE);
	for (i = 0; i < 60u * 60u; i++)
	{
		use (&rig, driver);
		step (&field);
		lrg_motor_driver_read (driver, &reading);
		locked = locked || lrg_motor_vehicle_get_low (rig.vehicle);
		freed = freed || reading.state == LRG_MOTOR_DRIVER_STATE_FREES;
	}
	g_assert_true (locked);
	g_assert_true (freed);
	g_assert_cmpint (reading.state, ==, LRG_MOTOR_DRIVER_STATE_STUCK);
	/* a new line, and it tries again */
	field.friction = 1.0;
	lrg_motor_driver_set_line (driver, line);
	for (i = 0; i < 60u * 10u; i++)
	{
		use (&rig, driver);
		step (&field);
	}
	lrg_motor_driver_read (driver, &reading);
	g_assert_cmpfloat (reading.distance, >, 40.0);
	g_assert_false (lrg_motor_vehicle_get_low (rig.vehicle));
	drop (&rig);
	g_object_unref (field.world);
}

/* it is drawn back, by a hill or a strap: it brakes first, and then goes ahead */
static void
test_rolls_back (void)
{
	static const gfloat       points[] = { -50, 0, 0, 100, 0, 0 };
	const gfloat              back[3] = { -2.0f, 0.0f, 0.0f };
	g_autoptr(LrgDriveLine)   line = lrg_drive_line_new (points, 6, FALSE, 8.0, NULL);
	g_autoptr(LrgMotorDriver) driver = NULL;
	LrgMotorDriverSpec        spec;
	LrgMotorControls          hands;
	LrgMotorReading           car;
	Field                     field;
	Rig                       rig;
	gdouble                   goes = 0.0;
	guint                     i;

	lrg_motor_driver_spec_init (&spec);
	driver = lrg_motor_driver_new (&spec, NULL);
	lrg_motor_driver_set_line (driver, line);
	lrg_motor_driver_set_job (driver, LRG_MOTOR_DRIVER_JOB_FOLLOW);
	make_field (&field);
	put (&field, &rig, "truck6x6", 0.0, 0.0, 0.0);
	g_assert_true (lrg_dynamics_world_set_linear_velocity (field.world, rig.body, back, NULL));
	for (i = 0; i < 60u * 5u; i++)
	{
		use (&rig, driver);
		lrg_motor_vehicle_get_controls (rig.vehicle, &hands);
		lrg_motor_vehicle_read (rig.vehicle, &car);
		if (i == 5u)
		{
			g_assert_cmpfloat (hands.brake, >, 0.2);
			g_assert_cmpfloat (hands.throttle, ==, 0.0);
		}
		step (&field);
		goes = i > 120u ? MIN (goes, car.speed) : 0.0;
	}
	g_assert_cmpfloat (goes, >, -0.31);
	g_assert_cmpfloat (car.speed, >, 1.0);
	drop (&rig);
	g_object_unref (field.world);
}

/* saved and loaded in the middle of it, another driver goes on alike to the bit */
static void
test_state (void)
{
	g_autoptr(LrgDriveLine)   course = make_course (8.0);
	g_autoptr(LrgStateBuffer) kept = lrg_state_buffer_new ();
	g_autoptr(LrgMotorDriver) first = NULL;
	g_autoptr(LrgMotorDriver) second = NULL;
	g_autoptr(GError)         error = NULL;
	LrgMotorDriverSpec        spec;
	Field                     field;
	Rig                       rig;
	gsize                     size, cut;
	guint                     i;

	lrg_motor_driver_spec_init (&spec);
	first = lrg_motor_driver_new (&spec, NULL);
	second = lrg_motor_driver_new (&spec, NULL);
	lrg_motor_driver_set_line (first, course);
	lrg_motor_driver_set_line (second, course);
	lrg_motor_driver_set_job (first, LRG_MOTOR_DRIVER_JOB_FOLLOW);
	make_field (&field);
	put (&field, &rig, "hatchback", 0.0, 0.0, 0.0);
	for (i = 0; i < 600; i++)
	{
		use (&rig, first);
		step (&field);
	}
	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (first)), ==, "motor-driver");
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (first), kept);
	lrg_state_buffer_rewind (kept);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (second), kept, &error));
	g_assert_no_error (error);
	for (i = 0; i < 1200; i++)
	{
		LrgMotorControls a, b;
		LrgGearboxMode   mode;

		memset (&a, 0, sizeof a);
		memset (&b, 0, sizeof b);
		a.ignition = b.ignition = TRUE;
		g_assert_true (lrg_motor_driver_step (first, rig.vehicle, (gdouble) STEP, &a, &mode));
		g_assert_true (lrg_motor_driver_step (second, rig.vehicle, (gdouble) STEP, &b, NULL));
		g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
		lrg_motor_vehicle_set_controls (rig.vehicle, &a);
		step (&field);
	}
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (first)), ==, lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (second)));

	/* damaged ones change nothing */
	size = lrg_state_buffer_get_size (kept);
	for (cut = 0; cut < size; cut++)
	{
		const guint64             before = lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (second));
		g_autofree guint8        *bytes = (guint8 *) g_memdup2 (lrg_state_buffer_get_data (kept, NULL), size);
		g_autoptr(LrgStateBuffer) half = lrg_state_buffer_new_from_data (bytes, cut);
		g_autoptr(LrgStateBuffer) wrong = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (second), half, NULL));
		bytes[cut] = 0xff;
		wrong = lrg_state_buffer_new_from_data (bytes, size);
		if (!lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (second), wrong, &error))
		{
			if (cut < 4)
				g_assert_error (error, LRG_MOTOR_DRIVER_ERROR, LRG_MOTOR_DRIVER_ERROR_STATE);
			g_clear_error (&error);
			g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (second)), ==, before);
		}
		else
			g_assert_cmpuint (cut, >=, 4);
	}
	drop (&rig);
	g_object_unref (field.world);
}

static void
test_spec (void)
{
	g_autoptr(LrgMotorDriver) driver = NULL;
	g_autoptr(LrgDriveLine)   course = make_course (8.0);
	LrgMotorDriverSpec        good, bad, is;
	gdouble                  *parts[7];
	guint                     i;

	lrg_motor_driver_spec_init (&good);
	g_assert_true (lrg_motor_driver_spec_check (&good, NULL));
	driver = lrg_motor_driver_new (&good, NULL);
	parts[0] = &bad.aside;
	parts[1] = &bad.faster;
	parts[2] = &bad.slower;
	parts[3] = &bad.most;
	parts[4] = &bad.backward;
	parts[5] = &bad.gap;
	parts[6] = &bad.headway;
	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		g_autoptr(GError) error = NULL;

		bad = good;
		*parts[i] = i % 2u == 0 ? NAN : -1.0;
		g_assert_false (lrg_motor_driver_set_spec (driver, &bad, &error));
		g_assert_error (error, LRG_MOTOR_DRIVER_ERROR, LRG_MOTOR_DRIVER_ERROR_SPEC);
		g_assert_null (lrg_motor_driver_new (&bad, NULL));
	}
	lrg_motor_driver_get_spec (driver, &is);
	g_assert_cmpfloat (is.aside, ==, good.aside);
	/* the line is planned anew */
	g_assert_null (lrg_motor_driver_get_line (driver));
	lrg_motor_driver_set_line (driver, course);
	good.most = 5.0;
	g_assert_true (lrg_motor_driver_set_spec (driver, &good, NULL));
	g_assert_cmpfloat (lrg_drive_line_get_time (lrg_motor_driver_get_line (driver)), >, lrg_drive_line_get_length (course) / 5.01);
	g_assert_cmpint (lrg_motor_driver_get_job (driver), ==, LRG_MOTOR_DRIVER_JOB_REST);
	lrg_motor_driver_set_job (driver, LRG_MOTOR_DRIVER_JOB_DRIFT);
	g_assert_cmpint (lrg_motor_driver_get_job (driver), ==, LRG_MOTOR_DRIVER_JOB_DRIFT);
	g_assert_true (g_type_is_a (LRG_TYPE_MOTOR_DRIVER_JOB, G_TYPE_ENUM));
	g_assert_true (g_type_is_a (LRG_TYPE_MOTOR_DRIVER_STATE, G_TYPE_ENUM));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	if (g_getenv ("LRG_VEHICLE_PATH") == NULL)
		(void) g_setenv ("LRG_VEHICLE_PATH", "../data/vehicles", TRUE);
	g_test_add_func ("/ai-driver/laps", test_laps);
	g_test_add_func ("/ai-driver/race", test_race);
	g_test_add_func ("/ai-driver/drift", test_drift);
	g_test_add_func ("/ai-driver/convoy", test_convoy);
	g_test_add_func ("/ai-driver/slippery", test_slippery);
	g_test_add_func ("/ai-driver/reverse", test_reverse);
	g_test_add_func ("/ai-driver/trailer", test_trailer);
	g_test_add_func ("/ai-driver/stuck", test_stuck);
	g_test_add_func ("/ai-driver/rolls-back", test_rolls_back);
	g_test_add_func ("/ai-driver/state", test_state);
	g_test_add_func ("/ai-driver/spec", test_spec);
	return g_test_run ();
}
