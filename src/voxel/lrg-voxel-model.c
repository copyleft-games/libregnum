/* lrg-voxel-model.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel art models: parts, frames, bone layers, meshing and the native
 * .rvoxel format. The .vox and .qb codecs live in lrg-voxel-vox.c and
 * lrg-voxel-qb.c.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-voxel-model.h"
#include "lrg-voxel-vox.h"
#include "lrg-voxel-qb.h"
#include "lrg-voxel-private.h"
#include "lrg-voxel-yaml-private.h"
#include "../lrg-log.h"

/* "LVMB": the .rvoxel sidecar's magic */
#define RVOXEL_BODY_MAGIC   (0x424d564cu)
#define RVOXEL_BODY_VERSION (1u)
#define RVOXEL_VERSION      (1)

typedef struct
{
	gchar     *name;
	gchar     *bone;
	gint       parent;
	gint       offset[3];
	gfloat     pivot[3];
	GPtrArray *frames;      /* LrgVoxelVolume, at least one */
	guint8    *bone_layer;  /* frame 0 cell count, or NULL */
	gsize      layer_len;
} ModelPart;

struct _LrgVoxelModel
{
	GObject                parent_instance;

	gchar                 *name;
	LrgVoxelPalette       *palette;
	LrgVoxelBlockRegistry *registry;    /* cache built from the palette */
	guint64                registry_sum; /* palette checksum it was built from */
	gfloat                 voxel_size;
	GPtrArray             *parts;       /* ModelPart */
};

G_DEFINE_FINAL_TYPE (LrgVoxelModel, lrg_voxel_model, G_TYPE_OBJECT)

/* ==========================================================================
 * Parts
 * ========================================================================== */

static void
model_part_free (gpointer data)
{
	ModelPart *p = data;

	g_free (p->name);
	g_free (p->bone);
	g_ptr_array_unref (p->frames);
	g_free (p->bone_layer);
	g_free (p);
}

/* volume_cells:
 * Cell count of @v. */
static gsize
volume_cells (LrgVoxelVolume *v)
{
	guint sx;
	guint sy;
	guint sz;

	lrg_voxel_volume_get_size (v, &sx, &sy, &sz);
	return (gsize) sx * sy * sz;
}

static ModelPart *
get_part (LrgVoxelModel *self,
          guint          part)
{
	if (part >= self->parts->len)
		return NULL;
	return g_ptr_array_index (self->parts, part);
}

/* part_frame:
 * The part's volume at @frame; frames past the last repeat the last. */
static LrgVoxelVolume *
part_frame (ModelPart *p,
            guint      frame)
{
	if (frame >= p->frames->len)
		frame = p->frames->len - 1;
	return g_ptr_array_index (p->frames, frame);
}

/* ==========================================================================
 * GObject
 * ========================================================================== */

static void
lrg_voxel_model_finalize (GObject *object)
{
	LrgVoxelModel *self = LRG_VOXEL_MODEL (object);

	g_free (self->name);
	g_clear_object (&self->palette);
	g_clear_object (&self->registry);
	g_ptr_array_unref (self->parts);

	G_OBJECT_CLASS (lrg_voxel_model_parent_class)->finalize (object);
}

static void
lrg_voxel_model_class_init (LrgVoxelModelClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->finalize = lrg_voxel_model_finalize;
}

static void
lrg_voxel_model_init (LrgVoxelModel *self)
{
	self->palette = lrg_voxel_palette_new ();
	self->voxel_size = 1.0f / 16.0f;
	self->parts = g_ptr_array_new_with_free_func (model_part_free);
}

LrgVoxelModel *
lrg_voxel_model_new (void)
{
	return g_object_new (LRG_TYPE_VOXEL_MODEL, NULL);
}

LrgVoxelModel *
lrg_voxel_model_copy (LrgVoxelModel *self)
{
	LrgVoxelModel *copy;
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);

	copy = lrg_voxel_model_new ();
	copy->name = g_strdup (self->name);
	g_clear_object (&copy->palette);
	copy->palette = lrg_voxel_palette_copy (self->palette);
	copy->voxel_size = self->voxel_size;
	for (i = 0; i < self->parts->len; i++)
	{
		ModelPart *src = g_ptr_array_index (self->parts, i);
		ModelPart *dst = g_new0 (ModelPart, 1);
		guint f;

		dst->name = g_strdup (src->name);
		dst->bone = g_strdup (src->bone);
		dst->parent = src->parent;
		memcpy (dst->offset, src->offset, sizeof dst->offset);
		memcpy (dst->pivot, src->pivot, sizeof dst->pivot);
		dst->frames = g_ptr_array_new_with_free_func (g_object_unref);
		for (f = 0; f < src->frames->len; f++)
			g_ptr_array_add (dst->frames, lrg_voxel_volume_copy (g_ptr_array_index (src->frames, f)));
		if (src->bone_layer != NULL)
			dst->bone_layer = g_memdup2 (src->bone_layer, src->layer_len);
		dst->layer_len = src->layer_len;
		g_ptr_array_add (copy->parts, dst);
	}
	return copy;
}

const gchar *
lrg_voxel_model_get_name (LrgVoxelModel *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);
	return self->name;
}

void
lrg_voxel_model_set_name (LrgVoxelModel *self,
                          const gchar   *name)
{
	g_return_if_fail (LRG_IS_VOXEL_MODEL (self));
	g_free (self->name);
	self->name = g_strdup (name);
}

LrgVoxelPalette *
lrg_voxel_model_get_palette (LrgVoxelModel *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);
	return self->palette;
}

void
lrg_voxel_model_set_palette (LrgVoxelModel   *self,
                             LrgVoxelPalette *palette)
{
	g_return_if_fail (LRG_IS_VOXEL_MODEL (self));
	g_return_if_fail (LRG_IS_VOXEL_PALETTE (palette));
	g_set_object (&self->palette, palette);
	g_clear_object (&self->registry);
}

