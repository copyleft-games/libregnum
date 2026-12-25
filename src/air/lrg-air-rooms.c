/* lrg-air-rooms.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Rooms and openings of LrgAirGrid, on level 1.
 *
 * How far each cell is from the nearest wall makes a landscape with a summit
 * in every room and a pass in every door.  Flooding it from the summits down
 * gives basins, too many of them.  Each border between two then moves to the
 * narrowest place near it, the smallest cut of a flow from one basin to the
 * other: the plane of the door, with its true area.  Where the space behind
 * that place gets wider on both sides it is an opening between two rooms;
 * where it does not, as anywhere along a corridor, the two are one.
 *
 * While something moves only the borders near it are looked for again: that is
 * quick, and right for a door.  When it has come to rest the rooms it touched
 * are flooded again.  Space that goes on beyond
 * the grid is too large for that and keeps its shape.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-grid-private.h"
#include "../scene/lrg-texel-map-private.h"

/* A pass this high against the lower summit is not even looked at. */
#define PASS_RATIO      0.92f
/* An opening is at most this much of the space behind it. */
#define NARROW          0.7f
#define SMALL_ROOM      0.6f       /* m3; less is a niche of its neighbour */
#define NO_ROOM_BELOW   0.05f      /* m3 */
#define WAY_OPEN        0.04f      /* of a face */
#define CUT_REACH       7u         /* cells to each side of a border */
#define CUT_MOST        60000u     /* cells; borders of open country are larger */

/* The part of the grid that is worked on: cells of level 1. */
typedef struct
{
	const LrgAirSnapshot *snap;
	gint                  first[3];
	gint                  size[3];
	gsize                 n;
	gsize                 stride[3];
	gfloat               *distance;    /* to the nearest wall, in cells */
	guint32              *basin;       /* 0: none */
	guint                 threads;     /* 0: all */
	const gint           *stop;
} Area;

/* Whether nobody wants the result any more; asked now and then for the cell @i
 * of a long loop. */
static inline gboolean
is_stopped (const Area *area,
            gsize       i)
{
	return (i & 0xffffu) == 0 && g_atomic_int_get (area->stop) != 0;
}

static const AirCoarseCell *
cell_at (const LrgAirSnapshot *snap,
         const gint           *c)
{
	return &air_coarse (snap, air_brick_index (snap->n, c[0] / AIR_L1, c[1] / AIR_L1, c[2] / AIR_L1))
	            ->cells[c[0] % AIR_L1 + AIR_L1 * (c[1] % AIR_L1 + AIR_L1 * (c[2] % AIR_L1))];
}

static guint16
label_at (const LrgAirSnapshot *snap,
          const gint           *c)
{
	const AirRooms *rooms = air_rooms (snap, air_brick_index (snap->n, c[0] / AIR_L1, c[1] / AIR_L1, c[2] / AIR_L1));

	return rooms != NULL ? air_label (rooms, c[0] % AIR_L1 + AIR_L1 * (c[1] % AIR_L1 + AIR_L1 * (c[2] % AIR_L1)))
	       : AIR_NO_ROOM;
}

static void
area_position (const Area *area,
               gsize       at,
               gint       *c)
{
	c[0] = area->first[0] + (gint) (at % (gsize) area->size[0]);
	c[1] = area->first[1] + (gint) (at / (gsize) area->size[0] % (gsize) area->size[1]);
	c[2] = area->first[2] + (gint) (at / (gsize) area->size[0] / (gsize) area->size[1]);
}

/* Notes a cell of the area: there are never 2^32. */
static inline void
add_cell (GArray *cells,
          gsize   at)
{
	const guint32 number = (guint32) at;

	g_array_append_val (cells, number);
}

/* ==========================================================================
 * Distance to the walls
 * ========================================================================== */

typedef struct
{
	Area     *area;
	guint     axis;
	guint32  *nearest;     /* 1 a cell: the number of the nearest point of a wall */
	gfloat   *walls;       /* those: 3 each, in cells of the area */
	GArray  **found;       /* the same, those of each slice along z */
	guint32  *before;      /* how many the slices before one have */
} DistanceJob;

#define NO_WALL G_MAXUINT32

/*
 * One axis of the distance transform of Felzenszwalb and Huttenlocher
 * ("Distance Transforms of Sampled Functions", 2012): the lower envelope of
 * parabolas.  Theirs stand on the cells; these stand where the walls are, so
 * that a window of 1.3 m is narrower than a corridor of 1.6 m with cells of
 * 25 cm too.
 */
static void
distance_lines (gsize    first,
                gsize    last,
                gpointer data)
{
	const DistanceJob *job = data;
	Area              *area = job->area;
	const guint        a = job->axis;
	const guint        u = a == 0 ? 1u : 0u;
	const guint        v = a == 2 ? 1u : 2u;
	const gint         n = area->size[a];
	const gsize        step = area->stride[a];
	g_autofree guint32 *points = g_new (guint32, n);
	g_autofree gfloat *vertex = g_new (gfloat, n);
	g_autofree gfloat *base = g_new (gfloat, n);
	g_autofree gfloat *from = g_new (gfloat, n + 1);
	g_autofree gint   *which = g_new (gint, n);
	g_autofree gint   *hull = g_new (gint, n);
	gsize              line;

	for (line = first; line < last; line++)
	{
		const gsize cu = line % (gsize) area->size[u];
		const gsize cv = line / (gsize) area->size[u];
		guint32    *w = job->nearest + cu * area->stride[u] + cv * area->stride[v];
		gint        count = 0;
		gint        k = -1;
		gint        q;
		gint        i;

		for (q = 0; q < n; q++)
		{
			const guint32 mine = w[(gsize) q * step];
			const gfloat *p;
			gfloat        du;
			gfloat        dv;

			if (mine == NO_WALL)
				continue;
			p = job->walls + (gsize) mine * 3u;
			points[count] = mine;
			du = p[u] - ((gfloat) cu + 0.5f);
			dv = p[v] - ((gfloat) cv + 0.5f);
			/* in order of where they stand, which is nearly that of the cells */
			for (i = count; i > 0 && vertex[i - 1] > p[a]; i--)
			{
				vertex[i] = vertex[i - 1];
				base[i] = base[i - 1];
				which[i] = which[i - 1];
			}
			vertex[i] = p[a];
			base[i] = du * du + dv * dv;
			which[i] = count++;
		}
		for (q = 0; q < count; q++)
		{
			gfloat s = -G_MAXFLOAT;

			while (k >= 0)
			{
				gfloat apart = vertex[q] - vertex[hull[k]];

				if (apart < 1e-4f)
				{
					if (base[q] >= base[hull[k]])
						break;
					k--;
					continue;
				}
				s = 0.5f * (vertex[q] + vertex[hull[k]] + (base[q] - base[hull[k]]) / apart);
				if (s > from[k])
					break;
				k--;
			}
			if (k >= 0 && vertex[q] - vertex[hull[k]] < 1e-4f)
				continue;
			k++;
			hull[k] = q;
			from[k] = k == 0 ? -G_MAXFLOAT : s;
			from[k + 1] = G_MAXFLOAT;
		}
		if (k < 0)
			continue;
		k = 0;
		for (q = 0; q < n; q++)
		{
			while (from[k + 1] < (gfloat) q + 0.5f)
				k++;
			w[(gsize) q * step] = points[which[hull[k]]];
		}
	}
}

/* The nearest wall of each cell that has one. */
static void
seed_range (gsize    first,
            gsize    last,
            gpointer data)
{
	const DistanceJob *job = data;
	Area              *area = job->area;
	gint               c[3];
	gsize              z;
	guint              k;

	for (z = first; z < last; z++)
	{
		guint32 *nearest = job->nearest + z * area->stride[2];
		GArray  *found = g_array_new (FALSE, FALSE, 3 * sizeof (gfloat));

		job->found[z] = found;
		c[2] = area->first[2] + (gint) z;
		for (c[1] = area->first[1]; c[1] < area->first[1] + area->size[1]; c[1]++)
			for (c[0] = area->first[0]; c[0] < area->first[0] + area->size[0]; c[0]++, nearest++)
			{
				const AirCoarseCell *cell = cell_at (area->snap, c);
				gfloat               least = G_MAXFLOAT;
				gfloat               w[3];

				*nearest = NO_WALL;
				if (cell->volume > 0 && cell->wall == 0)
					continue;
				*nearest = found->len;
				for (k = 0; k < 3; k++)
					w[k] = (gfloat) (c[k] - area->first[k]) + 0.5f;
				for (k = 0; k < 3 && cell->volume > 0; k++)
				{
					gint     d[3] = { c[0], c[1], c[2] };
					gboolean ahead = cell->face[k] < AIR_UNIT * 0.3f && c[k] < area->snap->n[k] * AIR_L1 - 1;
					gboolean behind;
					gfloat   off;

					d[k]--;
					behind = d[k] >= 0 && cell_at (area->snap, d)->face[k] < AIR_UNIT * 0.3f;
					if (!ahead && !behind)
						continue;
					/* what the cell holds reaches from its open side to the wall */
					off = ahead && behind ? 0.5f : CLAMP ((gfloat) cell->volume / AIR_UNIT - 0.5f, 0.05f, 1.2f);
					if (off >= least)
						continue;
					least = off;
					w[0] = (gfloat) (c[0] - area->first[0]) + 0.5f;
					w[1] = (gfloat) (c[1] - area->first[1]) + 0.5f;
					w[2] = (gfloat) (c[2] - area->first[2]) + 0.5f;
					w[k] += ahead ? off : -off;
				}
				g_array_append_vals (found, w, 1);
			}
	}
}

