/* lrg-traction-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Tones, each at a fixed number of periods for each turn of the rotor.  For p pairs of
 * poles the pull between magnets and stator goes round 2p times a turn, its ripple comes
 * 6p times and the slots of a common winding 12p times.  A gear of z teeth gives z and
 * 2z, and the slower pair behind it some 0.27 z.  The inverter switches at 10 kHz, which
 * is heard as two tones beside that, twice the frequency of the current away.
 *
 * Which orders there are follows from how such motors are built.  How loud each is, all
 * levels and what the housing does to them are guesses.
 */

#include "config.h"

#include <string.h>

#include "lrg-traction-sound.h"
#include "lrg-vehicle-sound-private.h"

#define QUIETEST 1e-7f          /* Pa, far under what one hears */
#define SMOOTH   0.02f          /* s */
#define LEVEL    70.0f          /* dB at 1 m of 100 kW with all its torque at REFERENCE */
#define REFERENCE 6000.0f       /* rpm */
#define UNLOADED 0.1f           /* of its pressure that is left without torque */
#define SWITCHES 10000.0f       /* Hz of the inverter */
#define N_MODES  4u             /* of the housing */

enum
{
	TONE_POLES,
	TONE_RIPPLE,
	TONE_SLOTS,
	TONE_TEETH,
	TONE_TEETH_2,
	TONE_SECOND,            /* the slower pair of the gear */
	TONE_BELOW,             /* the inverter's */
	TONE_ABOVE,
	N_TONES
};

/* as pressures, their squares add up to about 1 */
static const gfloat share[N_TONES] = { 0.35f, 0.60f, 0.25f, 0.50f, 0.20f, 0.35f, 0.10f, 0.10f };
static const gfloat mode[N_MODES] = { 560.0f, 1250.0f, 2600.0f, 5200.0f };

struct _LrgTractionSound
{
	GObject  parent_instance;

	guint    rate;
	guint32  seed;

	/* set by the game, read by the audio thread */
	gint     watts;
	gint     pairs;
	gint     teeth;
	gint     rpm;
	gint     load;
	gint     restart;

	/* the audio thread's */
	gfloat   block[SOUND_BLOCK];
	guint    left;                  /* of the block */
	gfloat   speed;                 /* turns a second */
	gfloat   now[N_TONES];          /* Pa, the peak of each */
	gfloat   hertz[N_TONES];
	gfloat   phase[N_TONES];        /* turns */
	gfloat   mode[N_MODES];         /* Hz, of this very housing */
};

static void lrg_traction_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTractionSound, lrg_traction_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_traction_sound_source_init))

static void
restart (LrgTractionSound *self)
{
	guint32 random = self->seed * 2654435761u | 1u;
	guint   i;

	self->left = 0;
	self->speed = 0.0f;
	memset (self->now, 0, sizeof self->now);
	memset (self->hertz, 0, sizeof self->hertz);
	for (i = 0; i < 4; i++)
		(void) sound_random (&random);
	for (i = 0; i < N_TONES; i++)
		self->phase[i] = 0.5f + 0.5f * sound_random (&random);
	for (i = 0; i < N_MODES; i++)
		self->mode[i] = mode[i] * (1.0f + 0.08f * sound_random (&random));
}

/* A housing rings where it likes to, so a tone swells as it passes there. */
static gfloat
ring (LrgTractionSound *self,
      gfloat            hertz)
{
	gfloat all = 0.5f;
	guint  i;

	for (i = 0; i < N_MODES; i++)
	{
		const gfloat off = 4.0f * (hertz / self->mode[i] - self->mode[i] / hertz);

		all += 1.0f / (1.0f + off * off);
	}
	return all;
}

/* How high each tone is, and how loud it is to be. */
static void
reckon (LrgTractionSound *self,
        gfloat           *hertz,
        gfloat           *goal)
{
	const gfloat rate = (gfloat) self->rate;
	const gfloat pairs = (gfloat) g_atomic_int_get (&self->pairs);
	const gfloat teeth = (gfloat) g_atomic_int_get (&self->teeth);
	const gfloat load = sound_get (&self->load);
	const gfloat turns = self->speed;
	const gfloat orders[TONE_BELOW] = { 2.0f * pairs, 6.0f * pairs, 12.0f * pairs, teeth, 2.0f * teeth, 0.27f * teeth };
	const gfloat all = sound_pascal (LEVEL) * sqrtf (sound_get (&self->watts) / 1e5f);
	/* as fast as the force moves the housing, up to what that follows */
	const gfloat moves = MIN (turns * 60.0f / REFERENCE, 1.4f) * sound_ease (turns / 0.5f);
	guint        i;

	for (i = 0; i < N_TONES; i++)
	{
		goal[i] = 0.0f;
		hertz[i] = 0.0f;
		if (i < TONE_BELOW)
		{
			hertz[i] = orders[i] * turns;
			if (hertz[i] > 1.0f)
				goal[i] = moves * (UNLOADED + (1.0f - UNLOADED) * load) * ring (self, hertz[i]);
		}
		else
		{
			hertz[i] = fabsf (SWITCHES + (i == TONE_BELOW ? -2.0f : 2.0f) * pairs * turns);
			/* by the current alone; nothing from one that stands */
			goal[i] = load * sound_ease (turns / 2.0f);
		}
		/* what is too high for the rate is not to come back as something low */
		goal[i] *= G_SQRT2 * all * share[i] * (1.0f - sound_ease ((hertz[i] / rate - 0.35f) / 0.1f));
		hertz[i] = MIN (hertz[i], 0.45f * rate);
	}
}

