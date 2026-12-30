/* test-hydraulics-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * hydraulics3d and cylinder3d in a level: an arm on a hinge is lifted, held and let down
 * by a cylinder, and all of it goes on from what was saved.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define STEP (1.0f / 60.0f)
#define G    9.81

/* A post that stands, an arm of 500 kg on a hinge 1 m up whose middle is 1.5 m out, and a
 * cylinder from the foot of the post to a pin 1 m out along the arm */
static const gchar level[] =
	"type: level\n"
	"name: crane\n"
	"nodes:\n"
	"  - name: Post\n"
	"    guid: b1000000-0000-4000-8000-000000000001\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.1, half-extent-y: 0.1, half-extent-z: 0.1, offset-y: -0.5}}\n"
	"      - {type: hydraulics3d, props: {flow: 60, pressure: 200, power: 20}}\n"
	"    children:\n"
	"      - name: Lift\n"
	"        guid: b1000000-0000-4000-8000-000000000002\n"
	"        components:\n"
	"          - {type: cylinder3d, props: {to: Pin, bore: 80, rod: 50, shortest: 0.9, stroke: 0.8, most-speed: 0.2}}\n"
	"        children:\n"
	"          - {name: barrel, guid: b1000000-0000-4000-8000-000000000003}\n"
	"          - {name: rod, guid: b1000000-0000-4000-8000-000000000004}\n"
	"  - name: Arm\n"
	"    guid: b1000000-0000-4000-8000-000000000005\n"
	"    transform: {location: [1.5, 1, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 500}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.4, half-extent-y: 0.1, half-extent-z: 0.1}}\n"
	"      - {type: joint3d, props: {kind: hinge, target-guid: b1000000-0000-4000-8000-000000000001, anchor-x: -1.5, axis-x: 0, axis-y: 0, axis-z: 1}}\n"
	"    children:\n"
	"      - {name: Pin, guid: b1000000-0000-4000-8000-000000000006, transform: {location: [-0.5, 0, 0]}}\n";

typedef struct
{
	LrgWorld3D             *world;
	LrgEntity3D            *arm;
	LrgEntity3D            *pin;
	LrgHydraulicsComponent *pump;
	LrgCylinderComponent   *lift;
} Crane;

static void
play (Crane   *c,
      gdouble  seconds)
{
	gint i;

	for (i = 0; i < (gint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (c->world, STEP);
}

static void
open_crane (Crane *c)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, level, -1, &error);

	g_assert_no_error (error);
	c->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (c->world);
	g_assert_true (lrg_level_instantiate_3d (from, c->world, NULL, &error));
	g_assert_no_error (error);
	c->arm = lrg_world3d_find_by_name (c->world, "Arm");
	c->pin = lrg_world3d_find_by_name (c->world, "Pin");
	c->pump = LRG_HYDRAULICS_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (c->world, "Post"), LRG_TYPE_HYDRAULICS_COMPONENT));
	c->lift = LRG_CYLINDER_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (c->world, "Lift"), LRG_TYPE_CYLINDER_COMPONENT));
	play (c, 1.0);
}

static gdouble
get (gpointer     of,
     const gchar *name)
{
	gfloat out;

	g_object_get (of, name, &out, NULL);
	return (gdouble) out;
}

/* rad that the arm is up */
static gdouble
get_angle (Crane *c)
{
	gfloat at[3];

	lrg_entity3d_get_world_position (c->arm, at);
	return atan2 ((gdouble) at[1] - 1.0, (gdouble) at[0]);
}

/* m between the ends of the cylinder, from the picture */
static gdouble
get_reach (Crane *c)
{
	gfloat at[3];

	lrg_entity3d_get_world_position (c->pin, at);
	return sqrt ((gdouble) (at[0] * at[0] + at[1] * at[1] + at[2] * at[2]));
}

/* With the lever in the middle it holds the arm, with the force of the lever rule */
static void
test_holds (void)
{
	Crane               c;
	LrgHydraulicReading now;
	gdouble             before, wants;

	open_crane (&c);
	g_assert_nonnull (lrg_hydraulics_component_get_circuit (c.pump));
	g_assert_true (lrg_cylinder_component_read (c.lift, &now));
	before = get_angle (&c);
	g_assert_cmpfloat_with_epsilon (before, 0.0, 0.02);
	play (&c, 5.0);
	g_assert_cmpfloat_with_epsilon (get_angle (&c), before, 0.002);
	/* 500 kg 1.5 m out, a push at 45 degrees 1 m out */
	wants = 500.0 * G * 1.5 / sin (0.25 * G_PI);
	g_test_message ("holds with %.0f N of %.0f, %.1f bar", get (c.lift, "force"), wants, get (c.lift, "pressure"));
	g_assert_cmpfloat_with_epsilon (get (c.lift, "force"), wants, 0.04 * wants);
	g_assert_cmpfloat_with_epsilon (get (c.lift, "length") + 0.9, get_reach (&c), 0.005);
	g_assert_cmpfloat (get (c.pump, "feed"), >, 100.0);
	g_object_unref (c.world);
}

