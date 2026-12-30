/* lrg-track-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Blows, and what rings by them.  A shoe comes to the sprocket and one to the ground each
 * time the chain has gone on by its pitch.  A blow gets stronger as the shoe is faster, so
 * its pressure goes with the speed, and there are as many more of them: 30 dB for ten
 * times the speed.  The plate rings at the frequencies of a free bar, 1 : 2.76 : 5.40 :
 * 8.93 (Rayleigh, The Theory of Sound, chapter 8), and a twist between them.
 *
 * How loud all is, how long it rings, how much one shoe differs from the next, and when a
 * pin squeaks are guesses.
 */

#include "config.h"

#include <string.h>

#include "lrg-track-sound.h"
#include "lrg-vehicle-sound-private.h"

#define QUIETEST  1e-7f         /* Pa, far under what one hears */
#define SMOOTH    0.04f         /* s */
#define REFERENCE 2.5f          /* m/s */
#define WEIGHT    9e4f          /* N */
#define CLANK     95.0f         /* dB at 1 m of the blows on the sprocket at REFERENCE */
#define STRIKE    96.0f         /* dB at 1 m of the blows on concrete */
#define THUD      88.0f         /* dB at 1 m of what the ground gives back low down */
#define RATTLE    87.0f         /* dB at 1 m of rollers and loose pins */
#define RUMBLE    87.0f         /* dB at 1 m */
#define SQUEAK    93.0f         /* dB at 1 m while a pin squeaks */
#define WIDTH     0.56f         /* m of the shoe that rings by @mode */
#define ROLLERS   7.0f
#define N_MODES   5u

enum
{
	PART_CLANK,
	PART_STRIKE,
	PART_THUD,
	PART_RATTLE,
	PART_RUMBLE,
	PART_SQUEAK,
	N_PARTS
};

static const gfloat mode[N_MODES] = { 410.0f, 760.0f, 1130.0f, 2210.0f, 3660.0f };
static const gfloat rings[N_MODES] = { 0.034f, 0.026f, 0.022f, 0.014f, 0.009f };      /* s */
/* the sprocket is steel on steel, the ground is softer than that */
static const gfloat tooth[N_MODES] = { 0.45f, 0.55f, 0.60f, 0.55f, 0.45f };
static const gfloat stone[N_MODES] = { 0.70f, 0.55f, 0.45f, 0.25f, 0.12f };

struct _LrgTrackSound
{
	GObject   parent_instance;

	guint     rate;
	guint32   seed;

	/* set by the game, read by the audio thread */
	gint      pitch;
	gint      width;
	gint      shoes;
	gint      hardness;
	gint      speed;
	gint      load;
	gint      slide;
	gint      restart;

	/* the audio thread's */
	gfloat    block[SOUND_BLOCK];
	guint     left;                    /* of the block */
	guint32   random;
	guint     quiet;                   /* samples */
	gfloat    now[N_PARTS];            /* Pa */
	gfloat    goes;                    /* shoes in a second */
	gfloat    far[2];                  /* shoes since the last one: sprocket, ground */
	gfloat    due[2];                  /* when the next one comes */
	guint     shoe[2];
	guint     after;                   /* samples until the pin has settled in its tooth */
	gfloat    settles;
	SoundRing plate[2][N_MODES];
	SoundRing soil;
	SoundRing loose[3];
	gfloat    low[3];
	gfloat    steady;                  /* a push that stays, which is taken off */
	gfloat    drag;                    /* how hard it is dragged, 0 to 1 */
	gfloat    cry;                     /* of a squeak: how far it is, 0 to 1 */
	gfloat    cry_step;
	gfloat    cry_pitch;               /* Hz */
	gfloat    cry_glide;
	gfloat    cry_loud;
	gfloat    cry_phase;
};

static void lrg_track_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTrackSound, lrg_track_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_track_sound_source_init))

