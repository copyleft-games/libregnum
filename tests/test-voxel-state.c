/* test-voxel-state.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel worlds in saves, replays and scenes: LrgSimStateful snapshots
 * and rollback (edits after a snapshot are undone, including chunks
 * that did not exist), the checksum golden, corrupt state, LrgSaveable
 * through a save context, the world3d components (a .rvworld asset,
 * static physics bodies a ray hits) and the level node kinds.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define GOLDEN_NAME "voxel-world-state.golden"

/* make_world:
 * A world with a stone registry and a few edits in two chunks. */
static LrgVoxelWorld *
make_world (guint16 *out_stone)
{
	LrgVoxelWorld *w = lrg_voxel_world_new ();
	guint16        stone = lrg_voxel_block_registry_add (lrg_voxel_world_get_registry (w), "stone", NULL);
	gint x;

	for (x = 0; x < 40; x++)
		lrg_voxel_world_set_voxel (w, x, 0, 0, stone);
	lrg_voxel_world_set_density (w, 3, 1, 0, 200);
	*out_stone = stone;
	return w;
}

static void
test_state_round_trip_and_golden (void)
{
	g_autoptr(LrgVoxelWorld)  a = NULL;
	g_autoptr(LrgVoxelWorld)  b = NULL;
	g_autoptr(LrgStateBuffer) buf = lrg_state_buffer_new ();
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *golden = NULL;
	g_autofree gchar         *expected = NULL;
	g_autofree gchar         *text = NULL;
	guint16 stone;

	a = make_world (&stone);
	b = make_world (&stone);
	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (a)), ==, "voxel-world");
	lrg_voxel_world_set_save_id (a, "overworld");
	g_assert_cmpstr (lrg_voxel_world_get_save_id (a), ==, "overworld");
	lrg_voxel_world_set_save_id (a, NULL);

	/* equal worlds, equal checksums; an edit changes it */
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a)), ==,
	                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b)));
	lrg_voxel_world_set_voxel (b, 5, 5, 5, stone);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a)), !=,
	                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b)));

	/* a's state loaded into b makes them equal again */
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), buf);
	lrg_state_buffer_rewind (buf);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), buf, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (b, 5, 5, 5), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a)), ==,
	                  lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (b)));
	g_assert_cmpuint (lrg_voxel_world_checksum (a), ==, lrg_voxel_world_checksum (b));

	/* the checksum is a cross-platform golden */
	text = g_strdup_printf ("%016" G_GINT64_MODIFIER "x\n", lrg_sim_stateful_checksum (LRG_SIM_STATEFUL (a)));
	golden = g_test_build_filename (G_TEST_DIST, "golden", GOLDEN_NAME, NULL);
	if (g_getenv ("LRG_UPDATE_GOLDEN") != NULL)
		g_assert_true (g_file_set_contents (golden, text, -1, NULL));
	g_assert_true (g_file_get_contents (golden, &expected, NULL, NULL));
	g_assert_cmpstr (text, ==, expected);
}

static void
test_state_rollback (void)
{
	g_autoptr(LrgVoxelWorld)  w = NULL;
	g_autoptr(LrgStateBuffer) snap = lrg_state_buffer_new ();
	guint16 stone;
	guint64 before;

	w = make_world (&stone);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (w), snap);
	before = lrg_voxel_world_checksum (w);
	g_assert_cmpuint (lrg_voxel_world_get_history_count (w), ==, 2);

	/* after the snapshot: edit an existing chunk, create a new one */
	lrg_voxel_world_set_voxel (w, 1, 0, 0, LRG_VOXEL_AIR);
	lrg_voxel_world_set_voxel (w, 100, 100, 100, stone);
	g_assert_true (lrg_voxel_world_has_chunk (w, 3, 3, 3));

	/* rolling back restores both */
	lrg_state_buffer_rewind (snap);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w), snap, NULL));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (w, 1, 0, 0), ==, stone);
	g_assert_false (lrg_voxel_world_has_chunk (w, 3, 3, 3));
	g_assert_cmpuint (lrg_voxel_world_checksum (w), ==, before);

	/* forgetting the history keeps the content */
	lrg_voxel_world_forget_history (w);
	g_assert_cmpuint (lrg_voxel_world_get_history_count (w), ==, 0);
	g_assert_cmpuint (lrg_voxel_world_checksum (w), ==, before);
}

