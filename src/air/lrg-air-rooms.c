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
 * quick, and right for a door.  When it has come to rest the rooms are those
 * that a new grid would find.  How far walls are counts up to 3 m, and borders
 * are judged from the cells near them, so what a change does is mostly near it:
 * a part of the grid around it is searched, which is made larger until it holds.
 * It does when nothing near the change could have been decided otherwise by what
 * lies beyond the rim, when what became another room keeps off the rim, and when
 * the rim itself hangs together at each step as it did before the change: that
 * is all that the space beyond gets to know of it (window_holds()).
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
/* How far a wall counts: this many metres or cells, whichever is more.  All
 * places farther from any wall are as open as each other, so that what stands
 * at one end of a level does not decide about a door at the other. */
#define FAR_METRES      3.0f
#define FAR_CELLS       12.0f
#define FAR_MOST        64.0f      /* cells: up to there the arithmetic is exact */
#define ROUNDS          12u        /* of joining */

/* The part of the grid that is worked on: cells of level 1. */
typedef struct
{
	const LrgAirSnapshot *snap;
	gint                  first[3];
	gint                  size[3];
	gsize                 n;
	gsize                 stride[3];
	gfloat               *distance;    /* to the nearest wall, in cells; no more than far */
	gfloat                far;
	guint                 rim;         /* bits 2 k and 2 k + 1: at the low and high side of axis k the grid goes on */
	guint8               *joined;      /* the round + 1 in which rooms were joined there last */
	guint32              *basin;       /* 0: none */
	guint8               *unsure;      /* cells that what lies beyond the rim could have given to another; or NULL */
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

/* Whether cell @c is the last of the area before a part that is not looked at. */
static inline gboolean
is_at_rim (const Area *area,
           const gint *c)
{
	guint k;

	for (k = 0; k < 3 && area->rim != 0; k++)
		if ((c[k] == area->first[k] && (area->rim & 1u << (2u * k)) != 0)
		    || (c[k] == area->first[k] + area->size[k] - 1 && (area->rim & 2u << (2u * k)) != 0))
			return TRUE;
	return FALSE;
}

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

/* The next cell from @c of @area to side @k (0 to 5), into @d.  FALSE at the
 * end of the area, and with @snap also where a wall is between. */
static gboolean
step_to (const Area           *area,
         const LrgAirSnapshot *snap,
         const gint           *c,
         guint                 k,
         gint                 *d)
{
	const guint axis = k / 2u;

	memcpy (d, c, 3 * sizeof (gint));
	d[axis] += k & 1u ? 1 : -1;
	if (d[axis] < area->first[axis] || d[axis] >= area->first[axis] + area->size[axis])
		return FALSE;
	return snap == NULL || cell_at (snap, k & 1u ? c : d)->face[axis] > 0;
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
 * 25 cm too.  They stand on 64ths of a cell: so a part of the grid finds to the
 * last bit what all of it finds.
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
	g_autofree gdouble *from = g_new (gdouble, n + 1);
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
			gdouble s = -G_MAXDOUBLE;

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
				s = 0.5 * ((gdouble) vertex[q] + vertex[hull[k]] + ((gdouble) base[q] - base[hull[k]]) / apart);
				if (s > from[k])
					break;
				k--;
			}
			if (k >= 0 && vertex[q] - vertex[hull[k]] < 1e-4f)
				continue;
			k++;
			hull[k] = q;
			from[k] = k == 0 ? -G_MAXDOUBLE : s;
			from[k + 1] = G_MAXDOUBLE;
		}
		if (k < 0)
			continue;
		k = 0;
		for (q = 0; q < n; q++)
		{
			while (from[k + 1] < q + 0.5)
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
					off = floorf (off * 64.0f + 0.5f) / 64.0f;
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
		area->distance[at] = MIN (sqrtf (sum), area->far);
	}
}

static void
measure (Area *area)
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

/* Walls beyond the area count too, as far as they do. */
static void
find_distances (Area *area)
{
	Area  wide = *area;
	gsize row;
	guint k;

	wide.n = 1;
	for (k = 0; k < 3; k++)
	{
		const gint more = (gint) ceilf (area->far) + 3;
		const gint lo = (area->rim & 1u << (2u * k)) != 0 ? MAX (area->first[k] - more, 0) : area->first[k];
		const gint hi = area->first[k] + area->size[k];

		wide.first[k] = lo;
		wide.size[k] = ((area->rim & 2u << (2u * k)) != 0 ? MIN (hi + more, area->snap->n[k] * AIR_L1) : hi) - lo;
		wide.stride[k] = wide.n;
		wide.n *= (gsize) wide.size[k];
	}
	measure (&wide);
	if (area->rim == 0)
	{
		area->distance = wide.distance;
		return;
	}
	area->distance = g_new (gfloat, area->n);
	for (row = 0; row < area->n / area->stride[1]; row++)
	{
		const gsize y = row % (gsize) area->size[1] + (gsize) (area->first[1] - wide.first[1]);
		const gsize z = row / (gsize) area->size[1] + (gsize) (area->first[2] - wide.first[2]);

		memcpy (area->distance + row * area->stride[1],
		        wide.distance + y * wide.stride[1] + z * wide.stride[2] + (gsize) (area->first[0] - wide.first[0]),
		        area->stride[1] * sizeof (gfloat));
	}
	g_free (wide.distance);
}

/* ==========================================================================
 * Flooding
 * ========================================================================== */

typedef struct
{
	guint32  parent;
	guint32  under;       /* the one it was joined to, never shortened */
	guint32  next_to;     /* one it touches that goes on beyond the rim, or is unsure: meet() */
	gfloat   peak;
	gfloat   volume;      /* m3 */
	gint     id;          /* the room it becomes */
	gboolean open;        /* goes on beyond the rim: its peak and volume are the least they can be */
	gboolean unsure;      /* what lies beyond the rim could have decided otherwise */
	gboolean outside;     /* goes on beyond the grid */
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
	from->under = a;
	into->open = into->open || from->open;
	into->volume += from->volume;
}

/* Whether what is known of @a and @b leaves open how it ends: then the one that
 * is all here cannot be relied on. */
static void
doubt (Basin *a,
       Basin *b)
{
	a->unsure = a->unsure || !a->open;
	b->unsure = b->unsure || !b->open;
}

/* Notes that basins @x and @y (roots) touch.  Two that go on beyond the rim may
 * be one there, and one that is unsure may belong to the other: what is between
 * two such cannot be relied on. */
static void
meet (GArray *basins,
      guint32 x,
      guint32 y)
{
	guint k;

	for (k = 0; k < 2; k++)
	{
		const guint32 other = k == 0 ? y : x;
		Basin        *mine = &g_array_index (basins, Basin, k == 0 ? x : y);
		const Basin  *its = &g_array_index (basins, Basin, other);

		if (mine->open || mine->unsure || !(its->open || its->unsure))
			continue;
		if (mine->next_to != 0 && root_of (basins, mine->next_to) != other)
			mine->unsure = TRUE;
		mine->next_to = other;
	}
}

/* Whether a pass at @height is none: it is nearly as high as the lower summit. */
static gboolean
is_no_pass (const Area *area,
            Basin      *a,
            Basin      *b,
            gfloat      height)
{
	const gfloat least = PASS_RATIO * MIN (a->peak, b->peak);
	const gfloat most = PASS_RATIO * MIN (a->open ? area->far : a->peak, b->open ? area->far : b->peak);

	if (height >= least && height < most)
		doubt (a, b);
	return height >= least;
}

