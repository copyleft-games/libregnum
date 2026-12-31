/* lrg-flame-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>

#include "../air/lrg-air-pulse.h"
#include "../audio/lrg-audio-dsp-private.h"
#include "lrg-flame-sound.h"

#define RATE    ((gdouble) LRG_AIR_PULSE_RATE)
#define PIECE   (0.5)          /* s */
#define SHARE   (2.0e-10)      /* of the heat that is heard */
#define AIR_Z   (413.0)        /* Pa s/m */

static gdouble
noise (guint64 *rng)
{
	return 2.0 * lrg_dsp_rng_unit (rng) - 1.0;
}

gfloat *
lrg_flame_sound_make_roar (gdouble  watts,
                           gdouble  width,
                           guint64  seed,
                           guint   *out_length)
{
	const guint   n = (guint) (PIECE * RATE);
	/* its power goes out on a ball of 1 m */
	const gdouble loud = sqrt (AIR_Z * SHARE * CLAMP (watts, 0.0, 1e11) / (4.0 * G_PI));
	/* where the roar has its middle: lower for a wide fire (a guess) */
	const gdouble middle = CLAMP (170.0 / sqrt (CLAMP (width, 0.02, 100.0)), 25.0, 700.0);
	const gdouble slow = 1.0 - exp (-2.0 * G_PI * middle / RATE);
	const gdouble floor_ = 1.0 - exp (-2.0 * G_PI * 0.35 * middle / RATE);
	const gdouble gust = 1.0 - exp (-2.0 * G_PI * 6.0 / RATE);
	gfloat       *out = g_new0 (gfloat, n);
	guint64       rng = seed * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15) + 0x666c616d65ull;
	gdouble       a = 0.0, b = 0.0, c = 0.0, flutter = 0.0, sum = 0.0;
	guint         i;

	g_return_val_if_fail (out_length != NULL, out);
	*out_length = n;
	/* it runs in first, so that a piece does not begin with silence */
	for (i = 0; i < n + 4800u; i++)
	{
		const gdouble white = noise (&rng);
		gdouble       v;

		a += slow * (white - a);
		b += slow * (a - b);
		c += floor_ * (b - c);
		flutter += gust * (noise (&rng) - flutter);
		/* some hiss of thin flames above it */
		v = (b - c) * (1.0 + 14.0 * flutter) + 0.012 * (white - a);
		if (i < 4800u)
			continue;
		sum += v * v;
		out[i - 4800u] = (gfloat) v;
	}
	sum = sum > 0.0 ? loud / sqrt (sum / n) : 0.0;
	for (i = 0; i < n; i++)
		/* the roots of two of these, a half apart, add up to one power */
		out[i] *= (gfloat) (sum * sin (G_PI * ((gdouble) i + 0.5) / n));
	return out;
}

gfloat *
lrg_flame_sound_make_crack (gdouble  strength,
                            guint64  seed,
                            guint   *out_length)
{
	guint64       rng = seed * G_GUINT64_CONSTANT (0x9e3779b97f4a7c15) + 0x637261636bull;
	const gdouble much = CLAMP (strength, 0.0, 1.0);
	/* a tick of some tenths of a millisecond, a bang of some more, and the wood rings after it */
	const gdouble lasts = 0.0003 + 0.0022 * much * lrg_dsp_rng_unit (&rng);
	const gdouble rings = 900.0 + 3800.0 * lrg_dsp_rng_unit (&rng) * (1.0 - 0.6 * much);
	const gdouble dies = 0.0018 + 0.009 * much;
	const gdouble peak = 0.04 * pow (60.0, much);
	const guint   n = (guint) (RATE * (0.004 + 7.0 * dies));
	gfloat       *out = g_new0 (gfloat, n);
	gdouble       low = 0.0;
	guint         i;

	g_return_val_if_fail (out_length != NULL, out);
	*out_length = n;
	for (i = 0; i < n; i++)
	{
		const gdouble t = i / RATE;
		const gdouble white = noise (&rng);

		low += 0.35 * (white - low);
		out[i] = (gfloat) (peak * (exp (-t / lasts) * (0.6 * white + 0.7 * low) + 0.33 * exp (-t / dies) * sin (2.0 * G_PI * rings * t) * (0.8 + 0.4 * low)));
	}
	/* no step at its end */
	for (i = 0; i < MIN (n, 48u); i++)
		out[n - 1u - i] *= (gfloat) i / 48.0f;
	return out;
}

gdouble
lrg_flame_sound_get_cracks (LrgFlameKind kind,
                            gdouble      watts)
{
	const gdouble kilowatts = MAX (watts, 0.0) * 1e-3;

	/* guesses, by the sound of camp fires */
	if (kind == LRG_FLAME_KIND_WOOD)
		return MIN (0.75 * pow (kilowatts, 0.55), 40.0);
	if (kind == LRG_FLAME_KIND_DAMP_WOOD)
		return MIN (1.2 * pow (kilowatts, 0.55), 60.0);
	if (kind == LRG_FLAME_KIND_PLASTIC || kind == LRG_FLAME_KIND_RUBBER)
		return MIN (0.10 * pow (kilowatts, 0.5), 6.0);
	return 0.0;
}
