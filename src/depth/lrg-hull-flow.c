/* lrg-hull-flow.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What flows between the rooms of an LrgHull and the sea.
 *
 * A room has kilograms of water, kilograms of each gas and the energy of its
 * air; pressure and level follow.  In a step the pressures and levels at its end
 * are looked for that give just the flows that lead to them (Newton's method for
 * all rooms together), so a small pocket of air behind a large hole does not
 * swing.  What leaves one side comes in on the other as the same number,
 * whatever the search has found.
 *
 * The laws of the holes are those of LrgBond, and its ledger counts these rooms
 * (lrg-hull-component.c).  They are not vessels of it, for they tilt, and a crack
 * makes and unmakes ways in the middle of a step.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-gas-private.h"
#include "../bond/lrg-bond-private.h"
#include "../liquid/lrg-buoyancy.h"
#include "lrg-hull-private.h"

#define SLICES    6u
#define LONGEST   (1.0 / 60.0)     /* s of a step */
#define SHORTEST  1e-5
#define MOST      600u             /* steps in a call, for a few rooms */
#define ROUNDS    12u
#define CALM      2.0              /* Pa, below which flow is linear */

/* ==========================================================================
 * Rooms
 * ========================================================================== */

/* The air fills what the water leaves, and water gives in a little: p from
 *   C / p + W (1 - (p - p0) / K) = V. */
static gdouble
pressure_of (const HullRoom *room,
             gdouble         water,       /* m3 */
             gdouble         heat)        /* R T of all of it, J */
{
	gdouble a = water / HULL_SQUEEZE;
	gdouble b = room->volume - water * (1.0 + HULL_AIR / HULL_SQUEEZE);
	gdouble root = sqrt (b * b + 4.0 * a * heat);

	if (b >= 0.0)
		return b + root > 0.0 ? 2.0 * heat / (b + root) : 0.0;
	return (root - b) / (2.0 * a);
}

/* The height up to which the water stands in the tilted room. */
/* How much of a room is below one of its levels.  It is worked out when it is
 * first asked for, and again when the room has turned by a tenth of a degree. */
static const HullLevel *
level_at (HullRoom *room,
          guint     i)
{
	const gfloat       up[3] = { room->world[1], room->world[5], room->world[9] };
	HullLevel         *at = &room->table[i];
	LrgLiquidSubmerged wet;
	guint              k;

	if (fabsf (up[0] - room->up[0]) + fabsf (up[1] - room->up[1]) + fabsf (up[2] - room->up[2]) >= 0.002f)
	{
		memcpy (room->up, up, sizeof up);
		room->turned++;
	}
	if (at->turned == room->turned && at->turned > 0)
		return at;
	if (!lrg_liquid_submerge_shape (room->shape, room->world, (gfloat) (room->bottom + (room->top - room->bottom) * i / HULL_LEVELS), &wet)
	    || !(wet.total_volume > 0.0f))
	{
		memset (&wet, 0, sizeof wet);
		wet.total_volume = 1.0f;
		wet.volume = (gfloat) i / HULL_LEVELS;
	}
	at->turned = room->turned;
	at->share = i == 0 ? 0.0 : i == HULL_LEVELS ? 1.0 : CLAMP (wet.volume / wet.total_volume, 0.0, 1.0);
	at->plane = wet.waterplane;
	for (k = 0; k < 3; k++)
		at->center[k] = wet.volume > 0.0f ? wet.center[k] - room->world[12 + k] : (k == 1 ? room->bottom - room->world[13] : 0.0);
	return at;
}

static void
find_level (LrgHull  *self,
            HullRoom *room)
{
	const gdouble    share = CLAMP (1.0 - room->space / room->volume, 0.0, 1.0);
	const gdouble    high = room->top - room->bottom;
	const HullLevel *a;
	const HullLevel *b;
	gdouble          t;
	guint            low = 0;
	guint            top = HULL_LEVELS;
	guint            k;

	if (room->shape == NULL || share <= 1e-9)
	{
		room->level = room->bottom;
		room->plane = room->shape != NULL ? room->volume / MAX (high, 1e-3) : 1.0;
		return;
	}
	while (top - low > 1u)
	{
		const guint middle = (low + top) / 2u;

		if (level_at (room, middle)->share <= share)
			low = middle;
		else
			top = middle;
	}
	a = level_at (room, low);
	b = level_at (room, top);
	/* between two levels the surface changes evenly from one to the other */
	{
		const gdouble step = high / HULL_LEVELS;
		const gdouble want = share - a->share;
		const gdouble all = MAX (b->share - a->share, 1e-15);
		const gdouble sum = MAX (a->plane + b->plane, 1e-12);
		const gdouble p = 2.0 * a->plane / sum;
		const gdouble q = 1.0 - p;

		/* p t + q t^2 = want / all */
		t = fabs (q) < 1e-6 ? want / all : 2.0 * (want / all) / (p + sqrt (MAX (p * p + 4.0 * q * want / all, 0.0)) + 1e-15);
		t = CLAMP (t, 0.0, 1.0);
		room->level = room->bottom + step * (low + t);
	}
	room->plane = MAX (a->plane + t * (b->plane - a->plane), 1e-3 * room->volume / MAX (high, 1e-3));
	for (k = 0; k < 3; k++)
		room->center[k] = room->world[12 + k] + a->center[k] + t * (b->center[k] - a->center[k]);
	if (share > 1.0 - 1e-6)
		room->level = room->top;
}

