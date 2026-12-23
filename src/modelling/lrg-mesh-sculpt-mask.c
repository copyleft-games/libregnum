/* lrg-mesh-sculpt-mask.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshSculpt: what is done to the mask and the face sets as a whole, and
 * saving.
 */

#include "config.h"

#include <string.h>

#include "lrg-mesh-sculpt-private.h"
#include "../scene/lrg-mesh-data-bytes-private.h"

#define MAX_STEPS (1000)

/* ==========================================================================
 * Mask
 * ========================================================================== */

/* Writes a new mask, one value for each vertex of which the heads count. */
static void
write_mask (LrgMeshSculpt *self,
            const gfloat  *values)
{
	LrgSculptCore     *core = self->core;
	const gfloat      *mask = _lrg_sculpt_core_mask (core, TRUE);
	g_autoptr(GArray)  points = g_array_new (FALSE, FALSE, sizeof (guint32));
	gboolean           alone = _lrg_mesh_sculpt_open_edit (self);
	guint32            p;

	for (p = 0; p < core->mesh->n_vertices; p++)
	{
		if (core->point[p] != p || mask[p] == values[p])
			continue;
		_lrg_sculpt_core_set_mask (core, p, values[p]);
		g_array_append_val (points, p);
	}
	_lrg_sculpt_core_touched (core, (const guint32 *) (gpointer) points->data, points->len);
	_lrg_mesh_sculpt_close_edit (self, alone);
}

/* A copy of the mask. */
static gfloat *
copy_mask (LrgMeshSculpt *self)
{
	return (gfloat *) g_memdup2 (_lrg_sculpt_core_mask (self->core, TRUE),
	                             MAX (self->core->mesh->n_vertices, 1) * sizeof (gfloat));
}

void
lrg_mesh_sculpt_clear_mask (LrgMeshSculpt *self)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	if (_lrg_sculpt_core_mask (self->core, FALSE) != NULL)
		lrg_mesh_sculpt_fill_mask (self, 0.0f);
}

void
lrg_mesh_sculpt_fill_mask (LrgMeshSculpt *self,
                           gfloat         value)
{
	g_autofree gfloat *values = NULL;
	guint              i;

	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (isfinite (value));

	values = g_new (gfloat, MAX (self->core->mesh->n_vertices, 1));
	for (i = 0; i < self->core->mesh->n_vertices; i++)
		values[i] = CLAMP (value, 0.0f, 1.0f);
	write_mask (self, values);
}

void
lrg_mesh_sculpt_invert_mask (LrgMeshSculpt *self)
{
	g_autofree gfloat *values = NULL;
	guint              i;

	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	values = copy_mask (self);
	for (i = 0; i < self->core->mesh->n_vertices; i++)
		values[i] = 1.0f - CLAMP (values[i], 0.0f, 1.0f);
	write_mask (self, values);
}

typedef struct
{
	LrgSculptCore *core;
	const gfloat  *in;
	gfloat        *out;
	gint           way;       /* 0 blurs, 1 grows, -1 shrinks */
} Spread;

static void
spread (gsize    first,
        gsize    last,
        gpointer user_data)
{
	const Spread     *job = (const Spread *) user_data;
	g_autoptr(GArray) around = g_array_new (FALSE, FALSE, sizeof (guint32));
	gsize             i;
	guint             j;

	for (i = first; i < last; i++)
	{
		gfloat value = job->in[i];
		gfloat sum = 0.0f;

		if (job->core->point[i] != i)
			continue;
		_lrg_sculpt_core_neighbours (job->core, (guint32) i, TRUE, around, NULL);
		for (j = 0; j < around->len; j++)
		{
			gfloat other = job->in[g_array_index (around, guint32, j)];

			sum += other;
			if (job->way > 0)
				value = MAX (value, other);
			else if (job->way < 0)
				value = MIN (value, other);
		}
		if (job->way == 0 && around->len > 0)
			value = 0.5f * value + 0.5f * sum / (gfloat) around->len;
		job->out[i] = value;
	}
}