gfloat
lrg_voxel_model_get_voxel_size (LrgVoxelModel *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), 1.0f);
	return self->voxel_size;
}

void
lrg_voxel_model_set_voxel_size (LrgVoxelModel *self,
                                gfloat         size)
{
	g_return_if_fail (LRG_IS_VOXEL_MODEL (self));
	g_return_if_fail (size > 0.0f && isfinite (size));
	self->voxel_size = size;
}

gint
lrg_voxel_model_add_part (LrgVoxelModel  *self,
                          const gchar    *name,
                          LrgVoxelVolume *volume,
                          gint            offset_x,
                          gint            offset_y,
                          gint            offset_z)
{
	ModelPart *p;
	guint sx;
	guint sy;
	guint sz;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), -1);
	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (volume), -1);

	if (self->parts->len >= LRG_VOXEL_MODEL_MAX_PARTS)
		return -1;

	lrg_voxel_volume_get_size (volume, &sx, &sy, &sz);
	p = g_new0 (ModelPart, 1);
	p->name = (name != NULL) ? g_strdup (name) : g_strdup_printf ("part-%u", self->parts->len);
	p->parent = -1;
	p->offset[0] = offset_x;
	p->offset[1] = offset_y;
	p->offset[2] = offset_z;
	/* pivot at the volume's centre */
	p->pivot[0] = (gfloat) offset_x + (gfloat) sx * 0.5f;
	p->pivot[1] = (gfloat) offset_y + (gfloat) sy * 0.5f;
	p->pivot[2] = (gfloat) offset_z + (gfloat) sz * 0.5f;
	p->frames = g_ptr_array_new_with_free_func (g_object_unref);
	g_ptr_array_add (p->frames, g_object_ref (volume));
	g_ptr_array_add (self->parts, p);
	return (gint) self->parts->len - 1;
}

gboolean
lrg_voxel_model_remove_part (LrgVoxelModel *self,
                             guint          part)
{
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), FALSE);

	if (part >= self->parts->len)
		return FALSE;
	g_ptr_array_remove_index (self->parts, part);
	/* children of the removed part become roots; later indices shift */
	for (i = 0; i < self->parts->len; i++)
	{
		ModelPart *p = g_ptr_array_index (self->parts, i);

		if (p->parent == (gint) part)
			p->parent = -1;
		else if (p->parent > (gint) part)
			p->parent--;
	}
	return TRUE;
}

guint
lrg_voxel_model_get_part_count (LrgVoxelModel *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), 0);
	return self->parts->len;
}

gint
lrg_voxel_model_find_part (LrgVoxelModel *self,
                           const gchar   *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), -1);
	g_return_val_if_fail (name != NULL, -1);

	for (i = 0; i < self->parts->len; i++)
	{
		ModelPart *p = g_ptr_array_index (self->parts, i);

		if (g_strcmp0 (p->name, name) == 0)
			return (gint) i;
	}
	return -1;
}

const gchar *
lrg_voxel_model_get_part_name (LrgVoxelModel *self,
                               guint          part)
{
	ModelPart *p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);
	p = get_part (self, part);
	return (p != NULL) ? p->name : NULL;
}

void
lrg_voxel_model_set_part_name (LrgVoxelModel *self,
                               guint          part,
                               const gchar   *name)
{
	ModelPart *p;

	g_return_if_fail (LRG_IS_VOXEL_MODEL (self));
	g_return_if_fail (name != NULL);
	p = get_part (self, part);
	g_return_if_fail (p != NULL);
	g_free (p->name);
	p->name = g_strdup (name);
}

LrgVoxelVolume *
lrg_voxel_model_get_part_volume (LrgVoxelModel *self,
                                 guint          part,
                                 guint          frame)
{
	ModelPart *p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);
	p = get_part (self, part);
	return (p != NULL) ? part_frame (p, frame) : NULL;
}

gboolean
lrg_voxel_model_set_part_volume (LrgVoxelModel  *self,
                                 guint           part,
                                 guint           frame,
                                 LrgVoxelVolume *volume)
{
	ModelPart *p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), FALSE);
	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (volume), FALSE);

	p = get_part (self, part);
	if (p == NULL || frame >= p->frames->len)
		return FALSE;
	/* a frame-0 size change invalidates the bone layer */
	if (frame == 0 && volume_cells (volume) != volume_cells (g_ptr_array_index (p->frames, 0)))
	{
		g_clear_pointer (&p->bone_layer, g_free);
		p->layer_len = 0;
	}
	g_object_ref (volume);
	g_object_unref (g_ptr_array_index (p->frames, frame));
	g_ptr_array_index (p->frames, frame) = volume;
	return TRUE;
}

gint
lrg_voxel_model_add_part_frame (LrgVoxelModel  *self,
                                guint           part,
                                LrgVoxelVolume *volume)
{
	ModelPart *p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), -1);
	g_return_val_if_fail (LRG_IS_VOXEL_VOLUME (volume), -1);

	p = get_part (self, part);
	if (p == NULL || p->frames->len >= LRG_VOXEL_MODEL_MAX_FRAMES)
		return -1;
	g_ptr_array_add (p->frames, g_object_ref (volume));
	return (gint) p->frames->len - 1;
}

guint
lrg_voxel_model_get_part_frame_count (LrgVoxelModel *self,
                                      guint          part)
{
	ModelPart *p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), 0);
	p = get_part (self, part);
	return (p != NULL) ? p->frames->len : 0;
}

guint
lrg_voxel_model_get_frame_count (LrgVoxelModel *self)
{
	guint i;
	guint n = 0;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), 0);
	for (i = 0; i < self->parts->len; i++)
	{
		ModelPart *p = g_ptr_array_index (self->parts, i);

		n = MAX (n, p->frames->len);
	}
	return n;
}

gboolean
lrg_voxel_model_get_part_offset (LrgVoxelModel *self,
                                 guint          part,
                                 gint          *out_offset)
{
	ModelPart *p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), FALSE);
	g_return_val_if_fail (out_offset != NULL, FALSE);
	p = get_part (self, part);
	if (p == NULL)
		return FALSE;
	memcpy (out_offset, p->offset, sizeof p->offset);
	return TRUE;
}

