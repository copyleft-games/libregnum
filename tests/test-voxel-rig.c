/* test-voxel-rig.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelRig and LrgVoxelFrameAnimation: skeletons from parts, name
 * binding through the bone map rules, automatic bone layers, skinned
 * meshes (valid geometry, a rotated bone moves only its voxels, joint
 * smoothing weights) and flipbook playback.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

/* two_part_model:
 * A 2 x 4 x 2 torso (bone "spine") and a 1 x 4 x 1 arm (bone "arm.l")
 * hanging from it, pivot at the shoulder; voxel size 1. */
static LrgVoxelModel *
two_part_model (void)
{
	LrgVoxelModel *m = lrg_voxel_model_new ();
	g_autoptr(LrgVoxelVolume) torso = lrg_voxel_volume_new (2, 4, 2);
	g_autoptr(LrgVoxelVolume) arm = lrg_voxel_volume_new (1, 4, 1);

	lrg_voxel_volume_fill (torso, 3);
	lrg_voxel_volume_fill (arm, 4);
	lrg_voxel_model_set_voxel_size (m, 1.0f);
	lrg_voxel_model_add_part (m, "torso", torso, 0, 0, 0);
	lrg_voxel_model_add_part (m, "arm", arm, 2, 0, 0);
	lrg_voxel_model_set_part_parent (m, 1, 0);
	lrg_voxel_model_set_part_bone (m, 0, "spine");
	lrg_voxel_model_set_part_bone (m, 1, "arm.l");
	lrg_voxel_model_set_part_pivot (m, 0, 1.0f, 0.0f, 1.0f);
	lrg_voxel_model_set_part_pivot (m, 1, 2.5f, 4.0f, 0.5f);
	return m;
}

/* rotate_bone:
 * Sets bone @b's local rotation to @angle about Z and recomputes the
 * world poses. */
static void
rotate_bone (LrgSkeleton *sk,
             gint         b,
             gfloat       angle)
{
	LrgBone *bone = lrg_skeleton_get_bone (sk, b);
	g_autoptr(LrgBonePose) pose = lrg_bone_pose_copy (lrg_bone_get_local_pose (bone));

	pose->rotation_x = 0.0f;
	pose->rotation_y = 0.0f;
	pose->rotation_z = sinf (angle * 0.5f);
	pose->rotation_w = cosf (angle * 0.5f);
	lrg_bone_set_local_pose (bone, pose);
	lrg_skeleton_calculate_world_poses (sk);
}

static void
test_rig_build_skeleton (void)
{
	g_autoptr(LrgVoxelModel) m = two_part_model ();
	g_autoptr(LrgSkeleton)   sk = lrg_voxel_rig_build_skeleton (m);
	LrgBone *arm;
	g_autofree LrgBonePose *rest = g_new0 (LrgBonePose, 2);

	g_assert_nonnull (sk);
	g_assert_cmpuint (lrg_skeleton_get_bone_count (sk), ==, 2);
	arm = lrg_skeleton_get_bone (sk, 1);
	g_assert_cmpstr (lrg_bone_get_name (arm), ==, "arm.l");
	g_assert_cmpint (lrg_bone_get_parent_index (arm), ==, 0);
	/* rest positions at the pivots, in model space */
	g_assert_true (lrg_skeleton_compute_bind_world_poses (sk, rest, 2));
	g_assert_cmpfloat_with_epsilon (rest[1].position_x, 2.5f, 1e-5);
	g_assert_cmpfloat_with_epsilon (rest[1].position_y, 4.0f, 1e-5);
	g_assert_nonnull (lrg_skeleton_get_inverse_bind_matrix (sk, 1));

	/* no parts: no skeleton */
	{
		g_autoptr(LrgVoxelModel) empty = lrg_voxel_model_new ();

		g_assert_null (lrg_voxel_rig_build_skeleton (empty));
	}
}

