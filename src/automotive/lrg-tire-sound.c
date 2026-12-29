/* lrg-tire-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Rolling is noise in eight octaves, each as loud as CNOSSOS-EU has it for the speed
 * (Directive (EU) 2015/996, appendix F, table F-1, cars).  Water adds what Rathe
 * measured (1966) and grows slower with speed (Underwood, TRRL LR 601, 1973).  Squealing begins at
 * a slide of 0.8 to 1 m/s at any speed (Nippon Gomu Kyokaishi 67-2, 1994).  How loud a
 * squeal, stones, mud and the wind are is a guess, and marked as one below.
 */

#include "config.h"

#include <string.h>

#include "lrg-tire-sound.h"
#include "lrg-vehicle-sound-private.h"

#define QUIETEST   1e-7f        /* Pa, far under what one hears */
#define N_BANDS    8u
#define N_STONES   12u
#define N_BUBBLES  4u
#define SMOOTH     0.02f        /* s */
#define REFERENCE  (70.0f / 3.6f)        /* m/s, of the table */
#define CAR_LOAD   4000.0f      /* N on a tire of the cars that were measured */
#define TO_TIRE    14.0f        /* dB from the power of a car to one tire 1 m away: 6 and 8 */
#define ASPHALT    0.3f         /* its roughness */
#define SQUEAL     97.0f        /* dB at 1 m of a tire at 2 m/s: a guess */
#define SCRUB      84.0f        /* dB at 1 m of one that slides at 5 m/s: a guess */
#define WIND       78.0f        /* dB at 1 m beside a car at 100 km/h: a guess */

enum
{
	PART_TREAD = N_BANDS,
	PART_STONES,
	PART_BUBBLES,
	PART_SQUEAL,
	PART_SCRUB,
	PART_WIND,
	N_PARTS
};

/* dB of power of a car at 70 km/h, and dB for ten times the speed */
static const gfloat level_at_70[N_BANDS] = { 79.7f, 85.7f, 84.5f, 90.2f, 97.3f, 93.9f, 84.1f, 74.3f };
static const gfloat level_grows[N_BANDS] = { 30.0f, 41.5f, 38.9f, 25.7f, 32.5f, 37.2f, 39.0f, 40.0f };
/* how splashing water is shared, as mean squares: it is above 1 kHz (Rathe), the rest a guess */
static const gfloat splash[N_BANDS] = { 0.0f, 0.0f, 0.0f, 0.02f, 0.13f, 0.30f, 0.37f, 0.18f };

/* What the tire is and does, as one reads it. */
typedef struct
{
	gfloat radius;
	gfloat tread;
	gfloat roughness;
	gfloat looseness;
	gfloat wetness;
	gfloat speed;
	gfloat slide;
	gfloat load;
	gfloat wind;
	gfloat drag_area;
} Now;

/* An octave: b (x - x2) + c y1 - d y2, twice, so that a loud one is not heard in the
 * place of its neighbours */
typedef struct
{
	gfloat b;
	gfloat c;
	gfloat d;
	gfloat scale;
	gfloat y1;
	gfloat y2;
	gfloat z1;
	gfloat z2;
} Band;

struct _LrgTireSound
{
	GObject   parent_instance;

	guint     rate;
	guint32   seed;

	/* set by the game, read by the audio thread */
	gint      radius;
	gint      tread;
	gint      roughness;
	gint      looseness;
	gint      wetness;
	gint      speed;
	gint      slide;
	gint      load;
	gint      wind;
	gint      drag_area;
	gint      restart;

	/* the audio thread's */
	gfloat    block[SOUND_BLOCK];
	guint     left;                    /* of the block */
	guint32   random;
	guint     quiet;                   /* samples */
	gfloat    now[N_PARTS];
	Band      band[N_BANDS];
	gfloat    white[2];
	gfloat    tread_phase;
	gfloat    tread_pitch;             /* no two blocks of a tread are as long */
	SoundRing stone[N_STONES];
	SoundRing bubble[N_BUBBLES];
	guint     next_stone;
	guint     next_bubble;
	gfloat    voice;                   /* of this very tire */
	gfloat    wander[2];
	gfloat    shiver;
	gfloat    pitch[2];                /* Hz */
	gfloat    phase[2];
	gfloat    rub[2];
	gfloat    gust;
	gfloat    air[3];
};

