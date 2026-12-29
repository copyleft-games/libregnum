/* test-electric-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Electric things in levels: written as text, played, switched, plugged in elsewhere,
 * thrown away in their own signals, saved, rolled back.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

static const gchar box_text[] =
	"type: circuit\n"
	"parts:\n"
	"  main:    { kind: residual, from: feed }\n"
	"  light:   { kind: breaker, from: main, amps: 10 }\n"
	"  kitchen: { kind: breaker, from: main, amps: 16 }\n"
	"  lamp:    { kind: lamp, from: light }\n";

/* %s is the file of the box. */
static const gchar level_text[] =
	"type: level\n"
	"name: electric-test\n"
	"nodes:\n"
	"  - name: Electric\n"
	"    components:\n"
	"      - {type: electric3d, props: {ambient: 300}}\n"
	"  - name: Lamp\n"
	"    transform: {location: [10, 2, 0]}\n"
	"    components:\n"
	"      - {type: circuit3d, props: {from: Switch, circuit-path: '%s'}}\n"
	"  - name: Grid\n"
	"    components:\n"
	"      - {type: power-source3d, props: {volts: 240}}\n"
	"  - name: Fuse Box\n"
	"    transform: {location: [1, 1, 0]}\n"
	"    components:\n"
	"      - {type: circuit3d, props: {from: Grid, circuit-path: '%s'}}\n"
	"  - name: Cable\n"
	"    components:\n"
	"      - {type: wire3d, props: {from: Fuse Box/kitchen, to: House/Socket, area: 2.5, slack: 0}}\n"
	"      - {type: mesh-renderer}\n"
	"    children:\n"
	"      - {name: Up, transform: {location: [1, 3, 0]}}\n"
	"      - {name: Along, transform: {location: [5, 3, 0]}}\n"
	"  - name: House\n"
	"    children:\n"
	"      - name: Socket\n"
	"        transform: {location: [5, 0, 0]}\n"
	"        components:\n"
	"          - {type: socket3d}\n"
	"      - name: Switch\n"
	"        components:\n"
	"          - {type: switch3d, props: {from: House/Socket}}\n"
	"      - name: Switch\n"
	"        components:\n"
	"          - {type: switch3d, props: {from: Socket, closed: false}}\n"
	"  - name: Fuse\n"
	"    components:\n"
	"      - {type: breaker3d, props: {kind: fuse, amps: 2, from: 'Switch#2'}}\n"
	"  - name: Transformer\n"
	"    components:\n"
	"      - {type: transformer3d, props: {from: Fuse, ratio: 0.1}}\n"
	"  - name: Battery\n"
	"    components:\n"
	"      - {type: battery3d, props: {level: 0.5}}\n";

typedef struct
{
	gchar      *dir;
	gchar      *box;
	LrgWorld3D *world;
} Fixture;

static LrgWorld3D *
load_level (const gchar *text)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	return world;
}

static LrgWorld3D *
make_world (Fixture *f)
{
	g_autofree gchar *text = g_strdup_printf (level_text, f->box, f->box);

	return load_level (text);
}

static void
set_up (Fixture       *f,
        gconstpointer  data)
{
	(void) data;
	f->dir = g_dir_make_tmp ("lrg-electric-XXXXXX", NULL);
	f->box = g_build_filename (f->dir, "box.rcircuit", NULL);
	g_assert_true (g_file_set_contents (f->box, box_text, -1, NULL));
	f->world = make_world (f);
}

static void
tear_down (Fixture       *f,
           gconstpointer  data)
{
	(void) data;
	g_assert_finalize_object (f->world);
	(void) g_unlink (f->box);
	(void) g_rmdir (f->dir);
	g_free (f->box);
	g_free (f->dir);
}

static LrgElectricPartComponent *
part (LrgWorld3D  *world,
      const gchar *path)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_path (world, path);
	LrgComponent *found;

	g_assert_nonnull (entity);
	found = lrg_entity3d_get_component (entity, LRG_TYPE_ELECTRIC_PART_COMPONENT);
	g_assert_nonnull (found);
	return LRG_ELECTRIC_PART_COMPONENT (found);
}

static LrgElectricComponent *
electric (LrgWorld3D *world)
{
	LrgElectricComponent *found = lrg_electric_component_find (world);

	g_assert_nonnull (found);
	return found;
}

