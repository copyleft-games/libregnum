/* lrg-condition-flow.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Water on a surface and in what is below it.  On it, it runs down as a thin film
 * (Nusselt), stands where it is level, and drips from the lowest edge.  From there it
 * goes in with the root of time (Philip), spreads in all directions the faster the
 * wetter it is, and sinks slowly to the hem.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-condition-private.h"

#define NOWHERE   G_MAXUINT32
#define LEVEL     0.94f      /* what faces up more than this (20 degrees) keeps a puddle */
#define UPWARDS   0.3f       /* what faces up less than this lets go of what cannot run on */
#define PIN       0.45f      /* kg/m2 that wait before what is dry until they break through: a guess */
/* A film that drains is (nu x / g t)^1/2 thick at x below its top (Jeffreys 1930): 1 / h^2
 * grows by g / (nu x) in a second, whatever steps the time is cut in.  For x = 0.35 m, and h
 * in kg/m2: */
#define DRAINS    28.0
#define HANGS     2.0f       /* kg/m2 of drops that hang at an edge; what is more falls at once */
#define FILM_FLOW 3.27e6     /* g / 3 nu, 1/(m s): a film of h metres runs with that times h^2 */

/* ==========================================================================
 * Which way is down
 * ========================================================================== */

void
_lrg_condition_slope_free (LrgConditionSlope *slope)
{
	if (slope == NULL)
		return;
	g_free (slope->height);
	g_free (slope->flat);
	g_free (slope->pond);
	g_free (slope->hem);
	g_free (slope->fall);
	g_free (slope->steep);
	g_free (slope->order);
	g_free (slope->first);
	g_free (slope->to);
	g_free (slope->share);
	g_free (slope->pool);
	g_free (slope->pool_first);
	g_free (slope->pool_cell);
	g_free (slope);
}

typedef struct
{
	gfloat  key;
	guint32 cell;
} Spill;

static void
heap_push (Spill  *heap,
           guint  *n,
           gfloat  key,
           guint32 cell)
{
	guint i = (*n)++;

	while (i > 0 && heap[(i - 1) / 2].key > key)
	{
		heap[i] = heap[(i - 1) / 2];
		i = (i - 1) / 2;
	}
	heap[i].key = key;
	heap[i].cell = cell;
}

static Spill
heap_pop (Spill *heap,
          guint *n)
{
	const Spill top = heap[0];
	const Spill last = heap[--(*n)];
	guint       i = 0;

	for (;;)
	{
		guint child = 2 * i + 1;

		if (child >= *n)
			break;
		if (child + 1 < *n && heap[child + 1].key < heap[child].key)
			child++;
		if (heap[child].key >= last.key)
			break;
		heap[i] = heap[child];
		i = child;
	}
	heap[i] = last;
	return top;
}

typedef struct
{
	gfloat  key;
	guint32 rank;
	guint32 cell;
} Turn;

static gint
by_turn (gconstpointer a,
         gconstpointer b)
{
	const Turn *x = a;
	const Turn *y = b;

	if (x->key != y->key)
		return x->key > y->key ? -1 : 1;
	if (x->rank != y->rank)
		return x->rank > y->rank ? -1 : 1;
	return x->cell < y->cell ? -1 : x->cell > y->cell;
}

/*
 * How deep water can stand on each spot before it finds a way out, and which way that
 * is: filled up from where it drips (priority flood; Barnes and others 2014).
 */
static void
slope_ponds (LrgConditionSlope       *slope,
             const LrgConditionLevel *level,
             const gfloat            *up,
             guint32                 *way,
             gfloat                  *spill,
             guint32                 *rank)
{
	g_autofree Spill   *heap = g_new (Spill, level->n);
	g_autofree guint32 *first = g_new0 (guint32, level->n + 1);
	g_autofree guint32 *beside = g_new (guint32, MAX (2 * level->n_links, 1));
	g_autofree guint8  *seen = g_new0 (guint8, level->n);
	guint               n = 0;
	guint               turn = 0;
	guint               i;

	for (i = 0; i < 2 * level->n_links; i++)
		first[level->link[i]]++;
	for (i = 1; i <= level->n; i++)
		first[i] += first[i - 1];
	for (i = 0; i < level->n_links; i++)
	{
		beside[--first[level->link[2 * i]]] = level->link[2 * i + 1];
		beside[--first[level->link[2 * i + 1]]] = level->link[2 * i];
	}
	for (i = 0; i < level->n; i++)
	{
		spill[i] = slope->height[i];
		way[i] = NOWHERE;
		rank[i] = 0;
		if (slope->hem[i] != 0 || level->rim[i] != 0)
		{
			seen[i] = 1;
			heap_push (heap, &n, spill[i], i);
		}
	}
	while (n > 0)
	{
		const Spill at = heap_pop (heap, &n);
		guint32     k;

		rank[at.cell] = ++turn;
		for (k = first[at.cell]; k < first[at.cell + 1]; k++)
		{
			const guint32 j = beside[k];

			if (seen[j] != 0)
				continue;
			seen[j] = 1;
			way[j] = at.cell;
			spill[j] = MAX (slope->height[j], at.key);
			/* what is uneven by a millimetre is no pond; and a wall in it has no water
			 * standing on it */
			slope->pond[j] = MAX (spill[j] - slope->height[j] - 1e-3f, 0.0f) * MAX (up[j], 0.0f);
			heap_push (heap, &n, spill[j], j);
		}
	}
}

