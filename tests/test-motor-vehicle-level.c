/* test-motor-vehicle-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * motor-vehicle3d and drive-surface3d: a vehicle of a file in a level, its entities, its
 * switches, and that it goes on where it was after each kind of saving.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

static const gchar car[] =
	"name: Test car\n"
	"mass: 1200\n"
	"center: [0.2, 0.5, 0]\n"
	"gearbox: {kind: automatic}\n"
	"axles:\n"
	"  - {along: 1.3, driven: true}\n"
	"  - {along: -1.3}\n";

static const gchar level[] =
	"type: level\n"
	"name: road\n"
	"nodes:\n"
	"  - name: Ground\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 400, half-extent-y: 0.5, half-extent-z: 400}}\n"
	"      - {type: drive-surface3d}\n"
	"  - name: Car\n"
	"    guid: a1000000-0000-4000-8000-000000000001\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 77}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.8}}\n"
	"      - {type: motor-vehicle3d}\n"
	"    children:\n"
	"      - name: hub-front-left\n"
	"        transform: {location: [1.3, 0.3, -0.75]}\n"
	"        children:\n"
	"          - {name: wheel-front-left, transform: {location: [0, 0, 0]}}\n"
	"      - {name: hub-2-right, transform: {location: [-1.3, 0.3, 0.75]}}\n"
	"      - {name: steering-wheel, transform: {location: [0.3, 0.9, -0.35]}}\n";

typedef struct
{
	LrgWorld3D               *world;
	LrgEntity3D              *entity;
	LrgEntity3D              *ground;
	LrgMotorVehicleComponent *is;
} Road;

static void
open_road (Road     *road,
           gboolean  with_car)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, level, -1, &error);

	g_assert_no_error (error);
	road->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (road->world);
	g_assert_true (lrg_level_instantiate_3d (from, road->world, NULL, &error));
	g_assert_no_error (error);
	road->entity = lrg_world3d_find_by_name (road->world, "Car");
	road->ground = lrg_world3d_find_by_name (road->world, "Ground");
	road->is = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (road->entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	g_assert_nonnull (road->is);
	if (with_car)
	{
		g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (car, -1, NULL, &error);

		g_assert_no_error (error);
		lrg_motor_vehicle_component_set_def (road->is, def);
	}
}

static void
play (Road  *road,
      guint  steps)
{
	while (steps-- > 0)
		lrg_world3d_step (road->world, STEP);
}

static gfloat
get_number (Road        *road,
            const gchar *name)
{
	gfloat out;

	g_object_get (road->is, name, &out, NULL);
	return out;
}

static void
test_drives (void)
{
	Road                   road;
	LrgRigidBodyComponent *body;
	LrgEntity3D           *hub, *wheel, *column;
	gfloat                 at[3], beside[3], turn[4], still[4];
	gboolean               ignition;
	gint                   gear;

	open_road (&road, TRUE);
	hub = lrg_world3d_find_by_name (road.world, "hub-front-left");
	wheel = lrg_world3d_find_by_name (road.world, "wheel-front-left");
	column = lrg_world3d_find_by_name (road.world, "steering-wheel");
	play (&road, 120);
	body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (road.entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	/* what it weighs is in its file, not at its body */
	g_assert_cmpfloat (lrg_dynamics_world_get_mass (lrg_world3d_get_physics (road.world), lrg_rigid_body_component_get_body_id (body)), ==, 1200.0f);
	lrg_entity3d_get_world_position (road.entity, at);
	g_assert_cmpfloat (fabsf (at[1]), <, 0.005f);
	g_assert_cmpfloat (get_number (&road, "rpm"), >, 500.0f);
	lrg_entity3d_get_position (hub, beside);
	g_assert_cmpfloat_with_epsilon (beside[0], 1.3f, 0.02f);
	g_assert_cmpfloat (beside[2], <, -0.6f);
	lrg_entity3d_get_world_rotation (wheel, still);

	g_object_set (road.is, "throttle", 1.0f, NULL);
	play (&road, 240);
	lrg_entity3d_get_world_position (road.entity, at);
	g_assert_cmpfloat (at[0], >, 10.0f);
	g_assert_cmpfloat (get_number (&road, "speed"), >, 8.0f);
	g_object_get (road.is, "gear", &gear, "ignition", &ignition, NULL);
	g_assert_cmpint (gear, >=, 1);
	g_assert_true (ignition);
	/* the hub goes along but does not turn as the wheel does */
	lrg_entity3d_get_position (hub, beside);
	g_assert_cmpfloat_with_epsilon (beside[0], 1.3f, 0.02f);
	lrg_entity3d_get_rotation (hub, turn);
	g_assert_cmpfloat (fabsf (turn[2]), <, 0.02f);
	lrg_entity3d_get_position (wheel, beside);
	g_assert_cmpfloat (fabsf (beside[0]) + fabsf (beside[1]) + fabsf (beside[2]), <, 1e-3f);
	{
		LrgMotorWheel is;

		g_assert_true (lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (road.is), 0, 0, &is));
		lrg_entity3d_get_rotation (wheel, turn);
		/* rolled forward is about -Z */
		g_assert_cmpfloat_with_epsilon (fabs ((gdouble) turn[3] * cos (is.turned / 2.0) - (gdouble) turn[2] * sin (is.turned / 2.0)), 1.0, 0.1);
	}
	g_object_set (road.is, "throttle", 0.0f, "steer", 1.0f, NULL);
	play (&road, 60);
	/* to the right is about -Y, and the steering wheel with the clock for who sits behind it */
	lrg_entity3d_get_rotation (hub, turn);
	g_assert_cmpfloat (turn[1], <, -0.02f);
	lrg_entity3d_get_rotation (column, turn);
	g_assert_cmpfloat (fabsf (turn[1]), >, 0.1f);
	lrg_entity3d_get_position (lrg_world3d_find_by_name (road.world, "hub-2-right"), beside);
	g_assert_cmpfloat_with_epsilon (beside[0], -1.3f, 0.02f);
	g_object_set (road.is, "steer", 0.0f, "brake", 1.0f, NULL);
	play (&road, 400);
	g_assert_cmpfloat (fabsf (get_number (&road, "speed")), <, 0.05f);
	g_object_unref (road.world);
}

