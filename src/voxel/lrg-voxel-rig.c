/* lrg-voxel-rig.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel model rigging: name binding, automatic bone layers and skinned
 * mesh building. Bind space is model space: model voxel units times the
 * model's voxel size.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>

#include "lrg-voxel-rig.h"
#include "lrg-voxel-private.h"
#include "../animation/lrg-bone.h"
#include "../animation/lrg-bone-pose.h"
#include "../lrg-log.h"

struct _LrgVoxelRig
{
	GObject        parent_instance;

	LrgVoxelModel *model;
	LrgSkeleton   *skeleton;
	LrgBoneMap    *map;
	GArray        *part_bones;   /* gint per part */
	gboolean       smooth;
};

G_DEFINE_FINAL_TYPE (LrgVoxelRig, lrg_voxel_rig, G_TYPE_OBJECT)

static void
lrg_voxel_rig_finalize (GObject *object)
{
	LrgVoxelRig *self = LRG_VOXEL_RIG (object);

	g_clear_object (&self->model);
	g_clear_object (&self->skeleton);
	g_clear_object (&self->map);
	g_array_unref (self->part_bones);

	G_OBJECT_CLASS (lrg_voxel_rig_parent_class)->finalize (object);
}

static void
lrg_voxel_rig_class_init (LrgVoxelRigClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_rig_finalize;
}

static void
lrg_voxel_rig_init (LrgVoxelRig *self)
{
	self->map = lrg_bone_map_new ();
	self->part_bones = g_array_new (FALSE, TRUE, sizeof (gint));
}

/* ==========================================================================
 * Skeleton from parts
 * ========================================================================== */

LrgSkeleton *
lrg_voxel_rig_build_skeleton (LrgVoxelModel *model)
{
	LrgSkeleton *sk;
	gfloat       s;
	guint        n;
	guint        i;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (model), NULL);

	n = lrg_voxel_model_get_part_count (model);
	if (n == 0 || n > LRG_SKINNED_MESH_MAX_BONES)
		return NULL;
	s = lrg_voxel_model_get_voxel_size (model);
	sk = lrg_skeleton_new ();
	for (i = 0; i < n; i++)
	{
		const gchar *name = lrg_voxel_model_get_part_bone (model, i);
		gint         parent = lrg_voxel_model_get_part_parent (model, i);
		gfloat       piv[3];
		gfloat       ppiv[3] = { 0.0f, 0.0f, 0.0f };
		g_autoptr(LrgBone)     bone = NULL;
		g_autoptr(LrgBonePose) pose = NULL;

		if (name == NULL)
			name = lrg_voxel_model_get_part_name (model, i);
		lrg_voxel_model_get_part_pivot (model, i, piv);
		if (parent >= 0)
			lrg_voxel_model_get_part_pivot (model, (guint) parent, ppiv);
		bone = lrg_bone_new (name, (gint) i);
		lrg_bone_set_parent_index (bone, parent);
		/* rest translation relative to the parent's joint, no rotation */
		pose = lrg_bone_pose_new_with_values ((piv[0] - ppiv[0]) * s, (piv[1] - ppiv[1]) * s, (piv[2] - ppiv[2]) * s,
		                                      0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 1.0f);
		lrg_bone_set_bind_pose (bone, pose);
		lrg_bone_set_local_pose (bone, pose);
		/* length: to the first child's joint (IK chains measure with it) */
		{
			guint k;

			for (k = 0; k < n; k++)
				if (lrg_voxel_model_get_part_parent (model, k) == (gint) i)
				{
					gfloat c[3];

					lrg_voxel_model_get_part_pivot (model, k, c);
					lrg_bone_set_length (bone, sqrtf ((c[0] - piv[0]) * (c[0] - piv[0]) +
					                                  (c[1] - piv[1]) * (c[1] - piv[1]) +
					                                  (c[2] - piv[2]) * (c[2] - piv[2])) * s);
					break;
				}
		}
		lrg_skeleton_add_bone (sk, bone);
	}
	lrg_skeleton_compute_inverse_bind_matrices (sk);
	lrg_skeleton_calculate_world_poses (sk);
	return sk;
}

/* ==========================================================================
 * Binding
 * ========================================================================== */

