/* test-trucks.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The trucks, trailers and cargo that come with the engine, in levels at 60 steps a
 * second: how they stand, go, climb, hold, turn and stop, empty and loaded, and who
 * sits in them.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

typedef struct
{
	LrgWorld3D               *world;
	LrgEntity3D              *entity;
	LrgMotorVehicleComponent *is;
} Trip;

/* A prefab without what is only to be seen: making its meshes takes minutes. */
static gchar *
make_bare (const gchar *folder,
           const gchar *name)
{
	g_autofree gchar *file = g_strconcat (name, ".rprefab", NULL);
	g_autofree gchar *path = g_build_filename (folder, g_str_has_prefix (name, "t") ? name : "cargo", file, NULL);
	g_autofree gchar *text = NULL;
	g_autoptr(GString) out = g_string_new (NULL);
	g_auto(GStrv)     lines = NULL;
	gchar            *bare;
	guint             i;
	gint              fd = g_file_open_tmp ("lrg-truck-XXXXXX.rprefab", &bare, NULL);

	g_assert_cmpint (fd, >=, 0);
	g_close (fd, NULL);
	g_assert_true (g_file_get_contents (path, &text, NULL, NULL));
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
		if (strstr (lines[i], " visual: ") == NULL)
			g_string_append_printf (out, "%s\n", lines[i]);
	g_assert_true (g_file_set_contents (bare, out->str, -1, NULL));
	return bare;
}

#define LOAD_GUID    "7c000000-0000-4000-8000-000000000002"
#define TRAILER_GUID "7c000000-0000-4000-8000-000000000001"

/*
 * Puts @name on ground that rises by @slope radians toward +X, with a block of @load kg
 * whose middle is @at m ahead of the origin and @high m above the ground.
 */
