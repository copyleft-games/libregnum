/* test-vehicle-soil.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMotorVehicle on an LrgGround: it stands, drives, digs in, and goes on from a save.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define G 9.80665
#define STEP (1.0f / 60.0f)

typedef struct
{
	guint   soil;
	gdouble thickness;
	gdouble rises;         /* by m along x */
} Place;

typedef struct
{
	LrgDynamicsWorld *world;
	LrgMotorVehicle  *car;
	LrgGround        *ground;
	Place             place;
	guint             body;
} Rig;

static void
cover (gdouble         x,
       gdouble         z,
       LrgGroundCover *out,
       gpointer        user_data)
{
	const Place *place = user_data;

	(void) z;
	out->surface = place->rises * x;
	out->n_layers = place->thickness > 0.0 ? 1 : 0;
	out->soils[0] = place->soil;
	out->thickness[0] = place->thickness;
}

static void
say_soil (LrgMotorVehicle *vehicle,
          const LrgRayHit *hit,
          LrgMotorGround  *ground,
          gpointer         user_data)
{
	(void) vehicle;
	(void) hit;
	ground->soil = user_data;
}

static void
start (Rig                 *rig,
       gboolean             all,
       guint                soil,
       gdouble              thickness,
       gdouble              rises,
       gdouble              pressure)
{
	const gfloat               gravity[3] = { 0.0f, (gfloat) -G, 0.0f };
	gfloat                     normal[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat               at[3] = { 0.0f, 0.02f, 0.0f }, centre[3] = { 0.0f, 0.55f, 0.0f };
	gfloat                     turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat                     corners[24], inertia[9] = { 0.0f };
	g_autoptr(LrgPhysicsShape) shape = NULL;
	g_autoptr(GError)          error = NULL;
	LrgMotorVehicleSpec        spec;
	guint                      i, plane;
	const gdouble              tilt = atan (rises);

	memset (rig, 0, sizeof *rig);
	rig->place.soil = soil;
	rig->place.thickness = thickness;
	rig->place.rises = rises;
	lrg_motor_vehicle_spec_init (&spec);
	lrg_gearbox_spec_init (&spec.gearbox, LRG_GEARBOX_KIND_AUTOMATIC);
	lrg_gearbox_spec_fit (&spec.gearbox, &spec.engine);
	/* driven at the rear, or at both with all of it locked */
	spec.axles[0].driven = all;
	spec.axles[1].driven = TRUE;
	spec.axles[0].ratio = spec.axles[1].ratio = MAX (spec.axles[0].ratio, spec.axles[1].ratio);
	if (all)
	{
		spec.centre.kind = LRG_MOTOR_SPLIT_LOCKED;
		spec.axles[0].sharing.kind = spec.axles[1].sharing.kind = LRG_MOTOR_SPLIT_LOCKED;
	}
	rig->world = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_set_gravity (rig->world, gravity, NULL));
	normal[0] = (gfloat) -sin (tilt);
	normal[1] = (gfloat) cos (tilt);
	turn[2] = (gfloat) sin (0.5 * tilt);
	turn[3] = (gfloat) cos (0.5 * tilt);
	g_assert_true (lrg_dynamics_world_add_plane (rig->world, normal, 0.0f, &plane, NULL));
	for (i = 0; i < 8; i++)
	{
		corners[3 * i] = (i & 1) != 0 ? 1.9f : -1.9f;
		corners[3 * i + 1] = (i & 2) != 0 ? 1.5f : 0.6f;
		corners[3 * i + 2] = (i & 4) != 0 ? 0.8f : -0.8f;
	}
	shape = lrg_physics_shape_new_convex_hull (corners, 24, 0, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_dynamics_world_add_body (rig->world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 1300.0f, at, turn, &rig->body, &error));
	inertia[0] = 500.0f;
	inertia[4] = inertia[8] = 2200.0f;
	g_assert_true (lrg_dynamics_world_set_mass_properties (rig->world, rig->body, 1300.0f, centre, inertia, &error));
	rig->car = lrg_motor_vehicle_new (&spec, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_motor_vehicle_attach (rig->car, rig->world, rig->body, &error));
	rig->ground = lrg_ground_new (0.1);
	for (i = LRG_GROUND_SOIL_SAND; i <= LRG_GROUND_SOIL_SNOW; i++)
	{
		LrgGroundSoil it;

		lrg_ground_soil_init (&it, i);
		g_assert_true (lrg_ground_add_soil (rig->ground, &it, NULL, NULL));
	}
	lrg_ground_set_cover_func (rig->ground, cover, &rig->place, NULL);
	lrg_motor_vehicle_set_ground_func (rig->car, say_soil, rig->ground, NULL);
	g_assert_true (lrg_motor_vehicle_start (rig->car));
	lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (rig->car), LRG_GEARBOX_MODE_DRIVE);
	if (pressure > 0.0)
		for (i = 0; i < 4; i++)
			g_assert_true (lrg_tire_set_pressure (lrg_motor_vehicle_get_tire (rig->car, i / 2, i % 2), pressure));
}