static void lrg_tire_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgTireSound, lrg_tire_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_tire_sound_source_init))

/* ========================================================================== */
/* How loud                                                                   */
/* ========================================================================== */

/* Mean square of rolling on dry asphalt in an octave, Pa2. */
static gfloat
rolling (guint  band,
         gfloat speed,
         gfloat load)
{
	const gfloat pascal = sound_pascal (level_at_70[band] - TO_TIRE + level_grows[band] * log10f (speed / REFERENCE));

	/* a wheel that creeps is not heard at all */
	return pascal * pascal * load / CAR_LOAD * sound_ease (speed / 0.5f);
}

gfloat
lrg_tire_sound_get_rolling_level (gfloat speed,
                                  gfloat load)
{
	gfloat sum = 0.0f;
	guint  i;

	speed = fabsf (speed);
	if (!isfinite (speed) || !isfinite (load) || speed < 0.01f || load <= 0.0f)
		return 0.0f;
	for (i = 0; i < N_BANDS; i++)
		sum += rolling (i, MIN (speed, 150.0f), MIN (load, 1e6f));
	return sound_decibel (sqrtf (sum));
}

gfloat
lrg_tire_sound_get_squeal (gfloat slide,
                           gfloat load,
                           gfloat looseness,
                           gfloat wetness)
{
	if (!isfinite (slide) || !isfinite (load) || !isfinite (looseness) || !isfinite (wetness))
		return 0.0f;
	return sound_ease ((fabsf (slide) - 0.5f) / 0.5f) * sound_ease (load / 1500.0f)
	       * (1.0f - sound_ease (looseness / 0.25f)) * (1.0f - sound_ease (wetness / 0.5f));
}

static void
read_now (LrgTireSound *self,
          Now          *now)
{
	now->radius = sound_get (&self->radius);
	now->tread = sound_get (&self->tread);
	now->roughness = sound_get (&self->roughness);
	now->looseness = sound_get (&self->looseness);
	now->wetness = sound_get (&self->wetness);
	now->speed = sound_get (&self->speed);
	now->slide = sound_get (&self->slide);
	now->load = sound_get (&self->load);
	now->wind = sound_get (&self->wind);
	now->drag_area = sound_get (&self->drag_area);
}

/* Pascal at 1 m of each part. */
static void
reckon (const Now *now,
        gfloat    *parts)
{
	const gfloat soft = now->looseness * (1.0f - now->roughness);
	const gfloat firm = 1.0f - now->looseness;
	const gfloat rough = now->roughness - ASPHALT;
	gfloat       roll = 0.0f;
	gfloat       churn = 0.0f;
	guint        i;

	memset (parts, 0, N_PARTS * sizeof *parts);
	if (now->load > 0.0f)
	{
		/* stones and mud are moved by the slide as well */
		const gfloat stir = MIN (now->speed + 2.0f * now->slide, 150.0f);

		if (now->speed > 0.01f)
		{
			gfloat water;

			for (i = 0; i < N_BANDS; i++)
			{
				parts[i] = rolling (i, now->speed, now->load);
				roll += parts[i];
			}
			/* 15 dB more on a smooth road and 8 on a rough one, with 26 dB for ten
			 * times the speed in the place of 34 */
			water = 15.0f - 7.0f * MIN (now->roughness / 0.6f, 1.0f) - 8.5f * log10f (now->speed / REFERENCE);
			water = roll * (powf (10.0f, MIN (water, 25.0f) / 10.0f) - 1.0f) * now->wetness * now->wetness * (1.0f - 0.9f * now->looseness);
			for (i = 0; i < N_BANDS; i++)
			{
				/* a guess: coarse ground drums, loose ground swallows what is high */
				gfloat more = i < 4 ? 10.0f * rough : i == 4 ? 5.0f * rough : 0.0f;

				more -= (i < 4 ? 0.0f : 12.0f) * now->looseness + 8.0f * soft;
				parts[i] = parts[i] * powf (10.0f, more / 10.0f) + MAX (water, 0.0f) * splash[i];
			}
		}
		if (stir > 0.01f)
			for (i = 0; i < N_BANDS; i++)
				churn += rolling (i, stir, now->load);
	}
	for (i = 0; i < N_BANDS; i++)
		parts[i] = sqrtf (parts[i]);
	roll = sqrtf (roll);
	churn = sqrtf (churn);

	/* the rest is a guess, against rolling on asphalt */
	parts[PART_TREAD] = roll * now->tread * (0.15f + 0.85f * now->tread) * firm;
	parts[PART_STONES] = churn * now->looseness * (0.25f + 1.35f * now->roughness) * (1.0f - 0.75f * now->wetness * (1.0f - now->roughness));
	parts[PART_BUBBLES] = churn * soft * now->wetness;
	if (now->slide > 0.0f && now->load > 0.0f)
	{
		const gfloat heavy = sqrtf (now->load / CAR_LOAD);

		parts[PART_SQUEAL] = sound_pascal (SQUEAL) * heavy * sqrtf (MIN (now->slide / 2.0f, 4.0f)) * (1.0f - 0.55f * sound_ease ((now->slide - 5.0f) / 12.0f))
		                     * lrg_tire_sound_get_squeal (now->slide, now->load, now->looseness, now->wetness);
		parts[PART_SCRUB] = sound_pascal (SCRUB) * heavy * MIN (now->slide / 5.0f, 6.0f) * firm * (1.0f - 0.6f * now->wetness);
	}
	/* small swirls on a body: the sixth power of the speed (Curle, 1955) */
	if (now->wind > 0.01f)
		parts[PART_WIND] = sound_pascal (WIND) * powf (now->wind / 27.8f, 3.0f) * sqrtf (now->drag_area / 0.65f);
}

