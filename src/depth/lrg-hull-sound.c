/* lrg-hull-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The sounds of LrgHull.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "../air/lrg-air-synth-private.h"
#include "lrg-hull-sound.h"
#include "lrg-hull-wall-private.h"

#define MOST_MODES 48u
#define MOST_SLIPS 400u

typedef struct
{
	gdouble turn;          /* rad a sample */
	gdouble keep;          /* of its swing in a sample */
	gdouble pressure;      /* Pa at 1 m for the root of a joule */
	gdouble weight;        /* what it takes of a slip, for its note */
	gdouble re;
	gdouble im;
} Mode;

typedef struct
{
	guint   at;
	gdouble energy;
	gdouble sharp;         /* Hz up to which it reaches */
} Slip;

/* The notes of the wall below 9 kHz, and how loud each is. */
static guint
find_modes (const LrgHullWall *self,
            gdouble            load,
            gdouble            density,
            gdouble            sound_speed,
            guint64           *rng,
            Mode              *modes)
{
	gdouble a;
	gdouble b;
	gdouble area;
	gdouble mass;
	guint   n_modes = 0;
	guint   sum;
	guint   m;

	_lrg_hull_wall_get_bay (self, &a, &b);
	area = a * b;
	/* low ones first */
	for (sum = 2; sum <= 60 && n_modes < MOST_MODES; sum++)
		for (m = 1; m < sum && n_modes < MOST_MODES; m++)
		{
			const guint   n = sum - m;
			/* it stands in water on one side; near its end the lowest go down */
			const gdouble f = lrg_hull_wall_get_frequency (self, m, n, 1025.0, sum <= 4 ? load : 0.0)
			                  * (1.0 + 0.02 * lrg_dsp_rng_noise (rng));
			const gdouble w = 2.0 * G_PI * f;
			const gdouble k = MAX (hypot (m / a, n / b) * G_PI, 1e-6);
			gdouble       volume;
			gdouble       swing;
			gdouble       loss;
			Mode         *mode;

			if (!(f > 12.0 && f < 9000.0))
				continue;
			/* a quarter of plate and water swings */
			mass = 0.25 * area * (self->material.density * self->thickness + 1025.0 / k);
			swing = sqrt (2.0 / mass);
			/* the halves that go out and in at the same time send nothing far */
			volume = swing * area * 4.0 / (G_PI * G_PI * m * n) * ((m & 1u) && (n & 1u) ? 1.0 : 0.1);
			mode = &modes[n_modes++];
			mode->pressure = MIN (density * w * volume / (2.0 * G_PI), density * sound_speed * swing * sqrt (area / (8.0 * G_PI)));
			/* what it sends into the water on the other side is lost to it as well */
			loss = self->material.damping + MIN (0.03, 0.2 * w / (1500.0 * k));
			mode->turn = w / LRG_SYNTH_RATE;
			mode->keep = exp (-0.5 * loss * w / LRG_SYNTH_RATE);
			mode->weight = f;
			mode->re = mode->im = 0.0;
		}
	return n_modes;
}

/* When it slips, and with how much of the energy each time. */
static guint
make_slips (LrgHullEventKind  kind,
            gdouble           energy,
            guint64          *rng,
            Slip             *slips,
            guint            *out_length)
{
	const gdouble rate = LRG_SYNTH_RATE;
	gdouble       t = 0.002;
	gdouble       pace;
	gdouble       end;
	gdouble       sum = 0.0;
	gdouble       sharp;
	guint         n = 0;
	guint         i;

	switch (kind)
	{
	case LRG_HULL_EVENT_CREAK:
		end = 0.25 + 0.7 * lrg_dsp_rng_unit (rng);
		pace = 40.0 + 90.0 * lrg_dsp_rng_unit (rng);
		sharp = 1500.0;
		*out_length = (guint) ((end + 0.6) * rate);
		break;
	case LRG_HULL_EVENT_GROAN:
		end = 1.2 + 1.8 * lrg_dsp_rng_unit (rng);
		pace = 18.0 + 22.0 * lrg_dsp_rng_unit (rng);
		sharp = 260.0;
		*out_length = (guint) ((end + 1.2) * rate);
		break;
	case LRG_HULL_EVENT_POP:
		end = 0.012;
		pace = 300.0;
		sharp = 900.0;
		*out_length = (guint) (0.9 * rate);
		break;
	default:
		end = 0.25;
		pace = 120.0;
		sharp = 2500.0;
		*out_length = (guint) (2.0 * rate);
		break;
	}
	{
		const gdouble bend = 0.5 * lrg_dsp_rng_noise (rng);

		while (t < end && n < MOST_SLIPS)
		{
			const gdouble x = t / end;
			/* it swells and dies; a snap and a bang begin with all they have */
			const gdouble swell = kind == LRG_HULL_EVENT_CREAK || kind == LRG_HULL_EVENT_GROAN ? 0.05 + sin (G_PI * pow (x, 0.7)) : exp (-6.0 * x);

			slips[n].at = (guint) (t * rate);
			slips[n].energy = swell * swell * exp (0.6 * lrg_synth_gauss (rng));
			slips[n].sharp = sharp * exp (0.3 * lrg_synth_gauss (rng));
			sum += slips[n++].energy;
			/* a slip each time the force has grown again, never the same */
			t += (1.0 + 0.25 * lrg_dsp_rng_noise (rng)) / (pace * exp (bend * x));
		}
	}
	for (i = 0; i < n; i++)
		slips[i].energy *= energy / sum;
	return n;
}

