/* test-ground-tool-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * track-drive3d and ground-tool3d in a level: a machine of 20 t pushes with its blade, a
 * bucket digs, carries and empties, and both go on from what was saved.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define STEP (1.0f / 60.0f)

static const gchar level[] =
	"type: level\n"
	"name: site\n"
	"nodes:\n"
	"  - name: Field\n"
	"    guid: a1000000-0000-4000-8000-000000000001\n"
	"    components:\n"
	"      - {type: ground3d, props: {size-x: 40, size-z: 24, soil: loam, depth: 1.0}}\n"
	"  - name: Dozer\n"
	"    guid: a1000000-0000-4000-8000-000000000002\n"
	"    transform: {location: [-8, 0, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 20000}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 2, half-extent-y: 0.7, half-extent-z: 1.2, offset-y: 1.3}}\n"
	"      - {type: track-drive3d}\n"
	"    children:\n"
	"      - name: Blade\n"
	"        guid: a1000000-0000-4000-8000-000000000003\n"
	"        transform: {location: [2.9, -0.1, 0]}\n"
	"        components:\n"
	"          - {type: ground-tool3d, props: {width: 3.2, height: 1.2}}\n"
	/* a bucket that hangs on nothing: the test moves it */
	"  - name: Bucket\n"
	"    guid: a1000000-0000-4000-8000-000000000004\n"
	"    transform: {location: [4, 0.5, 6]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 800, gravity-factor: 0}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.4, half-extent-y: 0.4, half-extent-z: 0.5, offset-y: 0.4, offset-x: -0.4}}\n"
	"      - {type: ground-tool3d, props: {width: 1.2, height: 0.9, capacity: 1200}}\n";

typedef struct
{
	LrgWorld3D             *world;
	LrgEntity3D            *dozer;
	LrgEntity3D            *bucket;
	LrgTrackDriveComponent *tracks;
	LrgGroundToolComponent *blade;
	LrgGroundToolComponent *digs;
	LrgGround              *ground;
} Site;

static void
open_site (Site *s)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = lrg_level_serializer_load_from_data (serializer, level, -1, &error);
	LrgEntity3D                  *field;

	g_assert_no_error (error);
	s->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (s->world);
	g_assert_true (lrg_level_instantiate_3d (from, s->world, NULL, &error));
	g_assert_no_error (error);
	field = lrg_world3d_find_by_name (s->world, "Field");
	s->dozer = lrg_world3d_find_by_name (s->world, "Dozer");
	s->bucket = lrg_world3d_find_by_name (s->world, "Bucket");
	s->tracks = LRG_TRACK_DRIVE_COMPONENT (lrg_entity3d_get_component (s->dozer, LRG_TYPE_TRACK_DRIVE_COMPONENT));
	s->blade = LRG_GROUND_TOOL_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (s->world, "Blade"), LRG_TYPE_GROUND_TOOL_COMPONENT));
	s->digs = LRG_GROUND_TOOL_COMPONENT (lrg_entity3d_get_component (s->bucket, LRG_TYPE_GROUND_TOOL_COMPONENT));
	lrg_world3d_step (s->world, STEP);
	s->ground = lrg_ground_component_get_ground (LRG_GROUND_COMPONENT (lrg_entity3d_get_component (field, LRG_TYPE_GROUND_COMPONENT)));
	g_assert_nonnull (s->ground);
}

/* kg that went out of the ground into tools, as its books have it */
static gdouble
get_out (LrgGround *ground)
{
	LrgGroundLedger is;
	gdouble         out = 0.0;
	guint           i;

	for (i = 0; lrg_ground_get_ledger (ground, i, &is); i++)
		out += is.taken - is.added;
	return out;
}

