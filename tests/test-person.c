/* test-person.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRig, motion files, LrgPerson and LrgPersonComponent: bones, skin
 * weights and clips from text, a small person made without a window, who
 * walks, sits, looks and speaks; and on the GPU (under xrun.sh) that a
 * body bent by the graphics card is the one the processor bends.
 */

#include <fcntl.h>
#include <glib/gstdio.h>
#include <math.h>
#include <raylib.h>
#include <rlgl.h>
#include <string.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#include <sys/stat.h>
#include <unistd.h>

#include <libregnum.h>

static gboolean gpu_ready = FALSE;

static const gchar rig_text[] =
	"version: 1\n"
	"name: doll\n"
	"mirror: true\n"
	"bones:\n"
	"- {name: hips, at: [0, 0.9, 0], to: [0, 1.0, 0], radius: 0.12}\n"
	"- {name: chest, parent: hips, at: [0, 1.1, 0], to: [0, 1.4, 0], radius: 0.12}\n"
	"- {name: neck, parent: chest, at: [0, 1.45, 0], radius: 0.05}\n"
	"- {name: head, parent: neck, at: [0, 1.55, 0], to: [0, 1.7, 0], radius: 0.09}\n"
	"- {name: upper_arm.L, parent: chest, at: [0, 1.4, -0.18], radius: 0.05}\n"
	"- {name: lower_arm.L, parent: upper_arm.L, at: [0, 1.12, -0.2], radius: 0.04}\n"
	"- {name: hand.L, parent: lower_arm.L, at: [0, 0.86, -0.2], to: [0, 0.78, -0.2], radius: 0.03}\n"
	"- {name: twist.L, parent: lower_arm.L, at: [0, 0.98, -0.2], twist_of: hand.L, twist_share: 0.5}\n"
	"- {name: upper_leg.L, parent: hips, at: [0, 0.88, -0.09], radius: 0.07}\n"
	"- {name: lower_leg.L, parent: upper_leg.L, at: [0.01, 0.48, -0.09], radius: 0.05}\n"
	"- {name: foot.L, parent: lower_leg.L, at: [0, 0.08, -0.09], to: [0.1, 0.03, -0.09], radius: 0.04}\n"
	"- {name: eye.L, parent: head, at: [0.07, 1.62, -0.03], radius: 0.012}\n"
	"- {name: lid_up.L, parent: head, at: [0.07, 1.62, -0.03],\n"
	"   areas: [{at: [0.09, 1.63, -0.03], radii: 0.02, soft: 0.5, side: [0, 1, 0], edge: 0.004}]}\n"
	"- {name: jaw, parent: head, at: [0.01, 1.6, 0], areas: [{at: [0.07, 1.56, 0], radii: [0.05, 0.03, 0.05]}]}\n"
	"- {name: hem, parent: hips, at: [-0.12, 0.85, 0], to: [-0.12, 0.6, 0], radius: 0.05, follows: upper_leg.L, follow_share: 0.5}\n"
	"limbs:\n"
	"- {name: hand.L, bones: [upper_arm.L, lower_arm.L, hand.L], pole: [-1, 0, 0]}\n"
	"- {name: foot.L, bones: [upper_leg.L, lower_leg.L, foot.L], pole: [1, 0, 0], heel: [-0.05, 0, -0.09], ball: [0.1, 0, -0.09]}\n"
	"chains:\n"
	"- {name: hem, bones: [hem], stiffness: 40, damping: 3, gravity: 5}\n"
	"colliders: [hips, upper_leg.L, upper_leg.R]\n";

static const gchar motion_text[] =
	"version: 1\n"
	"rig: doll.rig.yaml\n"
	"rate: 60\n"
	"clips:\n"
	"- name: idle\n"
	"  length: 2\n"
	"  loop: true\n"
	"  bones: {chest: {turn: [[0, 0, 0, 0], [1, 0, 0, 2]]}}\n"
	"- name: walk\n"
	"  length: 1\n"
	"  loop: true\n"
	"  mirror: 0.5\n"
	"  events: [[0, footstep], [0.5, footstep]]\n"
	"  bones:\n"
	"    hips: {move: [0, -0.05, 0]}\n"
	"  limbs:\n"
	"    foot.L:\n"
	"      by: [[0, 0.2, 0, 0, linear], [0.6, -0.3, 0, 0], [0.8, 0, 0.1, 0]]\n"
	"      roll: [[0, 0], [0.45, 0], [0.6, 30], [0.8, 0]]\n"
	"- name: reach\n"
	"  length: 0.5\n"
	"  limbs: {hand.L: {at: [[0, 0.2, 1.1, -0.2], [0.5, 0.3, 1.3, -0.1]], turn: [0, 0, 90]}}\n"
	"- name: wave\n"
	"  length: 0.5\n"
	"  bones: {upper_arm.R: {turn: [0, 0, 90]}}\n";

static const gchar graph_text[] =
	"version: 1\n"
	"name: doll\n"
	"clips:\n"
	"  idle: {source: doll.motion.yaml}\n"
	"  walk: {source: doll.motion.yaml}\n"
	"  wave: {source: doll.motion.yaml}\n"
	"parameters:\n"
	"- {name: speed, type: float}\n"
	"- {name: seated, type: bool}\n"
	"- {name: speaking, type: bool}\n"
	"- {name: wave, type: trigger}\n"
	"layers:\n"
	"- name: body\n"
	"  default: stand\n"
	"  states:\n"
	"  - {name: stand, clip: idle}\n"
	"  - {name: go, clip: walk}\n"
	"  transitions:\n"
	"  - {from: stand, to: go, duration: 0.1, conditions: [{parameter: speed, op: '>', value: 0.1}]}\n"
	"  - {from: go, to: stand, duration: 0.1, conditions: [{parameter: speed, op: '<', value: 0.1}]}\n"
	"- name: arm\n"
	"  mask: [upper_arm.R]\n"
	"  default: none\n"
	"  states:\n"
	"  - {name: none, clip: idle}\n"
	"  - {name: wave, clip: wave}\n"
	"  transitions:\n"
	"  - {from: none, to: wave, duration: 0.05, conditions: [{parameter: wave}]}\n"
	"  - {from: wave, to: none, duration: 0.05, exit_time: 1}\n";

static const gchar body_text[] =
	"version: 1\n"
	"shape:\n"
	"  type: union\n"
	"  smooth: 0.03\n"
	"  color: [0.2, 0.4, 0.8]\n"
	"  children:\n"
	"  - {type: capsule, from: [0, 0.9, 0], to: [0, 1.4, 0], radius: 0.12}\n"
	"  - {type: capsule, from: [0, 1.4, 0], to: [0, 1.55, 0], radius: 0.05}\n"
	"  - {type: ellipsoid, radii: [0.09, 0.12, 0.08], location: [0, 1.62, 0], color: [0.8, 0.6, 0.5]}\n"
	"  - type: mirror\n"
	"    axis: z\n"
	"    children:\n"
	"    - {type: capsule, from: [0, 1.4, 0.18], to: [0, 0.8, 0.2], radius: 0.04}\n"
	"    - {type: capsule, from: [0, 0.88, 0.09], to: [0, 0.05, 0.09], radius: 0.06}\n";

static const gchar person_text[] =
	"version: 1\n"
	"name: Doll\n"
	"rig: doll.rig.yaml\n"
	"motion: doll.ranim\n"
	"parts:\n"
	"- {name: body, mesh: body.mesh.yaml, texture: cloth.texture.yaml, texture_size: 128}\n"
	"- {name: eyes, mesh: ball.shape.yaml, at: [0.07, 1.62, -0.03], scale: [0.012, 0.012, 0.012], mirror: true,\n"
	"   bones: eye.*, color: [0.5, 0.5, 0.5], levels: [0.5, 0, 0]}\n"
	"- {name: hair, groom: hair.rgroom, on: body, tint_skin: true}\n";

static const gchar hair_text[] =
	"type: groom\n"
	"name: hair\n"
	"layers:\n"
	"- name: hair\n"
	"  kind: hair\n"
	"  density: 40000\n"
	"  length: 0.05\n"
	"  segments: 3\n"
	"  within:\n"
	"  - {kind: sphere, start: -0.02 1.72 0, radius: 0.08}\n";

/* All the files of the doll in a new folder. */
static gchar *
write_doll (void)
{
	const struct { const gchar *name, *text; } files[] = {
		{ "doll.rig.yaml", rig_text }, { "doll.motion.yaml", motion_text }, { "doll.ranim", graph_text },
		{ "body.shape.yaml", body_text }, { "body.mesh.yaml", "shape: body.shape.yaml\ncell-size: 0.02\n" },
		{ "ball.shape.yaml", "version: 1\nshape: {type: sphere, radius: 1}\n" },
		{ "hair.rgroom", hair_text }, { "doll.person.yaml", person_text },
		{ "cloth.texture.yaml",
		  "version: 1\nname: cloth\nheight_scale: 0.001\nnodes:\n"
		  "- {id: tone, type: vertex_color}\n"
		  "- {id: bump, type: noise_simplex, inputs: {scale: 200}}\n"
		  "- {id: out, type: pbr_output, inputs: {albedo: tone.rgb, roughness: 0.7, height: bump.out}}\n" }
	};
	g_autoptr(GError)  error = NULL;
	gchar             *dir = g_dir_make_tmp ("person-XXXXXX", &error);
	guint              i;

	g_assert_no_error (error);
	for (i = 0; i < G_N_ELEMENTS (files); i++)
	{
		g_autofree gchar *path = g_build_filename (dir, files[i].name, NULL);

		g_file_set_contents (path, files[i].text, -1, &error);
		g_assert_no_error (error);
	}
	return dir;
}

static void
remove_doll (gchar *dir)
{
	g_autoptr(GDir) d = g_dir_open (dir, 0, NULL);
	const gchar    *name;

	while ((name = g_dir_read_name (d)) != NULL)
	{
		g_autofree gchar *path = g_build_filename (dir, name, NULL);

		g_unlink (path);
	}
	g_rmdir (dir);
	g_free (dir);
}

static LrgRig *
new_rig (void)
{
	g_autoptr(GError) error = NULL;
	LrgRig           *rig = lrg_rig_new_from_data (rig_text, -1, &error);

	g_assert_no_error (error);
	return rig;
}

/* ==========================================================================
 * Bones
 * ========================================================================== */

static void
test_rig (void)
{
	g_autoptr(LrgRig)      rig = new_rig ();
	g_autoptr(LrgSkeleton) skeleton = lrg_rig_create_skeleton (rig);
	const LrgBonePose     *pose;
	LrgBone               *bone;
	guint                  i;
	static const struct { const gchar *text, *message; } wrong[] = {
		{ "bones: []\n", "empty" },
		{ "name: x\n", "/bones" },
		{ "bones: [{name: a, at: [0, 0]}]\n", "/bones[0]/at" },
		{ "bones: [{name: a, at: [0, 0, 0], parent: b}]\n", "no bone \"b\"" },
		{ "bones: [{name: a, at: [0, 0, 0]}, {name: a, at: [0, 0, 0]}]\n", "already" },
		{ "bones: [{name: a, at: [0, 0, 0], colour: red}]\n", "unknown key" },
		{ "bones: [{name: a, at: [0, 0, 0], areas: [{at: [0, 0, 0]}]}]\n", "radii" },
		{ "bones: [{name: a, at: [0, 0, 0]}]\nlimbs: [{name: l, bones: [a, a]}]\n", "/limbs[0]/bones" },
		{ "bones: [{name: a, at: [0, 2, 0]}, {name: b, parent: a, at: [0, 1, 0]}, {name: c, at: [0, 0, 0]}]\n"
		  "limbs: [{name: l, bones: [a, b, c]}]\n", "\"c\" does not hang on \"b\"" },
		{ "bones: [{name: a, at: [0, 2, 0]}, {name: b, parent: a, at: [0, 1, 0]}, {name: c, parent: b, at: [0, 0, 0]}]\n"
		  "limbs: [{name: l, bones: [b, a, c]}]\n", "\"a\" does not hang on \"b\"" },
		/* the right side has a hand of its own that hangs on nothing */
		{ "mirror: true\nbones: [{name: c.R, at: [0, 0, 1]}, {name: a.L, at: [0, 2, 0]}, {name: b.L, parent: a.L, at: [0, 1, 0]},\n"
		  " {name: c.L, parent: b.L, at: [0, 0, 0]}]\nlimbs: [{name: l.L, bones: [a.L, b.L, c.L]}]\n",
		  "\"c.R\" does not hang on \"b.R\"" },
		{ "bones: [{name: a, at: [0, 2, 0]}, {name: b, parent: a, at: [0, 1, 0]}, {name: c, parent: b, at: [0, 0, 0]}]\n"
		  "limbs: [{name: l, bones: [a, b, c], heel: [0, 0, 0]}]\n", "both a heel and a ball" }
	};

	g_assert_cmpstr (lrg_rig_get_name (rig), ==, "doll");
	/* the left ones twice */
	g_assert_cmpuint (lrg_rig_get_n_bones (rig), ==, 24);
	g_assert_cmpint (lrg_rig_find_bone (rig, "hand.R"), >, 0);
	g_assert_cmpint (lrg_rig_find_bone (rig, "tail"), ==, -1);
	g_assert_cmpuint (lrg_skeleton_get_bone_count (skeleton), ==, 24);
	for (i = 0; i < 24; i++)
		g_assert_cmpstr (lrg_bone_get_name (lrg_skeleton_get_bone (skeleton, (gint) i)), ==, lrg_rig_get_bone_name (rig, i));
	bone = lrg_skeleton_get_bone_by_name (skeleton, "hand.R");
	pose = lrg_bone_get_world_pose (bone);
	g_assert_cmpfloat_with_epsilon (pose->position_y, 0.86f, 1e-5f);
	g_assert_cmpfloat_with_epsilon (pose->position_z, 0.2f, 1e-5f);
	g_assert_cmpstr (lrg_bone_get_name (lrg_skeleton_get_bone (skeleton, lrg_bone_get_parent_index (bone))), ==, "lower_arm.R");

	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_rig_new_from_data (wrong[i].text, -1, &error));
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
		g_assert_nonnull (strstr (error->message, wrong[i].message));
	}
}

