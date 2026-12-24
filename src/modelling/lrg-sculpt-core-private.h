/* lrg-sculpt-core-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSculptCore: the mesh under LrgMeshSculpt.  It knows which triangles
 * lie at a point, finds what lies in a sphere or on a ray without looking
 * at the whole mesh, keeps normals up to date, cuts and joins edges, and
 * remembers what every stroke changed.
 *
 * Words:
 *  - vertex: a vertex of the LrgMeshData.
 *  - point: the vertices at one place (doubled at uv seams and hard
 *    edges).  They always move together.  A point is named by its head,
 *    one of its vertices; point[v] is the head and next[] chains them.
 *  - corner: triangle * 3 + 0 .. 2.  first[point] and next_corner[] list
 *    the corners at a point in ascending order.
 *  - group: the vertices of a point that share a normal.
 *  - leaf: up to a few thousand neighbouring triangles of one submesh.
 *    Every triangle and every point belongs to one leaf.
 *
 * Vertices and triangles are always numbered without gaps, so the mesh is
 * valid at any time between two calls.  What a stroke does depends on the
 * mesh and the call only, never on the leaves, the threads or the undos
 * before it: a replay gives the same bits.
 */

#pragma once

#include "lrg-modelling-private.h"
#include "../scene/lrg-mesh-data-private.h"
#include "../scene/lrg-mesh-surface.h"

G_BEGIN_DECLS

#define SC_NONE (G_MAXUINT32)

typedef struct
{
	guint32 *items;
	guint    n;
	guint    cap;
} ScList;

typedef struct
{
	gfloat   min[3];
	gfloat   max[3];
	guint32  submesh;
	ScList   tris;
	ScList   points;
	guint64  shape_serial;    /* a vertex of its triangles changed */
	guint64  topology_serial; /* its list of triangles changed */
	gboolean loose;           /* the box may be larger than needed */
} ScLeaf;

typedef enum
{
	SC_POSITION,     /* 3 floats for each point */
	SC_MASK,         /* a float for each point */
	SC_COLOR,        /* 4 floats for each vertex */
	SC_SET,          /* face set of a triangle */
	SC_VERTEX,       /* everything about a vertex */
	SC_TRIANGLE,     /* ScTriangle */
	SC_N_CHANNELS
} ScChannelId;

typedef struct
{
	GArray     *ids;    /* guint32 */
	GByteArray *data;   /* the other state: before when done, after when undone */
} ScChannel;

typedef struct
{
	guint32 v[3];
	guint32 set;
	guint32 leaf;
} ScTriangle;

/* What one stroke changed. */
typedef struct
{
	ScChannel  channels[SC_N_CHANNELS];
	guint      attributes;       /* of the vertex records: bits */
	guint      n_layers;
	guint      n_vertices;       /* the other state's sizes */
	guint      n_triangles;
	guint32   *submesh_counts;   /* with triangle records only */
	guint      n_submeshes;
	gboolean   undone;
	guint64    id;               /* set by LrgMeshSculpt, never used twice */
} ScEdit;

typedef struct
{
	LrgMeshData *mesh;
	guint        n_threads;      /* a setting: 0 for all */
	guint        max_vertices;   /* a setting: no brush makes more; 0 for any number */

	/* by vertex */
	guint        cap_vertices;
	guint32     *point;
	guint32     *next;
	guint32     *group;
	guint8      *vertex_flags;
	/* by point (its head) */
	guint32     *first;
	gfloat      *normals;
	guint32     *point_leaf;
	guint32     *point_slot;
	guint32     *mark;           /* scratch: SC_NONE outside a call */

	/* by triangle */
	guint        cap_triangles;
	guint32     *next_corner;    /* 3 each */
	guint32     *tri_submesh;
	guint32     *sets;           /* NULL: all in set 0 */
	guint8      *tri_flags;
	guint32     *tri_leaf;
	guint32     *tri_slot;

	GPtrArray   *leaves;         /* ScLeaf */
	guint64      serial;         /* counts changes */

	ScEdit      *edit;           /* the stroke in progress */
	gboolean     topology_changed;
	GArray      *dead_vertices;
	GArray      *dead_triangles;
} LrgSculptCore;

typedef struct
{
	gdouble distance;
	guint32 point;
} ScNear;

G_GNUC_INTERNAL LrgSculptCore * _lrg_sculpt_core_new (const LrgMeshData  *mesh,
                                                      GError            **error);
/* The same with the points as they were in another core: its point, next and
 * group arrays, which are checked. */
G_GNUC_INTERNAL LrgSculptCore * _lrg_sculpt_core_new_linked (const LrgMeshData  *mesh,
                                                             const guint32      *point,
                                                             const guint32      *next,
                                                             const guint32      *group,
                                                             GError            **error);
G_GNUC_INTERNAL void _lrg_sculpt_core_free (LrgSculptCore *self);

G_GNUC_INTERNAL guint _lrg_sculpt_core_get_threads (LrgSculptCore *self,
                                                    gsize          n_items);

