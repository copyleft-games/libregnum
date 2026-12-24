/* test-depth-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hulls in levels: a small submarine that floats, trims, dives, leaks, blows its
 * tanks, is saved, and is the same on two machines.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define STEP (1.0f / 60.0f)

typedef struct
{
	LrgWorld3D         *world;
	LrgEntity3D        *ship;
	LrgHullComponent   *home;
	LrgVesselComponent *vessel;
	LrgRigidBodyComponent *body;
	guint               events[LRG_HULL_EVENT_FLOODED + 1];
	guint               pulses;
	gfloat              loudest;
	gfloat              blast;           /* the first */
} Boat;

static void
on_event (LrgHullComponent   *home,
          const LrgHullEvent *event,
          Boat               *boat)
{
	boat->events[event->kind]++;
	(void) home;
}

static void
on_pulse (LrgAirSoundBus *bus,
          LrgAirPulse    *pulse,
          Boat           *boat)
{
	guint         n;
	const gfloat *x = lrg_air_pulse_get_samples (pulse, &n);
	guint         i;

	boat->pulses++;
	for (i = 0; i < n; i++)
	{
		g_assert_true (isfinite (x[i]));
		boat->loudest = MAX (boat->loudest, fabsf (x[i]));
	}
	if (lrg_air_pulse_get_kind (pulse) == LRG_AIR_PULSE_BLAST && boat->blast == 0.0f)
		boat->blast = boat->loudest;
	(void) bus;
}

static void
open_boat (Boat   *boat,
           gfloat  depth)
{
	g_autoptr(GError)   error = NULL;
	g_autoptr(LrgLevel) level = NULL;
	gfloat              p[3] = { 0.0f, -depth, 0.0f };

	memset (boat, 0, sizeof *boat);
	boat->world = lrg_world3d_new ();
	level = lrg_level_load_world3d ("../examples/data/depth/submarine.rlevel", boat->world, &error);
	g_assert_no_error (error);
	g_assert_nonnull (level);
	boat->ship = lrg_world3d_find_by_name (boat->world, "Submarine");
	g_assert_nonnull (boat->ship);
	boat->home = LRG_HULL_COMPONENT (lrg_entity3d_get_component (boat->ship, LRG_TYPE_HULL_COMPONENT));
	boat->vessel = LRG_VESSEL_COMPONENT (lrg_entity3d_get_component (boat->ship, LRG_TYPE_VESSEL_COMPONENT));
	boat->body = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (boat->ship, LRG_TYPE_RIGID_BODY_COMPONENT));
	g_object_set (boat->home, "background", FALSE, NULL);
	lrg_entity3d_set_position (boat->ship, p);
	lrg_world3d_step (boat->world, STEP);
	g_assert_true (lrg_hull_component_prepare (boat->home));
	g_signal_connect (boat->home, "event", G_CALLBACK (on_event), boat);
	g_signal_connect (lrg_air_sound_bus_get (boat->world), "sound", G_CALLBACK (on_pulse), boat);
}

static void
close_boat (Boat *boat)
{
	g_clear_object (&boat->world);
}

static LrgComponent *
part_of (Boat        *boat,
         const gchar *name,
         GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (boat->world, name);

	g_assert_nonnull (entity);
	g_assert_nonnull (lrg_entity3d_get_component (entity, type));
	return lrg_entity3d_get_component (entity, type);
}

/* Moves it as it is, at rest. */
static void
put_at (Boat   *boat,
        gfloat  depth)
{
	const gfloat none[3] = { 0.0f, 0.0f, 0.0f };
	gfloat       p[3] = { 0.0f, -depth, 0.0f };
	gfloat       q[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

	g_assert_true (lrg_dynamics_world_set_pose (lrg_world3d_get_physics (boat->world), lrg_rigid_body_component_get_body_id (boat->body), p, q, NULL));
	lrg_rigid_body_component_set_linear_velocity (boat->body, none);
	lrg_rigid_body_component_set_angular_velocity (boat->body, none);
}

static void
run (Boat    *boat,
     gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / STEP + 0.5); i++)
		lrg_world3d_step (boat->world, STEP);
}

/* What the level file says is what the hull is. */
static void
test_built (void)
{
	Boat             boat;
	LrgHull         *hull;
	LrgHullRoomState room;
	LrgHullPartState part;
	LrgVesselGauges  g;
	guint            i;

	open_boat (&boat, 20.0f);
	hull = lrg_hull_component_get_hull (boat.home);
	g_assert_cmpuint (lrg_hull_get_n_rooms (hull), ==, 6);
	g_assert_cmpuint (lrg_hull_get_n_parts (hull), ==, 6);
	run (&boat, 0.5);
	g_assert_true (lrg_hull_room_component_get_state (LRG_HULL_ROOM_COMPONENT (part_of (&boat, "Fore cabin", LRG_TYPE_HULL_ROOM_COMPONENT)), &room));
	g_assert_cmpfloat_with_epsilon (room.volume, 3.0 * G_PI, 0.01);
	g_assert_cmpfloat (room.water, ==, 0.0);
	g_assert_true (lrg_hull_part_component_get_state (LRG_HULL_PART_COMPONENT (part_of (&boat, "Skin fore", LRG_TYPE_HULL_PART_COMPONENT)), &part));
	g_assert_cmpfloat_with_epsilon (part.pressure, 2.01e5, 0.02e5);
	g_assert_true (lrg_hull_part_component_get_state (LRG_HULL_PART_COMPONENT (part_of (&boat, "Hatch", LRG_TYPE_HULL_PART_COMPONENT)), &part));
	g_assert_cmpfloat (fabs (part.pressure), <, 200.0);
	g_assert_cmpfloat (part.holds, ==, 4e6);
	g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &g));
	g_test_message ("depth %.1f, crush depth %.0f m, %.0f kg, heavy by %.0f N, ballast %.2f, bottle %.0f bar", g.depth, g.crush_depth, g.mass, g.heavy,
	                g.ballast, 1e-5 * g.air);
	g_assert_cmpfloat_with_epsilon (g.depth, 20.0, 0.2);
	g_assert_cmpfloat (g.crush_depth, >, 120.0);
	g_assert_cmpfloat (g.crush_depth, <, 300.0);
	/* neutral to a thousandth */
	g_assert_cmpfloat (fabs (g.heavy), <, 0.003 * g.mass * 9.81);
	for (i = 1; i <= 6; i++)
		g_assert_true (lrg_hull_get_part (hull, i, &part));
	g_assert_true (lrg_hull_component_find (boat.world, NULL) == boat.home);
	close_boat (&boat);
}

