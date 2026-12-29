/* test-control-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * control3d and sensor3d in a level: what they measure, what they switch, and that they
 * can be saved, rolled back, renamed and taken away.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

#define NODE(name, x, y, z) "  - name: " name "\n    transform: {location: [" #x ", " #y ", " #z "]}\n    components:\n"
#define COMPONENT(type, props) "      - {type: " type ", props: {" props "}}\n"
#define WALL(name, x, y, z, sx, sy, sz) \
	"  - name: " name "\n    transform: {location: [" #x ", " #y ", " #z "]}\n" \
	"    visual: {kind: primitive, primitive: cube, params: {size_x: " #sx ", size_y: " #sy ", size_z: " #sz "}}\n"

#define HEAD \
	"type: level\nname: logic\nnodes:\n" \
	NODE ("Electric", 0, 0, 0) COMPONENT ("electric3d", "") \
	NODE ("Grid", 0, 8, 0) COMPONENT ("power-source3d", "volts: 230, ohms: 0.05")

static LrgWorld3D *
load (const gchar *text)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	return world;
}

static void
play (LrgWorld3D *world,
      guint       steps)
{
	while (steps-- > 0)
		lrg_world3d_step (world, STEP);
}

static gpointer
get (LrgWorld3D  *world,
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

#define PART(world, name)    (LRG_ELECTRIC_PART_COMPONENT (get (world, name, LRG_TYPE_ELECTRIC_PART_COMPONENT)))
#define BLOCK(world, name)   (LRG_CONTROL_PART_COMPONENT (get (world, name, LRG_TYPE_CONTROL_PART_COMPONENT)))
#define CONTROL(world, name) (LRG_CONTROL_COMPONENT (get (world, name, LRG_TYPE_CONTROL_COMPONENT)))
#define SENSOR(world, name)  (LRG_SENSOR_COMPONENT (get (world, name, LRG_TYPE_SENSOR_COMPONENT)))

static gdouble
watts (LrgWorld3D  *world,
       const gchar *name)
{
	LrgWiringReading now;

	g_assert_true (lrg_electric_part_component_read (PART (world, name), &now));
	return now.watts;
}

static LrgControlNet *
net_of (LrgWorld3D *world)
{
	return lrg_wiring_get_controls (lrg_electric_component_get_wiring (lrg_electric_component_find (world)));
}

static gdouble
measure (LrgWorld3D  *world,
         const gchar *name)
{
	return lrg_sensor_component_measure (SENSOR (world, name));
}

/* ==========================================================================
 * Switching
 * ========================================================================== */

#define BUTTONS HEAD \
	NODE ("Start", 0, 1, 0) COMPONENT ("control3d", "kind: input") \
	NODE ("Stop", 1, 1, 0) COMPONENT ("control3d", "kind: input") \
	NODE ("Run", 2, 1, 0) COMPONENT ("control3d", "kind: latch, inputs: 'Start, Stop'") \
	NODE ("Lamp", 3, 1, 0) COMPONENT ("appliance3d", "watts: 100, from: Grid, control: Run") \
	NODE ("Idle", 4, 1, 0) COMPONENT ("appliance3d", "watts: 10, from: Grid, control: '!Run'")

static void
count (LrgControlPartComponent *part,
       gdouble                  value,
       gpointer                 data)
{
	gdouble *sum = data;

	(void) part;
	sum[0] += 1.0;
	sum[1] = value;
}

static void
test_buttons (void)
{
	g_autoptr(LrgWorld3D) world = load (BUTTONS);
	gdouble               heard[2] = { 0.0, -1.0 };
	gdouble               value;

	g_signal_connect (BLOCK (world, "Run"), "changed", G_CALLBACK (count), heard);
	play (world, 2);
	g_assert_cmpfloat (watts (world, "Lamp"), <, 1e-6);
	g_assert_cmpfloat_with_epsilon (watts (world, "Idle"), 10.0, 0.1);
	g_assert_false (lrg_control_part_component_is_on (BLOCK (world, "Run")));

	g_assert_true (lrg_control_component_set (CONTROL (world, "Start"), 1.0));
	play (world, 1);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Run")));
	g_assert_cmpfloat_with_epsilon (watts (world, "Lamp"), 100.0, 0.5);
	g_assert_cmpfloat (watts (world, "Idle"), <, 1e-6);
	g_assert_cmpfloat (heard[0], ==, 1.0);
	g_assert_cmpfloat (heard[1], ==, 1.0);
	g_object_get (CONTROL (world, "Start"), "value", &value, NULL);
	g_assert_cmpfloat (value, ==, 1.0);

	/* let go of: it holds */
	g_object_set (CONTROL (world, "Start"), "value", 0.0, NULL);
	play (world, 5);
	g_assert_cmpfloat_with_epsilon (watts (world, "Lamp"), 100.0, 0.5);
	g_assert_true (lrg_control_component_set (CONTROL (world, "Stop"), 1.0));
	play (world, 1);
	g_assert_cmpfloat (watts (world, "Lamp"), <, 1e-6);
	g_assert_cmpfloat (heard[0], ==, 2.0);
	g_assert_cmpfloat (lrg_control_part_component_get_value (BLOCK (world, "Run")), ==, 0.0);

	/* only an input is set, and only to a number */
	g_assert_false (lrg_control_component_set (CONTROL (world, "Run"), 1.0));
	g_assert_false (lrg_control_component_set (CONTROL (world, "Stop"), NAN));
	g_assert_false (lrg_control_component_set (CONTROL (world, "Stop"), 1e13));

	/* a script that speaks to the net, and the component after it */
	g_assert_true (lrg_control_net_set (net_of (world), "Stop", 0.0));
	g_object_get (CONTROL (world, "Stop"), "value", &value, NULL);
	g_assert_cmpfloat (value, ==, 0.0);
	g_assert_true (lrg_control_component_set (CONTROL (world, "Stop"), 1.0));
	play (world, 1);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Stop")));
}

