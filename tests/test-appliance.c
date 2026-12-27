/* test-appliance.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What current does in a level: lamps, fans, heaters, kettles, pumps, motors.  Each is
 * looked at by what it brings about, not by what it was told.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define STEP (1.0f / 60.0f)

#define WALL(name, x, y, z, sx, sy, sz) \
	"  - name: " name "\n    transform: {location: [" #x ", " #y ", " #z "]}\n" \
	"    visual: {kind: primitive, primitive: cube, params: {size_x: " #sx ", size_y: " #sy ", size_z: " #sz "}}\n"

#define HEAD "type: level\nname: appliances\nnodes:\n" \
	"  - {name: Electric, components: [{type: electric3d}]}\n" \
	"  - {name: Grid, components: [{type: power-source3d, props: {volts: 230, ohms: 0.001}}]}\n"

static const gchar lamp_text[] = HEAD
	"  - name: Bulb\n"
	"    components:\n"
	"      - {type: appliance3d, props: {kind: lamp, watts: 60, from: Grid}}\n"
	"      - {type: light, props: {intensity: 2}}\n"
	"      - {type: lamp3d}\n"
	"    children:\n"
	"      - name: Glass\n"
	"        visual: {kind: primitive, primitive: uv-sphere, material: {color: [1, 1, 1], emission: [0, 0, 1], emission_strength: 3}, params: {radius: 0.07}}\n"
	"      - name: Cap\n"
	"        visual: {kind: primitive, primitive: cube, material: {color: [1, 1, 1]}, params: {size_x: 0.05}}\n"
	"  - name: Diode\n"
	"    components:\n"
	"      - {type: appliance3d, props: {watts: 9, from: Grid, closed: false}}\n"
	"      - {type: light, props: {intensity: 2}}\n"
	"      - {type: lamp3d}\n"
	"  - name: Candle\n"
	"    components:\n"
	"      - {type: light, props: {intensity: 2}}\n"
	"      - {type: lamp3d}\n";

static const gchar room_text[] = HEAD
	WALL ("Floor", 0, -0.125, 0, 4.75, 0.25, 4.5)
	WALL ("Ceiling", 0, 2.625, 0, 4.75, 0.25, 4.5)
	WALL ("North", 0, 1.25, -2.125, 4.75, 2.5, 0.25)
	WALL ("South", 0, 1.25, 2.125, 4.75, 2.5, 0.25)
	WALL ("West", -2.25, 1.25, 0, 0.25, 2.5, 4)
	WALL ("East", 2.25, 1.25, 0, 0.25, 2.5, 4)
	"  - name: Air\n"
	"    transform: {location: [0, 1, 0]}\n"
	"    components:\n"
	"      - {type: air-flow3d, props: {size-x: 7, size-y: 5, size-z: 7}}\n"
	"  - {name: Bond, components: [{type: bond3d}]}\n"
	"  - name: Water\n"
	"    transform: {location: [0, 1, 0]}\n"
	"    components:\n"
	"      - {type: liquid3d, props: {size-x: 5, size-y: 4, size-z: 5}}\n"
	"  - name: Heater\n"
	"    transform: {location: [1, 0.5, 1]}\n"
	"    components:\n"
	"      - {type: appliance3d, props: {kind: heater, watts: 1000, closed: false, from: Grid}}\n"
	"      - {type: air-source3d, props: {rate: 0, watts: 1}}\n"
	"  - name: Fan\n"
	"    transform: {location: [-1, 1.25, 0]}\n"
	"    components:\n"
	"      - {type: appliance3d, props: {watts: 40, closed: false, from: Grid}}\n"
	"      - {type: air-vent3d, props: {kind: fan, flow: 0.3}}\n"
	"  - name: Kettle\n"
	"    transform: {location: [1, 0.8, -1]}\n"
	"    components:\n"
	"      - {type: appliance3d, props: {kind: heater, watts: 2000, closed: false, from: Grid}}\n"
	"      - {type: vessel3d, props: {area: 0.02, height: 0.2, fill: 0.1, watts: 1, wall: 0}}\n"
	"  - name: Low\n"
	"    transform: {location: [-1, 0.1, -1]}\n"
	"    components:\n"
	"      - {type: vessel3d, props: {area: 0.5, height: 1, fill: 0.5, open-top: true}}\n"
	"  - name: High\n"
	"    transform: {location: [-1, 1.2, 1]}\n"
	"    components:\n"
	"      - {type: vessel3d, props: {area: 0.5, height: 1, open-top: true}}\n"
	"  - name: Pump\n"
	"    transform: {location: [-1, 0.15, -1]}\n"
	"    components:\n"
	"      - {type: appliance3d, props: {watts: 60, closed: false, from: Grid}}\n"
	"      - {type: pipe3d, props: {from: Low, to: High, to-x: 0, to-y: 1.1, to-z: 2, diameter: 0.03, primed: true, check: true, pump-pressure: 30000, pump-flow: 0.002}}\n";

static const gchar motor_text[] = HEAD
	"  - name: Wheel\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 10}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.3, half-extent-y: 0.3, half-extent-z: 0.3}}\n"
	"      - {type: joint3d, props: {kind: hinge, axis-x: 0, axis-y: 0, axis-z: 1, motor-velocity: 4, motor-max-force: 50}}\n"
	"      - {type: appliance3d, props: {watts: 500, from: Grid}}\n";

static LrgWorld3D *
load (const gchar *text)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint n = (guint) (seconds * 60.0 + 0.5);

	while (n-- > 0)
		lrg_world3d_step (world, STEP);
}

static gpointer
part (LrgWorld3D  *world,
      const gchar *name,
      GType        type)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (world, name);
	LrgComponent *found;

	g_assert_nonnull (entity);
	found = lrg_entity3d_get_component (entity, type);
	g_assert_nonnull (found);
	return found;
}

static LrgPower
power_of (LrgWorld3D  *world,
          const gchar *name)
{
	LrgPower power;

	g_assert_true (lrg_appliance_component_get_power (part (world, name, LRG_TYPE_APPLIANCE_COMPONENT), &power));
	return power;
}

static void
turn (LrgWorld3D  *world,
      const gchar *name,
      gboolean     on)
{
	g_assert_true (lrg_electric_part_component_set_closed (part (world, name, LRG_TYPE_ELECTRIC_PART_COMPONENT), on));
}

static void
set_volts (LrgWorld3D *world,
           gfloat      volts)
{
	g_object_set (part (world, "Grid", LRG_TYPE_POWER_SOURCE_COMPONENT), "volts", volts, NULL);
}

/* ==========================================================================
 * The laws
 * ========================================================================== */

