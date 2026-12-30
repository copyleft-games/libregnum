/* test-car-exhaust.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What comes out of a pipe beside what chemistry and the guidebooks say, and a car that
 * runs in a closed garage.
 */

#include "lrg-test-car.h"

#include <raylib.h>
#include <rlgl.h>

static GrlWindow *window;

/* A common petrol engine that idles: 0.8 l/h. */
static LrgCarExhaustInput
idling (void)
{
	LrgCarExhaustInput in = { FALSE, TRUE, 0.8 * 0.745 / 3600.0, 2200.0, 0.15, 90.0, 0.0, 0.0, 20.0, 0.6 };

	return in;
}

static void
test_chemistry (void)
{
	LrgCarExhaustInput in = idling ();
	LrgCarExhaust      out;
	gdouble            carbon, fuel = in.fuel;
	guint              i;

	lrg_car_exhaust_find (&in, &out);
	/* 2.3 kg of carbon dioxide for a litre of petrol, as every table has it */
	g_test_message ("a litre of petrol: %.2f kg of CO2, %.2f of water; %.1f g/s at %.0f °C", out.carbon_dioxide / fuel * 0.745, out.water / fuel * 0.745, out.flow * 1e3, out.temperature);
	g_assert_cmpfloat_with_epsilon (out.carbon_dioxide / fuel * 0.745, 2.35, 0.05);
	g_assert_cmpfloat_with_epsilon (out.flow / fuel - 1.0, 14.6, 0.2);
	g_assert_cmpfloat (out.temperature, >, 35.0);
	g_assert_cmpfloat (out.temperature, <, 130.0);
	for (i = 0; i < 16; i++)
	{
		in = idling ();
		in.diesel = (i & 1u) != 0;
		in.treated = (i & 2u) != 0;
		in.coolant = (i & 4u) != 0 ? 90.0 : 0.0;
		in.worn = (i & 8u) != 0 ? 1.0 : 0.0;
		lrg_car_exhaust_find (&in, &out);
		/* no carbon is lost, and what came in goes out */
		carbon = out.carbon_dioxide * 12.011 / 44.01 + out.carbon_monoxide * 12.011 / 28.01;
		g_assert_cmpfloat_with_epsilon (carbon / fuel, 12.011 / 13.876, 1e-9);
		g_assert_cmpfloat_with_epsilon ((out.carbon_dioxide + out.carbon_monoxide + out.water - out.oxygen) / fuel, 1.0, 2e-3);
	}
	/* EMEP/EEA: 84.7 g of CO by kg of petrol, 3.33 of diesel, which gives 1.1 g of soot */
	in = idling ();
	in.treated = FALSE;
	lrg_car_exhaust_find (&in, &out);
	g_assert_cmpfloat_with_epsilon (out.carbon_monoxide / fuel, 0.0847, 1e-6);
	in.diesel = TRUE;
	lrg_car_exhaust_find (&in, &out);
	g_assert_cmpfloat_with_epsilon (out.carbon_monoxide / fuel, 0.00333, 1e-6);
	g_assert_cmpfloat_with_epsilon (out.soot / fuel, 0.0011, 1e-6);
	/* on a motorway: 7 l/100 km at 120 km/h */
	in = idling ();
	in.fuel = 1.74e-3;
	in.heat = 24000.0;
	in.load = 0.5;
	lrg_car_exhaust_find (&in, &out);
	g_test_message ("motorway: %.0f °C at the end of the pipe", out.temperature);
	g_assert_cmpfloat (out.temperature, >, 200.0);
	g_assert_cmpfloat (out.temperature, <, 450.0);
	in.fuel = 0.0;
	lrg_car_exhaust_find (&in, &out);
	g_assert_cmpfloat (out.flow, ==, 0.0);
	g_assert_cmpfloat (out.temperature, ==, 20.0);
}

