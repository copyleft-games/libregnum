/* lrg-air-grid.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirGrid: shapes, and the points of the finest level.
 *
 * Each shape is rasterised by itself: every triangle is met with the lattice
 * lines along x, y and z that pass through it, which gives the ways it blocks
 * and, between where a line enters and leaves, the points inside.  What a
 * shape does to a brick is kept.  When one moves, only its own part is made
 * anew and the bricks it touched are put together again from the parts, so a
 * door costs the same in a cottage and in a town.
 *
 * An update can run on a thread of its own.  Then everything that says what the
 * shapes do to the bricks (lists, dirty, unsettled, the parts and the placed
 * matrix of each shape) belongs to that thread while self->busy, and callers
 * only touch what they asked for (matrix, enabled, touched, doomed), which the
 * next update takes over in begin().
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-grid-private.h"
#include "../core/lrg-cpu-affinity-private.h"
#include "../core/lrg-math3d.h"
#include "../core/lrg-worker-team-private.h"
#include "../scene/lrg-texel-map-private.h"
#include "../voxel/lrg-voxel-block-registry.h"
#include "../voxel/lrg-voxel-chunk.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_CORE
#include "../lrg-log.h"
#include "../substance/lrg-made-of-private.h"

/* The lattice is a hair off the round numbers levels are built with, so that
 * no point lies on a surface and no line on an edge.  In cells. */
static const gdouble offsets[3] = { 1.3171e-4, 2.0963e-4, 0.7407e-4 };

/* 1e9 cells.  Finding the rooms of so many takes 3 GB for a moment, and each
 * needs a number of 32 bits. */
#define MOST_BRICKS  262144.0
#define MOST_ALONG   1024.0
#define ROWS_AT_ONCE 512       /* of lines that meet the triangles of a shape */
#define VOXEL_TIME   2000      /* us of the caller to read voxels in, when the rest is done elsewhere */
#define VOXEL_WAITS  60u       /* calls until it goes on without all of them */
#define LATER        2u        /* calls of a game until it has the result */
#define PATIENCE     3000      /* us it waits for that */

static gboolean
are_finite (const gfloat *v,
            guint         n)
{
	guint i;

	for (i = 0; i < n; i++)
		if (!isfinite (v[i]))
			return FALSE;
	return TRUE;
}

/* One crossing. */
typedef struct
{
	guint16 point;
	guint8  axis;
	guint8  material;
	guint16 t;           /* 1/65535 cells */
	gint8   normal[2];
} Crossing;

/* What one shape does to one brick. */
typedef struct
{
	guint8 *solid;       /* a bit a point, or NULL */
	GArray *crossings;   /* Crossing, or NULL */
} ShapePart;

typedef enum
{
	SHAPE_MESH,
	SHAPE_VOXELS
} ShapeKind;

typedef struct
{
	guint          id;
	ShapeKind      kind;
	gboolean       enabled;
	gboolean       stale;           /* to be rasterised again */
	gboolean       ground;
	guint8         material;
	/* SHAPE_MESH */
	gfloat        *positions;
	gsize          n_vertices;
	guint32       *indices;
	gsize          n_triangles;
	guint8        *materials;
	gfloat         matrix[16];      /* where it was put */
	gfloat         placed[16];      /* and where the update under way sees it */
	gboolean       shown;           /* the same for @enabled */
	/* SHAPE_VOXELS */
	LrgVoxelWorld *voxels;
	gulong         handlers[4];
	guint8        *block_materials; /* by block id */
	guint          n_blocks;
	GHashTable    *touched;         /* bricks to look at again */

	GHashTable    *parts;           /* brick -> ShapePart */
} Shape;

struct _LrgAirGrid
{
	GObject         parent_instance;

	GHashTable     *shapes;         /* id -> Shape */
	guint           next_shape;
	guint           next_room;
	GPtrArray     **lists;          /* brick -> Shape that have a part there */
	GHashTable     *dirty;          /* bricks */
	GHashTable     *unsettled;      /* bricks that changed since the rooms were found */
	GPtrArray      *materials;
	gboolean        materials_new;
	LrgAirSides     sides;
	GHashTable     *known;          /* what the world consists of */
	LrgWorkerTeam  *team;

	gfloat          origin[3];      /* as in every snapshot */
	gfloat          cell;
	gint            n[3];

	/* what the update under way works on */
	GPtrArray      *todo;           /* shapes to be rasterised */
	GPtrArray      *doomed;         /* shapes that were removed meanwhile */
	GPtrArray      *work_materials;
	gboolean        work_anew;      /* there are new materials */
	LrgAirSides     work_sides;
	gboolean        quiet;          /* beside a game: on few threads */
	LrgWorkerTeam  *quiet_team;
	guint           voxel_waits;
	guint           age;            /* calls since it began: _lrg_air_grid_update_live() */

	/* the thread that does it, when asked to */
	GThread        *worker;
	GCond           wake;           /* it, or who waits for it */
	gboolean        busy;           /* with the lock */
	gboolean        quit;
	gint            stop;           /* the grid goes: whatever is done is for nothing */
	gint            hurry;          /* something was asked for since begin(), or it goes: rooms can wait */

	GMutex          lock;           /* for the pointer to the snapshot, and for busy */
	LrgAirSnapshot *snapshot;
	LrgAirSnapshot *settled;        /* the last whose rooms were all looked for; of whoever updates */
	LrgAirSnapshot *ready;          /* the next one, until the caller takes it; with the lock */
	gboolean           skip_movers;  /* dynamic bodies are no walls */
	gboolean           only_cells;   /* nobody asks for rooms: those of the first look stay */
};

G_DEFINE_FINAL_TYPE (LrgAirGrid, lrg_air_grid, G_TYPE_OBJECT)

GType
lrg_air_sides_get_type (void)
{
	static gsize id = 0;

	if (g_once_init_enter (&id))
	{
		static const GFlagsValue values[] = {
			{ LRG_AIR_SIDE_NONE, "LRG_AIR_SIDE_NONE", "none" },
			{ LRG_AIR_SIDE_X_MIN, "LRG_AIR_SIDE_X_MIN", "x-min" },
			{ LRG_AIR_SIDE_X_MAX, "LRG_AIR_SIDE_X_MAX", "x-max" },
			{ LRG_AIR_SIDE_Y_MIN, "LRG_AIR_SIDE_Y_MIN", "y-min" },
			{ LRG_AIR_SIDE_Y_MAX, "LRG_AIR_SIDE_Y_MAX", "y-max" },
			{ LRG_AIR_SIDE_Z_MIN, "LRG_AIR_SIDE_Z_MIN", "z-min" },
			{ LRG_AIR_SIDE_Z_MAX, "LRG_AIR_SIDE_Z_MAX", "z-max" },
			{ LRG_AIR_SIDE_ALL, "LRG_AIR_SIDE_ALL", "all" },
			{ 0, NULL, NULL }
		};
		GType t = g_flags_register_static ("LrgAirSides", values);

		g_once_init_leave (&id, t);
	}
	return (GType) id;
}

GType
lrg_air_debug_get_type (void)
{
	static gsize id = 0;

	if (g_once_init_enter (&id))
	{
		static const GFlagsValue values[] = {
			{ LRG_AIR_DEBUG_WALLS, "LRG_AIR_DEBUG_WALLS", "walls" },
			{ LRG_AIR_DEBUG_ROOMS, "LRG_AIR_DEBUG_ROOMS", "rooms" },
			{ LRG_AIR_DEBUG_OPENINGS, "LRG_AIR_DEBUG_OPENINGS", "openings" },
			{ 0, NULL, NULL }
		};
		GType t = g_flags_register_static ("LrgAirDebug", values);

		g_once_init_leave (&id, t);
	}
	return (GType) id;
}

/* ==========================================================================
 * Shapes
 * ========================================================================== */

static void
shape_part_free (gpointer data)
{
	ShapePart *part = data;

	g_free (part->solid);
	g_clear_pointer (&part->crossings, g_array_unref);
	g_free (part);
}

static void
shape_free (gpointer data)
{
	Shape *shape = data;
	guint  i;

	if (shape->voxels != NULL)
	{
		for (i = 0; i < G_N_ELEMENTS (shape->handlers); i++)
			g_signal_handler_disconnect (shape->voxels, shape->handlers[i]);
		g_object_unref (shape->voxels);
	}
	g_free (shape->positions);
	g_free (shape->indices);
	g_free (shape->materials);
	g_free (shape->block_materials);
	g_clear_pointer (&shape->touched, g_hash_table_unref);
	g_hash_table_unref (shape->parts);
	g_free (shape);
}

static Shape *
shape_new (LrgAirGrid *self,
           ShapeKind   kind)
{
	Shape *shape = g_new0 (Shape, 1);

	shape->id = self->next_shape++;
	shape->kind = kind;
	shape->enabled = TRUE;
	shape->stale = TRUE;
	g_atomic_int_set (&self->hurry, 1);
	shape->material = 1;
	shape->parts = g_hash_table_new_full (NULL, NULL, NULL, shape_part_free);
	lrg_math3d_identity (shape->matrix);
	g_hash_table_insert (self->shapes, GUINT_TO_POINTER (shape->id), shape);
	return shape;
}

static ShapePart *
shape_part (Shape *shape,
            guint  brick)
{
	ShapePart *part = g_hash_table_lookup (shape->parts, GUINT_TO_POINTER (brick));

	if (part == NULL)
	{
		part = g_new0 (ShapePart, 1);
		g_hash_table_insert (shape->parts, GUINT_TO_POINTER (brick), part);
	}
	return part;
}

/* Notes that a surface crosses the way from point @p along @axis. */
static void
add_crossing (Shape       *shape,
              const gint  *n_bricks,
              const gint  *p,
              guint        axis,
              gdouble      t,
              const gint8 *normal,
              guint8       material)
{
	ShapePart *part;
	Crossing   c;

	/* the way out of the grid is not one */
	if (p[0] < 0 || p[1] < 0 || p[2] < 0 || p[0] >= n_bricks[0] * AIR_B || p[1] >= n_bricks[1] * AIR_B
	    || p[2] >= n_bricks[2] * AIR_B || p[axis] + 1 >= n_bricks[axis] * AIR_B)
		return;
	part = shape_part (shape, (guint) air_brick_index (n_bricks, p[0] / AIR_B, p[1] / AIR_B, p[2] / AIR_B));
	if (part->crossings == NULL)
		part->crossings = g_array_sized_new (FALSE, FALSE, sizeof (Crossing), 64);
	c.point = (guint16) (p[0] % AIR_B + AIR_B * (p[1] % AIR_B + AIR_B * (p[2] % AIR_B)));
	c.axis = (guint8) axis;
	c.material = material;
	c.t = (guint16) (CLAMP (t, 0.0, 1.0) * 65535.0);
	c.normal[0] = normal[0];
	c.normal[1] = normal[1];
	g_array_append_val (part->crossings, c);
}

