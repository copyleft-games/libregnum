/* lrg-car-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The level of the horn is from UN R28, that has 105 to 118 dB(A) at 2 m for a horn of a car
 * and wants most of it between 1800 and 3550 Hz; its two tones are those that such horns are
 * sold with.  The relay is a guess by ear.
 */

#include "config.h"

#include <string.h>

#include "lrg-car-sound.h"
#include "lrg-vehicle-sound-private.h"

#define HORN      116.0f        /* dB at 1 m: 110 at 2 m */
#define SECOND    1.25f         /* the higher tone, by the lower: a third */
#define RESONATES 2600.0f       /* Hz, the plate that is on the disc */
#define DROOPS    0.05f         /* of its pitch that it loses when it hardly works */
#define RISES     0.012f        /* s */
#define FALLS     0.030f
#define CLICK     62.0f         /* dB at 1 m of its first peak */
#define OPENS     0.6f          /* the click of opening by that of closing */
#define QUIETEST  1e-6f         /* Pa */
#define N_TONES   2u
#define N_OVER    14u
#define N_MODES   3u

/* of the relay in its housing: Hz, how long it rings in s, how much */
static const gfloat mode[N_MODES][3] = { { 1450.0f, 0.006f, 0.45f }, { 3100.0f, 0.004f, 0.35f }, { 6200.0f, 0.0015f, 0.20f } };

struct _LrgCarSound
{
	GObject  parent_instance;

	guint    rate;
	guint32  seed;

	/* set by the game, read by the audio thread */
	gint     pitch;
	gint     works;
	gint     closes;                          /* clicks so far */
	gint     opens;
	gint     restart;

	/* the audio thread's */
	gfloat   block[SOUND_BLOCK];
	guint    left;                            /* of the block */
	guint32  random;
	gfloat   level;                           /* Pa */
	gfloat   turn[N_TONES];
	gfloat   ring[N_MODES];                   /* Pa, now */
	gfloat   at[N_MODES];                     /* turns */
	gfloat   lower;                           /* pitch of the click under way */
	gint     closed;                          /* clicks it has heard of */
	gint     opened;
};

static void lrg_car_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgCarSound, lrg_car_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_car_sound_source_init))

/* A click that waits is still made. */
static void
restart (LrgCarSound *self)
{
	guint i;

	self->left = 0;
	self->level = 0.0f;
	memset (self->ring, 0, sizeof self->ring);
	memset (self->at, 0, sizeof self->at);
	self->lower = 1.0f;
	self->random = self->seed * 2654435761u | 1u;
	for (i = 0; i < 8; i++)
		(void) sound_random (&self->random);
	for (i = 0; i < N_TONES; i++)
		self->turn[i] = 0.5f + 0.5f * sound_random (&self->random);
}

static void
render_horn (LrgCarSound *self)
{
	const gfloat rate = (gfloat) self->rate;
	const gfloat works = sound_get (&self->works);
	const gfloat goal = works > 0.0f ? sound_pascal (HORN) * MIN (works, 1.5f) : 0.0f;
	const gfloat from = self->level;
	gfloat       share[N_TONES][N_OVER], hertz[N_TONES], all = 0.0f, rises;
	guint        i, n, k;

	self->level += (goal - from) * (1.0f - expf (-(gfloat) SOUND_BLOCK / (rate * (goal > from ? RISES : FALLS))));
	if (self->level < QUIETEST && goal <= 0.0f)
		self->level = 0.0f;
	if (from <= 0.0f && self->level <= 0.0f)
		return;
	for (i = 0; i < N_TONES; i++)
	{
		hertz[i] = sound_get (&self->pitch) * (i == 0 ? 1.0f : SECOND) * (1.0f - DROOPS * (1.0f - CLAMP (works > 0.0f ? works : 1.0f, 0.0f, 1.0f)));
		for (n = 0; n < N_OVER; n++)
		{
			const gfloat high = hertz[i] * (gfloat) (n + 1);
			const gfloat off = 1.6f * (high / RESONATES - RESONATES / high);

			/* the knock has all overtones, the plate swells those near its own; none
			 * is to come back from above the rate as something low */
			share[i][n] = (0.12f + 1.0f / (1.0f + off * off)) * (1.0f - sound_ease ((high / rate - 0.35f) / 0.1f));
			all += share[i][n] * share[i][n];
		}
	}
	all = sqrtf (2.0f / MAX (all, 1e-6f));
	rises = (self->level - from) / (gfloat) SOUND_BLOCK;
	for (k = 0; k < SOUND_BLOCK; k++)
	{
		gfloat sum = 0.0f;

		for (i = 0; i < N_TONES; i++)
		{
			/* sin nx from the two before it */
			const gfloat twice = 2.0f * cosf (SOUND_TAU * self->turn[i]);
			gfloat       before = 0.0f, now = sinf (SOUND_TAU * self->turn[i]);

			for (n = 0; n < N_OVER; n++)
			{
				const gfloat next = twice * now - before;

				/* every other one the other way round, so that they do not all peak at once */
				sum += (n % 4 < 2 ? share[i][n] : -share[i][n]) * now;
				before = now;
				now = next;
			}
			self->turn[i] += hertz[i] / rate;
			self->turn[i] -= floorf (self->turn[i]);
		}
		self->block[k] += (from + rises * (gfloat) k) * all * sum;
	}
}