static void
spread_mask (LrgMeshSculpt *self,
             gint           way,
             guint          steps)
{
	g_autofree gfloat *values = copy_mask (self);
	g_autofree gfloat *other = copy_mask (self);
	Spread             job;
	guint              i;

	job.core = self->core;
	job.way = way;
	for (i = 0; i < MIN (steps, MAX_STEPS); i++)
	{
		gfloat *swap;

		job.in = values;
		job.out = other;
		_lrg_modelling_parallel (self->core->mesh->n_vertices, 4096,
		                         _lrg_sculpt_core_get_threads (self->core, self->core->mesh->n_vertices), spread, &job);
		swap = values;
		values = other;
		other = swap;
	}
	write_mask (self, values);
}

void
lrg_mesh_sculpt_blur_mask (LrgMeshSculpt *self,
                           guint          steps)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	spread_mask (self, 0, steps);
}

void
lrg_mesh_sculpt_grow_mask (LrgMeshSculpt *self,
                           gint           steps)
{
	g_return_if_fail (LRG_IS_MESH_SCULPT (self));

	steps = CLAMP (steps, -MAX_STEPS, MAX_STEPS);
	spread_mask (self, steps < 0 ? -1 : 1, (guint) ABS (steps));
}

/* ==========================================================================
 * Face sets
 * ========================================================================== */

const guint32 *
lrg_mesh_sculpt_get_face_sets (LrgMeshSculpt *self,
                               gsize         *n_triangles)
{
	if (n_triangles != NULL)
		*n_triangles = 0;
	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), NULL);

	if (n_triangles != NULL && self->core->sets != NULL)
		*n_triangles = self->core->mesh->n_indices / 3;
	return self->core->sets;
}

void
lrg_mesh_sculpt_mask_face_set (LrgMeshSculpt *self,
                               guint          face_set,
                               gfloat         value)
{
	g_autofree gfloat *values = NULL;
	guint32            c;

	g_return_if_fail (LRG_IS_MESH_SCULPT (self));
	g_return_if_fail (isfinite (value));

	values = copy_mask (self);
	for (c = 0; c < self->core->mesh->n_indices; c++)
		if ((self->core->sets != NULL ? self->core->sets[c / 3] : 0) == face_set)
			values[_lrg_sculpt_core_corner_point (self->core, c)] = CLAMP (value, 0.0f, 1.0f);
	write_mask (self, values);
}

/* Whether all corners of @t are masked by a half. */
static gboolean
is_masked (const LrgSculptCore *core,
           const gfloat        *mask,
           guint32              t)
{
	const guint32 *v = core->mesh->indices + (gsize) t * 3;

	return mask != NULL && mask[v[0]] >= 0.5f && mask[v[1]] >= 0.5f && mask[v[2]] >= 0.5f;
}

guint
lrg_mesh_sculpt_face_set_from_mask (LrgMeshSculpt *self,
                                    guint          face_set)
{
	LrgSculptCore *core;
	const gfloat  *mask;
	gboolean       alone;
	guint          n = 0;
	guint32        t;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), 0);

	core = self->core;
	mask = _lrg_sculpt_core_mask (core, FALSE);
	alone = _lrg_mesh_sculpt_open_edit (self);
	for (t = 0; t < core->mesh->n_indices / 3; t++)
	{
		if (!is_masked (core, mask, t) || (core->sets != NULL ? core->sets[t] : 0) == face_set)
			continue;
		_lrg_sculpt_core_set_set (core, t, face_set);
		_lrg_sculpt_core_touched (core, &core->point[core->mesh->indices[(gsize) t * 3]], 1);
		n++;
	}
	_lrg_mesh_sculpt_close_edit (self, alone);
	return n;
}

/* g_int64_hash() puts neighbouring numbers into the same few buckets. */
static guint
hash_edge (gconstpointer key)
{
	guint64 h = *(const guint64 *) key * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15);

	return (guint) (h ^ (h >> 32));
}

