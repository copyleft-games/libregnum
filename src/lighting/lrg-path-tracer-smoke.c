/* lrg-path-tracer-smoke.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Smoke of LrgAirSmoke for the path tracer: a copy of its cells, how much of
 * the light is left after a way through them, and where on a way light is
 * scattered.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-path-tracer-private.h"
#include "../air/lrg-air-smoke-private.h"

void
lrg_path_tracer_set_smoke (LrgPathTracer *self,
                           LrgAirSmoke   *smoke)
{
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f };
	PtSmoke            *s = NULL;

	g_return_if_fail (LRG_IS_PATH_TRACER (self));
	g_return_if_fail (smoke == NULL || LRG_IS_AIR_SMOKE (smoke));

	if (smoke != NULL)
	{
		gfloat hi[3];
		gsize  i;
		gsize  total;

		s = g_atomic_rc_box_new0 (PtSmoke);
		lrg_air_smoke_get_box (smoke, s->lo, hi, &s->h);
		memcpy (s->n, smoke->n, sizeof s->n);
		memcpy (s->tint, smoke->color, sizeof s->tint);
		s->cells = _lrg_air_smoke_picture (smoke, up);
		total = (gsize) s->n[0] * (gsize) s->n[1] * (gsize) s->n[2];
		for (i = 0; i < total; i++)
			s->most = MAX (s->most, s->cells[4u * i]);
	}
	_lrg_path_tracer_drop_smoke (self);
	if (s != NULL)
		_lrg_path_tracer_take_smoke (self, s);
}

static void
smoke_clear (gpointer data)
{
	g_free (((PtSmoke *) data)->cells);
}

void
_lrg_pt_smoke_unref (PtSmoke *self)
{
	g_atomic_rc_box_release_full (self, smoke_clear);
}

/* Where a ray is in the box: FALSE when it passes it. */
gboolean
_lrg_pt_smoke_range (const PtSmoke *self,
                     const gfloat  *o,
                     const gfloat  *d,
                     gfloat         t_max,
                     gfloat        *out_from,
                     gfloat        *out_to)
{
	gfloat from = 0.0f;
	gfloat to = t_max;
	guint  k;

	if (self->most <= 0.0f)
		return FALSE;
	for (k = 0; k < 3; k++)
	{
		gfloat hi = self->lo[k] + self->h * (gfloat) self->n[k];
		gfloat a;
		gfloat b;

		if (fabsf (d[k]) < 1e-9f)
		{
			if (o[k] < self->lo[k] || o[k] > hi)
				return FALSE;
			continue;
		}
		a = (self->lo[k] - o[k]) / d[k];
		b = (hi - o[k]) / d[k];
		from = MAX (from, MIN (a, b));
		to = MIN (to, MAX (a, b));
	}
	*out_from = from;
	*out_to = to;
	return from < to;
}

/* Extinction in 1/m at a point; @out_heat in K over the reference. */
gfloat
_lrg_pt_smoke_at (const PtSmoke *self,
                  const gfloat  *p,
                  gfloat        *out_heat)
{
	gint   c[3];
	gfloat t[3];
	gfloat sum = 0.0f;
	gfloat heat = 0.0f;
	guint  i;
	guint  k;

	for (k = 0; k < 3; k++)
	{
		gfloat q = CLAMP ((p[k] - self->lo[k]) / self->h - 0.5f, 0.0f, (gfloat) (self->n[k] - 1) - 1e-3f);

		c[k] = (gint) q;
		t[k] = q - (gfloat) c[k];
	}
	for (i = 0; i < 8; i++)
	{
		gfloat w = 1.0f;
		gsize  at;

		for (k = 0; k < 3; k++)
			w *= i >> k & 1u ? t[k] : 1.0f - t[k];
		at = (gsize) (c[0] + (gint) (i & 1u)) + (gsize) self->n[0]
		     * ((gsize) (c[1] + (gint) (i >> 1 & 1u)) + (gsize) self->n[1] * (gsize) (c[2] + (gint) (i >> 2)));
		sum += w * self->cells[4u * at];
		heat += w * self->cells[4u * at + 1u];
	}
	if (out_heat != NULL)
		*out_heat = heat;
	return sum;
}

/* The light that is left after a way. */
gfloat
_lrg_pt_smoke_left (const PtSmoke *self,
                    const gfloat  *o,
                    const gfloat  *d,
                    gfloat         t_max)
{
	gfloat from;
	gfloat to;
	gfloat step;
	gfloat sum = 0.0f;
	guint  n;
	guint  i;
	guint  k;

	if (!_lrg_pt_smoke_range (self, o, d, t_max, &from, &to))
		return 1.0f;
	n = CLAMP ((guint) ceilf ((to - from) / self->h), 1u, 512u);
	step = (to - from) / (gfloat) n;
	for (i = 0; i < n; i++)
	{
		gfloat p[3];

		for (k = 0; k < 3; k++)
			p[k] = o[k] + d[k] * (from + ((gfloat) i + 0.5f) * step);
		sum += _lrg_pt_smoke_at (self, p, NULL);
	}
	return expf (-sum * step);
}
