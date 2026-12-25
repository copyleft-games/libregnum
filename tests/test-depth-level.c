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
	LrgShipComponent *vessel;
	LrgRigidBodyComponent *body;
	guint               events[LRG_HULL_EVENT_JAM + 1];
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

/* The level of the example without what is only to be looked at, whose shapes and
 * textures take seconds to make.  All files it names have to be there. */
static gchar *
make_plain (void)
{
	static const gchar   from[] = "../examples/data/depth/submarine.rlevel";
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *text = NULL;
	g_auto(GStrv)        lines = NULL;
	GString             *out = g_string_new (NULL);
	gchar               *path;
	guint                files = 0;
	guint                i;
	gint                 fd;

	g_assert_true (g_file_get_contents (from, &text, NULL, &error));
	g_assert_no_error (error);
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		gchar *name = strstr (lines[i], "submarine/");

		for (; name != NULL && strstr (lines[i], "visual:") != NULL; name = strstr (name + 1, "submarine/"))
		{
			g_autofree gchar *file = g_strndup (name, strcspn (name, ",} "));
			g_autofree gchar *full = g_build_filename ("../examples/data/depth", file, NULL);

			g_assert_true (g_file_test (full, G_FILE_TEST_EXISTS));
			files++;
		}
		if (strstr (lines[i], "kind: mesh_asset") != NULL)
			continue;
		name = strstr (lines[i], "material: submarine/");
		if (name != NULL)
		{
			const gchar *rest = name + strcspn (name, ",}");

			g_string_append_len (out, lines[i], name - lines[i]);
			g_string_append_printf (out, "material: {color: [0.6, 0.6, 0.6, 1.0]}%s\n", rest);
		}
		else
			g_string_append_printf (out, "%s\n", lines[i]);
	}
	g_assert_cmpuint (files, >, 20);
	fd = g_file_open_tmp ("lrg-submarine-XXXXXX.rlevel", &path, &error);
	g_assert_no_error (error);
	(void) g_close (fd, NULL);
	g_assert_true (g_file_set_contents (path, out->str, -1, NULL));
	g_string_free (out, TRUE);
	return path;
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
	{
		g_autofree gchar *path = make_plain ();

		level = lrg_level_load_world3d (path, boat->world, &error);
		(void) g_remove (path);
	}
	g_assert_no_error (error);
	g_assert_nonnull (level);
	boat->ship = lrg_world3d_find_by_name (boat->world, "Submarine");
	g_assert_nonnull (boat->ship);
	boat->home = LRG_HULL_COMPONENT (lrg_entity3d_get_component (boat->ship, LRG_TYPE_HULL_COMPONENT));
	boat->vessel = LRG_SHIP_COMPONENT (lrg_entity3d_get_component (boat->ship, LRG_TYPE_SHIP_COMPONENT));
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
	LrgShipGauges  g;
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
	g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g));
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
	LrgShipGauges g;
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
		g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g));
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
	LrgShipGauges g;
	gdouble         worst = 0.0;
	guint           i;

	open_boat (&boat, 3.0f);
	g_object_set (boat.vessel, "ballast", -1.0f, NULL);
	run (&boat, 60.0);
	g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g));
	g_test_message ("up: %.2f m, ballast %.2f, lift %.0f N of %.0f, pitch %.1f", g.depth, g.ballast, g.lift, g.mass * 9.81, g.pitch);
	g_assert_cmpfloat (g.ballast, <, 0.25);
	g_assert_cmpfloat (g.depth, <, 1.0);
	g_assert_cmpfloat_with_epsilon (g.lift, g.mass * 9.81, 0.02 * g.mass * 9.81);

	g_object_set (boat.vessel, "ballast", 1.0f, "hold-depth", TRUE, "target-depth", 25.0f, NULL);
	run (&boat, 240.0);
	for (i = 0; i < 30; i++)
	{
		run (&boat, 1.0);
		g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g));
		worst = MAX (worst, fabs (g.depth - 25.0));
	}
	g_test_message ("held: %.2f m, off by %.2f m at most, ballast %.2f", g.depth, worst, g.ballast);
	g_assert_cmpfloat (worst, <, 1.0);
	g_object_set (boat.vessel, "target-depth", 40.0f, NULL);
	run (&boat, 180.0);
	g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g));
	g_assert_cmpfloat_with_epsilon (g.depth, 40.0, 1.0);
	close_boat (&boat);
}

/* The propeller drives it until its drag is as large as the thrust, and the rudder
 * turns it to starboard. */