static void
play (Site    *s,
      gdouble  seconds)
{
	gint i;

	for (i = 0; i < (gint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (s->world, STEP);
}

static gfloat
get_number (gpointer     of,
            const gchar *name)
{
	gfloat out;

	g_object_get (of, name, &out, NULL);
	return out;
}

/* Its bucket goes at a speed and turns about its edge, whatever pulls at it */
static void
move_bucket (Site    *s,
             gfloat   x,
             gfloat   y,
             gfloat   turns,
             gdouble  seconds)
{
	LrgDynamicsWorld *physics = lrg_world3d_get_physics (s->world);
	const guint       body = lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (s->bucket, LRG_TYPE_RIGID_BODY_COMPONENT)));
	const gfloat      still[3] = { 0.0f, 0.0f, 0.0f };
	gfloat            at[3], q[4], angle;
	gint              i;

	g_assert_true (lrg_dynamics_world_get_position (physics, body, at, NULL));
	g_assert_true (lrg_dynamics_world_get_orientation (physics, body, q, NULL));
	angle = 2.0f * atan2f (q[2], q[3]);
	for (i = 0; i < (gint) (seconds * 60.0 + 0.5); i++)
	{
		at[0] += x * STEP;
		at[1] += y * STEP;
		angle += turns * STEP;
		q[0] = q[1] = 0.0f;
		q[2] = sinf (0.5f * angle);
		q[3] = cosf (0.5f * angle);
		g_assert_true (lrg_dynamics_world_set_pose (physics, body, at, q, NULL));
		g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, body, still, NULL));
		g_assert_true (lrg_dynamics_world_set_angular_velocity (physics, body, still, NULL));
		lrg_world3d_step (s->world, STEP);
	}
}

/* The blade makes a heap ahead and a way behind it, and slows the machine; lifted out, it
 * takes nothing. */
static void
test_blade (void)
{
	Site    s;
	gdouble before;
	gfloat  at[3], force;

	open_site (&s);
	play (&s, 1.0);
	g_assert_cmpfloat (get_number (s.blade, "depth"), >, 0.05f);
	/* nobody pushes: it stands */
	lrg_entity3d_get_world_position (s.dozer, at);
	before = (gdouble) at[0];
	play (&s, 2.0);
	lrg_entity3d_get_world_position (s.dozer, at);
	g_assert_cmpfloat_with_epsilon ((gdouble) at[0], before, 0.005);
	g_object_set (s.tracks, "left", 0.4, "right", 0.4, NULL);
	play (&s, 6.0);
	lrg_entity3d_get_world_position (s.dozer, at);
	force = get_number (s.blade, "force");
	g_test_message ("pushed to %.2f, %.1f kN, %.2f m of soil before it, tracks %.0f mm deep", (gdouble) at[0], 1e-3 * (gdouble) force,
	                (gdouble) get_number (s.blade, "depth"), 1e3 * (gdouble) get_number (s.tracks, "sunk"));
	g_assert_cmpfloat (at[0], >, -4.0f);
	g_assert_cmpfloat (force, >, 10e3f);
	g_assert_cmpfloat (get_number (s.blade, "load"), ==, 0.0f);
	/* a heap before it, higher than the ground was, and a way behind */
	g_assert_cmpfloat (lrg_ground_get_height (s.ground, (gdouble) at[0] + 3.3, 0.0), >, 0.15);
	g_assert_cmpfloat (lrg_ground_get_height (s.ground, (gdouble) at[0] + 2.0, 0.0), <, -0.05);
	g_assert_true (lrg_ground_balances (s.ground));

	g_object_set (s.tracks, "left", -0.4, "right", -0.4, NULL);
	before = (gdouble) at[0];
	play (&s, 3.0);
	lrg_entity3d_get_world_position (s.dozer, at);
	g_assert_cmpfloat ((gdouble) at[0], <, before - 1.5);
	g_assert_cmpfloat (get_number (s.blade, "force"), <, 0.2f * force);
	g_object_unref (s.world);
}