/* It goes at its speed, stops at its ends, and comes back down */
static void
test_moves (void)
{
	Crane   c;
	gdouble before, speed;

	open_crane (&c);
	before = get (c.lift, "length");
	g_object_set (c.lift, "lever", 0.5, NULL);
	play (&c, 0.5);
	speed = (get (c.lift, "length") - before) / 0.5;
	g_test_message ("half a lever: %.3f m/s", speed);
	g_assert_cmpfloat (speed, >, 0.08);
	g_assert_cmpfloat (speed, <, 0.12);
	g_object_set (c.lift, "lever", 0.0, NULL);
	play (&c, 0.5);
	before = get (c.lift, "length");
	play (&c, 2.0);
	g_assert_cmpfloat_with_epsilon (get (c.lift, "length"), before, 0.002);
	/* down to where the arm hangs on the end of its stroke */
	g_object_set (c.lift, "lever", -1.0, NULL);
	play (&c, 10.0);
	g_test_message ("all in: %.4f m, reach %.4f", get (c.lift, "length"), get_reach (&c));
	g_assert_cmpfloat (get_reach (&c), >, 0.895);
	g_assert_cmpfloat (get_reach (&c), <, 0.93);
	g_object_set (c.lift, "lever", 1.0, NULL);
	play (&c, 14.0);
	g_assert_cmpfloat (get_reach (&c), >, 1.66);
	g_assert_cmpfloat (get_reach (&c), <, 1.705);
	g_object_unref (c.world);
}

/* No pump, no lift; but a load can be let down.  A cut hose lets it fall. */
static void
test_pump_and_leak (void)
{
	Crane   c;
	gdouble before;

	open_crane (&c);
	g_object_set (c.pump, "running", FALSE, NULL);
	play (&c, 2.0);
	before = get_angle (&c);
	g_object_set (c.lift, "lever", 1.0, NULL);
	play (&c, 2.0);
	g_assert_cmpfloat (get_angle (&c), <, before + 0.02);
	g_object_set (c.lift, "lever", 0.0, NULL);
	play (&c, 0.5);
	before = get_angle (&c);
	g_assert_cmpfloat (get (c.pump, "leaked"), ==, 0.0);
	g_object_set (c.lift, "leak", 20.0, NULL);
	play (&c, 3.0);
	g_test_message ("cut: from %.3f to %.3f rad, %.2f l out", before, get_angle (&c), get (c.pump, "leaked"));
	g_assert_cmpfloat (get_angle (&c), <, before - 0.03);
	g_assert_cmpfloat (get (c.pump, "leaked"), >, 0.1);
	g_object_unref (c.world);
}

/* Barrel and rod lie along it, each with its x to the other end */
static void
test_look (void)
{
	Crane        c;
	LrgEntity3D *parts[2];
	gfloat       pin[3], at[3], q[4];
	guint        i;

	open_crane (&c);
	g_object_set (c.lift, "lever", 1.0, NULL);
	play (&c, 1.0);
	parts[0] = lrg_world3d_find_by_name (c.world, "barrel");
	parts[1] = lrg_world3d_find_by_name (c.world, "rod");
	lrg_entity3d_get_world_position (c.pin, pin);
	for (i = 0; i < 2u; i++)
	{
		const gdouble sign = i == 0 ? 1.0 : -1.0;
		const gdouble reach = get_reach (&c);

		lrg_entity3d_get_world_position (parts[i], at);
		lrg_entity3d_get_world_rotation (parts[i], q);
		g_assert_cmpfloat_with_epsilon ((gdouble) at[0], i == 0 ? 0.0 : (gdouble) pin[0], 0.01);
		g_assert_cmpfloat_with_epsilon (1.0 - 2.0 * (gdouble) (q[1] * q[1] + q[2] * q[2]), sign * (gdouble) pin[0] / reach, 0.01);
		g_assert_cmpfloat_with_epsilon (2.0 * (gdouble) (q[0] * q[1] + q[2] * q[3]), sign * (gdouble) pin[1] / reach, 0.01);
		/* the pin stays level */
		g_assert_cmpfloat_with_epsilon (1.0 - 2.0 * (gdouble) (q[0] * q[0] + q[1] * q[1]), 1.0, 1e-4);
	}
	/* or its own two ends are the picture */
	g_object_set (c.lift, "aims", TRUE, NULL);
	play (&c, 0.2);
	lrg_entity3d_get_world_position (c.pin, pin);
	lrg_entity3d_get_world_rotation (c.pin, q);
	g_assert_cmpfloat_with_epsilon (1.0 - 2.0 * (gdouble) (q[1] * q[1] + q[2] * q[2]), -(gdouble) pin[0] / get_reach (&c), 0.01);
	g_assert_cmpfloat_with_epsilon (get (c.lift, "length") + 0.9, get_reach (&c), 0.01);
	g_object_unref (c.world);
}