LrgVoxelRig *
lrg_voxel_rig_new (LrgVoxelModel *model,
                   LrgSkeleton   *skeleton)
{
	LrgVoxelRig *self;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (model), NULL);
	g_return_val_if_fail (LRG_IS_SKELETON (skeleton), NULL);

	self = g_object_new (LRG_TYPE_VOXEL_RIG, NULL);
	self->model = g_object_ref (model);
	self->skeleton = g_object_ref (skeleton);
	lrg_voxel_rig_bind (self);
	return self;
}

LrgVoxelModel *
lrg_voxel_rig_get_model (LrgVoxelRig *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RIG (self), NULL);
	return self->model;
}

LrgSkeleton *
lrg_voxel_rig_get_skeleton (LrgVoxelRig *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RIG (self), NULL);
	return self->skeleton;
}

void
lrg_voxel_rig_set_bone_map (LrgVoxelRig *self,
                            LrgBoneMap  *map)
{
	g_return_if_fail (LRG_IS_VOXEL_RIG (self));

	g_clear_object (&self->map);
	self->map = (map != NULL) ? g_object_ref (map) : lrg_bone_map_new ();
}

/* find_bone:
 * The skeleton bone a part name maps to, or -1. */
static gint
find_bone (LrgVoxelRig *self,
           const gchar *name)
{
	g_autofree gchar *want = NULL;
	const gchar *explicit_target;
	guint n;
	guint b;

	if (name == NULL)
		return -1;
	n = lrg_skeleton_get_bone_count (self->skeleton);
	/* an explicit pair names the bone directly */
	explicit_target = lrg_bone_map_get_target (self->map, name);
	if (explicit_target != NULL)
	{
		for (b = 0; b < n; b++)
		{
			LrgBone *bone = lrg_skeleton_get_bone (self->skeleton, (gint) b);

			if (bone != NULL && g_strcmp0 (lrg_bone_get_name (bone), explicit_target) == 0)
				return (gint) b;
		}
	}
	/* otherwise canonical names, lowest index first */
	want = lrg_bone_map_normalize_name (self->map, name);
	for (b = 0; b < n; b++)
	{
		LrgBone          *bone = lrg_skeleton_get_bone (self->skeleton, (gint) b);
		g_autofree gchar *have = NULL;

		if (bone == NULL)
			continue;
		have = lrg_bone_map_normalize_name (self->map, lrg_bone_get_name (bone));
		if (g_strcmp0 (have, want) == 0)
			return (gint) b;
	}
	return -1;
}

guint
lrg_voxel_rig_bind (LrgVoxelRig *self)
{
	guint n;
	guint i;
	guint matched = 0;
	guint pass;

	g_return_val_if_fail (LRG_IS_VOXEL_RIG (self), 0);

	n = lrg_voxel_model_get_part_count (self->model);
	g_array_set_size (self->part_bones, n);
	for (i = 0; i < n; i++)
	{
		gint b = find_bone (self, lrg_voxel_model_get_part_bone (self->model, i));

		if (b < 0)
			b = find_bone (self, lrg_voxel_model_get_part_name (self->model, i));
		if (b >= 0)
			matched++;
		g_array_index (self->part_bones, gint, i) = b;
	}
	/* unmatched parts inherit their parent's bone (repeat for chains) */
	for (pass = 0; pass < n; pass++)
	{
		gboolean changed = FALSE;

		for (i = 0; i < n; i++)
		{
			gint parent = lrg_voxel_model_get_part_parent (self->model, i);

			if (g_array_index (self->part_bones, gint, i) < 0 && parent >= 0 &&
			    g_array_index (self->part_bones, gint, parent) >= 0)
			{
				g_array_index (self->part_bones, gint, i) = g_array_index (self->part_bones, gint, parent);
				changed = TRUE;
			}
		}
		if (!changed)
			break;
	}
	for (i = 0; i < n; i++)
		if (g_array_index (self->part_bones, gint, i) < 0)
			g_array_index (self->part_bones, gint, i) = 0;
	return matched;
}

gint
lrg_voxel_rig_get_part_bone (LrgVoxelRig *self,
                             guint        part)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RIG (self), -1);
	if (part >= self->part_bones->len)
		return -1;
	return g_array_index (self->part_bones, gint, part);
}