static void
test_drive (void)
{
	Boat            boat;
	LrgShipGauges g;
	LrgShipGauges turned;
	gdouble         power;
	gdouble         thrust;

	thrust = lrg_ship_propeller_thrust (0.7, 7.0, 0.0, 1027.0, &power);
	physics_check ("depth", "Screw of 0.7 m at 420 turns a minute, standing", "K_T 0.45, Wageningen B series", "kN",
	               1e-3 * 0.45 * 1027.0 * 49.0 * pow (0.7, 4.0), 1e-3 * thrust, 0.01);
	g_assert_cmpfloat (lrg_ship_propeller_thrust (0.7, -7.0, 0.0, 1027.0, NULL), <, 0.0);
	g_assert_cmpfloat (lrg_ship_propeller_thrust (0.7, NAN, 0.0, 1027.0, NULL), ==, 0.0);
	/* no more comes out than goes in */
	g_assert_cmpfloat (lrg_ship_propeller_thrust (0.7, 7.0, 3.0, 1027.0, &power) * 3.0, <, power);

	open_boat (&boat, 30.0f);
	g_object_set (boat.vessel, "throttle", 1.0f, "hold-depth", TRUE, "target-depth", 30.0f, "capacity", 1e9f, "battery", 1e9f, NULL);
	run (&boat, 90.0);
	g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g));
	g_test_message ("%.2f m/s, pitch %.1f, %.0f kW, depth %.1f, heading %.1f", g.speed, g.pitch, 1e-3 * g.power, g.depth, g.heading);
	g_assert_cmpfloat (g.speed, >, 1.0);
	g_assert_cmpfloat (g.speed, <, 7.0 * 0.7 * 1.05);
	g_assert_cmpfloat (g.battery, <, 1e9);
	g_assert_cmpfloat (MIN (g.heading, 360.0 - g.heading), <, 5.0);
	g_object_set (boat.vessel, "rudder", 1.0f, NULL);
	run (&boat, 8.0);
	g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &turned));
	g_test_message ("turned to %.1f, roll %.1f", turned.heading, turned.roll);
	g_assert_cmpfloat (turned.heading, >, 5.0);
	g_assert_cmpfloat (turned.heading, <, 180.0);
	/* an empty battery */
	g_object_set (boat.vessel, "rudder", 0.0f, "battery", 1.0f, NULL);
	run (&boat, 60.0);
	g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g));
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
	LrgShipGauges  g;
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
	g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g));
	crush = g.crush_depth;
	put_at (&boat, (gfloat) (0.80 * crush));
	for (i = 0; i < 120 && boat.events[LRG_HULL_EVENT_LEAK] == 0; i++)
		run (&boat, 0.5);
	g_test_message ("%.0f m of %.0f: %u creaks, %u pops, %u groans, %u leaks after %.0f s", 0.80 * crush, crush, boat.events[LRG_HULL_EVENT_CREAK],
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
	g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g));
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
		g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g));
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
	LrgShipComponent    *none = lrg_ship_component_new ();
	LrgHullRoomComponent  *lab = lrg_hull_room_component_new (LRG_HULL_ROOM_CABIN);
	LrgHullRoomComponent  *lock = lrg_hull_room_component_new (LRG_HULL_ROOM_CABIN);
	LrgHullPartComponent  *door = lrg_hull_part_component_new (LRG_HULL_PLATE);
	LrgHullPartComponent  *window = lrg_hull_part_component_new (LRG_HULL_DISC);
	const gfloat           at[3] = { 0.0f, -30.0f, 0.0f };
	g_autoptr(LrgSeaColumn) ocean = lrg_sea_column_new (35.0, 283.15, 277.15, 500.0, 101325.0, 9.81);
	LrgAirSample           air;
	LrgHullRoomState       room;
	LrgHullPartState       part;
	LrgShipGauges        g;
	LrgSeaState            s;
	LrgHull               *hull;
	gfloat                 depth;
	gdouble                flow;
	guint                  opening;
	guint                  i;

	g_object_set (water, "salinity", 0.0f, "surface-temperature", 288.15f, NULL);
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
	g_assert_cmpfloat_with_epsilon (s.temperature, 288.15, 1e-3);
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
	g_assert_false (lrg_ship_component_get_gauges (none, &g));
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
	LrgShipGauges           g;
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
		g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g));
		g_assert_true (isfinite (g.depth) && isfinite (g.speed) && isfinite (g.pitch) && isfinite (g.heavy) && isfinite (g.mass));
	}
	g_test_message ("%.1f m, %.2f m/s after %u frames", g.depth, g.speed, i);
	close_boat (&boat);
}

/* Cracked, and then falling in: saved in the middle of it, it goes on elsewhere as it
 * does here. */
