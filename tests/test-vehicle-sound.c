/* test-vehicle-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What an engine and a tire sound like: the frequencies they have by the turn of a
 * crankshaft, how loud they are by published measurements, and what an audio thread
 * asks of any source.
 */

#include <math.h>
#include <string.h>

#include <glib-object.h>

#include "automotive/lrg-combustion-sound.h"
#include "automotive/lrg-tire-sound.h"
#include "automotive/lrg-traction-sound.h"

#define RATE    48000u
#define SECONDS 3u
#define FRAMES  (RATE * SECONDS)
#define N_FFT   65536u

static gfloat  *heard;        /* the last that was rendered, FRAMES of it */
static gboolean analysed;
static gdouble  real[N_FFT];
static gdouble  imaginary[N_FFT];
static gdouble  lines[N_FFT / 2];

/* Renders into heard; the first of its seconds is for it to settle. */
static void
listen (gpointer source)
{
	analysed = FALSE;
	memset (heard, 0, FRAMES * sizeof (gfloat));
	g_assert_true (lrg_audio_source_render (LRG_AUDIO_SOURCE (source), heard, FRAMES, 1, RATE));
}

/* dB of the last two seconds, and the most of them. */
static gdouble
get_level (gdouble *most)
{
	gdouble sum = 0.0;
	gdouble peak = 0.0;
	guint   i;

	for (i = RATE; i < FRAMES; i++)
	{
		g_assert_true (isfinite (heard[i]));
		sum += (gdouble) heard[i] * (gdouble) heard[i];
		peak = MAX (peak, fabs ((gdouble) heard[i]));
	}
	if (most != NULL)
		*most = peak;
	return 10.0 * log10 (sum / (gdouble) (FRAMES - RATE) / 4e-10 + 1e-12);
}

/* The spectrum of heard: dB of a tone in each of its lines, 0.73 Hz apart (Hann window). */
static const gdouble *
get_spectrum (void)
{
	guint i;
	guint k;
	guint size;

	if (analysed)
		return lines;
	/* in the order of turned round bits */
	for (i = 0, k = 0; i < N_FFT; i++)
	{
		guint bit = N_FFT / 2;

		real[k] = (gdouble) heard[RATE + i] * (0.5 - 0.5 * cos (2.0 * G_PI * i / N_FFT));
		imaginary[k] = 0.0;
		for (; bit > 0 && (k & bit) != 0; bit /= 2)
			k ^= bit;
		k |= bit;
	}
	for (size = 2; size <= N_FFT; size *= 2)
		for (k = 0; k < size / 2; k++)
		{
			const gdouble c = cos (2.0 * G_PI * k / size);
			const gdouble s = -sin (2.0 * G_PI * k / size);

			for (i = k; i < N_FFT; i += size)
			{
				const guint   j = i + size / 2;
				const gdouble x = c * real[j] - s * imaginary[j];
				const gdouble y = c * imaginary[j] + s * real[j];

				real[j] = real[i] - x;
				imaginary[j] = imaginary[i] - y;
				real[i] += x;
				imaginary[i] += y;
			}
		}
	for (i = 0; i < N_FFT / 2; i++)
		lines[i] = 10.0 * log10 ((real[i] * real[i] + imaginary[i] * imaginary[i]) * 8.0 / ((gdouble) N_FFT * N_FFT) / 4e-10 + 1e-12);
	analysed = TRUE;
	return lines;
}

/* The strongest of the frequencies from @from to @to, and how loud it is. */
static gdouble
find_strongest (gdouble  from,
                gdouble  to,
                gdouble *level)
{
	const gdouble *spectrum = get_spectrum ();
	const guint    last = (guint) (to * N_FFT / RATE);
	guint          i = (guint) ceil (from * N_FFT / RATE);
	guint          best = i;

	for (; i <= last; i++)
		if (spectrum[i] > spectrum[best])
			best = i;
	if (level != NULL)
		*level = spectrum[best];
	return (gdouble) best * RATE / N_FFT;
}

/* dB of a tone of @hertz. */
static gdouble
get_tone (gdouble hertz)
{
	gdouble level;

	find_strongest (hertz - 0.8, hertz + 0.8, &level);
	return level;
}

/* The greatest step from one sample to the next. */
static gdouble
get_step (guint from,
          guint to)
{
	gdouble most = 0.0;
	guint   i;

	for (i = from + 1; i < to; i++)
		most = MAX (most, fabs ((gdouble) heard[i] - (gdouble) heard[i - 1]));
	return most;
}

/* ========================================================================== */

static void
test_firing (void)
{
	static const guint  cylinders[] = { 4, 6, 8 };
	static const gfloat speeds[] = { 1800.0f, 3000.0f, 4800.0f };
	guint               i;
	guint               k;

	for (i = 0; i < G_N_ELEMENTS (cylinders); i++)
		for (k = 0; k < G_N_ELEMENTS (speeds); k++)
		{
			g_autoptr(LrgCombustionSound) sound = lrg_combustion_sound_new (RATE, 5);
			const gdouble                 firing = (gdouble) cylinders[i] * speeds[k] / 120.0;

			lrg_combustion_sound_set_engine (sound, cylinders[i], 0.0005f * (gfloat) cylinders[i],
			                                 LRG_COMBUSTION_LAYOUT_INLINE, 0.0f, FALSE);
			/* a quiet car's exhaust, where the pipe has less of a say */
			lrg_combustion_sound_set_exhaust (sound, 3.0f, 1.0f);
			lrg_combustion_sound_set (sound, speeds[k], 0.8f, TRUE);
			g_assert_cmpfloat_with_epsilon (lrg_combustion_sound_get_firing_frequency (sound), firing, 1e-3);
			listen (sound);
			/* from under half a turn up to beyond the second harmonic */
			g_assert_cmpfloat_with_epsilon (find_strongest (5.0, 2.5 * firing, NULL), firing, 1.01);
		}
}

static void
test_cross_plane (void)
{
	static const gfloat speeds[] = { 1500.0f, 3000.0f, 5000.0f };
	guint               k;

	for (k = 0; k < G_N_ELEMENTS (speeds); k++)
	{
		gdouble half[3];
		guint   i;

		for (i = 0; i < 3; i++)
		{
			static const LrgCombustionLayout layouts[] = { LRG_COMBUSTION_LAYOUT_V_CROSS, LRG_COMBUSTION_LAYOUT_V, LRG_COMBUSTION_LAYOUT_INLINE };
			g_autoptr(LrgCombustionSound)    sound = lrg_combustion_sound_new (RATE, 5);
			const gdouble                    turn = (gdouble) speeds[k] / 60.0;
			gdouble                          sum = 0.0;
			guint                            order;

			lrg_combustion_sound_set_engine (sound, 8, 0.005f, layouts[i], 0.0f, FALSE);
			lrg_combustion_sound_set (sound, speeds[k], 1.0f, TRUE);
			listen (sound);
			/* half a turn, one and a half, two and a half, three and a half */
			for (order = 1; order < 8; order += 2)
				sum += pow (10.0, get_tone (0.5 * order * turn) / 10.0);
			half[i] = 10.0 * log10 (sum) - get_level (NULL);
		}
		g_test_message ("%.0f rpm: half orders %.1f dB cross, %.1f flat, %.1f inline", (gdouble) speeds[k], half[0], half[1], half[2]);
		g_assert_cmpfloat (half[0], >, -14.0);
		g_assert_cmpfloat (half[1], <, half[0] - 12.0);
		g_assert_cmpfloat (half[2], <, half[0] - 12.0);
	}
}