void
_lrg_hull_room_settle (LrgHull  *self,
                       HullRoom *room,
                       gboolean  level)
{
	gfloat content[LRG_AIR_N_SPECIES];
	guint  i;

	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		content[i] = (gfloat) room->mass[i];
	_lrg_air_heat_capacity (content, 300.0, &room->r, &room->cv);
	room->temperature = room->cv > 1e-9 ? room->energy / room->cv : 283.15;
	room->pressure = pressure_of (room, room->water / self->density, room->r * room->temperature);
	room->space = room->pressure > 0.0 ? MIN (room->r * room->temperature / room->pressure, room->volume)
	                                   : MAX (room->volume - room->water / self->density, 0.0);
	if (level)
		find_level (self, room);
}

gdouble
_lrg_hull_side_pressure (LrgHull *self,
                         gint     index,
                         gdouble  y,
                         gdouble  smooth,
                         gdouble *out_wet)
{
	const HullRoom *room;
	gdouble         above;

	if (index < 0)
	{
		above = self->surface - y;
		if (out_wet != NULL)
			*out_wet = CLAMP (above / MAX (smooth, 1e-3) + 0.5, 0.0, 1.0);
		return MAX (lrg_sea_column_get_pressure (self->sea, MAX (above, 0.0)) + self->over, 0.0);
	}
	room = g_ptr_array_index (self->rooms, index);
	/* what is held up to a room that is dry is not in its water */
	above = room->shape != NULL && room->level > room->bottom ? MAX (room->level, room->bottom) - y : -1.0;
	if (out_wet != NULL)
		*out_wet = room->shape == NULL || room->level <= room->bottom ? 0.0
		           : room->level >= room->top ? 1.0 : CLAMP (above / MAX (smooth, 1e-3) + 0.5, 0.0, 1.0);
	return room->pressure + MAX (above, 0.0) * self->density * self->gravity;
}

/* ==========================================================================
 * Holes
 * ========================================================================== */

/* m3/s of water for a pressure difference above 0: an orifice, and the friction
 * in a crack before it.  @out_slope: m3/s for a pascal. */
static gdouble
water_through (LrgHull *self,
               gdouble  area,
               gdouble  thick,
               gdouble  drop,
               gdouble *out_slope)
{
	const gdouble k = self->density / (2.0 * self->discharge * self->discharge * area * area);

	return _lrg_bond_root (k, thick + sqrt (k * CALM), drop, out_slope);
}

/* kg/s of gas from @p at @rt = R T for a kg, to @to. */
static gdouble
gas_through (LrgHull *self,
             gdouble  area,
             gdouble  thick,
             gdouble  p,
             gdouble  to,
             gdouble  rt,
             gdouble  gamma,
             gdouble *out_slope)
{
	const gdouble drop = MAX (p - to, 0.0);
	gdouble       flow;

	*out_slope = 0.0;
	if (!(p > 0.0) || !(rt > 0.0))
		return 0.0;
	/* a crack lets air through some fifty times as easily as water */
	if (thick > 0.0)
		area = MIN (area, 50.0 * area / (1.0 + thick * area / 10.0));
	if (!(drop > 0.0))
	{
		*out_slope = self->discharge * area * sqrt (2.0 * p / (rt * CALM));
		return 0.0;
	}
	flow = self->discharge * area * _lrg_bond_nozzle (p, p / rt, gamma, drop) * sqrt (drop / (drop + CALM));
	*out_slope = to / p > pow (2.0 / (gamma + 1.0), gamma / (gamma - 1.0))
	             ? flow * (drop + 2.0 * CALM) / (2.0 * drop * (drop + CALM)) : flow / p;
	return flow;
}

/* What the air of one side is like. */
typedef struct
{
	gdouble rt;          /* J/kg */
	gdouble gamma;
	gdouble cv;          /* J/(kg K) */
	gdouble t;
} Gas;

