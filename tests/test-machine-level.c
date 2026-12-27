/* test-machine-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Machines in levels: a motor on the mains, a water wheel that lights a lamp, a winch
 * with something on its hook; broken, thrown away, saved, rolled back.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)
#define RPM  (2.0 * G_PI / 60.0)

/* A saw on a motor of 1.5 kW, with a fan on a belt. */
static const gchar workshop[] =
	"type: level\n"
	"name: workshop\n"
	"nodes:\n"
	"  - name: Machine\n"
	"    components:\n"
	"      - {type: electric3d}\n"
	"      - {type: machine3d}\n"
	"  - name: Grid\n"
	"    components:\n"
	"      - {type: power-source3d, props: {volts: 230}}\n"
	"  - name: Switch\n"
	"    components:\n"
	"      - {type: switch3d, props: {from: Grid}}\n"
	"  - name: Motor\n"
	"    components:\n"
	"      - {type: motor3d, props: {from: Switch, shaft: Shop/Saw}}\n"
	"  - name: Shop\n"
	"    children:\n"
	"      - name: Saw\n"
	"        transform: {rotation: [0, 0, 1.5708]}\n"
	"        components:\n"
	"          - {type: shaft3d, props: {inertia: 0.02, load: 4, load-rpm: 2900, friction: 0.05}}\n"
	"      - name: Fan\n"
	"        components:\n"
	"          - {type: shaft3d, props: {inertia: 0.05, load: 1.5, load-rpm: 1450, law: fan, axis-x: 1, axis-y: 0}}\n"
	"  - name: Belt\n"
	"    components:\n"
	"      - {type: gearbox3d, props: {kind: belt, from: Saw, to: Fan, ratio: 0.5, efficiency: 0.95, most: 20}}\n";

/* A wheel that turns ten times a minute, a gear, a generator, a lamp. */
static const gchar mill[] =
	"type: level\n"
	"name: mill\n"
	"nodes:\n"
	"  - name: Machine\n"
	"    components:\n"
	"      - {type: electric3d}\n"
	"      - {type: machine3d}\n"
	"  - name: Wheel\n"
	"    components:\n"
	"      - {type: shaft3d, props: {inertia: 500, drive: 9000, drive-rpm: 24, friction: 50, axis-x: 1, axis-y: 0}}\n"
	"  - name: Gear\n"
	"    components:\n"
	"      - {type: gearbox3d, props: {from: Wheel, to: Generator, ratio: 80, efficiency: 0.9}}\n"
	"  - name: Generator\n"
	"    components:\n"
	"      - {type: generator3d}\n"
	"  - name: Lamp\n"
	"    components:\n"
	"      - {type: appliance3d, props: {kind: lamp, watts: 60, volts: 230, from: Generator}}\n"
	"  - name: Heater\n"
	"    components:\n"
	"      - {type: appliance3d, props: {kind: heater, watts: 2000, volts: 230, from: Generator, closed: false}}\n";

/* 200 kg on a rope over a drum of 10 cm; a brake holds it when the current is off. */
static const gchar crane[] =
	"type: level\n"
	"name: crane\n"
	"nodes:\n"
	"  - name: Machine\n"
	"    components:\n"
	"      - {type: electric3d}\n"
	"      - {type: machine3d}\n"
	"  - name: Grid\n"
	"    components:\n"
	"      - {type: power-source3d, props: {volts: 230}}\n"
	"  - name: Switch\n"
	"    components:\n"
	"      - {type: switch3d, props: {from: Grid, closed: false}}\n"
	"  - name: Motor\n"
	"    components:\n"
	"      - {type: motor3d, props: {from: Switch, watts: 2200, rpm: 1400}}\n"
	"      - {type: gearbox3d, props: {to: Winch, ratio: 0.025, efficiency: 0.8}}\n"
	"  - name: Winch\n"
	"    transform: {location: [0, 6, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.1, half-extent-y: 0.1, half-extent-z: 0.1}}\n"
	"      - {type: joint3d, props: {kind: distance, target-guid: e2000000-0000-4000-8000-000000000001}}\n"
	"      - {type: winch3d, props: {radius: 0.1, least: 1}}\n"
	"  - name: Brake\n"
	"    components:\n"
	"      - {type: gearbox3d, props: {kind: clutch, from: Winch, most: 1000}}\n"
	"  - name: Crate\n"
	"    guid: e2000000-0000-4000-8000-000000000001\n"
	"    transform: {location: [0, 1, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 200}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.3, half-extent-y: 0.3, half-extent-z: 0.3}}\n";

static LrgWorld3D *
load_level (const gchar *text)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	lrg_world3d_ensure_physics (world);
	g_assert_no_error (error);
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

static LrgEntity3D *
entity (LrgWorld3D  *world,
        const gchar *name)
{
	LrgEntity3D *found = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (found);
	return found;
}

static gpointer
get (LrgWorld3D  *world,
     const gchar *name,
     GType        type)
{
	LrgComponent *found = lrg_entity3d_get_component (entity (world, name), type);

	g_assert_nonnull (found);
	return found;
}

static LrgDriveReading
shaft (LrgWorld3D  *world,
       const gchar *name)
{
	LrgMachineComponent *machine = lrg_machine_component_find (world);
	LrgDriveReading      now;

	g_assert_nonnull (machine);
	g_assert_true (lrg_drive_train_read (lrg_machine_component_get_train (machine), lrg_machine_component_find_shaft (machine, entity (world, name)), &now));
	return now;
}