gboolean
lrg_voxel_rig_set_part_bone (LrgVoxelRig *self,
                             guint        part,
                             guint        bone)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RIG (self), FALSE);
	if (part >= self->part_bones->len || bone >= lrg_skeleton_get_bone_count (self->skeleton))
		return FALSE;
	g_array_index (self->part_bones, gint, part) = (gint) bone;
	return TRUE;
}

void
lrg_voxel_rig_set_smooth_joints (LrgVoxelRig *self,
                                 gboolean     smooth)
{
	g_return_if_fail (LRG_IS_VOXEL_RIG (self));
	self->smooth = smooth;
}

gboolean
lrg_voxel_rig_get_smooth_joints (LrgVoxelRig *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_RIG (self), FALSE);
	return self->smooth;
}

/* ==========================================================================
 * Automatic bone layers
 * ========================================================================== */

/* segment_dist2:
 * Squared distance from @p to the segment @a..@b. */
static gfloat
segment_dist2 (const gfloat *p,
               const gfloat *a,
               const gfloat *b)
{
	gfloat ab[3];
	gfloat ap[3];
	gfloat t;
	gfloat len2;
	gfloat d[3];
	guint  i;

	for (i = 0; i < 3; i++)
	{
		ab[i] = b[i] - a[i];
		ap[i] = p[i] - a[i];
	}
	len2 = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
	t = (len2 > 1e-12f) ? CLAMP ((ap[0] * ab[0] + ap[1] * ab[1] + ap[2] * ab[2]) / len2, 0.0f, 1.0f) : 0.0f;
	for (i = 0; i < 3; i++)
		d[i] = ap[i] - ab[i] * t;
	return d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
}

guint
lrg_voxel_rig_auto_assign (LrgVoxelRig *self,
                           gint         part)
{
	g_autofree LrgBonePose *rest = NULL;
	g_autofree gfloat      *joint = NULL;
	g_autofree gint        *parent = NULL;
	guint  nb;
	guint  np;
	guint  first;
	guint  last;
	guint  p;
	guint  b;
	guint  assigned = 0;
	gfloat s;

	g_return_val_if_fail (LRG_IS_VOXEL_RIG (self), 0);

	nb = lrg_skeleton_get_bone_count (self->skeleton);
	np = lrg_voxel_model_get_part_count (self->model);
	if (nb == 0 || nb > 255 || (part >= 0 && (guint) part >= np))
		return 0;

	/* rest joint positions in model voxel units */
	rest = g_new0 (LrgBonePose, nb);
	if (!lrg_skeleton_compute_bind_world_poses (self->skeleton, rest, nb))
		return 0;
	s = lrg_voxel_model_get_voxel_size (self->model);
	joint = g_new (gfloat, nb * 3);
	parent = g_new (gint, nb);
	for (b = 0; b < nb; b++)
	{
		LrgBone *bone = lrg_skeleton_get_bone (self->skeleton, (gint) b);

		joint[b * 3] = rest[b].position_x / s;
		joint[b * 3 + 1] = rest[b].position_y / s;
		joint[b * 3 + 2] = rest[b].position_z / s;
		parent[b] = (bone != NULL) ? lrg_bone_get_parent_index (bone) : -1;
	}

	first = (part >= 0) ? (guint) part : 0;
	last = (part >= 0) ? (guint) part + 1 : np;
	for (p = first; p < last; p++)
	{
		LrgVoxelVolume   *v = lrg_voxel_model_get_part_volume (self->model, p, 0);
		const guint16    *ids = lrg_voxel_volume_get_data (v, NULL);
		g_autofree guint8 *layer = NULL;
		gint  off[3];
		guint sx;
		guint sy;
		guint sz;
		guint x;
		guint y;
		guint z;

		lrg_voxel_volume_get_size (v, &sx, &sy, &sz);
		lrg_voxel_model_get_part_offset (self->model, p, off);
		layer = g_malloc ((gsize) sx * sy * sz);
		memset (layer, LRG_VOXEL_MODEL_NO_BONE, (gsize) sx * sy * sz);
		for (z = 0; z < sz; z++)
			for (y = 0; y < sy; y++)
				for (x = 0; x < sx; x++)
				{
					gsize  c = x + (gsize) sx * (y + (gsize) sy * z);
					gfloat pt[3];
					gfloat best = G_MAXFLOAT;
					guint  best_b = 0;

					if (ids[c] == 0)
						continue;
					pt[0] = (gfloat) off[0] + (gfloat) x + 0.5f;
					pt[1] = (gfloat) off[1] + (gfloat) y + 0.5f;
					pt[2] = (gfloat) off[2] + (gfloat) z + 0.5f;
					/* every bone: segments to its children, or its joint alone */
					for (b = 0; b < nb; b++)
					{
						gboolean has_child = FALSE;
						gfloat   d;
						guint    k;

						for (k = 0; k < nb; k++)
							if (parent[k] == (gint) b)
							{
								has_child = TRUE;
								d = segment_dist2 (pt, joint + b * 3, joint + k * 3);
								if (d < best)
								{
									best = d;
									best_b = b;
								}
							}
						if (!has_child)
						{
							d = segment_dist2 (pt, joint + b * 3, joint + b * 3);
							if (d < best)
							{
								best = d;
								best_b = b;
							}
						}
					}
					layer[c] = (guint8) best_b;
					assigned++;
				}
		lrg_voxel_model_set_part_bone_layer (self->model, p, layer, (gsize) sx * sy * sz);
	}
	return assigned;
}

