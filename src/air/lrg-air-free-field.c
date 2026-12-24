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
#include "lrg-air-synth-private.h"

typedef struct
{
	gint64  start;         /* frame of the clock */
	guint   n;
	gfloat  p[];
} Voice;

#define RING (LRG_AIR_FREE_FIELD_VOICES * 2)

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
	gint64          clock;             /* the audio thread's */
	gint            shown_clock;       /* in blocks of 16 frames, for others */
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

static void
lrg_air_free_field_process (LrgAudioEffect *effect,
                            gfloat         *frames,
                            guint           n_frames,
                            guint           channels,
                            guint           sample_rate)
{
	LrgAirFreeField *self = LRG_AIR_FREE_FIELD (effect);
	Voice           *voice;
	guint            v;

	while (self->n_playing < LRG_AIR_FREE_FIELD_VOICES && (voice = ring_pop (&self->come)) != NULL)
	{
		if (voice->start < self->clock)
			voice->start = self->clock;
		self->playing[self->n_playing++] = voice;
	}
	for (v = 0; v < self->n_playing;)
	{
		gint64 from;
		gint64 to;
		gint64 i;
		guint  c;

		voice = self->playing[v];
		from = MAX (voice->start, self->clock);
		to = MIN (voice->start + voice->n, self->clock + n_frames);
		for (i = from; i < to; i++)
			for (c = 0; c < channels; c++)
				frames[(i - self->clock) * channels + c] += voice->p[i - voice->start];
		if (voice->start + voice->n <= self->clock + n_frames)
		{
			self->playing[v] = self->playing[--self->n_playing];
			(void) ring_push (&self->go, voice);        /* it has room for all there are */
			continue;
		}
		v++;
	}
	self->clock += n_frames;
	g_atomic_int_set (&self->shown_clock, (gint) (self->clock / 16));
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
	self->clock = 0;
	g_atomic_int_set (&self->shown_clock, 0);
}

/* ==========================================================================
 * The other thread
 * ========================================================================== */

/* What the air takes in dB/m at 20 degrees Celsius, 50 % humidity and
 * 1013 hPa: ISO 9613-1. */
static gdouble
air_loss (gdouble f)
{
	const gdouble t = 293.15;
	const gdouble t0 = 293.15;
	const gdouble t01 = 273.16;
	const gdouble psat = pow (10.0, -6.8346 * pow (t01 / t, 1.261) + 4.6151);
	const gdouble h = 50.0 * psat;
	const gdouble o = 24.0 + 4.04e4 * h * (0.02 + h) / (0.391 + h);
	const gdouble n = pow (t / t0, -0.5) * (9.0 + 280.0 * h * exp (-4.170 * (pow (t / t0, -1.0 / 3.0) - 1.0)));

	return 8.686 * f * f *
	       (1.84e-11 * sqrt (t / t0) +
	        pow (t / t0, -2.5) * (0.01275 * exp (-2239.1 / t) / (o + f * f / o) + 0.1068 * exp (-3352.0 / t) / (n + f * f / n)));
}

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

/* adds one way of @distance m to @out, which begins @base seconds after the
 * sound */
static void
add_way (LrgAirSound  *sound,
         const gfloat *gains,
         gdouble       distance,
         gdouble       base,
         gfloat       *out,
         guint         n_out)
{
	gdouble       mag[LRG_SYNTH_FIR / 2 + 1];
	gdouble       fir[LRG_SYNTH_FIR];
	guint         n;
	const gfloat *p = lrg_air_sound_get_samples (sound, &n);
	gdouble       at = (distance / LRG_AIR_C - base) * LRG_SYNTH_RATE;
	guint         whole = (guint) MAX (at, 0.0);
	gdouble       part = MAX (at, 0.0) - whole;
	guint         taps = LRG_SYNTH_FIR / 2;
	guint         i;
	guint         k;

	for (i = 0; i <= LRG_SYNTH_FIR / 2; i++)
	{
		gdouble f = (gdouble) i * LRG_SYNTH_RATE / LRG_SYNTH_FIR;

		mag[i] = between_bands (gains, f) * pow (10.0, -air_loss (f) * distance / 20.0) / MAX (distance, 0.1);
	}
	lrg_synth_minimum_phase (mag, fir);
	/* near ones have nothing to filter */
	while (taps > 1 && fabs (fir[taps - 1]) < 1e-5 * fabs (fir[0]))
		taps--;
	for (i = 0; i < n; i++)
	{
		if (p[i] == 0.0f)
			continue;
		for (k = 0; k < taps && whole + i + k + 1 < n_out; k++)
		{
			gdouble y = p[i] * fir[k];

			out[whole + i + k] += (gfloat) (y * (1.0 - part));
			out[whole + i + k + 1] += (gfloat) (y * part);
		}
	}
}