/* It fills, what it holds weighs, it falls out where it is turned over, and nothing is lost. */
static void
test_bucket (void)
{
	Site    s;
	gdouble masses[LRG_GROUND_SOILS], load, heap;
	guint   i;

	open_site (&s);
	move_bucket (&s, 0.0f, -0.8f, 0.0f, 1.0);
	move_bucket (&s, 0.8f, 0.0f, 0.0f, 3.0);
	load = lrg_ground_tool_component_get_load (s.digs, masses);
	g_test_message ("%.0f kg in it", load);
	g_assert_cmpfloat (load, >, 600.0);
	g_assert_cmpfloat (load, <=, 1200.0 + 1e-6);
	g_assert_cmpfloat_with_epsilon (masses[LRG_GROUND_SOIL_LOAM], load, 1e-6);
	g_assert_cmpfloat_with_epsilon (get_out (s.ground), load, 0.05);
	g_assert_cmpfloat (get_number (s.digs, "load"), >, 600.0f);

	/* curled up and lifted it keeps it */
	move_bucket (&s, 0.0f, 0.5f, 0.6f, 1.0);
	/* over the heap that it will make: one that reaches the mouth stops it */
	move_bucket (&s, 0.0f, 1.0f, 0.0f, 2.5);
	g_assert_cmpfloat_with_epsilon (lrg_ground_tool_component_get_load (s.digs, NULL), load, 30.0);
	/* let go, it falls as fast as anything, but takes more force: hold it for a step */
	{
		LrgDynamicsWorld *physics = lrg_world3d_get_physics (s.world);
		const guint       body = lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (s.bucket, LRG_TYPE_RIGID_BODY_COMPONENT)));
		const gfloat      still[3] = { 0.0f, 0.0f, 0.0f };
		gfloat            v[3];

		g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, body, still, NULL));
		g_assert_true (lrg_dynamics_world_set_angular_velocity (physics, body, still, NULL));
		lrg_world3d_step (s.world, STEP);
		g_assert_true (lrg_dynamics_world_get_linear_velocity (physics, body, v, NULL));
		/* without gravity of its own, only the load pulls */
		g_assert_cmpfloat_with_epsilon ((gdouble) v[1], -9.81 * (gdouble) STEP * load / 800.0, 0.25 * 9.81 * (gdouble) STEP * load / 800.0);
	}

	move_bucket (&s, 2.0f, 0.0f, 0.0f, 2.0);
	heap = lrg_ground_get_height (s.ground, 10.2, 6.0);
	move_bucket (&s, 0.0f, 0.0f, -2.4f, 1.0);
	move_bucket (&s, 0.0f, 0.0f, 0.0f, 2.0);
	g_assert_cmpfloat (lrg_ground_tool_component_get_load (s.digs, NULL), <, 1.0);
	for (i = 0, load = heap; i < 20; i++)
		load = MAX (load, lrg_ground_get_height (s.ground, 9.0 + 0.2 * i, 6.0));
	g_test_message ("a heap of %.2f m", load - heap);
	g_assert_cmpfloat (load - heap, >, 0.2);
	g_assert_cmpfloat_with_epsilon (get_out (s.ground), lrg_ground_tool_component_get_load (s.digs, NULL), 0.05);
	g_assert_true (lrg_ground_balances (s.ground));
	g_object_unref (s.world);
}

/* A game without such ground: the blade does nothing, and the tracks drive on what there is */
static void
test_off (void)
{
	Site                          s;
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *hard = NULL;
	g_autoptr(LrgLevel)           from = NULL;
	GString                      *text = g_string_new (level);

	g_string_replace (text, "{type: ground3d, props: {size-x: 40, size-z: 24, soil: loam, depth: 1.0}}",
	                  "{type: rigid-body3d, props: {body-kind: static}}\n      - {type: collider3d, props: {kind: box, half-extent-x: 40, half-extent-y: 0.5, half-extent-z: 40, offset-y: -0.5}}", 1);
	hard = g_string_free (text, FALSE);
	from = lrg_level_serializer_load_from_data (serializer, hard, -1, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (from, world, NULL, &error));
	s.world = world;
	s.dozer = lrg_world3d_find_by_name (world, "Dozer");
	s.tracks = LRG_TRACK_DRIVE_COMPONENT (lrg_entity3d_get_component (s.dozer, LRG_TYPE_TRACK_DRIVE_COMPONENT));
	s.blade = LRG_GROUND_TOOL_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Blade"), LRG_TYPE_GROUND_TOOL_COMPONENT));
	g_assert_null (lrg_track_drive_component_get_drive (s.tracks));
	g_object_set (s.tracks, "left", 1.0, "right", 1.0, NULL);
	play (&s, 4.0);
	g_assert_nonnull (lrg_track_drive_component_get_drive (s.tracks));
	g_assert_cmpfloat_with_epsilon (get_number (s.tracks, "speed"), 2.9f, 0.1f);
	g_assert_cmpfloat (get_number (s.tracks, "sunk"), ==, 0.0f);
	g_assert_cmpfloat (get_number (s.blade, "depth"), ==, 0.0f);
	g_assert_cmpfloat (get_number (s.blade, "force"), ==, 0.0f);
}

