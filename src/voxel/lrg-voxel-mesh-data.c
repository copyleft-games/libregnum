/* lrg-voxel-mesh-data.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * CPU mesh buffers produced by the voxel meshers, their splitting into
 * 16-bit-index parts and their upload as graylib meshes.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_VOXEL

#include <math.h>
#include <string.h>
#include <raylib.h>
#include <rlgl.h>

#include "lrg-voxel-mesh-data.h"
#include "lrg-voxel-private.h"
#include "../graphics/lrg-static-batch.h"
#include "../lrg-log.h"

struct _LrgVoxelMeshData
{
	GObject  parent_instance;

	GArray  *positions;   /* gfloat x3 */
	GArray  *normals;     /* gfloat x3 */
	GArray  *texcoords;   /* gfloat x2 */
	GArray  *colors;      /* guint8 x4 */
	GArray  *indices;     /* guint32 */
	GArray  *layers;      /* gfloat x1, NULL until a layered vertex */
	GArray  *scrolls;     /* gfloat x1 (0.27), NULL until a scrolled vertex */
	GArray  *emitters;    /* LrgVoxelFluidEmitter (0.28), NULL until one is added */
};

G_DEFINE_FINAL_TYPE (LrgVoxelMeshData, lrg_voxel_mesh_data, G_TYPE_OBJECT)

static void
lrg_voxel_mesh_data_finalize (GObject *object)
{
	LrgVoxelMeshData *self = LRG_VOXEL_MESH_DATA (object);

	g_array_unref (self->positions);
	g_array_unref (self->normals);
	g_array_unref (self->texcoords);
	g_array_unref (self->colors);
	g_array_unref (self->indices);
	g_clear_pointer (&self->layers, g_array_unref);
	g_clear_pointer (&self->scrolls, g_array_unref);
	g_clear_pointer (&self->emitters, g_array_unref);

	G_OBJECT_CLASS (lrg_voxel_mesh_data_parent_class)->finalize (object);
}

static void
lrg_voxel_mesh_data_class_init (LrgVoxelMeshDataClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_voxel_mesh_data_finalize;
}

static void
lrg_voxel_mesh_data_init (LrgVoxelMeshData *self)
{
	self->positions = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->normals = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->texcoords = g_array_new (FALSE, FALSE, sizeof (gfloat));
	self->colors = g_array_new (FALSE, FALSE, sizeof (guint8));
	self->indices = g_array_new (FALSE, FALSE, sizeof (guint32));
}

LrgVoxelMeshData *
lrg_voxel_mesh_data_new (void)
{
	return g_object_new (LRG_TYPE_VOXEL_MESH_DATA, NULL);
}

void
lrg_voxel_mesh_data_clear (LrgVoxelMeshData *self)
{
	g_return_if_fail (LRG_IS_VOXEL_MESH_DATA (self));

	g_array_set_size (self->positions, 0);
	g_array_set_size (self->normals, 0);
	g_array_set_size (self->texcoords, 0);
	g_array_set_size (self->colors, 0);
	g_array_set_size (self->indices, 0);
	g_clear_pointer (&self->layers, g_array_unref);
	g_clear_pointer (&self->scrolls, g_array_unref);
	g_clear_pointer (&self->emitters, g_array_unref);
}

gboolean
lrg_voxel_mesh_data_is_empty (LrgVoxelMeshData *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), TRUE);

	return self->indices->len == 0;
}

guint
lrg_voxel_mesh_data_get_vertex_count (LrgVoxelMeshData *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), 0);

	return self->positions->len / 3;
}

guint
lrg_voxel_mesh_data_get_index_count (LrgVoxelMeshData *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), 0);

	return self->indices->len;
}

const gfloat *
lrg_voxel_mesh_data_get_positions (LrgVoxelMeshData *self,
                                   guint            *out_n_floats)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), NULL);

	if (out_n_floats != NULL)
		*out_n_floats = self->positions->len;
	return (const gfloat *) self->positions->data;
}

const gfloat *
lrg_voxel_mesh_data_get_normals (LrgVoxelMeshData *self,
                                 guint            *out_n_floats)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), NULL);

	if (out_n_floats != NULL)
		*out_n_floats = self->normals->len;
	return (const gfloat *) self->normals->data;
}

const gfloat *
lrg_voxel_mesh_data_get_texcoords (LrgVoxelMeshData *self,
                                   guint            *out_n_floats)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), NULL);

	if (out_n_floats != NULL)
		*out_n_floats = self->texcoords->len;
	return (const gfloat *) self->texcoords->data;
}