static guint
heaviest (const LrgMeshData *mesh,
          guint              vertex,
          gfloat            *out_weight)
{
	const guint16 *joints = lrg_mesh_data_get_joints (mesh, NULL);
	const gfloat  *weights = lrg_mesh_data_get_weights (mesh, NULL);
	guint          k, best = 0;

	for (k = 1; k < 4; k++)
		if (weights[vertex * 4 + k] > weights[vertex * 4 + best])
			best = k;
	*out_weight = weights[vertex * 4 + best];
	return joints[vertex * 4 + best];
}

/* The right side is as the left one, however many bones there are: whether a bone
 * says where it ends was read from memory that had just been given back. */
static void
test_rig_many_mirrored (void)
{
	g_autoptr(GString)     text = g_string_new ("name: many\nmirror: true\nbones:\n  - {name: root, at: [0, 0, 0]}\n");
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgRig)      rig = NULL;
	g_autoptr(LrgMeshData) mesh = lrg_mesh_data_new ();
	const guint            n = 60;
	guint                  i, k;

#ifdef __GLIBC__
	(void) mallopt (M_PERTURB, 0x5a);
#endif
	for (i = 0; i < n; i++)
	{
		const gdouble x = 1.0 + i;

		g_string_append_printf (text, "  - {name: b%u.L, parent: root, at: [%g, 1, 0.5], radius: 0.05}\n", i, x);
		for (k = 0; k < 6; k++)
		{
			const gfloat t = 1.0f + 0.05f * (gfloat) (k / 2u);

			lrg_mesh_data_add_vertex (mesh, (gfloat) x * t, t, k % 2u == 0 ? 0.5f * t : -0.5f * t);
		}
		/* one on each side */
		lrg_mesh_data_add_triangle (mesh, i * 6u, i * 6u + 2u, i * 6u + 4u);
		lrg_mesh_data_add_triangle (mesh, i * 6u + 1u, i * 6u + 3u, i * 6u + 5u);
	}
	rig = lrg_rig_new_from_data (text->str, -1, &error);
#ifdef __GLIBC__
	(void) mallopt (M_PERTURB, 0);
#endif
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_rig_get_n_bones (rig), ==, 1 + 2 * n);
	g_assert_true (lrg_rig_bind (rig, mesh, NULL, &error));
	g_assert_no_error (error);
	for (i = 0; i < n; i++)
	{
		gfloat           left, right;
		const gchar     *a = lrg_rig_get_bone_name (rig, heaviest (mesh, i * 6u, &left));
		const gchar     *b = lrg_rig_get_bone_name (rig, heaviest (mesh, i * 6u + 1u, &right));
		g_autofree gchar *other = g_strdup (a);

		if (g_str_has_suffix (other, ".L"))
			other[strlen (other) - 1] = 'R';
		g_assert_cmpstr (b, ==, other);
		g_assert_cmpfloat_with_epsilon (left, right, 1e-4f);
	}
}