static void
gas_of (LrgHull *self,
        gint     index,
        Gas     *out)
{
	const HullRoom *room = index >= 0 ? g_ptr_array_index (self->rooms, index) : NULL;
	gdouble         mass = 0.0;
	guint           i;

	out->rt = 287.0 * 283.15;
	out->gamma = 1.4;
	out->cv = 718.0;
	out->t = 283.15;
	if (room == NULL)
	{
		gdouble r;
		gdouble cv;

		if (!(self->outside.density > 0.0f))
			return;
		_lrg_air_heat_capacity (self->outside.content, 300.0, &r, &cv);
		out->t = self->outside.temperature;
		out->rt = r * out->t / self->outside.density;
		out->gamma = 1.0 + r / cv;
		out->cv = cv / self->outside.density;
		return;
	}
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		mass += room->mass[i];
	if (!(mass > 1e-12) || !(room->cv > 0.0))
	{
		out->rt = 0.0;
		return;
	}
	out->rt = room->r * room->temperature / mass;
	out->gamma = 1.0 + room->r / room->cv;
	out->cv = room->cv / mass;
	out->t = room->temperature;
}

/* ==========================================================================
 * A step
 * ========================================================================== */

/* a x = b, n <= 2 * HULL_ROOMS; b becomes x. */
static gboolean
solve (gdouble *a,
       gdouble *b,
       guint    n)
{
	guint i;
	guint j;
	guint k;

	for (i = 0; i < n; i++)
	{
		guint best = i;

		for (j = i + 1; j < n; j++)
			if (fabs (a[j * n + i]) > fabs (a[best * n + i]))
				best = j;
		if (!(fabs (a[best * n + i]) > 1e-300))
			return FALSE;
		if (best != i)
		{
			gdouble t = b[i];

			b[i] = b[best];
			b[best] = t;
			for (k = i; k < n; k++)
			{
				t = a[i * n + k];
				a[i * n + k] = a[best * n + k];
				a[best * n + k] = t;
			}
		}
		for (j = i + 1; j < n; j++)
		{
			const gdouble f = a[j * n + i] / a[i * n + i];

			if (f == 0.0)
				continue;
			for (k = i; k < n; k++)
				a[j * n + k] -= f * a[i * n + k];
			b[j] -= f * b[i];
		}
	}
	for (i = n; i > 0; i--)
	{
		for (k = i; k < n; k++)
			b[i - 1] -= a[(i - 1) * n + k] * b[k];
		b[i - 1] /= a[(i - 1) * n + i - 1];
		if (!isfinite (b[i - 1]))
			return FALSE;
	}
	return TRUE;
}

typedef struct
{
	gdouble *x;            /* per room: kg of water, then J (gamma R T m) of gas that came */
	gdouble *f;
	gdouble *jac;
	gdouble *slope;        /* per room: Pa for a kg, Pa for a J, m for a kg */
	Gas     *gas;          /* per room and the sea after them */
	guint    n;
	gdouble  dt;
} Search;

/* The pressure on one side of a slice when the step is over, the share of water
 * there, and what they change by for a kg of water and a J of gas. */
static gdouble
side_after (LrgHull      *self,
            const Search *s,
            gint          index,
            gdouble       y,
            gdouble       smooth,
            gdouble      *out_wet,
            gdouble      *out_by)
{
	const HullRoom *room;
	const gdouble  *slope;
	gdouble         p;
	gdouble         level;

	out_by[0] = out_by[1] = 0.0;
	if (index < 0)
		return _lrg_hull_side_pressure (self, index, y, smooth, out_wet);
	room = g_ptr_array_index (self->rooms, index);
	slope = &s->slope[3 * index];
	/* never below nothing: a search may look there */
	p = room->pressure + slope[0] * s->x[2 * index] + slope[1] * s->x[2 * index + 1];
	p = MAX (p, 0.05 * room->pressure);
	out_by[0] = slope[0];
	out_by[1] = slope[1];
	*out_wet = 0.0;
	if (room->shape == NULL)
		return p;
	level = MIN (room->level + slope[2] * s->x[2 * index], room->top);
	if (level <= room->bottom)
		return p;
	*out_wet = level >= room->top ? 1.0 : CLAMP ((level - y) / smooth + 0.5, 0.0, 1.0);
	if (level > y)
	{
		p += (level - y) * self->density * self->gravity;
		if (level < room->top)
			out_by[0] += slope[2] * self->density * self->gravity;
	}
	return p;
}

/* The flows of all links for what @s says, into the links (kg in the step) and
 * the equations. */