static void
start (Trip        *trip,
       const gchar *name,
       gfloat       slope,
       gdouble      load,
       gdouble      at,
       gdouble      high,
       const gchar *props,
       const gchar *more)
{
	g_autofree gchar             *folder = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", NULL);
	g_autofree gchar             *bare = make_bare (folder, name);
	g_autoptr(GString)            text = g_string_new ("type: level\nname: strip\nnodes:\n");
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = NULL;
	const gdouble                 c = cos (slope), s = sin (slope);

	g_setenv ("LRG_VEHICLE_PATH", folder, TRUE);
	g_string_append_printf (text, "  - name: Ground\n    transform: {location: [%.5f, %.5f, 0], rotation: [0, 0, %.6f]}\n"
	                              "    physics: {body: static, shapes: [{kind: box, half_extents: [4500, 0.5, 200]}]}\n", s * 0.5, -c * 0.5, (gdouble) slope);
	g_string_append_printf (text, "  - name: Truck\n    transform: {rotation: [0, 0, %.6f]}\n    prefab: {source: %s, storage: reference%s\n", (gdouble) slope, bare,
	                        more != NULL && strstr (more, TRAILER_GUID) != NULL ?
	                        ", overrides: [components/+coupling3d]}\n    components:\n      - {type: coupling3d, props: {target-guid: " TRAILER_GUID "}}" : "}");
	if (load > 0.0)
		g_string_append_printf (text, "  - name: Load\n    guid: " LOAD_GUID "\n    transform: {location: [%.5f, %.5f, 0], rotation: [0, 0, %.6f]}\n"
		                              "    physics: {body: dynamic, mass: %.1f, friction: 0.9, linear_damping: 0, shapes: [{kind: box, half_extents: [1.55, 0.5, 1.12]}]}\n",
		                        at * c - high * s, at * s + high * c, (gdouble) slope, load);
	if (more != NULL)
		g_string_append (text, more);
	level = lrg_level_serializer_load_from_data (serializer, text->str, -1, &error);
	g_assert_no_error (error);
	trip->world = lrg_world3d_new ();
	(void) g_unlink (bare);
	lrg_world3d_ensure_physics (trip->world);
	g_assert_true (lrg_level_instantiate_3d (level, trip->world, NULL, &error));
	g_assert_no_error (error);
	trip->entity = lrg_world3d_find_by_name (trip->world, "Truck");
	trip->is = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (trip->entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	g_assert_nonnull (trip->is);
	if (props != NULL)
		g_object_set (trip->is, "systems", g_str_equal (props, "full") ? LRG_VEHICLE_PRESET_FULL : LRG_VEHICLE_PRESET_STANDARD, NULL);
}

/* The load is a thing by itself: the truck is to count it within its small steps. */
static void
feel_load (Trip *trip)
{
	lrg_world3d_step (trip->world, STEP);
	lrg_motor_vehicle_set_feels_others (lrg_motor_vehicle_component_get_vehicle (trip->is), TRUE);
}

static void
finish (Trip *trip)
{
	g_object_unref (trip->world);
	g_unsetenv ("LRG_VEHICLE_PATH");
}

static void
play (Trip  *trip,
      guint  steps)
{
	while (steps-- > 0)
		lrg_world3d_step (trip->world, STEP);
}

static gdouble
get_number (Trip        *trip,
            const gchar *name)
{
	gfloat out;

	g_object_get (trip->is, name, &out, NULL);
	return (gdouble) out;
}

/* How far a truck leans to a side and its nose is up, rad. */
static void
get_lean (Trip    *trip,
          gdouble *roll,
          gdouble *pitch)
{
	gfloat m[16];

	lrg_entity3d_get_world_matrix (trip->entity, m);
	*pitch = asin (CLAMP ((gdouble) m[1], -1.0, 1.0));
	*roll = asin (CLAMP ((gdouble) m[9], -1.0, 1.0));
}

static LrgMotorVehicle *
get_vehicle (Trip *trip)
{
	LrgMotorVehicle *vehicle = lrg_motor_vehicle_component_get_vehicle (trip->is);

	g_assert_nonnull (vehicle);
	return vehicle;
}

/* As a driver does on the road, where locked axles fight each other. */
static void
unlock (Trip *trip)
{
	LrgMotorVehicle *vehicle = get_vehicle (trip);
	guint            k;

	for (k = 0; k < 3; k++)
		(void) lrg_motor_vehicle_set_locked (vehicle, k, FALSE);
	(void) lrg_motor_vehicle_set_locked (vehicle, LRG_MOTOR_VEHICLE_CENTRE, FALSE);
}

/* Steers back to the middle of the road: the torque of the engine pulls a truck aside. */
static void
keep_lane (Trip *trip)
{
	gfloat at[3], m[16];

	lrg_entity3d_get_world_position (trip->entity, at);
	lrg_entity3d_get_world_matrix (trip->entity, m);
	g_object_set (trip->is, "steer", CLAMP (-0.012f * at[2] - 0.6f * m[2], -0.2f, 0.2f), NULL);
}

typedef struct
{
	const gchar *name;
	gdouble      load;       /* kg on it */
	gdouble      at, high;   /* where its middle is */
} Run;

static const Run runs[] = {
	{ "truck6x6", 0.0, 0.0, 0.0 },
	{ "truck6x6", 10000.0, -2.25, 2.07 },
	{ "truck6x4", 0.0, 0.0, 0.0 }
};

/* Each wheel stands where the model has it: empty, on its springs. */
static void
test_stands (void)
{
	static const gchar *const names[] = { "truck6x6", "truck6x4" };
	static const gchar *const rows[] = { "front", "2", "rear" };
	guint                     i, k;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		Trip         trip;
		LrgEntity3D *hubs[6];
		gfloat       model[6][3], at[3];
		gdouble      roll, pitch;

		start (&trip, names[i], 0.0f, 0.0, 0.0, 0.0, NULL, NULL);
		for (k = 0; k < 6; k++)
		{
			g_autofree gchar *name = g_strdup_printf ("hub-%s-%s", rows[k / 2], k % 2 == 0 ? "left" : "right");

			hubs[k] = lrg_world3d_find_by_name (trip.world, name);
			g_assert_nonnull (hubs[k]);
			lrg_entity3d_get_position (hubs[k], model[k]);
		}
		/* an idling truck in gear creeps */
		g_object_set (trip.is, "brake", 1.0f, NULL);
		play (&trip, 240);
		for (k = 0; k < 6; k++)
		{
			lrg_entity3d_get_position (hubs[k], at);
			g_test_message ("%s, wheel %u: %.3f %.3f %.3f, in the model %.3f %.3f %.3f", names[i], k, (gdouble) at[0], (gdouble) at[1], (gdouble) at[2],
			                (gdouble) model[k][0], (gdouble) model[k][1], (gdouble) model[k][2]);
			g_assert_cmpfloat_with_epsilon (at[0], model[k][0], 0.02f);
			g_assert_cmpfloat_with_epsilon (at[1], model[k][1], 0.025f);
			g_assert_cmpfloat_with_epsilon (at[2], model[k][2], 0.02f);
		}
		get_lean (&trip, &roll, &pitch);
		g_assert_cmpfloat (fabs (roll), <, 0.004);
		g_assert_cmpfloat (fabs (pitch), <, 0.008);
		g_assert_cmpfloat (fabs (get_number (&trip, "speed")), <, 0.05);
		finish (&trip);
	}
}