static void
test_state_corrupt (void)
{
	g_autoptr(LrgVoxelWorld)  w = NULL;
	g_autoptr(LrgStateBuffer) buf = lrg_state_buffer_new ();
	g_autoptr(GBytes)         full = NULL;
	gsize         len;
	const guint8 *data;
	gsize         cut;
	guint16       stone;
	guint64       sum;

	w = make_world (&stone);
	sum = lrg_voxel_world_checksum (w);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (w), buf);
	full = lrg_state_buffer_to_bytes (buf);
	data = g_bytes_get_data (full, &len);
	/* every truncation fails and leaves the world as it was */
	for (cut = 0; cut + 1 < len; cut += 7)
	{
		g_autoptr(LrgStateBuffer) part = lrg_state_buffer_new_from_data (data, cut);
		g_autoptr(GError)         error = NULL;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w), part, &error));
		g_assert_nonnull (error);
		g_assert_cmpuint (lrg_voxel_world_checksum (w), ==, sum);
	}
}

static void
test_saveable (void)
{
	g_autoptr(LrgVoxelWorld)  a = NULL;
	g_autoptr(LrgVoxelWorld)  b = lrg_voxel_world_new ();
	g_autoptr(LrgSaveContext) save = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) load = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *yaml = NULL;
	guint16 stone;

	a = make_world (&stone);
	lrg_voxel_block_registry_add (lrg_voxel_world_get_registry (b), "stone", NULL);
	g_assert_cmpstr (lrg_saveable_get_save_id (LRG_SAVEABLE (a)), ==, "voxel-world");
	lrg_save_context_begin_section (save, "voxel-world");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (a), save, &error));
	lrg_save_context_end_section (save);
	yaml = lrg_save_context_to_string (save, &error);
	g_assert_no_error (error);

	load = lrg_save_context_new_for_load (yaml, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (load, "voxel-world"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (b), load, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_voxel_world_checksum (a), ==, lrg_voxel_world_checksum (b));
	g_assert_true (lrg_voxel_world_is_chunk_modified (b, 1, 0, 0));
	g_assert_cmpuint (lrg_voxel_world_get_density (b, 3, 1, 0), ==, 200);
}

/* ==========================================================================
 * Components and levels
 * ========================================================================== */

static void
test_world_component (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D) ground = lrg_entity3d_new_with_name ("voxels");
	g_autoptr(LrgVoxelWorldComponent) vc = lrg_voxel_world_component_new ();
	g_autoptr(GError)      error = NULL;
	g_autofree gchar      *dir = g_dir_make_tmp ("lrg-rvworld-XXXXXX", NULL);
	g_autofree gchar      *blocks = g_build_filename (dir, "blocks.yaml", NULL);
	g_autofree gchar      *asset = g_build_filename (dir, "plain.rvworld", NULL);
	g_autofree gchar      *bad = g_build_filename (dir, "bad.rvworld", NULL);
	LrgVoxelWorld         *vw;
	LrgRayHit              ray;
	gfloat o[3] = { 4.5f, 20.0f, 4.5f };
	gfloat d[3] = { 0.0f, -1.0f, 0.0f };
	gint   x;
	gint   z;

	/* a .rvworld without a recipe: a fixed world of the asset's blocks */
	g_assert_true (g_file_set_contents (blocks, "blocks:\n  - name: stone\n    color: \"#808080\"\n", -1, NULL));
	g_assert_true (g_file_set_contents (asset, "rvworld: 1\nblocks: blocks.yaml\nvoxel-size: 0.5\n"
	                                    "save-id: plain\nlighting: false\n", -1, NULL));
	g_assert_true (g_file_set_contents (bad, "rvworld: 2\n", -1, NULL));
	g_assert_false (lrg_voxel_world_component_load_asset (vc, bad, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);

	g_object_set (vc, "asset-path", asset, NULL);
	vw = lrg_voxel_world_component_get_world (vc);
	g_assert_nonnull (vw);
	g_assert_cmpfloat (lrg_voxel_world_get_voxel_size (vw), ==, 0.5f);
	g_assert_cmpstr (lrg_voxel_world_get_save_id (vw), ==, "plain");
	g_assert_null (lrg_voxel_world_component_get_streamer (vc));
	g_assert_null (lrg_voxel_world_component_get_lighting (vc));
	g_assert_nonnull (lrg_voxel_world_component_get_renderer (vc));
	for (z = 0; z < 16; z++)
		for (x = 0; x < 16; x++)
			lrg_voxel_world_set_voxel (vw, x, 0, z, 1);

	/* in a world3d: a static body per chunk in its physics */
	lrg_world3d_ensure_physics (world);
	lrg_entity3d_add_component (ground, LRG_COMPONENT (vc));
	lrg_world3d_add_entity (world, ground);
	lrg_world3d_step (world, 1.0f / 60.0f);
	lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_cmpuint (lrg_voxel_collider_get_chunk_count (lrg_voxel_world_component_get_collider (vc)), ==, 1);
	g_assert_true (lrg_dynamics_world_raycast (lrg_world3d_get_physics (world), o, d, 100.0f, G_MAXUINT32,
	                                           G_MAXUINT, &ray));
	/* half-size voxels: the slab's top is at y = 0.5 */
	g_assert_cmpfloat_with_epsilon (ray.point[1], 0.5f, 1e-3);

	g_remove (blocks);
	g_remove (asset);
	g_remove (bad);
	g_rmdir (dir);
}