static void
render_block (LrgTractionSound *self)
{
	const gfloat step = 1.0f / (gfloat) self->rate;
	const gfloat near = 1.0f - expf (-(gfloat) SOUND_BLOCK * step / SMOOTH);
	gfloat       goal[N_TONES], hertz[N_TONES];
	guint        i, k;

	memset (self->block, 0, sizeof self->block);
	self->speed += (sound_get (&self->rpm) / 60.0f - self->speed) * near;
	if (self->speed < 1e-3f)
		self->speed = 0.0f;
	reckon (self, hertz, goal);
	for (i = 0; i < N_TONES; i++)
	{
		const gfloat from = self->now[i];
		const gfloat pitch = self->hertz[i] > 0.0f ? self->hertz[i] : hertz[i];
		gfloat       rises, climbs;

		self->now[i] += (goal[i] - from) * near;
		if (self->now[i] < QUIETEST && goal[i] < QUIETEST)
			self->now[i] = 0.0f;
		self->hertz[i] = hertz[i];
		if (from <= 0.0f && self->now[i] <= 0.0f)
			continue;
		rises = (self->now[i] - from) / (gfloat) SOUND_BLOCK;
		climbs = (hertz[i] - pitch) / (gfloat) SOUND_BLOCK;
		for (k = 0; k < SOUND_BLOCK; k++)
		{
			self->block[k] += (from + rises * (gfloat) k) * sinf (SOUND_TAU * self->phase[i]);
			self->phase[i] += (pitch + climbs * (gfloat) k) * step;
			self->phase[i] -= floorf (self->phase[i]);
		}
	}
}

static gboolean
lrg_traction_sound_render (LrgAudioSource *source,
                           gfloat         *out,
                           guint           frames,
                           guint           channels,
                           guint           sample_rate)
{
	LrgTractionSound *self = LRG_TRACTION_SOUND (source);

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
lrg_traction_sound_reset (LrgAudioSource *source)
{
	g_atomic_int_set (&LRG_TRACTION_SOUND (source)->restart, 1);
}

static void
lrg_traction_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_traction_sound_render;
	iface->reset = lrg_traction_sound_reset;
}

static void
lrg_traction_sound_class_init (LrgTractionSoundClass *klass)
{
	(void) klass;
}

static void
lrg_traction_sound_init (LrgTractionSound *self)
{
	self->rate = 48000;
	self->seed = 1;
	lrg_traction_sound_set_motor (self, 1e5f, 4, 27);
	lrg_traction_sound_set (self, 0.0f, 0.0f);
	restart (self);
}

LrgTractionSound *
lrg_traction_sound_new (guint   rate,
                        guint32 seed)
{
	LrgTractionSound *self = g_object_new (LRG_TYPE_TRACTION_SOUND, NULL);

	self->rate = CLAMP (rate, 8000u, 192000u);
	self->seed = seed;
	restart (self);
	return self;
}

void
lrg_traction_sound_set_motor (LrgTractionSound *self,
                              gfloat            watts,
                              guint             pole_pairs,
                              guint             teeth)
{
	g_return_if_fail (LRG_IS_TRACTION_SOUND (self));

	sound_put (&self->watts, watts, 1.0f, 1e7f, 1e5f);
	g_atomic_int_set (&self->pairs, (gint) CLAMP (pole_pairs, 1u, 16u));
	g_atomic_int_set (&self->teeth, (gint) MIN (teeth, 200u));
}

void
lrg_traction_sound_set (LrgTractionSound *self,
                        gfloat            rpm,
                        gfloat            load)
{
	g_return_if_fail (LRG_IS_TRACTION_SOUND (self));

	sound_put (&self->rpm, fabsf (rpm), 0.0f, 1e5f, 0.0f);
	sound_put (&self->load, fabsf (load), 0.0f, 1.0f, 0.0f);
}
