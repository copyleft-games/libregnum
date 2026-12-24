/* lrg-mesh-modify.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Smoothing, Loop subdivision, displacement, attribute transfer, voxel
 * remesh and booleans.
 */

#include "config.h"

#include <float.h>
#include <stdlib.h>
#include <string.h>

#include "lrg-mesh-modify.h"
#include "lrg-mesh-field.h"
#include "lrg-modelling-private.h"
#include "lrg-sdf-mesher.h"
#include "../scene/lrg-mesh-data-private.h"
#include "../scene/lrg-mesh-surface.h"
#include "../shading/lrg-noise.h"
#include "../shading/lrg-sdf.h"

#define MAX_LEVELS       (8)
/* of a subdivided mesh: about 1.5 GB while it is made */
#define MAX_TRIANGLES    (G_GUINT64_CONSTANT (1) << 24)
#define REMESH_CELLS     (128)

GType
lrg_mesh_boolean_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_MESH_BOOLEAN_UNION, "LRG_MESH_BOOLEAN_UNION", "union" },
		{ LRG_MESH_BOOLEAN_SUBTRACT, "LRG_MESH_BOOLEAN_SUBTRACT", "subtract" },
		{ LRG_MESH_BOOLEAN_INTERSECT, "LRG_MESH_BOOLEAN_INTERSECT", "intersect" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgMeshBoolean"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

/* lrg_mesh_data_interpolate() and lrg_mesh_data_interpolate_layer() always
 * write four values: these keep to the place of one vertex. */
static void
interpolate_to (const LrgMeshData *mesh,
                LrgMeshAttribute   attribute,
                guint              triangle,
                gfloat             u,
                gfloat             v,
                gfloat            *out)
{
	gfloat values[4];

	if (lrg_mesh_data_interpolate (mesh, attribute, triangle, u, v, values))
		memcpy (out, values, _lrg_mesh_attribute_components (attribute) * sizeof (gfloat));
}

static void
interpolate_layer_to (const LrgMeshData  *mesh,
                      const LrgMeshLayer *layer,
                      guint               triangle,
                      gfloat              u,
                      gfloat              v,
                      gfloat             *out)
{
	gfloat values[4];

	if (lrg_mesh_data_interpolate_layer (mesh, layer->name, triangle, u, v, values))
		memcpy (out, values, layer->n_components * sizeof (gfloat));
}

/* ==========================================================================
 * Smoothing
 * ========================================================================== */

/* One step of @strength toward the middle of the neighbours. */
static void
smooth_step (const LrgMeshTopology *topology,
             gdouble               *positions,
             gdouble               *moved,
             gdouble                strength,
             const gfloat          *mask)
{
	guint32 i;
	guint32 j;
	gint    k;

	for (i = 0; i < topology->n; i++)
	{
		const gdouble *p = positions + (gsize) i * 3;
		gdouble       *out = moved + (gsize) i * 3;
		guint32        first = topology->first[i];
		guint32        count = topology->first[i + 1] - first;
		gdouble        middle[3] = { 0.0, 0.0, 0.0 };
		gdouble        s = strength;

		memcpy (out, p, 3 * sizeof (gdouble));
		if (topology->ids[i] != i || count == 0)
			continue;
		if (mask != NULL)
			s *= CLAMP (mask[i], 0.0f, 1.0f);
		for (j = first; j < first + count; j++)
			for (k = 0; k < 3; k++)
				middle[k] += positions[(gsize) topology->around[j] * 3 + (gsize) k];
		for (k = 0; k < 3; k++)
			out[k] += s * (middle[k] / count - p[k]);
	}
	memcpy (positions, moved, (gsize) topology->n * 3 * sizeof (gdouble));
}

/* Alternates steps of @first and @second (0: none). */
static gboolean
smooth_mesh (LrgMeshData  *self,
             guint         iterations,
             gdouble       first,
             gdouble       second,
             const gchar  *mask_name,
             GError      **error)
{
	g_autoptr(LrgMeshTopology) topology = NULL;
	g_autofree guint32        *groups = NULL;
	g_autofree gdouble        *positions = NULL;
	g_autofree gdouble        *moved = NULL;
	const gfloat              *mask;
	gfloat                    *out;
	gboolean                   had_normals;
	guint                      i;
	gint                       k;

	if (!_lrg_modelling_check_mesh (self, error) || !_lrg_modelling_get_mask (self, mask_name, &mask, error))
		return FALSE;
	had_normals = lrg_mesh_data_has_attribute (self, LRG_MESH_ATTRIBUTE_NORMAL);
	topology = _lrg_mesh_topology_new (self);
	groups = _lrg_modelling_shading_groups (self, topology->ids);
	positions = g_new (gdouble, (gsize) topology->n * 3);
	moved = g_new (gdouble, (gsize) topology->n * 3);
	out = lrg_mesh_data_edit_positions (self);
	for (i = 0; i < topology->n * 3; i++)
		positions[i] = out[i];
	for (i = 0; i < iterations; i++)
	{
		smooth_step (topology, positions, moved, first, mask);
		if (second != 0.0)
			smooth_step (topology, positions, moved, second, mask);
	}
	for (i = 0; i < topology->n; i++)
		for (k = 0; k < 3; k++)
			out[(gsize) i * 3 + (gsize) k] = (gfloat) positions[(gsize) topology->ids[i] * 3 + (gsize) k];
	if (had_normals)
		_lrg_modelling_group_normals (self, groups, FALSE);
	lrg_mesh_data_remove_attribute (self, LRG_MESH_ATTRIBUTE_TANGENT);
	return TRUE;
}

gboolean
lrg_mesh_data_smooth_laplacian (LrgMeshData  *self,
                                guint         iterations,
                                gfloat        strength,
                                const gchar  *mask,
                                GError      **error)
{
	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (strength >= 0.0f && strength <= 1.0f, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	return smooth_mesh (self, iterations, strength, 0.0, mask, error);
}

gboolean
lrg_mesh_data_smooth_taubin (LrgMeshData  *self,
                             guint         iterations,
                             gfloat        lambda,
                             gfloat        mu,
                             const gchar  *mask,
                             GError      **error)
{
	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (lambda >= 0.0f && lambda <= 1.0f, FALSE);
	g_return_val_if_fail (mu >= lambda && mu <= 1.0f, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	return smooth_mesh (self, iterations, lambda, -(gdouble) mu, mask, error);
}

/* ==========================================================================
 * Subdivision
 * ========================================================================== */

/* A side of a triangle.  Sorted by key, equal keys are one edge. */
typedef struct
{
	guint64 key;
	guint32 corner;    /* index into the triangle list */
} Side;

static int
compare_sides (const void *a,
               const void *b)
{
	const Side *x = (const Side *) a;
	const Side *y = (const Side *) b;

	if (x->key != y->key)
		return x->key < y->key ? -1 : 1;
	return x->corner < y->corner ? -1 : x->corner > y->corner;
}

static gsize
next_corner (gsize corner)
{
	return corner % 3 == 2 ? corner - 2 : corner + 1;
}

/* The sides of all triangles, sorted by their ends as @numbers name them. */
static Side *
sorted_sides (const LrgMeshData *self,
              const guint32     *numbers)
{
	Side *sides = g_new (Side, self->n_indices);
	gsize i;

	for (i = 0; i < self->n_indices; i++)
	{
		guint32 a = self->indices[i];
		guint32 b = self->indices[next_corner (i)];

		if (numbers != NULL)
		{
			a = numbers[a];
			b = numbers[b];
		}
		sides[i].key = _lrg_modelling_edge_key (a, b);
		sides[i].corner = (guint32) i;
	}
	qsort (sides, self->n_indices, sizeof (Side), compare_sides);
	return sides;
}

/* The lowest vertex that shares its normal with @v. */
static guint32
find_group (guint32 *groups,
            guint32  v)
{
	while (groups[v] != v)
	{
		groups[v] = groups[groups[v]];
		v = groups[v];
	}
	return v;
}

static void
join_groups (guint32 *groups,
             guint32  a,
             guint32  b)
{
	a = find_group (groups, a);
	b = find_group (groups, b);
	groups[MAX (a, b)] = MIN (a, b);
}

/* The new position of every position id and, for each triangle side, of its
 * middle (Loop's rules, with creases).  Where an edge is rounded, the shading
 * groups of its two sides are joined. */
static void
loop_positions (const LrgMeshData *self,
                const guint32     *ids,
                gboolean           smooth,
                gdouble            crease,
                guint32           *groups,
                gdouble           *corners,
                gdouble           *middles)
{
	const gfloat       *positions = lrg_mesh_data_get_positions (self, NULL);
	guint               n = self->n_vertices;
	g_autofree Side    *sides = sorted_sides (self, ids);
	g_autofree gdouble *around = g_new0 (gdouble, (gsize) n * 3);   /* sum of all neighbours */
	g_autofree gdouble *along = g_new0 (gdouble, (gsize) n * 3);    /* of those over sharp edges */
	g_autofree guint32 *n_around = g_new0 (guint32, n);
	g_autofree guint32 *n_along = g_new0 (guint32, n);
	gdouble             least = cos (CLAMP (crease, 0.0, 180.0) * G_PI / 180.0);
	gsize               first;
	gsize               last;
	guint32             i;
	gint                k;

	for (first = 0; first < self->n_indices; first = last)
	{
		guint32       a = (guint32) (sides[first].key >> 32);
		guint32       b = (guint32) sides[first].key;
		const gfloat *pa = positions + (gsize) a * 3;
		const gfloat *pb = positions + (gsize) b * 3;
		gdouble       middle[3];
		gboolean      sharp;
		gsize         s;

		for (last = first + 1; last < self->n_indices && sides[last].key == sides[first].key; last++)
			;
		for (k = 0; k < 3; k++)
			middle[k] = 0.5 * ((gdouble) pa[k] + pb[k]);
		sharp = last - first != 2;
		if (!sharp && crease < 180.0)
		{
			gdouble normals[2][3];

			for (s = 0; s < 2; s++)
			{
				const guint32 *t = self->indices + sides[first + s].corner / 3 * 3;

				_lrg_mv_triangle (positions + (gsize) t[0] * 3, positions + (gsize) t[1] * 3,
				                  positions + (gsize) t[2] * 3, normals[s]);
				_lrg_mv_normalize (normals[s]);
			}
			sharp = _lrg_mv_dot (normals[0], normals[1]) <= least + 1e-9;
		}
		if (smooth && !sharp && a != b)
		{
			gdouble opposite[3] = { 0.0, 0.0, 0.0 };

			for (s = first; s < last; s++)
			{
				gsize         corner = next_corner (next_corner (sides[s].corner));
				const gfloat *p = positions + (gsize) self->indices[corner] * 3;

				for (k = 0; k < 3; k++)
					opposite[k] += p[k];
			}
			for (k = 0; k < 3; k++)
				middle[k] = 0.75 * middle[k] + 0.125 * opposite[k];
			/* the two sides may run the same way or not */
			for (s = 0; s < 2; s++)
			{
				guint32 v = self->indices[s == 0 ? sides[first].corner : next_corner (sides[first].corner)];
				guint32 w = self->indices[sides[first + 1].corner];

				if (ids[w] != ids[v])
					w = self->indices[next_corner (sides[first + 1].corner)];
				join_groups (groups, v, w);
			}
		}
		for (s = first; s < last; s++)
			memcpy (middles + (gsize) sides[s].corner * 3, middle, sizeof middle);
		if (a == b)
			continue;
		n_around[a]++;
		n_around[b]++;
		n_along[a] += sharp;
		n_along[b] += sharp;
		for (k = 0; k < 3; k++)
		{
			around[(gsize) a * 3 + (gsize) k] += pb[k];
			around[(gsize) b * 3 + (gsize) k] += pa[k];
			if (sharp)
			{
				along[(gsize) a * 3 + (gsize) k] += pb[k];
				along[(gsize) b * 3 + (gsize) k] += pa[k];
			}
		}
	}
	for (i = 0; i < n; i++)
	{
		const gfloat *p = positions + (gsize) i * 3;
		gdouble      *out = corners + (gsize) i * 3;

		for (k = 0; k < 3; k++)
			out[k] = p[k];
		if (!smooth || ids[i] != i || n_around[i] == 0 || n_along[i] > 2)
			continue;
		if (n_along[i] == 2)
		{
			/* on a sharp line or a border */
			for (k = 0; k < 3; k++)
				out[k] = 0.75 * p[k] + 0.125 * along[(gsize) i * 3 + (gsize) k];
		}
		else
		{
			gdouble count = n_around[i];
			gdouble share = count == 3.0 ? 3.0 / 16.0 : 3.0 / (8.0 * count);

			for (k = 0; k < 3; k++)
				out[k] = (1.0 - count * share) * p[k] + share * around[(gsize) i * 3 + (gsize) k];
		}
	}
}

static void
subdivide_once (LrgMeshData  *self,
                gboolean      smooth,
                gdouble       crease)
{
	g_autoptr(LrgMeshData) old = lrg_mesh_data_copy (self);
	g_autofree guint32    *ids = _lrg_modelling_position_ids (old);
	g_autofree guint32    *groups = _lrg_modelling_shading_groups (old, ids);
	g_autofree gdouble    *corners = g_new (gdouble, (gsize) old->n_vertices * 3);
	g_autofree gdouble    *middles = g_new (gdouble, old->n_indices * 3);
	g_autofree guint32    *middle_vertex = g_new (guint32, old->n_indices);   /* of each side */
	g_autofree guint32    *new_groups = NULL;
	g_autofree Side       *sides = NULL;
	gboolean               had_normals = lrg_mesh_data_has_attribute (old, LRG_MESH_ATTRIBUTE_NORMAL);
	guint32               *indices;
	gfloat                *positions;
	guint                  n = old->n_vertices;
	guint                  total = n;
	gsize                  i;
	guint                  l;
	gint                   k;

	loop_positions (old, ids, smooth, crease, groups, corners, middles);
	for (i = 0; i < n; i++)
		groups[i] = find_group (groups, (guint32) i);

	/* one new vertex for each pair of vertices */
	sides = sorted_sides (old, NULL);
	for (i = 0; i < old->n_indices; i++)
	{
		if (i == 0 || sides[i].key != sides[i - 1].key)
			total++;
		middle_vertex[sides[i].corner] = total - 1;
	}
	_lrg_mesh_data_resize_vertices (self, total);
	positions = lrg_mesh_data_edit_positions (self);
	for (i = 0; i < n; i++)
		for (k = 0; k < 3; k++)
			positions[i * 3 + (gsize) k] = (gfloat) corners[(gsize) ids[i] * 3 + (gsize) k];
	for (i = 0; i < old->n_indices; i++)
	{
		guint32 v = middle_vertex[sides[i].corner];
		guint   triangle = sides[i].corner / 3;
		gint    side = (gint) (sides[i].corner % 3);
		gfloat  u = side == 2 ? 0.0f : 0.5f;
		gfloat  w = side == 0 ? 0.0f : 0.5f;
		gint    a;

		if (i > 0 && sides[i].key == sides[i - 1].key)
			continue;
		for (k = 0; k < 3; k++)
			positions[(gsize) v * 3 + (gsize) k] = (gfloat) middles[(gsize) sides[i].corner * 3 + (gsize) k];
		for (a = LRG_MESH_ATTRIBUTE_NORMAL; a <= LRG_MESH_ATTRIBUTE_COLOR; a++)
			if (self->attrs[a] != NULL)
				interpolate_to (old, (LrgMeshAttribute) a, triangle, u, w,
				                (gfloat *) self->attrs[a] +
				                (gsize) v * _lrg_mesh_attribute_components ((LrgMeshAttribute) a));
		if (self->attrs[LRG_MESH_ATTRIBUTE_JOINTS] != NULL && self->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS] != NULL)
			lrg_mesh_data_interpolate_skin (old, triangle, u, w,
			                                (guint16 *) self->attrs[LRG_MESH_ATTRIBUTE_JOINTS] + (gsize) v * 4,
			                                (gfloat *) self->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS] + (gsize) v * 4);
		for (l = 0; l < self->layers->len; l++)
		{
			LrgMeshLayer *layer = (LrgMeshLayer *) g_ptr_array_index (self->layers, l);

			interpolate_layer_to (old, layer, triangle, u, w, layer->data + (gsize) v * layer->n_components);
		}
	}

	/* new vertices between the same two shading groups share a normal */
	new_groups = g_new (guint32, total);
	memcpy (new_groups, groups, (gsize) n * sizeof (guint32));
	g_free (sides);
	sides = sorted_sides (old, groups);
	{
		guint32 group = 0;

		for (i = 0; i < old->n_indices; i++)
		{
			if (i == 0 || sides[i].key != sides[i - 1].key)
				group = middle_vertex[sides[i].corner];
			new_groups[middle_vertex[sides[i].corner]] = group;
		}
	}

	/* each triangle becomes four in its place, so submeshes only grow */
	indices = g_new (guint32, old->n_indices * 4);
	for (i = 0; i < old->n_indices; i += 3)
	{
		const guint32 *t = old->indices + i;
		const guint32 *m = middle_vertex + i;
		guint32       *out = indices + i * 4;

		out[0] = t[0]; out[1] = m[0]; out[2] = m[2];
		out[3] = m[0]; out[4] = t[1]; out[5] = m[1];
		out[6] = m[2]; out[7] = m[1]; out[8] = t[2];
		out[9] = m[0]; out[10] = m[1]; out[11] = m[2];
	}
	_lrg_mesh_data_drop_faces (self);
	g_free (self->indices);
	self->indices = indices;
	self->n_indices = old->n_indices * 4;
	self->cap_indices = self->n_indices;
	for (i = 0; self->submeshes != NULL && i < self->submeshes->len; i++)
	{
		LrgMeshSubmesh *submesh = &g_array_index (self->submeshes, LrgMeshSubmesh, i);

		submesh->first *= 4;
		submesh->count *= 4;
	}
	if (had_normals)
		_lrg_modelling_group_normals (self, new_groups, FALSE);
}

gboolean
lrg_mesh_data_subdivide (LrgMeshData  *self,
                         guint         levels,
                         gboolean      smooth,
                         gfloat        crease_angle,
                         GError      **error)
{
	guint level;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (levels <= MAX_LEVELS, FALSE);
	g_return_val_if_fail (isfinite (crease_angle), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!_lrg_modelling_check_mesh (self, error))
		return FALSE;
	if (((guint64) lrg_mesh_data_get_n_triangles (self) << (2 * levels)) > MAX_TRIANGLES)
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		             "%u levels make %" G_GUINT64_FORMAT " triangles of %u, more than the limit of %" G_GUINT64_FORMAT,
		             levels, (guint64) lrg_mesh_data_get_n_triangles (self) << (2 * levels),
		             lrg_mesh_data_get_n_triangles (self), MAX_TRIANGLES);
		return FALSE;
	}
	if (levels > 0)
		lrg_mesh_data_remove_attribute (self, LRG_MESH_ATTRIBUTE_TANGENT);
	for (level = 0; level < levels; level++)
		subdivide_once (self, smooth, crease_angle);
	return TRUE;
}

