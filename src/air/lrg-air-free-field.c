/* lrg-air-free-field.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two rings of pointers pass voices to the audio thread and back, so that
 * they are made and freed on the other one.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-air-free-field.h"
#include "lrg-air-paths.h"
#include "lrg-air-synth-private.h"
#include "lrg-air-convolver-private.h"

typedef struct
{
	gint64  start;         /* sample of the clock */
	guint   n;
	gfloat  p[];
} Voice;

#define RING (LRG_AIR_FREE_FIELD_VOICES * 2)

/* samples a filter begins before what it delays by parts of one */
#define EARLY  (16)
/* s a sound of a live level is played late, so that none is too late */
#define MARGIN (0.03)
/* s: a sound that takes longer, or an echo that is later by more, is not
 * heard: at 1 / r there is nothing left of it */
#define LONGEST       (3600.0)
#define LONGEST_AFTER (10.0)
/* s the clocks may drift apart before they are set anew */
#define DRIFT  (0.05)

typedef struct
{
	Voice *slot[RING];
	gint   head;           /* written by one side */
	gint   tail;           /* written by the other */
} Ring;

struct _LrgAirFreeField
{
	LrgAudioEffect  parent_instance;
	gfloat          listener[3];
	gfloat          ground;
	LrgAirMaterial *material;
	guint           n_out;             /* voices not yet back, main thread */
	Ring            come;
	Ring            go;
	Voice          *playing[LRG_AIR_FREE_FIELD_VOICES];
	guint           n_playing;
	gdouble         clock;             /* samples at 48 kHz, the audio thread's */
	gint            shown_clock;       /* in blocks of 16 samples, for others */
	gdouble         offset;            /* seconds from the level's time to the clock */
	gboolean        following;
};

G_DEFINE_FINAL_TYPE (LrgAirFreeField, lrg_air_free_field, LRG_TYPE_AUDIO_EFFECT)

static gboolean
ring_push (Ring  *ring,
           Voice *voice)
{
	gint head = g_atomic_int_get (&ring->head);
	gint next = (head + 1) % RING;

	if (next == g_atomic_int_get (&ring->tail))
		return FALSE;
	ring->slot[head] = voice;
	g_atomic_int_set (&ring->head, next);
	return TRUE;
}

static Voice *
ring_pop (Ring *ring)
{
	gint   tail = g_atomic_int_get (&ring->tail);
	Voice *voice;

	if (tail == g_atomic_int_get (&ring->head))
		return NULL;
	voice = ring->slot[tail];
	g_atomic_int_set (&ring->tail, (tail + 1) % RING);
	return voice;
}

/* ==========================================================================
 * The audio thread
 * ========================================================================== */

/* between samples, by the cubic through the four around */
static gdouble
sample_at (const Voice *voice,
           gdouble      at)
{
	gint64  i = (gint64) floor (at);
	gdouble t = at - i;
	gdouble y[4];
	gint    k;

	for (k = 0; k < 4; k++)
		y[k] = i + k - 1 >= 0 && i + k - 1 < voice->n ? voice->p[i + k - 1] : 0.0;
	return y[1] + 0.5 * t * (y[2] - y[0] + t * (2.0 * y[0] - 5.0 * y[1] + 4.0 * y[2] - y[3] +
	                                            t * (3.0 * (y[1] - y[2]) + y[3] - y[0])));
}