void
lrg_voxel_model_set_part_offset (LrgVoxelModel *self,
                                 guint          part,
                                 gint           x,
                                 gint           y,
                                 gint           z)
{
	ModelPart *p;

	g_return_if_fail (LRG_IS_VOXEL_MODEL (self));
	p = get_part (self, part);
	g_return_if_fail (p != NULL);
	p->offset[0] = x;
	p->offset[1] = y;
	p->offset[2] = z;
}

gboolean
lrg_voxel_model_get_part_pivot (LrgVoxelModel *self,
                                guint          part,
                                gfloat        *out_pivot)
{
	ModelPart *p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), FALSE);
	g_return_val_if_fail (out_pivot != NULL, FALSE);
	p = get_part (self, part);
	if (p == NULL)
		return FALSE;
	memcpy (out_pivot, p->pivot, sizeof p->pivot);
	return TRUE;
}

void
lrg_voxel_model_set_part_pivot (LrgVoxelModel *self,
                                guint          part,
                                gfloat         x,
                                gfloat         y,
                                gfloat         z)
{
	ModelPart *p;

	g_return_if_fail (LRG_IS_VOXEL_MODEL (self));
	p = get_part (self, part);
	g_return_if_fail (p != NULL);
	p->pivot[0] = x;
	p->pivot[1] = y;
	p->pivot[2] = z;
}

gint
lrg_voxel_model_get_part_parent (LrgVoxelModel *self,
                                 guint          part)
{
	ModelPart *p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), -1);
	p = get_part (self, part);
	return (p != NULL) ? p->parent : -1;
}

gboolean
lrg_voxel_model_set_part_parent (LrgVoxelModel *self,
                                 guint          part,
                                 gint           parent)
{
	ModelPart *p;
	gint walk;
	guint steps;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), FALSE);

	p = get_part (self, part);
	if (p == NULL || parent >= (gint) self->parts->len || parent < -1)
		return FALSE;
	/* walk up from the new parent: reaching @part would make a cycle */
	walk = parent;
	steps = 0;
	while (walk >= 0 && steps <= self->parts->len)
	{
		ModelPart *w = g_ptr_array_index (self->parts, walk);

		if (walk == (gint) part)
			return FALSE;
		walk = w->parent;
		steps++;
	}
	p->parent = parent;
	return TRUE;
}

const gchar *
lrg_voxel_model_get_part_bone (LrgVoxelModel *self,
                               guint          part)
{
	ModelPart *p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);
	p = get_part (self, part);
	return (p != NULL) ? p->bone : NULL;
}

void
lrg_voxel_model_set_part_bone (LrgVoxelModel *self,
                               guint          part,
                               const gchar   *bone)
{
	ModelPart *p;

	g_return_if_fail (LRG_IS_VOXEL_MODEL (self));
	p = get_part (self, part);
	g_return_if_fail (p != NULL);
	g_free (p->bone);
	p->bone = g_strdup (bone);
}

const guint8 *
lrg_voxel_model_get_part_bone_layer (LrgVoxelModel *self,
                                     guint          part,
                                     gsize         *out_len)
{
	ModelPart *p;

	if (out_len != NULL)
		*out_len = 0;
	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);
	p = get_part (self, part);
	if (p == NULL || p->bone_layer == NULL)
		return NULL;
	if (out_len != NULL)
		*out_len = p->layer_len;
	return p->bone_layer;
}

gboolean
lrg_voxel_model_set_part_bone_layer (LrgVoxelModel *self,
                                     guint          part,
                                     const guint8  *layer,
                                     gsize          len)
{
	ModelPart *p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), FALSE);

	p = get_part (self, part);
	if (p == NULL)
		return FALSE;
	if (layer == NULL)
	{
		g_clear_pointer (&p->bone_layer, g_free);
		p->layer_len = 0;
		return TRUE;
	}
	if (len != volume_cells (g_ptr_array_index (p->frames, 0)))
		return FALSE;
	g_free (p->bone_layer);
	p->bone_layer = g_memdup2 (layer, len);
	p->layer_len = len;
	return TRUE;
}

gboolean
lrg_voxel_model_set_voxel_bone (LrgVoxelModel *self,
                                guint          part,
                                gint           x,
                                gint           y,
                                gint           z,
                                guint8         bone)
{
	ModelPart      *p;
	LrgVoxelVolume *v;
	guint sx;
	guint sy;
	guint sz;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), FALSE);

	p = get_part (self, part);
	if (p == NULL)
		return FALSE;
	v = g_ptr_array_index (p->frames, 0);
	if (!lrg_voxel_volume_contains (v, x, y, z))
		return FALSE;
	lrg_voxel_volume_get_size (v, &sx, &sy, &sz);
	if (p->bone_layer == NULL)
	{
		p->layer_len = (gsize) sx * sy * sz;
		p->bone_layer = g_malloc (p->layer_len);
		memset (p->bone_layer, LRG_VOXEL_MODEL_NO_BONE, p->layer_len);
	}
	p->bone_layer[(gsize) x + (gsize) sx * ((gsize) y + (gsize) sy * (gsize) z)] = bone;
	return TRUE;
}

/* ==========================================================================
 * Bounds, flattening, meshing
 * ========================================================================== */

gboolean
lrg_voxel_model_get_bounds (LrgVoxelModel *self,
                            guint          frame,
                            gint          *out_min,
                            gint          *out_max)
{
	gboolean any = FALSE;
	guint i;
	guint a;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), FALSE);
	g_return_val_if_fail (out_min != NULL && out_max != NULL, FALSE);

	for (i = 0; i < self->parts->len; i++)
	{
		ModelPart *p = g_ptr_array_index (self->parts, i);
		gint mn[3];
		gint mx[3];

		/* content bounds: inclusive minimum, exclusive maximum */
		if (!lrg_voxel_volume_get_content_bounds (part_frame (p, frame), mn, mx))
			continue;
		for (a = 0; a < 3; a++)
		{
			gint lo = p->offset[a] + mn[a];
			gint hi = p->offset[a] + mx[a];

			if (!any || lo < out_min[a])
				out_min[a] = lo;
			if (!any || hi > out_max[a])
				out_max[a] = hi;
		}
		any = TRUE;
	}
	return any;
}