/* The points of all slices one after the other. */
static void
gather_range (gsize    first,
              gsize    last,
              gpointer data)
{
	const DistanceJob *job = data;
	const gsize        plane = job->area->stride[2];
	gsize              z;
	gsize              i;

	for (z = first; z < last; z++)
	{
		guint32 *nearest = job->nearest + z * plane;

		if (job->found[z]->len > 0)
			memcpy (job->walls + (gsize) job->before[z] * 3u, job->found[z]->data, (gsize) job->found[z]->len * 3u * sizeof (gfloat));
		g_array_unref (job->found[z]);
		for (i = 0; i < plane; i++)
			if (nearest[i] != NO_WALL)
				nearest[i] += job->before[z];
	}
}

static void
measure_range (gsize    first,
               gsize    last,
               gpointer data)
{
	const DistanceJob *job = data;
	Area              *area = job->area;
	gsize              at;

	for (at = first; at < last; at++)
	{
		const gboolean none = job->nearest[at] == NO_WALL;
		const gfloat  *w = none ? NULL : &job->walls[(gsize) job->nearest[at] * 3u];
		gint          c[3];
		gfloat        sum = 0.0f;
		guint         k;

		area_position (area, at, c);
		for (k = 0; k < 3; k++)
		{
			gfloat d = none ? 1e4f : w[k] - ((gfloat) (c[k] - area->first[k]) + 0.5f);

			sum += d * d;
		}
		area->distance[at] = sqrtf (sum);
	}
}

static void
find_distances (Area *area)
{
	DistanceJob job;
	guint       threads = area->n < 60000u ? 1u : area->threads;
	guint32     total = 0;
	gint        z;

	/* a number and not the point itself: a level has a hundred million cells
	 * of air and few of wall */
	job.area = area;
	job.nearest = g_new (guint32, area->n);
	job.found = g_new (GArray *, area->size[2]);
	job.before = g_new (guint32, area->size[2]);
	_lrg_parallel_for ((gsize) area->size[2], 4, threads, seed_range, &job);
	for (z = 0; z < area->size[2]; z++)
	{
		job.before[z] = total;
		total += job.found[z]->len;
	}
	job.walls = g_new (gfloat, (gsize) MAX (total, 1u) * 3u);
	_lrg_parallel_for ((gsize) area->size[2], 4, threads, gather_range, &job);
	g_free (job.found);
	g_free (job.before);
	for (job.axis = 0; job.axis < 3; job.axis++)
		_lrg_parallel_for (area->n / (gsize) area->size[job.axis], 256, threads, distance_lines, &job);
	area->distance = g_new (gfloat, area->n);
	_lrg_parallel_for (area->n, 16384, threads, measure_range, &job);
	g_free (job.nearest);
	g_free (job.walls);
}

/* ==========================================================================
 * Flooding
 * ========================================================================== */

typedef struct
{
	guint32  parent;
	gfloat   peak;
	gfloat   volume;      /* m3 */
	gint     id;          /* the room it becomes */
	gboolean fixed;       /* outside, not flooded again */
} Basin;

static guint32
root_of (GArray  *basins,
         guint32  b)
{
	while (g_array_index (basins, Basin, b).parent != b)
	{
		Basin *me = &g_array_index (basins, Basin, b);

		me->parent = g_array_index (basins, Basin, me->parent).parent;
		b = me->parent;
	}
	return b;
}

static void
unite (GArray  *basins,
       guint32  a,
       guint32  b)
{
	Basin *into;
	Basin *from;

	a = root_of (basins, a);
	b = root_of (basins, b);
	if (a == b)
		return;
	if (g_array_index (basins, Basin, a).peak < g_array_index (basins, Basin, b).peak)
	{
		guint32 t = a;

		a = b;
		b = t;
	}
	into = &g_array_index (basins, Basin, a);
	from = &g_array_index (basins, Basin, b);
	from->parent = a;
	into->volume += from->volume;
}

/* Floods @cells (guint32) of @area; other cells are walls or in a basin that is
 * fixed. */
static void
flood (Area   *area,
       GArray *cells,
       GArray *basins)
{
	g_autofree guint  *count = NULL;
	g_autofree guint32 *order = g_new (guint32, MAX (cells->len, 1u));
	const gfloat       face = area->snap->cell * 2.0f * area->snap->cell * 2.0f;
	const gfloat       volume = face * area->snap->cell * 2.0f;
	guint              i;
	guint              k;

	/* the highest first: a counting sort in 32nds of a cell */
	count = g_new0 (guint, 16385);
#define LEVEL(at) (16383u - (guint) MIN (area->distance[at] * 32.0f, 16383.0f))
	for (i = 0; i < cells->len; i++)
		count[LEVEL (g_array_index (cells, guint32, i)) + 1u]++;
	for (i = 0; i < 16384; i++)
		count[i + 1u] += count[i];
	for (i = 0; i < cells->len; i++)
	{
		gsize at = g_array_index (cells, guint32, i);

		order[count[LEVEL (at)]++] = at;
	}
#undef LEVEL

	for (i = 0; i < cells->len && !is_stopped (area, i); i++)
	{
		gsize                at = order[i];
		gfloat               height = area->distance[at];
		guint32              best = 0;
		gfloat               steepest = -1.0f;
		guint32              met[6];
		guint                n_met = 0;
		gint                 c[3];
		const AirCoarseCell *cell;
		Basin               *b;

		area_position (area, at, c);
		cell = cell_at (area->snap, c);
		for (k = 0; k < 6; k++)
		{
			guint    axis = k / 2u;
			gint     d[3] = { c[0], c[1], c[2] };
			guint32  other;
			guint16  open;
			gsize    to;

			d[axis] += k & 1u ? 1 : -1;
			if (d[axis] < area->first[axis] || d[axis] >= area->first[axis] + area->size[axis])
				continue;
			open = k & 1u ? cell->face[axis] : cell_at (area->snap, d)->face[axis];
			if ((gfloat) open < WAY_OPEN * AIR_UNIT)
				continue;
			to = k & 1u ? at + area->stride[axis] : at - area->stride[axis];
			other = area->basin[to];
			if (other == 0 || g_array_index (basins, Basin, other).fixed)
				continue;
			other = root_of (basins, other);
			met[n_met++] = other;
			/* the steepest way up: the far side of a door does not creep along
			 * the walls of this one */
			if (area->distance[to] > steepest)
			{
				steepest = area->distance[to];
				best = other;
			}
		}
		if (best == 0)
		{
			Basin fresh;

			memset (&fresh, 0, sizeof fresh);
			fresh.parent = best = basins->len;
			fresh.peak = height;
			g_array_append_val (basins, fresh);
		}
		area->basin[at] = best;
		b = &g_array_index (basins, Basin, best);
		b->volume += volume * (gfloat) cell->volume / AIR_UNIT;
		for (k = 0; k < n_met; k++)
		{
			guint32 other = root_of (basins, met[k]);

			best = root_of (basins, best);
			if (other != best
			    && height >= PASS_RATIO * MIN (g_array_index (basins, Basin, other).peak,
			                                   g_array_index (basins, Basin, best).peak))
				unite (basins, best, other);
		}
	}
}

/* The area two basins share. */
typedef struct
{
	guint32 a;
	guint32 b;
	gfloat  area;
} Shared;

static guint
shared_hash (gconstpointer key)
{
	const Shared *s = key;

	return s->a * 2654435761u ^ s->b;
}

static gboolean
shared_equal (gconstpointer x,
              gconstpointer y)
{
	const Shared *s = x;
	const Shared *t = y;

	return s->a == t->a && s->b == t->b;
}

static gint
compare_shared (gconstpointer x,
                gconstpointer y)
{
	const Shared *s = *(const Shared *const *) x;
	const Shared *t = *(const Shared *const *) y;

	if (s->area != t->area)
		return s->area > t->area ? -1 : 1;
	if (s->a != t->a)
		return s->a < t->a ? -1 : 1;
	return s->b < t->b ? -1 : s->b > t->b ? 1 : 0;
}

/* Joins basins that are no rooms of their own. */
static void
tidy (Area   *area,
      GArray *cells,
      GArray *basins)
{
	const gfloat face = area->snap->cell * 2.0f * area->snap->cell * 2.0f;
	gboolean     again = TRUE;
	guint        round;

	for (round = 0; again && round < 64u; round++)
	{
		g_autoptr(GHashTable) table = g_hash_table_new_full (shared_hash, shared_equal, g_free, NULL);
		g_autoptr(GPtrArray)  sorted = NULL;
		GHashTableIter        iter;
		gpointer              key;
		guint                 i;
		guint                 k;

		again = FALSE;
		for (i = 0; i < cells->len; i++)
		{
			gsize                at = g_array_index (cells, guint32, i);
			const AirCoarseCell *cell;
			guint32              me = root_of (basins, area->basin[at]);
			gint                 c[3];

			if (is_stopped (area, i))
				return;
			area_position (area, at, c);
			cell = cell_at (area->snap, c);
			for (k = 0; k < 6; k++)
			{
				const guint axis = k / 2u;
				gint        d[3] = { c[0], c[1], c[2] };
				guint16     open;
				gboolean    fixed;
				Shared      probe;
				Shared     *s;

				d[axis] += k & 1u ? 1 : -1;
				if (d[axis] < area->first[axis] || d[axis] >= area->first[axis] + area->size[axis])
					continue;
				probe.b = area->basin[k & 1u ? at + area->stride[axis] : at - area->stride[axis]];
				/* most cells are far from any border: seen before the grid is asked */
				if (probe.b == 0 || probe.b == area->basin[at])
					continue;
				open = k & 1u ? cell->face[axis] : cell_at (area->snap, d)->face[axis];
				if (open == 0)
					continue;
				/* faces between flooded cells are met from both */
				fixed = g_array_index (basins, Basin, probe.b).fixed;
				if (!(k & 1u) && !fixed)
					continue;
				probe.b = root_of (basins, probe.b);
				if (probe.b == me)
					continue;
				probe.a = MIN (me, probe.b);
				probe.b = MAX (me, probe.b);
				s = g_hash_table_lookup (table, &probe);
				if (s == NULL)
				{
					s = g_new (Shared, 1);
					*s = probe;
					s->area = 0.0f;
					g_hash_table_add (table, s);
				}
				s->area += face * (gfloat) open / AIR_UNIT;
			}
		}
		/* the best joined first, whatever the order of the table */
		sorted = g_ptr_array_new ();
		g_hash_table_iter_init (&iter, table);
		while (g_hash_table_iter_next (&iter, &key, NULL))
			g_ptr_array_add (sorted, key);
		g_ptr_array_sort (sorted, compare_shared);
		for (i = 0; i < sorted->len; i++)
		{
			const Shared *s = g_ptr_array_index (sorted, i);
			guint32       a = root_of (basins, s->a);
			guint32       b = root_of (basins, s->b);
			gfloat        smaller;

			if (a == b || (g_array_index (basins, Basin, a).fixed && g_array_index (basins, Basin, b).fixed))
				continue;
			smaller = MIN (g_array_index (basins, Basin, a).volume, g_array_index (basins, Basin, b).volume);
			if (smaller < SMALL_ROOM)
			{
				unite (basins, a, b);
				again = TRUE;
			}
		}
	}
}

