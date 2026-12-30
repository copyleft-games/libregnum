/* test-car-glass.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * car-glass3d: a pane that finds out how it lies, the panes and wiper arms of a vehicle with
 * and without its system, and what is seen of it.
 */

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)
#define W    320
#define H    240

static GrlWindow *window = NULL;

static const gchar car[] =
	"name: Glass car\n"
	"mass: 1200\n"
	"center: [0, 0.5, 0]\n"
	"gearbox: {kind: automatic}\n"
	"axles:\n"
	"  - {along: 1.3, driven: true}\n"
	"  - {along: -1.3}\n"
	"glass:\n"
	"  windscreen: {width: 1.4, height: 0.8, top: 1}\n"
	"  rear: {width: 1.2, height: 0.5}\n"
	"  wipers:\n"
	"    - {pivot: [-0.6, -0.05], blade: [0.17, 0.60], park: 5, sweep: 85}\n"
	"    - {pivot: [-0.05, 0], blade: [0.14, 0.50], park: 5, sweep: 85}\n";

/* The panes are boxes: 7 mm thick, the windscreen leans back by 60 degrees. */
static const gchar level[] =
	"type: level\n"
	"name: road\n"
	"nodes:\n"
	"  - name: Ground\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    physics: {body: static, shapes: [{kind: box, half_extents: [100, 0.5, 100]}]}\n"
	"  - name: Car\n"
	"    transform: {rotation: [0, 0.6, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 1200}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.8}}\n"
	"      - {type: motor-vehicle3d, props: {air-temperature: 283}}\n"
	"    children:\n"
	"      - name: windscreen\n"
	"        transform: {location: [0.7, 1.2, 0], rotation: [0, 0, 1.0471976]}\n"
	"        visual: {kind: primitive, primitive: cube, params: {size_x: 0.007, size_y: 0.8, size_z: 1.4}}\n"
	"        components:\n"
	"          - {type: car-glass3d, props: {pane: windscreen, wipers: arm-left arm-right}}\n"
	"      - name: rear\n"
	"        transform: {location: [-1.8, 1.2, 0]}\n"
	"        visual: {kind: primitive, primitive: cube, params: {size_x: 0.007, size_y: 0.5, size_z: 1.2}}\n"
	"        components:\n"
	"          - {type: car-glass3d, props: {pane: rear}}\n"
	"      - name: left\n"
	"        transform: {location: [0, 1.2, -0.7]}\n"
	"        visual: {kind: primitive, primitive: cube, params: {size_x: 1.0, size_y: 0.4, size_z: 0.007}}\n"
	"        components:\n"
	"          - {type: car-glass3d, props: {pane: left}}\n"
	"      - name: right\n"
	"        transform: {location: [0, 1.2, 0.7]}\n"
	"        visual: {kind: primitive, primitive: cube, params: {size_x: 1.0, size_y: 0.4, size_z: 0.007}}\n"
	"        components:\n"
	"          - {type: car-glass3d, props: {pane: right}}\n"
	"      - {name: arm-left, transform: {location: [0.9, 1.0, -0.6], rotation: [0, 0, -0.52]}}\n"
	"      - {name: arm-right, transform: {location: [0.9, 1.0, -0.05], rotation: [0, 0, -0.52]}}\n";

typedef struct
{
	LrgWorld3D               *world;
	LrgEntity3D              *entity;
	LrgMotorVehicleComponent *is;
	LrgCarGlassComponent     *panes[4];
} Road;

static LrgCarGlassComponent *
find_pane (LrgWorld3D  *world,
           const gchar *name)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return (LrgCarGlassComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_CAR_GLASS_COMPONENT);
}