static void
test_bind (void)
{
	g_autoptr(LrgRig)      rig = new_rig ();
	g_autoptr(LrgSdfShape) shape = lrg_sdf_shape_new_from_data (body_text, -1, NULL);
	g_autoptr(LrgMeshData) mesh = lrg_sdf_shape_to_mesh (shape, 96, NULL);
	g_autoptr(GError)      error = NULL;
	const gfloat          *p, *w;
	const guint16         *j;
	guint                  i, k, lids = 0, bends = 0;

	g_assert_true (lrg_rig_bind (rig, mesh, NULL, &error));
	g_assert_no_error (error);
	p = lrg_mesh_data_get_positions (mesh, NULL);
	w = lrg_mesh_data_get_weights (mesh, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
	{
		gfloat       sum = w[i * 4] + w[i * 4 + 1] + w[i * 4 + 2] + w[i * 4 + 3], most;
		const gchar *name = lrg_rig_get_bone_name (rig, heaviest (mesh, i, &most));

		g_assert_cmpfloat_with_epsilon (sum, 1.0f, 1e-4f);
		/* the middle of a shin follows the shin of its side alone */
		if (fabsf (p[i * 3 + 1] - 0.28f) < 0.05f)
		{
			g_assert_cmpstr (name, ==, p[i * 3 + 2] < 0.0f ? "lower_leg.L" : "lower_leg.R");
			g_assert_cmpfloat (most, >, 0.95f);
		}
		/* a knee is shared */
		if (fabsf (p[i * 3 + 1] - 0.48f) < 0.01f && most < 0.9f)
			bends++;
		if (g_str_equal (name, "lid_up.L"))
		{
			g_assert_cmpfloat (p[i * 3 + 1], >, 1.625f);
			g_assert_cmpfloat (p[i * 3 + 2], <, 0.0f);
			lids++;
		}
	}
	g_assert_cmpuint (lids, >, 0);
	g_assert_cmpuint (bends, >, 0);

	/* only some bones */
	g_assert_true (lrg_rig_bind (rig, mesh, "upper_leg.* hips", &error));
	j = lrg_mesh_data_get_joints (mesh, NULL);
	w = lrg_mesh_data_get_weights (mesh, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh) * 4; i++)
		if (w[i] > 0.0f)
		{
			const gchar *name = lrg_rig_get_bone_name (rig, j[i]);

			g_assert_true (g_str_equal (name, "hips") || g_str_has_prefix (name, "upper_leg."));
		}
	/* two halves that meet at z = 0 and at its mirror -0 do not come apart */
	{
		static const gfloat halves[18] = { 0.1f, 1.0f, 0.0f, 0.1f, 1.2f, 0.0f, 0.1f, 1.1f, 0.1f,
		                                   0.1f, 1.0f, -0.0f, 0.1f, 1.1f, -0.1f, 0.1f, 1.2f, -0.0f };
		static const guint32 corners[6] = { 0, 1, 2, 3, 4, 5 };
		g_autoptr(LrgMeshData) seam = lrg_mesh_data_new ();

		lrg_mesh_data_add_vertices (seam, halves, 18);
		lrg_mesh_data_add_indices (seam, corners, 6);
		g_assert_true (lrg_rig_bind (rig, seam, NULL, NULL));
		w = lrg_mesh_data_get_weights (seam, NULL);
		j = lrg_mesh_data_get_joints (seam, NULL);
		g_assert_cmpmem (w, 4 * sizeof *w, w + 12, 4 * sizeof *w);
		g_assert_cmpmem (j, 4 * sizeof *j, j + 12, 4 * sizeof *j);
	}
	g_assert_false (lrg_rig_bind (rig, mesh, "tail", &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
	(void) k;
}

/* ==========================================================================
 * Clips
 * ========================================================================== */

static LrgAnimationClip *
find_clip (GPtrArray   *clips,
           const gchar *name)
{
	guint i;

	for (i = 0; i < clips->len; i++)
		if (g_str_equal (lrg_animation_clip_get_name (g_ptr_array_index (clips, i)), name))
			return g_ptr_array_index (clips, i);
	g_assert_not_reached ();
}

/* Where a bone is @time into a clip. */
static void
bone_at (LrgAnimationClip *clip,
         LrgSkeleton      *skeleton,
         gfloat            time,
         const gchar      *name,
         LrgBonePose      *out)
{
	const guint             n = lrg_skeleton_get_bone_count (skeleton);
	g_autofree LrgBonePose *poses = g_new0 (LrgBonePose, n);

	lrg_anim_pose_sample_clip (clip, skeleton, time, poses, n);
	lrg_anim_pose_apply (skeleton, poses, n);
	*out = *lrg_bone_get_world_pose (lrg_skeleton_get_bone_by_name (skeleton, name));
}

static void
test_motion (void)
{
	g_autoptr(LrgRig)      rig = new_rig ();
	g_autoptr(LrgSkeleton) skeleton = lrg_rig_create_skeleton (rig);
	g_autoptr(GError)      error = NULL;
	g_autoptr(GPtrArray)   clips = lrg_motion_read_clips (motion_text, -1, rig, &error);
	LrgAnimationClip      *walk, *reach;
	LrgBonePose            a, b;
	gfloat                 t;
	guint                  i;
	static const struct { const gchar *text, *message; } wrong[] = {
		{ "clips: [{name: a, bones: {tail: {}}}]\n", "no such bone" },
		{ "clips: [{name: a, limbs: {hand.L: {turn: [0, 0, 0]}}}]\n", "either" },
		{ "clips: [{name: a, bones: {hips: {turn: [[0, 0, 0, 0], [0, 1, 1, 1]]}}}]\n", "order" },
		{ "clips: [{name: a, bones: {hips: {turn: [[0, 0, 0, 0, quickly]]}}}]\n", "quickly" },
		{ "clips: [{length: 1}]\n", "name" },
		/* a few words that would fill the memory, in one clip or in several */
		{ "rate: 240\nclips: [{name: a, length: 3600}]\n", "864001 samples" },
		{ "rate: 240\nclips: [{name: a, length: 400}, {name: b, length: 400}]\n", "/clips[1]" }
	};

	g_assert_no_error (error);
	g_assert_cmpuint (clips->len, ==, 4);
	walk = find_clip (clips, "walk");
	g_assert_cmpfloat_with_epsilon (lrg_animation_clip_get_duration (walk), 1.0f, 1e-5f);
	g_assert_cmpint (lrg_animation_clip_get_loop_mode (walk), ==, LRG_ANIMATION_LOOP_REPEAT);
	g_assert_cmpuint (lrg_animation_clip_get_event_count (walk), ==, 2);

	/* the planted foot goes back evenly and stays on the ground: a body
	 * that moves on at that speed leaves it where it is */
	for (t = 0.0f; t < 0.44f; t += 0.02f)
	{
		bone_at (walk, skeleton, t, "foot.L", &a);
		g_assert_cmpfloat_with_epsilon (a.position_x, 0.2f - t / 0.6f * 0.5f, 0.002f);
		g_assert_cmpfloat_with_epsilon (a.position_y, 0.08f, 0.002f);
		/* the other one half a clip later, on its side */
		bone_at (walk, skeleton, fmodf (t + 0.5f, 1.0f), "foot.R", &b);
		g_assert_cmpfloat_with_epsilon (a.position_x, b.position_x, 0.003f);
		g_assert_cmpfloat_with_epsilon (a.position_z, -b.position_z, 0.003f);
	}
	/* rolling over the ball lifts the ankle, not the ball */
	bone_at (walk, skeleton, 0.6f, "foot.L", &a);
	g_assert_cmpfloat (a.position_y, >, 0.11f);
	g_assert_cmpfloat (a.rotation_z, <, -0.2f);

	reach = find_clip (clips, "reach");
	bone_at (reach, skeleton, 0.5f, "hand.L", &a);
	g_assert_cmpfloat_with_epsilon (a.position_x, 0.3f, 0.002f);
	g_assert_cmpfloat_with_epsilon (a.position_y, 1.3f, 0.002f);
	g_assert_cmpfloat_with_epsilon (a.position_z, -0.1f, 0.002f);
	g_assert_cmpfloat_with_epsilon (a.rotation_z, sinf ((gfloat) G_PI / 4.0f), 0.002f);
	/* the elbow points back, where the pole is */
	bone_at (reach, skeleton, 0.0f, "lower_arm.L", &a);
	g_assert_cmpfloat (a.position_x, <, 0.1f);

	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError) bad = NULL;

		g_assert_null (lrg_motion_read_clips (wrong[i].text, -1, rig, &bad));
		g_assert_error (bad, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
		g_assert_nonnull (strstr (bad->message, wrong[i].message));
	}
}

/* What the right side does when the file only has the left. */
static void
test_mirrored_motion (void)
{
	static const gchar text[] =
		"clips:\n"
		"- name: carried\n"
		"  mirror: 0\n"
		"  bones: {upper_leg.L: {turn: [0, 0, 40]}, upper_leg.R: {turn: [0, 0, 0]}}\n"
		"  limbs: {hand.L: {with: upper_leg.L, at: [0.2, 1.0, -0.2]}}\n"
		"- name: held\n"
		"  loop: true\n"
		"  mirror: 0.5\n"
		"  bones: {upper_leg.L: {turn: [[0, 0, 0, 0, hold], [0.5, 0, 0, 40], [1, 0, 0, 0]]}}\n"
		"- name: once\n"
		"  mirror: 0\n"
		"  bones: {upper_leg.L: {turn: [[0, 0, 0, 0], [1, 0, 0, 40]]}}\n";
	g_autoptr(LrgRig)      rig = new_rig ();
	g_autoptr(LrgSkeleton) skeleton = lrg_rig_create_skeleton (rig);
	g_autoptr(GError)      error = NULL;
	g_autoptr(GPtrArray)   clips = lrg_motion_read_clips (text, -1, rig, &error);
	LrgBonePose            a, b;
	guint                  i;

	g_assert_no_error (error);
	/* the left hand goes with the left leg, the right one with the right leg, which stands */
	bone_at (find_clip (clips, "carried"), skeleton, 0.5f, "hand.R", &b);
	g_assert_cmpfloat_with_epsilon (b.position_x, 0.2f, 0.002f);
	g_assert_cmpfloat_with_epsilon (b.position_y, 1.0f, 0.002f);
	g_assert_cmpfloat_with_epsilon (b.position_z, 0.2f, 0.002f);
	/* what is held at the seam is held on the other side */
	for (i = 0; i < 20; i++)
	{
		const gfloat t = ((gfloat) i + 0.5f) / 20.0f;

		bone_at (find_clip (clips, "held"), skeleton, t, "upper_leg.L", &a);
		bone_at (find_clip (clips, "held"), skeleton, fmodf (t + 0.5f, 1.0f), "upper_leg.R", &b);
		g_assert_cmpfloat_with_epsilon (a.rotation_z, b.rotation_z, 0.01f);
	}
	/* a clip that does not go round ends on both sides */
	for (i = 0; i <= 4; i++)
	{
		bone_at (find_clip (clips, "once"), skeleton, 0.25f * (gfloat) i, "upper_leg.L", &a);
		bone_at (find_clip (clips, "once"), skeleton, 0.25f * (gfloat) i, "upper_leg.R", &b);
		g_assert_cmpfloat_with_epsilon (a.rotation_z, b.rotation_z, 1e-4f);
	}
}

/* The person the photoreal example ships: many more bones than the doll, so
 * that arrays grow at every point while it is read. */
static void
test_shipped (void)
{
	static const gchar *const folders[] = { "", "../", "../../", "../../../" };
	g_autofree gchar      *rig_path = NULL;
	g_autofree gchar      *motion_path = NULL;
	g_autoptr(LrgRig)      rig = NULL;
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(GPtrArray)   clips = NULL;
	g_autoptr(GError)      error = NULL;
	guint                  i, k, n;

	for (i = 0; i < G_N_ELEMENTS (folders) && rig_path == NULL; i++)
	{
		g_autofree gchar *path = g_strconcat (folders[i], "examples/data/photoreal-game/people/person.rig.yaml", NULL);

		if (g_file_test (path, G_FILE_TEST_IS_REGULAR))
		{
			rig_path = (gchar *) g_steal_pointer (&path);
			motion_path = g_strconcat (folders[i], "examples/data/photoreal-game/people/person.motion.yaml", NULL);
		}
	}
	g_assert_nonnull (rig_path);
	rig = lrg_rig_new_from_file (rig_path, &error);
	g_assert_no_error (error);
	n = lrg_rig_get_n_bones (rig);
	g_assert_cmpuint (n, >, 64);
	skeleton = lrg_rig_create_skeleton (rig);
	/* every left bone has its right one, as long and on the other side */
	for (i = 0; i < n; i++)
	{
		const gchar      *name = lrg_rig_get_bone_name (rig, i);
		g_autofree gchar *other = NULL;
		LrgBone          *a, *b;

		if (!g_str_has_suffix (name, ".L"))
			continue;
		other = g_strdup_printf ("%.*s.R", (gint) strlen (name) - 2, name);
		a = lrg_skeleton_get_bone_by_name (skeleton, name);
		b = lrg_skeleton_get_bone_by_name (skeleton, other);
		g_assert_nonnull (b);
		g_assert_cmpfloat_with_epsilon (lrg_bone_get_length (a), lrg_bone_get_length (b), 1e-5f);
		g_assert_cmpfloat_with_epsilon (lrg_bone_get_world_pose (a)->position_z, -lrg_bone_get_world_pose (b)->position_z, 1e-5f);
	}
	clips = lrg_motion_load_clips (motion_path, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (clips->len, >, 5);
	for (i = 0; i < clips->len; i++)
	{
		LrgAnimationClip *clip = (LrgAnimationClip *) g_ptr_array_index (clips, i);

		for (k = 0; k <= 4; k++)
		{
			LrgBonePose pose;

			bone_at (clip, skeleton, lrg_animation_clip_get_duration (clip) * (gfloat) k / 4.0f, "hand.R", &pose);
			g_assert_true (isfinite (pose.position_x + pose.position_y + pose.position_z));
			g_assert_cmpfloat (fabsf (pose.position_x) + fabsf (pose.position_z), <, 3.0f);
		}
	}
}

/* ==========================================================================
 * The document
 * ========================================================================== */

static void
test_person (void)
{
	gchar                *dir = write_doll ();
	g_autofree gchar     *path = g_build_filename (dir, "doll.person.yaml", NULL);
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgPerson)  person = lrg_person_new_from_file (path, &error);
	const LrgMeshData    *body, *hair;
	const gfloat         *p;
	guint                 i, l;

	g_assert_no_error (error);
	g_assert_cmpstr (lrg_person_get_name (person), ==, "Doll");
	g_assert_null (lrg_person_get_part_mesh (person, 0, 0));
	g_assert_true (lrg_person_build (person, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_person_get_n_parts (person), ==, 3);
	for (l = 1; l < LRG_PERSON_LEVELS; l++)
		g_assert_cmpuint (lrg_person_get_n_triangles (person, l), <, lrg_person_get_n_triangles (person, l - 1));
	body = lrg_person_get_part_mesh (person, 0, 0);
	g_assert_true (lrg_mesh_data_has_attribute (body, LRG_MESH_ATTRIBUTE_JOINTS));
	g_assert_true (lrg_mesh_data_has_attribute (body, LRG_MESH_ATTRIBUTE_UV));
	/* fewer cards, not torn ones: 4 rows of 3 vertices for 3 segments */
	for (l = 0; l < LRG_PERSON_LEVELS; l++)
	{
		const LrgMeshData *cards = lrg_person_get_part_mesh (person, 2, l);

		g_assert_nonnull (cards);
		g_assert_cmpuint (lrg_mesh_data_get_n_triangles (cards) % 12, ==, 0);
		g_assert_cmpuint (lrg_mesh_data_get_n_vertices (cards), ==, lrg_mesh_data_get_n_triangles (cards));
	}
	/* eyes only close by */
	g_assert_nonnull (lrg_person_get_part_mesh (person, 1, 0));
	g_assert_null (lrg_person_get_part_mesh (person, 1, 1));
	/* hair only in its area, and with the bones of the head */
	hair = lrg_person_get_part_mesh (person, 2, 0);
	g_assert_nonnull (hair);
	p = lrg_mesh_data_get_positions (hair, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (hair); i++)
	{
		gfloat most;

		g_assert_cmpfloat (p[i * 3 + 1], >, 1.55f);
		g_assert_cmpstr (lrg_rig_get_bone_name (lrg_person_get_rig (person), heaviest (hair, i, &most)), ==, "head");
	}

	{
		g_autoptr(GError) bad = NULL;

		g_assert_null (lrg_person_new_from_data ("rig: doll.rig.yaml\nparts: [{name: a, groom: x, on: b}]\n", -1, dir, &bad));
		g_assert_error (bad, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	}
	{
		g_autoptr(GError)    bad = NULL;
		g_autoptr(LrgPerson) lost = lrg_person_new_from_data ("rig: doll.rig.yaml\nparts: [{name: a, mesh: no.mesh.yaml}]\n",
		                                                      -1, dir, &bad);

		g_assert_no_error (bad);
		g_assert_false (lrg_person_build (lost, &bad));
		g_assert_nonnull (bad);
		/* and it stays so */
		g_clear_error (&bad);
		g_assert_false (lrg_person_build (lost, &bad));
		g_assert_nonnull (bad);
	}
	remove_doll (dir);
}

/* ==========================================================================
 * In a world
 * ========================================================================== */

typedef struct
{
	gchar              *dir;
	LrgWorld3D         *world;
	LrgEntity3D        *entity;
	LrgPersonComponent *person;
} Stage;

static LrgEntity3D *
add_entity (LrgWorld3D  *world,
            const gchar *name,
            gfloat       x,
            gfloat       y,
            gfloat       z)
{
	g_autoptr(LrgEntity3D) entity = lrg_entity3d_new ();

	lrg_entity3d_set_name (entity, name);
	lrg_entity3d_set_position_xyz (entity, x, y, z);
	lrg_world3d_add_entity (world, entity);
	return entity;     /* the world has it */
}

static void
stage_begin (Stage *s)
{
	g_autofree gchar *path = NULL;

	s->dir = write_doll ();
	path = g_build_filename (s->dir, "doll.person.yaml", NULL);
	s->world = lrg_world3d_new ();
	s->entity = add_entity (s->world, "Doll", 0.0f, 0.0f, 0.0f);
	s->person = lrg_person_component_new (path);
	lrg_entity3d_add_component (s->entity, LRG_COMPONENT (s->person));
}

static void
stage_end (Stage *s)
{
	g_object_unref (s->person);
	g_object_unref (s->world);
	remove_doll (s->dir);
}

static void
run (Stage  *s,
     gfloat  seconds,
     gfloat  speed)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0f + 0.5f); i++)
	{
		gfloat p[3];

		lrg_entity3d_get_position (s->entity, p);
		p[0] += speed / 60.0f;
		lrg_entity3d_set_position (s->entity, p);
		lrg_world3d_step (s->world, 1.0f / 60.0f);
	}
}

static const gchar *
state_of (Stage *s)
{
	LrgAnimGraph *graph = lrg_person_component_get_graph (s->person);

	return lrg_animation_state_machine_get_current_state_name (lrg_anim_graph_get_machine (graph));
}

static void
test_walk (void)
{
	Stage                     s;
	LrgSkinnedModelComponent *model;
	gfloat                    a[3], b[3];
	guint                     n = 0, i;

	stage_begin (&s);
	run (&s, 0.5f, 0.0f);
	g_assert_nonnull (lrg_person_component_get_person (s.person));
	g_assert_cmpstr (state_of (&s), ==, "stand");
	model = LRG_SKINNED_MODEL_COMPONENT (lrg_entity3d_get_component (s.entity, LRG_TYPE_SKINNED_MODEL_COMPONENT));
	g_assert_nonnull (model);
	g_assert_nonnull (lrg_skinned_model_component_get_palette (model, &n));
	g_assert_cmpuint (n, ==, 24);

	/* the graph sees the speed of the entity, whoever moves it */
	run (&s, 1.0f, 5.0f / 6.0f);
	g_assert_cmpstr (state_of (&s), ==, "go");
	g_assert_cmpfloat_with_epsilon (lrg_anim_graph_get_float (lrg_person_component_get_graph (s.person), "speed"), 5.0f / 6.0f,
	                                0.02f);
	/* and one of the feet always stands in the world: an ankle moves a
	 * little when its heel lifts, the body 14 mm a step */
	for (i = 0; i < 20; i++)
	{
		gfloat c[3], d[3];

		g_assert_true (lrg_person_component_get_bone_position (s.person, "foot.L", a));
		g_assert_true (lrg_person_component_get_bone_position (s.person, "foot.R", b));
		run (&s, 1.0f / 60.0f, 5.0f / 6.0f);
		lrg_person_component_get_bone_position (s.person, "foot.L", c);
		lrg_person_component_get_bone_position (s.person, "foot.R", d);
		g_assert_cmpfloat (MIN (fabsf (c[0] - a[0]), fabsf (d[0] - b[0])), <, 0.006f);
	}
	run (&s, 0.8f, 0.0f);
	g_assert_cmpstr (state_of (&s), ==, "stand");

	/* a gesture lifts the arm and lets it go again */
	lrg_person_component_get_bone_position (s.person, "hand.R", a);
	g_assert_true (lrg_person_component_perform (s.person, "wave"));
	g_assert_false (lrg_person_component_perform (s.person, "fly"));
	run (&s, 0.45f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "hand.R", b);
	g_assert_cmpfloat (b[1] - a[1], >, 0.2f);
	run (&s, 1.5f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "hand.R", b);
	g_assert_cmpfloat_with_epsilon (a[1], b[1], 0.02f);
	g_assert_false (lrg_person_component_get_bone_position (s.person, "tail", b));
	stage_end (&s);
}