/* ========================================================================== */
/* The game's side                                                            */
/* ========================================================================== */

void
lrg_tire_sound_set_tire (LrgTireSound *self,
                         gfloat        radius,
                         gfloat        tread)
{
	g_return_if_fail (LRG_IS_TIRE_SOUND (self));

	sound_put (&self->radius, radius, 0.1f, 2.0f, 0.32f);
	sound_put (&self->tread, tread, 0.0f, 1.0f, 0.3f);
}

void
lrg_tire_sound_set_ground (LrgTireSound *self,
                           gfloat        roughness,
                           gfloat        looseness,
                           gfloat        wetness)
{
	g_return_if_fail (LRG_IS_TIRE_SOUND (self));

	sound_put (&self->roughness, roughness, 0.0f, 1.0f, ASPHALT);
	sound_put (&self->looseness, looseness, 0.0f, 1.0f, 0.0f);
	sound_put (&self->wetness, wetness, 0.0f, 1.0f, 0.0f);
}

void
lrg_tire_sound_set (LrgTireSound *self,
                    gfloat        speed,
                    gfloat        slide,
                    gfloat        load)
{
	g_return_if_fail (LRG_IS_TIRE_SOUND (self));

	sound_put (&self->speed, fabsf (speed), 0.0f, 150.0f, 0.0f);
	sound_put (&self->slide, fabsf (slide), 0.0f, 150.0f, 0.0f);
	sound_put (&self->load, load, 0.0f, 1e6f, 0.0f);
}

void
lrg_tire_sound_set_wind (LrgTireSound *self,
                         gfloat        speed,
                         gfloat        drag_area)
{
	g_return_if_fail (LRG_IS_TIRE_SOUND (self));

	sound_put (&self->wind, fabsf (speed), 0.0f, 150.0f, 0.0f);
	sound_put (&self->drag_area, drag_area, 0.0f, 100.0f, 0.65f);
}

/* ========================================================================== */
/* The audio thread's side                                                    */
/* ========================================================================== */

/* As new, but for what the game has set. */
static void
restart (LrgTireSound *self)
{
	guint i;

	self->left = 0;
	self->quiet = G_MAXUINT / 2;
	memset (self->now, 0, sizeof self->now);
	memset (self->white, 0, sizeof self->white);
	memset (self->stone, 0, sizeof self->stone);
	memset (self->bubble, 0, sizeof self->bubble);
	memset (self->wander, 0, sizeof self->wander);
	memset (self->phase, 0, sizeof self->phase);
	memset (self->rub, 0, sizeof self->rub);
	memset (self->air, 0, sizeof self->air);
	self->next_stone = self->next_bubble = 0;
	self->tread_phase = self->shiver = self->gust = 0.0f;
	self->tread_pitch = 1.0f;
	self->pitch[0] = self->pitch[1] = 900.0f;
	self->random = self->seed * 2654435761u | 1u;
	for (i = 0; i < 8; i++)
		(void) sound_random (&self->random);
	self->voice = 1.0f + 0.08f * sound_random (&self->random);
	for (i = 0; i < N_BANDS; i++)
		self->band[i].y1 = self->band[i].y2 = self->band[i].z1 = self->band[i].z2 = 0.0f;
}