/* ==========================================================================
 * Skinned mesh
 * ========================================================================== */

typedef struct
{
	GArray *pos;     /* gfloat x3 */
	GArray *nrm;     /* gfloat x3 */
	GArray *uv;      /* gfloat x2 */
	GArray *col;     /* guint8 x4 */
	GArray *bones;   /* guint8 x4 */
	GArray *weights; /* gfloat x4 */
	GArray *idx;     /* guint32 */
} Build;

/* cell_bone:
 * The bone of a part's cell (the part's bone where the layer has none),
 * or -1 for air and cells outside the volume. */
static gint
cell_bone (const guint16 *ids,
           const guint8  *layer,
           guint          sx,
           guint          sy,
           guint          sz,
           gint           x,
           gint           y,
           gint           z,
           gint           part_bone)
{
	gsize c;

	if (x < 0 || y < 0 || z < 0 || (guint) x >= sx || (guint) y >= sy || (guint) z >= sz)
		return -1;
	c = (gsize) x + (gsize) sx * ((gsize) y + (gsize) sy * (gsize) z);
	if (ids[c] == 0)
		return -1;
	if (layer == NULL || layer[c] == LRG_VOXEL_MODEL_NO_BONE)
		return part_bone;
	return layer[c];
}

/* append_mesh:
 * Adds a mesh of one bone's voxels (volume units) to the build, moved
 * into model space; @smooth_layer blends vertices on bone boundaries. */