static LrgWiringReading
look (LrgWorld3D  *world,
      const gchar *name)
{
	LrgWiring       *w = lrg_electric_component_get_wiring (electric (world));
	LrgWiringReading r;

	g_assert_true (lrg_wiring_read (w, lrg_wiring_find (w, name), &r));
	return r;
}

static void
play (LrgWorld3D *world,
      guint       steps)
{
	while (steps-- > 0)
		lrg_world3d_step (world, STEP);
}

static LrgEntity3D *
add_entity (LrgWorld3D   *world,
            const gchar  *name,
            LrgComponent *component)
{
	LrgEntity3D *entity = lrg_entity3d_new_with_name (name);

	lrg_entity3d_add_component (entity, component);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (component);
	g_object_unref (entity);
	return entity;
}

static void
test_level (Fixture       *f,
            gconstpointer  data)
{
	LrgWiring        *w = lrg_electric_component_get_wiring (electric (f->world));
	LrgWiringReading  r;
	LrgWiringPart     now;
	g_auto(GStrv)     loose = NULL;
	gfloat            level;
	gboolean          closed;

	(void) data;
	/* before the level runs there is nothing */
	g_assert_false (lrg_electric_part_component_read (part (f->world, "Grid"), &r));
	g_assert_cmpuint (lrg_electric_part_component_get_id (part (f->world, "Grid")), ==, 0);
	g_assert_null (lrg_electric_part_component_get_wiring (part (f->world, "Grid")));
	play (f->world, 60);
	loose = lrg_wiring_get_loose (w);
	if (loose[0] != NULL)
		g_error ("loose: %s", loose[0]);
	g_assert_true (lrg_electric_part_component_get_wiring (part (f->world, "Grid")) == w);
	/* the grid, the box in the house, 12 m of cable, a switch, the lamp's own box */
	r = look (f->world, "Lamp/lamp");
	g_assert_cmpfloat (r.volts, >, 235.0);
	g_assert_cmpfloat (r.watts, >, 60.0);
	g_assert_true (lrg_wiring_get (w, lrg_wiring_find (w, "Cable"), &now));
	g_assert_cmpfloat_with_epsilon (now.length, 2.0 + 4.0 + 3.0, 1e-4);
	g_assert_cmpfloat_with_epsilon (lrg_wire_component_measure (LRG_WIRE_COMPONENT (part (f->world, "Cable"))), 9.0, 1e-4);
	g_assert_cmpfloat (now.area, ==, 2.5);
	g_assert_cmpfloat_with_epsilon (look (f->world, "Cable").kelvin, 300.0, 0.5);
	g_assert_cmpstr (now.to, ==, "Socket");
	/* the second of that name is off, and nothing behind it runs */
	g_assert_false (look (f->world, "Switch#2").closed);
	g_assert_cmpfloat (fabs (look (f->world, "Transformer").volts), <, 1e-6);
	g_object_set (part (f->world, "Fuse"), "from", "Switch", NULL);
	play (f->world, 1);
	g_assert_cmpfloat (look (f->world, "Transformer").volts, >, 235.0);
	/* what is a part, and whose file has it */
	g_assert_true (lrg_electric_component_find_part (electric (f->world), lrg_wiring_find (w, "Fuse Box/kitchen")) == part (f->world, "Fuse Box"));
	g_assert_true (lrg_electric_component_find_part (electric (f->world), lrg_wiring_find (w, "Socket")) == part (f->world, "House/Socket"));
	g_assert_null (lrg_electric_component_find_part (electric (f->world), 0));
	g_object_get (part (f->world, "Battery"), "level", &level, "closed", &closed, NULL);
	g_assert_cmpfloat_with_epsilon (level, 0.5f, 1e-5f);
	g_assert_true (closed);
}