static const gfloat *
row_of (const LrgConditionLevel *level,
        guint                    cell,
        const gfloat            *rows,
        guint                    n_parts)
{
	static const gfloat rest[4] = { 0.0f, 1.0f, 0.0f, 0.0f };

	return rows != NULL && n_parts > 0 ? rows + 4 * MIN (level->part[cell], n_parts - 1) : rest;
}

static gfloat
faces_up (const gfloat *normal,
          const gfloat *row)
{
	const gfloat length = sqrtf (row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);

	return length > 1e-3f ? (row[0] * normal[0] + row[1] * normal[1] + row[2] * normal[2]) / length : 0.0f;
}

/* How much of each spot is level.  A coarse one goes round an edge: its fine ones say. */
static void
level_share (LrgConditionSlope       *slope,
             const LrgConditionLevel *level,
             const gfloat            *rows,
             guint                    n_parts)
{
	const LrgConditionLevel *fine = level->finest;
	guint                    i;

	for (i = 0; i < fine->n; i++)
	{
		const gfloat up = faces_up (fine->normal + 3 * i, row_of (fine, i, rows, n_parts));

		if (up > LEVEL)
			slope->flat[_lrg_condition_parent (i, fine->n, level->n)] += (up - LEVEL) / (1.0f - LEVEL) * fine->area[i];
	}
	for (i = 0; i < level->n; i++)
		slope->flat[i] = MIN (slope->flat[i] / level->area[i], 1.0f);
}

static guint32
root_of (guint32 *pool,
         guint32  i)
{
	while (pool[i] != i)
	{
		pool[i] = pool[pool[i]];
		i = pool[i];
	}
	return i;
}

/* Level pieces and ponds: water is as high all over them, so each is one. */
static void
slope_pools (LrgConditionSlope       *slope,
             const LrgConditionLevel *level,
             const guint32           *way,
             const gfloat            *spill)
{
	g_autofree guint32 *number = g_new (guint32, level->n);
	g_autofree guint8  *in = g_new0 (guint8, level->n);
	guint32            *pool = g_new (guint32, level->n);
	guint               i;

	for (i = 0; i < level->n; i++)
	{
		pool[i] = i;
		in[i] = slope->flat[i] > 0.0f || slope->pond[i] > 0.0f;
		number[i] = NOWHERE;
	}
	for (i = 0; i < level->n_links; i++)
	{
		const guint32 a = level->link[2 * i];
		const guint32 b = level->link[2 * i + 1];

		if (in[a] != 0 && in[b] != 0 && (level != level->finest || fabsf (spill[a] - spill[b]) < 1e-3f))
			pool[root_of (pool, a)] = root_of (pool, b);
	}
	for (i = 0; i < level->n; i++)
		if (in[i] != 0 && number[root_of (pool, i)] == NOWHERE)
			number[root_of (pool, i)] = slope->n_pools++;
	slope->pool_first = g_new0 (guint32, slope->n_pools + 2);
	slope->pool_cell = g_new (guint32, level->n);
	for (i = 0; i < level->n; i++)
		number[i] = in[i] != 0 ? number[root_of (pool, i)] : NOWHERE;
	g_free (pool);
	slope->pool = g_steal_pointer (&number);
	for (i = 0; i < level->n; i++)
		if (slope->pool[i] != NOWHERE)
			slope->pool_first[slope->pool[i] + 2]++;
	for (i = 0; i < slope->n_pools; i++)
		slope->pool_first[i + 2] += slope->pool_first[i + 1];
	for (i = 0; i < level->n; i++)
		if (slope->pool[i] != NOWHERE)
			slope->pool_cell[slope->pool_first[slope->pool[i] + 1]++] = i;
}

