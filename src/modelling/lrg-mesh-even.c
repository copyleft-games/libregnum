/* lrg-mesh-even.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * lrg_mesh_data_remesh_even(): even triangles on the same surface (after
 * Botsch and Kobbelt, "A remeshing approach to multiresolution modeling",
 * 2004), with the cutting, joining and turning of the sculpting core.
 */

#include "config.h"

#include <string.h>

#include "lrg-mesh-modify.h"
#include "lrg-sculpt-core-private.h"

/* some 600 bytes each while they are made */
#define MAX_VERTICES (10000000u)

typedef struct
{
	LrgSculptCore  *core;
	LrgMeshSurface *surface;
	gfloat          reach;       /* how far the surface may be away */
	const guint32  *points;
	gfloat         *to;          /* 3 for each point */
	LrgMeshPoint   *on;          /* where that is on the surface */
	guint8         *moves;
} Slide;

/* Finds where points go: the middle of their neighbours, along the surface,
 * then onto it. */
static void
find_places (gsize    first,
             gsize    last,
             gpointer user_data)
{
	Slide            *slide = (Slide *) user_data;
	LrgSculptCore    *core = slide->core;
	g_autoptr(GArray) around = g_array_new (FALSE, FALSE, sizeof (guint32));
	gsize             i;
	guint             j;
	gint              k;

	for (i = first; i < last; i++)
	{
		guint32       p = slide->points[i];
		const gfloat *at = _lrg_sculpt_core_position (core, p);
		const gfloat *normal = core->normals + (gsize) p * 3;
		gdouble       middle[3] = { 0.0, 0.0, 0.0 };
		gdouble       up = 0.0;
		gfloat        to[3];

		slide->moves[i] = FALSE;
		if (!_lrg_sculpt_core_is_free (core, p, around))
			continue;
		_lrg_sculpt_core_neighbours (core, p, TRUE, around, NULL);
		for (j = 0; j < around->len; j++)
			for (k = 0; k < 3; k++)
				middle[k] += ((gdouble) _lrg_sculpt_core_position (core, g_array_index (around, guint32, j))[k] - at[k]) /
				             around->len;
		for (k = 0; k < 3; k++)
			up += middle[k] * normal[k];
		for (k = 0; k < 3; k++)
			to[k] = (gfloat) (at[k] + middle[k] - normal[k] * up);
		if (!lrg_mesh_surface_closest_point (slide->surface, to, slide->reach, &slide->on[i]))
			continue;
		/* not to the other side of something thin */
		if (slide->on[i].normal[0] * normal[0] + slide->on[i].normal[1] * normal[1] +
		    slide->on[i].normal[2] * normal[2] < 0.3f)
			continue;
		memcpy (slide->to + i * 3, slide->on[i].position, 3 * sizeof (gfloat));
		slide->moves[i] = TRUE;
	}
}

/* Whether no triangle at @p turns round when it goes to @to. */
static gboolean
stays_upright (const LrgSculptCore *core,
               guint32              p,
               const gfloat        *to)
{
	guint32 c;

	for (c = core->first[p]; c != SC_NONE; c = core->next_corner[c])
	{
		const gfloat *b = _lrg_sculpt_core_position (core, core->mesh->indices[c / 3 * 3 + (c + 1) % 3]);
		const gfloat *d = _lrg_sculpt_core_position (core, core->mesh->indices[c / 3 * 3 + (c + 2) % 3]);
		gdouble       old[3];
		gdouble       now[3];

		_lrg_mv_triangle (_lrg_sculpt_core_position (core, p), b, d, old);
		_lrg_mv_triangle (to, b, d, now);
		if (!_lrg_mv_normalize (now) || (_lrg_mv_normalize (old) && _lrg_mv_dot (old, now) < 0.2))
			return FALSE;
	}
	return TRUE;
}

/* The attributes of the source at a place, for the only vertex of a point. */
static void
take_attributes (LrgSculptCore      *core,
                 const LrgMeshData  *source,
                 guint32             v,
                 const LrgMeshPoint *on)
{
	LrgMeshData *mesh = core->mesh;
	guint        i;

	for (i = 0; i < LRG_MESH_N_ATTRIBUTES; i++)
	{
		guint  n = _lrg_mesh_attribute_components ((LrgMeshAttribute) i);
		gfloat value[4] = { 0.0f, 0.0f, 0.0f, 0.0f };      /* always written whole */

		if (mesh->attrs[i] == NULL || i == LRG_MESH_ATTRIBUTE_POSITION || i == LRG_MESH_ATTRIBUTE_NORMAL ||
		    i == LRG_MESH_ATTRIBUTE_JOINTS || i == LRG_MESH_ATTRIBUTE_WEIGHTS)
			continue;
		lrg_mesh_data_interpolate (source, (LrgMeshAttribute) i, on->triangle, on->u, on->v, value);
		memcpy ((gfloat *) mesh->attrs[i] + (gsize) v * n, value, n * sizeof (gfloat));
	}
	if (mesh->attrs[LRG_MESH_ATTRIBUTE_JOINTS] != NULL && mesh->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS] != NULL)
		lrg_mesh_data_interpolate_skin (source, on->triangle, on->u, on->v,
		                                (guint16 *) mesh->attrs[LRG_MESH_ATTRIBUTE_JOINTS] + (gsize) v * 4,
		                                (gfloat *) mesh->attrs[LRG_MESH_ATTRIBUTE_WEIGHTS] + (gsize) v * 4);
	for (i = 0; i < mesh->layers->len; i++)
	{
		LrgMeshLayer *layer = (LrgMeshLayer *) g_ptr_array_index (mesh->layers, i);
		gfloat        value[4];

		lrg_mesh_data_interpolate_layer (source, layer->name, on->triangle, on->u, on->v, value);
		memcpy (layer->data + (gsize) v * layer->n_components, value, layer->n_components * sizeof (gfloat));
	}
}

