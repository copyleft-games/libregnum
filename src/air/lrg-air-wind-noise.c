/* lrg-air-wind-noise.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * White noise through poles and zeros that fall by f^(-5/6), which is what
 * the -6.67 lg f of a third of an octave is for its pressure, and a low-pass at
 * V / 3 D, above which the swirls are smaller than what stands in them.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../audio/lrg-audio-dsp-private.h"
#include "lrg-air-wind-noise.h"

#define N_STAGES 7u           /* from 3 Hz, a factor of 4 apart */
#define LOWEST   3.0
#define APART    4.0
#define SLOPE    (5.0 / 6.0)
#define THIRD    0.23156      /* width of a third of an octave against its middle */
#define REFERENCE 100.0       /* Hz the gain is worked out at */

struct _LrgAirWindNoise
{
	LrgAudioEffect parent_instance;

	gint           speed;             /* mm/s, for the audio thread */
	gint           diameter;          /* micrometres */

	/* the audio thread's */
	guint          rate;
	gdouble        share[N_STAGES];
	gdouble        unit;              /* pascal of a third at REFERENCE with a gain of 1 */
	gdouble        gain;
	gdouble        pole;
	gdouble        low[2][N_STAGES];
	gdouble        last[2];
	guint64        rng;
};

G_DEFINE_FINAL_TYPE (LrgAirWindNoise, lrg_air_wind_noise, LRG_TYPE_AUDIO_EFFECT)

gdouble
lrg_air_wind_noise_get_level (gdouble speed,
                              gdouble diameter,
                              gdouble frequency)
{
	gdouble x;

	g_return_val_if_fail (speed > 0.0 && diameter > 0.0 && frequency > 0.0, 0.0);
	x = frequency * diameter / speed;
	return 40.0 * log10 (speed) - 6.67 * log10 (x) - 10.0 * log10 (1.0 + 9.0 * x * x) + 42.0;
}

static void
prepare (LrgAirWindNoise *self,
         guint            rate)
{
	const gdouble keep = pow (APART, -SLOPE);
	gdouble       size = 1.0;
	guint         i;

	for (i = 0; i < N_STAGES; i++)
	{
		const gdouble pole = LOWEST * pow (APART, i);
		const gdouble f = REFERENCE / pole;

		self->share[i] = 1.0 - exp (-2.0 * G_PI * MIN (pole, 0.45 * rate) / rate);
		size *= sqrt ((1.0 + f * f * keep * keep) / (1.0 + f * f));
	}
	self->unit = size * sqrt (2.0 / rate * THIRD * REFERENCE);
	self->rate = rate;
}

static void
lrg_air_wind_noise_process (LrgAudioEffect *effect,
                            gfloat         *frames,
                            guint           n_frames,
                            guint           channels,
                            guint           sample_rate)
{
	LrgAirWindNoise *self = LRG_AIR_WIND_NOISE (effect);
	const gdouble    speed = 1e-3 * g_atomic_int_get (&self->speed);
	const gdouble    diameter = 1e-6 * g_atomic_int_get (&self->diameter);
	const gdouble    keep = pow (APART, -SLOPE);
	gdouble          goal = 0.0;
	gdouble          glide;
	guint            c;
	guint            i;
	guint            s;

	if (speed < 0.2 && self->gain <= 0.0)
		return;
	if (self->rate != sample_rate)
		prepare (self, sample_rate);
	if (speed >= 0.2)
	{
		/* the level without its low-pass, which comes afterwards */
		goal = 20e-6 * pow (10.0, 0.05 * (40.0 * log10 (speed) - 6.67 * log10 (REFERENCE * diameter / speed) + 42.0)) / self->unit;
		self->pole = 1.0 - exp (-2.0 * G_PI * MIN (speed / (3.0 * diameter), 0.45 * sample_rate) / sample_rate);
	}
	glide = 1.0 - exp (-1.0 / (0.05 * sample_rate));
	for (i = 0; i < n_frames; i++)
	{
		self->gain += (goal - self->gain) * glide;
		for (c = 0; c < channels; c++)
		{
			/* the swirls at one ear are not those at the other */
			const guint side = MIN (c, 1u);
			gdouble     x = sqrt (3.0) * (2.0 * lrg_dsp_rng_unit (&self->rng) - 1.0);

			for (s = 0; s < N_STAGES; s++)
			{
				self->low[side][s] += self->share[s] * (x - self->low[side][s]);
				x = keep * x + (1.0 - keep) * self->low[side][s];
			}
			self->last[side] += self->pole * (x - self->last[side]);
			frames[i * channels + c] += (gfloat) (self->gain * self->last[side]);
		}
	}
	if (goal <= 0.0 && self->gain < 1e-6)
		self->gain = 0.0;
}

static void
lrg_air_wind_noise_reset (LrgAudioEffect *effect)
{
	LrgAirWindNoise *self = LRG_AIR_WIND_NOISE (effect);

	self->gain = 0.0;
	memset (self->low, 0, sizeof self->low);
	memset (self->last, 0, sizeof self->last);
}

static void
lrg_air_wind_noise_class_init (LrgAirWindNoiseClass *klass)
{
	LRG_AUDIO_EFFECT_CLASS (klass)->process = lrg_air_wind_noise_process;
	LRG_AUDIO_EFFECT_CLASS (klass)->reset = lrg_air_wind_noise_reset;
}

static void
lrg_air_wind_noise_init (LrgAirWindNoise *self)
{
	self->diameter = 90000;
	self->rng = lrg_dsp_rng_seed (0x77696e64u);
}

LrgAirWindNoise *
lrg_air_wind_noise_new (gfloat diameter)
{
	LrgAirWindNoise *self = g_object_new (LRG_TYPE_AIR_WIND_NOISE, NULL);

	lrg_air_wind_noise_set_diameter (self, diameter);
	return self;
}

void
lrg_air_wind_noise_set_speed (LrgAirWindNoise *self,
                              gfloat           speed)
{
	g_return_if_fail (LRG_IS_AIR_WIND_NOISE (self));
	g_atomic_int_set (&self->speed, (gint) (1000.0f * CLAMP (speed, 0.0f, 300.0f)));
}

void
lrg_air_wind_noise_set_diameter (LrgAirWindNoise *self,
                                 gfloat           diameter)
{
	g_return_if_fail (LRG_IS_AIR_WIND_NOISE (self));
	g_atomic_int_set (&self->diameter, (gint) (1e6f * CLAMP (diameter, 0.001f, 10.0f)));
}