LrgConditionSlope *
_lrg_condition_slope_new (const LrgConditionLevel *level,
                          const gfloat            *rows,
                          guint                    n_parts)
{
	LrgConditionSlope  *slope = g_new0 (LrgConditionSlope, 1);
	g_autofree gfloat  *up = g_new (gfloat, level->n);
	g_autofree gfloat  *uneven = g_new (gfloat, level->n);
	g_autofree gfloat  *down = g_new0 (gfloat, level->n);
	g_autofree guint32 *way = g_new (guint32, level->n);
	g_autofree gfloat  *spill = g_new (gfloat, level->n);
	g_autofree guint32 *rank = g_new (guint32, level->n);
	g_autofree Turn    *order = g_new (Turn, level->n);
	gdouble             area = 0.0;
	guint               n;
	guint               i;

	slope->n = level->n;
	slope->height = g_new (gfloat, level->n);
	slope->flat = g_new0 (gfloat, level->n);
	slope->pond = g_new0 (gfloat, level->n);
	slope->hem = g_new0 (guint8, level->n);
	slope->fall = g_new0 (gfloat, MAX (level->n_links, 1));
	slope->steep = g_new0 (gfloat, MAX (level->n_links, 1));
	for (i = 0; i < level->n; i++)
	{
		const gfloat *row = row_of (level, i, rows, n_parts);
		const gfloat *p = level->position + 3 * i;
		const gfloat  long_ = sqrtf (row[0] * row[0] + row[1] * row[1] + row[2] * row[2]);

		slope->height[i] = row[0] * p[0] + row[1] * p[1] + row[2] * p[2] + row[3];
		up[i] = faces_up (level->normal + 3 * i, row);
		slope->still |= long_ < 1e-3f;
		/* no face is so even that a film stays one: it gathers in tongues.  Some
		 * millimetres in height where it is steep, nothing where it is level */
		uneven[i] = slope->height[i] + 0.012f * level->way[i] * MAX (1.0f - up[i] * up[i], 0.0f) * long_;
	}
	level_share (slope, level, rows, n_parts);
	if (slope->still)
	{
		/* nothing falls: it stays where it is */
		for (i = 0; i < level->n; i++)
			slope->pond[i] = 1e3f;
		slope->pool = g_new (guint32, level->n);
		memset (slope->pool, 0xff, sizeof (guint32) * level->n);
		return slope;
	}
	for (i = 0; i < level->n_links; i++)
	{
		const guint32 a = level->link[2 * i];
		const guint32 b = level->link[2 * i + 1];
		const gfloat  drop = uneven[a] - uneven[b];

		slope->steep[i] = CLAMP ((slope->height[a] - slope->height[b]) / level->step[i], -1.0f, 1.0f);
		if (fabsf (drop) <= 0.02f * level->step[i])
			continue;
		slope->fall[i] = drop * level->reach[i];
		down[drop > 0.0f ? a : b] += fabsf (slope->fall[i]);
	}
	for (i = 0; i < level->n_links; i++)
		if (slope->fall[i] != 0.0f)
			slope->fall[i] /= down[level->link[2 * i + (slope->fall[i] > 0.0f ? 0 : 1)]];
	for (i = 0; i < level->n; i++)
		slope->hem[i] = down[i] <= 0.0f && (level->rim[i] != 0 || up[i] < UPWARDS);

	/* one sweep over all of it, each spot before those it runs to */
	slope_ponds (slope, level, up, way, spill, rank);
	slope->order = g_new (guint32, level->n);
	slope->first = g_new0 (guint32, level->n + 1);
	if (level != level->finest)
	{
		/* a coarse spot has a wall and a floor in it: its fine ones know how deep it is */
		const LrgConditionLevel *fine = level->finest;
		LrgConditionSlope       *own = rows != NULL && n_parts > 0 ? _lrg_condition_slope_new (fine, rows, n_parts) : NULL;
		const gfloat            *pond = own != NULL ? own->pond : fine->rest->pond;

		memset (slope->pond, 0, sizeof (gfloat) * level->n);
		for (i = 0; i < fine->n; i++)
			slope->pond[_lrg_condition_parent (i, fine->n, level->n)] += pond[i] * fine->area[i];
		for (i = 0; i < level->n; i++)
			slope->pond[i] /= level->area[i];
		_lrg_condition_slope_free (own);
	}
	slope_pools (slope, level, way, spill);
	for (i = 0; i < level->n; i++)
	{
		/* a tenth of a millimetre is as good as level */
		order[i].key = floorf ((slope->pool[i] != NOWHERE ? spill[i] : uneven[i]) * 1e4f + 0.5f);
		order[i].rank = rank[i];
		order[i].cell = i;
	}
	/* a tub that is full to the rim runs over there */
	for (i = 0; i < level->n; i++)
		if (slope->pool[i] != NOWHERE && slope->pond[i] > 0.0f && way[i] != NOWHERE && slope->pool[way[i]] != slope->pool[i]
		    && level->rim[way[i]] != 0 && slope->hem[way[i]] == 0)
		{
			slope->hem[i] = 1;
			way[i] = NOWHERE;
		}
	for (n = 0; n < 2; n++)
	{
		/* first how many, then where to */
		g_autofree guint32 *at = n == 1 ? g_memdup2 (slope->first, sizeof (guint32) * level->n) : NULL;

		for (i = 0; i < level->n_links; i++)
		{
			const guint32 a = level->link[2 * i];
			const guint32 b = level->link[2 * i + 1];
			const guint32 high = slope->fall[i] > 0.0f ? a : b;
			const guint32 low = high == a ? b : a;
			const gfloat  share = fabsf (slope->fall[i]);

			/* a pool is one: only what leaves it goes somewhere */
			if (share == 0.0f || (slope->pool[a] != NOWHERE && slope->pool[a] == slope->pool[b]))
				continue;
			if (n == 0)
			{
				slope->first[high + 1]++;
				continue;
			}
			slope->to[at[high]] = low;
			slope->share[at[high]++] = share;
		}
		/* and where a pond runs over */
		for (i = 0; i < level->n; i++)
			if (slope->pool[i] != NOWHERE && slope->pond[i] > 0.0f && way[i] != NOWHERE && slope->pool[way[i]] != slope->pool[i])
			{
				if (n == 0)
				{
					slope->first[i + 1]++;
					continue;
				}
				slope->to[at[i]] = way[i];
				slope->share[at[i]++] = 1.0f;
			}
		if (n == 0)
		{
			for (i = 0; i < level->n; i++)
				slope->first[i + 1] += slope->first[i];
			slope->to = g_new (guint32, MAX (slope->first[level->n], 1));
			slope->share = g_new (gfloat, MAX (slope->first[level->n], 1));
		}
	}
	for (i = 0; i < level->n; i++)
	{
		gfloat  sum = 0.0f;
		guint32 k;

		for (k = slope->first[i]; k < slope->first[i + 1]; k++)
			sum += slope->share[k];
		for (k = slope->first[i]; k < slope->first[i + 1]; k++)
			slope->share[k] /= sum;
	}
	/* the highest first; of what is level, that which was filled last */
	qsort (order, level->n, sizeof (Turn), by_turn);
	for (i = 0; i < level->n; i++)
		slope->order[i] = order[i].cell;
	for (i = 0; i < level->n; i++)
	{
		slope->mean_flat += slope->flat[i] * level->area[i];
		slope->mean_pond += slope->pond[i] * level->area[i];
		area += level->area[i];
	}
	slope->mean_flat /= area;
	slope->mean_pond /= area;
	return slope;
}