/* An order that is there only if the engine fires unevenly. */
static gdouble
get_limp (LrgCombustionSound *sound,
          gdouble             order)
{
	lrg_combustion_sound_set (sound, 3000.0f, 1.0f, TRUE);
	listen (sound);
	return get_tone (order * 50.0) - get_level (NULL);
}

static void
test_uneven (void)
{
	static const gfloat           even[] = { 180.0f, 180.0f, 180.0f, 180.0f };
	static const gfloat           cross[] = { 270.0f, 180.0f, 90.0f, 180.0f };
	static const gfloat           wrong[] = { 180.0f, -1.0f, 180.0f, 180.0f };
	static const gfloat           none[] = { 0.0f, 0.0f, 0.0f, 0.0f };
	static const guint8           banks[] = { 0, 1, 0, 1 };
	g_autoptr(LrgCombustionSound) sound = lrg_combustion_sound_new (RATE, 5);
	gdouble                       smooth;
	gfloat                        nothing[] = { 180.0f, NAN, 180.0f, 180.0f };

	/* a motorcycle's four in a row on a crossed crankshaft: orders 1/2 and 1 1/2 */
	g_assert_true (lrg_combustion_sound_set_firing (sound, even, NULL, 4));
	smooth = get_limp (sound, 1.5);
	g_assert_true (lrg_combustion_sound_set_firing (sound, cross, banks, 4));
	g_assert_cmpfloat (get_limp (sound, 1.5), >, smooth + 12.0);
	/* what cannot be is refused, and changes nothing */
	g_assert_false (lrg_combustion_sound_set_firing (sound, even, NULL, 3));
	g_assert_false (lrg_combustion_sound_set_firing (sound, wrong, NULL, 4));
	g_assert_false (lrg_combustion_sound_set_firing (sound, nothing, NULL, 4));
	g_assert_false (lrg_combustion_sound_set_firing (sound, none, NULL, 4));
	g_assert_cmpfloat (get_limp (sound, 1.5), >, smooth + 12.0);

	/* a V6 of 90 degrees with three pins fires after 90 and 150: orders of 1 1/2 */
	lrg_combustion_sound_set_engine (sound, 6, 0.003f, LRG_COMBUSTION_LAYOUT_INLINE, 90.0f, FALSE);
	smooth = get_limp (sound, 1.5);
	lrg_combustion_sound_set_engine (sound, 6, 0.003f, LRG_COMBUSTION_LAYOUT_V, 90.0f, FALSE);
	g_assert_cmpfloat (get_limp (sound, 1.5), >, smooth + 12.0);
	/* and a flat four has two pipes that each get two pulses in a row: order 1 */
	lrg_combustion_sound_set_engine (sound, 4, 0.002f, LRG_COMBUSTION_LAYOUT_INLINE, 0.0f, FALSE);
	smooth = get_limp (sound, 0.5);
	lrg_combustion_sound_set_engine (sound, 4, 0.002f, LRG_COMBUSTION_LAYOUT_FLAT, 0.0f, FALSE);
	g_assert_cmpfloat (get_limp (sound, 0.5), >, smooth + 12.0);
}

static void
test_engine_level (void)
{
	static const gfloat           speeds[] = { 900.0f, 2000.0f, 3500.0f, 6000.0f };
	g_autoptr(LrgCombustionSound) sound = lrg_combustion_sound_new (RATE, 5);
	gdouble                       off;
	gdouble                       full;
	gdouble                       most;
	guint                         i;

	/* nothing said is silence */
	g_assert_cmpfloat (lrg_combustion_sound_get_level (sound), ==, 0.0f);
	listen (sound);
	get_level (&most);
	g_assert_cmpfloat (most, ==, 0.0);

	/* TM 5-805-4, equation C-8: 119 + 10 log hp - L / 4 ft; 100 kW of 2 l at 6000 a
	 * minute, 8 dB less at 1 m, and the engine itself, which adds little */
	lrg_combustion_sound_set_exhaust (sound, 3.048f, 0.0f);
	lrg_combustion_sound_set (sound, 6000.0f, 1.0f, TRUE);
	g_assert_cmpfloat_with_epsilon (lrg_combustion_sound_get_level (sound), 119.0 + 10.0 * log10 (134.1) - 2.5 - 8.0, 0.1);
	/* a silencer takes what it says, and a turbocharger 6 dB */
	lrg_combustion_sound_set_exhaust (sound, 3.048f, 0.4f);
	g_assert_cmpfloat_with_epsilon (lrg_combustion_sound_get_level (sound), 119.0 + 10.0 * log10 (134.1) - 2.5 - 8.0 - 14.0, 0.3);
	lrg_combustion_sound_set_turbo (sound, 1.0f, 0.0f);
	g_assert_cmpfloat_with_epsilon (lrg_combustion_sound_get_level (sound), 119.0 + 10.0 * log10 (268.2) - 2.5 - 8.0 - 14.0 - 6.0, 0.5);
	lrg_combustion_sound_set_turbo (sound, 0.0f, 0.0f);

	/* it comes to within 7 dB of the rule, and is 6 to 15 dB louder with all its load */
	for (i = 0; i < G_N_ELEMENTS (speeds); i++)
	{
		lrg_combustion_sound_set (sound, speeds[i], 0.0f, TRUE);
		listen (sound);
		off = get_level (NULL);
		g_assert_cmpfloat_with_epsilon (off, lrg_combustion_sound_get_level (sound), 7.0);
		lrg_combustion_sound_set (sound, speeds[i], 1.0f, TRUE);
		listen (sound);
		full = get_level (NULL);
		g_assert_cmpfloat_with_epsilon (full, lrg_combustion_sound_get_level (sound), 7.0);
		g_test_message ("%.0f rpm: %.1f dB free, %.1f dB full", (gdouble) speeds[i], off, full);
		g_assert_cmpfloat (full - off, >, 6.0);
		g_assert_cmpfloat (full - off, <, 15.0);
	}

	/* pushed with the throttle shut it is quieter than running free, but for the cracks */
	lrg_combustion_sound_set (sound, 1500.0f, 0.0f, TRUE);
	off = lrg_combustion_sound_get_level (sound);
	lrg_combustion_sound_set (sound, 1500.0f, -1.0f, TRUE);
	g_assert_cmpfloat (lrg_combustion_sound_get_level (sound), <, off - 4.0);
}