/* -1 to 1: what is the matter with a shoe, always the same with the same one */
static gfloat
habit (LrgTrackSound *self,
       guint          shoe,
       guint          which)
{
	guint32 state = (self->seed + 1u) * 2654435761u ^ (shoe + 1u) * 2246822519u ^ (which + 1u) * 3266489917u;
	guint   i;

	state |= 1u;
	for (i = 0; i < 3; i++)
		(void) sound_random (&state);
	return sound_random (&state);
}

/* As new, but for what the game has set. */
static void
restart (LrgTrackSound *self)
{
	guint i;

	self->left = 0;
	self->quiet = G_MAXUINT / 2;
	self->goes = self->drag = 0.0f;
	self->after = 0;
	self->steady = 0.0f;
	self->settles = 0.0f;
	self->cry = 1.0f;
	self->cry_step = self->cry_phase = 0.0f;
	self->cry_pitch = 1500.0f;
	self->cry_glide = self->cry_loud = 0.0f;
	memset (self->now, 0, sizeof self->now);
	memset (self->plate, 0, sizeof self->plate);
	memset (&self->soil, 0, sizeof self->soil);
	memset (self->loose, 0, sizeof self->loose);
	memset (self->low, 0, sizeof self->low);
	self->random = self->seed * 2654435761u | 1u;
	for (i = 0; i < 8; i++)
		(void) sound_random (&self->random);
	/* two chains of one machine do not walk in step */
	self->far[0] = 0.5f + 0.5f * sound_random (&self->random);
	self->far[1] = 0.5f + 0.5f * sound_random (&self->random);
	self->due[0] = self->due[1] = 1.0f;
	self->shoe[0] = 0;
	self->shoe[1] = 3;
}