/* To 60 km/h, on to its top speed, and to a stop. */
static void
test_speed (void)
{
	/* seconds to 60 km/h; km/h; metres from 60 km/h.  By weight and power: P / m of a
	 * truck of 20 t with 240 kW is 12 W/kg, which takes 12 s at the least and half of it again for its gears */
	static const struct { gdouble soonest, latest, slow, fast, stop; } want[] = {
		{ 8.0, 16.0, 84.0, 98.0, 30.0 }, { 15.0, 30.0, 82.0, 98.0, 32.0 }, { 7.0, 16.0, 88.0, 104.0, 28.0 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (runs); i++)
	{
		Trip    trip;
		guint   steps;
		gdouble took, top, roll, pitch, worst = 0.0;
		gfloat  from[3], to[3];

		start (&trip, runs[i].name, 0.0f, runs[i].load, runs[i].at, runs[i].high, NULL, NULL);
		feel_load (&trip);
		play (&trip, 180);
		unlock (&trip);
		g_object_set (trip.is, "throttle", 1.0f, NULL);
		for (steps = 0; steps < 60 * 90 && get_number (&trip, "speed") < 60.0 / 3.6; steps++)
		{
			keep_lane (&trip);
			play (&trip, 1);
			get_lean (&trip, &roll, &pitch);
			worst = MAX (worst, fabs (roll));
		}
		took = steps / 60.0;
		for (steps = 0; steps < 60 * 80; steps++)
		{
			keep_lane (&trip);
			play (&trip, 1);
		}
		top = get_number (&trip, "speed") * 3.6;
		lrg_entity3d_get_world_position (trip.entity, to);
		g_test_message ("%s with %.0f kg: %.1f s to 60 km/h, %.0f km/h, leans %.4f rad, %.2f m aside", runs[i].name, runs[i].load, took, top, worst, (gdouble) to[2]);
		/* lets it roll down to 60 km/h */
		g_object_set (trip.is, "throttle", 0.0f, NULL);
		for (steps = 0; steps < 60 * 120 && get_number (&trip, "speed") > 60.0 / 3.6; steps++)
		{
			keep_lane (&trip);
			play (&trip, 1);
		}
		lrg_entity3d_get_world_position (trip.entity, from);
		g_object_set (trip.is, "brake", 1.0f, NULL);
		for (steps = 0; steps < 60 * 12 && get_number (&trip, "speed") > 0.1; steps++)
			play (&trip, 1);
		lrg_entity3d_get_world_position (trip.entity, to);
		g_test_message ("  stops in %.1f m", (gdouble) (to[0] - from[0]));
		g_assert_cmpfloat (took, >, want[i].soonest);
		g_assert_cmpfloat (took, <, want[i].latest);
		g_assert_cmpfloat (top, >, want[i].slow);
		g_assert_cmpfloat (top, <, want[i].fast);
		g_assert_cmpfloat (worst, <, 0.03);
		g_assert_cmpfloat ((gdouble) (to[0] - from[0]), <, want[i].stop);
		g_assert_cmpfloat ((gdouble) (to[0] - from[0]), >, 15.0);
		finish (&trip);
	}
}

/*
 * 60 % in low range without a load, 30 % with one; the hand brake holds it there. It keeps second
 * gear, as a driver would: a box that picks its gears tries the next one and falls back, and how
 * far it gets depends on when. It has to rise as fast as the engine turns at its best, 1900 rpm.
 */
static void
test_climbs (void)
{
	static const struct { gdouble slope, load; } hills[] = { { 0.60, 0.0 }, { 0.30, 10000.0 } };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (hills); i++)
	{
		Trip    trip;
		gfloat  from[3], to[3];
		gdouble far, slid, best;

		start (&trip, "truck6x6", (gfloat) atan (hills[i].slope), hills[i].load, -2.25, 2.07, NULL, NULL);
		feel_load (&trip);
		g_object_set (trip.is, "hand-brake", 1.0f, "brake", 1.0f, "mode", LRG_GEARBOX_MODE_NEUTRAL, NULL);
		play (&trip, 120);
		(void) lrg_motor_vehicle_set_low (get_vehicle (&trip), TRUE);
		g_object_set (trip.is, "brake", 0.0f, NULL);
		play (&trip, 60);
		lrg_entity3d_get_world_position (trip.entity, from);
		play (&trip, 600);
		lrg_entity3d_get_world_position (trip.entity, to);
		slid = hypot ((gdouble) (to[0] - from[0]), (gdouble) (to[1] - from[1]));
		g_object_set (trip.is, "throttle", 1.0f, "mode", LRG_GEARBOX_MODE_MANUAL, NULL);
		g_assert_true (lrg_gearbox_select_gear (lrg_motor_vehicle_get_gearbox (get_vehicle (&trip)), 2));
		play (&trip, 30);
		g_object_set (trip.is, "hand-brake", 0.0f, NULL);
		play (&trip, 900);
		lrg_entity3d_get_world_position (trip.entity, from);
		far = (gdouble) (from[1] - to[1]);
		g_test_message ("%.0f %% with %.0f kg: slid %.3f m in 10 s by the hand brake, then rose %.1f m in 15 s, %.1f km/h", hills[i].slope * 100.0, hills[i].load, slid, far, get_number (&trip, "speed") * 3.6);
		g_assert_cmpfloat (slid, <, 0.05);
		/* its ratios and the radius of its wheels, from its file */
		best = 1900.0 * G_PI / 30.0 / (6.4 * 2.0 * 5.8) * 0.61 * 15.0 * sin (atan (hills[i].slope));
		g_assert_cmpfloat (far, >, 0.85 * best);
		g_assert_cmpfloat (far, <, 1.3 * best);
		finish (&trip);
	}
}

