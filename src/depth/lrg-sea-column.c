/* lrg-sea-column.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSeaColumn.
 */

#include "config.h"

#include <math.h>

#include "lrg-sea-column.h"

#define STEP   10.0          /* m between entries */
#define LEVELS 1201u         /* to 12 km */

struct _LrgSeaColumn
{
	gint        refs;
	gdouble     gravity;
	LrgSeaState level[LEVELS];
};

G_DEFINE_BOXED_TYPE (LrgSeaState, lrg_sea_state, lrg_sea_state_copy, lrg_sea_state_free)
G_DEFINE_BOXED_TYPE (LrgSeaColumn, lrg_sea_column, lrg_sea_column_ref, lrg_sea_column_unref)

LrgSeaState *
lrg_sea_state_copy (const LrgSeaState *self)
{
	return self != NULL ? g_memdup2 (self, sizeof *self) : NULL;
}

void
lrg_sea_state_free (LrgSeaState *self)
{
	g_free (self);
}

#define ZERO   273.15        /* K, where degrees Celsius begin: the formulas are in those */

/* Into the limits of the formulas; what is no number is @otherwise. */
static gdouble
within (gdouble value,
        gdouble least,
        gdouble most,
        gdouble otherwise)
{
	return isnan (value) ? otherwise : CLAMP (value, least, most);
}

/* Fofonoff and Millard 1983, equations 13 to 19; bars and degrees of 1968,
 * which are 1.00024 of those of today. */
gdouble
lrg_sea_water_density (gdouble salinity,
                       gdouble temperature,
                       gdouble pressure)
{
	const gdouble s = within (salinity, 0.0, 42.0, 35.0);
	const gdouble t = within (temperature - ZERO, -2.0, 40.0, 10.0);
	const gdouble p = within (pressure, 0.0, 1.2e8, 0.0) * 1e-5;
	const gdouble r = sqrt (s);
	const gdouble pure = 999.842594 + t * (6.793952e-2 + t * (-9.095290e-3 + t * (1.001685e-4 + t * (-1.120083e-6 + t * 6.536332e-9))));
	const gdouble top = pure + s * (0.824493 + t * (-4.0899e-3 + t * (7.6438e-5 + t * (-8.2467e-7 + t * 5.3875e-9))))
	                    + s * r * (-5.72466e-3 + t * (1.0227e-4 - t * 1.6546e-6)) + 4.8314e-4 * s * s;
	const gdouble kw = 19652.21 + t * (148.4206 + t * (-2.327105 + t * (1.360477e-2 - t * 5.155288e-5)));
	const gdouble k0 = kw + s * (54.6746 + t * (-0.603459 + t * (1.09987e-2 - t * 6.1670e-5)))
	                   + s * r * (7.944e-2 + t * (1.6483e-2 - t * 5.3009e-4));
	const gdouble a = 3.239908 + t * (1.43713e-3 + t * (1.16092e-4 - t * 5.77905e-7))
	                  + s * (2.2838e-3 + t * (-1.0981e-5 - t * 1.6078e-6)) + 1.91075e-4 * s * r;
	const gdouble b = 8.50935e-5 + t * (-6.12293e-6 + t * 5.2787e-8) + s * (-9.9348e-7 + t * (2.0816e-8 + t * 9.1697e-10));

	return top / (1.0 - p / (k0 + p * (a + p * b)));
}

gdouble
lrg_sea_water_sound_speed (gdouble salinity,
                           gdouble temperature,
                           gdouble pressure)
{
	const gdouble s = within (salinity, 0.0, 42.0, 35.0);
	const gdouble t = within (temperature - ZERO, -2.0, 40.0, 10.0);
	const gdouble p = within (pressure, 0.0, 1.2e8, 0.0) * 1e-5;
	const gdouble d = 1.727e-3 - 7.9836e-6 * p;
	const gdouble b = -1.922e-2 - 4.42e-5 * t + (7.3637e-5 + 1.7945e-7 * t) * p;
	const gdouble a3 = (-3.389e-13 * t + 6.649e-12) * t + 1.100e-10;
	const gdouble a2 = ((7.988e-12 * t - 1.6002e-10) * t + 9.1041e-9) * t - 3.9064e-7;
	const gdouble a1 = (((-2.0122e-10 * t + 1.0507e-8) * t - 6.4885e-8) * t - 1.2580e-5) * t + 9.4742e-5;
	const gdouble a0 = (((-3.21e-8 * t + 2.006e-6) * t + 7.164e-5) * t - 1.262e-2) * t + 1.389;
	const gdouble c3 = (-2.3643e-12 * t + 3.8504e-10) * t - 9.7729e-9;
	const gdouble c2 = (((1.0405e-12 * t - 2.5335e-10) * t + 2.5974e-8) * t - 1.7107e-6) * t + 3.1260e-5;
	const gdouble c1 = (((-6.1185e-10 * t + 1.3621e-7) * t - 8.1788e-6) * t + 6.8982e-4) * t + 0.153563;
	const gdouble c0 = ((((3.1464e-9 * t - 1.47800e-6) * t + 3.3420e-4) * t - 5.80852e-2) * t + 5.03711) * t + 1402.388;

	return ((c3 * p + c2) * p + c1) * p + c0
	       + s * (((a3 * p + a2) * p + a1) * p + a0 + b * sqrt (s) + d * s);
}