/* ==========================================================================
 * The narrowest place
 * ========================================================================== */

/* A border and the cells near it, as a flow from one room to the other. */
typedef struct
{
	GArray     *cells;       /* gsize in the area */
	GHashTable *numbers;     /* of them, + 1 */
	guint32    *next;        /* 6 a cell, G_MAXUINT32 for none */
	gint       *room;        /* 6 a cell: what can still flow */
	gint       *level;
	guint8     *edge;
	guint8     *end;         /* 1: source, 2: sink */
} Flow;

/* Marks how far each cell is from the source; FALSE when no way is left. */
static gboolean
flow_levels (Flow   *flow,
             GArray *queue)
{
	gboolean found = FALSE;
	guint    head;
	guint    i;

	g_array_set_size (queue, 0);
	for (i = 0; i < flow->cells->len; i++)
	{
		flow->level[i] = flow->end[i] == 1 ? 0 : -1;
		flow->edge[i] = 0;
		if (flow->end[i] == 1)
			g_array_append_val (queue, i);
	}
	for (head = 0; head < queue->len; head++)
	{
		guint at = g_array_index (queue, guint, head);

		for (i = 0; i < 6; i++)
		{
			guint32 to = flow->next[at * 6u + i];

			if (to == G_MAXUINT32 || flow->room[at * 6u + i] <= 0 || flow->level[to] >= 0)
				continue;
			flow->level[to] = flow->level[at] + 1;
			found = found || flow->end[to] == 2;
			g_array_append_val (queue, to);
		}
	}
	return found;
}

/* Sends as much as one way takes from @source; FALSE when there is none. */
static gboolean
flow_send (Flow   *flow,
           guint   source,
           GArray *way)            /* guint: numbers of edges */
{
	guint at = source;
	gint  least = G_MAXINT;
	guint i;

	g_array_set_size (way, 0);
	while (flow->end[at] != 2)
	{
		guint edge;

		for (; flow->edge[at] < 6; flow->edge[at]++)
		{
			guint32 to = flow->next[at * 6u + flow->edge[at]];

			if (to != G_MAXUINT32 && flow->room[at * 6u + flow->edge[at]] > 0 && flow->level[to] == flow->level[at] + 1)
				break;
		}
		if (flow->edge[at] == 6)
		{
			/* a dead end: back one cell */
			if (way->len == 0)
				return FALSE;
			edge = g_array_index (way, guint, way->len - 1u);
			g_array_set_size (way, way->len - 1u);
			at = edge / 6u;
			flow->edge[at]++;
			continue;
		}
		edge = at * 6u + flow->edge[at];
		g_array_append_val (way, edge);
		at = flow->next[edge];
	}
	for (i = 0; i < way->len; i++)
		least = MIN (least, flow->room[g_array_index (way, guint, i)]);
	for (i = 0; i < way->len; i++)
	{
		guint edge = g_array_index (way, guint, i);

		flow->room[edge] -= least;
		/* edges come in pairs: the way back is the other one of its axis */
		flow->room[flow->next[edge] * 6u + (edge % 6u ^ 1u)] += least;
	}
	return TRUE;
}

/* How the space widens from the cut into the cells with @side of @flow: the
 * area of the cut as a share of the largest layer near it. */
static gfloat
share_of_layers (Area         *area,
                 const Flow   *flow,
                 const guint8 *source,
                 guint8        side,
                 gfloat        cut)
{
	const guint       reach = (guint) CLAMP (0.5f * sqrtf (cut) + 0.5f, 3.0f, (gfloat) CUT_REACH - 1.0f);
	g_autoptr(GArray) queue = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autofree guint8 *seen = g_new0 (guint8, flow->cells->len);
	gfloat            largest = 0.0f;
	guint             depth;
	guint             first = 0;
	guint             i;
	guint             k;

	for (i = 0; i < flow->cells->len; i++)
		for (k = 0; k < 6 && source[i] == side && !seen[i]; k++)
		{
			guint32 to = flow->next[i * 6u + k];

			if (to != G_MAXUINT32 && source[to] != side && flow->room[i * 6u + k] + flow->room[to * 6u + (k ^ 1u)] > 0)
			{
				seen[i] = 1;
				g_array_append_val (queue, i);
			}
		}
	for (depth = 0; depth <= reach && first < queue->len; depth++)
	{
		guint  last = queue->len;
		gfloat layer = 0.0f;

		for (; first < last; first++)
		{
			guint at = g_array_index (queue, guint, first);
			gint  c[3];

			area_position (area, g_array_index (flow->cells, gsize, at), c);
			layer += (gfloat) cell_at (area->snap, c)->volume / AIR_UNIT;
			for (k = 0; k < 6; k++)
			{
				guint32 to = flow->next[at * 6u + k];

				if (to == G_MAXUINT32 || seen[to] || source[to] != side
				    || flow->room[at * 6u + k] + flow->room[to * 6u + (k ^ 1u)] <= 0)
					continue;
				seen[to] = 1;
				g_array_append_val (queue, to);
			}
		}
		largest = MAX (largest, layer);
	}
	return largest > 0.0f ? cut / largest : 1.0f;
}

/* Moves the border between basins @a and @b (roots) to the smallest cut.
 * With @join it returns whether the two are one room, and then moves
 * nothing. */
