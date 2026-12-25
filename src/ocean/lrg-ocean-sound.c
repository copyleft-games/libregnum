/* lrg-ocean-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgOceanSound: noise in eight octaves whose strength the game sets and the
 * audio thread glides to, a thump and bubbles.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-ocean-sound.h"

#define BANDS   (8)          /* 63 Hz to 8 kHz */
#define VOICES  (32)
#define EVENTS  (16)

/* What the game says; each number is whole by itself. */
typedef union
{
	gfloat f;
	gint   i;
} Bits;

typedef struct
{
	gfloat impulse;
	gfloat size;
} Slap;

typedef struct
{
	gfloat re, im;            /* a ring that dies away */
	gfloat c, s;
	gfloat amp;
} Voice;

struct _LrgOceanSound
{
	GObject  parent_instance;

	guint    rate;

	/* set by the game, read by the audio thread */
	gint     wind;
	gint     below;
	gint     watts;
	gint     flow;
	gint     bubbles;
	Slap     slaps[EVENTS];
	gint     written;
	gint     read;

	/* the audio thread's */
	guint32  random;
	gfloat   b0[BANDS], a1[BANDS], a2[BANDS];
	gfloat   x1[BANDS], x2[BANDS], y1[BANDS], y2[BANDS];
	gfloat   scale[BANDS];     /* so that white noise of 1 comes out as 1 */
	gfloat   level[BANDS];
	gfloat   surge;            /* waves that come and go */
	gfloat   surge_goal;
	guint    surge_left;
	gfloat   splash;           /* what a slap throws up */
	Voice    voices[VOICES];
	guint    next;
	gfloat   due;              /* bubbles */
};

static void lrg_ocean_sound_source_init (LrgAudioSourceInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgOceanSound, lrg_ocean_sound, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_AUDIO_SOURCE, lrg_ocean_sound_source_init))

static gfloat
next_random (LrgOceanSound *self)
{
	/* xorshift, -1 to 1 */
	self->random ^= self->random << 13;
	self->random ^= self->random >> 17;
	self->random ^= self->random << 5;
	return (gfloat) self->random * (2.0f / 4294967296.0f) - 1.0f;
}

static void
put (gint  *to,
     gfloat v)
{
	Bits b;

	b.f = isfinite (v) ? v : 0.0f;
	g_atomic_int_set (to, b.i);
}

static gfloat
get (gint *from)
{
	Bits b;

	b.i = g_atomic_int_get (from);
	return b.f;
}

static void
lrg_ocean_sound_class_init (LrgOceanSoundClass *klass)
{
	(void) klass;
}

static void
lrg_ocean_sound_init (LrgOceanSound *self)
{
	self->surge = self->surge_goal = 1.0f;
}

LrgOceanSound *
lrg_ocean_sound_new (guint   rate,
                     guint32 seed)
{
	LrgOceanSound *self = g_object_new (LRG_TYPE_OCEAN_SOUND, NULL);
	guint          i;

	self->rate = CLAMP (rate, 8000u, 192000u);
	self->random = seed * 2654435761u | 1u;
	for (i = 0; i < BANDS; i++)
	{
		/* a band pass an octave wide (Bristow-Johnson) */
		const gdouble f = MIN (62.5 * (gdouble) (1u << i), 0.45 * self->rate);
		const gdouble w = 2.0 * G_PI * f / self->rate;
		const gdouble alpha = sin (w) * sinh (0.5 * G_LN2 * w / sin (w));
		const gdouble a0 = 1.0 + alpha;

		self->b0[i] = (gfloat) (alpha / a0);
		self->a1[i] = (gfloat) (-2.0 * cos (w) / a0);
		self->a2[i] = (gfloat) ((1.0 - alpha) / a0);
		/* what it leaves of noise with a variance of 1/3, counted out */
		{
			gdouble x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0, sum = 0.0;
			guint   n;

			for (n = 0; n < 40000; n++)
			{
				const gdouble x = n == 0 ? 1.0 : 0.0;
				const gdouble y = self->b0[i] * (x - x2) - self->a1[i] * y1 - self->a2[i] * y2;

				sum += y * y;
				x2 = x1;
				x1 = x;
				y2 = y1;
				y1 = y;
			}
			self->scale[i] = (gfloat) (1.0 / sqrt (sum / 3.0));
		}
	}
	return self;
}

void
lrg_ocean_sound_set_sea (LrgOceanSound *self,
                         gfloat         wind,
                         gboolean       below)
{
	g_return_if_fail (LRG_IS_OCEAN_SOUND (self));
	put (&self->wind, CLAMP (wind, 0.0f, 80.0f));
	g_atomic_int_set (&self->below, below != FALSE);
}