/* What a level does not have flows nowhere, and nobody minds. */
static void
test_off (Fixture       *f,
          gconstpointer  data)
{
	LrgElectricComponent *e = electric (f->world);
	LrgWiring            *w = lrg_electric_component_get_wiring (e);
	LrgWiringReading      r;
	guint                 n = 0;

	(void) data;
	play (f->world, 30);
	g_assert_true (lrg_electric_part_component_set_closed (part (f->world, "House/Switch"), FALSE));
	play (f->world, 1);
	lrg_component_set_enabled (LRG_COMPONENT (e), FALSE);
	g_assert_null (lrg_electric_component_find (f->world));
	g_free (lrg_wiring_list (w, &n));
	g_assert_cmpuint (n, ==, 0);
	g_assert_false (lrg_electric_part_component_read (part (f->world, "Grid"), &r));
	play (f->world, 10);
	/* and on again: what was off is off yet */
	lrg_component_set_enabled (LRG_COMPONENT (e), TRUE);
	play (f->world, 10);
	g_assert_cmpfloat (look (f->world, "Socket").volts, >, 235.0);
	g_assert_false (look (f->world, "Switch").closed);
	g_assert_cmpfloat (fabs (look (f->world, "Lamp/lamp").volts), <, 1e-6);
	/* the entity of the box is put away: all of its file with it */
	lrg_entity3d_set_active (lrg_world3d_find_by_name (f->world, "Fuse Box"), FALSE);
	play (f->world, 1);
	g_assert_cmpuint (lrg_wiring_find (w, "Fuse Box"), ==, 0);
	g_assert_cmpuint (lrg_wiring_find (w, "Fuse Box/main"), ==, 0);
	g_assert_cmpfloat (fabs (look (f->world, "Socket").volts), <, 1e-6);
	lrg_entity3d_set_active (lrg_world3d_find_by_name (f->world, "Fuse Box"), TRUE);
	play (f->world, 1);
	g_assert_cmpfloat (look (f->world, "Socket").volts, >, 235.0);
	/* the level gets another electric3d while there is one: the first works */
	(void) add_entity (f->world, "Other", LRG_COMPONENT (lrg_electric_component_new ()));
	play (f->world, 2);
	g_assert_true (electric (f->world) == e);
	(void) lrg_world3d_remove_entity (f->world, lrg_component_get_entity (LRG_COMPONENT (e)));
	play (f->world, 2);
	g_assert_true (electric (f->world) != e);
	g_assert_cmpfloat (look (f->world, "Socket").volts, >, 235.0);
	g_assert_false (look (f->world, "Switch").closed);
}

static gdouble
length_of (LrgWorld3D  *world,
           const gchar *name)
{
	LrgWiring    *w = lrg_electric_component_get_wiring (electric (world));
	LrgWiringPart now;

	g_assert_true (lrg_wiring_get (w, lrg_wiring_find (w, name), &now));
	return now.length;
}

/* A level that has been still for a while is not looked through in each step.  Whatever
 * is changed then is noticed all the same, in the step after it. */
static void
test_stirred (Fixture       *f,
              gconstpointer  data)
{
	LrgWiring    *w = lrg_electric_component_get_wiring (electric (f->world));
	LrgEntity3D  *mast = lrg_world3d_find_by_name (f->world, "Along");
	LrgEntity3D  *house = lrg_world3d_find_by_name (f->world, "House");
	LrgComponent *hand = LRG_COMPONENT (part (f->world, "House/Switch"));

	(void) data;
	play (f->world, 200);
	g_assert_cmpfloat (look (f->world, "Lamp/lamp").watts, >, 60.0);
	/* a component, an entity, and one above it */
	lrg_component_set_enabled (hand, FALSE);
	play (f->world, 1);
	g_assert_cmpuint (lrg_electric_part_component_get_id (LRG_ELECTRIC_PART_COMPONENT (hand)), ==, 0);
	g_assert_cmpfloat (fabs (look (f->world, "Lamp/lamp").volts), <, 1e-6);
	lrg_component_set_enabled (hand, TRUE);
	play (f->world, 200);
	g_assert_cmpfloat (look (f->world, "Lamp/lamp").watts, >, 60.0);
	lrg_entity3d_set_active (house, FALSE);
	play (f->world, 1);
	g_assert_cmpuint (lrg_wiring_find (w, "Socket"), ==, 0);
	g_assert_cmpfloat (fabs (look (f->world, "Lamp/lamp").volts), <, 1e-6);
	lrg_entity3d_set_active (house, TRUE);
	play (f->world, 200);
	/* a point of the cable, for which it is too short: it grows while it is laid */
	g_assert_cmpfloat_with_epsilon (length_of (f->world, "Cable"), 9.0, 1e-4);
	lrg_entity3d_set_position_xyz (mast, 5.0f, 3.05f, 0.0f);
	play (f->world, 1);
	g_assert_cmpfloat (lrg_wire_component_measure (LRG_WIRE_COMPONENT (part (f->world, "Cable"))), >, 9.04);
	play (f->world, 200);
	/* what it is plugged into, what it takes, and who switches it */
	g_object_set (part (f->world, "Fuse"), "from", "Switch", NULL);
	play (f->world, 1);
	g_assert_cmpfloat (look (f->world, "Transformer").volts, >, 235.0);
	play (f->world, 200);
	(void) add_entity (f->world, "Button", g_object_new (LRG_TYPE_CONTROL_COMPONENT, "kind", LRG_CONTROL_KIND_INPUT, "value", 0.0f, NULL));
	g_object_set (hand, "control", "Button", NULL);
	play (f->world, 2);
	g_assert_false (look (f->world, "Switch").closed);
	play (f->world, 200);
	g_assert_true (lrg_control_net_set (lrg_wiring_get_controls (w), "Button", 1.0));
	play (f->world, 1);
	g_assert_true (look (f->world, "Switch").closed);
	play (f->world, 200);
	/* one more, and one less */
	(void) add_entity (f->world, "Late", g_object_new (LRG_TYPE_SOCKET_COMPONENT, "from", "Grid", NULL));
	play (f->world, 1);
	g_assert_cmpfloat (look (f->world, "Late").volts, >, 235.0);
	play (f->world, 200);
	(void) lrg_world3d_remove_entity (f->world, lrg_world3d_find_by_name (f->world, "Late"));
	play (f->world, 1);
	g_assert_cmpuint (lrg_wiring_find (w, "Late"), ==, 0);
	/* the state of another time, put in from outside */
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autoptr(GError)         error = NULL;

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (electric (f->world)), buffer);
		g_assert_true (lrg_electric_part_component_set_closed (part (f->world, "House/Switch"), FALSE));
		play (f->world, 200);
		lrg_state_buffer_rewind (buffer);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (electric (f->world)), buffer, &error));
		g_assert_no_error (error);
		play (f->world, 1);
		g_assert_cmpfloat (look (f->world, "Lamp/lamp").watts, >, 60.0);
	}
}

