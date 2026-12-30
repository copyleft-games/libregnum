/* test-track-drive.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTrackDrive: a machine of 20 t on two tracks, on hard ground and in soil.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define G 9.80665
#define STEP (1.0f / 60.0f)
#define MASS 20000.0f

typedef struct
{
	guint   soil;
	gdouble thickness;
	gdouble rises;
} Under;

typedef struct
{
	LrgDynamicsWorld *world;
	LrgTrackDrive    *tracks;
	LrgGround        *ground;
	Under             under;
	guint             body;
} Rig;

static void
cover (gdouble         x,
       gdouble         z,
       LrgGroundCover *out,
       gpointer        user_data)
{
	const Under *under = user_data;

	out->surface = under->rises * x;
	out->n_layers = 1;
	out->soils[0] = 0;
	out->thickness[0] = under->thickness;
}

static void
say_soil (LrgTrackDrive   *drive,
          const LrgRayHit *hit,
          LrgMotorGround  *ground,
          gpointer         user_data)
{
	ground->soil = user_data;
}

static void
start (Rig     *rig,
       guint    soil,
       gdouble  thickness,
       gdouble  rises)
{
	const gfloat               gravity[3] = { 0.0f, (gfloat) -G, 0.0f };
	const gdouble              tilt = atan (rises);
	const gfloat               normal[3] = { (gfloat) -sin (tilt), (gfloat) cos (tilt), 0.0f };
	const gfloat               turn[4] = { 0.0f, 0.0f, (gfloat) sin (0.5 * tilt), (gfloat) cos (0.5 * tilt) };
	const gfloat               at[3] = { 0.0f, 0.02f, 0.0f }, centre[3] = { 0.0f, 0.9f, 0.0f };
	const gfloat               inertia[9] = { 20e3f, 0.0f, 0.0f, 0.0f, 40e3f, 0.0f, 0.0f, 0.0f, 35e3f };
	gfloat                     corners[24];
	g_autoptr(LrgPhysicsShape) shape = NULL;
	g_autoptr(GError)          error = NULL;
	LrgTrackSpec               spec;
	guint                      i, plane;

	memset (rig, 0, sizeof *rig);
	rig->under.soil = soil;
	rig->under.thickness = thickness;
	rig->under.rises = rises;
	rig->world = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_set_gravity (rig->world, gravity, NULL));
	g_assert_true (lrg_dynamics_world_add_plane (rig->world, normal, 0.0f, &plane, NULL));
	for (i = 0; i < 8; i++)
	{
		corners[3 * i] = (i & 1) != 0 ? 2.0f : -2.0f;
		corners[3 * i + 1] = (i & 2) != 0 ? 2.5f : 0.6f;
		corners[3 * i + 2] = (i & 4) != 0 ? 1.2f : -1.2f;
	}
	shape = lrg_physics_shape_new_convex_hull (corners, 24, 0, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_dynamics_world_add_body (rig->world, shape, LRG_DYNAMICS_BODY_DYNAMIC, MASS, at, turn, &rig->body, &error));
	g_assert_true (lrg_dynamics_world_set_mass_properties (rig->world, rig->body, MASS, centre, inertia, &error));
	lrg_track_spec_init (&spec, MASS);
	rig->tracks = lrg_track_drive_new (&spec, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_track_drive_attach (rig->tracks, rig->world, rig->body, &error));
	if (thickness > 0.0)
	{
		LrgGroundSoil it;

		rig->ground = lrg_ground_new (0.1);
		lrg_ground_soil_init (&it, soil);
		g_assert_true (lrg_ground_add_soil (rig->ground, &it, NULL, NULL));
		lrg_ground_set_cover_func (rig->ground, cover, &rig->under, NULL);
		lrg_track_drive_set_ground_func (rig->tracks, say_soil, rig->ground, NULL);
	}
}

static void
end (Rig *rig)
{
	g_object_unref (rig->tracks);
	g_object_unref (rig->world);
	g_clear_object (&rig->ground);
}

static void
go (Rig     *rig,
    gdouble  seconds)
{
	gint i;

	for (i = 0; i < (gint) (seconds * 60.0 + 0.5); i++)
	{
		g_assert_true (lrg_dynamics_world_step (rig->world, STEP, NULL, NULL));
		if (rig->ground != NULL)
			(void) lrg_ground_step (rig->ground, STEP);
	}
}

static void
get_place (Rig     *rig,
           gdouble *x,
           gdouble *y,
           gdouble *turned)
{
	gfloat at[3], q[4];

	g_assert_true (lrg_dynamics_world_get_position (rig->world, rig->body, at, NULL));
	g_assert_true (lrg_dynamics_world_get_orientation (rig->world, rig->body, q, NULL));
	*x = at[0];
	*y = at[1];
	/* to the right is more */
	*turned = -2.0 * atan2 (q[1], q[3]);
}