static void
lrg_air_free_field_process (LrgAudioEffect *effect,
                            gfloat         *frames,
                            guint           n_frames,
                            guint           channels,
                            guint           sample_rate)
{
	LrgAirFreeField *self = LRG_AIR_FREE_FIELD (effect);
	const gdouble    step = (gdouble) LRG_SYNTH_RATE / sample_rate;
	const gdouble    end = self->clock + n_frames * step;
	Voice           *voice;
	guint            v;

	while (self->n_playing < LRG_AIR_FREE_FIELD_VOICES && (voice = ring_pop (&self->come)) != NULL)
	{
		if (voice->start < self->clock)
			voice->start = (gint64) ceil (self->clock);
		self->playing[self->n_playing++] = voice;
	}
	for (v = 0; v < self->n_playing;)
	{
		guint i;
		guint c;

		voice = self->playing[v];
		if (voice->start < end)
		{
			gdouble at = self->clock - voice->start;       /* of frame 0, in samples of the voice */
			guint   from = at >= 0.0 ? 0 : (guint) MIN (ceil (-at / step), (gdouble) n_frames);
			guint   to = (guint) CLAMP (ceil ((voice->n - at) / step), 0.0, (gdouble) n_frames);

			/* the clock is between samples after a device had another rate */
			if (sample_rate == LRG_SYNTH_RATE && at == floor (at))
			{
				gint64 first = (gint64) at;

				for (i = from; i < to; i++)
					for (c = 0; c < channels; c++)
						frames[i * channels + c] += voice->p[first + i];
			}
			else
				for (i = from; i < to; i++)
				{
					gfloat y = (gfloat) sample_at (voice, at + i * step);

					for (c = 0; c < channels; c++)
						frames[i * channels + c] += y;
				}
		}
		if (voice->start + (gint64) voice->n <= end)
		{
			self->playing[v] = self->playing[--self->n_playing];
			(void) ring_push (&self->go, voice);        /* it has room for all there are */
			continue;
		}
		v++;
	}
	self->clock = end;
	g_atomic_int_set (&self->shown_clock, (gint) (gint64) (self->clock / 16.0));
}

/* Not to be called while another thread processes. */
static void
lrg_air_free_field_reset (LrgAudioEffect *effect)
{
	LrgAirFreeField *self = LRG_AIR_FREE_FIELD (effect);
	Voice           *voice;

	while (self->n_playing > 0)
		(void) ring_push (&self->go, self->playing[--self->n_playing]);
	while ((voice = ring_pop (&self->come)) != NULL)
		(void) ring_push (&self->go, voice);
	self->clock = 0.0;
	self->following = FALSE;
	self->offset = 0.0;
	g_atomic_int_set (&self->shown_clock, 0);
}

/* ==========================================================================
 * The other thread
 * ========================================================================== */

/* gains of bands between their middles, by the logarithm of frequency */
static gdouble
between_bands (const gfloat *gains,
               gdouble       f)
{
	gdouble at = log2 (MAX (f, 1.0) / lrg_air_band_frequency (0));
	guint   i;

	if (at <= 0.0)
		return gains[0];
	if (at >= LRG_AIR_N_BANDS - 1)
		return gains[LRG_AIR_N_BANDS - 1];
	i = (guint) at;
	return gains[i] + (gains[i + 1] - gains[i]) * (at - i);
}

#define MAX_LOG2 (12)

/* the transform of 2^@log2n points: one for all threads, never freed */
static const AirFft *
get_fft (guint log2n)
{
	static gsize ffts[MAX_LOG2 + 1];

	if (g_once_init_enter (&ffts[log2n]))
		g_once_init_leave (&ffts[log2n], (gsize) _lrg_air_fft_new (1u << log2n));
	return (const AirFft *) ffts[log2n];
}

typedef struct
{
	guint  whole;                      /* samples it is later than the first */
	gfloat re[(1 << (MAX_LOG2 - 1)) + 1];
	gfloat im[(1 << (MAX_LOG2 - 1)) + 1];
} Way;

/* What one way of @distance m does to a sound, as a spectrum of 2^@log2n
 * points: it begins @base seconds, less EARLY samples, after the sound. */
static void
make_way (Way          *way,
          const gfloat *gains,
          gdouble       distance,
          gdouble       base,
          guint         log2n)
{
	gdouble            mag[LRG_SYNTH_FIR / 2 + 1];
	gdouble            taps[LRG_SYNTH_FIR];
	g_autofree gfloat *in = g_new0 (gfloat, 3u << log2n);
	gdouble            at = MAX ((distance / LRG_AIR_C - base) * LRG_SYNTH_RATE, 0.0);
	guint              i;

	for (i = 0; i <= LRG_SYNTH_FIR / 2; i++)
	{
		gdouble f = (gdouble) i * LRG_SYNTH_RATE / LRG_SYNTH_FIR;

		mag[i] = between_bands (gains, f) * pow (10.0, -(gdouble) lrg_air_attenuation ((gfloat) f, 293.15f, 0.5f, 101325.0f) * distance / 20.0) / MAX (distance, 0.1);
	}
	way->whole = (guint) at;
	lrg_synth_minimum_phase (mag, EARLY + at - way->whole, taps);
	for (i = 0; i < LRG_SYNTH_FIR; i++)
		in[i] = (gfloat) taps[i];
	_lrg_air_fft_forward (get_fft (log2n), in, way->re, way->im, in + (1u << log2n));
}