static void
check_systems (Road     *road,
               gboolean  fuel,
               gboolean  wears,
               gboolean  warms)
{
	LrgMotorVehicle *vehicle = lrg_motor_vehicle_component_get_vehicle (road->is);
	guint            i;

	play (road, 1);
	g_assert_cmpint (lrg_motor_vehicle_get_uses_fuel (vehicle), ==, fuel);
	for (i = 0; i < 4; i++)
	{
		g_assert_cmpint (lrg_tire_get_wears (lrg_motor_vehicle_get_tire (vehicle, i / 2, i % 2)), ==, wears);
		g_assert_cmpint (lrg_tire_get_warms (lrg_motor_vehicle_get_tire (vehicle, i / 2, i % 2)), ==, warms);
	}
}

/* Off unless somebody says so; who is nearest decides; also while it drives. */
static void
test_systems (void)
{
	Road                 road;
	const gchar * const *names = lrg_vehicle_system_list ();
	LrgSubstanceParts   *of_level, *own;
	guint                n = 0;

	for (n = 0; names[n] != NULL; n++)
	{
		g_autofree gchar *cost = lrg_substance_part_describe_cost (names[n]);

		g_assert_nonnull (cost);
		g_assert_cmpint (lrg_vehicle_preset_has (LRG_VEHICLE_PRESET_SIMPLE, names[n]), ==, LRG_SUBSTANCE_SWITCH_OFF);
		g_assert_cmpint (lrg_vehicle_preset_has (LRG_VEHICLE_PRESET_FULL, names[n]), ==, LRG_SUBSTANCE_SWITCH_ON);
		g_assert_cmpint (lrg_vehicle_preset_has (LRG_VEHICLE_PRESET_UNSAID, names[n]), ==, LRG_SUBSTANCE_SWITCH_UNSAID);
		/* ground that gives is only where somebody put it */
		g_assert_cmpint (lrg_vehicle_system_is_on (NULL, LRG_VEHICLE_PRESET_UNSAID, names[n]), ==, g_str_equal (names[n], LRG_VEHICLE_SYSTEM_GROUND));
	}
	g_assert_cmpuint (n, ==, 15);
	g_assert_cmpint (lrg_vehicle_preset_has (LRG_VEHICLE_PRESET_FULL, "weight"), ==, LRG_SUBSTANCE_SWITCH_UNSAID);

	open_road (&road, TRUE);
	of_level = lrg_substance_parts_ensure (G_OBJECT (road.world));
	own = lrg_substance_parts_ensure (G_OBJECT (road.entity));
	check_systems (&road, FALSE, FALSE, FALSE);
	g_object_set (road.is, "throttle", 0.5f, NULL);
	g_object_set (road.is, "systems", LRG_VEHICLE_PRESET_STANDARD, NULL);
	check_systems (&road, TRUE, TRUE, FALSE);
	g_object_set (road.is, "systems", LRG_VEHICLE_PRESET_FULL, NULL);
	check_systems (&road, TRUE, TRUE, TRUE);
	/* its own switches are nearer than its preset */
	lrg_substance_parts_set (own, LRG_VEHICLE_SYSTEM_FUEL, LRG_SUBSTANCE_SWITCH_OFF);
	check_systems (&road, FALSE, TRUE, TRUE);
	/* and its preset nearer than the level */
	lrg_vehicle_preset_apply (LRG_VEHICLE_PRESET_FULL, of_level);
	g_object_set (road.is, "systems", LRG_VEHICLE_PRESET_SIMPLE, NULL);
	check_systems (&road, FALSE, FALSE, FALSE);
	g_object_set (road.is, "systems", LRG_VEHICLE_PRESET_UNSAID, NULL);
	check_systems (&road, FALSE, TRUE, TRUE);
	lrg_substance_parts_set (own, LRG_VEHICLE_SYSTEM_FUEL, LRG_SUBSTANCE_SWITCH_UNSAID);
	check_systems (&road, TRUE, TRUE, TRUE);
	lrg_vehicle_preset_apply (LRG_VEHICLE_PRESET_UNSAID, of_level);
	check_systems (&road, FALSE, FALSE, FALSE);
	g_object_unref (road.world);
}

static gdouble
stop_on (gfloat friction)
{
	Road                      road;
	LrgDriveSurfaceComponent *surface;
	gfloat                    from[3], to[3];
	guint                     i;

	open_road (&road, TRUE);
	play (&road, 60);
	g_object_set (road.is, "throttle", 1.0f, NULL);
	for (i = 0; i < 1200 && get_number (&road, "speed") < 15.0f; i++)
		play (&road, 1);
	g_assert_cmpuint (i, <, 1200);
	surface = (LrgDriveSurfaceComponent *) lrg_entity3d_get_component (road.ground, LRG_TYPE_DRIVE_SURFACE_COMPONENT);
	g_object_set (surface, "friction", friction, NULL);
	g_object_set (road.is, "throttle", 0.0f, "brake", 1.0f, NULL);
	lrg_entity3d_get_world_position (road.entity, from);
	for (i = 0; i < 2400 && get_number (&road, "speed") > 0.1f; i++)
		play (&road, 1);
	lrg_entity3d_get_world_position (road.entity, to);
	g_object_unref (road.world);
	return (gdouble) to[0] - (gdouble) from[0];
}

/* On ice it needs as much more of the road as it grips less. */
static void
test_surface (void)
{
	const gdouble dry = stop_on (1.0f), ice = stop_on (0.15f);
	Road          road;
	gfloat        friction, slide, wetness;

	g_test_message ("from 54 km/h: dry %.1f m, ice %.1f m", dry, ice);
	/* v2 / 2 a with a of 7 to 11 m/s2 */
	g_assert_cmpfloat (dry, >, 10.0);
	g_assert_cmpfloat (dry, <, 16.5);
	g_assert_cmpfloat (ice / dry, >, 4.5);
	g_assert_cmpfloat (ice / dry, <, 9.0);

	open_road (&road, FALSE);
	g_object_set (lrg_entity3d_get_component (road.ground, LRG_TYPE_DRIVE_SURFACE_COMPONENT), "slide-friction", 0.5f, "wetness", 0.25f, NULL);
	g_object_get (lrg_entity3d_get_component (road.ground, LRG_TYPE_DRIVE_SURFACE_COMPONENT), "friction", &friction, "slide-friction", &slide, "wetness", &wetness, NULL);
	g_assert_cmpfloat (friction, ==, 1.0f);
	g_assert_cmpfloat (slide, ==, 0.5f);
	g_assert_cmpfloat (wetness, ==, 0.25f);
	g_object_unref (road.world);
}