/* ==========================================================================
 * What it is about
 * ========================================================================== */

void
_lrg_condition_soil_init (LrgConditionSoil          *soil,
                          const LrgConditionTraits  *traits,
                          const LrgConditionNumbers *numbers)
{
	soil->capacity = traits->capacity;
	soil->uptake2 = traits->uptake * traits->uptake * numbers->soaking_speed * numbers->soaking_speed;
	soil->film = traits->film;
	soil->puddle = MAX (traits->puddle, traits->film);
	/* what lies deeper than 5 mm dries through what is above it */
	soil->critical = MAX (traits->critical * traits->capacity * MIN (1.0, 5e-3 / traits->thickness) + 0.3 * traits->film, 1e-6);
	soil->spread = traits->spread * numbers->wicking_speed;
	soil->climb = traits->climb;
	soil->run = numbers->running_speed;
	soil->fastest = numbers->fastest_run;
	soil->drip_time = numbers->drip_time;
}

gdouble
_lrg_condition_hold (const LrgConditionSoil *soil,
                     gdouble                 flat,
                     gdouble                 pond)
{
	return MIN (soil->film + (soil->puddle - soil->film) * flat + 1000.0 * pond, 1000.0);
}

/* How much is in it when it was in touch with water for so long: W^2 = W0^2 + S^2 t. */
static inline gdouble
drunk (const LrgConditionSoil *soil,
       gdouble                 in,
       gdouble                 seconds)
{
	return in >= soil->capacity ? soil->capacity : MIN (sqrt (in * in + soil->uptake2 * seconds), soil->capacity);
}

/* ==========================================================================
 * One spot, any time in one go
 * ========================================================================== */

/*
 * One spot over one spell, whole: dW/dt = R - e min (1, W / Wc), 0 <= W <= C.
 * Above Wc it is a straight line, below it goes to R Wc / e by an exponential.
 */
static gdouble
soak (gdouble                    w,
      const LrgConditionSoaking *s,
      gdouble                    capacity,
      gdouble                    critical,
      gdouble                   *dripped,
      gdouble                   *dried)
{
	const gdouble before = w;
	gdouble       off = 0.0;
	gdouble       left = s->duration;
	guint         turn;

	critical = MIN (critical, capacity);
	if (w > capacity)
	{
		off = w - capacity;
		w = capacity;
	}
	for (turn = 0; turn < 4 && left > 0.0; turn++)
	{
		if (w > critical || (w == critical && s->rain >= s->drying))
		{
			const gdouble net = s->rain - s->drying;
			const gdouble end = net >= 0.0 ? capacity : critical;
			const gdouble until = net != 0.0 ? (end - w) / net : G_MAXDOUBLE;

			if (until > left)
			{
				w += net * left;
				left = 0.0;
			}
			else
			{
				w = end;
				left -= until;
				if (net >= 0.0)
				{
					off += net * left;
					left = 0.0;
				}
			}
		}
		else if (s->drying > 0.0)
		{
			const gdouble goal = s->rain * critical / s->drying;
			const gdouble k = s->drying / critical;

			if (goal > critical)
			{
				const gdouble until = log ((goal - w) / (goal - critical)) / k;

				if (until < left)
				{
					w = critical;
					left -= until;
					continue;
				}
			}
			w = goal + (w - goal) * exp (-k * left);
			left = 0.0;
		}
		else
		{
			const gdouble until = s->rain > 0.0 ? (critical - w) / s->rain : G_MAXDOUBLE;

			if (until > left)
			{
				w += s->rain * left;
				left = 0.0;
			}
			else
			{
				w = critical;
				left -= until;
			}
		}
	}
	w = CLAMP (w, 0.0, capacity);
	*dripped += off;
	*dried += before + s->rain * s->duration - w - off;
	return w;
}

/* How long a film lasts that goes into the air and into what is below it. */
static gdouble
film_lasts (const LrgConditionSoil *soil,
            gdouble                 in,
            gdouble                 film,
            gdouble                 drying,
            gdouble                 most)
{
	gdouble low = 0.0;
	gdouble high = most;
	guint   i;

	if (film <= 0.0)
		return 0.0;
	if (drying * most + drunk (soil, in, most) - in <= film)
		return most;
	for (i = 0; i < 24; i++)
	{
		const gdouble half = 0.5 * (low + high);

		if (drying * half + drunk (soil, in, half) - in < film)
			low = half;
		else
			high = half;
	}
	return high;
}

/*
 * One spot of something that drinks slowly: wood, stone, wool.  Wet it goes by W^2 =
 * W0^2 + S^2 t, dry by e min (1, W / Wc); where showers were taken together, by both,
 * each for its share of the time: dW^2/dt = p S^2 - 2 (1 - p) e W^2 / max (W, Wc).
 */
