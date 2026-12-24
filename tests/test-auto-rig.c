/* test-auto-rig.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tests for LrgAutoRig and lrg_mesh_data_new_posed().  Headless.
 *
 * Bodies of known build are meshed from distance fields, so the tests
 * know where the joints belong.  Weights are checked for being sound, for
 * staying on their own limb, and for not tearing: after a strong bend no
 * edge may be stretched far beyond its length and no two vertices of one
 * position may part.
 */

#include "test-mesh-shapes.h"

#define N(a) (G_N_ELEMENTS (a))

/* 1.8 tall, arms level. */
static const ShapeCone t_pose[] = {
	{ { 0.0f, 0.95f, 0.0f }, { 0.0f, 1.35f, 0.0f }, 0.14f, 0.15f },      /* trunk */
	{ { 0.0f, 1.4f, 0.0f }, { 0.0f, 1.56f, 0.0f }, 0.055f, 0.05f },      /* neck */
	{ { 0.0f, 1.65f, 0.01f }, { 0.0f, 1.69f, 0.01f }, 0.105f, 0.11f },   /* head */
	{ { 0.15f, 1.4f, 0.0f }, { 0.45f, 1.4f, -0.01f }, 0.06f, 0.045f },
	{ { 0.45f, 1.4f, -0.01f }, { 0.75f, 1.4f, 0.0f }, 0.045f, 0.035f },
	{ { 0.75f, 1.4f, 0.0f }, { 0.87f, 1.4f, 0.0f }, 0.04f, 0.03f },
	{ { -0.15f, 1.4f, 0.0f }, { -0.45f, 1.4f, -0.01f }, 0.06f, 0.045f },
	{ { -0.45f, 1.4f, -0.01f }, { -0.75f, 1.4f, 0.0f }, 0.045f, 0.035f },
	{ { -0.75f, 1.4f, 0.0f }, { -0.87f, 1.4f, 0.0f }, 0.04f, 0.03f },
	{ { 0.1f, 0.92f, 0.0f }, { 0.12f, 0.5f, 0.01f }, 0.085f, 0.06f },
	{ { 0.12f, 0.5f, 0.01f }, { 0.13f, 0.08f, 0.0f }, 0.06f, 0.04f },
	{ { 0.13f, 0.05f, 0.0f }, { 0.13f, 0.035f, 0.17f }, 0.045f, 0.03f },
	{ { -0.1f, 0.92f, 0.0f }, { -0.12f, 0.5f, 0.01f }, 0.085f, 0.06f },
	{ { -0.12f, 0.5f, 0.01f }, { -0.13f, 0.08f, 0.0f }, 0.06f, 0.04f },
	{ { -0.13f, 0.05f, 0.0f }, { -0.13f, 0.035f, 0.17f }, 0.045f, 0.03f }
};

/* the same with the arms hanging beside the body */
static const ShapeCone hanging[] = {
	{ { 0.0f, 0.95f, 0.0f }, { 0.0f, 1.35f, 0.0f }, 0.14f, 0.15f },
	{ { 0.0f, 1.4f, 0.0f }, { 0.0f, 1.56f, 0.0f }, 0.055f, 0.05f },
	{ { 0.0f, 1.65f, 0.01f }, { 0.0f, 1.69f, 0.01f }, 0.105f, 0.11f },
	{ { 0.17f, 1.4f, 0.0f }, { 0.27f, 1.1f, 0.0f }, 0.055f, 0.045f },
	{ { 0.27f, 1.1f, 0.0f }, { 0.3f, 0.8f, 0.03f }, 0.045f, 0.035f },
	{ { -0.17f, 1.4f, 0.0f }, { -0.27f, 1.1f, 0.0f }, 0.055f, 0.045f },
	{ { -0.27f, 1.1f, 0.0f }, { -0.3f, 0.8f, 0.03f }, 0.045f, 0.035f },
	{ { 0.1f, 0.92f, 0.0f }, { 0.13f, 0.08f, 0.0f }, 0.085f, 0.04f },
	{ { 0.13f, 0.05f, 0.0f }, { 0.13f, 0.035f, 0.17f }, 0.045f, 0.03f },
	{ { -0.1f, 0.92f, 0.0f }, { -0.13f, 0.08f, 0.0f }, 0.085f, 0.04f },
	{ { -0.13f, 0.05f, 0.0f }, { -0.13f, 0.035f, 0.17f }, 0.045f, 0.03f }
};

/* the same with the arms 45 degrees down */
static const ShapeCone a_pose[] = {
	{ { 0.0f, 0.95f, 0.0f }, { 0.0f, 1.35f, 0.0f }, 0.14f, 0.15f },
	{ { 0.0f, 1.4f, 0.0f }, { 0.0f, 1.56f, 0.0f }, 0.055f, 0.05f },
	{ { 0.0f, 1.65f, 0.01f }, { 0.0f, 1.69f, 0.01f }, 0.105f, 0.11f },
	{ { 0.16f, 1.4f, 0.0f }, { 0.37f, 1.19f, -0.01f }, 0.06f, 0.045f },
	{ { 0.37f, 1.19f, -0.01f }, { 0.58f, 0.98f, 0.0f }, 0.045f, 0.035f },
	{ { 0.58f, 0.98f, 0.0f }, { 0.66f, 0.9f, 0.0f }, 0.04f, 0.03f },
	{ { -0.16f, 1.4f, 0.0f }, { -0.37f, 1.19f, -0.01f }, 0.06f, 0.045f },
	{ { -0.37f, 1.19f, -0.01f }, { -0.58f, 0.98f, 0.0f }, 0.045f, 0.035f },
	{ { -0.58f, 0.98f, 0.0f }, { -0.66f, 0.9f, 0.0f }, 0.04f, 0.03f },
	{ { 0.1f, 0.92f, 0.0f }, { 0.12f, 0.5f, 0.01f }, 0.085f, 0.06f },
	{ { 0.12f, 0.5f, 0.01f }, { 0.13f, 0.08f, 0.0f }, 0.06f, 0.04f },
	{ { 0.13f, 0.05f, 0.0f }, { 0.13f, 0.035f, 0.17f }, 0.045f, 0.03f },
	{ { -0.1f, 0.92f, 0.0f }, { -0.12f, 0.5f, 0.01f }, 0.085f, 0.06f },
	{ { -0.12f, 0.5f, 0.01f }, { -0.13f, 0.08f, 0.0f }, 0.06f, 0.04f },
	{ { -0.13f, 0.05f, 0.0f }, { -0.13f, 0.035f, 0.17f }, 0.045f, 0.03f }
};

