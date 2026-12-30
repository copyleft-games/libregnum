/* lrg-drive-route.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A way across open country.
 *
 * A* over a grid (Hart, Nilsson and Raphael, 1968) with eight ways out of each cell; equal
 * ones are taken by their number, so it always finds the same way.  Corners of the grid are
 * taken out afterwards wherever the straight way costs no more.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-drive-route.h"

#define MOST_CELLS 4000000.0
#define STEEPEST   0.6
#define CLIMBS     4.0          /* what a slope adds to a metre: a guess */
#define PATCH      0.35         /* m, how long a tire touches: about that of a car's */
#define SLIPS      0.10         /* m that the tread shears the soil by: a fifth of slip on half a metre */
#define LEAST_REST 0.04         /* of the load, that has to be left to drive with */

G_DEFINE_QUARK (lrg-drive-route-error-quark, lrg_drive_route_error)

typedef struct
{
	gdouble full;           /* so far and what is still to come at least */
	guint   cell;
} Waiting;

typedef struct
{
	gdouble  origin[2];
	gdouble  cell;
	guint    n[2];
	gfloat  *cost;          /* less than 0: blocked */
	gfloat  *high;
	gdouble *so_far;
	guint   *before;
	guint8  *done;
	GArray  *heap;          /* of Waiting */
} Search;

static gboolean
is_first (const Waiting *a,
          const Waiting *b)
{
	return a->full < b->full || (a->full == b->full && a->cell < b->cell);
}

static void
push (Search  *search,
      gdouble  full,
      guint    cell)
{
	const Waiting  one = { full, cell };
	Waiting       *all;
	guint          i;

	g_array_append_val (search->heap, one);
	all = (Waiting *) (gpointer) search->heap->data;
	for (i = search->heap->len - 1u; i > 0 && is_first (&all[i], &all[(i - 1u) / 2u]); i = (i - 1u) / 2u)
	{
		const Waiting other = all[i];

		all[i] = all[(i - 1u) / 2u];
		all[(i - 1u) / 2u] = other;
	}
}

static guint
pop (Search *search)
{
	Waiting     *all = (Waiting *) (gpointer) search->heap->data;
	const guint  first = all[0].cell, n = search->heap->len - 1u;
	guint        i = 0;

	all[0] = all[n];
	g_array_set_size (search->heap, n);
	for (;;)
	{
		guint         least = i, k;
		const Waiting is = all[i];

		for (k = 2u * i + 1u; k <= 2u * i + 2u && k < n; k++)
			if (is_first (&all[k], &all[least]))
				least = k;
		if (least == i)
			break;
		all[i] = all[least];
		all[least] = is;
		i = least;
	}
	return first;
}

static void
clear_search (Search *search)
{
	g_free (search->cost);
	g_free (search->high);
	g_free (search->so_far);
	g_free (search->before);
	g_free (search->done);
	g_array_unref (search->heap);
}

static gint
get_cell (const Search *search,
          gdouble       x,
          gdouble       z)
{
	const gdouble i = floor ((x - search->origin[0]) / search->cell + 0.5), j = floor ((z - search->origin[1]) / search->cell + 0.5);

	if (i < 0.0 || j < 0.0 || i >= search->n[0] || j >= search->n[1])
		return -1;
	return (gint) (i + j * search->n[0]);
}

/* what it costs to go from one cell to the next, @way m; less than 0: not at all */
static gdouble
get_step (const Search *search,
          guint         a,
          guint         b,
          gdouble       way)
{
	const gdouble slope = ((gdouble) search->high[b] - (gdouble) search->high[a]) / way;

	if (search->cost[a] < 0.0f || search->cost[b] < 0.0f || fabs (slope) > STEEPEST)
		return -1.0;
	return way * (0.5 * ((gdouble) search->cost[a] + (gdouble) search->cost[b]) + CLIMBS * MAX (slope, 0.0));
}

/* straight from one cell to another; less than 0: not at all */
static gdouble
get_straight (const Search *search,
              guint         a,
              guint         b)
{
	const gdouble ax = a % search->n[0], az = a / search->n[0], bx = b % search->n[0], bz = b / search->n[0];
	const gdouble way = sqrt ((bx - ax) * (bx - ax) + (bz - az) * (bz - az));
	const guint   n = MAX ((guint) ceil (2.0 * way), 1u);
	gdouble       sum = 0.0, stairs = 0.0;
	guint         i, last = a;

	for (i = 1; i <= n; i++)
	{
		const gdouble t = (gdouble) i / n;
		const guint   now = (guint) floor (ax + t * (bx - ax) + 0.5) + (guint) floor (az + t * (bz - az) + 0.5) * search->n[0];
		const gdouble dx = (gdouble) (now % search->n[0]) - (gdouble) (last % search->n[0]), dz = (gdouble) (now / search->n[0]) - (gdouble) (last / search->n[0]);
		gdouble       is;

		if (now == last)
			continue;
		is = get_step (search, last, now, search->cell * sqrt (dx * dx + dz * dz));
		if (is < 0.0)
			return -1.0;
		sum += is;
		stairs += sqrt (dx * dx + dz * dz);
		last = now;
	}
	/* the stairs of the grid are longer than the line */
	return stairs > 0.0 ? sum * way / stairs : 0.0;
}