/* Arms that swim: over the head at some time of a crawl, and as before when
 * the share is 0 again; no number at all does no harm. */
static void
test_swim (void)
{
	Stage  s;
	gfloat before[3], p[3], q[3], foot[3];
	gfloat highest = -10.0f;
	guint  i;

	stage_begin (&s);
	run (&s, 0.5f, 0.0f);
	g_assert_true (lrg_person_component_get_bone_position (s.person, "hand.R", before));
	for (i = 0; i < 60; i++)
	{
		lrg_person_component_set_swim (s.person, LRG_PERSON_SWIM_CRAWL, (gfloat) i / 60.0f, 1.0f);
		run (&s, 1.0f / 60.0f, 0.0f);
		lrg_person_component_get_bone_position (s.person, "hand.R", p);
		lrg_person_component_get_bone_position (s.person, "head", q);
		highest = MAX (highest, p[1] - q[1]);
	}
	g_assert_cmpfloat (highest, >, 0.1f);
	lrg_person_component_set_swim (s.person, LRG_PERSON_SWIM_DIVE, NAN, NAN);
	run (&s, 0.1f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "hand.R", p);
	g_assert_true (isfinite (p[0]) && isfinite (p[1]) && isfinite (p[2]));
	/* out of the water: hands on an edge that is as high as the hips, a foot
	 * upon it when it is as high as the shins */
	lrg_person_component_get_bone_position (s.person, "head", q);
	lrg_person_component_set_swim (s.person, LRG_PERSON_SWIM_CLIMB, 0.60f, 1.0f);
	run (&s, 1.5f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "hand.R", p);
	lrg_person_component_get_bone_position (s.person, "foot.L", foot);
	g_assert_cmpfloat_with_epsilon ((p[1] - foot[1]) / (q[1] - foot[1]), 0.60f / 0.9f, 0.08f);
	lrg_person_component_set_swim (s.person, LRG_PERSON_SWIM_CLIMB, 0.25f, 1.0f);
	run (&s, 0.5f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "foot.L", p);
	g_assert_cmpfloat (p[1], >, foot[1] + 0.25f);
	lrg_person_component_set_swim (s.person, LRG_PERSON_SWIM_TREAD, 0.0f, 0.0f);
	run (&s, 1.0f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "hand.R", p);
	g_assert_cmpfloat_with_epsilon (p[1], before[1], 0.03f);
	stage_end (&s);
}

static void
test_seat (void)
{
	Stage                   s;
	LrgEntity3D            *car;
	g_autoptr(LrgEntity3D)  seat = lrg_entity3d_new ();
	g_autoptr(LrgEntity3D)  wheel = lrg_entity3d_new ();
	const gfloat            tilt[3] = { 0.0f, 0.0f, 1.0f };
	gfloat                  at[3], hub[3], left[3], right[3], before[3], q[4], r[4];

	stage_begin (&s);
	car = add_entity (s.world, "Car", 3.0f, 0.0f, 1.0f);
	lrg_entity3d_set_name (seat, "Seat");
	lrg_entity3d_set_position_xyz (seat, 0.0f, 0.5f, 0.0f);
	lrg_entity3d_set_name (wheel, "Wheel");
	lrg_entity3d_set_position_xyz (wheel, 0.38f, 0.75f, 0.0f);
	lrg_entity3d_set_rotation_euler (wheel, tilt);
	lrg_entity3d_add_child (car, seat);
	lrg_entity3d_add_child (car, wheel);
	run (&s, 0.2f, 0.0f);
	g_object_set (s.person, "seat", "Car/Seat", "wheel", "Car/Wheel", "seat-time", 0.5, "wheel-radius", 0.15, NULL);
	run (&s, 0.1f, 0.0f);
	/* not in one jump */
	lrg_person_component_get_bone_position (s.person, "hips", at);
	g_assert_cmpfloat (at[0], <, 2.5f);
	g_assert_false (lrg_person_component_is_seated (s.person));
	run (&s, 0.6f, 0.0f);
	g_assert_true (lrg_person_component_is_seated (s.person));
	lrg_person_component_get_bone_position (s.person, "hips", at);
	g_assert_cmpfloat_with_epsilon (at[0], 3.0f, 0.005f);
	g_assert_cmpfloat_with_epsilon (at[1], 0.5f, 0.005f);
	g_assert_cmpfloat_with_epsilon (at[2], 1.0f, 0.005f);

	/* a hand on each side of the wheel, which turns with it */
	lrg_entity3d_get_world_position (wheel, hub);
	lrg_person_component_get_bone_position (s.person, "hand.L", left);
	lrg_person_component_get_bone_position (s.person, "hand.R", right);
	g_assert_cmpfloat (left[2], <, hub[2] - 0.1f);
	g_assert_cmpfloat (right[2], >, hub[2] + 0.1f);
	g_assert_cmpfloat_with_epsilon (left[1], right[1], 0.01f);
	lrg_entity3d_get_rotation (wheel, q);
	g_object_set (s.person, "steering", 40.0, NULL);
	run (&s, 0.1f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "hand.L", before);
	g_assert_cmpfloat (before[1], >, left[1] + 0.03f);     /* to the right: the left hand goes up */
	lrg_entity3d_get_rotation (wheel, r);
	g_assert_cmpfloat (fabsf (q[0] * r[0] + q[1] * r[1] + q[2] * r[2] + q[3] * r[3]), <, 0.96f);
	g_object_set (s.person, "steering", 0.0, NULL);
	run (&s, 0.05f, 0.0f);
	lrg_entity3d_get_rotation (wheel, r);
	g_assert_cmpfloat (fabsf (q[0] * r[0] + q[1] * r[1] + q[2] * r[2] + q[3] * r[3]), >, 0.99999f);

	/* the body goes where the car goes */
	lrg_entity3d_set_position_xyz (car, 5.0f, 0.0f, 1.0f);
	run (&s, 0.05f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "hips", at);
	g_assert_cmpfloat_with_epsilon (at[0], 5.0f, 0.005f);

	/* and out again to where the entity is by then */
	lrg_entity3d_set_position_xyz (s.entity, 5.0f, 0.0f, 0.0f);
	g_object_set (s.person, "seat", NULL, NULL);
	run (&s, 0.02f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "hips", at);
	g_assert_cmpfloat_with_epsilon (at[2], 1.0f, 0.05f);
	run (&s, 1.0f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "hips", at);
	g_assert_cmpfloat_with_epsilon (at[2], 0.0f, 0.005f);
	g_assert_cmpfloat_with_epsilon (at[1], 0.9f, 0.005f);
	stage_end (&s);
}

static LrgEntity3D *
add_part (LrgEntity3D *car,
          const gchar *name,
          gfloat       x,
          gfloat       y,
          gfloat       z,
          gfloat       tilt)
{
	g_autoptr(LrgEntity3D) part = lrg_entity3d_new ();
	const gfloat           turn[3] = { 0.0f, 0.0f, tilt };

	lrg_entity3d_set_name (part, name);
	lrg_entity3d_set_position_xyz (part, x, y, z);
	lrg_entity3d_set_rotation_euler (part, turn);
	lrg_entity3d_add_child (car, part);
	return part;       /* the car has it */
}