/* Water that stands on the road, and chains on the wheels */
static void
test_water_and_chains (void)
{
	static const LrgSnowChains wheels[] = { LRG_SNOW_CHAINS_NONE, LRG_SNOW_CHAINS_DRIVEN, LRG_SNOW_CHAINS_ALL };
	Road                       road;
	LrgComponent              *surface;
	LrgMotorVehicle           *vehicle;
	gfloat                     water, went[3];
	gdouble                    turned[2];
	guint                      i, k;

	for (i = 0; i < 3; i++)
	{
		gfloat at[3];
		LrgSnowChains is;

		open_road (&road, TRUE);
		surface = lrg_entity3d_get_component (road.ground, LRG_TYPE_DRIVE_SURFACE_COMPONENT);
		g_object_set (surface, "friction", 0.1f, NULL);
		/* also when the vehicle is there already */
		g_object_set (road.is, "chains", wheels[i], "throttle", 0.6f, "aids", "all", NULL);
		g_object_get (road.is, "chains", &is, NULL);
		g_assert_cmpint (is, ==, wheels[i]);
		vehicle = lrg_motor_vehicle_component_get_vehicle (road.is);
		for (k = 0; k < 4; k++)
			g_assert_cmpint (lrg_tire_get_chains (lrg_motor_vehicle_get_tire (vehicle, k / 2, k % 2)), ==, wheels[i] == LRG_SNOW_CHAINS_ALL || (wheels[i] == LRG_SNOW_CHAINS_DRIVEN && k < 2));
		play (&road, 300);
		lrg_entity3d_get_world_position (road.entity, at);
		went[i] = at[0];
		g_object_unref (road.world);
	}
	g_test_message ("5 s on ice: %.1f m, %.1f m with chains in front, %.1f m with chains all round", (gdouble) went[0], (gdouble) went[1], (gdouble) went[2]);
	g_assert_cmpfloat (went[1], >, 1.5f * went[0]);
	g_assert_cmpfloat_with_epsilon (went[2], went[1], 0.1f * went[1]);

	/* 108 km/h into a cloudburst: the wheel is turned and the car goes straight on */
	for (i = 0; i < 2; i++)
	{
		const gfloat fast[3] = { 30.0f, 0.0f, 0.0f };
		gfloat       at[3];

		open_road (&road, TRUE);
		surface = lrg_entity3d_get_component (road.ground, LRG_TYPE_DRIVE_SURFACE_COMPONENT);
		g_object_set (surface, "water", i == 0 ? 0.0f : 0.02f, NULL);
		g_object_get (surface, "water", &water, NULL);
		g_assert_cmpfloat (water, ==, i == 0 ? 0.0f : 0.02f);
		play (&road, 30);
		lrg_rigid_body_component_set_linear_velocity ((LrgRigidBodyComponent *) lrg_entity3d_get_component (road.entity, LRG_TYPE_RIGID_BODY_COMPONENT), fast);
		play (&road, 5);
		g_object_set (road.is, "steer", 0.6f, NULL);
		play (&road, 90);
		lrg_entity3d_get_world_position (road.entity, at);
		turned[i] = fabs ((gdouble) at[2]);
		g_object_unref (road.world);
	}
	g_test_message ("aside after 1.5 s: %.2f m, in water %.2f m", turned[0], turned[1]);
	g_assert_cmpfloat (turned[0], >, 1.0);
	g_assert_cmpfloat (turned[1], <, 0.3 * turned[0]);
}

static void
test_aids (void)
{
	static const struct { const gchar *says; gboolean lock, pull, steady, launch; gdouble help; } cases[] = {
		{ NULL, TRUE, TRUE, TRUE, TRUE, 1.0 },
		{ "none", FALSE, FALSE, FALSE, FALSE, 0.0 },
		{ "all", TRUE, TRUE, TRUE, TRUE, 1.0 },
		{ "anti-lock, stability", TRUE, FALSE, TRUE, FALSE, 0.0 },
		{ "traction launch,steer-help", FALSE, TRUE, FALSE, TRUE, 1.0 }
	};
	Road             road;
	LrgDriveAidsSpec aids;
	guint            i;

	open_road (&road, TRUE);
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_object_set (road.is, "aids", cases[i].says, NULL);
		lrg_drive_aids_get_spec (lrg_motor_vehicle_get_aids (lrg_motor_vehicle_component_get_vehicle (road.is)), &aids);
		g_assert_cmpint (aids.anti_lock, ==, cases[i].lock);
		g_assert_cmpint (aids.traction, ==, cases[i].pull);
		g_assert_cmpint (aids.stability, ==, cases[i].steady);
		g_assert_cmpint (aids.launch, ==, cases[i].launch);
		g_assert_true ((aids.steer_help > 0.0) == (cases[i].help > 0.0));
	}
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*there is no aid 'wings'*");
	g_object_set (road.is, "aids", "wings", NULL);
	g_test_assert_expected_messages ();
	g_object_unref (road.world);
}