static void
add_solid (Shape      *shape,
           const gint *n_bricks,
           const gint *p)
{
	ShapePart *part = shape_part (shape, (guint) air_brick_index (n_bricks, p[0] / AIR_B, p[1] / AIR_B, p[2] / AIR_B));
	guint      point = (guint) (p[0] % AIR_B + AIR_B * (p[1] % AIR_B + AIR_B * (p[2] % AIR_B)));

	if (part->solid == NULL)
		part->solid = g_malloc0 (AIR_POINTS / 8);
	part->solid[point >> 3] |= (guint8) (1u << (point & 7u));
}

/* ==========================================================================
 * Meshes
 * ========================================================================== */

/* Where a line meets a triangle. */
typedef struct
{
	gint    line[2];
	gdouble at;
	guint32 triangle;
	gint    turn;        /* +1 into the shape, -1 out of it, 0 along it */
} Meeting;

static gint
compare_meetings (gconstpointer a,
                  gconstpointer b)
{
	const Meeting *m = a;
	const Meeting *n = b;

	if (m->line[1] != n->line[1])
		return m->line[1] < n->line[1] ? -1 : 1;
	if (m->line[0] != n->line[0])
		return m->line[0] < n->line[0] ? -1 : 1;
	return m->at < n->at ? -1 : m->at > n->at ? 1 : 0;
}

/* Which side of the edge from @a to @b the origin of @p is on.  Both
 * triangles of an edge ask with its ends in the same order, so that exactly
 * one of them has a line that passes close by. */
static gdouble
edge_side (const gdouble *a,
           const gdouble *b,
           gdouble        pu,
           gdouble        pv)
{
	if (a[0] < b[0] || (a[0] == b[0] && a[1] < b[1]))
		return (b[0] - a[0]) * (pv - a[1]) - (b[1] - a[1]) * (pu - a[0]);
	return -((a[0] - b[0]) * (pv - b[1]) - (a[1] - b[1]) * (pu - b[0]));
}

/* The first and last of @n lines between two places.  Something can be thousands
 * of kilometres off, where a cell has no number that fits, or nowhere. */
static gint
first_line (gdouble at,
            gint    n)
{
	return !(at > 0.0) ? 0 : at < (gdouble) n ? (gint) ceil (at) : n;
}

static gint
last_line (gdouble at,
           gint    n)
{
	return !(at >= 0.0) ? -1 : at < (gdouble) n ? MIN ((gint) floor (at), n - 1) : n - 1;
}

static void
raster_mesh (Shape         *shape,
             const gint    *n_bricks,
             const gfloat  *origin,
             gfloat         cell)
{
	g_autofree gdouble *points = g_new (gdouble, shape->n_vertices * 3u);
	g_autofree gint8   *normals = g_new0 (gint8, shape->n_triangles * 2u);
	g_autofree gdouble *facing = g_new0 (gdouble, shape->n_triangles * 3u);
	g_autoptr(GArray)   meetings = g_array_new (FALSE, FALSE, sizeof (Meeting));
	g_autoptr(GHashTable) votes = g_hash_table_new_full (NULL, NULL, NULL, g_free);
	const gfloat       *m = shape->placed;
	GHashTableIter      iter;
	gpointer            key;
	gpointer            value;
	gdouble             det;
	gsize               i;
	guint               axis;
	guint               k;

	det = m[0] * ((gdouble) m[5] * m[10] - m[6] * m[9]) - m[4] * ((gdouble) m[1] * m[10] - m[2] * m[9])
	      + m[8] * ((gdouble) m[1] * m[6] - m[2] * m[5]);
	for (i = 0; i < shape->n_vertices; i++)
	{
		const gfloat *p = &shape->positions[i * 3u];

		for (k = 0; k < 3; k++)
			points[i * 3u + k] = ((gdouble) m[k] * p[0] + (gdouble) m[4 + k] * p[1] + (gdouble) m[8 + k] * p[2] + m[12 + k]
			                      - origin[k]) / cell - 0.5 - offsets[k];
	}
	for (i = 0; i < shape->n_triangles; i++)
	{
		const gdouble *a = &points[shape->indices[i * 3u] * 3u];
		const gdouble *b = &points[shape->indices[i * 3u + 1u] * 3u];
		const gdouble *c = &points[shape->indices[i * 3u + 2u] * 3u];
		gdouble       *n = &facing[i * 3u];
		gfloat         unit[3];
		gdouble        length;

		n[0] = (b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]);
		n[1] = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]);
		n[2] = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
		length = sqrt (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		for (k = 0; k < 3; k++)
		{
			if (det < 0.0)
				n[k] = -n[k];
			unit[k] = length > 0.0 ? (gfloat) (n[k] / length) : 0.0f;
		}
		_lrg_air_normal_encode (unit, &normals[i * 2u]);
	}

	for (axis = 0; axis < 3; axis++)
	{
		const guint u = (axis + 1u) % 3u;
		const guint v = (axis + 2u) % 3u;
		gint        row;

		/* some rows of lines at a time: the ground of a large level is met by
		 * millions */
		for (row = 0; row < n_bricks[v] * AIR_B; row += ROWS_AT_ONCE)
		{
			guint first;
			guint last;

			g_array_set_size (meetings, 0);
			for (i = 0; i < shape->n_triangles; i++)
			{
				const gdouble *t[3];
				gdouble        lo[2] = { G_MAXDOUBLE, G_MAXDOUBLE };
				gdouble        hi[2] = { -G_MAXDOUBLE, -G_MAXDOUBLE };
				gdouble        corner[3][2];
				gint           from[2];
				gint           to[2];
				Meeting        meeting;

				if (facing[i * 3u + axis] == 0.0)
					continue;
				for (k = 0; k < 3; k++)
				{
					t[k] = &points[shape->indices[i * 3u + k] * 3u];
					corner[k][0] = t[k][u];
					corner[k][1] = t[k][v];
					lo[0] = MIN (lo[0], corner[k][0]);
					hi[0] = MAX (hi[0], corner[k][0]);
					lo[1] = MIN (lo[1], corner[k][1]);
					hi[1] = MAX (hi[1], corner[k][1]);
				}
				from[0] = first_line (lo[0], n_bricks[u] * AIR_B);
				from[1] = MAX (first_line (lo[1], n_bricks[v] * AIR_B), row);
				to[0] = last_line (hi[0], n_bricks[u] * AIR_B);
				to[1] = MIN (last_line (hi[1], n_bricks[v] * AIR_B), row + ROWS_AT_ONCE - 1);
				meeting.triangle = (guint32) i;
				meeting.turn = facing[i * 3u + axis] < 0.0 ? 1 : -1;
				for (meeting.line[1] = from[1]; meeting.line[1] <= to[1]; meeting.line[1]++)
					for (meeting.line[0] = from[0]; meeting.line[0] <= to[0]; meeting.line[0]++)
					{
						gdouble w0 = edge_side (corner[1], corner[2], meeting.line[0], meeting.line[1]);
						gdouble w1 = edge_side (corner[2], corner[0], meeting.line[0], meeting.line[1]);
						gdouble w2 = edge_side (corner[0], corner[1], meeting.line[0], meeting.line[1]);
						gdouble sum = w0 + w1 + w2;

						if (!((w0 >= 0.0 && w1 >= 0.0 && w2 >= 0.0) || (w0 <= 0.0 && w1 <= 0.0 && w2 <= 0.0)) || sum == 0.0)
							continue;
						meeting.at = (w0 * t[0][axis] + w1 * t[1][axis] + w2 * t[2][axis]) / sum;
						g_array_append_val (meetings, meeting);
					}
			}
			g_array_sort (meetings, compare_meetings);

			for (first = 0; first < meetings->len; first = last)
			{
				const Meeting *head = &g_array_index (meetings, Meeting, first);
				gint           inside = 0;
				gint           sum = 0;
				gint           p[3];
				guint          j;

				for (last = first; last < meetings->len; last++)
				{
					const Meeting *one = &g_array_index (meetings, Meeting, last);

					if (one->line[0] != head->line[0] || one->line[1] != head->line[1])
						break;
					sum += one->turn;
				}
				p[u] = head->line[0];
				p[v] = head->line[1];
				if (shape->ground)
					/* solid from below up to the surface */
					inside = axis == 1 ? -sum : 0;
				for (j = first; j < last; j++)
				{
					const Meeting *one = &g_array_index (meetings, Meeting, j);
					gdouble        whole = floor (one->at);
					gint           end;

					if (whole >= -1.0 && whole < (gdouble) n_bricks[axis] * AIR_B)
					{
						p[axis] = (gint) whole;
						add_crossing (shape, n_bricks, p, axis, one->at - whole, &normals[one->triangle * 2u],
						              shape->materials != NULL ? shape->materials[one->triangle] : shape->material);
					}
					if (shape->ground && axis == 1 && j == first && inside > 0)
					{
						end = (gint) CLAMP (whole, -1.0, n_bricks[axis] * AIR_B - 1.0);
						for (p[axis] = 0; p[axis] <= end; p[axis]++)
							add_solid (shape, n_bricks, p);
					}
					inside += one->turn;
					/* a line that never comes out went through an open mesh */
					if (inside > 0 && j + 1u < last && (sum == 0 || (shape->ground && axis == 1)))
					{
						gint from = (gint) CLAMP (whole + 1.0, 0.0, n_bricks[axis] * AIR_B);

						end = (gint) CLAMP (floor (one[1].at), -1.0, n_bricks[axis] * AIR_B - 1.0);
						for (p[axis] = from; p[axis] <= end; p[axis]++)
						{
							guint   brick = (guint) air_brick_index (n_bricks, p[0] / AIR_B, p[1] / AIR_B, p[2] / AIR_B);
							guint8 *count;

							if (shape->ground)
							{
								add_solid (shape, n_bricks, p);
								continue;
							}
							count = g_hash_table_lookup (votes, GUINT_TO_POINTER (brick));
							if (count == NULL)
							{
								count = g_malloc0 (AIR_POINTS);
								g_hash_table_insert (votes, GUINT_TO_POINTER (brick), count);
							}
							count[p[0] % AIR_B + AIR_B * (p[1] % AIR_B + AIR_B * (p[2] % AIR_B))]++;
						}
					}
				}
			}
		}
	}

	/* a point is inside when two of the three lines through it say so: one
	 * hole in a mesh does not fill a stripe */
	g_hash_table_iter_init (&iter, votes);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		const guint8 *count = value;
		ShapePart    *part = NULL;
		guint         j;

		for (j = 0; j < AIR_POINTS; j++)
		{
			if (count[j] < 2)
				continue;
			if (part == NULL)
			{
				part = shape_part (shape, GPOINTER_TO_UINT (key));
				if (part->solid == NULL)
					part->solid = g_malloc0 (AIR_POINTS / 8);
			}
			part->solid[j >> 3] |= (guint8) (1u << (j & 7u));
		}
	}
}