static void
test_saved_breaking (void)
{
	guint stage;

	for (stage = 0; stage < 2; stage++)
	{
		Boat              boats[2];
		LrgHull          *hulls[2];
		g_autoptr(GBytes) state = NULL;
		g_autoptr(GBytes) cut = NULL;
		LrgHullPartState  part[2];
		LrgHullRoomState  room[2];
		guint             skin;
		guint             i;
		guint             k;

		for (k = 0; k < 2; k++)
		{
			open_boat (&boats[k], 20.0f);
			hulls[k] = lrg_hull_component_get_hull (boats[k].home);
			g_object_set (boats[k].home, "sound", FALSE, NULL);
			run (&boats[k], 0.1);
		}
		skin = lrg_hull_find_part (hulls[0], "Skin aft");
		/* it stands still: what is compared is the hull */
		for (i = 0; i < 1800; i++)
		{
			put_at (&boats[0], 140.0f);
			lrg_world3d_step (boats[0].world, STEP);
			g_assert_true (lrg_hull_get_part (hulls[0], skin, &part[0]));
			if (part[0].crack > 0.15)
				break;
		}
		g_assert_cmpfloat (part[0].crack, >, 0.1);
		if (stage == 1)
		{
			lrg_hull_damage (hulls[0], skin, 1.0);
			lrg_world3d_step (boats[0].world, STEP);
			lrg_world3d_step (boats[0].world, STEP);
			g_assert_true (lrg_hull_get_part (hulls[0], skin, &part[0]));
			g_assert_true (part[0].broken);
			g_assert_cmpfloat (part[0].fold, >, 0.0);
			g_assert_cmpfloat (part[0].fold, <, 0.6);
		}
		state = lrg_hull_component_make_state (boats[0].home);
		/* half of it is refused and changes nothing */
		cut = g_bytes_new_from_bytes (state, 0, g_bytes_get_size (state) / 2u);
		g_assert_false (lrg_hull_component_apply_state (boats[1].home, cut));
		g_assert_true (lrg_hull_get_part (hulls[1], skin, &part[1]));
		g_assert_cmpfloat (part[1].crack, ==, 0.0);
		put_at (&boats[1], 140.0f);
		g_assert_true (lrg_hull_component_apply_state (boats[1].home, state));
		for (i = 0; i < 180; i++)
			for (k = 0; k < 2; k++)
			{
				put_at (&boats[k], 140.0f);
				lrg_world3d_step (boats[k].world, STEP);
			}
		for (k = 0; k < 2; k++)
		{
			g_assert_true (lrg_hull_get_part (hulls[k], skin, &part[k]));
			g_assert_true (lrg_hull_get_room (hulls[k], lrg_hull_find_room (hulls[k], "Aft cabin"), &room[k]));
		}
		g_test_message ("%s: cracks %.3f and %.3f m, fold %.2f and %.2f, water %.0f and %.0f kg", stage == 0 ? "cracked" : "falling in", part[0].crack,
		                part[1].crack, part[0].fold, part[1].fold, room[0].water, room[1].water);
		g_assert_cmpint (part[0].broken, ==, part[1].broken);
		g_assert_cmpint (part[0].broken, ==, stage == 1);
		g_assert_cmpfloat_with_epsilon (part[0].crack, part[1].crack, 0.01 + 0.02 * part[0].crack);
		g_assert_cmpfloat_with_epsilon (part[0].fold, part[1].fold, 0.02);
		g_assert_cmpfloat_with_epsilon (room[0].water, room[1].water, 2.0 + 0.02 * room[0].water);
		for (k = 0; k < 2; k++)
			close_boat (&boats[k]);
	}
}

static LrgWorld3D *
load_text (const gchar *text)
{
	g_autoptr(GError)   error = NULL;
	g_autoptr(LrgLevel) level = NULL;
	g_autofree gchar   *path = NULL;
	LrgWorld3D         *world = lrg_world3d_new ();
	gint                fd = g_file_open_tmp ("lrg-depth-XXXXXX.rlevel", &path, &error);

	g_assert_no_error (error);
	(void) g_close (fd, NULL);
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	(void) g_remove (path);
	g_assert_no_error (error);
	g_assert_nonnull (level);
	lrg_world3d_ensure_physics (world);
	return world;
}

static const gfloat *
mesh_of (LrgWorld3D  *world,
         const gchar *name,
         gsize       *out_n)
{
	LrgComponent *drawn = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, name), LRG_TYPE_MESH_RENDERER_COMPONENT);

	g_assert_nonnull (drawn);
	return lrg_mesh_data_get_positions (lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (drawn)), out_n);
}

/* A short tube with a dome on it, 900 m down. */
#define TUBE(props) \
	"type: level\nname: tube\nnodes:\n" \
	"  - name: Sea\n    components:\n      - {type: sea-column3d, props: {size: 4000, depth: 1000}}\n" \
	"  - name: Bond\n    components:\n      - {type: bond3d}\n" \
	"  - name: Base\n    transform: {location: [0, -900, 0]}\n    components:\n" \
	"      - {type: hull3d, props: {thickness: 0.05, sound: false, creep: 0" props "}}\n    children:\n" \
	"      - name: Lab\n        components:\n          - {type: hull-room3d, props: {shape: cylinder, size-x: 2, size-y: 3}}\n" \
	"      - name: Tube\n        visual: {kind: primitive, primitive: cylinder}\n        components:\n" \
	"          - {type: hull-part3d, props: {shape: cylinder, size-x: 2.02, size-y: 3, from: sea, to: Lab}}\n" \
	"      - name: Dome\n        transform: {location: [0, 1.5, 0]}\n        visual: {kind: primitive, primitive: sphere}\n" \
	"        components:\n          - {type: hull-part3d, props: {shape: sphere, half: true, size-x: 2.02, thickness: 0.06, from: sea, to: Lab}}\n"