static void
test_rig_bind_names (void)
{
	g_autoptr(LrgVoxelModel) m = two_part_model ();
	g_autoptr(LrgSkeleton)   sk = lrg_skeleton_new ();
	g_autoptr(LrgVoxelRig)   rig = NULL;
	g_autoptr(LrgBoneMap)    map = lrg_bone_map_new ();
	g_autoptr(LrgBone)       b0 = lrg_bone_new ("Hips", 0);
	g_autoptr(LrgBone)       b1 = lrg_bone_new ("Spine", 1);
	g_autoptr(LrgBone)       b2 = lrg_bone_new ("LeftArm", 2);
	g_autoptr(LrgVoxelVolume) hat = lrg_voxel_volume_new (1, 1, 1);

	lrg_bone_set_parent_index (b1, 0);
	lrg_bone_set_parent_index (b2, 1);
	lrg_skeleton_add_bone (sk, b0);
	lrg_skeleton_add_bone (sk, b1);
	lrg_skeleton_add_bone (sk, b2);
	/* a part with no matching bone follows its parent */
	lrg_voxel_volume_fill (hat, 1);
	lrg_voxel_model_add_part (m, "hat", hat, 2, 5, 0);
	lrg_voxel_model_set_part_parent (m, 2, 1);

	rig = lrg_voxel_rig_new (m, sk);
	/* "spine" = "Spine" (case), "arm.l" = "LeftArm" (side words) */
	g_assert_cmpint (lrg_voxel_rig_get_part_bone (rig, 0), ==, 1);
	g_assert_cmpint (lrg_voxel_rig_get_part_bone (rig, 1), ==, 2);
	g_assert_cmpint (lrg_voxel_rig_get_part_bone (rig, 2), ==, 2);
	g_assert_cmpint (lrg_voxel_rig_get_part_bone (rig, 3), ==, -1);
	g_assert_cmpuint (lrg_voxel_rig_bind (rig), ==, 2);

	/* an explicit pair wins */
	lrg_bone_map_set (map, "spine", "Hips");
	lrg_voxel_rig_set_bone_map (rig, map);
	lrg_voxel_rig_bind (rig);
	g_assert_cmpint (lrg_voxel_rig_get_part_bone (rig, 0), ==, 0);
	g_assert_true (lrg_voxel_rig_set_part_bone (rig, 0, 2));
	g_assert_false (lrg_voxel_rig_set_part_bone (rig, 0, 3));
	g_assert_false (lrg_voxel_rig_set_part_bone (rig, 9, 0));
}

static void
test_rig_skinned_mesh_moves_one_bone (void)
{
	g_autoptr(LrgVoxelModel)  m = two_part_model ();
	g_autoptr(LrgSkeleton)    sk = lrg_voxel_rig_build_skeleton (m);
	g_autoptr(LrgVoxelRig)    rig = lrg_voxel_rig_new (m, sk);
	g_autoptr(LrgSkinnedMesh) mesh = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gfloat        *posed = NULL;
	const gfloat *bind;
	const guint8 *bones;
	const gfloat *w;
	guint nv;
	guint v;
	guint moved = 0;

	mesh = lrg_voxel_rig_build_skinned_mesh (rig, 0, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_skinned_mesh_get_bone_count (mesh), ==, 2);
	nv = lrg_skinned_mesh_get_vertex_count (mesh);
	/* two greedy boxes: 6 quads each */
	g_assert_cmpuint (nv, ==, 48);
	g_assert_cmpuint (lrg_skinned_mesh_get_triangle_count (mesh), ==, 24);
	bind = lrg_skinned_mesh_get_bind_positions (mesh);
	w = lrg_skinned_mesh_get_weights (mesh, &bones);
	for (v = 0; v < nv; v++)
	{
		/* rigid parts: one bone, full weight; the arm's 24 vertices on bone 1 */
		g_assert_cmpfloat_with_epsilon (w[v * 4], 1.0f, 1e-6);
		if (bones[v * 4] == 1)
		{
			g_assert_cmpfloat (bind[v * 3], >, 2.0f - 1e-4f);
			moved++;
		}
	}
	g_assert_cmpuint (moved, ==, 24);
	moved = 0;

	/* swing the arm a quarter turn about Z at the shoulder */
	rotate_bone (sk, 1, (gfloat) G_PI_2);
	g_assert_true (lrg_skinned_mesh_apply_skeleton (mesh, sk));
	posed = g_new (gfloat, nv * 3);
	lrg_skinned_mesh_skin (mesh, posed, NULL);
	for (v = 0; v < nv; v++)
	{
		gfloat d = fabsf (posed[v * 3] - bind[v * 3]) + fabsf (posed[v * 3 + 1] - bind[v * 3 + 1]) +
		           fabsf (posed[v * 3 + 2] - bind[v * 3 + 2]);

		if (bones[v * 4] == 0)
			g_assert_cmpfloat (d, <, 1e-4f);
		else if (d > 1e-3f)
			moved++;
	}
	/* every arm vertex moved except those on the rotation axis (none: the
	 * pivot is at the arm's top centre, not on a vertex) */
	g_assert_cmpuint (moved, ==, 24);
	/* the arm's bottom (y = 0, 4 below the shoulder) swings to +x of it */
	for (v = 0; v < nv; v++)
		if (bones[v * 4] == 1 && fabsf (bind[v * 3 + 1]) < 1e-4f)
			g_assert_cmpfloat (posed[v * 3 + 1], >, 3.0f);
}