/* A hundred litres in the fore cabin, which run to its lower end.  At rest under water the middle of all weight is below
 * the middle of what it displaces: tan = sum of m z over sum of m y. */
static void
test_trim (void)
{
	Boat            boat;
	LrgVesselGauges g;
	LrgHull        *hull;
	gfloat          at[3];
	gdouble         cargo;
	gdouble         down = 0.0;
	gdouble         along = 0.0;
	gdouble         pitch = 0.0;
	gfloat          m[16];
	guint           i;

	open_boat (&boat, 30.0f);
	hull = lrg_hull_component_get_hull (boat.home);
	lrg_hull_set_water (hull, lrg_hull_find_room (hull, "Trim tank"), 0.5 - 0.01 * 3.0 * G_PI / 0.5);
	lrg_hull_set_water (hull, lrg_hull_find_room (hull, "Fore cabin"), 0.01);
	g_object_set (boat.vessel, "hold-depth", TRUE, "target-depth", 30.0f, NULL);
	run (&boat, 180.0);
	/* it swings for minutes, as boats do: the middle of that counts */
	for (i = 0; i < 80; i++)
	{
		run (&boat, 1.0);
		g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &g));
		lrg_entity3d_get_world_matrix (boat.ship, m);
		cargo = lrg_hull_get_cargo (hull, at);
		/* where the two weights are, in the ship */
		along += cargo * ((at[0] - m[12]) * m[8] + (at[1] - m[13]) * m[9] + (at[2] - m[14]) * m[10]) / 80.0;
		down += (24280.0 * 0.25 - cargo * ((at[0] - m[12]) * m[4] + (at[1] - m[13]) * m[5] + (at[2] - m[14]) * m[6])) / 80.0;
		pitch += g.pitch / 80.0;
	}
	g_test_message ("cargo %.0f kg, pitch %.2f, roll %.2f, heavy by %.0f N, %.1f m", cargo, g.pitch, g.roll, g.heavy, g.depth);
	physics_check ("depth", "Submarine with 97 kg of water loose in its bow lies bow down", "statics, m z over m y", "°",
	               atan2 (along, down) * 180.0 / G_PI, pitch, 0.25);
	g_assert_cmpfloat (fabs (g.roll), <, 0.3);
	g_assert_cmpfloat (fabs (pitch), >, 1.0);
	close_boat (&boat);
}

/* On the surface, tanks blown: Archimedes.  Then it dives, is held at 25 m, and goes
 * to 40. */
static void
test_dive (void)
{
	Boat            boat;
	LrgVesselGauges g;
	gdouble         worst = 0.0;
	guint           i;

	open_boat (&boat, 3.0f);
	g_object_set (boat.vessel, "ballast", -1.0f, NULL);
	run (&boat, 60.0);
	g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &g));
	g_test_message ("up: %.2f m, ballast %.2f, lift %.0f N of %.0f, pitch %.1f", g.depth, g.ballast, g.lift, g.mass * 9.81, g.pitch);
	g_assert_cmpfloat (g.ballast, <, 0.25);
	g_assert_cmpfloat (g.depth, <, 1.0);
	g_assert_cmpfloat_with_epsilon (g.lift, g.mass * 9.81, 0.02 * g.mass * 9.81);

	g_object_set (boat.vessel, "ballast", 1.0f, "hold-depth", TRUE, "target-depth", 25.0f, NULL);
	run (&boat, 240.0);
	for (i = 0; i < 30; i++)
	{
		run (&boat, 1.0);
		g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &g));
		worst = MAX (worst, fabs (g.depth - 25.0));
	}
	g_test_message ("held: %.2f m, off by %.2f m at most, ballast %.2f", g.depth, worst, g.ballast);
	g_assert_cmpfloat (worst, <, 1.0);
	g_object_set (boat.vessel, "target-depth", 40.0f, NULL);
	run (&boat, 180.0);
	g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &g));
	g_assert_cmpfloat_with_epsilon (g.depth, 40.0, 1.0);
	close_boat (&boat);
}

/* The propeller drives it until its drag is as large as the thrust, and the rudder
 * turns it to starboard. */