/* Adds the sound by each way to @out, piece by piece. */
static void
carry (const gfloat *p,
       guint         n,
       const Way    *ways,
       guint         n_ways,
       guint         log2n,
       gfloat       *out,
       guint         n_out)
{
	const guint        size = 1u << log2n;
	const guint        half = size / 2 + 1;
	const guint        piece = size - LRG_SYNTH_FIR;
	const AirFft      *fft = get_fft (log2n);
	g_autofree gfloat *memory = g_new (gfloat, 3 * size + 4 * half);
	gfloat            *block = memory;
	gfloat            *work = memory + size;
	gfloat            *re = memory + 3 * size;
	gfloat            *im = re + half;
	gfloat            *yr = im + half;
	gfloat            *yi = yr + half;
	guint              at;
	guint              w;
	guint              i;

	for (at = 0; at < n; at += piece)
	{
		const guint here = MIN (piece, n - at);

		memcpy (block, p + at, sizeof (gfloat) * here);
		memset (block + here, 0, sizeof (gfloat) * (size - here));
		_lrg_air_fft_forward (fft, block, re, im, work);
		for (w = 0; w < n_ways; w++)
		{
			const Way  *way = &ways[w];
			const guint to = at + way->whole;
			const guint fits = to < n_out ? MIN (size, n_out - to) : 0;

			for (i = 0; i < half; i++)
			{
				yr[i] = re[i] * way->re[i] - im[i] * way->im[i];
				yi[i] = re[i] * way->im[i] + im[i] * way->re[i];
			}
			_lrg_air_fft_inverse (fft, yr, yi, block, work);
			for (i = 0; i < fits; i++)
				out[to + i] += block[i];
		}
	}
}

gfloat *
lrg_air_free_field_receive (LrgAirFreeField *self,
                            LrgAirPulse     *sound,
                            gdouble         *out_delay,
                            guint           *out_n_samples)
{
	gfloat  from[3];
	gfloat  gains[LRG_AIR_N_BANDS];
	gfloat *out;
	g_autofree Way *ways = g_new (Way, 2);
	const gfloat *p;
	gboolean mirror;
	guint   length;
	guint   log2n;
	gdouble direct;
	gdouble mirrored;
	gdouble dx;
	gdouble dy;
	gdouble dz;
	guint   n;
	guint   b;

	g_return_val_if_fail (LRG_IS_AIR_FREE_FIELD (self) && sound != NULL, NULL);
	g_return_val_if_fail (out_delay != NULL && out_n_samples != NULL, NULL);

	lrg_air_pulse_get_position (sound, from);
	p = lrg_air_pulse_get_samples (sound, &length);
	/* the ground is in what was measured on it */
	mirror = self->material != NULL && !lrg_air_pulse_get_grounded (sound);
	dx = (gdouble) self->listener[0] - from[0];
	dy = (gdouble) self->listener[1] - from[1];
	dz = (gdouble) self->listener[2] - from[2];
	direct = sqrt (dx * dx + dy * dy + dz * dz);
	dy = (gdouble) self->listener[1] + from[1] - 2.0 * self->ground;
	mirrored = MAX (sqrt (dx * dx + dy * dy + dz * dz), direct);
	if (mirrored - direct > LONGEST_AFTER * LRG_AIR_C)
		mirror = FALSE;
	for (log2n = LRG_SYNTH_FIR_LOG2 + 1; log2n < MAX_LOG2 && (1u << log2n) < length + LRG_SYNTH_FIR; log2n++)
		;
	n = length + LRG_SYNTH_FIR;
	lrg_air_pulse_get_gains_to (sound, self->listener, gains);
	make_way (&ways[0], gains, direct, direct / LRG_AIR_C, log2n);
	if (mirror)
	{
		gfloat below[3];

		below[0] = self->listener[0];
		below[1] = 2.0f * self->ground - self->listener[1];
		below[2] = self->listener[2];
		lrg_air_pulse_get_gains_to (sound, below, gains);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			gains[b] *= lrg_air_material_get_reflection (self->material, b);
		make_way (&ways[1], gains, mirrored, direct / LRG_AIR_C, log2n);
		n += ways[1].whole;
	}
	out = g_new0 (gfloat, n);
	carry (p, length, ways, mirror ? 2 : 1, log2n, out, n);
	*out_delay = direct / LRG_AIR_C - (gdouble) EARLY / LRG_SYNTH_RATE;
	*out_n_samples = n;
	return out;
}