static gfloat
apart (LrgPersonComponent *person,
       const gchar        *bone,
       LrgEntity3D        *thing)
{
	gfloat a[3], b[3];

	lrg_person_component_get_bone_position (person, bone, a);
	lrg_entity3d_get_world_position (thing, b);
	return sqrtf ((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

/* Somebody drives a car: hands turn with its wheel, feet go to the pedal that is
 * pressed, and the right hand to the lever while it shifts. */
static void
test_drives (void)
{
	static const gchar file[] =
		"version: 1\nmass: 1200\ncenter: [0, 0.5, 0]\ngearbox: {kind: manual}\n"
		"axles:\n  - {along: 1.3, driven: true}\n  - {along: -1.3}\n";
	Stage                          s;
	g_autoptr(GError)              error = NULL;
	g_autoptr(LrgMotorVehicleDef)  def = lrg_motor_vehicle_def_new_from_data (file, -1, NULL, &error);
	g_autoptr(LrgVehicleController) pad = lrg_vehicle_controller_new ();
	LrgEntity3D                   *ground, *car, *throttle, *brake, *clutch, *lever, *wheel;
	LrgComponent                  *part;
	LrgMotorVehicleComponent      *motor;
	gfloat                         at[3], left[3], angle, near_throttle, near_brake, closest = 9.0f, pedal[3];
	guint                          i;

	g_assert_no_error (error);
	stage_begin (&s);
	lrg_world3d_ensure_physics (s.world);
	ground = add_entity (s.world, "Ground", 0.0f, -0.5f, 0.0f);
	part = g_object_new (LRG_TYPE_RIGID_BODY_COMPONENT, "body-kind", LRG_DYNAMICS_BODY_STATIC, NULL);
	lrg_entity3d_add_component (ground, part);
	g_object_unref (part);
	part = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "half-extent-x", 400.0f, "half-extent-z", 400.0f, NULL);
	lrg_entity3d_add_component (ground, part);
	g_object_unref (part);
	car = add_entity (s.world, "Car", 3.0f, 0.0f, 1.0f);
	part = g_object_new (LRG_TYPE_RIGID_BODY_COMPONENT, "body-kind", LRG_DYNAMICS_BODY_DYNAMIC, NULL);
	lrg_entity3d_add_component (car, part);
	g_object_unref (part);
	part = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "half-extent-x", 1.9f, "half-extent-y", 0.3f, "half-extent-z", 0.8f, "offset-y", 0.8f, NULL);
	lrg_entity3d_add_component (car, part);
	g_object_unref (part);
	motor = lrg_motor_vehicle_component_new ();
	lrg_entity3d_add_component (car, LRG_COMPONENT (motor));
	add_part (car, "driver", -0.3f, 0.55f, -0.36f, 0.0f);
	wheel = add_part (car, "steering-wheel", 0.08f, 0.9f, -0.36f, 1.1f);
	throttle = add_part (car, "pedal-throttle", 0.4f, 0.25f, -0.22f, -0.5f);
	brake = add_part (car, "pedal-brake", 0.4f, 0.27f, -0.36f, -0.5f);
	clutch = add_part (car, "pedal-clutch", 0.4f, 0.27f, -0.5f, -0.5f);
	lever = add_part (car, "gear-lever", 0.05f, 0.65f, -0.05f, 0.0f);
	lrg_motor_vehicle_component_set_def (motor, def);
	g_object_set (s.person, "drives", "Car", "seat-time", 0.1, NULL);
	lrg_vehicle_controller_set_entity (pad, car);
	run (&s, 1.0f, 0.0f);

	/* it sits in the car without a word about a seat */
	g_assert_true (lrg_person_component_is_seated (s.person));
	lrg_person_component_get_bone_position (s.person, "hips", at);
	g_assert_cmpfloat_with_epsilon (at[0], 2.7f, 0.05f);
	g_assert_cmpfloat_with_epsilon (at[2], 0.64f, 0.05f);
	g_test_message ("wrists %.3f and %.3f m from the wheel's middle, the right one %.3f from the lever", (gdouble) apart (s.person, "hand.L", wheel),
	                (gdouble) apart (s.person, "hand.R", wheel), (gdouble) apart (s.person, "hand.R", lever));
	g_assert_cmpfloat (apart (s.person, "hand.L", wheel), <, 0.35f);
	g_assert_cmpfloat (apart (s.person, "hand.R", wheel), <, 0.35f);

	/* the brake: its foot is there, the pedal went away from the driver */
	lrg_entity3d_get_position (brake, pedal);
	g_object_set (motor, "brake", 1.0f, NULL);
	run (&s, 1.0f, 0.0f);
	lrg_entity3d_get_position (brake, at);
	g_assert_cmpfloat (at[0] - pedal[0], >, 0.03f);
	near_brake = apart (s.person, "foot.R", brake);
	near_throttle = apart (s.person, "foot.R", throttle);
	g_test_message ("ankle on the brake: %.3f m from it, %.3f from the throttle", (gdouble) near_brake, (gdouble) near_throttle);
	g_assert_cmpfloat (near_brake, <, 0.18f);
	g_assert_cmpfloat (near_brake, <, near_throttle);

	/* the throttle, and to the right; the hands go round with the wheel */
	lrg_person_component_get_bone_position (s.person, "hand.L", left);
	g_object_set (motor, "brake", 0.0f, "throttle", 0.5f, "steer", 0.15f, NULL);
	for (i = 0; i < 240; i++)
	{
		run (&s, 1.0f / 60.0f, 0.0f);
		closest = MIN (closest, apart (s.person, "hand.R", lever));
	}
	near_brake = apart (s.person, "foot.R", brake);
	near_throttle = apart (s.person, "foot.R", throttle);
	g_assert_cmpfloat (near_throttle, <, near_brake);
	g_object_get (motor, "wheel-angle", &angle, NULL);
	g_test_message ("wheel turned %.0f degrees; hand at the lever within %.3f m while it shifted", (gdouble) angle, (gdouble) closest);
	g_assert_cmpfloat (angle, >, 10.0f);
	g_assert_cmpfloat (closest, <, 0.16f);

	/* the clutch pedal */
	g_assert_cmpfloat (apart (s.person, "foot.L", clutch), >, 0.0f);
	g_object_set (motor, "clutch", 1.0f, "throttle", 0.0f, "steer", 0.0f, NULL);
	run (&s, 1.0f, 0.0f);
	g_assert_cmpfloat (apart (s.person, "foot.L", clutch), <, 0.18f);

	/* the car goes away under somebody */
	lrg_world3d_remove_entity (s.world, car);
	g_object_unref (motor);
	run (&s, 0.5f, 0.0f);
	g_assert_false (lrg_person_component_is_seated (s.person));
	stage_end (&s);
}

/* What the car gives to a picture: belts, their rings and buckles, airbags. */
static guint
count_items (LrgMotorVehicleComponent *motor)
{
	g_autoptr(LrgRenderList) list = lrg_render_list_new ();

	LRG_COMPONENT_GET_CLASS (motor)->collect_render (LRG_COMPONENT (motor), list);
	return lrg_render_list_get_n_items (list, LRG_RENDER_CATEGORY_OPAQUE);
}

/* The car crashes: whoever sits in it is thrown forward as the dummy of its system is, lets go
 * of the wheel, and all of that is there again after a load. */
static void
test_crash (void)
{
	static const gchar file[] =
		"version: 1\nmass: 1200\ncenter: [0, 0.5, 0]\ngearbox: {kind: manual}\n"
		"axles:\n  - {along: 1.3, driven: true}\n  - {along: -1.3}\n";
	static const gdouble           felt[3] = { -200.0, 9.81, 0.0 };
	Stage                          s;
	g_autoptr(GError)              error = NULL;
	g_autoptr(LrgMotorVehicleDef)  def = lrg_motor_vehicle_def_new_from_data (file, -1, NULL, &error);
	g_autoptr(LrgStateBuffer)      state = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)      from = NULL;
	g_autoptr(GBytes)              saved = NULL;
	LrgEntity3D                   *ground, *car, *wheel;
	LrgComponent                  *part;
	LrgMotorVehicleComponent      *motor;
	LrgOccupant                   *driver;
	LrgOccupantReading             rest, now;
	gfloat                         sat[3], thrown[3], again[3];

	g_assert_no_error (error);
	stage_begin (&s);
	lrg_world3d_ensure_physics (s.world);
	ground = add_entity (s.world, "Ground", 0.0f, -0.5f, 0.0f);
	part = g_object_new (LRG_TYPE_RIGID_BODY_COMPONENT, "body-kind", LRG_DYNAMICS_BODY_STATIC, NULL);
	lrg_entity3d_add_component (ground, part);
	g_object_unref (part);
	part = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "half-extent-x", 400.0f, "half-extent-z", 400.0f, NULL);
	lrg_entity3d_add_component (ground, part);
	g_object_unref (part);
	car = add_entity (s.world, "Car", 0.0f, 0.0f, 0.0f);
	part = g_object_new (LRG_TYPE_RIGID_BODY_COMPONENT, "body-kind", LRG_DYNAMICS_BODY_DYNAMIC, NULL);
	lrg_entity3d_add_component (car, part);
	g_object_unref (part);
	part = g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "half-extent-x", 1.9f, "half-extent-y", 0.3f, "half-extent-z", 0.8f, "offset-y", 0.8f, NULL);
	lrg_entity3d_add_component (car, part);
	g_object_unref (part);
	motor = lrg_motor_vehicle_component_new ();
	lrg_entity3d_add_component (car, LRG_COMPONENT (motor));
	add_part (car, "driver", -0.3f, 0.55f, -0.36f, 0.0f);
	wheel = add_part (car, "steering-wheel", 0.18f, 0.9f, -0.36f, 1.1f);
	lrg_motor_vehicle_component_set_def (motor, def);
	g_object_set (s.person, "drives", "Car", "seat-time", 0.1, NULL);
	g_assert_cmpuint (count_items (motor), ==, 0);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car)), LRG_VEHICLE_SYSTEM_OCCUPANTS, LRG_SUBSTANCE_SWITCH_ON);
	run (&s, 2.0f, 0.0f);
	driver = lrg_motor_vehicle_component_get_occupant (motor, LRG_OCCUPANT_SEAT_DRIVER);
	g_assert_nonnull (driver);
	lrg_occupant_read (driver, &rest);
	g_assert_cmpfloat (fabs (rest.pelvis[0] + 0.3), <, 0.1);
	lrg_person_component_get_bone_position (s.person, "head", sat);
	g_assert_cmpuint (count_items (motor), ==, gpu_ready ? 2 : 0);

	lrg_occupant_step (driver, felt, 0.075);
	/* two steps: the first is drawn between before and after */
	run (&s, 2.0f / 60.0f, 0.0f);
	lrg_occupant_read (driver, &now);
	g_assert_true (now.moves);
	g_assert_true (now.bag_fired);
	g_assert_false (now.holds[0]);
	lrg_person_component_get_bone_position (s.person, "head", thrown);
	g_test_message ("the head went %.3f m ahead, the dummy's %.3f; %.3f and %.3f m down", (gdouble) (thrown[0] - sat[0]), now.head[0] - rest.head[0],
	                (gdouble) (sat[1] - thrown[1]), rest.head[1] - now.head[1]);
	g_assert_cmpfloat (thrown[0] - sat[0], >, 0.15f);
	g_assert_cmpfloat (fabs ((gdouble) (thrown[0] - sat[0]) - (now.head[0] - rest.head[0])), <, 0.12);
	g_assert_cmpuint (count_items (motor), ==, gpu_ready ? 3 : 0);

	/* saved like this, put right, and loaded */
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (motor), state);
	saved = lrg_state_buffer_to_bytes (state);
	lrg_occupant_reset (driver);
	run (&s, 1.5f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "head", again);
	g_assert_cmpfloat (fabsf (again[0] - sat[0]), <, 0.03f);
	g_assert_cmpfloat (apart (s.person, "hand.L", wheel), <, 0.35f);
	g_assert_cmpuint (count_items (motor), ==, gpu_ready ? 2 : 0);
	from = lrg_state_buffer_new_from_bytes (saved);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (motor), from, &error));
	g_assert_no_error (error);
	run (&s, 1.0f / 60.0f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "head", again);
	g_assert_cmpfloat (fabsf (again[0] - thrown[0]), <, 0.08f);
	g_assert_cmpuint (count_items (motor), ==, gpu_ready ? 3 : 0);

	/* who gets out takes the belt off, and nobody is asked for any more */
	g_object_set (s.person, "drives", NULL, NULL);
	run (&s, 1.0f, 0.0f);
	g_assert_cmpuint (count_items (motor), ==, gpu_ready ? 3 : 0);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car)), LRG_VEHICLE_SYSTEM_OCCUPANTS, LRG_SUBSTANCE_SWITCH_OFF);
	run (&s, 0.1f, 0.0f);
	g_assert_cmpuint (count_items (motor), ==, 0);
	g_object_unref (motor);
	stage_end (&s);
}

/* A machine without a wheel: a hand on each lever, that goes along when the lever leans */
static void
test_levers (void)
{
	Stage        s;
	LrgEntity3D *machine, *levers[2];
	gfloat       before[3], after[3], lean;
	guint        i;

	stage_begin (&s);
	machine = add_entity (s.world, "Machine", 3.0f, 0.5f, 1.0f);
	add_part (machine, "driver", 0.0f, 0.55f, 0.0f, 0.0f);
	levers[0] = add_part (machine, "lever-left", 0.36f, 0.74f, -0.36f, 0.0f);
	levers[1] = add_part (machine, "lever-right", 0.36f, 0.74f, 0.36f, 0.0f);
	g_object_set (s.person, "drives", "Machine", "seat-time", 0.1, NULL);
	run (&s, 1.0f, 0.0f);
	g_assert_true (lrg_person_component_is_seated (s.person));
	for (i = 0; i < 2; i++)
	{
		const gfloat knob[3] = { 0.004f, 0.150f, 0.0f };
		gfloat       at[3], hand[3], far;

		lrg_entity3d_transform_point (levers[i], knob, at);
		lrg_person_component_get_bone_position (s.person, i == 0 ? "hand.L" : "hand.R", hand);
		far = sqrtf ((at[0] - hand[0]) * (at[0] - hand[0]) + (at[1] - hand[1]) * (at[1] - hand[1]) + (at[2] - hand[2]) * (at[2] - hand[2]));
		g_test_message ("wrist %.3f m from its knob, %.3f behind it, %.3f outside", (gdouble) far, (gdouble) (at[0] - hand[0]), (gdouble) ((hand[2] - at[2]) * (i == 0 ? -1.0f : 1.0f)));
		g_assert_cmpfloat (far, <, 0.11f);
		/* it is behind the knob, and its palm on the outer side */
		g_assert_cmpfloat (at[0] - hand[0], >, 0.04f);
		g_assert_cmpfloat ((hand[2] - at[2]) * (i == 0 ? -1.0f : 1.0f), >, 0.01f);
	}
	/* pushed ahead, the hand goes along by as much as the knob */
	lrg_person_component_get_bone_position (s.person, "hand.R", before);
	lean = 0.28f;
	lrg_entity3d_set_rotation (levers[1], (const gfloat[4]) { 0.0f, 0.0f, -sinf (0.5f * lean), cosf (0.5f * lean) });
	run (&s, 0.3f, 0.0f);
	lrg_person_component_get_bone_position (s.person, "hand.R", after);
	g_assert_cmpfloat_with_epsilon (after[0] - before[0], 0.15f * sinf (lean), 0.012f);
	stage_end (&s);
}

/* The turn of a bone against its parent, about z in degrees. */
static gfloat
nod_of (Stage       *s,
        const gchar *name,
        const gchar *parent)
{
	/* from the palette: bone and parent have no turn at rest */
	LrgSkinnedModelComponent *model =
		LRG_SKINNED_MODEL_COMPONENT (lrg_entity3d_get_component (s->entity, LRG_TYPE_SKINNED_MODEL_COMPONENT));
	LrgRig                   *rig = lrg_person_get_rig (lrg_person_component_get_person (s->person));
	const gfloat             *m = lrg_skinned_model_component_get_palette (model, NULL);
	const gfloat             *a = m + 16 * lrg_rig_find_bone (rig, name);
	const gfloat             *b = m + 16 * lrg_rig_find_bone (rig, parent);

	/* the x axis of the one seen in the other */
	return atan2f (a[0] * b[4] + a[1] * b[5] + a[2] * b[6], a[0] * b[0] + a[1] * b[1] + a[2] * b[2]) * 180.0f / (gfloat) G_PI;
}