/* The circle that its outer front wheel drives at a walk, with the locks let go. */
static void
test_turns (void)
{
	/* m: 7.5 m trucks of this kind need 18 to 22 m, tractors 14 to 18 m */
	static const struct { const gchar *name; gdouble least, most; } want[] = { { "truck6x6", 16.0, 20.0 }, { "truck6x4", 13.0, 17.0 } };
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (want); i++)
	{
		Trip             trip;
		LrgEntity3D     *outer;
		gdouble          least = G_MAXDOUBLE, most = -G_MAXDOUBLE, wide;

		start (&trip, want[i].name, 0.0f, 0.0, 0.0, 0.0, NULL, NULL);
		play (&trip, 120);
		unlock (&trip);
		outer = lrg_world3d_find_by_name (trip.world, "hub-front-left");
		g_object_set (trip.is, "steer", 1.0f, NULL);
		for (k = 0; k < 60 * 60; k++)
		{
			gfloat at[3];

			g_object_set (trip.is, "throttle", get_number (&trip, "speed") < 2.2 ? 0.35f : 0.0f, NULL);
			play (&trip, 1);
			lrg_entity3d_get_world_position (outer, at);
			if (k > 60 * 12)
			{
				least = MIN (least, (gdouble) at[2]);
				most = MAX (most, (gdouble) at[2]);
			}
		}
		wide = most - least;
		g_test_message ("%s turns in %.1f m", want[i].name, wide);
		g_assert_cmpfloat (wide, >, want[i].least);
		g_assert_cmpfloat (wide, <, want[i].most);
		finish (&trip);
	}
}

/* From side to side at 50 km/h, empty and loaded: it stays on its wheels and the load on it. */
static void
test_weaves (void)
{
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (runs); i++)
	{
		Trip    trip;
		gdouble roll, pitch, worst = 0.0;

		start (&trip, runs[i].name, 0.0f, runs[i].load, runs[i].at, runs[i].high, NULL, NULL);
		feel_load (&trip);
		play (&trip, 180);
		unlock (&trip);
		for (k = 0; k < 60 * 60 && get_number (&trip, "speed") < 50.0 / 3.6; k++)
		{
			g_object_set (trip.is, "throttle", 1.0f, NULL);
			play (&trip, 1);
		}
		for (k = 0; k < 60 * 12; k++)
		{
			g_object_set (trip.is, "throttle", get_number (&trip, "speed") < 50.0 / 3.6 ? 0.8f : 0.1f, "steer", 0.09f * sinf ((gfloat) k * STEP * 1.6f), NULL);
			play (&trip, 1);
			get_lean (&trip, &roll, &pitch);
			worst = MAX (worst, fabs (roll));
		}
		/* and quiet again */
		g_object_set (trip.is, "throttle", 0.0f, "steer", 0.0f, "brake", 0.5f, "mode", LRG_GEARBOX_MODE_NEUTRAL, NULL);
		play (&trip, 60 * 12);
		get_lean (&trip, &roll, &pitch);
		g_test_message ("%s with %.0f kg leans %.3f rad, %.4f at rest", runs[i].name, runs[i].load, worst, roll);
		g_assert_cmpfloat (worst, >, 0.005);
		g_assert_cmpfloat (worst, <, 0.11);
		g_assert_cmpfloat (fabs (roll), <, 0.02);
		g_assert_cmpfloat (fabs (get_number (&trip, "speed")), <, 0.02);
		if (runs[i].load > 0.0)
		{
			gfloat truck[3], block[3];

			lrg_entity3d_get_world_position (trip.entity, truck);
			lrg_entity3d_get_world_position (lrg_world3d_find_by_name (trip.world, "Load"), block);
			g_assert_cmpfloat_with_epsilon (hypotf (block[0] - truck[0], block[2] - truck[2]), 2.25f, 0.45f);
			g_assert_cmpfloat (block[1] - truck[1], >, 1.8f);
		}
		finish (&trip);
	}
}

/* With all systems on: air in the brakes and tires, current, and it still drives. */
static void
test_systems (void)
{
	static const gchar *const names[] = { "truck6x6", "truck6x4", "trailer-semi", "trailer-drawbar" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		Trip           trip;
		LrgCarReading  now;
		LrgBrakes     *brakes;
		LrgBrakesSpec  brake_spec;
		LrgTireAirSpec air_spec;
		const gboolean truck = i < 2;

		start (&trip, names[i], 0.0f, 0.0, 0.0, 0.0, "full", NULL);
		g_object_set (trip.is, "lights", LRG_CAR_LIGHTS_LOW, NULL);
		play (&trip, 600);
		brakes = LRG_BRAKES (lrg_motor_vehicle_component_get_system (trip.is, LRG_VEHICLE_SYSTEM_BRAKE_FLUID));
		g_assert_nonnull (brakes);
		lrg_brakes_get_spec (brakes, &brake_spec);
		g_assert_cmpint (brake_spec.kind, ==, LRG_BRAKES_KIND_AIR);
		lrg_tire_air_get_spec (LRG_TIRE_AIR (lrg_motor_vehicle_component_get_system (trip.is, LRG_VEHICLE_SYSTEM_TIRE_AIR)), &air_spec);
		g_assert_true (air_spec.central == (i == 0));
		lrg_motor_vehicle_component_read_car (trip.is, &now);
		g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_LOW], >, 0.5);
		if (truck)
		{
			g_object_set (trip.is, "throttle", 1.0f, NULL);
			play (&trip, 600);
			g_assert_cmpfloat (get_number (&trip, "speed"), >, 7.0);
			g_object_set (trip.is, "throttle", 0.0f, "brake", 1.0f, NULL);
			play (&trip, 420);
			g_assert_cmpfloat (fabs (get_number (&trip, "speed")), <, 0.1);
		}
		finish (&trip);
	}
}