/* A body that is made anew, as when a collider changes, is still the same car. */
static void
test_body (void)
{
	Road                   road;
	LrgRigidBodyComponent *body;
	guint                  was;
	gfloat                 speed, rpm;
	gint                   gear, now;

	open_road (&road, TRUE);
	g_object_set (road.is, "throttle", 1.0f, NULL);
	play (&road, 300);
	body = (LrgRigidBodyComponent *) lrg_entity3d_get_component (road.entity, LRG_TYPE_RIGID_BODY_COMPONENT);
	was = lrg_rigid_body_component_get_body_id (body);
	speed = get_number (&road, "speed");
	rpm = get_number (&road, "rpm");
	g_object_get (road.is, "gear", &gear, NULL);
	lrg_rigid_body_component_rebuild (body);
	play (&road, 1);
	g_assert_cmpuint (lrg_rigid_body_component_get_body_id (body), !=, was);
	g_assert_cmpfloat (lrg_dynamics_world_get_mass (lrg_world3d_get_physics (road.world), lrg_rigid_body_component_get_body_id (body)), ==, 1200.0f);
	g_assert_cmpfloat_with_epsilon (get_number (&road, "speed"), speed, 0.2f);
	g_assert_cmpfloat_with_epsilon (get_number (&road, "rpm"), rpm, 100.0f);
	g_object_get (road.is, "gear", &now, NULL);
	g_assert_cmpint (now, ==, gear);

	/* without its component it is a box again, and with it a car */
	lrg_component_set_enabled (LRG_COMPONENT (road.is), FALSE);
	play (&road, 2);
	g_assert_cmpuint (lrg_motor_vehicle_get_body (lrg_motor_vehicle_component_get_vehicle (road.is), NULL), ==, LRG_PHYSICS_NO_BODY);
	lrg_component_set_enabled (LRG_COMPONENT (road.is), TRUE);
	play (&road, 2);
	g_assert_cmpuint (lrg_motor_vehicle_get_body (lrg_motor_vehicle_component_get_vehicle (road.is), NULL), !=, LRG_PHYSICS_NO_BODY);
	g_object_unref (road.world);
}

static void
steer_at (Road  *road,
          guint  i)
{
	g_object_set (road->is, "throttle", i % 97 < 60 ? 1.0f : 0.0f, "brake", i % 97 > 80 ? 0.7f : 0.0f, "steer", (gfloat) sin (i * 0.03), NULL);
}

/* Taken back and gone on is to the bit as never taken back. */
static void
test_state (void)
{
	Road                      road;
	g_autoptr(LrgStateBuffer) was = lrg_state_buffer_new (), straight = lrg_state_buffer_new (), again = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) cut = NULL, untouched = lrg_state_buffer_new (), after = lrg_state_buffer_new ();
	g_autoptr(GError)         error = NULL;
	gconstpointer             data;
	gsize                     size;
	guint                     i;

	open_road (&road, TRUE);
	g_object_set (road.is, "systems", LRG_VEHICLE_PRESET_FULL, NULL);
	for (i = 0; i < 200; i++)
	{
		steer_at (&road, i);
		play (&road, 1);
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (road.is), was);
	for (; i < 400; i++)
	{
		steer_at (&road, i);
		play (&road, 1);
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (road.is), straight);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (road.is), was, &error));
	g_assert_no_error (error);
	for (i = 200; i < 400; i++)
	{
		steer_at (&road, i);
		play (&road, 1);
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (road.is), again);
	g_assert_cmpuint (lrg_state_buffer_checksum (straight), ==, lrg_state_buffer_checksum (again));

	/* half a state is no state, and changes nothing */
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (road.is), untouched);
	data = lrg_state_buffer_get_data (untouched, &size);
	for (i = 0; i < size; i += 7)
	{
		cut = lrg_state_buffer_new_from_data (data, i);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (road.is), cut, &error));
		g_clear_error (&error);
		g_clear_object (&cut);
	}
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (road.is), after);
	g_assert_cmpuint (lrg_state_buffer_checksum (untouched), ==, lrg_state_buffer_checksum (after));
	g_object_unref (road.world);
}

/* A saved game: another level, where it goes on as fast and in the same gear. */
static void
test_save (void)
{
	Road                      road, next;
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) from = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	gfloat                    at[3], there[3];
	gint                      gear, now;

	open_road (&road, TRUE);
	g_object_set (road.is, "throttle", 0.8f, "systems", LRG_VEHICLE_PRESET_STANDARD, NULL);
	play (&road, 400);
	g_assert_cmpstr (lrg_saveable_get_save_id (LRG_SAVEABLE (road.is)), ==, "motor-vehicle-a1000000-0000-4000-8000-000000000001");
	lrg_save_context_begin_section (context, "car");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (road.is), context, &error));
	lrg_save_context_end_section (context);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);

	open_road (&next, TRUE);
	g_object_set (next.is, "systems", LRG_VEHICLE_PRESET_STANDARD, NULL);
	from = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (from, "car"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (next.is), from, &error));
	g_assert_no_error (error);
	play (&next, 1);
	play (&road, 1);
	g_assert_cmpfloat_with_epsilon (get_number (&next, "speed"), get_number (&road, "speed"), 1e-3f);
	g_assert_cmpfloat_with_epsilon (get_number (&next, "rpm"), get_number (&road, "rpm"), 0.1f);
	g_assert_cmpfloat_with_epsilon (get_number (&next, "fuel"), get_number (&road, "fuel"), 1e-4f);
	g_object_get (road.is, "gear", &gear, NULL);
	g_assert_cmpint (gear, >, 0);
	g_object_get (next.is, "gear", &now, NULL);
	g_assert_cmpint (now, ==, gear);
	play (&next, 120);
	play (&road, 120);
	g_assert_cmpfloat_with_epsilon (get_number (&next, "speed"), get_number (&road, "speed"), 0.01f);
	lrg_entity3d_get_world_position (road.entity, at);
	lrg_entity3d_get_world_position (next.entity, there);
	g_assert_cmpfloat (at[0], >, 20.0f);
	g_assert_cmpfloat_with_epsilon (at[0], there[0], 0.02f);
	/* a game without that system can load it too */
	g_object_set (next.is, "systems", LRG_VEHICLE_PRESET_SIMPLE, NULL);
	g_clear_object (&from);
	from = lrg_save_context_new_for_load (text, &error);
	g_assert_true (lrg_save_context_enter_section (from, "car"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (next.is), from, &error));
	check_systems (&next, FALSE, FALSE, FALSE);
	g_object_unref (next.world);
	g_object_unref (road.world);
}

