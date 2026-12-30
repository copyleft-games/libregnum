/* lrg-hydraulic-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tones at whole numbers of periods for each turn.  A pump of z pistons has z of them
 * open to the pressure in each turn, so there are z, 2z, 3z ... periods.  With an odd z
 * the flow ripples 2z times, as the pistons that pump are now one more and now one less,
 * while what the pistons press on their plate jumps z times: both are loud.  The motors
 * are the same thing backwards.
 *
 * Which orders there are follows from how such pumps are built.  How loud each is, all
 * levels and what the housing does to them are guesses.
 */

#include "config.h"

#include <string.h>

#include "lrg-hydraulic-sound.h"
#include "lrg-vehicle-sound-private.h"

#define QUIETEST  1e-7f         /* Pa, far under what one hears */
#define SMOOTH    0.03f         /* s */
#define PUMP      89.0f         /* dB at 1 m of one of 100 kW at REFERENCE and FULL */
#define MOTOR     83.0f         /* dB at 1 m of one that gives 50 kW at REFERENCE */
#define RUSH      -9.0f         /* dB of the oil against the tones of the pump */
#define HISS      92.0f         /* dB at 1 m of 50 kW in the relief valve */
#define REFERENCE 1800.0f       /* turns a minute */
#define FULL      3e7f          /* Pa */
#define UNLOADED  0.12f         /* of its pressure that is left without any in the oil */
#define N_ORDERS  7u
#define N_MODES   4u            /* of the housing */
#define N_VOICES  (1u + LRG_HYDRAULIC_SOUND_MOTORS)

/* times the pistons; as pressures, their squares add up to about 1 */
static const gfloat order[N_ORDERS] = { 1.0f, 2.0f, 3.0f, 4.0f, 6.0f, 8.0f, 10.0f };
static const gfloat share[N_ORDERS] = { 0.55f, 0.62f, 0.32f, 0.33f, 0.24f, 0.15f, 0.10f };
static const gfloat mode[N_MODES] = { 480.0f, 1050.0f, 2150.0f, 4100.0f };

struct _LrgHydraulicSound
{
	GObject  parent_instance;

	guint    rate;
	guint32  seed;

	/* set by the game, read by the audio thread; the pump is the first of @rpm */
	gint     pistons;
	gint     most;
	gint     pressure;
	gint     relief;
	gint     rpm[N_VOICES];
	gint     watts[N_VOICES];
	gint     restart;

	/* the audio thread's */
	gfloat   block[SOUND_BLOCK];
	guint    left;                            /* of the block */
	guint32  random;
	gfloat   speed[N_VOICES];                 /* turns a second */
	gfloat   turn[N_VOICES];                  /* where the shaft is, turns */
	gfloat   now[N_VOICES][N_ORDERS];         /* Pa, the peak of each */
	gfloat   phase[N_VOICES][N_ORDERS];       /* turns */
	gfloat   hertz[N_VOICES][N_ORDERS];
	gfloat   loose[N_VOICES];                 /* how much it is heard that a shaft is not true */
	gfloat   mode[N_MODES];                   /* Hz, of this very housing */
	gfloat   rush;
	gfloat   hiss;
	gfloat   gurgle;
	gfloat   low[3];
	gfloat   high[3];
};

static void lrg_hydraulic_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgHydraulicSound, lrg_hydraulic_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_hydraulic_sound_source_init))

/* As new, but for what the game has set. */
static void
restart (LrgHydraulicSound *self)
{
	guint i, k;

	self->left = 0;
	self->rush = self->hiss = self->gurgle = 0.0f;
	memset (self->speed, 0, sizeof self->speed);
	memset (self->now, 0, sizeof self->now);
	memset (self->hertz, 0, sizeof self->hertz);
	memset (self->low, 0, sizeof self->low);
	memset (self->high, 0, sizeof self->high);
	self->random = self->seed * 2654435761u | 1u;
	for (i = 0; i < 8; i++)
		(void) sound_random (&self->random);
	for (i = 0; i < N_VOICES; i++)
	{
		self->turn[i] = 0.5f + 0.5f * sound_random (&self->random);
		self->loose[i] = 0.10f + 0.05f * sound_random (&self->random);
		for (k = 0; k < N_ORDERS; k++)
			self->phase[i][k] = 0.5f + 0.5f * sound_random (&self->random);
	}
	for (i = 0; i < N_MODES; i++)
		self->mode[i] = mode[i] * (1.0f + 0.1f * sound_random (&self->random));
}

/* A housing rings where it likes to, so a tone swells as it passes there. */
static gfloat
ring (LrgHydraulicSound *self,
      gfloat             hertz)
{
	gfloat all = 0.5f;
	guint  i;

	for (i = 0; i < N_MODES; i++)
	{
		const gfloat off = 3.5f * (hertz / self->mode[i] - self->mode[i] / hertz);

		all += 1.0f / (1.0f + off * off);
	}
	return all;
}