/* a dog: 1.5 long with its tail */
static const ShapeCone dog[] = {
	{ { 0.0f, 0.62f, -0.4f }, { 0.0f, 0.63f, 0.3f }, 0.14f, 0.17f },     /* trunk */
	{ { 0.0f, 0.7f, 0.35f }, { 0.0f, 0.92f, 0.52f }, 0.1f, 0.08f },      /* neck */
	{ { 0.0f, 0.98f, 0.55f }, { 0.0f, 0.93f, 0.78f }, 0.1f, 0.05f },     /* head */
	{ { 0.0f, 0.7f, -0.5f }, { 0.0f, 0.85f, -0.95f }, 0.04f, 0.025f },   /* tail */
	{ { 0.1f, 0.55f, 0.3f }, { 0.11f, 0.3f, 0.29f }, 0.07f, 0.045f },
	{ { 0.11f, 0.3f, 0.29f }, { 0.11f, 0.04f, 0.31f }, 0.045f, 0.035f },
	{ { 0.11f, 0.035f, 0.31f }, { 0.11f, 0.03f, 0.38f }, 0.035f, 0.03f },
	{ { -0.1f, 0.55f, 0.3f }, { -0.11f, 0.3f, 0.29f }, 0.07f, 0.045f },
	{ { -0.11f, 0.3f, 0.29f }, { -0.11f, 0.04f, 0.31f }, 0.045f, 0.035f },
	{ { -0.11f, 0.035f, 0.31f }, { -0.11f, 0.03f, 0.38f }, 0.035f, 0.03f },
	{ { 0.1f, 0.55f, -0.4f }, { 0.11f, 0.3f, -0.42f }, 0.085f, 0.05f },
	{ { 0.11f, 0.3f, -0.42f }, { 0.11f, 0.04f, -0.42f }, 0.045f, 0.035f },
	{ { 0.11f, 0.035f, -0.42f }, { 0.11f, 0.03f, -0.35f }, 0.035f, 0.03f },
	{ { -0.1f, 0.55f, -0.4f }, { -0.11f, 0.3f, -0.42f }, 0.085f, 0.05f },
	{ { -0.11f, 0.3f, -0.42f }, { -0.11f, 0.04f, -0.42f }, 0.045f, 0.035f },
	{ { -0.11f, 0.035f, -0.42f }, { -0.11f, 0.03f, -0.35f }, 0.035f, 0.03f }
};

/* a bird on its legs with spread wings */
static const ShapeCone bird[] = {
	{ { 0.0f, 0.45f, -0.12f }, { 0.0f, 0.5f, 0.14f }, 0.13f, 0.14f },    /* body */
	{ { 0.0f, 0.56f, 0.2f }, { 0.0f, 0.78f, 0.27f }, 0.075f, 0.055f },   /* neck */
	{ { 0.0f, 0.85f, 0.29f }, { 0.0f, 0.85f, 0.31f }, 0.08f, 0.075f },   /* head */
	{ { 0.0f, 0.83f, 0.36f }, { 0.0f, 0.81f, 0.48f }, 0.035f, 0.02f },   /* beak */
	{ { 0.0f, 0.47f, -0.22f }, { 0.0f, 0.52f, -0.42f }, 0.07f, 0.03f },  /* tail */
	{ { 0.1f, 0.56f, 0.06f }, { 0.4f, 0.62f, 0.05f }, 0.05f, 0.04f },
	{ { 0.4f, 0.62f, 0.05f }, { 0.75f, 0.6f, 0.0f }, 0.04f, 0.025f },
	{ { -0.1f, 0.56f, 0.06f }, { -0.4f, 0.62f, 0.05f }, 0.05f, 0.04f },
	{ { -0.4f, 0.62f, 0.05f }, { -0.75f, 0.6f, 0.0f }, 0.04f, 0.025f },
	{ { 0.07f, 0.36f, 0.0f }, { 0.08f, 0.03f, 0.0f }, 0.035f, 0.022f },
	{ { 0.08f, 0.025f, 0.0f }, { 0.08f, 0.022f, 0.1f }, 0.022f, 0.022f },
	{ { -0.07f, 0.36f, 0.0f }, { -0.08f, 0.03f, 0.0f }, 0.035f, 0.022f },
	{ { -0.08f, 0.025f, 0.0f }, { -0.08f, 0.022f, 0.1f }, 0.022f, 0.022f }
};

/* a duck as it swims: no legs, wings folded */
static const ShapeCone duck[] = {
	{ { 0.0f, 0.2f, -0.18f }, { 0.0f, 0.2f, 0.15f }, 0.17f, 0.19f },
	{ { 0.0f, 0.3f, 0.24f }, { 0.0f, 0.5f, 0.27f }, 0.09f, 0.075f },
	{ { 0.0f, 0.57f, 0.28f }, { 0.0f, 0.57f, 0.3f }, 0.1f, 0.095f },
	{ { 0.0f, 0.54f, 0.38f }, { 0.0f, 0.53f, 0.48f }, 0.045f, 0.03f },
	{ { 0.0f, 0.24f, -0.3f }, { 0.0f, 0.33f, -0.48f }, 0.1f, 0.03f }
};

/* ==========================================================================
 * Helpers
 * ========================================================================== */

static void
bone_position (LrgSkeleton *skeleton,
               const gchar *name,
               gfloat      *out)
{
	LrgBone           *bone = lrg_skeleton_get_bone_by_name (skeleton, name);
	const LrgBonePose *pose;

	if (bone == NULL)
		g_error ("no bone %s", name);
	pose = lrg_bone_get_world_pose (bone);
	out[0] = pose->position_x;
	out[1] = pose->position_y;
	out[2] = pose->position_z;
}

static void
assert_bone_near (LrgSkeleton *skeleton,
                  const gchar *name,
                  gfloat       x,
                  gfloat       y,
                  gfloat       z,
                  gfloat       tolerance)
{
	gfloat p[3];
	gfloat d;

	bone_position (skeleton, name, p);
	d = sqrtf ((p[0] - x) * (p[0] - x) + (p[1] - y) * (p[1] - y) + (p[2] - z) * (p[2] - z));
	if (d > tolerance)
		g_error ("%s is at %.3f %.3f %.3f, %.3f from %.3f %.3f %.3f", name, p[0], p[1], p[2], d, x, y, z);
}

/* Every joint lies in the body: the nearest surface faces away from it. */
static void
assert_joints_inside (LrgSkeleton       *skeleton,
                      const LrgMeshData *mesh)
{
	g_autoptr(LrgMeshSurface) surface = lrg_mesh_surface_new (mesh, NULL, NULL);
	guint                     i;

	for (i = 0; i < lrg_skeleton_get_bone_count (skeleton); i++)
	{
		const gchar *name = lrg_bone_get_name (lrg_skeleton_get_bone (skeleton, (gint) i));
		LrgMeshPoint nearest;
		gfloat       p[3];

		bone_position (skeleton, name, p);
		g_assert_true (lrg_mesh_surface_closest_point (surface, p, G_MAXFLOAT, &nearest));
		if (!nearest.backface && nearest.distance > 0.02f)
			g_error ("%s is %.3f outside the body", name, nearest.distance);
	}
}

static void
assert_weights_sound (const LrgMeshData *mesh,
                      guint              n_bones)
{
	const guint16 *joints = lrg_mesh_data_get_joints (mesh, NULL);
	const gfloat  *weights = lrg_mesh_data_get_weights (mesh, NULL);
	const gfloat  *positions = lrg_mesh_data_get_positions (mesh, NULL);
	guint          n = lrg_mesh_data_get_n_vertices (mesh);
	guint          i;
	guint          c;

	g_assert_nonnull (joints);
	g_assert_nonnull (weights);
	g_assert_nonnull (positions);
	for (i = 0; i < n; i++)
	{
		gfloat sum = 0.0f;

		for (c = 0; c < 4; c++)
		{
			g_assert_cmpuint (joints[i * 4 + c], <, n_bones);
			g_assert_cmpfloat (weights[i * 4 + c], >=, 0.0f);
			if (c > 0 && weights[i * 4 + c] > 0.0f)
				g_assert_cmpfloat (weights[i * 4 + c], <=, weights[i * 4 + c - 1] + 1e-6f);
			sum += weights[i * 4 + c];
		}
		g_assert_cmpfloat (fabsf (sum - 1.0f), <, 1e-4f);
	}
}