/* The points nearer than @radius to @center, in ascending order (ScNear). */
G_GNUC_INTERNAL void _lrg_sculpt_core_find_points (LrgSculptCore *self,
                                                   const gdouble *center,
                                                   gdouble        radius,
                                                   GArray        *out);

/* The triangles that reach into the sphere, in ascending order. */
G_GNUC_INTERNAL void _lrg_sculpt_core_find_triangles (LrgSculptCore *self,
                                                      const gdouble *center,
                                                      gdouble        radius,
                                                      GArray        *out);

/* The nearest triangle hit from the front; @out_distance in units of
 * @direction, a unit vector. */
G_GNUC_INTERNAL gboolean _lrg_sculpt_core_ray (LrgSculptCore *self,
                                               const gdouble *origin,
                                               const gdouble *direction,
                                               guint32       *out_triangle,
                                               gdouble       *out_u,
                                               gdouble       *out_v,
                                               gdouble       *out_distance);

/* The neighbours of @point over edges in ascending order; of a point on a
 * border only those along the border.  @out is overwritten. */
G_GNUC_INTERNAL void _lrg_sculpt_core_neighbours (LrgSculptCore *self,
                                                  guint32        point,
                                                  gboolean       all,
                                                  GArray        *out,
                                                  gboolean      *out_border);

/* The mask (made when @create), 0 .. 1 at every vertex; NULL without one. */
G_GNUC_INTERNAL gfloat * _lrg_sculpt_core_mask (LrgSculptCore *self,
                                                gboolean       create);

/* The face sets, made when there are none. */
G_GNUC_INTERNAL guint32 * _lrg_sculpt_core_ensure_sets (LrgSculptCore *self);

/* Changes.  All of them between begin and finish. */
G_GNUC_INTERNAL void _lrg_sculpt_core_begin (LrgSculptCore *self);
/* The changes since begin, NULL when there are none. */
G_GNUC_INTERNAL ScEdit * _lrg_sculpt_core_finish (LrgSculptCore *self);
G_GNUC_INTERNAL void _lrg_sculpt_core_move_point (LrgSculptCore *self,
                                                  guint32        point,
                                                  const gfloat  *position);
G_GNUC_INTERNAL void _lrg_sculpt_core_set_mask (LrgSculptCore *self,
                                                guint32        point,
                                                gfloat         value);
G_GNUC_INTERNAL void _lrg_sculpt_core_set_color (LrgSculptCore *self,
                                                 guint32        vertex,
                                                 const gfloat  *rgba);
G_GNUC_INTERNAL void _lrg_sculpt_core_set_set (LrgSculptCore *self,
                                               guint32        triangle,
                                               guint32        set);
/* After moving points: normals, boxes and serials. */
G_GNUC_INTERNAL void _lrg_sculpt_core_moved (LrgSculptCore *self,
                                             const guint32 *points,
                                             gsize          n_points);
/* After changing something else at points: serials. */
G_GNUC_INTERNAL void _lrg_sculpt_core_touched (LrgSculptCore *self,
                                               const guint32 *points,
                                               gsize          n_points);

/* Exchanges the state of the mesh with that in @edit: undo, and again redo. */
G_GNUC_INTERNAL void _lrg_sculpt_core_swap (LrgSculptCore *self,
                                            ScEdit        *edit);
G_GNUC_INTERNAL void  _lrg_sculpt_edit_free (ScEdit *edit);
G_GNUC_INTERNAL gsize _lrg_sculpt_edit_size (const ScEdit *edit);

/* one call of the next cuts no more edges than this, and joins no more */
#define SC_MAX_CHANGES (1u << 20)

/* Cuts edges longer than @longest and joins the ends of edges shorter than
 * @shortest (0: none) that reach into the sphere.  At most @max_vertices
 * vertices are made.  Returns the number of edges changed. */
G_GNUC_INTERNAL guint _lrg_sculpt_core_refine (LrgSculptCore *self,
                                               const gdouble *center,
                                               gdouble        radius,
                                               gdouble        longest,
                                               gdouble        shortest,
                                               guint          max_vertices);

/* Whether a point may slide on the surface: not on a border, a seam, a hard
 * edge or between submeshes or face sets. */
G_GNUC_INTERNAL gboolean _lrg_sculpt_core_is_free (LrgSculptCore *self,
                                                   guint32        point,
                                                   GArray        *scratch);

/* Checks every invariant above, for tests; what is wrong goes to @error. */
G_GNUC_INTERNAL gboolean _lrg_sculpt_core_check (LrgSculptCore  *self,
                                                 GError        **error);

static inline const gfloat *
_lrg_sculpt_core_position (const LrgSculptCore *self,
                           guint32              vertex)
{
	return (const gfloat *) self->mesh->attrs[LRG_MESH_ATTRIBUTE_POSITION] + (gsize) vertex * 3;
}

static inline guint32
_lrg_sculpt_core_corner_point (const LrgSculptCore *self,
                               guint32              corner)
{
	return self->point[self->mesh->indices[corner]];
}

G_END_DECLS
