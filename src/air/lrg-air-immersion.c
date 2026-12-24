/* lrg-air-immersion.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Eight octaves with a gain each, as a base and a shelf of the first order
 * between every two of them.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-immersion-private.h"

#define GLIDE (0.03f)       /* s for the head to go under */

/* What a shelf between two octaves does at @f, in dB, for a step of @step dB. */
static gfloat
shelf_at (guint  shelf,
          gfloat step,
          gfloat f)
{
	const gfloat g = powf (10.0f, 0.05f * step);
	const gfloat pole = 62.5f * (gfloat) (1u << shelf) * (gfloat) G_SQRT2 * sqrtf (g);

	return 10.0f * log10f ((g * g * f * f + pole * pole) / (f * f + pole * pole));
}

void
_lrg_air_immersion_set (AirImmersion *self,
                        gfloat        share,
                        const gfloat *gains)
{
	gfloat goal[AIR_IMMERSION_BANDS];
	gfloat level[AIR_IMMERSION_BANDS];
	gfloat best[AIR_IMMERSION_BANDS] = { 0.0f };
	gfloat least = G_MAXFLOAT;
	guint  round;
	guint  i;
	guint  s;

	g_atomic_int_set (&self->share, share > 0.0f ? (gint) (MIN (share, 1.0f) * 1e4f) : 0);
	if (gains == NULL || memcmp (gains, self->asked, sizeof self->asked) == 0)
		return;
	for (i = 0; i < AIR_IMMERSION_BANDS; i++)
		if (!(gains[i] > 0.0f && gains[i] < 1e3f))
			return;
	memcpy (self->asked, gains, sizeof self->asked);
	for (i = 0; i < AIR_IMMERSION_BANDS; i++)
		goal[i] = level[i] = 20.0f * log10f (MAX (gains[i], 1e-5f));
	/* Shelves are not steep and reach into each other's octaves: what each has
	 * to do is found by looking at what they do together.  A narrow notch, such
	 * as the ear's at 4 kHz, is some dB deeper than they can make it; trying
	 * harder spoils the rest, so the best of the rounds counts. */
	for (round = 0; round < 8; round++)
	{
		gfloat found[AIR_IMMERSION_BANDS];
		gfloat off = 0.0f;

		for (i = 0; i < AIR_IMMERSION_BANDS; i++)
		{
			found[i] = level[0];
			for (s = 0; s < AIR_IMMERSION_SHELVES; s++)
				found[i] += shelf_at (s, level[s + 1u] - level[s], 62.5f * (gfloat) (1u << i));
			off += (found[i] - goal[i]) * (found[i] - goal[i]);
		}
		if (off < least)
		{
			least = off;
			memcpy (best, level, sizeof best);
		}
		for (i = 0; i < AIR_IMMERSION_BANDS; i++)
			level[i] = CLAMP (level[i] + 0.5f * (goal[i] - found[i]), goal[i] - 6.0f, goal[i] + 6.0f);
	}
	for (i = 0; i < AIR_IMMERSION_BANDS; i++)
		g_atomic_int_set (&self->gains[i], (gint) (100.0f * CLAMP (best[i], -200.0f, 100.0f)));
}

/* A shelf passes the lowest octave as it is and the highest with the gain; in
 * the middle, between two octaves, it has the root of it. */
static void
make_shelves (AirImmersion *self,
              guint         rate)
{
	gboolean same = self->rate == rate;
	guint    i;

	for (i = 0; i < AIR_IMMERSION_BANDS; i++)
	{
		const gint now = g_atomic_int_get (&self->gains[i]);

		same = same && now == self->known[i];
		self->known[i] = now;
	}
	if (same)
		return;
	self->rate = rate;
	self->base = powf (10.0f, (gfloat) self->known[0] / 2000.0f);
	for (i = 0; i < AIR_IMMERSION_SHELVES; i++)
	{
		const gfloat g = powf (10.0f, (gfloat) (self->known[i + 1u] - self->known[i]) / 2000.0f);
		const gfloat f = MIN (62.5f * (gfloat) (1u << i) * (gfloat) G_SQRT2 * sqrtf (g), 0.45f * (gfloat) rate);
		const gfloat w = tanf ((gfloat) G_PI * f / (gfloat) rate);

		/* (g s + w) / (s + w), s = (1 - z) / (1 + z) */
		self->b0[i] = (g + w) / (1.0f + w);
		self->b1[i] = (w - g) / (1.0f + w);
		self->a1[i] = (w - 1.0f) / (1.0f + w);
	}
}

void
_lrg_air_immersion_run (AirImmersion *self,
                        gfloat       *samples,
                        guint         n,
                        guint         channels,
                        guint         rate)
{
	const gfloat goal = (gfloat) g_atomic_int_get (&self->share) * 1e-4f;
	const gfloat step = 1.0f / (GLIDE * (gfloat) rate);
	guint        i;
	guint        c;
	guint        s;

	if (goal == 0.0f && self->wet == 0.0f)
		return;
	make_shelves (self, rate);
	for (i = 0; i < n; i++)
	{
		gfloat *at = &samples[i * channels];
		gfloat  v = 0.0f;

		/* Sound is four times as fast there: the ears hear it at once, and the
		 * head is no obstacle to it. */
		for (c = 0; c < channels; c++)
			v += at[c];
		v *= self->base / (gfloat) channels;
		for (s = 0; s < AIR_IMMERSION_SHELVES; s++)
		{
			const gfloat out = self->b0[s] * v + self->last[s];

			self->last[s] = self->b1[s] * v - self->a1[s] * out;
			v = out;
		}
		self->wet += CLAMP (goal - self->wet, -step, step);
		for (c = 0; c < channels; c++)
			at[c] += self->wet * (v - at[c]);
	}
	if (self->wet == 0.0f)
		for (s = 0; s < AIR_IMMERSION_SHELVES; s++)
			self->last[s] = 0.0f;
	/* what is too small to hear is slow to compute */
	for (s = 0; s < AIR_IMMERSION_SHELVES; s++)
		if (fabsf (self->last[s]) < 1e-20f)
			self->last[s] = 0.0f;
}
