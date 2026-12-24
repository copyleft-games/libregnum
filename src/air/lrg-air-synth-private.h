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
#include "lrg-air-pulse.h"

G_BEGIN_DECLS

#define LRG_SYNTH_RATE  (LRG_AIR_PULSE_RATE)
#define LRG_SYNTH_OVER  (8)
#define LRG_SYNTH_FINE  (LRG_SYNTH_RATE * LRG_SYNTH_OVER)
#define LRG_AIR_RHO     (1.204)      /* kg/m3, air at 20 degrees Celsius */
#define LRG_AIR_C       (343.2)      /* m/s */
#define LRG_AIR_P0      (101325.0)   /* Pa */

/* taps of the decimator on each side of its middle, in fine samples */
#define LRG_SYNTH_HALF  (LRG_AIR_PULSE_LEAD * LRG_SYNTH_OVER)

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
 * fine sample (i - LRG_AIR_PULSE_LEAD) * 8.  @out is added to. */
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
		gint    at = ((gint) i - LRG_AIR_PULSE_LEAD) * LRG_SYNTH_OVER;
		gint    from = MAX (-LRG_SYNTH_HALF, -at);
		gint    to = MIN (LRG_SYNTH_HALF, (gint) n_fine - 1 - at);
		gdouble y = 0.0;
		gint    k;

		for (k = from; k <= to; k++)
			y += taps[k + LRG_SYNTH_HALF] * fine[at + k];
		out[i] += (gfloat) y;
	}
}

#define LRG_SYNTH_FFT_LOG2 (12)      /* the longest */

/* cos and sin of 2 pi k / 4096 for half a turn */
static inline const gdouble *
lrg_synth_turns (void)
{
	static gdouble turns[1 << LRG_SYNTH_FFT_LOG2];
	static gsize   made = 0;

	if (g_once_init_enter (&made))
	{
		guint k;

		for (k = 0; k < G_N_ELEMENTS (turns) / 2; k++)
		{
			gdouble a = 2.0 * G_PI * k / G_N_ELEMENTS (turns);

			turns[2 * k] = cos (a);
			turns[2 * k + 1] = sin (a);
		}
		g_once_init_leave (&made, 1);
	}
	return turns;
}

/* In-place FFT of 2^@log2n points, 4096 at most; the inverse is not divided
 * by n. */
static inline void
lrg_synth_fft (gdouble  *re,
               gdouble  *im,
               guint     log2n,
               gboolean  inverse)
{
	const gdouble *turns = lrg_synth_turns ();
	guint          n = 1u << log2n;
	guint          i;
	guint          j = 0;
	guint          len;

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
		guint half = len / 2;
		guint apart = (1u << LRG_SYNTH_FFT_LOG2) / len;
		guint k;

		for (i = 0; i < n; i += len)
			for (k = 0; k < half; k++)
			{
				gdouble wr = turns[2 * k * apart];
				gdouble wi = inverse ? turns[2 * k * apart + 1] : -turns[2 * k * apart + 1];
				gdouble xr = re[i + k + half] * wr - im[i + k + half] * wi;
				gdouble xi = re[i + k + half] * wi + im[i + k + half] * wr;

				re[i + k + half] = re[i + k] - xr;
				im[i + k + half] = im[i + k] - xi;
				re[i + k] += xr;
				im[i + k] += xi;
			}
	}
}

#define LRG_SYNTH_FIR_LOG2 (9)
#define LRG_SYNTH_FIR      (1 << LRG_SYNTH_FIR_LOG2)

/* The causal filter of least delay with the gains @mag at the frequencies
 * k * rate / LRG_SYNTH_FIR, k = 0 .. LRG_SYNTH_FIR / 2 (by the cepstrum),
 * then later by @late samples, which need not be whole.  Above 21 kHz it goes
 * down to nothing, so that a part of a sample costs no high notes. */
static inline void
lrg_synth_minimum_phase (const gdouble *mag,
                         gdouble        late,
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
		gdouble f = (gdouble) MIN (i, n - i) / n * LRG_SYNTH_RATE;
		gdouble m = exp (re[i]) * (f <= 21000.0 ? 1.0 : 0.5 + 0.5 * cos (G_PI * (f - 21000.0) / (0.5 * LRG_SYNTH_RATE - 21000.0)));
		gdouble turn = im[i] - 2.0 * G_PI * late * (i <= n / 2 ? (gdouble) i : (gdouble) i - n) / n;

		re[i] = m * cos (turn);
		im[i] = m * sin (turn);
	}
	lrg_synth_fft (re, im, LRG_SYNTH_FIR_LOG2, TRUE);
	for (i = 0; i < n; i++)
		out[i] = re[i] / n;
}

G_END_DECLS