static void
look (LrgHull *self,
      Search  *s,
      gboolean equations)
{
	const guint n = 2u * s->n;
	guint       i;
	guint       k;

	if (equations)
	{
		memset (s->jac, 0, n * n * sizeof (gdouble));
		for (i = 0; i < n; i++)
		{
			s->f[i] = s->x[i];
			s->jac[i * n + i] = 1.0;
		}
	}
	for (i = 0; i < self->links->len; i++)
	{
		HullLink     *l = &g_array_index (self->links, HullLink, i);
		const guint   slices = l->extent > 0.05 ? SLICES : 1u;
		const gdouble tall = MAX (l->extent / slices, 0.02);
		const gdouble area = l->area / slices;

		l->water[0] = l->water[1] = l->gas[0] = l->gas[1] = 0.0;
		l->speed = 0.0;
		for (k = 0; k < slices; k++)
		{
			const gdouble y = l->y + l->extent * ((k + 0.5) / slices - 0.5);
			gdouble       wet[2];
			gdouble       by[2][2];
			gdouble       p[2];
			gdouble       flow[2] = { 0.0, 0.0 };       /* kg/s, J/s */
			gdouble       slope[2] = { 0.0, 0.0 };
			guint         from;
			gint          donor;
			gint          taker;
			const Gas    *gas;

			p[0] = side_after (self, s, l->a, y, tall, &wet[0], by[0]);
			p[1] = side_after (self, s, l->b, y, tall, &wet[1], by[1]);
			from = p[0] >= p[1] ? 0u : 1u;
			if (from == 1 && l->one_way)
				continue;
			donor = from == 0 ? l->a : l->b;
			taker = from == 0 ? l->b : l->a;
			if (wet[from] > 0.0 && !(taker >= 0 && ((HullRoom *) g_ptr_array_index (self->rooms, taker))->shape == NULL))
			{
				const gdouble q = water_through (self, area * wet[from], l->thick, p[from] - p[1 - from], &slope[0]);

				flow[0] = q * self->density;
				slope[0] *= self->density;
				l->water[from] += flow[0] * s->dt;
				l->speed = MAX (l->speed, sqrt (2.0 * (p[from] - p[1 - from]) / self->density));
			}
			gas = &s->gas[donor >= 0 ? (guint) donor : s->n];
			if (wet[from] < 1.0 && gas->rt > 0.0)
			{
				const gdouble m = gas_through (self, area * (1.0 - wet[from]), l->thick, p[from], p[1 - from], gas->rt, gas->gamma, &slope[1]);

				l->gas[from] += m * s->dt;
				flow[1] = m * gas->gamma * gas->rt;
				slope[1] *= gas->gamma * gas->rt;
			}
			if (!equations)
				continue;
			{
				const gint ends[2] = { donor, taker };
				guint      e;
				guint      q;
				guint      w;

				for (e = 0; e < 2; e++)
				{
					const gdouble sign = e == 0 ? 1.0 : -1.0;       /* what leaves the donor is missing there */

					if (ends[e] < 0)
						continue;
					for (q = 0; q < 2; q++)
					{
						const guint row = 2u * (guint) ends[e] + q;

						s->f[row] += sign * s->dt * flow[q];
						for (w = 0; w < 2; w++)
						{
							if (donor >= 0)
								s->jac[row * n + 2u * (guint) donor + w] += sign * s->dt * slope[q] * by[from][w];
							if (taker >= 0)
								s->jac[row * n + 2u * (guint) taker + w] -= sign * s->dt * slope[q] * by[1 - from][w];
						}
					}
				}
			}
		}
	}
}

/* Water that stands on air over a hole changes places with it, as in a bottle
 * that is held upside down: Epstein's flow for hatches (1988). */
static void
change_places (LrgHull *self,
               gdouble  dt)
{
	guint i;

	for (i = 0; i < self->links->len; i++)
	{
		HullLink     *l = &g_array_index (self->links, HullLink, i);
		const gdouble wide = sqrt (4.0 * l->area / G_PI);
		const guint   upper = l->up > 0.0 ? 1u : 0u;
		gdouble       wet[2];
		gdouble       p[2];
		gdouble       q;
		gint          low;
		Gas           gas;

		/* surface tension holds the water in a small one */
		if (l->up == 0.0 || l->one_way || wide < 0.01 || l->extent > 0.05)
			continue;
		p[0] = _lrg_hull_side_pressure (self, l->a, l->y, 0.02, &wet[0]);
		p[1] = _lrg_hull_side_pressure (self, l->b, l->y, 0.02, &wet[1]);
		if (wet[upper] < 1.0 || wet[1 - upper] > 0.0 || fabs (p[0] - p[1]) > self->density * self->gravity * wide)
			continue;
		low = upper == 0 ? l->b : l->a;
		gas_of (self, low, &gas);
		if (!(gas.rt > 0.0))
			continue;
		q = 0.055 * sqrt (2.0 * self->gravity * pow (wide, 5.0)) * dt;
		if (low >= 0)
			q = MIN (q, 0.2 * ((HullRoom *) g_ptr_array_index (self->rooms, low))->space);
		l->water[upper] += q * self->density;
		l->gas[1 - upper] += q * p[1 - upper] / gas.rt;
	}
}

/* Heavy air and light air change places through one opening, as they do between the rooms of
 * LrgAirGas: through a door that stands upright by Bernoulli on both sides of the height at
 * which the pressures are even, and through a hatch by Epstein's measurements (1988) while the
 * heavy air lies over the light. */