const guint8 *
lrg_voxel_mesh_data_get_colors (LrgVoxelMeshData *self,
                                guint            *out_n_bytes)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), NULL);

	if (out_n_bytes != NULL)
		*out_n_bytes = self->colors->len;
	return (const guint8 *) self->colors->data;
}

const guint32 *
lrg_voxel_mesh_data_get_indices (LrgVoxelMeshData *self,
                                 guint            *out_n_indices)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), NULL);

	if (out_n_indices != NULL)
		*out_n_indices = self->indices->len;
	return (const guint32 *) self->indices->data;
}

/* append_vertex:
 * Appends one vertex; @layer < 0 means "no layer" (0 once the mesh has
 * layers); @scroll is its texture scroll (0.27; 0: still). */
static guint
append_vertex (LrgVoxelMeshData *self,
               const gfloat     *p,
               const gfloat     *n,
               const gfloat     *t,
               const guint8     *c,
               gfloat            layer,
               gfloat            scroll)
{
	g_array_append_vals (self->positions, p, 3);
	g_array_append_vals (self->normals, n, 3);
	g_array_append_vals (self->texcoords, t, 2);
	g_array_append_vals (self->colors, c, 4);
	if (layer >= 0.0f && self->layers == NULL)
	{
		/* the first layered vertex: earlier vertices sample layer 0 */
		self->layers = g_array_new (FALSE, TRUE, sizeof (gfloat));
		g_array_set_size (self->layers, self->positions->len / 3 - 1);
	}
	if (self->layers != NULL)
	{
		gfloat l = MAX (layer, 0.0f);

		g_array_append_val (self->layers, l);
	}
	if (scroll != 0.0f && self->scrolls == NULL)
	{
		/* the first scrolled vertex: earlier vertices stand still */
		self->scrolls = g_array_new (FALSE, TRUE, sizeof (gfloat));
		g_array_set_size (self->scrolls, self->positions->len / 3 - 1);
	}
	if (self->scrolls != NULL)
		g_array_append_val (self->scrolls, scroll);
	return self->positions->len / 3 - 1;
}

guint
lrg_voxel_mesh_data_add_vertex (LrgVoxelMeshData *self,
                                gfloat            x,
                                gfloat            y,
                                gfloat            z,
                                gfloat            nx,
                                gfloat            ny,
                                gfloat            nz,
                                gfloat            u,
                                gfloat            v,
                                guint8            r,
                                guint8            g,
                                guint8            b,
                                guint8            a)
{
	gfloat p[3];
	gfloat n[3];
	gfloat t[2];
	guint8 c[4];

	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), 0);

	p[0] = x; p[1] = y; p[2] = z;
	n[0] = nx; n[1] = ny; n[2] = nz;
	t[0] = u; t[1] = v;
	c[0] = r; c[1] = g; c[2] = b; c[3] = a;
	return append_vertex (self, p, n, t, c, -1.0f, 0.0f);
}

guint
lrg_voxel_mesh_data_add_vertex_layered (LrgVoxelMeshData *self,
                                        gfloat            x,
                                        gfloat            y,
                                        gfloat            z,
                                        gfloat            nx,
                                        gfloat            ny,
                                        gfloat            nz,
                                        gfloat            u,
                                        gfloat            v,
                                        gfloat            layer,
                                        guint8            r,
                                        guint8            g,
                                        guint8            b,
                                        guint8            a)
{
	gfloat p[3];
	gfloat n[3];
	gfloat t[2];
	guint8 c[4];

	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), 0);
	g_return_val_if_fail (isfinite (layer) && layer >= 0.0f, 0);

	p[0] = x; p[1] = y; p[2] = z;
	n[0] = nx; n[1] = ny; n[2] = nz;
	t[0] = u; t[1] = v;
	c[0] = r; c[1] = g; c[2] = b; c[3] = a;
	return append_vertex (self, p, n, t, c, layer, 0.0f);
}

