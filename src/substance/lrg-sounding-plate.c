/* lrg-sounding-plate.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoundingPlate.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-synth-private.h"
#include "lrg-make-private.h"

#define MOST_NOTES 64u
#define HIGHEST    16000.0

/* A mode as a damped oscillator that is exact from sample to sample: q is its
 * place, v its speed, both at the end of the last sample. */
typedef struct
{
	gdouble q;
	gdouble v;
	gdouble a[4];
	gdouble b[2];                   /* what 1 N through one sample adds to both */
	gdouble loud;                   /* Pa 1 m away for 1 m/s */
} Note;

struct _MakeVoice
{
	guint n_notes;
	Note  notes[MOST_NOTES];
};

G_DEFINE_BOXED_TYPE (LrgSoundingPlate, lrg_sounding_plate, lrg_sounding_plate_copy, lrg_sounding_plate_free)

void
lrg_sounding_plate_init (LrgSoundingPlate *self,
                         const LrgStuff   *stuff,
                         gdouble           width,
                         gdouble           height,
                         gdouble           thickness)
{
	g_return_if_fail (self != NULL);
	self->width = width;
	self->height = height;
	self->thickness = thickness;
	self->density = lrg_stuff_ask_or (stuff, "density", 450.0);
	self->stiffness = lrg_stuff_ask_or (stuff, "stiffness", 9e9);
	/* what is lost where it is held is more than in most materials */
	self->damping = 0.01 + lrg_stuff_ask_or (stuff, "damping", 0.02);
	self->at_x = 0.34;
	self->at_y = 0.31;
}

LrgSoundingPlate *
lrg_sounding_plate_copy (const LrgSoundingPlate *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
lrg_sounding_plate_free (LrgSoundingPlate *self)
{
	g_free (self);
}

static void
make_sane (const LrgSoundingPlate *self,
           LrgSoundingPlate       *sane)
{
	sane->width = make_within (self->width, 0.02, 50.0);
	sane->height = make_within (self->height, 0.02, 50.0);
	sane->thickness = make_within (self->thickness, 1e-4, 2.0);
	sane->density = make_within (self->density, 5.0, 30000.0);
	sane->stiffness = make_within (self->stiffness, 1e5, 2e12);
	sane->damping = make_within (self->damping, 1e-3, 0.5);
	sane->at_x = make_within (self->at_x, 0.0, 1.0);
	sane->at_y = make_within (self->at_y, 0.0, 1.0);
}

gdouble
lrg_sounding_plate_get_note (const LrgSoundingPlate *self,
                             guint                   m,
                             guint                   n)
{
	LrgSoundingPlate p;
	gdouble          bends;

	g_return_val_if_fail (self != NULL, 0.0);
	make_sane (self, &p);
	bends = p.stiffness * p.thickness * p.thickness / (12.0 * (1.0 - 0.09) * p.density);
	return 0.5 * G_PI * sqrt (bends) * (m * m / (p.width * p.width) + n * n / (p.height * p.height));
}

static gint
by_note (gconstpointer a,
         gconstpointer b)
{
	const gdouble *x = a;
	const gdouble *y = b;

	return x[0] < y[0] ? -1 : x[0] > y[0];
}

MakeVoice *
_lrg_make_voice_new (const LrgSoundingPlate *plate)
{
	MakeVoice       *self = g_new0 (MakeVoice, 1);
	const gdouble    step = 1.0 / LRG_AIR_PULSE_RATE;
	LrgSoundingPlate p;
	gdouble          found[24 * 24][3];
	guint            n_found = 0;
	guint            i;
	guint            m;
	guint            n;

	make_sane (plate, &p);
	for (m = 1; m <= 24; m++)
		for (n = 1; n <= 24; n++)
		{
			const gdouble f = lrg_sounding_plate_get_note (&p, m, n);

			if (f < HIGHEST)
			{
				found[n_found][0] = f;
				found[n_found][1] = m;
				found[n_found++][2] = n;
			}
		}
	qsort (found, n_found, sizeof found[0], by_note);
	self->n_notes = MIN (n_found, MOST_NOTES);
	for (i = 0; i < self->n_notes; i++)
	{
		Note         *note = &self->notes[i];
		const gdouble w = 2.0 * G_PI * found[i][0];
		const gdouble area = p.width * p.height;
		const gdouble mass = 0.25 * p.density * p.thickness * area;
		const gdouble shape = sin (found[i][1] * G_PI * p.at_x) * sin (found[i][2] * G_PI * p.at_y);
		const gdouble k = w / LRG_AIR_C;
		const gdouble mn = found[i][1] * found[i][2];
		gdouble       sounds = 32.0 * k * k * area / (mn * mn * pow (G_PI, 5.0));
		gdouble       loss;
		gdouble       wd;
		gdouble       e;
		gdouble       c;
		gdouble       s;

		/* what swings against itself is heard less */
		if ((guint) found[i][1] % 2u == 0)
			sounds *= k * k * p.width * p.width / 12.0;
		if ((guint) found[i][2] % 2u == 0)
			sounds *= k * k * p.height * p.height / 12.0;
		sounds = MIN (sounds, 1.0);
		note->loud = LRG_AIR_RHO * LRG_AIR_C * sqrt (area * sounds / (8.0 * G_PI));
		/* the air it moves takes some of it, too */
		loss = 0.5 * w * MIN (p.damping + LRG_AIR_RHO * LRG_AIR_C * sounds / (w * p.density * p.thickness), 1.8);
		wd = sqrt (w * w - loss * loss);
		e = exp (-loss * step);
		c = cos (wd * step);
		s = sin (wd * step);
		note->a[0] = e * (c + loss / wd * s);
		note->a[1] = e * s / wd;
		note->a[2] = -e * w * w / wd * s;
		note->a[3] = e * (c - loss / wd * s);
		note->b[0] = shape / mass * (1.0 - note->a[0]) / (w * w);
		note->b[1] = shape / mass * note->a[1];
	}
	return self;
}

MakeVoice *
_lrg_make_voice_copy (const MakeVoice *self)
{
	return g_memdup2 (self, sizeof *self);
}

void
_lrg_make_voice_free (MakeVoice *self)
{
	g_free (self);
}

void
_lrg_make_voice_run (MakeVoice     *self,
                     const gdouble *force,
                     guint          n_samples,
                     gdouble       *out)
{
	guint i;
	guint j;

	for (i = 0; i < self->n_notes; i++)
	{
		const Note note = self->notes[i];
		gdouble    q = note.q;
		gdouble    v = note.v;

		if (force == NULL && fabs (v) * note.loud < 1e-7 && fabs (q) * -note.a[2] * LRG_AIR_PULSE_RATE * note.loud < 1e-3)
		{
			self->notes[i].q = self->notes[i].v = 0.0;
			continue;
		}
		for (j = 0; j < n_samples; j++)
		{
			const gdouble f = force != NULL ? force[j] : 0.0;
			const gdouble was = q;

			q = note.a[0] * was + note.a[1] * v + note.b[0] * f;
			v = note.a[2] * was + note.a[3] * v + note.b[1] * f;
			out[j] += note.loud * v;
		}
		self->notes[i].q = isfinite (q) ? q : 0.0;
		self->notes[i].v = isfinite (v) ? v : 0.0;
	}
}

gdouble
_lrg_make_voice_level (const MakeVoice *self)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < self->n_notes; i++)
	{
		const gdouble p = self->notes[i].loud * self->notes[i].v;

		sum += p * p;
	}
	return sqrt (sum);
}