static void
open_road (Road *road)
{
	static const gchar *const     names[4] = { "windscreen", "rear", "left", "right" };
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, level, -1, &error);
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	guint                         i;

	g_assert_no_error (error);
	road->world = lrg_world3d_new ();
	(void) lrg_world3d_ensure_physics (road->world);
	g_assert_true (lrg_level_instantiate_3d (from, road->world, NULL, &error));
	g_assert_no_error (error);
	road->entity = lrg_world3d_find_by_name (road->world, "Car");
	road->is = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (road->entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	def = lrg_motor_vehicle_def_new_from_data (car, -1, NULL, &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_component_set_def (road->is, def);
	for (i = 0; i < 4; i++)
	{
		road->panes[i] = find_pane (road->world, names[i]);
		g_assert_nonnull (road->panes[i]);
	}
	g_object_set (road->is, "brake", 1.0f, NULL);
}

static void
play (Road *road,
      guint steps)
{
	while (steps-- > 0)
		lrg_world3d_step (road->world, STEP);
}

static void
turn_glass (Road     *road,
            gboolean  on)
{
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (road->entity)), LRG_VEHICLE_SYSTEM_GLASS,
	                         on ? LRG_SUBSTANCE_SWITCH_ON : LRG_SUBSTANCE_SWITCH_OFF);
}

/* A window of a house: no vehicle anywhere. */
static LrgWorld3D *
open_house (const gchar *props,
            const gchar *more)
{
	g_autofree gchar *text = g_strdup_printf ("type: level\nname: house\nnodes:\n"
	                                          "  - name: Sun\n    transform: {rotation: [-1, 0.4, 0]}\n"
	                                          "    visual: {kind: light, params: {light_type: directional, intensity: 1.0}}\n"
	                                          "  - name: Window\n    transform: {location: [0, 1.5, 0], rotation: [0, 0.5, 0]}\n"
	                                          "    visual: {kind: primitive, primitive: cube, params: {size_x: 1.2, size_y: 0.9, size_z: 0.006}}\n"
	                                          "    components:\n      - {type: car-glass3d, props: {%s}}\n%s", props, more);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d (from, world, NULL, &error));
	g_assert_no_error (error);
	return world;
}

/* ==========================================================================
 * A pane of its own
 * ========================================================================== */

static void
test_own (void)
{
	g_autoptr(LrgCarGlassComponent) bare = lrg_car_glass_component_new ();
	g_autoptr(LrgWorld3D)           world = open_house ("inside-humidity: 0.9, inside-temperature: 24, wire-watts: 120", "");
	LrgCarGlassComponent           *is = find_pane (world, "Window");
	LrgGlassPane                   *pane;
	LrgGlassSpec                    spec;
	gfloat                          point[3], temperature, humidity, watts;
	gdouble                         x, y;
	gboolean                        flip;
	LrgGlassPlace                   place;
	guint                           i;

	/* without an entity it has no answer, and no harm is done */
	g_assert_null (lrg_car_glass_component_get_pane (bare));
	g_assert_false (lrg_car_glass_component_get_point (bare, 0.0, 0.0, point));
	g_assert_false (lrg_car_glass_component_find_point (bare, point, &x, &y));
	g_assert_cmpfloat (lrg_car_glass_component_get_wiper_angle (bare, 99), ==, 0.0);

	g_object_get (is, "pane", &place, "inside-temperature", &temperature, "inside-humidity", &humidity, "wire-watts", &watts, "flip", &flip, NULL);
	g_assert_cmpint (place, ==, LRG_GLASS_PLACE_OWN);
	g_assert_cmpfloat_with_epsilon (temperature, 24.0f, 1e-5);
	g_assert_cmpfloat_with_epsilon (humidity, 0.9f, 1e-5);
	g_assert_cmpfloat_with_epsilon (watts, 120.0f, 1e-5);
	g_assert_false (flip);

	for (i = 0; i < 1200; i++)
		lrg_world3d_step (world, STEP);
	pane = lrg_car_glass_component_get_pane (is);
	g_assert_nonnull (pane);
	lrg_glass_pane_get_spec (pane, &spec);
	g_assert_cmpfloat_with_epsilon (spec.width, 1.2, 1e-4);
	g_assert_cmpfloat_with_epsilon (spec.height, 0.9, 1e-4);
	g_assert_cmpfloat_with_epsilon (spec.top, 1.0, 1e-3);
	g_assert_cmpfloat_with_epsilon (spec.tilt, 0.5 * G_PI, 1e-3);
	g_assert_cmpuint (spec.wires, ==, 8);

	/* a point and back, and out is +Z of it: from inside, right is its -X */
	g_assert_true (lrg_car_glass_component_get_point (is, 0.3, 0.2, point));
	g_assert_true (lrg_car_glass_component_find_point (is, point, &x, &y));
	g_assert_cmpfloat_with_epsilon (x, 0.3, 1e-4);
	g_assert_cmpfloat_with_epsilon (y, 0.2, 1e-4);
	g_assert_cmpfloat_with_epsilon (point[0], -0.3 * cos (0.5), 1e-3);
	g_assert_cmpfloat_with_epsilon (point[1], 1.05 + 0.2, 1e-3);
	g_assert_cmpfloat_with_epsilon (point[2], 0.3 * sin (0.5), 1e-3);
	g_assert_true (lrg_car_glass_component_get_point (is, 0.7, 0.2, point));
	g_assert_false (lrg_car_glass_component_find_point (is, point, NULL, NULL));
	/* the other side is out */
	g_object_set (is, "flip", TRUE, NULL);
	g_assert_true (lrg_car_glass_component_get_point (is, 0.3, 0.2, point));
	g_assert_cmpfloat_with_epsilon (point[0], 0.3 * cos (0.5), 1e-3);
}