static LrgWiringReading
part (LrgWorld3D  *world,
      const gchar *name)
{
	LrgWiringReading now;

	g_assert_true (lrg_electric_part_component_read (get (world, name, LRG_TYPE_ELECTRIC_PART_COMPONENT), &now));
	return now;
}

static void
turn_switch (LrgWorld3D *world,
             gboolean    on)
{
	g_assert_true (lrg_electric_part_component_set_closed (get (world, "Switch", LRG_TYPE_SWITCH_COMPONENT), on));
}

/* ========================================================================== */

static void
test_motor (void)
{
	g_autoptr(LrgWorld3D) world = load_level (workshop);
	LrgMotorComponent    *motor = get (world, "Motor", LRG_TYPE_MOTOR_COMPONENT);
	LrgDriveReading       now;
	LrgDriveReading       belt;
	gfloat                rpm;
	gdouble               before;

	g_assert_false (lrg_motor_component_read_drive (motor, &now));
	g_assert_false (lrg_shaft_component_read (get (world, "Saw", LRG_TYPE_SHAFT_COMPONENT), &now));
	/* it starts with many times the current it runs with */
	play (world, 3);
	g_assert_cmpfloat (part (world, "Motor").amps, >, 20.0);
	play (world, 600);
	/* 4.05 N m of the saw and 0.79 of the fan: 98 % of what is on its plate, 4.94 */
	g_assert_true (lrg_motor_component_read_drive (motor, &now));
	g_assert_cmpfloat_with_epsilon (now.torque, 4.84, 0.03);
	/* 0.25 ohm of the grid leave 228.1 V, the winding 194.3 of them, and 195.5 make
	 * 2900 turns */
	g_assert_cmpfloat_with_epsilon (now.speed / RPM, 2882.0, 3.0);
	g_assert_cmpfloat_with_epsilon (part (world, "Motor").amps, 0.98 * 1500.0 / (0.85 * 230.0), 0.05);
	g_assert_cmpfloat_with_epsilon (part (world, "Motor").amps, now.amps, 1e-3);
	/* what the wires bring is what the shaft gives and the winding loses */
	g_assert_cmpfloat_with_epsilon (part (world, "Motor").watts, now.watts + now.amps * now.amps * (0.15 * 0.85 * 230.0 * 230.0 / 1500.0), 1.0);
	g_assert_cmpfloat_with_epsilon (shaft (world, "Fan").speed, 0.5 * now.speed, 1e-6);
	g_assert_true (lrg_gearbox_component_read (get (world, "Belt", LRG_TYPE_GEARBOX_COMPONENT), &belt));
	g_assert_false (belt.slips);
	g_object_get (get (world, "Saw", LRG_TYPE_SHAFT_COMPONENT), "rpm", &rpm, NULL);
	g_assert_cmpfloat_with_epsilon (rpm, now.speed / RPM, 0.01);
	/* off: it runs down, and nothing goes back into the grid */
	turn_switch (world, FALSE);
	before = shaft (world, "Saw").speed;
	play (world, 12);
	g_assert_cmpfloat (fabs (part (world, "Motor").amps), <, 1e-6);
	g_assert_cmpfloat (shaft (world, "Saw").speed, <, before);
	play (world, 600);
	g_assert_cmpfloat (shaft (world, "Saw").speed, ==, 0.0);
	/* one that nothing turns lets no current through */
	g_object_set (motor, "shaft", "Nowhere", NULL);
	turn_switch (world, TRUE);
	play (world, 5);
	g_assert_cmpfloat (fabs (part (world, "Motor").amps), <, 1e-6);
	g_assert_false (lrg_motor_component_read_drive (motor, &now));
	/* and with a shaft of its own it runs without a load */
	g_object_set (motor, "shaft", NULL, NULL);
	play (world, 300);
	g_assert_cmpfloat (shaft (world, "Motor").speed / RPM, >, 3300.0);
}

/* It turns about its own axis from where it lay, whatever way that is. */
static void
test_seen (void)
{
	g_autoptr(LrgWorld3D) world = load_level (workshop);
	gfloat                before[4];
	gfloat                now[4];
	gdouble               half;

	lrg_entity3d_get_rotation (entity (world, "Saw"), before);
	play (world, 7);
	lrg_entity3d_get_rotation (entity (world, "Saw"), now);
	half = 0.5 * shaft (world, "Saw").turned;
	g_assert_cmpfloat (half, >, 0.05);
	/* rest * (0, sin, 0, cos) */
	g_assert_cmpfloat_with_epsilon (now[0], before[0] * cos (half) - before[2] * sin (half), 1e-5);
	g_assert_cmpfloat_with_epsilon (now[1], before[1] * cos (half) + before[3] * sin (half), 1e-5);
	g_assert_cmpfloat_with_epsilon (now[2], before[2] * cos (half) + before[0] * sin (half), 1e-5);
	g_assert_cmpfloat_with_epsilon (now[3], before[3] * cos (half) - before[1] * sin (half), 1e-5);
	/* put away and brought back it does not jump: it goes on from where it lies */
	lrg_component_set_enabled (get (world, "Saw", LRG_TYPE_SHAFT_COMPONENT), FALSE);
	lrg_component_set_enabled (get (world, "Belt", LRG_TYPE_GEARBOX_COMPONENT), FALSE);
	turn_switch (world, FALSE);
	play (world, 3);
	lrg_component_set_enabled (get (world, "Saw", LRG_TYPE_SHAFT_COMPONENT), TRUE);
	lrg_entity3d_get_rotation (entity (world, "Saw"), before);
	play (world, 1);
	lrg_entity3d_get_rotation (entity (world, "Saw"), now);
	g_assert_cmpfloat (fabs (now[0] - before[0]) + fabs (now[1] - before[1]) + fabs (now[2] - before[2]) + fabs (now[3] - before[3]), <, 1e-5);
}