static gdouble
top_of (LrgWorld3D *world)
{
	gsize         n;
	const gfloat *p = mesh_of (world, "Dome", &n);
	gfloat        top = -G_MAXFLOAT;
	gsize         i;

	for (i = 1; i < n; i += 3)
		top = MAX (top, p[i]);
	return top;
}

/* A dome that the sea has pushed in is where it is after loading too: when the tube still
 * falls in, and when all of it is over. */
static void
test_saved_dome (void)
{
	static const guint until[2] = { 2, 180 };
	guint              k;

	for (k = 0; k < G_N_ELEMENTS (until); k++)
	{
		g_autoptr(LrgWorld3D) first = load_text (TUBE (""));
		g_autoptr(LrgWorld3D) second = load_text (TUBE (""));
		LrgWorld3D           *world[2] = { first, second };
		g_autoptr(GBytes)     state = NULL;
		LrgHullComponent     *home[2];
		LrgHull              *hull;
		gdouble               whole;
		guint                 i;
		guint                 j;

		for (j = 0; j < 2; j++)
		{
			home[j] = LRG_HULL_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world[j], "Base"), LRG_TYPE_HULL_COMPONENT));
			for (i = 0; i < 10; i++)
				lrg_world3d_step (world[j], STEP);
		}
		whole = top_of (world[0]);
		hull = lrg_hull_component_get_hull (home[0]);
		lrg_hull_damage (hull, lrg_hull_find_part (hull, "Tube"), 1.0);
		for (i = 0; i < until[k]; i++)
			lrg_world3d_step (world[0], STEP);
		state = lrg_hull_component_make_state (home[0]);
		g_assert_true (lrg_hull_component_apply_state (home[1], state));
		for (i = 0; i < 180; i++)
			for (j = 0; j < 2; j++)
				lrg_world3d_step (world[j], STEP);
		g_test_message ("the top of the dome was at %.2f m and is at %.2f and %.2f m", whole, top_of (world[0]), top_of (world[1]));
		g_assert_cmpfloat (top_of (world[0]), <, whole - 0.5);
		g_assert_cmpfloat_with_epsilon (top_of (world[0]), top_of (world[1]), 0.02);
	}
}

/* Frames a tenth of a millimetre apart are not a hundred thousand to draw. */
static void
test_many_frames (void)
{
	g_autoptr(LrgWorld3D) world = load_text (TUBE (", spacing: 0.0001, rib-height: 0.08, rib-thickness: 0.01"));
	gsize                 n;

	lrg_world3d_step (world, STEP);
	(void) mesh_of (world, "Tube", &n);
	g_assert_cmpuint (n, >, 3u * 100000u);
	g_assert_cmpuint (n, <, 3u * 400000u);
}

static void
sum_books (LrgWorld3D *world,
           gdouble    *out)
{
	LrgBondLedger l;
	guint         i;

	lrg_bond_get_ledger (lrg_bond_component_get_bond (lrg_bond_component_find (world)), &l);
	out[0] = l.liquid[0] + l.liquid_left[0] - l.liquid_made[0];
	out[1] = 0.0;
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		out[1] += l.gas[i] + l.gas_left[i] - l.gas_made[i];
	out[2] = l.energy + l.energy_left - l.heat - l.work;
	out[3] = l.liquid[0];
}

/* A hull that is made anew, that has another room, that is loaded and that goes: all that
 * came in stays in the books as come in. */