guint
lrg_voxel_mesh_data_add_vertex_scrolled (LrgVoxelMeshData *self,
                                         gfloat            x,
                                         gfloat            y,
                                         gfloat            z,
                                         gfloat            nx,
                                         gfloat            ny,
                                         gfloat            nz,
                                         gfloat            u,
                                         gfloat            v,
                                         gfloat            layer,
                                         gfloat            scroll,
                                         guint8            r,
                                         guint8            g,
                                         guint8            b,
                                         guint8            a)
{
	gfloat p[3];
	gfloat n[3];
	gfloat t[2];
	guint8 c[4];

	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), 0);
	g_return_val_if_fail (isfinite (layer) && layer >= 0.0f, 0);
	g_return_val_if_fail (isfinite (scroll), 0);

	p[0] = x; p[1] = y; p[2] = z;
	n[0] = nx; n[1] = ny; n[2] = nz;
	t[0] = u; t[1] = v;
	c[0] = r; c[1] = g; c[2] = b; c[3] = a;
	return append_vertex (self, p, n, t, c, layer, scroll);
}

const gfloat *
lrg_voxel_mesh_data_get_scrolls (LrgVoxelMeshData *self,
                                 guint            *out_n_floats)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), NULL);

	if (out_n_floats != NULL)
		*out_n_floats = (self->scrolls != NULL) ? self->scrolls->len : 0;
	return (self->scrolls != NULL) ? (const gfloat *) self->scrolls->data : NULL;
}

void
lrg_voxel_mesh_data_add_fluid_emitter (LrgVoxelMeshData           *self,
                                       const LrgVoxelFluidEmitter *emitter)
{
	g_return_if_fail (LRG_IS_VOXEL_MESH_DATA (self));
	g_return_if_fail (emitter != NULL);

	if (self->emitters == NULL)
		self->emitters = g_array_new (FALSE, FALSE, sizeof (LrgVoxelFluidEmitter));
	g_array_append_vals (self->emitters, emitter, 1);
}

const LrgVoxelFluidEmitter *
lrg_voxel_mesh_data_get_fluid_emitters (LrgVoxelMeshData *self,
                                        guint            *out_n)
{
	if (out_n != NULL)
		*out_n = 0;
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), NULL);

	if (self->emitters == NULL || self->emitters->len == 0)
		return NULL;
	if (out_n != NULL)
		*out_n = self->emitters->len;
	return (const LrgVoxelFluidEmitter *) self->emitters->data;
}

gboolean
lrg_voxel_mesh_data_has_scrolls (LrgVoxelMeshData *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), FALSE);

	return self->scrolls != NULL;
}

const gfloat *
lrg_voxel_mesh_data_get_layers (LrgVoxelMeshData *self,
                                guint            *out_n_floats)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), NULL);

	if (out_n_floats != NULL)
		*out_n_floats = (self->layers != NULL) ? self->layers->len : 0;
	return (self->layers != NULL) ? (const gfloat *) self->layers->data : NULL;
}

gboolean
lrg_voxel_mesh_data_has_layers (LrgVoxelMeshData *self)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), FALSE);

	return self->layers != NULL;
}

void
lrg_voxel_mesh_data_add_triangle (LrgVoxelMeshData *self,
                                  guint             a,
                                  guint             b,
                                  guint             c)
{
	guint32 t[3];

	g_return_if_fail (LRG_IS_VOXEL_MESH_DATA (self));

	t[0] = a;
	t[1] = b;
	t[2] = c;
	g_array_append_vals (self->indices, t, 3);
}