/* A trailer that nothing pulls: it says so, and lies still on its wheels and its front. */
static void
test_trailers (void)
{
	static const struct { const gchar *name; gfloat at[3]; gdouble mass; } want[] = {
		{ "trailer-semi", { 7.7f, 1.25f, 0.0f }, 7000.0 }, { "trailer-drawbar", { 4.4f, 0.9f, 0.0f }, 2500.0 }
	};
	static const gchar *const points[] = { "kingpin-point", "drawbar-point" };
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (want); i++)
	{
		Trip                trip;
		LrgMotorVehicleSpec spec;
		LrgMotorVehicleDef *def;
		LrgEntity3D        *point;
		gfloat              at[3], a[3], b[3];

		start (&trip, want[i].name, 0.0f, 0.0, 0.0, 0.0, NULL, NULL);
		point = lrg_world3d_find_by_name (trip.world, points[i]);
		g_assert_nonnull (point);
		lrg_entity3d_get_world_position (point, a);
		play (&trip, 1);
		def = lrg_motor_vehicle_component_get_def (trip.is);
		g_assert_true (lrg_motor_vehicle_def_get_towed (def, at, NULL));
		g_assert_cmpfloat (lrg_motor_vehicle_def_get_mass (def, NULL, NULL), ==, want[i].mass);
		for (k = 0; k < 3; k++)
		{
			g_assert_cmpfloat_with_epsilon (at[k], want[i].at[k], 1e-5f);
			/* the file and the model mean the same place */
			g_assert_cmpfloat_with_epsilon (a[k], want[i].at[k], 0.002f);
		}
		lrg_motor_vehicle_get_spec (get_vehicle (&trip), &spec);
		g_assert_cmpint (spec.power, ==, LRG_MOTOR_POWER_NONE);
		g_assert_false (lrg_motor_vehicle_start (get_vehicle (&trip)));
		g_object_set (trip.is, "throttle", 1.0f, "hand-brake", 1.0f, NULL);
		play (&trip, 480);
		lrg_entity3d_get_world_position (trip.entity, a);
		play (&trip, 240);
		lrg_entity3d_get_world_position (trip.entity, b);
		g_test_message ("%s: moves %.4f m in 4 s", want[i].name, (gdouble) hypotf (b[0] - a[0], b[1] - a[1]));
		g_assert_cmpfloat (hypotf (hypotf (b[0] - a[0], b[1] - a[1]), b[2] - a[2]), <, 0.01f);
		g_assert_cmpfloat (get_number (&trip, "rpm"), ==, 0.0);
		finish (&trip);
	}
}

/* Puts the trailer behind the truck as its files say, on ground that rises, and hangs it on. */
static LrgComponent *
start_rig (Trip        *trip,
           const gchar *truck,
           const gchar *trailer,
           gdouble      behind,
           gdouble      slope,
           gdouble      load)
{
	g_autofree gchar  *folder = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", NULL);
	g_autofree gchar  *bare = make_bare (folder, trailer);
	g_autofree gchar  *more = g_strdup_printf ("  - name: Trailer\n    guid: %s\n    transform: {location: [%.5f, %.5f, 0], rotation: [0, 0, %.6f]}\n    prefab: {source: %s, storage: reference}\n",
	                                           TRAILER_GUID, -behind * cos (slope), -behind * sin (slope), slope, bare);
	guint              i;
	LrgComponent      *coupling;

	/* the load lies over the middle of the trailer, 1.44 m high, and 2 m ahead of its axles */
	start (trip, truck, (gfloat) slope, load, 2.0 - behind, 1.95, NULL, more);
	(void) g_unlink (bare);
	coupling = lrg_entity3d_get_component (trip->entity, LRG_TYPE_COUPLING_COMPONENT);
	g_assert_nonnull (coupling);
	/* four chains across each other: what is only laid on it slides into the headboard at a full brake */
	for (i = 0; load > 0.0 && i < 4; i++)
	{
		const gfloat              along = (i & 1) != 0 ? 1.0f : -1.0f, side = (i & 2) != 0 ? 1.0f : -1.0f;
		g_autoptr(LrgComponent) chain = g_object_new (LRG_TYPE_TOW_LINE_COMPONENT, "kind", LRG_TOW_LINE_KIND_CHAIN, "target-guid", LOAD_GUID, "tighten", 10000.0f, "strength", 200000.0f,
		                                              "from-x", 2.0f + along * 3.5f, "from-y", 1.44f, "from-z", side * 1.2f,
		                                              "to-x", along * 1.5f, "to-y", 0.3f, "to-z", side * 1.12f, NULL);

		lrg_entity3d_add_component (lrg_world3d_find_by_name (trip->world, "Trailer"), chain);
	}
	return coupling;
}