static void
spread_evenly (LrgSculptCore     *core,
               LrgMeshSurface    *surface,
               const LrgMeshData *source,
               gfloat             reach)
{
	g_autoptr(GArray)        points = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray)        moved = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autofree gfloat       *to = NULL;
	g_autofree LrgMeshPoint *on = NULL;
	g_autofree guint8       *moves = NULL;
	Slide                    slide;
	guint32                  i;

	for (i = 0; i < core->mesh->n_vertices; i++)
		if (core->point[i] == i)
			g_array_append_val (points, i);
	slide.core = core;
	slide.surface = surface;
	slide.reach = reach;
	slide.points = (const guint32 *) (gpointer) points->data;
	slide.to = to = g_new (gfloat, (gsize) points->len * 3 + 1);
	slide.on = on = g_new (LrgMeshPoint, points->len + 1);
	slide.moves = moves = g_new0 (guint8, points->len + 1);
	_lrg_modelling_parallel (points->len, 512, _lrg_modelling_n_threads (0), find_places, &slide);
	for (i = 0; i < points->len; i++)
	{
		guint32 p = g_array_index (points, guint32, i);

		if (!moves[i] || !stays_upright (core, p, to + (gsize) i * 3))
			continue;
		_lrg_sculpt_core_move_point (core, p, to + (gsize) i * 3);
		take_attributes (core, source, p, &on[i]);
		g_array_append_val (moved, p);
	}
	_lrg_sculpt_core_moved (core, (const guint32 *) (gpointer) moved->data, moved->len);
}

/* Cuts until no edge is longer: one call of the core stops after a million
 * cuts, which is less than a large surface needs.  FALSE when there would be
 * more than MAX_VERTICES. */
static gboolean
cut_all (LrgSculptCore *core,
         const gdouble *center,
         gdouble        radius,
         gdouble        longest)
{
	guint before;

	do
	{
		before = core->mesh->n_vertices;
		_lrg_sculpt_core_begin (core);
		_lrg_sculpt_core_refine (core, center, radius, longest, 0.0, MAX_VERTICES);
		_lrg_sculpt_edit_free (_lrg_sculpt_core_finish (core));
	} while (core->mesh->n_vertices < MAX_VERTICES && core->mesh->n_vertices - before >= SC_MAX_CHANGES);
	return core->mesh->n_vertices < MAX_VERTICES;
}

LrgMeshData *
lrg_mesh_data_remesh_even (const LrgMeshData  *self,
                           gfloat              edge_length,
                           gfloat              crease_angle,
                           guint               iterations,
                           GError            **error)
{
	g_autoptr(LrgMeshData)    source = NULL;
	g_autoptr(LrgMeshSurface) surface = NULL;
	LrgSculptCore            *core;
	LrgMeshData              *out;
	gfloat                    min[3];
	gfloat                    max[3];
	gdouble                   center[3];
	gdouble                   radius = 0.0;
	gfloat                    longest = 0.0f;
	gboolean                  fits;
	guint                     i;
	gint                      k;

	g_return_val_if_fail (self != NULL, NULL);
	g_return_val_if_fail (isfinite (edge_length) && edge_length >= 0.0f, NULL);
	g_return_val_if_fail (isfinite (crease_angle), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!_lrg_modelling_check_mesh (self, error))
		return NULL;
	source = lrg_mesh_data_copy (self);
	if (crease_angle < 180.0f)
		lrg_mesh_data_compute_normals (source, MAX (crease_angle, 0.0f));
	core = _lrg_sculpt_core_new (source, error);
	if (core == NULL)
		return NULL;
	lrg_mesh_data_get_bounds (self, min, max);
	for (k = 0; k < 3; k++)
	{
		center[k] = 0.5 * ((gdouble) min[k] + max[k]);
		radius += ((gdouble) max[k] - min[k]) * ((gdouble) max[k] - min[k]);
		longest = MAX (longest, max[k] - min[k]);
	}
	if (!(edge_length > 0.0f))
		edge_length = longest / 64.0f;
	/* no triangle with edges up to 4/3 of the length covers more than 0.77 of
	 * its square, and there are two of them for each vertex */
	fits = edge_length > longest * 1e-5f &&
	       lrg_mesh_data_get_surface_area (source) / (1.54 * edge_length * edge_length) < MAX_VERTICES;
	if (!fits)
	{
		_lrg_sculpt_core_free (core);
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		                     "edges that short would need too many triangles");
		return NULL;
	}
	surface = lrg_mesh_surface_new (source, NULL, error);
	if (surface == NULL)
	{
		_lrg_sculpt_core_free (core);
		return NULL;
	}
	radius = sqrt (radius) + edge_length;
	if (!cut_all (core, center, radius, edge_length * 4.0 / 3.0))
	{
		_lrg_sculpt_core_free (core);
		g_set_error_literal (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT,
		                     "edges that short would need too many triangles");
		return NULL;
	}
	for (i = 0; i < CLAMP (iterations, 1, 100); i++)
	{
		_lrg_sculpt_core_begin (core);
		_lrg_sculpt_core_refine (core, center, radius, edge_length * 4.0 / 3.0, edge_length * 0.75, MAX_VERTICES);
		spread_evenly (core, surface, source, edge_length * 2.0f);
		/* the way back is not needed */
		_lrg_sculpt_edit_free (_lrg_sculpt_core_finish (core));
	}
	out = lrg_mesh_data_copy (core->mesh);
	_lrg_sculpt_core_free (core);
	return out;
}