/* A humid room behind cold glass: it fogs, and dry air clears it.  The weather is the one
 * that a level without life3d has, 20 degrees. */
static void
test_room (void)
{
	g_autoptr(LrgWorld3D) world = open_house ("inside-humidity: 0.9, inside-temperature: 32", "");
	LrgCarGlassComponent *is = find_pane (world, "Window");
	gdouble               fog;
	guint                 i;

	for (i = 0; i < 1800; i++)
		lrg_world3d_step (world, STEP);
	fog = lrg_glass_pane_get_total (lrg_car_glass_component_get_pane (is), LRG_GLASS_LAYER_FOG);
	g_test_message ("%.2f g of fog", 1000.0 * fog);
	g_assert_cmpfloat (fog, >, 1e-4);
	g_object_set (is, "inside-humidity", 0.1f, NULL);
	for (i = 0; i < 7200; i++)
		lrg_world3d_step (world, STEP);
	g_assert_cmpfloat (lrg_glass_pane_get_total (lrg_car_glass_component_get_pane (is), LRG_GLASS_LAYER_FOG), <, 0.7 * fog);
}

/* ==========================================================================
 * On a vehicle
 * ========================================================================== */

/* How far an arm has turned from where it stood, about its own +Y. */
static gdouble
get_turn (LrgEntity3D  *arm,
          const gfloat *rest)
{
	gfloat now[4], back[4], turn[4];

	lrg_entity3d_get_rotation (arm, now);
	back[0] = -rest[0];
	back[1] = -rest[1];
	back[2] = -rest[2];
	back[3] = rest[3];
	lrg_math3d_quat_multiply (back, now, turn);
	g_assert_cmpfloat (fabsf (turn[0]) + fabsf (turn[2]), <, 1e-4);
	return -2.0 * atan2 ((gdouble) turn[1], (gdouble) turn[3]);
}

/* Without the system there is no pane, but arms that sweep. */
static void
test_stand_in (void)
{
	Road         road;
	LrgEntity3D *arm;
	gfloat       rest[4];
	gdouble      most = 0.0;
	guint        i;

	open_road (&road);
	arm = lrg_world3d_find_by_name (road.world, "arm-left");
	lrg_entity3d_get_rotation (arm, rest);
	play (&road, 30);
	for (i = 0; i < 4; i++)
		g_assert_null (lrg_car_glass_component_get_pane (road.panes[i]));
	g_assert_cmpfloat (fabs (get_turn (arm, rest)), <, 1e-4);
	g_object_set (road.is, "wipers", 2, NULL);
	for (i = 0; i < 240; i++)
	{
		play (&road, 1);
		most = MAX (most, get_turn (arm, rest));
		g_assert_cmpfloat (get_turn (arm, rest), >, -1e-4);
		g_assert_cmpfloat_with_epsilon (get_turn (arm, rest), lrg_car_glass_component_get_wiper_angle (road.panes[0], 0), 1e-3);
	}
	/* 85 degrees up the glass and no further */
	g_test_message ("an arm turns by %.1f degrees", most * 180.0 / G_PI);
	g_assert_cmpfloat_with_epsilon (most, 85.0 * G_PI / 180.0, 0.05);
	/* it goes home when it is switched off, and stands still without ignition */
	g_object_set (road.is, "wipers", 0, NULL);
	play (&road, 400);
	g_assert_cmpfloat (fabs (get_turn (arm, rest)), <, 1e-3);
	g_object_set (road.is, "wipers", 3, "ignition", FALSE, NULL);
	play (&road, 60);
	/* the pane may hear of the key one step later than of the switch */
	g_assert_cmpfloat (fabs (get_turn (arm, rest)), <, 0.01);
	g_object_unref (road.world);
}