/* Changed while it runs: what stays the same kind remembers. */
static void
test_describe_anew (void)
{
	g_autoptr(LrgWorld3D) world = load (BUTTONS);
	g_autofree gchar     *control = NULL;
	g_autofree gchar     *inputs = NULL;
	LrgControlKind        kind;

	(void) lrg_control_component_set (CONTROL (world, "Start"), 1.0);
	play (world, 2);
	(void) lrg_control_component_set (CONTROL (world, "Start"), 0.0);
	g_object_set (BLOCK (world, "Run"), "inputs", "Start, Stop, ", NULL);
	g_test_expect_message (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*no name*stays as it was*");
	play (world, 1);
	g_test_assert_expected_messages ();
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Run")));
	g_object_set (BLOCK (world, "Run"), "inputs", "Start", NULL);
	play (world, 2);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Run")));

	/* two things at once that would not do one after the other */
	g_object_set (BLOCK (world, "Run"), "kind", LRG_CONTROL_KIND_AND, "inputs", "!Start, !Stop, !Idle.broken", NULL);
	g_object_get (BLOCK (world, "Run"), "kind", &kind, "inputs", &inputs, NULL);
	g_assert_cmpint (kind, ==, LRG_CONTROL_KIND_AND);
	g_assert_cmpstr (inputs, ==, "!Start, !Stop, !Idle.broken");
	play (world, 1);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Run")));

	/* what switches a part */
	g_object_set (PART (world, "Lamp"), "control", "!Run", NULL);
	play (world, 1);
	g_assert_cmpfloat (watts (world, "Lamp"), <, 1e-6);
	g_object_get (PART (world, "Lamp"), "control", &control, NULL);
	g_assert_cmpstr (control, ==, "!Run");
	/* nothing: by hand again */
	g_object_set (PART (world, "Lamp"), "control", NULL, NULL);
	play (world, 1);
	g_assert_true (lrg_electric_part_component_set_closed (PART (world, "Lamp"), TRUE));
	play (world, 1);
	g_assert_cmpfloat_with_epsilon (watts (world, "Lamp"), 100.0, 0.5);
	g_object_set (PART (world, "Lamp"), "control", "Run, Stop", NULL);
	g_test_expect_message (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*one name*");
	play (world, 1);
	g_test_assert_expected_messages ();
}

static void
test_wiring_control (void)
{
	g_autoptr(LrgWorld3D) world = load (BUTTONS);
	LrgWiring            *wiring;
	LrgControlPart        part;
	LrgWiringPart         is;
	g_autoptr(GError)     error = NULL;
	guint                 lamp;

	play (world, 1);
	wiring = lrg_electric_component_get_wiring (lrg_electric_component_find (world));
	lamp = lrg_wiring_find (wiring, "Lamp");
	g_assert_true (lrg_wiring_set_control (wiring, lamp, "!Stop"));
	play (world, 1);
	g_assert_cmpfloat_with_epsilon (watts (world, "Lamp"), 100.0, 0.5);
	g_assert_false (lrg_wiring_set_control (wiring, lamp, "a, b"));
	g_assert_false (lrg_wiring_set_control (wiring, lamp, "!"));
	g_assert_false (lrg_wiring_set_control (wiring, 0, "Stop"));
	g_assert_true (lrg_wiring_get (wiring, lamp, &is));
	g_assert_cmpstr (is.control, ==, "!Stop");
	g_assert_true (lrg_wiring_set_control (wiring, lamp, ""));
	g_assert_true (lrg_wiring_get (wiring, lamp, &is));
	g_assert_null (is.control);

	lrg_control_part_init (&part, LRG_CONTROL_KIND_AND);
	g_assert_false (lrg_control_net_change (net_of (world), "Nobody", &part, &error));
	g_assert_error (error, LRG_CONTROL_ERROR, LRG_CONTROL_ERROR_NAME);
	g_clear_error (&error);
	g_assert_false (lrg_control_net_change (net_of (world), "Run", &part, &error));
	g_assert_error (error, LRG_CONTROL_ERROR, LRG_CONTROL_ERROR_VALUE);
	g_assert_true (lrg_control_net_get_part (net_of (world), "Run", &part));
	g_assert_cmpint (part.kind, ==, LRG_CONTROL_KIND_LATCH);
}

/* Without mains the clock forgets, and begins anew when they are back. */
static void
test_power_loss (void)
{
	g_autoptr(LrgWorld3D) world = load (HEAD
		NODE ("Clock", 0, 1, 0) COMPONENT ("control3d", "kind: delay, seconds: 0.5, inputs: On, needs: Grid.volts, least: 200")
		NODE ("On", 1, 1, 0) COMPONENT ("control3d", "value: 1")
		NODE ("Lamp", 3, 1, 0) COMPONENT ("appliance3d", "watts: 100, from: Grid, control: Clock"));
	gdouble seconds;

	g_object_get (BLOCK (world, "Clock"), "seconds", &seconds, NULL);
	g_assert_cmpfloat (seconds, ==, 0.5);
	play (world, 25);
	g_assert_false (lrg_control_part_component_is_on (BLOCK (world, "Clock")));
	play (world, 10);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Clock")));
	g_object_set (PART (world, "Grid"), "volts", 0.0f, NULL);
	play (world, 3);
	g_assert_false (lrg_control_part_component_is_on (BLOCK (world, "Clock")));
	g_object_set (PART (world, "Grid"), "volts", 230.0f, NULL);
	play (world, 20);
	g_assert_false (lrg_control_part_component_is_on (BLOCK (world, "Clock")));
	play (world, 15);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Clock")));
}

/* The usual times are those of the kind, as in a file. */
static void
test_usual_times (void)
{
	g_autoptr(LrgWorld3D) world = load (HEAD NODE ("Blink", 0, 1, 0) COMPONENT ("control3d", "kind: blink"));
	guint                 on = 0;
	guint                 i;

	for (i = 0; i < 240; i++)
	{
		play (world, 1);
		on += lrg_control_part_component_is_on (BLOCK (world, "Blink")) ? 1 : 0;
	}
	g_assert_cmpuint (on, ==, 120);
}

/* ==========================================================================
 * Names
 * ========================================================================== */

static void
test_names (void)
{
	g_autoptr(LrgWorld3D)          world = load (HEAD
		"  - name: Hall\n    children:\n"
		"      - {name: Button, components: [{type: control3d}]}\n"
		"      - {name: Light, components: [{type: appliance3d, props: {watts: 40, from: Grid, control: Kitchen/Button}}]}\n"
		"  - name: Kitchen\n    children:\n"
		"      - {name: Button, components: [{type: control3d}]}\n"
		"      - {name: Light, components: [{type: appliance3d, props: {watts: 60, from: Grid, control: Hall/Button}}]}\n"
		NODE ("Bright", 0, 1, 0) COMPONENT ("control3d", "kind: above, value: 50, inputs: Kitchen/Light.watts")
		NODE ("Both", 0, 1, 0) COMPONENT ("control3d", "kind: and, inputs: 'Hall/Button, !Kitchen/Button', needs: Bright"));
	g_autoptr(LrgControlComponent) late = lrg_control_component_new (LRG_CONTROL_KIND_OR, "Nowhere, Hall/Button");
	LrgEntity3D                   *hall = lrg_world3d_find_by_path (world, "Hall/Button");
	LrgEntity3D                   *lamp = lrg_world3d_find_by_path (world, "Kitchen/Light");
	LrgControlPart                 part;

	g_assert_nonnull (hall);
	play (world, 1);
	(void) lrg_control_component_set (LRG_CONTROL_COMPONENT (lrg_entity3d_get_component (hall, LRG_TYPE_CONTROL_COMPONENT)), 1.0);
	play (world, 3);
	g_assert_true (lrg_electric_part_component_get_closed (LRG_ELECTRIC_PART_COMPONENT (lrg_entity3d_get_component (lamp, LRG_TYPE_APPLIANCE_COMPONENT))));
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Bright")));
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Both")));
	/* what the net has are its own names */
	g_assert_true (lrg_control_net_get_part (net_of (world), "Both", &part));
	g_assert_cmpstr (part.inputs, ==, "Button, !Button#2");

	/* one that comes later, and asks for what is not there */
	lrg_entity3d_add_component (lrg_world3d_find_by_name (world, "Electric"), LRG_COMPONENT (late));
	play (world, 1);
	g_assert_true (lrg_control_part_component_is_on (LRG_CONTROL_PART_COMPONENT (late)));
	{
		g_auto(GStrv) loose = lrg_control_net_get_loose (net_of (world));

		g_assert_cmpstr (loose[0], ==, "Electric: Nowhere");
		g_assert_null (loose[1]);
	}
	/* and goes */
	lrg_component_set_enabled (LRG_COMPONENT (late), FALSE);
	play (world, 1);
	g_assert_false (lrg_control_net_get_part (net_of (world), "Electric", &part));
	g_assert_false (lrg_control_part_component_is_on (LRG_CONTROL_PART_COMPONENT (late)));
	lrg_component_set_enabled (LRG_COMPONENT (late), TRUE);
	play (world, 1);
	g_assert_true (lrg_control_part_component_is_on (LRG_CONTROL_PART_COMPONENT (late)));
}

/* The logic of a file comes and goes with its circuit3d. */
static void
test_file (void)
{
	static const gchar    box[] =
		"type: circuit\nparts:\n"
		"  relay: {kind: switch, from: feed, control: timer}\n"
		"  lamp: {kind: lamp, watts: 60, from: relay}\n"
		"controls:\n"
		"  timer: {kind: delay, inputs: feed.volts, seconds: 0.1}\n";
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *dir = g_dir_make_tmp ("lrg-control-XXXXXX", &error);
	g_autofree gchar     *path = g_build_filename (dir, "box.rcircuit", NULL);
	g_autofree gchar     *text = NULL;
	g_autoptr(LrgWorld3D) world = NULL;
	LrgControlPart        part;

	g_assert_no_error (error);
	g_assert_true (g_file_set_contents (path, box, -1, &error));
	text = g_strconcat (HEAD
	                    NODE ("Box", 0, 1, 0) COMPONENT ("circuit3d", "from: Grid")
	                    NODE ("Told", 0, 1, 0) COMPONENT ("control3d", "kind: or, inputs: Box/timer"), NULL);
	world = load (text);
	g_object_set (PART (world, "Box"), "circuit-path", path, NULL);
	play (world, 3);
	g_assert_true (lrg_control_net_get_part (net_of (world), "Box/timer", &part));
	g_assert_false (lrg_control_part_component_is_on (BLOCK (world, "Told")));
	play (world, 10);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Told")));
	g_object_set (PART (world, "Box"), "circuit-path", NULL, NULL);
	play (world, 2);
	g_assert_false (lrg_control_net_get_part (net_of (world), "Box/timer", &part));
	g_assert_false (lrg_control_part_component_is_on (BLOCK (world, "Told")));
	g_object_set (PART (world, "Box"), "circuit-path", path, NULL);
	play (world, 13);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Told")));
	(void) g_remove (path);
	(void) g_rmdir (dir);
}

/* ==========================================================================
 * What sensors measure
 * ========================================================================== */

static void
test_float_switch (void)
{
	const gfloat          middle[3] = { 0.0f, 0.1f, 0.0f };
	g_autoptr(LrgWorld3D) world = load (HEAD
		WALL ("Floor", 0, -0.125, 0, 6.5, 0.25, 4.5)
		WALL ("North", 0, 1, -2.125, 6.5, 2, 0.25)
		WALL ("South", 0, 1, 2.125, 6.5, 2, 0.25)
		WALL ("West", -3.125, 1, 0, 0.25, 2, 4)
		WALL ("East", 3.125, 1, 0, 0.25, 2, 4)
		NODE ("Flood", 0, 1, 0) COMPONENT ("liquid3d", "liquid: water, size-x: 8, size-y: 3, size-z: 6, cell: 0.25")
		NODE ("Float", 2, 0.1, 1) COMPONENT ("sensor3d", "senses: water, value: 0.5, band: 0.3")
		NODE ("Gauge", 2, 0.1, 1) COMPONENT ("sensor3d", "senses: pressure, value: 1000")
		NODE ("Pump", 0, 3, 0) COMPONENT ("appliance3d", "watts: 750, from: Grid, control: Float"));
	LrgLiquidComponent   *flood = get (world, "Flood", LRG_TYPE_LIQUID_COMPONENT);

	play (world, 2);
	g_assert_cmpfloat (measure (world, "Float"), ==, 0.0);
	g_assert_cmpfloat (watts (world, "Pump"), <, 1e-6);
	g_assert_true (lrg_liquid_component_prepare (flood));
	(void) lrg_liquid_flow_fill (lrg_liquid_component_get_flow (flood), middle, 0.4f);
	play (world, 30);
	g_assert_cmpfloat_with_epsilon (measure (world, "Float"), 0.3, 0.02);
	g_assert_cmpfloat_with_epsilon (measure (world, "Gauge"), 998.0 * 9.81 * 0.3, 200.0);
	g_assert_cmpfloat (watts (world, "Pump"), <, 1e-6);
	(void) lrg_liquid_flow_fill (lrg_liquid_component_get_flow (flood), middle, 0.8f);
	play (world, 30);
	g_assert_cmpfloat_with_epsilon (measure (world, "Float"), 0.7, 0.02);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Float")));
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Gauge")));
	g_assert_cmpfloat_with_epsilon (watts (world, "Pump"), 750.0, 5.0);
}

static void
test_light (void)
{
	g_autoptr(LrgWorld3D) world = load (HEAD
		NODE ("Bulb", 0, 2, 0) COMPONENT ("light", "intensity: 1, range: 10")
		NODE ("Near", 0, 1.95, 0) COMPONENT ("sensor3d", "value: 0.5")
		NODE ("Far", 5, 2, 0) COMPONENT ("sensor3d", "value: 0.02")
		NODE ("Dusk", 5, 2, 0) COMPONENT ("sensor3d", "value: 0.02, band: 0.01, below: true")
		NODE ("Torch", 0, 2, 20) COMPONENT ("light", "kind: spot, intensity: 1, range: 10, inner-angle: 10, outer-angle: 20")
		NODE ("Lit", 0, 2, 15) COMPONENT ("sensor3d", "value: 0.02")
		NODE ("Aside", 4, 2, 16) COMPONENT ("sensor3d", "value: 0.02"));
	LrgEntity3D          *wall = lrg_entity3d_new ();
	LrgComponent         *box;

	lrg_world3d_set_environment (world, NULL);
	play (world, 3);
	/* as on the screen: (1 - d / r)^2, in linear light to the power of 2.2 */
	g_assert_cmpfloat_with_epsilon (measure (world, "Near"), pow (0.995 * 0.995, 2.2), 1e-3);
	g_assert_cmpfloat_with_epsilon (measure (world, "Far"), pow (0.25, 2.2), 1e-3);
	g_assert_cmpfloat_with_epsilon (measure (world, "Lit"), pow (0.25, 2.2), 1e-3);
	g_assert_cmpfloat (measure (world, "Aside"), ==, 0.0);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Far")));
	g_assert_false (lrg_control_part_component_is_on (BLOCK (world, "Dusk")));

	/* a wall between: dark */
	box = LRG_COMPONENT (g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_BOX, "half-extent-x", 0.1f, "half-extent-y", 2.0f,
	                                   "half-extent-z", 2.0f, NULL));
	lrg_entity3d_set_position_xyz (wall, 2.5f, 2.0f, 0.0f);
	lrg_entity3d_add_component (wall, box);
	lrg_world3d_add_entity (world, wall);
	play (world, 3);
	g_assert_cmpfloat (measure (world, "Far"), ==, 0.0);
	g_assert_cmpfloat (measure (world, "Near"), >, 0.9);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Dusk")));
	g_object_unref (box);
	g_object_unref (wall);

	/* for rollback nothing is taken from the picture */
	g_object_set (lrg_electric_component_find (world), "deterministic", TRUE, NULL);
	play (world, 1);
	g_assert_cmpfloat (measure (world, "Near"), ==, 0.0);
}

/* The sky as it is now, though nothing draws it: before, the eye went on with the first one. */
static void
test_sky (void)
{
	static const gfloat   bright[3] = { 0.4f, 0.4f, 0.4f };
	static const gfloat   dark[3] = { 0.01f, 0.01f, 0.01f };
	g_autoptr(LrgWorld3D) world = load (HEAD NODE ("Eye", 0, 2, 0) COMPONENT ("sensor3d", "value: 0.1, below: true"));
	g_autoptr(LrgEnvironment) sky = lrg_environment_new ();
	gdouble               day;

	lrg_world3d_set_environment (world, sky);
	lrg_environment_set_gradient (sky, bright, bright, bright);
	play (world, 3);
	day = measure (world, "Eye");
	g_assert_cmpfloat (day, >, 0.13);
	g_assert_false (lrg_control_part_component_is_on (BLOCK (world, "Eye")));
	lrg_environment_set_gradient (sky, dark, dark, dark);
	play (world, 3);
	/* colours are to the power of 2.2 in linear light */
	g_assert_cmpfloat_with_epsilon (measure (world, "Eye"), day * pow (1.0 / 40.0, 2.2), 1e-4);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Eye")));
	lrg_environment_set_gradient (sky, bright, bright, bright);
	play (world, 3);
	g_assert_cmpfloat_with_epsilon (measure (world, "Eye"), day, 1e-4);
}

#define GROUND \
	NODE ("Ground", 0, -0.5, 0) \
	COMPONENT ("collider3d", "kind: box, half-extent-x: 50, half-extent-y: 0.5, half-extent-z: 50") \
	COMPONENT ("rigid-body3d", "body-kind: static")
#define BOX(name, x, y, z, half, mass) \
	NODE (name, x, y, z) \
	COMPONENT ("collider3d", "kind: box, half-extent-x: " #half ", half-extent-y: " #half ", half-extent-z: " #half) \
	COMPONENT ("rigid-body3d", "mass: " #mass)

static void
test_motion (void)
{
	const gfloat          push[3] = { 2.0f, 0.0f, 0.0f };
	const gfloat          still[3] = { 0.0f, 0.0f, 0.0f };
	g_autoptr(LrgWorld3D) world = load (HEAD GROUND
		BOX ("Cat", 0, 0.2, -5, 0.2, 4)
		/* they face along -z */
		NODE ("Eye", 0, 1, 0) COMPONENT ("sensor3d", "senses: motion, value: 0.5")
		NODE ("Behind", 0, 1, -10) COMPONENT ("sensor3d", "senses: motion, value: 0.5")
		NODE ("Round", 0, 1, -10) COMPONENT ("sensor3d", "senses: motion, value: 0.5, angle: 360")
		NODE ("Short", 0, 1, 0) COMPONENT ("sensor3d", "senses: motion, value: 0.5, range: 3")
		NODE ("Stay", 0, 1, 0) COMPONENT ("control3d", "kind: delay, seconds: 0, seconds-off: 1, inputs: Eye")
		NODE ("Lamp", 0, 3, 0) COMPONENT ("appliance3d", "watts: 40, from: Grid, control: Stay"));
	LrgDynamicsWorld     *physics = lrg_world3d_get_physics (world);
	LrgEntity3D          *wall;
	LrgComponent         *box;
	guint                 cat;

	play (world, 30);
	g_assert_cmpfloat (measure (world, "Eye"), <, 0.05);
	g_assert_cmpfloat (watts (world, "Lamp"), <, 1e-6);
	cat = lrg_rigid_body_component_get_body_id (get (world, "Cat", LRG_TYPE_RIGID_BODY_COMPONENT));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, cat, push, NULL));
	play (world, 1);
	g_assert_cmpfloat_with_epsilon (measure (world, "Eye"), 2.0, 0.2);
	g_assert_cmpfloat (measure (world, "Behind"), ==, 0.0);
	g_assert_cmpfloat (measure (world, "Round"), >, 1.5);
	g_assert_cmpfloat (measure (world, "Short"), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (watts (world, "Lamp"), 40.0, 0.5);
	/* it stays on for a second after the last movement */
	g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, cat, still, NULL));
	play (world, 50);
	g_assert_cmpfloat (watts (world, "Lamp"), >, 39.0);
	play (world, 15);
	g_assert_cmpfloat (watts (world, "Lamp"), <, 1e-6);

	/* and it does not see through a wall */
	wall = lrg_entity3d_new ();
	box = LRG_COMPONENT (g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_BOX, "half-extent-x", 3.0f, "half-extent-y", 3.0f,
	                                   "half-extent-z", 0.1f, NULL));
	lrg_entity3d_set_position_xyz (wall, 0.0f, 1.0f, -2.0f);
	lrg_entity3d_add_component (wall, box);
	lrg_world3d_add_entity (world, wall);
	play (world, 1);
	g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, cat, push, NULL));
	play (world, 1);
	g_assert_cmpfloat (measure (world, "Eye"), ==, 0.0);
	g_assert_cmpfloat (measure (world, "Round"), >, 1.5);
	g_object_unref (box);
	g_object_unref (wall);
}