static gboolean
cut_border (Area    *area,
            gboolean join,
            GArray  *basins,
            GArray  *cells,
            guint32  a,
            guint32  b,
            GArray  *border)       /* gsize: cells on it, taken */
{
	g_autoptr(GArray)     queue = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GArray)     way = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autofree guint     *depth = NULL;
	Flow                  flow;
	guint                 deepest[2] = { 0, 0 };
	gboolean              one = FALSE;
	guint                 level_end;
	guint                 reach;
	guint                 i;
	guint                 k;

	memset (&flow, 0, sizeof flow);
	flow.cells = border;
	flow.numbers = g_hash_table_new (NULL, NULL);
	for (i = 0; i < border->len; i++)
		g_hash_table_insert (flow.numbers, GSIZE_TO_POINTER (g_array_index (border, gsize, i)), GUINT_TO_POINTER (i + 1u));

	/* 1. the cells near it, layer by layer */
	{
		g_autoptr(GArray) depths = g_array_new (FALSE, TRUE, sizeof (guint));

		g_array_set_size (depths, border->len);
		i = 0;
		for (reach = 1; reach <= CUT_REACH && border->len < CUT_MOST; reach++)
		{
			level_end = border->len;
			for (; i < level_end; i++)
			{
				gsize   at = g_array_index (border, gsize, i);
				guint32 mine = root_of (basins, area->basin[at]);
				gint    c[3];

				area_position (area, at, c);
				for (k = 0; k < 6; k++)
				{
					const guint axis = k / 2u;
					gint        d[3] = { c[0], c[1], c[2] };
					gsize       to;

					d[axis] += k & 1u ? 1 : -1;
					if (d[axis] < area->first[axis] || d[axis] >= area->first[axis] + area->size[axis])
						continue;
					to = k & 1u ? at + area->stride[axis] : at - area->stride[axis];
					if ((k & 1u ? cell_at (area->snap, c) : cell_at (area->snap, d))->face[axis] == 0
					    || area->basin[to] == 0 || root_of (basins, area->basin[to]) != mine
					    || g_hash_table_contains (flow.numbers, GSIZE_TO_POINTER (to)))
						continue;
					g_array_append_val (border, to);
					g_array_append_val (depths, reach);
					g_hash_table_insert (flow.numbers, GSIZE_TO_POINTER (to), GUINT_TO_POINTER (border->len));
				}
			}
		}
		depth = (guint *) g_array_free (g_steal_pointer (&depths), FALSE);
	}
	if (border->len >= CUT_MOST)
	{
		g_hash_table_unref (flow.numbers);
		return join;
	}

	/* 2. the flow: from the farthest cells of one to those of the other */
	flow.next = g_new (guint32, (gsize) border->len * 6u);
	flow.room = g_new0 (gint, (gsize) border->len * 6u);
	flow.level = g_new (gint, border->len);
	flow.edge = g_new (guint8, border->len);
	flow.end = g_new0 (guint8, border->len);
	for (i = 0; i < border->len; i++)
	{
		guint side = root_of (basins, area->basin[g_array_index (border, gsize, i)]) == a ? 0u : 1u;

		deepest[side] = MAX (deepest[side], depth[i]);
	}
	for (i = 0; i < border->len; i++)
	{
		gsize at = g_array_index (border, gsize, i);
		guint side = root_of (basins, area->basin[at]) == a ? 0u : 1u;
		gint  c[3];

		if (depth[i] == deepest[side])
			flow.end[i] = (guint8) (side + 1u);
		area_position (area, at, c);
		for (k = 0; k < 6; k++)
		{
			const guint axis = k / 2u;
			gint        d[3] = { c[0], c[1], c[2] };
			guint       to;

			flow.next[i * 6u + k] = G_MAXUINT32;
			d[axis] += k & 1u ? 1 : -1;
			if (d[axis] < area->first[axis] || d[axis] >= area->first[axis] + area->size[axis])
				continue;
			to = GPOINTER_TO_UINT (g_hash_table_lookup (flow.numbers,
			                                            GSIZE_TO_POINTER (k & 1u ? at + area->stride[axis]
			                                                              : at - area->stride[axis])));
			if (to == 0)
				continue;
			flow.next[i * 6u + k] = to - 1u;
			flow.room[i * 6u + k] = (k & 1u ? cell_at (area->snap, c) : cell_at (area->snap, d))->face[axis];
		}
	}
	if (deepest[0] > 0 && deepest[1] > 0)
	{
		g_autofree guint8 *source = NULL;
		gfloat             cut = 0.0f;

		while (flow_levels (&flow, queue))
			for (i = 0; i < border->len; i++)
				while (flow.end[i] == 1 && flow_send (&flow, i, way))
					;
		/* 3. what the source still reaches is one room, the rest the other;
		 * the faces between them are full, so their size is what flowed */
		source = g_new (guint8, border->len);
		for (i = 0; i < border->len; i++)
			source[i] = flow.level[i] >= 0 ? 1 : 0;
		for (i = 0; i < border->len; i++)
			for (k = 0; k < 6; k++)
			{
				guint32 to = flow.next[i * 6u + k];

				if (source[i] && to != G_MAXUINT32 && !source[to])
					cut += 0.5f * (gfloat) (flow.room[i * 6u + k] + flow.room[to * 6u + (k ^ 1u)]) / AIR_UNIT;
			}
		one = join && MAX (share_of_layers (area, &flow, source, 1, cut), share_of_layers (area, &flow, source, 0, cut)) > NARROW;
		for (i = 0; !one && i < border->len; i++)
		{
			gsize   at = g_array_index (border, gsize, i);
			guint32 to = flow.level[i] >= 0 ? a : b;
			gfloat  volume;

			if (root_of (basins, area->basin[at]) == to)
				continue;
			{
				gint         c[3];
				const gfloat edge = area->snap->cell * 2.0f;

				area_position (area, at, c);
				volume = edge * edge * edge * (gfloat) cell_at (area->snap, c)->volume / AIR_UNIT;
			}
			g_array_index (basins, Basin, root_of (basins, area->basin[at])).volume -= volume;
			g_array_index (basins, Basin, to).volume += volume;
			if (g_array_index (basins, Basin, area->basin[at]).fixed)
				add_cell (cells, at);
			area->basin[at] = to;
		}
	}
	g_hash_table_unref (flow.numbers);
	g_free (flow.next);
	g_free (flow.room);
	g_free (flow.level);
	g_free (flow.edge);
	g_free (flow.end);
	return one;
}

typedef struct
{
	guint64  pair;
	gsize    cell;
} BorderCell;

static gint
compare_border (gconstpointer x,
                gconstpointer y)
{
	const BorderCell *a = x;
	const BorderCell *b = y;

	if (a->pair != b->pair)
		return a->pair < b->pair ? -1 : 1;
	return a->cell < b->cell ? -1 : a->cell > b->cell ? 1 : 0;
}

/* Moves every border of flooded cells and, with @join, joins the basins that
 * are one room.  Returns whether some were. */
static gboolean
narrow (Area   *area,
        gboolean join,
        GArray *cells,
        GArray *basins)
{
	gboolean          joined = FALSE;
	g_autoptr(GArray) all = g_array_new (FALSE, FALSE, sizeof (BorderCell));
	guint             n = cells->len;
	guint             first;
	guint             last;
	guint             i;
	guint             k;

	for (i = 0; i < n; i++)
	{
		gsize   at = g_array_index (cells, guint32, i);
		guint32 me = root_of (basins, area->basin[at]);
		gint    c[3];

		if (is_stopped (area, i))
			return FALSE;
		area_position (area, at, c);
		for (k = 0; k < 6; k++)
		{
			const guint axis = k / 2u;
			gint        d[3] = { c[0], c[1], c[2] };
			gsize       to;
			guint32     other;
			BorderCell  b;

			d[axis] += k & 1u ? 1 : -1;
			if (d[axis] < area->first[axis] || d[axis] >= area->first[axis] + area->size[axis])
				continue;
			to = k & 1u ? at + area->stride[axis] : at - area->stride[axis];
			if (area->basin[to] == 0 || area->basin[to] == area->basin[at]
			    || (k & 1u ? cell_at (area->snap, c) : cell_at (area->snap, d))->face[axis] == 0)
				continue;
			other = root_of (basins, area->basin[to]);
			if (other == me)
				continue;
			b.pair = (guint64) MIN (me, other) << 32 | MAX (me, other);
			b.cell = at;
			g_array_append_val (all, b);
			b.cell = to;
			g_array_append_val (all, b);
		}
	}
	g_array_sort (all, compare_border);
	for (first = 0; first < all->len && g_atomic_int_get (area->stop) == 0; first = last)
	{
		const BorderCell  *head = &g_array_index (all, BorderCell, first);
		g_autoptr(GArray)  border = g_array_new (FALSE, FALSE, sizeof (gsize));
		guint32            a = (guint32) (head->pair >> 32);
		guint32            b = (guint32) head->pair;

		for (last = first; last < all->len && g_array_index (all, BorderCell, last).pair == head->pair; last++)
		{
			const BorderCell *one = &g_array_index (all, BorderCell, last);
			guint32           now = root_of (basins, area->basin[one->cell]);

			/* a cell may have moved with another border by now */
			if ((now == a || now == b) && (border->len == 0 || g_array_index (border, gsize, border->len - 1u) != one->cell))
				g_array_append_val (border, one->cell);
		}
		if (border->len == 0 || root_of (basins, a) != a || root_of (basins, b) != b
		    || (g_array_index (basins, Basin, a).fixed && g_array_index (basins, Basin, b).fixed))
			continue;
		/* a border as large as that is open country */
		if (border->len >= CUT_MOST / 8u ? join : cut_border (area, join, basins, cells, a, b, border))
		{
			unite (basins, a, b);
			joined = TRUE;
		}
	}
	return joined;
}

/* ==========================================================================
 * Numbers and tables
 * ========================================================================== */

/* A number no room has. */
static guint16
fresh_id (GHashTable *used,
          guint      *next)
{
	guint tries;

	for (tries = 0; tries < 65535u; tries++)
	{
		guint id = *next;

		*next = *next >= 65535u ? 1u : *next + 1u;
		if (!g_hash_table_contains (used, GUINT_TO_POINTER (id)))
		{
			g_hash_table_add (used, GUINT_TO_POINTER (id));
			return (guint16) id;
		}
	}
	return 65535u;
}

typedef struct
{
	guint32 basin;
	guint16 id;
	guint   cells;
} Claim;

static gint
compare_claims (gconstpointer x,
                gconstpointer y)
{
	const Claim *a = x;
	const Claim *b = y;

	if (a->cells != b->cells)
		return a->cells > b->cells ? -1 : 1;
	if (a->basin != b->basin)
		return a->basin < b->basin ? -1 : 1;
	return (gint) a->id - (gint) b->id;
}

/* Every basin takes the number of the room it has most cells of. */
static void
name_basins (Area                 *area,
             GArray               *cells,
             GArray               *basins,
             const LrgAirSnapshot *before,
             GHashTable           *used,
             guint                *next)
{
	g_autoptr(GHashTable) counts = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	g_autoptr(GArray)     claims = g_array_new (FALSE, FALSE, sizeof (Claim));
	g_autoptr(GHashTable) taken = g_hash_table_new (NULL, NULL);
	GHashTableIter        iter;
	gpointer              key;
	gpointer              value;
	guint                 i;

	for (i = 0; before != NULL && i < cells->len; i++)
	{
		gsize   at = g_array_index (cells, guint32, i);
		gint    c[3];
		gint64  pair;
		guint16 old;

		area_position (area, at, c);
		old = label_at (before, c);
		if (old == AIR_NO_ROOM)
			continue;
		pair = (gint64) root_of (basins, area->basin[at]) << 16 | old;
		value = g_hash_table_lookup (counts, &pair);
		g_hash_table_insert (counts, g_memdup2 (&pair, sizeof pair), GUINT_TO_POINTER (GPOINTER_TO_UINT (value) + 1u));
	}
	g_hash_table_iter_init (&iter, counts);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		Claim claim;

		claim.basin = (guint32) (*(gint64 *) key >> 16);
		claim.id = (guint16) (*(gint64 *) key & 0xffff);
		claim.cells = GPOINTER_TO_UINT (value);
		g_array_append_val (claims, claim);
	}
	/* a number that stays where it is cannot go to a piece of what it lost */
	for (i = 1; i < basins->len; i++)
		if (g_array_index (basins, Basin, i).fixed)
			g_hash_table_add (taken, GUINT_TO_POINTER ((guint) g_array_index (basins, Basin, i).id));
	g_array_sort (claims, compare_claims);
	for (i = 0; i < claims->len; i++)
	{
		const Claim *claim = &g_array_index (claims, Claim, i);
		Basin       *b = &g_array_index (basins, Basin, claim->basin);

		if (b->id != 0 || b->fixed || g_hash_table_contains (taken, GUINT_TO_POINTER ((guint) claim->id)))
			continue;
		b->id = claim->id;
		g_hash_table_add (taken, GUINT_TO_POINTER ((guint) claim->id));
	}
	for (i = 1; i < basins->len; i++)
	{
		Basin *b = &g_array_index (basins, Basin, i);

		if (b->parent != i || b->id != 0 || b->fixed)
			continue;
		b->id = b->volume < NO_ROOM_BELOW ? AIR_NO_ROOM : (gint) fresh_id (used, next);
	}
}