/* A filament that has settled at a share of its volts. */
static gdouble
light_at (gdouble   share,
          LrgPower *out)
{
	g_autoptr(LrgCircuit) circuit = lrg_circuit_new ();
	const guint           feed = lrg_circuit_add_node (circuit);
	LrgCircuitPart        lamp = { 0 };
	LrgCircuitReading     now;
	guint                 id;
	guint                 i;

	(void) lrg_circuit_add_source (circuit, feed, LRG_CIRCUIT_EARTH, 230.0 * share, 1e-6, 50.0);
	lamp.kind = LRG_CIRCUIT_KIND_LAMP;
	lamp.a = feed;
	lamp.b = LRG_CIRCUIT_EARTH;
	lamp.volts = 230.0;
	lamp.watts = 60.0;
	id = lrg_circuit_add (circuit, &lamp, NULL);
	for (i = 0; i < 300; i++)
		lrg_circuit_step (circuit, 1.0 / 60.0);
	g_assert_true (lrg_circuit_read (circuit, id, &now));
	lrg_power_init (out, now.volts / 230.0, now.watts, 60.0, now.kelvin);
	return out->light;
}

static void
test_filament_light (void)
{
	LrgPower      power;
	gfloat        full[3];
	gfloat        dim[3];
	const gdouble whole = light_at (1.0, &power);
	gdouble       less;
	guint         k;

	g_assert_cmpfloat_with_epsilon (whole, 1.0, 0.01);
	lrg_power_get_tint (&power, full);
	for (k = 0; k < 3; k++)
		g_assert_cmpfloat_with_epsilon (full[k], 1.0f, 0.01f);
	less = light_at (0.9, &power);
	physics_check ("electric", "Light of a filament at 90 % of its volts", "lamp rerating: lumens as V^3.4", "of full", pow (0.9, 3.4), less, 0.03);
	physics_check ("electric", "What it takes then", "lamp rerating: watts as V^1.6", "of full", pow (0.9, 1.6), power.share, 0.02);
	lrg_power_get_tint (&power, dim);
	g_assert_cmpfloat (dim[0], ==, 1.0f);
	g_assert_cmpfloat (dim[1], <, 1.0f);
	g_assert_cmpfloat (dim[2], <, dim[1]);
}