static void
mingle (LrgHull *self,
        gdouble  dt)
{
	guint i;
	guint k;

	for (i = 0; i < self->links->len; i++)
	{
		HullLink     *l = &g_array_index (self->links, HullLink, i);
		const guint   slices = l->extent > 0.05 ? SLICES : 1u;
		const gint    side[2] = { l->a, l->b };
		gdouble       dry = 0.0;
		gdouble       p[2];
		gdouble       rho[2];
		gdouble       less;
		gdouble       middle;
		gdouble       area;
		gdouble       scale;
		gdouble       q;
		Gas           gas[2];

		/* cracks and pinholes are too narrow for two ways */
		if (l->one_way || l->thick > 0.0 || l->area < 1e-3)
			continue;
		for (k = 0; k < slices; k++)
		{
			const gdouble y = l->y + l->extent * ((k + 0.5) / slices - 0.5);
			gdouble       wet[2];

			p[0] = _lrg_hull_side_pressure (self, l->a, y, 0.02, &wet[0]);
			p[1] = _lrg_hull_side_pressure (self, l->b, y, 0.02, &wet[1]);
			dry += (1.0 - MAX (wet[0], wet[1])) / slices;
		}
		if (!(dry > 0.05))
			continue;
		for (k = 0; k < 2; k++)
		{
			gas_of (self, side[k], &gas[k]);
			p[k] = _lrg_hull_side_pressure (self, side[k], l->y + 0.5 * l->extent, 0.02, NULL);
			rho[k] = gas[k].rt > 0.0 ? p[k] / gas[k].rt : 0.0;
		}
		if (!(rho[0] > 0.0) || !(rho[1] > 0.0))
			continue;
		less = fabs (rho[0] - rho[1]);
		middle = 0.5 * (rho[0] + rho[1]);
		area = l->area * dry;
		if (l->up != 0.0)
		{
			/* b over a, or a over b */
			const gdouble wide = sqrt (4.0 * area / G_PI);

			if ((l->up > 0.0 ? rho[1] - rho[0] : rho[0] - rho[1]) <= 0.0)
				continue;
			scale = 0.754 * 0.754 * self->gravity * less * pow (wide, 5.0) / (2.0 * area * area);
			q = 0.055 * sqrt (self->gravity * less / middle * pow (wide, 5.0));
		}
		else
		{
			const gdouble tall = l->extent > 0.05 ? l->extent * dry : sqrt (area);

			scale = 0.5 * self->gravity * less * tall;
			q = self->discharge / 3.0 * area * sqrt (self->gravity * less / middle * tall);
		}
		/* what streams one way leaves no room for the other */
		q *= MAX (1.0 - fabs (p[0] - p[1]) / MAX (scale, 1e-9), 0.0) * dt;
		for (k = 0; k < 2; k++)
			if (side[k] >= 0)
				q = MIN (q, 0.1 * ((HullRoom *) g_ptr_array_index (self->rooms, side[k]))->space);
		for (k = 0; k < 2; k++)
			l->gas[k] += q * rho[k];
	}
}

/* What came through the hole at @at in the hull, for the rooms around it. */
static void
breathe (LrgHull        *self,
         HullBreathKind  kind,
         const gfloat   *at,
         const gdouble  *mass,
         gdouble         energy)
{
	HullBreath *breath = &self->breaths[kind];
	gdouble     sum = 0.0;
	guint       k;

	for (k = 0; k < LRG_AIR_N_SPECIES; k++)
	{
		breath->mass[k] += mass[k];
		sum += mass[k];
	}
	breath->energy += energy;
	if (sum <= breath->most)
		return;
	breath->most = sum;
	_lrg_hull_to_world (self, at, breath->at);
}

/* A kilogram of the air over the sea. */
static void
air_outside (LrgHull *self,
             gdouble *out_share)
{
	LrgAirSample air = self->outside;
	guint        k;

	if (!(air.density > 0.0f))
		lrg_air_sample_init_standard (&air, HULL_AIR, 283.15, 0.5);
	for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		out_share[k] = air.content[k] / air.density;
}