static inline gfloat
band_step (Band  *band,
           gfloat difference)
{
	const gfloat y = band->b * difference + band->c * band->y1 - band->d * band->y2;
	const gfloat z = band->b * (y - band->y2) + band->c * band->z1 - band->d * band->z2;

	band->y2 = band->y1;
	band->y1 = y;
	band->z2 = band->z1;
	band->z1 = z;
	return z;
}

/* Its rate, once and for all. */
static void
tune (LrgTireSound *self,
      guint         rate)
{
	guint i;
	guint k;

	self->rate = rate;
	for (i = 0; i < N_BANDS; i++)
	{
		Band        *band = &self->band[i];
		const gfloat hertz = 63.0f * (gfloat) (1u << i);
		const gfloat w = SOUND_TAU * hertz / (gfloat) rate;
		const gfloat a = 0.5f * sinf (w) / 1.1f;
		gdouble      sum = 0.0;

		memset (band, 0, sizeof *band);
		/* one that is too high for the rate stays away */
		if (hertz > 0.4f * (gfloat) rate)
			continue;
		band->b = a / (1.0f + a);
		band->c = 2.0f * cosf (w) / (1.0f + a);
		band->d = (1.0f - a) / (1.0f + a);
		/* noise from -1 to 1 has a mean square of 1/3; what is let through of it is
		 * the energy of the answer to a single hit */
		for (k = 0; k < rate / 8; k++)
		{
			const gfloat z = band_step (band, k == 0 ? 1.0f : k == 2 ? -1.0f : 0.0f);

			sum += (gdouble) (z * z);
		}
		/* neighbours are half a turn apart where they meet: every other one is
		 * turned round, or they would take each other away. So they add 1 dB, which
		 * goes off again */
		band->scale = (i % 2 ? -0.89f : 0.89f) * sqrtf (3.0f / (gfloat) sum);
	}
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
chance (LrgTireSound *self)
{
	return 0.5f + 0.5f * sound_random (&self->random);
}

static void
render_block (LrgTireSound *self)
{
	const gfloat rate = (gfloat) self->rate;
	const gfloat step = 1.0f / rate;
	const gfloat span = (gfloat) SOUND_BLOCK * step;
	const gfloat near = 1.0f - expf (-span / SMOOTH);
	Now          now;
	gfloat       goal[N_PARTS];
	gfloat       from[N_PARTS];
	gfloat       slope[N_PARTS];
	gfloat       loudest = 0.0f;
	gfloat       wanted = 0.0f;
	gfloat       most = 0.0f;
	gfloat       tread;            /* blocks in a sample */
	gfloat       stones;           /* in a sample */
	gfloat       stone_hit;
	gfloat       bubbles;
	gfloat       bubble_hit;
	gfloat       from_pitch[2];
	gfloat       rub_low;
	gfloat       rub_high;
	gfloat       rub_scale;
	gfloat       air_low;
	gfloat       air_high;
	gfloat       air_scale;
	gfloat       flutter[2];       /* before and after */
	gfloat       gust[2];
	guint        i;
	guint        k;

	memset (self->block, 0, sizeof self->block);
	read_now (self, &now);
	reckon (&now, goal);
	memcpy (from, self->now, sizeof from);
	for (i = 0; i < N_PARTS; i++)
	{
		self->now[i] += (goal[i] - self->now[i]) * near;
		if (self->now[i] < QUIETEST && goal[i] < QUIETEST)
			self->now[i] = 0.0f;
		slope[i] = (self->now[i] - from[i]) / (gfloat) SOUND_BLOCK;
		loudest = MAX (loudest, MAX (from[i], self->now[i]));
		wanted = MAX (wanted, goal[i]);
	}
	/* nothing to be heard, nothing to come and nothing that still rings */
	if (loudest <= 0.0f && wanted < QUIETEST && self->quiet > self->rate / 8)
		return;

	tread = MIN (now.speed / (SOUND_TAU * now.radius) * (75.0f - 43.0f * now.tread) * step, 0.2f);
	{
		const gfloat stir = MIN (now.speed + 2.0f * now.slide, 60.0f);

		/* fine grains are many, coarse ones few */
		stones = MIN (stir * (90.0f - 50.0f * now.roughness) * step, 0.2f);
		stone_hit = 1.9f * sqrtf (4.0f / (MAX (stones * rate, 8.0f) * 0.0012f));
		bubbles = MIN (stir * 5.0f, 45.0f) * step;
		bubble_hit = 1.9f * sqrtf (4.0f / (MAX (bubbles * rate, 8.0f) * 0.012f));
	}

	/* a squeal: 900 Hz of a car's tire, lower under more load, that never stays */
	flutter[0] = 1.0f + 0.8f * self->shiver;
	self->shiver += (sound_random (&self->random) - self->shiver) * MIN (span / 0.012f, 1.0f);
	for (i = 0; i < 2; i++)
	{
		gfloat aim;

		self->wander[i] += (sound_random (&self->random) - self->wander[i]) * MIN (span / 0.12f, 1.0f);
		aim = 900.0f * self->voice * powf (CLAMP (now.load / CAR_LOAD, 0.2f, 10.0f), -0.12f) * (1.0f + 0.1f * now.slide / (now.slide + 4.0f));
		aim *= (1.0f + 0.9f * self->wander[i] + 0.12f * self->shiver) * (i ? 1.045f : 1.0f);
		from_pitch[i] = self->pitch[i];
		self->pitch[i] += (CLAMP (aim, 600.0f, 1200.0f) - self->pitch[i]) * near;
	}
	flutter[1] = 1.0f + 0.8f * self->shiver;
	gust[0] = 1.0f + 2.0f * self->gust;
	self->gust += (sound_random (&self->random) - self->gust) * MIN (span / 0.4f, 1.0f);
	gust[1] = 1.0f + 2.0f * self->gust;

	rub_low = low_pass (2500.0f, rate);
	rub_high = low_pass (400.0f, rate);
	rub_scale = between (rub_low, rub_high);
	air_low = low_pass (CLAMP (25.0f * now.wind, 100.0f, 3000.0f), rate);
	air_high = low_pass (50.0f, rate);
	air_scale = between (air_low, air_high);

	for (k = 0; k < SOUND_BLOCK; k++)
	{
		const gfloat t = (gfloat) k;
		const gfloat u = t / (gfloat) SOUND_BLOCK;
		const gfloat white = sound_random (&self->random);
		const gfloat other = sound_random (&self->random);
		gfloat       all = 0.0f;
		gfloat       hit;

		for (i = 0; i < N_BANDS; i++)
			all += (from[i] + slope[i] * t) * self->band[i].scale * band_step (&self->band[i], white - self->white[1]);
		self->white[1] = self->white[0];
		self->white[0] = white;

		if (from[PART_TREAD] > 0.0f)
		{
			const gfloat p = SOUND_TAU * self->tread_phase;

			all += (from[PART_TREAD] + slope[PART_TREAD] * t) * (1.25f * sinf (p) + 0.6f * sinf (2.0f * p));
			self->tread_phase += tread * self->tread_pitch;
			if (self->tread_phase >= 1.0f)
			{
				self->tread_phase -= 1.0f;
				self->tread_pitch = 1.0f + 0.07f * sound_random (&self->random);
			}
		}

		/* a stone is hit, or a bubble bursts, and rings for a moment */
		if (from[PART_STONES] > 0.0f || self->quiet == 0)
		{
			for (i = 0; i < N_STONES; i++)
			{
				hit = 0.0f;
				if (i == self->next_stone && from[PART_STONES] > 0.0f && chance (self) < stones)
				{
					const gfloat size = chance (self);

					sound_ring_tune (&self->stone[i], (900.0f + 1300.0f * now.roughness) * (0.6f + 2.4f * size), 0.0018f - 0.0012f * size, rate);
					hit = (from[PART_STONES] + slope[PART_STONES] * t) * stone_hit * other * fabsf (other) * (1.5f - size);
					self->next_stone = (i + 1u) % N_STONES;
				}
				all += sound_ring_step (&self->stone[i], hit);
			}
			for (i = 0; i < N_BUBBLES; i++)
			{
				hit = 0.0f;
				if (i == self->next_bubble && from[PART_BUBBLES] > 0.0f && chance (self) < bubbles)
				{
					sound_ring_tune (&self->bubble[i], 130.0f + 420.0f * chance (self), 0.012f, rate);
					hit = (from[PART_BUBBLES] + slope[PART_BUBBLES] * t) * bubble_hit * other;
					self->next_bubble = (i + 1u) % N_BUBBLES;
				}
				all += sound_ring_step (&self->bubble[i], hit);
			}
		}

		/* rubber that sticks, is dragged along and lets go */
		if (from[PART_SQUEAL] > 0.0f)
		{
			gfloat cry = 0.0f;

			for (i = 0; i < 2; i++)
			{
				const gfloat p = SOUND_TAU * self->phase[i];
				const gfloat one = sinf (p);
				const gfloat two = 2.0f * one * cosf (p);

				/* and half of the second harmonic, a quarter of the third, an eighth of the fourth */
				cry += (i ? 0.5f : 1.0f) * (one + 0.5f * two + 0.25f * one * (3.0f - 4.0f * one * one) + 0.25f * two * (1.0f - 2.0f * one * one));
				self->phase[i] += (from_pitch[i] + (self->pitch[i] - from_pitch[i]) * u) * step;
				self->phase[i] -= floorf (self->phase[i]);
			}
			all += (from[PART_SQUEAL] + slope[PART_SQUEAL] * t) * 1.1f * cry * (flutter[0] + (flutter[1] - flutter[0]) * u) * (1.0f + 0.25f * other);
		}
		self->rub[0] += (other - self->rub[0]) * rub_low;
		self->rub[1] += (other - self->rub[1]) * rub_high;
		all += (from[PART_SCRUB] + slope[PART_SCRUB] * t) * rub_scale * (self->rub[0] - self->rub[1]);

		self->air[0] += (other - self->air[0]) * air_low;
		self->air[1] += (self->air[0] - self->air[1]) * air_high;
		self->air[2] += (self->air[0] - self->air[1] - self->air[2]) * air_low;
		all += (from[PART_WIND] + slope[PART_WIND] * t) * (gust[0] + (gust[1] - gust[0]) * u) * 1.35f * air_scale * self->air[2];

		self->block[k] = all;
		most = MAX (most, fabsf (all));
	}
	self->quiet = most < QUIETEST ? self->quiet + SOUND_BLOCK : 0;
}

static gboolean
lrg_tire_sound_render (LrgAudioSource *source,
                       gfloat         *out,
                       guint           frames,
                       guint           channels,
                       guint           sample_rate)
{
	LrgTireSound *self = LRG_TIRE_SOUND (source);

	(void) sample_rate;
	if (g_atomic_int_compare_and_exchange (&self->restart, 1, 0))
		restart (self);
	while (frames > 0)
	{
		guint n;
		guint i;
		guint c;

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

static void
lrg_tire_sound_reset (LrgAudioSource *source)
{
	/* the audio thread does it, before it renders the next time */
	g_atomic_int_set (&LRG_TIRE_SOUND (source)->restart, 1);
}

static void
lrg_tire_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_tire_sound_render;
	iface->reset = lrg_tire_sound_reset;
}

static void
lrg_tire_sound_class_init (LrgTireSoundClass *klass)
{
	(void) klass;
}

static void
lrg_tire_sound_init (LrgTireSound *self)
{
	/* also one that g_object_new() made */
	tune (self, 48000);
	lrg_tire_sound_set_tire (self, 0.32f, 0.3f);
	lrg_tire_sound_set_ground (self, ASPHALT, 0.0f, 0.0f);
	lrg_tire_sound_set_wind (self, 0.0f, 0.65f);
	restart (self);
}

LrgTireSound *
lrg_tire_sound_new (guint   rate,
                    guint32 seed)
{
	LrgTireSound *self = g_object_new (LRG_TYPE_TIRE_SOUND, NULL);

	tune (self, CLAMP (rate, 8000u, 192000u));
	self->seed = seed;
	restart (self);
	return self;
}