/* The most of it against its mean. */
static gdouble
get_crest (LrgCombustionSound *sound)
{
	gdouble most;
	gdouble level;

	listen (sound);
	level = get_level (&most);
	return 20.0 * log10 (most / 2e-5) - level;
}

static void
test_engine_parts (void)
{
	g_autoptr(LrgCombustionSound) sound = lrg_combustion_sound_new (RATE, 5);
	gdouble                       calm;
	gdouble                       petrol;

	/* the exhaust cracks when the throttle shuts at speed, not when it crawls */
	lrg_combustion_sound_set (sound, 5000.0f, -1.0f, TRUE);
	calm = get_crest (sound);
	lrg_combustion_sound_set (sound, 5000.0f, 0.0f, TRUE);
	g_assert_cmpfloat (calm, >, get_crest (sound) + 4.0);
	/* a diesel does not */
	lrg_combustion_sound_set_engine (sound, 4, 0.002f, LRG_COMBUSTION_LAYOUT_INLINE, 0.0f, TRUE);
	lrg_combustion_sound_set (sound, 5000.0f, -1.0f, TRUE);
	g_assert_cmpfloat (calm, >, get_crest (sound) + 4.0);

	/* it knocks instead: far more between 1 and 2 kHz when it idles */
	lrg_combustion_sound_set_exhaust (sound, 3.5f, 1.0f);
	lrg_combustion_sound_set (sound, 850.0f, 0.0f, TRUE);
	listen (sound);
	find_strongest (1000.0, 2000.0, &calm);
	lrg_combustion_sound_set_engine (sound, 4, 0.002f, LRG_COMBUSTION_LAYOUT_INLINE, 0.0f, FALSE);
	listen (sound);
	find_strongest (1000.0, 2000.0, &petrol);
	g_assert_cmpfloat (calm, >, petrol + 8.0);

	/* a turbocharger whistles at the turns of its shaft: 99000 a minute are 1650 Hz,
	 * between two harmonics of the firing */
	lrg_combustion_sound_set (sound, 3000.0f, 0.5f, TRUE);
	lrg_combustion_sound_set_turbo (sound, 1.0f, 99000.0f);
	listen (sound);
	g_assert_cmpfloat_with_epsilon (find_strongest (1610.0, 1690.0, NULL), 1650.0, 1.01);
	calm = get_tone (1650.0);
	lrg_combustion_sound_set_turbo (sound, 0.0f, 99000.0f);
	listen (sound);
	g_assert_cmpfloat (calm, >, get_tone (1650.0) + 15.0);

	/* a starter: 130 teeth at 210 turns a minute are 455 Hz. Nothing of it when the
	 * engine runs, or rolls on without firing */
	lrg_combustion_sound_set (sound, 210.0f, 0.0f, FALSE);
	listen (sound);
	calm = get_tone (455.0);
	g_assert_cmpfloat (get_level (NULL), >, 75.0);
	g_assert_cmpfloat (get_level (NULL), <, 88.0);
	lrg_combustion_sound_set (sound, 210.0f, 0.0f, TRUE);
	listen (sound);
	g_assert_cmpfloat (calm, >, get_tone (455.0) + 15.0);
	lrg_combustion_sound_set (sound, 2000.0f, 0.0f, FALSE);
	calm = lrg_combustion_sound_get_level (sound);
	lrg_combustion_sound_set (sound, 2000.0f, 0.0f, TRUE);
	g_assert_cmpfloat (calm, <, lrg_combustion_sound_get_level (sound) - 5.0);
}

/* No two turns of an engine that idles are the same, and little of that is left at work. */
static void
test_idle (void)
{
	gdouble uneven[2];
	guint   k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgCombustionSound) sound = lrg_combustion_sound_new (RATE, 9);
		const gfloat                  rpm = k ? 3000.0f : 750.0f;
		const guint                   cycle = (guint) (120.0f / rpm * (gfloat) RATE + 0.5f);
		gdouble                       differ = 0.0;
		gdouble                       all = 0.0;
		guint                         i;

		lrg_combustion_sound_set_exhaust (sound, 3.0f, 1.0f);
		lrg_combustion_sound_set (sound, rpm, k ? 1.0f : 0.0f, TRUE);
		listen (sound);
		for (i = RATE; i + cycle < FRAMES; i++)
		{
			const gdouble d = (gdouble) heard[i + cycle] - (gdouble) heard[i];

			differ += d * d;
			all += 2.0 * (gdouble) heard[i] * (gdouble) heard[i];
		}
		uneven[k] = sqrt (differ / all);
	}
	g_test_message ("one cycle differs from the next by %.3f idling, %.3f at work", uneven[0], uneven[1]);
	g_assert_cmpfloat (uneven[0], >, 0.05);
	g_assert_cmpfloat (uneven[0], <, 0.8);
	g_assert_cmpfloat (uneven[1], <, uneven[0]);
}

/* ========================================================================== */

static void
test_rolling (void)
{
	g_autoptr(LrgTireSound) tire = lrg_tire_sound_new (RATE, 4);
	const gfloat            speeds[] = { 5.0f, 14.0f, 19.4444f, 36.0f };
	gdouble                 grows;
	gdouble                 most;
	guint                   i;

	/* the sum of the eight octaves at 70 km/h, a quarter of it, over hard ground */
	g_assert_cmpfloat_with_epsilon (lrg_tire_sound_get_rolling_level (19.4444f, 4000.0f), 85.97, 0.05);
	g_assert_cmpfloat_with_epsilon (lrg_tire_sound_get_rolling_level (-19.4444f, 8000.0f), 85.97 + 3.01, 0.05);
	/* 30 to 40 dB for ten times the speed */
	grows = lrg_tire_sound_get_rolling_level (40.0f, 4000.0f) - lrg_tire_sound_get_rolling_level (4.0f, 4000.0f);
	g_assert_cmpfloat (grows, >, 30.0);
	g_assert_cmpfloat (grows, <, 40.0);
	g_assert_cmpfloat (lrg_tire_sound_get_rolling_level (0.0f, 4000.0f), ==, 0.0f);
	g_assert_cmpfloat (lrg_tire_sound_get_rolling_level (20.0f, 0.0f), ==, 0.0f);
	g_assert_cmpfloat (lrg_tire_sound_get_rolling_level (NAN, 4000.0f), ==, 0.0f);

	listen (tire);
	get_level (&most);
	g_assert_cmpfloat (most, ==, 0.0);
	lrg_tire_sound_set_tire (tire, 0.32f, 0.0f);
	for (i = 0; i < G_N_ELEMENTS (speeds); i++)
	{
		lrg_tire_sound_set (tire, speeds[i], 0.0f, 4000.0f);
		listen (tire);
		g_assert_cmpfloat_with_epsilon (get_level (NULL), lrg_tire_sound_get_rolling_level (speeds[i], 4000.0f), 1.5);
	}
	/* one in the air is silent */
	lrg_tire_sound_set (tire, 30.0f, 5.0f, 0.0f);
	listen (tire);
	get_level (&most);
	g_assert_cmpfloat (most, ==, 0.0);
}