/* What pumps take in this step; kg, and the room it goes to gets the same. */
static void
run_pumps (LrgHull *self,
           gdouble  dt,
           gdouble *water)             /* per room, what came by them */
{
	guint i;
	guint k;

	for (i = 0; i < self->pumps->len; i++)
	{
		HullPump *pump = g_ptr_array_index (self->pumps, i);
		const gint from = (gint) pump->from - 1;
		const gint to = (gint) pump->to - 1;
		gfloat     at[3];
		gdouble    wet;
		gdouble    p;
		gdouble    against;
		gdouble    q;

		if (!(pump->speed > 0.0) || from == to)
			continue;
		_lrg_hull_to_world (self, pump->at, at);
		p = _lrg_hull_side_pressure (self, from, at[1], 0.02, &wet);
		against = _lrg_hull_side_pressure (self, to, at[1], 0.02, NULL) - p;
		q = pump->speed * pump->most * sqrt (CLAMP (1.0 - against / pump->pressure, 0.0, 1.0));
		if (!pump->gas)
		{
			HullRoom *source = from >= 0 ? g_ptr_array_index (self->rooms, from) : NULL;
			HullRoom *goal = to >= 0 ? g_ptr_array_index (self->rooms, to) : NULL;

			if (goal != NULL && goal->shape == NULL)
				continue;
			q *= wet * self->density * dt;
			if (source != NULL)
				q = MIN (q, source->water + MIN (water[from], 0.0));
			/* and no more than half of what room there is */
			if (goal != NULL)
				q = MIN (q, 0.5 * goal->space * self->density);
			q = MAX (q, 0.0);
			if (source != NULL)
				water[from] -= q;
			else
				self->sea_water += q;
			if (goal != NULL)
				water[to] += q;
			else
				self->sea_water -= q;
			q /= self->density * dt;
		}
		else
		{
			HullRoom    *source = from >= 0 ? g_ptr_array_index (self->rooms, from) : NULL;
			HullRoom    *goal = to >= 0 ? g_ptr_array_index (self->rooms, to) : NULL;
			gdouble      moved[LRG_AIR_N_SPECIES] = { 0.0 };
			gdouble      share;
			Gas          gas;

			/* it breathes no water; what it presses in is cooled to the sea's warmth */
			if (wet > 0.5)
				continue;
			gas_of (self, from, &gas);
			if (source != NULL)
			{
				const gdouble heat = (source->cv + source->r) * source->temperature;

				share = source->space > 0.0 ? MIN (q * dt / source->space, 0.5) : 0.0;
				q = share * source->space / dt;
				for (k = 0; k < LRG_AIR_N_SPECIES; k++)
				{
					moved[k] = share * source->mass[k];
					source->mass[k] -= moved[k];
					if (goal != NULL)
						goal->mass[k] += moved[k];
					else
						self->sea_gas[k] += moved[k];
				}
				if (goal == NULL)
					breathe (self, at[1] < self->surface ? HULL_BREATH_BUBBLES : HULL_BREATH_OUT, pump->at, moved, share * heat);
				self->given += share * source->energy;
				source->energy -= share * source->energy;
			}
			else
			{
				const gdouble kg = gas.rt > 0.0 ? q * dt * p / gas.rt : 0.0;

				air_outside (self, moved);
				for (k = 0; k < LRG_AIR_N_SPECIES; k++)
				{
					moved[k] = goal != NULL ? moved[k] * kg : 0.0;
					if (goal != NULL)
						goal->mass[k] += moved[k];
					self->sea_gas[k] -= moved[k];
				}
				breathe (self, HULL_BREATH_IN, pump->at, moved, 0.0);
			}
			if (goal != NULL)
			{
				const gdouble t = goal->temperature;

				_lrg_hull_room_settle (self, goal, FALSE);
				self->given += goal->energy - goal->cv * t;
				goal->energy = goal->cv * t;
				_lrg_hull_room_settle (self, goal, FALSE);
			}
			if (source != NULL)
				_lrg_hull_room_settle (self, source, FALSE);
		}
		pump->rate = q;
		pump->power = q * MAX (against, 0.0);
	}
}