static void
test_drive (void)
{
	Boat            boat;
	LrgVesselGauges g;
	LrgVesselGauges turned;
	gdouble         power;
	gdouble         thrust;

	thrust = lrg_vessel_propeller_thrust (0.7, 7.0, 0.0, 1027.0, &power);
	physics_check ("depth", "Screw of 0.7 m at 420 turns a minute, standing", "K_T 0.45, Wageningen B series", "kN",
	               1e-3 * 0.45 * 1027.0 * 49.0 * pow (0.7, 4.0), 1e-3 * thrust, 0.01);
	g_assert_cmpfloat (lrg_vessel_propeller_thrust (0.7, -7.0, 0.0, 1027.0, NULL), <, 0.0);
	g_assert_cmpfloat (lrg_vessel_propeller_thrust (0.7, NAN, 0.0, 1027.0, NULL), ==, 0.0);
	/* no more comes out than goes in */
	g_assert_cmpfloat (lrg_vessel_propeller_thrust (0.7, 7.0, 3.0, 1027.0, &power) * 3.0, <, power);

	open_boat (&boat, 30.0f);
	g_object_set (boat.vessel, "throttle", 1.0f, "hold-depth", TRUE, "target-depth", 30.0f, "capacity", 1e9f, "battery", 1e9f, NULL);
	run (&boat, 90.0);
	g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &g));
	g_test_message ("%.2f m/s, pitch %.1f, %.0f kW, depth %.1f, heading %.1f", g.speed, g.pitch, 1e-3 * g.power, g.depth, g.heading);
	g_assert_cmpfloat (g.speed, >, 1.0);
	g_assert_cmpfloat (g.speed, <, 7.0 * 0.7 * 1.05);
	g_assert_cmpfloat (g.battery, <, 1e9);
	g_assert_cmpfloat (MIN (g.heading, 360.0 - g.heading), <, 5.0);
	g_object_set (boat.vessel, "rudder", 1.0f, NULL);
	run (&boat, 8.0);
	g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &turned));
	g_test_message ("turned to %.1f, roll %.1f", turned.heading, turned.roll);
	g_assert_cmpfloat (turned.heading, >, 5.0);
	g_assert_cmpfloat (turned.heading, <, 180.0);
	/* an empty battery */
	g_object_set (boat.vessel, "rudder", 0.0f, "battery", 1.0f, NULL);
	run (&boat, 60.0);
	g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &g));
	g_assert_cmpfloat (g.battery, ==, 0.0);
	g_assert_cmpfloat (g.speed, <, 0.7 * turned.speed);
	close_boat (&boat);
}

/* The whole story: too deep, a seam opens, the aft cabin fills behind its hatch, it
 * sinks, blows its tanks and comes up. */
static void
test_story (void)
{
	Boat             boat;
	LrgHull         *hull;
	LrgVesselGauges  g;
	LrgHullRoomState aft;
	LrgHullRoomState fore;
	LrgHullPartState hatch;
	gdouble          crush;
	gdouble          water;
	gdouble          deepest = 0.0;
	guint            i;

	open_boat (&boat, 20.0f);
	hull = lrg_hull_component_get_hull (boat.home);
	run (&boat, 0.1);
	g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &g));
	crush = g.crush_depth;
	put_at (&boat, (gfloat) (0.93 * crush));
	for (i = 0; i < 120 && boat.events[LRG_HULL_EVENT_LEAK] == 0; i++)
		run (&boat, 0.5);
	g_test_message ("%.0f m of %.0f: %u creaks, %u pops, %u groans, %u leaks after %.0f s", 0.93 * crush, crush, boat.events[LRG_HULL_EVENT_CREAK],
	                boat.events[LRG_HULL_EVENT_POP], boat.events[LRG_HULL_EVENT_GROAN], boat.events[LRG_HULL_EVENT_LEAK], 0.5 * i);
	g_assert_cmpuint (boat.events[LRG_HULL_EVENT_LEAK], >, 0);
	g_assert_cmpuint (boat.events[LRG_HULL_EVENT_CREAK] + boat.events[LRG_HULL_EVENT_POP], >, 3);

	/* a hole of 6 cm2 in the aft cabin, further up where the skin lasts */
	put_at (&boat, 120.0f);
	lrg_hull_pierce (hull, lrg_hull_find_part (hull, "Skin aft"), NULL, 6e-4);
	run (&boat, 30.0);
	g_assert_true (lrg_hull_get_room (hull, lrg_hull_find_room (hull, "Aft cabin"), &aft));
	g_assert_true (lrg_hull_get_room (hull, lrg_hull_find_room (hull, "Fore cabin"), &fore));
	g_assert_true (lrg_hull_get_part (hull, lrg_hull_find_part (hull, "Hatch"), &hatch));
	g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &g));
	g_test_message ("half a minute later: aft %.0f kg, %.2f bar; fore %.0f kg; hatch bears %.2f; %.0f m, %.2f m/s, pitch %.1f", aft.water,
	                1e-5 * aft.air.pressure, fore.water, hatch.load, g.depth, g.climb, g.pitch);
	g_assert_cmpfloat (aft.water, >, 300.0);
	g_assert_cmpfloat (aft.air.pressure, >, 1.02e5);
	g_assert_cmpfloat (fore.water, <, 5.0);
	g_assert_cmpfloat (g.climb, <, -0.05);
	/* its stern is heavy */
	g_assert_cmpfloat (g.pitch, >, 1.0);
	water = aft.water;

	/* plug it and blow */
	g_assert_true (lrg_hull_patch (hull, lrg_hull_find_part (hull, "Skin aft"), 5e6));
	g_object_set (boat.vessel, "ballast", -1.0f, NULL);
	for (i = 0; i < 300; i++)
	{
		run (&boat, 1.0);
		g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &g));
		deepest = MAX (deepest, g.depth);
		if (g.depth < 2.0)
			break;
	}
	g_assert_true (lrg_hull_get_room (hull, lrg_hull_find_room (hull, "Aft cabin"), &aft));
	g_test_message ("up again after %u s from %.0f m, %.0f kg aft, bottle at %.0f bar", i, deepest, aft.water, 1e-5 * g.air);
	g_assert_cmpfloat (g.depth, <, 2.0);
	g_assert_cmpfloat (deepest, <, 0.98 * crush);
	g_assert_cmpfloat (aft.water, <, water + 100.0);
	/* and the pump makes it dry */
	g_object_set (part_of (&boat, "Aft cabin", LRG_TYPE_HULL_ROOM_COMPONENT), "pump", 1.0f, NULL);
	run (&boat, 60.0);
	g_assert_true (lrg_hull_get_room (hull, lrg_hull_find_room (hull, "Aft cabin"), &fore));
	physics_check ("depth", "Pump of 4 l/s takes out in a minute", "its curve, 40 bar", "kg", 240.0 * 1.027, aft.water - fore.water, 6.0);
	close_boat (&boat);
}