static void
test_rig_auto_assign_and_smooth (void)
{
	g_autoptr(LrgVoxelModel)  m = lrg_voxel_model_new ();
	g_autoptr(LrgVoxelVolume) col = lrg_voxel_volume_new (1, 8, 1);
	g_autoptr(LrgSkeleton)    sk = lrg_skeleton_new ();
	g_autoptr(LrgVoxelRig)    rig = NULL;
	g_autoptr(LrgSkinnedMesh) mesh = NULL;
	const guint8 *layer;
	const guint8 *bones;
	const gfloat *w;
	const gfloat *bind;
	gsize len;
	guint i;
	guint blended = 0;

	/* a column and a three-bone chain up its middle at y = 0, 4, 8 */
	lrg_voxel_volume_fill (col, 9);
	lrg_voxel_model_set_voxel_size (m, 1.0f);
	lrg_voxel_model_add_part (m, "body", col, 0, 0, 0);
	for (i = 0; i < 3; i++)
	{
		g_autofree gchar      *name = g_strdup_printf ("b%u", i);
		g_autoptr(LrgBone)     bone = lrg_bone_new (name, (gint) i);
		g_autoptr(LrgBonePose) pose = lrg_bone_pose_new_with_values (i == 0 ? 0.5f : 0.0f, i == 0 ? 0.0f : 4.0f,
		                                                             i == 0 ? 0.5f : 0.0f, 0.0f, 0.0f, 0.0f, 1.0f,
		                                                             1.0f, 1.0f, 1.0f);

		lrg_bone_set_parent_index (bone, (gint) i - 1);
		lrg_bone_set_bind_pose (bone, pose);
		lrg_bone_set_local_pose (bone, pose);
		lrg_skeleton_add_bone (sk, bone);
	}
	lrg_skeleton_calculate_world_poses (sk);
	rig = lrg_voxel_rig_new (m, sk);
	g_assert_cmpuint (lrg_voxel_rig_auto_assign (rig, -1), ==, 8);
	layer = lrg_voxel_model_get_part_bone_layer (m, 0, &len);
	g_assert_cmpuint (len, ==, 8);
	for (i = 0; i < 8; i++)
		g_assert_cmpuint (layer[i], ==, (i < 4) ? 0 : 1);
	g_assert_cmpuint (lrg_voxel_rig_auto_assign (rig, 5), ==, 0);

	/* without smoothing: one bone per vertex; with it, the joint ring at
	 * y = 4 blends bones 0 and 1 half and half */
	lrg_voxel_rig_set_smooth_joints (rig, TRUE);
	g_assert_true (lrg_voxel_rig_get_smooth_joints (rig));
	mesh = lrg_voxel_rig_build_skinned_mesh (rig, 0, NULL);
	g_assert_nonnull (mesh);
	w = lrg_skinned_mesh_get_weights (mesh, &bones);
	bind = lrg_skinned_mesh_get_bind_positions (mesh);
	for (i = 0; i < lrg_skinned_mesh_get_vertex_count (mesh); i++)
	{
		if (fabsf (bind[i * 3 + 1] - 4.0f) < 1e-4f)
		{
			g_assert_cmpfloat_with_epsilon (w[i * 4], 0.5f, 1e-5);
			g_assert_cmpfloat_with_epsilon (w[i * 4 + 1], 0.5f, 1e-5);
			g_assert_true ((bones[i * 4] == 0 && bones[i * 4 + 1] == 1) ||
			               (bones[i * 4] == 1 && bones[i * 4 + 1] == 0));
			blended++;
		}
		else
			g_assert_cmpfloat_with_epsilon (w[i * 4], 1.0f, 1e-5);
	}
	/* each bone's box has 4 corners on the joint plane */
	g_assert_cmpuint (blended, >=, 8);
}

static void
test_rig_errors (void)
{
	g_autoptr(LrgVoxelModel) m = two_part_model ();
	g_autoptr(LrgSkeleton)   sk = lrg_skeleton_new ();
	g_autoptr(LrgVoxelRig)   rig = NULL;
	g_autoptr(LrgSkinnedMesh) mesh = NULL;
	g_autoptr(GError)        error = NULL;
	guint i;

	for (i = 0; i < 65; i++)
	{
		g_autofree gchar  *name = g_strdup_printf ("b%u", i);
		g_autoptr(LrgBone) bone = lrg_bone_new (name, (gint) i);

		lrg_skeleton_add_bone (sk, bone);
	}
	rig = lrg_voxel_rig_new (m, sk);
	mesh = lrg_voxel_rig_build_skinned_mesh (rig, 0, &error);
	g_assert_null (mesh);
	g_assert_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT);
}