/* Counts what a brick adds to its rooms. */
static void
count_brick (const LrgAirSnapshot *snap,
             AirRooms             *rooms,
             gint                  bx,
             gint                  by,
             gint                  bz)
{
	const AirCoarseCell *cells = air_coarse (snap, air_brick_index (snap->n, bx, by, bz))->cells;
	const gint           b[3] = { bx * AIR_L1, by * AIR_L1, bz * AIR_L1 };
	AirRoomShare        *share = NULL;
	guint                i;
	guint                k;
	guint                j;

	_lrg_air_rooms_drop_counts (rooms);
	rooms->shares = g_array_new (FALSE, TRUE, sizeof (AirRoomShare));
	rooms->faces = g_array_new (FALSE, TRUE, sizeof (AirRoomFace));
	for (i = 0; i < AIR_N1; i++)
	{
		const AirCoarseCell *cell = &cells[i];
		guint16              id = rooms->labels[i];
		gint                 c[3];
		gfloat               volume = (gfloat) cell->volume / AIR_UNIT;

		if (id == AIR_NO_ROOM)
			continue;
		c[0] = b[0] + (gint) (i % AIR_L1);
		c[1] = b[1] + (gint) (i / AIR_L1 % AIR_L1);
		c[2] = b[2] + (gint) (i / (AIR_L1 * AIR_L1));
		if (share == NULL || share->room != id)
		{
			for (j = 0; j < rooms->shares->len; j++)
				if (g_array_index (rooms->shares, AirRoomShare, j).room == id)
					break;
			if (j == rooms->shares->len)
			{
				AirRoomShare fresh;

				memset (&fresh, 0, sizeof fresh);
				fresh.room = id;
				fresh.walls = g_array_new (FALSE, TRUE, sizeof (AirWallShare));
				memcpy (fresh.min, c, sizeof c);
				memcpy (fresh.max, c, sizeof c);
				g_array_append_val (rooms->shares, fresh);
			}
			share = &g_array_index (rooms->shares, AirRoomShare, j);
		}
		share->cells += volume;
		for (k = 0; k < 3; k++)
		{
			share->moment[k] += volume * ((gfloat) c[k] + 0.5f);
			share->min[k] = MIN (share->min[k], c[k]);
			share->max[k] = MAX (share->max[k], c[k]);
		}
		for (k = 0; k < 2 && cell->wall > 0; k++)
		{
			gfloat part = (gfloat) (k == 0 ? cell->share : 255 - cell->share) / 255.0f;
			gfloat area = part * (gfloat) cell->wall / AIR_UNIT;

			if (cell->mat[k] == 0 || area <= 0.0f)
				continue;
			for (j = 0; j < share->walls->len; j++)
				if (g_array_index (share->walls, AirWallShare, j).material == cell->mat[k])
					break;
			if (j == share->walls->len)
			{
				AirWallShare fresh;

				fresh.material = cell->mat[k];
				fresh.area = 0.0f;
				g_array_append_val (share->walls, fresh);
			}
			g_array_index (share->walls, AirWallShare, j).area += area;
		}
		for (k = 0; k < 3; k++)
		{
			gint        d[3] = { c[0], c[1], c[2] };
			AirRoomFace face;
			guint16     other;

			if (cell->face[k] == 0 || ++d[k] >= snap->n[k] * AIR_L1)
				continue;
			other = d[k] % AIR_L1 != 0 ? rooms->labels[i + (k == 0 ? 1u : k == 1 ? (guint) AIR_L1 : (guint) (AIR_L1 * AIR_L1))]
			                           : label_at (snap, d);
			if (other == id || other == AIR_NO_ROOM)
				continue;
			face.room_a = MIN (id, other);
			face.room_b = MAX (id, other);
			face.sign = id < other ? 1 : -1;
			face.axis = (guint8) k;
			face.area = (gfloat) cell->face[k] / AIR_UNIT;
			for (j = 0; j < 3; j++)
				face.cell[j] = (gint16) c[j];
			g_array_append_val (rooms->faces, face);
		}
	}
}

static gint
compare_faces (gconstpointer x,
               gconstpointer y)
{
	const AirRoomFace *a = *(const AirRoomFace *const *) x;
	const AirRoomFace *b = *(const AirRoomFace *const *) y;

	if (a->room_a != b->room_a)
		return (gint) a->room_a - (gint) b->room_a;
	return (gint) a->room_b - (gint) b->room_b;
}

static gint64
place_key (gint x,
           gint y,
           gint z)
{
	return ((gint64) x & 0xfffff) | ((gint64) y & 0xfffff) << 20 | ((gint64) z & 0xfffff) << 40;
}

/* The faces between two rooms, in groups that lie together. */
static void
make_openings (LrgAirSnapshot     *snap,
               AirRoomFace *const *faces,
               guint               n)
{
	g_autoptr(GHashTable) places = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free,
	                                                      (GDestroyNotify) g_array_unref);
	g_autofree gboolean  *done = g_new0 (gboolean, n);
	g_autoptr(GArray)     queue = g_array_new (FALSE, FALSE, sizeof (guint));
	const gfloat          edge = snap->cell * 2.0f;
	guint                 i;
	guint                 k;

	for (i = 0; i < n; i++)
	{
		gint64  key = place_key (faces[i]->cell[0] / 2, faces[i]->cell[1] / 2, faces[i]->cell[2] / 2);
		GArray *list = g_hash_table_lookup (places, &key);

		if (list == NULL)
		{
			list = g_array_new (FALSE, FALSE, sizeof (guint));
			g_hash_table_insert (places, g_memdup2 (&key, sizeof key), list);
		}
		g_array_append_val (list, i);
	}
	for (i = 0; i < n; i++)
	{
		LrgAirOpening o;
		gfloat        total = 0.0f;
		gfloat        length;
		guint         head;

		if (done[i])
			continue;
		memset (&o, 0, sizeof o);
		o.room_a = faces[i]->room_a;
		o.room_b = faces[i]->room_b;
		for (k = 0; k < 3; k++)
		{
			o.min[k] = G_MAXFLOAT;
			o.max[k] = -G_MAXFLOAT;
		}
		g_array_set_size (queue, 0);
		g_array_append_val (queue, i);
		done[i] = TRUE;
		for (head = 0; head < queue->len; head++)
		{
			const AirRoomFace *f = faces[g_array_index (queue, guint, head)];
			gint               d[3];

			total += f->area;
			o.normal[f->axis] += f->area * (gfloat) f->sign;
			for (k = 0; k < 3; k++)
			{
				gfloat lo = snap->origin[k] + edge * ((gfloat) f->cell[k] + (k == f->axis ? 1.0f : 0.0f));
				gfloat hi = k == f->axis ? lo : lo + edge;

				o.center[k] += f->area * 0.5f * (lo + hi);
				o.min[k] = MIN (o.min[k], lo);
				o.max[k] = MAX (o.max[k], hi);
			}
			for (d[2] = -1; d[2] <= 1; d[2]++)
				for (d[1] = -1; d[1] <= 1; d[1]++)
					for (d[0] = -1; d[0] <= 1; d[0]++)
					{
						gint64  key = place_key (f->cell[0] / 2 + d[0], f->cell[1] / 2 + d[1], f->cell[2] / 2 + d[2]);
						GArray *list = g_hash_table_lookup (places, &key);
						guint   j;

						for (j = 0; list != NULL && j < list->len; j++)
						{
							guint at = g_array_index (list, guint, j);

							if (done[at])
								continue;
							done[at] = TRUE;
							g_array_append_val (queue, at);
						}
					}
		}
		/* the steps of a slanted border cancel: what is left is the area of a
		 * flat sheet with the same rim */
		length = sqrtf (o.normal[0] * o.normal[0] + o.normal[1] * o.normal[1] + o.normal[2] * o.normal[2]);
		o.area = length * edge * edge;
		for (k = 0; k < 3; k++)
		{
			o.center[k] /= total;
			o.normal[k] = length > 0.0f ? o.normal[k] / length : 0.0f;
		}
		g_array_append_val (snap->openings, o);
	}
}

/* Adds what a brick has of a room to what its page has. */
static void
add_share (GArray             *shares,
           const AirRoomShare *share)
{
	AirRoomShare *sum = NULL;
	guint         i;
	guint         k;
	guint         w;

	for (i = 0; i < shares->len && sum == NULL; i++)
		if (g_array_index (shares, AirRoomShare, i).room == share->room)
			sum = &g_array_index (shares, AirRoomShare, i);
	if (sum == NULL)
	{
		AirRoomShare fresh = *share;

		fresh.walls = g_array_new (FALSE, TRUE, sizeof (AirWallShare));
		if (share->walls != NULL)
			g_array_append_vals (fresh.walls, share->walls->data, share->walls->len);
		g_array_append_val (shares, fresh);
		return;
	}
	sum->cells += share->cells;
	for (k = 0; k < 3; k++)
	{
		sum->moment[k] += share->moment[k];
		sum->min[k] = MIN (sum->min[k], share->min[k]);
		sum->max[k] = MAX (sum->max[k], share->max[k]);
	}
	for (w = 0; share->walls != NULL && w < share->walls->len; w++)
	{
		const AirWallShare *wall = &g_array_index (share->walls, AirWallShare, w);

		for (i = 0; i < sum->walls->len; i++)
			if (g_array_index (sum->walls, AirWallShare, i).material == wall->material)
				break;
		if (i == sum->walls->len)
			g_array_append_val (sum->walls, *wall);
		else
			g_array_index (sum->walls, AirWallShare, i).area += wall->area;
	}
}

