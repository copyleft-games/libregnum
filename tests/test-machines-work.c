/* test-machines-work.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The bulldozer and the excavator of data/vehicles as machines: bodies on joints, pushed
 * by cylinders, on tracks, with an edge in the ground.  Without their meshes, which would
 * take a minute to build.
 */

#include <glib/gstdio.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "../examples/example-digger.h"

#define STEP (1.0f / 60.0f)

typedef struct
{
	LrgWorld3D  *world;
	LrgEntity3D *root;
	LrgGround   *ground;
} Yard;

/* What a level has of a machine when nobody draws it */
static gchar *
write_bare (const gchar *name)
{
	g_autofree gchar   *file = g_strconcat (name, ".rprefab", NULL);
	g_autofree gchar   *path = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", name, file, NULL);
	g_autofree gchar   *text = NULL;
	g_autoptr(GString)  out = g_string_new (NULL);
	g_autoptr(GError)   error = NULL;
	g_auto(GStrv)       lines = NULL;
	gchar              *bare = NULL;
	gint                fd, i;

	g_assert_true (g_file_get_contents (path, &text, NULL, &error));
	g_assert_no_error (error);
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
		if (strstr (lines[i], " visual: ") == NULL)
			g_string_append_printf (out, "%s\n", lines[i]);
	fd = g_file_open_tmp ("lrg-machine-XXXXXX.rprefab", &bare, &error);
	g_assert_no_error (error);
	g_close (fd, NULL);
	g_assert_true (g_file_set_contents (bare, out->str, -1, NULL));
	return bare;
}

static void
open_yard (Yard        *yard,
           const gchar *name,
           gboolean     soil)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *bare = write_bare (name);
	g_autofree gchar             *text = NULL;

	text = g_strdup_printf ("type: level\nname: yard\nnodes:\n"
	                        "  - name: Field\n    guid: a2000000-0000-4000-8000-000000000001\n    components:\n      - %s\n"
	                        "  - name: Machine\n    guid: a2000000-0000-4000-8000-000000000002\n    prefab: {source: %s, storage: reference}\n",
	                        soil ? "{type: ground3d, props: {size-x: 40, size-z: 24, soil: loam, depth: 3.0}}"
	                             : "{type: rigid-body3d, props: {body-kind: static}}\n      - {type: collider3d, props: {kind: box, half-extent-x: 60, half-extent-y: 0.5, half-extent-z: 60, offset-y: -0.5}}",
	                        bare);
	level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	g_assert_no_error (error);
	yard->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (yard->world);
	g_assert_true (lrg_level_instantiate_3d (level, yard->world, NULL, &error));
	g_assert_no_error (error);
	(void) g_unlink (bare);
	yard->root = lrg_world3d_find_by_name (yard->world, "Machine");
	g_assert_nonnull (yard->root);
	lrg_world3d_step (yard->world, STEP);
	yard->ground = soil ? lrg_ground_component_get_ground (LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (yard->world, "Field"), LRG_TYPE_GROUND_COMPONENT))) : NULL;
}