/* ==========================================================================
 * Voxels
 * ========================================================================== */

/* Adds a box given in points of the lattice, as far as it is in @brick. */
static void
raster_box (Shape         *shape,
            const gint    *n_bricks,
            const gint    *b,
            const gdouble *lo,
            const gdouble *hi,
            guint8         material)
{
	gint  from[3];
	gint  to[3];
	gint  p[3];
	guint axis;
	guint k;

	for (k = 0; k < 3; k++)
	{
		from[k] = (gint) MAX (ceil (lo[k]), (gdouble) (b[k] * AIR_B));
		to[k] = (gint) MIN (floor (hi[k]), (gdouble) (b[k] * AIR_B + AIR_B - 1));
	}
	for (p[2] = from[2]; p[2] <= to[2]; p[2]++)
		for (p[1] = from[1]; p[1] <= to[1]; p[1]++)
			for (p[0] = from[0]; p[0] <= to[0]; p[0]++)
				add_solid (shape, n_bricks, p);
	for (axis = 0; axis < 3; axis++)
	{
		const guint u = (axis + 1u) % 3u;
		const guint v = (axis + 2u) % 3u;
		guint       side;

		for (side = 0; side < 2; side++)
		{
			gdouble at = side == 0 ? lo[axis] : hi[axis];
			gfloat  n[3] = { 0.0f, 0.0f, 0.0f };
			gint8   normal[2];
			gint    whole = (gint) floor (at);

			if (whole < b[axis] * AIR_B || whole >= (b[axis] + 1) * AIR_B)
				continue;
			n[axis] = side == 0 ? -1.0f : 1.0f;
			_lrg_air_normal_encode (n, normal);
			p[axis] = whole;
			for (p[v] = from[v]; p[v] <= to[v]; p[v]++)
				for (p[u] = from[u]; p[u] <= to[u]; p[u]++)
					add_crossing (shape, n_bricks, p, axis, at - whole, normal, material);
		}
	}
}

static void
raster_voxels (LrgAirGrid *self,
               Shape      *shape,
               guint       brick)
{
	const LrgAirGrid      *snap = self;
	LrgVoxelBlockRegistry *registry = lrg_voxel_world_get_registry (shape->voxels);
	const gdouble          size = lrg_voxel_world_get_voxel_size (shape->voxels);
	gint                   b[3];
	gint                   from[3];
	gint                   to[3];
	gint                   c[3];
	guint                  k;

	b[0] = (gint) (brick % (guint) snap->n[0]);
	b[1] = (gint) (brick / (guint) snap->n[0] % (guint) snap->n[1]);
	b[2] = (gint) (brick / (guint) snap->n[0] / (guint) snap->n[1]);
	for (k = 0; k < 3; k++)
	{
		/* one point more: the way out of the brick may meet a block */
		from[k] = (gint) floor ((snap->origin[k] + snap->cell * (gdouble) (b[k] * AIR_B)) / size);
		to[k] = (gint) floor ((snap->origin[k] + snap->cell * (gdouble) (b[k] * AIR_B + AIR_B + 1)) / size);
	}
	for (c[2] = from[2]; c[2] <= to[2]; c[2]++)
		for (c[1] = from[1]; c[1] <= to[1]; c[1]++)
			for (c[0] = from[0]; c[0] <= to[0]; c[0]++)
			{
				guint16     id = lrg_voxel_world_get_voxel (shape->voxels, c[0], c[1], c[2]);
				LrgVoxelBox boxes[LRG_VOXEL_BOX_MAX];
				guint       n = 0;
				guint       i;

				if (id == 0 || (registry != NULL && !lrg_voxel_block_registry_is_collidable (registry, id)))
					continue;
				if (registry != NULL)
					n = lrg_voxel_block_registry_boxes_of (registry, id,
					                                       lrg_voxel_world_get_state (shape->voxels, c[0], c[1], c[2]), TRUE,
					                                       boxes);
				if (n == 0)
				{
					memset (&boxes[0], 0, sizeof boxes[0]);
					boxes[0].max[0] = boxes[0].max[1] = boxes[0].max[2] = 1.0f;
					n = 1;
				}
				for (i = 0; i < n; i++)
				{
					gdouble lo[3];
					gdouble hi[3];

					for (k = 0; k < 3; k++)
					{
						lo[k] = ((c[k] + (gdouble) boxes[i].min[k]) * size - snap->origin[k]) / snap->cell - 0.5 - offsets[k];
						hi[k] = ((c[k] + (gdouble) boxes[i].max[k]) * size - snap->origin[k]) / snap->cell - 0.5 - offsets[k];
					}
					raster_box (shape, snap->n, b, lo, hi, id < shape->n_blocks ? shape->block_materials[id] : 1);
				}
			}
}

/* Every brick that holds a part of voxels @lo to @hi. */
static void
touch_voxels (LrgAirGrid *self,
              Shape      *shape,
              const gint *lo,
              const gint *hi)
{
	const LrgAirGrid     *snap = self;
	const gdouble         size = lrg_voxel_world_get_voxel_size (shape->voxels);
	const gdouble         edge = snap->cell * (gdouble) AIR_B;
	gint                  from[3];
	gint                  to[3];
	gint                  b[3];
	guint                 k;

	for (k = 0; k < 3; k++)
	{
		/* a point around it, whose ways lead into it */
		from[k] = MAX ((gint) floor ((lo[k] * size - snap->origin[k] - snap->cell * 1.01) / edge), 0);
		to[k] = MIN ((gint) floor (((hi[k] + 1) * size - snap->origin[k] + snap->cell * 1.01) / edge), snap->n[k] - 1);
	}
	for (b[2] = from[2]; b[2] <= to[2]; b[2]++)
		for (b[1] = from[1]; b[1] <= to[1]; b[1]++)
			for (b[0] = from[0]; b[0] <= to[0]; b[0]++)
				g_hash_table_add (shape->touched, GSIZE_TO_POINTER (air_brick_index (snap->n, b[0], b[1], b[2])));
	g_atomic_int_set (&self->hurry, 1);
}

/* The grid and a voxel world it follows. */
typedef struct
{
	LrgAirGrid *grid;       /* outlives the handler */
	guint       shape;
} Follow;

static void
follow_free (gpointer  data,
             GClosure *closure)
{
	g_free (data);
}

static void
on_voxel_changed (LrgVoxelWorld *world,
                  gint           x,
                  gint           y,
                  gint           z,
                  guint          before,
                  guint          now,
                  gpointer       data)
{
	Follow     *follow = data;
	Shape      *shape = g_hash_table_lookup (follow->grid->shapes, GUINT_TO_POINTER (follow->shape));
	const gint  at[3] = { x, y, z };

	if (shape != NULL)
		touch_voxels (follow->grid, shape, at, at);
}

static void
on_chunk_changed (LrgVoxelWorld *world,
                  gint           x,
                  gint           y,
                  gint           z,
                  gpointer       data)
{
	Follow     *follow = data;
	Shape      *shape = g_hash_table_lookup (follow->grid->shapes, GUINT_TO_POINTER (follow->shape));
	const gint  lo[3] = { x * LRG_VOXEL_CHUNK_SIZE, y * LRG_VOXEL_CHUNK_SIZE, z * LRG_VOXEL_CHUNK_SIZE };
	const gint  hi[3] = { lo[0] + LRG_VOXEL_CHUNK_SIZE - 1, lo[1] + LRG_VOXEL_CHUNK_SIZE - 1,
		                  lo[2] + LRG_VOXEL_CHUNK_SIZE - 1 };

	if (shape != NULL)
		touch_voxels (follow->grid, shape, lo, hi);
}

/* The materials of the blocks, by their names. */
static void
read_blocks (LrgAirGrid *self,
             Shape      *shape)
{
	LrgVoxelBlockRegistry *registry = lrg_voxel_world_get_registry (shape->voxels);
	guint                  n = registry != NULL ? lrg_voxel_block_registry_get_count (registry) : 0;
	guint                  i;

	if (n <= shape->n_blocks)
		return;
	shape->block_materials = g_realloc (shape->block_materials, n);
	for (i = shape->n_blocks; i < n; i++)
	{
		g_autoptr(LrgAirMaterial) guess
			= lrg_air_material_new_guess (lrg_voxel_block_registry_get_name (registry, (guint16) i));
		g_autoptr(LrgMadeOf)      sounds = _lrg_made_of_find_block (shape->voxels, (guint16) i, "sound");
		g_autoptr(LrgMadeOf)      warms = _lrg_made_of_find_block (shape->voxels, (guint16) i, "heat");

		if (sounds != NULL || warms != NULL)
		{
			LrgAirMaterial *made = lrg_made_of_make_air_material (sounds != NULL ? sounds : warms, guess, sounds != NULL, warms != NULL);

			g_object_unref (guess);
			guess = made;
		}

		shape->block_materials[i] = (guint8) lrg_air_grid_add_material (self, guess);
	}
	shape->n_blocks = n;
}

/* ==========================================================================
 * Putting bricks together
 * ========================================================================== */

/* Takes @shape's part out of @brick. */
static void
leave_brick (LrgAirGrid *self,
             Shape      *shape,
             guint       brick)
{
	/* The others stay in their order: where two surfaces lie in one place the first
	 * counts, and a level goes the same way each time only if that is the same. */
	if (self->lists[brick] != NULL)
		g_ptr_array_remove (self->lists[brick], shape);
	g_hash_table_add (self->dirty, GUINT_TO_POINTER (brick));
}