/* From the shipped files: hung on, up to 80 km/h, a full brake, and a stop on a hill of 10 %. */
static void
test_rigs (void)
{
	static const struct { const gchar *truck, *trailer; gdouble behind, load, reach; } rigs[] = {
		{ "truck6x4", "trailer-semi", 9.72, 0.0, 0.25 }, { "truck6x4", "trailer-semi", 9.72, 15000.0, 0.25 }, { "truck6x6", "trailer-drawbar", 8.515, 0.0, 0.12 }
	};
	static const gchar *const on[] = { "fifth-wheel-point", "fifth-wheel-point", "hitch-point" };
	static const gchar *const hangs[] = { "kingpin-point", "kingpin-point", "drawbar-point" };
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (rigs); i++)
	{
		const gdouble slope = atan (0.10);
		Trip          trip;
		LrgComponent *coupling;
		LrgEntity3D  *trailer;
		gfloat        a[3], b[3], angle, now;
		gdouble       worst = 0.0, bent, took, stop, moved;
		gboolean      holds;
		guint         steps;

		/* each on its own wheels: near enough to be hung on */
		start (&trip, rigs[i].truck, 0.0f, 0.0, 0.0, 0.0, NULL, NULL);
		g_object_set (trip.is, "hand-brake", 1.0f, "mode", LRG_GEARBOX_MODE_NEUTRAL, NULL);
		play (&trip, 480);
		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (trip.world, on[i]), a);
		finish (&trip);
		start (&trip, rigs[i].trailer, 0.0f, 0.0, 0.0, 0.0, NULL, NULL);
		g_object_set (trip.is, "hand-brake", 1.0f, NULL);
		play (&trip, 480);
		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (trip.world, hangs[i]), b);
		finish (&trip);
		g_test_message ("%s stands %.3f m high, %s %.3f", on[i], (gdouble) a[1], hangs[i], (gdouble) b[1]);
		g_assert_cmpfloat_with_epsilon (a[1], b[1], (gfloat) rigs[i].reach);

		coupling = start_rig (&trip, rigs[i].truck, rigs[i].trailer, rigs[i].behind, 0.0, rigs[i].load);
		trailer = lrg_world3d_find_by_name (trip.world, "Trailer");
		play (&trip, 180);
		g_object_get (coupling, "holds", &holds, NULL);
		g_assert_true (holds);
		unlock (&trip);
		g_object_set (trip.is, "throttle", 1.0f, "mode", LRG_GEARBOX_MODE_DRIVE, NULL);
		for (steps = 0; steps < 60 * 150 && get_number (&trip, "speed") < 80.0 / 3.6; steps++)
		{
			keep_lane (&trip);
			play (&trip, 1);
		}
		took = steps / 60.0;
		g_assert_cmpfloat (get_number (&trip, "speed"), >=, 80.0 / 3.6);
		/* out of a swerve, so that the trailer hangs aside when it begins to push */
		g_object_set (trip.is, "steer", 0.10f, NULL);
		play (&trip, 40);
		g_object_get (coupling, "angle", &angle, NULL);
		bent = (gdouble) ABS (angle);
		lrg_entity3d_get_world_position (trip.entity, a);
		g_object_set (trip.is, "throttle", 0.0f, "brake", 1.0f, NULL);
		for (steps = 0; steps < 60 * 20 && get_number (&trip, "speed") > 0.1; steps++)
		{
			keep_lane (&trip);
			play (&trip, 1);
			g_object_get (coupling, "angle", &angle, NULL);
			worst = MAX (worst, (gdouble) ABS (angle));
		}
		lrg_entity3d_get_world_position (trip.entity, b);
		stop = (gdouble) (b[0] - a[0]);
		g_object_get (coupling, "holds", &holds, NULL);
		g_test_message ("%s and %s with %.0f kg: %.1f s to 80 km/h, stops in %.1f m, bends %.2f degrees at first and %.2f at the most, %.2f at the end, %.2f m aside",
		                rigs[i].truck, rigs[i].trailer, rigs[i].load, took, stop, bent, worst, (gdouble) ABS (angle), (gdouble) (b[2] - a[2]));
		g_assert_true (holds);
		g_assert_cmpfloat (bent, >, 0.2);
		g_assert_cmpfloat (worst, <, 8.0);
		g_assert_cmpfloat (ABS (b[2] - a[2]), <, 3.0f);
		g_assert_cmpfloat (stop, <, 60.0);
		g_assert_cmpfloat (stop, >, 25.0);
		finish (&trip);

		/* on the hill: the hand brakes of both hold them, and they drive off again */
		coupling = start_rig (&trip, rigs[i].truck, rigs[i].trailer, rigs[i].behind, slope, rigs[i].load);
		trailer = lrg_world3d_find_by_name (trip.world, "Trailer");
		g_object_set (trip.is, "hand-brake", 1.0f, "mode", LRG_GEARBOX_MODE_NEUTRAL, NULL);
		play (&trip, 240);
		moved = 0.0;
		for (k = 0; k < 2; k++)
		{
			LrgEntity3D *part = k == 0 ? trip.entity : trailer;

			lrg_entity3d_get_world_position (part, a);
			play (&trip, 600);
			lrg_entity3d_get_world_position (part, b);
			moved = MAX (moved, hypot (hypot ((gdouble) (b[0] - a[0]), (gdouble) (b[1] - a[1])), (gdouble) (b[2] - a[2])));
		}
		g_object_get (coupling, "holds", &holds, NULL);
		g_assert_true (holds);
		g_object_set (trip.is, "throttle", 1.0f, "mode", LRG_GEARBOX_MODE_DRIVE, NULL);
		lrg_entity3d_get_world_position (trip.entity, b);
		play (&trip, 30);
		g_object_set (trip.is, "hand-brake", 0.0f, NULL);
		play (&trip, 600);
		now = (gfloat) get_number (&trip, "speed");
		lrg_entity3d_get_world_position (trip.entity, a);
		g_test_message ("  on 10 %%: moves %.4f m in 10 s, then is %.1f m on after 10 s, %.1f km/h", moved, (gdouble) (a[0] - b[0]), (gdouble) now * 3.6);
		g_assert_cmpfloat (moved, <, 0.02);
		g_assert_cmpfloat (now, >, 1.0f);
		finish (&trip);
	}
}