/* Floods @cells (guint32) of @area; other cells are walls. */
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
			if (other == 0)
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
			fresh.under = best;
			fresh.peak = height;
			g_array_append_val (basins, fresh);
		}
		area->basin[at] = best;
		b = &g_array_index (basins, Basin, best);
		b->volume += volume * (gfloat) cell->volume / AIR_UNIT;
		b->open = b->open || is_at_rim (area, c);
		for (k = 0; k < n_met; k++)
		{
			guint32 other = root_of (basins, met[k]);

			best = root_of (basins, best);
			if (other != best
			    && is_no_pass (area, &g_array_index (basins, Basin, other), &g_array_index (basins, Basin, best), height))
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
	gboolean     again = FALSE;
	guint        round;

	for (round = 1; !again && round < basins->len; round++)
		again = g_array_index (basins, Basin, round).parent == round && g_array_index (basins, Basin, round).volume < SMALL_ROOM;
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
				/* each face is met from both sides */
				if (!(k & 1u))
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
			Basin        *first = &g_array_index (basins, Basin, a);
			Basin        *second = &g_array_index (basins, Basin, b);

			if (a == b)
				continue;
			if (first->volume < SMALL_ROOM || second->volume < SMALL_ROOM)
				meet (basins, a, b);
			/* of what is cut off at the rim nobody knows that it is small */
			if ((first->volume < SMALL_ROOM && !first->open) || (second->volume < SMALL_ROOM && !second->open))
			{
				unite (basins, a, b);
				again = TRUE;
			}
			else if (first->volume < SMALL_ROOM || second->volume < SMALL_ROOM)
				doubt (first, second);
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
 * nothing.  After the first @round only borders near which rooms were joined in
 * the one before are looked at: the others are where they belong, and to do them
 * again because of a door at the other end of the level would move them. */
static gboolean
cut_border (Area    *area,
            gboolean join,
            guint    round,
            GArray  *basins,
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
	gboolean              is_new = round == 0;
	gboolean              is_unsure = FALSE;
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
					guint32     other;
					gsize       to;

					d[axis] += k & 1u ? 1 : -1;
					if (d[axis] < area->first[axis] || d[axis] >= area->first[axis] + area->size[axis])
						continue;
					to = k & 1u ? at + area->stride[axis] : at - area->stride[axis];
					if ((k & 1u ? cell_at (area->snap, c) : cell_at (area->snap, d))->face[axis] == 0
					    || area->basin[to] == 0)
						continue;
					other = root_of (basins, area->basin[to]);
					if (other != a && other != b)
					{
						/* two that go on beyond the rim may be one there */
						const Basin *third = &g_array_index (basins, Basin, other);

						is_unsure = is_unsure || third->unsure
						            || (third->open && (g_array_index (basins, Basin, a).open || g_array_index (basins, Basin, b).open));
					}
					if (other != mine || g_hash_table_contains (flow.numbers, GSIZE_TO_POINTER (to)))
						continue;
					g_array_append_val (border, to);
					g_array_append_val (depths, reach);
					g_hash_table_insert (flow.numbers, GSIZE_TO_POINTER (to), GUINT_TO_POINTER (border->len));
				}
			}
		}
		depth = (guint *) g_array_free (g_steal_pointer (&depths), FALSE);
	}
	for (i = 0; i < border->len; i++)
	{
		const gsize at = g_array_index (border, gsize, i);
		gint        c[3];

		is_new = is_new || area->joined[at] == round;
		area_position (area, at, c);
		is_unsure = is_unsure || is_at_rim (area, c);
	}
	/* how high the summit is that lies beyond the rim is not known */
	is_unsure = is_unsure || (g_array_index (basins, Basin, a).open && g_array_index (basins, Basin, a).peak < area->far)
	            || (g_array_index (basins, Basin, b).open && g_array_index (basins, Basin, b).peak < area->far)
	            || g_array_index (basins, Basin, a).unsure || g_array_index (basins, Basin, b).unsure;
	if (is_unsure)
		doubt (&g_array_index (basins, Basin, a), &g_array_index (basins, Basin, b));
	/* between two that go on there it is only this border */
	for (i = 0; is_unsure && area->unsure != NULL && i < border->len; i++)
		area->unsure[g_array_index (border, gsize, i)] = 1;
	if (border->len >= CUT_MOST || !is_new)
	{
		g_hash_table_unref (flow.numbers);
		return join && is_new;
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
			/* one of them is unsure when the cut is */
			if (area->unsure != NULL && (g_array_index (basins, Basin, a).unsure || g_array_index (basins, Basin, b).unsure))
				area->unsure[at] = 1;
			area->basin[at] = to;
		}
	}
	for (i = 0; one && i < border->len; i++)
		area->joined[g_array_index (border, gsize, i)] = (guint8) (round + 1u);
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
	guint64 pair;
	gsize   cell;
	guint   patch;
} BorderCell;

/* A piece of a border: its first cell and the summits to its sides. */
typedef struct
{
	gfloat  high;
	gfloat  low;
	guint32 cell;
	guint   patch;
} Patch;

/* The highest summits first, as they were flooded; then by where they are. */
static gint
compare_patches (gconstpointer x,
                 gconstpointer y)
{
	const Patch *a = x;
	const Patch *b = y;

	if (a->high != b->high)
		return a->high > b->high ? -1 : 1;
	if (a->low != b->low)
		return a->low > b->low ? -1 : 1;
	if (a->cell != b->cell)
		return a->cell < b->cell ? -1 : 1;
	return a->patch < b->patch ? -1 : a->patch > b->patch ? 1 : 0;
}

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

/* Numbers the pieces that the cells of one border (@n, in order) hang together
 * in: two doors between the same rooms have nothing to do with each other. */
static guint
part_border (const Area *area,
             BorderCell *border,
             guint       n,
             guint       next)
{
	g_autoptr(GHashTable) index = g_hash_table_new (NULL, NULL);
	g_autoptr(GArray)     queue = g_array_new (FALSE, FALSE, sizeof (guint));
	guint                 i;

	for (i = 0; i < n; i++)
	{
		border[i].patch = 0;
		g_hash_table_insert (index, GSIZE_TO_POINTER (border[i].cell), GUINT_TO_POINTER (i + 1u));
	}
	for (i = 0; i < n; i++)
	{
		guint head;

		if (border[i].patch != 0)
			continue;
		border[i].patch = next;
		g_array_set_size (queue, 0);
		g_array_append_val (queue, i);
		for (head = 0; head < queue->len; head++)
		{
			const gsize at = border[g_array_index (queue, guint, head)].cell;
			gint        c[3];
			gint        d[3];

			area_position (area, at, c);
			for (d[2] = -1; d[2] <= 1; d[2]++)
				for (d[1] = -1; d[1] <= 1; d[1]++)
					for (d[0] = -1; d[0] <= 1; d[0]++)
					{
						guint to;
						guint k;

						for (k = 0; k < 3; k++)
							if (c[k] + d[k] < area->first[k] || c[k] + d[k] >= area->first[k] + area->size[k])
								break;
						if (k < 3)
							continue;
						to = GPOINTER_TO_UINT (g_hash_table_lookup (index, GSIZE_TO_POINTER (at + (gsize) ((gssize) d[0]
						                       + d[1] * (gssize) area->stride[1] + d[2] * (gssize) area->stride[2]))));
						if (to == 0 || border[to - 1u].patch != 0)
							continue;
						to--;
						border[to].patch = next;
						g_array_append_val (queue, to);
					}
		}
		next++;
	}
	return next;
}