static void
test_face (void)
{
	Stage                    s;
	LrgCutsceneDirector     *director;
	g_autoptr(LrgSequence)   sequence = lrg_sequence_new ();
	g_autoptr(LrgCutscene)   cutscene = NULL;
	LrgSequenceTrack        *events;
	gfloat                   widest = 0.0f, shut = 0.0f, open = 0.0f;
	guint                    i, blinks = 0;
	gboolean                 closed = FALSE;

	stage_begin (&s);
	run (&s, 0.1f, 0.0f);

	/* eyes blink now and then, and are open most of the time */
	for (i = 0; i < 60 * 20; i++)
	{
		const gfloat lid = nod_of (&s, "lid_up.L", "head");

		if (lid < -25.0f && !closed)
			blinks++;
		closed = lid < -25.0f;
		shut += closed ? 1.0f : 0.0f;
		run (&s, 1.0f / 60.0f, 0.0f);
	}
	g_assert_cmpuint (blinks, >=, 3);
	g_assert_cmpuint (blinks, <=, 15);
	g_assert_cmpfloat (shut, <, 60.0f * 20.0f * 0.1f);

	/* the mouth moves while somebody speaks, and only then */
	g_assert_false (lrg_person_component_is_speaking (s.person));
	lrg_person_component_speak (s.person, "Banana, mamma!", 1.0f);
	for (i = 0; i < 60; i++)
	{
		const gfloat jaw = -nod_of (&s, "jaw", "head");

		widest = MAX (widest, jaw);
		open += jaw > 1.0f ? 1.0f : 0.0f;
		run (&s, 1.0f / 60.0f, 0.0f);
	}
	g_assert_cmpfloat (widest, >, 3.0f);
	g_assert_cmpfloat (open, >, 20.0f);
	run (&s, 0.5f, 0.0f);
	g_assert_false (lrg_person_component_is_speaking (s.person));
	g_assert_cmpfloat_with_epsilon (nod_of (&s, "jaw", "head"), 0.0f, 0.2f);

	/* a subtitle is spoken by the entity with the name of the speaker */
	director = lrg_cutscene_director_new (s.world);
	lrg_sequence_set_length (sequence, 2.0f);
	events = lrg_sequence_track_new (LRG_SEQUENCE_TRACK_EVENT, NULL);
	lrg_sequence_add_track (sequence, events);
	g_object_unref (events);     /* the sequence has it */
	lrg_sequence_track_add_event (events, 0.0f, "cutscene.subtitle", "1.5|Doll|Good evening");
	lrg_sequence_track_add_event (events, 0.1f, "cutscene.perform", "Doll|wave");
	cutscene = lrg_cutscene_new (sequence);
	g_assert_cmpuint (lrg_cutscene_director_play (director, cutscene), >, 0);
	lrg_cutscene_director_update (director, 0.05f);
	g_assert_true (lrg_person_component_is_speaking (s.person));
	lrg_cutscene_director_update (director, 0.1f);
	run (&s, 0.2f, 0.0f);
	{
		LrgAnimGraph      *graph = lrg_person_component_get_graph (s.person);
		LrgAnimationLayer *layer = lrg_anim_graph_get_layer_by_name (graph, "arm");

		g_assert_cmpfloat (lrg_animation_layer_get_weight (layer), >, 0.3f);
	}
	g_object_unref (director);
	stage_end (&s);
}

static void
test_gaze (void)
{
	Stage        s;
	LrgEntity3D *ball;
	gfloat       eye[2], q[4];

	stage_begin (&s);
	ball = add_entity (s.world, "Ball", 2.0f, 1.64f, -2.0f);      /* half left */
	(void) ball;
	g_object_set (s.person, "look-at", "Ball", NULL);
	run (&s, 1.5f, 0.0f);
	{
		LrgSkinnedModelComponent *model =
			LRG_SKINNED_MODEL_COMPONENT (lrg_entity3d_get_component (s.entity, LRG_TYPE_SKINNED_MODEL_COMPONENT));
		LrgRig                   *rig = lrg_person_get_rig (lrg_person_component_get_person (s.person));
		const gfloat             *m = lrg_skinned_model_component_get_palette (model, NULL);
		const gfloat             *head = m + 16 * lrg_rig_find_bone (rig, "head");
		const gfloat             *one = m + 16 * lrg_rig_find_bone (rig, "eye.L");

		eye[0] = atan2f (-head[2], head[0]) * 180.0f / (gfloat) G_PI;
		eye[1] = atan2f (-one[2], one[0]) * 180.0f / (gfloat) G_PI;
	}
	/* the head most of the way, the eyes all of it */
	g_assert_cmpfloat (eye[0], >, 25.0f);
	g_assert_cmpfloat (eye[0], <, 44.0f);
	g_assert_cmpfloat_with_epsilon (eye[1], 45.0f, 5.0f);
	(void) q;
	stage_end (&s);
}

static void
test_swing (void)
{
	Stage  s;
	gfloat still, moving;

	stage_begin (&s);
	run (&s, 2.0f, 0.0f);
	still = nod_of (&s, "hem", "hips");
	run (&s, 0.25f, 3.0f);
	moving = nod_of (&s, "hem", "hips");
	/* it stays behind: its end goes back, which is a turn to -z ... */
	g_assert_cmpfloat (moving, <, still - 4.0f);
	run (&s, 3.0f, 0.0f);
	/* ... and hangs again */
	g_assert_cmpfloat_with_epsilon (nod_of (&s, "hem", "hips"), still, 2.0f);
	stage_end (&s);
}

/* In a car at a steady speed the ends hang as in a parked one, and do not
 * tremble with the frames, whatever their number. */
/* The wind is where it blows to in the world, whichever way the body looks,
 * and the same text as for a landscape. */
static void
test_wind (void)
{
	static const gchar * const       winds[] = { "9 0 0", "-9 0 0", "0 9 0" };
	g_autoptr(LrgLandscapeComponent) land = lrg_landscape_component_new (NULL);
	Stage                            s;
	gfloat                           still, nod[2][3];
	guint                            i, turned;

	stage_begin (&s);
	run (&s, 2.0f, 0.0f);
	still = nod_of (&s, "hem", "hips");
	for (turned = 0; turned < 2; turned++)
	{
		const gfloat around[3] = { 0.0f, turned ? 180.0f : 0.0f, 0.0f };

		lrg_entity3d_set_rotation_euler (s.entity, around);
		for (i = 0; i < G_N_ELEMENTS (winds); i++)
		{
			g_autofree gchar *a = NULL, *b = NULL;

			g_object_set (s.person, "wind", winds[i], NULL);
			g_object_set (land, "wind", winds[i], NULL);
			g_object_get (s.person, "wind", &a, NULL);
			g_object_get (land, "wind", &b, NULL);
			g_assert_cmpstr (a, ==, winds[i]);
			g_assert_cmpstr (b, ==, winds[i]);
			run (&s, 3.0f, 0.0f);
			nod[turned][i] = nod_of (&s, "hem", "hips");
		}
	}
	g_test_message ("still %.1f, wind %.1f %.1f %.1f, turned %.1f %.1f", still, nod[0][0], nod[0][1], nod[0][2], nod[1][0], nod[1][1]);
	/* forward is a turn to +z; seen from the body it is the other way when
	 * that has turned round */
	g_assert_cmpfloat (nod[0][0], >, still + 1.0f);
	g_assert_cmpfloat (nod[0][1], <, still - 1.0f);
	g_assert_cmpfloat (nod[1][0], <, still - 1.0f);
	g_assert_cmpfloat (nod[1][1], >, still + 1.0f);
	g_assert_cmpfloat_with_epsilon (nod[0][2], still, 0.5f);
	/* none, and what is no wind changes nothing */
	g_object_set (s.person, "wind", NULL, NULL);
	g_object_set (land, "wind", NULL, NULL);
	for (i = 0; i < 2; i++)
	{
		GObject          *object = i == 0 ? G_OBJECT (s.person) : G_OBJECT (land);
		g_autofree gchar *text = NULL;

		g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*wind is three numbers, \"x y z\", not \"1 2\"*");
		g_object_set (object, "wind", "1 2", NULL);
		g_test_assert_expected_messages ();
		g_object_get (object, "wind", &text, NULL);
		g_assert_cmpstr (text, ==, "0 0 0");
	}
	stage_end (&s);
}

static void
test_ride (void)
{
	static const gfloat rates[] = { 40.0f, 60.0f, 144.0f };
	guint               r, i;

	for (r = 0; r < G_N_ELEMENTS (rates); r++)
	{
		Stage        s;
		LrgEntity3D *car;
		gfloat       still, least = 1e9f, most = -1e9f, p[3];

		stage_begin (&s);
		car = add_entity (s.world, "Car", 0.0f, 0.5f, 0.0f);
		g_object_set (s.person, "seat", "Car", NULL);
		run (&s, 2.0f, 0.0f);
		still = nod_of (&s, "hem", "hips");
		for (i = 0; i < (guint) (3.0f * rates[r]); i++)
		{
			lrg_entity3d_get_position (car, p);
			p[0] += 12.0f / rates[r];
			lrg_entity3d_set_position (car, p);
			lrg_entity3d_set_position (s.entity, p);
			lrg_world3d_step (s.world, 1.0f / rates[r]);
			if (i > (guint) (2.5f * rates[r]))
			{
				const gfloat now = nod_of (&s, "hem", "hips");

				least = MIN (least, now);
				most = MAX (most, now);
			}
		}
		g_assert_cmpfloat (most - least, <, 0.3f);
		g_assert_cmpfloat_with_epsilon (most, still, 1.5f);
		stage_end (&s);
	}
}

/* Somebody who comes while the game runs does not stop it. */
static void
test_no_wait (void)
{
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	gchar                        *dir = write_doll ();
	g_autofree gchar             *path = g_build_filename (dir, "doll.person.yaml", NULL);
	g_autoptr(LrgPersonComponent) person = lrg_person_component_new (NULL);
	LrgEntity3D                  *entity = add_entity (world, "Doll", 0.0f, 0.0f, 0.0f);
	guint                         i, frames = 0;

	lrg_entity3d_add_component (entity, LRG_COMPONENT (person));
	g_object_set (person, "wait", FALSE, "person-path", path, NULL);
	for (i = 0; i < 20000 && lrg_person_component_get_person (person) == NULL; i++)
	{
		lrg_world3d_step (world, 1.0f / 60.0f);
		frames++;
		g_usleep (2000);
	}
	g_assert_nonnull (lrg_person_component_get_person (person));
	g_assert_cmpuint (frames, >, 3);
	remove_doll (dir);
}

/* What was made once is read back, and is the same. */
static void
test_cache (void)
{
	LrgAssetCache        *cache = lrg_asset_cache_get_default ();
	gchar                *dir = write_doll ();
	g_autofree gchar     *path = g_build_filename (dir, "doll.person.yaml", NULL);
	g_autofree gchar     *kept = g_build_filename (lrg_asset_cache_get_directory (cache), "person", NULL);
	g_autoptr(LrgPerson)  first = NULL, second = NULL, off = NULL;
	guint                 i, l;

	if (!lrg_asset_cache_get_enabled (cache))
	{
		g_test_skip ("the asset cache is off");
		remove_doll (dir);
		return;
	}
	first = lrg_person_new_from_file (path, NULL);
	g_assert_true (lrg_person_build (first, NULL));
	g_assert_true (g_file_test (kept, G_FILE_TEST_IS_DIR));
	second = lrg_person_new_from_file (path, NULL);
	g_assert_true (lrg_person_build (second, NULL));
	lrg_asset_cache_set_enabled (cache, FALSE);
	off = lrg_person_new_from_file (path, NULL);
	g_assert_true (lrg_person_build (off, NULL));
	lrg_asset_cache_set_enabled (cache, TRUE);
	g_assert_cmpuint (lrg_person_get_n_parts (second), ==, lrg_person_get_n_parts (first));
	for (i = 0; i < lrg_person_get_n_parts (first); i++)
		for (l = 0; l < LRG_PERSON_LEVELS; l++)
		{
			const LrgMeshData *a = lrg_person_get_part_mesh (first, i, l), *b = lrg_person_get_part_mesh (second, i, l);
			const LrgMeshData *c = lrg_person_get_part_mesh (off, i, l);

			g_assert_true ((a == NULL) == (b == NULL) && (a == NULL) == (c == NULL));
			if (a != NULL)
			{
				g_autoptr(GBytes) x = lrg_mesh_data_to_bytes (a), y = lrg_mesh_data_to_bytes (b), z = lrg_mesh_data_to_bytes (c);

				g_assert_true (g_bytes_equal (x, y));
				g_assert_true (g_bytes_equal (x, z));
			}
		}
	remove_doll (dir);
}

/* ==========================================================================
 * Files that change and people who go while the body is made
 * ========================================================================== */

#ifdef G_OS_UNIX       /* a pipe stands in for the file */
typedef struct
{
	gchar       *path;
	const gchar *first;    /* what the first who opens @path reads */
	const gchar *then;     /* what is there afterwards */
} Feed;

static gpointer
feed_thread (gpointer data)
{
	const Feed       *feed = (const Feed *) data;
	g_autofree gchar *other = g_strconcat (feed->path, ".other", NULL);
	const gint        fd = open (feed->path, O_WRONLY | O_CLOEXEC);

	/* the reader has it open and gets nothing before the other is there */
	g_assert_cmpint (fd, >=, 0);
	g_assert_true (g_file_set_contents (other, feed->then, -1, NULL));
	g_assert_cmpint (g_rename (other, feed->path), ==, 0);
	g_assert_cmpint (write (fd, feed->first, strlen (feed->first)), ==, (gssize) strlen (feed->first));
	close (fd);
	return NULL;
}

/* The bones of a body are those of the rig that was read, not of what its file
 * says a moment later. */