/* It stands, drives as fast as it can, stops, and turns where it is. */
static void
test_hard (void)
{
	Rig             rig;
	LrgTrackReading left, right;
	LrgTrackPlace   place;
	LrgTrackSpec    spec;
	gdouble         x, y, turned, was, before;
	guint           i;

	start (&rig, 0, 0.0, 0.0);
	lrg_track_drive_get_spec (rig.tracks, &spec);
	go (&rig, 2.0);
	get_place (&rig, &x, &y, &turned);
	g_assert_cmpfloat (fabs (x), <, 0.003);
	g_assert_cmpfloat (fabs (y), <, 2.0 * spec.sag);
	g_assert_true (lrg_track_drive_read (rig.tracks, 0, &left));
	g_assert_true (lrg_track_drive_read (rig.tracks, 1, &right));
	g_assert_cmpfloat_with_epsilon ((left.load + right.load) / (MASS * G), 1.0, 0.01);
	for (i = 0; i < spec.rollers; i++)
	{
		g_assert_true (lrg_track_drive_get_place (rig.tracks, i % 2, i, &place));
		g_assert_cmpuint (place.soil, ==, G_MAXUINT);
		g_assert_cmpfloat (place.load, >, 0.0);
	}
	g_assert_false (lrg_track_drive_get_place (rig.tracks, 0, spec.rollers, &place));
	g_assert_false (lrg_track_drive_get_place (rig.tracks, 2, 0, &place));
	g_assert_false (lrg_track_drive_read (rig.tracks, 2, &left));

	lrg_track_drive_set_levers (rig.tracks, 1.0, 1.0);
	go (&rig, 5.0);
	get_place (&rig, &before, &y, &turned);
	go (&rig, 1.0);
	get_place (&rig, &x, &y, &turned);
	g_assert_cmpfloat_with_epsilon (x - before, spec.speed, 0.03 * spec.speed);
	g_assert_cmpfloat (fabs (turned), <, 0.01);
	g_assert_true (lrg_track_drive_read (rig.tracks, 0, &left));
	g_assert_cmpfloat (left.way, >, 10.0);
	/* so much of its weight it takes to turn them */
	g_assert_cmpfloat_with_epsilon (left.power / (spec.rolling * left.load * spec.speed), 1.0, 0.05);

	/* it stops in much less than its length */
	lrg_track_drive_set_levers (rig.tracks, 0.0, 0.0);
	was = x;
	go (&rig, 2.0);
	get_place (&rig, &x, &y, &turned);
	g_assert_cmpfloat (x - was, <, 1.5);
	was = x;

	/* one ahead, one back: about its middle, and to the side of the slower one */
	lrg_track_drive_set_levers (rig.tracks, 0.4, -0.4);
	go (&rig, 2.0);
	get_place (&rig, &x, &y, &turned);
	g_test_message ("turned by %.0f degrees in 2 s, its middle moved %.2f m", turned * 180.0 / G_PI, x - was);
	g_assert_cmpfloat (turned, >, 0.8);
	g_assert_cmpfloat (fabs (x - was), <, 0.5);
	end (&rig);
}

/* On a slope it holds with its levers in the middle, climbs what its grip allows, and slides
 * on what is steeper than that. */