static void
test_vehicle (void)
{
	static const LrgCarPane which[4] = { LRG_CAR_PANE_WINDSCREEN, LRG_CAR_PANE_REAR, LRG_CAR_PANE_LEFT, LRG_CAR_PANE_RIGHT };
	Road                    road;
	LrgCarGlass            *glass;
	LrgWiper               *wiper;
	LrgWiperSpec            arms;
	LrgEntity3D            *arm;
	LrgGlassPane           *pane;
	gfloat                  rest[4], point[3], at[3];
	gdouble                 x, y, water;
	guint                   i;

	open_road (&road);
	arm = lrg_world3d_find_by_name (road.world, "arm-right");
	lrg_entity3d_get_rotation (arm, rest);
	turn_glass (&road, TRUE);
	play (&road, 3);
	glass = (LrgCarGlass *) lrg_motor_vehicle_component_get_system (road.is, "glass");
	g_assert_nonnull (glass);
	for (i = 0; i < 4; i++)
	{
		g_assert_nonnull (lrg_car_glass_component_get_pane (road.panes[i]));
		g_assert_true (lrg_car_glass_component_get_pane (road.panes[i]) == lrg_car_glass_get_pane (glass, which[i]));
	}

	/* right is right for who looks out of it: +Z, -Z, front of the left side, back of the right one */
	for (i = 0; i < 4; i++)
	{
		static const gfloat along[4][3] = { { 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, -1.0f }, { 1.0f, 0.0f, 0.0f }, { -1.0f, 0.0f, 0.0f } };
		gfloat              zero[3], turned[3], m[16];

		g_assert_true (lrg_car_glass_component_get_point (road.panes[i], 0.0, 0.2, zero));
		g_assert_true (lrg_car_glass_component_get_point (road.panes[i], 0.3, 0.2, point));
		lrg_entity3d_get_world_matrix (road.entity, m);
		lrg_math3d_transform_direction (m, along[i], turned);
		g_assert_cmpfloat ((point[0] - zero[0]) * turned[0] + (point[1] - zero[1]) * turned[1] + (point[2] - zero[2]) * turned[2], >, 0.2f);
		g_assert_true (lrg_car_glass_component_find_point (road.panes[i], point, &x, &y));
		g_assert_cmpfloat_with_epsilon (x, 0.3, 1e-3);
		g_assert_cmpfloat_with_epsilon (y, 0.2, 1e-3);
	}
	/* the grid is as large as the file says, the mesh as it is: 0.6 m of 1.2 m are half of 1.2 */
	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (road.panes[1])), at);
	g_assert_true (lrg_car_glass_component_find_point (road.panes[1], at, &x, &y));
	g_assert_cmpfloat_with_epsilon (x, 0.0, 1e-3);
	g_assert_cmpfloat_with_epsilon (y, 0.25, 1e-3);

	/* 36 mm an hour are 0.01 kg/m2 in a second on level ground: the unit of the weather is m/s */
	pane = lrg_car_glass_get_pane (glass, LRG_CAR_PANE_WINDSCREEN);
	g_object_set (road.is, "rain", 36.0f, NULL);
	play (&road, 135);
	water = lrg_glass_pane_get_total (pane, LRG_GLASS_LAYER_WATER);
	g_test_message ("%.1f g of rain on the windscreen after 2 s", 1000.0 * water);
	g_assert_cmpfloat (water, >, 0.007);
	g_assert_cmpfloat (water, <, 0.025);

	/* who draws it sees by a number that there is something new */
	i = lrg_glass_pane_get_revision (pane);
	lrg_glass_pane_add (pane, LRG_GLASS_LAYER_DIRT, 0.001);
	g_assert_cmpuint (lrg_glass_pane_get_revision (pane), !=, i);

	/* the arms are those of the system */
	g_object_set (road.is, "wipers", 3, NULL);
	wiper = lrg_car_glass_get_wiper (glass);
	lrg_wiper_get_spec (wiper, &arms);
	for (i = 0; i < 90; i++)
	{
		const gdouble was = lrg_wiper_get_angle (wiper, 1) - arms.arms[1].park;

		/* the entities of a vehicle may step before it does: then they are a step behind */
		play (&road, 1);
		if (fabs (get_turn (arm, rest) - was) > 1e-3)
			g_assert_cmpfloat_with_epsilon (get_turn (arm, rest), lrg_wiper_get_angle (wiper, 1) - arms.arms[1].park, 1e-3);
	}
	/* between two steps the arm stands between them */
	lrg_component_late_update (LRG_COMPONENT (road.panes[0]), 0.5f * STEP);
	g_assert_cmpfloat (get_turn (arm, rest), >=, 0.0);

	/* gone with the switch, and there again with the stand-in */
	turn_glass (&road, FALSE);
	play (&road, 20);
	g_assert_null (lrg_car_glass_component_get_pane (road.panes[0]));
	/* another set of arms lets go of the first */
	g_object_set (road.panes[0], "wipers", "nobody arm-left", NULL);
	g_assert_cmpfloat (fabs (get_turn (arm, rest)), <, 1e-4);
	play (&road, 20);
	g_assert_cmpfloat (fabs (get_turn (arm, rest)), <, 1e-4);
	/* an arm that is taken away is no harm */
	(void) lrg_world3d_remove_entity (road.world, lrg_world3d_find_by_name (road.world, "arm-left"));
	play (&road, 20);
	g_object_unref (road.world);
}