static void
test_weight (void)
{
	g_autoptr(LrgWorld3D) world = load (HEAD GROUND
		NODE ("Scale", 0, 0.05, 0)
		COMPONENT ("collider3d", "kind: box, half-extent-x: 0.5, half-extent-y: 0.05, half-extent-z: 0.5")
		COMPONENT ("rigid-body3d", "body-kind: static")
		COMPONENT ("sensor3d", "senses: weight, value: 25")
		BOX ("Low", 0, 0.31, 0, 0.2, 20)
		NODE ("Bare", 3, 1, 0) COMPONENT ("sensor3d", "senses: weight, value: 1"));
	LrgEntity3D          *top = lrg_entity3d_new ();
	LrgComponent         *box;
	LrgComponent         *body;

	play (world, 120);
	g_assert_cmpfloat_with_epsilon (measure (world, "Scale"), 20.0, 0.4);
	g_assert_false (lrg_control_part_component_is_on (BLOCK (world, "Scale")));
	/* what stands on what stands on it weighs too */
	box = LRG_COMPONENT (g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_BOX, "half-extent-x", 0.1f, "half-extent-y", 0.1f,
	                                   "half-extent-z", 0.1f, NULL));
	body = LRG_COMPONENT (g_object_new (LRG_TYPE_RIGID_BODY_COMPONENT, "mass", 10.0f, NULL));
	lrg_entity3d_set_position_xyz (top, 0.0f, 0.62f, 0.0f);
	lrg_entity3d_add_component (top, box);
	lrg_entity3d_add_component (top, body);
	lrg_world3d_add_entity (world, top);
	play (world, 120);
	g_assert_cmpfloat_with_epsilon (measure (world, "Scale"), 30.0, 0.6);
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Scale")));
	/* asleep they weigh what they did */
	play (world, 600);
	g_assert_cmpfloat_with_epsilon (measure (world, "Scale"), 30.0, 0.6);
	g_assert_true (lrg_world3d_remove_entity (world, top));
	play (world, 120);
	g_assert_cmpfloat_with_epsilon (measure (world, "Scale"), 20.0, 0.4);
	/* without a body nothing can stand on it */
	g_assert_cmpfloat (measure (world, "Bare"), ==, 0.0);
	g_object_unref (box);
	g_object_unref (body);
	g_object_unref (top);
}