static void
enter_brick (LrgAirGrid *self,
             Shape      *shape,
             guint       brick)
{
	if (self->lists[brick] == NULL)
		self->lists[brick] = g_ptr_array_new ();
	g_ptr_array_add (self->lists[brick], shape);
	g_hash_table_add (self->dirty, GUINT_TO_POINTER (brick));
}

static void
leave_all (LrgAirGrid *self,
           Shape      *shape)
{
	GHashTableIter iter;
	gpointer       key;

	g_hash_table_iter_init (&iter, shape->parts);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		leave_brick (self, shape, GPOINTER_TO_UINT (key));
	g_hash_table_remove_all (shape->parts);
}

static void
enter_all (LrgAirGrid *self,
           Shape      *shape)
{
	GHashTableIter iter;
	gpointer       key;

	g_hash_table_iter_init (&iter, shape->parts);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		enter_brick (self, shape, GPOINTER_TO_UINT (key));
}

typedef struct
{
	gfloat  near_t;
	gfloat  far_t;
	guint8  near_mat;
	guint8  far_mat;
	gint8   normal[2];
	guint8  axis;
	guint16 point;
} Gather;

static gint
compare_links (gconstpointer a,
               gconstpointer b)
{
	const AirLink *l = a;
	const AirLink *m = b;

	if (l->point != m->point)
		return l->point < m->point ? -1 : 1;
	return (gint) l->axis - (gint) m->axis;
}

/* Whether point @p of the grid is in something, by the parts of the shapes. */
static gboolean
solid_at (LrgAirGrid *self,
          const gint *n,
          const gint *p)
{
	const GPtrArray *list;
	guint            brick;
	guint            point;
	guint            i;

	if (p[0] >= n[0] * AIR_B || p[1] >= n[1] * AIR_B || p[2] >= n[2] * AIR_B)
		return FALSE;
	brick = (guint) air_brick_index (n, p[0] / AIR_B, p[1] / AIR_B, p[2] / AIR_B);
	point = (guint) (p[0] % AIR_B + AIR_B * (p[1] % AIR_B + AIR_B * (p[2] % AIR_B)));
	list = self->lists[brick];
	for (i = 0; list != NULL && i < list->len; i++)
	{
		const Shape     *shape = g_ptr_array_index (list, i);
		const ShapePart *part = g_hash_table_lookup (shape->parts, GUINT_TO_POINTER (brick));

		if (part != NULL && part->solid != NULL && (part->solid[point >> 3] & (1u << (point & 7u))))
			return TRUE;
	}
	return FALSE;
}

static AirFine *
combine (LrgAirGrid *self,
         const gint *n,
         guint       brick)
{
	const GPtrArray  *list = self->lists[brick];
	g_autofree gint16 *which = NULL;       /* the gathered link of each way, or -1 */
	g_autoptr(GArray) gathered = NULL;
	g_autoptr(GArray) links = NULL;
	AirFine           *out;
	guint8             flags[AIR_POINTS];
	gint               b[3];
	gint               p[3];
	guint              n_solid = 0;
	guint              i;
	guint              k;

	if (list == NULL || list->len == 0)
	{
		/* the neighbour's first points can still be solid; the crossings into
		 * them are in this brick, so without any there is nothing */
		return g_atomic_rc_box_acquire (_lrg_air_fine_open ());
	}
	b[0] = (gint) (brick % (guint) n[0]) * AIR_B;
	b[1] = (gint) (brick / (guint) n[0] % (guint) n[1]) * AIR_B;
	b[2] = (gint) (brick / (guint) n[0] / (guint) n[1]) * AIR_B;
	memset (flags, 0, sizeof flags);
	which = g_new (gint16, AIR_POINTS * 3);
	memset (which, 0xff, AIR_POINTS * 3 * sizeof (gint16));
	gathered = g_array_new (FALSE, FALSE, sizeof (Gather));
	for (i = 0; i < list->len; i++)
	{
		const Shape     *shape = g_ptr_array_index (list, i);
		const ShapePart *part = g_hash_table_lookup (shape->parts, GUINT_TO_POINTER (brick));
		guint            j;

		if (part == NULL)
			continue;
		for (j = 0; part->solid != NULL && j < AIR_POINTS; j++)
			if (part->solid[j >> 3] & (1u << (j & 7u)))
				flags[j] = AIR_SOLID;
		for (j = 0; part->crossings != NULL && j < part->crossings->len; j++)
		{
			const Crossing *c = &g_array_index (part->crossings, Crossing, j);
			gfloat          t = (gfloat) c->t / 65535.0f;
			gint16         *at = &which[c->point * 3u + c->axis];
			Gather         *g;

			if (*at < 0)
			{
				Gather fresh;

				fresh.near_t = t;
				fresh.far_t = 1.0f - t;
				fresh.near_mat = fresh.far_mat = c->material;
				fresh.normal[0] = c->normal[0];
				fresh.normal[1] = c->normal[1];
				fresh.axis = c->axis;
				fresh.point = c->point;
				*at = (gint16) gathered->len;
				g_array_append_val (gathered, fresh);
				continue;
			}
			/* the first surface seen from each end */
			g = &g_array_index (gathered, Gather, *at);
			if (t < g->near_t)
			{
				g->near_t = t;
				g->near_mat = c->material;
				g->normal[0] = c->normal[0];
				g->normal[1] = c->normal[1];
			}
			if (1.0f - t < g->far_t)
			{
				g->far_t = 1.0f - t;
				g->far_mat = c->material;
			}
		}
	}
	links = g_array_new (FALSE, FALSE, sizeof (AirLink));
	for (i = 0, p[2] = b[2]; p[2] < b[2] + AIR_B; p[2]++)
		for (p[1] = b[1]; p[1] < b[1] + AIR_B; p[1]++)
			for (p[0] = b[0]; p[0] < b[0] + AIR_B; p[0]++, i++)
			{
				gboolean solid = (flags[i] & AIR_SOLID) != 0;

				n_solid += solid ? 1u : 0u;
				for (k = 0; k < 3; k++)
				{
					gint     q[3] = { p[0], p[1], p[2] };
					gint16   at = which[i * 3u + k];
					gboolean next;
					AirLink  link;

					q[k]++;
					if (q[k] >= n[k] * AIR_B)
					{
						/* the way out of the grid has no surface */
						if (solid)
							flags[i] |= (guint8) AIR_BLOCKED (k);
						continue;
					}
					next = q[k] - b[k] < AIR_B ? (flags[i + (k == 0 ? 1u : k == 1 ? (guint) AIR_B : (guint) (AIR_B * AIR_B))]
					                              & AIR_SOLID) != 0
					                           : solid_at (self, n, q);
					if (!solid && !next && at < 0)
						continue;
					flags[i] |= (guint8) AIR_BLOCKED (k);
					if (solid && next)
						continue;
					/* links are compared as bytes */
					memset (&link, 0, sizeof link);
					link.point = (guint16) i;
					link.axis = (guint8) k;
					if (at >= 0)
					{
						const Gather *g = &g_array_index (gathered, Gather, at);

						link.near_mat = g->near_mat;
						link.far_mat = g->far_mat;
						link.near_t = (guint8) lrintf (g->near_t * 255.0f);
						link.far_t = (guint8) lrintf (g->far_t * 255.0f);
						link.normal[0] = g->normal[0];
						link.normal[1] = g->normal[1];
					}
					else
					{
						/* shapes that are not quite closed */
						gfloat normal[3] = { 0.0f, 0.0f, 0.0f };

						normal[k] = solid ? 1.0f : -1.0f;
						_lrg_air_normal_encode (normal, link.normal);
						link.near_mat = link.far_mat = 1;
						link.near_t = link.far_t = 128;
					}
					g_array_append_val (links, link);
				}
			}
	if (links->len == 0 && n_solid == 0)
		return g_atomic_rc_box_acquire (_lrg_air_fine_open ());
	if (links->len == 0 && n_solid == AIR_POINTS)
		return g_atomic_rc_box_acquire (_lrg_air_fine_solid ());
	g_array_sort (links, compare_links);
	out = g_atomic_rc_box_alloc0 (sizeof (AirFine) + links->len * sizeof (AirLink));
	memcpy (out->flags, flags, sizeof flags);
	out->n_links = links->len;
	memcpy (out->links, links->data, links->len * sizeof (AirLink));
	for (i = 0, k = 0; i <= AIR_B * AIR_B; i++)
	{
		while (k < links->len && out->links[k].point < i * AIR_B)
			k++;
		out->row[i] = (guint16) k;
	}
	return out;
}

static gboolean
fine_equal (const AirFine *a,
            const AirFine *b)
{
	return a == b
	       || (a->n_links == b->n_links && memcmp (a->flags, b->flags, sizeof a->flags) == 0
	           && memcmp (a->links, b->links, a->n_links * sizeof (AirLink)) == 0);
}

/* ==========================================================================
 * The update
 * ========================================================================== */

/* A game has the other processors. */
#define QUIET_THREADS CLAMP (g_get_num_processors () / 4u, 1u, 4u)

typedef struct
{
	LrgAirGrid      *self;
	LrgAirSnapshot  *snap;
	const guint     *bricks;
	gpointer        *made;
	Shape          **shapes;
} Job;

/* Nobody wants the result any more. */
static inline gboolean
is_stopped (LrgAirGrid *self)
{
	return g_atomic_int_get (&self->stop) != 0;
}

static void
raster_range (gsize    first,
              gsize    last,
              gpointer data)
{
	Job  *job = data;
	gsize i;

	for (i = first; i < last && !is_stopped (job->self); i++)
		raster_mesh (job->shapes[i], job->self->n, job->self->origin, job->self->cell);
}

static void
combine_range (gsize    first,
               gsize    last,
               gpointer data)
{
	Job  *job = data;
	gsize i;

	for (i = first; i < last && !is_stopped (job->self); i++)
		job->made[i] = combine (job->self, job->snap->n, job->bricks[i]);
}

static void
brick_position (const gint *n,
                guint       brick,
                gint       *b)
{
	b[0] = (gint) (brick % (guint) n[0]);
	b[1] = (gint) (brick / (guint) n[0] % (guint) n[1]);
	b[2] = (gint) (brick / (guint) n[0] / (guint) n[1]);
}

static void
coarse_range (gsize    first,
              gsize    last,
              gpointer data)
{
	Job  *job = data;
	gsize i;

	for (i = first; i < last && !is_stopped (job->self); i++)
	{
		gint b[3];

		brick_position (job->snap->n, job->bricks[i], b);
		job->made[i] = _lrg_air_coarse_build (job->snap, b[0], b[1], b[2]);
	}
}