static void
test_model_component (void)
{
	g_autoptr(LrgVoxelModelComponent) mc = lrg_voxel_model_component_new ();
	g_autoptr(LrgVoxelModel)          m = lrg_voxel_model_new ();
	g_autoptr(LrgVoxelVolume)         body = lrg_voxel_volume_new (2, 4, 2);
	g_autoptr(LrgVoxelVolume)         head = lrg_voxel_volume_new (2, 2, 2);
	g_autoptr(LrgVoxelVolume)         head2 = lrg_voxel_volume_new (2, 2, 2);
	g_autoptr(GError)                 error = NULL;
	LrgAnimator      *anim;
	LrgBoundingBox3D  box;

	lrg_voxel_volume_fill (body, 3);
	lrg_voxel_volume_fill (head, 4);
	lrg_voxel_volume_fill (head2, 5);
	lrg_voxel_model_set_voxel_size (m, 0.25f);
	lrg_voxel_model_add_part (m, "body", body, 0, 0, 0);
	lrg_voxel_model_add_part (m, "head", head, 0, 4, 0);
	lrg_voxel_model_add_part_frame (m, 1, head2);
	lrg_voxel_model_set_part_parent (m, 1, 0);
	g_assert_null (lrg_voxel_model_component_rig (mc, NULL, &error));
	g_clear_error (&error);
	lrg_voxel_model_component_set_model (mc, m);
	g_assert_true (lrg_voxel_model_component_get_model (mc) == m);

	/* bounds in metres */
	g_assert_true (LRG_COMPONENT_GET_CLASS (mc)->get_bounds (LRG_COMPONENT (mc), &box));
	g_assert_cmpfloat_with_epsilon (box.max.y, 1.5f, 1e-6);

	/* a flipbook advances */
	g_object_set (mc, "fps", 10.0f, NULL);
	LRG_COMPONENT_GET_CLASS (mc)->update (LRG_COMPONENT (mc), 0.15f);
	g_assert_cmpuint (lrg_voxel_model_component_get_frame (mc), ==, 1);

	/* rigging builds a skeleton from the parts and an animator */
	anim = lrg_voxel_model_component_rig (mc, NULL, &error);
	g_assert_no_error (error);
	g_assert_nonnull (anim);
	g_assert_nonnull (lrg_voxel_model_component_get_rig (mc));
	g_assert_cmpuint (lrg_skeleton_get_bone_count (lrg_animator_get_skeleton (anim)), ==, 2);
}

static void
test_level_kinds (void)
{
	GEnumClass *k = g_type_class_ref (LRG_TYPE_NODE_VISUAL_KIND);

	g_assert_nonnull (g_enum_get_value_by_nick (k, "voxel-world"));
	g_assert_nonnull (g_enum_get_value_by_nick (k, "voxel-model"));
	g_assert_true (lrg_level_visual_get_component_type (LRG_NODE_VISUAL_VOXEL_WORLD) ==
	               LRG_TYPE_VOXEL_WORLD_COMPONENT);
	g_assert_true (lrg_level_visual_get_component_type (LRG_NODE_VISUAL_VOXEL_MODEL) ==
	               LRG_TYPE_VOXEL_MODEL_COMPONENT);
	g_type_class_unref (k);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/state/round-trip-golden", test_state_round_trip_and_golden);
	g_test_add_func ("/voxel/state/rollback", test_state_rollback);
	g_test_add_func ("/voxel/state/corrupt", test_state_corrupt);
	g_test_add_func ("/voxel/state/saveable", test_saveable);
	g_test_add_func ("/voxel/state/world-component", test_world_component);
	g_test_add_func ("/voxel/state/model-component", test_model_component);
	g_test_add_func ("/voxel/state/level-kinds", test_level_kinds);

	return g_test_run ();
}
