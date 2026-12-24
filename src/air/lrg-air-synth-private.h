/* lrg-air-synth-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the synthesis of shots, blasts and impacts shares: working at eight
 * times the output rate, a small FFT and filters from octave gains.
 */

#pragma once

#include <glib.h>
#include <math.h>
#include <string.h>

#include "../audio/lrg-audio-dsp-private.h"
#include "lrg-air-sound.h"

G_BEGIN_DECLS

#define LRG_SYNTH_RATE  (LRG_AIR_SOUND_RATE)
#define LRG_SYNTH_OVER  (8)
#define LRG_SYNTH_FINE  (LRG_SYNTH_RATE * LRG_SYNTH_OVER)
#define LRG_AIR_RHO     (1.204)      /* kg/m3, air at 20 degrees Celsius */
#define LRG_AIR_C       (343.2)      /* m/s */
#define LRG_AIR_P0      (101325.0)   /* Pa */

/* taps of the decimator on each side of its middle, in fine samples */
#define LRG_SYNTH_HALF  (LRG_AIR_SOUND_LEAD * LRG_SYNTH_OVER)

/* a normally distributed number (Box and Muller) */
static inline gdouble
lrg_synth_gauss (guint64 *rng)
{
	gdouble u = 1.0 - lrg_dsp_rng_unit (rng);
	gdouble v = lrg_dsp_rng_unit (rng);

	return sqrt (-2.0 * log (u)) * cos (2.0 * G_PI * v);
}

/* the filter of lrg_synth_decimate(): 21 kHz, Blackman */
static inline const gdouble *
lrg_synth_taps (void)
{
	static gdouble taps[2 * LRG_SYNTH_HALF + 1];
	static gsize   made = 0;

	if (g_once_init_enter (&made))
	{
		gdouble sum = 0.0;
		gint    k;

		for (k = -LRG_SYNTH_HALF; k <= LRG_SYNTH_HALF; k++)
		{
			gdouble x = 2.0 * G_PI * 21000.0 / LRG_SYNTH_FINE * k;
			gdouble w = 0.42 + 0.5 * cos (G_PI * k / (LRG_SYNTH_HALF + 1.0)) +
			            0.08 * cos (2.0 * G_PI * k / (LRG_SYNTH_HALF + 1.0));

			taps[k + LRG_SYNTH_HALF] = (k == 0 ? 1.0 : sin (x) / x) * w;
			sum += taps[k + LRG_SYNTH_HALF];
		}
		for (k = 0; k <= 2 * LRG_SYNTH_HALF; k++)
			taps[k] /= sum;
		g_once_init_leave (&made, 1);
	}
	return taps;
}

/* The parts of @fine below 21 kHz, at the output rate: out[i] stands for
 * fine sample (i - LRG_AIR_SOUND_LEAD) * 8.  @out is added to. */
static inline void
lrg_synth_decimate (const gdouble *fine,
                    guint          n_fine,
                    gfloat        *out,
                    guint          n_out)
{
	const gdouble *taps = lrg_synth_taps ();
	guint          i;

	for (i = 0; i < n_out; i++)
	{
		gint    at = ((gint) i - LRG_AIR_SOUND_LEAD) * LRG_SYNTH_OVER;
		gint    from = MAX (-LRG_SYNTH_HALF, -at);
		gint    to = MIN (LRG_SYNTH_HALF, (gint) n_fine - 1 - at);
		gdouble y = 0.0;
		gint    k;

		for (k = from; k <= to; k++)
			y += taps[k + LRG_SYNTH_HALF] * fine[at + k];
		out[i] += (gfloat) y;
	}
}

/* In-place FFT of 2^@log2n points; the inverse is not divided by n. */
static inline void
lrg_synth_fft (gdouble  *re,
               gdouble  *im,
               guint     log2n,
               gboolean  inverse)
{
	guint n = 1u << log2n;
	guint i;
	guint j = 0;
	guint len;

	for (i = 1; i < n; i++)
	{
		guint bit = n >> 1;

		for (; j & bit; bit >>= 1)
			j ^= bit;
		j ^= bit;
		if (i < j)
		{
			gdouble t = re[i]; re[i] = re[j]; re[j] = t;
			t = im[i]; im[i] = im[j]; im[j] = t;
		}
	}
	for (len = 2; len <= n; len <<= 1)
	{
		gdouble a = (inverse ? 2.0 : -2.0) * G_PI / len;
		guint   half = len / 2;
		guint   k;

		for (k = 0; k < half; k++)
		{
			gdouble wr = cos (a * k);
			gdouble wi = sin (a * k);

			for (i = k; i < n; i += len)
			{
				gdouble xr = re[i + half] * wr - im[i + half] * wi;
				gdouble xi = re[i + half] * wi + im[i + half] * wr;

				re[i + half] = re[i] - xr;
				im[i + half] = im[i] - xi;
				re[i] += xr;
				im[i] += xi;
			}
		}
	}
}

#define LRG_SYNTH_FIR_LOG2 (9)
#define LRG_SYNTH_FIR      (1 << LRG_SYNTH_FIR_LOG2)

/* The causal filter of least delay with the gains @mag at the frequencies
 * k * rate / LRG_SYNTH_FIR, k = 0 .. LRG_SYNTH_FIR / 2 (by the cepstrum). */
static inline void
lrg_synth_minimum_phase (const gdouble *mag,
                         gdouble       *out)
{
	const guint n = LRG_SYNTH_FIR;
	gdouble     re[LRG_SYNTH_FIR];
	gdouble     im[LRG_SYNTH_FIR];
	guint       i;

	for (i = 0; i < n; i++)
	{
		re[i] = log (MAX (mag[i <= n / 2 ? i : n - i], 1e-6));
		im[i] = 0.0;
	}
	lrg_synth_fft (re, im, LRG_SYNTH_FIR_LOG2, TRUE);
	for (i = 0; i < n; i++)
	{
		re[i] /= n;
		im[i] = 0.0;
		if (i > 0 && i < n / 2)
			re[i] *= 2.0;
		else if (i > n / 2)
			re[i] = 0.0;
	}
	lrg_synth_fft (re, im, LRG_SYNTH_FIR_LOG2, FALSE);
	for (i = 0; i < n; i++)
	{
		gdouble m = exp (re[i]);

		re[i] = m * cos (im[i]);
		im[i] = m * sin (im[i]);
	}
	lrg_synth_fft (re, im, LRG_SYNTH_FIR_LOG2, TRUE);
	for (i = 0; i < n; i++)
		out[i] = re[i] / n;
}

G_END_DECLS