static void
finish_range (gsize    first,
              gsize    last,
              gpointer data)
{
	Job  *job = data;
	gsize i;

	for (i = first; i < last; i++)
	{
		gint b[3];

		brick_position (job->snap->n, job->bricks[i], b);
		_lrg_air_coarse_finish (job->snap, b[0], b[1], b[2], air_coarse (job->snap, job->bricks[i]));
	}
}

typedef struct
{
	LrgRangeFunc func;
	Job         *job;
} TeamJob;

static void
team_range (guint    first,
            guint    last,
            guint    worker,
            gpointer data)
{
	const TeamJob *team = data;

	team->func (first, last, team->job);
}

/* On threads that stay: a door has no time to start new ones. */
static void
run (gsize        n,
     gsize        grain,
     gsize        alone,
     LrgRangeFunc func,
     Job         *job)
{
	LrgAirGrid     *self = job->self;
	LrgWorkerTeam **workers = self->quiet ? &self->quiet_team : &self->team;
	TeamJob         team;

	if (n <= alone)
	{
		func (0, n, job);
		return;
	}
	if (*workers == NULL)
		*workers = _lrg_worker_team_new (self->quiet ? QUIET_THREADS : 0);
	team.func = func;
	team.job = job;
	_lrg_worker_team_run (*workers, (guint) n, (guint) grain, team_range, &team);
}

/* Whether a change of the points of a brick from @before to @after can be felt
 * in the coarse cells of each neighbour: they look twelve points far. */
static void
change_reach (const AirFine *before,
              const AirFine *after,
              gint          *lo,
              gint          *hi)
{
	gint  first[3] = { AIR_B, AIR_B, AIR_B };
	gint  last[3] = { -1, -1, -1 };
	guint row;
	guint k;

	for (row = 0; row < AIR_B * AIR_B; row++)
	{
		const guint n = (guint) after->row[row + 1u] - after->row[row];
		gint        c[3] = { 0, (gint) (row % AIR_B), (gint) (row / AIR_B) };
		gint        x;

		if (memcmp (&before->flags[row * AIR_B], &after->flags[row * AIR_B], AIR_B) == 0
		    && n == (guint) before->row[row + 1u] - before->row[row]
		    && memcmp (&before->links[before->row[row]], &after->links[after->row[row]], n * sizeof (AirLink)) == 0)
			continue;
		for (k = 1; k < 3; k++)
		{
			first[k] = MIN (first[k], c[k]);
			last[k] = MAX (last[k], c[k] + 1);
		}
		for (x = 0; x < AIR_B; x++)
		{
			const guint point = row * AIR_B + (guint) x;
			gboolean    same = before->flags[point] == after->flags[point];

			for (k = 0; k < 3 && same; k++)
			{
				const AirLink *a = _lrg_air_fine_find (before, point, k);
				const AirLink *b = _lrg_air_fine_find (after, point, k);

				same = (a == NULL) == (b == NULL) && (a == NULL || memcmp (a, b, sizeof *a) == 0);
			}
			if (same)
				continue;
			first[0] = MIN (first[0], x);
			last[0] = MAX (last[0], x + 1);
		}
	}
	for (k = 0; k < 3; k++)
	{
		lo[k] = first[k] < 12 ? -1 : 0;
		hi[k] = last[k] >= AIR_B - 12 ? 1 : 0;
	}
}

static guint *
keys_of (GHashTable *table,
         guint      *n)
{
	guint         *keys = g_new (guint, g_hash_table_size (table) + 1u);
	GHashTableIter iter;
	gpointer       key;

	*n = 0;
	g_hash_table_iter_init (&iter, table);
	while (g_hash_table_iter_next (&iter, &key, NULL))
		keys[(*n)++] = GPOINTER_TO_UINT (key);
	return keys;
}

/* Reads the blocks that changed.  They can only be read where they are changed,
 * so this is never done elsewhere; until @deadline, 0 for none.  Returns whether
 * all are done. */
static gboolean
refresh_voxels (LrgAirGrid *self,
                Shape      *shape,
                gint64      deadline)
{
	g_autofree guint *bricks = NULL;
	guint             n = 0;
	guint             i;

	if (shape->stale)
	{
		g_autoptr(GArray) chunks = lrg_voxel_world_get_chunk_coords (shape->voxels);

		leave_all (self, shape);
		for (i = 0; shape->enabled && chunks != NULL && i + 2u < chunks->len; i += 3u)
		{
			gint  lo[3];
			gint  hi[3];
			guint k;

			for (k = 0; k < 3; k++)
			{
				lo[k] = g_array_index (chunks, gint, i + k) * LRG_VOXEL_CHUNK_SIZE;
				hi[k] = lo[k] + LRG_VOXEL_CHUNK_SIZE - 1;
			}
			touch_voxels (self, shape, lo, hi);
		}
		shape->stale = FALSE;
	}
	if (!shape->enabled)
	{
		g_hash_table_remove_all (shape->touched);
		return TRUE;
	}
	if (g_hash_table_size (shape->touched) == 0)
		return TRUE;
	read_blocks (self, shape);
	bricks = keys_of (shape->touched, &n);
	for (i = 0; i < n; i++)
	{
		if (deadline != 0 && i > 0 && g_get_monotonic_time () >= deadline)
			return FALSE;
		g_hash_table_remove (shape->touched, GUINT_TO_POINTER (bricks[i]));
		if (g_hash_table_contains (shape->parts, GUINT_TO_POINTER (bricks[i])))
			leave_brick (self, shape, bricks[i]);
		g_hash_table_remove (shape->parts, GUINT_TO_POINTER (bricks[i]));
		raster_voxels (self, shape, bricks[i]);
		if (g_hash_table_contains (shape->parts, GUINT_TO_POINTER (bricks[i])))
			enter_brick (self, shape, bricks[i]);
	}
	return TRUE;
}

/* Takes over what was asked for since the last update.  On the caller's thread,
 * while no other works.  Returns whether there is something to do. */
static gboolean
begin (LrgAirGrid *self,
       gint64      deadline)
{
	GHashTableIter iter;
	gpointer       value;
	gboolean       all = TRUE;
	guint          i;

	g_atomic_int_set (&self->hurry, 0);
	for (i = 0; i < self->doomed->len; i++)
	{
		leave_all (self, g_ptr_array_index (self->doomed, i));
		shape_free (g_ptr_array_index (self->doomed, i));
	}
	g_ptr_array_set_size (self->doomed, 0);
	g_ptr_array_set_size (self->todo, 0);
	g_hash_table_iter_init (&iter, self->shapes);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		Shape *shape = value;

		if (shape->kind == SHAPE_VOXELS)
			all = refresh_voxels (self, shape, deadline) && all;
	}
	/* half a world would be heard as one */
	if (!all && ++self->voxel_waits < VOXEL_WAITS)
		return FALSE;
	self->voxel_waits = 0;
	g_hash_table_iter_init (&iter, self->shapes);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		Shape *shape = value;

		if (shape->kind != SHAPE_MESH || !shape->stale)
			continue;
		memcpy (shape->placed, shape->matrix, sizeof shape->placed);
		shape->shown = shape->enabled;
		shape->stale = FALSE;
		g_ptr_array_add (self->todo, shape);
	}
	self->work_sides = self->sides;
	self->work_anew = self->materials_new;
	self->materials_new = FALSE;
	if (self->work_anew || self->work_materials->len != self->materials->len)
	{
		g_ptr_array_set_size (self->work_materials, 0);
		for (i = 0; i < self->materials->len; i++)
			g_ptr_array_add (self->work_materials, g_object_ref (g_ptr_array_index (self->materials, i)));
	}
	return self->todo->len > 0 || self->work_anew || self->work_sides != self->snapshot->sides || self->snapshot->serial == 0
	       || g_hash_table_size (self->dirty) > 0 || g_hash_table_size (self->unsettled) > 0;
}

/* Rasterises what changed. */
static void
refresh_shapes (LrgAirGrid *self)
{
	g_autoptr(GPtrArray) stale = g_ptr_array_new ();
	gsize                triangles = 0;
	Job                  job;
	guint                i;

	for (i = 0; i < self->todo->len; i++)
	{
		Shape *shape = g_ptr_array_index (self->todo, i);

		leave_all (self, shape);
		if (!shape->shown)
			continue;
		triangles += shape->n_triangles;
		g_ptr_array_add (stale, shape);
	}
	memset (&job, 0, sizeof job);
	job.self = self;
	job.shapes = (Shape **) stale->pdata;
	run (stale->len, 1, triangles < 2000u ? stale->len : 0, raster_range, &job);
	for (i = 0; i < stale->len; i++)
		enter_all (self, g_ptr_array_index (stale, i));
}

/* It is there when the caller of the grid takes it. */
static void
publish (LrgAirGrid     *self,
         LrgAirSnapshot *snap)
{
	g_mutex_lock (&self->lock);
	self->ready = snap;
	g_mutex_unlock (&self->lock);
}

/* Everybody gets what was made.  Not while the thread is at work. */
static gboolean
take (LrgAirGrid *self)
{
	LrgAirSnapshot *before = NULL;

	g_mutex_lock (&self->lock);
	if (self->ready != NULL)
	{
		before = self->snapshot;
		self->snapshot = g_steal_pointer (&self->ready);
	}
	g_mutex_unlock (&self->lock);
	if (before == NULL)
		return FALSE;
	lrg_air_snapshot_unref (before);
	return TRUE;
}

static LrgAirSnapshot *
next_snapshot (LrgAirGrid *self)
{
	LrgAirSnapshot *snap = _lrg_air_snapshot_fork (self->snapshot);
	guint           i;

	snap->serial = self->snapshot->serial + 1u;
	snap->sides = self->work_sides;
	snap->materials = g_ptr_array_new_with_free_func (g_object_unref);
	for (i = 0; i < self->work_materials->len; i++)
		g_ptr_array_add (snap->materials, g_object_ref (g_ptr_array_index (self->work_materials, i)));
	return snap;
}

static void
mark_changed (LrgAirSnapshot *snap,
              guint           brick)
{
	AirPage *page = _lrg_air_page_edit (snap, brick);

	page->changed[brick % AIR_PAGE] = page->newest = snap->serial;
}

/* Finds the rooms again where things have come to rest.  That can take longer
 * than a door may wait: when something is asked for meanwhile it gives up, and
 * begins again once that has come to rest too. */
