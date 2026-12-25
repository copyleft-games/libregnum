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

G_GNUC_UNUSED static guint32
exact_random (guint32 *state)
{
	*state ^= *state << 13;
	*state ^= *state >> 17;
	*state ^= *state << 5;
	return *state;
}

/* @n changes of a weather with seasons, days, and showers on a third of the days. */
G_GNUC_UNUSED static LrgConditionWeather *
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
G_GNUC_UNUSED static void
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
	gdouble water;      /* kg/m2 in it */
	gdouble film;       /* and on it */
	gdouble rust;       /* m */
	gdouble damp;       /* s */
	gdouble soaked;
	gdouble dripped;
	gdouble dried;
} ExactSpot;

/* What a full spot of a thing of @area loses to that weather, kg/(m2 s): between the two
 * widths that are kept, 0.5 m and 5 cm, by the power that joins them. */
G_GNUC_UNUSED static gdouble
exact_drying (const LrgConditionWeather *weather,
              gdouble                    area)
{
	g_autoptr(LrgConditionHistory) history = lrg_condition_history_new (0.0);
	LrgConditionSpell              spell;

	lrg_condition_history_set (history, 0.0, weather);
	lrg_condition_history_sum (history, 0.0, 1.0, &spell);
	if (!(spell.drying > 0.0f))
		return 0.0;
	return spell.drying * pow (spell.drying_small / spell.drying, log10 (0.5 / CLAMP (sqrt (area), 0.02, 3.0)));
}

/* One spot through @n changes of the weather, @parts steps in each. */
G_GNUC_UNUSED static void
exact_spot (ExactSpot                 *spot,
            const LrgConditionTraits  *traits,
            const LrgConditionWeather *all,
            const gdouble             *drying,
            guint                      from,
            guint                      to,
            guint                      parts)
{
	/* what lies deeper than 5 mm dries through what is above it */
	const gdouble critical = traits->critical * traits->capacity * MIN (1.0, 5e-3 / traits->thickness) + 0.3 * traits->film;
	const gdouble dt = EXACT_TICK / parts;
	guint         i;
	guint         j;

	for (i = from; i < to; i++)
	{
		const gdouble  rain = all[i].rain;
		const gdouble  dry = drying[i] * traits->sides;
		const gboolean thawed = all[i].temperature > 273.15;
		const gboolean humid = rain > 0.0 || all[i].humidity > 0.8;

		for (j = 0; j < parts; j++)
		{
			const gdouble room = MIN (sqrt (spot->water * spot->water + (thawed ? traits->uptake * traits->uptake * dt : 0.0)), traits->capacity) - spot->water;
			gdouble       off;
			gdouble       in;

			spot->film += rain * dt;
			spot->soaked += rain * dt;
			in = MIN (MAX (room, 0.0), spot->film);
			spot->water += in;
			spot->film -= in;
			if (spot->film > traits->film)
			{
				spot->dripped += spot->film - traits->film;
				spot->film = traits->film;
			}
			off = MIN (dry * MIN (1.0, MAX ((spot->water + spot->film) / critical, spot->film / (0.3 * traits->film))) * dt, spot->water + spot->film);
			spot->dried += off;
			in = MIN (off, spot->film);
			spot->film -= in;
			spot->water -= off - in;
			if (thawed && (humid || spot->water + spot->film > 0.05 * critical))
				spot->damp += dt;
		}
	}
	/* d = A t^b with the time it was damp (ISO 9224) */
	spot->rust = traits->corrosion * pow (spot->damp / EXACT_YEAR, traits->corrosion_power);
}

/*
 * Water on a grid of @columns by @rows spots, the first row on top: by the same law
 * as the engine's (D = Dmax (W / C)^3 at the wetter side, and sinking by D / climb), with steps so small that
 * making them smaller changes nothing.
 */
G_GNUC_UNUSED static void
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
	const gdouble       critical = traits->critical * traits->capacity + 0.3 * traits->film;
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
				if (k == 1 && traits->climb > 0.0)
					f += traits->spread * pow (water[i] / traits->capacity, 3.0) / traits->climb * water[i] * dt / size;
				next[i] -= f;
				next[j] += f;
			}
		for (i = 0; i < n; i++)
			water[i] = MAX (next[i] - drying * traits->sides * MIN (1.0, next[i] / critical) * dt, 0.0);
	}
}