static void
test_books_stay (void)
{
	g_autoptr(LrgWorld3D)  world = load_text (TUBE (""));
	g_autoptr(GBytes)      state = NULL;
	LrgEntity3D           *base = lrg_world3d_find_by_name (world, "Base");
	LrgHullComponent      *home = LRG_HULL_COMPONENT (lrg_entity3d_get_component (base, LRG_TYPE_HULL_COMPONENT));
	LrgHull               *hull;
	gdouble                before[4];
	gdouble                after[4];
	guint                  stage;
	guint                  i;

	for (i = 0; i < 60; i++)
		lrg_world3d_step (world, STEP);
	state = lrg_hull_component_make_state (home);
	hull = lrg_hull_component_get_hull (home);
	lrg_hull_pierce (hull, lrg_hull_find_part (hull, "Tube"), NULL, 1e-3);
	sum_books (world, before);
	for (stage = 0; stage < 4; stage++)
	{
		for (i = 0; i < 60; i++)
			lrg_world3d_step (world, STEP);
		sum_books (world, after);
		g_test_message ("stage %u: %.1f kg of water; %.3g kg, %.3g kg of gas, %.3g J off", stage, after[3], after[0] - before[0], after[1] - before[1],
		                after[2] - before[2]);
		g_assert_cmpfloat_with_epsilon (after[0], before[0], 1e-6);
		g_assert_cmpfloat_with_epsilon (after[1], before[1], 1e-6);
		g_assert_cmpfloat_with_epsilon (after[2], before[2], 1e-6 * fabs (before[2]) + 1.0);
		if (stage < 3)
			g_assert_cmpfloat (after[3], >, 50.0);
		if (stage == 0)
			lrg_hull_component_rebuild (home);
		else if (stage == 1)
			g_object_set (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Lab"), LRG_TYPE_HULL_ROOM_COMPONENT), "size-y", 2.5f, NULL);
		else if (stage == 2)
			g_assert_true (lrg_hull_component_apply_state (home, state));
	}
	(void) lrg_world3d_remove_entity (world, base);
	for (i = 0; i < 60; i++)
		lrg_world3d_step (world, STEP);
	sum_books (world, after);
	g_assert_cmpfloat_with_epsilon (after[0], before[0], 1e-6);
	g_assert_cmpfloat_with_epsilon (after[1], before[1], 1e-6);
}

/* Damaged bytes are refused by a hull that is still to be made as well. */
static void
test_refused (void)
{
	g_autoptr(LrgWorld3D) world = load_text (TUBE (""));
	g_autoptr(GBytes)     state = NULL;
	g_autoptr(GBytes)     cut = NULL;
	LrgHullComponent     *home = LRG_HULL_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Base"), LRG_TYPE_HULL_COMPONENT));
	guint                 k;

	for (k = 0; k < 2; k++)
	{
		cut = g_bytes_new_static ("nonsense", 8);
		g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*is of another hull*");
		g_assert_false (lrg_hull_component_apply_state (home, cut));
		g_test_assert_expected_messages ();
		g_clear_pointer (&cut, g_bytes_unref);
		lrg_hull_component_rebuild (home);
	}
	lrg_world3d_step (world, STEP);
	state = lrg_hull_component_make_state (home);
	lrg_hull_component_rebuild (home);
	g_assert_true (lrg_hull_component_apply_state (home, state));
}

/* The farthest point of a mesh from its y, and the nearest. */
static void
measure_tube (LrgEntity3D *entity,
              gfloat      *out_near,
              gfloat      *out_far)
{
	const LrgMeshData *mesh = lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT)));
	const gfloat      *p;
	const gfloat      *n;
	gsize              n_floats;
	gsize              n_normals;
	gsize              i;

	g_assert_nonnull (mesh);
	p = lrg_mesh_data_get_positions (mesh, &n_floats);
	n = lrg_mesh_data_get_normals (mesh, &n_normals);
	g_assert_cmpuint (n_normals, ==, n_floats);
	g_assert_true (lrg_mesh_data_has_attribute (mesh, LRG_MESH_ATTRIBUTE_UV));
	*out_near = G_MAXFLOAT;
	*out_far = 0.0f;
	for (i = 0; i + 2 < n_floats; i += 3)
	{
		const gfloat r = hypotf (p[i], p[i + 2]);

		g_assert_true (isfinite (p[i]) && isfinite (p[i + 1]) && isfinite (p[i + 2]));
		g_assert_cmpfloat_with_epsilon (n[i] * n[i] + n[i + 1] * n[i + 1] + n[i + 2] * n[i + 2], 1.0f, 0.01f);
		*out_near = MIN (*out_near, r);
		*out_far = MAX (*out_far, r);
	}
}

/* What is drawn and bumped into is the wall as it is bent. */
static void
test_seen (void)
{
	Boat                              boat;
	g_autoptr(LrgColliderComponent3D) solid = lrg_collider_component3d_new (LRG_COLLIDER3D_MESH);
	LrgEntity3D                      *skin;
	LrgEntity3D                      *dome;
	LrgHull                          *hull;
	LrgHullPartState                  part;
	gfloat                            at[2][3];
	gfloat                            near;
	gfloat                            far;
	gfloat                            least;
	guint                             i;

	open_boat (&boat, 20.0f);
	g_object_set (boat.home, "sound", FALSE, "creep", 0.0f, NULL);
	run (&boat, 0.1);
	hull = lrg_hull_component_get_hull (boat.home);
	skin = lrg_world3d_find_by_name (boat.world, "Skin aft");
	dome = lrg_world3d_find_by_name (boat.world, "Dome aft");
	lrg_entity3d_add_component (skin, LRG_COMPONENT (solid));
	run (&boat, 0.5);
	measure_tube (skin, &near, &far);
	g_test_message ("at 20 m: %.4f to %.4f m", near, far);
	/* 10 mm of steel, half of a hundredth out of round, frames of 60 mm */
	g_assert_cmpfloat_with_epsilon (far, 1.0f, 0.02f);
	g_assert_cmpfloat_with_epsilon (near, 0.935f, 0.02f);
	/* with a scale of 1 it is drawn by as much as it is bent */
	g_object_set (boat.home, "strain-scale", 20.0f, NULL);
	put_at (&boat, 130.0f);
	run (&boat, 0.5);
	measure_tube (skin, &least, &far);
	g_assert_true (lrg_hull_get_part (hull, lrg_hull_find_part (hull, "Skin aft"), &part));
	g_test_message ("at 130 m, drawn 20 times: %.4f to %.4f m; %.2f mm in the middle of a bay", least, far, 1e3 * part.deflection);
	g_assert_cmpfloat (least, <, near - 0.01f);
	g_object_set (boat.home, "strain-scale", 1.0f, NULL);
	/* and then it lies folded, its dome driven in */
	lrg_entity3d_get_world_position (dome, at[0]);
	lrg_hull_damage (hull, lrg_hull_find_part (hull, "Skin aft"), 1.0);
	for (i = 0; i < 60; i++)
		run (&boat, STEP);
	measure_tube (skin, &least, &far);
	g_test_message ("folded: %.3f to %.3f m", least, far);
	g_assert_cmpfloat (least, <, 0.35f);
	{
		const LrgMeshData *mesh = lrg_mesh_renderer_component_get_mesh_data (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (dome, LRG_TYPE_MESH_RENDERER_COMPONENT)));
		gfloat             top = 0.0f;
		gsize              n;
		const gfloat      *p = lrg_mesh_data_get_positions (mesh, &n);
		gsize              k;

		for (k = 1; k < n; k += 3)
			top = MAX (top, p[k]);
		g_test_message ("the dome stands out by %.2f m, it was 1.0", top);
		g_assert_cmpfloat (top, <, 0.7f);
	}
	(void) at;
	close_boat (&boat);
}