static void
soak_slowly (gdouble                   *in,
             gdouble                   *on,
             const LrgConditionSoaking *s,
             const LrgConditionSoil    *soil,
             gdouble                    hold,
             gdouble                   *dripped,
             gdouble                   *dried)
{
	const gdouble before = *in + *on;
	const gdouble supply = *on + s->rain * s->duration;
	const gdouble first = film_lasts (soil, *in, *on, s->drying, s->duration);
	gdouble       w = *in;
	gdouble       film = 0.0;
	gdouble       off = 0.0;

	if (s->rain_time >= 0.999 * s->duration)
	{
		const gdouble after = drunk (soil, w, s->duration);

		/* wet all the time */
		film = MAX (supply - s->drying * s->duration - (after - w), 0.0);
		w = MIN (after, w + supply);
	}
	else if (!(s->rain_time > 0.0))
	{
		gdouble left = s->duration - first;
		guint   i;

		film = MAX (supply - s->drying * first - (drunk (soil, w, first) - w), 0.0);
		w = drunk (soil, w, first);
		/* above Wc a line, below it an exponential */
		for (i = 0; i < 2 && left > 0.0 && w > 0.0 && s->drying > 0.0; i++)
		{
			const gdouble until = w > soil->critical ? MIN ((w - soil->critical) / s->drying, left) : 0.0;

			w -= until * s->drying;
			left -= until;
			w *= exp (-s->drying / soil->critical * left);
			left = 0.0;
		}
	}
	else
	{
		gdouble wet = first + s->rain_time;
		guint   turn;

		for (turn = 0; turn < 3; turn++)
		{
			const gdouble tail = film_lasts (soil, turn == 0 ? *in : w, MIN (hold, s->rain * s->duration / MAX (s->showers, 1.0)), s->drying, s->duration);
			const gdouble share = CLAMP ((wet + s->showers * tail) / s->duration, 0.0, 1.0);
			const gdouble step = s->duration / 16.0;
			gdouble       gained = 0.0;
			guint         i;

			w = *in;
			for (i = 0; i < 16; i++)
			{
				const gdouble k = 2.0 * (1.0 - share) * s->drying / MAX (w, soil->critical);
				const gdouble gain = share * soil->uptake2;
				const gdouble after = sqrt (k * step > 1e-9 ? gain / k + (w * w - gain / k) * exp (-k * step) : w * w + gain * step);
				const gdouble next = MIN (after, soil->capacity);

				gained += next - w + (1.0 - share) * s->drying * MIN (0.5 * (w + next) / soil->critical, 1.0) * step;
				w = next;
			}
			/* it cannot drink more than there is */
			film = supply - gained - share * s->duration * s->drying;
			if (film >= 0.0 || gained <= 0.0)
				break;
			wet *= CLAMP (supply / (supply - film), 0.1, 1.0);
		}
		off = MAX (film, 0.0);
		film = 0.0;
	}
	if (film > hold)
	{
		off += film - hold;
		film = hold;
	}
	off = MIN (off, MAX (before + s->rain * s->duration - w - film, 0.0));
	*in = w;
	*on = film;
	*dripped += off;
	*dried += before + s->rain * s->duration - w - film - off;
}

/* What of a film is left on something steep after that time. */
static inline gdouble
drained (const LrgConditionSoil *soil,
         gdouble                 on,
         gdouble                 seconds)
{
	return on > 0.0 ? 1.0 / sqrt (1.0 / (on * on) + DRAINS * soil->run * seconds) : 0.0;
}

/* What goes in of a film while it drains: until S t^1/2 is as much as it has left. */
gdouble
_lrg_condition_sip (const LrgConditionSoil *soil,
                    gdouble                 in,
                    gdouble                 seconds)
{
	return drunk (soil, in, MIN (1.0 / sqrt (DRAINS * MAX (soil->uptake2, 1e-12)), seconds)) - in;
}

void
_lrg_condition_soak_spot (gdouble                   *in,
                          gdouble                   *on,
                          const LrgConditionSoaking *s,
                          const LrgConditionSoil    *soil,
                          gdouble                    hold,
                          gdouble                   *dripped,
                          gdouble                   *dried)
{
	const gdouble wet = MIN (*in, soil->capacity);
	const gdouble left = drained (soil, *on + (*in - wet), s->duration);
	const gdouble over = MAX (*on + (*in - wet) - MAX (hold, left), 0.0);
	/* what is too much runs off, and goes in on its way */
	const gdouble sip = MIN (_lrg_condition_sip (soil, wet, s->duration), over);
	const gdouble inside = wet + sip;
	const gdouble film = *on + (*in - wet) - over;
	const gdouble touched = MIN (s->rain_time + (s->drying > 0.0 ? film / s->drying : film > 0.0 ? s->duration : 0.0), s->duration);
	const gdouble most = drunk (soil, inside, touched);
	gdouble       w;

	/* a film as thick as that is still on its way down when the time is over */
	hold = MAX (hold, left);
	*dripped += over - sip;
	if (soil->uptake2 * s->duration < 25.0 * soil->capacity * soil->capacity && soil->capacity > 0.0)
	{
		*in = inside;
		*on = film;
		soak_slowly (in, on, s, soil, hold, dripped, dried);
		return;
	}
	w = soak (inside + film, s, most + hold, soil->critical, dripped, dried);
	*in = MIN (w, most);
	*on = w - *in;
}

/* How long a spot stays wet that nothing is added to. */
static gdouble
time_to_dry (gdouble w,
             gdouble drying,
             gdouble critical)
{
	const gdouble dry = 0.05 * critical;

	if (w <= dry)
		return 0.0;
	if (!(drying > 0.0))
		return G_MAXDOUBLE;
	return (MAX (w - critical, 0.0) + critical * log (MIN (w, critical) / dry)) / drying;
}