void
lrg_voxel_mesh_data_append (LrgVoxelMeshData *self,
                            LrgVoxelMeshData *other,
                            gfloat            dx,
                            gfloat            dy,
                            gfloat            dz)
{
	guint base;
	guint first;
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_MESH_DATA (self));
	g_return_if_fail (LRG_IS_VOXEL_MESH_DATA (other));
	g_return_if_fail (self != other);

	base = self->positions->len / 3;
	first = self->positions->len;
	g_array_append_vals (self->positions, other->positions->data, other->positions->len);
	for (i = first; i < self->positions->len; i += 3)
	{
		g_array_index (self->positions, gfloat, i) += dx;
		g_array_index (self->positions, gfloat, i + 1) += dy;
		g_array_index (self->positions, gfloat, i + 2) += dz;
	}
	g_array_append_vals (self->normals, other->normals->data, other->normals->len);
	g_array_append_vals (self->texcoords, other->texcoords->data, other->texcoords->len);
	g_array_append_vals (self->colors, other->colors->data, other->colors->len);
	/* layers: either side may lack them; missing ones read as layer 0 */
	if (other->layers != NULL && self->layers == NULL)
	{
		self->layers = g_array_new (FALSE, TRUE, sizeof (gfloat));
		g_array_set_size (self->layers, base);
	}
	if (self->layers != NULL)
	{
		if (other->layers != NULL)
			g_array_append_vals (self->layers, other->layers->data, other->layers->len);
		else
			g_array_set_size (self->layers, self->positions->len / 3);
	}
	/* scrolls the same way: missing ones stand still */
	if (other->scrolls != NULL && self->scrolls == NULL)
	{
		self->scrolls = g_array_new (FALSE, TRUE, sizeof (gfloat));
		g_array_set_size (self->scrolls, base);
	}
	if (self->scrolls != NULL)
	{
		if (other->scrolls != NULL)
			g_array_append_vals (self->scrolls, other->scrolls->data, other->scrolls->len);
		else
			g_array_set_size (self->scrolls, self->positions->len / 3);
	}
	first = self->indices->len;
	g_array_append_vals (self->indices, other->indices->data, other->indices->len);
	for (i = first; i < self->indices->len; i++)
		g_array_index (self->indices, guint32, i) += base;
	/* 0.28: emitters move with the vertices */
	if (other->emitters != NULL)
	{
		for (i = 0; i < other->emitters->len; i++)
		{
			LrgVoxelFluidEmitter em = g_array_index (other->emitters, LrgVoxelFluidEmitter, i);

			em.x += dx;
			em.y += dy;
			em.z += dz;
			lrg_voxel_mesh_data_add_fluid_emitter (self, &em);
		}
	}
}

void
lrg_voxel_mesh_data_transform (LrgVoxelMeshData *self,
                               gfloat            scale,
                               gfloat            dx,
                               gfloat            dy,
                               gfloat            dz)
{
	guint i;

	g_return_if_fail (LRG_IS_VOXEL_MESH_DATA (self));
	g_return_if_fail (isfinite (scale) && scale > 0.0f);

	for (i = 0; i < self->positions->len; i += 3)
	{
		gfloat *p = &g_array_index (self->positions, gfloat, i);

		p[0] = p[0] * scale + dx;
		p[1] = p[1] * scale + dy;
		p[2] = p[2] * scale + dz;
	}
	if (self->emitters != NULL)
	{
		for (i = 0; i < self->emitters->len; i++)
		{
			LrgVoxelFluidEmitter *em = &g_array_index (self->emitters, LrgVoxelFluidEmitter, i);

			em->x = em->x * scale + dx;
			em->y = em->y * scale + dy;
			em->z = em->z * scale + dz;
		}
	}
}

gboolean
lrg_voxel_mesh_data_get_bounds (LrgVoxelMeshData *self,
                                gfloat           *out_min,
                                gfloat           *out_max)
{
	guint i;
	guint a;

	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), FALSE);
	g_return_val_if_fail (out_min != NULL && out_max != NULL, FALSE);

	if (self->positions->len == 0)
		return FALSE;
	for (a = 0; a < 3; a++)
	{
		out_min[a] = G_MAXFLOAT;
		out_max[a] = -G_MAXFLOAT;
	}
	for (i = 0; i < self->positions->len; i += 3)
		for (a = 0; a < 3; a++)
		{
			gfloat v = g_array_index (self->positions, gfloat, i + a);

			out_min[a] = MIN (out_min[a], v);
			out_max[a] = MAX (out_max[a], v);
		}
	return TRUE;
}

guint64
lrg_voxel_mesh_data_checksum (LrgVoxelMeshData *self)
{
	guint64 h;

	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), 0);

	h = LRG_VOXEL_FNV64_OFFSET;
	h = lrg_voxel_fnv64 (h, self->positions->data, self->positions->len * sizeof (gfloat));
	h = lrg_voxel_fnv64 (h, self->normals->data, self->normals->len * sizeof (gfloat));
	h = lrg_voxel_fnv64 (h, self->texcoords->data, self->texcoords->len * sizeof (gfloat));
	h = lrg_voxel_fnv64 (h, self->colors->data, self->colors->len);
	h = lrg_voxel_fnv64 (h, self->indices->data, self->indices->len * sizeof (guint32));
	/* unlayered meshes keep the checksums they had before 0.20 */
	if (self->layers != NULL)
		h = lrg_voxel_fnv64 (h, self->layers->data, self->layers->len * sizeof (gfloat));
	/* and unscrolled ones the checksums they had before 0.27 */
	if (self->scrolls != NULL)
		h = lrg_voxel_fnv64 (h, self->scrolls->data, self->scrolls->len * sizeof (gfloat));
	/* 0.28: emitters, field by field (the struct has padding) */
	if (self->emitters != NULL)
	{
		guint i;

		for (i = 0; i < self->emitters->len; i++)
		{
			const LrgVoxelFluidEmitter *em = &g_array_index (self->emitters, LrgVoxelFluidEmitter, i);
			guint32 kind = (guint32) em->kind;

			h = lrg_voxel_fnv64 (h, &kind, sizeof (kind));
			h = lrg_voxel_fnv64 (h, &em->block, sizeof (em->block));
			h = lrg_voxel_fnv64 (h, &em->x, sizeof (gdouble) * 3);
			h = lrg_voxel_fnv64 (h, &em->strength, sizeof (gfloat) * 3);
		}
	}
	return h;
}