static void
test_generator (void)
{
	g_autoptr(LrgWorld3D) world = load_level (mill);
	LrgShaftComponent    *wheel = get (world, "Wheel", LRG_TYPE_SHAFT_COMPONENT);
	LrgDriveReading       now;
	gdouble               fast;

	play (world, 1800);
	/* a lamp of 60 W is nothing for it, and its volts are what they should be */
	g_assert_cmpfloat_with_epsilon (part (world, "Lamp").volts, 230.0, 1.0);
	fast = shaft (world, "Wheel").speed;
	g_assert_cmpfloat_with_epsilon (shaft (world, "Generator").speed, 80.0 * fast, 1e-5);
	/* a heater makes the wheel slower and not the light darker */
	g_assert_true (lrg_electric_part_component_set_closed (get (world, "Heater", LRG_TYPE_APPLIANCE_COMPONENT), TRUE));
	play (world, 1800);
	g_assert_cmpfloat_with_epsilon (part (world, "Heater").watts, 2000.0, 20.0);
	g_assert_cmpfloat_with_epsilon (part (world, "Lamp").volts, 230.0, 1.0);
	g_assert_cmpfloat (shaft (world, "Wheel").speed, <, 0.99 * fast);
	g_assert_true (lrg_motor_component_read_drive (get (world, "Generator", LRG_TYPE_MOTOR_COMPONENT), &now));
	g_assert_cmpfloat (now.watts, <, -2060.0);
	/* it is a source: it gives, and its neutral is earthed as that of the grid. Without
	 * that no residual-current device behind it could ever open */
	g_assert_cmpfloat (part (world, "Generator").watts, >, 2000.0);
	g_assert_cmpfloat (part (world, "Generator").amps, >, 8.0);
	{
		LrgWiring  *wiring = lrg_electric_component_get_wiring (lrg_electric_component_find (world));
		LrgCircuit *circuit = lrg_wiring_get_circuit (wiring);
		const guint id = lrg_wiring_find (wiring, "Generator");
		const guint live = lrg_wiring_get_node (wiring, id, TRUE, 0);
		const guint neutral = lrg_wiring_get_node (wiring, id, TRUE, 1);
		/* somebody touches the live conductor */
		const guint hand = lrg_circuit_add_resistor (circuit, live, LRG_CIRCUIT_EARTH, 1000.0);

		g_assert_cmpuint (hand, !=, 0);
		play (world, 2);
		g_assert_cmpfloat (fabs (lrg_circuit_get_volts (circuit, neutral, LRG_CIRCUIT_EARTH)), <, 3.0);
		g_assert_cmpfloat (fabs (lrg_circuit_get_volts (circuit, live, LRG_CIRCUIT_EARTH)), >, 220.0);
		(void) lrg_circuit_remove (circuit, hand);
	}
	/* not excited it gives what its speed makes */
	g_object_set (get (world, "Generator", LRG_TYPE_GENERATOR_COMPONENT), "regulated", FALSE, NULL);
	play (world, 600);
	g_assert_cmpfloat (fabs (part (world, "Lamp").volts - 230.0), >, 2.0);
	/* the water is shut off */
	g_object_set (wheel, "throttle", 0.0f, NULL);
	play (world, 6000);
	g_assert_cmpfloat (fabs (part (world, "Lamp").volts), <, 0.5);
	g_assert_cmpfloat (fabs (shaft (world, "Wheel").speed), <, 0.05);
}

static gdouble
height (LrgWorld3D *world)
{
	gfloat at[3];

	lrg_entity3d_get_world_position (entity (world, "Crate"), at);
	return (gdouble) at[1];
}