static void
test_rig_changes (void)
{
	LrgAssetCache        *cache = lrg_asset_cache_get_default ();
	gchar                *dir = write_doll ();
	g_autofree gchar     *path = g_build_filename (dir, "doll.person.yaml", NULL);
	g_autofree gchar     *rig = g_build_filename (dir, "doll.rig.yaml", NULL);
	/* new to the cache in every run */
	g_autofree gchar     *before = g_strdup_printf ("%s# %s as it was\n", rig_text, dir);
	g_autofree gchar     *after = g_strdup_printf ("%s# %s as it is now\n", rig_text, dir);
	g_autoptr(LrgPerson)  first = NULL, second = NULL, third = NULL;
	g_autoptr(GError)     error = NULL;
	const Feed            feed = { rig, before, after };
	GThread              *thread;
	guint                 misses;

	if (!lrg_asset_cache_get_enabled (cache))
	{
		g_test_skip ("the asset cache is off");
		remove_doll (dir);
		return;
	}
	g_unlink (rig);
	g_assert_cmpint (mkfifo (rig, 0600), ==, 0);
	thread = g_thread_new ("feed", feed_thread, (gpointer) &feed);
	first = lrg_person_new_from_file (path, &error);
	g_assert_no_error (error);
	g_thread_join (thread);
	g_assert_true (lrg_person_build (first, &error));
	g_assert_no_error (error);

	/* nothing was made with the other rig yet */
	misses = lrg_asset_cache_get_misses (cache);
	second = lrg_person_new_from_file (path, NULL);
	g_assert_true (lrg_person_build (second, NULL));
	g_assert_cmpuint (lrg_asset_cache_get_misses (cache), >, misses);
	/* but what was made with the first is there */
	g_assert_true (g_file_set_contents (rig, before, -1, NULL));
	misses = lrg_asset_cache_get_misses (cache);
	third = lrg_person_new_from_file (path, NULL);
	g_assert_true (lrg_person_build (third, NULL));
	g_assert_cmpuint (lrg_asset_cache_get_misses (cache), ==, misses);
	remove_doll (dir);
}

/* Who is dropped while a thread makes the body goes at once: the thread hangs
 * in a file that says nothing until long after that. */
static void
test_dropped (void)
{
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgPersonComponent) person = NULL;
	g_autofree gchar             *path = NULL;
	g_autofree gchar             *mesh = NULL;
	gchar                        *dir;
	gint                          fd;

	if (!g_test_subprocess ())
	{
		g_test_trap_subprocess (NULL, 30 * G_USEC_PER_SEC, G_TEST_SUBPROCESS_DEFAULT);
		g_test_trap_assert_passed ();
		return;
	}
	dir = write_doll ();
	path = g_build_filename (dir, "doll.person.yaml", NULL);
	mesh = g_build_filename (dir, "body.mesh.yaml", NULL);
	g_unlink (mesh);
	g_assert_cmpint (mkfifo (mesh, 0600), ==, 0);
	world = lrg_world3d_new ();
	person = lrg_person_component_new (NULL);
	lrg_entity3d_add_component (add_entity (world, "Doll", 0.0f, 0.0f, 0.0f), LRG_COMPONENT (person));
	g_object_set (person, "wait", FALSE, "person-path", path, NULL);
	lrg_world3d_step (world, 1.0f / 60.0f);
	/* returns once the thread reads it */
	fd = open (mesh, O_WRONLY | O_CLOEXEC);
	g_assert_cmpint (fd, >=, 0);
	g_assert_null (lrg_person_component_get_person (person));
	g_object_set (person, "person-path", NULL, NULL);
	g_clear_object (&world);
	g_clear_object (&person);
	g_assert_cmpint (write (fd, "nonsense", 8), ==, 8);
	close (fd);
	remove_doll (dir);
}
#endif

/* Without a person there is nobody. */
static void
test_left (void)
{
	Stage                     s;
	LrgSkinnedModelComponent *model;
	guint                     i;

	stage_begin (&s);
	run (&s, 0.1f, 0.0f);
	model = LRG_SKINNED_MODEL_COMPONENT (lrg_entity3d_get_component (s.entity, LRG_TYPE_SKINNED_MODEL_COMPONENT));
	g_assert_nonnull (lrg_skinned_model_component_get_skeleton (model));
	g_object_set (s.person, "person-path", NULL, NULL);
	run (&s, 0.1f, 0.0f);
	g_assert_null (lrg_person_component_get_person (s.person));
	g_assert_null (lrg_skinned_model_component_get_animator (model));
	g_assert_null (lrg_skinned_model_component_get_skeleton (model));
	for (i = 0; i < lrg_skinned_model_component_get_n_submesh_materials (model); i++)
		g_assert_null (lrg_skinned_model_component_get_submesh_material (model, i));
	stage_end (&s);
}

/* The skin under hair is painted, not made coarser. */
static void
test_tinted_levels (void)
{
	gchar            *dir = write_doll ();
	g_autofree gchar *path = g_build_filename (dir, "doll.person.yaml", NULL);
	guint             n[2][LRG_PERSON_LEVELS] = { { 0 } };
	guint             tinted, level;

	for (tinted = 0; tinted < 2; tinted++)
	{
		g_autofree gchar     *text = g_strdup_printf ("version: 1\nname: Doll\nrig: doll.rig.yaml\nmotion: doll.ranim\nparts:\n"
		                                              "- {name: body, mesh: body.mesh.yaml, levels: [0.5, 0.3, 0.1]}\n"
		                                              "- {name: hair, groom: hair.rgroom, on: body, tint_skin: %s}\n",
		                                              tinted ? "true" : "false");
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgPerson)  person = NULL;

		g_assert_true (g_file_set_contents (path, text, -1, NULL));
		person = lrg_person_new_from_file (path, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_person_build (person, &error));
		g_assert_no_error (error);
		for (level = 0; level < LRG_PERSON_LEVELS; level++)
			n[tinted][level] = lrg_mesh_data_get_n_triangles (lrg_person_get_part_mesh (person, 0, level));
	}
	for (level = 0; level < LRG_PERSON_LEVELS; level++)
	{
		g_test_message ("level %u: %u triangles, tinted %u", level, n[0][level], n[1][level]);
		g_assert_cmpuint (n[1][level], >, n[0][level] * 9 / 10);
		g_assert_cmpuint (n[1][level], <, n[0][level] * 11 / 10 + 8);
	}
	remove_doll (dir);
}

static gboolean
look_at_material (LrgEditorJob  *job,
                  GCancellable  *cancellable,
                  gpointer       user_data,
                  GError       **error)
{
	LrgMaterial *material = lrg_person_get_part_material (LRG_PERSON (user_data), 0);

	g_assert_nonnull (material);
	g_assert_null (lrg_material_get_texture (material, LRG_MATERIAL_SLOT_ALBEDO));
	return TRUE;
}

/* A job of the editor has no graphics card, and leaves the pictures to who
 * has one. */
static void
test_material_in_job (void)
{
	gchar                *dir;
	g_autofree gchar     *path = NULL;
	g_autoptr(LrgPerson)  person = NULL;
	g_autoptr(LrgEditor)  editor = NULL;
	g_autoptr(GError)     error = NULL;
	LrgEditorJob         *job;

	if (!gpu_ready)
	{
		g_test_skip ("no graphics context");
		return;
	}
	dir = write_doll ();
	path = g_build_filename (dir, "doll.person.yaml", NULL);
	person = lrg_person_new_from_file (path, NULL);
	g_assert_true (lrg_person_build (person, &error));
	g_assert_no_error (error);
	editor = lrg_editor_new ();
	job = lrg_editor_job_start (editor, "test.look", "Look", look_at_material, person, NULL, &error);
	g_assert_no_error (error);
	g_object_ref (job);
	while (lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_RUNNING)
		g_main_context_iteration (NULL, TRUE);
	g_assert_cmpint (lrg_editor_job_get_state (job), ==, LRG_EDITOR_JOB_DONE);
	g_object_unref (job);
	g_assert_nonnull (lrg_material_get_texture (lrg_person_get_part_material (person, 0), LRG_MATERIAL_SLOT_ALBEDO));
	remove_doll (dir);
}

/* ==========================================================================
 * Drawing
 * ========================================================================== */

#define SIZE (240)

static guchar *
picture (LrgWorld3DRenderer *renderer,
         LrgWorld3D         *world,
         LrgCamera3D        *camera,
         GrlRenderTexture   *target)
{
	guchar *pixels, *copy;

	g_assert_true (lrg_world3d_renderer_render (renderer, world, camera, target, SIZE, SIZE));
	grl_render_texture_begin (target);
	pixels = rlReadScreenPixels (SIZE, SIZE);
	grl_render_texture_end (target);
	copy = g_memdup2 (pixels, SIZE * SIZE * 4);
	MemFree (pixels);
	return copy;
}

static void
test_drawing (void)
{
	Stage                         s;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	g_autoptr(GrlRenderTexture)   target = NULL;
	g_autofree guchar            *card = NULL, *processor = NULL, *empty = NULL;
	LrgSkinnedModelComponent     *model;
	guint                         i, different = 0, person = 0, bent = 0;

	if (!gpu_ready)
	{
		g_test_skip ("no graphics context");
		return;
	}
	renderer = lrg_world3d_renderer_new ();
	target = grl_render_texture_new (SIZE, SIZE);
	camera = lrg_camera3d_new ();
	stage_begin (&s);
	lrg_camera3d_set_position_xyz (camera, 2.6f, 1.2f, 1.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.9f, 0.0f);
	lrg_camera3d_set_fovy (camera, 45.0f);
	lrg_entity3d_set_visible (s.entity, FALSE);
	empty = picture (renderer, s.world, camera, target);
	lrg_entity3d_set_visible (s.entity, TRUE);
	run (&s, 0.3f, 0.0f);
	lrg_person_component_perform (s.person, "wave");
	run (&s, 0.4f, 0.0f);
	model = LRG_SKINNED_MODEL_COMPONENT (lrg_entity3d_get_component (s.entity, LRG_TYPE_SKINNED_MODEL_COMPONENT));
	card = picture (renderer, s.world, camera, target);
	g_object_set (model, "gpu-skinning", FALSE, NULL);
	processor = picture (renderer, s.world, camera, target);
	for (i = 0; i < SIZE * SIZE; i++)
	{
		const gint d = abs (card[i * 4] - processor[i * 4]) + abs (card[i * 4 + 1] - processor[i * 4 + 1]) +
		               abs (card[i * 4 + 2] - processor[i * 4 + 2]);

		different += d > 24 ? 1 : 0;
		person += memcmp (card + i * 4, empty + i * 4, 3) != 0 ? 1 : 0;
	}
	g_assert_cmpuint (person, >, 1500);
	g_assert_cmpuint (different, <, 12);

	/* far away with fewer triangles, near the same place */
	g_object_set (s.person, "middle-distance", 0.0, "far-distance", 1.0, NULL);
	{
		g_autofree guchar *far = picture (renderer, s.world, camera, target);

		for (i = 0; i < SIZE * SIZE; i++)
			bent += (memcmp (far + i * 4, empty + i * 4, 3) != 0) != (memcmp (card + i * 4, empty + i * 4, 3) != 0) ? 1 : 0;
	}
	g_assert_cmpuint (bent, <, person / 5);
	/* the box is where the body is, not where the entity stands */
	{
		LrgBoundingBox3D box;
		gfloat           hips[3];
		g_autofree guchar *seated = NULL;

		g_object_set (model, "gpu-skinning", TRUE, NULL);
		(void) add_entity (s.world, "Bench", 4.0f, 0.5f, -3.0f);
		g_object_set (s.person, "seat", "Bench", "seat-time", 0.1, NULL);
		run (&s, 0.5f, 0.0f);
		seated = picture (renderer, s.world, camera, target);
		lrg_person_component_get_bone_position (s.person, "hips", hips);
		g_assert_cmpfloat (hips[0], >, 3.9f);
		g_assert_true (lrg_component_get_bounds (LRG_COMPONENT (model), &box));
		g_assert_cmpfloat (box.min.x, <, hips[0] - 0.1f);
		g_assert_cmpfloat (box.max.x, >, hips[0] + 0.1f);
		g_assert_cmpfloat (box.min.z, <, hips[2] - 0.1f);
		g_assert_cmpfloat (box.max.z, >, hips[2] + 0.1f);
		g_assert_cmpfloat (box.max.y, >, hips[1] + 0.8f);
		/* and no larger than a body */
		g_assert_cmpfloat (box.max.x - box.min.x, <, 2.5f);

		/* whichever bones carry it there: the first one often stays behind */
		for (i = 0; i < 2; i++)
		{
			guint              n = 0, bone;
			const gfloat      *pose = lrg_skinned_model_component_get_palette (model, &n);
			g_autofree gfloat *moved = g_memdup2 (pose, (gsize) n * 16 * sizeof (gfloat));
			LrgBoundingBox3D   away;

			g_assert_cmpuint (n, >, 1);
			g_object_set (model, "gpu-skinning", i == 0, NULL);
			g_assert_true (lrg_component_get_bounds (LRG_COMPONENT (model), &box));
			for (bone = 1; bone < n; bone++)
				moved[16 * bone + 12] += 10.0f;
			lrg_skinned_model_component_set_palette (model, moved, n);
			g_assert_true (lrg_component_get_bounds (LRG_COMPONENT (model), &away));
			g_assert_cmpfloat (away.max.x, >, box.max.x + 9.0f);
			for (bone = 1; bone < n; bone++)
				moved[16 * bone + 12] -= 10.0f;
			lrg_skinned_model_component_set_palette (model, moved, n);
		}
	}
	/* a world that nobody steps shows its people too */
	{
		g_autoptr(LrgWorld3D)         still = lrg_world3d_new ();
		g_autofree gchar             *path = g_build_filename (s.dir, "doll.person.yaml", NULL);
		g_autoptr(LrgPersonComponent) doll = lrg_person_component_new (path);
		guint                         shown = 0;

		lrg_entity3d_add_component (add_entity (still, "Doll", 0.0f, 0.0f, 0.0f), LRG_COMPONENT (doll));
		for (i = 0; i < 3000 && lrg_person_component_get_person (doll) == NULL; i++)
		{
			g_free (picture (renderer, still, camera, target));
			g_usleep (1000);
		}
		{
			g_autofree guchar *now = NULL;

			g_free (picture (renderer, still, camera, target));
			now = picture (renderer, still, camera, target);
			for (i = 0; i < SIZE * SIZE; i++)
				shown += memcmp (now + i * 4, empty + i * 4, 3) != 0 ? 1 : 0;
		}
		g_assert_cmpuint (shown, >, 1500);
		/* and nobody any more once the property says so */
		{
			g_autofree guchar *left = NULL;

			g_object_set (doll, "person-path", NULL, NULL);
			left = picture (renderer, still, camera, target);
			g_assert_true (memcmp (left, empty, SIZE * SIZE * 4) == 0);
		}
	}
	lrg_world3d_renderer_release (renderer);
	stage_end (&s);
}