/* Whether cells face each other across the border of @a and @b beside those of
 * @border: something was joined or moved here since it was drawn.  @mark is
 * scratch, one a cell, and @number new to it. */
static gboolean
is_stale (const Area   *area,
          GArray       *basins,
          const GArray *border,
          guint32       a,
          guint32       b,
          guint32      *mark,
          guint32       number)
{
	guint i;
	guint k;

	for (i = 0; i < border->len; i++)
		mark[g_array_index (border, gsize, i)] = number;
	for (i = 0; i < border->len; i++)
	{
		const gsize   at = g_array_index (border, gsize, i);
		const guint32 its = root_of (basins, area->basin[at]) == a ? b : a;
		gint          c[3];
		gint          d[3];

		area_position (area, at, c);
		for (k = 0; k < 6; k++)
		{
			gsize to;

			if (!step_to (area, area->snap, c, k, d))
				continue;
			to = k & 1u ? at + area->stride[k / 2u] : at - area->stride[k / 2u];
			if (mark[to] != number && area->basin[to] != 0 && root_of (basins, area->basin[to]) == its)
				return TRUE;
		}
	}
	return FALSE;
}

/* Moves every border of @cells and, with @join, joins the basins that are one
 * room.  Returns whether some were. */
static gboolean
narrow (Area    *area,
        gboolean join,
        guint    round,
        GArray  *cells,
        GArray  *basins)
{
	gboolean            joined = FALSE;
	g_autoptr(GArray)   all = g_array_new (FALSE, FALSE, sizeof (BorderCell));
	g_autofree guint32 *rank = NULL;
	g_autofree Patch   *order = NULL;
	g_autofree guint32 *mark = NULL;
	guint               patches = 1;
	guint               first;
	guint               last;
	guint               i;
	guint               k;

	for (i = 0; i < cells->len; i++)
	{
		gsize   at = g_array_index (cells, guint32, i);
		guint32 me = root_of (basins, area->basin[at]);
		gint    c[3];

		if (is_stopped (area, i))
			return FALSE;
		area_position (area, at, c);
		for (k = 0; k < 3; k++)
		{
			gsize      to;
			guint32    other;
			BorderCell b;

			if (c[k] + 1 >= area->first[k] + area->size[k])
				continue;
			to = at + area->stride[k];
			if (area->basin[to] == 0 || area->basin[to] == area->basin[at] || cell_at (area->snap, c)->face[k] == 0)
				continue;
			other = root_of (basins, area->basin[to]);
			if (other == me)
				continue;
			meet (basins, me, other);
			b.pair = (guint64) MIN (me, other) << 32 | MAX (me, other);
			b.cell = at;
			b.patch = 0;
			g_array_append_val (all, b);
			b.cell = to;
			g_array_append_val (all, b);
		}
	}
	g_array_sort (all, compare_border);
	/* each once */
	for (i = 0, k = 0; i < all->len; i++)
		if (i == 0 || compare_border (&g_array_index (all, BorderCell, i), &g_array_index (all, BorderCell, k - 1u)) != 0)
			g_array_index (all, BorderCell, k++) = g_array_index (all, BorderCell, i);
	g_array_set_size (all, k);
	for (first = 0; first < all->len; first = last)
	{
		for (last = first; last < all->len
		     && g_array_index (all, BorderCell, last).pair == g_array_index (all, BorderCell, first).pair; last++)
			;
		patches = part_border (area, &g_array_index (all, BorderCell, first), last - first, patches);
	}
	/* the highest first: the number of a basin hangs on what lies elsewhere */
	order = g_new0 (Patch, patches);
	mark = g_new0 (guint32, join ? area->n : 1u);
	rank = g_new0 (guint32, patches);
	for (i = 0; i < all->len; i++)
	{
		const BorderCell *b = &g_array_index (all, BorderCell, i);
		Patch            *patch = &order[b->patch];
		const gfloat      one = g_array_index (basins, Basin, (guint) (b->pair >> 32)).peak;
		const gfloat      two = g_array_index (basins, Basin, (guint) (b->pair & 0xffffffffu)).peak;

		if (patch->patch != 0)
			continue;
		/* the cells of a piece come in order */
		patch->patch = b->patch;
		patch->cell = (guint32) b->cell;
		patch->high = MAX (one, two);
		patch->low = MIN (one, two);
	}
	qsort (order + 1, patches - 1u, sizeof (Patch), compare_patches);
	for (i = 1; i < patches; i++)
		rank[order[i].patch] = i;
	for (i = 0; i < all->len; i++)
		g_array_index (all, BorderCell, i).pair = rank[g_array_index (all, BorderCell, i).patch];
	g_array_sort (all, compare_border);
	for (first = 0; first < all->len && g_atomic_int_get (area->stop) == 0; first = last)
	{
		const guint64     pair = g_array_index (all, BorderCell, first).pair;
		g_autoptr(GArray) border = g_array_new (FALSE, FALSE, sizeof (gsize));
		guint32           a = 0;
		guint32           b = 0;

		for (last = first; last < all->len && g_array_index (all, BorderCell, last).pair == pair; last++)
		{
			const gsize   at = g_array_index (all, BorderCell, last).cell;
			const guint32 now = root_of (basins, area->basin[at]);

			/* it may have moved with another border by now */
			if (a == 0)
				a = now;
			else if (b == 0 && now != a)
				b = now;
			if (now == a || now == b)
				g_array_append_val (border, at);
		}
		if (b == 0)
			continue;
		/* the source of the flow is the higher one */
		if (g_array_index (basins, Basin, b).peak > g_array_index (basins, Basin, a).peak)
		{
			const guint32 lower = a;

			a = b;
			b = lower;
		}
		/* drawn anew in the next round, it is judged then */
		if (join && is_stale (area, basins, border, a, b, mark, patches + (guint32) first))
		{
			for (i = 0; i < border->len; i++)
				area->joined[g_array_index (border, gsize, i)] = (guint8) (round + 1u);
			joined = TRUE;
			continue;
		}
		/* a border as large as that is open country */
		if (border->len >= CUT_MOST / 8u ? join : cut_border (area, join, round, basins, a, b, border))
		{
			for (i = 0; border->len >= CUT_MOST / 8u && i < border->len; i++)
				area->joined[g_array_index (border, gsize, i)] = (guint8) (round + 1u);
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

/* Every basin that has no number yet takes that of the room it has most cells
 * of.  The numbers in @taken are gone, and those given are added.  A room that
 * was shut off from the outside, or opened to it, is another one. */
static void
name_basins (Area                 *area,
             GArray               *cells,
             GArray               *basins,
             const LrgAirSnapshot *before,
             GHashTable           *taken,
             GHashTable           *used,
             guint                *next)
{
	g_autoptr(GHashTable) counts = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	g_autoptr(GArray)     claims = g_array_new (FALSE, FALSE, sizeof (Claim));
	GHashTableIter        iter;
	gpointer              key;
	gpointer              value;
	gint64                last = -1;
	guint                 n_last = 0;
	guint                 i;

	for (i = 0; i < cells->len; i++)
	{
		gsize   at = g_array_index (cells, guint32, i);
		gint    c[3];
		gint64  pair;
		guint16 old;

		area_position (area, at, c);
		if (at_open_side (area->snap, c))
			g_array_index (basins, Basin, root_of (basins, area->basin[at])).outside = TRUE;
		if (before == NULL)
			continue;
		old = label_at (before, c);
		if (old == AIR_NO_ROOM)
			continue;
		/* side by side they are mostly the same: those are counted together */
		pair = (gint64) root_of (basins, area->basin[at]) << 16 | old;
		if (pair != last && n_last > 0)
		{
			value = g_hash_table_lookup (counts, &last);
			g_hash_table_insert (counts, g_memdup2 (&last, sizeof last), GUINT_TO_POINTER (GPOINTER_TO_UINT (value) + n_last));
			n_last = 0;
		}
		last = pair;
		n_last++;
	}
	if (n_last > 0)
	{
		value = g_hash_table_lookup (counts, &last);
		g_hash_table_insert (counts, g_memdup2 (&last, sizeof last), GUINT_TO_POINTER (GPOINTER_TO_UINT (value) + n_last));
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
	g_array_sort (claims, compare_claims);
	for (i = 0; i < claims->len; i++)
	{
		const Claim      *claim = &g_array_index (claims, Claim, i);
		Basin            *b = &g_array_index (basins, Basin, claim->basin);
		const LrgAirRoom *room = lrg_air_snapshot_find_room ((LrgAirSnapshot *) before, claim->id);

		if (b->id != 0 || b->open || b->volume < NO_ROOM_BELOW
		    || g_hash_table_contains (taken, GUINT_TO_POINTER ((guint) claim->id))
		    || (room != NULL && room->outside != b->outside))
			continue;
		b->id = claim->id;
		g_hash_table_add (taken, GUINT_TO_POINTER ((guint) claim->id));
	}
	for (i = 1; i < basins->len; i++)
	{
		Basin *b = &g_array_index (basins, Basin, i);

		if (b->parent != i || b->id != 0 || b->open)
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
		(void) narrow (&area, FALSE, 0, cells, basins);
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

/* ==========================================================================
 * At rest
 * ========================================================================== */

/* Cells from @lo to @hi, both in it. */
typedef struct
{
	gint lo[3];
	gint hi[3];
} Box;

/* A part of the grid that is searched. */
typedef struct
{
	Box      core;       /* what changed */
	Box      reach;      /* where walls that changed count: elsewhere distances are what they were */
	Area     area;
	GArray  *cells;      /* guint32 */
	GArray  *basins;
	guint8  *keep;       /* cells whose room only the rim changed: they stay */
	GArray  *seen;       /* guint32: what is beyond the rim sees of the search, note_rim() */
} Window;

static void
window_clear (gpointer data)
{
	Window *w = data;

	g_clear_pointer (&w->area.basin, g_free);
	g_clear_pointer (&w->area.unsure, g_free);
	g_clear_pointer (&w->keep, g_free);
	g_clear_pointer (&w->cells, g_array_unref);
	g_clear_pointer (&w->basins, g_array_unref);
	g_clear_pointer (&w->seen, g_array_unref);
}

static gboolean
boxes_meet (const Box *a,
            const Box *b)
{
	guint k;

	for (k = 0; k < 3; k++)
		if (a->lo[k] > b->hi[k] + 1 || b->lo[k] > a->hi[k] + 1)
			return FALSE;
	return TRUE;
}

static void
box_add (Box       *box,
         const Box *other)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		box->lo[k] = MIN (box->lo[k], other->lo[k]);
		box->hi[k] = MAX (box->hi[k], other->hi[k]);
	}
}

static Box
box_grown (const LrgAirSnapshot *snap,
           const Box            *box,
           gint                  more)
{
	Box   out;
	guint k;

	for (k = 0; k < 3; k++)
	{
		out.lo[k] = MAX (box->lo[k] - more, 0);
		out.hi[k] = MIN (box->hi[k] + more, snap->n[k] * AIR_L1 - 1);
	}
	return out;
}

static inline gboolean
is_in_box (const Box  *box,
           const gint *c)
{
	return c[0] >= box->lo[0] && c[0] <= box->hi[0] && c[1] >= box->lo[1] && c[1] <= box->hi[1] && c[2] >= box->lo[2]
	       && c[2] <= box->hi[2];
}

/* How far a wall counts in this grid, in cells. */
static gfloat
far_of (const LrgAirSnapshot *snap)
{
	return CLAMP (ceilf (FAR_METRES / (snap->cell * 2.0f)), FAR_CELLS, FAR_MOST);
}

/* What is searched: @box, or the whole grid when it is most of it. */
static void
window_place (Window               *w,
              const LrgAirSnapshot *snap,
              Box                   box)
{
	gdouble part = 1.0;
	guint   k;

	for (k = 0; k < 3; k++)
		part *= (gdouble) (box.hi[k] - box.lo[k] + 1) / (snap->n[k] * AIR_L1);
	w->area.n = 1;
	w->area.rim = 0;
	for (k = 0; k < 3; k++)
	{
		const gint n = snap->n[k] * AIR_L1;

		if (part > 0.5)
		{
			box.lo[k] = 0;
			box.hi[k] = n - 1;
		}
		w->area.first[k] = box.lo[k];
		w->area.size[k] = box.hi[k] - box.lo[k] + 1;
		w->area.stride[k] = w->area.n;
		w->area.n *= (gsize) w->area.size[k];
		if (box.lo[k] > 0)
			w->area.rim |= 1u << (2u * k);
		if (box.hi[k] < n - 1)
			w->area.rim |= 2u << (2u * k);
	}
}

static Box
window_box (const Window *w)
{
	Box   box;
	guint k;

	for (k = 0; k < 3; k++)
	{
		box.lo[k] = w->area.first[k];
		box.hi[k] = w->area.first[k] + w->area.size[k] - 1;
	}
	return box;
}

/* The first cell + 1 of the space that cell @at is in. */
static inline guint32
first_of (guint32 *space,
          gsize    at)
{
	guint32 a = (guint32) at + 1u;

	while (space[a - 1u] != a)
	{
		space[a - 1u] = space[space[a - 1u] - 1u];
		a = space[a - 1u];
	}
	return a;
}

/* Numbers the spaces of cells of the same @name (0: none) that hang together
 * in the air of @snap, in the order of their first cells. */
static guint32 *
find_spaces (const Area           *area,
             const LrgAirSnapshot *snap,
             const guint32        *name)
{
	guint32 *space = g_new0 (guint32, area->n);
	guint32  next = 1;
	gsize    at = 0;
	gint     c[3];
	guint    k;

	/* each cell to those before it; a space goes by its first cell */
	for (c[2] = area->first[2]; c[2] < area->first[2] + area->size[2]; c[2]++)
		for (c[1] = area->first[1]; c[1] < area->first[1] + area->size[1]; c[1]++)
			for (c[0] = area->first[0]; c[0] < area->first[0] + area->size[0]; c[0]++, at++)
			{
				if (name[at] == 0)
					continue;
				space[at] = (guint32) at + 1u;
				for (k = 0; k < 3; k++)
				{
					const gsize to = at - area->stride[k];
					guint32     a;
					guint32     b;
					gint        d[3];

					if (c[k] == area->first[k] || name[to] != name[at] || space[to] == space[at] || !step_to (area, snap, c, 2u * k, d))
						continue;
					a = first_of (space, at);
					b = first_of (space, to);
					space[MAX (a, b) - 1u] = MIN (a, b);
				}
			}
	/* the first cell comes before the others: by then it has its number */
	for (at = 0; at < area->n; at++)
		if (space[at] == (guint32) at + 1u)
			space[at] = next++;
		else if (space[at] != 0)
			space[at] = space[space[at] - 1u];
	return space;
}

/* Sets for every basin whether it, or one it was joined to later, is unsure. */
static guint8 *
find_doubts (const GArray *basins)
{
	guint8 *out = g_new0 (guint8, basins->len);
	guint   i;

	for (i = 1; i < basins->len; i++)
	{
		guint32 b = i;

		for (;;)
		{
			const Basin *basin = &g_array_index (basins, Basin, b);

			out[i] = out[i] || basin->unsure;
			if (basin->under == b)
				break;
			b = basin->under;
		}
	}
	return out;
}

/* Makes every space of a basin one of its own: what joined two of them can have
 * gone to a third when its border moved. */
static void
part_basins (Area   *area,
             GArray *cells,
             GArray *basins)
{
	const gfloat        edge = area->snap->cell * 2.0f;
	g_autofree guint8  *doubts = find_doubts (basins);
	g_autofree guint32 *root = g_new (guint32, area->n);
	guint32            *space;
	guint               i;

	for (i = 0; i < area->n; i++)
		root[i] = area->basin[i] != 0 ? root_of (basins, area->basin[i]) : 0;
	space = find_spaces (area, area->snap, root);
	g_array_set_size (basins, 1);
	for (i = 0; i < cells->len; i++)
	{
		const guint32 at = g_array_index (cells, guint32, i);
		Basin        *b;
		gint          c[3];

		if (space[at] >= basins->len)
		{
			g_array_set_size (basins, space[at] + 1u);
			b = &g_array_index (basins, Basin, space[at]);
			b->parent = b->under = space[at];
		}
		b = &g_array_index (basins, Basin, space[at]);
		area_position (area, at, c);
		b->volume += edge * edge * edge * (gfloat) cell_at (area->snap, c)->volume / AIR_UNIT;
		b->open = b->open || is_at_rim (area, c);
		area->unsure[at] = area->unsure[at] || doubts[area->basin[at]];
		b->unsure = b->unsure || area->unsure[at];
	}
	/* of what goes on beyond the rim only those cells are */
	for (i = 1; i < basins->len; i++)
		if (g_array_index (basins, Basin, i).open)
			g_array_index (basins, Basin, i).unsure = FALSE;
	g_free (area->basin);
	area->basin = space;
}

/* Notes which cells of the rim are in one basin now.  That is all that the
 * space beyond it gets to know of the search in here. */
static void
note_rim (Window *w)
{
	const Area         *area = &w->area;
	g_autofree guint32 *name = g_new0 (guint32, w->basins->len);
	guint32             next = 1;
	gint                c[3];
	gsize               at;

	if (area->rim == 0)
		return;
	for (at = 0; at < area->n; at++)
	{
		guint32 b;

		area_position (area, at, c);
		if (!is_at_rim (area, c))
			continue;
		b = area->basin[at] != 0 ? root_of (w->basins, area->basin[at]) : 0;
		if (b != 0 && name[b] == 0)
			name[b] = next++;
		g_array_append_val (w->seen, name[b]);
	}
}

/* Finds the rooms of the window as if there was nothing before. */
static gboolean
window_search (Window *w)
{
	Area    *area = &w->area;
	gint     c[3];
	gsize    at;
	guint    round;
	guint    i;
	gboolean again = TRUE;

	window_clear (w);
	w->cells = g_array_new (FALSE, FALSE, sizeof (guint32));
	w->basins = g_array_new (FALSE, TRUE, sizeof (Basin));
	w->seen = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_array_set_size (w->basins, 1);
	area->basin = g_new0 (guint32, area->n);
	area->unsure = g_new0 (guint8, area->n);
	area->joined = g_new0 (guint8, area->n);
	for (at = 0; at < area->n; at++)
	{
		area_position (area, at, c);
		if (cell_at (area->snap, c)->volume > 0)
			add_cell (w->cells, at);
	}
	find_distances (area);
	flood (area, w->cells, w->basins);
	/* what was stopped is not whole: it must not be read as if it were */
	note_rim (w);
	if (g_atomic_int_get (area->stop) == 0)
		tidy (area, w->cells, w->basins);
	for (round = 0; again && round < ROUNDS && g_atomic_int_get (area->stop) == 0; round++)
	{
		note_rim (w);
		/* of a basin that goes on beyond the rim no more than that is known,
		 * until its summit is as high as summits count */
		for (i = 0; round == 0 && i < w->cells->len; i++)
		{
			const guint32 cell = g_array_index (w->cells, guint32, i);
			const Basin  *b = &g_array_index (w->basins, Basin, root_of (w->basins, area->basin[cell]));

			area->unsure[cell] = area->unsure[cell] || (b->open && b->peak < area->far);
		}
		again = narrow (area, TRUE, round, w->cells, w->basins);
	}
	g_clear_pointer (&area->joined, g_free);
	if (g_atomic_int_get (area->stop) == 0)
	{
		part_basins (area, w->cells, w->basins);
		note_rim (w);
		tidy (area, w->cells, w->basins);
		note_rim (w);
	}
	return g_atomic_int_get (area->stop) == 0;
}

/* Gives the basins of @w that go on beyond the rim the numbers of the rooms of
 * @settled that most of their cells there are in. */
static void
name_beyond (Window               *w,
             const LrgAirSnapshot *settled)
{
	const Area           *area = &w->area;
	g_autoptr(GHashTable) votes = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, NULL);
	g_autoptr(GHashTable) most = g_hash_table_new (NULL, NULL);    /* basin -> its votes */
	GHashTableIter        iter;
	gpointer              key;
	gpointer              value;
	gint                  c[3];
	gsize                 at;

	for (at = 0; at < area->n; at++)
	{
		gint64 pair;

		if (area->basin[at] == 0)
			continue;
		area_position (area, at, c);
		if (!is_at_rim (area, c))
			continue;
		pair = (gint64) root_of (w->basins, area->basin[at]) << 16 | label_at (settled, c);
		value = g_hash_table_lookup (votes, &pair);
		g_hash_table_insert (votes, g_memdup2 (&pair, sizeof pair), GUINT_TO_POINTER (GPOINTER_TO_UINT (value) + 1u));
	}
	g_hash_table_iter_init (&iter, votes);
	while (g_hash_table_iter_next (&iter, &key, &value))
	{
		const guint32 b = (guint32) (*(gint64 *) key >> 16);
		const gint    id = (gint) (*(gint64 *) key & 0xffff);
		const guint   had = GPOINTER_TO_UINT (g_hash_table_lookup (most, GUINT_TO_POINTER (b)));
		Basin        *basin = &g_array_index (w->basins, Basin, b);

		if (GPOINTER_TO_UINT (value) < had || (GPOINTER_TO_UINT (value) == had && id > basin->id))
			continue;
		basin->id = id;
		g_hash_table_insert (most, GUINT_TO_POINTER (b), value);
	}
}

/* Of the cells that @differs says are in another room (1) those stay 1 that the
 * rim alone parts from it: with what was there before, searched in the same
 * window, they come out the same.  The others become 2.
 *
 * FALSE when the space beyond the rim got to see something else than before, so
 * that rooms can have changed there: two parts of the outside that are joined
 * in here are one out there too.  And when it was stopped. */
static gboolean
compare_before (const Window         *w,
                const LrgAirSnapshot *settled,
                guint8               *differs)
{
	g_autoptr(GArray)   held = g_array_new (FALSE, TRUE, sizeof (Window));
	const Area         *area = &w->area;
	g_autofree guint32 *twin = g_new0 (guint32, w->basins->len);    /* its basin before, G_MAXUINT32 for several */
	g_autofree guint32 *cells = g_new0 (guint32, w->basins->len);
	g_autofree guint32 *old_cells = NULL;
	Window             *old;
	gsize               at;

	g_array_set_clear_func (held, window_clear);
	g_array_set_size (held, 1);
	old = &g_array_index (held, Window, 0);
	old->area = *area;
	old->area.snap = settled;
	old->area.basin = NULL;
	old->area.unsure = NULL;
	old->area.distance = NULL;
	if (!window_search (old))
	{
		g_free (old->area.distance);
		return FALSE;
	}
	g_clear_pointer (&old->area.distance, g_free);
	if (old->seen->len != w->seen->len || memcmp (old->seen->data, w->seen->data, w->seen->len * sizeof (guint32)) != 0)
		return FALSE;
	name_beyond (old, settled);
	old_cells = g_new0 (guint32, old->basins->len);
	for (at = 0; at < area->n; at++)
	{
		const guint32 b = area->basin[at];
		const guint32 o = old->area.basin[at];

		if (o != 0)
			old_cells[o]++;
		if (b == 0)
			continue;
		if (cells[b]++ == 0)
			twin[b] = o;
		else if (twin[b] != o)
			twin[b] = G_MAXUINT32;
	}
	for (at = 0; at < area->n; at++)
	{
		const guint32 b = area->basin[at];
		const guint32 o = old->area.basin[at];
		gboolean      same;

		if (differs[at] != 1)
			continue;
		if (g_array_index (w->basins, Basin, b).open)
			same = o != 0 && g_array_index (old->basins, Basin, o).open
			       && g_array_index (old->basins, Basin, o).id == g_array_index (w->basins, Basin, b).id;
		else
			same = twin[b] != 0 && twin[b] != G_MAXUINT32 && old_cells[twin[b]] == cells[b];
		if (!same)
			differs[at] = 2;
	}
	return TRUE;
}

/* What a basin was before, for window_holds(). */
typedef struct
{
	guint32 cells;
	guint32 was;           /* the room its first cell was in */
	guint8  same;          /* all of them */
	guint8  near_change;   /* a cell of it is where distances may have changed */
	guint8  is_far;        /* a cell of it is as far from the walls as counts, and was before */
} Fate;

/* Whether cell @at could be in another basin for what lies beyond the rim.  One
 * that goes on there is known when its summit is as high as summits count, away
 * from the change, and when it was a room. */
static gboolean
is_doubtful (const Window *w,
             const Fate   *fate,
             const guint8 *doubts,
             gsize         at)
{
	const guint32 b = w->area.basin[at];
	const Basin  *basin = &g_array_index (w->basins, Basin, b);

	return doubts[b] || w->area.unsure[at] || (basin->open && (!fate[b].is_far || basin->id == 0));
}

/*
 * Whether what was found in the window is what a search of the whole grid would
 * have found, given that @settled holds what one found then.  Basins that go on
 * beyond the rim are the rooms they were there.  They may only do so when what
 * is beyond cannot matter to them, nor they to it: their summit is as high as
 * summits count, away from the change.  All that became another room because of
 * the change has to keep off the rim by the reach of a border.  What became
 * another one only because the rim cuts something off, away from the change,
 * stays what it was: Window.keep.  And the space beyond must have seen nothing of
 * the change: compare_before().
 */
static gboolean
window_holds (Window               *w,
              const LrgAirSnapshot *settled,
              const gfloat         *distance)
{
	Area                 *area = &w->area;
	GArray               *basins = w->basins;
	const gint            margin = (gint) CUT_REACH + 2;
	g_autofree guint16   *was = g_new0 (guint16, area->n);
	g_autofree guint8    *differs = g_new0 (guint8, area->n);     /* 1: another room, 2: for the change */
	g_autofree Fate      *fate = g_new0 (Fate, basins->len);
	g_autofree guint8    *doubts = NULL;
	g_autofree guint32   *name = NULL;
	g_autofree guint32   *space_was = NULL;
	g_autofree guint32   *space_now = NULL;
	g_autoptr(GHashTable) most = g_hash_table_new (NULL, NULL);    /* space before -> space now */
	g_autoptr(GHashTable) beyond = g_hash_table_new (NULL, NULL);  /* rooms at the rim */
	g_autofree guint32   *total = g_new0 (guint32, 65536);        /* room -> its cells */
	g_autoptr(GArray)     queue = g_array_new (FALSE, FALSE, sizeof (guint32));
	gpointer              value;
	gint                  c[3];
	gint                  d[3];
	gsize                 at;
	guint                 head;
	guint                 k;

	/* 1. what each was */
	for (at = 0; at < area->n; at++)
	{
		guint32 b = area->basin[at];
		Fate   *f;

		area_position (area, at, c);
		was[at] = label_at (settled, c);
		if (was[at] != AIR_NO_ROOM)
		{
			total[was[at]]++;
			if (is_at_rim (area, c))
				g_hash_table_add (beyond, GUINT_TO_POINTER ((guint) was[at]));
		}
		if (b == 0)
			continue;
		b = root_of (basins, b);
		f = &fate[b];
		if (f->cells++ == 0)
		{
			f->was = was[at];
			f->same = TRUE;
		}
		f->same = f->same && f->was == was[at];
		if (is_in_box (&w->reach, c))
			f->near_change = TRUE;
		else if (distance[at] >= area->far)
			f->is_far = TRUE;
	}
	name_beyond (w, settled);

	/* 2. cells of another room now */
	for (at = 0; at < area->n; at++)
	{
		guint32      b = area->basin[at];
		const Basin *basin;

		if (b == 0)
			continue;
		b = root_of (basins, b);
		basin = &g_array_index (basins, Basin, b);
		if (basin->open)
			differs[at] = was[at] != basin->id;
		else
			differs[at] = !(fate[b].same
			                && (fate[b].was == AIR_NO_ROOM ? basin->volume < NO_ROOM_BELOW
			                    : !g_hash_table_contains (beyond, GUINT_TO_POINTER (fate[b].was))
			                          && total[fate[b].was] == fate[b].cells));
	}

	/* 3. near the change: what is in doubt there needs no closer look */
	doubts = find_doubts (basins);
	for (at = 0; at < area->n; at++)
	{
		const guint32 b = area->basin[at];

		area_position (area, at, c);
		if (b == 0 || !is_in_box (&w->reach, c))
			continue;
		if (is_doubtful (w, fate, doubts, at))
			return FALSE;
		if (differs[at])
			differs[at] = 2;
		/* one room there, in two pieces here: is it still one? */
		for (k = 0; k < 3; k++)
		{
			guint32 other;

			if (!step_to (area, area->snap, c, 2u * k + 1u, d) || area->basin[at + area->stride[k]] == 0)
				continue;
			other = area->basin[at + area->stride[k]];
			if (other != b && g_array_index (basins, Basin, other).open && g_array_index (basins, Basin, b).open
			    && g_array_index (basins, Basin, other).id == g_array_index (basins, Basin, b).id)
				return FALSE;
		}
	}

	/* 4. those that are another room for the change: near it, those that were
	 * not cut off like that before, and from there on side by side */
	if (!compare_before (w, settled, differs))
		return FALSE;
	for (at = 0; at < area->n; at++)
		if (differs[at] == 2)
			add_cell (queue, at);
	for (head = 0; head < queue->len; head++)
	{
		at = g_array_index (queue, guint32, head);
		area_position (area, at, c);
		if (is_doubtful (w, fate, doubts, at))
			return FALSE;
		for (k = 0; k < 3; k++)
			if (((area->rim & 1u << (2u * k)) != 0 && c[k] < area->first[k] + margin)
			    || ((area->rim & 2u << (2u * k)) != 0 && c[k] >= area->first[k] + area->size[k] - margin))
				return FALSE;
		for (k = 0; k < 6; k++)
		{
			gsize to;

			if (!step_to (area, NULL, c, k, d))
				continue;
			to = k & 1u ? at + area->stride[k / 2u] : at - area->stride[k / 2u];
			if (differs[to] != 1)
				continue;
			differs[to] = 2;
			add_cell (queue, to);
		}
	}
	w->keep = g_new0 (guint8, area->n);
	for (at = 0; at < area->n; at++)
	{
		Basin *basin;

		w->keep[at] = differs[at] == 1;
		if (!w->keep[at])
			continue;
		/* all of a basin that ends here stays then: it needs no number */
		basin = &g_array_index (basins, Basin, root_of (basins, area->basin[at]));
		if (!basin->open)
			basin->id = was[at];
	}

	/* 5. a room beyond the rim that hung together only through here */
	name = g_new0 (guint32, area->n);
	for (at = 0; at < area->n; at++)
		name[at] = was[at];
	space_was = find_spaces (area, settled, name);
	for (at = 0; at < area->n; at++)
	{
		const guint32 b = area->basin[at] != 0 ? root_of (basins, area->basin[at]) : 0;

		if (b == 0)
			name[at] = 0;
		else if (w->keep[at])
			name[at] = was[at];
		else
			name[at] = g_array_index (basins, Basin, b).open ? (guint32) g_array_index (basins, Basin, b).id : 65536u + b;
	}
	space_now = find_spaces (area, area->snap, name);
	for (at = 0; at < area->n; at++)
	{
		area_position (area, at, c);
		if (space_was[at] == 0 || !is_at_rim (area, c))
			continue;
		value = g_hash_table_lookup (most, GUINT_TO_POINTER (space_was[at]));
		if (value == NULL)
			g_hash_table_insert (most, GUINT_TO_POINTER (space_was[at]), GUINT_TO_POINTER (space_now[at] + 1u));
		else if (GPOINTER_TO_UINT (value) != space_now[at] + 1u)
			return FALSE;
	}
	return TRUE;
}

/* The boxes of cells that differ from @settled, in their air or in the room
 * that @before has them in. */
static void
find_changes (const LrgAirSnapshot *snap,
              const LrgAirSnapshot *before,
              const LrgAirSnapshot *settled,
              const guint          *dirty,
              guint                 n_dirty,
              GArray               *out)          /* Window */
{
	g_autoptr(GHashTable) bricks = g_hash_table_new (NULL, NULL);
	GHashTableIter        iter;
	gpointer              key;
	gsize                 page;
	guint                 i;
	guint                 k;

	for (i = 0; i < n_dirty; i++)
		g_hash_table_add (bricks, GSIZE_TO_POINTER ((gsize) dirty[i]));
	for (page = 0; page < air_n_pages (snap->n); page++)
		for (i = 0; before->pages[page] != settled->pages[page] && i < AIR_PAGE; i++)
			if (before->pages[page]->rooms[i] != settled->pages[page]->rooms[i])
				g_hash_table_add (bricks, GSIZE_TO_POINTER (page * AIR_PAGE + i));
	g_hash_table_iter_init (&iter, bricks);
	while (g_hash_table_iter_next (&iter, &key, NULL))
	{
		const gsize brick = GPOINTER_TO_SIZE (key);
		const gint  b[3] = { (gint) (brick % (gsize) snap->n[0]) * AIR_L1,
			                 (gint) (brick / (gsize) snap->n[0] % (gsize) snap->n[1]) * AIR_L1,
			                 (gint) (brick / (gsize) snap->n[0] / (gsize) snap->n[1]) * AIR_L1 };
		Window      w;
		gint        c[3];

		memset (&w, 0, sizeof w);
		for (k = 0; k < 3; k++)
		{
			w.core.lo[k] = G_MAXINT;
			w.core.hi[k] = -1;
		}
		for (c[2] = b[2]; c[2] < b[2] + AIR_L1; c[2]++)
			for (c[1] = b[1]; c[1] < b[1] + AIR_L1; c[1]++)
				for (c[0] = b[0]; c[0] < b[0] + AIR_L1; c[0]++)
				{
					if (label_at (before, c) == label_at (settled, c)
					    && memcmp (cell_at (snap, c), cell_at (settled, c), sizeof (AirCoarseCell)) == 0)
						continue;
					for (k = 0; k < 3; k++)
					{
						w.core.lo[k] = MIN (w.core.lo[k], c[k]);
						w.core.hi[k] = MAX (w.core.hi[k], c[k]);
					}
				}
		if (w.core.hi[0] >= 0)
			g_array_append_val (out, w);
	}
}

/* Where to begin: with the rooms that the change is in, for they are seldom
 * left out. */
static void
window_begin (Window               *w,
              const LrgAirSnapshot *snap,
              const LrgAirSnapshot *settled)
{
	const gint far = (gint) far_of (snap);
	Box        box;
	guint      i;
	guint      k;

	w->reach = box_grown (snap, &w->core, far + 2);
	box = box_grown (snap, &w->reach, (gint) CUT_REACH + 3);
	for (i = 0; i < settled->room_table->len; i++)
	{
		const LrgAirRoom *room = &g_array_index (settled->room_table, LrgAirRoom, i);
		Box               its;

		if (room->outside)
			continue;
		for (k = 0; k < 3; k++)
		{
			its.lo[k] = (gint) floorf ((room->min[k] - snap->origin[k]) / (snap->cell * 2.0f) + 0.01f);
			its.hi[k] = (gint) floorf ((room->max[k] - snap->origin[k]) / (snap->cell * 2.0f) - 0.5f);
		}
		if (!boxes_meet (&its, &w->core))
			continue;
		its = box_grown (snap, &its, (gint) CUT_REACH + 3);
		box_add (&box, &its);
	}
	window_place (w, snap, box);
}

/* Joins windows that meet.  Returns whether some did. */
static gboolean
join_windows (GArray               *windows,
              const LrgAirSnapshot *snap)
{
	gboolean any = FALSE;
	guint    i;
	guint    j;

	for (i = 0; i < windows->len; i++)
		for (j = 0; j < windows->len; j++)
		{
			Window *a = &g_array_index (windows, Window, i);
			Window *b = &g_array_index (windows, Window, j);
			Box     box[2];

			if (j == i)
				continue;
			box[0] = window_box (a);
			box[1] = window_box (b);
			if (!boxes_meet (&box[0], &box[1]))
				continue;
			window_clear (a);
			window_clear (b);
			box_add (&a->core, &b->core);
			box_add (&a->reach, &b->reach);
			box_add (&box[0], &box[1]);
			window_place (a, snap, box[0]);
			g_array_remove_index_fast (windows, j);
			any = TRUE;
			/* the larger one may meet any other: from the first again */
			i = 0;
			j = G_MAXUINT;
		}
	return any;
}

/* Gives @snap the rooms that a new grid of its shapes has.  @settled had them
 * when it was made, and @before is what is there now, whose rooms keep their
 * numbers; without both the whole grid is searched. */
static gboolean
find_rooms (LrgAirSnapshot       *snap,
            const LrgAirSnapshot *before,
            const LrgAirSnapshot *settled,
            const guint          *dirty,
            guint                 n_dirty,
            guint                 threads,
            const gint           *stop,
            GHashTable           *used,
            guint                *next_room,
            GHashTable           *edited)
{
	g_autoptr(GArray)     windows = g_array_new (FALSE, TRUE, sizeof (Window));
	g_autoptr(GHashTable) taken = g_hash_table_new (NULL, NULL);
	guint                 i;
	guint                 j;
	guint                 k;

	g_array_set_clear_func (windows, window_clear);
	if (before == NULL)
	{
		Window w;
		Box    all;

		memset (&w, 0, sizeof w);
		for (k = 0; k < 3; k++)
		{
			all.lo[k] = 0;
			all.hi[k] = snap->n[k] * AIR_L1 - 1;
		}
		window_place (&w, snap, all);
		g_array_append_val (windows, w);
	}
	else
	{
		find_changes (snap, before, settled, dirty, n_dirty, windows);
		/* so many are no longer cheaper apart */
		for (i = 1; windows->len > 256u && i < windows->len; i++)
			box_add (&g_array_index (windows, Window, 0).core, &g_array_index (windows, Window, i).core);
		if (windows->len > 256u)
			g_array_set_size (windows, 1);
		for (i = 0; i < windows->len; i++)
			window_begin (&g_array_index (windows, Window, i), snap, settled);
		(void) join_windows (windows, snap);
	}
	for (i = 0; i < windows->len; i++)
	{
		Window          *w = &g_array_index (windows, Window, i);
		g_autofree gfloat *distance = NULL;
		gboolean         done;
		Box              box;

		if (w->basins != NULL)
			continue;
		w->area.snap = snap;
		w->area.threads = threads;
		w->area.stop = stop;
		w->area.far = far_of (snap);
		done = window_search (w);
		distance = g_steal_pointer (&w->area.distance);
		if (!done)
			return FALSE;
		if (w->area.rim == 0 || window_holds (w, settled, distance))
			continue;
		/* half as much again to each side, but no more than a wall counts */
		box = window_box (w);
		for (k = 0; k < 3; k++)
		{
			const gint more = MIN ((box.hi[k] - box.lo[k]) / 2 + 1, (gint) w->area.far + 2);

			box.lo[k] = MAX (box.lo[k] - more, 0);
			box.hi[k] = MIN (box.hi[k] + more, snap->n[k] * AIR_L1 - 1);
		}
		window_clear (w);
		window_place (w, snap, box);
		(void) join_windows (windows, snap);
		i = G_MAXUINT;          /* from the first again: those that are done stay */
	}

	/* names, and what changed is written */
	for (i = 0; i < windows->len; i++)
	{
		const Window *w = &g_array_index (windows, Window, i);
		guint16       last = AIR_NO_ROOM;
		gsize         at;

		for (j = 1; j < w->basins->len; j++)
			if (g_array_index (w->basins, Basin, j).open && g_array_index (w->basins, Basin, j).parent == j)
				g_hash_table_add (taken, GUINT_TO_POINTER ((guint) g_array_index (w->basins, Basin, j).id));
		/* what stays keeps its number from the others too */
		for (at = 0; w->keep != NULL && at < w->area.n; at++)
		{
			gint    c[3];
			guint16 id;

			if (!w->keep[at])
				continue;
			area_position (&w->area, at, c);
			id = label_at (settled, c);
			if (id != last)
				g_hash_table_add (taken, GUINT_TO_POINTER ((guint) id));
			last = id;
		}
	}
	for (i = 0; i < windows->len; i++)
	{
		Window *w = &g_array_index (windows, Window, i);
		gsize   at;

		name_basins (&w->area, w->cells, w->basins, before, taken, used, next_room);
		for (at = 0; at < w->area.n; at++)
		{
			guint16 id = AIR_NO_ROOM;
			gint    c[3];

			area_position (&w->area, at, c);
			if (w->keep != NULL && w->keep[at])
				id = label_at (settled, c);
			else if (w->area.basin[at] != 0)
				id = (guint16) g_array_index (w->basins, Basin, root_of (w->basins, w->area.basin[at])).id;
			if (label_at (snap, c) != id)
				set_label (snap, c, id, edited);
		}
	}
	return TRUE;
}

gboolean
_lrg_air_rooms_update (LrgAirSnapshot       *snap,
                       const LrgAirSnapshot *before,
                       const guint          *dirty,
                       guint                 n_dirty,
                       const LrgAirSnapshot *settled,
                       guint                 threads,
                       const gint           *stop,
                       guint                *next_room)
{
	g_autoptr(GHashTable) edited = g_hash_table_new (NULL, NULL);
	g_autoptr(GHashTable) used = g_hash_table_new (NULL, NULL);
	g_autoptr(GArray)     orphans = g_array_new (FALSE, FALSE, sizeof (gint));
	g_autoptr(GArray)     changed = g_array_new (FALSE, FALSE, sizeof (gint));
	g_autoptr(GHashTable) recount = g_hash_table_new (NULL, NULL);
	g_autofree gsize     *list = NULL;
	CountJob              job;
	GHashTableIter        iter;
	gpointer              key;
	gint                  near_lo[3] = { G_MAXINT, G_MAXINT, G_MAXINT };
	gint                  near_hi[3] = { -1, -1, -1 };
	gint                  c[3];
	guint                 n_list = 0;
	guint                 i;
	guint                 k;

	for (i = 0; before != NULL && i < before->room_table->len; i++)
		g_hash_table_add (used, GUINT_TO_POINTER (g_array_index (before->room_table, LrgAirRoom, i).id));
	if (before == NULL || settled != NULL)
	{
		if (!find_rooms (snap, before, settled, dirty, n_dirty, threads, stop, used, next_room, edited))
			return FALSE;
	}
	for (i = 0; before != NULL && settled == NULL && i < n_dirty; i++)
	{
		const gint b[3] = { (gint) (dirty[i] % (guint) snap->n[0]) * AIR_L1,
			                (gint) (dirty[i] / (guint) snap->n[0] % (guint) snap->n[1]) * AIR_L1,
			                (gint) (dirty[i] / (guint) snap->n[0] / (guint) snap->n[1]) * AIR_L1 };

		if (air_coarse (snap, dirty[i]) == air_coarse (before, dirty[i])
		    || memcmp (air_coarse (snap, dirty[i]), air_coarse (before, dirty[i]), AIR_N1 * sizeof (AirCoarseCell)) == 0)
			continue;
		for (c[2] = b[2]; c[2] < b[2] + AIR_L1; c[2]++)
			for (c[1] = b[1]; c[1] < b[1] + AIR_L1; c[1]++)
				for (c[0] = b[0]; c[0] < b[0] + AIR_L1; c[0]++)
				{
					const guint16 old = label_at (snap, c);

					if (memcmp (cell_at (snap, c), cell_at (before, c), sizeof (AirCoarseCell)) != 0)
					{
						g_array_append_vals (changed, c, 3);
						for (k = 0; k < 3; k++)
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
				}
		edit_rooms (snap, dirty[i], edited);
	}
	if (before != NULL && settled == NULL)
	{
		spread (snap, orphans, edited);
		/* a room that was open to the outside and is closed again is found from
		 * the change itself */
		(void) shut_in (snap, before, changed, used, next_room, edited);
		if (near_hi[0] >= 0 && near_hi[0] - near_lo[0] + near_hi[1] - near_lo[1] + near_hi[2] - near_lo[2] < 120)
			move_borders (snap, near_lo, near_hi, stop, edited);
	}

	/* count; a brick also counts its ways into the next ones, and walls that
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