static void
test_looks (void)
{
	const gdouble      outside[] = { 30.0, 20.0, 10.0, 5.0, 0.0, -10.0 };
	LrgCarExhaustInput in = idling ();
	LrgCarExhaust      out;
	gdouble            was = -1.0;
	guint              i;

	for (i = 0; i < G_N_ELEMENTS (outside); i++)
	{
		in.outside = outside[i];
		lrg_car_exhaust_find (&in, &out);
		g_test_message ("%.0f °C outside: white %.2f", outside[i], out.vapour);
		g_assert_cmpfloat (out.vapour, >=, was);
		was = out.vapour;
		if (outside[i] >= 20.0)
			g_assert_cmpfloat (out.vapour, <, 0.05);
		if (outside[i] <= -10.0)
			g_assert_cmpfloat (out.vapour, >, 0.4);
	}
	/* a broken gasket is seen on a warm day */
	in = idling ();
	in.outside = 30.0;
	in.coolant_burnt = 5e-4;
	lrg_car_exhaust_find (&in, &out);
	g_assert_cmpfloat (out.vapour, >=, 0.5);
	/* an old diesel that has to work is black, one with a filter is not */
	in = idling ();
	in.diesel = TRUE;
	in.treated = FALSE;
	in.fuel = 6e-3;
	in.heat = 80e3;
	in.load = 1.0;
	lrg_car_exhaust_find (&in, &out);
	g_assert_cmpfloat (out.dark, >, 0.8);
	in.load = 0.2;
	lrg_car_exhaust_find (&in, &out);
	g_test_message ("old diesel, little load: %.2f", out.dark);
	g_assert_cmpfloat (out.dark, <, 0.1);
	in.load = 1.0;
	in.treated = TRUE;
	lrg_car_exhaust_find (&in, &out);
	g_assert_cmpfloat (out.dark, <, 0.05);
	in = idling ();
	in.worn = 1.0;
	lrg_car_exhaust_find (&in, &out);
	g_assert_cmpfloat (out.blue, ==, 1.0);
}

static void
test_wild (void)
{
	g_autoptr(GRand) dice = g_rand_new_with_seed (77);
	guint            i;

	for (i = 0; i < 50000; i++)
	{
		LrgCarExhaustInput in;
		LrgCarExhaust      out;

		in.diesel = g_rand_boolean (dice);
		in.treated = g_rand_boolean (dice);
		in.fuel = i % 31 == 0 ? NAN : g_rand_double_range (dice, -1e-3, 0.05);
		in.heat = i % 37 == 0 ? INFINITY : g_rand_double_range (dice, -1e3, 1e6);
		in.load = g_rand_double_range (dice, -1.0, 2.0);
		in.coolant = g_rand_double_range (dice, -100.0, 300.0);
		in.worn = g_rand_double_range (dice, -1.0, 2.0);
		in.coolant_burnt = i % 41 == 0 ? NAN : g_rand_double_range (dice, -0.01, 0.01);
		in.outside = g_rand_double_range (dice, -100.0, 100.0);
		in.humidity = g_rand_double_range (dice, -1.0, 2.0);
		lrg_car_exhaust_find (&in, &out);
		g_assert_true (isfinite (out.flow) && out.flow >= 0.0 && isfinite (out.heat) && out.heat >= 0.0 && isfinite (out.temperature) && out.temperature <= 900.0);
		g_assert_true (out.vapour >= 0.0 && out.vapour <= 1.0 && out.dark >= 0.0 && out.dark <= 1.0 && out.blue >= 0.0 && out.blue <= 1.0);
		g_assert_true (out.carbon_dioxide >= 0.0 && out.carbon_monoxide >= 0.0 && out.oxygen >= 0.0 && out.soot >= 0.0);
	}
}

/* ==========================================================================
 * At a car
 * ========================================================================== */

/* 7 x 2.75 x 4 m inside: 77 m3 */
#define BOX(name, x, y, z, hx, hy, hz) \
	"  - name: " name "\n    transform: {location: [" #x ", " #y ", " #z "]}\n    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: static}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: " #hx ", half-extent-y: " #hy ", half-extent-z: " #hz "}}\n" \
	"      - {type: air-surface3d, props: {material: concrete}}\n"

static const gchar garage[] =
	BOX ("Ground", 0, -0.25, 0, 40, 0.25, 40)
	BOX ("Roof", 0, 2.875, 0, 3.75, 0.125, 2.25)
	BOX ("North", 0, 1.375, -2.125, 3.75, 1.375, 0.125)
	BOX ("South", 0, 1.375, 2.125, 3.75, 1.375, 0.125)
	BOX ("West", -3.625, 1.375, 0, 0.125, 1.375, 2.0)
	BOX ("East", 3.625, 1.375, 0, 0.125, 1.375, 2.0)
	"  - name: Air\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: air-flow3d, props: {size-x: 12, size-y: 5, size-z: 8%s}}\n";

static const gchar road[] =
	BOX ("Ground", 0, -0.25, 0, 400, 0.25, 400)
	"  - name: Sun\n"
	"    transform: {rotation: [-1, 0.4, 0]}\n"
	"    visual: {kind: light, params: {light_type: directional, intensity: 1.0}}\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -0.05, 0]}\n"
	"    visual: {kind: primitive, primitive: cube, params: {size_x: 300, size_y: 0.1, size_z: 300}}\n";