/* Level at 70 km/h on a ground. */
static gdouble
roll_on (gfloat roughness,
         gfloat looseness,
         gfloat wetness)
{
	g_autoptr(LrgTireSound) tire = lrg_tire_sound_new (RATE, 4);

	lrg_tire_sound_set_tire (tire, 0.32f, 0.0f);
	lrg_tire_sound_set_ground (tire, roughness, looseness, wetness);
	lrg_tire_sound_set (tire, 19.4444f, 0.0f, 4000.0f);
	listen (tire);
	return get_level (NULL);
}

static void
test_grounds (void)
{
	const gdouble smooth = roll_on (0.0f, 0.0f, 0.0f);
	const gdouble rough = roll_on (0.6f, 0.0f, 0.0f);
	gdouble       hum;

	/* Rathe: 15 dB more on smooth asphalt that is wet, 8 on rough concrete */
	g_assert_cmpfloat_with_epsilon (roll_on (0.0f, 0.0f, 1.0f) - smooth, 15.0, 2.0);
	g_assert_cmpfloat_with_epsilon (roll_on (0.6f, 0.0f, 1.0f) - rough, 8.0, 2.0);
	/* gravel is louder than asphalt, snow quieter, mud between */
	g_assert_cmpfloat (roll_on (1.0f, 1.0f, 0.0f), >, smooth + 3.0);
	g_assert_cmpfloat (roll_on (0.0f, 1.0f, 0.0f), <, smooth - 5.0);
	g_assert_cmpfloat (roll_on (0.0f, 1.0f, 1.0f), >, roll_on (0.0f, 1.0f, 0.0f));

	/* lugs hum with 32 blocks to a turn: 10 m/s on 0.32 m are 159 Hz */
	{
		g_autoptr(LrgTireSound) tire = lrg_tire_sound_new (RATE, 4);

		lrg_tire_sound_set_tire (tire, 0.32f, 1.0f);
		lrg_tire_sound_set (tire, 10.0f, 0.0f, 4000.0f);
		listen (tire);
		hum = find_strongest (100.0, 250.0, NULL);
		g_assert_cmpfloat_with_epsilon (hum, 159.2, 8.0);
	}

	/* stones are single hits, unlike the rush of asphalt */
	{
		g_autoptr(LrgTireSound) tire = lrg_tire_sound_new (RATE, 4);
		gdouble                 most;
		gdouble                 level;

		lrg_tire_sound_set_ground (tire, 1.0f, 1.0f, 0.0f);
		lrg_tire_sound_set (tire, 2.0f, 0.0f, 4000.0f);
		listen (tire);
		level = get_level (&most);
		g_assert_cmpfloat (20.0 * log10 (most / 2e-5) - level, >, 16.0);
	}
}

/* How far the squeal stands out: its strongest frequency, against those far from it. */
static gdouble
hear_squeal (gfloat   slide,
             gfloat   roughness,
             gfloat   looseness,
             gfloat   wetness,
             gdouble *hertz)
{
	g_autoptr(LrgTireSound) tire = lrg_tire_sound_new (RATE, 4);
	gdouble                 inside = 0.0;
	gdouble                 outside = 0.0;
	gdouble                 best = 0.0;
	gdouble                 f;

	lrg_tire_sound_set_ground (tire, roughness, looseness, wetness);
	lrg_tire_sound_set (tire, 12.0f, slide, 4000.0f);
	listen (tire);
	*hertz = 0.0;
	/* sums of 50 Hz, as it wobbles */
	for (f = 300.0; f < 1500.0; f += 50.0)
	{
		gdouble sum = 0.0;
		guint   i;

		for (i = (guint) (f * N_FFT / RATE); i < (guint) ((f + 50.0) * N_FFT / RATE); i++)
			sum += pow (10.0, get_spectrum ()[i] / 10.0);
		if (f >= 600.0 && f < 1200.0)
			inside += sum;
		else
			outside += sum;
		if (sum > best)
		{
			best = sum;
			*hertz = f + 25.0;
		}
	}
	return 10.0 * log10 (inside / outside);
}

static void
test_squeal (void)
{
	const gdouble calm_most = 6.0;
	gdouble       hertz;
	gfloat        slide;
	gfloat        last = 0.0f;

	/* it begins between half a metre and one a second, whatever the speed */
	g_assert_cmpfloat (lrg_tire_sound_get_squeal (0.5f, 4000.0f, 0.0f, 0.0f), ==, 0.0f);
	g_assert_cmpfloat (lrg_tire_sound_get_squeal (1.0f, 4000.0f, 0.0f, 0.0f), ==, 1.0f);
	g_assert_cmpfloat (lrg_tire_sound_get_squeal (-1.0f, 4000.0f, 0.0f, 0.0f), ==, 1.0f);
	for (slide = 0.0f; slide < 2.0f; slide += 0.05f)
	{
		const gfloat now = lrg_tire_sound_get_squeal (slide, 4000.0f, 0.0f, 0.0f);

		g_assert_cmpfloat (now, >=, last);
		last = now;
	}
	g_assert_cmpfloat (lrg_tire_sound_get_squeal (3.0f, 0.0f, 0.0f, 0.0f), ==, 0.0f);
	g_assert_cmpfloat (lrg_tire_sound_get_squeal (3.0f, 4000.0f, 1.0f, 0.0f), ==, 0.0f);
	g_assert_cmpfloat (lrg_tire_sound_get_squeal (3.0f, 4000.0f, 0.0f, 1.0f), ==, 0.0f);
	g_assert_cmpfloat (lrg_tire_sound_get_squeal (NAN, 4000.0f, 0.0f, 0.0f), ==, 0.0f);

	g_assert_cmpfloat (hear_squeal (0.4f, 0.3f, 0.0f, 0.0f, &hertz), <, calm_most);
	g_assert_cmpfloat (hear_squeal (2.0f, 0.3f, 0.0f, 0.0f, &hertz), >, 15.0);
	g_assert_cmpfloat (hertz, >, 600.0);
	g_assert_cmpfloat (hertz, <, 1200.0);
	/* not on gravel, mud, snow, nor in the wet */
	g_assert_cmpfloat (hear_squeal (2.0f, 1.0f, 1.0f, 0.0f, &hertz), <, calm_most);
	g_assert_cmpfloat (hear_squeal (2.0f, 0.0f, 1.0f, 1.0f, &hertz), <, calm_most);
	g_assert_cmpfloat (hear_squeal (2.0f, 0.0f, 1.0f, 0.0f, &hertz), <, calm_most);
	g_assert_cmpfloat (hear_squeal (2.0f, 0.3f, 0.0f, 1.0f, &hertz), <, calm_most);
}