LrgMeshData *
lrg_mesh_sculpt_extract_mask (LrgMeshSculpt  *self,
                              gfloat          thickness,
                              GError        **error)
{
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autofree gboolean   *remove = NULL;
	g_autoptr(GHashTable)  edges = NULL;
	g_autofree guint32    *ids = NULL;
	LrgSculptCore         *core;
	const gfloat          *mask;
	const gfloat          *normals;
	gfloat                *positions;
	guint                  n_triangles;
	guint                  n;
	guint32                t;
	guint32                i;
	gint                   k;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), NULL);
	g_return_val_if_fail (isfinite (thickness) && thickness >= 0.0f, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	core = self->core;
	mask = _lrg_sculpt_core_mask (core, FALSE);
	n_triangles = (guint) (core->mesh->n_indices / 3);
	remove = g_new0 (gboolean, MAX (n_triangles, 1));
	for (t = 0; t < n_triangles; t++)
		remove[t] = !is_masked (core, mask, t);
	mesh = lrg_mesh_data_copy (core->mesh);
	lrg_mesh_data_remove_triangles (mesh, remove, n_triangles);
	lrg_mesh_data_remove_unused_vertices (mesh);
	lrg_mesh_data_remove_layer (mesh, LRG_MESH_SCULPT_MASK_LAYER);
	n_triangles = lrg_mesh_data_get_n_triangles (mesh);
	if (n_triangles == 0)
	{
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_EMPTY, "no triangle is masked");
		return NULL;
	}
	if (thickness == 0.0f)
		return (LrgMeshData *) g_steal_pointer (&mesh);

	/* a second sheet inside, turned round, and a wall along open edges */
	n = lrg_mesh_data_get_n_vertices (mesh);
	ids = _lrg_modelling_position_ids (mesh);
	{
		g_autofree guint32 *source = g_new (guint32, n);

		for (i = 0; i < n; i++)
			source[i] = i;
		_lrg_mesh_data_duplicate_vertices (mesh, source, n);
	}
	normals = lrg_mesh_data_get_normals (mesh, NULL);
	positions = lrg_mesh_data_edit_positions (mesh);
	/* the outer sheet moves: what lies below stays where the body is.  All
	 * vertices of a point go the same way, or seams would open. */
	{
		g_autofree gdouble *ways = g_new0 (gdouble, (gsize) n * 3);

		for (i = 0; i < n; i++)
			for (k = 0; k < 3; k++)
				ways[(gsize) ids[i] * 3 + (gsize) k] += normals[(gsize) i * 3 + (gsize) k];
		for (i = 0; i < n; i++)
			if (ids[i] == i)
				_lrg_mv_normalize (ways + (gsize) i * 3);
		for (i = 0; i < n; i++)
			for (k = 0; k < 3; k++)
				positions[(gsize) i * 3 + (gsize) k] += (gfloat) (thickness * ways[(gsize) ids[i] * 3 + (gsize) k]);
	}
	/* an edge without its opposite is open */
	edges = g_hash_table_new_full (hash_edge, g_int64_equal, g_free, NULL);
	for (i = 0; i < n_triangles * 3; i++)
	{
		const guint32 *indices = lrg_mesh_data_get_indices (mesh, NULL);
		guint64        key = ((guint64) ids[indices[i]] << 32) | ids[indices[i % 3 == 2 ? i - 2 : i + 1]];

		g_hash_table_add (edges, g_memdup2 (&key, sizeof key));
	}
	for (i = 0; i < n_triangles * 3; i++)
	{
		const guint32 *indices = lrg_mesh_data_get_indices (mesh, NULL);
		guint32        a = indices[i];
		guint32        b = indices[i % 3 == 2 ? i - 2 : i + 1];
		guint64        back = ((guint64) ids[b] << 32) | ids[a];

		if (!g_hash_table_contains (edges, &back))
			lrg_mesh_data_add_quad (mesh, a, a + n, b + n, b);
	}
	for (i = 0; i < n_triangles; i++)
	{
		const guint32 *v = lrg_mesh_data_get_indices (mesh, NULL) + (gsize) i * 3;

		lrg_mesh_data_add_triangle (mesh, v[0] + n, v[2] + n, v[1] + n);
	}
	lrg_mesh_data_compute_normals (mesh, 60.0f);
	return (LrgMeshData *) g_steal_pointer (&mesh);
}

