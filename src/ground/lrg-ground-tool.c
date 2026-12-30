/* lrg-ground-tool.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An edge that goes through the ground.
 *
 * What a blade pushes is never "on the blade": it lies in the columns ahead of it, slides
 * off to the sides by itself, and what slides back into the blade is pushed on again.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../core/lrg-detmath-private.h"
#include "lrg-ground-private.h"
#include "lrg-ground-tool.h"

#define SLICES   16u            /* places over the width where the force is worked out */
#define STEPS    48u            /* places ahead of each */
#define PLANES   18u            /* planes that are tried: least squares are flat, 1 % is enough */
#define METAL    (2.0 / 3.0)    /* soil slides on steel by this part of its own angle; usual */
#define THIN     0.02           /* m, how thick the edge itself is; a guess */
#define BODY     1.5            /* cells behind the face that the tool itself fills */
#define PILE     3.0            /* heights of the face: how far ahead pushed soil can come to lie */
#define LONGEST  32u            /* parts of one way */

/* Of slopes from 0.15 to 5: the plane along which soil breaks off */
static const gdouble planes[PLANES] = {
	0.15, 0.20, 0.25, 0.31, 0.38, 0.46, 0.55, 0.65, 0.77, 0.91, 1.08, 1.28, 1.52, 1.85, 2.3, 2.9, 3.8, 5.0
};

static gboolean
is_edge (const LrgGroundEdge *edge)
{
	return edge != NULL && isfinite (edge->at[0] + edge->at[1] + edge->at[2]) && isfinite (edge->tilt) &&
	       fabs (edge->ahead[0] * edge->ahead[0] + edge->ahead[1] * edge->ahead[1] - 1.0) < 1e-3 &&
	       edge->width > 0.0 && edge->height > 0.0 && isfinite (edge->width) && isfinite (edge->height) &&
	       edge->rake > 0.0 && edge->rake < G_PI;
}

/* The least that it takes to push @width m of soil with these @heights over the edge, every
 * @step m ahead.  Returns N along the face's way, @up gets how it is lifted. */
static gdouble
find_wedge (const gdouble *heights,
            gdouble        step,
            gdouble        width,
            gdouble        weight,
            gdouble        cohesion,
            gdouble        angle,
            gdouble        rake,
            gdouble       *up)
{
	const gdouble rub = rake + METAL * angle;
	const gdouble s = lrg_det_sin (rub);
	const gdouble c = lrg_det_cos (rub);
	const gdouble tan_angle = lrg_det_tan (angle);
	/* what lies on a face that leans back is carried along */
	const gdouble on_it = 0.5 * heights[0] * heights[0] * lrg_det_cos (rake) / lrg_det_sin (rake);
	gdouble       least = G_MAXDOUBLE;
	guint         i;
	guint         k;

	*up = 0.0;
	for (i = 0; i < PLANES; i++)
	{
		const gdouble t = planes[i];
		const gdouble under = 1.0 - t * tan_angle;
		gdouble       area = MAX (on_it, -0.25 * heights[0] * heights[0]);
		gdouble       end = 0.0;
		gdouble       lean;
		gdouble       all;
		gdouble       p;

		/* the plane would be so steep that nothing slides up on it */
		if (under < 0.05)
			break;
		for (k = 0; k + 1u < STEPS; k++)
		{
			const gdouble a = heights[k] - t * step * k;
			const gdouble b = heights[k + 1u] - t * step * (k + 1u);

			if (b <= 0.0)
			{
				const gdouble part = a / (a - b);

				area += 0.5 * a * part * step;
				end = (k + part) * step;
				break;
			}
			area += 0.5 * (a + b) * step;
			end = (k + 1u) * step;
		}
		/* the tangent of the plane's angle and that of friction together */
		lean = (t + tan_angle) / under;
		all = MAX (area, 0.0) * weight + cohesion * end * t;
		p = s + c * lean;
		if (p < 0.05)
			continue;
		p = (all * lean + cohesion * end) / p;
		if (p < least)
			least = p;
	}
	if (least == G_MAXDOUBLE)
		return 0.0;
	*up = -least * c * width;
	return least * s * width;
}