static void
test_heat (void)
{
	const gdouble         at[3] = { 0.0, 0.25, 0.0 };
	g_autoptr(LrgWorld3D) world = load (HEAD
		NODE ("Hearth", 0, 0, 0) COMPONENT ("fire3d", "lit: false, cell-size: 0.25")
		NODE ("Alarm", 0, 0.25, 0) COMPONENT ("sensor3d", "senses: heat, value: 330"));

	g_object_set (lrg_electric_component_find (world), "ambient", 300.0f, NULL);
	play (world, 1);
	g_assert_cmpfloat_with_epsilon (measure (world, "Alarm"), 300.0, 1e-3);
	g_assert_false (lrg_control_part_component_is_on (BLOCK (world, "Alarm")));
	(void) lrg_fire_system_add_heat (lrg_fire_component_find (world), at, 200000.0);
	play (world, 1);
	g_test_message ("%.0f K beside 200 kJ", measure (world, "Alarm"));
	g_assert_true (lrg_control_part_component_is_on (BLOCK (world, "Alarm")));
}

static void
test_new (void)
{
	g_autoptr(LrgSensorComponent) sensor = lrg_sensor_component_new (LRG_SENSOR_KIND_MOTION, 0.5f);
	LrgSensorKind                 senses;
	gdouble                       value;
	gdouble                       least;

	g_object_get (sensor, "senses", &senses, "value", &value, "least", &least, NULL);
	g_assert_cmpint (senses, ==, LRG_SENSOR_KIND_MOTION);
	g_assert_cmpfloat (value, ==, 0.5);
	g_assert_cmpfloat (least, ==, 0.5);
	/* in no level it is nothing */
	g_assert_cmpfloat (lrg_sensor_component_measure (sensor), ==, 0.0);
	g_assert_cmpfloat (lrg_control_part_component_get_value (LRG_CONTROL_PART_COMPONENT (sensor)), ==, 0.0);
	g_assert_false (lrg_control_part_component_is_on (LRG_CONTROL_PART_COMPONENT (sensor)));
}