static void
end (Rig *rig)
{
	g_clear_object (&rig->car);
	g_clear_object (&rig->world);
	g_clear_object (&rig->ground);
}

static void
go (Rig    *rig,
    gdouble seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
	{
		g_assert_true (lrg_dynamics_world_step (rig->world, STEP, NULL, NULL));
		lrg_ground_step (rig->ground, STEP);
	}
}

static void
hold (Rig    *rig,
      gdouble throttle,
      gdouble brake)
{
	LrgMotorControls controls;

	memset (&controls, 0, sizeof controls);
	controls.ignition = TRUE;
	controls.throttle = throttle;
	controls.brake = brake;
	lrg_motor_vehicle_set_controls (rig->car, &controls);
}

static gdouble
where (Rig *rig)
{
	gfloat place[3];

	g_assert_true (lrg_dynamics_world_get_position (rig->world, rig->body, place, NULL));
	return place[0];
}

/* The hard floor under no soil is the plane that is hit: the same car either way. */
static void
test_hard (void)
{
	Rig             a, b;
	LrgMotorReading one, two;

	start (&a, FALSE, 0, 0.0, 0.0, 0.0);
	start (&b, FALSE, 0, 0.0, 0.0, 0.0);
	lrg_motor_vehicle_set_ground_func (b.car, NULL, NULL, NULL);
	hold (&a, 0.6, 0.0);
	hold (&b, 0.6, 0.0);
	go (&a, 4.0);
	go (&b, 4.0);
	lrg_motor_vehicle_read (a.car, &one);
	lrg_motor_vehicle_read (b.car, &two);
	g_test_message ("%.2f m/s on the floor of a ground, %.2f on a plane", one.speed, two.speed);
	g_assert_cmpfloat (two.speed, >, 5.0);
	g_assert_cmpfloat_with_epsilon (one.speed, two.speed, 0.03 * two.speed);
	g_assert_cmpuint (lrg_ground_get_n_tiles (a.ground), ==, 0);
	end (&a);
	end (&b);
}

/* It comes to rest and bears its weight, on every soil, and stays where it is on a slope. */
static void
test_stands (void)
{
	guint soil;

	for (soil = LRG_GROUND_SOIL_SAND; soil <= LRG_GROUND_SOIL_SNOW; soil++)
	{
		Rig     rig;
		gdouble load = 0.0, sunk = 0.0, before, moved;
		guint   i;

		start (&rig, FALSE, soil, 0.5, 0.1, 0.0);
		hold (&rig, 0.0, 1.0);
		go (&rig, 4.0);
		before = where (&rig);
		go (&rig, 4.0);
		moved = where (&rig) - before;
		for (i = 0; i < 4; i++)
		{
			LrgMotorWheel wheel;

			g_assert_true (lrg_motor_vehicle_get_wheel (rig.car, i / 2, i % 2, &wheel));
			load += wheel.load;
			sunk += 0.25 * (rig.place.rises * wheel.contact[0] - wheel.contact[1]);
			g_assert_cmpuint (wheel.soil, <=, LRG_GROUND_SOIL_SNOW);
		}
		g_test_message ("soil %u: %.0f mm deep, bears %.0f N, crept %.1f mm in 4 s", soil, 1e3 * sunk, load, 1e3 * moved);
		g_assert_cmpfloat_with_epsilon (load, 1300.0 * G * cos (atan (0.1)), 900.0);
		g_assert_cmpfloat (sunk, >, 0.002);
		g_assert_cmpfloat (fabs (moved), <, 0.02);
		g_assert_true (lrg_ground_balances (rig.ground));
		end (&rig);
	}
}

/* Full throttle for a while: what gets through, and how far. */
static gdouble
drive (gboolean            all,
       guint               soil,
       gdouble             thickness,
       gdouble             rises,
       gdouble             pressure,
       const gchar        *what)
{
	Rig           rig;
	LrgMotorWheel wheel;
	gdouble       far;

	start (&rig, all, soil, thickness, rises, pressure);
	hold (&rig, 0.0, 1.0);
	go (&rig, 1.0);
	hold (&rig, 0.5, 0.0);
	go (&rig, 8.0);
	far = where (&rig);
	g_assert_true (lrg_motor_vehicle_get_wheel (rig.car, 1, 0, &wheel));
	g_test_message ("%s: %.1f m in 8 s; rear wheel %.0f mm in, drag %.0f N, slip %.2f, %.0f J of work",
	                what, far, 1e3 * (rises * wheel.contact[0] - wheel.contact[1]), wheel.drag, wheel.slip, wheel.heat);
	g_assert_true (lrg_ground_balances (rig.ground));
	end (&rig);
	return far;
}