/* Pascal at 1 m of each part. */
static void
reckon (LrgTrackSound *self,
        gfloat        *parts)
{
	const gfloat speed = sound_get (&self->speed);
	const gfloat load = sound_get (&self->load);
	const gfloat hard = sound_get (&self->hardness);
	const gfloat fast = MIN (speed / REFERENCE, 4.0f);
	const gfloat heavy = powf (load / WEIGHT, 0.5f);
	/* one that creeps lays its shoes down */
	const gfloat blows = powf (fast, 1.5f) * sound_ease (speed / 0.08f);

	/* the chain goes round in the air as well, only slacker */
	parts[PART_CLANK] = sound_pascal (CLANK) * blows * (0.35f + 0.65f * MIN (heavy, 2.0f)) * (0.55f + 0.45f * hard);
	parts[PART_STRIKE] = sound_pascal (STRIKE) * blows * heavy * hard * (0.15f + 0.85f * hard);
	parts[PART_THUD] = sound_pascal (THUD) * blows * heavy * (1.0f - 0.45f * hard);
	parts[PART_RATTLE] = sound_pascal (RATTLE) * blows * (0.3f + 0.7f * MIN (heavy, 2.0f)) * (0.6f + 0.4f * hard);
	parts[PART_RUMBLE] = sound_pascal (RUMBLE) * fast * heavy * sound_ease (speed / 0.08f) * (0.7f + 0.3f * hard);
	parts[PART_SQUEAK] = sound_pascal (SQUEAK) * sound_ease (speed / 0.1f) * (0.3f + 0.7f * MIN (heavy, 1.5f));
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

static inline gfloat
chance (LrgTrackSound *self)
{
	return 0.5f + 0.5f * sound_random (&self->random);
}

/* The plate of the next shoe is hit; what the last one still does goes on in it. */
static void
tune_plate (LrgTrackSound *self,
            guint          which,
            gfloat         width)
{
	const gfloat own = 1.0f + 0.07f * habit (self, self->shoe[which], 2);
	guint        i;

	for (i = 0; i < N_MODES; i++)
		sound_ring_tune (&self->plate[which][i], mode[i] * powf (WIDTH / width, 0.8f) * own * (1.0f + 0.02f * (gfloat) i * habit (self, self->shoe[which], 3u + i)),
		                 rings[i], (gfloat) self->rate);
}

/* A pin begins to squeak, or does not. */
static void
ask_pin (LrgTrackSound *self)
{
	const gfloat dry = 0.5f + 0.5f * habit (self, self->shoe[0], 9);

	/* the driest tenth squeaks now and then on its way straight ahead too */
	if (self->cry < 1.0f || chance (self) > 0.75f * self->drag * (0.3f + 0.7f * dry) + (dry > 0.9f ? 0.35f : 0.0f))
		return;
	self->cry = 0.0f;
	self->cry_step = 1.0f / ((0.05f + 0.16f * chance (self)) * (gfloat) self->rate);
	self->cry_pitch = 1500.0f * (1.0f + 0.35f * habit (self, self->shoe[0], 10)) * (1.0f + 0.06f * sound_random (&self->random));
	self->cry_glide = 0.16f * sound_random (&self->random);
	self->cry_loud = (0.25f + 0.75f * self->drag) * (0.5f + 0.5f * chance (self));
}

static void
render_block (LrgTrackSound *self)
{
	const gfloat rate = (gfloat) self->rate;
	const gfloat step = 1.0f / rate;
	const gfloat near = 1.0f - expf (-(gfloat) SOUND_BLOCK * step / SMOOTH);
	const gfloat width = sound_get (&self->width);
	const guint  shoes = (guint) g_atomic_int_get (&self->shoes);
	const gfloat was = self->goes;
	const gfloat a = low_pass (110.0f, rate), b = low_pass (38.0f, rate);
	const gfloat dc_pass = low_pass (8.0f, rate);
	const gfloat rumbles = 1.5f * between (a, b);
	gfloat       goal[N_PARTS], from[N_PARTS], slope[N_PARTS];
	gfloat       loudest = 0.0f, most = 0.0f, tooth_hit, stone_hit, thud, rattles, rattle_hit;
	guint        i, k, m;

	memset (self->block, 0, sizeof self->block);
	reckon (self, goal);
	memcpy (from, self->now, sizeof from);
	for (i = 0; i < N_PARTS; i++)
	{
		self->now[i] += (goal[i] - self->now[i]) * near;
		if (self->now[i] < QUIETEST && goal[i] < QUIETEST)
			self->now[i] = 0.0f;
		slope[i] = (self->now[i] - from[i]) / (gfloat) SOUND_BLOCK;
		loudest = MAX (loudest, MAX (from[i], self->now[i]));
	}
	self->goes += (lrg_track_sound_get_clank_frequency (self) - was) * near;
	if (self->goes < 1e-3f)
		self->goes = 0.0f;
	self->drag += (sound_ease (sound_get (&self->slide) / 0.5f) - self->drag) * near;
	/* nothing to be heard and nothing that still rings */
	if (loudest <= 0.0f && self->quiet > self->rate / 8u)
	{
		self->cry = 1.0f;
		return;
	}

	/* hits so strong that what rings by them has a mean square of 1: each of a height of 1
	 * has a quarter of the time it rings */
	{
		const gfloat hits = MAX (0.5f * (was + self->goes), 0.2f);
		gfloat       one = 0.0f, other = 0.0f;

		for (m = 0; m < N_MODES; m++)
		{
			one += tooth[m] * tooth[m] * rings[m];
			other += stone[m] * stone[m] * rings[m];
		}
		/* one and the settling of its pin: 1 + 0.45^2; and shoes that differ */
		tooth_hit = sqrtf (4.0f / (hits * one * 1.35f));
		stone_hit = sqrtf (4.0f / (hits * other * 1.1f));
		thud = sqrtf (4.0f / (hits * 0.022f * 1.1f));
		rattles = MIN (2.0f * ROLLERS * hits, 400.0f);
		rattle_hit = sqrtf (4.0f / (rattles * 0.006f * 3.0f * 0.2f));
		rattles *= step;
	}

	for (k = 0; k < SOUND_BLOCK; k++)
	{
		const gfloat t = (gfloat) k;
		const gfloat goes = (was + (self->goes - was) * t / (gfloat) SOUND_BLOCK) * step;
		const gfloat white = sound_random (&self->random);
		gfloat       all = 0.0f, hit = 0.0f, struck = 0.0f, bump = 0.0f;

		/* the next shoe at the sprocket */
		self->far[0] += goes;
		if (self->far[0] >= self->due[0])
		{
			const gfloat before = habit (self, self->shoe[0], 0);

			self->far[0] -= self->due[0];
			self->shoe[0] = (self->shoe[0] + 1u) % shoes;
			self->due[0] = 1.0f + 0.13f * (habit (self, self->shoe[0], 0) - before) + 0.03f * sound_random (&self->random);
			tune_plate (self, 0, width);
			hit = 1.0f + 0.45f * habit (self, self->shoe[0], 1) + 0.15f * sound_random (&self->random);
			/* its pin slips to the bottom of the tooth, a tenth of a pitch later */
			self->settles = 0.45f * hit;
			self->after = (guint) CLAMP (0.1f / MAX (goes, 1e-6f), 0.004f * rate, 0.05f * rate);
			ask_pin (self);
		}
		else if (self->after > 0 && --self->after == 0)
			hit = -self->settles;
		/* and at the ground */
		self->far[1] += goes;
		if (self->far[1] >= self->due[1])
		{
			const gfloat before = habit (self, self->shoe[1], 5);

			self->far[1] -= self->due[1];
			self->shoe[1] = (self->shoe[1] + 1u) % shoes;
			self->due[1] = 1.0f + 0.16f * (habit (self, self->shoe[1], 5) - before) + 0.05f * sound_random (&self->random);
			tune_plate (self, 1, width);
			struck = 1.0f + 0.35f * habit (self, self->shoe[1], 6) + 0.25f * sound_random (&self->random);
			bump = struck;
			sound_ring_tune (&self->soil, 88.0f * (1.0f + 0.25f * sound_random (&self->random)), 0.022f, rate);
		}

		hit *= tooth_hit * (from[PART_CLANK] + slope[PART_CLANK] * t);
		struck *= stone_hit * (from[PART_STRIKE] + slope[PART_STRIKE] * t);
		for (m = 0; m < N_MODES; m++)
			all += sound_ring_step (&self->plate[0][m], (m % 2 ? -hit : hit) * tooth[m]) + sound_ring_step (&self->plate[1][m], (m % 2 ? -struck : struck) * stone[m]);
		all += sound_ring_step (&self->soil, bump * thud * (from[PART_THUD] + slope[PART_THUD] * t));

		/* rollers over joints, and all that hangs loose */
		hit = 0.0f;
		if (from[PART_RATTLE] > 0.0f && chance (self) < rattles)
		{
			hit = white * rattle_hit * (from[PART_RATTLE] + slope[PART_RATTLE] * t);
			sound_ring_tune (&self->loose[0], 620.0f * (1.0f + 0.3f * sound_random (&self->random)), 0.007f, rate);
			sound_ring_tune (&self->loose[1], 1500.0f * (1.0f + 0.3f * sound_random (&self->random)), 0.006f, rate);
			sound_ring_tune (&self->loose[2], 3100.0f * (1.0f + 0.3f * sound_random (&self->random)), 0.004f, rate);
		}
		all += sound_ring_step (&self->loose[0], hit) + sound_ring_step (&self->loose[1], hit) + sound_ring_step (&self->loose[2], hit);

		self->low[0] += (white - self->low[0]) * a;
		self->low[1] += (self->low[0] - self->low[1]) * b;
		self->low[2] += (self->low[0] - self->low[1] - self->low[2]) * a;
		/* it rolls from shoe to shoe */
		all += (from[PART_RUMBLE] + slope[PART_RUMBLE] * t) * rumbles * self->low[2] * (1.0f + 0.4f * cosf (SOUND_TAU * self->far[1]));

		/* a pin that sticks and slips */
		if (self->cry < 1.0f)
		{
			const gfloat swell = sinf (0.5f * SOUND_TAU * self->cry);
			const gfloat p = SOUND_TAU * self->cry_phase;

			all += (from[PART_SQUEAK] + slope[PART_SQUEAK] * t) * self->cry_loud * swell * swell * 1.2f
			       * (sinf (p) + 0.45f * sinf (2.0f * p) + 0.2f * sinf (3.0f * p)) * (1.0f + 0.3f * white);
			self->cry_phase += MIN (self->cry_pitch * (1.0f + self->cry_glide * self->cry) * step, 0.15f);
			self->cry_phase -= floorf (self->cry_phase);
			self->cry += self->cry_step;
		}
		self->steady += (all - self->steady) * dc_pass;
		all -= self->steady;
		self->block[k] = all;
		most = MAX (most, fabsf (all));
	}
	self->quiet = most < QUIETEST ? self->quiet + SOUND_BLOCK : 0;
}

static gboolean
lrg_track_sound_render (LrgAudioSource *source,
                        gfloat         *out,
                        guint           frames,
                        guint           channels,
                        guint           sample_rate)
{
	LrgTrackSound *self = LRG_TRACK_SOUND (source);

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
lrg_track_sound_reset (LrgAudioSource *source)
{
	g_atomic_int_set (&LRG_TRACK_SOUND (source)->restart, 1);
}

static void
lrg_track_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_track_sound_render;
	iface->reset = lrg_track_sound_reset;
}

static void
lrg_track_sound_class_init (LrgTrackSoundClass *klass)
{
	(void) klass;
}

static void
lrg_track_sound_init (LrgTrackSound *self)
{
	self->rate = 48000;
	self->seed = 1;
	lrg_track_sound_set_chain (self, 0.2f, WIDTH, 40);
	lrg_track_sound_set_ground (self, 1.0f);
	lrg_track_sound_set (self, 0.0f, 0.0f, 0.0f);
	restart (self);
}

LrgTrackSound *
lrg_track_sound_new (guint   rate,
                     guint32 seed)
{
	LrgTrackSound *self = g_object_new (LRG_TYPE_TRACK_SOUND, NULL);

	self->rate = CLAMP (rate, 8000u, 192000u);
	self->seed = seed;
	restart (self);
	return self;
}

void
lrg_track_sound_set_chain (LrgTrackSound *self,
                           gfloat         pitch,
                           gfloat         width,
                           guint          shoes)
{
	g_return_if_fail (LRG_IS_TRACK_SOUND (self));

	sound_put (&self->pitch, pitch, 0.02f, 1.0f, 0.2f);
	sound_put (&self->width, width, 0.05f, 3.0f, WIDTH);
	g_atomic_int_set (&self->shoes, (gint) CLAMP (shoes, 2u, 200u));
}

void
lrg_track_sound_set_ground (LrgTrackSound *self,
                            gfloat         hardness)
{
	g_return_if_fail (LRG_IS_TRACK_SOUND (self));

	sound_put (&self->hardness, hardness, 0.0f, 1.0f, 1.0f);
}

void
lrg_track_sound_set (LrgTrackSound *self,
                     gfloat         speed,
                     gfloat         load,
                     gfloat         slide)
{
	g_return_if_fail (LRG_IS_TRACK_SOUND (self));

	sound_put (&self->speed, fabsf (speed), 0.0f, 30.0f, 0.0f);
	sound_put (&self->load, load, 0.0f, 1e7f, 0.0f);
	sound_put (&self->slide, fabsf (slide), 0.0f, 30.0f, 0.0f);
}

gfloat
lrg_track_sound_get_clank_frequency (LrgTrackSound *self)
{
	g_return_val_if_fail (LRG_IS_TRACK_SOUND (self), 0.0f);

	return sound_get (&self->speed) / sound_get (&self->pitch);
}