/* The upper edge of a step that nobody climbs blocks, as a wall does: a vehicle keeps clear
 * of both. */
static void
find_steps (Search *search)
{
	const gint nx = (gint) search->n[0], nz = (gint) search->n[1];
	gint       x, z, k;

	for (z = 0; z < nz; z++)
		for (x = 0; x < nx; x++)
			for (k = 0; k < 2; k++)
			{
				const gint a = x + z * nx, b = k == 0 ? a + 1 : a + nx;

				if ((k == 0 ? x + 1 >= nx : z + 1 >= nz) || fabs ((gdouble) search->high[a] - (gdouble) search->high[b]) <= STEEPEST * search->cell)
					continue;
				search->cost[search->high[a] > search->high[b] ? a : b] = -1.0f;
			}
}

/* what is nearer than @clearance to something that blocks blocks as well */
static void
keep_clear (Search  *search,
            gdouble  clearance)
{
	const gint           reach = (gint) floor (clearance / search->cell + 1e-6);
	g_autofree guint8   *blocks = g_new0 (guint8, (gsize) search->n[0] * search->n[1]);
	const gint           nx = (gint) search->n[0], nz = (gint) search->n[1];
	gint                 x, z, i, j;

	for (z = 0; z < nz; z++)
		for (x = 0; x < nx; x++)
		{
			if (search->cost[x + z * nx] >= 0.0f)
				continue;
			for (j = MAX (z - reach, 0); j <= MIN (z + reach, nz - 1); j++)
				for (i = MAX (x - reach, 0); i <= MIN (x + reach, nx - 1); i++)
					if ((gdouble) ((i - x) * (i - x) + (j - z) * (j - z)) * search->cell * search->cell <= clearance * clearance)
						blocks[i + j * nx] = 1;
		}
	for (i = 0; i < nx * nz; i++)
		if (blocks[i])
			search->cost[i] = -1.0f;
}

/* A cell beside bad ground costs more than it says: who drives along the very edge of it
 * has one wheel in it. */
static void
keep_from_edges (Search *search)
{
	const gint         nx = (gint) search->n[0], nz = (gint) search->n[1];
	g_autofree gfloat *was = (gfloat *) g_memdup2 (search->cost, sizeof (gfloat) * (gsize) nx * (gsize) nz);
	gint               x, z, i, j;

	for (z = 0; z < nz; z++)
		for (x = 0; x < nx; x++)
		{
			gdouble sum = 0.0;
			guint   n = 0;

			if (was[x + z * nx] < 0.0f)
				continue;
			for (j = MAX (z - 1, 0); j <= MIN (z + 1, nz - 1); j++)
				for (i = MAX (x - 1, 0); i <= MIN (x + 1, nx - 1); i++)
					if (was[i + j * nx] >= 0.0f)
					{
						sum += (gdouble) was[i + j * nx];
						n++;
					}
			search->cost[x + z * nx] = MAX (was[x + z * nx], (gfloat) (sum / n));
		}
}

static gboolean
find_way (Search *search,
          guint   from,
          guint   to)
{
	static const gint  ways[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { 1, -1 }, { -1, 1 }, { -1, -1 } };
	const gint         nx = (gint) search->n[0], nz = (gint) search->n[1];
	const gdouble      tx = to % search->n[0], tz = to / search->n[0];
	guint              k;

	search->so_far[from] = 0.0;
	search->before[from] = from;
	push (search, 0.0, from);
	while (search->heap->len > 0)
	{
		const guint at = pop (search);
		const gint  x = (gint) at % nx, z = (gint) at / nx;

		if (search->done[at])
			continue;
		search->done[at] = 1;
		if (at == to)
			return TRUE;
		for (k = 0; k < G_N_ELEMENTS (ways); k++)
		{
			const gint    i = x + ways[k][0], j = z + ways[k][1];
			const guint   next = (guint) (i + j * nx);
			gdouble       is;

			if (i < 0 || j < 0 || i >= nx || j >= nz || search->done[next])
				continue;
			/* not between two that touch at their corners */
			if (k >= 4 && (search->cost[i + z * nx] < 0.0f || search->cost[x + j * nx] < 0.0f))
				continue;
			is = get_step (search, at, next, k < 4 ? search->cell : search->cell * G_SQRT2);
			if (is < 0.0 || search->so_far[at] + is >= search->so_far[next])
				continue;
			search->so_far[next] = search->so_far[at] + is;
			search->before[next] = at;
			/* a metre costs 1 at least */
			push (search, search->so_far[next] + search->cell * sqrt ((i - tx) * (i - tx) + (j - tz) * (j - tz)), next);
		}
	}
	return FALSE;
}