static void
test_drives (void)
{
	const guint   loam = LRG_GROUND_SOIL_LOAM, sand = LRG_GROUND_SOIL_SAND, mud = LRG_GROUND_SOIL_MUD, snow = LRG_GROUND_SOIL_SNOW;
	const gdouble on_hard = drive (FALSE, 0, 0.0, 0.0, 0.0, "hard");
	const gdouble on_loam = drive (FALSE, loam, 0.5, 0.0, 0.0, "loam");
	const gdouble on_sand = drive (FALSE, sand, 0.5, 0.0, 0.0, "sand");

	g_assert_cmpfloat (on_hard, >, 1.5 * on_loam);
	g_assert_cmpfloat (on_loam, >, on_sand);
	/* Less air, and all wheels: each gets farther.  It was half as far again, when a rut was as
	 * wide as all columns that it touched: up to half more drag than Bekker says, by where the
	 * car stood, and on 2.2 bar it stuck.  With ruts as wide as the tire it gets through. */
	g_assert_cmpfloat (drive (FALSE, sand, 0.5, 0.0, 90.0, "sand, 0.9 bar"), >, MAX (10.0, 1.15 * on_sand));
	g_assert_cmpfloat (drive (TRUE, sand, 0.5, 0.0, 0.0, "sand, all wheels"), >, MAX (15.0, 1.25 * on_sand));
	/* half a metre of either holds a road car */
	g_assert_cmpfloat (drive (FALSE, mud, 0.5, 0.0, 0.0, "mud"), <, 2.0);
	g_assert_cmpfloat (drive (FALSE, snow, 0.5, 0.0, 0.0, "snow"), <, 2.0);
	/* and this is the way through */
	{
		const gdouble on_snow = drive (TRUE, snow, 0.5, 0.0, 0.0, "snow, all wheels");

		g_assert_cmpfloat (on_snow, <, 4.0);
		/* It was more than 4 m.  It spins all the way in snow to its hubs, and ruts as wide as
		 * the tire, not as three columns, hold it more: 2.6 to 4 m between 0.76 and 1 bar. */
		g_assert_cmpfloat (drive (TRUE, snow, 0.5, 0.0, 80.0, "snow, all wheels, 0.8 bar"), >, MAX (3.0, 1.2 * on_snow));
	}
}

/* puts the body of one where that of another is, both without contacts */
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

/* Saved in its rut and loaded into another car on another ground: the same to the bit from
 * there on.  The bytes of a car on hard ground have nothing of soil in them. */
static void
test_state (void)
{
	Rig a, b, hard;
	g_autoptr(LrgStateBuffer) kept = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) one = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) two = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) dry = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) again = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;
	gsize                     n;
	guint                     i;

	start (&a, TRUE, LRG_GROUND_SOIL_LOAM, 0.5, 0.0, 0.0);
	start (&b, TRUE, LRG_GROUND_SOIL_LOAM, 0.5, 0.0, 0.0);
	start (&hard, TRUE, 0, 0.0, 0.0, 0.0);
	lrg_motor_vehicle_set_ground_func (hard.car, NULL, NULL, NULL);
	hold (&a, 0.5, 0.0);
	hold (&hard, 0.5, 0.0);
	go (&a, 2.5);
	go (&hard, 2.5);
	same_place (&a, &a);
	same_place (&b, &a);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.ground), kept);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.car), kept);
	bytes = g_bytes_new (lrg_state_buffer_get_data (kept, NULL), lrg_state_buffer_get_size (kept));
	again = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b.ground), again, &error));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b.car), again, &error));
	g_assert_no_error (error);
	go (&a, 2.0);
	go (&b, 2.0);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.car), one);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.ground), one);
	n = lrg_state_buffer_get_size (one);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (b.car), two);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (b.ground), two);
	g_assert_cmpfloat (where (&a), >, 3.0);
	g_assert_cmpmem (lrg_state_buffer_get_data (one, NULL), n, lrg_state_buffer_get_data (two, NULL), lrg_state_buffer_get_size (two));

	/* four wheels with five numbers each, and which of them are in it */
	g_clear_object (&one);
	one = lrg_state_buffer_new ();
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.car), one);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (hard.car), dry);
	g_assert_cmpuint (lrg_state_buffer_get_size (one), ==, lrg_state_buffer_get_size (dry) + 4u + 4u * 5u * 8u);

	/* cut off anywhere it is refused, and the car is as it was */
	for (i = 1; i < 40u; i++)
	{
		g_autoptr(GBytes)         part = g_bytes_new (lrg_state_buffer_get_data (one, NULL), lrg_state_buffer_get_size (one) * i / 40u);
		g_autoptr(LrgStateBuffer) from = lrg_state_buffer_new_from_bytes (part);
		g_autoptr(GError)         wrong = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (hard.car), from, &wrong));
		g_assert_nonnull (wrong);
	}
	end (&a);
	end (&b);
	end (&hard);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/vehicle-soil/hard", test_hard);
	g_test_add_func ("/vehicle-soil/stands", test_stands);
	g_test_add_func ("/vehicle-soil/drives", test_drives);
	g_test_add_func ("/vehicle-soil/state", test_state);
	return g_test_run ();
}