/* Pascal at 1 m of the tones of the pump or a motor together. */
static gfloat
reckon (LrgHydraulicSound *self,
        guint              voice)
{
	const gfloat turns = self->speed[voice];
	/* the force moves the housing the more the faster it changes: 12 dB for twice the speed */
	const gfloat fast = MIN (turns * 60.0f / REFERENCE, 2.0f);
	const gfloat moves = fast * fast * sound_ease (turns / 1.5f);

	if (voice == 0)
		return sound_pascal (PUMP) * sqrtf (sound_get (&self->most) / 1e5f) * moves
		       * (UNLOADED + (1.0f - UNLOADED) * sound_get (&self->pressure) / FULL);
	return sound_pascal (MOTOR) * MIN (fast, 1.5f) * sound_ease (turns / 1.5f)
	       * (UNLOADED + (1.0f - UNLOADED) * sqrtf (sound_get (&self->watts[voice]) / 5e4f));
}

static inline gfloat
low_pass (gfloat hertz,
          gfloat rate)
{
	return 1.0f - expf (-SOUND_TAU * MIN (hertz, 0.45f * rate) / rate);
}

/* What brings the noise between two low passes to a mean square of 1. */
static gfloat
between (gfloat a,
         gfloat b)
{
	return sqrtf (3.0f / MAX (a / (2.0f - a) + b / (2.0f - b) - 2.0f * a * b / (a + b - a * b), 1e-6f));
}

static void
render_block (LrgHydraulicSound *self)
{
	const gfloat rate = (gfloat) self->rate;
	const gfloat step = 1.0f / rate;
	const gfloat near = 1.0f - expf (-(gfloat) SOUND_BLOCK * step / SMOOTH);
	const gfloat pistons = (gfloat) g_atomic_int_get (&self->pistons);
	const gfloat from_rush = self->rush, from_hiss = self->hiss, from_gurgle = self->gurgle;
	gfloat       goal, blows;
	guint        v, i, k;

	memset (self->block, 0, sizeof self->block);
	for (v = 0; v < N_VOICES; v++)
	{
		const gfloat all = reckon (self, v);
		const gfloat was = self->speed[v];
		const gfloat turned = 0.5f * (gfloat) SOUND_BLOCK * step;
		gfloat       swing[2];

		self->speed[v] += (sound_get (&self->rpm[v]) / 60.0f - was) * near;
		if (self->speed[v] < 1e-3f)
			self->speed[v] = 0.0f;
		/* no shaft runs quite true: it swells once in each turn */
		swing[0] = 1.0f + self->loose[v] * sinf (SOUND_TAU * self->turn[v]);
		self->turn[v] += turned * (was + self->speed[v]);
		self->turn[v] -= floorf (self->turn[v]);
		swing[1] = 1.0f + self->loose[v] * sinf (SOUND_TAU * self->turn[v]);
		for (i = 0; i < N_ORDERS; i++)
		{
			const gfloat from = self->now[v][i];
			const gfloat hertz = pistons * order[i] * self->speed[v];
			const gfloat pitch = self->hertz[v][i] > 0.0f ? self->hertz[v][i] : hertz;
			gfloat       begins, rises, climbs;

			goal = 0.0f;
			if (hertz > 1.0f)
				/* what is too high for the rate is not to come back as something low */
				goal = G_SQRT2 * all * share[i] * ring (self, hertz) * (1.0f - sound_ease ((hertz * step - 0.35f) / 0.1f));
			self->now[v][i] += (goal - from) * near;
			if (self->now[v][i] < QUIETEST && goal < QUIETEST)
				self->now[v][i] = 0.0f;
			self->hertz[v][i] = MIN (hertz, 0.45f * rate);
			if (from <= 0.0f && self->now[v][i] <= 0.0f)
				continue;
			begins = from * swing[0];
			rises = (self->now[v][i] * swing[1] - begins) / (gfloat) SOUND_BLOCK;
			climbs = (self->hertz[v][i] - pitch) / (gfloat) SOUND_BLOCK;
			for (k = 0; k < SOUND_BLOCK; k++)
			{
				self->block[k] += (begins + rises * (gfloat) k) * sinf (SOUND_TAU * self->phase[v][i]);
				self->phase[v][i] += (pitch + climbs * (gfloat) k) * step;
				self->phase[v][i] -= floorf (self->phase[v][i]);
			}
		}
	}

	/* the oil itself, and the valve that lets it back into the tank */
	goal = reckon (self, 0) * powf (10.0f, RUSH / 20.0f);
	blows = sound_pascal (HISS) * sqrtf (sound_get (&self->relief) / 5e4f);
	self->rush += (goal - self->rush) * near;
	self->hiss += (blows - self->hiss) * near;
	self->gurgle += (sound_random (&self->random) - self->gurgle) * MIN ((gfloat) SOUND_BLOCK * step / 0.01f, 1.0f);
	if (self->rush < QUIETEST && goal < QUIETEST)
		self->rush = 0.0f;
	if (self->hiss < QUIETEST && blows < QUIETEST)
		self->hiss = 0.0f;
	if (from_rush > 0.0f || self->rush > 0.0f || from_hiss > 0.0f || self->hiss > 0.0f)
	{
		const gfloat a = low_pass (1800.0f, rate), b = low_pass (350.0f, rate);
		const gfloat c = low_pass (9000.0f, rate), d = low_pass (2200.0f, rate);
		/* the second low pass takes some more, which was measured */
		const gfloat rush = 1.35f * between (a, b), hiss = 1.45f * between (c, d);

		for (k = 0; k < SOUND_BLOCK; k++)
		{
			const gfloat u = (gfloat) k / (gfloat) SOUND_BLOCK;
			const gfloat white = sound_random (&self->random);
			const gfloat bubbles = 1.0f + 0.9f * (from_gurgle + (self->gurgle - from_gurgle) * u);

			self->low[0] += (white - self->low[0]) * a;
			self->low[1] += (self->low[0] - self->low[1]) * b;
			self->low[2] += (self->low[0] - self->low[1] - self->low[2]) * a;
			self->high[0] += (white - self->high[0]) * c;
			self->high[1] += (self->high[0] - self->high[1]) * d;
			self->high[2] += (self->high[0] - self->high[1] - self->high[2]) * c;
			self->block[k] += (from_rush + (self->rush - from_rush) * u) * rush * self->low[2]
			                  + (from_hiss + (self->hiss - from_hiss) * u) * hiss * bubbles * self->high[2];
		}
	}
}