/* A cylinder leaves and comes back, its numbers change, the pump goes */
static void
test_changes (void)
{
	Crane               c;
	LrgHydraulicReading now;

	open_crane (&c);
	g_object_set (c.lift, "bore", 100.0, NULL);
	play (&c, 1.0);
	g_assert_true (lrg_cylinder_component_read (c.lift, &now));
	lrg_component_set_enabled (LRG_COMPONENT (c.lift), FALSE);
	play (&c, 1.0);
	g_assert_false (lrg_cylinder_component_read (c.lift, &now));
	g_assert_cmpfloat (get_angle (&c), <, -0.5);
	lrg_component_set_enabled (LRG_COMPONENT (c.lift), TRUE);
	play (&c, 0.1);
	g_assert_true (lrg_cylinder_component_read (c.lift, &now));
	lrg_entity3d_remove_component (lrg_component_get_entity (LRG_COMPONENT (c.lift)), LRG_COMPONENT (c.lift));
	play (&c, 0.5);
	lrg_component_set_enabled (LRG_COMPONENT (c.pump), FALSE);
	play (&c, 0.1);
	g_assert_null (lrg_hydraulics_component_get_circuit (c.pump));
	g_object_unref (c.world);
}

/* A wrong level says so once, and goes on */
static void
test_wrong (void)
{
	Crane                           c;
	g_autoptr(LrgCylinderComponent) none = lrg_cylinder_component_new ("Nobody");

	open_crane (&c);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*cylinder3d of 'Arm': there is no entity that 'to' names*");
	lrg_entity3d_add_component (c.arm, LRG_COMPONENT (none));
	play (&c, 0.5);
	g_test_assert_expected_messages ();
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*both of its ends are on one body*");
	g_object_set (none, "to", "Pin", NULL);
	play (&c, 0.5);
	g_test_assert_expected_messages ();
	g_object_unref (c.world);
}

/* Both ways of saving go on to the bit */
static void
test_saved (void)
{
	Crane                     a, b, d;
	g_autoptr(LrgStateBuffer) was = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) back = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(LrgSaveContext) saves = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) loads = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	const gchar              *id;

	open_crane (&a);
	g_object_set (a.lift, "lever", 0.7, NULL);
	play (&a, 0.4);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a.pump), was);
	bytes = lrg_state_buffer_to_bytes (was);
	id = lrg_saveable_get_save_id (LRG_SAVEABLE (a.pump));
	lrg_save_context_begin_section (saves, id);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (a.pump), saves, &error));
	lrg_save_context_end_section (saves);
	text = lrg_save_context_to_string (saves, &error);
	g_assert_no_error (error);
	play (&a, 0.5);

	open_crane (&b);
	back = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b.pump), back, &error));
	g_assert_no_error (error);
	play (&b, 0.5);
	g_assert_cmpfloat (get_angle (&b), ==, get_angle (&a));
	g_assert_cmpfloat (get (b.lift, "force"), ==, get (a.lift, "force"));

	open_crane (&d);
	loads = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (loads, id));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (d.pump), loads, &error));
	play (&d, 0.5);
	g_assert_cmpfloat (get_angle (&d), ==, get_angle (&a));

	/* damaged: refused, and nothing has changed */
	{
		gsize                     size;
		const guint8             *data = g_bytes_get_data (bytes, &size);
		g_autoptr(GBytes)         cut = g_bytes_new (data, size / 2);
		g_autoptr(LrgStateBuffer) half = lrg_state_buffer_new_from_bytes (cut);
		const gdouble             before = get_angle (&d);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (d.pump), half, &error));
		g_assert_nonnull (error);
		lrg_world3d_step (a.world, STEP);
		lrg_world3d_step (d.world, STEP);
		g_assert_cmpfloat (get_angle (&d), ==, get_angle (&a));
		g_assert_cmpfloat (get_angle (&d), !=, before);
	}
	g_object_unref (a.world);
	g_object_unref (b.world);
	g_object_unref (d.world);
}

int
main (int    argc,
      char **argv)
{
	g_autoptr(LrgHydraulicsComponent) pump = NULL;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	pump = lrg_hydraulics_component_new ();
	g_assert_null (lrg_hydraulics_component_get_circuit (pump));
	g_test_add_func ("/hydraulics-level/holds", test_holds);
	g_test_add_func ("/hydraulics-level/moves", test_moves);
	g_test_add_func ("/hydraulics-level/pump-and-leak", test_pump_and_leak);
	g_test_add_func ("/hydraulics-level/look", test_look);
	g_test_add_func ("/hydraulics-level/changes", test_changes);
	g_test_add_func ("/hydraulics-level/wrong", test_wrong);
	g_test_add_func ("/hydraulics-level/saved", test_saved);
	return g_test_run ();
}