/* A crate and somebody's ears: in the dry cabin there is no sea, outside there is. */
static void
test_inside (void)
{
	Boat                       boat;
	g_autoptr(LrgPhysicsShape) crate = lrg_physics_shape_new_box (0.1f, 0.1f, 0.1f);
	LrgHull                   *hull;
	LrgDynamicsWorld          *physics;
	LrgAirSample               air;
	gfloat                     gains[8];
	gfloat                     back[8];
	const gfloat               inside[3] = { 0.0f, -50.0f, -1.5f };
	const gfloat               outside[3] = { 0.0f, -45.0f, 0.0f };
	const gfloat               aft[3] = { 0.0f, -50.0f, 1.5f };
	gfloat                     p[3];
	gboolean                   under;
	guint                      id[2];
	guint                      i;

	open_boat (&boat, 50.0f);
	put_at (&boat, 50.0f);
	hull = lrg_hull_component_get_hull (boat.home);
	physics = lrg_world3d_get_physics (boat.world);
	/* a light crate in the cabin and one in the sea */
	g_assert_true (lrg_dynamics_world_add_body (physics, crate, LRG_DYNAMICS_BODY_DYNAMIC, 4.0f, inside, NULL, &id[0], NULL));
	g_assert_true (lrg_dynamics_world_add_body (physics, crate, LRG_DYNAMICS_BODY_DYNAMIC, 4.0f, outside, NULL, &id[1], NULL));
	g_assert_true (lrg_dynamics_world_set_collision_between (physics, id[0], lrg_rigid_body_component_get_body_id (boat.body), FALSE, NULL));
	run (&boat, 0.3);
	g_assert_true (lrg_dynamics_world_get_position (physics, id[0], p, NULL));
	physics_check ("depth", "Crate in a dry cabin 50 m down falls in 0.3 s", "g t² / 2", "m", 0.5 * 9.81 * 0.09, -50.0 - p[1], 0.05);
	g_assert_true (lrg_dynamics_world_get_position (physics, id[1], p, NULL));
	g_assert_cmpfloat (p[1], >, -45.0f);

	g_assert_cmpuint (lrg_hull_sample (hull, inside, &air, &under), ==, lrg_hull_find_room (hull, "Fore cabin"));
	g_assert_false (under);
	g_assert_cmpfloat_with_epsilon (air.pressure, 101325.0, 500.0);
	g_assert_cmpuint (lrg_hull_sample (hull, outside, &air, &under), ==, 0);
	g_assert_true (under);
	g_assert_cmpfloat (air.pressure, >, 5.3e5);

	/* sound: from the sea into the cabin a Pa becomes some thousandth, and as much
	 * less upwards as steel is heavy */
	g_assert_true (lrg_hull_component_get_passage (boat.home, outside, inside, gains));
	for (i = 0; i < 8; i++)
	{
		const gdouble f = 62.5 * (1u << i);
		const gdouble z1 = 1027.0 * 1490.0;
		const gdouble z2 = 1.204 * 343.0;

		g_assert_cmpfloat_with_epsilon (gains[i], 2.0 * z2 / hypot (z1 + z2, 2.0 * G_PI * f * 7850.0 * 0.010), 1e-3 * gains[i]);
		if (i > 0)
			g_assert_cmpfloat (gains[i], <=, gains[i - 1]);
	}
	/* there and back give what goes on in both: reciprocity, p1 / p2 = Z1 / Z2 */
	g_assert_true (lrg_hull_component_get_passage (boat.home, inside, outside, back));
	g_assert_cmpfloat_with_epsilon (back[3] / gains[3], 1027.0 * 1490.0 / (1.204 * 343.0), 0.01 * 3700.0);
	/* through the bulkhead, until its hatch is open */
	g_assert_true (lrg_hull_component_get_passage (boat.home, inside, aft, gains));
	g_assert_cmpfloat (gains[4], <, 0.02f);
	g_assert_false (lrg_hull_component_get_passage (boat.home, inside, inside, gains));
	close_boat (&boat);
}