typedef struct
{
	Fixture *f;
	guint    n;
	gchar    name[32];
	guint    what;
} Heard;

/* Takes away what opened, all of the level's electricity, or only hears. */
static void
on_opened (LrgElectricPartComponent *p,
           const gchar              *name,
           gpointer                  data)
{
	Heard *heard = data;

	heard->n++;
	g_strlcpy (heard->name, name, sizeof heard->name);
	if (heard->what == 1)
		(void) lrg_world3d_remove_entity (heard->f->world, lrg_component_get_entity (LRG_COMPONENT (p)));
	else if (heard->what == 2)
		(void) lrg_world3d_remove_entity (heard->f->world, lrg_component_get_entity (LRG_COMPONENT (electric (heard->f->world))));
}

static void
short_out (LrgWorld3D  *world,
           const gchar *name)
{
	LrgWiring  *w = lrg_electric_component_get_wiring (electric (world));
	const guint id = lrg_wiring_find (w, name);

	g_assert_cmpuint (lrg_circuit_add_resistor (lrg_wiring_get_circuit (w), lrg_wiring_get_node (w, id, TRUE, 0), lrg_wiring_get_node (w, id, TRUE, 1), 0.01),
	                  !=, 0);
}

static void
test_opened (Fixture       *f,
             gconstpointer  data)
{
	Heard    heard = { f, 0, "", GPOINTER_TO_UINT (data) };
	gboolean fuse = GPOINTER_TO_UINT (data) == 3;

	if (fuse)
		g_object_set (part (f->world, "Fuse"), "from", "House/Socket", NULL);
	play (f->world, 10);
	g_signal_connect (part (f->world, fuse ? "Fuse" : "Fuse Box"), "opened", G_CALLBACK (on_opened), &heard);
	short_out (f->world, fuse ? "Fuse" : "Socket");
	play (f->world, 60);
	g_assert_cmpuint (heard.n, ==, 1);
	g_assert_cmpstr (heard.name, ==, fuse ? "Fuse" : "Fuse Box/kitchen");
	if (heard.what == 1)
	{
		g_assert_null (lrg_world3d_find_by_name (f->world, "Fuse Box"));
		g_assert_cmpfloat (fabs (look (f->world, "Socket").volts), <, 1e-6);
	}
	else if (heard.what == 2)
		g_assert_null (lrg_electric_component_find (f->world));
	else if (fuse)
	{
		LrgElectricPartComponent *p = part (f->world, "Fuse");
		LrgWiring                *w = lrg_electric_component_get_wiring (electric (f->world));

		g_assert_false (lrg_electric_part_component_get_closed (p));
		g_assert_false (lrg_electric_part_component_set_closed (p, TRUE));
		/* a dead short is too much for the breaker before it as well */
		play (f->world, 1);
		g_assert_false (look (f->world, "Fuse Box/kitchen").closed);
		g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "Fuse Box/kitchen"), TRUE));
		g_assert_true (lrg_electric_part_component_renew (p));
		g_assert_true (lrg_electric_part_component_get_closed (p));
		g_assert_false (lrg_electric_part_component_renew (part (f->world, "Grid")));
		/* it stands on the same short; switched off as an entity and on again it does not mend */
		play (f->world, 60);
		g_assert_true (look (f->world, "Fuse").broken);
		lrg_entity3d_set_active (lrg_world3d_find_by_name (f->world, "Fuse"), FALSE);
		play (f->world, 1);
		g_assert_false (lrg_electric_part_component_set_closed (p, TRUE));
		g_assert_false (lrg_electric_part_component_get_closed (p));
		lrg_entity3d_set_active (lrg_world3d_find_by_name (f->world, "Fuse"), TRUE);
		play (f->world, 1);
		g_assert_true (look (f->world, "Fuse").broken);
	}
}