/* ==========================================================================
 * Saving
 * ========================================================================== */

/* Numbers of vertices as distances from their own, which are mostly 0. */
static guint32 *
relative (const guint32 *numbers,
          guint          n,
          gboolean       back)
{
	guint32 *out = g_new (guint32, MAX (n, 1));
	guint32  i;

	for (i = 0; i < n; i++)
		out[i] = back ? numbers[i] + i : numbers[i] - i;
	return out;
}

GBytes *
lrg_mesh_sculpt_save (LrgMeshSculpt     *self,
                      const LrgMeshData *base)
{
	LrgSculptCore      *core;
	LrgMeshNumbers      numbers[4];
	g_autofree guint32 *point = NULL;
	g_autofree guint32 *next = NULL;
	g_autofree guint32 *group = NULL;
	guint               n;

	g_return_val_if_fail (LRG_IS_MESH_SCULPT (self), NULL);
	g_return_val_if_fail (!self->in_stroke, NULL);

	/* the points too: strokes done after loading then do the same as
	 * without it.  Normals follow from them. */
	core = self->core;
	n = core->mesh->n_vertices;
	numbers[0].name = "point";
	numbers[0].numbers = point = relative (core->point, n, FALSE);
	numbers[1].name = "next";
	numbers[1].numbers = next = relative (core->next, n, FALSE);
	numbers[2].name = "group";
	numbers[2].numbers = group = relative (core->group, n, FALSE);
	numbers[0].n = numbers[1].n = numbers[2].n = n;
	numbers[3].name = "sets";
	numbers[3].numbers = core->sets;
	numbers[3].n = core->mesh->n_indices / 3;
	return _lrg_mesh_data_encode (core->mesh, base, FALSE, numbers, core->sets != NULL ? 4 : 3);
}

LrgMeshSculpt *
lrg_mesh_sculpt_new_from_bytes (GBytes             *bytes,
                                const LrgMeshData  *base,
                                GError            **error)
{
	static const gchar    *names[3] = { "point", "next", "group" };
	g_autoptr(LrgMeshData) mesh = NULL;
	g_autoptr(GHashTable)  numbers = NULL;
	guint32               *links[3] = { NULL, NULL, NULL };
	const GArray          *array;
	LrgSculptCore         *core = NULL;
	gint                   k;

	g_return_val_if_fail (bytes != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	mesh = _lrg_mesh_data_decode (bytes, base, &numbers, error);
	if (mesh == NULL)
		return NULL;
	for (k = 0; k < 3; k++)
	{
		array = (const GArray *) g_hash_table_lookup (numbers, names[k]);
		if (array != NULL && array->len == mesh->n_vertices)
			links[k] = relative ((const guint32 *) (gpointer) array->data, array->len, TRUE);
	}
	if (links[0] != NULL && links[1] != NULL && links[2] != NULL)
		core = _lrg_sculpt_core_new_linked (mesh, links[0], links[1], links[2], error);
	else
		/* a plain .rmesh file will do as well */
		core = _lrg_sculpt_core_new (mesh, error);
	for (k = 0; k < 3; k++)
		g_free (links[k]);
	if (core == NULL)
		return NULL;
	array = (const GArray *) g_hash_table_lookup (numbers, "sets");
	if (array != NULL && array->len == core->mesh->n_indices / 3)
		memcpy (_lrg_sculpt_core_ensure_sets (core), array->data, (gsize) array->len * sizeof (guint32));
	return _lrg_mesh_sculpt_new_for_core (core);
}