gsize
lrg_voxel_model_count_voxels (LrgVoxelModel *self,
                              guint          frame)
{
	gsize n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), 0);
	for (i = 0; i < self->parts->len; i++)
		n += lrg_voxel_volume_count_non_air (part_frame (g_ptr_array_index (self->parts, i), frame));
	return n;
}

LrgVoxelVolume *
lrg_voxel_model_flatten (LrgVoxelModel *self,
                         guint          frame,
                         gint          *out_offset)
{
	LrgVoxelVolume *out;
	gint mn[3];
	gint mx[3];
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);

	if (!lrg_voxel_model_get_bounds (self, frame, mn, mx))
		return NULL;
	out = lrg_voxel_volume_new ((guint) (mx[0] - mn[0]), (guint) (mx[1] - mn[1]), (guint) (mx[2] - mn[2]));
	if (out == NULL)
		return NULL;
	for (i = 0; i < self->parts->len; i++)
	{
		ModelPart *p = g_ptr_array_index (self->parts, i);

		lrg_voxel_volume_paste (out, part_frame (p, frame), p->offset[0] - mn[0], p->offset[1] - mn[1],
		                        p->offset[2] - mn[2], TRUE);
	}
	if (out_offset != NULL)
		memcpy (out_offset, mn, sizeof mn);
	return out;
}

LrgVoxelBlockRegistry *
lrg_voxel_model_get_registry (LrgVoxelModel *self)
{
	guint64 sum;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);

	/* the palette can be edited in place: rebuild when its sum moved */
	sum = lrg_voxel_palette_checksum (self->palette);
	if (self->registry == NULL || sum != self->registry_sum)
	{
		g_clear_object (&self->registry);
		self->registry = lrg_voxel_palette_to_registry (self->palette);
		self->registry_sum = sum;
	}
	return self->registry;
}

/* mesh_volume_at:
 * Meshes @v with @mesher (or a default one) and appends the result,
 * moved by @offset and scaled by the voxel size, to the outputs. */
static void
mesh_volume_at (LrgVoxelModel    *self,
                LrgVoxelVolume   *v,
                const gint       *offset,
                LrgVoxelMesher   *mesher,
                LrgVoxelMeshData *opaque,
                LrgVoxelMeshData *transparent)
{
	g_autoptr(LrgVoxelMesher)   own = NULL;
	g_autoptr(LrgVoxelMeshData) o = lrg_voxel_mesh_data_new ();
	g_autoptr(LrgVoxelMeshData) t = lrg_voxel_mesh_data_new ();
	gfloat s = self->voxel_size;

	if (mesher == NULL)
	{
		own = lrg_voxel_mesher_new (lrg_voxel_model_get_registry (self));
		mesher = own;
	}
	if (!lrg_voxel_mesher_mesh_volume (mesher, v, o, t))
	{
		lrg_debug (LRG_LOG_DOMAIN_VOXEL, "voxel model: a part is too large to mesh");
		return;
	}
	lrg_voxel_mesh_data_transform (o, s, (gfloat) offset[0] * s, (gfloat) offset[1] * s, (gfloat) offset[2] * s);
	lrg_voxel_mesh_data_transform (t, s, (gfloat) offset[0] * s, (gfloat) offset[1] * s, (gfloat) offset[2] * s);
	lrg_voxel_mesh_data_append (opaque, o, 0.0f, 0.0f, 0.0f);
	lrg_voxel_mesh_data_append ((transparent != NULL) ? transparent : opaque, t, 0.0f, 0.0f, 0.0f);
}

gboolean
lrg_voxel_model_mesh_part (LrgVoxelModel    *self,
                           guint             part,
                           guint             frame,
                           LrgVoxelMesher   *mesher,
                           LrgVoxelMeshData *opaque,
                           LrgVoxelMeshData *transparent)
{
	ModelPart *p;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), FALSE);
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (opaque), FALSE);

	p = get_part (self, part);
	if (p == NULL)
		return FALSE;
	mesh_volume_at (self, part_frame (p, frame), p->offset, mesher, opaque, transparent);
	return TRUE;
}

void
lrg_voxel_model_mesh (LrgVoxelModel    *self,
                      guint             frame,
                      LrgVoxelMesher   *mesher,
                      LrgVoxelMeshData *opaque,
                      LrgVoxelMeshData *transparent)
{
	g_autoptr(LrgVoxelVolume) flat = NULL;
	gint offset[3];

	g_return_if_fail (LRG_IS_VOXEL_MODEL (self));
	g_return_if_fail (LRG_IS_VOXEL_MESH_DATA (opaque));

	flat = lrg_voxel_model_flatten (self, frame, offset);
	if (flat != NULL)
		mesh_volume_at (self, flat, offset, mesher, opaque, transparent);
}

guint64
lrg_voxel_model_checksum (LrgVoxelModel *self)
{
	guint64 h = LRG_VOXEL_FNV64_OFFSET;
	guint64 v;
	guint i;
	guint f;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), 0);

	h = lrg_voxel_fnv64 (h, &self->voxel_size, sizeof self->voxel_size);
	v = lrg_voxel_palette_checksum (self->palette);
	h = lrg_voxel_fnv64 (h, &v, sizeof v);
	for (i = 0; i < self->parts->len; i++)
	{
		ModelPart *p = g_ptr_array_index (self->parts, i);

		h = lrg_voxel_fnv64 (h, p->name, strlen (p->name) + 1);
		if (p->bone != NULL)
			h = lrg_voxel_fnv64 (h, p->bone, strlen (p->bone) + 1);
		else
			h = lrg_voxel_fnv64 (h, "", 1);
		h = lrg_voxel_fnv64 (h, &p->parent, sizeof p->parent);
		h = lrg_voxel_fnv64 (h, p->offset, sizeof p->offset);
		h = lrg_voxel_fnv64 (h, p->pivot, sizeof p->pivot);
		for (f = 0; f < p->frames->len; f++)
		{
			v = lrg_voxel_volume_checksum (g_ptr_array_index (p->frames, f));
			h = lrg_voxel_fnv64 (h, &v, sizeof v);
		}
		if (p->bone_layer != NULL)
			h = lrg_voxel_fnv64 (h, p->bone_layer, p->layer_len);
	}
	return h;
}