void
lrg_ocean_sound_set_surf (LrgOceanSound *self,
                          gfloat         watts)
{
	g_return_if_fail (LRG_IS_OCEAN_SOUND (self));
	put (&self->watts, CLAMP (watts, 0.0f, 1e9f));
}

void
lrg_ocean_sound_slap (LrgOceanSound *self,
                      gfloat         impulse,
                      gfloat         size)
{
	const gint at = LRG_IS_OCEAN_SOUND (self) ? g_atomic_int_get (&self->written) : 0;

	g_return_if_fail (LRG_IS_OCEAN_SOUND (self));
	if (!(impulse > 0.0f) || !isfinite (impulse) || !isfinite (size))
		return;
	/* when too many wait the new one is not heard */
	if ((guint) (at - g_atomic_int_get (&self->read)) >= EVENTS)
		return;
	self->slaps[(guint) at % EVENTS].impulse = MIN (impulse, 1e6f);
	self->slaps[(guint) at % EVENTS].size = CLAMP (size, 0.05f, 100.0f);
	g_atomic_int_set (&self->written, (gint) ((guint) at + 1u));
}

void
lrg_ocean_sound_set_breath (LrgOceanSound *self,
                            gfloat         flow,
                            gfloat         bubbles)
{
	g_return_if_fail (LRG_IS_OCEAN_SOUND (self));
	put (&self->flow, CLAMP (flow, -0.05f, 0.05f));
	put (&self->bubbles, CLAMP (bubbles, 0.0f, 1.0f));
}

static void
ring (LrgOceanSound *self,
      gfloat         frequency,
      gfloat         seconds,
      gfloat         amplitude)
{
	Voice       *v = &self->voices[self->next++ % VOICES];
	const gfloat w = 2.0f * (gfloat) G_PI * MIN (frequency, 0.45f * (gfloat) self->rate) / (gfloat) self->rate;
	const gfloat keep = expf (-1.0f / (seconds * (gfloat) self->rate));

	v->c = keep * cosf (w);
	v->s = keep * sinf (w);
	v->amp = amplitude;
	v->re = 1.0f;
	v->im = 0.0f;
}

/* How strong each octave has to be now, Pa. */
static void
find_levels (LrgOceanSound *self,
             gfloat        *goal)
{
	const gfloat wind = get (&self->wind);
	const gfloat watts = get (&self->watts);
	const gfloat flow = fabsf (get (&self->flow));
	guint        i;

	for (i = 0; i < BANDS; i++)
	{
		const gfloat khz = 0.0625f * (gfloat) (1u << i);
		gfloat       square = 0.0f;

		if (wind > 0.0f)
		{
			if (g_atomic_int_get (&self->below))
			{
				/* dB re 1 uPa2/Hz, over an octave */
				const gfloat db = 50.0f + 7.5f * sqrtf (wind) + 20.0f * log10f (khz) - 40.0f * log10f (khz + 0.4f) +
				                  10.0f * log10f (707.1f * khz);

				square += powf (10.0f, 0.1f * db) * 1e-12f;
			}
			else
			{
				/* 55 dB where 1 % is white, most of it about 500 Hz: an estimate */
				const gfloat white = MIN (3.84e-6f * powf (wind, 3.41f), 0.5f);
				const gfloat off = log2f (khz / 0.5f);

				square += 4e-10f * powf (10.0f, 5.5f) * white / 0.01f * 0.4f * expf (-0.35f * off * off) * self->surge;
			}
		}
		if (watts > 0.0f)
		{
			/* a two millionth of what breaks is heard: 70 dB 30 m from a beach
			 * where a kilowatt a metre comes in.  An estimate too. */
			const gfloat off = log2f (khz / 0.4f);
			const gfloat sound = 5e-7f * watts;

			square += sound * 415.0f / (2.0f * (gfloat) G_PI) * 0.35f * expf (-0.25f * off * off);
		}
		if (flow > 2e-5f && khz > 0.2f)
		{
			/* 22 dB at 1 m for half a litre a second, and steeply more */
			const gfloat off = log2f (khz / 1.0f);

			square += 4e-10f * powf (10.0f, 2.2f) * powf (flow / 5e-4f, 3.5f) * 0.4f * expf (-0.4f * off * off);
		}
		if (self->splash > 1e-7f)
		{
			const gfloat off = log2f (khz / 1.0f);

			square += self->splash * self->splash * 0.3f * expf (-0.2f * off * off);
		}
		goal[i] = sqrtf (square);
	}
}