/* ==========================================================================
 * Saving, going back, going away
 * ========================================================================== */

#define MACHINE HEAD \
	NODE ("Cat", 0, 1, -5) \
	COMPONENT ("collider3d", "kind: box, half-extent-x: 0.2, half-extent-y: 0.2, half-extent-z: 0.2") \
	COMPONENT ("rigid-body3d", "mass: 4, gravity-factor: 0, linear-damping: 0") \
	NODE ("Go", 0, 1, 0) COMPONENT ("control3d", "") \
	NODE ("Eye", 0, 1, 0) COMPONENT ("sensor3d", "senses: motion, value: 0.5") \
	NODE ("Seen", 0, 1, 0) COMPONENT ("control3d", "kind: counter, inputs: Eye") \
	NODE ("Beat", 0, 1, 0) COMPONENT ("control3d", "kind: blink, seconds: 0.2, seconds-off: 0.15, inputs: Go") \
	NODE ("Late", 0, 1, 0) COMPONENT ("control3d", "kind: delay, seconds: 0.5, inputs: Beat, needs: '!Go'") \
	NODE ("Lamp", 0, 3, 0) COMPONENT ("appliance3d", "watts: 40, from: Grid, control: Beat")

static void
act (LrgWorld3D *world,
     guint       step)
{
	if (step % 17 == 3)
		(void) lrg_control_component_set (CONTROL (world, "Go"), step % 34 == 3 ? 1.0 : 0.0);
	if (step % 23 == 5)
		g_object_set (BLOCK (world, "Beat"), "seconds", 0.1 + 0.01 * (gdouble) (step % 7), NULL);
	if (step % 20 == 10)
	{
		const gfloat push[3] = { step % 40 == 30 ? 0.0f : step % 80 == 10 ? 2.0f : -2.0f, 0.0f, 0.0f };

		(void) lrg_dynamics_world_set_linear_velocity (lrg_world3d_get_physics (world),
		                                               lrg_rigid_body_component_get_body_id (get (world, "Cat", LRG_TYPE_RIGID_BODY_COMPONENT)), push, NULL);
	}
}