/* Water in the tank goes down with the washer, and wiping follows. */
static void
test_washer (void)
{
	Road         road;
	LrgCarGlass *glass;
	gdouble      full;

	open_road (&road);
	turn_glass (&road, TRUE);
	play (&road, 3);
	glass = (LrgCarGlass *) lrg_motor_vehicle_component_get_system (road.is, "glass");
	full = lrg_car_glass_get_washer (glass);
	g_assert_cmpfloat (full, >, 0.5);
	g_object_set (road.is, "washer", TRUE, NULL);
	play (&road, 60);
	g_assert_cmpfloat (lrg_car_glass_get_washer (glass), <, full - 0.005);
	g_assert_cmpfloat (lrg_car_glass_component_get_wiper_angle (road.panes[0], 0), >, 0.05);
	g_object_unref (road.world);
}

/* A number that cannot be is named, and nothing is made. */
static void
test_wrong (void)
{
	g_autoptr(GError) error = NULL;
	LrgCarGlassSpec   spec;

	g_assert_true (lrg_car_glass_spec_init (&spec, 1.4));
	g_assert_true (lrg_car_glass_spec_check (&spec, &error));
	g_assert_no_error (error);
	spec.tank = -1.0;
	g_assert_false (lrg_car_glass_spec_check (&spec, &error));
	g_assert_error (error, LRG_GLASS_ERROR, LRG_GLASS_ERROR_VALUE);
	g_assert_null (lrg_car_glass_new (&spec, 280.0, NULL));
	g_assert_false (lrg_car_glass_spec_init (&spec, 0.0));
}

/* ==========================================================================
 * What is seen
 * ========================================================================== */

/* The mean of the pixels about the middle, 0 to 255, and how much they differ. */
static gdouble
draw (LrgWorld3D         *world,
      LrgWorld3DRenderer *renderer,
      LrgCamera3D        *camera,
      gdouble            *spread)
{
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new (W, H);
	guint8                     *data;
	gdouble                     sum = 0.0, squares = 0.0;
	const gdouble               n = 80.0 * 60.0;
	gint                        x, y;

	lrg_world3d_renderer_render (renderer, world, camera, target, W, H);
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (target);
	data = rlReadScreenPixels (W, H);
	grl_render_texture_end (target);
	for (y = H / 2 - 30; y < H / 2 + 30; y++)
		for (x = W / 2 - 40; x < W / 2 + 40; x++)
		{
			const gdouble v = (data[4 * (y * W + x)] + data[4 * (y * W + x) + 1] + data[4 * (y * W + x) + 2]) / 3.0;

			sum += v;
			squares += v * v;
		}
	MemFree (data);
	sum /= n;
	if (spread != NULL)
		*spread = sqrt (MAX (squares / n - sum * sum, 0.0));
	return sum;
}

