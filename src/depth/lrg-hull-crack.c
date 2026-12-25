/* lrg-hull-crack.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How cracks grow, and how shells fall in.
 */

#include "config.h"

#include <math.h>

#include "lrg-hull-wall-private.h"

#define GAMMA 1.4

/* ==========================================================================
 * Cracks
 * ========================================================================== */

gdouble
lrg_hull_material_get_crack_size (const LrgHullMaterial *self,
                                  gdouble                stress)
{
	g_return_val_if_fail (self != NULL, 0.0);
	if (!(stress > 0.0) || !(self->toughness > 0.0))
		return G_MAXDOUBLE;
	return 2.0 / G_PI * pow (self->toughness / stress, 2.0);
}

gdouble
lrg_hull_material_get_crack_gap (const LrgHullMaterial *self,
                                 gdouble                stress,
                                 gdouble                length)
{
	g_return_val_if_fail (self != NULL, 0.0);
	return stress > 0.0 && length > 0.0 && self->modulus > 0.0 ? 2.0 * stress * length / self->modulus : 0.0;
}

gdouble
lrg_hull_material_grow_crack (const LrgHullMaterial *self,
                              gdouble                stress,
                              gdouble                length,
                              gdouble                seconds,
                              gdouble                longest,
                              gboolean              *out_runs)
{
	gdouble  critical;
	gdouble  a = 0.5 * length;
	gdouble  left = seconds;
	gboolean runs = FALSE;

	g_return_val_if_fail (self != NULL, length);
	critical = 0.5 * lrg_hull_material_get_crack_size (self, stress);
	if (length > 0.0 && length < longest && seconds > 0.0 && critical < 1e9 && isfinite (seconds))
	{
		if (a < critical && self->crack_creep > 0.0 && self->crack_exponent > 2.0)
		{
			/* da/dt = c (a / critical)^(n / 2) */
			const gdouble k = 0.5 * self->crack_exponent - 1.0;
			const gdouble was = pow (a / critical, -k);
			const gdouble rate = k * self->crack_creep / critical;
			const gdouble due = (was - 1.0) / rate;       /* until it runs */

			if (due > left)
			{
				a = critical * pow (was - rate * left, -1.0 / k);
				left = 0.0;
			}
			else
			{
				a = critical * 1.001;
				left -= due;
			}
		}
		if (a >= critical)
		{
			guint i;

			runs = TRUE;
			/* v (1 - critical / a): its sum over time, turned round by Newton */
			if (left > 0.0)
			{
				const gdouble start = MAX (a / critical, 1.001);
				const gdouble goal = self->crack_speed * left / critical + start + log (start - 1.0);
				gdouble       y = MAX (start + self->crack_speed * left / critical, start);

				for (i = 0; i < 12; i++)
					y = MAX (y - (y + log (y - 1.0) - goal) * (y - 1.0) / y, 1.0 + 0.5 * (y - 1.0));
				a = MAX (a, critical * y);
			}
		}
		a = MIN (a, 0.5 * longest);
	}
	if (out_runs != NULL)
		*out_runs = runs;
	return 2.0 * a;
}

/* ==========================================================================
 * Shells that fall in
 * ========================================================================== */

/* Folds take (n^2 - 1) / 2 of the square of their depth from the area of a ring
 * that keeps its length, at first; pieces of what shatters go in on all sides. */
gdouble
_lrg_hull_fold_share (guint   lobes,
                      gdouble x)
{
	x = CLAMP (x, 0.0, 1.0);
	if (lobes == 0)
		return 1.0 - pow (1.0 - x, 3.0);
	return 1.0 - pow (1.0 - x * x, 0.5 * (lobes * lobes - 1.0));
}

static gdouble
share_slope (guint   lobes,
             gdouble x)
{
	x = CLAMP (x, 0.0, 0.9999);
	if (lobes == 0)
		return 3.0 * (1.0 - x) * (1.0 - x);
	return (lobes * lobes - 1.0) * x * pow (1.0 - x * x, 0.5 * (lobes * lobes - 1.0) - 1.0);
}

gdouble
_lrg_hull_fold_begin (const LrgHullWall *self,
                      gdouble            off)
{
	return CLAMP (MAX (off, 0.5 * self->thickness) / self->radius, 1e-4, 0.2);
}

typedef struct
{
	guint   lobes;
	gdouble volume;
	gdouble still;       /* kg that move with the wall alone */
	gdouble water;       /* kg/m4: of the water that follows from all sides, rho / 4 pi C */
	gdouble push;        /* Pa */
	gdouble gas;         /* Pa in an empty shell of all its volume */
	gdouble radius;
} Folding;

static void
begin (const LrgHullWall *self,
       guint              lobes,
       gdouble            volume,
       gdouble            pressure,
       gdouble            density,
       Folding           *f)
{
	const gdouble r = self->radius;
	const gdouble t = self->thickness;
	const gdouble ball = cbrt (0.75 * volume / G_PI);
	const gdouble length = self->shape == LRG_HULL_CYLINDER ? self->width : 2.0 * r;
	const gdouble area = self->shape == LRG_HULL_CYLINDER ? 2.0 * G_PI * r * length : 4.0 * G_PI * r * r;
	gdouble       reach = ball;

	f->lobes = lobes;
	f->volume = volume;
	f->radius = r;
	f->push = pressure;
	if (lobes > 0)
	{
		/* water that swings to and fro round a ring, and the wall */
		f->still = 0.5 * area * (self->material.density * t + density * r / lobes) * (1.0 + 1.0 / (lobes * lobes));
		/* Kyriakides' pressure at which a fold runs along a tube */
		f->push -= MIN (10.7 * self->material.yield * pow (0.5 * t / r, 2.25), 0.9 * pressure);
	}
	else
		f->still = area * self->material.density * t;
	/* a long tube draws water from further than a ball: a spheroid as long */
	if (length > 2.2 * r)
	{
		const gdouble e = sqrt (1.0 - 4.0 * r * r / (length * length));

		reach = MAX (reach, 0.5 * length * e / atanh (e));
	}
	f->water = density / (4.0 * G_PI * reach);
}