/* A file by its path or its name; one that is not there is said once and is no crash. */
static void
test_file (void)
{
	g_autofree gchar *folder = g_dir_make_tmp ("lrg-vehicle-XXXXXX", NULL);
	g_autofree gchar *own = g_build_filename (folder, "small", NULL);
	g_autofree gchar *path = g_build_filename (own, "small.vehicle.yaml", NULL);
	Road              road;

	g_assert_cmpint (g_mkdir (own, 0700), ==, 0);
	g_assert_true (g_file_set_contents (path, car, -1, NULL));
	open_road (&road, FALSE);
	g_assert_null (lrg_motor_vehicle_component_get_vehicle (road.is));
	play (&road, 5);
	g_object_set (road.is, "vehicle-path", path, NULL);
	g_assert_cmpstr (lrg_motor_vehicle_def_get_name (lrg_motor_vehicle_component_get_def (road.is)), ==, "Test car");
	g_setenv ("LRG_VEHICLE_PATH", folder, TRUE);
	g_object_set (road.is, "vehicle-path", "small", NULL);
	play (&road, 60);
	g_assert_nonnull (lrg_motor_vehicle_component_get_vehicle (road.is));
	g_assert_cmpfloat (get_number (&road, "rpm"), >, 500.0f);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "motor-vehicle3d:*nobody*");
	g_object_set (road.is, "vehicle-path", "nobody", NULL);
	play (&road, 5);
	g_test_assert_expected_messages ();
	g_assert_null (lrg_motor_vehicle_component_get_vehicle (road.is));
	g_object_unref (road.world);
	g_unsetenv ("LRG_VEHICLE_PATH");
	(void) g_unlink (path);
	(void) g_rmdir (own);
	(void) g_rmdir (folder);
}

/* The lever, the key and the starter. */
static void
test_start (void)
{
	Road           road;
	LrgGearboxMode mode;
	gint           gear;

	open_road (&road, TRUE);
	g_object_set (road.is, "running", FALSE, "mode", LRG_GEARBOX_MODE_NEUTRAL, NULL);
	play (&road, 60);
	g_assert_cmpfloat (get_number (&road, "rpm"), <, 1.0f);
	g_object_set (road.is, "starter", TRUE, NULL);
	play (&road, 90);
	g_object_set (road.is, "starter", FALSE, NULL);
	play (&road, 60);
	g_assert_cmpfloat (get_number (&road, "rpm"), >, 500.0f);
	g_object_set (road.is, "mode", LRG_GEARBOX_MODE_REVERSE, "throttle", 0.5f, NULL);
	play (&road, 180);
	g_object_get (road.is, "gear", &gear, "mode", &mode, NULL);
	g_assert_cmpint (mode, ==, LRG_GEARBOX_MODE_REVERSE);
	g_assert_cmpint (gear, <, 0);
	g_assert_cmpfloat (get_number (&road, "speed"), <, -1.0f);
	g_object_set (road.is, "ignition", FALSE, "throttle", 0.0f, "brake", 1.0f, NULL);
	play (&road, 240);
	g_assert_cmpfloat (get_number (&road, "rpm"), <, 1.0f);
	g_object_unref (road.world);
}