static guint
cat_of (LrgWorld3D *world)
{
	return lrg_rigid_body_component_get_body_id (get (world, "Cat", LRG_TYPE_RIGID_BODY_COMPONENT));
}

/* Each step is done, taken back and done again. */
static void
test_rollback (void)
{
	g_autoptr(LrgWorld3D) straight = load (MACHINE);
	g_autoptr(LrgWorld3D) back = load (MACHINE);
	guint                 i;

	g_object_set (lrg_electric_component_find (straight), "deterministic", TRUE, NULL);
	g_object_set (lrg_electric_component_find (back), "deterministic", TRUE, NULL);
	for (i = 0; i < 200; i++)
	{
		g_autoptr(LrgStateBuffer) before = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) a = lrg_state_buffer_new ();
		g_autoptr(LrgStateBuffer) b = lrg_state_buffer_new ();
		g_autoptr(GError)         error = NULL;
		LrgSimStateful           *power = LRG_SIM_STATEFUL (lrg_electric_component_find (back));
		LrgDynamicsWorld         *bodies = lrg_world3d_get_physics (back);
		gfloat                    at[3];
		gfloat                    way[3];
		const gfloat              straight_up[4] = { 0.0f, 0.0f, 0.0f, 1.0f };

		if (i == 0)
		{
			play (straight, 1);
			play (back, 1);
		}
		lrg_sim_stateful_save_state (power, before);
		g_assert_true (lrg_dynamics_world_get_position (bodies, cat_of (back), at, NULL));
		g_assert_true (lrg_dynamics_world_get_linear_velocity (bodies, cat_of (back), way, NULL));
		/* something else happens first */
		(void) lrg_control_component_set (CONTROL (back, "Go"), i % 2 == 0 ? 1.0 : 0.0);
		play (back, 1);
		g_object_set (BLOCK (back, "Late"), "seconds", 3.0, NULL);
		play (back, 1);
		lrg_state_buffer_rewind (before);
		g_assert_true (lrg_sim_stateful_load_state (power, before, &error));
		g_assert_true (lrg_dynamics_world_set_pose (bodies, cat_of (back), at, straight_up, NULL));
		g_assert_true (lrg_dynamics_world_set_linear_velocity (bodies, cat_of (back), way, NULL));
		g_assert_no_error (error);

		act (straight, i);
		act (back, i);
		play (straight, 1);
		play (back, 1);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_electric_component_find (straight)), a);
		lrg_sim_stateful_save_state (power, b);
		if (lrg_state_buffer_checksum (a) != lrg_state_buffer_checksum (b))
			g_error ("step %u differs", i);
	}
	g_assert_cmpfloat (lrg_control_part_component_get_value (BLOCK (straight, "Seen")), >=, 3.0);
	g_assert_cmpfloat (lrg_control_part_component_get_value (BLOCK (straight, "Seen")), ==, lrg_control_part_component_get_value (BLOCK (back, "Seen")));
}