static void
test_winch (void)
{
	g_autoptr(LrgWorld3D) world = load_level (crane);
	LrgWinchComponent    *winch = get (world, "Winch", LRG_TYPE_WINCH_COMPONENT);
	LrgGearboxComponent  *brake = get (world, "Brake", LRG_TYPE_GEARBOX_COMPONENT);
	LrgDriveReading       now;
	gdouble               from;
	gdouble               wound;

	g_assert_cmpfloat (lrg_winch_component_get_length (winch), ==, 0.0);
	/* the brake holds it: 200 kg on 10 cm are 196 N m */
	play (world, 120);
	g_assert_cmpfloat_with_epsilon (lrg_winch_component_get_length (winch), 5.0, 1e-3);
	g_assert_cmpfloat_with_epsilon (lrg_winch_component_get_tension (winch), 200.0 * 9.81, 10.0);
	g_assert_cmpfloat_with_epsilon (height (world), 1.0, 0.01);
	/* up: what the drum gives is what the load takes */
	g_object_set (brake, "engaged", 0.0f, NULL);
	turn_switch (world, TRUE);
	play (world, 120);
	from = height (world);
	wound = lrg_winch_component_get_length (winch);
	play (world, 180);
	g_assert_cmpfloat (height (world), >, from + 0.5);
	g_assert_cmpfloat_with_epsilon (height (world) - from, wound - lrg_winch_component_get_length (winch), 0.01);
	g_assert_cmpfloat_with_epsilon (lrg_winch_component_get_tension (winch), 200.0 * 9.81, 30.0);
	g_assert_true (lrg_motor_component_read_drive (get (world, "Motor", LRG_TYPE_MOTOR_COMPONENT), &now));
	g_assert_cmpfloat_with_epsilon (0.8 * now.watts, 200.0 * 9.81 * (height (world) - from) / 3.0, 15.0);
	{
		/* and it moves as it seems to: what is lifted has a speed, which a sensor sees and
		 * which it keeps when the rope goes */
		LrgRigidBodyComponent *crate = get (world, "Crate", LRG_TYPE_RIGID_BODY_COMPONENT);
		gfloat                 v[3];

		lrg_dynamics_world_get_linear_velocity (lrg_world3d_get_physics (world), lrg_rigid_body_component_get_body_id (crate), v, NULL);
		g_assert_cmpfloat_with_epsilon ((gdouble) v[1], (height (world) - from) / 3.0, 0.01);
	}
	/* the current fails while the brake is open: down it goes, and turns the motor */
	turn_switch (world, FALSE);
	from = height (world);
	play (world, 60);
	g_assert_cmpfloat (height (world), <, from - 0.02);
	g_object_set (brake, "engaged", 1.0f, NULL);
	play (world, 60);
	from = height (world);
	play (world, 60);
	g_assert_cmpfloat_with_epsilon (height (world), from, 0.002);
	/* and up to the end of the rope, where it stops and does not go on */
	g_object_set (brake, "engaged", 0.0f, NULL);
	turn_switch (world, TRUE);
	play (world, 1500);
	g_assert_cmpfloat_with_epsilon (lrg_winch_component_get_length (winch), 1.0, 0.02);
	g_assert_cmpfloat_with_epsilon (height (world), 5.0, 0.05);
	g_assert_cmpfloat (fabs (shaft (world, "Winch").speed), <, 1e-6);
	/* the rope is cut */
	lrg_component_set_enabled (get (world, "Winch", LRG_TYPE_JOINT_COMPONENT), FALSE);
	play (world, 60);
	g_assert_cmpfloat (lrg_winch_component_get_tension (winch), ==, 0.0);
	g_assert_cmpfloat (height (world), <, 2.0);
}

/* A rope that gives like a spring gives as much on a winch as without one: by g over the
 * square of its frequency. */
static void
test_winch_spring (void)
{
	guint k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgWorld3D) world = load_level (crane);

		g_object_set (get (world, "Winch", LRG_TYPE_JOINT_COMPONENT), "spring-frequency", 1.0f, "spring-damping", 1.0f, NULL);
		if (k == 1)
			lrg_component_set_enabled (get (world, "Winch", LRG_TYPE_WINCH_COMPONENT), FALSE);
		play (world, 900);
		g_assert_cmpfloat_with_epsilon (1.0 - height (world), 9.81 / (4.0 * G_PI * G_PI), 0.01);
	}
}

static void
on_broken (LrgGearboxComponent *box,
           gpointer             data)
{
	LrgWorld3D *world = lrg_component_get_world3d (LRG_COMPONENT (box));
	guint      *how = data;

	how[1]++;
	if (how[0] == 1)
		(void) lrg_world3d_remove_entity (world, lrg_component_get_entity (LRG_COMPONENT (box)));
	else if (how[0] == 2)
	{
		(void) lrg_world3d_remove_entity (world, entity (world, "Machine"));
		(void) lrg_world3d_remove_entity (world, entity (world, "Shop"));
		(void) lrg_world3d_remove_entity (world, entity (world, "Motor"));
		(void) lrg_world3d_remove_entity (world, lrg_component_get_entity (LRG_COMPONENT (box)));
	}
}

static void
test_broken (gconstpointer data)
{
	g_autoptr(LrgWorld3D) world = load_level (workshop);
	LrgGearboxComponent  *belt = get (world, "Belt", LRG_TYPE_GEARBOX_COMPONENT);
	guint                 how[2] = { GPOINTER_TO_UINT (data), 0 };
	gboolean              broken;
	LrgDriveReading       now;

	play (world, 600);
	g_signal_connect (belt, "broken", G_CALLBACK (on_broken), how);
	g_object_set (belt, "breaks", TRUE, NULL);
	play (world, 10);
	g_assert_cmpuint (how[1], ==, 0);
	/* the fan jams */
	g_object_set (get (world, "Fan", LRG_TYPE_SHAFT_COMPONENT), "friction", 100.0f, NULL);
	play (world, 10);
	g_assert_cmpuint (how[1], ==, 1);
	if (how[0] != 0)
		return;
	g_object_get (belt, "broken", &broken, NULL);
	g_assert_true (broken);
	g_assert_false (lrg_gearbox_component_read (belt, &now));
	g_assert_cmpfloat (shaft (world, "Fan").speed, ==, 0.0);
	g_assert_cmpfloat (shaft (world, "Saw").speed / RPM, >, 2800.0);
	/* a new one */
	g_object_set (get (world, "Fan", LRG_TYPE_SHAFT_COMPONENT), "friction", 0.0f, NULL);
	g_object_set (belt, "broken", FALSE, "breaks", FALSE, NULL);
	play (world, 300);
	g_assert_cmpfloat_with_epsilon (shaft (world, "Fan").speed, 0.5 * shaft (world, "Saw").speed, 1e-6);
}