/* Everything that can be set, while it runs. */
static void
test_set (Fixture       *f,
          gconstpointer  data)
{
	LrgElectricPartComponent *battery = part (f->world, "Battery");
	LrgElectricPartComponent *grid = part (f->world, "Grid");
	LrgEntity3D              *spare;
	LrgWiringPart             now;
	LrgWiring                *w = lrg_electric_component_get_wiring (electric (f->world));
	gfloat                    x;
	g_autofree gchar         *from = NULL;

	(void) data;
	play (f->world, 5);
	g_object_set (grid, "volts", 120.0f, NULL);
	play (f->world, 1);
	g_assert_cmpfloat (look (f->world, "Socket").volts, <, 120.1);
	/* the part is made anew, and what happened to it stays */
	g_assert_true (lrg_electric_part_component_set_closed (battery, FALSE));
	g_object_set (battery, "watt-hours", 50.0f, "volts", 24.0f, NULL);
	play (f->world, 1);
	g_assert_true (lrg_wiring_get (w, lrg_wiring_find (w, "Battery"), &now));
	g_assert_cmpfloat (now.watt_hours, ==, 50.0);
	g_assert_cmpfloat (now.volts, ==, 24.0);
	g_assert_true (now.open);
	g_assert_cmpfloat_with_epsilon (now.level, 0.5, 1e-6);
	g_object_set (battery, "level", 0.9f, "closed", TRUE, NULL);
	play (f->world, 1);
	g_object_get (battery, "level", &x, NULL);
	g_assert_cmpfloat_with_epsilon (x, 0.9f, 1e-6f);
	g_assert_true (look (f->world, "Battery").closed);
	/* another file in the box */
	g_object_set (part (f->world, "Lamp"), "circuit-path", NULL, NULL);
	play (f->world, 1);
	g_assert_cmpuint (lrg_wiring_find (w, "Lamp/lamp"), ==, 0);
	g_assert_cmpfloat (look (f->world, "Lamp").volts, >, 110.0);
	g_object_get (part (f->world, "Cable"), "from", &from, "length", &x, NULL);
	g_assert_cmpstr (from, ==, "Fuse Box/kitchen");
	g_assert_cmpfloat (x, ==, 0.0f);
	/* by GUID, and with a side */
	spare = add_entity (f->world, "Spare", LRG_COMPONENT (lrg_breaker_component_new (LRG_BREAKER_KIND_RESIDUAL)));
	{
		g_autofree gchar *id = g_strconcat (lrg_entity3d_ensure_guid (lrg_world3d_find_by_name (f->world, "Fuse Box")), "/main.in", NULL);

		g_object_set (part (f->world, "Spare"), "from", id, NULL);
	}
	play (f->world, 1);
	g_assert_true (lrg_wiring_get (w, lrg_wiring_find (w, "Spare"), &now));
	g_assert_cmpstr (now.from, ==, "Fuse Box/main.in");
	g_assert_cmpfloat (now.amps, ==, 0.03);
	g_assert_cmpfloat (look (f->world, "Spare").volts, >, 110.0);
	(void) lrg_world3d_remove_entity (f->world, spare);
	g_assert_cmpuint (lrg_wiring_find (w, "Spare"), ==, 0);
	/* a wire of nothing that conducts: a warning, once, and the rest goes on */
	g_test_expect_message (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*does not conduct*");
	g_object_set (part (f->world, "Cable"), "conductor", "pvc", NULL);
	play (f->world, 5);
	g_test_assert_expected_messages ();
	g_assert_cmpfloat (fabs (look (f->world, "Socket").volts), <, 1e-6);
	g_object_set (part (f->world, "Cable"), "conductor", "pure-aluminium", NULL);
	play (f->world, 1);
	g_assert_cmpfloat (look (f->world, "Socket").volts, >, 110.0);
	g_test_expect_message (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, "*no-such-file*");
	g_object_set (part (f->world, "Lamp"), "circuit-path", "/no-such-file.rcircuit", NULL);
	play (f->world, 5);
	g_test_assert_expected_messages ();
}

/* The file of a box is looked for beside the level, wherever the game runs. */
static void
test_beside (Fixture       *f,
             gconstpointer  data)
{
	g_autofree gchar     *text = g_strdup_printf (level_text, "box.rcircuit", "box.rcircuit");
	g_autofree gchar     *path = g_build_filename (f->dir, "level.rlevel", NULL);
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgLevel)   level = NULL;

	(void) data;
	g_assert_true (g_file_set_contents (path, text, -1, &error));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	play (world, 5);
	g_assert_cmpfloat (look (world, "Socket").volts, >, 200.0);
	(void) g_unlink (path);
}