static void
test_wind (void)
{
	g_autoptr(LrgTireSound) tire = lrg_tire_sound_new (RATE, 4);
	gdouble                 slow;
	gdouble                 fast;

	/* without a tire on the ground; 60 dB for ten times the speed, 18 for twice */
	lrg_tire_sound_set_wind (tire, 20.0f, 0.65f);
	listen (tire);
	slow = get_level (NULL);
	lrg_tire_sound_set_wind (tire, 40.0f, 0.65f);
	listen (tire);
	fast = get_level (NULL);
	g_assert_cmpfloat_with_epsilon (fast - slow, 18.06, 1.5);
	lrg_tire_sound_set_wind (tire, 40.0f, 6.5f);
	listen (tire);
	g_assert_cmpfloat_with_epsilon (get_level (NULL) - fast, 10.0, 1.5);
}

/* ========================================================================== */
/* What an audio thread asks of any source                                    */
/* ========================================================================== */

static gpointer
make_busy (guint   kind,
           guint32 seed)
{
	if (kind == 0)
	{
		LrgCombustionSound *engine = lrg_combustion_sound_new (RATE, seed);

		lrg_combustion_sound_set_engine (engine, 8, 0.005f, LRG_COMBUSTION_LAYOUT_V_CROSS, 0.0f, FALSE);
		lrg_combustion_sound_set_turbo (engine, 0.5f, 90000.0f);
		lrg_combustion_sound_set (engine, 4000.0f, -1.0f, TRUE);
		return engine;
	}
	else
	{
		LrgTireSound *tire = lrg_tire_sound_new (RATE, seed);

		lrg_tire_sound_set_ground (tire, 0.6f, kind == 1 ? 0.1f : 0.8f, 0.2f);
		lrg_tire_sound_set_wind (tire, 20.0f, 0.65f);
		lrg_tire_sound_set (tire, 20.0f, 3.0f, 4000.0f);
		return tire;
	}
}

static void
test_same (void)
{
	g_autofree gfloat *first = g_new0 (gfloat, 2 * RATE);
	g_autofree gfloat *again = g_new0 (gfloat, 2 * RATE);
	guint              kind;

	for (kind = 0; kind < 3; kind++)
	{
		static const guint sizes[] = { 1, 64, 77, 4800 };
		g_autoptr(GObject) one = make_busy (kind, 7);
		g_autoptr(GObject) other = make_busy (kind, 8);
		guint              i;
		guint              at;

		memset (first, 0, 2 * RATE * sizeof (gfloat));
		lrg_audio_source_render (LRG_AUDIO_SOURCE (one), first, RATE, 1, RATE);
		for (i = 0; i < G_N_ELEMENTS (sizes); i++)
		{
			g_autoptr(GObject) twin = make_busy (kind, 7);

			memset (again, 0, 2 * RATE * sizeof (gfloat));
			for (at = 0; at < RATE; at += sizes[i])
				lrg_audio_source_render (LRG_AUDIO_SOURCE (twin), again + at, MIN (sizes[i], RATE - at), 1, RATE);
			g_assert_cmpmem (first, RATE * sizeof (gfloat), again, RATE * sizeof (gfloat));
		}
		/* begun anew it is the same again */
		lrg_audio_source_reset (LRG_AUDIO_SOURCE (one));
		memset (again, 0, 2 * RATE * sizeof (gfloat));
		lrg_audio_source_render (LRG_AUDIO_SOURCE (one), again, RATE, 1, RATE);
		g_assert_cmpmem (first, RATE * sizeof (gfloat), again, RATE * sizeof (gfloat));
		/* both ears hear the same, on top of what is there */
		lrg_audio_source_reset (LRG_AUDIO_SOURCE (one));
		for (i = 0; i < 2 * RATE; i++)
			again[i] = 1.0f;
		lrg_audio_source_render (LRG_AUDIO_SOURCE (one), again, RATE, 2, RATE);
		for (i = 0; i < RATE; i++)
		{
			g_assert_cmpfloat (again[2 * i], ==, 1.0f + first[i]);
			g_assert_cmpfloat (again[2 * i + 1], ==, again[2 * i]);
		}
		/* and another seed is another sound */
		memset (again, 0, 2 * RATE * sizeof (gfloat));
		lrg_audio_source_render (LRG_AUDIO_SOURCE (other), again, RATE, 1, RATE);
		g_assert_cmpint (memcmp (first, again, RATE * sizeof (gfloat)), !=, 0);
	}
}

/* Renders half a second into heard at @at. */
static void
go_on (gpointer source,
       guint    at)
{
	lrg_audio_source_render (LRG_AUDIO_SOURCE (source), heard + at * RATE / 2, RATE / 2, 1, RATE);
}

static void
test_jumps (void)
{
	g_autoptr(LrgCombustionSound) engine = lrg_combustion_sound_new (RATE, 3);
	g_autoptr(LrgTireSound)       tire = lrg_tire_sound_new (RATE, 3);
	gdouble                       steady;

	/* what jumps makes no greater step than what is loudest does anyway */
	memset (heard, 0, FRAMES * sizeof (gfloat));
	lrg_combustion_sound_set (engine, 7000.0f, 1.0f, TRUE);
	go_on (engine, 0);
	go_on (engine, 1);
	steady = get_step (RATE / 2, RATE);
	lrg_combustion_sound_set (engine, 800.0f, 0.0f, TRUE);
	go_on (engine, 2);
	lrg_combustion_sound_set (engine, 7000.0f, 1.0f, TRUE);
	go_on (engine, 3);
	lrg_combustion_sound_set (engine, 0.0f, 0.0f, FALSE);
	go_on (engine, 4);
	lrg_combustion_sound_set (engine, 7000.0f, 1.0f, TRUE);
	go_on (engine, 5);
	g_assert_cmpfloat (get_step (RATE, FRAMES), <, 1.4 * steady);

	/* another engine and another pipe while it sounds */
	memset (heard, 0, FRAMES * sizeof (gfloat));
	go_on (engine, 0);
	lrg_combustion_sound_set_engine (engine, 6, 0.002f, LRG_COMBUSTION_LAYOUT_V, 90.0f, FALSE);
	go_on (engine, 1);
	lrg_combustion_sound_set_exhaust (engine, 0.5f, 0.8f);
	go_on (engine, 2);
	lrg_combustion_sound_set_exhaust (engine, 12.0f, 0.8f);
	go_on (engine, 3);
	lrg_combustion_sound_set_engine (engine, 4, 0.002f, LRG_COMBUSTION_LAYOUT_INLINE, 0.0f, FALSE);
	go_on (engine, 4);
	go_on (engine, 5);
	g_assert_cmpfloat (get_step (0, FRAMES), <, 2.0 * steady);

	/* the loudest of a tire is its squeal */
	memset (heard, 0, FRAMES * sizeof (gfloat));
	lrg_tire_sound_set (tire, 30.0f, 8.0f, 4000.0f);
	go_on (tire, 0);
	go_on (tire, 1);
	steady = get_step (RATE / 2, RATE);
	lrg_tire_sound_set (tire, 0.0f, 0.0f, 4000.0f);
	go_on (tire, 2);
	lrg_tire_sound_set (tire, 30.0f, 8.0f, 4000.0f);
	go_on (tire, 3);
	lrg_tire_sound_set_ground (tire, 0.0f, 1.0f, 0.0f);
	go_on (tire, 4);
	lrg_tire_sound_set_ground (tire, 0.3f, 0.0f, 0.0f);
	go_on (tire, 5);
	g_assert_cmpfloat (get_step (RATE, FRAMES), <, 1.5 * steady);
}