gboolean
lrg_ground_feel_edge (LrgGround           *self,
                      const LrgGroundEdge *edge,
                      LrgGroundHold       *out)
{
	gdouble cell;
	gdouble wide;
	gdouble gravity;
	guint   n;
	guint   i;
	guint   k;

	g_return_val_if_fail (LRG_IS_GROUND (self), FALSE);
	g_return_val_if_fail (edge != NULL && out != NULL, FALSE);
	memset (out, 0, sizeof *out);
	if (!is_edge (edge))
		return FALSE;
	cell = lrg_ground_get_cell (self);
	gravity = _lrg_ground_get_gravity (self);
	n = (guint) CLAMP (ceil (edge->width / cell), 1.0, (gdouble) SLICES);
	wide = edge->width / n;
	for (i = 0; i < n; i++)
	{
		/* to the right is (-ahead z, ahead x) */
		const gdouble aside = (i + 0.5) * wide - 0.5 * edge->width;
		const gdouble x = edge->at[0] - aside * edge->ahead[1];
		const gdouble z = edge->at[2] + aside * edge->ahead[0];
		const gdouble y = edge->at[1] + aside * edge->tilt;
		/* the face pushes on what is ahead of its body */
		const gdouble first = 0.5 * cell;
		const gdouble deep = MIN (lrg_ground_get_height (self, x + first * edge->ahead[0], z + first * edge->ahead[1]) - y, edge->height);
		const gdouble step = MAX (cell, deep / 8.0);
		gdouble       heights[STEPS];
		gdouble       tight;
		gdouble       up;
		LrgGroundSoil soil;
		guint         which;

		if (!(deep > 0.0))
			continue;
		which = _lrg_ground_get_soil_at_height (self, x + first * edge->ahead[0], z + first * edge->ahead[1], y, &tight);
		out->depth += deep / n;
		if (!_lrg_ground_get_cut (self, x + first * edge->ahead[0], z + first * edge->ahead[1], y, which, &soil))
		{
			/* the firm floor: it stops there */
			out->down = HUGE_VAL;
			out->back = HUGE_VAL;
			return TRUE;
		}
		heights[0] = deep;
		for (k = 1; k < STEPS; k++)
		{
			const gdouble along = first + k * step;

			heights[k] = lrg_ground_get_height (self, x + along * edge->ahead[0], z + along * edge->ahead[1]) - y;
			/* no plane goes on below that */
			if (heights[k] <= planes[0] * step * k)
				break;
		}
		for (k++; k < STEPS; k++)
			heights[k] = 0.0;
		out->back += find_wedge (heights, step, wide, tight * soil.density * gravity, _lrg_ground_soil_get_cohesion (&soil, tight * soil.density),
		                         soil.angle, edge->rake, &up);
		out->up += up;
		/* As a strip that is as wide as the edge is thick (Bekker).  It stands on the floor
		 * that it cut, not at the foot of what it pushes: only what is behind it too is
		 * what it has to be pressed through. */
		{
			const gdouble through = MIN (lrg_ground_get_height (self, x - first * edge->ahead[0], z - first * edge->ahead[1]) - y, deep);

			if (through > 0.0)
				out->down += (soil.k_c / THIN + soil.k_phi) * lrg_det_pow (through, soil.n) * THIN * wide;
		}
	}
	return out->depth > 0.0;
}

gdouble
lrg_ground_move_edge (LrgGround           *self,
                      const LrgGroundEdge *was,
                      const LrgGroundEdge *now,
                      gdouble              room,
                      LrgGroundCut        *out)
{
	LrgGroundCut cut;
	gdouble      way[3];
	gdouble      turn;
	gdouble      moved = 0.0;
	guint        n;
	guint        i;
	guint        k;

	memset (&cut, 0, sizeof cut);
	if (out != NULL)
		*out = cut;
	g_return_val_if_fail (LRG_IS_GROUND (self), 0.0);
	g_return_val_if_fail (was != NULL && now != NULL, 0.0);
	if (!is_edge (was) || !is_edge (now) || !(room >= 0.0))
		return 0.0;
	for (i = 0; i < 3u; i++)
		way[i] = now->at[i] - was->at[i];
	/* its ends go further than its middle when it turns */
	turn = 0.5 * now->width * (fabs (now->ahead[0] - was->ahead[0]) + fabs (now->ahead[1] - was->ahead[1]));
	n = (guint) CLAMP (ceil ((sqrt (way[0] * way[0] + way[2] * way[2]) + turn) / lrg_ground_get_cell (self)), 1.0, (gdouble) LONGEST);
	for (i = 1; i <= n; i++)
	{
		const gdouble u = (gdouble) i / n;
		LrgGroundEdge at = *now;
		gdouble       size;
		gdouble       ahead;

		for (k = 0; k < 3u; k++)
			at.at[k] = was->at[k] + u * way[k];
		at.ahead[0] = was->ahead[0] + u * (now->ahead[0] - was->ahead[0]);
		at.ahead[1] = was->ahead[1] + u * (now->ahead[1] - was->ahead[1]);
		size = sqrt (at.ahead[0] * at.ahead[0] + at.ahead[1] * at.ahead[1]);
		/* it was turned round: that is no way through the ground */
		if (size < 0.5)
			at = *now;
		else
		{
			at.ahead[0] /= size;
			at.ahead[1] /= size;
			at.tilt = was->tilt + u * (now->tilt - was->tilt);
		}
		ahead = (way[0] * at.ahead[0] + way[2] * at.ahead[1]) / n;
		if (ahead + turn / n < 0.0)
			continue;
		moved += _lrg_ground_shift (self, &at, MAX (ahead, 0.0) + turn / n + BODY * lrg_ground_get_cell (self),
		                            MAX (PILE * at.height, 2.0 * lrg_ground_get_cell (self)), room - cut.taken, &cut);
	}
	if (out != NULL)
		*out = cut;
	return moved;
}