static void
test_power (void)
{
	const gdouble bad[] = { NAN, INFINITY, -INFINITY };
	LrgPower      power;
	gfloat        tint[3];
	guint         i;

	/* half the speed for an eighth of the power */
	lrg_power_init (&power, 0.5, 50.0, 400.0, 0.0);
	g_assert_cmpfloat_with_epsilon (power.speed, 0.5, 1e-12);
	g_assert_cmpfloat (power.share, ==, 0.125);
	g_assert_cmpfloat (power.light, ==, 0.125);
	lrg_power_get_tint (&power, tint);
	g_assert_true (tint[0] == 1.0f && tint[1] == 1.0f && tint[2] == 1.0f);
	/* the wrong way round is a voltage as well; what gives power back takes none */
	lrg_power_init (&power, -1.0, -50.0, 400.0, 0.0);
	g_assert_cmpfloat (power.volts, ==, 1.0);
	g_assert_cmpfloat (power.watts, ==, 0.0);
	g_assert_cmpfloat (power.speed, ==, 0.0);
	lrg_power_init (&power, 1.0, 50.0, 0.0, 0.0);
	g_assert_cmpfloat (power.share, ==, 0.0);
	/* cold */
	lrg_power_init (&power, 0.0, 0.0, 60.0, 293.15);
	g_assert_cmpfloat (power.light, ==, 0.0);
	lrg_power_get_tint (&power, tint);
	g_assert_true (isfinite (tint[0]) && isfinite (tint[1]) && isfinite (tint[2]));
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		lrg_power_init (&power, bad[i], 1.0, 1.0, 0.0);
		g_assert_cmpfloat (power.volts, ==, 0.0);
		lrg_power_init (&power, 1.0, bad[i], 1.0, 0.0);
		g_assert_cmpfloat (power.watts, ==, 0.0);
		lrg_power_init (&power, 1.0, 1.0, bad[i], 0.0);
		g_assert_cmpfloat (power.share, ==, 0.0);
		lrg_power_init (&power, 1.0, 1.0, 1.0, bad[i]);
		g_assert_cmpfloat (power.light, ==, 0.0);
	}
}

/* ==========================================================================
 * Lamps
 * ========================================================================== */

static gfloat
shines (LrgWorld3D  *world,
        const gchar *name)
{
	LrgLightComponent *light = part (world, name, LRG_TYPE_LIGHT_COMPONENT);

	return lrg_component_get_enabled (LRG_COMPONENT (light)) ? lrg_light_component_get_intensity (light) : 0.0f;
}

/* The glow of something with the =material:= block of a level. */
static gfloat
glows (LrgWorld3D  *world,
       const gchar *name)
{
	gfloat strength;

	g_object_get (part (world, name, LRG_TYPE_MESH_RENDERER_COMPONENT), "emission-strength", &strength, NULL);
	return strength;
}

static void
test_lamp (void)
{
	g_autoptr(LrgWorld3D) world = load (lamp_text);
	LrgLampComponent     *lamp = part (world, "Bulb", LRG_TYPE_LAMP_COMPONENT);
	gfloat                rgb[3];
	gfloat                x;
	gboolean              on;

	run (world, STEP);
	/* it takes a moment to glow */
	x = shines (world, "Bulb");
	run (world, 1.0);
	g_assert_cmpfloat (x, <, 0.8f * shines (world, "Bulb"));
	g_assert_cmpfloat_with_epsilon (shines (world, "Bulb"), 2.0f, 0.02f);
	g_assert_cmpfloat (shines (world, "Diode"), ==, 0.0f);
	g_assert_cmpfloat (shines (world, "Candle"), ==, 2.0f);
	g_assert_cmpfloat_with_epsilon (glows (world, "Glass"), 3.0f, 0.03f);
	g_assert_cmpfloat (glows (world, "Cap"), ==, 0.0f);
	turn (world, "Diode", TRUE);
	run (world, 0.1);
	g_assert_cmpfloat_with_epsilon (shines (world, "Diode"), 2.0f, 0.02f);
	/* the lights go dim and red */
	set_volts (world, 150.0f);
	run (world, 1.0);
	g_assert_cmpfloat (shines (world, "Bulb"), <, 1.3f);
	g_assert_cmpfloat (shines (world, "Bulb"), >, 0.5f);
	lrg_light_component_get_color (part (world, "Bulb", LRG_TYPE_LIGHT_COMPONENT), rgb);
	g_assert_cmpfloat (rgb[0], ==, 1.0f);
	g_assert_cmpfloat (rgb[2], <, 0.7f);
	/* out, and what the lamp says of itself is untouched: a game that is saved now has a
	 * lamp in it that is on */
	set_volts (world, 0.0f);
	run (world, 1.0);
	g_assert_cmpfloat (shines (world, "Bulb"), ==, 0.0f);
	g_assert_cmpfloat (shines (world, "Diode"), ==, 0.0f);
	g_assert_cmpfloat (shines (world, "Candle"), ==, 2.0f);
	g_assert_cmpfloat (glows (world, "Glass"), <, 1e-6f);
	g_object_get (lamp, "on", &on, "brightness", &x, NULL);
	g_assert_true (on);
	g_assert_cmpfloat (x, ==, 1.0f);
	/* its own switch is one more */
	set_volts (world, 230.0f);
	lrg_lamp_component_set_on (lamp, FALSE);
	run (world, 1.0);
	g_assert_cmpfloat (shines (world, "Bulb"), ==, 0.0f);
	lrg_lamp_component_set_on (lamp, TRUE);
	/* twice its volts: bright, and soon broken */
	set_volts (world, 460.0f);
	run (world, 1.0);
	g_assert_cmpfloat (shines (world, "Bulb"), >, 4.0f);
	run (world, 900.0);
	g_assert_cmpfloat (shines (world, "Bulb"), ==, 0.0f);
	g_assert_true (lrg_electric_part_component_renew (part (world, "Bulb", LRG_TYPE_ELECTRIC_PART_COMPONENT)));
	set_volts (world, 230.0f);
	run (world, 1.0);
	g_assert_cmpfloat_with_epsilon (shines (world, "Bulb"), 2.0f, 0.02f);
}