static void
append_mesh (Build            *bd,
             LrgVoxelMeshData *m,
             const gint       *off,
             gfloat            s,
             guint             bone,
             const guint16    *ids,
             const guint8     *layer,
             guint             sx,
             guint             sy,
             guint             sz,
             gint              part_bone,
             gboolean          smooth)
{
	const gfloat  *p = lrg_voxel_mesh_data_get_positions (m, NULL);
	const gfloat  *n = lrg_voxel_mesh_data_get_normals (m, NULL);
	const gfloat  *t = lrg_voxel_mesh_data_get_texcoords (m, NULL);
	const guint8  *c = lrg_voxel_mesh_data_get_colors (m, NULL);
	const guint32 *ix;
	guint nv = lrg_voxel_mesh_data_get_vertex_count (m);
	guint ni = 0;
	guint base = bd->pos->len / 3;
	guint v;
	guint k;

	ix = lrg_voxel_mesh_data_get_indices (m, &ni);
	for (v = 0; v < nv; v++)
	{
		gfloat  q[3];
		guint8  bi[4] = { (guint8) bone, 0, 0, 0 };
		gfloat  bw[4] = { 1.0f, 0.0f, 0.0f, 0.0f };

		for (k = 0; k < 3; k++)
			q[k] = ((gfloat) off[k] + p[v * 3 + k]) * s;
		g_array_append_vals (bd->pos, q, 3);
		g_array_append_vals (bd->nrm, n + v * 3, 3);
		g_array_append_vals (bd->uv, t + v * 2, 2);
		g_array_append_vals (bd->col, c + v * 4, 4);

		if (smooth && layer != NULL)
		{
			/* the eight cells meeting at this (integer) corner vote */
			gint   cx = (gint) lrintf (p[v * 3]);
			gint   cy = (gint) lrintf (p[v * 3 + 1]);
			gint   cz = (gint) lrintf (p[v * 3 + 2]);
			gint   votes_bone[8];
			guint  votes_n[8];
			guint  nvotes = 0;
			guint  total = 0;
			gint   dx;
			gint   dy;
			gint   dz;
			guint  slot;

			for (dz = -1; dz <= 0; dz++)
				for (dy = -1; dy <= 0; dy++)
					for (dx = -1; dx <= 0; dx++)
					{
						gint  b = cell_bone (ids, layer, sx, sy, sz, cx + dx, cy + dy, cz + dz, part_bone);
						guint j;

						if (b < 0)
							continue;
						for (j = 0; j < nvotes && votes_bone[j] != b; j++)
							;
						if (j == nvotes)
						{
							votes_bone[nvotes] = b;
							votes_n[nvotes++] = 0;
						}
						votes_n[j]++;
						total++;
					}
			/* the four most voted, ties to the lower bone; the mesh's own
			 * bone always takes part */
			if (total > 0)
			{
				for (slot = 0; slot < 4 && slot < nvotes; slot++)
				{
					guint best = slot;
					guint j;

					for (j = slot + 1; j < nvotes; j++)
						if (votes_n[j] > votes_n[best] ||
						    (votes_n[j] == votes_n[best] && votes_bone[j] < votes_bone[best]))
							best = j;
					if (best != slot)
					{
						gint  tb = votes_bone[slot];
						guint tn = votes_n[slot];

						votes_bone[slot] = votes_bone[best];
						votes_n[slot] = votes_n[best];
						votes_bone[best] = tb;
						votes_n[best] = tn;
					}
					bi[slot] = (guint8) votes_bone[slot];
					bw[slot] = (gfloat) votes_n[slot];
				}
			}
		}
		g_array_append_vals (bd->bones, bi, 4);
		g_array_append_vals (bd->weights, bw, 4);
	}
	for (k = 0; k < ni; k++)
	{
		guint32 i = ix[k] + base;

		g_array_append_val (bd->idx, i);
	}
}