/* Parts come and go; ends that are not there are not the housing. */
static void
test_changes (void)
{
	g_autoptr(LrgWorld3D) world = load_level (workshop);
	LrgMachineComponent  *machine = lrg_machine_component_find (world);
	LrgDriveReading       now;
	gdouble               before;

	play (world, 600);
	(void) lrg_world3d_remove_entity (world, entity (world, "Fan"));
	before = shaft (world, "Saw").speed;
	play (world, 60);
	g_assert_cmpfloat (shaft (world, "Saw").speed, >, before);
	g_assert_false (lrg_gearbox_component_read (get (world, "Belt", LRG_TYPE_GEARBOX_COMPONENT), &now));
	/* without what the motor is on it has none, and the wires know it */
	lrg_component_set_enabled (get (world, "Saw", LRG_TYPE_SHAFT_COMPONENT), FALSE);
	play (world, 3);
	g_assert_cmpfloat (fabs (part (world, "Motor").amps), <, 1e-6);
	lrg_component_set_enabled (get (world, "Saw", LRG_TYPE_SHAFT_COMPONENT), TRUE);
	play (world, 300);
	g_assert_cmpfloat (shaft (world, "Saw").speed / RPM, >, 2900.0);
	/* no machine: nothing turns, and nothing is left in it */
	lrg_component_set_enabled (LRG_COMPONENT (machine), FALSE);
	g_assert_null (lrg_machine_component_find (world));
	play (world, 3);
	g_assert_false (lrg_shaft_component_read (get (world, "Saw", LRG_TYPE_SHAFT_COMPONENT), &now));
	g_assert_cmpfloat (fabs (part (world, "Motor").amps), <, 1e-6);
	lrg_component_set_enabled (LRG_COMPONENT (machine), TRUE);
	play (world, 300);
	g_assert_cmpfloat (shaft (world, "Saw").speed / RPM, >, 2900.0);
}

/* A wheel turns the fan on its entity as current would. */
static void
test_powers (void)
{
	static const gchar text[] =
		"type: level\n"
		"name: powers\n"
		"nodes:\n"
		"  - name: Machine\n"
		"    components:\n"
		"      - {type: machine3d}\n"
		"  - name: Pump\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: static}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.1, half-extent-y: 0.1, half-extent-z: 0.1}}\n"
		"      - {type: joint3d, props: {kind: hinge, axis-y: 1, motor-velocity: 4, motor-max-force: 50, target-guid: e2000000-0000-4000-8000-000000000001}}\n"
		"      - {type: shaft3d, props: {drive: 5, drive-rpm: 750, load-rpm: 1500, powers: true}}\n"
		"  - name: Blade\n"
		"    guid: e2000000-0000-4000-8000-000000000001\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 2, gravity-factor: 0}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 0.05, half-extent-y: 0.05, half-extent-z: 0.05}}\n";
	g_autoptr(LrgWorld3D) world = load_level (text);
	LrgShaftComponent    *shaft3d = get (world, "Pump", LRG_TYPE_SHAFT_COMPONENT);
	LrgPower              power;

	(void) power;
	play (world, 1200);
	g_assert_cmpfloat_with_epsilon (shaft (world, "Pump").speed / RPM, 750.0, 5.0);
	{
		LrgJoint *joint = lrg_joint_component_get_joint (get (world, "Pump", LRG_TYPE_JOINT_COMPONENT));
		gfloat    velocity;

		g_assert_nonnull (joint);
		velocity = lrg_joint_get_motor_target_velocity (joint, LRG_JOINT_AXIS_ROTATION_X);
		g_assert_cmpfloat_with_epsilon (fabsf (velocity), 2.0f, 0.05f);
		/* and by itself when it does not any more */
		g_object_set (shaft3d, "powers", FALSE, NULL);
		play (world, 2);
		velocity = lrg_joint_get_motor_target_velocity (joint, LRG_JOINT_AXIS_ROTATION_X);
		g_assert_cmpfloat_with_epsilon (fabsf (velocity), 4.0f, 1e-5f);
	}
}

/* ========================================================================== */

static const gchar *const levels[] = { workshop, mill, crane };
static const gchar *const seen[] = { "Saw", "Wheel", "Winch" };

static void
begin (LrgWorld3D *world,
       guint       which)
{
	if (which == 2)
	{
		g_object_set (get (world, "Brake", LRG_TYPE_GEARBOX_COMPONENT), "engaged", 0.25f, NULL);
		turn_switch (world, TRUE);
	}
}

static void
test_saved (gconstpointer data)
{
	const guint               which = GPOINTER_TO_UINT (data);
	g_autoptr(LrgWorld3D)     world = load_level (levels[which]);
	g_autoptr(LrgWorld3D)     other = load_level (levels[which]);
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autofree gchar         *text = NULL;
	g_autoptr(GError)         error = NULL;
	LrgSaveable              *from[2];
	LrgSaveable              *to[2];
	guint                     i;

	begin (world, which);
	play (world, 90);
	from[0] = LRG_SAVEABLE (lrg_electric_component_find (world));
	from[1] = LRG_SAVEABLE (lrg_machine_component_find (world));
	to[0] = LRG_SAVEABLE (lrg_electric_component_find (other));
	to[1] = LRG_SAVEABLE (lrg_machine_component_find (other));
	g_assert_true (g_str_has_prefix (lrg_saveable_get_save_id (from[1]), "machine-"));
	for (i = 0; i < 2; i++)
	{
		lrg_save_context_begin_section (out, i == 0 ? "electric" : "machine");
		g_assert_true (lrg_saveable_save (from[i], out, &error));
		lrg_save_context_end_section (out);
	}
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	for (i = 0; i < 2; i++)
	{
		g_assert_true (lrg_save_context_enter_section (in, i == 0 ? "electric" : "machine"));
		g_assert_true (lrg_saveable_load (to[i], in, &error));
		g_assert_no_error (error);
		lrg_save_context_leave_section (in);
	}
	play (world, 1);
	play (other, 1);
	/* where its load hangs is for the physics to save */
	if (which != 2)
	{
		g_assert_cmpfloat_with_epsilon (shaft (other, seen[which]).speed, shaft (world, seen[which]).speed, 0.02 * fabs (shaft (world, seen[which]).speed));
		g_assert_cmpfloat_with_epsilon (shaft (other, seen[which]).turned, shaft (world, seen[which]).turned, 1e-3 * shaft (world, seen[which]).turned);
	}
	if (which == 2)
	{
		gfloat engaged;

		g_object_get (get (other, "Brake", LRG_TYPE_GEARBOX_COMPONENT), "engaged", &engaged, NULL);
		g_assert_cmpfloat (engaged, ==, 0.25f);
		g_assert_cmpfloat_with_epsilon (lrg_winch_component_get_length (get (other, "Winch", LRG_TYPE_WINCH_COMPONENT)),
		                                lrg_winch_component_get_length (get (world, "Winch", LRG_TYPE_WINCH_COMPONENT)), 0.02);
	}
}