static gboolean
settle (LrgAirGrid *self)
{
	g_autofree guint *bricks = NULL;
	LrgAirSnapshot   *snap;
	guint             n = 0;
	guint             i;

	if (g_hash_table_size (self->unsettled) == 0)
		return FALSE;
	bricks = keys_of (self->unsettled, &n);
	g_hash_table_remove_all (self->unsettled);
	snap = next_snapshot (self);
	for (i = 0; i < n; i++)
		mark_changed (snap, bricks[i]);
	if (!_lrg_air_rooms_update (snap, self->snapshot, bricks, n, self->settled, self->quiet ? QUIET_THREADS : 0, &self->hurry, &self->next_room))
	{
		for (i = 0; i < n; i++)
			g_hash_table_add (self->unsettled, GUINT_TO_POINTER (bricks[i]));
		lrg_air_snapshot_unref (snap);
		return FALSE;
	}
	g_clear_pointer (&self->settled, lrg_air_snapshot_unref);
	self->settled = lrg_air_snapshot_ref (snap);
	publish (self, snap);
	return TRUE;
}

/* The update itself, on whatever thread.  Returns whether there is a new
 * snapshot. */
static gboolean
work (LrgAirGrid *self)
{
	LrgAirSnapshot        *before;
	LrgAirSnapshot        *snap;
	g_autoptr(GHashTable)  wide = NULL;
	g_autofree guint      *bricks = NULL;
	g_autofree guint      *around = NULL;
	g_autofree gpointer   *made = NULL;
	guint                  n = 0;
	guint                  n_changed = 0;
	guint                  n_around = 0;
	gboolean               sides;
	gboolean               anew;
	Job                    job;
	guint                  i;

	before = self->snapshot;
	refresh_shapes (self);
	sides = self->work_sides != before->sides;
	if (is_stopped (self))
		return FALSE;
	if (g_hash_table_size (self->dirty) == 0 && !sides && !self->work_anew && before->serial > 0)
		return settle (self);

	/* the points */
	bricks = keys_of (self->dirty, &n);
	g_hash_table_remove_all (self->dirty);
	made = g_new0 (gpointer, MAX (n, 1u));
	memset (&job, 0, sizeof job);
	job.self = self;
	job.snap = before;
	job.bricks = bricks;
	job.made = made;
	run (n, 8, 16, combine_range, &job);
	if (is_stopped (self))
	{
		for (i = 0; i < n; i++)
			if (made[i] != NULL)
				g_atomic_rc_box_release (made[i]);
		return FALSE;
	}
	for (i = 0; i < n; i++)
	{
		if (fine_equal (made[i], air_fine (before, bricks[i])))
		{
			g_atomic_rc_box_release (made[i]);
			continue;
		}
		made[n_changed] = made[i];
		bricks[n_changed++] = bricks[i];
	}
	if (n_changed == 0 && !sides && !self->work_anew && before->serial > 0)
		return settle (self);
	snap = next_snapshot (self);

	/* a coarse cell looks two cells far */
	wide = g_hash_table_new (NULL, NULL);
	for (i = 0; i < n_changed; i++)
	{
		AirPage *page;
		gint     b[3];
		gint     lo[3];
		gint     hi[3];
		gint     x;
		gint     y;
		gint     z;

		change_reach (air_fine (snap, bricks[i]), made[i], lo, hi);
		page = _lrg_air_page_edit (snap, bricks[i]);
		g_atomic_rc_box_release (page->fine[bricks[i] % AIR_PAGE]);
		page->fine[bricks[i] % AIR_PAGE] = made[i];
		brick_position (snap->n, bricks[i], b);
		for (z = MAX (b[2] + lo[2], 0); z <= MIN (b[2] + hi[2], snap->n[2] - 1); z++)
			for (y = MAX (b[1] + lo[1], 0); y <= MIN (b[1] + hi[1], snap->n[1] - 1); y++)
				for (x = MAX (b[0] + lo[0], 0); x <= MIN (b[0] + hi[0], snap->n[0] - 1); x++)
					g_hash_table_add (wide, GSIZE_TO_POINTER (air_brick_index (snap->n, x, y, z)));
	}
	around = keys_of (wide, &n_around);
	g_free (made);
	made = g_new0 (gpointer, MAX (n_around, 1u));
	job.snap = snap;
	job.bricks = around;
	job.made = made;
	run (n_around, 4, 4, coarse_range, &job);
	if (is_stopped (self))
	{
		for (i = 0; i < n_around; i++)
			if (made[i] != NULL)
				g_atomic_rc_box_release (made[i]);
		lrg_air_snapshot_unref (snap);
		return FALSE;
	}
	for (i = 0; i < n_around; i++)
	{
		AirPage *page = _lrg_air_page_edit (snap, around[i]);

		g_atomic_rc_box_release (page->coarse[around[i] % AIR_PAGE]);
		page->coarse[around[i] % AIR_PAGE] = made[i];
	}
	run (n_around, 4, 8, finish_range, &job);
	if (sides)
	{
		/* rooms at the border may be outside now */
		gsize all = air_n_bricks (snap->n);
		gsize k;

		g_free (around);
		around = g_new (guint, all);
		n_around = (guint) all;
		for (k = 0; k < all; k++)
			around[k] = (guint) k;
	}
	for (i = 0; i < n_around; i++)
		mark_changed (snap, around[i]);
	anew = before->serial == 0 || sides;
	for (i = 0; !anew && i < n_around; i++)
		g_hash_table_add (self->unsettled, GUINT_TO_POINTER (around[i]));
	if (anew || self->only_cells)
		g_hash_table_remove_all (self->unsettled);
	if ((anew || !self->only_cells)
	    && !_lrg_air_rooms_update (snap, anew ? NULL : before, around, n_around, NULL, self->quiet ? QUIET_THREADS : 0, &self->stop,
	                               &self->next_room))
	{
		lrg_air_snapshot_unref (snap);
		return FALSE;
	}
	if (anew && !self->only_cells)
	{
		g_clear_pointer (&self->settled, lrg_air_snapshot_unref);
		self->settled = lrg_air_snapshot_ref (snap);
	}
	if (!anew && self->only_cells)
	{
		snap->room_table = g_array_ref (before->room_table);
		snap->openings = g_array_ref (before->openings);
		snap->walls = before->walls != NULL ? g_array_ref (before->walls) : NULL;
	}
	publish (self, snap);
	return TRUE;
}

static gpointer
worker_main (gpointer data)
{
	LrgAirGrid *self = data;

	(void) _lrg_cpu_affinity_widen ();
	g_mutex_lock (&self->lock);
	while (!self->quit)
	{
		if (!self->busy)
		{
			g_cond_wait (&self->wake, &self->lock);
			continue;
		}
		g_mutex_unlock (&self->lock);
		(void) work (self);
		g_mutex_lock (&self->lock);
		self->busy = FALSE;
		g_cond_broadcast (&self->wake);
	}
	g_mutex_unlock (&self->lock);
	return NULL;
}

/* Waits for the thread, until @end or without one for as long as it takes.
 * Returns whether it is done. */
static gboolean
wait_for_worker (LrgAirGrid *self,
                 gint64      end)
{
	gboolean done;

	g_mutex_lock (&self->lock);
	while (self->busy)
		if (end == 0)
			g_cond_wait (&self->wake, &self->lock);
		else if (!g_cond_wait_until (&self->wake, &self->lock, end))
			break;
	done = !self->busy;
	g_mutex_unlock (&self->lock);
	return done;
}

/* Lets the thread do what there is to do, if there is something. */
static void
launch (LrgAirGrid *self)
{
	self->quiet = TRUE;
	if (!begin (self, g_get_monotonic_time () + VOXEL_TIME))
		return;
	if (self->worker == NULL)
		self->worker = g_thread_new ("air grid", worker_main, self);
	self->age = 0;
	g_mutex_lock (&self->lock);
	self->busy = TRUE;
	g_cond_broadcast (&self->wake);
	g_mutex_unlock (&self->lock);
}

gboolean
lrg_air_grid_update (LrgAirGrid *self)
{
	gboolean any;

	g_return_val_if_fail (LRG_IS_AIR_GRID (self), FALSE);
	g_return_val_if_fail (self->snapshot != NULL, FALSE);   /* not from lrg_air_grid_new() */

	(void) wait_for_worker (self, 0);
	any = take (self);
	self->quiet = FALSE;
	if (begin (self, 0))
		(void) work (self);
	return take (self) || any;
}

gboolean
lrg_air_grid_update_in_background (LrgAirGrid *self,
                                   guint       wait_ms)
{
	const gint64 end = g_get_monotonic_time () + (gint64) wait_ms * 1000;
	gboolean     any = FALSE;

	g_return_val_if_fail (LRG_IS_AIR_GRID (self), FALSE);
	g_return_val_if_fail (self->snapshot != NULL, FALSE);

	if (!lrg_air_grid_is_updating (self))
	{
		any = take (self);
		launch (self);
	}
	if (wait_ms > 0 && wait_for_worker (self, end))
	{
		any = take (self) || any;
		/* it gave up looking for rooms for what was asked for since */
		if (!any && g_atomic_int_get (&self->hurry) != 0)
		{
			launch (self);
			if (wait_for_worker (self, end))
				any = take (self);
		}
	}
	return any;
}

gboolean
_lrg_air_grid_update_live (LrgAirGrid *self)
{
	gboolean busy;
	gboolean any;

	g_mutex_lock (&self->lock);
	busy = self->busy || self->ready != NULL;
	g_mutex_unlock (&self->lock);
	if (busy)
	{
		self->age = MIN (self->age + 1u, 1000u);
		/* not before, though it be done, and waited for only once */
		if (self->age < LATER || !wait_for_worker (self, self->age == LATER ? g_get_monotonic_time () + PATIENCE : 1))
			return FALSE;
	}
	any = take (self);
	launch (self);
	return any;
}

/* Whether another update would find nothing to do: what was asked for is in the
 * snapshot, and the rooms are found. */