static void
render_relay (LrgCarSound *self)
{
	const gint   closes = g_atomic_int_get (&self->closes), opens = g_atomic_int_get (&self->opens);
	const gfloat rate = (gfloat) self->rate;
	guint        i, k;

	if (closes != self->closed || opens != self->opened)
	{
		const gboolean closing = closes != self->closed;
		const gfloat   loud = sound_pascal (CLICK) * G_SQRT2 * (closing ? 1.0f : OPENS) * (1.0f + 0.1f * sound_random (&self->random));

		self->closed = closes;
		self->opened = opens;
		self->lower = (closing ? 1.0f : 0.82f) * (1.0f + 0.01f * sound_random (&self->random));
		for (i = 0; i < N_MODES; i++)
		{
			self->ring[i] = loud * mode[i][2];
			self->at[i] = 0.0f;
		}
	}
	for (i = 0; i < N_MODES; i++)
	{
		const gfloat dies = expf (-1.0f / (mode[i][1] * rate));
		const gfloat turns = MIN (mode[i][0] * self->lower / rate, 0.45f);

		if (self->ring[i] <= 0.0f)
			continue;
		for (k = 0; k < SOUND_BLOCK; k++)
		{
			self->block[k] += self->ring[i] * sinf (SOUND_TAU * self->at[i]);
			self->ring[i] *= dies;
			self->at[i] += turns;
			self->at[i] -= floorf (self->at[i]);
		}
		if (self->ring[i] < QUIETEST)
			self->ring[i] = 0.0f;
	}
}

static gboolean
lrg_car_sound_render (LrgAudioSource *source,
                      gfloat         *out,
                      guint           frames,
                      guint           channels,
                      guint           sample_rate)
{
	LrgCarSound *self = LRG_CAR_SOUND (source);

	(void) sample_rate;
	if (g_atomic_int_compare_and_exchange (&self->restart, 1, 0))
		restart (self);
	while (frames > 0)
	{
		guint n, i, c;

		if (self->left == 0)
		{
			memset (self->block, 0, sizeof self->block);
			render_horn (self);
			render_relay (self);
			self->left = SOUND_BLOCK;
		}
		n = MIN (frames, self->left);
		for (i = 0; i < n; i++)
			for (c = 0; c < channels; c++)
				out[i * channels + c] += self->block[SOUND_BLOCK - self->left + i];
		out += n * channels;
		self->left -= n;
		frames -= n;
	}
	return TRUE;
}

/* The audio thread sees to it with its next block. */
static void
lrg_car_sound_reset (LrgAudioSource *source)
{
	g_atomic_int_set (&LRG_CAR_SOUND (source)->restart, 1);
}

static void
lrg_car_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_car_sound_render;
	iface->reset = lrg_car_sound_reset;
}

static void
lrg_car_sound_class_init (LrgCarSoundClass *klass)
{
	(void) klass;
}

static void
lrg_car_sound_init (LrgCarSound *self)
{
	self->rate = 48000;
	self->seed = 1;
	lrg_car_sound_set_pitch (self, 400.0f);
	lrg_car_sound_set_horn (self, 0.0f);
	restart (self);
}

LrgCarSound *
lrg_car_sound_new (guint   rate,
                   guint32 seed)
{
	LrgCarSound *self = g_object_new (LRG_TYPE_CAR_SOUND, NULL);

	self->rate = CLAMP (rate, 8000u, 192000u);
	self->seed = seed;
	restart (self);
	return self;
}

void
lrg_car_sound_set_pitch (LrgCarSound *self,
                         gfloat       hertz)
{
	g_return_if_fail (LRG_IS_CAR_SOUND (self));

	sound_put (&self->pitch, hertz, 50.0f, 1000.0f, 400.0f);
}

void
lrg_car_sound_set_horn (LrgCarSound *self,
                        gfloat       works)
{
	g_return_if_fail (LRG_IS_CAR_SOUND (self));

	sound_put (&self->works, works, 0.0f, 1.5f, 0.0f);
}

void
lrg_car_sound_click (LrgCarSound *self,
                     gboolean     closes)
{
	g_return_if_fail (LRG_IS_CAR_SOUND (self));

	g_atomic_int_inc (closes ? &self->closes : &self->opens);
}