/* The mass law in air as every book has it: 20 lg (f m) - 42.4 dB, straight on. */
static void
test_sounds (void)
{
	const gdouble      air[2] = { 1.204, 1.204 };
	const gdouble      c[2] = { 343.0, 343.0 };
	LrgHullWall        wall;
	LrgHullJet         jet;
	gdouble            level[3];
	guint              kind;
	guint              n;
	guint              i;

	lrg_hull_wall_init (&wall, LRG_HULL_PLATE, 1.0, 0.01, "mild-steel");
	physics_check ("depth", "10 mm of steel keep out at 1 kHz, straight on", "mass law, 20 lg (f m) - 42.3", "dB",
	               20.0 * log10 (1000.0 * 78.5) - 42.3, -20.0 * log10 (lrg_hull_wall_get_transmission (&wall, 1000.0, air, c)), 0.2);
	for (kind = LRG_HULL_EVENT_CREAK; kind <= LRG_HULL_EVENT_GROAN; kind++)
	{
		g_autofree gfloat *x = lrg_hull_wall_make_sound (&wall, (LrgHullEventKind) kind, 0.01, 0.8, 1.204, 343.0, 3, &n);
		g_autofree gfloat *same = lrg_hull_wall_make_sound (&wall, (LrgHullEventKind) kind, 0.01, 0.8, 1.204, 343.0, 3, &n);
		g_autofree gfloat *more = lrg_hull_wall_make_sound (&wall, (LrgHullEventKind) kind, 0.04, 0.8, 1.204, 343.0, 3, &n);
		gdouble            sum = 0.0;
		gdouble            large = 0.0;

		g_assert_nonnull (x);
		g_assert_cmpint (memcmp (x, same, n * sizeof (gfloat)), ==, 0);
		for (i = 0; i < n; i++)
		{
			g_assert_true (isfinite (x[i]));
			sum += x[i] * x[i];
			large += more[i] * more[i];
		}
		/* what it sends into half of all directions is less than it was given */
		g_assert_cmpfloat (2.0 * G_PI * sum / LRG_AIR_PULSE_RATE / (1.204 * 343.0), <, 0.01);
		g_assert_cmpfloat_with_epsilon (large / sum, 4.0, 0.01);
		level[kind] = 10.0 * log10 (sum / LRG_AIR_PULSE_RATE / 4e-10);
		g_test_message ("%u: %.1f s, %.0f dB exposure at 1 m for 10 mJ", kind, (gdouble) n / LRG_AIR_PULSE_RATE, level[kind]);
	}
	/* a jet of a litre a second at 62 m/s */
	memset (&jet, 0, sizeof jet);
	jet.area = 2.6e-5f;
	jet.speed = 62.0f;
	jet.rate = 1.0f;
	jet.force = 62.0f;
	{
		g_autofree gfloat *x = lrg_hull_jet_make_noise (&jet, 1.0, 1, &n);
		gdouble            sum = 0.0;

		g_assert_cmpuint (n, ==, LRG_AIR_PULSE_RATE);
		for (i = 0; i < n; i++)
			sum += x[i] * x[i];
		g_test_message ("jet: %.0f dB at 1 m", 10.0 * log10 (sum / n / 4e-10));
		g_assert_cmpfloat (10.0 * log10 (sum / n / 4e-10), >, 80.0);
		g_assert_cmpfloat (10.0 * log10 (sum / n / 4e-10), <, 115.0);
	}
	wall.thickness = NAN;
	g_assert_null (lrg_hull_wall_make_sound (&wall, LRG_HULL_EVENT_POP, 1.0, 0.0, 1.2, 343.0, 1, &n));
	wall.thickness = 0.01;
	g_assert_null (lrg_hull_wall_make_sound (&wall, LRG_HULL_EVENT_POP, NAN, 0.0, 1.2, 343.0, 1, &n));
	g_free (lrg_hull_wall_make_sound (&wall, LRG_HULL_EVENT_POP, 0.0, NAN, 1.2, 343.0, 1, &n));
}

/* It folds up beside another: what is heard, and that the other hull is hit. */
static void
test_implosion (void)
{
	Boat                  boat;
	g_autoptr(LrgEntity3D) ear = lrg_entity3d_new_with_name ("Ear");
	const gfloat           at[3] = { 0.0f, -100.0f, -1.5f };
	LrgHull               *hull;
	LrgHullPartState       other;

	open_boat (&boat, 20.0f);
	lrg_air_sound_bus_set_listener (lrg_air_sound_bus_get (boat.world), at);
	put_at (&boat, 100.0f);
	run (&boat, 0.2);
	hull = lrg_hull_component_get_hull (boat.home);
	boat.loudest = 0.0f;
	lrg_hull_damage (hull, lrg_hull_find_part (hull, "Skin aft"), 1.0);
	run (&boat, 1.0);
	g_assert_cmpuint (boat.events[LRG_HULL_EVENT_IMPLODE], >=, 1);
	g_assert_cmpuint (boat.pulses, >, 0);
	/* 27 MPa a metre away, a thousandth of it and less through the skin */
	g_test_message ("in the other cabin: %.0f Pa at most", boat.blast);
	g_assert_cmpfloat (boat.blast, >, 10.0f);
	g_assert_cmpfloat (boat.blast, <, 2e4f);
	g_assert_true (lrg_hull_get_part (hull, lrg_hull_find_part (hull, "Skin fore"), &other));
	g_test_message ("the fore skin: health %.2f, broken %d, load %.2f", other.health, other.broken, other.load);
	/* so near it, it does not hold either */
	g_assert_true (other.broken);
	close_boat (&boat);
}

/* Saved with the air of the level, and read into another one. */
static void
test_saved (void)
{
	Boat                      one;
	Boat                      two;
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autoptr(GBytes)         state = NULL;
	g_autoptr(GBytes)         damaged = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	LrgAirComponent          *air[2];
	LrgHullRoomState          a;
	LrgHullRoomState          b;
	LrgHullPartState          pa;
	LrgHullPartState          pb;
	LrgHull                  *hull;
	guint                     i;

	open_boat (&one, 100.0f);
	open_boat (&two, 100.0f);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgEntity3D) entity = lrg_entity3d_new_with_name ("Air");

		air[i] = lrg_air_component_new (LRG_AIR_QUALITY_LOW);
		g_object_set (air[i], "sound", FALSE, "smoke", FALSE, "size-x", 8.0f, "size-y", 4.0f, "size-z", 8.0f, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (air[i]));
		lrg_world3d_add_entity (i == 0 ? one.world : two.world, entity);
		g_object_unref (air[i]);
	}
	put_at (&one, 100.0f);
	hull = lrg_hull_component_get_hull (one.home);
	lrg_hull_pierce (hull, lrg_hull_find_part (hull, "Skin aft"), NULL, 1e-3);
	g_object_set (part_of (&one, "Hatch", LRG_TYPE_HULL_PART_COMPONENT), "open", 0.5f, NULL);
	run (&one, 10.0);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (air[0]), out, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (air[1]), in, &error));
	for (i = 1; i <= lrg_hull_get_n_rooms (hull); i++)
	{
		g_assert_true (lrg_hull_get_room (hull, i, &a));
		g_assert_true (lrg_hull_get_room (lrg_hull_component_get_hull (two.home), i, &b));
		g_assert_cmpfloat_with_epsilon (a.water, b.water, 1e-3 + 1e-6 * a.water);
		g_assert_cmpfloat_with_epsilon (a.air.pressure, b.air.pressure, 1e-6 * a.air.pressure);
	}
	i = lrg_hull_find_part (hull, "Hatch");
	g_assert_true (lrg_hull_get_part (lrg_hull_component_get_hull (two.home), i, &pb));
	g_assert_cmpfloat (pb.open, ==, 0.5);
	i = lrg_hull_find_part (hull, "Skin aft");
	g_assert_true (lrg_hull_get_part (hull, i, &pa));
	g_assert_true (lrg_hull_get_part (lrg_hull_component_get_hull (two.home), i, &pb));
	g_assert_cmpfloat (pa.hole, ==, pb.hole);

	/* damaged bytes change nothing */
	state = lrg_hull_component_make_state (one.home);
	for (i = 0; i < 400; i++)
	{
		gsize             n;
		const guint8     *data = g_bytes_get_data (state, &n);
		g_autofree guint8 *bent = g_memdup2 (data, n);
		g_autoptr(GBytes) bad = NULL;

		if (i % 4 == 0)
			n = n * i / 400;
		else
			bent[(i * 7919u) % n] ^= (guint8) (1u << (i % 8));
		bad = g_bytes_new (bent, n);
		(void) lrg_hull_component_apply_state (two.home, bad);
		run (&two, STEP);
		g_assert_true (lrg_hull_get_room (lrg_hull_component_get_hull (two.home), 1, &b));
		g_assert_true (isfinite (b.air.pressure) && isfinite (b.water));
	}
	close_boat (&one);
	close_boat (&two);
}