gboolean
_lrg_air_grid_is_settled (LrgAirGrid *self)
{
	GHashTableIter iter;
	gpointer       value;
	gboolean       busy;

	g_mutex_lock (&self->lock);
	busy = self->busy || self->ready != NULL;
	g_mutex_unlock (&self->lock);
	/* the rest is the thread's while it works */
	if (busy || self->snapshot->serial == 0 || self->materials_new || self->sides != self->snapshot->sides || self->doomed->len > 0
	    || g_hash_table_size (self->dirty) > 0 || g_hash_table_size (self->unsettled) > 0)
		return FALSE;
	g_hash_table_iter_init (&iter, self->shapes);
	while (g_hash_table_iter_next (&iter, NULL, &value))
	{
		const Shape *shape = value;

		if (shape->stale || (shape->kind == SHAPE_VOXELS && g_hash_table_size (shape->touched) > 0))
			return FALSE;
	}
	return TRUE;
}

gboolean
lrg_air_grid_is_updating (LrgAirGrid *self)
{
	gboolean busy;

	g_return_val_if_fail (LRG_IS_AIR_GRID (self), FALSE);

	g_mutex_lock (&self->lock);
	busy = self->busy;
	g_mutex_unlock (&self->lock);
	return busy;
}

LrgAirSnapshot *
lrg_air_grid_ref_snapshot (LrgAirGrid *self)
{
	LrgAirSnapshot *snap;

	g_return_val_if_fail (LRG_IS_AIR_GRID (self), NULL);
	g_return_val_if_fail (self->snapshot != NULL, NULL);

	g_mutex_lock (&self->lock);
	snap = lrg_air_snapshot_ref (self->snapshot);
	g_mutex_unlock (&self->lock);
	return snap;
}

/* ==========================================================================
 * Object
 * ========================================================================== */

static void
lrg_air_grid_finalize (GObject *object)
{
	LrgAirGrid *self = LRG_AIR_GRID (object);
	guint       s;

	if (self->worker != NULL)
	{
		/* it looks at this often */
		g_atomic_int_set (&self->stop, 1);
		g_atomic_int_set (&self->hurry, 1);
		g_mutex_lock (&self->lock);
		self->quit = TRUE;
		g_cond_broadcast (&self->wake);
		g_mutex_unlock (&self->lock);
		g_thread_join (self->worker);
	}
	g_clear_pointer (&self->known, g_hash_table_unref);
	g_clear_pointer (&self->team, _lrg_worker_team_free);
	g_clear_pointer (&self->quiet_team, _lrg_worker_team_free);
	for (s = 0; s < self->doomed->len; s++)
		shape_free (g_ptr_array_index (self->doomed, s));
	g_ptr_array_unref (self->doomed);
	g_ptr_array_unref (self->todo);
	g_ptr_array_unref (self->work_materials);
	g_hash_table_unref (self->shapes);
	if (self->snapshot != NULL)
	{
		gsize n = air_n_bricks (self->snapshot->n);
		gsize i;

		for (i = 0; i < n; i++)
			if (self->lists[i] != NULL)
				g_ptr_array_unref (self->lists[i]);
		lrg_air_snapshot_unref (self->snapshot);
		g_clear_pointer (&self->ready, lrg_air_snapshot_unref);
		g_clear_pointer (&self->settled, lrg_air_snapshot_unref);
	}
	g_free (self->lists);
	g_hash_table_unref (self->dirty);
	g_hash_table_unref (self->unsettled);
	g_ptr_array_unref (self->materials);
	g_mutex_clear (&self->lock);
	g_cond_clear (&self->wake);
	G_OBJECT_CLASS (lrg_air_grid_parent_class)->finalize (object);
}

static void
lrg_air_grid_class_init (LrgAirGridClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_grid_finalize;
}

static void
lrg_air_grid_init (LrgAirGrid *self)
{
	g_autoptr(LrgAirMaterial) plaster = lrg_air_material_new_preset ("plaster");

	g_mutex_init (&self->lock);
	g_cond_init (&self->wake);
	self->todo = g_ptr_array_new ();
	self->doomed = g_ptr_array_new ();
	self->work_materials = g_ptr_array_new_with_free_func (g_object_unref);
	self->shapes = g_hash_table_new_full (NULL, NULL, NULL, shape_free);
	self->dirty = g_hash_table_new (NULL, NULL);
	self->unsettled = g_hash_table_new (NULL, NULL);
	self->known = g_hash_table_new_full (NULL, NULL, NULL, _lrg_air_world_part_free);
	self->materials = g_ptr_array_new_with_free_func (g_object_unref);
	self->next_shape = 1;
	self->next_room = 1;
	self->sides = LRG_AIR_SIDE_ALL & ~LRG_AIR_SIDE_Y_MIN;
	lrg_air_grid_add_material (self, plaster);
}

LrgAirGrid *
lrg_air_grid_new (const gfloat *min,
                  const gfloat *size,
                  gfloat        cell)
{
	LrgAirGrid     *self;
	LrgAirSnapshot *snap;
	gdouble         bricks[3];
	const gfloat    wanted = cell;
	gsize           n;
	gsize           i;
	guint           k;

	g_return_val_if_fail (min != NULL && size != NULL, NULL);
	g_return_val_if_fail (isfinite (cell) && cell > 0.0f, NULL);
	g_return_val_if_fail (are_finite (min, 3) && are_finite (size, 3), NULL);
	g_return_val_if_fail (size[0] > 0.0f && size[1] > 0.0f && size[2] > 0.0f, NULL);

	/* one brick holds everything then */
	cell = MIN (cell, MAX (size[0], MAX (size[1], size[2])));
	for (;; cell *= 2.0f)
	{
		for (k = 0; k < 3; k++)
			bricks[k] = MAX (ceil ((gdouble) size[k] / ((gdouble) cell * AIR_B) - 1e-4), 1.0);
		if (bricks[0] <= MOST_ALONG && bricks[1] <= MOST_ALONG && bricks[2] <= MOST_ALONG
		    && bricks[0] * bricks[1] * bricks[2] <= MOST_BRICKS)
			break;
	}
	if (cell > wanted)
		g_warning ("LrgAirGrid: %g x %g x %g m are too many cells of %g m: they are %g m", (gdouble) size[0], (gdouble) size[1],
		           (gdouble) size[2], (gdouble) wanted, (gdouble) cell);

	self = g_object_new (LRG_TYPE_AIR_GRID, NULL);
	snap = g_atomic_rc_box_new0 (LrgAirSnapshot);
	snap->number = _lrg_air_snapshot_next_number ();
	snap->cell = cell;
	snap->sides = self->sides;
	for (k = 0; k < 3; k++)
	{
		snap->origin[k] = min[k];
		snap->n[k] = (gint) bricks[k];
	}
	n = air_n_bricks (snap->n);
	snap->pages = g_new (AirPage *, air_n_pages (snap->n));
	snap->pages[0] = _lrg_air_page_new ();
	for (i = 1; i < air_n_pages (snap->n); i++)
		snap->pages[i] = g_atomic_rc_box_acquire (snap->pages[0]);
	snap->room_table = g_array_new (FALSE, TRUE, sizeof (LrgAirRoom));
	snap->openings = g_array_new (FALSE, TRUE, sizeof (LrgAirOpening));
	snap->materials = g_ptr_array_new_with_free_func (g_object_unref);
	self->snapshot = snap;
	memcpy (self->origin, snap->origin, sizeof self->origin);
	memcpy (self->n, snap->n, sizeof self->n);
	self->cell = snap->cell;
	self->lists = g_new0 (GPtrArray *, n);
	return self;
}

void
lrg_air_grid_set_open_sides (LrgAirGrid  *self,
                             LrgAirSides  sides)
{
	g_return_if_fail (LRG_IS_AIR_GRID (self));
	self->sides = sides & LRG_AIR_SIDE_ALL;
}

guint
lrg_air_grid_add_material (LrgAirGrid     *self,
                           LrgAirMaterial *material)
{
	guint i;

	g_return_val_if_fail (LRG_IS_AIR_GRID (self), 1);
	g_return_val_if_fail (LRG_IS_AIR_MATERIAL (material), 1);

	for (i = 0; i < self->materials->len; i++)
		if (lrg_air_material_equal (g_ptr_array_index (self->materials, i), material))
			return i + 1u;
	if (self->materials->len >= 255u)
	{
		g_warning ("LrgAirGrid: more than 255 materials: %s sounds like plaster", lrg_air_material_get_name (material));
		return 1;
	}
	g_ptr_array_add (self->materials, lrg_air_material_copy (material));
	self->materials_new = TRUE;
	return self->materials->len;
}

guint
lrg_air_grid_add_mesh (LrgAirGrid    *self,
                       const gfloat  *positions,
                       gsize          n_floats,
                       const guint32 *indices,
                       gsize          n_indices,
                       const gfloat  *matrix,
                       guint          material,
                       const guint8  *triangle_materials)
{
	Shape *shape;
	gsize  i;

	g_return_val_if_fail (LRG_IS_AIR_GRID (self), LRG_AIR_NO_SHAPE);
	g_return_val_if_fail (material >= 1 && material <= self->materials->len, LRG_AIR_NO_SHAPE);

	if (indices == NULL)
		n_indices = n_floats / 3u;
	if (positions == NULL || n_floats < 9u || n_indices < 3u)
		return LRG_AIR_NO_SHAPE;
	for (i = 0; indices != NULL && i < n_indices; i++)
		g_return_val_if_fail (indices[i] < n_floats / 3u, LRG_AIR_NO_SHAPE);
	for (i = 0; i < n_floats; i++)
		g_return_val_if_fail (isfinite (positions[i]), LRG_AIR_NO_SHAPE);
	/* what the physics lost is nowhere */
	if (matrix != NULL && !are_finite (matrix, 16))
		return LRG_AIR_NO_SHAPE;

	shape = shape_new (self, SHAPE_MESH);
	shape->material = (guint8) material;
	shape->n_vertices = n_floats / 3u;
	shape->positions = g_memdup2 (positions, shape->n_vertices * 3u * sizeof (gfloat));
	shape->n_triangles = n_indices / 3u;
	shape->indices = g_new (guint32, shape->n_triangles * 3u);
	for (i = 0; i < shape->n_triangles * 3u; i++)
		shape->indices[i] = indices != NULL ? indices[i] : (guint32) i;
	if (triangle_materials != NULL)
	{
		shape->materials = g_memdup2 (triangle_materials, shape->n_triangles);
		for (i = 0; i < shape->n_triangles; i++)
			if (shape->materials[i] == 0 || shape->materials[i] > self->materials->len)
				shape->materials[i] = (guint8) material;
	}
	if (matrix != NULL)
		memcpy (shape->matrix, matrix, sizeof shape->matrix);
	return shape->id;
}