LrgAirPulse *
lrg_sounding_plate_strike (const LrgSoundingPlate *self,
                           const gfloat           *force,
                           guint                   n_force,
                           const gfloat           *position,
                           gdouble                 time)
{
	const guint         block = 480;
	MakeVoice          *voice;
	g_autofree gdouble *pressed = NULL;
	g_autofree gdouble *sound = NULL;
	g_autofree gfloat  *samples = NULL;
	gdouble             last = 0.0;
	guint               most;
	guint               n = 0;
	guint               i;

	g_return_val_if_fail (self != NULL && position != NULL && (force != NULL || n_force == 0), NULL);
	n_force = MIN (n_force, 10u * LRG_AIR_PULSE_RATE);
	most = (n_force / block + 1u) * block + 2u * LRG_AIR_PULSE_RATE;
	voice = _lrg_make_voice_new (self);
	pressed = g_new0 (gdouble, block);
	sound = g_new0 (gdouble, most);
	while (n < most && (n < n_force || _lrg_make_voice_level (voice) > 2e-5))
	{
		for (i = 0; i < block; i++)
		{
			if (n + i < n_force)
				last = isfinite (force[n + i]) ? force[n + i] : 0.0;
			pressed[i] = last;
		}
		_lrg_make_voice_run (voice, pressed, block, sound + n);
		n += block;
	}
	_lrg_make_voice_free (voice);
	samples = g_new (gfloat, MAX (n, 1u));
	samples[0] = 0.0f;
	for (i = 0; i < n; i++)
		samples[i] = (gfloat) sound[i];
	return lrg_air_pulse_new (LRG_AIR_PULSE_CONTACT, samples, MAX (n, 1u), position, time);
}