static void
test_save (void)
{
	g_autoptr(LrgWorld3D) world = load (MACHINE);
	guint                 i;

	for (i = 0; i < 97; i++)
	{
		act (world, i);
		play (world, 1);
	}
	{
		g_autoptr(LrgWorld3D)     other = load (MACHINE);
		g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
		g_autoptr(LrgSaveContext) in = NULL;
		g_autoptr(GError)         error = NULL;
		g_autofree gchar         *text = NULL;
		gdouble                   go[2];

		g_assert_true (lrg_saveable_save (LRG_SAVEABLE (lrg_electric_component_find (world)), out, &error));
		text = lrg_save_context_to_string (out, &error);
		in = lrg_save_context_new_for_load (text, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_electric_component_find (other)), in, &error));
		play (world, 1);
		play (other, 1);
		g_assert_cmpfloat (lrg_control_part_component_get_value (BLOCK (world, "Seen")), >=, 2.0);
		g_assert_cmpfloat (lrg_control_part_component_get_value (BLOCK (world, "Seen")), ==, lrg_control_part_component_get_value (BLOCK (other, "Seen")));
		g_object_get (CONTROL (world, "Go"), "value", &go[0], NULL);
		g_object_get (CONTROL (other, "Go"), "value", &go[1], NULL);
		g_assert_cmpfloat (go[0], ==, go[1]);
		g_assert_cmpfloat (watts (world, "Lamp"), ==, watts (other, "Lamp"));
	}
	{
		/* damaged: said, and nothing happens */
		g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
		g_autoptr(LrgSaveContext) in = NULL;
		g_autoptr(GError)         error = NULL;
		g_autofree gchar         *text = NULL;
		const gdouble             seen = lrg_control_part_component_get_value (BLOCK (world, "Seen"));

		lrg_save_context_write_string (out, "controls", "{'Seen': 7}");
		text = lrg_save_context_to_string (out, &error);
		in = lrg_save_context_new_for_load (text, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_electric_component_find (world)), in, &error));
		g_test_expect_message (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*control logic is damaged*");
		play (world, 1);
		g_test_assert_expected_messages ();
		g_assert_cmpfloat (lrg_control_part_component_get_value (BLOCK (world, "Seen")), ==, seen);
	}
}