/* Gives what the links say to the rooms and the sea. */
static void
apply (LrgHull      *self,
       const Search *s,
       gdouble      *water,
       gdouble       dt)
{
	gdouble *out = g_newa (gdouble, 2 * MAX (s->n, 1u));
	gdouble *old = g_newa (gdouble, LRG_AIR_N_SPECIES * MAX (s->n, 1u));
	gdouble *total = g_newa (gdouble, MAX (s->n, 1u));
	gdouble *heat = g_newa (gdouble, MAX (s->n, 1u));
	guint    i;
	guint    k;
	guint    e;

	/* nobody gives more than there is */
	memset (out, 0, 2 * s->n * sizeof (gdouble));
	for (i = 0; i < self->links->len; i++)
	{
		const HullLink *l = &g_array_index (self->links, HullLink, i);

		if (l->a >= 0)
		{
			out[2 * l->a] += l->water[0];
			out[2 * l->a + 1] += l->gas[0];
		}
		if (l->b >= 0)
		{
			out[2 * l->b] += l->water[1];
			out[2 * l->b + 1] += l->gas[1];
		}
	}
	for (i = 0; i < s->n; i++)
	{
		HullRoom *room = g_ptr_array_index (self->rooms, i);

		total[i] = 0.0;
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		{
			old[i * LRG_AIR_N_SPECIES + k] = room->mass[k];
			total[i] += room->mass[k];
		}
		out[2 * i] = out[2 * i] > room->water + MIN (water[i], 0.0) ? MAX (room->water + MIN (water[i], 0.0), 0.0) / out[2 * i] : 1.0;
		{
			const gdouble leaves = MIN (out[2 * i + 1], 0.6 * total[i]);
			const gdouble part = total[i] > 1e-12 ? leaves / total[i] : 0.0;

			out[2 * i + 1] = out[2 * i + 1] > leaves ? leaves / out[2 * i + 1] : 1.0;
			/* J of a kg that leaves: what stays has pushed it out and grown without
			 * heat, so that nothing hangs on the length of the step */
			heat[i] = part <= 0.0 || !(room->cv > 0.0) ? 0.0
			          : part < 1e-6 ? (room->cv + room->r) * room->temperature / total[i]
			                        : room->energy * (1.0 - pow (1.0 - part, 1.0 + room->r / room->cv)) / leaves;
		}
	}
	for (i = 0; i < self->links->len; i++)
	{
		HullLink *l = &g_array_index (self->links, HullLink, i);

		for (e = 0; e < 2; e++)
		{
			const gint donor = e == 0 ? l->a : l->b;
			const gint taker = e == 0 ? l->b : l->a;
			HullRoom  *from = donor >= 0 ? g_ptr_array_index (self->rooms, donor) : NULL;
			HullRoom  *to = taker >= 0 ? g_ptr_array_index (self->rooms, taker) : NULL;

			if (donor >= 0)
			{
				l->water[e] *= out[2 * donor];
				l->gas[e] *= out[2 * donor + 1];
			}
			if (l->water[e] > 0.0)
			{
				if (from != NULL)
					water[donor] -= l->water[e];
				else
					self->sea_water += l->water[e];
				if (to != NULL)
					water[taker] += l->water[e];
				else
					self->sea_water -= l->water[e];
			}
			if (l->gas[e] > 0.0)
			{
				gdouble moved[LRG_AIR_N_SPECIES] = { 0.0 };
				gdouble joules;
				Gas     sea;

				if (from == NULL)
				{
					gas_of (self, -1, &sea);
					air_outside (self, moved);
				}
				for (k = 0; k < LRG_AIR_N_SPECIES; k++)
				{
					moved[k] = l->gas[e] * (from != NULL ? old[donor * LRG_AIR_N_SPECIES + k] / total[donor] : moved[k]);
					if (from != NULL)
						from->mass[k] = MAX (from->mass[k] - moved[k], 0.0);
					else
						self->sea_gas[k] -= moved[k];
					if (to != NULL)
						to->mass[k] += moved[k];
					else
						self->sea_gas[k] += moved[k];
				}
				joules = l->gas[e] * (from != NULL ? heat[donor] : sea.cv * sea.t + sea.rt);
				if (from == NULL)
					breathe (self, HULL_BREATH_IN, l->at, moved, 0.0);
				else if (to == NULL)
					breathe (self, l->y < self->surface ? HULL_BREATH_BUBBLES : HULL_BREATH_OUT, l->at, moved, joules);
				if (from != NULL)
					from->energy -= joules;
				else
					self->given -= joules;
				if (to != NULL)
					to->energy += joules;
				else
					self->given += joules;
			}
		}
	}
	for (i = 0; i < s->n; i++)
	{
		HullRoom     *room = g_ptr_array_index (self->rooms, i);
		const gdouble space = room->space;
		gdouble       next;
		gdouble       kept;
		gdouble       warm;

		/* the water presses the air together, or lets it grow, without heat */
		_lrg_hull_room_settle (self, room, FALSE);
		if (water[i] != 0.0 && room->r > 0.0 && space > 0.0)
		{
			const gdouble gamma = 1.0 + room->r / room->cv;
			guint         round;

			room->water = MAX (room->water + water[i], 0.0);
			kept = room->energy;
			/* the space after it hangs on the heat of it, a little */
			for (round = 0; round < 3; round++)
			{
				_lrg_hull_room_settle (self, room, FALSE);
				next = MAX (room->space, 1e-12);
				room->energy = kept * pow (space / next, gamma - 1.0);
				room->energy = MIN (room->energy, room->cv * 3000.0);
			}
			self->given += kept - room->energy;
		}
		else
			room->water = MAX (room->water + water[i], 0.0);
		/* and then takes on the warmth of walls and water */
		if (room->cv > 0.0)
		{
			LrgSeaState sea;

			lrg_sea_column_sample (self->sea, self->surface - 0.5 * (room->top + room->bottom), &sea);
			warm = (room->energy - room->cv * sea.temperature)
			       * (1.0 - exp (-self->wall_heat * 6.0 * pow (room->volume, 2.0 / 3.0) * dt / room->cv));
			room->energy -= warm;
			self->given += warm;
		}
		_lrg_hull_room_settle (self, room, TRUE);
	}
}

/* One step of @dt; how much of its air a room gains or loses at most, as a share
 * of its space or pressure, tells whether it was too long. */