/* Keeps only the number of a brick that is all air of one room and has none of
 * another beside it.  After all are counted: those read their neighbours. */
static void
make_whole (LrgAirSnapshot *snap,
            gsize           brick)
{
	AirRooms *rooms = air_rooms (snap, brick);
	guint     i;

	if (air_coarse (snap, brick) != _lrg_air_coarse_open () || rooms->labels == NULL || rooms->labels[0] == AIR_NO_ROOM
	    || rooms->faces->len > 0)
		return;
	for (i = 1; i < AIR_N1; i++)
		if (rooms->labels[i] != rooms->labels[0])
			return;
	rooms->whole = rooms->labels[0];
	g_clear_pointer (&rooms->labels, g_free);
	_lrg_air_rooms_drop_counts (rooms);
}

/* What a whole brick adds to its room. */
static void
add_whole (GArray     *shares,
           guint16     room,
           const gint *n,
           gsize       brick)
{
	const gint   b[3] = { (gint) (brick % (gsize) n[0]), (gint) (brick / (gsize) n[0] % (gsize) n[1]),
		                  (gint) (brick / (gsize) n[0] / (gsize) n[1]) };
	AirRoomShare share;
	guint        k;

	memset (&share, 0, sizeof share);
	share.room = room;
	share.cells = AIR_N1;
	for (k = 0; k < 3; k++)
	{
		share.min[k] = b[k] * AIR_L1;
		share.max[k] = share.min[k] + AIR_L1 - 1;
		share.moment[k] = AIR_N1 * ((gfloat) share.min[k] + 0.5f * AIR_L1);
	}
	add_share (shares, &share);
}

/* What the bricks of a page add up to. */
static void
sum_page (LrgAirSnapshot *snap,
          gsize           number)
{
	AirPage *page = snap->pages[number];

	guint i;
	guint j;

	_lrg_air_page_forget (page);
	page->shares = g_array_new (FALSE, TRUE, sizeof (AirRoomShare));
	page->faces = g_array_new (FALSE, TRUE, sizeof (AirRoomFace));
	for (i = 0; i < AIR_PAGE; i++)
	{
		const AirRooms *rooms = page->rooms[i];

		if (rooms == NULL)
			continue;
		if (rooms->labels == NULL)
		{
			add_whole (page->shares, rooms->whole, snap->n, number * AIR_PAGE + i);
			continue;
		}
		for (j = 0; j < rooms->shares->len; j++)
			add_share (page->shares, &g_array_index (rooms->shares, AirRoomShare, j));
		g_array_append_vals (page->faces, rooms->faces->data, rooms->faces->len);
	}
	_lrg_air_walls_sum (page);
}

static void
make_tables (LrgAirSnapshot *snap)
{
	g_autoptr(GHashTable) index = g_hash_table_new (NULL, NULL);
	g_autoptr(GPtrArray)  faces = g_ptr_array_new ();
	g_autoptr(GArray)     volumes = g_array_new (FALSE, TRUE, sizeof (gdouble));      /* 4 a room */
	const gfloat          edge = snap->cell * 2.0f;
	gsize                 n = air_n_pages (snap->n);
	gsize                 i;
	guint                 j;
	guint                 k;
	guint                 first;
	guint                 last;

	snap->room_table = g_array_new (FALSE, TRUE, sizeof (LrgAirRoom));
	snap->openings = g_array_new (FALSE, TRUE, sizeof (LrgAirOpening));
	for (i = 0; i < n; i++)
	{
		AirPage *page = snap->pages[i];

		/* the pages of others are summed already */
		if (page->serial == snap->serial)
			sum_page (snap, i);
		for (j = 0; page->shares != NULL && j < page->shares->len; j++)
		{
			const AirRoomShare *share = &g_array_index (page->shares, AirRoomShare, j);
			guint               at = GPOINTER_TO_UINT (g_hash_table_lookup (index, GUINT_TO_POINTER ((guint) share->room)));
			LrgAirRoom         *room;
			gdouble            *sum;
			guint               w;
			guint               band;

			if (at == 0)
			{
				LrgAirRoom fresh;

				memset (&fresh, 0, sizeof fresh);
				fresh.id = share->room;
				for (k = 0; k < 3; k++)
				{
					fresh.min[k] = G_MAXFLOAT;
					fresh.max[k] = -G_MAXFLOAT;
				}
				g_array_append_val (snap->room_table, fresh);
				at = snap->room_table->len;
				g_array_set_size (volumes, at * 4u);
				g_hash_table_insert (index, GUINT_TO_POINTER ((guint) share->room), GUINT_TO_POINTER (at));
			}
			room = &g_array_index (snap->room_table, LrgAirRoom, at - 1u);
			sum = &g_array_index (volumes, gdouble, (at - 1u) * 4u);
			sum[3] += share->cells;
			for (k = 0; k < 3; k++)
			{
				sum[k] += share->moment[k];
				room->min[k] = MIN (room->min[k], snap->origin[k] + edge * (gfloat) share->min[k]);
				room->max[k] = MAX (room->max[k], snap->origin[k] + edge * (gfloat) (share->max[k] + 1));
				if ((share->min[k] == 0 && (snap->sides & (LRG_AIR_SIDE_X_MIN << (2u * k))))
				    || (share->max[k] == snap->n[k] * AIR_L1 - 1 && (snap->sides & (LRG_AIR_SIDE_X_MAX << (2u * k)))))
					room->outside = TRUE;
			}
			for (w = 0; w < share->walls->len; w++)
			{
				const AirWallShare *wall = &g_array_index (share->walls, AirWallShare, w);
				LrgAirMaterial     *material = wall->material <= snap->materials->len
				                               ? g_ptr_array_index (snap->materials, wall->material - 1u) : NULL;
				gfloat              area = wall->area * edge * edge;

				room->surface += area;
				for (band = 0; material != NULL && band < LRG_AIR_N_BANDS; band++)
					room->absorption[band] += area * lrg_air_material_get_absorption (material, band);
			}
		}
		for (j = 0; page->faces != NULL && j < page->faces->len; j++)
			g_ptr_array_add (faces, &g_array_index (page->faces, AirRoomFace, j));
	}
	for (j = 0; j < snap->room_table->len; j++)
	{
		LrgAirRoom    *room = &g_array_index (snap->room_table, LrgAirRoom, j);
		const gdouble *sum = &g_array_index (volumes, gdouble, j * 4u);

		room->volume = (gfloat) (sum[3] * edge * edge * edge);
		for (k = 0; k < 3; k++)
			room->center[k] = snap->origin[k] + (gfloat) (sum[k] * edge / MAX (sum[3], 1e-9));
	}
	g_ptr_array_sort (faces, compare_faces);
	for (first = 0; first < faces->len; first = last)
	{
		for (last = first + 1u; last < faces->len; last++)
			if (compare_faces (&faces->pdata[first], &faces->pdata[last]) != 0)
				break;
		make_openings (snap, (AirRoomFace *const *) &faces->pdata[first], last - first);
	}
	_lrg_air_walls_table (snap);
}

/* ==========================================================================
 * The update
 * ========================================================================== */

/* The brick's rooms, ready to be written. */
static AirRooms *
edit_rooms (LrgAirSnapshot *snap,
            gsize           brick,
            GHashTable     *edited)
{
	AirRooms *fresh;
	AirRooms *old;
	AirPage  *page;

	if (g_hash_table_contains (edited, GSIZE_TO_POINTER (brick)))
		return air_rooms (snap, brick);
	fresh = g_atomic_rc_box_new0 (AirRooms);
	fresh->labels = g_new0 (guint16, AIR_N1);
	page = _lrg_air_page_edit (snap, brick);
	old = page->rooms[brick % AIR_PAGE];
	if (old != NULL)
	{
		guint i;

		for (i = 0; i < AIR_N1; i++)
			fresh->labels[i] = air_label (old, (gint) i);
		g_atomic_rc_box_release_full (old, _lrg_air_rooms_clear);
	}
	page->rooms[brick % AIR_PAGE] = fresh;
	g_hash_table_add (edited, GSIZE_TO_POINTER (brick));
	return fresh;
}

static void
set_label (LrgAirSnapshot *snap,
           const gint     *c,
           guint16         id,
           GHashTable     *edited)
{
	gsize brick = air_brick_index (snap->n, c[0] / AIR_L1, c[1] / AIR_L1, c[2] / AIR_L1);

	edit_rooms (snap, brick, edited)->labels[c[0] % AIR_L1 + AIR_L1 * (c[1] % AIR_L1 + AIR_L1 * (c[2] % AIR_L1))] = id;
}

typedef struct
{
	LrgAirSnapshot *snap;
	const gsize    *bricks;
} CountJob;

static void
count_range (gsize    first,
             gsize    last,
             gpointer data)
{
	CountJob *job = data;
	gsize     i;

	for (i = first; i < last; i++)
	{
		gsize       brick = job->bricks[i];
		const gint *n = job->snap->n;

		count_brick (job->snap, air_rooms (job->snap, brick), (gint) (brick % (gsize) n[0]),
		             (gint) (brick / (gsize) n[0] % (gsize) n[1]), (gint) (brick / (gsize) n[0] / (gsize) n[1]));
		_lrg_air_walls_count (job->snap, air_rooms (job->snap, brick), (gint) (brick % (gsize) n[0]),
		                      (gint) (brick / (gsize) n[0] % (gsize) n[1]), (gint) (brick / (gsize) n[0] / (gsize) n[1]));
	}
}

