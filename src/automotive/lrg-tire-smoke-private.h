/* lrg-tire-smoke-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How the smoke of a vehicle is given to the renderer: in groups, each an item of its own
 * with its own place in the order from far to near.  Not installed; the tests read it.
 */

#pragma once

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <glib.h>

G_BEGIN_DECLS

/* The most items that the smoke of a vehicle is. */
#define SMOKE_GROUPS 48u

/* As the shader reads it. */
typedef struct
{
	gfloat place[3];
	gfloat radius;
	gfloat light[3];
	gfloat thick;               /* what light it takes through its middle, as an exponent */
	gfloat seed;
	gfloat dark;                /* -1 is white as steam, 0 smoke of tires, 1 black soot */
	gfloat blue;                /* 1 is burnt oil */
	gfloat away;                /* for sorting */
} SmokePuff;

/* Puffs that lie together: @n of them from @first on. */
typedef struct
{
	gfloat low[3];              /* a box around all of them */
	gfloat high[3];
	gfloat radius;              /* the mean of theirs */
	guint  first;
	guint  n;
} SmokeGroup;

/* All of it in one picture; the items share it. */
typedef struct
{
	gint       held;
	gpointer   owner;           /* the component, kept alive */
	gpointer   draw;            /* what draws it, of the component */
	guint64    number;          /* no two are the same */
	guint      n_puffs;
	guint      n_groups;
	SmokePuff *puffs;           /* group by group */
	SmokeGroup groups[SMOKE_GROUPS];
} SmokeCloud;

/* What an item of the renderer has. */
typedef struct
{
	SmokeCloud *cloud;
	guint       group;
} SmokeItem;

typedef struct
{
	gint  cell[4];              /* its size, then where */
	guint index;
	guint group;
} SmokeKey;

static inline gint
smoke_compare (gconstpointer a,
               gconstpointer b)
{
	const SmokeKey *x = a;
	const SmokeKey *y = b;
	guint           i;

	for (i = 0; i < 4; i++)
		if (x->cell[i] != y->cell[i])
			return x->cell[i] < y->cell[i] ? -1 : 1;
	return x->index < y->index ? -1 : x->index > y->index;
}

static inline gint
smoke_compare_group (gconstpointer a,
                     gconstpointer b)
{
	const SmokeKey *x = a;
	const SmokeKey *y = b;

	if (x->group != y->group)
		return x->group < y->group ? -1 : 1;
	return x->index < y->index ? -1 : x->index > y->index;
}

/* The cells of the world that a puff may be in are 1 m wide for small ones, as they are
 * near the tires and the lamps, 2 m and 4 m for large ones. */
static inline guint
smoke_size (gfloat radius)
{
	return radius < 0.7f ? 0u : radius < 1.2f ? 1u : 2u;
}

/* Shares @n puffs out to groups by the cells they lie in, and puts them group by group
 * into @out.  When there are more cells than SMOKE_GROUPS, those with the fewest puffs go
 * to the nearest of the others.  The same puffs give the same groups.  Returns how many. */
static inline guint
smoke_share_out (const SmokePuff *in,
                 guint            n,
                 SmokePuff       *out,
                 SmokeGroup      *groups)
{
	g_autofree SmokeKey *keys = NULL;
	g_autofree guint    *begins = NULL;
	g_autofree guint    *becomes = NULL;
	guint                n_cells = 0, n_groups = 0, least = 1, i, k, g;

	if (n == 0)
		return 0;
	keys = g_new0 (SmokeKey, n);
	begins = g_new0 (guint, n + 1);
	becomes = g_new0 (guint, n);
	for (i = 0; i < n; i++)
	{
		const guint  size = smoke_size (in[i].radius);
		const gfloat wide = (gfloat) (1u << size);

		keys[i].index = i;
		keys[i].cell[0] = (gint) size;
		for (k = 0; k < 3; k++)
			keys[i].cell[k + 1] = (gint) CLAMP (floorf (in[i].place[k] / wide), -1e9f, 1e9f);
	}
	qsort (keys, n, sizeof *keys, smoke_compare);
	for (i = 0; i < n; i++)
		if (i == 0 || memcmp (keys[i].cell, keys[i - 1].cell, sizeof keys[i].cell) != 0)
			begins[n_cells++] = i;
	begins[n_cells] = n;

	/* the fewest puffs that a cell must have to stay by itself */
	for (;; least++)
	{
		guint stay = 0;

		for (i = 0; i < n_cells; i++)
			stay += begins[i + 1] - begins[i] >= least;
		if (stay <= SMOKE_GROUPS)
			break;
	}
	/* so many as large as each other that none of them would stay: the first ones do */
	memset (groups, 0, SMOKE_GROUPS * sizeof *groups);
	for (k = 0; k < 2; k++)
		for (i = 0; i < n_cells && n_groups < SMOKE_GROUPS; i++)
		{
			const guint has = begins[i + 1] - begins[i];

			if (k == 0 ? has >= least : has + 1 == least)
				becomes[i] = ++n_groups;
		}
	/* where those lie that stay: the middle of their first puff will do */
	for (i = 0; i < n_cells; i++)
		if (becomes[i] > 0)
			memcpy (groups[becomes[i] - 1].low, in[keys[begins[i]].index].place, 3 * sizeof (gfloat));
	for (i = 0; i < n_cells; i++)
	{
		g = becomes[i];
		if (g == 0)
		{
			const gfloat *here = in[keys[begins[i]].index].place;
			gfloat        best = G_MAXFLOAT;
			guint         j;

			g = 1;
			for (j = 0; j < n_groups; j++)
			{
				gfloat far = 0.0f;

				for (k = 0; k < 3; k++)
					far += (groups[j].low[k] - here[k]) * (groups[j].low[k] - here[k]);
				if (far < best)
				{
					best = far;
					g = j + 1;
				}
			}
		}
		for (k = begins[i]; k < begins[i + 1]; k++)
			keys[k].group = g - 1;
	}
	qsort (keys, n, sizeof *keys, smoke_compare_group);
	for (i = 0; i < n; i++)
	{
		SmokeGroup      *group = &groups[keys[i].group];
		const SmokePuff *puff = &in[keys[i].index];

		out[i] = *puff;
		if (group->n++ == 0)
			group->first = i;
		group->radius += (puff->radius - group->radius) / (gfloat) group->n;
		for (k = 0; k < 3; k++)
		{
			const gfloat low = puff->place[k] - puff->radius;
			const gfloat high = puff->place[k] + puff->radius;

			group->low[k] = group->n == 1 ? low : MIN (group->low[k], low);
			group->high[k] = group->n == 1 ? high : MAX (group->high[k], high);
		}
	}
	return n_groups;
}

/* The renderer sorts by the middle of a box.  What is half in a ball of smoke has the near
 * half of it before itself, so the box is made longer towards the eye until its middle is
 * where the smoke begins.  It still holds all of its puffs. */
static inline void
smoke_reach_out (SmokeGroup   *group,
                 const gfloat *eye)
{
	gfloat way[3], far = 0.0f, by;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		way[k] = eye[k] - 0.5f * (group->low[k] + group->high[k]);
		far += way[k] * way[k];
	}
	far = sqrtf (far);
	/* never beyond the eye */
	by = far > 0.0f ? MIN (group->radius / far, 0.9f) : 0.0f;
	for (k = 0; k < 3; k++)
		if (way[k] > 0.0f)
			group->high[k] += 2.0f * by * way[k];
		else
			group->low[k] += 2.0f * by * way[k];
}

G_END_DECLS