/* ==========================================================================
 * Displacement
 * ========================================================================== */

gboolean
lrg_mesh_data_displace (LrgMeshData          *self,
                        LrgMeshDisplaceFunc   func,
                        gpointer              user_data,
                        const gchar          *mask_name,
                        GError              **error)
{
	g_autoptr(LrgMeshData) smooth = NULL;
	g_autofree guint32    *ids = NULL;
	g_autofree guint32    *groups = NULL;
	g_autofree gfloat     *moved = NULL;
	const gfloat          *mask;
	const gfloat          *positions;
	const gfloat          *normals;
	gboolean               had_normals;
	guint                  n;
	guint32                i;
	gint                   k;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (func != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!_lrg_modelling_check_mesh (self, error) || !_lrg_modelling_get_mask (self, mask_name, &mask, error))
		return FALSE;
	had_normals = lrg_mesh_data_has_attribute (self, LRG_MESH_ATTRIBUTE_NORMAL);
	ids = _lrg_modelling_position_ids (self);
	groups = _lrg_modelling_shading_groups (self, ids);
	/* one direction for each place, also at hard edges */
	smooth = lrg_mesh_data_copy (self);
	_lrg_modelling_group_normals (smooth, ids, FALSE);
	normals = lrg_mesh_data_get_normals (smooth, NULL);
	positions = lrg_mesh_data_get_positions (self, NULL);
	n = lrg_mesh_data_get_n_vertices (self);
	moved = g_new (gfloat, (gsize) n * 3);
	for (i = 0; i < n; i++)
	{
		gsize  at = (gsize) i * 3;
		gfloat distance;

		if (ids[i] != i)
		{
			memcpy (moved + at, moved + (gsize) ids[i] * 3, 3 * sizeof (gfloat));
			continue;
		}
		distance = func (self, i, positions + at, normals + at, user_data);
		if (mask != NULL)
			distance *= CLAMP (mask[i], 0.0f, 1.0f);
		if (!isfinite (distance))
			distance = 0.0f;
		for (k = 0; k < 3; k++)
			moved[at + (gsize) k] = positions[at + (gsize) k] + normals[at + (gsize) k] * distance;
	}
	memcpy (lrg_mesh_data_edit_positions (self), moved, (gsize) n * 3 * sizeof (gfloat));
	if (had_normals)
		_lrg_modelling_group_normals (self, groups, FALSE);
	lrg_mesh_data_remove_attribute (self, LRG_MESH_ATTRIBUTE_TANGENT);
	return TRUE;
}