/* Without electricity in a level everything runs by itself, as it always has. */
static void
test_off (void)
{
	g_autoptr(LrgWorld3D) world = load (lamp_text);
	LrgComponent         *all = part (world, "Electric", LRG_TYPE_ELECTRIC_COMPONENT);
	LrgComponent         *plug = part (world, "Bulb", LRG_TYPE_APPLIANCE_COMPONENT);
	LrgLampComponent     *lamp = part (world, "Bulb", LRG_TYPE_LAMP_COMPONENT);
	LrgEntity3D          *bulb = lrg_world3d_find_by_name (world, "Bulb");
	LrgPower              power;
	gfloat                rgb[3];

	set_volts (world, 0.0f);
	run (world, 1.0);
	g_assert_cmpfloat (shines (world, "Bulb"), ==, 0.0f);
	lrg_component_set_enabled (all, FALSE);
	g_assert_false (lrg_appliance_component_get_power (LRG_APPLIANCE_COMPONENT (plug), &power));
	run (world, STEP);
	g_assert_cmpfloat (shines (world, "Bulb"), ==, 2.0f);
	lrg_component_set_enabled (all, TRUE);
	run (world, 0.1);
	g_assert_cmpfloat (shines (world, "Bulb"), ==, 0.0f);
	/* the same for one that is taken out of the wall */
	lrg_component_set_enabled (plug, FALSE);
	run (world, 0.1);
	g_assert_cmpfloat (shines (world, "Bulb"), ==, 2.0f);
	lrg_component_set_enabled (plug, TRUE);
	run (world, 0.1);
	g_assert_cmpfloat (shines (world, "Bulb"), ==, 0.0f);
	/* another kind of lamp put in: it is not alight in between */
	g_object_set (plug, "kind", LRG_APPLIANCE_KIND_DEVICE, NULL);
	run (world, STEP);
	g_assert_cmpfloat (shines (world, "Bulb"), ==, 0.0f);
	/* the lamp goes to somebody else's hands */
	g_object_ref (lamp);
	lrg_entity3d_remove_component (bulb, LRG_COMPONENT (lamp));
	g_object_get (part (world, "Glass", LRG_TYPE_MESH_RENDERER_COMPONENT), "emission-b", &rgb[2], "emission-r", &rgb[0], NULL);
	g_assert_cmpfloat (glows (world, "Glass"), ==, 3.0f);
	g_assert_cmpfloat (rgb[2], ==, 1.0f);
	g_assert_cmpfloat (rgb[0], ==, 0.0f);
	run (world, 0.1);
	{
		LrgEntity3D       *other = lrg_world3d_find_by_name (world, "Electric");
		LrgLightComponent *light = lrg_light_component_new ();

		lrg_entity3d_add_component (other, LRG_COMPONENT (light));
		lrg_entity3d_add_component (other, LRG_COMPONENT (lamp));
		run (world, STEP);
		g_assert_cmpfloat (shines (world, "Electric"), >, 0.0f);
		g_object_unref (light);
	}
	g_object_unref (lamp);
	/* and the plug goes with its entity while it feeds something */
	(void) lrg_world3d_remove_entity (world, bulb);
	run (world, 0.1);
}

/* ==========================================================================
 * In a room
 * ========================================================================== */

static LrgAirFlow *
flow_of (LrgWorld3D *world)
{
	return lrg_air_flow_component_get_flow (part (world, "Air", LRG_TYPE_AIR_FLOW_COMPONENT));
}

static gfloat
air_kelvin (LrgWorld3D *world)
{
	const gfloat at[3] = { 0.0f, 1.25f, 0.0f };
	LrgAirSample air;

	lrg_air_flow_sample (flow_of (world), at, &air);
	return air.temperature;
}

static LrgBondVessel
vessel (LrgWorld3D  *world,
        const gchar *name)
{
	LrgBondVessel v;

	g_assert_true (lrg_vessel_component_get_state (part (world, name, LRG_TYPE_VESSEL_COMPONENT), &v));
	return v;
}

