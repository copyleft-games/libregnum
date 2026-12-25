/* lrg-condition-exact.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The slow way to know what a thing has been through: every minute of the weather is
 * kept, and each spot goes through all of it in small steps of the plainest kind, in
 * double precision.  What LrgCondition does in one step is held against this.
 * Beside it, a made-up weather that is the same in every run.
 */

#pragma once

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define EXACT_HOUR 3600.0
#define EXACT_DAY  86400.0
#define EXACT_YEAR (365.25 * 86400.0)
#define EXACT_TICK 600.0          /* s, the weather changes this often */

static guint32
exact_random (guint32 *state)
{
	*state ^= *state << 13;
	*state ^= *state >> 17;
	*state ^= *state << 5;
	return *state;
}

/* @n changes of a weather with seasons, days, and showers on a third of the days. */
static LrgConditionWeather *
exact_weather (guint   n,
               guint32 seed)
{
	LrgConditionWeather *all = g_new0 (LrgConditionWeather, n);
	guint32              state = seed | 1;
	gdouble              rain = 0.0;
	guint                left = 0;
	guint                i;

	for (i = 0; i < n; i++)
	{
		const gdouble t = i * EXACT_TICK;
		const gdouble year = cos (2.0 * G_PI * t / EXACT_YEAR);
		const gdouble day = cos (2.0 * G_PI * (t / EXACT_DAY - 0.6));

		if (left > 0)
		{
			left--;
		}
		else if (exact_random (&state) % 400 == 0)
		{
			left = 1 + exact_random (&state) % 24;
			rain = (0.3 + (exact_random (&state) % 1000) / 1000.0 * 4.0) / 3600.0;
		}
		else
		{
			rain = 0.0;
		}
		lrg_condition_weather_init (&all[i]);
		all[i].temperature = 283.15 - 9.0 * year + 4.0 * day;
		all[i].humidity = CLAMP (0.74 + 0.06 * year - 0.14 * day + (rain > 0.0 ? 0.15 : 0.0), 0.0, 1.0);
		all[i].wind = 1.0 + (exact_random (&state) % 100) / 40.0;
		all[i].rain = rain;
	}
	return all;
}

/* The same weather as a place remembers it; from @from to @to. */
static void
exact_tell (LrgConditionHistory       *history,
            const LrgConditionWeather *all,
            guint                      from,
            guint                      to)
{
	guint i;

	for (i = from; i < to; i++)
		lrg_condition_history_set (history, i * EXACT_TICK, &all[i]);
}

typedef struct
{
	gdouble water;      /* kg/m2 */
	gdouble rust;       /* m */
	gdouble damp;       /* s */
	gdouble soaked;
	gdouble dripped;
	gdouble dried;
} ExactSpot;

/* What a full spot loses to that weather, kg/(m2 s). */
static gdouble
exact_drying (const LrgConditionWeather *weather)
{
	g_autoptr(LrgConditionHistory) history = lrg_condition_history_new (0.0);
	LrgConditionSpell              spell;

	lrg_condition_history_set (history, 0.0, weather);
	lrg_condition_history_sum (history, 0.0, 1.0, &spell);
	return spell.drying;
}

/* One spot through @n changes of the weather, @parts steps in each. */
static void
exact_spot (ExactSpot                 *spot,
            const LrgConditionTraits  *traits,
            const LrgConditionWeather *all,
            const gdouble             *drying,
            guint                      from,
            guint                      to,
            guint                      parts)
{
	const gdouble power = 0.523;                       /* ISO 9224, steel */
	const gdouble critical = traits->critical * traits->capacity;
	const gdouble dt = EXACT_TICK / parts;
	guint         i;
	guint         j;

	for (i = from; i < to; i++)
	{
		const gdouble  rain = all[i].rain * (1.0 - traits->refusal);
		const gdouble  dry = drying[i] * traits->sides;
		const gboolean humid = rain > 0.0 || (all[i].humidity > 0.8 && all[i].temperature > 273.15);

		for (j = 0; j < parts; j++)
		{
			const gdouble off = MIN (dry * MIN (1.0, spot->water / critical) * dt, spot->water);

			spot->water += rain * dt - off;
			spot->soaked += rain * dt;
			spot->dried += off;
			if (spot->water > traits->capacity)
			{
				spot->dripped += spot->water - traits->capacity;
				spot->water = traits->capacity;
			}
			if (humid || spot->water > 0.05 * critical)
				spot->damp += dt;
		}
	}
	/* d = A t^b with the time it was damp */
	spot->rust = traits->corrosion * pow (spot->damp / EXACT_YEAR, power);
}

/*
 * Water on a grid of @columns by @rows spots, the first row on top: by the same law
 * as the engine's (D = Dmax (W / C)^3 at the wetter side), with steps so small that
 * making them smaller changes nothing.
 */
static void
exact_grid (gdouble                  *water,
            guint                     columns,
            guint                     rows,
            gdouble                   size,
            const LrgConditionTraits *traits,
            gdouble                   drying,
            gdouble                   seconds,
            gdouble                   dt)
{
	const guint         n = columns * rows;
	const gdouble       critical = traits->critical * traits->capacity;
	const guint         steps = (guint) ceil (seconds / dt);
	g_autofree gdouble *next = g_new (gdouble, n);
	guint               step;
	guint               i;
	guint               k;

	dt = seconds / steps;
	for (step = 0; step < steps; step++)
	{
		memcpy (next, water, n * sizeof (gdouble));
		for (i = 0; i < n; i++)
			for (k = 0; k < 2; k++)
			{
				const guint   j = k == 0 ? i + 1 : i + columns;
				const gdouble full = MIN (MAX (water[i], j < n ? water[j] : 0.0) / traits->capacity, 1.0);
				gdouble       f;

				if ((k == 0 && (i + 1) % columns == 0) || j >= n)
					continue;
				f = traits->spread * full * full * full * (water[i] - water[j]) * dt / (size * size);
				next[i] -= f;
				next[j] += f;
			}
		for (i = 0; i < n; i++)
			water[i] = MAX (next[i] - drying * traits->sides * MIN (1.0, next[i] / critical) * dt, 0.0);
	}
}