/* The coupling points of the trucks, which the pages name. */
static void
test_points (void)
{
	static const struct { const gchar *truck, *name; gfloat at[3]; } want[] = {
		{ "truck6x6", "hitch-point", { -4.115f, 0.9f, 0.0f } }, { "truck6x6", "winch-fairlead", { 3.6f, 0.915f, 0.0f } },
		{ "truck6x4", "fifth-wheel-point", { -2.02f, 1.25f, 0.0f } }
	};
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (want); i++)
	{
		Trip         trip;
		LrgEntity3D *point;
		gfloat       at[3];

		start (&trip, want[i].truck, 0.0f, 0.0, 0.0, 0.0, NULL, NULL);
		point = lrg_world3d_find_by_name (trip.world, want[i].name);
		g_assert_nonnull (point);
		lrg_entity3d_get_world_position (point, at);
		for (k = 0; k < 3; k++)
			g_assert_cmpfloat_with_epsilon (at[k], want[i].at[k], 0.002f);
		finish (&trip);
	}
}

/* How far a joint is from the middle line of a steering wheel's rim. */
static gfloat
from_rim (LrgPersonComponent *person,
          const gchar        *joint,
          LrgEntity3D        *wheel,
          gfloat              radius)
{
	gfloat m[16], at[3], in[3] = { 0.0f, 0.0f, 0.0f };
	guint  i, k;

	g_assert_true (lrg_person_component_get_bone_position (person, joint, at));
	lrg_entity3d_get_world_matrix (wheel, m);
	for (i = 0; i < 3; i++)
		for (k = 0; k < 3; k++)
			in[i] += (at[k] - m[12 + k]) * m[i * 4 + k];
	return hypotf (hypotf (in[0], in[2]) - radius, in[1]);
}

/* Whoever drives holds the wheel at every lock, and the right foot reaches both pedals. */
static void
test_driver (void)
{
	static const gchar *const names[] = { "truck6x6", "truck6x4" };
	static const gchar *const joints[] = { "index1", "index3", "middle1", "middle3", "ring1", "ring3", "pinky1", "pinky3", "thumb3" };
	static const gfloat       steer[] = { 0.0f, 1.0f, -1.0f };
	g_autofree gchar         *who = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "life", "people", "bruno.person.yaml", NULL);
	g_autofree gchar         *more = g_strdup_printf ("  - name: Who\n    components:\n"
	                                                  "      - {type: person3d, props: {person-path: %s, drives: Truck, seat-time: 0.01, wheel-radius: 0.22}}\n", who);
	gboolean                  all = TRUE;
	gfloat                    worst;
	guint                     i, j, k, side;

	if (g_getenv ("LRG_TEST_MEMCHECK") != NULL)
	{
		/* dressing somebody takes an hour there, and test-person does it */
		g_test_skip ("slow under valgrind");
		return;
	}

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		Trip                trip;
		LrgEntity3D        *wheel;
		LrgPersonComponent *person;

		start (&trip, names[i], 0.0f, 0.0, 0.0, 0.0, NULL, more);
		wheel = lrg_world3d_find_by_name (trip.world, "steering-wheel");
		person = (LrgPersonComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (trip.world, "Who"), LRG_TYPE_PERSON_COMPONENT);
		g_assert_nonnull (wheel);
		for (j = 0; j < G_N_ELEMENTS (steer); j++)
		{
			g_object_set (trip.is, "steer", steer[j], NULL);
			play (&trip, 240);
			g_assert_true (lrg_person_component_is_seated (person));
			worst = 0.0f;
			for (side = 0; side < 2; side++)
				for (k = 0; k < G_N_ELEMENTS (joints); k++)
				{
					g_autofree gchar *joint = g_strdup_printf ("%s.%c", joints[k], side == 0 ? 'L' : 'R');
					const gfloat      far = from_rim (person, joint, wheel, 0.22f);

					worst = MAX (worst, far);
					if (far > 0.035f)
					{
						g_test_message ("%s, steering %.0f: %s is %.0f mm from the rim's middle", names[i], (gdouble) steer[j], joint, (gdouble) far * 1000.0);
						all = FALSE;
					}
				}
			g_test_message ("%s, steering %.0f: %.0f mm at the most", names[i], (gdouble) steer[j], (gdouble) worst * 1000.0);
		}
		finish (&trip);
	}
	g_assert_true (all);
}