/* copy_vertex:
 * Appends vertex @i of @src to @dst. */
static guint
copy_vertex (LrgVoxelMeshData *dst,
             LrgVoxelMeshData *src,
             guint             i)
{
	g_array_append_vals (dst->positions, &g_array_index (src->positions, gfloat, i * 3), 3);
	g_array_append_vals (dst->normals, &g_array_index (src->normals, gfloat, i * 3), 3);
	g_array_append_vals (dst->texcoords, &g_array_index (src->texcoords, gfloat, i * 2), 2);
	g_array_append_vals (dst->colors, &g_array_index (src->colors, guint8, i * 4), 4);
	if (src->layers != NULL)
	{
		if (dst->layers == NULL)
		{
			dst->layers = g_array_new (FALSE, TRUE, sizeof (gfloat));
			g_array_set_size (dst->layers, dst->positions->len / 3 - 1);
		}
		g_array_append_vals (dst->layers, &g_array_index (src->layers, gfloat, i), 1);
	}
	if (src->scrolls != NULL)
	{
		if (dst->scrolls == NULL)
		{
			dst->scrolls = g_array_new (FALSE, TRUE, sizeof (gfloat));
			g_array_set_size (dst->scrolls, dst->positions->len / 3 - 1);
		}
		g_array_append_vals (dst->scrolls, &g_array_index (src->scrolls, gfloat, i), 1);
	}
	return dst->positions->len / 3 - 1;
}

GPtrArray *
lrg_voxel_mesh_data_split (LrgVoxelMeshData *self,
                           guint             max_vertices)
{
	GPtrArray        *parts;
	LrgVoxelMeshData *cur;
	g_autofree guint32 *remap = NULL;
	guint             n_vertices;
	guint             t;

	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), NULL);
	g_return_val_if_fail (max_vertices >= 3 && max_vertices <= LRG_VOXEL_MESH_MAX_PART_VERTICES, NULL);

	parts = g_ptr_array_new_with_free_func (g_object_unref);
	if (self->indices->len == 0)
		return parts;
	n_vertices = self->positions->len / 3;

	/*
	 * remap[v] is v's index in the current part plus one (0 = not yet in
	 * it). A triangle that would push the part past the limit starts a
	 * new part, so every part stays within it and triangle order holds.
	 */
	remap = g_new0 (guint32, n_vertices);
	cur = lrg_voxel_mesh_data_new ();
	g_ptr_array_add (parts, cur);
	for (t = 0; t + 2 < self->indices->len; t += 3)
	{
		const guint32 *tri = &g_array_index (self->indices, guint32, t);
		guint need = 0;
		guint k;

		for (k = 0; k < 3; k++)
			if (remap[tri[k]] == 0)
				need++;
		if (cur->positions->len / 3 + need > max_vertices)
		{
			memset (remap, 0, sizeof (guint32) * n_vertices);
			cur = lrg_voxel_mesh_data_new ();
			g_ptr_array_add (parts, cur);
		}
		for (k = 0; k < 3; k++)
		{
			if (remap[tri[k]] == 0)
				remap[tri[k]] = copy_vertex (cur, self, tri[k]) + 1;
			g_array_append_val (cur->indices, remap[tri[k]]);
			g_array_index (cur->indices, guint32, cur->indices->len - 1) -= 1;
		}
	}
	return parts;
}