/* A host and a guest: what gives way does so on both. */
static void
test_two_machines (void)
{
	Boat                 here;
	Boat                 there;
	g_autoptr(LrgAirNet) host = NULL;
	g_autoptr(LrgAirNet) guest = NULL;
	g_autoptr(GError)    error = NULL;
	LrgHull             *hull;
	LrgHullPartState     p;
	LrgHullRoomState     a;
	LrgHullRoomState     b;
	gsize                sent = 0;
	guint                i;

	open_boat (&here, 20.0f);
	open_boat (&there, 20.0f);
	host = lrg_air_net_new (here.world, TRUE);
	guest = lrg_air_net_new (there.world, FALSE);
	g_object_set (guest, "shared-clock", TRUE, NULL);
	hull = lrg_hull_component_get_hull (here.home);
	put_at (&here, 100.0f);
	put_at (&there, 100.0f);
	/* on a guest nothing goes by itself */
	lrg_hull_damage (lrg_hull_component_get_hull (there.home), 1, 1.0);
	for (i = 0; i < 600; i++)
	{
		g_autoptr(GBytes) events = NULL;

		if (i == 60)
			lrg_hull_damage (hull, lrg_hull_find_part (hull, "Skin aft"), 1.0);
		lrg_world3d_step (here.world, STEP);
		events = lrg_air_net_take_events (host);
		if (events != NULL)
		{
			sent += g_bytes_get_size (events);
			g_assert_true (lrg_air_net_apply (guest, events, &error));
		}
		if (i % 60 == 59)
		{
			g_autoptr(GBytes) state = lrg_air_net_make_state (host, FALSE);

			sent += g_bytes_get_size (state);
			g_assert_true (lrg_air_net_apply (guest, state, &error));
		}
		lrg_world3d_step (there.world, STEP);
		if (i == 50)
		{
			g_assert_true (lrg_hull_get_part (lrg_hull_component_get_hull (there.home), 1, &p));
			g_assert_false (p.broken);
		}
	}
	g_assert_true (lrg_hull_get_part (lrg_hull_component_get_hull (there.home), lrg_hull_find_part (hull, "Skin aft"), &p));
	g_assert_true (p.broken);
	g_assert_cmpuint (here.events[LRG_HULL_EVENT_IMPLODE], >=, 1);
	g_assert_cmpuint (there.events[LRG_HULL_EVENT_IMPLODE], ==, here.events[LRG_HULL_EVENT_IMPLODE]);
	i = lrg_hull_find_room (hull, "Aft cabin");
	g_assert_true (lrg_hull_get_room (hull, i, &a));
	g_assert_true (lrg_hull_get_room (lrg_hull_component_get_hull (there.home), i, &b));
	g_test_message ("%" G_GSIZE_FORMAT " bytes in 10 s; aft %.0f and %.0f kg", sent, a.water, b.water);
	g_assert_cmpfloat_with_epsilon (a.water, b.water, 0.02 * a.water);
	close_boat (&here);
	close_boat (&there);
}