static gdouble
mass_at (const Folding *f,
         gdouble        x)
{
	const gdouble g = f->volume * share_slope (f->lobes, x) / f->radius;

	/* the water has a shorter way to a ball that is small already */
	return f->still + f->water * g * g / (f->lobes == 0 ? MAX (1.0 - x, 0.01) : 1.0);
}

/* m/s2 of the wall. */
static gdouble
pull (const Folding *f,
      gdouble        x,
      gdouble        w)
{
	const gdouble g = f->volume * share_slope (f->lobes, x) / f->radius;
	const gdouble h = 1e-4;
	const gdouble slope = (mass_at (f, x + h) - mass_at (f, x - h)) / (2.0 * h * f->radius);
	const gdouble inside = f->gas * pow (MAX (1.0 - _lrg_hull_fold_share (f->lobes, x), 0.01), -GAMMA);

	return ((f->push - inside) * g - 0.5 * slope * w * w) / mass_at (f, x);
}

gboolean
_lrg_hull_fold_step (const LrgHullWall *self,
                     guint              lobes,
                     gdouble            volume,
                     gdouble            pressure,
                     gdouble            gas,
                     gdouble            density,
                     gdouble            dt,
                     HullFold          *fold,
                     gdouble           *out_used)
{
	Folding       f;
	const gdouble unit = self->radius * sqrt (density / MAX (pressure, 1.0));
	gdouble       w = fold->v * self->radius;
	gdouble       x = fold->x;
	gdouble       t = 0.0;
	gboolean      met = FALSE;
	guint         i;

	begin (self, lobes, volume, pressure, density, &f);
	f.gas = gas * pow (MAX (1.0 - _lrg_hull_fold_share (lobes, x), 0.01), GAMMA);
	for (i = 0; i < 4000u && t < dt; i++)
	{
		const gdouble h = MIN (MIN (0.01 * unit, 0.02 * self->radius * (1.02 - x) / MAX (fabs (w), 1e-9)), dt - t);
		const gdouble a = pull (&f, x, w);
		const gdouble half = x + 0.5 * h * w / self->radius;
		const gdouble w2 = w + 0.5 * h * a;

		w += h * pull (&f, half, w2);
		x += h * w2 / self->radius;
		t += h;
		if (!isfinite (w) || !isfinite (x))
		{
			x = 1.0;
			w = 0.0;
		}
		/* walls that meet, or air that is pressed together as hard as the water */
		if (x >= 0.97 || (w <= 0.0 && _lrg_hull_fold_share (lobes, x) > 0.5))
		{
			met = TRUE;
			break;
		}
		if (w < 0.0 && x < fold->x)
		{
			x = fold->x;
			w = 0.0;
			break;
		}
	}
	fold->x = x;
	fold->v = met ? 0.0 : w / self->radius;
	if (out_used != NULL)
		*out_used = MIN (t, dt);
	return met;
}

gdouble
lrg_hull_wall_get_collapse_time (const LrgHullWall *self,
                                 gdouble            pressure,
                                 gdouble            gas,
                                 gdouble            density,
                                 gdouble           *out_seen,
                                 gdouble           *out_speed)
{
	LrgHullStrength s;
	HullFold        fold = { 0.0, 0.0 };
	gdouble         volume;
	gdouble         time = 0.0;
	gdouble         seen = -1.0;
	gdouble         speed = 0.0;
	gdouble         h;
	gboolean        met = FALSE;
	guint           i;

	g_return_val_if_fail (self != NULL, 0.0);
	if (out_seen != NULL)
		*out_seen = 0.0;
	if (out_speed != NULL)
		*out_speed = 0.0;
	if ((self->shape != LRG_HULL_CYLINDER && self->shape != LRG_HULL_SPHERE) || !lrg_hull_wall_get_strength (self, &s)
	    || !(pressure > 0.0 && pressure < 1e12) || !(gas >= 0.0 && gas < 0.9 * pressure) || !(density > 0.0 && density < 1e6))
		return 0.0;
	volume = self->shape == LRG_HULL_CYLINDER ? G_PI * self->radius * self->radius * self->width : 4.0 / 3.0 * G_PI * pow (self->radius, 3.0);
	fold.x = _lrg_hull_fold_begin (self, self->out_of_round);
	h = 0.02 * self->radius * sqrt (density / pressure);
	for (i = 0; i < 4000u && !met; i++)
	{
		const gdouble inside = gas * pow (MAX (1.0 - _lrg_hull_fold_share (s.lobes, fold.x), 0.01), -GAMMA);
		gdouble       used;

		met = _lrg_hull_fold_step (self, s.lobes, volume, pressure, inside, density, h, &fold, &used);
		speed = MAX (speed, fold.v * self->radius);
		if (seen < 0.0 && fold.v * self->radius > 1.0)
			seen = time;
		time += used;
	}
	if (!met)
		return 0.0;
	if (out_seen != NULL)
		*out_seen = seen >= 0.0 ? time - seen : 0.0;
	if (out_speed != NULL)
		*out_speed = speed;
	return time;
}