static void
test_saved_unfit (void)
{
	static const gchar *const bad[] = { "", "[", "[(1,'a')]", "nonsense", "[(byte 0x00, 'Saw', [nan])]" };
	g_autoptr(LrgWorld3D)     world = load_level (workshop);
	LrgSaveable              *machine = LRG_SAVEABLE (lrg_machine_component_find (world));
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
		g_autoptr(LrgSaveContext) in = NULL;
		g_autofree gchar         *text = NULL;
		g_autoptr(GError)         error = NULL;
		gboolean                  taken;

		lrg_save_context_write_string (out, "machine", bad[i]);
		text = lrg_save_context_to_string (out, NULL);
		in = lrg_save_context_new_for_load (text, NULL);
		taken = lrg_saveable_load (machine, in, &error);
		g_assert_true (taken == (error == NULL));
		g_assert_true (taken == (i == 4));
		/* it has fewer numbers than a shaft: told, and left as it was */
		if (taken)
			g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*Saw*");
		play (world, 1);
		g_test_assert_expected_messages ();
	}
	play (world, 600);
	g_assert_cmpfloat (shaft (world, "Saw").speed / RPM, >, 2800.0);
}

static GBytes *
keep (LrgWorld3D *world)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_electric_component_find (world)), buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_machine_component_find (world)), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static void
bring (LrgWorld3D *world,
       GBytes     *bytes)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
	g_autoptr(GError)         error = NULL;

	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_electric_component_find (world)), buffer, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_machine_component_find (world)), buffer, &error));
	g_assert_no_error (error);
}

static void
compare (GBytes *now,
         GBytes *then,
         guint   from,
         guint   step)
{
	gsize         a;
	gsize         b;
	const guint8 *x = g_bytes_get_data (now, &a);
	const guint8 *y = g_bytes_get_data (then, &b);
	gsize         i;

	for (i = 0; i < MIN (a, b) && x[i] == y[i]; i++)
		;
	if (a != b || i < a)
		g_error ("back at %u it is another in step %u: byte %" G_GSIZE_FORMAT " of %" G_GSIZE_FORMAT " and %" G_GSIZE_FORMAT, from, step, i, a, b);
}

/* A state holds the pull that the next step will feel, not that of the step before. */
static void
test_winch_state (void)
{
	g_autoptr(LrgWorld3D) world = load_level (crane);
	g_autoptr(LrgWorld3D) other = load_level (crane);
	g_autoptr(GBytes)     bytes = NULL;
	LrgJoint             *rope;
	gfloat                force[3];
	gdouble               pull;

	play (other, 1);
	g_object_set (get (world, "Brake", LRG_TYPE_GEARBOX_COMPONENT), "engaged", 0.0f, NULL);
	turn_switch (world, TRUE);
	play (world, 55);
	rope = lrg_joint_component_get_joint (get (world, "Winch", LRG_TYPE_JOINT_COMPONENT));
	lrg_joint_get_applied_force (rope, force);
	pull = sqrt ((gdouble) force[0] * (gdouble) force[0] + (gdouble) force[1] * (gdouble) force[1] + (gdouble) force[2] * (gdouble) force[2]);
	g_assert_cmpfloat (pull, >, 100.0);
	bytes = keep (world);
	bring (other, bytes);
	g_assert_cmpfloat (lrg_winch_component_get_tension (get (other, "Winch", LRG_TYPE_WINCH_COMPONENT)), ==, pull);
	/* and handing it on changes nothing */
	{
		g_autoptr(GBytes) again = keep (other);

		compare (again, bytes, 0, 0);
	}
}

/* Back at any step and on from there it is the same to the bit; also in another copy of
 * the level that has not run. */
static void
test_stateful (gconstpointer data)
{
	const guint           which = GPOINTER_TO_UINT (data);
	g_autoptr(LrgWorld3D) world = load_level (levels[which]);
	g_autoptr(LrgWorld3D) other = load_level (levels[which]);
	g_autoptr(GPtrArray)  states = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	guint                 i;
	gfloat                a[4];
	gfloat                b[4];

	begin (world, which);
	for (i = 0; i < 90; i++)
	{
		play (world, 1);
		g_ptr_array_add (states, keep (world));
	}
	lrg_entity3d_get_rotation (entity (world, seen[which]), a);
	/* what pulls at a winch comes from the physics, which is not in this state */
	for (i = 0; i < 90 && which != 2; i += 7)
	{
		guint k;

		bring (i % 2 == 0 ? world : other, g_ptr_array_index (states, i));
		for (k = i; k < 90; k++)
		{
			g_autoptr(GBytes) now = NULL;

			if (k > i)
				play (i % 2 == 0 ? world : other, 1);
			now = keep (i % 2 == 0 ? world : other);
			compare (now, g_ptr_array_index (states, k), i, k);
		}
	}
	bring (other, g_ptr_array_index (states, 89));
	{
		g_autoptr(GBytes) now = keep (other);

		compare (now, g_ptr_array_index (states, 89), 89, 89);
	}
	lrg_entity3d_get_rotation (entity (other, seen[which]), b);
	for (i = 0; i < 4; i++)
		g_assert_cmpfloat (a[i], ==, b[i]);
}