/* What carries a blade sinks in with it when it is told to, and stands on the ground else. */
static void
test_arms (void)
{
	guint arms;

	for (arms = 0; arms < 2u; arms++)
	{
		g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgLevel)           from = NULL;
		g_autofree gchar             *text = g_strdup_printf (
			"type: level\nname: frame\nnodes:\n"
			"  - name: Field\n    components:\n      - {type: ground3d, props: {size-x: 20, size-z: 20, soil: loam, depth: 2}}\n"
			"  - name: Frame\n    transform: {location: [0, 0.6, 0]}\n    components:\n"
			"      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 500}}\n"
			"      - {type: collider3d, props: {kind: box, half-extent-x: 0.5, half-extent-y: 0.2, half-extent-z: 0.5}}\n"
			"    children:\n      - name: Blade\n        transform: {location: [3, 1, 0]}\n        components:\n"
			"          - {type: rigid-body3d, props: {body-kind: kinematic}}\n"
			"          - {type: collider3d, props: {kind: box, half-extent-x: 0.1, half-extent-y: 0.1, half-extent-z: 0.5, offset-y: 1}}\n"
			"          - {type: ground-tool3d, props: {width: 1, height: 0.5, arms: %u}}\n", arms);
		LrgEntity3D *frame;
		gfloat       at[3];
		guint        i;

		from = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
		g_assert_no_error (error);
		lrg_world3d_ensure_physics (world);
		g_assert_true (lrg_level_instantiate_3d (from, world, NULL, &error));
		g_assert_no_error (error);
		frame = lrg_world3d_find_by_name (world, "Frame");
		for (i = 0; i < 90u; i++)
			lrg_world3d_step (world, STEP);
		lrg_entity3d_get_world_position (frame, at);
		if (arms == 0)
			g_assert_cmpfloat_with_epsilon (at[1], 0.2f, 0.05f);
		else
			g_assert_cmpfloat (at[1], <, -1.0f);
	}
}

static void
save_all (Site           *s,
          LrgStateBuffer *buffer,
          LrgGroundComponent *field)
{
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (field), buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (s->tracks), buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (s->blade), buffer);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (s->digs), buffer);
}

/* Taken back to where it was, it does the same again; damaged states are refused. */
static void
test_state (void)
{
	Site                      s;
	LrgGroundComponent       *field;
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new (), again = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;
	gfloat                    at[2][3];
	gsize                     size, cut;
	guint                     i;

	open_site (&s);
	field = LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (s.world, "Field"), LRG_TYPE_GROUND_COMPONENT));
	g_object_set (s.tracks, "left", 0.5, "right", 0.3, NULL);
	move_bucket (&s, 0.3f, -0.6f, 0.0f, 1.0);
	move_bucket (&s, 0.6f, 0.0f, 0.0f, 1.0);
	save_all (&s, buffer, field);
	bytes = lrg_state_buffer_to_bytes (buffer);
	for (i = 0; i < 2; i++)
	{
		play (&s, 2.0);
		lrg_entity3d_get_world_position (s.dozer, at[i]);
		if (i == 0)
		{
			again = lrg_state_buffer_new_from_bytes (bytes);
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (field), again, &error));
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s.tracks), again, &error));
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s.blade), again, &error));
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (s.digs), again, &error));
			g_assert_no_error (error);
		}
	}
	g_test_message ("%.6f %.6f and %.6f %.6f", (gdouble) at[0][0], (gdouble) at[0][2], (gdouble) at[1][0], (gdouble) at[1][2]);
	g_assert_cmpfloat_with_epsilon (at[0][0], at[1][0], 1e-3f);
	g_assert_cmpfloat_with_epsilon (at[0][2], at[1][2], 1e-3f);

	{
		LrgSimStateful           *const those[] = { LRG_SIM_STATEFUL (s.tracks), LRG_SIM_STATEFUL (s.digs) };

		for (i = 0; i < 2; i++)
		{
			g_autoptr(LrgStateBuffer) all = lrg_state_buffer_new ();
			g_autoptr(GBytes)         is = NULL;

			lrg_sim_stateful_save_state (those[i], all);
			is = lrg_state_buffer_to_bytes (all);
			size = g_bytes_get_size (is);
			for (cut = 0; cut < size; cut += 7)
			{
				g_autoptr(GBytes)         part = g_bytes_new_from_bytes (is, 0, cut);
				g_autoptr(LrgStateBuffer) half = lrg_state_buffer_new_from_bytes (part);

				g_assert_false (lrg_sim_stateful_load_state (those[i], half, NULL));
			}
		}
	}
	g_object_unref (s.world);
}