gfloat *
lrg_air_free_field_receive (LrgAirFreeField *self,
                            LrgAirSound     *sound,
                            gdouble         *out_delay,
                            guint           *out_n_samples)
{
	gfloat  from[3];
	gfloat  gains[LRG_AIR_N_BANDS];
	gfloat *out;
	gdouble direct;
	gdouble mirrored;
	gdouble dx;
	gdouble dy;
	gdouble dz;
	guint   n;
	guint   b;

	g_return_val_if_fail (LRG_IS_AIR_FREE_FIELD (self) && sound != NULL, NULL);
	g_return_val_if_fail (out_delay != NULL && out_n_samples != NULL, NULL);

	lrg_air_sound_get_position (sound, from);
	(void) lrg_air_sound_get_samples (sound, &n);
	dx = (gdouble) self->listener[0] - from[0];
	dy = (gdouble) self->listener[1] - from[1];
	dz = (gdouble) self->listener[2] - from[2];
	direct = sqrt (dx * dx + dy * dy + dz * dz);
	dy = (gdouble) self->listener[1] + from[1] - 2.0 * self->ground;
	mirrored = MAX (sqrt (dx * dx + dy * dy + dz * dz), direct);
	n += LRG_SYNTH_FIR / 2 + 2;
	if (self->material != NULL)
		n += (guint) ((mirrored - direct) / LRG_AIR_C * LRG_SYNTH_RATE) + 1;
	out = g_new0 (gfloat, n);
	lrg_air_sound_get_gains_to (sound, self->listener, gains);
	add_way (sound, gains, direct, direct / LRG_AIR_C, out, n);
	if (self->material != NULL)
	{
		gfloat below[3];

		below[0] = self->listener[0];
		below[1] = 2.0f * self->ground - self->listener[1];
		below[2] = self->listener[2];
		lrg_air_sound_get_gains_to (sound, below, gains);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			gains[b] *= lrg_air_material_get_reflection (self->material, b);
		add_way (sound, gains, mirrored, direct / LRG_AIR_C, out, n);
	}
	*out_delay = direct / LRG_AIR_C;
	*out_n_samples = n;
	return out;
}

gboolean
lrg_air_free_field_play (LrgAirFreeField *self,
                         LrgAirSound     *sound)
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
	voice = g_malloc (sizeof (Voice) + sizeof (gfloat) * n);
	voice->start = (gint64) floor ((lrg_air_sound_get_time (sound) + delay) * LRG_SYNTH_RATE + 0.5);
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
	memcpy (self->listener, position, sizeof self->listener);
}

void
lrg_air_free_field_set_ground (LrgAirFreeField *self,
                               gfloat           height,
                               LrgAirMaterial  *material)
{
	g_return_if_fail (LRG_IS_AIR_FREE_FIELD (self));
	g_return_if_fail (material == NULL || LRG_IS_AIR_MATERIAL (material));
	self->ground = height;
	g_set_object (&self->material, material);
}

gdouble
lrg_air_free_field_get_time (LrgAirFreeField *self)
{
	g_return_val_if_fail (LRG_IS_AIR_FREE_FIELD (self), 0.0);
	return g_atomic_int_get (&self->shown_clock) * 16.0 / LRG_SYNTH_RATE;
}