static void
test_heat (void)
{
	g_autoptr(LrgWorld3D) world = load (room_text);
	gfloat                cold;
	gdouble               was;
	gfloat                watts;
	gdouble               first;

	run (world, 1.0);
	cold = air_kelvin (world);
	was = vessel (world, "Kettle").temperature;
	run (world, 5.0);
	g_assert_cmpfloat_with_epsilon (air_kelvin (world), cold, 0.02f);
	g_assert_cmpfloat_with_epsilon (vessel (world, "Kettle").temperature, was, 0.01);
	turn (world, "Kettle", TRUE);
	run (world, 60.0);
	/* two litres, and the property of the kettle says 1 W: what counts is the current */
	physics_check ("electric", "Two litres in a kettle of 2 kW after a minute", "Q = m c dT, c = 4184 J/(kg K)", "K", 2000.0 * 60.0 / (2.0 * 0.9982 * 4184.0),
	               vessel (world, "Kettle").temperature - was, 0.3);
	g_object_get (part (world, "Kettle", LRG_TYPE_VESSEL_COMPONENT), "watts", &watts, NULL);
	g_assert_cmpfloat (watts, ==, 1.0f);
	turn (world, "Kettle", FALSE);
	turn (world, "Heater", TRUE);
	cold = air_kelvin (world);
	run (world, 5.0);
	first = air_kelvin (world) - cold;
	g_test_message ("5 s of 1 kW warm 40 m3 by %.3f K", first);
	/* just what a heater of 1 kW does that runs by itself */
	{
		g_autoptr(LrgWorld3D) other = load (room_text);
		gfloat                before;

		lrg_component_set_enabled (part (other, "Electric", LRG_TYPE_ELECTRIC_COMPONENT), FALSE);
		g_object_set (part (other, "Heater", LRG_TYPE_AIR_SOURCE_COMPONENT), "running", FALSE, "watts", 1000.0f, NULL);
		run (other, 66.0);
		before = air_kelvin (other);
		g_object_set (part (other, "Heater", LRG_TYPE_AIR_SOURCE_COMPONENT), "running", TRUE, NULL);
		run (other, 5.0);
		g_assert_cmpfloat (first, >, 0.05);
		g_assert_cmpfloat_with_epsilon (first, air_kelvin (other) - before, 0.05 * first);
	}
	/* half the volts are a quarter of the heat */
	set_volts (world, 115.0f);
	run (world, STEP);
	g_assert_cmpfloat_with_epsilon (power_of (world, "Heater").watts, 250.0, 1.0);
	g_assert_cmpfloat_with_epsilon (power_of (world, "Heater").share, 0.25, 1e-3);
}

static gfloat
wind_before (LrgWorld3D *world)
{
	gfloat ahead[3];
	gfloat at[3];
	gfloat v[3];
	guint  k;

	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "Fan"), at);
	lrg_entity3d_get_forward (lrg_world3d_find_by_name (world, "Fan"), ahead);
	for (k = 0; k < 3; k++)
		at[k] += 0.5f * ahead[k];
	lrg_air_flow_get_velocity (at, v, flow_of (world));
	return v[0] * ahead[0] + v[1] * ahead[1] + v[2] * ahead[2];
}

static void
test_fan (void)
{
	g_autoptr(LrgWorld3D) world = load (room_text);
	gfloat                full;
	gfloat                half;

	run (world, 1.0);
	g_assert_cmpfloat (fabsf (wind_before (world)), <, 0.05f);
	turn (world, "Fan", TRUE);
	run (world, 2.0);
	full = wind_before (world);
	g_test_message ("%.2f m/s before the fan", full);
	g_assert_cmpfloat (full, >, 0.5f);
	/* an eighth of the watts */
	g_object_set (part (world, "Fan", LRG_TYPE_APPLIANCE_COMPONENT), "watts", 40.0f, NULL);
	turn (world, "Fan", FALSE);
	run (world, 1.0);
	g_assert_cmpfloat (fabsf (wind_before (world)), <, 0.1f * full);
	{
		LrgPower   power;
		LrgPowered *fan = LRG_POWERED (part (world, "Fan", LRG_TYPE_AIR_VENT_COMPONENT));

		lrg_component_set_enabled (part (world, "Fan", LRG_TYPE_APPLIANCE_COMPONENT), FALSE);
		run (world, STEP);
		lrg_power_init (&power, 1.0, 5.0, 40.0, 0.0);
		g_assert_cmpfloat (lrg_powered_set_power (fan, &power), ==, 0.0);
		run (world, 2.0);
		half = wind_before (world);
		g_assert_cmpfloat_with_epsilon (half / full, 0.5f, 0.06f);
		g_assert_cmpfloat (lrg_powered_set_power (fan, NULL), ==, 0.0);
	}
}