/* The other way: a saved game in a level that was opened anew */
static void
test_saved (void)
{
	Site                      s, t;
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) reads = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	gdouble                   load;
	guint                     i;

	open_site (&s);
	move_bucket (&s, 0.3f, -0.6f, 0.0f, 1.0);
	move_bucket (&s, 0.6f, 0.0f, 0.0f, 2.0);
	g_object_set (s.tracks, "left", 0.5, "right", 0.3, NULL);
	play (&s, 0.1);
	load = lrg_ground_tool_component_get_load (s.digs, NULL);
	g_assert_cmpfloat (load, >, 100.0);
	{
		LrgSaveable *const those[] = { LRG_SAVEABLE (lrg_entity3d_get_component (lrg_world3d_find_by_name (s.world, "Field"), LRG_TYPE_GROUND_COMPONENT)), LRG_SAVEABLE (s.tracks), LRG_SAVEABLE (s.digs) };

		for (i = 0; i < 3; i++)
		{
			lrg_save_context_begin_section (context, lrg_saveable_get_save_id (those[i]));
			g_assert_true (lrg_saveable_save (those[i], context, &error));
			lrg_save_context_end_section (context);
		}
	}
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	open_site (&t);
	reads = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	{
		LrgSaveable *const those[] = { LRG_SAVEABLE (lrg_entity3d_get_component (lrg_world3d_find_by_name (t.world, "Field"), LRG_TYPE_GROUND_COMPONENT)), LRG_SAVEABLE (t.tracks), LRG_SAVEABLE (t.digs) };

		for (i = 0; i < 3; i++)
		{
			g_assert_true (lrg_save_context_enter_section (reads, lrg_saveable_get_save_id (those[i])));
			g_assert_true (lrg_saveable_load (those[i], reads, &error));
			lrg_save_context_leave_section (reads);
		}
	}
	lrg_world3d_step (t.world, STEP);
	g_assert_cmpfloat_with_epsilon (lrg_ground_tool_component_get_load (t.digs, NULL), load, 1.0);
	g_assert_cmpfloat (get_number (t.tracks, "left"), ==, 0.5f);
	g_object_unref (s.world);
	g_object_unref (t.world);
}

/* Made in code, each property says what it was given */
static void
test_made (void)
{
	g_autoptr(LrgGroundToolComponent) tool = lrg_ground_tool_component_new (1.5f, 0.75f, 900.0f);
	g_autoptr(LrgTrackDriveComponent) tracks = lrg_track_drive_component_new ();
	const gchar *const                names[] = { "length", "width", "gauge", "rise", "grip", "rolling", "pull", "most-speed", "power" };
	LrgGroundHold                     hold;
	guint                             i, rollers;

	g_assert_cmpfloat (get_number (tool, "width"), ==, 1.5f);
	g_assert_cmpfloat (get_number (tool, "height"), ==, 0.75f);
	g_assert_cmpfloat (get_number (tool, "capacity"), ==, 900.0f);
	g_assert_false (lrg_ground_tool_component_get_hold (tool, &hold));
	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_assert_cmpfloat (get_number (tracks, names[i]), ==, -1.0f);
		g_object_set (tracks, names[i], 0.5, NULL);
		g_assert_cmpfloat (get_number (tracks, names[i]), ==, 0.5f);
	}
	g_object_set (tracks, "rollers", 5, "along", 0.25, NULL);
	g_object_get (tracks, "rollers", &rollers, NULL);
	g_assert_cmpuint (rollers, ==, 5);
	g_assert_cmpfloat (get_number (tracks, "along"), ==, 0.25f);
	g_assert_null (lrg_track_drive_component_get_drive (tracks));
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/ground-tool-level/blade", test_blade);
	g_test_add_func ("/ground-tool-level/bucket", test_bucket);
	g_test_add_func ("/ground-tool-level/off", test_off);
	g_test_add_func ("/ground-tool-level/arms", test_arms);
	g_test_add_func ("/ground-tool-level/state", test_state);
	g_test_add_func ("/ground-tool-level/saved", test_saved);
	g_test_add_func ("/ground-tool-level/made", test_made);
	return g_test_run ();
}