static gdouble
find_flows (LrgHull *self,
            Search  *s,
            gdouble  dt)
{
	gdouble       worst = 0.0;
	guint         round;
	guint         i;

	s->dt = dt;
	for (i = 0; i < s->n; i++)
	{
		const HullRoom *room = g_ptr_array_index (self->rooms, i);
		const gdouble   gamma = room->cv > 0.0 ? 1.0 + room->r / room->cv : 1.4;
		const gdouble   p = MAX (room->pressure, 1.0);
		const gdouble   give = MAX (room->space, 1e-12) + gamma * p * room->water / (self->density * HULL_SQUEEZE);

		gas_of (self, (gint) i, &s->gas[i]);
		s->slope[3 * i] = gamma * p / (self->density * give);
		s->slope[3 * i + 1] = 1.0 / give;
		s->slope[3 * i + 2] = 1.0 / (self->density * MAX (room->plane, 1e-6));
		s->x[2 * i] = s->x[2 * i + 1] = 0.0;
	}
	gas_of (self, -1, &s->gas[s->n]);
	for (round = 0; round < ROUNDS; round++)
	{
		gdouble change = 0.0;

		look (self, s, TRUE);
		if (!solve (s->jac, s->f, 2u * s->n))
			break;
		for (i = 0; i < s->n; i++)
		{
			const HullRoom *room = g_ptr_array_index (self->rooms, i);
			const gdouble   dp = s->slope[3 * i] * s->f[2 * i] + s->slope[3 * i + 1] * s->f[2 * i + 1];
			/* a search that jumps from side to side takes half steps */
			const gdouble   hold = round > 5 ? 0.5 : 1.0;

			s->x[2 * i] -= hold * s->f[2 * i];
			s->x[2 * i + 1] -= hold * s->f[2 * i + 1];
			change = MAX (change, fabs (dp) / (room->pressure + 1000.0));
			change = MAX (change, fabs (s->f[2 * i]) * s->slope[3 * i + 2]);
		}
		if (change < 1e-6)
			break;
	}
	look (self, s, FALSE);
	for (i = 0; i < s->n; i++)
	{
		const HullRoom *room = g_ptr_array_index (self->rooms, i);

		/* a room that is as good as full may do what it likes */
		if (room->space < 1e-4 * room->volume && s->x[2 * i] > 0.0)
			continue;
		worst = MAX (worst, fabs (s->slope[3 * i] * s->x[2 * i] + s->slope[3 * i + 1] * s->x[2 * i + 1]) / (room->pressure + 1000.0));
		worst = MAX (worst, MAX (s->x[2 * i], 0.0) / (self->density * MAX (room->space, 1e-12)));
	}
	return worst;
}

void
_lrg_hull_flow (LrgHull *self,
                gdouble  dt)
{
	const guint n = self->rooms->len;
	Search      s;
	gdouble    *water;
	gdouble    *sums;
	gdouble     left = dt;
	gdouble     h = MIN (dt, LONGEST);
	guint       steps;
	guint       most;
	guint       i;

	if (n == 0 || !(dt > 0.0))
		return;
	/* many rooms cost the cube of their number each: a ship that is lost as a whole
	 * takes longer steps through its worst hundredth of a second */
	most = CLAMP (3000u / (n * n), 12u, MOST);
	s.n = n;
	s.x = g_new0 (gdouble, 2 * n + 2 * n + 4 * n * n + 3 * n + n);
	s.f = s.x + 2 * n;
	s.jac = s.f + 2 * n;
	s.slope = s.jac + 4 * n * n;
	water = s.slope + 3 * n;
	s.gas = g_new (Gas, n + 1);
	sums = g_new0 (gdouble, 4 * MAX (self->links->len, 1u));

	for (steps = 0; steps < most && left > 1e-12; steps++)
	{
		gdouble worst;

		h = MIN (h, left);
		/* so that the steps there may be are enough */
		h = MAX (h, MIN (left / (most - steps), left));
		worst = find_flows (self, &s, h);
		while (worst > 0.25 && h > SHORTEST && h * 0.5 * (most - steps) > left)
		{
			h *= MAX (0.2 / worst, 0.1);
			worst = find_flows (self, &s, h);
		}
		change_places (self, h);
		mingle (self, h);
		memset (water, 0, n * sizeof (gdouble));
		run_pumps (self, h, water);
		apply (self, &s, water, h);
		for (i = 0; i < self->links->len; i++)
		{
			const HullLink *l = &g_array_index (self->links, HullLink, i);

			sums[4 * i] += l->water[0];
			sums[4 * i + 1] += l->water[1];
			sums[4 * i + 2] += l->gas[0];
			sums[4 * i + 3] += l->gas[1];
		}
		left -= h;
		h = MIN (h * (worst < 0.1 ? 2.0 : 1.0), LONGEST);
	}
	for (i = 0; i < self->links->len; i++)
	{
		HullLink *l = &g_array_index (self->links, HullLink, i);

		l->water[0] = sums[4 * i];
		l->water[1] = sums[4 * i + 1];
		l->gas[0] = sums[4 * i + 2];
		l->gas[1] = sums[4 * i + 3];
	}
	g_free (sums);
	g_free (s.gas);
	g_free (s.x);
}