static const gchar car_text[] =
	"  - name: Car\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 1200}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.4, half-extent-z: 0.8, offset-y: 0.8}}\n"
	"      - {type: motor-vehicle3d, props: {systems: simple}}\n"
	"      - {type: material-parts3d, props: {parts: \"mechanical-wear, cooling\"}}\n"
	"    children:\n"
	"      - name: Pipe\n"
	"        transform: {location: [-2.1, 0.3, 0.5]}\n"
	"        components:\n"
	"          - {type: car-exhaust3d%s}\n";

typedef struct
{
	TestCar                 car;
	LrgCarExhaustComponent *pipe;
} Case;

static void
open_case (Case        *of,
           const gchar *place,
           const gchar *props,
           const gchar *engine)
{
	g_autofree gchar             *with = g_strdup_printf (car_text, props);
	g_autofree gchar             *yaml = g_strconcat ("type: level\nname: place\nnodes:\n", place, with, NULL);
	g_autofree gchar             *text = g_strdup_printf ("mass: 1200\ncenter: [0.2, 0.5, 0]\ntank: 45\n%s\naxles: [{along: 1.3, driven: true, steer: 0.6}, {along: -1.3}]\n", engine);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, yaml, -1, &error);
	g_autoptr(LrgMotorVehicleDef) def = NULL;

	g_assert_no_error (error);
	memset (of, 0, sizeof *of);
	of->car.world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (of->car.world);
	g_assert_true (lrg_level_instantiate_3d (from, of->car.world, NULL, &error));
	g_assert_no_error (error);
	of->car.entity = lrg_world3d_find_by_name (of->car.world, "Car");
	of->car.is = (LrgMotorVehicleComponent *) lrg_entity3d_get_component (of->car.entity, LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	of->pipe = (LrgCarExhaustComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (of->car.world, "Pipe"), LRG_TYPE_CAR_EXHAUST_COMPONENT);
	g_assert_nonnull (of->pipe);
	def = lrg_motor_vehicle_def_new_from_data (text, -1, NULL, &error);
	g_assert_no_error (error);
	lrg_motor_vehicle_component_set_def (of->car.is, def);
	of->car.vehicle = lrg_motor_vehicle_component_get_vehicle (of->car.is);
}

static guint
count (Case *of)
{
	return lrg_particle_system_get_active_count (lrg_car_exhaust_component_get_system (of->pipe));
}

/* Two minutes in a closed garage. */
static void
test_garage (void)
{
	guint k;

	for (k = 0; k < 2; k++)
	{
		g_autofree gchar *place = g_strdup_printf (garage, k == 0 ? "" : ", layers: true");
		const gfloat      at[3] = { 0.0f, 2.0f, 1.5f };
		Case              of;
		LrgCarExhaust     out;
		LrgAirFlow       *flow;
		LrgAirSample      before, after;
		gdouble           gave = 0.0;
		guint             i;

		open_case (&of, place, ", props: {treated: false}", "engine: {kind: petrol, displacement: 2.0}\ngearbox: {kind: automatic}");
		flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (of.car.world));
		test_car_play (&of.car, 60);
		flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (of.car.world));
		g_assert_nonnull (flow);
		g_assert_true (lrg_air_flow_sample (flow, at, &before));
		g_assert_false (before.outside);
		for (i = 0; i < 120 * 60; i++)
		{
			test_car_play (&of.car, 1);
			g_assert_true (lrg_car_exhaust_component_read (of.pipe, &out));
			gave += out.carbon_monoxide / 60.0;
		}
		g_assert_true (lrg_air_flow_sample (flow, at, &after));
		g_test_message ("%s: in 2 min %.2f g of CO, %.0f ppm; %.1f to %.1f °C, oxygen %.4f to %.4f", k == 0 ? "one air" : "layers", gave * 1e3,
		                lrg_air_sample_get_fraction (&after, LRG_AIR_CARBON_MONOXIDE) * 1e6, (gdouble) before.temperature - 273.15, (gdouble) after.temperature - 273.15,
		                lrg_air_sample_get_fraction (&before, LRG_AIR_OXYGEN), lrg_air_sample_get_fraction (&after, LRG_AIR_OXYGEN));
		if (k == 0)
			/* as much as came out, in 77 m3 */
			g_assert_cmpfloat_with_epsilon ((gdouble) after.content[LRG_AIR_CARBON_MONOXIDE] * 77.0 / gave, 1.0, 0.15);
		g_assert_cmpfloat (lrg_air_sample_get_fraction (&after, LRG_AIR_CARBON_MONOXIDE), >, 20e-6);
		g_assert_cmpfloat (after.temperature, >, before.temperature);
		g_assert_cmpfloat (lrg_air_sample_get_fraction (&after, LRG_AIR_OXYGEN), <, lrg_air_sample_get_fraction (&before, LRG_AIR_OXYGEN));
		test_car_close (&of.car);
	}
}