/* The weight bones whose names start with one of @prefixes have on @vertex. */
static gfloat
weight_of (const LrgMeshData *mesh,
           LrgSkeleton       *skeleton,
           guint              vertex,
           const gchar       *part)
{
	const guint16 *joints = lrg_mesh_data_get_joints (mesh, NULL) + vertex * 4;
	const gfloat  *weights = lrg_mesh_data_get_weights (mesh, NULL) + vertex * 4;
	gfloat         sum = 0.0f;
	guint          c;

	for (c = 0; c < 4; c++)
		if (weights[c] > 0.0f &&
		    strstr (lrg_bone_get_name (lrg_skeleton_get_bone (skeleton, joints[c])), part) != NULL)
			sum += weights[c];
	return sum;
}

/* The vertex furthest along a direction. */
static guint
furthest_vertex (const LrgMeshData *mesh,
                 gfloat             x,
                 gfloat             y,
                 gfloat             z)
{
	const gfloat *p = lrg_mesh_data_get_positions (mesh, NULL);
	guint         best = 0;
	guint         i;

	for (i = 1; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		if (p[i * 3] * x + p[i * 3 + 1] * y + p[i * 3 + 2] * z >
		    p[best * 3] * x + p[best * 3 + 1] * y + p[best * 3 + 2] * z)
			best = i;
	return best;
}

static void
turn_bone (LrgSkeleton *skeleton,
           const gchar *name,
           gfloat       x,
           gfloat       y,
           gfloat       z,
           gfloat       degrees)
{
	LrgBone     *bone = lrg_skeleton_get_bone_by_name (skeleton, name);
	LrgBonePose  pose;
	const gfloat axis[3] = { x, y, z };
	gfloat       q[4];

	g_assert_nonnull (bone);
	pose = *lrg_bone_get_bind_pose (bone);
	lrg_math3d_quat_from_axis_angle (axis, degrees * (gfloat) G_PI / 180.0f, q);
	lrg_bone_pose_set_rotation (&pose, q[0], q[1], q[2], q[3]);
	lrg_bone_set_local_pose (bone, &pose);
}

/* The largest ratio of an edge's length after to before, plus the length
 * of an ordinary edge, so that tiny edges do not count for much. */
static gfloat
worst_stretch (const LrgMeshData *before,
               const LrgMeshData *after)
{
	const gfloat  *a = lrg_mesh_data_get_positions (before, NULL);
	const gfloat  *b = lrg_mesh_data_get_positions (after, NULL);
	const guint32 *indices;
	gsize          n = 0;
	gsize          i;
	gdouble        mean = 0.0;
	gfloat         worst = 0.0f;
	guint32        at = 0;
	guint          pass;

	indices = lrg_mesh_data_get_indices (before, &n);
	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < n; i++)
		{
			guint32 u = indices[i];
			guint32 v = indices[i % 3 == 2 ? i - 2 : i + 1];
			gdouble la = 0.0;
			gdouble lb = 0.0;
			guint   c;

			for (c = 0; c < 3; c++)
			{
				la += (a[u * 3 + c] - a[v * 3 + c]) * (a[u * 3 + c] - a[v * 3 + c]);
				lb += (b[u * 3 + c] - b[v * 3 + c]) * (b[u * 3 + c] - b[v * 3 + c]);
			}
			la = sqrt (la);
			lb = sqrt (lb);
			if (pass == 0)
				mean += la / n;
			else if (lb / (la + 0.5 * mean) > worst)
			{
				worst = (gfloat) (lb / (la + 0.5 * mean));
				at = u;
			}
		}
	g_test_message ("worst stretch at %.3f %.3f %.3f", a[at * 3], a[at * 3 + 1], a[at * 3 + 2]);
	return worst;
}