/* A cable is drawn from its first end by way of its bends to the last. */
static void
test_drawn (Fixture       *f,
            gconstpointer  data)
{
	LrgEntity3D              *cable = lrg_world3d_find_by_name (f->world, "Cable");
	LrgMeshRendererComponent *renderer = LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (cable, LRG_TYPE_MESH_RENDERER_COMPONENT));
	const LrgMeshData        *mesh;
	gfloat                    least[3];
	gfloat                    most[3];

	(void) data;
	/* it is moved about by more than a cable stands */
	g_object_set (part (f->world, "Cable"), "breaks", FALSE, NULL);
	play (f->world, 1);
	mesh = lrg_mesh_renderer_component_get_mesh_data (renderer);
	g_assert_nonnull (mesh);
	lrg_mesh_data_get_bounds (mesh, least, most);
	g_assert_cmpfloat_with_epsilon (least[0], 1.0f, 0.02f);
	g_assert_cmpfloat_with_epsilon (most[0], 5.0f, 0.02f);
	g_assert_cmpfloat_with_epsilon (least[1], 0.0f, 0.02f);
	g_assert_cmpfloat_with_epsilon (most[1], 3.0f, 0.02f);
	/* its entity is moved, and it still ends where it is plugged in */
	lrg_entity3d_set_position_xyz (cable, 0.0f, 0.0f, 3.0f);
	play (f->world, 1);
	lrg_mesh_data_get_bounds (lrg_mesh_renderer_component_get_mesh_data (renderer), least, most);
	g_assert_cmpfloat_with_epsilon (least[1], 0.0f, 0.02f);
	g_assert_cmpfloat_with_epsilon (least[2] + 3.0f, 0.0f, 0.02f);
	lrg_entity3d_set_position_xyz (cable, 0.0f, 0.0f, 0.0f);
	/* with slack it hangs through between the two on the ceiling */
	(void) lrg_world3d_remove_entity (f->world, lrg_world3d_find_by_name (f->world, "Socket"));
	g_object_set (part (f->world, "Cable"), "slack", 0.1f, "from", NULL, NULL);
	play (f->world, 1);
	lrg_mesh_data_get_bounds (lrg_mesh_renderer_component_get_mesh_data (renderer), least, most);
	g_assert_cmpfloat_with_epsilon (least[1], 3.0f - 4.0f * sqrtf (0.0375f), 0.05f);
	g_assert_cmpfloat_with_epsilon (most[1], 3.0f, 0.02f);
}