GrlMesh *
lrg_voxel_mesh_data_create_grl_mesh (LrgVoxelMeshData *self)
{
	g_autofree guint16 *idx16 = NULL;
	GrlMesh *mesh;
	Mesh    *handle;
	guint    n_vertices;
	guint    i;

	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), NULL);

	n_vertices = self->positions->len / 3;
	if (self->indices->len == 0 || n_vertices > LRG_VOXEL_MESH_MAX_PART_VERTICES || !IsWindowReady ())
		return NULL;

	idx16 = g_new (guint16, self->indices->len);
	for (i = 0; i < self->indices->len; i++)
		idx16[i] = (guint16) g_array_index (self->indices, guint32, i);
	mesh = grl_mesh_new_custom ((const gfloat *) self->positions->data, n_vertices,
	                            (const gfloat *) self->normals->data, idx16, self->indices->len);
	if (mesh == NULL)
		return NULL;

	/*
	 * grl_mesh_new_custom() carries positions, normals and indices; the
	 * texture coordinates and colours are added to the raylib mesh and
	 * its VAO here (the terrain component does the same).
	 */
	handle = (Mesh *) grl_mesh_get_handle (mesh);
	handle->texcoords = MemAlloc ((unsigned int) (sizeof (gfloat) * 2 * n_vertices));
	memcpy (handle->texcoords, self->texcoords->data, sizeof (gfloat) * 2 * n_vertices);
	handle->colors = MemAlloc ((unsigned int) (4 * n_vertices));
	memcpy (handle->colors, self->colors->data, 4 * n_vertices);
	if (handle->vaoId != 0)
	{
		rlEnableVertexArray (handle->vaoId);
		handle->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_TEXCOORD] =
			rlLoadVertexBuffer (handle->texcoords, (gint) (sizeof (gfloat) * 2 * n_vertices), FALSE);
		rlSetVertexAttribute (RL_DEFAULT_SHADER_ATTRIB_LOCATION_TEXCOORD, 2, RL_FLOAT, 0, 0, 0);
		rlEnableVertexAttribute (RL_DEFAULT_SHADER_ATTRIB_LOCATION_TEXCOORD);
		handle->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_COLOR] =
			rlLoadVertexBuffer (handle->colors, (gint) (4 * n_vertices), FALSE);
		rlSetVertexAttribute (RL_DEFAULT_SHADER_ATTRIB_LOCATION_COLOR, 4, RL_UNSIGNED_BYTE, 1, 0, 0);
		rlEnableVertexAttribute (RL_DEFAULT_SHADER_ATTRIB_LOCATION_COLOR);
		if (self->layers != NULL)
		{
			/* the texture-array layer rides texcoord2.x, the scroll (0.27;
			 * tiles per second along the texture's V) texcoord2.y */
			handle->texcoords2 = MemAlloc ((unsigned int) (sizeof (gfloat) * 2 * n_vertices));
			for (i = 0; i < n_vertices; i++)
			{
				handle->texcoords2[i * 2] = g_array_index (self->layers, gfloat, i);
				handle->texcoords2[i * 2 + 1] = (self->scrolls != NULL) ? g_array_index (self->scrolls, gfloat, i)
				                                                        : 0.0f;
			}
			handle->vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_TEXCOORD2] =
				rlLoadVertexBuffer (handle->texcoords2, (gint) (sizeof (gfloat) * 2 * n_vertices), FALSE);
			rlSetVertexAttribute (RL_DEFAULT_SHADER_ATTRIB_LOCATION_TEXCOORD2, 2, RL_FLOAT, 0, 0, 0);
			rlEnableVertexAttribute (RL_DEFAULT_SHADER_ATTRIB_LOCATION_TEXCOORD2);
		}
		rlDisableVertexArray ();
	}
	return mesh;
}

gboolean
lrg_voxel_mesh_data_add_to_static_batch (LrgVoxelMeshData  *self,
                                         LrgStaticBatch    *batch,
                                         const GrlMatrix   *transform,
                                         guint              material,
                                         guint              layer,
                                         GError           **error)
{
	g_return_val_if_fail (LRG_IS_VOXEL_MESH_DATA (self), FALSE);
	g_return_val_if_fail (LRG_IS_STATIC_BATCH (batch), FALSE);

	if (self->indices->len == 0)
		return TRUE;
	return lrg_static_batch_add_mesh (batch, (const gfloat *) self->positions->data,
	                                  (const gfloat *) self->normals->data,
	                                  (const gfloat *) self->texcoords->data,
	                                  (const guint8 *) self->colors->data,
	                                  self->positions->len / 3,
	                                  (const guint32 *) self->indices->data, self->indices->len,
	                                  transform, material, layer, error);
}