/* A house that sinks in a harbour with walls lifts its level by as much as it is
 * large; what then leaks into it is gone outside. */
static void
test_harbour (void)
{
	static const gchar level[] =
		"type: level\nname: harbour\ndefault_view: 3d\nnodes:\n"
		"  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [5, 0.5, 5]}]}\n"
		"  - name: Wall 1\n    transform: {location: [4.5, 2, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [0.5, 2, 5]}]}\n"
		"  - name: Wall 2\n    transform: {location: [-4.5, 2, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [0.5, 2, 5]}]}\n"
		"  - name: Wall 3\n    transform: {location: [0, 2, 4.5]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [5, 2, 0.5]}]}\n"
		"  - name: Wall 4\n    transform: {location: [0, 2, -4.5]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [5, 2, 0.5]}]}\n"
		"  - name: Water\n    transform: {location: [0, 2, 0]}\n    components:\n"
		"      - {type: liquid3d, props: {size-x: 10, size-y: 4.4, size-z: 10, cell: 0.25}}\n"
		"  - name: Spring\n    transform: {location: [0, 0.05, 0]}\n    components:\n"
		"      - {type: liquid-source3d, props: {fill: 2.5, radius: 0.3}}\n"
		"  - name: House\n    transform: {location: [0, 4.0, 0]}\n    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 5000}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 1.0, half-extent-y: 0.6, half-extent-z: 0.8}}\n"
		"      - {type: hull3d, props: {sound: false, creep: 0}}\n"
		"    children:\n"
		"      - name: Room\n        components:\n          - {type: hull-room3d, props: {size-x: 1.9, size-y: 1.1, size-z: 1.5}}\n"
		"      - name: Side\n        transform: {location: [0, -0.3, 0.78]}\n        components:\n"
		"          - {type: hull-part3d, props: {size-x: 1.0, size-y: 0.4, size-z: 0.03, thickness: 0.03}}\n";
	g_autofree gchar     *path = g_build_filename (g_get_tmp_dir (), "lrg-harbour-XXXXXX.rlevel", NULL);
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(LrgLevel)   made = NULL;
	LrgHullComponent     *home;
	LrgLiquidFlow        *flow;
	LrgLiquidSample       s;
	gdouble               volume[3];
	gdouble               level_was;
	gdouble               in;
	guint                 i;
	gint                  fd = g_mkstemp (path);

	g_assert_cmpint (fd, >=, 0);
	(void) g_close (fd, NULL);
	g_assert_true (g_file_set_contents (path, level, -1, &error));
	made = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	(void) g_remove (path);
	flow = NULL;
	{
		LrgLiquidComponent *water = LRG_LIQUID_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Water"), LRG_TYPE_LIQUID_COMPONENT));

		lrg_world3d_step (world, STEP);
		(void) lrg_liquid_component_prepare (water);
		lrg_world3d_step (world, STEP);
		flow = lrg_liquid_component_get_flow (water);
	}
	g_assert_nonnull (flow);
	volume[0] = lrg_liquid_flow_get_volume (flow);
	g_assert_cmpfloat (volume[0], >, 100.0);
	for (i = 0; i < 60 * 25; i++)
		lrg_world3d_step (world, STEP);
	home = LRG_HULL_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "House"), LRG_TYPE_HULL_COMPONENT));
	g_assert_nonnull (lrg_hull_component_get_hull (home));
	volume[1] = lrg_liquid_flow_get_volume (flow);
	/* the mean of what still sways */
	level_was = 0.0;
	for (i = 0; i < 64; i++)
	{
		const gfloat there[3] = { -3.5f + (gfloat) (i % 8u), 1.0f, -3.5f + (gfloat) (i / 8u) };

		g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), there, &s));
		level_was += s.surface / 64.0;
	}
	s.surface = (gfloat) level_was;
	g_test_message ("volume %.3f, then %.3f m3; level %.3f m, floor %.3f", volume[0], volume[1], level_was, s.floor);
	physics_check ("depth", "House of 3.84 m³ sinks in a harbour of 64 m²: the level rises by", "Archimedes, volume over area", "mm", 1e3 * 3.84 / 64.0,
	               1e3 * (s.surface - volume[0] / 64.0), 4.0);
	lrg_hull_pierce (lrg_hull_component_get_hull (home), 1, NULL, 0.02);
	for (i = 0; i < 60 * 20; i++)
		lrg_world3d_step (world, STEP);
	volume[2] = lrg_liquid_flow_get_volume (flow);
	in = lrg_hull_get_cargo (lrg_hull_component_get_hull (home), NULL) / 1000.0;
	g_assert_cmpfloat (in, >, 0.3);
	physics_check ("depth", "What leaked into it is missing in the harbour", "volume is kept", "m³", in, volume[1] - volume[2], 0.03 * in + 0.005);
}