typedef struct
{
	gfloat  amplitude;
	gfloat  frequency;
	gint    octaves;
	guint32 seed;
} Noise;

static gfloat
noise_distance (const LrgMeshData *mesh,
                guint              vertex,
                const gfloat      *point,
                const gfloat      *normal,
                gpointer           user_data)
{
	const Noise *noise = (const Noise *) user_data;

	return noise->amplitude * lrg_noise_fbm3 (point[0] * noise->frequency, point[1] * noise->frequency,
	                                          point[2] * noise->frequency, noise->octaves, 2.0f, 0.5f, 0.0f,
	                                          noise->seed);
}

gboolean
lrg_mesh_data_displace_noise (LrgMeshData  *self,
                              gfloat        amplitude,
                              gfloat        frequency,
                              gint          octaves,
                              guint32       seed,
                              const gchar  *mask,
                              GError      **error)
{
	Noise noise;

	g_return_val_if_fail (self != NULL, FALSE);
	g_return_val_if_fail (isfinite (amplitude) && isfinite (frequency), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	noise.amplitude = amplitude;
	noise.frequency = frequency;
	noise.octaves = CLAMP (octaves, 1, 16);
	noise.seed = seed;
	return lrg_mesh_data_displace (self, noise_distance, &noise, mask, error);
}

/* ==========================================================================
 * Attribute transfer
 * ========================================================================== */

typedef struct
{
	LrgMeshData       *mesh;
	const LrgMeshData *source;
	LrgMeshSurface    *surface;
	gfloat            *points;       /* where each vertex looks */
	guint32           *submeshes;    /* of each triangle */
} Transfer;

static void
transfer_vertices (gsize    first,
                   gsize    last,
                   gpointer user_data)
{
	Transfer    *t = (Transfer *) user_data;
	LrgMeshData *mesh = t->mesh;
	gsize        i;
	guint        l;

	for (i = first; i < last; i++)
	{
		LrgMeshPoint point;

		if (!lrg_mesh_surface_closest_point (t->surface, t->points + i * 3, G_MAXFLOAT, &point))
			continue;
		if (mesh->attrs[LRG_MESH_ATTRIBUTE_COLOR] != NULL)
			interpolate_to (t->source, LRG_MESH_ATTRIBUTE_COLOR, point.triangle, point.u, point.v,
			                (gfloat *) mesh->attrs[LRG_MESH_ATTRIBUTE_COLOR] + i * 4);
		if (mesh->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS] != NULL)
			lrg_mesh_data_interpolate_skin (t->source, point.triangle, point.u, point.v,
			                                (guint16 *) mesh->attrs[LRG_MESH_ATTRIBUTE_JOINTS] + i * 4,
			                                (gfloat *) mesh->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS] + i * 4);
		for (l = 0; l < mesh->layers->len; l++)
		{
			LrgMeshLayer *layer = (LrgMeshLayer *) g_ptr_array_index (mesh->layers, l);

			interpolate_layer_to (t->source, layer, point.triangle, point.u, point.v,
			                      layer->data + i * layer->n_components);
		}
	}
}