/* Each piece of cargo lies still where it is put, with the weight its page says. */
static void
test_cargo (void)
{
	static const struct { const gchar *name; gfloat half; gfloat mass; } things[] = {
		{ "log-long", 0.20f, 520.0f }, { "log-short", 0.16f, 160.0f }, { "crate-large", 0.50f, 450.0f }, { "crate-small", 0.30f, 90.0f },
		{ "concrete-block", 0.40f, 2300.0f }, { "pallet", 0.072f, 22.0f }
	};
	g_autofree gchar *folder = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", NULL);
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (things); i++)
	{
		g_autofree gchar             *bare = make_bare (folder, things[i].name);
		g_autofree gchar             *text = g_strdup_printf ("type: level\nname: yard\nnodes:\n"
		                                                      "  - name: Ground\n    transform: {location: [0, -0.5, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [50, 0.5, 50]}]}\n"
		                                                      "  - name: Thing\n    transform: {location: [0, %.4f, 0]}\n    prefab: {source: %s, storage: reference}\n", (gdouble) things[i].half + 0.01, bare);
		g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		LrgEntity3D                  *thing;
		LrgRigidBodyComponent        *body;
		gfloat                        at[3];

		g_assert_no_error (error);
		(void) g_unlink (bare);
		/* what one sees is as high as what one touches */
		{
			g_autofree gchar     *file = g_strconcat (things[i].name, ".shape.yaml", NULL);
			g_autofree gchar     *path = g_build_filename (folder, "cargo", file, NULL);
			g_autoptr(LrgSdfShape) shape = lrg_sdf_shape_new_from_file (path, &error);
			g_autoptr(LrgMeshData) mesh = NULL;
			const gfloat          *points;
			gfloat                 low = 0.0f, high = 0.0f;
			gsize                  n = 0, m;

			g_assert_no_error (error);
			mesh = lrg_sdf_shape_to_mesh (shape, 40, &error);
			g_assert_no_error (error);
			points = lrg_mesh_data_get_positions (mesh, &n);
			for (m = 0; m < lrg_mesh_data_get_n_vertices (mesh); m++)
			{
				low = MIN (low, points[3 * m + 1]);
				high = MAX (high, points[3 * m + 1]);
			}
			/* the coarse mesh cuts corners, and a trunk has knots */
			g_assert_cmpfloat_with_epsilon (low, -things[i].half, 0.05f);
			g_assert_cmpfloat_with_epsilon (high, things[i].half, 0.05f);
		}
		lrg_world3d_ensure_physics (world);
		g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
		thing = lrg_world3d_find_by_name (world, "Thing");
		for (k = 0; k < 180; k++)
			lrg_world3d_step (world, STEP);
		body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (thing, LRG_TYPE_RIGID_BODY_COMPONENT);
		g_assert_nonnull (body);
		g_assert_cmpfloat (lrg_dynamics_world_get_mass (lrg_world3d_get_physics (world), lrg_rigid_body_component_get_body_id (body)), ==, things[i].mass);
		lrg_entity3d_get_world_position (thing, at);
		g_test_message ("%s lies at %.3f", things[i].name, (gdouble) at[1]);
		g_assert_cmpfloat_with_epsilon (at[1], things[i].half, 0.012f);
		g_assert_cmpfloat (hypotf (at[0], at[2]), <, 0.02f);
	}
}

int
main (int   argc,
      char *argv[])
{
	int failed;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));

	g_test_add_func ("/trucks/stands", test_stands);
	g_test_add_func ("/trucks/speed", test_speed);
	g_test_add_func ("/trucks/climbs", test_climbs);
	g_test_add_func ("/trucks/turns", test_turns);
	g_test_add_func ("/trucks/weaves", test_weaves);
	g_test_add_func ("/trucks/systems", test_systems);
	g_test_add_func ("/trucks/trailers", test_trailers);
	g_test_add_func ("/trucks/rigs", test_rigs);
	g_test_add_func ("/trucks/points", test_points);
	g_test_add_func ("/trucks/driver", test_driver);
	g_test_add_func ("/trucks/cargo", test_cargo);

	failed = g_test_run ();
	lrg_engine_shutdown (lrg_engine_get_default ());
	return failed;
}