/* A copy of a car without what is only to be seen: making its meshes takes minutes. */
static gchar *
make_bare (const gchar *folder,
           const gchar *name)
{
	g_autofree gchar *file = g_strconcat (name, ".rprefab", NULL);
	g_autofree gchar *path = g_build_filename (folder, name, file, NULL);
	g_autofree gchar *text = NULL;
	g_autoptr(GString) out = g_string_new (NULL);
	g_auto(GStrv)     lines = NULL;
	gchar            *bare;
	guint             i;
	gint              fd = g_file_open_tmp ("lrg-car-XXXXXX.rprefab", &bare, NULL);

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

/*
 * Who drives a car that comes with the engine holds its wheel, straight and at both
 * stops: every finger lies on the rim, which is 15 mm thick each way.  The arm is no
 * longer than an arm: a wheel out of reach fails here.
 */
static void
test_hands (void)
{
	static const gchar *const cars[] = { "hatchback", "coupe", "dragster", "offroader" };
	static const gchar *const joints[] = { "index1", "index3", "middle1", "middle3", "ring1", "ring3", "pinky1", "pinky3", "thumb3" };
	static const gfloat       steer[] = { 0.0f, 1.0f, -1.0f };
	g_autofree gchar         *data = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", NULL);
	g_autofree gchar         *who = g_test_build_filename (G_TEST_DIST, "..", "examples", "data", "life", "people", "bruno.person.yaml", NULL);
	guint                     i, j, k, side;
	gboolean                  all = TRUE;

	if (g_getenv ("LRG_TEST_MEMCHECK") != NULL)
	{
		/* dressing somebody takes an hour there, and test-person does it */
		g_test_skip ("slow under valgrind");
		return;
	}

	g_setenv ("LRG_VEHICLE_PATH", data, TRUE);
	for (i = 0; i < G_N_ELEMENTS (cars); i++)
	{
		g_autofree gchar             *bare = make_bare (data, cars[i]);
		g_autofree gchar             *text = g_strdup_printf ("type: level\nname: strip\nnodes:\n"
		                                                      "  - name: Ground\n    transform: {location: [0, -0.5, 0]}\n"
		                                                      "    physics: {body: static, shapes: [{kind: box, half_extents: [90, 0.5, 60]}]}\n"
		                                                      "  - name: Car\n    prefab: {source: %s, storage: reference}\n"
		                                                      "  - name: Who\n    components:\n"
		                                                      "      - {type: person3d, props: {person-path: %s, drives: Car, seat-time: 0.01}}\n", bare, who);
		g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgLevel)           level_of = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		LrgEntity3D                  *wheel;
		LrgPersonComponent           *person;
		GObject                      *motor;
		gfloat                        radius;

		g_assert_no_error (error);
		(void) g_unlink (bare);
		lrg_world3d_ensure_physics (world);
		g_assert_true (lrg_level_instantiate_3d (level_of, world, NULL, &error));
		wheel = lrg_world3d_find_by_name (world, "steering-wheel");
		motor = G_OBJECT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Car"), LRG_TYPE_MOTOR_VEHICLE_COMPONENT));
		person = (LrgPersonComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Who"), LRG_TYPE_PERSON_COMPONENT);
		g_assert_nonnull (wheel);
		g_object_get (person, "wheel-radius", &radius, NULL);
		for (j = 0; j < G_N_ELEMENTS (steer); j++)
		{
			g_object_set (motor, "steer", steer[j], NULL);
			for (k = 0; k < 120; k++)
				lrg_world3d_step (world, STEP);
			g_assert_true (lrg_person_component_is_seated (person));
			for (side = 0; side < 2; side++)
				for (k = 0; k < G_N_ELEMENTS (joints); k++)
				{
					g_autofree gchar *joint = g_strdup_printf ("%s.%c", joints[k], side == 0 ? 'L' : 'R');
					const gfloat      far = from_rim (person, joint, wheel, radius);

					if (far > 0.035f)
					{
						g_test_message ("%s, steering %.0f: %s is %.0f mm from the rim's middle", cars[i], (gdouble) steer[j], joint, (gdouble) far * 1000.0);
						all = FALSE;
					}
				}
		}
	}
	g_unsetenv ("LRG_VEHICLE_PATH");
	g_assert_true (all);
}

/* The vehicles that come with the engine: each stands where its model does, drives, and
 * stops.  The dragster lifts its nose, which nobody tells it to. */
static void
test_shipped (void)
{
	static const struct { const gchar *name; gdouble soonest, latest; gboolean lifts; } cars[] = {
		{ "hatchback", 7.0, 12.0, FALSE },
		{ "coupe", 4.0, 6.5, FALSE },
		{ "dragster", 1.5, 3.6, TRUE }
	};
	g_autofree gchar *data = g_test_build_filename (G_TEST_DIST, "..", "data", NULL);
	g_autofree gchar *folder = g_build_filename (data, "vehicles", NULL);
	guint             i, k, steps;

	g_setenv ("LRG_VEHICLE_PATH", folder, TRUE);
	for (i = 0; i < G_N_ELEMENTS (cars); i++)
	{
		g_autofree gchar             *bare = make_bare (folder, cars[i].name);
		g_autofree gchar             *text = g_strdup_printf ("type: level\nname: strip\nnodes:\n"
		                                                      "  - name: Ground\n    transform: {location: [0, -0.5, 0]}\n"
		                                                      "    physics: {body: static, shapes: [{kind: box, half_extents: [900, 0.5, 60]}]}\n"
		                                                      "  - name: Car\n    prefab: {source: %s, storage: reference}\n", bare);
		g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgLevel)           level_of = NULL;
		Road                          road;
		gfloat                        model[4][3], at[3], up = 0.0f;
		LrgEntity3D                  *hubs[4];
		gdouble                       took;
		LrgMotorVehicle              *vehicle;
		LrgMotorWheel                 wheel;

		level_of = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
		g_assert_no_error (error);
		road.world = lrg_world3d_new ();
		(void) g_unlink (bare);
		lrg_world3d_ensure_physics (road.world);
		g_assert_true (lrg_level_instantiate_3d (level_of, road.world, NULL, &error));
		road.entity = lrg_world3d_find_by_name (road.world, "Car");
		road.is = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (road.entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
		g_assert_nonnull (road.is);
		for (k = 0; k < 4; k++)
		{
			g_autofree gchar *name = g_strdup_printf ("hub-%s-%s", k < 2 ? "front" : "rear", k % 2 == 0 ? "left" : "right");

			hubs[k] = lrg_world3d_find_by_name (road.world, name);
			g_assert_nonnull (hubs[k]);
			lrg_entity3d_get_position (hubs[k], model[k]);
		}
		play (&road, 180);
		vehicle = lrg_motor_vehicle_component_get_vehicle (road.is);
		g_assert_nonnull (vehicle);
		for (k = 0; k < 4; k++)
		{
			lrg_entity3d_get_position (hubs[k], at);
			g_test_message ("%s, wheel %u: %.3f %.3f %.3f, in the model %.3f %.3f %.3f", cars[i].name, k, (gdouble) at[0], (gdouble) at[1], (gdouble) at[2],
			                (gdouble) model[k][0], (gdouble) model[k][1], (gdouble) model[k][2]);
			g_assert_cmpfloat_with_epsilon (at[0], model[k][0], 0.02f);
			g_assert_cmpfloat_with_epsilon (at[1], model[k][1], 0.02f);
			g_assert_cmpfloat_with_epsilon (at[2], model[k][2], 0.02f);
		}
		g_object_set (road.is, "throttle", 1.0f, NULL);
		for (steps = 0; steps < 1200 && get_number (&road, "speed") < 100.0f / 3.6f; steps++)
		{
			play (&road, 1);
			g_assert_true (lrg_motor_vehicle_get_wheel (vehicle, 0, 0, &wheel));
			if (!wheel.on_ground)
				up = MAX (up, wheel.position[1]);
		}
		took = steps / 60.0;
		g_test_message ("%s: 0 to 100 km/h in %.1f s; front hub at most %.2f m high", cars[i].name, took, (gdouble) up);
		g_assert_cmpfloat (took, >, cars[i].soonest);
		g_assert_cmpfloat (took, <, cars[i].latest);
		g_assert_cmpint (up > 0.0f, ==, cars[i].lifts);
		g_object_set (road.is, "throttle", 0.0f, "brake", 0.8f, NULL);
		play (&road, 480);
		g_assert_cmpfloat (fabsf (get_number (&road, "speed")), <, 0.05f);
		lrg_entity3d_get_world_position (road.entity, at);
		g_assert_cmpfloat (fabsf (at[1]), <, 0.05f);
		g_assert_cmpfloat (fabsf (at[2]), <, 2.0f);
		g_object_unref (road.world);
	}
	g_unsetenv ("LRG_VEHICLE_PATH");
}

/* A player's inputs: the pedals, the lever between drive and reverse, the wheel. */
static void
test_controller (void)
{
	g_autoptr(LrgVehicleController) pad = lrg_vehicle_controller_new ();
	g_autoptr(LrgVehicle)           toy = lrg_vehicle_new (), same = lrg_vehicle_new ();
	Road                            road;
	LrgGearboxMode                  mode;
	LrgMotorReading                 now;
	gfloat                          at[3];
	guint                           i;

	open_road (&road, TRUE);
	lrg_vehicle_controller_set_smoothing (pad, 0.0f);
	lrg_vehicle_controller_set_vehicle (pad, toy);
	g_assert_false (lrg_vehicle_controller_shift (pad, 1));
	g_object_set (pad, "entity", road.entity, NULL);
	g_assert_true (lrg_vehicle_controller_get_entity (pad) == road.entity);

	/* ahead, and a little to the right */
	lrg_vehicle_controller_set_throttle_input (pad, 1.0f);
	lrg_vehicle_controller_set_steering_input (pad, 0.3f);
	for (i = 0; i < 180; i++)
	{
		lrg_vehicle_controller_update (pad, STEP);
		play (&road, 1);
	}
	g_assert_cmpfloat (get_number (&road, "speed"), >, 5.0f);
	g_assert_cmpfloat (get_number (&road, "throttle"), ==, 1.0f);
	g_assert_false (lrg_vehicle_controller_is_reversing (pad));
	lrg_entity3d_get_world_position (road.entity, at);
	g_assert_cmpfloat (at[2], >, 0.5f);
	/* the simple one was left alone */
	lrg_vehicle_update (toy, 1.0f);
	lrg_vehicle_update (same, 1.0f);
	g_assert_cmpfloat (lrg_vehicle_get_speed (toy), ==, lrg_vehicle_get_speed (same));

	/* it brakes, stands, and goes back while the brake is held */
	lrg_vehicle_controller_set_throttle_input (pad, 0.0f);
	lrg_vehicle_controller_set_steering_input (pad, 0.0f);
	lrg_vehicle_controller_set_brake_input (pad, 1.0f);
	lrg_vehicle_controller_update (pad, STEP);
	g_assert_cmpfloat (get_number (&road, "brake"), >, 0.9f);
	for (i = 0; i < 480; i++)
	{
		lrg_vehicle_controller_update (pad, STEP);
		play (&road, 1);
	}
	g_assert_true (lrg_vehicle_controller_is_reversing (pad));
	g_assert_cmpfloat (get_number (&road, "speed"), <, -1.0f);

	/* the throttle brakes it first, then it drives again */
	lrg_vehicle_controller_set_brake_input (pad, 0.0f);
	lrg_vehicle_controller_set_throttle_input (pad, 1.0f);
	lrg_vehicle_controller_update (pad, STEP);
	g_assert_cmpfloat (get_number (&road, "brake"), >, 0.9f);
	for (i = 0; i < 480; i++)
	{
		lrg_vehicle_controller_update (pad, STEP);
		play (&road, 1);
	}
	g_assert_false (lrg_vehicle_controller_is_reversing (pad));
	g_assert_cmpfloat (get_number (&road, "speed"), >, 3.0f);

	/* gears by hand: the lever at manual is nobody else's */
	g_object_set (road.is, "mode", LRG_GEARBOX_MODE_MANUAL, NULL);
	play (&road, 5);
	lrg_motor_vehicle_read (lrg_motor_vehicle_component_get_vehicle (road.is), &now);
	g_assert_true (lrg_vehicle_controller_shift (pad, 1));
	lrg_vehicle_controller_set_throttle_input (pad, 0.0f);
	lrg_vehicle_controller_set_brake_input (pad, 1.0f);
	lrg_vehicle_controller_set_clutch_input (pad, 1.0f);
	lrg_vehicle_controller_set_handbrake_input (pad, TRUE);
	for (i = 0; i < 480; i++)
	{
		lrg_vehicle_controller_update (pad, STEP);
		play (&road, 1);
	}
	g_object_get (road.is, "mode", &mode, NULL);
	g_assert_cmpint (mode, ==, LRG_GEARBOX_MODE_MANUAL);
	g_assert_cmpfloat (get_number (&road, "clutch"), ==, 1.0f);
	g_assert_cmpfloat (get_number (&road, "hand-brake"), ==, 1.0f);
	g_assert_cmpfloat (fabsf (get_number (&road, "speed")), <, 0.05f);

	/* the car goes away while somebody drives it */
	g_object_unref (road.world);
	g_assert_null (lrg_vehicle_controller_get_entity (pad));
	lrg_vehicle_controller_set_vehicle (pad, NULL);
	lrg_vehicle_controller_update (pad, STEP);
}

static void
get_view (LrgVehicleCamera *camera,
          gfloat           *at,
          gfloat           *to,
          gfloat           *up)
{
	g_autoptr(GrlVector3) a = lrg_camera3d_get_position (LRG_CAMERA3D (camera));
	g_autoptr(GrlVector3) t = lrg_camera3d_get_target (LRG_CAMERA3D (camera));
	g_autoptr(GrlVector3) u = lrg_camera3d_get_up (LRG_CAMERA3D (camera));

	at[0] = a->x, at[1] = a->y, at[2] = a->z;
	to[0] = t->x, to[1] = t->y, to[2] = t->z;
	up[0] = u->x, up[1] = u->y, up[2] = u->z;
}

static void
test_camera (void)
{
	g_autoptr(LrgVehicleCamera) camera = lrg_vehicle_camera_new ();
	Road                        road;
	LrgEntity3D                *wall;
	LrgComponent               *part;
	gfloat                      at[3], to[3], up[3], car[3], far, turn[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

	open_road (&road, TRUE);
	play (&road, 60);
	lrg_vehicle_camera_set_entity (camera, road.entity);
	g_assert_true (lrg_vehicle_camera_get_entity (camera) == road.entity);
	lrg_vehicle_camera_set_entity (camera, NULL);
	g_assert_null (lrg_vehicle_camera_get_entity (camera));
	g_object_set (camera, "entity", road.entity, "follow-distance", 6.0f, "follow-height", 2.0f, NULL);
	g_assert_true (lrg_vehicle_camera_get_entity (camera) == road.entity);

	/* behind it at once, not on the way there */
	lrg_vehicle_camera_update (camera, STEP);
	get_view (camera, at, to, up);
	lrg_entity3d_get_world_position (road.entity, car);
	g_assert_cmpfloat_with_epsilon (car[0] - at[0], 6.0f, 0.05f);
	g_assert_cmpfloat_with_epsilon (at[1] - car[1], 2.0f, 0.05f);
	g_assert_cmpfloat (fabsf (at[2] - car[2]), <, 0.05f);

	/* a wall behind the car: the camera stays before it */
	wall = lrg_entity3d_new ();
	lrg_entity3d_set_position_xyz (wall, car[0] - 4.0f, 1.5f, 0.0f);
	part = g_object_new (LRG_TYPE_RIGID_BODY_COMPONENT, "body-kind", LRG_DYNAMICS_BODY_STATIC, NULL);
	lrg_entity3d_add_component (wall, part);
	g_object_unref (part);
	part = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "half-extent-x", 0.1f, "half-extent-y", 1.5f, "half-extent-z", 3.0f, NULL);
	lrg_entity3d_add_component (wall, part);
	g_object_unref (part);
	lrg_world3d_add_entity (road.world, wall);
	play (&road, 2);
	lrg_vehicle_camera_update (camera, STEP);
	get_view (camera, at, to, up);
	far = car[0] - at[0];
	g_test_message ("%.2f m behind it, the wall at 3.9 m", (gdouble) far);
	g_assert_cmpfloat (far, <, 3.9f);
	g_assert_cmpfloat (far, >, 2.5f);
	lrg_world3d_remove_entity (road.world, wall);
	g_object_unref (wall);

	/* the cockpit leans with the body, and stays in the car at speed */
	lrg_vehicle_camera_set_mode (camera, LRG_VEHICLE_CAMERA_COCKPIT);
	turn[0] = sinf (0.1f);
	turn[3] = cosf (0.1f);
	lrg_entity3d_set_rotation (road.entity, turn);
	lrg_vehicle_camera_update (camera, STEP);
	get_view (camera, at, to, up);
	g_assert_cmpfloat_with_epsilon (fabsf (up[2]), sinf (0.2f), 0.01f);
	turn[0] = 0.0f;
	turn[3] = 1.0f;
	lrg_entity3d_set_rotation (road.entity, turn);
	lrg_vehicle_camera_set_cockpit_offset (camera, -0.35f, 1.1f, 0.2f);
	g_object_set (road.is, "throttle", 1.0f, NULL);
	play (&road, 300);
	lrg_vehicle_camera_update (camera, STEP);
	get_view (camera, at, to, up);
	lrg_entity3d_get_world_position (road.entity, car);
	g_assert_cmpfloat (get_number (&road, "speed"), >, 10.0f);
	g_assert_cmpfloat_with_epsilon (at[0] - car[0], 0.2f, 0.1f);
	g_assert_cmpfloat_with_epsilon (at[2] - car[2], -0.35f, 0.1f);
	g_assert_cmpfloat (to[0], >, at[0] + 40.0f);

	/* gone: it stands upright and still */
	g_object_unref (road.world);
	g_assert_null (lrg_vehicle_camera_get_entity (camera));
	lrg_vehicle_camera_update (camera, STEP);
}

/* Made by code and not by a level: a surface under a vehicle, and a vehicle in no world. */
static void
test_made (void)
{
	g_autoptr(LrgMotorVehicleComponent) is = lrg_motor_vehicle_component_new ();
	g_autoptr(LrgDriveSurfaceComponent) surface = lrg_drive_surface_component_new ();
	Road                                road;
	gfloat                              friction, firm;

	g_object_get (surface, "friction", &friction, "firm", &firm, NULL);
	g_assert_cmpfloat (friction, ==, 1.0f);
	g_assert_cmpfloat (firm, ==, 0.0f);
	/* in no world it has no vehicle, and asks for none */
	g_assert_null (lrg_motor_vehicle_component_get_vehicle (is));

	open_road (&road, TRUE);
	lrg_entity3d_remove_component (road.ground, lrg_entity3d_get_component (road.ground, LRG_TYPE_DRIVE_SURFACE_COMPONENT));
	g_object_set (surface, "friction", 0.4f, "firm", 1.0f, NULL);
	lrg_entity3d_add_component (road.ground, LRG_COMPONENT (surface));
	play (&road, 60);
	{
		LrgMotorGround ground;

		g_assert_true (lrg_motor_vehicle_get_ground (lrg_motor_vehicle_component_get_vehicle (road.is), 0, 0, &ground));
		g_assert_cmpfloat_with_epsilon (ground.friction, 0.4, 1e-6);
		g_assert_cmpfloat (ground.firm, ==, 1.0);
	}
	g_object_unref (road.world);
}

int
main (int    argc,
      char **argv)
{
	int failed;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));

	g_test_add_func ("/motor-vehicle-level/drives", test_drives);
	g_test_add_func ("/motor-vehicle-level/systems", test_systems);
	g_test_add_func ("/motor-vehicle-level/surface", test_surface);
	g_test_add_func ("/motor-vehicle-level/aids", test_aids);
	g_test_add_func ("/motor-vehicle-level/made", test_made);
	g_test_add_func ("/motor-vehicle-level/body", test_body);
	g_test_add_func ("/motor-vehicle-level/state", test_state);
	g_test_add_func ("/motor-vehicle-level/save", test_save);
	g_test_add_func ("/motor-vehicle-level/file", test_file);
	g_test_add_func ("/motor-vehicle-level/start", test_start);

	g_test_add_func ("/motor-vehicle-level/shipped", test_shipped);

	g_test_add_func ("/motor-vehicle-level/hands", test_hands);
	g_test_add_func ("/motor-vehicle-level/water-and-chains", test_water_and_chains);
	g_test_add_func ("/motor-vehicle-level/controller", test_controller);
	g_test_add_func ("/motor-vehicle-level/camera", test_camera);

	failed = g_test_run ();
	lrg_engine_shutdown (lrg_engine_get_default ());
	return failed;
}