static void
transfer_triangles (gsize    first,
                    gsize    last,
                    gpointer user_data)
{
	Transfer      *t = (Transfer *) user_data;
	const gfloat  *positions = lrg_mesh_data_get_positions (t->mesh, NULL);
	const guint32 *indices = lrg_mesh_data_get_indices (t->mesh, NULL);
	gsize          i;
	gint           k;

	for (i = first; i < last; i++)
	{
		const guint32 *c = indices + i * 3;
		LrgMeshPoint   point;
		gfloat         middle[3];

		for (k = 0; k < 3; k++)
			middle[k] = (positions[(gsize) c[0] * 3 + (gsize) k] + positions[(gsize) c[1] * 3 + (gsize) k] +
			             positions[(gsize) c[2] * 3 + (gsize) k]) / 3.0f;
		t->submeshes[i] = 0;
		if (lrg_mesh_surface_closest_point (t->surface, middle, G_MAXFLOAT, &point))
			t->submeshes[i] = lrg_mesh_data_get_triangle_submesh (t->source, point.triangle);
	}
}

/* Reproduces the submeshes and slots of the source, all triangles in the
 * first, then moves them. */
static void
transfer_submeshes (Transfer *t,
                    guint     n_threads)
{
	guint               n = lrg_mesh_data_get_n_triangles (t->mesh);
	g_autofree guint32 *indices = NULL;
	guint               i;

	t->submeshes = g_new (guint32, n);
	_lrg_modelling_parallel (n, 512, n_threads, transfer_triangles, t);
	indices = (guint32 *) g_memdup2 (lrg_mesh_data_get_indices (t->mesh, NULL), (gsize) n * 3 * sizeof (guint32));
	lrg_mesh_data_set_indices (t->mesh, NULL, 0);
	lrg_mesh_data_clear_submeshes (t->mesh);
	for (i = 0; i < lrg_mesh_data_get_n_submeshes (t->source); i++)
	{
		const gchar *name = NULL;
		guint        slot = 0;

		lrg_mesh_data_get_submesh (t->source, i, &name, &slot, NULL, NULL);
		lrg_mesh_data_begin_submesh (t->mesh, name, slot);
		if (i == 0)
			lrg_mesh_data_add_indices (t->mesh, indices, (gsize) n * 3);
	}
	for (i = 0; i < lrg_mesh_data_get_n_material_slots (t->source); i++)
	{
		const gchar *name = lrg_mesh_data_get_material_slot_name (t->source, i);

		if (name != NULL)
			lrg_mesh_data_set_material_slot_name (t->mesh, i, name);
	}
	if (!lrg_mesh_data_assign_submeshes (t->mesh, t->submeshes, n))
		g_warn_if_reached ();
	g_clear_pointer (&t->submeshes, g_free);
}