/* ==========================================================================
 * .rvoxel
 * ========================================================================== */

/* material_nick:
 * The YAML name of @kind. */
static const gchar *
material_nick (LrgVoxelMaterialKind kind)
{
	GEnumClass *klass = g_type_class_ref (LRG_TYPE_VOXEL_MATERIAL_KIND);
	GEnumValue *v = g_enum_get_value (klass, (gint) kind);
	const gchar *nick = (v != NULL) ? v->value_nick : "diffuse";

	g_type_class_unref (klass);
	return nick;
}

gchar *
lrg_voxel_model_to_rvoxel_data (LrgVoxelModel  *self,
                                const gchar    *sidecar_name,
                                GBytes        **out_body)
{
	g_autoptr(LrgVoxelPalette) def = lrg_voxel_palette_new ();
	GString    *y;
	GByteArray *body;
	gchar       num[G_ASCII_DTOSTR_BUF_SIZE];
	guint i;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), NULL);
	g_return_val_if_fail (sidecar_name != NULL, NULL);
	g_return_val_if_fail (out_body != NULL, NULL);

	/* --- header: name, scale and the palette entries that differ --- */
	y = g_string_new ("# libregnum voxel model\nrvoxel: 1\n");
	if (self->name != NULL)
	{
		g_autofree gchar *q = g_strescape (self->name, NULL);

		g_string_append_printf (y, "name: \"%s\"\n", q);
	}
	g_string_append_printf (y, "voxel-size: %s\n", g_ascii_dtostr (num, sizeof num, self->voxel_size));
	g_string_append (y, "palette:\n");
	for (i = 1; i < LRG_VOXEL_PALETTE_SIZE; i++)
	{
		guint8 c[4];
		guint8 d[4];
		LrgVoxelMaterialKind k;
		LrgVoxelMaterialKind dk;
		gfloat r;
		gfloat m;
		gfloat e;
		gfloat dr;
		gfloat dm;
		gfloat de;
		gchar  b1[G_ASCII_DTOSTR_BUF_SIZE];
		gchar  b2[G_ASCII_DTOSTR_BUF_SIZE];
		gchar  b3[G_ASCII_DTOSTR_BUF_SIZE];

		lrg_voxel_palette_get_color (self->palette, i, c);
		lrg_voxel_palette_get_color (def, i, d);
		lrg_voxel_palette_get_material (self->palette, i, &k, &r, &m, &e);
		lrg_voxel_palette_get_material (def, i, &dk, &dr, &dm, &de);
		if (memcmp (c, d, 4) == 0 && k == dk && r == dr && m == dm && e == de)
			continue;
		g_string_append_printf (y, "  - { index: %u, color: \"#%02x%02x%02x%02x\", material: %s, "
		                        "roughness: %s, metallic: %s, emission: %s }\n",
		                        i, c[0], c[1], c[2], c[3], material_nick (k),
		                        g_ascii_dtostr (b1, sizeof b1, r), g_ascii_dtostr (b2, sizeof b2, m),
		                        g_ascii_dtostr (b3, sizeof b3, e));
	}

	/* --- parts: their layout in YAML, their voxels in the body --- */
	body = g_byte_array_new ();
	lrg_voxel_put_u32 (body, RVOXEL_BODY_MAGIC);
	lrg_voxel_put_u32 (body, RVOXEL_BODY_VERSION);
	lrg_voxel_put_u32 (body, self->parts->len);
	g_string_append (y, "parts:\n");
	for (i = 0; i < self->parts->len; i++)
	{
		ModelPart        *p = g_ptr_array_index (self->parts, i);
		g_autofree gchar *qn = g_strescape (p->name, NULL);
		gchar             b1[G_ASCII_DTOSTR_BUF_SIZE];
		gchar             b2[G_ASCII_DTOSTR_BUF_SIZE];
		gchar             b3[G_ASCII_DTOSTR_BUF_SIZE];
		guint f;

		g_string_append_printf (y, "  - name: \"%s\"\n", qn);
		if (p->bone != NULL)
		{
			g_autofree gchar *qb = g_strescape (p->bone, NULL);

			g_string_append_printf (y, "    bone: \"%s\"\n", qb);
		}
		g_string_append_printf (y, "    parent: %d\n", p->parent);
		g_string_append_printf (y, "    offset: [%d, %d, %d]\n", p->offset[0], p->offset[1], p->offset[2]);
		g_string_append_printf (y, "    pivot: [%s, %s, %s]\n", g_ascii_dtostr (b1, sizeof b1, p->pivot[0]),
		                        g_ascii_dtostr (b2, sizeof b2, p->pivot[1]),
		                        g_ascii_dtostr (b3, sizeof b3, p->pivot[2]));
		g_string_append_printf (y, "    frames: %u\n", p->frames->len);
		g_string_append_printf (y, "    bone-layer: %s\n", (p->bone_layer != NULL) ? "true" : "false");

		lrg_voxel_put_u32 (body, p->frames->len);
		for (f = 0; f < p->frames->len; f++)
		{
			g_autoptr(GBytes) vb = lrg_voxel_volume_to_bytes (g_ptr_array_index (p->frames, f));
			gsize n;
			gconstpointer d = g_bytes_get_data (vb, &n);

			lrg_voxel_put_u32 (body, (guint32) n);
			g_byte_array_append (body, d, (guint) n);
		}
		lrg_voxel_put_u8 (body, (p->bone_layer != NULL) ? 1 : 0);
		if (p->bone_layer != NULL)
		{
			lrg_voxel_put_u32 (body, (guint32) p->layer_len);
			g_byte_array_append (body, p->bone_layer, (guint) p->layer_len);
		}
	}
	{
		g_autofree gchar *qs = g_strescape (sidecar_name, NULL);

		g_string_append_printf (y, "data: \"%s\"\n", qs);
	}
	*out_body = g_byte_array_free_to_bytes (body);
	return g_string_free (y, FALSE);
}