static gboolean
lrg_hydraulic_sound_render (LrgAudioSource *source,
                            gfloat         *out,
                            guint           frames,
                            guint           channels,
                            guint           sample_rate)
{
	LrgHydraulicSound *self = LRG_HYDRAULIC_SOUND (source);

	(void) sample_rate;
	if (g_atomic_int_compare_and_exchange (&self->restart, 1, 0))
		restart (self);
	while (frames > 0)
	{
		guint n, i, c;

		if (self->left == 0)
		{
			render_block (self);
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
lrg_hydraulic_sound_reset (LrgAudioSource *source)
{
	g_atomic_int_set (&LRG_HYDRAULIC_SOUND (source)->restart, 1);
}

static void
lrg_hydraulic_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_hydraulic_sound_render;
	iface->reset = lrg_hydraulic_sound_reset;
}

static void
lrg_hydraulic_sound_class_init (LrgHydraulicSoundClass *klass)
{
	(void) klass;
}

static void
lrg_hydraulic_sound_init (LrgHydraulicSound *self)
{
	guint i;

	self->rate = 48000;
	self->seed = 1;
	lrg_hydraulic_sound_set_pump (self, 9, 1e5f);
	lrg_hydraulic_sound_set (self, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < LRG_HYDRAULIC_SOUND_MOTORS; i++)
		lrg_hydraulic_sound_set_motor (self, i, 0.0f, 0.0f);
	restart (self);
}

LrgHydraulicSound *
lrg_hydraulic_sound_new (guint   rate,
                         guint32 seed)
{
	LrgHydraulicSound *self = g_object_new (LRG_TYPE_HYDRAULIC_SOUND, NULL);

	self->rate = CLAMP (rate, 8000u, 192000u);
	self->seed = seed;
	restart (self);
	return self;
}

void
lrg_hydraulic_sound_set_pump (LrgHydraulicSound *self,
                              guint              pistons,
                              gfloat             watts)
{
	g_return_if_fail (LRG_IS_HYDRAULIC_SOUND (self));

	g_atomic_int_set (&self->pistons, (gint) CLAMP (pistons, 3u, 15u));
	sound_put (&self->most, watts, 1.0f, 1e7f, 1e5f);
}

void
lrg_hydraulic_sound_set (LrgHydraulicSound *self,
                         gfloat             rpm,
                         gfloat             pressure,
                         gfloat             relief)
{
	g_return_if_fail (LRG_IS_HYDRAULIC_SOUND (self));

	sound_put (&self->rpm[0], fabsf (rpm), 0.0f, 2e4f, 0.0f);
	sound_put (&self->pressure, pressure, 0.0f, 1e8f, 0.0f);
	sound_put (&self->relief, relief, 0.0f, 1e6f, 0.0f);
}

void
lrg_hydraulic_sound_set_motor (LrgHydraulicSound *self,
                               guint              index,
                               gfloat             rpm,
                               gfloat             watts)
{
	g_return_if_fail (LRG_IS_HYDRAULIC_SOUND (self));
	g_return_if_fail (index < LRG_HYDRAULIC_SOUND_MOTORS);

	sound_put (&self->rpm[index + 1u], fabsf (rpm), 0.0f, 2e4f, 0.0f);
	sound_put (&self->watts[index + 1u], fabsf (watts), 0.0f, 1e7f, 0.0f);
}
