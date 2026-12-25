/* test-ocean-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgOceanSound: how loud the sea is under water, slaps, breath and silence.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define RATE 48000

/* Mean square in an octave around @f, by a pair of poles as wide as that. */
static gdouble
octave (const gfloat *x,
        guint         n,
        gdouble       f)
{
	const gdouble w = 2.0 * G_PI * f / RATE;
	const gdouble alpha = sin (w) * sinh (0.5 * G_LN2 * w / sin (w));
	gdouble       x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0, sum = 0.0, white = 0.0;
	guint         i;

	for (i = 0; i < n; i++)
	{
		const gdouble y = (alpha * (x[i] - x2) + 2.0 * cos (w) * y1 - (1.0 - alpha) * y2) / (1.0 + alpha);

		sum += y * y / n;
		x2 = x1;
		x1 = x[i];
		y2 = y1;
		y1 = y;
	}
	/* the filter lets through as much of flat noise as its bandwidth: per hertz */
	x1 = x2 = y1 = y2 = 0.0;
	for (i = 0; i < 40000; i++)
	{
		const gdouble in = i == 0 ? 1.0 : 0.0;
		const gdouble y = (alpha * (in - x2) + 2.0 * cos (w) * y1 - (1.0 - alpha) * y2) / (1.0 + alpha);

		white += y * y;
		x2 = x1;
		x1 = in;
		y2 = y1;
		y1 = y;
	}
	return sum / (white * 0.5 * RATE);
}

static void
test_below (void)
{
	const gdouble              kilohertz[] = { 0.5, 1.0, 4.0 };
	const guint                n = RATE * 8;
	g_autofree gfloat         *x = g_new (gfloat, n);
	g_autoptr(LrgOceanSound)   sound = lrg_ocean_sound_new (RATE, 5);
	guint                      i;

	lrg_ocean_sound_set_sea (sound, 10.0f, TRUE);
	lrg_ocean_sound_render (sound, x, RATE);
	lrg_ocean_sound_render (sound, x, n);
	for (i = 0; i < 3; i++)
	{
		const gdouble f = kilohertz[i];

		physics_check ("ocean", physics_words ("Noise of the sea under water at %g kHz, wind of 10 m/s", f), "Coates 1990 after Knudsen", "dB re 1 uPa2/Hz",
		               50.0 + 7.5 * sqrt (10.0) + 20.0 * log10 (f) - 40.0 * log10 (f + 0.4), 10.0 * log10 (octave (x, n, f * 1000.0) * 1e12), 4.0);
	}
}

static gdouble
loud (LrgOceanSound *sound,
      guint          n)
{
	g_autofree gfloat *x = g_new (gfloat, n);
	gdouble            sum = 0.0;
	guint              i;

	lrg_ocean_sound_render (sound, x, n);
	for (i = 0; i < n; i++)
	{
		g_assert_true (isfinite (x[i]));
		sum += (gdouble) x[i] * x[i] / n;
	}
	return 10.0 * log10 (sum / 4e-10 + 1e-12);
}

static void
test_things (void)
{
	g_autoptr(LrgOceanSound) sound = lrg_ocean_sound_new (RATE, 5);
	gdouble                  calm, storm, quiet, hard;
	guint                    i;

	g_assert_cmpfloat (loud (sound, RATE), <, -100.0);
	lrg_ocean_sound_set_sea (sound, 6.0f, FALSE);
	(void) loud (sound, RATE);
	calm = loud (sound, 10 * RATE);
	lrg_ocean_sound_set_sea (sound, 18.0f, FALSE);
	(void) loud (sound, RATE);
	storm = loud (sound, 10 * RATE);
	g_test_message ("sea %.1f dB at 6 m/s, %.1f dB at 18 m/s", calm, storm);
	g_assert_cmpfloat (storm, >, calm + 10.0);
	lrg_ocean_sound_set_sea (sound, 0.0f, FALSE);
	(void) loud (sound, RATE);
	g_assert_cmpfloat (loud (sound, RATE), <, -20.0);
	/* a slap, and then nothing any more */
	lrg_ocean_sound_slap (sound, 100.0f, 2.0f);
	hard = loud (sound, RATE / 10);
	for (i = 0; i < 40; i++)
		(void) loud (sound, RATE / 10);
	g_test_message ("a slap of 100 N s: %.1f dB", hard);
	g_assert_cmpfloat (hard, >, 60.0);
	g_assert_cmpfloat (loud (sound, RATE), <, 0.0);
	lrg_ocean_sound_set_breath (sound, 0.0005f, 0.0f);
	(void) loud (sound, RATE / 4);
	quiet = loud (sound, RATE);
	lrg_ocean_sound_set_breath (sound, -0.003f, 0.0f);
	(void) loud (sound, RATE / 4);
	hard = loud (sound, RATE);
	g_test_message ("breath %.1f and %.1f dB", quiet, hard);
	g_assert_cmpfloat (hard, >, quiet + 15.0);
	lrg_ocean_sound_set_breath (sound, 0.0f, 0.0005f);
	(void) loud (sound, RATE / 4);
	g_assert_cmpfloat (loud (sound, RATE), >, 40.0);
}

static void
test_nonsense (void)
{
	const gfloat             bad[] = { 0.0f, -1.0f, 1e-30f, 1e30f, NAN, INFINITY, -INFINITY };
	g_autoptr(LrgOceanSound) sound = lrg_ocean_sound_new (0, 0);
	guint                    i, j;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (j = 0; j < G_N_ELEMENTS (bad); j++)
		{
			lrg_ocean_sound_set_sea (sound, bad[i], j % 2);
			lrg_ocean_sound_set_surf (sound, bad[j]);
			lrg_ocean_sound_slap (sound, bad[i], bad[j]);
			lrg_ocean_sound_set_breath (sound, bad[j], bad[i]);
			(void) loud (sound, 700);
		}
	/* more than it has room for */
	for (i = 0; i < 1000; i++)
		lrg_ocean_sound_slap (sound, 1.0f, 1.0f);
	(void) loud (sound, 700);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ocean/sound/below", test_below);
	g_test_add_func ("/ocean/sound/things", test_things);
	g_test_add_func ("/ocean/sound/nonsense", test_nonsense);
	return g_test_run ();
}