/* How long it was damp in a spell: by the air and rain, or because it was wet. */
gdouble
_lrg_condition_damp_for (gdouble                    in,
                         gdouble                    on,
                         const LrgConditionSoaking *s,
                         const LrgConditionSoil    *soil,
                         gdouble                    hold)
{
	const gdouble capacity = drunk (soil, MIN (in, soil->capacity), s->rain_time) + hold;
	const gdouble critical = MIN (soil->critical, capacity);
	gdouble       wet = MIN (time_to_dry (in + on, s->drying, critical), s->duration);

	if (s->rain_time > 0.0)
	{
		/* what is after the last of the rain counts with the next spell */
		const gdouble showers = s->rain_time < 0.999 * s->duration ? s->showers : 0.0;
		const gdouble each = MIN (s->rain * s->duration / MAX (showers, 1.0), capacity);
		const gdouble after = MIN (time_to_dry (each, s->drying, critical), s->duration);

		wet += s->rain_time + showers * after;
		/* showers that were taken together leave some water in the mean, which the next
		 * spell will count as wet once more */
		if (showers > 0.0 && s->rain < s->drying)
			wet = MAX (wet - MIN (time_to_dry (s->rain * critical / s->drying, s->drying, critical), after), s->rain_time);
	}
	wet = MIN (wet, s->duration);
	return wet + s->damp_time * (1.0 - wet / s->duration);
}

/* ==========================================================================
 * All spots, in small steps
 * ========================================================================== */

/* What goes into a spot in that time, of what is on it. */
static void
drink (const LrgConditionSoil *soil,
       gfloat                 *in,
       gfloat                 *on,
       gdouble                 dt)
{
	if (*on > 0.0f && *in < soil->capacity)
	{
		const gfloat take = MIN ((gfloat) (drunk (soil, *in, dt) - *in), *on);

		*in += take;
		*on -= take;
	}
}

/* What is too much for a spot goes to those below it, or drips. */
static void
give_down (const LrgConditionLevel *level,
           const LrgConditionSlope *slope,
           const LrgConditionSoil  *soil,
           gfloat                  *in,
           gfloat                  *on,
           guint32                  i,
           gdouble                  dt,
           gfloat                   fall,
           gdouble                 *dripped)
{
	const gfloat hold = (gfloat) _lrg_condition_hold (soil, slope->flat[i], slope->pond[i]);
	gfloat       excess;
	gfloat       keep;
	guint32      j;

	drink (soil, in + i, on + i, dt);
	keep = slope->pool[i] != NOWHERE ? hold : MAX (hold, (gfloat) drained (soil, on[i], dt));
	excess = on[i] - keep;
	if (excess <= 0.0f)
		return;
	if (slope->first[i] == slope->first[i + 1])
	{
		if (slope->hem[i] == 0)
			return;
		excess = MAX (excess * fall, excess - HANGS);
		*dripped += (gdouble) excess * level->area[i];
		on[i] -= excess;
		return;
	}
	on[i] = keep;
	for (j = slope->first[i]; j < slope->first[i + 1]; j++)
		on[slope->to[j]] += excess * slope->share[j] * level->area[i] / level->area[slope->to[j]];
}

/* What is too much at one place of a pool fills the others first; the rest goes to
 * where it leaves. */
static void
level_pool (const LrgConditionLevel *level,
            const LrgConditionSlope *slope,
            const LrgConditionSoil  *soil,
            gfloat                  *in,
            gfloat                  *on,
            guint32                  pool,
            gdouble                  dt)
{
	const guint32 *cell = slope->pool_cell + slope->pool_first[pool];
	const guint    n = slope->pool_first[pool + 1] - slope->pool_first[pool];
	gdouble        excess = 0.0;
	gdouble        room = 0.0;
	gdouble        rims = 0.0;
	guint          k;

	for (k = 0; k < n; k++)
	{
		const guint32 i = cell[k];
		const gfloat  hold = (gfloat) _lrg_condition_hold (soil, slope->flat[i], slope->pond[i]);

		drink (soil, in + i, on + i, dt);
		if (on[i] > hold)
		{
			excess += (gdouble) (on[i] - hold) * level->area[i];
			on[i] = hold;
		}
		room += (gdouble) (hold - on[i]) * level->area[i];
		if (slope->hem[i] != 0 || slope->first[i] < slope->first[i + 1])
			rims += level->area[i];
	}
	if (excess <= 0.0)
		return;
	for (k = 0; k < n; k++)
	{
		const guint32 i = cell[k];
		const gfloat  hold = (gfloat) _lrg_condition_hold (soil, slope->flat[i], slope->pond[i]);

		if (room > 0.0)
			on[i] += (hold - on[i]) * (gfloat) MIN (excess / room, 1.0);
		if (excess > room && (rims <= 0.0 || slope->hem[i] != 0 || slope->first[i] < slope->first[i + 1]))
			on[i] += (gfloat) ((excess - room) / (rims > 0.0 ? rims : n * (gdouble) level->area[i]));
	}
}

/* In a step longer than from one spot to the next, what is too much goes from the
 * highest spots to the lowest in one go, and wets those on its way. */
static void
run_down (const LrgConditionLevel *level,
          const LrgConditionSlope *slope,
          const LrgConditionSoil  *soil,
          gfloat                  *in,
          gfloat                  *on,
          gdouble                  dt,
          gfloat                   fall,
          gdouble                 *dripped)
{
	g_autofree guint8 *done = g_new0 (guint8, slope->n_pools + 1);
	guint              k;

	for (k = 0; k < level->n; k++)
	{
		const guint32 i = slope->order[k];

		if (slope->pool[i] == NOWHERE)
		{
			give_down (level, slope, soil, in, on, i, dt, fall, dripped);
		}
		else if (done[slope->pool[i]] == 0)
		{
			done[slope->pool[i]] = 1;
			level_pool (level, slope, soil, in, on, slope->pool[i], dt);
			{
				guint32 j;

				for (j = slope->pool_first[slope->pool[i]]; j < slope->pool_first[slope->pool[i] + 1]; j++)
					give_down (level, slope, soil, in, on, slope->pool_cell[j], dt, fall, dripped);
			}
		}
	}
}