static void
test_saveable (Fixture       *f,
               gconstpointer  data)
{
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autoptr(LrgSaveContext) more = lrg_save_context_new_for_save ();
	g_autoptr(LrgWorld3D)     other = make_world (f);
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	g_autofree gchar         *text2 = NULL;
	g_autofree gchar         *from = NULL;
	LrgSaveable              *a = LRG_SAVEABLE (electric (f->world));
	LrgSaveable              *b = LRG_SAVEABLE (electric (other));
	gfloat                    volts;

	(void) data;
	play (f->world, 60);
	g_assert_true (lrg_electric_part_component_set_closed (part (f->world, "House/Switch"), FALSE));
	g_object_set (part (f->world, "Fuse"), "from", "House/Socket", NULL);
	g_object_set (part (f->world, "Grid"), "volts", 220.0f, NULL);
	play (f->world, 5);
	short_out (f->world, "Fuse");
	play (f->world, 60);
	g_assert_true (look (f->world, "Fuse").broken);
	g_assert_true (g_str_has_prefix (lrg_saveable_get_save_id (a), "electric-"));
	g_assert_true (lrg_saveable_save (a, out, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);

	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (b, in, &error));
	g_assert_no_error (error);
	/* saved again before a step: what waits is saved */
	g_assert_true (lrg_saveable_save (b, more, &error));
	text2 = lrg_save_context_to_string (more, &error);
	g_assert_cmpstr (text, ==, text2);
	play (other, 1);
	g_assert_true (look (other, "Fuse").broken);
	g_assert_false (lrg_electric_part_component_get_closed (part (other, "House/Switch")));
	g_object_get (part (other, "Grid"), "volts", &volts, NULL);
	g_assert_cmpfloat (volts, ==, 220.0f);
	g_object_get (part (other, "Fuse"), "from", &from, NULL);
	g_assert_cmpstr (from, ==, "Socket");
	/* what was loaded is still so when the part is made anew */
	g_object_set (part (other, "Grid"), "ohms", 0.5f, NULL);
	play (other, 1);
	g_object_get (part (other, "Grid"), "volts", &volts, NULL);
	g_assert_cmpfloat (volts, ==, 220.0f);
}

/* A save that is damaged, or of another level, is said and does no harm. */
static void
test_saveable_unfit (Fixture       *f,
                     gconstpointer  data)
{
	static const gchar *const texts[] = { "{'Grid': (1, '', '')}", "@a{s(usssbbddddddudd)} {'Gone': (1, '', '', '', true, false, 0.0, 0.0, 0.0, 300.0, 300.0, 230.0, 0, 0.0, 0.0)}" };
	static const gchar *const says[] = { "*damaged*", "*not in both*Gone*Grid*" };
	guint                     i;

	(void) data;
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
		g_autoptr(LrgSaveContext) in = NULL;
		g_autoptr(GError)         error = NULL;
		g_autofree gchar         *text = NULL;

		lrg_save_context_write_string (out, "wiring", texts[i]);
		text = lrg_save_context_to_string (out, &error);
		in = lrg_save_context_new_for_load (text, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (electric (f->world)), in, &error));
		g_test_expect_message (G_LOG_DOMAIN, G_LOG_LEVEL_WARNING, says[i]);
		play (f->world, 1);
		g_test_assert_expected_messages ();
		g_assert_cmpfloat (look (f->world, "Socket").volts, >, 235.0);
	}
}

static GBytes *
state_of (LrgWorld3D *world)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (electric (world)), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static void
take_state (LrgWorld3D *world,
            GBytes     *bytes)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
	g_autoptr(GError)         error = NULL;

	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (electric (world)), buffer, &error));
	g_assert_no_error (error);
}

static void
act (LrgWorld3D *world,
     guint       i)
{
	if (i == 10)
		(void) lrg_electric_part_component_set_closed (part (world, "House/Switch"), FALSE);
	if (i == 20)
		g_object_set (part (world, "Fuse"), "from", "House/Socket", NULL);
	if (i == 25)
		g_object_set (part (world, "Battery"), "to", "Transformer", "level", 0.3f, NULL);
	if (i == 30)
		(void) lrg_electric_part_component_set_closed (part (world, "House/Switch"), TRUE);
	if (i == 40)
		short_out (world, "Fuse");
	lrg_world3d_step (world, STEP);
}