gfloat *
lrg_hull_wall_make_sound (const LrgHullWall *self,
                          LrgHullEventKind   kind,
                          gdouble            energy,
                          gdouble            load,
                          gdouble            density,
                          gdouble            sound_speed,
                          guint64            seed,
                          guint             *out_n_samples)
{
	Mode    modes[MOST_MODES];
	Slip    slips[MOST_SLIPS];
	guint64 rng = lrg_dsp_rng_seed (seed);
	gfloat *out;
	guint   n_modes;
	guint   n_slips;
	guint   n;
	guint   i;
	guint   k;
	guint   s;

	g_return_val_if_fail (self != NULL && out_n_samples != NULL, NULL);
	*out_n_samples = 0;
	if (!_lrg_hull_wall_is_right (self) || !(energy >= 0.0 && energy < 1e12) || !(density > 0.0 && density < 1e5)
	    || !(sound_speed > 0.0 && sound_speed < 1e5))
		return NULL;
	n_modes = find_modes (self, load > 0.0 ? MIN (load, 1.0) : 0.0, density, sound_speed, &rng, modes);
	n_slips = make_slips (kind, energy, &rng, slips, &n);
	for (s = 0; s < n_slips; s++)
	{
		gdouble sum = 0.0;

		for (k = 0; k < n_modes; k++)
			sum += 1.0 / (1.0 + pow (modes[k].weight / slips[s].sharp, 2.0));
		slips[s].energy /= MAX (sum, 1e-9);
	}
	out = g_new0 (gfloat, n);
	*out_n_samples = n;

	for (k = 0; k < n_modes; k++)
	{
		Mode         *mode = &modes[k];
		const gdouble c = mode->keep * cos (mode->turn);
		const gdouble d = mode->keep * sin (mode->turn);

		for (s = 0; s < n_slips; s++)
		{
			const guint from = slips[s].at;
			const guint to = s + 1 < n_slips ? slips[s + 1].at : n;
			const gdouble share = 1.0 / (1.0 + pow (mode->weight / slips[s].sharp, 2.0));

			/* where on the wall it slips says which notes it finds */
			mode->im += mode->pressure * sqrt (share * slips[s].energy) * lrg_dsp_rng_noise (&rng) * 1.7;
			for (i = from; i < to; i++)
			{
				const gdouble re = c * mode->re - d * mode->im;

				mode->im = d * mode->re + c * mode->im;
				mode->re = re;
				out[i] += (gfloat) re;
			}
		}
	}
	/* what still rings goes out softly */
	for (i = 0; i < 4800 && i < n; i++)
		out[n - 1u - i] *= (gfloat) i / 4800.0f;
	return out;
}

gdouble
lrg_hull_wall_get_transmission (const LrgHullWall *self,
                                gdouble            frequency,
                                const gdouble     *density,
                                const gdouble     *sound_speed)
{
	gdouble before;
	gdouble behind;

	g_return_val_if_fail (self != NULL && density != NULL && sound_speed != NULL, 0.0);
	before = density[0] * sound_speed[0];
	behind = density[1] * sound_speed[1];
	if (!_lrg_hull_wall_is_right (self) || !(frequency >= 0.0) || !(before > 0.0) || !(behind > 0.0))
		return 0.0;
	return 2.0 * behind / hypot (before + behind, 2.0 * G_PI * frequency * self->material.density * self->thickness);
}

gfloat *
lrg_hull_jet_make_noise (const LrgHullJet *self,
                         gdouble           seconds,
                         guint64           seed,
                         guint            *out_n_samples)
{
	const gdouble watts = self != NULL ? 0.5 * self->rate * self->speed * self->speed : 0.0;
	const guint   n = (guint) (CLAMP (seconds > 0.0 ? seconds : 0.01, 0.01, 60.0) * LRG_SYNTH_RATE);
	guint64       rng = lrg_dsp_rng_seed (seed);
	gfloat       *out;
	gdouble       wide;
	gdouble       note;
	gdouble       low;
	gdouble       high;
	gdouble       level;
	gdouble       y = 0.0;
	gdouble       z = 0.0;
	gdouble       sum = 0.0;
	guint         i;

	g_return_val_if_fail (self != NULL && out_n_samples != NULL, NULL);
	*out_n_samples = n;
	out = g_new0 (gfloat, n);
	if (!(watts > 0.0) || !isfinite (watts) || !(self->area > 0.0f))
		return out;
	wide = 2.0 * sqrt (self->area / G_PI);
	note = CLAMP (0.2 * self->speed / wide, 80.0, 8000.0);
	low = 1.0 - exp (-2.0 * G_PI * 0.3 * note / LRG_SYNTH_RATE);
	high = 1.0 - exp (-2.0 * G_PI * note / LRG_SYNTH_RATE);
	for (i = 0; i < n; i++)
	{
		const gdouble x = lrg_dsp_rng_noise (&rng);

		y += high * (x - y);
		z += low * (y - z);
		out[i] = (gfloat) (y - z);
		sum += (y - z) * (y - z);
	}
	/* p2 / rho c over the half of a ball that is in front of the wall */
	level = sqrt (1e-5 * watts * LRG_AIR_RHO * LRG_AIR_C / (2.0 * G_PI) / MAX (sum / n, 1e-30));
	for (i = 0; i < n; i++)
		out[i] = (gfloat) (out[i] * level);
	return out;
}