/* parse_palette:
 * Applies the header's palette entries to @pal. */
static gboolean
parse_palette (YamlNode         *node,
               LrgVoxelPalette  *pal,
               GError          **error)
{
	static const gchar *const keys[] = { "index", "color", "material", "roughness", "metallic", "emission", NULL };
	YamlSequence *seq;
	guint n;
	guint i;

	seq = lrg_voxel_yaml_sequence (node, "palette", error);
	if (seq == NULL)
		return FALSE;
	n = yaml_sequence_get_length (seq);
	for (i = 0; i < n; i++)
	{
		YamlMapping *m = lrg_voxel_yaml_mapping (yaml_sequence_get_element (seq, i), "palette[]", error);
		guint64 index;
		guint8  c[4];
		gint    kind = LRG_VOXEL_MATERIAL_DIFFUSE;
		gdouble rough = 1.0;
		gdouble metal = 0.0;
		gdouble emit = 0.0;

		if (m == NULL || !lrg_voxel_yaml_check_keys (m, keys, "palette[]", error))
			return FALSE;
		if (!lrg_voxel_yaml_uint (yaml_mapping_get_member (m, "index"), "palette[].index", 255, &index, error))
			return FALSE;
		if (index == 0)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, "palette[].index: 0 is empty space");
			return FALSE;
		}
		lrg_voxel_palette_get_color (pal, (guint) index, c);
		if (yaml_mapping_has_member (m, "color") &&
		    !lrg_voxel_yaml_color (yaml_mapping_get_member (m, "color"), "palette[].color", c, error))
			return FALSE;
		if (yaml_mapping_has_member (m, "material") &&
		    !lrg_voxel_yaml_enum (yaml_mapping_get_member (m, "material"), LRG_TYPE_VOXEL_MATERIAL_KIND,
		                          "palette[].material", &kind, error))
			return FALSE;
		if (yaml_mapping_has_member (m, "roughness") &&
		    !lrg_voxel_yaml_double (yaml_mapping_get_member (m, "roughness"), "palette[].roughness", 0.0, 1.0,
		                            &rough, error))
			return FALSE;
		if (yaml_mapping_has_member (m, "metallic") &&
		    !lrg_voxel_yaml_double (yaml_mapping_get_member (m, "metallic"), "palette[].metallic", 0.0, 1.0,
		                            &metal, error))
			return FALSE;
		if (yaml_mapping_has_member (m, "emission") &&
		    !lrg_voxel_yaml_double (yaml_mapping_get_member (m, "emission"), "palette[].emission", 0.0, 100.0,
		                            &emit, error))
			return FALSE;
		lrg_voxel_palette_set_color (pal, (guint) index, c[0], c[1], c[2], c[3]);
		lrg_voxel_palette_set_material (pal, (guint) index, (LrgVoxelMaterialKind) kind, (gfloat) rough,
		                                (gfloat) metal, (gfloat) emit);
	}
	return TRUE;
}

/* corrupt:
 * Sets a body error and returns NULL. */
static gpointer
corrupt (GError      **error,
         const gchar  *what)
{
	g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_CORRUPT, ".rvoxel body: %s", what);
	return NULL;
}

