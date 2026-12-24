/* lrg-modelling-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Helpers shared by the modelling sources: parallel loops, topology of a
 * mesh found through its positions, and normals that keep the existing
 * hard edges.
 */

#pragma once

#include <glib.h>
#include <math.h>

#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

/* ==========================================================================
 * Vectors
 * ========================================================================== */

static inline gdouble
_lrg_mv_dot (const gdouble *a,
             const gdouble *b)
{
	return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static inline void
_lrg_mv_cross (const gdouble *a,
               const gdouble *b,
               gdouble       *out)
{
	out[0] = a[1] * b[2] - a[2] * b[1];
	out[1] = a[2] * b[0] - a[0] * b[2];
	out[2] = a[0] * b[1] - a[1] * b[0];
}

/* Makes @v a unit vector; FALSE (and @v unchanged) when it has no direction. */
static inline gboolean
_lrg_mv_normalize (gdouble *v)
{
	gdouble length = sqrt (_lrg_mv_dot (v, v));

	if (!(length > 1e-300) || !isfinite (length))
		return FALSE;
	v[0] /= length;
	v[1] /= length;
	v[2] /= length;
	return TRUE;
}

/* cross (b - a, c - a) of three positions. */
static inline void
_lrg_mv_triangle (const gfloat *a,
                  const gfloat *b,
                  const gfloat *c,
                  gdouble      *out)
{
	gdouble e1[3];
	gdouble e2[3];
	gint    k;

	for (k = 0; k < 3; k++)
	{
		e1[k] = (gdouble) b[k] - a[k];
		e2[k] = (gdouble) c[k] - a[k];
	}
	_lrg_mv_cross (e1, e2, out);
}

/* ==========================================================================
 * Parallel loops
 * ========================================================================== */

/* Handles the items [first, last). */
typedef void (*LrgModellingRangeFunc) (gsize    first,
                                       gsize    last,
                                       gpointer user_data);

/* The number of threads a "threads" setting means (0: one per processor). */
G_GNUC_INTERNAL guint _lrg_modelling_n_threads (guint setting);

/* Runs @func over [0, n) in pieces of @grain, on @n_threads threads (this
 * one included).  Which thread gets a piece is not deterministic, so a
 * piece may only write to its own items. */
G_GNUC_INTERNAL void _lrg_modelling_parallel (gsize                 n,
                                              gsize                 grain,
                                              guint                 n_threads,
                                              LrgModellingRangeFunc func,
                                              gpointer              user_data);

/* ==========================================================================
 * Topology
 * ========================================================================== */

/* The lowest vertex at the same position, for every vertex. */
G_GNUC_INTERNAL guint32 * _lrg_modelling_position_ids (const LrgMeshData *mesh);

/* Vertices at one position that also share a normal get the same number (a
 * vertex index).  Without normals this is a copy of @ids. */
G_GNUC_INTERNAL guint32 * _lrg_modelling_shading_groups (const LrgMeshData *mesh,
                                                         const guint32     *ids);

/* Angle-weighted normals, smooth inside every group.  @by_area lets large
 * faces count more. */
G_GNUC_INTERNAL void _lrg_modelling_group_normals (LrgMeshData   *mesh,
                                                   const guint32 *groups,
                                                   gboolean       by_area);

/* Where to look up the material of each vertex: the vertex, or, for one of
 * several at a hard edge or seam, a point a little inside its own
 * triangles, so that each side of the edge finds its own. */
G_GNUC_INTERNAL gfloat * _lrg_modelling_sample_points (const LrgMeshData *mesh);

/* Neighbours over edges, between position ids. */
typedef struct
{
	guint    n;          /* vertices */
	guint32 *ids;        /* position id of each vertex */
	guint32 *first;      /* n + 1 offsets into around */
	guint32 *around;     /* neighbours of an id (empty for other vertices) */
	guint8  *border;     /* the id lies on an edge without two triangles */
} LrgMeshTopology;

/* A vertex on a border only has its neighbours along the border. */
G_GNUC_INTERNAL LrgMeshTopology * _lrg_mesh_topology_new (const LrgMeshData *mesh);
G_GNUC_INTERNAL void              _lrg_mesh_topology_free (LrgMeshTopology *self);

/* An edge between position ids lo < hi, as a sortable number. */
static inline guint64
_lrg_modelling_edge_key (guint32 a,
                         guint32 b)
{
	return a < b ? ((guint64) a << 32) | b : ((guint64) b << 32) | a;
}

G_GNUC_INTERNAL int _lrg_modelling_compare_keys (const void *a,
                                                 const void *b);

/* Every mesh function starts with this: a mesh with triangles whose
 * indices are in range. */
G_GNUC_INTERNAL gboolean _lrg_modelling_check_mesh (const LrgMeshData  *mesh,
                                                    GError            **error);

/* The 0 .. 1 values of a mask layer, NULL without one.  FALSE when @name
 * is given and there is no such layer of one component. */
G_GNUC_INTERNAL gboolean _lrg_modelling_get_mask (const LrgMeshData  *mesh,
                                                  const gchar        *name,
                                                  const gfloat      **out_mask,
                                                  GError            **error);

/* ==========================================================================
 * Polygons
 * ========================================================================== */

/* Triangulates a polygon with holes by ear clipping.  @points holds the
 * outline and then each hole (@ring_ends: end of each ring, in points).
 * Triangles turn counter-clockwise, whatever way the rings run.  Appends
 * indices into @points to @out.  FALSE when no clean result was found; what
 * was found is still appended. */
G_GNUC_INTERNAL gboolean _lrg_modelling_triangulate (const gdouble *points,
                                                     const guint   *ring_ends,
                                                     guint          n_rings,
                                                     GArray        *out);

/* Twice the signed area, positive for counter-clockwise. */
G_GNUC_INTERNAL gdouble _lrg_modelling_ring_area (const gdouble *points,
                                                  guint          n);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgMeshTopology, _lrg_mesh_topology_free)

G_END_DECLS