/* Gives cells that opened next to a fixed room its number, from cell to cell. */
static void
spread (LrgAirSnapshot *snap,
        GArray         *orphans,       /* 3 gint a cell */
        GHashTable     *edited)
{
	gboolean again = TRUE;
	guint    i;
	guint    k;

	while (again)
	{
		again = FALSE;
		for (i = 0; i + 2u < orphans->len; i += 3u)
		{
			gint                *c = &g_array_index (orphans, gint, i);
			const AirCoarseCell *cell;

			if (c[0] < 0)
				continue;
			cell = cell_at (snap, c);
			for (k = 0; k < 6; k++)
			{
				gint    d[3] = { c[0], c[1], c[2] };
				guint16 id;

				d[k / 2u] += k & 1u ? 1 : -1;
				if (d[k / 2u] < 0 || d[k / 2u] >= snap->n[k / 2u] * AIR_L1)
					continue;
				if ((k & 1u ? cell->face[k / 2u] : cell_at (snap, d)->face[k / 2u]) == 0)
					continue;
				id = label_at (snap, d);
				if (id == AIR_NO_ROOM)
					continue;
				set_label (snap, c, id, edited);
				c[0] = -1;
				again = TRUE;
				break;
			}
		}
	}
}

/* Cells of a space that was open to the outside and is closed again; beyond
 * that many it counts as open country still. */
#define MOST_SHUT 40000u

/* Whether the space of cell @c goes on beyond the grid. */
static gboolean
at_open_side (const LrgAirSnapshot *snap,
              const gint           *c)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		if (c[k] <= 0 && (snap->sides & (LRG_AIR_SIDE_X_MIN << (2u * k))) != 0)
			return TRUE;
		if (c[k] >= snap->n[k] * AIR_L1 - 1 && (snap->sides & (LRG_AIR_SIDE_X_MAX << (2u * k))) != 0)
			return TRUE;
	}
	return FALSE;
}

/* Whether cell @c holds air that belongs to the outside or to no room yet. */
static gboolean
is_open_space (const LrgAirSnapshot *snap,
               const LrgAirSnapshot *before,
               const gint           *c)
{
	const LrgAirRoom *room;
	guint16           id;
	guint             k;

	for (k = 0; k < 3; k++)
		if (c[k] < 0 || c[k] >= snap->n[k] * AIR_L1)
			return FALSE;
	if (cell_at (snap, c)->volume == 0)
		return FALSE;
	id = label_at (snap, c);
	if (id == AIR_NO_ROOM)
		return TRUE;
	room = lrg_air_snapshot_find_room ((LrgAirSnapshot *) before, id);
	return room != NULL && room->outside;
}

static gsize
cell_key (const LrgAirSnapshot *snap,
          const gint           *c)
{
	return (gsize) c[0] + (gsize) (snap->n[0] * AIR_L1) * ((gsize) c[1] + (gsize) (snap->n[1] * AIR_L1) * (gsize) c[2]);
}

/* A space that was open to the outside and is closed again: from the cells
 * @from (3 gint each) all air of the outside that is still reached is looked
 * for, and when it does not go on beyond the grid it becomes a room of its own.
 * The outside itself keeps its number.  Space larger than %MOST_SHUT cells, and
 * an update that opened something, are left to the flooding.  Returns whether
 * a room was found. */
static gboolean
shut_in (LrgAirSnapshot       *snap,
         const LrgAirSnapshot *before,
         const GArray         *from,         /* gint, 3 a cell */
         GHashTable           *used,
         guint                *next_room,
         GHashTable           *edited)
{
	g_autoptr(GHashTable) seen = g_hash_table_new (NULL, NULL);   /* cell -> the seed that found it, + 1 */
	g_autoptr(GArray)     queue = g_array_new (FALSE, FALSE, sizeof (gint));
	g_autoptr(GArray)     seeds = g_array_new (FALSE, FALSE, sizeof (gint));
	gboolean              any = FALSE;
	guint                 i;
	guint                 k;

	/* the air beside what changed; both sides of a wall that closed are looked
	 * at, each as a space of its own */
	for (i = 0; i + 2u < from->len; i += 3u)
	{
		const gint *c = &g_array_index (from, gint, i);

		g_array_append_vals (seeds, c, 3);
		for (k = 0; k < 6; k++)
		{
			gint d[3] = { c[0], c[1], c[2] };

			d[k / 2u] += k & 1u ? 1 : -1;
			g_array_append_vals (seeds, d, 3);
		}
	}
	for (i = 0; i + 2u < seeds->len; i += 3u)
	{
		const gint *seed = &g_array_index (seeds, gint, i);
		gboolean    open = FALSE;
		guint16     id;
		guint       head;

		if (!is_open_space (snap, before, seed) || g_hash_table_contains (seen, GSIZE_TO_POINTER (cell_key (snap, seed))))
			continue;
		g_hash_table_insert (seen, GSIZE_TO_POINTER (cell_key (snap, seed)), GUINT_TO_POINTER (i + 1u));
		g_array_set_size (queue, 0);
		g_array_append_vals (queue, seed, 3);
		for (head = 0; !open && 3u * head + 2u < queue->len; head++)
		{
			gint c[3];

			memcpy (c, &g_array_index (queue, gint, 3u * head), sizeof c);
			if (at_open_side (snap, c) || queue->len / 3u > MOST_SHUT)
			{
				open = TRUE;
				break;
			}
			for (k = 0; k < 6 && !open; k++)
			{
				const guint          axis = k / 2u;
				const AirCoarseCell *cell = cell_at (snap, c);
				gint                 d[3] = { c[0], c[1], c[2] };
				gsize                place;
				guint                by;

				d[axis] += k & 1u ? 1 : -1;
				if (d[axis] < 0 || d[axis] >= snap->n[axis] * AIR_L1)
					continue;
				if ((k & 1u ? cell->face[axis] : cell_at (snap, d)->face[axis]) == 0)
					continue;
				if (!is_open_space (snap, before, d))
					continue;
				place = cell_key (snap, d);
				by = GPOINTER_TO_UINT (g_hash_table_lookup (seen, GSIZE_TO_POINTER (place)));
				if (by == 0)
				{
					g_hash_table_insert (seen, GSIZE_TO_POINTER (place), GUINT_TO_POINTER (i + 1u));
					g_array_append_vals (queue, d, 3);
				}
				/* a search that found a closed space saw all of it and gave it a
				 * number: whoever was here before stopped, for it is open */
				open = by != 0 && by != i + 1u;
			}
		}
		if (open)
			continue;
		id = fresh_id (used, next_room);
		if (id == AIR_NO_ROOM)
			break;
		for (k = 0; k + 2u < queue->len; k += 3u)
			set_label (snap, &g_array_index (queue, gint, k), id, edited);
		any = TRUE;
	}
	return any;
}

/* Looks for the borders near cells @lo to @hi again, between the rooms there
 * are. */
static void
move_borders (LrgAirSnapshot *snap,
              const gint     *lo,
              const gint     *hi,
              const gint     *stop,
              GHashTable     *edited)
{
	g_autoptr(GArray)     basins = g_array_new (FALSE, TRUE, sizeof (Basin));
	g_autoptr(GArray)     cells = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GHashTable) numbers = g_hash_table_new (NULL, NULL);
	Area                  area;
	gint                  c[3];
	gsize                 at;
	guint                 i;
	guint                 k;

	memset (&area, 0, sizeof area);
	area.snap = snap;
	area.stop = stop;
	area.n = 1;
	for (k = 0; k < 3; k++)
	{
		area.first[k] = MAX (lo[k] - (gint) CUT_REACH - 1, 0);
		area.size[k] = MIN (hi[k] + (gint) CUT_REACH + 1, snap->n[k] * AIR_L1 - 1) - area.first[k] + 1;
		area.stride[k] = area.n;
		area.n *= (gsize) area.size[k];
	}
	area.basin = g_new0 (guint32, area.n);
	g_array_set_size (basins, 1);
	for (at = 0; at < area.n; at++)
	{
		guint16 id;
		guint   number;

		area_position (&area, at, c);
		id = label_at (snap, c);
		if (id == AIR_NO_ROOM || cell_at (snap, c)->volume == 0)
			continue;
		number = GPOINTER_TO_UINT (g_hash_table_lookup (numbers, GUINT_TO_POINTER ((guint) id)));
		if (number == 0)
		{
			Basin b;

			memset (&b, 0, sizeof b);
			b.parent = number = basins->len;
			b.id = id;
			g_array_append_val (basins, b);
			g_hash_table_insert (numbers, GUINT_TO_POINTER ((guint) id), GUINT_TO_POINTER (number));
		}
		area.basin[at] = number;
		add_cell (cells, at);
	}
	if (basins->len > 2)
	{
		(void) narrow (&area, FALSE, cells, basins);
		for (i = 0; i < cells->len; i++)
		{
			guint16 id;

			at = g_array_index (cells, guint32, i);
			id = (guint16) g_array_index (basins, Basin, area.basin[at]).id;
			area_position (&area, at, c);
			if (label_at (snap, c) != id)
				set_label (snap, c, id, edited);
		}
	}
	g_free (area.basin);
}