static void
test_slope (void)
{
	Rig     rig;
	gdouble x, y, turned, was;

	start (&rig, 0, 0.0, 0.4);
	go (&rig, 1.0);
	get_place (&rig, &was, &y, &turned);
	go (&rig, 10.0);
	get_place (&rig, &x, &y, &turned);
	g_assert_cmpfloat (fabs (x - was), <, 0.002);
	lrg_track_drive_set_levers (rig.tracks, 0.3, 0.3);
	go (&rig, 4.0);
	get_place (&rig, &x, &y, &turned);
	g_assert_cmpfloat (x - was, >, 2.0);
	end (&rig);

	/* 0.6 of grip */
	start (&rig, 0, 0.0, 0.7);
	go (&rig, 3.0);
	get_place (&rig, &x, &y, &turned);
	g_assert_cmpfloat (x, <, -1.0);
	end (&rig);
}

/* It cannot pull more than its motors, its power or its grip allow. */
static void
test_pull (void)
{
	const gdouble   forces[] = { 60e3, 115e3, 130e3 };
	LrgTrackReading left;
	LrgTrackSpec    spec;
	guint           i, k;

	for (i = 0; i < G_N_ELEMENTS (forces); i++)
	{
		const gfloat back[3] = { (gfloat) (-forces[i] * STEP), 0.0f, 0.0f };
		Rig          rig;
		gdouble      x, y, turned, was;

		start (&rig, 0, 0.0, 0.0);
		lrg_track_drive_get_spec (rig.tracks, &spec);
		lrg_track_drive_set_levers (rig.tracks, 1.0, 1.0);
		go (&rig, 0.5);
		for (k = 0, was = 0.0; k < 300; k++)
		{
			gfloat at[3];

			g_assert_true (lrg_dynamics_world_get_position (rig.world, rig.body, at, NULL));
			at[1] += 0.3f;
			g_assert_true (lrg_dynamics_world_apply_impulse (rig.world, rig.body, back, at, NULL));
			go (&rig, 1.0 / 60.0);
			if (k == 239)
				get_place (&rig, &was, &y, &turned);
		}
		get_place (&rig, &x, &y, &turned);
		g_assert_true (lrg_track_drive_read (rig.tracks, 0, &left));
		g_test_message ("against %.0f kN: %.2f m/s, belt %.2f m/s, %.0f kW", 1e-3 * forces[i], x - was, left.belt, 2e-3 * left.power);
		if (forces[i] < 0.6 * MASS * G)
			g_assert_cmpfloat (x - was, >, 0.3);
		else
			g_assert_cmpfloat (x - was, <, 0.0);
		g_assert_cmpfloat (2.0 * left.power, <, 1.05 * spec.power);
		end (&rig);
	}
}

/* 60 kPa press less deep than a tire, and what a soil holds is what it can pull. */
static void
test_soil (void)
{
	const LrgGroundSoilKind kinds[] = { LRG_GROUND_SOIL_SAND, LRG_GROUND_SOIL_LOAM, LRG_GROUND_SOIL_CLAY, LRG_GROUND_SOIL_SNOW };
	guint                   i;

	for (i = 0; i < G_N_ELEMENTS (kinds); i++)
	{
		Rig             rig;
		LrgTrackReading left;
		LrgTrackPlace   place;
		LrgTrackSpec    spec;
		gdouble         x, y, turned, deep;

		start (&rig, kinds[i], 0.6, 0.0);
		lrg_track_drive_get_spec (rig.tracks, &spec);
		go (&rig, 1.0);
		lrg_track_drive_set_levers (rig.tracks, 0.5, 0.5);
		go (&rig, 6.0);
		get_place (&rig, &x, &y, &turned);
		g_assert_true (lrg_track_drive_read (rig.tracks, 0, &left));
		g_assert_true (lrg_track_drive_get_place (rig.tracks, 0, 3, &place));
		deep = -lrg_ground_get_height (rig.ground, x - 2.5, -0.5 * spec.gauge);
		g_test_message ("soil %u: %.1f m, %.0f mm deep, %.1f kN of drag for each track, slip %.2f", kinds[i], x, 1e3 * deep, 1e-3 * left.drag, left.belt / left.goes - 1.0);
		g_assert_cmpuint (place.soil, ==, 0);
		g_assert_cmpfloat (x, >, 5.0);
		g_assert_cmpfloat (deep, >, 0.004);
		g_assert_cmpfloat (deep, <, 0.45);
		g_assert_cmpfloat (left.drag, >, 0.0);
		g_assert_cmpfloat (left.drag, <, 0.25 * left.load);
		g_assert_true (lrg_ground_balances (rig.ground));
		end (&rig);
	}
}