LrgSeaColumn *
lrg_sea_column_new (gdouble salinity,
                    gdouble surface,
                    gdouble deep,
                    gdouble thermocline,
                    gdouble air_pressure,
                    gdouble gravity)
{
	LrgSeaColumn *self = g_new0 (LrgSeaColumn, 1);
	const gdouble s = within (salinity, 0.0, 42.0, 35.0);
	const gdouble warm = within (surface, ZERO - 2.0, ZERO + 40.0, ZERO + 10.0);
	const gdouble cold = within (deep, ZERO - 2.0, ZERO + 40.0, ZERO + 4.0);
	const gdouble way = within (thermocline, 0.0, 1e5, 0.0);
	const gdouble air = within (air_pressure, 0.0, 1e8, 101325.0);
	gdouble       p = 0.0;
	guint         i;

	self->refs = 1;
	self->gravity = within (gravity, 0.0, 1000.0, 9.81);
	for (i = 0; i < LEVELS; i++)
	{
		LrgSeaState  *l = &self->level[i];
		const gdouble t = cold + (warm - cold) * (way > 0.0 ? exp (-STEP * i / way) : 0.0);

		if (i > 0)
		{
			/* half with the density above, half with that here */
			const gdouble above = l[-1].density;
			gdouble       next = p + STEP * self->gravity * above;

			next = p + 0.5 * STEP * self->gravity * (above + lrg_sea_water_density (s, t, next));
			p = p + 0.5 * STEP * self->gravity * (above + lrg_sea_water_density (s, t, next));
		}
		l->pressure = air + p;
		l->density = lrg_sea_water_density (s, t, p);
		l->temperature = t;
		l->salinity = s;
		l->sound_speed = lrg_sea_water_sound_speed (s, t, p);
	}
	return self;
}

LrgSeaColumn *
lrg_sea_column_ref (LrgSeaColumn *self)
{
	g_return_val_if_fail (self != NULL, NULL);
	g_atomic_int_inc (&self->refs);
	return self;
}

void
lrg_sea_column_unref (LrgSeaColumn *self)
{
	g_return_if_fail (self != NULL);
	if (g_atomic_int_dec_and_test (&self->refs))
		g_free (self);
}

void
lrg_sea_column_sample (LrgSeaColumn *self,
                       gdouble       depth,
                       LrgSeaState  *out)
{
	const gdouble      at = within (depth, 0.0, 1e7, 0.0) / STEP;
	const guint        i = (guint) MIN (at, LEVELS - 2.0);
	const gdouble      f = MIN (at - i, 1.0);
	const LrgSeaState *a;

	g_return_if_fail (self != NULL && out != NULL);
	a = &self->level[i];
	out->density = a[0].density + f * (a[1].density - a[0].density);
	/* the weight of what is above in this layer, of its mean density */
	out->pressure = a[0].pressure + STEP * (at - i) * self->gravity * 0.5 * (a[0].density + out->density);
	out->temperature = a[0].temperature + f * (a[1].temperature - a[0].temperature);
	out->salinity = a[0].salinity;
	out->sound_speed = a[0].sound_speed + f * (a[1].sound_speed - a[0].sound_speed);
}

gdouble
lrg_sea_column_get_pressure (LrgSeaColumn *self,
                             gdouble       depth)
{
	LrgSeaState s;

	g_return_val_if_fail (self != NULL, 0.0);
	lrg_sea_column_sample (self, depth, &s);
	return s.pressure;
}

gdouble
lrg_sea_column_get_depth (LrgSeaColumn *self,
                          gdouble       pressure)
{
	const LrgSeaState *l;
	guint              low = 0;
	guint              high = LEVELS - 1u;
	gdouble            depth;

	g_return_val_if_fail (self != NULL, 0.0);
	l = self->level;
	if (!(pressure > l[0].pressure) || !(self->gravity > 0.0))
		return 0.0;
	while (high - low > 1u)
	{
		const guint middle = (low + high) / 2u;

		if (l[middle].pressure <= pressure)
			low = middle;
		else
			high = middle;
	}
	depth = (pressure - l[low].pressure) / (self->gravity * l[low].density);
	depth = (pressure - l[low].pressure) / (self->gravity * (l[low].density + 0.5 * MIN (depth / STEP, 1.0) * (l[low + 1u].density - l[low].density)));
	return STEP * low + MIN (depth, 1e7);
}