/* Taken apart while it runs. */
static void
test_changes (void)
{
	Boat          boat;
	LrgEntity3D  *entity;
	LrgHull      *hull;
	LrgHullPartState p;
	LrgHullRoomState r;
	guint         i;

	open_boat (&boat, 60.0f);
	hull = lrg_hull_component_get_hull (boat.home);
	lrg_hull_pierce (hull, lrg_hull_find_part (hull, "Skin aft"), NULL, 1e-3);
	run (&boat, 5.0);
	/* what is added is there, what was wet stays wet */
	g_object_set (part_of (&boat, "Hatch", LRG_TYPE_HULL_PART_COMPONENT), "thickness", 0.05f, NULL);
	run (&boat, 0.1);
	hull = lrg_hull_component_get_hull (boat.home);
	g_assert_true (lrg_hull_get_room (hull, lrg_hull_find_room (hull, "Aft cabin"), &r));
	g_assert_cmpfloat (r.water, >, 30.0);
	g_assert_true (lrg_hull_get_part (hull, lrg_hull_find_part (hull, "Skin aft"), &p));
	g_assert_cmpfloat (p.hole, >, 0.9e-3);
	entity = lrg_world3d_find_by_name (boat.world, "Hatch");
	lrg_entity3d_remove_child (lrg_entity3d_get_parent (entity), entity);
	run (&boat, 0.1);
	g_assert_cmpuint (lrg_hull_get_n_parts (lrg_hull_component_get_hull (boat.home)), ==, 5);
	/* its skin and dome have the sea on both sides then, and the bulkhead on one */
	for (i = 0; i < 5; i++)
		g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, i == 1 || i == 3 ? "*has the same on both sides*" : "*there is no room \"Aft cabin\"*");
	entity = lrg_world3d_find_by_name (boat.world, "Aft cabin");
	lrg_entity3d_remove_child (lrg_entity3d_get_parent (entity), entity);
	run (&boat, 0.1);
	g_test_assert_expected_messages ();
	/* and what comes makes it anew, so it says so each time */
	entity = lrg_world3d_find_by_name (boat.world, "Skin aft");
	lrg_entity3d_remove_child (lrg_entity3d_get_parent (entity), entity);
	entity = lrg_world3d_find_by_name (boat.world, "Dome aft");
	lrg_entity3d_remove_child (lrg_entity3d_get_parent (entity), entity);
	entity = lrg_world3d_find_by_name (boat.world, "Bulkhead");
	lrg_entity3d_remove_child (lrg_entity3d_get_parent (entity), entity);
	run (&boat, 0.1);
	g_assert_cmpuint (lrg_hull_get_n_rooms (lrg_hull_component_get_hull (boat.home)), ==, 5);
	/* the ship leaves, comes back, and leaves for good */
	g_object_ref (boat.ship);
	for (i = 0; i < 3; i++)
	{
		(void) lrg_world3d_remove_entity (boat.world, boat.ship);
		run (&boat, 0.1);
		lrg_world3d_add_entity (boat.world, boat.ship);
		run (&boat, 0.1);
	}
	(void) lrg_world3d_remove_entity (boat.world, boat.ship);
	g_object_unref (boat.ship);
	run (&boat, 0.1);
	close_boat (&boat);
}

static LrgEntity3D *
add_below (LrgEntity3D  *parent,
           const gchar  *name,
           gfloat        x,
           gfloat        z,
           LrgComponent *component)
{
	g_autoptr(LrgEntity3D) entity = lrg_entity3d_new_with_name (name);
	const gfloat           at[3] = { x, 0.0f, z };

	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_add_component (entity, component);
	lrg_entity3d_add_child (parent, entity);
	g_object_unref (component);
	return entity;
}

/* A house on the bottom of a lake, made in code, without any physics: its walls find
 * their rooms by themselves, a window goes, the door holds, and then is opened. */
static void
test_base (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D) base = lrg_entity3d_new_with_name ("Base");
	g_autoptr(LrgEntity3D) lake = lrg_entity3d_new_with_name ("Lake");
	LrgSeaColumnComponent *water = lrg_sea_column_component_new ();
	LrgHullComponent      *home = lrg_hull_component_new ();
	LrgVesselComponent    *none = lrg_vessel_component_new ();
	LrgHullRoomComponent  *lab = lrg_hull_room_component_new (LRG_HULL_ROOM_CABIN);
	LrgHullRoomComponent  *lock = lrg_hull_room_component_new (LRG_HULL_ROOM_CABIN);
	LrgHullPartComponent  *door = lrg_hull_part_component_new (LRG_HULL_PLATE);
	LrgHullPartComponent  *window = lrg_hull_part_component_new (LRG_HULL_DISC);
	const gfloat           at[3] = { 0.0f, -30.0f, 0.0f };
	g_autoptr(LrgSeaColumn) ocean = lrg_sea_column_new (35.0, 10.0, 4.0, 500.0, 101325.0, 9.81);
	LrgAirSample           air;
	LrgHullRoomState       room;
	LrgHullPartState       part;
	LrgVesselGauges        g;
	LrgSeaState            s;
	LrgHull               *hull;
	gfloat                 depth;
	gdouble                flow;
	guint                  opening;
	guint                  i;

	g_object_set (water, "salinity", 0.0f, "surface-temperature", 15.0f, NULL);
	lrg_entity3d_add_component (lake, LRG_COMPONENT (water));
	lrg_world3d_add_entity (world, lake);
	lrg_entity3d_set_position (base, at);
	lrg_entity3d_add_component (base, LRG_COMPONENT (home));
	g_object_set (home, "sound", FALSE, "creep", 0.0f, NULL);
	(void) add_below (base, "Lab", 1.0f, 0.0f, LRG_COMPONENT (lab));
	(void) add_below (base, "Lock", -1.0f, 0.0f, LRG_COMPONENT (lock));
	g_object_set (door, "size-x", 0.05f, "size-y", 1.8f, "size-z", 0.8f, "thickness", 0.03f, "holds", 1e6f, NULL);
	(void) add_below (base, "Door", 0.0f, 0.0f, LRG_COMPONENT (door));
	g_object_set (window, "size-x", 0.8f, "size-y", 0.8f, "size-z", 0.04f, "material", "acrylic", "thickness", 0.03f, "clamped", FALSE, NULL);
	(void) add_below (base, "Window", 1.0f, 1.02f, LRG_COMPONENT (window));
	lrg_world3d_add_entity (world, base);
	g_assert_true (lrg_sea_column_component_find (world) == water);
	lrg_sea_column_sample (lrg_sea_column_component_get_column (water), 0.0, &s);
	g_assert_cmpfloat_with_epsilon (s.density, 999.1, 0.1);
	g_assert_true (lrg_hull_component_prepare (home));
	lrg_world3d_step (world, STEP);
	hull = lrg_hull_component_get_hull (home);
	g_assert_cmpuint (lrg_hull_room_component_get_number (lab), ==, 1);
	g_assert_cmpuint (lrg_hull_room_component_get_number (lock), ==, 2);
	g_assert_cmpuint (lrg_hull_part_component_get_number (door), ==, 1);
	g_assert_cmpuint (lrg_hull_get_n_parts (hull), ==, 2);
	g_object_get (home, "depth", &depth, NULL);
	g_assert_cmpfloat (depth, ==, 30.0f);
	/* the window is pressed in from the side that is wet; a push along its z is
	 * above 0, and it lies with its z outwards */
	g_assert_true (lrg_hull_part_component_get_state (window, &part));
	g_assert_cmpfloat_with_epsilon (part.pressure, -999.3 * 9.81 * 30.0, 1.5e3);
	g_assert_false (lrg_vessel_component_get_gauges (none, &g));
	/* helium in the lock */
	lrg_air_sample_init_standard (&air, 101325.0, 290.0, 0.0);
	memset (air.content, 0, sizeof air.content);
	air.content[LRG_AIR_HELIUM] = 0.168f;
	lrg_hull_set_air (hull, 2, &air);
	g_assert_true (lrg_hull_room_component_get_state (lock, &room));
	g_assert_cmpfloat_with_epsilon (room.air.pressure, 1.012e5, 0.01e5);

	g_object_set (window, "broken", TRUE, NULL);
	for (i = 0; i < 60 * 20; i++)
		lrg_world3d_step (world, STEP);
	g_assert_true (lrg_hull_room_component_get_state (lab, &room));
	/* up to the upper edge of the window and some more, for its air is pressed */
	g_test_message ("lab: %.0f %% water at %.2f bar", 100.0 * room.share, 1e-5 * room.air.pressure);
	g_assert_cmpfloat (room.share, >, 0.6);
	g_assert_true (lrg_hull_room_component_get_state (lock, &room));
	g_assert_cmpfloat (room.water, ==, 0.0);
	g_assert_true (lrg_hull_part_component_get_state (door, &part));
	g_assert_cmpfloat (part.load, >, 0.25);
	g_object_set (door, "open", 1.0f, NULL);
	for (i = 0; i < 60 * 20; i++)
		lrg_world3d_step (world, STEP);
	g_assert_true (lrg_hull_room_component_get_state (lock, &room));
	g_assert_cmpfloat (room.share, >, 0.4);
	/* a valve that somebody adds to the hull itself */
	opening = lrg_hull_add_opening (hull, "drain", 1, 2, (const gfloat[3]) { 0.0f, -0.9f, 0.0f }, 0.01, 0.0);
	lrg_hull_set_opening (hull, opening, 0.5);
	lrg_hull_set_sea (hull, ocean);
	lrg_hull_step (hull, STEP);
	g_assert_cmpfloat (lrg_hull_get_opening (hull, opening, &flow, NULL), ==, 0.5);
	g_assert_true (isfinite (flow));
	lrg_hull_component_rebuild (home);
	lrg_world3d_step (world, STEP);
	g_assert_true (lrg_hull_component_get_hull (home) != hull || lrg_hull_get_opening (hull, opening, NULL, NULL) == 0.0);
	g_object_unref (none);
	g_object_unref (home);
	g_object_unref (water);
}