static void
play (Yard    *yard,
      gdouble  seconds)
{
	gint i;

	for (i = 0; i < (gint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (yard->world, STEP);
}

static LrgComponent *
part (Yard        *yard,
      const gchar *name,
      GType        type)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (yard->world, name);
	LrgComponent *found = entity != NULL ? lrg_entity3d_get_component (entity, type) : NULL;

	if (found == NULL)
		g_error ("%s has no %s", name, g_type_name (type));
	return found;
}

static void
lever (Yard        *yard,
       const gchar *cylinder,
       gfloat       to)
{
	g_object_set (part (yard, cylinder, LRG_TYPE_CYLINDER_COMPONENT), "lever", to, NULL);
}

static gfloat
number (gpointer     of,
        const gchar *name)
{
	gfloat out;

	g_object_get (of, name, &out, NULL);
	return out;
}

/* kg that left the ground and did not come back: only a bucket can have it */
static gdouble
missing (Yard *yard)
{
	gdouble out = 0.0;
	guint   i;

	for (i = 0; i < lrg_ground_get_n_soils (yard->ground); i++)
	{
		LrgGroundLedger ledger;

		g_assert_true (lrg_ground_get_ledger (yard->ground, i, &ledger));
		out += ledger.taken - ledger.added;
	}
	return out;
}

static gfloat
turned (Yard        *yard,
        const gchar *name)
{
	gfloat q[4];

	lrg_entity3d_get_rotation (lrg_world3d_find_by_name (yard->world, name), q);
	return remainderf (2.0f * atan2f (q[2], q[3]), 2.0f * (gfloat) G_PI);
}

/* Nobody touches it: it stays where it is, and nothing shakes. */
static void
check_stands (const gchar *name,
              gboolean     soil,
              const gchar *right,
              const gchar *left)
{
	Yard          yard = { 0 };
	LrgComponent *holds[2];
	gfloat        was[3], is[3], least = G_MAXFLOAT, most = -G_MAXFLOAT;
	gint          i;

	open_yard (&yard, name, soil);
	/* how two side by side share a load is open; what they hold together is not */
	holds[0] = part (&yard, right, LRG_TYPE_CYLINDER_COMPONENT);
	holds[1] = part (&yard, left, LRG_TYPE_CYLINDER_COMPONENT);
	/* it was set down from a hair above the ground, and rocks a few times on its oil */
	play (&yard, 6.0);
	lrg_entity3d_get_world_position (yard.root, was);
	for (i = 0; i < 300; i++)
	{
		const gfloat force = (lrg_world3d_step (yard.world, STEP), number (holds[0], "force") + number (holds[1], "force"));

		least = MIN (least, force);
		most = MAX (most, force);
	}
	lrg_entity3d_get_world_position (yard.root, is);
	g_test_message ("%s on %s: moved %.4f %.4f %.4f in 5 s, holds with %.0f to %.0f N", name, soil ? "soil" : "concrete",
	                (gdouble) (is[0] - was[0]), (gdouble) (is[1] - was[1]), (gdouble) (is[2] - was[2]), (gdouble) least, (gdouble) most);
	g_assert_cmpfloat (hypotf (is[0] - was[0], is[2] - was[2]), <, 0.02f);
	g_assert_cmpfloat (fabsf (is[1] - was[1]), <, 0.02f);
	g_assert_cmpfloat (most - least, <, 15e3f);
	g_object_unref (yard.world);
}

static void
test_stands (void)
{
	check_stands ("excavator", FALSE, "boom-cylinder-right-barrel", "boom-cylinder-left-barrel");
	check_stands ("excavator", TRUE, "boom-cylinder-right-barrel", "boom-cylinder-left-barrel");
	check_stands ("bulldozer", FALSE, "lift-cylinder-right-barrel", "lift-cylinder-left-barrel");
	check_stands ("bulldozer", TRUE, "lift-cylinder-right-barrel", "lift-cylinder-left-barrel");
}

/* Each lever moves its own part, lets it stand where it is, and the part stops at its end. */
static void
test_levers (void)
{
	static const struct
	{
		const gchar *part;
		const gchar *cylinders[2];
		gfloat       out;           /* which way the part turns when the rod comes out */
		gfloat       limits[2];
	} moves[] = {
		{ "boom", { "boom-cylinder-right-barrel", "boom-cylinder-left-barrel" }, 1.0f, { -1.1519f, 0.5585f } },
		{ "stick", { "stick-cylinder-barrel", NULL }, -1.0f, { -0.6981f, 1.2566f } },
		{ "bucket", { "bucket-cylinder-barrel", NULL }, -1.0f, { -1.309f, 0.8727f } },
	};
	Yard  yard = { 0 };
	guint i, k;

	open_yard (&yard, "excavator", FALSE);
	play (&yard, 1.0);
	/* up first, so that nothing meets the ground */
	for (i = 0; i < G_N_ELEMENTS (moves); i++)
	{
		const gfloat from = turned (&yard, moves[i].part);
		gfloat       at, then;

		for (k = 0; k < 2 && moves[i].cylinders[k] != NULL; k++)
			lever (&yard, moves[i].cylinders[k], 0.5f);
		play (&yard, 0.7);
		for (k = 0; k < 2 && moves[i].cylinders[k] != NULL; k++)
			lever (&yard, moves[i].cylinders[k], 0.0f);
		play (&yard, 1.0);
		at = turned (&yard, moves[i].part);
		play (&yard, 2.0);
		then = turned (&yard, moves[i].part);
		g_test_message ("%s: from %.3f to %.3f rad, 2 s later %.3f", moves[i].part, (gdouble) from, (gdouble) at, (gdouble) then);
		g_assert_cmpfloat (moves[i].out * (at - from), >, 0.05f);
		g_assert_cmpfloat (fabsf (then - at), <, 0.01f);
	}
	/* the bucket to both of its ends */
	for (i = 0; i < 2; i++)
	{
		const gfloat end = moves[2].limits[i];

		lever (&yard, "bucket-cylinder-barrel", i == 0 ? 1.0f : -1.0f);
		play (&yard, 6.0);
		g_test_message ("bucket at its end: %.3f of %.3f", (gdouble) turned (&yard, "bucket"), (gdouble) end);
		g_assert_cmpfloat_with_epsilon (turned (&yard, "bucket"), end, 0.05f);
	}
	g_object_unref (yard.world);
}

typedef struct
{
	gfloat x, y, tilt, swing;
	gfloat seconds;
} Reach;

static gfloat
reach (Yard        *yard,
       Digger      *digger,
       const Reach *to)
{
	gfloat off = 0.0f;
	gint   k;

	for (k = 0; k < (gint) (to->seconds * 60.0f); k++)
	{
		off = digger_reach (digger, to->x, to->y, to->tilt, to->swing);
		lrg_world3d_step (yard->world, STEP);
	}
	return off;
}

/* In, back, curled, up, round, out: a hole here and a heap there, and no crumb lost */
static void
test_dig (void)
{
	static const Reach way[] = {
		{ 7.0f, 0.6f, 0.45f, 0.0f, 3.0f }, { 6.8f, -0.45f, 0.45f, 0.0f, 2.0f }, { 5.2f, -0.6f, 0.25f, 0.0f, 3.0f }, { 4.0f, -0.35f, -0.6f, 0.0f, 3.0f },
		{ 4.6f, 1.6f, -1.0f, 0.0f, 3.0f }, { 5.6f, 2.6f, -0.9f, 1.4f, 3.5f }, { 7.2f, 2.4f, 1.3f, 1.4f, 3.0f }, { 6.5f, 2.2f, 0.4f, 0.0f, 3.5f },
	};
	Yard          yard = { 0 };
	Digger        digger;
	LrgComponent *tool;
	gdouble       flat, hole, heap = 0.0;
	gfloat        full, least = G_MAXFLOAT, most = -G_MAXFLOAT;
	guint         i;
	gint          k;

	open_yard (&yard, "excavator", TRUE);
	digger_init (&digger, yard.root);
	tool = part (&yard, "bucket-tool", LRG_TYPE_GROUND_TOOL_COMPONENT);
	play (&yard, 1.0);
	flat = lrg_ground_get_height (yard.ground, 6.0, 0.0);
	for (i = 0; i < 4; i++)
	{
		const gfloat off = reach (&yard, &digger, &way[i]);

		g_test_message ("%u: %.3f m off, %.0f kg in it", i, (gdouble) off, (gdouble) number (tool, "load"));
		g_assert_cmpfloat (off, >=, 0.0f);
		g_assert_cmpfloat (off, <, 0.25f);
	}
	full = number (tool, "load");
	g_assert_cmpfloat (full, >, 1200.0f);
	hole = flat - lrg_ground_get_height (yard.ground, 6.0, 0.0);
	g_assert_cmpfloat (hole, >, 0.25);
	(void) reach (&yard, &digger, &way[4]);
	/* the hands off the levers: it holds what it has */
	for (i = 0; i < 4; i++)
		g_object_set (digger.levers[i], "lever", 0.0f, NULL);
	play (&yard, 1.5);
	for (k = 0; k < 60; k++)
	{
		const gfloat force = (lrg_world3d_step (yard.world, STEP), number (digger.levers[3], "force"));

		least = MIN (least, force);
		most = MAX (most, force);
	}
	g_test_message ("a full bucket hangs on %.0f to %.0f N, %.0f kg in it", (gdouble) least, (gdouble) most, (gdouble) number (tool, "load"));
	g_assert_cmpfloat (most - least, <, 30e3f);
	g_assert_cmpfloat (number (tool, "load"), >, 0.95f * full);
	(void) reach (&yard, &digger, &way[5]);
	(void) reach (&yard, &digger, &way[6]);
	g_test_message ("emptied to %.0f of %.0f kg", (gdouble) number (tool, "load"), (gdouble) full);
	g_assert_cmpfloat (number (tool, "load"), <, 0.35f * full);
	(void) reach (&yard, &digger, &way[7]);
	for (k = 0; k < 400; k++)
	{
		const gdouble x = -3.0 + 0.3 * (k % 20), z = -10.0 + 0.3 * (k / 20);
		const gdouble up = lrg_ground_get_height (yard.ground, x, z) - flat;

		heap = MAX (heap, up);
	}
	g_test_message ("a hole of %.2f m and a heap of %.2f m; the ground misses %.3f kg, the bucket has %.3f", hole, heap, missing (&yard), (gdouble) number (tool, "load"));
	g_assert_cmpfloat_with_epsilon (missing (&yard), (gdouble) number (tool, "load"), 0.01);
	g_assert_cmpfloat (heap, >, 0.2);
	g_assert_true (lrg_ground_balances (yard.ground));
	g_object_unref (yard.world);
}

/* Its shoes lie still on the ground while it drives, and it pushes a heap before it. */
static void
test_push (void)
{
	Yard    yard = { 0 };
	gfloat  was[3], is[3], blade[3];
	gdouble heap = 0.0, behind;
	gint    k;

	open_yard (&yard, "bulldozer", TRUE);
	play (&yard, 1.0);
	lrg_entity3d_get_world_position (yard.root, was);
	/* the blade a hand's breadth in */
	lever (&yard, "lift-cylinder-left-barrel", 0.25f);
	lever (&yard, "lift-cylinder-right-barrel", 0.25f);
	for (k = 0; k < 120 && number (part (&yard, "blade-tool", LRG_TYPE_GROUND_TOOL_COMPONENT), "depth") < 0.10f; k++)
		lrg_world3d_step (yard.world, STEP);
	lever (&yard, "lift-cylinder-left-barrel", 0.0f);
	lever (&yard, "lift-cylinder-right-barrel", 0.0f);
	g_test_message ("the blade is %.3f m in after %.2f s", (gdouble) number (part (&yard, "blade-tool", LRG_TYPE_GROUND_TOOL_COMPONENT), "depth"), k / 60.0);
	g_object_set (part (&yard, "Machine", LRG_TYPE_TRACK_DRIVE_COMPONENT), "left", 0.5f, "right", 0.5f, NULL);
	play (&yard, 4.0);
	/* the lever in the cab says so: half way ahead */
	{
		gfloat q[4];

		g_assert_true (lrg_machine_parts_component_pose (LRG_MACHINE_PARTS_COMPONENT (part (&yard, "Machine", LRG_TYPE_MACHINE_PARTS_COMPONENT))));
		lrg_entity3d_get_rotation (lrg_world3d_find_by_name (yard.world, "lever-left"), q);
		g_assert_cmpfloat_with_epsilon (2.0f * asinf (q[2]), -0.14f, 1e-3f);
		g_assert_cmpfloat_with_epsilon (q[0], 0.0f, 1e-4f);
	}
	lrg_entity3d_get_world_position (yard.root, is);
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (yard.world, "blade-tool"), blade);
	for (k = 0; k < 20; k++)
		heap = MAX (heap, lrg_ground_get_height (yard.ground, (gdouble) blade[0] + 0.1 * k, 0.0));
	behind = lrg_ground_get_height (yard.ground, (gdouble) blade[0] - 0.8, 0.0);
	g_test_message ("drove %.2f m, a heap of %.2f m before the blade, %.2f m behind it", (gdouble) (is[0] - was[0]), heap, behind);
	g_assert_cmpfloat (is[0] - was[0], >, 1.0f);
	g_assert_cmpfloat (heap, >, 0.15);
	g_assert_cmpfloat (behind, <, -0.03);
	g_assert_true (lrg_ground_balances (yard.ground));
	g_object_unref (yard.world);
}

/* Without an entity, and without a file that is there, it poses nothing and says so. */
static void
test_parts (void)
{
	g_autoptr(LrgMachinePartsComponent) none = lrg_machine_parts_component_new (NULL);
	g_autoptr(LrgMachinePartsComponent) one = lrg_machine_parts_component_new ("bulldozer");
	g_autofree gchar                   *file = NULL;

	g_assert_false (lrg_machine_parts_component_pose (none));
	g_assert_false (lrg_machine_parts_component_pose (one));
	g_object_get (one, "file", &file, NULL);
	g_assert_cmpstr (file, ==, "bulldozer");
}

int
main (int   argc,
      char *argv[])
{
	g_autofree gchar *data = NULL;

	g_test_init (&argc, &argv, NULL);
	data = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", NULL);
	g_setenv ("LRG_VEHICLE_PATH", data, TRUE);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	g_test_add_func ("/machines-work/stands", test_stands);
	g_test_add_func ("/machines-work/levers", test_levers);
	g_test_add_func ("/machines-work/dig", test_dig);
	g_test_add_func ("/machines-work/push", test_push);
	g_test_add_func ("/machines-work/parts", test_parts);
	return g_test_run ();
}