static void
test_pump (void)
{
	g_autoptr(LrgWorld3D) world = load (room_text);
	LrgPipeComponent     *pipe = part (world, "Pump", LRG_TYPE_PIPE_COMPONENT);
	LrgBondFlow           flow;
	gdouble               had;
	gdouble               all;
	gfloat                pressure;

	run (world, 2.0);
	all = vessel (world, "Low").liquid[0] + vessel (world, "High").liquid[0];
	g_assert_cmpfloat (vessel (world, "High").liquid[0], <, 0.01);
	turn (world, "Pump", TRUE);
	run (world, 30.0);
	g_assert_true (lrg_pipe_component_get_flow (pipe, &flow));
	had = vessel (world, "High").liquid[0];
	g_test_message ("%.1f kg are up, %.2f l/s", had, 1e3 * flow.liquid);
	g_assert_cmpfloat (had, >, 10.0);
	/* at 60 % of its speed it presses 0.36 of 30 kPa, and 11 kPa are too few for the metre and
	 * the pipe; so it stands still, and says of itself what it can */
	turn (world, "Pump", FALSE);
	run (world, 1.0);
	had = vessel (world, "High").liquid[0];
	run (world, 10.0);
	g_assert_cmpfloat_with_epsilon (vessel (world, "High").liquid[0], had, 0.02);
	g_object_get (pipe, "pump-pressure", &pressure, NULL);
	g_assert_cmpfloat (pressure, ==, 30000.0f);
	g_assert_cmpfloat_with_epsilon (vessel (world, "Low").liquid[0] + vessel (world, "High").liquid[0], all, 0.05);

	/* saved while it stands: a pump that is as strong as before when there is current again */
	{
		g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
		g_autoptr(LrgSaveContext) in = NULL;
		g_autoptr(LrgWorld3D)     other = load (room_text);
		g_autoptr(GError)         error = NULL;
		g_autofree gchar         *text = NULL;

		lrg_save_context_begin_section (out, "bond");
		g_assert_true (lrg_saveable_save (part (world, "Bond", LRG_TYPE_BOND_COMPONENT), out, &error));
		lrg_save_context_end_section (out);
		lrg_save_context_begin_section (out, "electric");
		g_assert_true (lrg_saveable_save (part (world, "Electric", LRG_TYPE_ELECTRIC_COMPONENT), out, &error));
		lrg_save_context_end_section (out);
		text = lrg_save_context_to_string (out, &error);
		g_assert_no_error (error);
		/* the one that was saved goes on standing */
		run (world, 5.0);
		g_assert_cmpfloat_with_epsilon (vessel (world, "High").liquid[0], had, 0.02);
		in = lrg_save_context_new_for_load (text, &error);
		g_assert_no_error (error);
		run (other, 0.5);
		turn (other, "Pump", TRUE);
		run (other, 0.5);
		g_assert_true (lrg_save_context_enter_section (in, "bond"));
		g_assert_true (lrg_saveable_load (part (other, "Bond", LRG_TYPE_BOND_COMPONENT), in, &error));
		lrg_save_context_leave_section (in);
		g_assert_true (lrg_save_context_enter_section (in, "electric"));
		g_assert_true (lrg_saveable_load (part (other, "Electric", LRG_TYPE_ELECTRIC_COMPONENT), in, &error));
		lrg_save_context_leave_section (in);
		run (other, 5.0);
		g_object_get (part (other, "Pump", LRG_TYPE_PIPE_COMPONENT), "pump-pressure", &pressure, NULL);
		g_assert_cmpfloat (pressure, ==, 30000.0f);
		g_assert_cmpfloat_with_epsilon (vessel (other, "High").liquid[0], had, 0.1);
		turn (other, "Pump", TRUE);
		run (other, 10.0);
		g_assert_cmpfloat (vessel (other, "High").liquid[0], >, had + 3.0);
	}
}

static const gchar hull_text[] = HEAD
	"  - name: Sea\n    components:\n      - {type: sea-column3d, props: {size: 400, depth: 100}}\n"
	"  - name: Boat\n    transform: {location: [0, -5, 0]}\n    components:\n"
	"      - {type: hull3d, props: {sound: false, creep: 0}}\n"
	"    children:\n"
	"      - name: Cellar\n        components:\n"
	"          - {type: hull-room3d, props: {size-x: 2, size-y: 2, size-z: 2, water: 0.5, pump: 1, pump-rate: 0.004, pump-pressure: 4000000}}\n"
	"          - {type: appliance3d, props: {watts: 2000, from: Grid}}\n";

static gdouble
bilge (LrgWorld3D *world)
{
	LrgHull    *hull = lrg_hull_component_get_hull (part (world, "Boat", LRG_TYPE_HULL_COMPONENT));
	LrgHullRoomState room;

	g_assert_true (lrg_hull_get_room (hull, lrg_hull_find_room (hull, "Cellar"), &room));
	return room.water;
}

/* The pump of a hull: at half its speed half as much goes out, without current nothing. */
static void
test_hull (void)
{
	g_autoptr(LrgWorld3D) world = load (hull_text);
	LrgHullRoomComponent *room = part (world, "Cellar", LRG_TYPE_HULL_ROOM_COMPONENT);
	gdouble               was;
	gdouble               full;
	gfloat                pump;

	run (world, 1.0);
	was = bilge (world);
	run (world, 20.0);
	full = was - bilge (world);
	g_test_message ("%.1f of %.1f kg out in 20 s", full, was);
	g_assert_cmpfloat_with_epsilon (full, 82.0, 4.0);
	turn (world, "Cellar", FALSE);
	run (world, STEP);
	was = bilge (world);
	run (world, 20.0);
	g_assert_cmpfloat_with_epsilon (bilge (world), was, 0.01);
	g_object_get (room, "pump", &pump, NULL);
	g_assert_cmpfloat (pump, ==, 1.0f);
	/* what has a motor takes its watts down to half its volts, and then goes by their
	 * square: half of that is a quarter, an eighth is 0.177 of the volts */
	set_volts (world, 116.0f);
	turn (world, "Cellar", TRUE);
	run (world, STEP);
	g_assert_cmpfloat_with_epsilon (power_of (world, "Cellar").speed, 1.0, 1e-3);
	set_volts (world, (gfloat) (115.0 * sqrt (0.125)));
	run (world, STEP);
	was = bilge (world);
	run (world, 20.0);
	g_assert_cmpfloat_with_epsilon (was - bilge (world), 0.5 * full, 0.03 * full);
}

