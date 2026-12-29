/* lrg-flesh-skin.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Skin and what is worn over it go with the columns below: each place with up to four of
 * them, by how near they are.  All is told on the body as it was made, before bones bend it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../scene/lrg-texel-map-private.h"
#include "lrg-flesh-private.h"

/* by the distance of two columns: where a place still goes with the nearest one, and where
 * it no longer does */
#define ALL_OF_IT  (0.8f)
#define NONE_OF_IT (1.7f)

static gfloat
between (gfloat x)
{
	x = CLAMP (x, 0.0f, 1.0f);
	return x * x * (3.0f - 2.0f * x);
}

typedef struct
{
	LrgFlesh     *self;
	const gfloat *rest;
	gint16       *who;
	gfloat       *share;
} Binding;

static void
bind_range (gsize    first,
            gsize    last,
            gpointer data)
{
	const Binding *it = data;
	LrgFlesh      *self = it->self;
	const gfloat  *rest = it->rest;
	gint16        *who = it->who;
	gfloat        *share = it->share;
	guint          v, i, j, k;

	for (v = (guint) first; v < last; v++)
	{
		const gfloat *p = rest + 3 * v;
		gfloat        far[4] = { G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT, G_MAXFLOAT };
		gfloat        sum = 0.0f, all;

		for (j = 0; j < 4; j++)
		{
			who[4 * v + j] = -1;
			share[4 * v + j] = 0.0f;
		}
		for (i = 0; i < self->n; i++)
		{
			const FleshPad *pad = &self->pads[i];
			gfloat          d[3], along, r;

			for (k = 0; k < 3; k++)
				d[k] = p[k] - pad->rest[k];
			if (fabsf (d[0]) > 0.15f || fabsf (d[1]) > 0.15f || fabsf (d[2]) > 0.15f)
				continue;
			/* above and below it is as good as at it: clothes, folds */
			along = d[0] * pad->normal[0] + d[1] * pad->normal[1] + d[2] * pad->normal[2];
			r = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] - 0.75f * along * along;
			r = sqrtf (MAX (r, 0.0f)) / g_array_index (self->regions, FleshRegion, pad->region).spacing;
			for (j = 0; j < 4 && r >= far[j]; j++)
				;
			if (j == 4 || r > NONE_OF_IT)
				continue;
			for (k = 3; k > j; k--)
			{
				far[k] = far[k - 1];
				who[4 * v + k] = who[4 * v + k - 1];
			}
			far[j] = r;
			who[4 * v + j] = (gint16) i;
		}
		if (who[4 * v] < 0)
			continue;
		all = 1.0f - between ((far[0] - ALL_OF_IT) / (NONE_OF_IT - ALL_OF_IT));
		for (j = 0; j < 4; j++)
			if (who[4 * v + j] >= 0)
			{
				share[4 * v + j] = 1.0f / (far[j] * far[j] + 0.02f) * (1.0f - between ((far[j] - ALL_OF_IT) / (NONE_OF_IT - ALL_OF_IT)));
				sum += share[4 * v + j];
			}
		for (j = 0; j < 4; j++)
			share[4 * v + j] *= sum > 0.0f ? all / sum : 0.0f;
	}
}

void
_lrg_flesh_bind (LrgFlesh     *self,
                 const gfloat *rest,
                 guint         n,
                 gint16       *who,
                 gfloat       *share)
{
	Binding job = { self, rest, who, share };

	/* each place for itself: the same on any number of threads */
	_lrg_parallel_for (n, 1024, MIN (g_get_num_processors (), 8u), bind_range, &job);
}

void
_lrg_flesh_move (LrgFlesh     *self,
                 const gfloat *rest,
                 const gint16 *who,
                 const gfloat *share,
                 gfloat       *out,
                 guint         n,
                 gfloat        swell)
{
	guint v, j, k;

	for (v = 0; v < n; v++)
	{
		gfloat *q = out + 3 * v;

		q[0] = rest[3 * v];
		q[1] = rest[3 * v + 1];
		q[2] = rest[3 * v + 2];
		for (j = 0; j < 4 && who[4 * v + j] >= 0; j++)
		{
			const FleshPad *pad = &self->pads[who[4 * v + j]];
			const gfloat    s = share[4 * v + j];

			for (k = 0; k < 3; k++)
				q[k] += s * (pad->u[k] + swell * pad->swell * pad->normal[k]);
		}
		/* never beyond what presses it, near where it does */
		for (j = 0; j < 4 && who[4 * v + j] >= 0; j++)
		{
			const FleshPad *pad = &self->pads[who[4 * v + j]];
			gfloat          out_of;

			if (!pad->touches || share[4 * v + j] <= 0.0f)
				continue;
			if (pad->ball[3] > 0.0f)
			{
				/* on the side of the ball where the bone is */
				const gfloat d[3] = { q[0] - pad->ball[0], q[1] - pad->ball[1], q[2] - pad->ball[2] };
				const gfloat along = d[0] * pad->plane[0] + d[1] * pad->plane[1] + d[2] * pad->plane[2];
				const gfloat inside = pad->ball[3] * pad->ball[3] - (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);

				if (inside <= 0.0f)
					continue;
				out_of = -(sqrtf (along * along + inside) - along);
			}
			else
			{
				/* a plane there stands for what is round or has edges: less of it farther off */
				out_of = q[0] * pad->plane[0] + q[1] * pad->plane[1] + q[2] * pad->plane[2] - pad->plane[3];
				out_of *= between ((share[4 * v + j] - 0.05f) / 0.25f);
			}
			if (out_of >= 0.0f)
				continue;
			out_of = MAX (out_of, -0.05f);
			for (k = 0; k < 3; k++)
				q[k] -= out_of * pad->plane[k];
		}
	}
}

void
lrg_flesh_move_points (LrgFlesh     *self,
                       const gfloat *rest,
                       gfloat       *out_moved,
                       guint         n_floats,
                       gdouble       swell)
{
	const guint        n = n_floats / 3;
	g_autofree gint16 *who = NULL;
	g_autofree gfloat *share = NULL;

	g_return_if_fail (LRG_IS_FLESH (self));
	g_return_if_fail ((rest != NULL && out_moved != NULL) || n_floats == 0);
	if (n == 0)
		return;
	who = g_new (gint16, 4 * n);
	share = g_new (gfloat, 4 * n);
	_lrg_flesh_bind (self, rest, n, who, share);
	_lrg_flesh_move (self, rest, who, share, out_moved, n, isfinite (swell) ? (gfloat) swell : 0.0f);
}