gboolean
lrg_air_free_field_play (LrgAirFreeField *self,
                         LrgAirPulse     *sound)
{
	Voice             *voice;
	g_autofree gfloat *p = NULL;
	gdouble            delay;
	guint              n;

	g_return_val_if_fail (LRG_IS_AIR_FREE_FIELD (self) && sound != NULL, FALSE);

	while ((voice = ring_pop (&self->go)) != NULL)
	{
		g_free (voice);
		self->n_out--;
	}
	if (self->n_out >= LRG_AIR_FREE_FIELD_VOICES)
		return FALSE;
	p = lrg_air_free_field_receive (self, sound, &delay, &n);
	if (delay > LONGEST || fabs (lrg_air_pulse_get_time (sound) + self->offset) > 1e12)
		return FALSE;
	voice = g_malloc (sizeof (Voice) + sizeof (gfloat) * n);
	voice->start = (gint64) floor ((lrg_air_pulse_get_time (sound) + delay + self->offset) * LRG_SYNTH_RATE + 0.5);
	voice->n = n;
	memcpy (voice->p, p, sizeof (gfloat) * n);
	self->n_out++;
	(void) ring_push (&self->come, voice);
	return TRUE;
}

static void
lrg_air_free_field_finalize (GObject *object)
{
	LrgAirFreeField *self = LRG_AIR_FREE_FIELD (object);
	Voice           *voice;

	lrg_air_free_field_reset (LRG_AUDIO_EFFECT (self));
	while ((voice = ring_pop (&self->go)) != NULL)
		g_free (voice);
	g_clear_object (&self->material);
	G_OBJECT_CLASS (lrg_air_free_field_parent_class)->finalize (object);
}

static void
lrg_air_free_field_class_init (LrgAirFreeFieldClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_air_free_field_finalize;
	LRG_AUDIO_EFFECT_CLASS (klass)->process = lrg_air_free_field_process;
	LRG_AUDIO_EFFECT_CLASS (klass)->reset = lrg_air_free_field_reset;
}

static void
lrg_air_free_field_init (LrgAirFreeField *self)
{
}

LrgAirFreeField *
lrg_air_free_field_new (void)
{
	return g_object_new (LRG_TYPE_AIR_FREE_FIELD, NULL);
}

void
lrg_air_free_field_set_listener (LrgAirFreeField *self,
                                 const gfloat    *position)
{
	g_return_if_fail (LRG_IS_AIR_FREE_FIELD (self) && position != NULL);
	g_return_if_fail (isfinite (position[0]) && isfinite (position[1]) && isfinite (position[2]));
	memcpy (self->listener, position, sizeof self->listener);
}

void
lrg_air_free_field_set_ground (LrgAirFreeField *self,
                               gfloat           height,
                               LrgAirMaterial  *material)
{
	g_return_if_fail (LRG_IS_AIR_FREE_FIELD (self));
	g_return_if_fail (material == NULL || LRG_IS_AIR_MATERIAL (material));
	g_return_if_fail (isfinite (height));
	self->ground = height;
	g_set_object (&self->material, material);
}

gdouble
lrg_air_free_field_get_time (LrgAirFreeField *self)
{
	g_return_val_if_fail (LRG_IS_AIR_FREE_FIELD (self), 0.0);
	return g_atomic_int_get (&self->shown_clock) * 16.0 / LRG_SYNTH_RATE;
}

void
lrg_air_free_field_follow (LrgAirFreeField *self,
                           gdouble          time)
{
	gdouble want;

	g_return_if_fail (LRG_IS_AIR_FREE_FIELD (self) && isfinite (time));

	want = lrg_air_free_field_get_time (self) + MARGIN - time;
	if (!self->following || fabs (want - self->offset) > DRIFT)
		self->offset = want;
	else
		self->offset += (want - self->offset) * 0.005;
	self->following = TRUE;
}