/* ==========================================================================
 * Motors, and things of one's own
 * ========================================================================== */

static gfloat
turns (LrgWorld3D *world)
{
	gfloat v[3];

	lrg_rigid_body_component_get_angular_velocity (part (world, "Wheel", LRG_TYPE_RIGID_BODY_COMPONENT), v);
	return fabsf (v[2]);
}

static void
test_motor (void)
{
	g_autoptr(LrgWorld3D) world = load (motor_text);
	gfloat                free_run;

	run (world, 3.0);
	g_assert_cmpfloat_with_epsilon (turns (world), 4.0f, 0.05f);
	turn (world, "Wheel", FALSE);
	run (world, STEP);
	free_run = turns (world);
	run (world, 0.5);
	/* nothing brakes it and nothing drives it */
	g_assert_cmpfloat (turns (world), <=, free_run + 0.01f);
	g_object_set (part (world, "Wheel", LRG_TYPE_RIGID_BODY_COMPONENT), "angular-damping", 5.0f, NULL);
	run (world, 10.0);
	g_assert_cmpfloat (turns (world), <, 0.1f);
	/* it has come to rest, and starts all the same */
	turn (world, "Wheel", TRUE);
	run (world, 3.0);
	g_assert_cmpfloat (turns (world), >, 3.0f);
}

#define TEST_TYPE_EATER (test_eater_get_type ())
G_DECLARE_FINAL_TYPE (TestEater, test_eater, TEST, EATER, LrgComponent)

struct _TestEater
{
	LrgComponent parent_instance;

	gdouble      wants;
	gdouble      offered;
	gboolean     fed;
	gboolean     goes;       /* takes its own entity away when it is told */
};

static void test_eater_powered_init (LrgPoweredInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (TestEater, test_eater, LRG_TYPE_COMPONENT, G_IMPLEMENT_INTERFACE (LRG_TYPE_POWERED, test_eater_powered_init))

static gdouble
eater_set_power (LrgPowered     *powered,
                 const LrgPower *power)
{
	TestEater *self = TEST_EATER (powered);

	self->fed = power != NULL;
	self->offered = power != NULL ? power->watts : -1.0;
	if (self->goes && power != NULL)
	{
		LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (self));

		self->goes = FALSE;
		(void) lrg_world3d_remove_entity (lrg_entity3d_get_world (entity), entity);
	}
	return self->wants;
}

static void
test_eater_powered_init (LrgPoweredInterface *iface)
{
	iface->set_power = eater_set_power;
}

static void
test_eater_class_init (TestEaterClass *klass)
{
	(void) klass;
}

static void
test_eater_init (TestEater *self)
{
	(void) self;
}

static void
test_own (void)
{
	g_autoptr(LrgWorld3D)            world = load (HEAD);
	g_autoptr(LrgEntity3D)           entity = lrg_entity3d_new_with_name ("Oven");
	g_autoptr(LrgApplianceComponent) plug = lrg_appliance_component_new (LRG_APPLIANCE_KIND_HEATER, 1000.0f);
	g_autoptr(TestEater)             first = g_object_new (TEST_TYPE_EATER, NULL);
	g_autoptr(TestEater)             second = g_object_new (TEST_TYPE_EATER, NULL);
	LrgApplianceKind                 kind;
	LrgPower                         power;

	g_object_set (plug, "from", "Grid", NULL);
	g_object_get (plug, "kind", &kind, NULL);
	g_assert_cmpint (kind, ==, LRG_APPLIANCE_KIND_HEATER);
	g_assert_false (lrg_appliance_component_get_power (plug, &power));
	first->wants = 300.0;
	second->wants = 1e9;
	lrg_entity3d_add_component (entity, LRG_COMPONENT (plug));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (first));
	lrg_entity3d_add_component (entity, LRG_COMPONENT (second));
	lrg_world3d_add_entity (world, entity);
	run (world, STEP);
	/* no joule warms two things */
	g_assert_cmpfloat_with_epsilon (first->offered, 1000.0, 1.0);
	g_assert_cmpfloat_with_epsilon (second->offered, first->offered - 300.0, 1e-9);
	lrg_power_init (&power, 1.0, 100.0, 100.0, 0.0);
	g_assert_cmpfloat (lrg_powered_set_power (LRG_POWERED (second), &power), ==, 100.0);
	second->wants = NAN;
	g_assert_cmpfloat (lrg_powered_set_power (LRG_POWERED (second), &power), ==, 0.0);
	second->wants = 0.0;
	/* one of them takes the whole oven away in its call */
	first->goes = TRUE;
	run (world, 0.1);
	g_assert_null (lrg_world3d_find_by_name (world, "Oven"));
	g_assert_false (first->fed);
	g_assert_false (second->fed);
	g_assert_false (lrg_appliance_component_get_power (plug, &power));
}