gboolean
_lrg_air_rooms_update (LrgAirSnapshot       *snap,
                       const LrgAirSnapshot *before,
                       const guint          *dirty,
                       guint                 n_dirty,
                       gboolean              settle,
                       guint                 threads,
                       const gint           *stop,
                       guint                *next_room)
{
	g_autoptr(GHashTable) edited = g_hash_table_new (NULL, NULL);
	g_autoptr(GHashTable) used = g_hash_table_new (NULL, NULL);
	g_autoptr(GHashTable) touched = g_hash_table_new (NULL, NULL);
	g_autoptr(GArray)     cells = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GArray)     orphans = g_array_new (FALSE, FALSE, sizeof (gint));
	g_autoptr(GArray)     changed = g_array_new (FALSE, FALSE, sizeof (gint));
	g_autoptr(GArray)     basins = NULL;
	g_autoptr(GHashTable) fixed = g_hash_table_new (NULL, NULL);
	g_autoptr(GHashTable) recount = g_hash_table_new (NULL, NULL);
	g_autofree gsize     *list = NULL;
	Area                  area;
	CountJob              job;
	GHashTableIter        iter;
	gpointer              key;
	gint                  lo[3];
	gint                  hi[3];
	gint                  near_lo[3] = { G_MAXINT, G_MAXINT, G_MAXINT };
	gint                  near_hi[3] = { -1, -1, -1 };
	gint                  c[3];
	gsize                 at;
	guint                 n_list = 0;
	guint                 i;
	guint                 k;

	/* 1. what to flood */
	for (k = 0; k < 3; k++)
	{
		lo[k] = before != NULL ? G_MAXINT : 0;
		hi[k] = before != NULL ? -1 : snap->n[k] * AIR_L1 - 1;
	}
	for (i = 0; before != NULL && i < before->room_table->len; i++)
		g_hash_table_add (used, GUINT_TO_POINTER (g_array_index (before->room_table, LrgAirRoom, i).id));
	for (i = 0; before != NULL && i < n_dirty; i++)
	{
		const gint b[3] = { (gint) (dirty[i] % (guint) snap->n[0]) * AIR_L1,
			                (gint) (dirty[i] / (guint) snap->n[0] % (guint) snap->n[1]) * AIR_L1,
			                (gint) (dirty[i] / (guint) snap->n[0] / (guint) snap->n[1]) * AIR_L1 };

		if (!settle && (air_coarse (snap, dirty[i]) == air_coarse (before, dirty[i])
		    || memcmp (air_coarse (snap, dirty[i]), air_coarse (before, dirty[i]), AIR_N1 * sizeof (AirCoarseCell)) == 0))
			continue;
		for (c[2] = b[2]; c[2] < b[2] + AIR_L1; c[2]++)
			for (c[1] = b[1]; c[1] < b[1] + AIR_L1; c[1]++)
				for (c[0] = b[0]; c[0] < b[0] + AIR_L1; c[0]++)
				{
					guint16           old = label_at (snap, c);
					const LrgAirRoom *room;

					if (memcmp (cell_at (snap, c), cell_at (before, c), sizeof (AirCoarseCell)) != 0)
					{
						g_array_append_vals (changed, c, 3);
						for (k = 0; !settle && k < 3; k++)
						{
							near_lo[k] = MIN (near_lo[k], c[k]);
							near_hi[k] = MAX (near_hi[k], c[k]);
						}
					}
					if (cell_at (snap, c)->volume == 0)
					{
						if (old != AIR_NO_ROOM)
							set_label (snap, c, AIR_NO_ROOM, edited);
					}
					else if (old == AIR_NO_ROOM)
						g_array_append_vals (orphans, c, 3);
					if (!settle || old == AIR_NO_ROOM || g_hash_table_contains (touched, GUINT_TO_POINTER ((guint) old)))
						continue;
					room = lrg_air_snapshot_find_room ((LrgAirSnapshot *) before, old);
					if (room == NULL || room->outside)
						continue;
					g_hash_table_add (touched, GUINT_TO_POINTER ((guint) old));
					for (k = 0; k < 3; k++)
					{
						lo[k] = MIN (lo[k], (gint) floorf ((room->min[k] - snap->origin[k]) / (snap->cell * 2.0f) + 0.01f));
						hi[k] = MAX (hi[k], (gint) floorf ((room->max[k] - snap->origin[k]) / (snap->cell * 2.0f) - 0.5f));
					}
				}
		edit_rooms (snap, dirty[i], edited);
	}
	if (before != NULL && g_hash_table_size (touched) == 0)
	{
		spread (snap, orphans, edited);
		/* a room that was open to the outside and is closed again: the flooding
		 * never looks at the outside, so it is found from the change itself */
		(void) shut_in (snap, before, changed, used, next_room, edited);
		if (near_hi[0] >= 0 && near_hi[0] - near_lo[0] + near_hi[1] - near_lo[1] + near_hi[2] - near_lo[2] < 120)
			move_borders (snap, near_lo, near_hi, stop, edited);
	}
	else
	{
		for (i = 0; before != NULL && i + 2u < orphans->len; i += 3u)
			for (k = 0; k < 3; k++)
			{
				lo[k] = MIN (lo[k], g_array_index (orphans, gint, i + k));
				hi[k] = MAX (hi[k], g_array_index (orphans, gint, i + k));
			}
		memset (&area, 0, sizeof area);
		area.snap = snap;
		area.threads = threads;
		area.stop = stop;
		for (k = 0; k < 3; k++)
		{
			area.first[k] = MAX (lo[k] - (before != NULL ? 4 : 0), 0);
			area.size[k] = MIN (hi[k] + (before != NULL ? 4 : 0), snap->n[k] * AIR_L1 - 1) - area.first[k] + 1;
		}
		area.stride[0] = 1;
		area.stride[1] = (gsize) area.size[0];
		area.stride[2] = area.stride[1] * (gsize) area.size[1];
		area.n = area.stride[2] * (gsize) area.size[2];
		area.basin = g_new0 (guint32, area.n);
		basins = g_array_new (FALSE, TRUE, sizeof (Basin));
		g_array_set_size (basins, 1);
		for (at = 0; at < area.n; at++)
		{
			guint16 old;

			area_position (&area, at, c);
			if (cell_at (snap, c)->volume == 0)
			{
				if (before == NULL && label_at (snap, c) != AIR_NO_ROOM)
					set_label (snap, c, AIR_NO_ROOM, edited);
				continue;
			}
			old = before != NULL ? label_at (snap, c) : AIR_NO_ROOM;
			if (old != AIR_NO_ROOM && !g_hash_table_contains (touched, GUINT_TO_POINTER ((guint) old)))
			{
				guint number = GPOINTER_TO_UINT (g_hash_table_lookup (fixed, GUINT_TO_POINTER ((guint) old)));

				if (number == 0)
				{
					Basin b;

					memset (&b, 0, sizeof b);
					b.parent = number = basins->len;
					b.peak = G_MAXFLOAT;
					b.volume = 1e30f;
					b.id = old;
					b.fixed = TRUE;
					g_array_append_val (basins, b);
					g_hash_table_insert (fixed, GUINT_TO_POINTER ((guint) old), GUINT_TO_POINTER (number));
				}
				area.basin[at] = number;
				continue;
			}
			/* cells without a room far from the change stay without one */
			if (before != NULL && old == AIR_NO_ROOM
			    && !g_hash_table_contains (edited, GSIZE_TO_POINTER (air_brick_index (snap->n, c[0] / AIR_L1, c[1] / AIR_L1,
			                                                                          c[2] / AIR_L1))))
				continue;
			add_cell (cells, at);
		}

		/* 2. flood, tidy, name */
		find_distances (&area);
		flood (&area, cells, basins);
		/* what was stopped is not whole: it must not be read as if it were */
		if (g_atomic_int_get (stop) == 0)
			tidy (&area, cells, basins);
		for (i = 0; i < 12 && g_atomic_int_get (stop) == 0 && narrow (&area, TRUE, cells, basins); i++)
			;
		if (g_atomic_int_get (stop) != 0)
		{
			g_free (area.distance);
			g_free (area.basin);
			return FALSE;
		}
		name_basins (&area, cells, basins, before, used, next_room);
		for (i = 0; i < cells->len; i++)
		{
			guint16 id;

			at = g_array_index (cells, guint32, i);
			id = (guint16) g_array_index (basins, Basin, root_of (basins, area.basin[at])).id;
			area_position (&area, at, c);
			if (label_at (snap, c) != id)
				set_label (snap, c, id, edited);
		}
		g_free (area.distance);
		g_free (area.basin);
	}

	/* 3. count; a brick also counts its ways into the next ones, and walls that
	 * begin in the one before */
	g_hash_table_iter_init (&iter, edited);
	while (g_hash_table_iter_next (&iter, &key, NULL))
	{
		gsize brick = GPOINTER_TO_SIZE (key);
		gint  b[3] = { (gint) (brick % (gsize) snap->n[0]), (gint) (brick / (gsize) snap->n[0] % (gsize) snap->n[1]),
			           (gint) (brick / (gsize) snap->n[0] / (gsize) snap->n[1]) };

		g_hash_table_add (recount, key);
		for (k = 0; k < 3; k++)
		{
			gsize stride = k == 0 ? 1u : k == 1 ? (gsize) snap->n[0] : (gsize) snap->n[0] * (gsize) snap->n[1];

			if (b[k] > 0)
				g_hash_table_add (recount, GSIZE_TO_POINTER (brick - stride));
			if (b[k] < snap->n[k] - 1)
				g_hash_table_add (recount, GSIZE_TO_POINTER (brick + stride));
		}
	}
	list = g_new (gsize, g_hash_table_size (recount) + 1u);
	g_hash_table_iter_init (&iter, recount);
	while (g_hash_table_iter_next (&iter, &key, NULL))
	{
		list[n_list++] = GPOINTER_TO_SIZE (key);
		edit_rooms (snap, GPOINTER_TO_SIZE (key), edited);
	}
	job.snap = snap;
	job.bricks = list;
	_lrg_parallel_for (n_list, 32, n_list < 128u ? 1u : threads, count_range, &job);
	for (i = 0; i < n_list; i++)
		make_whole (snap, list[i]);
	make_tables (snap);
	return TRUE;
}