/* A part that came after the state was kept, one that has gone since, and damage. */
static void
test_stateful_other (void)
{
	g_autoptr(LrgWorld3D) world = load_level (workshop);
	g_autoptr(GBytes)     state = NULL;
	LrgSimStateful       *machine = LRG_SIM_STATEFUL (lrg_machine_component_find (world));
	LrgEntity3D          *more = lrg_entity3d_new_with_name ("Stone");
	LrgShaftComponent    *stone = lrg_shaft_component_new (3.0f);
	LrgDriveReading       now;
	gdouble               speed;
	gsize                 i;

	play (world, 60);
	speed = shaft (world, "Saw").speed;
	state = keep (world);
	g_object_set (stone, "rpm", 60.0f, NULL);
	lrg_entity3d_add_component (more, LRG_COMPONENT (stone));
	lrg_world3d_add_entity (world, more);
	g_object_unref (stone);
	g_object_unref (more);
	play (world, 60);
	(void) lrg_world3d_remove_entity (world, entity (world, "Fan"));
	play (world, 60);
	bring (world, state);
	g_assert_cmpfloat (shaft (world, "Saw").speed, ==, speed);
	play (world, 1);
	g_assert_true (lrg_shaft_component_read (stone, &now));
	g_assert_cmpfloat (now.speed, >, 0.0);
	g_assert_cmpuint (lrg_machine_component_find_shaft (LRG_MACHINE_COMPONENT (machine), entity (world, "Shop")), ==, 0);
	/* cut anywhere it is refused, and nothing has changed */
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autoptr(GBytes)         whole = NULL;

		lrg_sim_stateful_save_state (machine, buffer);
		whole = lrg_state_buffer_to_bytes (buffer);
		for (i = 0; i < g_bytes_get_size (whole); i++)
		{
			g_autoptr(GBytes)         cut = g_bytes_new_from_bytes (whole, 0, i);
			g_autoptr(LrgStateBuffer) from = lrg_state_buffer_new_from_bytes (cut);
			g_autoptr(LrgStateBuffer) again = lrg_state_buffer_new ();
			g_autoptr(GBytes)         after = NULL;
			g_autoptr(GError)         error = NULL;

			g_assert_false (lrg_sim_stateful_load_state (machine, from, &error));
			g_assert_nonnull (error);
			lrg_sim_stateful_save_state (machine, again);
			after = lrg_state_buffer_to_bytes (again);
			g_assert_true (g_bytes_equal (after, whole));
		}
		/* and whatever is wrong in it, it does not crash */
		for (i = 0; i < 4000; i++)
		{
			gsize                     size;
			g_autofree guint8        *bytes = g_memdup2 (g_bytes_get_data (whole, NULL), g_bytes_get_size (whole));
			g_autoptr(GBytes)         damaged = NULL;
			g_autoptr(LrgStateBuffer) from = NULL;
			guint                     k;

			size = g_bytes_get_size (whole);
			for (k = 0; k < 3; k++)
				bytes[g_test_rand_int_range (0, (gint32) size)] ^= (guint8) (1 << g_test_rand_int_range (0, 8));
			damaged = g_bytes_new_take (g_steal_pointer (&bytes), size);
			from = lrg_state_buffer_new_from_bytes (damaged);
			if (lrg_sim_stateful_load_state (machine, from, NULL))
				play (world, 1);
		}
	}
}

/* ========================================================================== */

static gdouble
render_level (LrgMotorSound *sound,
              gdouble       *most)
{
	gfloat  out[512];
	gdouble sum = 0.0;
	guint   i;
	guint   k;

	*most = 0.0;
	for (k = 0; k < 200; k++)
	{
		memset (out, 0, sizeof out);
		g_assert_true (lrg_audio_source_render (LRG_AUDIO_SOURCE (sound), out, 512, 1, 48000));
		for (i = 0; i < 512 && k >= 50; i++)
		{
			g_assert_true (isfinite (out[i]));
			sum += (gdouble) out[i] * (gdouble) out[i];
			*most = MAX (*most, fabs ((gdouble) out[i]));
		}
	}
	return sum > 0.0 ? 20.0 * log10 (sqrt (sum / (150.0 * 512.0)) / 2e-5) : 0.0;
}