static void
test_puffs (void)
{
	Case          of;
	LrgCarExhaust out;
	LrgCarExhaust half;

	/* a mild day, a good engine: nothing is seen, but for a moment when it starts */
	open_case (&of, road, "", "engine: {kind: petrol, displacement: 2.0}\ngearbox: {kind: automatic}");
	test_car_play (&of.car, 480);
	g_assert_true (lrg_car_exhaust_component_read (of.pipe, &out));
	g_assert_cmpfloat (out.flow, >, 1e-3);
	g_test_message ("a mild day: white %.3f, dark %.3f, blue %.3f, %u puffs", out.vapour, out.dark, out.blue, count (&of));
	g_assert_cmpuint (count (&of), ==, 0);
	/* a worn one */
	lrg_car_wear_set_condition (LRG_CAR_WEAR (lrg_motor_vehicle_component_get_system (of.car.is, LRG_VEHICLE_SYSTEM_WEAR)), LRG_CAR_WEAR_PART_ENGINE, 0, 0.0);
	test_car_play (&of.car, 120);
	g_assert_true (lrg_car_exhaust_component_read (of.pipe, &out));
	g_assert_cmpfloat (out.blue, ==, 1.0);
	g_assert_cmpuint (count (&of), >, 10);
	/* two pipes */
	g_object_set (of.pipe, "share", 0.5f, NULL);
	test_car_play (&of.car, 1);
	g_assert_true (lrg_car_exhaust_component_read (of.pipe, &half));
	g_assert_cmpfloat_with_epsilon (half.flow / out.flow, 0.5, 0.05);
	/* switched off it clears away */
	g_object_set (of.car.is, "ignition", FALSE, NULL);
	test_car_play (&of.car, 240);
	g_assert_false (lrg_car_exhaust_component_read (of.pipe, &out));
	g_assert_cmpfloat (out.flow, ==, 0.0);
	g_assert_cmpuint (count (&of), ==, 0);
	test_car_close (&of.car);

	/* it has no engine */
	open_case (&of, road, "", "motor: {peak_torque: 310, peak_power: 150, limit_rpm: 16000, battery: 60}");
	test_car_play (&of.car, 60);
	g_assert_false (lrg_car_exhaust_component_read (of.pipe, &out));
	test_car_close (&of.car);
	{
		g_autoptr(LrgCarExhaustComponent) alone = lrg_car_exhaust_component_new ();

		g_assert_false (lrg_car_exhaust_component_read (alone, &out));
		g_assert_nonnull (lrg_car_exhaust_component_get_system (alone));
	}
}

/* The mean of 60 x 60 pixels in the middle. */
static gdouble
draw (Case               *of,
      LrgWorld3DRenderer *renderer,
      LrgCamera3D        *camera,
      const gchar        *picture)
{
	g_autoptr(GrlRenderTexture) target = grl_render_texture_new (1920, 1080);
	guint8                     *data;
	gdouble                     sum = 0.0;
	gint                        x, y;

	lrg_world3d_renderer_render (renderer, of->car.world, camera, target, 1920, 1080);
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (target);
	data = rlReadScreenPixels (1920, 1080);
	grl_render_texture_end (target);
	for (y = 510; y < 570; y++)
		for (x = 930; x < 990; x++)
			sum += data[4 * (y * 1920 + x)] + data[4 * (y * 1920 + x) + 1] + data[4 * (y * 1920 + x) + 2];
	if (picture != NULL && g_getenv ("LRG_TEST_PICTURES") != NULL)
	{
		g_autofree gchar *path = g_build_filename (g_getenv ("LRG_TEST_PICTURES"), picture, NULL);
		Image             image = { data, 1920, 1080, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };

		(void) ExportImage (image, path);
	}
	MemFree (data);
	return sum / (3.0 * 3600.0);
}