static void
clean (LrgGlassPane *pane)
{
	guint i;

	for (i = 0; i < LRG_GLASS_LAYER_LAST; i++)
		lrg_glass_pane_add (pane, (LrgGlassLayer) i, -1000.0);
}

/* A clear pane is not seen at all; fog is a white one, frost a rough one; both from both
 * sides, and rain makes a picture of what is behind it. */
static void
test_seen (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	LrgCarGlassComponent         *is;
	LrgGlassPane                 *pane;
	guint                         side;

	if (window == NULL)
	{
		g_test_skip ("no window");
		return;
	}
	/* a box behind it on both sides, to have something to see through it; the visual of the
	 * pane itself is not glass, so it is hidden */
	world = open_house ("inside-humidity: 0.3",
	                    "  - name: Behind\n    transform: {location: [-1.4, 1.5, -2.6]}\n"
	                    "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.5, size_y: 0.5, size_z: 0.5}}\n"
	                    "  - name: Before\n    transform: {location: [1.4, 1.5, 2.6]}\n"
	                    "    visual: {kind: primitive, primitive: cube, params: {size_x: 0.5, size_y: 0.5, size_z: 0.5}}\n");
	is = find_pane (world, "Window");
	lrg_world3d_step (world, STEP);
	pane = lrg_car_glass_component_get_pane (is);
	g_assert_nonnull (pane);
	lrg_component_set_enabled (lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (is)), LRG_TYPE_MESH_RENDERER_COMPONENT), FALSE);
	renderer = lrg_world3d_renderer_new ();
	camera = lrg_camera3d_new ();
	lrg_camera3d_set_target_xyz (camera, 0.0f, 1.5f, 0.0f);
	lrg_camera3d_set_fovy (camera, 40.0f);
	for (side = 0; side < 2; side++)
	{
		const gfloat s = side == 0 ? 1.4f : -1.4f;
		gdouble      clear, foggy, wet, rough[3];

		lrg_camera3d_set_position_xyz (camera, s * sinf (0.5f), 1.5f, s * cosf (0.5f));
		clean (pane);
		(void) draw (world, renderer, camera, NULL);
		clear = draw (world, renderer, camera, &rough[0]);
		lrg_glass_pane_add (pane, LRG_GLASS_LAYER_FOG, 0.03);
		foggy = draw (world, renderer, camera, &rough[1]);
		clean (pane);
		lrg_glass_pane_add (pane, LRG_GLASS_LAYER_WATER, 0.05);
		wet = draw (world, renderer, camera, &rough[2]);
		g_test_message ("%s: clear %.1f (%.2f), fog %.1f (%.2f), rain %.1f (%.2f)", side == 0 ? "outside" : "inside", clear, rough[0], foggy, rough[1], wet, rough[2]);
		/* behind fog there is little to see, and drops show another part of it */
		g_assert_cmpfloat (rough[1], <, 0.3 * rough[0]);
		g_assert_cmpfloat (fabs (foggy - clear), >, 5.0);
		g_assert_cmpfloat (fabs (wet - clear) + fabs (rough[2] - rough[0]), >, 3.0);
	}
	lrg_world3d_renderer_release (renderer);
}

int
main (int    argc,
      char **argv)
{
	int failed;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	if (g_getenv ("DISPLAY") != NULL)
	{
		SetTraceLogLevel (LOG_WARNING);
		window = grl_window_new (W, H, "glass");
		if (!IsWindowReady ())
			g_clear_object (&window);
	}

	g_test_add_func ("/car-glass/own", test_own);
	g_test_add_func ("/car-glass/room", test_room);
	g_test_add_func ("/car-glass/stand-in", test_stand_in);
	g_test_add_func ("/car-glass/vehicle", test_vehicle);
	g_test_add_func ("/car-glass/washer", test_washer);
	g_test_add_func ("/car-glass/wrong", test_wrong);
	g_test_add_func ("/car-glass/seen", test_seen);

	failed = g_test_run ();
	g_clear_object (&window);
	lrg_engine_shutdown (lrg_engine_get_default ());
	return failed;
}