gboolean
lrg_mesh_data_transfer_attributes (LrgMeshData        *self,
                                   const LrgMeshData  *source,
                                   GError            **error)
{
	g_autoptr(LrgMeshSurface) surface = NULL;
	Transfer                  transfer;
	guint                     threads = _lrg_modelling_n_threads (0);
	guint                     i;

	g_return_val_if_fail (self != NULL && source != NULL, FALSE);
	g_return_val_if_fail (self != source, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (!_lrg_modelling_check_mesh (self, error) || !_lrg_modelling_check_mesh (source, error))
		return FALSE;
	surface = lrg_mesh_surface_new (source, NULL, error);
	if (surface == NULL)
		return FALSE;
	transfer.mesh = self;
	transfer.source = lrg_mesh_surface_get_mesh (surface);
	transfer.surface = surface;
	transfer.submeshes = NULL;
	transfer.points = NULL;

	lrg_mesh_data_remove_attribute (self, LRG_MESH_ATTRIBUTE_COLOR);
	lrg_mesh_data_remove_attribute (self, LRG_MESH_ATTRIBUTE_JOINTS);
	lrg_mesh_data_remove_attribute (self, LRG_MESH_ATTRIBUTE_WEIGHTS);
	while (lrg_mesh_data_get_n_layers (self) > 0)
	{
		g_autofree gchar *name = g_strdup (lrg_mesh_data_get_layer_name (self, 0));

		lrg_mesh_data_remove_layer (self, name);
	}
	if (lrg_mesh_data_has_attribute (source, LRG_MESH_ATTRIBUTE_COLOR))
		lrg_mesh_data_edit_colors (self);
	if (lrg_mesh_data_has_attribute (source, LRG_MESH_ATTRIBUTE_JOINTS) &&
	    lrg_mesh_data_has_attribute (source, LRG_MESH_ATTRIBUTE_WEIGHTS))
	{
		lrg_mesh_data_edit_joints (self);
		lrg_mesh_data_edit_weights (self);
	}
	for (i = 0; i < source->layers->len; i++)
	{
		const LrgMeshLayer *layer = (const LrgMeshLayer *) g_ptr_array_index (source->layers, i);

		lrg_mesh_data_add_layer (self, layer->name, layer->n_components, layer->default_value);
	}
	if (self->attrs[LRG_MESH_ATTRIBUTE_COLOR] != NULL || self->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS] != NULL ||
	    self->layers->len > 0)
	{
		transfer.points = _lrg_modelling_sample_points (self);
		_lrg_modelling_parallel (lrg_mesh_data_get_n_vertices (self), 512, threads, transfer_vertices, &transfer);
		g_free (transfer.points);
	}
	transfer_submeshes (&transfer, threads);
	return TRUE;
}