/* A picture of the bones over the mesh, coloured by strongest joint. */
static void
show (LrgMeshData  *mesh,
      LrgSkeleton  *skeleton,
      const gfloat *from,
      const gchar  *name)
{
	g_autofree gfloat *lines = NULL;
	guint              n = lrg_skeleton_get_bone_count (skeleton);
	guint              n_lines = 0;
	guint              i;

	if (g_getenv ("LRG_TEST_MESH_TOOLS_DIR") == NULL)
		return;
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
	{
		const guint16 *joints = lrg_mesh_data_get_joints (mesh, NULL) + i * 4;
		const gfloat  *weights = lrg_mesh_data_get_weights (mesh, NULL) + i * 4;
		gfloat         color[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		guint          c;

		for (c = 0; c < 4; c++)
		{
			color[0] += weights[c] * (0.2f + 0.8f * ((joints[c] * 37) % 11) / 10.0f);
			color[1] += weights[c] * (0.2f + 0.8f * ((joints[c] * 53) % 7) / 6.0f);
			color[2] += weights[c] * (0.2f + 0.8f * ((joints[c] * 19) % 5) / 4.0f);
		}
		lrg_mesh_data_set_vertex (mesh, LRG_MESH_ATTRIBUTE_COLOR, i, color);
	}
	lines = g_new0 (gfloat, n * 6);
	for (i = 0; i < n; i++)
	{
		LrgBone *bone = lrg_skeleton_get_bone (skeleton, (gint) i);

		if (lrg_bone_get_parent_index (bone) < 0)
			continue;
		bone_position (skeleton, lrg_bone_get_name (bone), lines + n_lines * 6);
		bone_position (skeleton,
		               lrg_bone_get_name (lrg_skeleton_get_bone (skeleton, lrg_bone_get_parent_index (bone))),
		               lines + n_lines * 6 + 3);
		n_lines++;
	}
	shape_picture (mesh, from, NULL, NULL, lines, n_lines, name);
	lrg_mesh_data_remove_attribute (mesh, LRG_MESH_ATTRIBUTE_COLOR);
}

static const gfloat from_front[3] = { 0.35f, 0.15f, 1.0f };
static const gfloat from_side[3] = { 1.0f, 0.2f, 0.4f };

/* ==========================================================================
 * Settings
 * ========================================================================== */

static void
test_settings (void)
{
	g_autoptr(LrgAutoRig) rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_auto(GStrv)         names = NULL;
	gfloat                p[3];
	gboolean              symmetric;
	guint                 resolution;
	guint                 smoothing;

	g_assert_cmpint (lrg_auto_rig_get_template (rig), ==, LRG_RIG_TEMPLATE_BIPED);
	names = lrg_auto_rig_list_markers (rig);
	g_assert_true (g_strv_contains ((const gchar *const *) names, "hips"));
	g_assert_true (g_strv_contains ((const gchar *const *) names, "hand.L"));
	g_assert_true (g_strv_contains ((const gchar *const *) names, "hand_end.R"));
	g_assert_true (g_strv_contains ((const gchar *const *) names, "head_end"));
	g_assert_cmpuint (g_strv_length (names), ==, 21 + 5);

	g_assert_false (lrg_auto_rig_set_marker (rig, "tentacle", 0.0f, 0.0f, 0.0f));
	g_assert_false (lrg_auto_rig_get_marker (rig, "hips", p));
	g_assert_true (lrg_auto_rig_set_marker (rig, "hips", 1.0f, 2.0f, 3.0f));
	g_assert_true (lrg_auto_rig_get_marker (rig, "hips", p));
	g_assert_cmpfloat (p[2], ==, 3.0f);
	lrg_auto_rig_clear_markers (rig);
	g_assert_false (lrg_auto_rig_get_marker (rig, "hips", p));

	g_assert_true (lrg_auto_rig_get_symmetric (rig));
	lrg_auto_rig_set_symmetric (rig, FALSE);
	lrg_auto_rig_set_resolution (rig, 1);
	g_assert_cmpuint (lrg_auto_rig_get_resolution (rig), ==, 16);
	lrg_auto_rig_set_smoothing (rig, 7);
	g_assert_cmpuint (lrg_auto_rig_get_smoothing (rig), ==, 7);
	g_object_get (rig, "symmetric", &symmetric, "resolution", &resolution, "smoothing", &smoothing, NULL);
	g_assert_false (symmetric);
	g_assert_cmpuint (resolution, ==, 16);
	g_assert_cmpuint (smoothing, ==, 7);
}

static void
test_errors (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_autoptr(LrgMeshData) empty = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData) ball = shape_sphere (8, 12, 1.0f);
	g_autoptr(LrgSkeleton) none = lrg_skeleton_new ();
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(GError)      error = NULL;

	g_assert_null (lrg_auto_rig_rig (rig, empty, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY);
	g_clear_error (&error);
	g_assert_false (lrg_auto_rig_bind (rig, ball, none, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);
	g_assert_null (lrg_mesh_data_new_posed (ball, none, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_MISSING);
	g_clear_error (&error);

	/* nothing like a person, but it must not fail */
	skeleton = lrg_auto_rig_rig (rig, ball, &error);
	g_assert_no_error (error);
	g_assert_nonnull (skeleton);
	assert_weights_sound (ball, 21);
}

/* ==========================================================================
 * Biped
 * ========================================================================== */

static void
test_biped_t_pose (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_autoptr(LrgMeshData) mesh = shape_body (t_pose, N (t_pose), 0.022f, 0.05f);
	g_autoptr(LrgMeshData) same = NULL;
	g_autoptr(LrgMeshData) bent = NULL;
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(GError)      error = NULL;
	gfloat                 a[3];
	gfloat                 b[3];
	guint                  hand;
	guint                  foot;
	guint                  head;
	guint                  i;

	skeleton = lrg_auto_rig_rig (rig, mesh, &error);
	g_assert_no_error (error);
	show (mesh, skeleton, from_front, "rig-biped-t");
	g_assert_cmpuint (lrg_skeleton_get_bone_count (skeleton), ==, 21);
	assert_joints_inside (skeleton, mesh);

	/* where the shape has them */
	assert_bone_near (skeleton, "upper_arm.L", 0.15f, 1.4f, 0.0f, 0.06f);
	assert_bone_near (skeleton, "lower_arm.L", 0.45f, 1.4f, 0.0f, 0.07f);
	assert_bone_near (skeleton, "hand.L", 0.75f, 1.4f, 0.0f, 0.07f);
	assert_bone_near (skeleton, "hand.R", -0.75f, 1.4f, 0.0f, 0.07f);
	assert_bone_near (skeleton, "upper_leg.L", 0.1f, 0.88f, 0.0f, 0.08f);
	assert_bone_near (skeleton, "lower_leg.L", 0.12f, 0.5f, 0.01f, 0.08f);
	assert_bone_near (skeleton, "foot.R", -0.13f, 0.09f, 0.0f, 0.06f);
	assert_bone_near (skeleton, "head", 0.0f, 1.57f, 0.0f, 0.06f);
	assert_bone_near (skeleton, "hips", 0.0f, 0.95f, 0.0f, 0.08f);

	/* mirrored */
	bone_position (skeleton, "lower_arm.L", a);
	bone_position (skeleton, "lower_arm.R", b);
	g_assert_cmpfloat (fabsf (a[0] + b[0]), <, 0.03f);
	g_assert_cmpfloat (fabsf (a[1] - b[1]), <, 0.03f);

	/* each limb follows its own bones */
	assert_weights_sound (mesh, 21);
	hand = furthest_vertex (mesh, 1.0f, 0.0f, 0.0f);
	foot = furthest_vertex (mesh, -0.3f, -1.0f, 0.5f);
	head = furthest_vertex (mesh, 0.0f, 1.0f, 0.0f);
	g_assert_cmpfloat (weight_of (mesh, skeleton, hand, "hand.L"), >, 0.9f);
	g_assert_cmpfloat (weight_of (mesh, skeleton, hand, ".R"), <, 0.001f);
	g_assert_cmpfloat (weight_of (mesh, skeleton, foot, "toes.R") + weight_of (mesh, skeleton, foot, "foot.R"),
	                   >, 0.9f);
	g_assert_cmpfloat (weight_of (mesh, skeleton, foot, ".L"), <, 0.001f);
	g_assert_cmpfloat (weight_of (mesh, skeleton, head, "head"), >, 0.9f);

	/* the bind pose changes nothing */
	same = lrg_mesh_data_new_posed (mesh, skeleton, &error);
	g_assert_no_error (error);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh) * 3; i++)
		g_assert_cmpfloat (fabsf (lrg_mesh_data_get_positions (same, NULL)[i] -
		                          lrg_mesh_data_get_positions (mesh, NULL)[i]), <, 1e-5f);

	/* a sitting wave */
	turn_bone (skeleton, "upper_arm.L", 0.0f, 0.0f, 1.0f, 40.0f);
	turn_bone (skeleton, "lower_arm.L", 0.0f, 0.0f, 1.0f, 70.0f);
	turn_bone (skeleton, "upper_arm.R", 0.0f, 0.0f, 1.0f, 60.0f);
	turn_bone (skeleton, "upper_leg.L", 1.0f, 0.0f, 0.0f, -70.0f);
	turn_bone (skeleton, "lower_leg.L", 1.0f, 0.0f, 0.0f, 80.0f);
	turn_bone (skeleton, "head", 0.0f, 1.0f, 0.0f, 40.0f);
	turn_bone (skeleton, "spine", 0.0f, 0.0f, 1.0f, 12.0f);
	bent = lrg_mesh_data_new_posed (mesh, skeleton, &error);
	g_assert_no_error (error);
	show (bent, skeleton, from_front, "rig-biped-t-bent");
	g_test_message ("biped: worst stretch %.2f", worst_stretch (mesh, bent));
	g_assert_cmpfloat (worst_stretch (mesh, bent), <, 2.0f);
	/* the hand is where the arm took it: up */
	g_assert_cmpfloat (lrg_mesh_data_get_positions (bent, NULL)[hand * 3 + 1], >,
	                   lrg_mesh_data_get_positions (mesh, NULL)[hand * 3 + 1] + 0.3f);
}

static void
test_biped_a_pose (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_autoptr(LrgMeshData) mesh = shape_body (a_pose, N (a_pose), 0.022f, 0.05f);
	g_autoptr(LrgMeshData) bent = NULL;
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(GError)      error = NULL;

	skeleton = lrg_auto_rig_rig (rig, mesh, &error);
	g_assert_no_error (error);
	show (mesh, skeleton, from_front, "rig-biped-a");
	assert_joints_inside (skeleton, mesh);
	assert_bone_near (skeleton, "upper_arm.L", 0.16f, 1.4f, 0.0f, 0.08f);
	assert_bone_near (skeleton, "lower_arm.L", 0.37f, 1.19f, 0.0f, 0.08f);
	assert_bone_near (skeleton, "hand.R", -0.58f, 0.98f, 0.0f, 0.08f);
	assert_weights_sound (mesh, 21);
	turn_bone (skeleton, "upper_arm.L", 0.0f, 0.0f, 1.0f, 60.0f);
	turn_bone (skeleton, "lower_arm.L", 0.0f, 1.0f, 0.0f, -80.0f);
	turn_bone (skeleton, "upper_arm.R", 1.0f, 0.0f, 0.0f, -50.0f);
	bent = lrg_mesh_data_new_posed (mesh, skeleton, &error);
	g_assert_no_error (error);
	show (bent, skeleton, from_front, "rig-biped-a-bent");
	g_test_message ("biped A: worst stretch %.2f", worst_stretch (mesh, bent));
	g_assert_cmpfloat (worst_stretch (mesh, bent), <, 2.0f);
}

/* Arms beside the body, with daylight between: found without markers. */
static void
test_biped_hanging (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_autoptr(LrgMeshData) mesh = shape_body (hanging, N (hanging), 0.022f, 0.03f);
	g_autoptr(LrgMeshData) bent = NULL;
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(GError)      error = NULL;

	skeleton = lrg_auto_rig_rig (rig, mesh, &error);
	g_assert_no_error (error);
	show (mesh, skeleton, from_front, "rig-biped-hanging");
	assert_joints_inside (skeleton, mesh);
	assert_bone_near (skeleton, "upper_arm.L", 0.17f, 1.4f, 0.0f, 0.08f);
	assert_bone_near (skeleton, "lower_arm.L", 0.27f, 1.1f, 0.0f, 0.07f);
	assert_bone_near (skeleton, "hand.L", 0.29f, 0.9f, 0.02f, 0.07f);
	assert_bone_near (skeleton, "hand.R", -0.29f, 0.9f, 0.02f, 0.07f);
	turn_bone (skeleton, "lower_arm.L", 1.0f, 0.0f, 0.0f, -80.0f);
	turn_bone (skeleton, "upper_leg.R", 1.0f, 0.0f, 0.0f, -50.0f);
	bent = lrg_mesh_data_new_posed (mesh, skeleton, &error);
	g_assert_no_error (error);
	show (bent, skeleton, from_front, "rig-biped-hanging-bent");
	g_assert_cmpfloat (worst_stretch (mesh, bent), <, 2.0f);
}

static void
test_markers (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_autoptr(LrgMeshData) mesh = shape_body (t_pose, N (t_pose), 0.03f, 0.05f);
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(LrgSkeleton) lopsided = NULL;
	g_autoptr(GError)      error = NULL;
	gfloat                 p[3];

	/* exactly there, mirrored on the other side, and the elbow follows */
	g_assert_true (lrg_auto_rig_set_marker (rig, "hand.L", 0.65f, 1.41f, 0.01f));
	skeleton = lrg_auto_rig_fit (rig, mesh, &error);
	g_assert_no_error (error);
	assert_bone_near (skeleton, "hand.L", 0.65f, 1.41f, 0.01f, 1e-5f);
	assert_bone_near (skeleton, "hand.R", -0.65f, 1.41f, 0.01f, 0.02f);
	bone_position (skeleton, "lower_arm.L", p);
	g_assert_cmpfloat (p[0], <, 0.45f);

	lrg_auto_rig_set_symmetric (rig, FALSE);
	lopsided = lrg_auto_rig_fit (rig, mesh, &error);
	g_assert_no_error (error);
	assert_bone_near (lopsided, "hand.R", -0.75f, 1.4f, 0.0f, 0.07f);
}

/* Turned a quarter: the same skeleton, turned. */
static void
test_forward (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_autoptr(LrgMeshData) mesh = shape_body (t_pose, N (t_pose), 0.03f, 0.05f);
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(GError)      error = NULL;
	const gfloat           location[3] = { 5.0f, 2.0f, -3.0f };
	const gfloat           rotation[3] = { 0.0f, (gfloat) (0.5 * G_PI), 0.0f };
	const gfloat           one[3] = { 10.0f, 10.0f, 10.0f };
	const gfloat           ahead[3] = { 0.0f, 0.0f, 1.0f };
	const gfloat           elbow[3] = { 0.45f, 1.4f, 0.0f };
	gfloat                 matrix[16];
	gfloat                 forward[3];
	gfloat                 expected[3];

	/* ten times as large and somewhere else, too */
	lrg_math3d_compose (location, rotation, one, matrix);
	lrg_mesh_data_transform (mesh, matrix);
	lrg_math3d_transform_direction (matrix, ahead, forward);
	lrg_math3d_transform_point (matrix, elbow, expected);
	lrg_auto_rig_set_forward (rig, forward[0], forward[2]);
	skeleton = lrg_auto_rig_fit (rig, mesh, &error);
	g_assert_no_error (error);
	assert_bone_near (skeleton, "lower_arm.L", expected[0], expected[1], expected[2], 0.7f);
	assert_joints_inside (skeleton, mesh);
}

/* ==========================================================================
 * Difficult meshes
 * ========================================================================== */

/* Vertices split along a seam, a hole in the back, a loose hat. */
static void
test_seams_holes_parts (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_autoptr(LrgMeshData) mesh = shape_body (t_pose, N (t_pose), 0.022f, 0.05f);
	g_autoptr(LrgMeshData) soup = lrg_mesh_data_new ();
	g_autoptr(LrgMeshData) hat = shape_sphere (6, 10, 0.05f);
	g_autoptr(LrgMeshData) bent = NULL;
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(GError)      error = NULL;
	const gfloat          *positions = lrg_mesh_data_get_positions (mesh, NULL);
	const guint32         *indices;
	const gfloat           over_head[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0.0f, 1.95f, 0.0f, 1 };
	const gfloat          *before;
	const gfloat          *after;
	gsize                  n = 0;
	gsize                  i;
	guint                  n_body;
	guint                  n_all;
	guint                  k;

	/* three vertices of its own for every triangle */
	indices = lrg_mesh_data_get_indices (mesh, &n);
	for (i = 0; i + 2 < n; i += 3)
	{
		const gfloat *p = positions + indices[i] * 3;
		guint         v = 0;

		if (p[1] > 1.1f && p[1] < 1.2f && p[2] < -0.1f)
			continue;   /* the hole */
		for (k = 0; k < 3; k++)
		{
			p = positions + indices[i + k] * 3;
			v = lrg_mesh_data_add_vertex (soup, p[0], p[1], p[2]);
		}
		lrg_mesh_data_add_triangle (soup, v - 2, v - 1, v);
	}
	n_body = lrg_mesh_data_get_n_vertices (soup);
	lrg_mesh_data_append (soup, hat, over_head);
	n_all = lrg_mesh_data_get_n_vertices (soup);

	skeleton = lrg_auto_rig_rig (rig, soup, &error);
	g_assert_no_error (error);
	assert_weights_sound (soup, 21);

	/* the hat did not pass for a head; it is stiff and sits on one */
	assert_bone_near (skeleton, "head", 0.0f, 1.57f, 0.0f, 0.06f);
	for (k = n_body; k < n_all; k++)
	{
		g_assert_cmpmem (lrg_mesh_data_get_weights (soup, NULL) + k * 4, 16,
		                 lrg_mesh_data_get_weights (soup, NULL) + n_body * 4, 16);
		g_assert_cmpfloat (weight_of (soup, skeleton, k, "head"), >, 0.8f);
	}

	turn_bone (skeleton, "lower_arm.L", 0.0f, 0.0f, 1.0f, 90.0f);
	turn_bone (skeleton, "upper_leg.R", 1.0f, 0.0f, 0.0f, -60.0f);
	bent = lrg_mesh_data_new_posed (soup, skeleton, &error);
	g_assert_no_error (error);
	show (bent, skeleton, from_front, "rig-soup-bent");
	before = lrg_mesh_data_get_positions (soup, NULL);
	after = lrg_mesh_data_get_positions (bent, NULL);
	{
		/* corners that met still meet */
		g_autoptr(GHashTable) seen = g_hash_table_new (g_bytes_hash, g_bytes_equal);
		g_autoptr(GPtrArray)  keep = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
		guint                 n_shared = 0;

		for (k = 0; k < n_body; k++)
		{
			GBytes  *key = g_bytes_new (before + k * 3, 3 * sizeof (gfloat));
			gpointer other;

			g_ptr_array_add (keep, key);
			other = g_hash_table_lookup (seen, key);
			if (other == NULL)
			{
				g_hash_table_insert (seen, key, GUINT_TO_POINTER (k + 1));
				continue;
			}
			g_assert_cmpmem (after + k * 3, 12, after + (GPOINTER_TO_UINT (other) - 1) * 3, 12);
			n_shared++;
		}
		g_assert_cmpuint (n_shared, >, n_body / 2);
	}
	g_assert_cmpfloat (worst_stretch (soup, bent), <, 2.0f);
}

/* Skeletons and meshes that cannot work: an error, no crash and no hang. */
static void
test_hostile (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_autoptr(LrgMeshData) mesh = shape_body (t_pose, N (t_pose), 0.04f, 0.05f);
	g_autoptr(LrgMeshData) far_away = lrg_mesh_data_copy (mesh);
	g_autoptr(LrgMeshData) huge = lrg_mesh_data_new ();
	g_autoptr(LrgSkeleton) twice = lrg_skeleton_new ();
	g_autoptr(LrgSkeleton) lost = NULL;
	g_autoptr(GError)      error = NULL;
	const gfloat           shift[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1e7f, 0, 1e7f, 1 };
	LrgBonePose            pose;
	guint                  i;

	/* two bones of index 0 */
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgBone) bone = lrg_bone_new (i == 0 ? "a" : "b", 0);

		lrg_skeleton_add_bone (twice, bone);
	}
	g_assert_false (lrg_auto_rig_bind (rig, mesh, twice, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);

	lost = lrg_auto_rig_rig (rig, mesh, &error);
	g_assert_no_error (error);
	g_assert_null (lrg_mesh_data_new_posed (mesh, twice, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);

	/* a bone that is nowhere */
	pose = *lrg_bone_get_bind_pose (lrg_skeleton_get_bone (lost, 3));
	pose.position_x = NAN;
	lrg_bone_set_bind_pose (lrg_skeleton_get_bone (lost, 3), &pose);
	g_assert_false (lrg_auto_rig_bind (rig, mesh, lost, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID);
	g_clear_error (&error);

	/* so far out that a step of one cell is no step for a float */
	lrg_mesh_data_transform (far_away, shift);
	g_assert_null (lrg_auto_rig_fit (rig, far_away, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
	g_clear_error (&error);

	lrg_mesh_data_add_vertex (huge, -3e38f, 0.0f, 0.0f);
	lrg_mesh_data_add_vertex (huge, 3e38f, 0.0f, 0.0f);
	lrg_mesh_data_add_vertex (huge, 0.0f, 3e38f, 0.0f);
	lrg_mesh_data_add_triangle (huge, 0, 1, 2);
	g_assert_null (lrg_auto_rig_fit (rig, huge, &error));
	g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
}

/* A crowd of bones is slower, but not by the square of their number. */
static void
test_many_bones (void)
{
	const ShapeCone        rod = { { 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, 0.1f, 0.1f };
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_autoptr(LrgMeshData) mesh = shape_body (&rod, 1, 0.05f, 0.02f);
	g_autoptr(LrgSkeleton) skeleton = lrg_skeleton_new ();
	g_autoptr(GError)      error = NULL;
	const guint            n = 1000;
	const gfloat          *positions;
	const gfloat          *weights;
	const guint16         *joints;
	guint                  i;
	guint                  k;

	/* a comb: every bone but the root hangs on the root */
	for (i = 0; i < n; i++)
	{
		g_autofree gchar   *name = g_strdup_printf ("bone %u", i);
		g_autoptr(LrgBone)  bone = lrg_bone_new (name, (gint) i);
		LrgBonePose         pose;

		lrg_bone_pose_set_identity (&pose);
		lrg_bone_pose_set_position (&pose, i == 0 ? -5.0f : 5.0f, i == 0 ? 0.0f : (gfloat) i / n, 0.0f);
		lrg_bone_set_bind_pose (bone, &pose);
		lrg_bone_set_local_pose (bone, &pose);
		lrg_bone_set_parent_index (bone, i == 0 ? -1 : 0);
		lrg_skeleton_add_bone (skeleton, bone);
	}
	lrg_auto_rig_set_resolution (rig, 48);
	lrg_auto_rig_set_smoothing (rig, 0);
	g_assert_true (lrg_auto_rig_bind (rig, mesh, skeleton, &error));
	g_assert_no_error (error);
	assert_weights_sound (mesh, n);

	/* the strongest is one at the height of the vertex, or the root, whose
	 * segments go to all of them */
	positions = lrg_mesh_data_get_positions (mesh, NULL);
	joints = lrg_mesh_data_get_joints (mesh, NULL);
	weights = lrg_mesh_data_get_weights (mesh, NULL);
	for (k = 0; k < lrg_mesh_data_get_n_vertices (mesh); k++)
		if (joints[k * 4] != 0)
			g_assert_cmpfloat (fabsf (joints[k * 4] / (gfloat) n - CLAMP (positions[k * 3 + 1], 0.0f, 1.0f)), <,
			                   0.15f);
	g_assert_cmpfloat (weights[0], >, 0.0f);
}

/* The same figure a thousand times smaller and larger. */
static void
test_scale (void)
{
	static const gfloat sizes[3] = { 0.001f, 1000.0f, 0.00001f };
	static const gfloat too_small[2] = { 1e-7f, 1e-24f };
	guint               i;

	for (i = 0; i < N (sizes); i++)
	{
		g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
		g_autoptr(LrgMeshData) mesh = shape_body (t_pose, N (t_pose), 0.03f, 0.05f);
		g_autoptr(LrgSkeleton) skeleton = NULL;
		g_autoptr(GError)      error = NULL;
		gfloat                 s = sizes[i];
		const gfloat           matrix[16] = { s, 0, 0, 0, 0, s, 0, 0, 0, 0, s, 0, 0, 0, 0, 1 };
		guint                  hand;

		lrg_mesh_data_transform (mesh, matrix);
		skeleton = lrg_auto_rig_rig (rig, mesh, &error);
		g_assert_no_error (error);
		assert_bone_near (skeleton, "hand.L", 0.75f * s, 1.4f * s, 0.0f, 0.07f * s);
		assert_bone_near (skeleton, "head", 0.0f, 1.57f * s, 0.0f, 0.06f * s);
		assert_weights_sound (mesh, 21);
		hand = furthest_vertex (mesh, 1.0f, 0.0f, 0.0f);
		g_assert_cmpfloat (weight_of (mesh, skeleton, hand, "hand.L"), >, 0.9f);
	}

	/* an error, not a heap of joints in one place */
	for (i = 0; i < N (too_small); i++)
	{
		g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
		g_autoptr(LrgMeshData) mesh = shape_body (t_pose, N (t_pose), 0.03f, 0.05f);
		g_autoptr(GError)      error = NULL;
		gfloat                 s = too_small[i];
		const gfloat           matrix[16] = { s, 0, 0, 0, 0, s, 0, 0, 0, 0, s, 0, 0, 0, 0, 1 };

		lrg_mesh_data_transform (mesh, matrix);
		g_assert_null (lrg_auto_rig_rig (rig, mesh, &error));
		g_assert_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT);
	}
}

/* The caller may move the skeleton before binding: the ends of the tips go
 * along with their bones. */
static void
test_moved_before_bind (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_autoptr(LrgMeshData) mesh = shape_body (t_pose, N (t_pose), 0.03f, 0.05f);
	g_autoptr(LrgMeshData) moved = lrg_mesh_data_copy (mesh);
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(GError)      error = NULL;
	const gfloat           away[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 2, 1 };
	LrgBone               *hips;
	LrgBonePose            pose;
	guint                  i;

	skeleton = lrg_auto_rig_rig (rig, mesh, &error);
	g_assert_no_error (error);
	hips = lrg_skeleton_get_bone_by_name (skeleton, "hips");
	pose = *lrg_bone_get_bind_pose (hips);
	pose.position_z += 2.0f;
	lrg_bone_set_bind_pose (hips, &pose);
	lrg_mesh_data_transform (moved, away);
	g_assert_true (lrg_auto_rig_bind (rig, moved, skeleton, &error));
	g_assert_no_error (error);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
	{
		g_assert_cmpfloat (fabsf (weight_of (mesh, skeleton, i, "hand") - weight_of (moved, skeleton, i, "hand")),
		                   <, 0.1f);
		g_assert_cmpfloat (fabsf (weight_of (mesh, skeleton, i, "head") - weight_of (moved, skeleton, i, "head")),
		                   <, 0.1f);
	}
}

/* A hand beside the hip follows the arm, not the hip. */
static void
test_distance_through_body (void)
{
	static const ShapeCone parts[] = {
		{ { 0.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f }, 0.1f, 0.1f },
		{ { 0.0f, 1.0f, 0.0f }, { 0.3f, 1.0f, 0.0f }, 0.06f, 0.06f },
		{ { 0.3f, 1.0f, 0.0f }, { 0.3f, 0.1f, 0.0f }, 0.06f, 0.06f }
	};
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIPED);
	g_autoptr(LrgMeshData) mesh = shape_body (parts, N (parts), 0.02f, 0.02f);
	g_autoptr(LrgSkeleton) skeleton = lrg_skeleton_new ();
	g_autoptr(GError)      error = NULL;
	const gfloat           at[5][3] = {
		{ 0.0f, 0.05f, 0.0f }, { 0.0f, 0.5f, 0.0f }, { 0.0f, 0.95f, 0.0f }, { 0.3f, 1.0f, 0.0f },
		{ 0.3f, 0.5f, 0.0f }
	};
	const gchar *const     names[5] = { "low", "middle", "top", "arm", "hand" };
	const gfloat          *positions;
	guint                  i;
	guint                  k;
	guint                  n_checked = 0;

	/* somebody else's skeleton: no inverse bind matrices, no lengths */
	for (i = 0; i < 5; i++)
	{
		g_autoptr(LrgBone) bone = lrg_bone_new (names[i], (gint) i);
		LrgBonePose        pose;

		lrg_bone_pose_set_identity (&pose);
		lrg_bone_pose_set_position (&pose, at[i][0] - (i > 0 ? at[i - 1][0] : 0.0f),
		                            at[i][1] - (i > 0 ? at[i - 1][1] : 0.0f), 0.0f);
		lrg_bone_set_bind_pose (bone, &pose);
		lrg_bone_set_local_pose (bone, &pose);
		lrg_bone_set_parent_index (bone, (gint) i - 1);
		lrg_skeleton_add_bone (skeleton, bone);
	}
	g_assert_true (lrg_auto_rig_bind (rig, mesh, skeleton, &error));
	g_assert_no_error (error);
	assert_weights_sound (mesh, 5);
	positions = lrg_mesh_data_get_positions (mesh, NULL);
	for (k = 0; k < lrg_mesh_data_get_n_vertices (mesh); k++)
	{
		const gfloat *p = positions + k * 3;

		if (p[1] > 0.5f)
			continue;
		if (p[0] > 0.2f)
			g_assert_cmpfloat (weight_of (mesh, skeleton, k, "low") + weight_of (mesh, skeleton, k, "middle"),
			                   <, 0.02f);
		else
			g_assert_cmpfloat (weight_of (mesh, skeleton, k, "hand") + weight_of (mesh, skeleton, k, "arm"),
			                   <, 0.02f);
		n_checked++;
	}
	g_assert_cmpuint (n_checked, >, 100);
}

/* ==========================================================================
 * Animals
 * ========================================================================== */

static void
test_quadruped (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_QUADRUPED);
	g_autoptr(LrgMeshData) mesh = shape_body (dog, N (dog), 0.02f, 0.05f);
	g_autoptr(LrgMeshData) bent = NULL;
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(GError)      error = NULL;
	guint                  tail;
	guint                  nose;

	skeleton = lrg_auto_rig_rig (rig, mesh, &error);
	g_assert_no_error (error);
	show (mesh, skeleton, from_side, "rig-dog");
	g_assert_cmpuint (lrg_skeleton_get_bone_count (skeleton), ==, 20);
	assert_joints_inside (skeleton, mesh);
	assert_bone_near (skeleton, "chest", 0.0f, 0.65f, 0.33f, 0.12f);
	assert_bone_near (skeleton, "hips", 0.0f, 0.63f, -0.4f, 0.12f);
	assert_bone_near (skeleton, "head", 0.0f, 0.98f, 0.56f, 0.1f);
	assert_bone_near (skeleton, "front_lower_leg.L", 0.11f, 0.32f, 0.3f, 0.1f);
	assert_bone_near (skeleton, "back_foot.R", -0.11f, 0.08f, -0.4f, 0.07f);
	assert_weights_sound (mesh, 20);
	tail = furthest_vertex (mesh, 0.0f, 0.0f, -1.0f);
	nose = furthest_vertex (mesh, 0.0f, 0.0f, 1.0f);
	g_assert_cmpfloat (weight_of (mesh, skeleton, tail, "tail"), >, 0.95f);
	g_assert_cmpfloat (weight_of (mesh, skeleton, nose, "head"), >, 0.95f);

	turn_bone (skeleton, "front_upper_leg.L", 1.0f, 0.0f, 0.0f, -50.0f);
	turn_bone (skeleton, "front_lower_leg.L", 1.0f, 0.0f, 0.0f, 70.0f);
	turn_bone (skeleton, "back_upper_leg.R", 1.0f, 0.0f, 0.0f, 35.0f);
	turn_bone (skeleton, "tail_1", 1.0f, 0.0f, 0.0f, 30.0f);
	turn_bone (skeleton, "tail_2", 0.0f, 1.0f, 0.0f, 30.0f);
	turn_bone (skeleton, "neck", 1.0f, 0.0f, 0.0f, 40.0f);
	bent = lrg_mesh_data_new_posed (mesh, skeleton, &error);
	g_assert_no_error (error);
	show (bent, skeleton, from_side, "rig-dog-bent");
	g_test_message ("dog: worst stretch %.2f", worst_stretch (mesh, bent));
	g_assert_cmpfloat (worst_stretch (mesh, bent), <, 2.0f);
}

static void
test_bird (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIRD);
	g_autoptr(LrgMeshData) mesh = shape_body (bird, N (bird), 0.014f, 0.03f);
	g_autoptr(LrgMeshData) bent = NULL;
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(GError)      error = NULL;
	guint                  wing;
	guint                  beak;

	skeleton = lrg_auto_rig_rig (rig, mesh, &error);
	g_assert_no_error (error);
	show (mesh, skeleton, from_front, "rig-bird");
	g_assert_cmpuint (lrg_skeleton_get_bone_count (skeleton), ==, 17);
	assert_joints_inside (skeleton, mesh);
	assert_bone_near (skeleton, "head", 0.0f, 0.83f, 0.29f, 0.07f);
	assert_bone_near (skeleton, "wing_upper.L", 0.1f, 0.55f, 0.06f, 0.09f);
	assert_bone_near (skeleton, "wing_lower.R", -0.38f, 0.61f, 0.05f, 0.08f);
	assert_bone_near (skeleton, "foot.L", 0.08f, 0.05f, 0.01f, 0.05f);
	assert_weights_sound (mesh, 17);
	wing = furthest_vertex (mesh, -1.0f, 0.0f, 0.0f);
	beak = furthest_vertex (mesh, 0.0f, 0.0f, 1.0f);
	g_assert_cmpfloat (weight_of (mesh, skeleton, wing, "wing_tip.R"), >, 0.95f);
	g_assert_cmpfloat (weight_of (mesh, skeleton, beak, "head"), >, 0.95f);

	turn_bone (skeleton, "wing_upper.L", 0.0f, 0.0f, 1.0f, 45.0f);
	turn_bone (skeleton, "wing_lower.L", 0.0f, 0.0f, 1.0f, -50.0f);
	turn_bone (skeleton, "wing_upper.R", 0.0f, 0.0f, 1.0f, -45.0f);
	turn_bone (skeleton, "neck", 1.0f, 0.0f, 0.0f, 30.0f);
	turn_bone (skeleton, "upper_leg.L", 1.0f, 0.0f, 0.0f, -40.0f);
	bent = lrg_mesh_data_new_posed (mesh, skeleton, &error);
	g_assert_no_error (error);
	show (bent, skeleton, from_front, "rig-bird-bent");
	g_test_message ("bird: worst stretch %.2f", worst_stretch (mesh, bent));
	g_assert_cmpfloat (worst_stretch (mesh, bent), <, 2.0f);
}

static void
test_duck (void)
{
	g_autoptr(LrgAutoRig)  rig = lrg_auto_rig_new (LRG_RIG_TEMPLATE_BIRD);
	g_autoptr(LrgMeshData) mesh = shape_body (duck, N (duck), 0.014f, 0.05f);
	g_autoptr(LrgMeshData) bent = NULL;
	g_autoptr(LrgSkeleton) skeleton = NULL;
	g_autoptr(GError)      error = NULL;

	skeleton = lrg_auto_rig_rig (rig, mesh, &error);
	g_assert_no_error (error);
	show (mesh, skeleton, from_side, "rig-duck");
	assert_joints_inside (skeleton, mesh);
	assert_bone_near (skeleton, "head", 0.0f, 0.55f, 0.28f, 0.07f);
	assert_bone_near (skeleton, "tail", 0.0f, 0.26f, -0.3f, 0.1f);
	assert_weights_sound (mesh, 17);
	turn_bone (skeleton, "neck", 0.0f, 1.0f, 0.0f, 50.0f);
	turn_bone (skeleton, "head", 1.0f, 0.0f, 0.0f, 25.0f);
	turn_bone (skeleton, "tail", 1.0f, 0.0f, 0.0f, 25.0f);
	bent = lrg_mesh_data_new_posed (mesh, skeleton, &error);
	g_assert_no_error (error);
	show (bent, skeleton, from_side, "rig-duck-bent");
	g_test_message ("duck: worst stretch %.2f", worst_stretch (mesh, bent));
	g_assert_cmpfloat (worst_stretch (mesh, bent), <, 2.0f);
}

/* Posed normals are those of the posed surface, also with uneven scale. */
static void
test_posed_normals (void)
{
	g_autoptr(LrgMeshData) mesh = shape_sphere (24, 36, 1.0f);
	g_autoptr(LrgMeshData) posed = NULL;
	g_autoptr(LrgSkeleton) skeleton = lrg_skeleton_new ();
	g_autoptr(LrgBone)     bone = lrg_bone_new ("root", 0);
	g_autoptr(GError)      error = NULL;
	LrgBonePose            pose;
	const gfloat           axis[3] = { 0.6f, 0.0f, 0.8f };
	const guint16          joints[4] = { 0, 0, 0, 0 };
	const gfloat           weights[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
	const gfloat          *n;
	const gfloat          *was;
	gfloat                 q[4];
	guint                  i;

	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
		lrg_mesh_data_set_vertex_skin (mesh, i, joints, weights);
	lrg_skeleton_add_bone (skeleton, bone);
	lrg_math3d_quat_from_axis_angle (axis, 1.1f, q);
	lrg_bone_pose_set_identity (&pose);
	lrg_bone_pose_set_rotation (&pose, q[0], q[1], q[2], q[3]);
	lrg_bone_pose_set_scale (&pose, 1.0f, 3.0f, 0.5f);
	lrg_bone_set_local_pose (bone, &pose);
	posed = lrg_mesh_data_new_posed (mesh, skeleton, &error);
	g_assert_no_error (error);
	n = lrg_mesh_data_get_normals (posed, NULL);
	was = lrg_mesh_data_get_normals (mesh, NULL);
	for (i = 0; i < lrg_mesh_data_get_n_vertices (mesh); i++)
	{
		gfloat expected[3];
		gfloat turned[3];

		expected[0] = was[i * 3];
		expected[1] = was[i * 3 + 1] / 3.0f;
		expected[2] = was[i * 3 + 2] / 0.5f;
		shape_normalize (expected);
		lrg_math3d_quat_rotate_vector (q, expected, turned);
		g_assert_cmpfloat (n[i * 3] * turned[0] + n[i * 3 + 1] * turned[1] + n[i * 3 + 2] * turned[2], >,
		                   0.9999f);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/auto-rig/settings", test_settings);
	g_test_add_func ("/auto-rig/errors", test_errors);
	g_test_add_func ("/auto-rig/biped/t-pose", test_biped_t_pose);
	g_test_add_func ("/auto-rig/biped/a-pose", test_biped_a_pose);
	g_test_add_func ("/auto-rig/biped/markers", test_markers);
	g_test_add_func ("/auto-rig/biped/forward", test_forward);
	g_test_add_func ("/auto-rig/seams-holes-parts", test_seams_holes_parts);
	g_test_add_func ("/auto-rig/distance-through-body", test_distance_through_body);
	g_test_add_func ("/auto-rig/quadruped", test_quadruped);
	g_test_add_func ("/auto-rig/bird", test_bird);
	g_test_add_func ("/auto-rig/duck", test_duck);
	g_test_add_func ("/auto-rig/posed-normals", test_posed_normals);

	g_test_add_func ("/auto-rig/biped/hanging", test_biped_hanging);
	g_test_add_func ("/auto-rig/hostile", test_hostile);
	g_test_add_func ("/auto-rig/many-bones", test_many_bones);
	g_test_add_func ("/auto-rig/scale", test_scale);
	g_test_add_func ("/auto-rig/moved-before-bind", test_moved_before_bind);

	return g_test_run ();
}