/* Whether water runs that a step of @seconds would take down at once. */
gboolean
_lrg_condition_soak_runs (const LrgConditionLevel *level,
                          const LrgConditionSlope *slope,
                          const LrgConditionSoil  *soil,
                          const gfloat            *in,
                          const gfloat            *on)
{
	guint i;

	for (i = 0; i < level->n && !slope->still; i++)
		if (MAX (in[i] - soil->capacity, 0.0) + on[i] > 2.0 * _lrg_condition_hold (soil, slope->flat[i], slope->pond[i]))
			return TRUE;
	return FALSE;
}

guint
_lrg_condition_soak_steps_for (const LrgConditionLevel *level,
                               const LrgConditionSlope *slope,
                               const LrgConditionSoil  *soil,
                               const gfloat            *in,
                               const gfloat            *on,
                               gdouble                  area,
                               gdouble                  seconds,
                               guint                    most)
{
	const gdouble spot = area / level->n;
	/* a step that is right for spreading takes an eighth of the difference to the next
	 * spot; four times that is still good */
	gdouble       step = soil->spread > 0.0 ? MIN (0.125 * spot / soil->spread, 150.0) : 150.0;
	gdouble       fast = 0.0;
	guint         i;

	for (i = 0; i < level->n; i++)
	{
		const gdouble film = MAX (in[i] - soil->capacity, 0.0) + on[i];

		if (film > fast && film > _lrg_condition_hold (soil, slope->flat[i], slope->pond[i]))
			fast = film;
	}
	if (fast > 0.0)
	{
		const gdouble way = sqrt (spot) / MAX (MIN (FILM_FLOW * fast * fast * 1e-6 * soil->run, soil->fastest), 0.01);

		/* from spot to spot while somebody can see it run; in longer steps it runs all
		 * the way at once */
		if (seconds <= 8.0 * way)
			step = MIN (step, way);
	}
	return (guint) CLAMP (ceil (seconds / step), 1.0, most);
}

/* The longest that @most small steps are good for. */
gdouble
_lrg_condition_soak_longest (const LrgConditionSoil *soil,
                             gdouble                 spot,
                             guint                   most)
{
	return (soil->spread > 0.0 ? MIN (0.5 * spot / soil->spread, 600.0) : 600.0) * most;
}