/* Lift goes with what the hull is squeezed by. */
static void
test_lift (void)
{
	Boat            boat;
	LrgHull        *hull;
	LrgShipGauges g[2];
	LrgSeaState     sea[2];
	gdouble         squeezed[2];
	gdouble         cargo[2];
	guint           i;

	open_boat (&boat, 20.0f);
	g_object_set (boat.home, "sound", FALSE, "creep", 0.0f, NULL);
	run (&boat, STEP);
	hull = lrg_hull_component_get_hull (boat.home);
	for (i = 0; i < 2; i++)
	{
		put_at (&boat, i == 0 ? 10.0f : 120.0f);
		run (&boat, 4.0 * STEP);
		put_at (&boat, i == 0 ? 10.0f : 120.0f);
		run (&boat, 2.0 * STEP);
		g_assert_true (lrg_ship_component_get_gauges (boat.vessel, &g[i]));
		squeezed[i] = lrg_hull_get_squeeze (hull);
		cargo[i] = lrg_hull_get_cargo (hull, NULL);
		lrg_sea_column_sample (lrg_hull_get_sea (hull), i == 0 ? 10.0 : 120.0, &sea[i]);
	}
	/* tanks that are open below take a little water */
	{
		const gdouble volume = G_PI * 1.05 * 1.05 * 6.0 + 4.0 / 3.0 * G_PI * pow (1.05, 3.0);
		const gdouble lift = 9.81 * (sea[1].density * (volume - squeezed[1]) - sea[0].density * (volume - squeezed[0]));

		g_test_message ("squeezed by %.2f and %.2f l; heavy by %.0f and %.0f N, mass %.1f and %.1f kg, density %.3f and %.3f, lift %.1f and %.1f", 1e3 * squeezed[0], 1e3 * squeezed[1], g[0].heavy, g[1].heavy,
		                g[0].mass, g[1].mass, sea[0].density, sea[1].density, g[0].lift, g[1].lift);
		g_assert_cmpfloat (squeezed[1], >, 8.0 * squeezed[0]);
		physics_check ("depth", "Lift the boat gains from 10 to 120 m: heavier water, less of it", "Archimedes, density and squeezed volume", "N", lift,
		               9.81 * (cargo[1] - cargo[0]) - (g[1].heavy - g[0].heavy), 2.0);
	}
	close_boat (&boat);
}

/* A string across the cabin that was taut, a rail that is pressed shorter, a thing on
 * the wall that comes off. */