/* What a lamp and a fan were given is part of the state: they work with that until the
 * next step, whatever is switched in between. */
static void
test_back_before (void)
{
	g_autoptr(LrgWorld3D)     world = load (lamp_text);
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) in = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;
	LrgSimStateful           *electric = LRG_SIM_STATEFUL (part (world, "Electric", LRG_TYPE_ELECTRIC_COMPONENT));

	/* from before its first step: nothing had current yet, and nothing keeps it */
	lrg_sim_stateful_save_state (electric, out);
	bytes = lrg_state_buffer_to_bytes (out);
	run (world, 0.5);
	g_assert_cmpfloat (power_of (world, "Bulb").watts, >, 50.0);
	in = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (electric, in, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_appliance_component_get_power (part (world, "Bulb", LRG_TYPE_APPLIANCE_COMPONENT), &(LrgPower) { 0 }));
	run (world, 0.5);
	g_assert_cmpfloat (power_of (world, "Bulb").watts, >, 50.0);
}

static void
test_stateful (void)
{
	g_autoptr(LrgWorld3D)     a = load (lamp_text);
	g_autoptr(LrgWorld3D)     b = load (lamp_text);
	g_autoptr(LrgStateBuffer) out = lrg_state_buffer_new ();
	g_autoptr(GBytes)         bytes = NULL;
	gsize                     size;
	gsize                     cut;
	const guint8             *data;
	LrgPower                  pa;
	LrgPower                  pb;

	run (a, 0.05);
	turn (a, "Bulb", FALSE);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (part (a, "Electric", LRG_TYPE_ELECTRIC_COMPONENT)), out);
	bytes = lrg_state_buffer_to_bytes (out);
	run (b, STEP);
	{
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_bytes (bytes);
		g_autoptr(GError)         error = NULL;

		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (part (b, "Electric", LRG_TYPE_ELECTRIC_COMPONENT)), in, &error));
		g_assert_no_error (error);
	}
	pa = power_of (a, "Bulb");
	pb = power_of (b, "Bulb");
	g_assert_cmpfloat (pa.watts, >, 1.0);
	g_assert_cmpmem (&pa, sizeof pa, &pb, sizeof pb);
	/* cut short anywhere it is refused, and nothing changes */
	data = g_bytes_get_data (bytes, &size);
	for (cut = 0; cut < size; cut++)
	{
		g_autoptr(GBytes)         some = g_bytes_new (data, cut);
		g_autoptr(LrgStateBuffer) in = lrg_state_buffer_new_from_bytes (some);
		g_autoptr(GError)         error = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (part (b, "Electric", LRG_TYPE_ELECTRIC_COMPONENT)), in, &error));
		g_assert_nonnull (error);
	}
	pb = power_of (b, "Bulb");
	g_assert_cmpmem (&pa, sizeof pa, &pb, sizeof pb);
	/* a number that is none */
	{
		g_autoptr(LrgStateBuffer) bad = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) in = NULL;
		g_autoptr(GBytes)         text = NULL;
		g_autoptr(GError)         error = NULL;
		guint                     i;

		lrg_state_buffer_write_uint32 (bad, 1);
		lrg_state_buffer_write_string (bad, "Bulb");
		for (i = 0; i < 6; i++)
			lrg_state_buffer_write_double (bad, i == 3 ? (gdouble) NAN : 0.5);
		text = lrg_state_buffer_to_bytes (bad);
		in = lrg_state_buffer_new_from_bytes (text);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (part (b, "Electric", LRG_TYPE_ELECTRIC_COMPONENT)), in, &error));
		g_assert_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_STATE);
	}
	run (a, 1.0);
	run (b, 1.0);
	pa = power_of (a, "Bulb");
	pb = power_of (b, "Bulb");
	g_assert_cmpmem (&pa, sizeof pa, &pb, sizeof pb);
	g_assert_cmpfloat (pa.watts, ==, 0.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/appliance/power", test_power);
	g_test_add_func ("/appliance/filament-light", test_filament_light);
	g_test_add_func ("/appliance/lamp", test_lamp);
	g_test_add_func ("/appliance/off", test_off);
	g_test_add_func ("/appliance/heat", test_heat);
	g_test_add_func ("/appliance/fan", test_fan);
	g_test_add_func ("/appliance/pump", test_pump);
	g_test_add_func ("/appliance/hull", test_hull);
	g_test_add_func ("/appliance/motor", test_motor);
	g_test_add_func ("/appliance/own", test_own);
	g_test_add_func ("/appliance/stateful", test_stateful);
	g_test_add_func ("/appliance/back-before", test_back_before);
	return g_test_run ();
}