/* Frames from a millisecond to half a second, and nonsense on all its controls. */
static void
test_odd (void)
{
	static const gchar *const controls[] = { "throttle", "rudder", "planes", "ballast", "target-depth" };
	g_autoptr(GRand)          rand = g_rand_new_with_seed (3);
	Boat                      boat;
	LrgVesselGauges           g;
	guint                     i;

	open_boat (&boat, 40.0f);
	g_object_set (boat.vessel, "hold-depth", TRUE, "target-depth", 40.0f, NULL);
	for (i = 0; i < 1500; i++)
	{
		lrg_world3d_step (boat.world, (gfloat) pow (10.0, g_rand_double_range (rand, -3.0, -0.3)));
		if (i % 50 == 0)
		{
			const gfloat value = (gfloat) g_rand_double_range (rand, -1.0, 1.0);

			g_object_set (boat.vessel, controls[(i / 50) % 5u], (i / 50) % 5u == 4u ? 100.0f * fabsf (value) : value, NULL);
		}
		if (i % 300 == 299)
			g_test_message ("frame %u: %.1f m, %.2f m/s, pitch %.0f, %.0f kg", i, g.depth, g.speed, g.pitch, g.mass);
		if (i == 1200)
			g_object_set (boat.vessel, "mass", 1e10f, "propeller", 100.0f, "turns", 1000.0f, "fins", 1e4f, NULL);
		if (i == 1220)
			g_object_set (boat.vessel, "mass", 24280.0f, "propeller", 0.7f, "turns", 7.0f, "fins", 0.5f, NULL);
		g_assert_true (lrg_vessel_component_get_gauges (boat.vessel, &g));
		g_assert_true (isfinite (g.depth) && isfinite (g.speed) && isfinite (g.pitch) && isfinite (g.heavy) && isfinite (g.mass));
	}
	g_test_message ("%.1f m, %.2f m/s after %u frames", g.depth, g.speed, i);
	close_boat (&boat);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/depth-level/built", test_built);
	g_test_add_func ("/depth-level/trim", test_trim);
	g_test_add_func ("/depth-level/dive", test_dive);
	g_test_add_func ("/depth-level/drive", test_drive);
	g_test_add_func ("/depth-level/story", test_story);
	g_test_add_func ("/depth-level/inside", test_inside);
	g_test_add_func ("/depth-level/sounds", test_sounds);
	g_test_add_func ("/depth-level/implosion", test_implosion);
	g_test_add_func ("/depth-level/saved", test_saved);
	g_test_add_func ("/depth-level/two-machines", test_two_machines);
	g_test_add_func ("/depth-level/changes", test_changes);
	g_test_add_func ("/depth-level/base", test_base);
	g_test_add_func ("/depth-level/odd", test_odd);
	return g_test_run ();
}