static void
test_mounts (void)
{
	Boat                   boat;
	LrgHullMountComponent *string;
	LrgHullMountComponent *rail;
	LrgHullMountComponent *box;
	g_autoptr(LrgEntity3D) thing = lrg_entity3d_new_with_name ("Box");
	const gfloat           at[3] = { 0.98f, 0.0f, 1.27f };
	g_autoptr(LrgEntity3D) group = lrg_entity3d_new_with_name ("Group");
	g_autoptr(LrgEntity3D) same = lrg_entity3d_new_with_name ("Same");
	LrgHullMountComponent *inner;
	/* a quarter turn about y: x goes to -z, z to x */
	const gfloat           there[3] = { 0.48f, 0.0f, 1.0f };
	const gfloat           turned[4] = { 0.0f, (gfloat) (G_SQRT2 / 2.0), 0.0f, (gfloat) (G_SQRT2 / 2.0) };
	const gfloat           in_group[3] = { -0.27f, 0.0f, 0.5f };
	gfloat                 place[3];
	gfloat                 m[16];
	gfloat                 where[3];
	gfloat                 moved[3];
	gfloat                 back[3];
	gdouble                sag[2];
	gboolean               off;
	guint                  i;

	physics_check ("depth", "String of 2 m whose ends come 1 mm nearer hangs down", "a flat arc, sqrt (3 l d / 8)", "mm", 1e3 * sqrt (0.375 * 2.0 * 0.001),
	               1e3 * lrg_hull_string_sag (2.0, 0.001), 0.001);
	g_assert_cmpfloat (lrg_hull_string_sag (NAN, 0.001), ==, 0.0);
	g_assert_cmpfloat (lrg_hull_string_sag (2.0, -0.001), ==, 0.0);
	open_boat (&boat, 20.0f);
	g_object_set (boat.home, "sound", FALSE, "creep", 0.0f, NULL);
	/* the same place, in a group that is turned and stands elsewhere */
	inner = lrg_hull_mount_component_new (LRG_HULL_MOUNT_THING);
	g_object_set (inner, "holds", 0.0f, NULL);
	lrg_entity3d_add_component (same, LRG_COMPONENT (inner));
	g_object_unref (inner);
	lrg_entity3d_set_position (group, there);
	lrg_entity3d_set_rotation (group, turned);
	lrg_entity3d_set_position (same, in_group);
	lrg_entity3d_add_child (group, same);
	lrg_entity3d_add_child (boat.ship, group);
	string = LRG_HULL_MOUNT_COMPONENT (part_of (&boat, "String", LRG_TYPE_HULL_MOUNT_COMPONENT));
	rail = LRG_HULL_MOUNT_COMPONENT (part_of (&boat, "Rail", LRG_TYPE_HULL_MOUNT_COMPONENT));
	box = lrg_hull_mount_component_new (LRG_HULL_MOUNT_THING);
	g_object_set (box, "holds", 0.003f, NULL);
	lrg_entity3d_add_component (thing, LRG_COMPONENT (box));
	g_object_unref (box);
	lrg_entity3d_set_position (thing, at);
	lrg_entity3d_add_child (boat.ship, thing);
	for (i = 0; i < 2; i++)
	{
		put_at (&boat, i == 0 ? 5.0f : 140.0f);
		run (&boat, 0.1);
		put_at (&boat, i == 0 ? 5.0f : 140.0f);
		run (&boat, 0.1);
		sag[i] = lrg_hull_mount_component_get_sag (string, &off);
		g_assert_false (off);
	}
	g_test_message ("the string hangs by %.1f and %.1f mm, the rail is bent by %.1f mm", 1e3 * sag[0], 1e3 * sag[1],
	                1e3 * lrg_hull_mount_component_get_sag (rail, NULL));
	g_assert_cmpfloat (sag[1], >, 2.0 * sag[0]);
	g_assert_cmpfloat (sag[1], >, 0.02);
	g_assert_cmpfloat (sag[1], <, 0.08);
	/* what is far from a wall stays, what is at one goes with it */
	back[0] = back[1] = back[2] = 50.0f;
	g_assert_false (lrg_hull_component_move_point (boat.home, back, moved));
	g_assert_cmpfloat (moved[0], ==, 50.0f);
	g_assert_true (lrg_hull_component_move_point (boat.home, at, moved));
	g_assert_cmpfloat (fabsf (moved[0] - at[0]), <, 0.03f);
	/* wherever that is in the tree */
	g_assert_cmpfloat (lrg_hull_mount_component_get_sag (inner, NULL), >, 1e-3);
	lrg_entity3d_get_world_matrix (group, m);
	lrg_entity3d_get_position (same, place);
	{
		gfloat        ship[16];
		gfloat        world[3];
		guint         k;

		lrg_entity3d_get_world_matrix (boat.ship, ship);
		for (k = 0; k < 3; k++)
			world[k] = m[k] * place[0] + m[4 + k] * place[1] + m[8 + k] * place[2] + m[12 + k] - ship[12 + k];
		for (k = 0; k < 3; k++)
			g_assert_cmpfloat_with_epsilon (ship[4 * k] * world[0] + ship[4 * k + 1] * world[1] + ship[4 * k + 2] * world[2], moved[k], 1e-3f);
	}
	/* and when the shell falls in everything is off */
	lrg_hull_damage (lrg_hull_component_get_hull (boat.home), lrg_hull_find_part (lrg_hull_component_get_hull (boat.home), "Skin aft"), 1.0);
	run (&boat, 1.0);
	(void) lrg_hull_mount_component_get_sag (rail, &off);
	g_assert_true (off);
	(void) lrg_hull_mount_component_get_sag (box, &off);
	g_assert_true (off);
	lrg_entity3d_get_position (thing, where);
	g_assert_true (isfinite (where[0]) && isfinite (where[1]) && fabsf (where[1]) < 2.0f);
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
	g_test_add_func ("/depth-level/saved-breaking", test_saved_breaking);
	g_test_add_func ("/depth-level/saved-dome", test_saved_dome);
	g_test_add_func ("/depth-level/many-frames", test_many_frames);
	g_test_add_func ("/depth-level/books-stay", test_books_stay);
	g_test_add_func ("/depth-level/refused", test_refused);
	g_test_add_func ("/depth-level/seen", test_seen);
	g_test_add_func ("/depth-level/harbour", test_harbour);
	g_test_add_func ("/depth-level/lift", test_lift);
	g_test_add_func ("/depth-level/mounts", test_mounts);
	return g_test_run ();
}
