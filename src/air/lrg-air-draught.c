/* lrg-air-draught.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How loud is what ventilation engineers reckon with for flow through an area:
 * 10 + 50 lg v + 10 lg A dB of sound power.  How it is spread over the octaves,
 * even up to some 57 v Hz and falling above, is an estimate.  Nothing whistles.
 */

#include "config.h"

#include <math.h>

#include "../audio/lrg-audio-dsp-private.h"
#include "lrg-air-draught-private.h"

#define RATE     48000.0
#define N_STAGES 6u           /* poles from 20 Hz, a factor of 4 apart: 3 dB an octave */
#define LOWEST   20.0
#define RHO_C    413.0

struct _LrgAirDraught
{
	GObject parent_instance;

	gint    level;            /* millionths of the gain, */
	gint    corner;           /* and Hz, for the audio thread */

	gdouble gain;
	gdouble low[N_STAGES];
	gdouble last;
	guint64 rng;
};

static void lrg_air_draught_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgAirDraught, _lrg_air_draught, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_air_draught_source_init))

static gboolean
lrg_air_draught_render (LrgAudioSource *source,
                        gfloat         *out,
                        guint           frames,
                        guint           channels,
                        guint           sample_rate)
{
	LrgAirDraught *self = (LrgAirDraught *) source;
	const gdouble  goal = 1e-6 * g_atomic_int_get (&self->level);
	const gdouble  pole = 1.0 - exp (-2.0 * G_PI * MIN (g_atomic_int_get (&self->corner), 0.4 * sample_rate) / sample_rate);
	const gdouble  glide = 1.0 - exp (-1.0 / (0.15 * sample_rate));
	gdouble        share[N_STAGES];
	guint          i;
	guint          c;
	guint          s;

	for (s = 0; s < N_STAGES; s++)
		share[s] = 1.0 - exp (-2.0 * G_PI * MIN (LOWEST * pow (4.0, s), 0.45 * sample_rate) / sample_rate);
	for (i = 0; i < frames; i++)
	{
		gdouble x = sqrt (3.0) * (2.0 * lrg_dsp_rng_unit (&self->rng) - 1.0);

		self->gain += (goal - self->gain) * glide;
		for (s = 0; s < N_STAGES; s++)
		{
			self->low[s] += share[s] * (x - self->low[s]);
			x = 0.5 * (x + self->low[s]);
		}
		self->last += pole * (x - self->last);
		for (c = 0; c < channels; c++)
			out[i * channels + c] += (gfloat) (self->gain * self->last);
	}
	return TRUE;
}

static void
lrg_air_draught_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_air_draught_render;
}

static void
_lrg_air_draught_class_init (LrgAirDraughtClass *klass)
{
	(void) klass;
}

static void
_lrg_air_draught_init (LrgAirDraught *self)
{
	self->corner = 1000;
}

LrgAirDraught *
_lrg_air_draught_new (guint64 seed)
{
	LrgAirDraught *self = g_object_new (LRG_TYPE_AIR_DRAUGHT, NULL);

	self->rng = lrg_dsp_rng_seed (seed);
	return self;
}

gdouble
_lrg_air_draught_get_power (gdouble speed,
                            gdouble area)
{
	return 10.0 + 50.0 * log10 (MAX (speed, 1e-3)) + 10.0 * log10 (MAX (area, 1e-6));
}

void
_lrg_air_draught_set (LrgAirDraught *self,
                      gdouble        speed,
                      gdouble        area)
{
	const gdouble corner = 57.0 * speed;
	gdouble       square = 0.0;
	gdouble       watts;
	guint         i;
	guint         s;

	if (speed <= 0.0 || area <= 0.0)
	{
		g_atomic_int_set (&self->level, 0);
		return;
	}
	/* what noise of a mean square of 1 has left behind the filters */
	for (i = 0; i < 80; i++)
	{
		const gdouble f = 10.0 * pow (2.0, (i + 0.5) / 7.0);
		gdouble       h = 1.0 / (1.0 + f * f / (corner * corner));

		if (f > 0.5 * RATE)
			break;
		for (s = 0; s < N_STAGES; s++)
		{
			const gdouble y = f / (LOWEST * pow (4.0, s));

			h *= (1.0 + 0.25 * y * y) / (1.0 + y * y);
		}
		square += h * f * (pow (2.0, 0.5 / 7.0) - pow (2.0, -0.5 / 7.0)) * 2.0 / RATE;
	}
	watts = 1e-12 * pow (10.0, 0.1 * _lrg_air_draught_get_power (speed, area));
	g_atomic_int_set (&self->corner, (gint) CLAMP (corner, 20.0, 20000.0));
	g_atomic_int_set (&self->level, (gint) (1e6 * MIN (sqrt (RHO_C * watts / (4.0 * G_PI) / square), 2000.0)));
}