LrgSkinnedMesh *
lrg_voxel_rig_build_skinned_mesh (LrgVoxelRig  *self,
                                  guint         frame,
                                  GError      **error)
{
	g_autoptr(LrgVoxelMesher)  mesher = NULL;
	g_autoptr(LrgSkinnedMesh)  mesh = NULL;
	Build  bd;
	guint  nb;
	guint  np;
	guint  p;
	gfloat s;
	gboolean ok;

	g_return_val_if_fail (LRG_IS_VOXEL_RIG (self), NULL);

	nb = lrg_skeleton_get_bone_count (self->skeleton);
	if (nb == 0 || nb > LRG_SKINNED_MESH_MAX_BONES)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		             "voxel rig: the skeleton has %u bones (1..%u)", nb, LRG_SKINNED_MESH_MAX_BONES);
		return NULL;
	}
	if (self->part_bones->len != lrg_voxel_model_get_part_count (self->model))
		lrg_voxel_rig_bind (self);

	mesher = lrg_voxel_mesher_new (lrg_voxel_model_get_registry (self->model));
	s = lrg_voxel_model_get_voxel_size (self->model);
	np = lrg_voxel_model_get_part_count (self->model);
	bd.pos = g_array_new (FALSE, FALSE, sizeof (gfloat));
	bd.nrm = g_array_new (FALSE, FALSE, sizeof (gfloat));
	bd.uv = g_array_new (FALSE, FALSE, sizeof (gfloat));
	bd.col = g_array_new (FALSE, FALSE, sizeof (guint8));
	bd.bones = g_array_new (FALSE, FALSE, sizeof (guint8));
	bd.weights = g_array_new (FALSE, FALSE, sizeof (gfloat));
	bd.idx = g_array_new (FALSE, FALSE, sizeof (guint32));

	/* --- per part, per bone present: mask, mesh, append --- */
	for (p = 0; p < np; p++)
	{
		LrgVoxelVolume *v = lrg_voxel_model_get_part_volume (self->model, p, frame);
		const guint16  *ids = lrg_voxel_volume_get_data (v, NULL);
		const guint8   *layer = NULL;
		gsize           layer_len = 0;
		gint            part_bone = g_array_index (self->part_bones, gint, p);
		gboolean        present[256];
		gint            off[3];
		guint           sx;
		guint           sy;
		guint           sz;
		gsize           cells;
		gsize           c;
		guint           b;

		lrg_voxel_volume_get_size (v, &sx, &sy, &sz);
		lrg_voxel_model_get_part_offset (self->model, p, off);
		cells = (gsize) sx * sy * sz;
		/* the layer describes frame 0; other frames of the same size use it */
		layer = lrg_voxel_model_get_part_bone_layer (self->model, p, &layer_len);
		if (layer != NULL && layer_len != cells)
			layer = NULL;
		memset (present, 0, sizeof present);
		for (c = 0; c < cells; c++)
			if (ids[c] != 0)
			{
				gint cb = (layer == NULL || layer[c] == LRG_VOXEL_MODEL_NO_BONE) ? part_bone : layer[c];

				present[CLAMP (cb, 0, 255)] = TRUE;
			}
		for (b = 0; b < 256; b++)
		{
			g_autoptr(LrgVoxelVolume)   masked = NULL;
			g_autoptr(LrgVoxelMeshData) o = NULL;
			g_autoptr(LrgVoxelMeshData) t = NULL;
			guint16 *mids;

			if (!present[b])
				continue;
			if (b >= nb)
			{
				g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
				             "voxel rig: part %u uses bone %u of %u", p, b, nb);
				goto fail;
			}
			masked = lrg_voxel_volume_copy (v);
			mids = lrg_voxel_volume_get_data (masked, NULL);
			for (c = 0; c < cells; c++)
			{
				gint cb = (layer == NULL || layer[c] == LRG_VOXEL_MODEL_NO_BONE) ? part_bone : layer[c];

				if (cb != (gint) b)
					mids[c] = 0;
			}
			o = lrg_voxel_mesh_data_new ();
			t = lrg_voxel_mesh_data_new ();
			if (!lrg_voxel_mesher_mesh_volume (mesher, masked, o, t))
			{
				g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
				             "voxel rig: part %u is too large to mesh", p);
				goto fail;
			}
			append_mesh (&bd, o, off, s, b, ids, layer, sx, sy, sz, part_bone, self->smooth);
			append_mesh (&bd, t, off, s, b, ids, layer, sx, sy, sz, part_bone, self->smooth);
		}
	}
	if (bd.pos->len / 3 > 65535)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_INVALID_ARGUMENT,
		             "voxel rig: %u vertices (a skinned mesh holds 65535)", bd.pos->len / 3);
		goto fail;
	}

	/* --- the skinned mesh --- */
	mesh = lrg_skinned_mesh_new (nb);
	ok = lrg_skinned_mesh_set_geometry (mesh, bd.pos->len / 3, (const gfloat *) bd.pos->data,
	                                    (const gfloat *) bd.nrm->data, (const gfloat *) bd.uv->data,
	                                    (const guint8 *) bd.col->data, (const guint8 *) bd.bones->data,
	                                    (const gfloat *) bd.weights->data, bd.idx->len,
	                                    (const guint32 *) bd.idx->data, error);
	if (!ok)
		goto fail;
	if (lrg_skeleton_get_inverse_bind_matrix (self->skeleton, 0) == NULL)
		lrg_skeleton_compute_inverse_bind_matrices (self->skeleton);
	lrg_skinned_mesh_set_inverse_binds_from_skeleton (mesh, self->skeleton);

	g_array_unref (bd.pos);
	g_array_unref (bd.nrm);
	g_array_unref (bd.uv);
	g_array_unref (bd.col);
	g_array_unref (bd.bones);
	g_array_unref (bd.weights);
	g_array_unref (bd.idx);
	return g_steal_pointer (&mesh);

fail:
	g_array_unref (bd.pos);
	g_array_unref (bd.nrm);
	g_array_unref (bd.uv);
	g_array_unref (bd.col);
	g_array_unref (bd.bones);
	g_array_unref (bd.weights);
	g_array_unref (bd.idx);
	return NULL;
}