LrgVoxelModel *
lrg_voxel_model_new_from_rvoxel_data (const gchar  *header,
                                      gssize        header_len,
                                      GBytes       *body,
                                      GError      **error)
{
	static const gchar *const root_keys[] = { "rvoxel", "name", "voxel-size", "palette", "parts", "data", NULL };
	static const gchar *const part_keys[] = { "name", "bone", "parent", "offset", "pivot", "frames",
	                                          "bone-layer", NULL };
	g_autoptr(YamlParser)    parser = yaml_parser_new ();
	g_autoptr(LrgVoxelModel) model = NULL;
	YamlMapping   *root;
	YamlSequence  *parts;
	LrgVoxelReader rd;
	gsize          body_len;
	const guint8  *body_data;
	guint64        u;
	guint          n_parts;
	guint          i;

	g_return_val_if_fail (header != NULL, NULL);
	g_return_val_if_fail (body != NULL, NULL);

	/* --- header --- */
	root = lrg_voxel_yaml_load_root (parser, header, header_len, ".rvoxel", error);
	if (root == NULL || !lrg_voxel_yaml_check_keys (root, root_keys, ".rvoxel", error))
		return NULL;
	if (!yaml_mapping_has_member (root, "rvoxel") ||
	    !lrg_voxel_yaml_uint (yaml_mapping_get_member (root, "rvoxel"), "rvoxel", G_MAXUINT32, &u, error))
	{
		if (error != NULL && *error == NULL)
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, ".rvoxel: missing 'rvoxel: 1'");
		return NULL;
	}
	if (u != RVOXEL_VERSION)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_VERSION, ".rvoxel: version %" G_GUINT64_FORMAT
		             " is not supported (1 is)", u);
		return NULL;
	}
	model = lrg_voxel_model_new ();
	if (yaml_mapping_has_member (root, "name"))
		model->name = g_strdup (lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "name")));
	if (yaml_mapping_has_member (root, "voxel-size"))
	{
		gdouble s;

		if (!lrg_voxel_yaml_double (yaml_mapping_get_member (root, "voxel-size"), "voxel-size", 1e-6, 1e6,
		                            &s, error))
			return NULL;
		model->voxel_size = (gfloat) s;
	}
	if (yaml_mapping_has_member (root, "palette") &&
	    !parse_palette (yaml_mapping_get_member (root, "palette"), model->palette, error))
		return NULL;
	if (!yaml_mapping_has_member (root, "parts"))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, ".rvoxel: missing 'parts'");
		return NULL;
	}
	parts = lrg_voxel_yaml_sequence (yaml_mapping_get_member (root, "parts"), "parts", error);
	if (parts == NULL)
		return NULL;
	n_parts = yaml_sequence_get_length (parts);
	if (n_parts > LRG_VOXEL_MODEL_MAX_PARTS)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, "parts: more than %u",
		             LRG_VOXEL_MODEL_MAX_PARTS);
		return NULL;
	}

	/* --- body header --- */
	body_data = g_bytes_get_data (body, &body_len);
	lrg_voxel_reader_init (&rd, body_data, body_len);
	if (lrg_voxel_get_u32 (&rd) != RVOXEL_BODY_MAGIC)
		return corrupt (error, "bad magic");
	u = lrg_voxel_get_u32 (&rd);
	if (rd.failed)
		return corrupt (error, "truncated header");
	if (u != RVOXEL_BODY_VERSION)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_VERSION, ".rvoxel body: unsupported version");
		return NULL;
	}
	if (lrg_voxel_get_u32 (&rd) != n_parts || rd.failed)
		return corrupt (error, "part count differs from the header");

	/* --- each part: YAML layout, then its frames and layer from the body --- */
	for (i = 0; i < n_parts; i++)
	{
		YamlMapping *m = lrg_voxel_yaml_mapping (yaml_sequence_get_element (parts, i), "parts[]", error);
		gdouble  off[3] = { 0.0, 0.0, 0.0 };
		gdouble  piv[3];
		gint64   parent = -1;
		guint64  frames = 1;
		gboolean layer = FALSE;
		guint32  body_frames;
		guint    f;
		gint     index = -1;

		if (m == NULL || !lrg_voxel_yaml_check_keys (m, part_keys, "parts[]", error))
			return NULL;
		if (yaml_mapping_has_member (m, "offset") &&
		    !lrg_voxel_yaml_vector (yaml_mapping_get_member (m, "offset"), "parts[].offset", 3, off, error))
			return NULL;
		if (yaml_mapping_has_member (m, "parent") &&
		    !lrg_voxel_yaml_int (yaml_mapping_get_member (m, "parent"), "parts[].parent", -1,
		                         (gint64) n_parts - 1, &parent, error))
			return NULL;
		if (yaml_mapping_has_member (m, "frames") &&
		    !lrg_voxel_yaml_uint (yaml_mapping_get_member (m, "frames"), "parts[].frames",
		                          LRG_VOXEL_MODEL_MAX_FRAMES, &frames, error))
			return NULL;
		if (yaml_mapping_has_member (m, "bone-layer") &&
		    !lrg_voxel_yaml_bool (yaml_mapping_get_member (m, "bone-layer"), "parts[].bone-layer", &layer, error))
			return NULL;
		if (frames == 0)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, "parts[].frames: at least 1");
			return NULL;
		}

		body_frames = lrg_voxel_get_u32 (&rd);
		if (rd.failed || body_frames != frames)
			return corrupt (error, "frame count differs from the header");
		for (f = 0; f < frames; f++)
		{
			g_autoptr(LrgVoxelVolume) v = NULL;
			guint32       len = lrg_voxel_get_u32 (&rd);
			const guint8 *vd = lrg_voxel_get_bytes (&rd, len);
			gsize         used = 0;

			if (vd == NULL)
				return corrupt (error, "truncated volume");
			v = lrg_voxel_volume_new_from_bytes_partial (vd, len, &used, error);
			if (v == NULL)
				return NULL;
			if (used != len)
				return corrupt (error, "volume length mismatch");
			if (f == 0)
				index = lrg_voxel_model_add_part (model, NULL, v, (gint) off[0], (gint) off[1], (gint) off[2]);
			else
				lrg_voxel_model_add_part_frame (model, (guint) index, v);
		}
		{
			ModelPart *p = g_ptr_array_index (model->parts, index);
			guint8 has_layer = lrg_voxel_get_u8 (&rd);

			if (rd.failed || (has_layer != 0) != (layer != FALSE))
				return corrupt (error, "bone layer flag differs from the header");
			if (has_layer)
			{
				guint32       len = lrg_voxel_get_u32 (&rd);
				const guint8 *ld = lrg_voxel_get_bytes (&rd, len);

				if (ld == NULL)
					return corrupt (error, "truncated bone layer");
				if (!lrg_voxel_model_set_part_bone_layer (model, (guint) index, ld, len))
					return corrupt (error, "bone layer size differs from frame 0");
			}
			if (yaml_mapping_has_member (m, "name"))
				lrg_voxel_model_set_part_name (model, (guint) index,
				                               lrg_voxel_yaml_scalar (yaml_mapping_get_member (m, "name")));
			if (yaml_mapping_has_member (m, "bone"))
				lrg_voxel_model_set_part_bone (model, (guint) index,
				                               lrg_voxel_yaml_scalar (yaml_mapping_get_member (m, "bone")));
			if (yaml_mapping_has_member (m, "pivot"))
			{
				if (!lrg_voxel_yaml_vector (yaml_mapping_get_member (m, "pivot"), "parts[].pivot", 3, piv, error))
					return NULL;
				p->pivot[0] = (gfloat) piv[0];
				p->pivot[1] = (gfloat) piv[1];
				p->pivot[2] = (gfloat) piv[2];
			}
			/* parents may name later parts: set raw, check cycles at the end */
			p->parent = (gint) parent;
		}
	}
	if (rd.pos != rd.size)
		return corrupt (error, "trailing bytes");

	/* --- the hierarchy must be a forest --- */
	for (i = 0; i < n_parts; i++)
	{
		ModelPart *p = g_ptr_array_index (model->parts, i);
		gint parent = p->parent;

		if (parent == (gint) i)
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, "parts[%u].parent: names itself", i);
			return NULL;
		}
		p->parent = -1;
		if (parent >= 0 && !lrg_voxel_model_set_part_parent (model, i, parent))
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, "parts[%u].parent: makes a cycle", i);
			return NULL;
		}
	}
	return g_steal_pointer (&model);
}