static void
test_hair_material (void)
{
	g_autoptr(LrgMaterial) material = lrg_material_new_from_data ("version: 1\nname: h\nhair: 0.8\n", -1, NULL, NULL, NULL);
	g_autoptr(LrgMaterial) again = NULL;
	g_autofree gchar      *text = NULL;

	g_assert_nonnull (material);
	g_assert_cmpfloat_with_epsilon (lrg_material_get_hair (material), 0.8f, 1e-6f);
	lrg_material_set_hair (material, 0.5f);
	text = lrg_material_save_to_data (material, NULL);
	again = lrg_material_new_from_data (text, -1, NULL, NULL, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_material_get_hair (again), 0.5f, 1e-6f);
}

/* A mirror shows the body in its pose and where it is: on a bench behind the
 * camera, and not at rest where its entity stands. */
/* the hair that swings below @entity, NULL when there is none */
static LrgGroomMotion *
find_swinging (LrgEntity3D *entity)
{
	g_autoptr(GPtrArray) children = lrg_entity3d_get_children (entity);
	guint                i;

	for (i = 0; i < children->len; i++)
	{
		LrgComponent *fur = lrg_entity3d_get_component (g_ptr_array_index (children, i), LRG_TYPE_GROOM_COMPONENT);

		if (fur != NULL && lrg_groom_component_get_motion (LRG_GROOM_COMPONENT (fur)) != NULL)
			return lrg_groom_component_get_motion (LRG_GROOM_COMPONENT (fur));
	}
	return NULL;
}

/* with the part "strands" on, long hair of a person is worked out; off, it is cards as before */
static void
test_strands (void)
{
	LrgSubstanceParts   *parts = lrg_substance_parts_get_default ();
	Stage                s;
	LrgGroomMotion      *hair;
	LrgGroomMotionReport r;
	gdouble              still;

	stage_begin (&s);
	run (&s, 0.5f, 0.0f);
	g_assert_nonnull (lrg_person_component_get_person (s.person));
	g_assert_null (find_swinging (s.entity));

	lrg_substance_parts_set (parts, "strands", LRG_SUBSTANCE_SWITCH_ON);
	run (&s, 0.5f, 0.0f);
	hair = find_swinging (s.entity);
	g_assert_nonnull (hair);
	lrg_groom_motion_get_report (hair, &r);
	g_assert_cmpuint (r.guides, >, 0);
	g_assert_cmpuint (r.strands, >=, r.guides);
	still = r.lag;
	/* the wind of the person reaches it */
	g_object_set (s.person, "wind", "0 0 12", NULL);
	run (&s, 0.7f, 0.0f);
	lrg_groom_motion_get_report (hair, &r);
	g_test_message ("%u guides for %u strands: tips %.2f mm away in still air, %.2f in 12 m/s", r.guides, r.strands, 1000.0 * still, 1000.0 * r.lag);
	g_assert_cmpfloat (r.lag, >, still + 0.0005);

	lrg_substance_parts_set (parts, "strands", LRG_SUBSTANCE_SWITCH_OFF);
	run (&s, 0.1f, 0.0f);
	g_assert_null (find_swinging (s.entity));
	lrg_substance_parts_set (parts, "strands", LRG_SUBSTANCE_SWITCH_UNSAID);
	stage_end (&s);
}

static void
test_mirror (void)
{
	Stage                         s;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgRenderQuality)   quality = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	g_autoptr(GrlRenderTexture)   target = NULL;
	g_autoptr(LrgMaterial)        chrome = NULL;
	g_autoptr(LrgMeshRendererComponent) mesh = NULL;
	g_autofree guchar            *with = NULL, *without = NULL;
	LrgEntity3D                  *wall;
	const gfloat                  size[3] = { 0.2f, 12.0f, 24.0f };
	guint                         i, x, y, there = 0, elsewhere = 0;

	if (!gpu_ready)
	{
		g_test_skip ("no graphics context");
		return;
	}
	renderer = lrg_world3d_renderer_new ();
	quality = lrg_render_quality_new_from_data ("{level: ultra, ray_resolution: 1, bloom: 0, auto_exposure: false}", -1, NULL);
	lrg_world3d_renderer_set_quality (renderer, quality);
	target = grl_render_texture_new (SIZE, SIZE);
	camera = lrg_camera3d_new ();
	stage_begin (&s);
	chrome = lrg_material_new ();
	lrg_material_set_metallic (chrome, 1.0f);
	lrg_material_set_roughness (chrome, 0.02f);
	mesh = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	lrg_mesh_renderer_component_set_material (mesh, G_OBJECT (chrome));
	wall = add_entity (s.world, "Wall", -3.0f, 1.0f, 0.0f);
	lrg_entity3d_set_scale (wall, size);
	lrg_entity3d_add_component (wall, LRG_COMPONENT (mesh));
	(void) add_entity (s.world, "Bench", 1.5f, 0.5f, -4.0f);
	g_object_set (s.person, "seat", "Bench", "seat-time", 0.1, NULL);
	run (&s, 0.5f, 0.0f);
	/* it looks at the wall, with the bench behind it on the right */
	lrg_camera3d_set_position_xyz (camera, 0.2f, 1.0f, -2.0f);
	lrg_camera3d_set_target_xyz (camera, -3.0f, 1.0f, -2.0f);
	lrg_camera3d_set_fovy (camera, 80.0f);
	for (i = 0; i < 6; i++)
	{
		g_clear_pointer (&with, g_free);
		with = picture (renderer, s.world, camera, target);
		g_usleep (30000);
	}
	lrg_entity3d_set_visible (s.entity, FALSE);
	for (i = 0; i < 6; i++)
	{
		g_clear_pointer (&without, g_free);
		without = picture (renderer, s.world, camera, target);
	}
	for (y = 0; y < SIZE; y++)
		for (x = 0; x < SIZE; x++)
		{
			const guint at = (y * SIZE + x) * 4;
			const gint  d = abs (with[at] - without[at]) + abs (with[at + 1] - without[at + 1]) + abs (with[at + 2] - without[at + 2]);

			if (d > 30)
				*(x > SIZE / 2 ? &there : &elsewhere) += 1;
		}
	g_test_message ("%u pixels where the bench is, %u on the other side", there, elsewhere);
	g_assert_cmpuint (there, >, 100);
	g_assert_cmpuint (elsewhere, <, 40);
	lrg_world3d_renderer_release (renderer);
	stage_end (&s);
}

/* What a program can ask about people and their files. */
static void
test_looking_in (void)
{
	gchar                 *dir = write_doll ();
	g_autofree gchar      *path = g_build_filename (dir, "doll.person.yaml", NULL);
	g_autofree gchar      *bones = g_build_filename (dir, "doll.rig.yaml", NULL);
	g_autofree gchar      *moves = g_build_filename (dir, "doll.motion.yaml", NULL);
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgPerson)   person = lrg_person_new_from_file (path, &error);
	g_autoptr(LrgRig)      rig = lrg_rig_new_from_file (bones, &error);
	g_autoptr(GPtrArray)   clips = lrg_motion_load_clips (moves, &error);
	g_autoptr(GEnumClass)  faces = (GEnumClass *) g_type_class_ref (lrg_person_expression_get_type ());
	g_autoptr(LrgGroomLayer) layer = NULL;
	g_autoptr(LrgGroomShape) area = NULL;

	g_assert_no_error (error);
	g_assert_cmpstr (lrg_rig_get_name (rig), ==, "doll");
	g_assert_cmpuint (lrg_rig_get_n_bones (rig), ==, lrg_rig_get_n_bones (lrg_person_get_rig (person)));
	g_assert_true (lrg_motion_is_motion_file (moves));
	g_assert_false (lrg_motion_is_motion_file (path));
	g_assert_nonnull (clips);
	g_assert_cmpuint (clips->len, >=, 2);
	g_assert_true (g_str_has_suffix (lrg_person_get_motion_path (person), "doll.ranim"));
	g_assert_nonnull (lrg_person_get_part_name (person, 0));
	g_assert_null (lrg_person_get_part_name (person, 99));
	g_assert_nonnull (g_enum_get_value_by_nick (faces, "smile"));
	g_assert_true (lrg_person_build (person, &error));
	g_assert_true (LRG_IS_MATERIAL (lrg_person_get_part_material (person, 0)));
	g_assert_null (lrg_person_get_part_material (person, 99));
	if (gpu_ready)
	{
		g_autoptr(GArray)   parts = NULL;
		g_autoptr(GrlModel) model = lrg_person_create_model (person, 0, &parts, &error);

		g_assert_no_error (error);
		g_assert_nonnull (model);
		g_assert_cmpuint (parts->len, ==, 3);
	}
	remove_doll (dir);

	layer = (LrgGroomLayer *) g_object_new (LRG_TYPE_GROOM_LAYER, NULL);
	area = (LrgGroomShape *) g_object_new (LRG_TYPE_GROOM_SHAPE, NULL);
	lrg_groom_layer_add_area (layer, area);
	g_assert_cmpuint (G_OBJECT (area)->ref_count, ==, 2);
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	if (g_getenv ("DISPLAY") != NULL || g_getenv ("WAYLAND_DISPLAY") != NULL)
	{
		SetTraceLogLevel (LOG_NONE);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		InitWindow (64, 64, "test-person");
		gpu_ready = IsWindowReady ();
	}

	g_test_add_func ("/person/rig", test_rig);
	g_test_add_func ("/person/rig-many-mirrored", test_rig_many_mirrored);
	g_test_add_func ("/person/bind", test_bind);
	g_test_add_func ("/person/motion", test_motion);
	g_test_add_func ("/person/mirrored-motion", test_mirrored_motion);
	g_test_add_func ("/person/shipped", test_shipped);
	g_test_add_func ("/person/document", test_person);
	g_test_add_func ("/person/walk", test_walk);
	g_test_add_func ("/person/swim", test_swim);
	g_test_add_func ("/person/seat", test_seat);
	g_test_add_func ("/person/drives", test_drives);
	g_test_add_func ("/person/crash", test_crash);
	g_test_add_func ("/person/levers", test_levers);
	g_test_add_func ("/person/face", test_face);
	g_test_add_func ("/person/gaze", test_gaze);
	g_test_add_func ("/person/swing", test_swing);
	g_test_add_func ("/person/wind", test_wind);
	g_test_add_func ("/person/ride", test_ride);
	g_test_add_func ("/person/no-wait", test_no_wait);
	g_test_add_func ("/person/hair-material", test_hair_material);
	g_test_add_func ("/person/strands", test_strands);
	g_test_add_func ("/person/cache", test_cache);
#ifdef G_OS_UNIX
	g_test_add_func ("/person/rig-changes", test_rig_changes);
	g_test_add_func ("/person/dropped", test_dropped);
#endif
	g_test_add_func ("/person/left", test_left);
	g_test_add_func ("/person/tinted-levels", test_tinted_levels);
	g_test_add_func ("/person/material-in-job", test_material_in_job);
	g_test_add_func ("/person/drawing", test_drawing);
	g_test_add_func ("/person/mirror", test_mirror);
	g_test_add_func ("/person/looking-in", test_looking_in);

	result = g_test_run ();
	if (gpu_ready)
		CloseWindow ();
	return result;
}