/* No constant pressure, and little that is folded down from above half the rate. */
static void
test_clean (void)
{
	g_autoptr(LrgCombustionSound) engine = lrg_combustion_sound_new (RATE, 3);
	gdouble                       sum = 0.0;
	gdouble                       best = -1000.0;
	guint                         i;

	lrg_combustion_sound_set_exhaust (engine, 1.0f, 0.0f);
	lrg_combustion_sound_set (engine, 7000.0f, 1.0f, TRUE);
	listen (engine);
	for (i = RATE; i < FRAMES; i++)
		sum += (gdouble) heard[i];
	/* 40 dB under what swings */
	g_assert_cmpfloat (fabs (sum / (FRAMES - RATE)), <, 0.01 * 2e-5 * pow (10.0, get_level (NULL) / 20.0));
	/* its harmonics are 58.33 Hz apart: what lies between them near the top is not its own */
	for (i = 200; i < 380; i += 7)
		best = MAX (best, get_tone (7000.0 / 120.0 * ((gdouble) i + 0.5)));
	g_assert_cmpfloat (best, <, get_level (NULL) - 40.0);
}

/* A game may say everything with every picture: what stays the same is not heard. */
static void
test_again (void)
{
	g_autoptr(LrgCombustionSound) once = lrg_combustion_sound_new (RATE, 7);
	g_autoptr(LrgCombustionSound) often = lrg_combustion_sound_new (RATE, 7);
	g_autofree gfloat            *first = g_new0 (gfloat, FRAMES);
	guint                         i;

	memset (heard, 0, FRAMES * sizeof (gfloat));
	for (i = 0; i < FRAMES; i += 800)
	{
		if (i == 0)
		{
			lrg_combustion_sound_set_engine (once, 6, 0.003f, LRG_COMBUSTION_LAYOUT_V, 90.0f, FALSE);
			lrg_combustion_sound_set_exhaust (once, 2.8f, 0.55f);
			lrg_combustion_sound_set (once, 3000.0f, 0.8f, TRUE);
		}
		lrg_combustion_sound_set_engine (often, 6, 0.003f, LRG_COMBUSTION_LAYOUT_V, 90.0f, FALSE);
		lrg_combustion_sound_set_exhaust (often, 2.8f, 0.55f);
		lrg_combustion_sound_set (often, 3000.0f, 0.8f, TRUE);
		lrg_audio_source_render (LRG_AUDIO_SOURCE (once), first + i, 800, 1, RATE);
		lrg_audio_source_render (LRG_AUDIO_SOURCE (often), heard + i, 800, 1, RATE);
	}
	g_assert_cmpmem (first, FRAMES * sizeof (gfloat), heard, FRAMES * sizeof (gfloat));
	/* another displacement alone is another engine */
	lrg_combustion_sound_set_engine (often, 6, 0.0031f, LRG_COMBUSTION_LAYOUT_V, 90.0f, FALSE);
	listen (often);
	memset (first, 0, FRAMES * sizeof (gfloat));
	lrg_audio_source_render (LRG_AUDIO_SOURCE (once), first, FRAMES, 1, RATE);
	g_assert_cmpint (memcmp (first, heard, FRAMES * sizeof (gfloat)), !=, 0);
}

static void
test_silence (void)
{
	const guint kinds = 3;
	guint       kind;

	for (kind = 0; kind < kinds; kind++)
	{
		g_autoptr(GObject) source = make_busy (kind, 7);
		gint64             begin;
		gint64             busy;
		gint64             idle;
		gdouble            most;

		listen (source);
		begin = g_get_monotonic_time ();
		listen (source);
		busy = g_get_monotonic_time () - begin;
		if (kind == 0)
			lrg_combustion_sound_set (LRG_COMBUSTION_SOUND (source), 0.0f, 0.0f, FALSE);
		else
		{
			lrg_tire_sound_set (LRG_TIRE_SOUND (source), 0.0f, 0.0f, 4000.0f);
			lrg_tire_sound_set_wind (LRG_TIRE_SOUND (source), 0.0f, 0.65f);
		}
		listen (source);
		/* all has rung out: exactly nothing, and next to no work */
		begin = g_get_monotonic_time ();
		listen (source);
		idle = g_get_monotonic_time () - begin;
		get_level (&most);
		g_assert_cmpfloat (most, ==, 0.0);
		g_test_message ("%u: a second costs %.2f ms, silence %.3f ms", kind, (gdouble) busy / 1000.0 / SECONDS, (gdouble) idle / 1000.0 / SECONDS);
		if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
			g_assert_cmpint (idle * 3, <, busy);
	}
}