/* load_rvoxel_file:
 * Reads the header and the sidecar it names (relative to the header). */
static LrgVoxelModel *
load_rvoxel_file (const gchar  *path,
                  GError      **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(GBytes)     body = NULL;
	g_autofree gchar     *header = NULL;
	g_autofree gchar     *dir = NULL;
	g_autofree gchar     *body_path = NULL;
	g_autofree gchar     *body_data = NULL;
	g_autoptr(GError)     local = NULL;
	YamlMapping          *root;
	const gchar          *data_name;
	gsize                 len;
	gsize                 body_len;

	if (!g_file_get_contents (path, &header, &len, &local))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO, "%s: %s", path, local->message);
		return NULL;
	}
	/* find the sidecar's name first */
	root = lrg_voxel_yaml_load_root (parser, header, (gssize) len, path, error);
	if (root == NULL)
		return NULL;
	data_name = yaml_mapping_has_member (root, "data") ?
	            lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "data")) : NULL;
	dir = g_path_get_dirname (path);
	if (data_name == NULL || data_name[0] == '\0')
	{
		g_autofree gchar *base = g_path_get_basename (path);
		g_autofree gchar *bin = g_strconcat (base, ".bin", NULL);

		body_path = g_build_filename (dir, bin, NULL);
	}
	else if (g_path_is_absolute (data_name) || strstr (data_name, "..") != NULL)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		             "%s: data must name a file beside the header", path);
		return NULL;
	}
	else
		body_path = g_build_filename (dir, data_name, NULL);
	if (!g_file_get_contents (body_path, &body_data, &body_len, &local))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO, "%s: %s", body_path, local->message);
		return NULL;
	}
	body = g_bytes_new_take (g_steal_pointer (&body_data), body_len);
	return lrg_voxel_model_new_from_rvoxel_data (header, (gssize) len, body, error);
}

/* path_has_ext:
 * Whether @path ends in @ext, case ignored. */
static gboolean
path_has_ext (const gchar *path,
              const gchar *ext)
{
	gsize pl = strlen (path);
	gsize el = strlen (ext);

	return pl >= el && g_ascii_strcasecmp (path + pl - el, ext) == 0;
}

/* read_all:
 * Reads a file into bytes with a voxel I/O error on failure. */
static GBytes *
read_all (const gchar  *path,
          GError      **error)
{
	g_autoptr(GError) local = NULL;
	gchar *data;
	gsize  len;

	if (!g_file_get_contents (path, &data, &len, &local))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO, "%s: %s", path, local->message);
		return NULL;
	}
	return g_bytes_new_take (data, len);
}

LrgVoxelModel *
lrg_voxel_model_new_from_file (const gchar  *path,
                               GError      **error)
{
	g_autoptr(GBytes) bytes = NULL;
	LrgVoxelModel *model = NULL;

	g_return_val_if_fail (path != NULL, NULL);

	if (path_has_ext (path, ".rvoxel"))
		model = load_rvoxel_file (path, error);
	else if (path_has_ext (path, ".vox") || path_has_ext (path, ".qb"))
	{
		bytes = read_all (path, error);
		if (bytes == NULL)
			return NULL;
		model = path_has_ext (path, ".vox") ? lrg_voxel_model_new_from_vox (bytes, error)
		                                    : lrg_voxel_model_new_from_qb (bytes, error);
	}
	else
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED,
		             "%s: not a .rvoxel, .vox or .qb file", path);
		return NULL;
	}
	/* name the model after its file when the format had none */
	if (model != NULL && model->name == NULL)
	{
		g_autofree gchar *base = g_path_get_basename (path);
		gchar *dot = strrchr (base, '.');

		if (dot != NULL && dot != base)
			*dot = '\0';
		model->name = g_steal_pointer (&base);
	}
	return model;
}

/* write_file:
 * g_file_set_contents with a voxel I/O error. */
static gboolean
write_file (const gchar    *path,
            gconstpointer   data,
            gsize           len,
            GError        **error)
{
	g_autoptr(GError) local = NULL;

	if (!g_file_set_contents (path, data, (gssize) len, &local))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_IO, "%s: %s", path, local->message);
		return FALSE;
	}
	return TRUE;
}

gboolean
lrg_voxel_model_save_to_file (LrgVoxelModel  *self,
                              const gchar    *path,
                              GError        **error)
{
	g_autoptr(GBytes) bytes = NULL;
	gconstpointer d;
	gsize n;

	g_return_val_if_fail (LRG_IS_VOXEL_MODEL (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);

	if (path_has_ext (path, ".rvoxel"))
	{
		g_autofree gchar *base = g_path_get_basename (path);
		g_autofree gchar *side = g_strconcat (base, ".bin", NULL);
		g_autofree gchar *side_path = g_strconcat (path, ".bin", NULL);
		g_autofree gchar *header = lrg_voxel_model_to_rvoxel_data (self, side, &bytes);

		/* body first: a header never points at a missing sidecar */
		d = g_bytes_get_data (bytes, &n);
		if (!write_file (side_path, d, n, error))
			return FALSE;
		return write_file (path, header, strlen (header), error);
	}
	if (path_has_ext (path, ".vox"))
		bytes = lrg_voxel_model_to_vox (self, error);
	else if (path_has_ext (path, ".qb"))
		bytes = lrg_voxel_model_to_qb (self, error);
	else
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_UNSUPPORTED,
		             "%s: not a .rvoxel, .vox or .qb path", path);
		return FALSE;
	}
	if (bytes == NULL)
		return FALSE;
	d = g_bytes_get_data (bytes, &n);
	return write_file (path, d, n, error);
}