guint
lrg_air_grid_add_box (LrgAirGrid   *self,
                      const gfloat *half_extents,
                      const gfloat *matrix,
                      guint         material)
{
	static const guint32 indices[36] = {
		0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5,        /* -x, +x */
		0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3,        /* -y, +y */
		0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6         /* -z, +z */
	};
	gfloat               corners[24];
	guint                i;

	g_return_val_if_fail (half_extents != NULL, LRG_AIR_NO_SHAPE);

	for (i = 0; i < 8; i++)
	{
		corners[i * 3u] = i & 1u ? half_extents[0] : -half_extents[0];
		corners[i * 3u + 1u] = i & 2u ? half_extents[1] : -half_extents[1];
		corners[i * 3u + 2u] = i & 4u ? half_extents[2] : -half_extents[2];
	}
	return lrg_air_grid_add_mesh (self, corners, 24, indices, 36, matrix, material, NULL);
}

guint
lrg_air_grid_add_voxels (LrgAirGrid    *self,
                         LrgVoxelWorld *world)
{
	static const gchar *const names[] = { "voxel-changed", "voxel-state-changed", "chunk-loaded", "chunk-unloaded" };
	Shape                    *shape;
	guint                     i;

	g_return_val_if_fail (LRG_IS_AIR_GRID (self), LRG_AIR_NO_SHAPE);
	g_return_val_if_fail (LRG_IS_VOXEL_WORLD (world), LRG_AIR_NO_SHAPE);

	shape = shape_new (self, SHAPE_VOXELS);
	shape->voxels = g_object_ref (world);
	shape->touched = g_hash_table_new (NULL, NULL);
	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		Follow *follow = g_new (Follow, 1);

		follow->grid = self;
		follow->shape = shape->id;
		shape->handlers[i] = g_signal_connect_data (world, names[i],
		                                            i < 2 ? G_CALLBACK (on_voxel_changed) : G_CALLBACK (on_chunk_changed),
		                                            follow, follow_free, G_CONNECT_DEFAULT);
	}
	return shape->id;
}

static Shape *
find_shape (LrgAirGrid *self,
            guint       id)
{
	return g_hash_table_lookup (self->shapes, GUINT_TO_POINTER (id));
}

void
lrg_air_grid_set_shape_matrix (LrgAirGrid   *self,
                               guint         shape,
                               const gfloat *matrix)
{
	Shape *s;

	g_return_if_fail (LRG_IS_AIR_GRID (self));
	g_return_if_fail (matrix != NULL);
	s = find_shape (self, shape);
	g_return_if_fail (s != NULL && s->kind == SHAPE_MESH);

	if (memcmp (s->matrix, matrix, sizeof s->matrix) == 0 || !are_finite (matrix, 16))
		return;
	memcpy (s->matrix, matrix, sizeof s->matrix);
	s->stale = TRUE;
	g_atomic_int_set (&self->hurry, 1);
}

void
lrg_air_grid_set_shape_enabled (LrgAirGrid *self,
                                guint       shape,
                                gboolean    enabled)
{
	Shape *s;

	g_return_if_fail (LRG_IS_AIR_GRID (self));
	s = find_shape (self, shape);
	g_return_if_fail (s != NULL);

	if (s->enabled == !!enabled)
		return;
	s->enabled = !!enabled;
	s->stale = TRUE;
	g_atomic_int_set (&self->hurry, 1);
}

void
lrg_air_grid_remove_shape (LrgAirGrid *self,
                           guint       shape)
{
	Shape *s;

	g_return_if_fail (LRG_IS_AIR_GRID (self));
	s = find_shape (self, shape);
	if (s == NULL)
		return;
	/* the thread may be at it: it goes with the next update */
	g_hash_table_steal (self->shapes, GUINT_TO_POINTER (shape));
	g_ptr_array_add (self->doomed, s);
	g_atomic_int_set (&self->hurry, 1);
}

void
_lrg_air_grid_get_box (LrgAirGrid *self,
                       gfloat     *min,
                       gfloat     *max)
{
	const LrgAirSnapshot *snap = self->snapshot;
	guint                 k;

	for (k = 0; k < 3; k++)
	{
		min[k] = snap->origin[k];
		max[k] = snap->origin[k] + (gfloat) (snap->n[k] * AIR_B) * snap->cell;
	}
}

void
_lrg_air_grid_set_ground (LrgAirGrid *self,
                          guint       shape)
{
	Shape *s = find_shape (self, shape);

	if (s != NULL)
		s->ground = TRUE;
}

void
lrg_air_grid_set_skip_movers (LrgAirGrid *self,
                              gboolean    skip)
{
	g_return_if_fail (LRG_IS_AIR_GRID (self));
	self->skip_movers = skip;
}

void
_lrg_air_grid_set_only_cells (LrgAirGrid *self)
{
	self->only_cells = TRUE;
}

gboolean
_lrg_air_grid_get_skip_movers (LrgAirGrid *self)
{
	return self->skip_movers;
}

guint
lrg_air_grid_sync_world (LrgAirGrid *self,
                         LrgWorld3D *world)
{
	g_return_val_if_fail (LRG_IS_AIR_GRID (self), 0);
	g_return_val_if_fail (LRG_IS_WORLD3D (world), 0);

	return _lrg_air_world_sync (self, world, self->known);
}

void
_lrg_air_grid_let_go_of_world (LrgAirGrid *self)
{
	g_hash_table_remove_all (self->known);
}

/* ==========================================================================
 * Looking at it
 * ========================================================================== */

static void
draw_walls (LrgAirSnapshot *snap,
            LrgDebugDraw   *draw,
            const gfloat   *around,
            gfloat          radius)
{
	g_autoptr(GrlColor) color = grl_color_new (255, 170, 60, 255);
	const gfloat        edge = snap->cell * (gfloat) AIR_B;
	gsize               n = air_n_bricks (snap->n);
	gsize               i;
	guint               k;

	for (i = 0; i < n; i++)
	{
		const AirFine *fine = air_fine (snap, i);
		gint           b[3];
		gboolean       near = TRUE;
		guint          l;

		if (fine->n_links == 0)
			continue;
		brick_position (snap->n, (guint) i, b);
		for (k = 0; around != NULL && k < 3; k++)
		{
			gfloat lo = snap->origin[k] + edge * (gfloat) b[k];

			near = near && around[k] + radius >= lo && around[k] - radius <= lo + edge;
		}
		for (l = 0; near && l < fine->n_links; l++)
		{
			const AirLink        *link = &fine->links[l];
			g_autoptr(GrlVector3) from = NULL;
			g_autoptr(GrlVector3) to = NULL;
			gfloat                normal[3];
			gfloat                p[3];
			gfloat                far = 0.0f;

			p[0] = (gfloat) (link->point % AIR_B);
			p[1] = (gfloat) (link->point / AIR_B % AIR_B);
			p[2] = (gfloat) (link->point / (AIR_B * AIR_B));
			p[link->axis] += (gfloat) link->near_t / 255.0f;
			_lrg_air_normal_decode (link->normal, normal);
			for (k = 0; k < 3; k++)
			{
				p[k] = snap->origin[k] + edge * (gfloat) b[k] + (p[k] + 0.5f) * snap->cell;
				if (around != NULL)
					far += (p[k] - around[k]) * (p[k] - around[k]);
			}
			if (around != NULL && far > radius * radius)
				continue;
			from = grl_vector3_new (p[0], p[1], p[2]);
			to = grl_vector3_new (p[0] + normal[0] * snap->cell * 0.5f, p[1] + normal[1] * snap->cell * 0.5f,
			                      p[2] + normal[2] * snap->cell * 0.5f);
			lrg_debug_draw_line (draw, from, to, color, 0.0f);
		}
	}
}

void
lrg_air_grid_debug_draw (LrgAirGrid   *self,
                         LrgDebugDraw *draw,
                         LrgAirDebug   what,
                         const gfloat *around,
                         gfloat        radius)
{
	g_autoptr(LrgAirSnapshot) snap = NULL;

	g_return_if_fail (LRG_IS_AIR_GRID (self));
	g_return_if_fail (LRG_IS_DEBUG_DRAW (draw));

	snap = lrg_air_grid_ref_snapshot (self);
	_lrg_air_snapshot_debug_draw (snap, draw, what, around, radius);
}

void
_lrg_air_snapshot_debug_draw (LrgAirSnapshot *snap,
                              LrgDebugDraw   *draw,
                              LrgAirDebug     what,
                              const gfloat   *around,
                              gfloat          radius)
{
	guint i;

	if (what & LRG_AIR_DEBUG_WALLS)
		draw_walls (snap, draw, around, radius);
	for (i = 0; (what & LRG_AIR_DEBUG_ROOMS) && i < snap->room_table->len; i++)
	{
		const LrgAirRoom     *room = &g_array_index (snap->room_table, LrgAirRoom, i);
		/* neighbours in different colours */
		g_autoptr(GrlColor)   color = grl_color_new ((guint8) (90u + room->id * 83u % 160u), (guint8) (90u + room->id * 47u % 160u),
		                                             (guint8) (90u + room->id * 131u % 160u), 255);
		g_autoptr(GrlVector3) min = grl_vector3_new (room->min[0], room->min[1], room->min[2]);
		g_autoptr(GrlVector3) max = grl_vector3_new (room->max[0], room->max[1], room->max[2]);

		if (!room->outside)
			lrg_debug_draw_box (draw, min, max, color, 0.0f);
	}
	for (i = 0; (what & LRG_AIR_DEBUG_OPENINGS) && i < snap->openings->len; i++)
	{
		const LrgAirOpening  *o = &g_array_index (snap->openings, LrgAirOpening, i);
		g_autoptr(GrlColor)   color = grl_color_new (80, 220, 255, 255);
		g_autoptr(GrlVector3) min = grl_vector3_new (o->min[0], o->min[1], o->min[2]);
		g_autoptr(GrlVector3) max = grl_vector3_new (o->max[0], o->max[1], o->max[2]);
		g_autoptr(GrlVector3) center = grl_vector3_new (o->center[0], o->center[1], o->center[2]);
		g_autoptr(GrlVector3) tip = grl_vector3_new (o->center[0] + o->normal[0] * 0.5f, o->center[1] + o->normal[1] * 0.5f,
		                                             o->center[2] + o->normal[2] * 0.5f);

		lrg_debug_draw_box (draw, min, max, color, 0.0f);
		lrg_debug_draw_arrow (draw, center, tip, 0.12f, color, 0.0f);
	}
}