/* The next corner, and before it places near both ends of the leg to it: so the curve that
 * goes through all of them bends at the corners and not between them. */
static void
add_leg (GArray       *points,
         const gfloat *to,
         gdouble       beside)
{
	if (points->len >= 3u)
	{
		gfloat  from[3], place[3];
		gdouble way;
		guint   k, end;

		memcpy (from, &g_array_index (points, gfloat, points->len - 3u), sizeof from);
		way = sqrt ((gdouble) ((to[0] - from[0]) * (to[0] - from[0]) + (to[2] - from[2]) * (to[2] - from[2])));
		if (way < 0.01)
			return;
		for (end = 0; way > 2.5 * beside && end < 2u; end++)
		{
			const gfloat t = (gfloat) (end == 0 ? beside / way : 1.0 - beside / way);

			for (k = 0; k < 3; k++)
				place[k] = from[k] + t * (to[k] - from[k]);
			g_array_append_vals (points, place, 3);
		}
	}
	g_array_append_vals (points, to, 3);
}

LrgDriveLine *
lrg_drive_line_new_route (const gdouble     *from,
                          const gdouble     *to,
                          gdouble            cell,
                          gdouble            around,
                          gdouble            clearance,
                          LrgDriveCostFunc   cost,
                          gpointer           user_data,
                          GError           **error)
{
	g_autoptr(GArray)  way = g_array_new (FALSE, FALSE, sizeof (guint));
	g_autoptr(GArray)  points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	Search             search;
	LrgDriveLine      *line = NULL;
	gint               ends[2];
	gdouble            all;
	guint              i, j, k;

	g_return_val_if_fail (from != NULL && to != NULL, NULL);
	g_return_val_if_fail (cost != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	for (k = 0; k < 3; k++)
		if (!(fabs (from[k]) <= 1e7) || !(fabs (to[k]) <= 1e7))
		{
			g_set_error_literal (error, LRG_DRIVE_ROUTE_ERROR, LRG_DRIVE_ROUTE_ERROR_BOUNDS, "One of the two ends is no place");
			return NULL;
		}
	if (!(cell >= 0.25 && cell <= 50.0) || !(around >= 0.0 && around <= 1e5) || !(clearance >= 0.0 && clearance <= 100.0))
	{
		g_set_error (error, LRG_DRIVE_ROUTE_ERROR, LRG_DRIVE_ROUTE_ERROR_BOUNDS, "Cells of %g m, %g m around and %g m of clearance: they have to be 0.25 to 50, 0 to 100000 and 0 to 100", cell, around, clearance);
		return NULL;
	}
	memset (&search, 0, sizeof search);
	search.cell = cell;
	all = 1.0;
	for (k = 0; k < 2; k++)
	{
		const gdouble a = from[2u * k], b = to[2u * k];
		const gdouble n = floor ((fabs (b - a) + 2.0 * around) / cell) + 3.0;

		search.origin[k] = MIN (a, b) - around - cell;
		search.n[k] = n < MOST_CELLS ? (guint) n : 0;
		all *= n;
	}
	if (all > MOST_CELLS)
	{
		g_set_error (error, LRG_DRIVE_ROUTE_ERROR, LRG_DRIVE_ROUTE_ERROR_BOUNDS, "%.0f cells are too many to search: %.0f at most", all, MOST_CELLS);
		return NULL;
	}

	/* the country */
	search.cost = g_new (gfloat, (gsize) all);
	search.high = g_new (gfloat, (gsize) all);
	search.so_far = g_new (gdouble, (gsize) all);
	search.before = g_new0 (guint, (gsize) all);
	search.done = g_new0 (guint8, (gsize) all);
	search.heap = g_array_new (FALSE, FALSE, sizeof (Waiting));
	for (j = 0; j < search.n[1]; j++)
		for (i = 0; i < search.n[0]; i++)
		{
			const guint at = i + j * search.n[0];
			gdouble     high = 0.0;
			gdouble     is = cost (search.origin[0] + i * cell, search.origin[1] + j * cell, &high, user_data);

			if (!isfinite (is) || !isfinite (high))
			{
				is = -1.0;
				high = 0.0;
			}
			search.cost[at] = is < 0.0 ? -1.0f : (gfloat) CLAMP (is, 1.0, 1e6);
			search.high[at] = (gfloat) high;
			search.so_far[at] = G_MAXDOUBLE;
		}
	find_steps (&search);
	keep_clear (&search, clearance);
	keep_from_edges (&search);

	ends[0] = get_cell (&search, from[0], from[2]);
	ends[1] = get_cell (&search, to[0], to[2]);
	if (ends[0] < 0 || ends[1] < 0 || search.cost[ends[0]] < 0.0f || search.cost[ends[1]] < 0.0f)
		g_set_error (error, LRG_DRIVE_ROUTE_ERROR, LRG_DRIVE_ROUTE_ERROR_BLOCKED, "Nobody can stand where the way %s", ends[0] < 0 || search.cost[ends[0]] < 0.0f ? "begins" : "ends");
	else if (!find_way (&search, (guint) ends[0], (guint) ends[1]))
		g_set_error_literal (error, LRG_DRIVE_ROUTE_ERROR, LRG_DRIVE_ROUTE_ERROR_NO_WAY, "There is no way between the two");
	else
	{
		guint at = (guint) ends[1];

		/* from the end back to the beginning, and then the other way round */
		for (;;)
		{
			g_array_prepend_val (way, at);
			if (at == (guint) ends[0])
				break;
			at = search.before[at];
		}
		for (i = 0; i < way->len;)
		{
			const guint  is = g_array_index (way, guint, i);
			const guint  most = MIN (way->len - 1u, i + 200u);
			gfloat       place[3];

			place[0] = i == 0 ? (gfloat) from[0] : i + 1u == way->len ? (gfloat) to[0] : (gfloat) (search.origin[0] + cell * (is % search.n[0]));
			place[1] = search.high[is];
			place[2] = i == 0 ? (gfloat) from[2] : i + 1u == way->len ? (gfloat) to[2] : (gfloat) (search.origin[1] + cell * (is / search.n[0]));
			add_leg (points, place, 2.0 * cell);
			if (i + 1u == way->len)
				break;
			/* as far as it can go straight for the same price */
			for (j = most; j > i + 1u; j--)
			{
				const guint   other = g_array_index (way, guint, j);
				const gdouble straight = get_straight (&search, is, other);

				if (straight >= 0.0 && straight <= 1.005 * (search.so_far[other] - search.so_far[is]) + 1e-6)
					break;
			}
			i = j;
		}
		line = lrg_drive_line_new ((const gfloat *) (gconstpointer) points->data, points->len, FALSE, MAX (2.0 * clearance, 0.5), error);
	}
	clear_search (&search);
	return line;
}

gdouble
lrg_ground_get_drive_cost (LrgGround *self,
                           gdouble    x,
                           gdouble    z,
                           gdouble    pressure,
                           gdouble    width)
{
	LrgGroundLayer layers[LRG_GROUND_LAYERS];
	guint          n, i;
	gdouble        drag = 0.0, holds = -1.0, load;

	g_return_val_if_fail (LRG_IS_GROUND (self), -1.0);
	g_return_val_if_fail (pressure > 0.0 && isfinite (pressure), -1.0);
	g_return_val_if_fail (width > 0.0 && isfinite (width), -1.0);

	load = pressure * width * PATCH;
	n = lrg_ground_get_layers (self, x, z, layers);
	/* from the top through what it does not stop at */
	for (i = n; i-- > 0;)
	{
		LrgGroundSoil soil;
		gdouble       sinks, into;

		if (layers[i].thickness < 0.005 || !lrg_ground_get_soil (self, layers[i].soil, &soil))
			continue;
		if (holds < 0.0)
			holds = lrg_ground_soil_get_shear (&soil, pressure, SLIPS) / pressure;
		if (layers[i].borne >= pressure)
			break;
		sinks = lrg_ground_soil_get_sinkage (&soil, width, pressure);
		into = MIN (sinks, layers[i].thickness);
		/* the work of pressing a rut of that depth, a metre of it (Bekker) */
		drag += (soil.k_c + width * soil.k_phi) * lrg_det_pow (into, soil.n + 1.0) / (soil.n + 1.0);
		holds = MIN (holds, lrg_ground_soil_get_shear (&soil, pressure, SLIPS) / pressure);
		if (sinks <= layers[i].thickness)
			break;
	}
	if (holds < 0.0)
		return 1.0;
	drag /= load;
	if (holds - drag < LEAST_REST)
		return -1.0;
	/* a loose road costs a little, and what is hardly driven a lot */
	return 1.0 + 8.0 * drag + 0.1 / (holds - drag);
}