static void
take_all (LrgControlPartComponent *part,
          gdouble                  value,
          gpointer                 data)
{
	LrgWorld3D *world = data;

	(void) part;
	(void) value;
	/* the logic, what it switches and the current itself, in the middle of a step */
	(void) lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "Run"));
	(void) lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "Lamp"));
	(void) lrg_world3d_remove_entity (world, lrg_world3d_find_by_name (world, "Electric"));
}

static void
test_going (void)
{
	g_autoptr(LrgWorld3D)          world = load (BUTTONS);
	g_autoptr(LrgControlComponent) stop = NULL;
	guint                          k;

	stop = g_object_ref (CONTROL (world, "Stop"));
	g_signal_connect (BLOCK (world, "Run"), "changed", G_CALLBACK (take_all), world);
	(void) lrg_control_component_set (CONTROL (world, "Start"), 1.0);
	play (world, 5);
	g_assert_null (lrg_world3d_find_by_name (world, "Run"));
	g_assert_null (lrg_electric_component_find (world));
	g_assert_cmpfloat (lrg_control_part_component_get_value (LRG_CONTROL_PART_COMPONENT (stop)), ==, 0.0);
	/* pressed in no net, it is pressed when there is one */
	g_assert_true (lrg_control_component_set (stop, 1.0));
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgElectricComponent) power = lrg_electric_component_new ();
		LrgEntity3D                    *holder = lrg_world3d_find_by_name (world, "Idle");

		lrg_entity3d_add_component (holder, LRG_COMPONENT (power));
		play (world, 1);
		g_assert_true (lrg_control_part_component_is_on (LRG_CONTROL_PART_COMPONENT (stop)));
		(void) lrg_entity3d_remove_component (holder, LRG_COMPONENT (power));
		g_assert_false (lrg_control_part_component_is_on (LRG_CONTROL_PART_COMPONENT (stop)));
	}
	g_clear_object (&world);
	g_assert_true (lrg_control_component_set (stop, 0.0));
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GError) error = NULL;

	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), &error);
	g_assert_no_error (error);
	g_test_add_func ("/control-level/buttons", test_buttons);
	g_test_add_func ("/control-level/describe-anew", test_describe_anew);
	g_test_add_func ("/control-level/wiring-control", test_wiring_control);
	g_test_add_func ("/control-level/power-loss", test_power_loss);
	g_test_add_func ("/control-level/usual-times", test_usual_times);
	g_test_add_func ("/control-level/names", test_names);
	g_test_add_func ("/control-level/file", test_file);
	g_test_add_func ("/control-level/float-switch", test_float_switch);
	g_test_add_func ("/control-level/light", test_light);
	g_test_add_func ("/control-level/sky", test_sky);
	g_test_add_func ("/control-level/motion", test_motion);
	g_test_add_func ("/control-level/weight", test_weight);
	g_test_add_func ("/control-level/heat", test_heat);
	g_test_add_func ("/control-level/new", test_new);
	g_test_add_func ("/control-level/rollback", test_rollback);
	g_test_add_func ("/control-level/save", test_save);
	g_test_add_func ("/control-level/going", test_going);
	return g_test_run ();
}