/* ==========================================================================
 * Frame animation
 * ========================================================================== */

static LrgVoxelModel *
flipbook (void)
{
	LrgVoxelModel *m = lrg_voxel_model_new ();
	guint i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgVoxelVolume) v = lrg_voxel_volume_new (3, 3, 3);

		lrg_voxel_volume_set (v, (gint) i, 0, 0, 5);
		if (i == 0)
			lrg_voxel_model_add_part (m, "flame", v, 0, 0, 0);
		else
			lrg_voxel_model_add_part_frame (m, 0, v);
	}
	return m;
}

static void
test_frame_animation (void)
{
	g_autoptr(LrgVoxelModel)          m = flipbook ();
	g_autoptr(LrgVoxelFrameAnimation) anim = lrg_voxel_frame_animation_new (m);
	LrgVoxelMeshData *a;
	LrgVoxelMeshData *t = NULL;
	gfloat mn[3];
	gfloat mx[3];

	g_assert_true (lrg_voxel_frame_animation_get_model (anim) == m);
	lrg_voxel_frame_animation_set_fps (anim, 10.0f);
	g_assert_cmpfloat (lrg_voxel_frame_animation_get_fps (anim), ==, 10.0f);
	g_assert_false (lrg_voxel_frame_animation_update (anim, 0.05f));
	g_assert_cmpuint (lrg_voxel_frame_animation_get_frame (anim), ==, 0);
	g_assert_true (lrg_voxel_frame_animation_update (anim, 0.06f));
	g_assert_cmpuint (lrg_voxel_frame_animation_get_frame (anim), ==, 1);
	/* looping wraps: 0.31 s at 10 fps over 3 frames is frame 0 */
	lrg_voxel_frame_animation_update (anim, 0.2f);
	g_assert_cmpuint (lrg_voxel_frame_animation_get_frame (anim), ==, 0);
	g_assert_false (lrg_voxel_frame_animation_update (anim, 0.0f));

	/* not looping: stop on the last frame */
	lrg_voxel_frame_animation_set_loop (anim, FALSE);
	lrg_voxel_frame_animation_set_frame (anim, 1);
	lrg_voxel_frame_animation_update (anim, 5.0f);
	g_assert_cmpuint (lrg_voxel_frame_animation_get_frame (anim), ==, 2);
	g_assert_false (lrg_voxel_frame_animation_is_playing (anim));
	g_assert_false (lrg_voxel_frame_animation_update (anim, 1.0f));
	lrg_voxel_frame_animation_set_playing (anim, TRUE);
	g_assert_true (lrg_voxel_frame_animation_is_playing (anim));
	lrg_voxel_frame_animation_set_frame (anim, 7);
	g_assert_cmpuint (lrg_voxel_frame_animation_get_frame (anim), ==, 1);

	/* meshes per frame, kept until invalidated */
	a = lrg_voxel_frame_animation_get_mesh (anim, 2, &t);
	g_assert_nonnull (t);
	g_assert_true (lrg_voxel_frame_animation_get_mesh (anim, 2, NULL) == a);
	g_assert_true (lrg_voxel_mesh_data_get_bounds (a, mn, mx));
	/* frame 2's voxel sits at x = 2 (voxel size 1/16) */
	g_assert_cmpfloat_with_epsilon (mn[0], 2.0f / 16.0f, 1e-6);
	g_assert_true (lrg_voxel_frame_animation_get_mesh (anim, 5, NULL) == a);
	lrg_voxel_frame_animation_invalidate (anim);
	g_assert_nonnull (lrg_voxel_frame_animation_get_mesh (anim, 2, NULL));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/voxel/rig/build-skeleton", test_rig_build_skeleton);
	g_test_add_func ("/voxel/rig/bind-names", test_rig_bind_names);
	g_test_add_func ("/voxel/rig/skinned-mesh-moves-one-bone", test_rig_skinned_mesh_moves_one_bone);
	g_test_add_func ("/voxel/rig/auto-assign-smooth", test_rig_auto_assign_and_smooth);
	g_test_add_func ("/voxel/rig/errors", test_rig_errors);
	g_test_add_func ("/voxel/rig/frame-animation", test_frame_animation);

	return g_test_run ();
}