void
lrg_ocean_sound_render (LrgOceanSound *self,
                        gfloat        *out,
                        guint          n)
{
	const gfloat step = 1.0f / (gfloat) (self != NULL ? self->rate : 1u);
	guint        done = 0;

	g_return_if_fail (LRG_IS_OCEAN_SOUND (self));
	g_return_if_fail (out != NULL || n == 0);
	memset (out, 0, n * sizeof (gfloat));
	/* slaps that have come in */
	while (g_atomic_int_get (&self->read) != g_atomic_int_get (&self->written))
	{
		const guint  at = (guint) g_atomic_int_get (&self->read);
		const Slap   slap = self->slaps[at % EVENTS];
		/* the water that is moved shuts in air that rings, lower for large
		 * things; the pressure at 1 m goes with the change of force */
		const gfloat f = 160.0f / sqrtf (MAX (slap.size, 0.1f));
		const gfloat p = MIN (4e-3f * slap.impulse, 20.0f);

		ring (self, f, 0.06f, p);
		ring (self, 2.7f * f, 0.03f, 0.4f * p);
		self->splash = MIN (self->splash + 0.35f * p, 10.0f);
		g_atomic_int_set (&self->read, (gint) (at + 1u));
	}
	while (done < n)
	{
		const guint block = MIN (n - done, 64u);
		gfloat      goal[BANDS];
		gfloat     *to = out + done;
		gboolean    noisy = FALSE;
		guint       i, k;

		if (self->surge_left <= block)
		{
			/* crests come by every few seconds */
			self->surge_goal = 0.4f + 0.6f * (next_random (self) + 1.0f);
			self->surge_left = (guint) ((1.5f + next_random (self)) * (gfloat) self->rate) + block;
		}
		self->surge_left -= block;
		self->surge += (self->surge_goal - self->surge) * (1.0f - expf (-1.2f * step * (gfloat) block));
		self->splash *= expf (-7.0f * step * (gfloat) block);
		find_levels (self, goal);
		for (k = 0; k < BANDS; k++)
		{
			self->level[k] += (goal[k] - self->level[k]) * (1.0f - expf (-step * (gfloat) block / 0.015f));
			noisy = noisy || self->level[k] > 1e-7f;
		}
		if (noisy)
			for (i = 0; i < block; i++)
			{
				const gfloat x = next_random (self);
				gfloat       y = 0.0f;

				for (k = 0; k < BANDS; k++)
				{
					const gfloat v = self->b0[k] * (x - self->x2[k]) - self->a1[k] * self->y1[k] - self->a2[k] * self->y2[k];

					self->x2[k] = self->x1[k];
					self->x1[k] = x;
					self->y2[k] = self->y1[k];
					self->y1[k] = v;
					y += v * self->scale[k] * self->level[k];
				}
				to[i] += y;
			}
		/* what is breathed out under water: bubbles of a centimetre, each rings
		 * at 3.26 / r (Minnaert 1933) */
		{
			const gfloat gas = get (&self->bubbles);

			self->due += gas * step * (gfloat) block / 6e-6f;
			while (self->due > 1.0f)
			{
				const gfloat r = 0.008f * (1.0f + 0.5f * next_random (self));

				self->due -= 1.0f;
				if (self->due > 8.0f)
					self->due = 8.0f;
				ring (self, 3.26f / r, 0.012f, 0.05f * (1.0f + 0.6f * next_random (self)));
			}
		}
		for (k = 0; k < VOICES; k++)
		{
			Voice *v = &self->voices[k];

			if (v->amp == 0.0f)
				continue;
			for (i = 0; i < block; i++)
			{
				const gfloat re = v->re * v->c - v->im * v->s;

				v->im = v->re * v->s + v->im * v->c;
				v->re = re;
				to[i] += v->amp * v->im;
			}
			if (v->re * v->re + v->im * v->im < 1e-9f)
				v->amp = 0.0f;
		}
		done += block;
	}
}

static gboolean
lrg_ocean_sound_source_render (LrgAudioSource *source,
                               gfloat         *out,
                               guint           frames,
                               guint           channels,
                               guint           sample_rate)
{
	gfloat part[256];

	(void) sample_rate;
	while (frames > 0)
	{
		const guint n = MIN (frames, G_N_ELEMENTS (part));
		guint       i;
		guint       c;

		lrg_ocean_sound_render (LRG_OCEAN_SOUND (source), part, n);
		for (i = 0; i < n; i++)
			for (c = 0; c < channels; c++)
				out[i * channels + c] += part[i];
		out += n * channels;
		frames -= n;
	}
	return TRUE;
}

static void
lrg_ocean_sound_source_init (LrgAudioSourceInterface *iface)
{
	iface->render = lrg_ocean_sound_source_render;
}