/* ==========================================================================
 * Remesh and booleans
 * ========================================================================== */

typedef struct
{
	LrgMeshField   *a;
	LrgMeshField   *b;      /* NULL to remesh */
	LrgMeshBoolean  operation;
	gfloat          smooth;
} Combination;

static gfloat
combined_distance (const gfloat p[3],
                   gpointer     user_data)
{
	const Combination *c = (const Combination *) user_data;
	gfloat             da = lrg_mesh_field_distance (c->a, p);
	gfloat             db;

	if (c->b == NULL)
		return da;
	db = lrg_mesh_field_distance (c->b, p);
	switch (c->operation)
	{
	case LRG_MESH_BOOLEAN_SUBTRACT:
		return -lrg_sdf_smooth_union (-da, db, c->smooth);
	case LRG_MESH_BOOLEAN_INTERSECT:
		return lrg_sdf_smooth_intersect (da, db, c->smooth);
	case LRG_MESH_BOOLEAN_UNION:
	default:
		return lrg_sdf_smooth_union (da, db, c->smooth);
	}
}

static LrgMeshData *
mesh_combination (Combination        *c,
                  const LrgMeshData  *source,
                  gfloat             *min,
                  gfloat             *max,
                  gfloat              cell_size,
                  gboolean            sharp,
                  GError            **error)
{
	g_autoptr(LrgSdfMesher) mesher = lrg_sdf_mesher_new ();
	g_autoptr(LrgMeshData)  mesh = NULL;
	gfloat                  longest = 0.0f;
	gint                    k;

	for (k = 0; k < 3; k++)
	{
		if (max[k] < min[k])
		{
			g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY,
			                     "nothing is left of the meshes");
			return NULL;
		}
		longest = MAX (longest, max[k] - min[k]);
	}
	if (!(cell_size > 0.0f))
		cell_size = longest / REMESH_CELLS;
	if (!(cell_size > 0.0f))
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY, "the mesh has no size");
		return NULL;
	}
	for (k = 0; k < 3; k++)
	{
		/* no grid plane should lie exactly in a side of a box */
		min[k] -= cell_size * (1.13f + 0.11f * (gfloat) k) + 0.25f * c->smooth;
		max[k] += cell_size * (1.41f + 0.07f * (gfloat) k) + 0.25f * c->smooth;
	}
	lrg_sdf_mesher_set_bounds (mesher, min, max);
	lrg_sdf_mesher_set_cell_size (mesher, cell_size);
	lrg_sdf_mesher_set_threads (mesher, 0);
	/* distances to a mesh are exact */
	lrg_sdf_mesher_set_lipschitz (mesher, 1.01f);
	lrg_sdf_mesher_set_sharp (mesher, sharp);
	mesh = lrg_sdf_mesher_build (mesher, combined_distance, c, error);
	if (mesh == NULL || !lrg_mesh_data_transfer_attributes (mesh, source, error))
		return NULL;
	return (LrgMeshData *) g_steal_pointer (&mesh);
}

