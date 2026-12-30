/* lrg-tire-air-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A small jet makes noise whose peak lies where 0.2 of its speed by its width is (a Strouhal
 * number of 0.2): 60 kHz for a hole of 1 mm.  Below its peak the noise falls, so what is
 * heard of it is all hiss.  About a ten thousandth of the power of a jet at the speed of
 * sound becomes sound (Goldstein, Aeroacoustics, 1976).
 *
 * A burst is one push of air, as of any blast, and the rush behind it.  How strong is a
 * guess: 140 dB at 1 m for the tire of a car, by the cube root of what was in it.
 */

#include "config.h"

#include <string.h>

#include "lrg-tire-air-sound.h"
#include "lrg-vehicle-sound-private.h"

#define JET      158.0f         /* Pa2 at 1 m by kg/s: 1e-4 * c2 / 2 * rho c / (4 pi) */
#define HEARD    0.25f          /* of its pressure that lies where one hears: a guess */
#define QUIETEST 1e-6f          /* Pa */
#define SMOOTH   0.03f          /* s */
#define PUSH     200.0f         /* Pa at 1 m of CAR joules */
#define CAR      7000.0f
#define LASTS    0.0015f        /* s of the push for CAR */
#define RUSH     0.15f          /* of the push, and how long it takes to fall to a third */
#define RUSHES   0.06f

struct _LrgTireAirSound
{
	GObject  parent_instance;

	guint    rate;
	guint32  seed;

	/* set by the game, read by the audio thread */
	gint     leaving;
	gint     joules;
	gint     bangs;
	gint     restart;

	/* the audio thread's */
	gint     did;                   /* of the bangs */
	guint32  random;
	gfloat   hiss;                  /* Pa now */
	gfloat   low;                   /* of the noise, taken away from it */
	gfloat   push;                  /* Pa of the last bang */
	gfloat   length;                /* s */
	gfloat   since;                 /* s */
	gfloat   dull;                  /* the rush without its hiss */
};

static void lrg_tire_air_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTireAirSound, lrg_tire_air_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_tire_air_sound_source_init))

static void
restart (LrgTireAirSound *self)
{
	self->random = self->seed * 2654435761u | 1u;
	self->hiss = self->low = self->push = self->dull = 0.0f;
	self->since = 1e3f;
	self->length = LASTS;
	self->did = g_atomic_int_get (&self->bangs);
}

static gboolean
lrg_tire_air_sound_render (LrgAudioSource *source,
                           gfloat         *out,
                           guint           frames,
                           guint           channels,
                           guint           sample_rate)
{
	LrgTireAirSound *self = LRG_TIRE_AIR_SOUND (source);
	const gfloat     step = 1.0f / (gfloat) self->rate;
	const gfloat     share = 1.0f - expf (-step / SMOOTH);
	/* one pole at 3 kHz: what is below it is taken away */
	const gfloat     pole = 1.0f - expf (-SOUND_TAU * 3000.0f * step);
	const gfloat     dull = 1.0f - expf (-SOUND_TAU * 900.0f * step);
	gfloat           goal;
	gint             bangs;
	guint            i, c;

	(void) sample_rate;
	if (g_atomic_int_compare_and_exchange (&self->restart, 1, 0))
		restart (self);
	goal = HEARD * sqrtf (JET * sound_get (&self->leaving));
	bangs = g_atomic_int_get (&self->bangs);
	if (bangs != self->did)
	{
		const gfloat size = cbrtf (sound_get (&self->joules) / CAR);

		self->did = bangs;
		self->push = PUSH * size;
		self->length = LASTS * size;
		self->since = 0.0f;
	}
	if (goal <= 0.0f && self->hiss < QUIETEST && self->since > 1.0f)
	{
		self->hiss = 0.0f;
		return TRUE;
	}
	for (i = 0; i < frames; i++)
	{
		const gfloat noise = sound_random (&self->random);
		gfloat       is;

		self->hiss += (goal - self->hiss) * share;
		self->low += (noise - self->low) * pole;
		/* noise from -1 to 1 is 1/sqrt 3 strong */
		is = 1.732f * self->hiss * (noise - self->low);
		if (self->since < 1.0f)
		{
			const gfloat t = self->since / self->length;

			self->dull += (noise - self->dull) * dull;
			/* Friedlander's push: up at once, down through nothing, and back */
			if (t < 12.0f)
				is += self->push * (1.0f - t) * expf (-t);
			is += self->push * RUSH * 3.0f * self->dull * expf (-self->since / RUSHES);
			self->since += step;
		}
		for (c = 0; c < channels; c++)
			out[i * channels + c] += is;
	}
	return TRUE;
}

/* The audio thread sees to it with its next block. */
static void
lrg_tire_air_sound_reset (LrgAudioSource *source)
{
	g_atomic_int_set (&LRG_TIRE_AIR_SOUND (source)->restart, 1);
}

static void
lrg_tire_air_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_tire_air_sound_render;
	iface->reset = lrg_tire_air_sound_reset;
}

static void
lrg_tire_air_sound_class_init (LrgTireAirSoundClass *klass)
{
	(void) klass;
}

static void
lrg_tire_air_sound_init (LrgTireAirSound *self)
{
	self->rate = 48000;
	self->seed = 1;
	sound_put (&self->leaving, 0.0f, 0.0f, 100.0f, 0.0f);
	sound_put (&self->joules, CAR, 1.0f, 1e8f, CAR);
	restart (self);
}

LrgTireAirSound *
lrg_tire_air_sound_new (guint   rate,
                        guint32 seed)
{
	LrgTireAirSound *self = g_object_new (LRG_TYPE_TIRE_AIR_SOUND, NULL);

	self->rate = CLAMP (rate, 8000u, 192000u);
	self->seed = seed;
	restart (self);
	return self;
}

void
lrg_tire_air_sound_set (LrgTireAirSound *self,
                        gfloat           leaving)
{
	g_return_if_fail (LRG_IS_TIRE_AIR_SOUND (self));

	sound_put (&self->leaving, leaving, 0.0f, 100.0f, 0.0f);
}

void
lrg_tire_air_sound_bang (LrgTireAirSound *self,
                         gfloat           joules)
{
	g_return_if_fail (LRG_IS_TIRE_AIR_SOUND (self));

	sound_put (&self->joules, joules, 1.0f, 1e8f, CAR);
	g_atomic_int_inc (&self->bangs);
}