/* A level that takes over the state of another, at any step, goes on as that does. */
static void
test_stateful (Fixture       *f,
               gconstpointer  data)
{
	g_autoptr(LrgWorld3D) other = make_world (f);
	guint                 i;

	(void) data;
	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (electric (f->world))), ==, "electric");
	for (i = 0; i < 80; i++)
	{
		g_autoptr(GBytes) a = state_of (f->world);
		g_autoptr(GBytes) b = NULL;

		take_state (other, a);
		b = state_of (other);
		g_assert_true (g_bytes_equal (a, b));
		act (f->world, i);
		act (other, i);
	}
	{
		g_autoptr(GBytes) a = state_of (f->world);
		g_autoptr(GBytes) b = state_of (other);

		g_assert_true (g_bytes_equal (a, b));
	}
	g_assert_true (look (other, "Fuse").broken);
	/* back in time, and the parts know it */
	{
		g_autoptr(LrgWorld3D) fresh = make_world (f);
		g_autoptr(GBytes)     start = state_of (fresh);

		take_state (other, start);
		g_assert_true (lrg_electric_part_component_get_closed (part (other, "Fuse")));
		play (other, 60);
		g_assert_cmpfloat (look (other, "Lamp/lamp").volts, >, 235.0);
	}
}

/* Made in C, without a file. */
static void
test_made (void)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgWiringReading      r;
	LrgBreakerKind        kind;

	(void) add_entity (world, "Electric", LRG_COMPONENT (lrg_electric_component_new ()));
	(void) add_entity (world, "Generator", LRG_COMPONENT (lrg_power_source_component_new ()));
	(void) add_entity (world, "Breaker", LRG_COMPONENT (lrg_breaker_component_new (LRG_BREAKER_KIND_BREAKER)));
	(void) add_entity (world, "Switch", LRG_COMPONENT (lrg_switch_component_new ()));
	(void) add_entity (world, "Wire", LRG_COMPONENT (lrg_wire_component_new ("Switch", "Transformer")));
	(void) add_entity (world, "Transformer", LRG_COMPONENT (lrg_transformer_component_new (0.05f)));
	(void) add_entity (world, "Socket", LRG_COMPONENT (lrg_socket_component_new ()));
	(void) add_entity (world, "Battery", LRG_COMPONENT (lrg_battery_component_new ()));
	(void) add_entity (world, "Box", LRG_COMPONENT (lrg_circuit_component_new (NULL)));
	(void) add_entity (world, "", LRG_COMPONENT (lrg_socket_component_new ()));
	g_object_set (part (world, "Breaker"), "from", "Generator", NULL);
	g_object_set (part (world, "Switch"), "from", "Breaker", NULL);
	g_object_set (part (world, "Socket"), "from", "Transformer", NULL);
	play (world, 2);
	g_assert_true (lrg_electric_part_component_read (part (world, "Socket"), &r));
	g_assert_cmpfloat_with_epsilon (r.volts, 11.5, 0.05);
	g_object_get (part (world, "Breaker"), "kind", &kind, NULL);
	g_assert_cmpint (kind, ==, LRG_BREAKER_KIND_BREAKER);
	g_assert_cmpuint (lrg_wiring_find (lrg_electric_component_get_wiring (electric (world)), "part"), !=, 0);
	g_assert_false (lrg_electric_part_component_set_closed (part (world, "Socket"), FALSE));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add ("/electric-level/level", Fixture, NULL, set_up, test_level, tear_down);
	g_test_add ("/electric-level/off", Fixture, NULL, set_up, test_off, tear_down);
	g_test_add ("/electric-level/stirred", Fixture, NULL, set_up, test_stirred, tear_down);
	g_test_add ("/electric-level/opened", Fixture, GUINT_TO_POINTER (0), set_up, test_opened, tear_down);
	g_test_add ("/electric-level/opened/removes-itself", Fixture, GUINT_TO_POINTER (1), set_up, test_opened, tear_down);
	g_test_add ("/electric-level/opened/removes-all", Fixture, GUINT_TO_POINTER (2), set_up, test_opened, tear_down);
	g_test_add ("/electric-level/opened/fuse", Fixture, GUINT_TO_POINTER (3), set_up, test_opened, tear_down);
	g_test_add ("/electric-level/set", Fixture, NULL, set_up, test_set, tear_down);
	g_test_add ("/electric-level/beside", Fixture, NULL, set_up, test_beside, tear_down);
	g_test_add ("/electric-level/drawn", Fixture, NULL, set_up, test_drawn, tear_down);
	g_test_add ("/electric-level/saveable", Fixture, NULL, set_up, test_saveable, tear_down);
	g_test_add ("/electric-level/saveable/unfit", Fixture, NULL, set_up, test_saveable_unfit, tear_down);
	g_test_add ("/electric-level/stateful", Fixture, NULL, set_up, test_stateful, tear_down);
	g_test_add_func ("/electric-level/made", test_made);
	return g_test_run ();
}