LrgMeshData *
lrg_mesh_data_remesh (const LrgMeshData  *self,
                      gfloat              cell_size,
                      gboolean            sharp,
                      GError            **error)
{
	g_autoptr(LrgMeshField) field = NULL;
	Combination             c;
	gfloat                  min[3];
	gfloat                  max[3];

	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (isfinite (cell_size) && cell_size >= 0.0f, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	field = lrg_mesh_field_new (self, error);
	if (field == NULL)
		return NULL;
	c.a = field;
	c.b = NULL;
	c.operation = LRG_MESH_BOOLEAN_UNION;
	c.smooth = 0.0f;
	lrg_mesh_data_get_bounds (self, min, max);
	return mesh_combination (&c, self, min, max, cell_size, sharp, error);
}

LrgMeshData *
lrg_mesh_data_boolean (const LrgMeshData  *a,
                       const LrgMeshData  *b,
                       LrgMeshBoolean      operation,
                       gfloat              cell_size,
                       gfloat              smooth,
                       GError            **error)
{
	g_autoptr(LrgMeshField) field_a = NULL;
	g_autoptr(LrgMeshField) field_b = NULL;
	g_autoptr(LrgMeshData)  both = NULL;
	Combination             c;
	gfloat                  min[3];
	gfloat                  max[3];
	gfloat                  min_b[3];
	gfloat                  max_b[3];
	gint                    k;

	g_return_val_if_fail (a != NULL && b != NULL, NULL);
	g_return_val_if_fail ((guint) operation <= LRG_MESH_BOOLEAN_INTERSECT, NULL);
	g_return_val_if_fail (isfinite (cell_size) && cell_size >= 0.0f, NULL);
	g_return_val_if_fail (isfinite (smooth) && smooth >= 0.0f, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	field_a = lrg_mesh_field_new (a, error);
	if (field_a == NULL)
		return NULL;
	field_b = lrg_mesh_field_new (b, error);
	if (field_b == NULL)
		return NULL;
	c.a = field_a;
	c.b = field_b;
	c.operation = operation;
	c.smooth = smooth;
	lrg_mesh_data_get_bounds (a, min, max);
	lrg_mesh_data_get_bounds (b, min_b, max_b);
	for (k = 0; k < 3; k++)
	{
		if (operation == LRG_MESH_BOOLEAN_UNION)
		{
			min[k] = MIN (min[k], min_b[k]);
			max[k] = MAX (max[k], max_b[k]);
		}
		else if (operation == LRG_MESH_BOOLEAN_INTERSECT)
		{
			min[k] = MAX (min[k], min_b[k]);
			max[k] = MIN (max[k], max_b[k]);
		}
	}
	both = lrg_mesh_data_copy (a);
	lrg_mesh_data_append (both, b, NULL);
	/* sharp in any case: a blend is round by itself, and the edges elsewhere
	 * should stay */
	return mesh_combination (&c, both, min, max, cell_size, TRUE, error);
}