void
_lrg_condition_soak_steps (const LrgConditionLevel   *level,
                           const LrgConditionSlope   *slope,
                           const LrgConditionSoil    *soil,
                           const LrgConditionSoaking *s,
                           gfloat                    *in,
                           gfloat                    *on,
                           guint                      steps,
                           gdouble                   *dripped,
                           gdouble                   *dried)
{
	const gdouble      dt = s->duration / steps;
	const gfloat       spacing = level->spacing;
	const gfloat       capacity = (gfloat) soil->capacity;
	const gfloat       critical = (gfloat) soil->critical;
	const gfloat       film = (gfloat) (0.3 * soil->film);
	const gfloat       rain = (gfloat) (s->rain * dt);
	const gfloat       dry = (gfloat) (s->drying * dt);
	const gfloat       tail = (gfloat) exp (-s->drying * dt / soil->critical);
	const gfloat       spread = (gfloat) (soil->spread * dt);
	const gfloat       sink = (gfloat) (soil->climb > 0.0 ? 1.0 / soil->climb : 0.0);
	const gfloat       drink = (gfloat) (soil->uptake2 * dt);
	const gfloat       fall = (gfloat) (1.0 - exp (-dt / soil->drip_time));
	const gfloat       level_out = (gfloat) MIN (0.3 * dt * soil->run / spacing, 1.0);
	const gfloat       run = (gfloat) (FILM_FLOW * 1e-6 * soil->run * dt / spacing);
	const gfloat       run_most = (gfloat) (soil->fastest * dt / spacing);
	const gboolean     drinks = soil->capacity > 0.0;
	const gfloat       wetted = (gfloat) MAX (0.5 * soil->film, 0.002);
	gboolean           far_down = FALSE;
	g_autofree gfloat *room = g_new (gfloat, 6 * level->n);
	gfloat            *flow_in = room + level->n;
	gfloat            *flow_on = flow_in + level->n;
	gfloat            *wet = flow_on + level->n;
	gfloat            *go = wet + level->n;
	gfloat            *stay = go + level->n;    /* what clings, without what a pond has room for */
	guint              step;
	guint              i;

	/* how much stays on each */
	for (i = 0; i < level->n; i++)
	{
		room[i] = (gfloat) _lrg_condition_hold (soil, slope->flat[i], slope->pond[i]);
		stay[i] = (gfloat) _lrg_condition_hold (soil, slope->flat[i], 0.0);
	}
	for (i = 0; i < level->n; i++)
	{
		if (in[i] > capacity)
		{
			on[i] += in[i] - capacity;
			in[i] = capacity;
		}
		/* in a step longer than from one spot to the next it runs all the way; and what
		 * runs over is more than a neighbour can say */
		if (on[i] > room[i] + 1.0f && slope->pond[i] > 0.0f)
			far_down = !slope->still;
		if (on[i] > room[i] && MIN (run * on[i] * on[i], run_most) > 1.5f)
			far_down = !slope->still;
	}
	for (step = 0; step < steps; step++)
	{
		gdouble  off = 0.0;
		gdouble  air = 0.0;
		gboolean runs = FALSE;

		if (far_down)
			run_down (level, slope, soil, in, on, dt, fall, &off);
		memset (flow_in, 0, 2 * sizeof (gfloat) * level->n);
		for (i = 0; i < level->n; i++)
		{
			const gfloat full = drinks ? in[i] / capacity : 0.0f;
			const gfloat excess = on[i] - room[i];

			wet[i] = full * full * full * spread;
			go[i] = 0.0f;
			if (excess > 0.0f)
			{
				go[i] = excess * level->area[i] * MIN (MIN (run * on[i] * on[i], run_most), 0.9f);
				runs = TRUE;
			}
			runs |= slope->pond[i] > 0.0f && on[i] > stay[i];
		}
		if (drinks)
			for (i = 0; i < level->n_links; i++)
			{
				const guint32 a = level->link[2 * i];
				const guint32 b = level->link[2 * i + 1];
				const gfloat  small = 0.12f * MIN (level->area[a], level->area[b]);
				const gfloat  steep = slope->steep[i];
				gfloat        f;

				if (in[a] == 0.0f && in[b] == 0.0f)
					continue;
				/* never more than an eighth of the difference: stable at any step; and it
				 * sinks as fast as it could be held up over the height it climbs */
				f = MIN (MAX (wet[a], wet[b]) * level->reach[i], small) * (in[a] - in[b]);
				if (steep > 0.0f)
					f += MIN (wet[a] * level->reach[i] * level->step[i] * steep * sink, small) * in[a];
				else
					f += MAX (wet[b] * level->reach[i] * level->step[i] * steep * sink, -small) * in[b];
				flow_in[a] -= f;
				flow_in[b] += f;
			}
		if (runs)
			for (i = 0; i < level->n_links; i++)
			{
				const guint32 a = level->link[2 * i];
				const guint32 b = level->link[2 * i + 1];
				const gfloat  share = slope->fall[i];
				gfloat        f = 0.0f;

				if (on[a] <= stay[a] && on[b] <= stay[b])
					continue;
				/* the front of water holds on to what is dry, here more and there less, and
				 * breaks through where it is thickest: so it comes down in tongues */
				if (share > 0.0f && (on[b] + in[b] > wetted || on[a] - room[a] > PIN * (0.4f + 1.2f * (level->way[b] + 0.5f))))
					f = go[a] * share;
				else if (share < 0.0f && (on[a] + in[a] > wetted || on[b] - room[b] > PIN * (0.4f + 1.2f * (level->way[a] + 0.5f))))
					f = go[b] * share;
				/* what waits goes along the front to where it breaks through, and what runs is
				 * drawn into the streams there are */
				if (f == 0.0f && fabsf (slope->steep[i]) < 0.3f && !slope->still && on[a] + in[a] > wetted && on[b] + in[b] > wetted)
				{
					const gfloat over = on[a] - on[b];
					const gfloat small = 0.12f * MIN (level->area[a], level->area[b]) * MIN (4.0f * level_out, 1.0f);

					if (over > 0.0f)
						f = MIN (over, MAX (on[a] - room[a], 0.0f)) * small;
					else
						f = MAX (over, MIN (room[b] - on[b], 0.0f)) * small;
				}
				if (f == 0.0f && !slope->still && slope->pool[a] != NOWHERE && slope->pool[a] == slope->pool[b])
				{
					/* where it is level the higher water goes to the lower; 1 kg/m2 is 1 mm */
					const gfloat over = (slope->height[a] - slope->height[b]) * 1000.0f + on[a] - on[b];
					const gfloat small = 0.12f * MIN (level->area[a], level->area[b]) * level_out;

					if (over > 0.0f)
						f = MIN (over, MAX (on[a] - stay[a], 0.0f)) * small;
					else
						f = MAX (over, MIN (stay[b] - on[b], 0.0f)) * small;
				}
				flow_on[a] -= f;
				flow_on[b] += f;
			}
		for (i = 0; i < level->n; i++)
		{
			gfloat w = in[i] + flow_in[i] / level->area[i];
			gfloat f = on[i] + flow_on[i] / level->area[i] + rain;
			gfloat all;
			gfloat after;

			if (w > capacity)
			{
				f += w - capacity;
				w = capacity;
			}
			if (f > 0.0f)
			{
				if (w < capacity)
				{
					const gfloat take = MIN (MIN (sqrtf (w * w + drink), capacity) - w, f);

					w += take;
					f -= take;
				}
				if (slope->hem[i] != 0 && f > room[i])
				{
					const gfloat drop = MAX ((f - room[i]) * fall, f - room[i] - HANGS);

					off += (gdouble) drop * level->area[i];
					f -= drop;
				}
			}
			all = w + f;
			after = all > critical ? MAX (all - dry, critical * tail) : all * tail;
			/* what is wet on its face dries as water does, however little is in it */
			if (f > film)
				after = MIN (after, all - MIN (dry, f));
			if (after < 1e-7f)
				after = 0.0f;
			air += (gdouble) (all - after) * level->area[i];
			/* what is on it goes first */
			f = MAX (f - (all - after), 0.0f);
			on[i] = MIN (f, after);
			in[i] = after - on[i];
		}
		*dripped += off;
		*dried += air;
	}
}