static void
test_sound (void)
{
	g_autoptr(LrgMotorSound) sound = lrg_motor_sound_new (48000, 3);
	gdouble                  most;
	guint                    i;

	/* 17 + 17 log kW + 15 log rpm under 40 kW, 28 + 10 log kW + 15 log rpm above */
	g_assert_cmpfloat_with_epsilon (lrg_motor_sound_get_level (1000.0f, 1000.0f), 62.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon (lrg_motor_sound_get_level (10000.0f, 1000.0f), 79.0f, 1e-3f);
	g_assert_cmpfloat_with_epsilon (lrg_motor_sound_get_level (100000.0f, -1000.0f), 93.0f, 1e-3f);
	g_assert_cmpfloat (lrg_motor_sound_get_level (1000.0f, 0.0f), ==, 0.0f);
	g_assert_cmpfloat (lrg_motor_sound_get_level (-1.0f, 1000.0f), ==, 0.0f);
	/* nothing said is silence */
	g_assert_cmpfloat (render_level (sound, &most), ==, 0.0);
	/* and what is said is as loud as the rule has it, at any speed */
	for (i = 0; i < 4; i++)
	{
		const gfloat rpm = 500.0f * (gfloat) (1u << i);

		lrg_motor_sound_set (sound, 1500.0f, rpm, 1.0f, 0.0f);
		g_assert_cmpfloat_with_epsilon (render_level (sound, &most), lrg_motor_sound_get_level (1500.0f, rpm), 1.5);
	}
	/* one that is held hums, on direct current it does not */
	lrg_motor_sound_set (sound, 1500.0f, 0.0f, 5.0f, 50.0f);
	g_assert_cmpfloat (render_level (sound, &most), >, 50.0);
	lrg_motor_sound_set (sound, 1500.0f, 0.0f, 5.0f, 0.0f);
	(void) render_level (sound, &most);
	g_assert_cmpfloat (render_level (sound, &most), <, 1.0);
	lrg_motor_sound_set (sound, NAN, INFINITY, NAN, -3.0f);
	(void) render_level (sound, &most);
}

static void
test_heard (void)
{
	g_autoptr(LrgWorld3D) world = load_level (workshop);
	LrgEntity3D          *ears = lrg_entity3d_new_with_name ("Ears");
	LrgAirSoundComponent *air = lrg_air_sound_component_new ();
	LrgAirSound          *system;
	guint                 with;

	lrg_entity3d_add_component (ears, LRG_COMPONENT (air));
	lrg_world3d_add_entity (world, ears);
	g_object_unref (air);
	g_object_unref (ears);
	system = lrg_air_sound_component_get_sound (air);
	play (world, 60);
	with = lrg_air_sound_get_n_playing (system);
	g_assert_cmpuint (with, ==, 1);
	g_object_set (get (world, "Motor", LRG_TYPE_MOTOR_COMPONENT), "loudness", 0.0f, NULL);
	play (world, 30);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (system), ==, 0);
	g_object_set (get (world, "Motor", LRG_TYPE_MOTOR_COMPONENT), "loudness", 1.0f, NULL);
	play (world, 5);
	(void) lrg_world3d_remove_entity (world, entity (world, "Motor"));
	play (world, 30);
	g_assert_cmpuint (lrg_air_sound_get_n_playing (system), ==, 0);
}

static void
test_made (void)
{
	g_autoptr(LrgMachineComponent)   machine = lrg_machine_component_new ();
	g_autoptr(LrgGeneratorComponent) generator = lrg_generator_component_new ();
	g_autoptr(LrgMotorComponent)     motor = lrg_motor_component_new ();
	g_autoptr(LrgWinchComponent)     winch = lrg_winch_component_new (0.25f);
	g_autoptr(LrgGearboxComponent)   box = lrg_gearbox_component_new (LRG_DRIVE_LINK_BELT, "A", "B");
	LrgDriveReading                  now;
	gfloat                           radius;
	gchar                           *from;

	g_assert_nonnull (lrg_machine_component_get_train (machine));
	g_assert_false (lrg_motor_component_read_drive (motor, &now));
	g_assert_false (lrg_motor_component_read_drive (LRG_MOTOR_COMPONENT (generator), &now));
	g_assert_false (lrg_gearbox_component_read (box, &now));
	g_assert_cmpfloat (lrg_winch_component_get_tension (winch), ==, 0.0);
	g_object_get (winch, "radius", &radius, NULL);
	g_assert_cmpfloat (radius, ==, 0.25f);
	g_object_get (box, "from", &from, NULL);
	g_assert_cmpstr (from, ==, "A");
	g_free (from);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/machine-level/motor", test_motor);
	g_test_add_func ("/machine-level/seen", test_seen);
	g_test_add_func ("/machine-level/generator", test_generator);
	g_test_add_func ("/machine-level/winch", test_winch);
	g_test_add_func ("/machine-level/winch-spring", test_winch_spring);
	g_test_add_func ("/machine-level/winch-state", test_winch_state);
	g_test_add_data_func ("/machine-level/broken", GUINT_TO_POINTER (0), test_broken);
	g_test_add_data_func ("/machine-level/broken/removes-itself", GUINT_TO_POINTER (1), test_broken);
	g_test_add_data_func ("/machine-level/broken/removes-all", GUINT_TO_POINTER (2), test_broken);
	g_test_add_func ("/machine-level/changes", test_changes);
	g_test_add_func ("/machine-level/powers", test_powers);
	g_test_add_data_func ("/machine-level/saved/workshop", GUINT_TO_POINTER (0), test_saved);
	g_test_add_data_func ("/machine-level/saved/mill", GUINT_TO_POINTER (1), test_saved);
	g_test_add_data_func ("/machine-level/saved/crane", GUINT_TO_POINTER (2), test_saved);
	g_test_add_func ("/machine-level/saved/unfit", test_saved_unfit);
	g_test_add_data_func ("/machine-level/stateful/workshop", GUINT_TO_POINTER (0), test_stateful);
	g_test_add_data_func ("/machine-level/stateful/mill", GUINT_TO_POINTER (1), test_stateful);
	g_test_add_data_func ("/machine-level/stateful/crane", GUINT_TO_POINTER (2), test_stateful);
	g_test_add_func ("/machine-level/stateful/other", test_stateful_other);
	g_test_add_func ("/machine-level/sound", test_sound);
	g_test_add_func ("/machine-level/heard", test_heard);
	g_test_add_func ("/machine-level/made", test_made);
	return g_test_run ();
}