static void
test_nonsense (void)
{
	static const gfloat odd[] = { NAN, INFINITY, -INFINITY, -1.0f, 0.0f, 1e-30f, 0.5f, 1.0f, 3000.0f, 1e30f };
	static const guint  rates[] = { 0, 8000, 44100, 192000, 4000000 };
	gfloat              part[960];
	guint               r;
	guint               i;
	guint               k;

	for (r = 0; r < G_N_ELEMENTS (rates); r++)
	{
		g_autoptr(LrgCombustionSound) engine = lrg_combustion_sound_new (rates[r], 0);
		g_autoptr(LrgTireSound)       tire = lrg_tire_sound_new (rates[r], 0);
		GRand                        *dice = g_rand_new_with_seed (r);

		for (i = 0; i < 600; i++)
		{
#define ODD odd[g_rand_int_range (dice, 0, G_N_ELEMENTS (odd))]
			if (i % 7 == 0)
				lrg_combustion_sound_set_engine (engine, (guint) g_rand_int_range (dice, 0, 40), ODD,
				                                 (LrgCombustionLayout) g_rand_int_range (dice, 0, 6), ODD, g_rand_boolean (dice));
			lrg_combustion_sound_set_exhaust (engine, ODD, ODD);
			lrg_combustion_sound_set_turbo (engine, ODD, ODD);
			lrg_combustion_sound_set (engine, ODD, ODD, g_rand_boolean (dice));
			g_assert_true (isfinite (lrg_combustion_sound_get_level (engine)));
			g_assert_true (isfinite (lrg_combustion_sound_get_firing_frequency (engine)));
			lrg_tire_sound_set_tire (tire, ODD, ODD);
			lrg_tire_sound_set_ground (tire, ODD, ODD, ODD);
			lrg_tire_sound_set (tire, ODD, ODD, ODD);
			lrg_tire_sound_set_wind (tire, ODD, ODD);
			g_assert_true (isfinite (lrg_tire_sound_get_rolling_level (ODD, ODD)));
			g_assert_true (isfinite (lrg_tire_sound_get_squeal (ODD, ODD, ODD, ODD)));
#undef ODD
			memset (part, 0, sizeof part);
			lrg_audio_source_render (LRG_AUDIO_SOURCE (engine), part, 960, 1, 48000);
			for (k = 0; k < 960; k++)
				g_assert_true (isfinite (part[k]));
			memset (part, 0, sizeof part);
			lrg_audio_source_render (LRG_AUDIO_SOURCE (tire), part, 960, 1, 48000);
			for (k = 0; k < 960; k++)
				g_assert_true (isfinite (part[k]));
		}
		/* and it has not taken harm */
		lrg_combustion_sound_set_engine (engine, 4, 0.002f, LRG_COMBUSTION_LAYOUT_INLINE, 0.0f, FALSE);
		lrg_combustion_sound_set_exhaust (engine, 3.0f, 0.8f);
		lrg_combustion_sound_set_turbo (engine, 0.0f, 0.0f);
		lrg_combustion_sound_set (engine, 3000.0f, 0.5f, TRUE);
		for (i = 0; i < 400; i++)
		{
			memset (part, 0, sizeof part);
			lrg_audio_source_render (LRG_AUDIO_SOURCE (engine), part, 960, 1, 48000);
		}
		for (k = 0; k < 960; k++)
			g_assert_cmpfloat (fabsf (part[k]), <, 60.0f);
		g_rand_free (dice);
	}
}

/* The game's thread sets while another one renders. */
static gpointer
render_on (gpointer data)
{
	gpointer *both = data;
	gfloat    part[480];
	guint     i;
	guint     k;

	for (i = 0; i < 1000; i++)
		for (k = 0; k < 2; k++)
		{
			guint n;

			memset (part, 0, sizeof part);
			lrg_audio_source_render (LRG_AUDIO_SOURCE (both[k]), part, 480, 1, RATE);
			for (n = 0; n < 480; n++)
				g_assert_true (isfinite (part[n]));
		}
	return NULL;
}

static void
test_threads (void)
{
	g_autoptr(LrgCombustionSound) engine = lrg_combustion_sound_new (RATE, 3);
	g_autoptr(LrgTireSound)       tire = lrg_tire_sound_new (RATE, 3);
	gpointer                      both[2];
	GThread                      *thread;
	guint                         i;

	both[0] = engine;
	both[1] = tire;
	thread = g_thread_new ("audio", render_on, both);
	for (i = 0; i < 20000; i++)
	{
		lrg_combustion_sound_set (engine, (gfloat) (i % 7000), 1.0f, TRUE);
		if (i % 50 == 0)
			lrg_combustion_sound_set_engine (engine, 1 + i / 50 % 16, 0.003f, (LrgCombustionLayout) (i / 50 % 4), 60.0f, i % 100 == 0);
		lrg_tire_sound_set (tire, (gfloat) (i % 50), (gfloat) (i % 9), 4000.0f);
	}
	g_thread_join (thread);
}

static void
test_types (void)
{
	g_autoptr(GTypeClass)         klass = g_type_class_ref (LRG_TYPE_COMBUSTION_LAYOUT);
	g_autoptr(LrgCombustionSound) engine = g_object_new (LRG_TYPE_COMBUSTION_SOUND, NULL);
	g_autoptr(LrgTireSound)       tire = g_object_new (LRG_TYPE_TIRE_SOUND, NULL);

	g_assert_nonnull (g_enum_get_value_by_nick (G_ENUM_CLASS (klass), "v-cross"));
	/* also those that nobody told their rate sound */
	lrg_combustion_sound_set (engine, 3000.0f, 1.0f, TRUE);
	listen (engine);
	g_assert_cmpfloat (get_level (NULL), >, 80.0);
	lrg_tire_sound_set (tire, 20.0f, 0.0f, 4000.0f);
	listen (tire);
	g_assert_cmpfloat (get_level (NULL), >, 80.0);
}

/* ========================================================================== */

/* The tones of an electric motor go with its rotor. */
static void
test_motor_orders (void)
{
	static const gfloat speeds[] = { 1500.0f, 4000.0f, 9000.0f };
	static const guint  orders[] = { 8, 24, 27, 48, 54 };
	guint               i, k;

	for (i = 0; i < G_N_ELEMENTS (speeds); i++)
	{
		g_autoptr(LrgTractionSound) sound = lrg_traction_sound_new (RATE, 5);
		const gdouble               turn = (gdouble) speeds[i] / 60.0;

		lrg_traction_sound_set (sound, speeds[i], 1.0f);
		listen (sound);
		for (k = 0; k < G_N_ELEMENTS (orders); k++)
		{
			const gdouble tone = get_tone (orders[k] * turn);

			/* a clear line, with nothing half a turn beside it */
			g_assert_cmpfloat (tone, >, 35.0);
			g_assert_cmpfloat (tone, >, get_tone ((orders[k] + 0.5) * turn) + 30.0);
		}
		/* the inverter, twice the current's frequency beside 10 kHz: 4 periods a turn */
		g_assert_cmpfloat (get_tone (10000.0 - 8.0 * turn), >, 35.0);
		g_assert_cmpfloat (get_tone (10000.0 + 8.0 * turn), >, 35.0);
		g_assert_cmpfloat (get_tone (10000.0 + 1.5 * turn), <, 10.0);

		/* three pairs of poles and no gear: other orders, and no teeth */
		lrg_traction_sound_set_motor (sound, 1e5f, 3, 0);
		listen (sound);
		g_assert_cmpfloat (get_tone (18.0 * turn), >, 40.0);
		g_assert_cmpfloat (get_tone (27.0 * turn), <, 10.0);
		g_assert_cmpfloat (get_tone (8.0 * turn), <, 10.0);
	}
}

static gdouble
get_motor_level (gfloat watts,
                 gfloat rpm,
                 gfloat load)
{
	g_autoptr(LrgTractionSound) sound = lrg_traction_sound_new (RATE, 5);

	lrg_traction_sound_set_motor (sound, watts, 4, 27);
	lrg_traction_sound_set (sound, rpm, load);
	listen (sound);
	return get_level (NULL);
}