static void
look_at_pipe (Case        *of,
              LrgCamera3D *camera,
              gfloat       back)
{
	gfloat at[3];

	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (of->pipe)), at);
	lrg_camera3d_set_position_xyz (camera, at[0] - back, at[1] + 0.4f, at[2] + 3.0f);
	lrg_camera3d_set_target_xyz (camera, at[0] - back, at[1], at[2]);
	lrg_camera3d_set_fovy (camera, 40.0f);
}

static void
test_seen (void)
{
	/* an old diesel at work, a car in the frost, a worn engine */
	static const struct
	{
		const gchar *picture;
		const gchar *props;
		const gchar *engine;
		const gchar *more;
		gfloat       throttle;
		gboolean     worn;
	} cases[] = {
		{ "exhaust-diesel.png", ", props: {treated: false}", "engine: {kind: diesel, displacement: 2.0}\ngearbox: {kind: automatic}", "", 1.0f, FALSE },
		{ "exhaust-frost.png", "", "engine: {kind: petrol, displacement: 2.0}\ngearbox: {kind: automatic}",
		  "  - name: Air\n    components:\n      - {type: air-flow3d, props: {size-x: 12, size-y: 5, size-z: 8, temperature: 258}}\n", 0.0f, FALSE },
		{ "exhaust-worn.png", "", "engine: {kind: petrol, displacement: 2.0}\ngearbox: {kind: automatic}", "", 0.0f, TRUE }
	};
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	guint                         i;

	if (window == NULL)
	{
		g_test_skip ("no window");
		return;
	}
	renderer = lrg_world3d_renderer_new ();
	camera = lrg_camera3d_new ();
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *place = g_strconcat (road, cases[i].more, NULL);
		Case              of;
		LrgCarExhaust     out;
		gdouble           with, bare;

		open_case (&of, place, cases[i].props, cases[i].engine);
		if (cases[i].worn)
			lrg_car_wear_set_condition (LRG_CAR_WEAR (lrg_motor_vehicle_component_get_system (of.car.is, LRG_VEHICLE_SYSTEM_WEAR)), LRG_CAR_WEAR_PART_ENGINE, 0, 0.0);
		g_object_set (of.car.is, "throttle", cases[i].throttle, NULL);
		test_car_play (&of.car, 300);
		g_assert_true (lrg_car_exhaust_component_read (of.pipe, &out));
		look_at_pipe (&of, camera, cases[i].throttle > 0.0f ? 1.5f : 0.5f);
		(void) draw (&of, renderer, camera, NULL);
		with = draw (&of, renderer, camera, cases[i].picture);
		g_object_set (of.pipe, "density", 0.0f, NULL);
		bare = draw (&of, renderer, camera, NULL);
		g_test_message ("%s: white %.2f, dark %.2f, blue %.2f, %u puffs, %.0f °C; bare %.1f, with it %.1f", cases[i].picture, out.vapour, out.dark, out.blue,
		                count (&of), out.temperature, bare, with);
		g_assert_cmpfloat (fabs (with - bare), >, 3.0);
		if (i == 0)
			g_assert_cmpfloat (with, <, bare);
		test_car_close (&of.car);
	}
	lrg_world3d_renderer_release (renderer);
}

static void
test_properties (void)
{
	g_autoptr(LrgCarExhaustComponent) pipe = lrg_car_exhaust_component_new ();
	gfloat                            density, share, radius, distance;
	gboolean                          treated;

	g_object_set (pipe, "density", 2.0f, "share", 0.25f, "radius", 0.04f, "treated", FALSE, "distance", 50.0f, NULL);
	g_object_get (pipe, "density", &density, "share", &share, "radius", &radius, "treated", &treated, "distance", &distance, NULL);
	g_assert_true (density == 2.0f && share == 0.25f && radius == 0.04f && !treated && distance == 50.0f);
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", TRUE);
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	if (g_getenv ("DISPLAY") != NULL)
	{
		SetTraceLogLevel (LOG_WARNING);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (320, 240, "test-car-exhaust");
	}
	g_test_add_func ("/car-exhaust/chemistry", test_chemistry);
	g_test_add_func ("/car-exhaust/looks", test_looks);
	g_test_add_func ("/car-exhaust/wild", test_wild);
	g_test_add_func ("/car-exhaust/garage", test_garage);
	g_test_add_func ("/car-exhaust/puffs", test_puffs);
	g_test_add_func ("/car-exhaust/seen", test_seen);
	g_test_add_func ("/car-exhaust/properties", test_properties);
	result = g_test_run ();
	g_clear_object (&window);
	return result;
}