/* Saved in the middle of a turn, another machine at the same place goes on as the first. */
static void
test_state (void)
{
	Rig                       a, b;
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new (), again = NULL, half = NULL, wrong = NULL;
	g_autoptr(LrgTrackDrive)  other = NULL;
	g_autoptr(GBytes)         bytes = NULL, part = NULL;
	g_autoptr(GError)         error = NULL;
	gfloat                    place[3], turn[4], goes[3], spins[3];
	gdouble                   x[2], y[2], turned[2], left, right;
	LrgTrackSpec              spec;

	start (&a, 0, 0.0, 0.0);
	start (&b, 0, 0.0, 0.0);
	lrg_track_drive_set_levers (a.tracks, 0.9, 0.2);
	go (&a, 1.5);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.tracks), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	again = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b.tracks), again, &error));
	g_assert_no_error (error);
	lrg_track_drive_get_levers (b.tracks, &left, &right);
	g_assert_cmpfloat (left, ==, 0.9);
	g_assert_cmpfloat (right, ==, 0.2);
	g_assert_true (lrg_dynamics_world_get_position (a.world, a.body, place, NULL));
	g_assert_true (lrg_dynamics_world_get_orientation (a.world, a.body, turn, NULL));
	g_assert_true (lrg_dynamics_world_get_linear_velocity (a.world, a.body, goes, NULL));
	g_assert_true (lrg_dynamics_world_get_angular_velocity (a.world, a.body, spins, NULL));
	g_assert_true (lrg_dynamics_world_set_pose (b.world, b.body, place, turn, NULL));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (b.world, b.body, goes, NULL));
	g_assert_true (lrg_dynamics_world_set_angular_velocity (b.world, b.body, spins, NULL));
	go (&a, 2.0);
	go (&b, 2.0);
	get_place (&a, &x[0], &y[0], &turned[0]);
	get_place (&b, &x[1], &y[1], &turned[1]);
	/* a pose that is read and set again is not the same in its last digits */
	g_assert_cmpfloat_with_epsilon (x[0], x[1], 1e-3);
	g_assert_cmpfloat_with_epsilon (turned[0], turned[1], 1e-3);

	part = g_bytes_new_from_bytes (bytes, 0, g_bytes_get_size (bytes) - 9);
	half = lrg_state_buffer_new_from_bytes (part);
	g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b.tracks), half, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	lrg_track_spec_init (&spec, 5000.0);
	spec.rollers = 5;
	other = lrg_track_drive_new (&spec, &error);
	g_assert_no_error (error);
	wrong = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), wrong, &error));
	g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_STATE);
	end (&a);
	end (&b);
}

static void
test_errors (void)
{
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgTrackDrive)    tracks = NULL;
	g_autoptr(GError)           error = NULL;
	LrgTrackSpec                spec;
	gdouble                     left, right;

	lrg_track_spec_init (&spec, MASS);
	g_assert_true (lrg_track_spec_check (&spec, NULL));
	spec.rollers = 13;
	g_assert_false (lrg_track_spec_check (&spec, &error));
	g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE);
	g_clear_error (&error);
	g_assert_null (lrg_track_drive_new (&spec, NULL));
	lrg_track_spec_init (&spec, MASS);
	spec.length = NAN;
	g_assert_null (lrg_track_drive_new (&spec, NULL));
	lrg_track_spec_init (&spec, MASS);
	tracks = lrg_track_drive_new (&spec, NULL);
	g_assert_false (lrg_track_drive_attach (tracks, world, 5, &error));
	g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_BODY);
	lrg_track_drive_set_levers (tracks, NAN, 7.0);
	lrg_track_drive_get_levers (tracks, &left, &right);
	g_assert_cmpfloat (left, ==, 0.0);
	g_assert_cmpfloat (right, ==, 1.0);
	lrg_track_drive_detach (tracks);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/track-drive/hard", test_hard);
	g_test_add_func ("/track-drive/slope", test_slope);
	g_test_add_func ("/track-drive/pull", test_pull);
	g_test_add_func ("/track-drive/soil", test_soil);
	g_test_add_func ("/track-drive/state", test_state);
	g_test_add_func ("/track-drive/errors", test_errors);
	return g_test_run ();
}