static void
test_motor_level (void)
{
	const gdouble full = get_motor_level (1e5f, 6000.0f, 1.0f);
	const gdouble half = get_motor_level (1e5f, 6000.0f, 0.5f);
	const gdouble none = get_motor_level (1e5f, 6000.0f, 0.0f);

	g_test_message ("%.1f dB with all torque, %.1f with half, %.1f with none; %.1f at 1500 rpm", full, half, none, get_motor_level (1e5f, 1500.0f, 1.0f));
	g_assert_cmpfloat (full, >, 64.0);
	g_assert_cmpfloat (full, <, 76.0);
	g_assert_cmpfloat (full, >, half + 4.0);
	g_assert_cmpfloat (half, >, none + 10.0);
	/* braking is as loud as pulling, and backward as ahead */
	g_assert_cmpfloat (get_motor_level (1e5f, 6000.0f, -1.0f), ==, full);
	g_assert_cmpfloat (get_motor_level (1e5f, -6000.0f, 1.0f), ==, full);
	g_assert_cmpfloat (get_motor_level (1e6f, 6000.0f, 1.0f), >, full + 9.0);
	g_assert_cmpfloat (full, >, get_motor_level (1e5f, 1500.0f, 1.0f) + 5.0);
	/* one that stands is silent, though it pulls */
	(void) get_motor_level (1e5f, 0.0f, 1.0f);
	{
		gdouble most;

		(void) get_level (&most);
		g_assert_cmpfloat (most, ==, 0.0);
	}
}

/* No clicks, nothing folded down, the same samples in whatever pieces, and rubbish does no harm. */
static void
test_motor_clean (void)
{
	g_autoptr(LrgTractionSound) sound = lrg_traction_sound_new (RATE, 7);
	g_autoptr(LrgTractionSound) twin = lrg_traction_sound_new (RATE, 7);
	g_autofree gfloat          *again = g_new0 (gfloat, FRAMES);
	const gfloat                odd[] = { NAN, INFINITY, -INFINITY, 1e30f, -1e30f, 0.0f };
	gdouble                     steady, most;
	guint                       i, k;

	/* 30000 a minute: 48 and 54 a turn are 24 and 27 kHz, which this rate does not have */
	lrg_traction_sound_set (sound, 30000.0f, 1.0f);
	listen (sound);
	g_assert_cmpfloat (get_tone (48000.0 - 27000.0), <, 0.0);
	g_assert_cmpfloat (get_tone (24.0 * 500.0), >, 40.0);

	memset (heard, 0, FRAMES * sizeof (gfloat));
	lrg_traction_sound_set (sound, 12000.0f, 1.0f);
	go_on (sound, 0);
	go_on (sound, 1);
	steady = get_step (RATE / 2, RATE);
	lrg_traction_sound_set (sound, 0.0f, 0.0f);
	go_on (sound, 2);
	lrg_traction_sound_set (sound, 12000.0f, -1.0f);
	go_on (sound, 3);
	lrg_traction_sound_set (sound, 300.0f, 1.0f);
	go_on (sound, 4);
	lrg_traction_sound_set (sound, 12000.0f, 1.0f);
	go_on (sound, 5);
	g_assert_cmpfloat (get_step (RATE, FRAMES), <, 1.5 * steady);

	lrg_audio_source_reset (LRG_AUDIO_SOURCE (sound));
	lrg_traction_sound_set (twin, 12000.0f, 1.0f);
	listen (sound);
	for (i = 0; i < FRAMES; i += 77)
		lrg_audio_source_render (LRG_AUDIO_SOURCE (twin), again + i, MIN (77, FRAMES - i), 1, RATE);
	g_assert_cmpmem (heard, FRAMES * sizeof (gfloat), again, FRAMES * sizeof (gfloat));

	for (i = 0; i < G_N_ELEMENTS (odd); i++)
		for (k = 0; k < G_N_ELEMENTS (odd); k++)
		{
			lrg_traction_sound_set_motor (sound, odd[i], i * 1000, k * 1000);
			lrg_traction_sound_set (sound, odd[k], odd[i]);
			go_on (sound, 0);
		}
	lrg_traction_sound_set_motor (sound, 1e5f, 4, 27);
	lrg_traction_sound_set (sound, 0.0f, 1.0f);
	listen (sound);
	(void) get_level (&most);
	g_assert_cmpfloat (most, ==, 0.0);
	{
		gint64 begin = g_get_monotonic_time (), busy, idle;

		listen (sound);
		idle = g_get_monotonic_time () - begin;
		lrg_traction_sound_set (sound, 6000.0f, 1.0f);
		begin = g_get_monotonic_time ();
		listen (sound);
		busy = g_get_monotonic_time () - begin;
		g_test_message ("a second costs %.2f ms, silence %.3f ms", (gdouble) busy / 1000.0 / SECONDS, (gdouble) idle / 1000.0 / SECONDS);
	}
}

int
main (int    argc,
      char **argv)
{
	int status;

	g_test_init (&argc, &argv, NULL);
	heard = g_new0 (gfloat, FRAMES);
	g_test_add_func ("/vehicle-sound/types", test_types);
	g_test_add_func ("/vehicle-sound/engine/firing", test_firing);
	g_test_add_func ("/vehicle-sound/engine/cross-plane", test_cross_plane);
	g_test_add_func ("/vehicle-sound/engine/uneven", test_uneven);
	g_test_add_func ("/vehicle-sound/engine/level", test_engine_level);
	g_test_add_func ("/vehicle-sound/engine/parts", test_engine_parts);
	g_test_add_func ("/vehicle-sound/engine/idle", test_idle);
	g_test_add_func ("/vehicle-sound/tire/rolling", test_rolling);
	g_test_add_func ("/vehicle-sound/tire/grounds", test_grounds);
	g_test_add_func ("/vehicle-sound/tire/squeal", test_squeal);
	g_test_add_func ("/vehicle-sound/tire/wind", test_wind);
	g_test_add_func ("/vehicle-sound/motor/orders", test_motor_orders);
	g_test_add_func ("/vehicle-sound/motor/level", test_motor_level);
	g_test_add_func ("/vehicle-sound/motor/clean", test_motor_clean);
	g_test_add_func ("/vehicle-sound/same", test_same);
	g_test_add_func ("/vehicle-sound/jumps", test_jumps);
	g_test_add_func ("/vehicle-sound/clean", test_clean);
	g_test_add_func ("/vehicle-sound/again", test_again);
	g_test_add_func ("/vehicle-sound/silence", test_silence);
	g_test_add_func ("/vehicle-sound/nonsense", test_nonsense);
	g_test_add_func ("/vehicle-sound/threads", test_threads);
	status = g_test_run ();
	g_free (heard);
	return status;
}
