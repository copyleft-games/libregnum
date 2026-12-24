/* test-liquid-sound.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Bubbles, splashes and pours: notes, decay and level in pascal.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define RATE (48000)

static gdouble
rms (const gfloat *x,
     guint         n)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
		sum += (gdouble) x[i] * x[i];
	return sqrt (sum / MAX (n, 1));
}

static gdouble
decibel (gdouble pascal)
{
	return 20.0 * log10 (MAX (pascal, 1e-12) / 2e-5);
}

/* Power at a frequency. */
static gdouble
tone (const gfloat *x,
      guint         n,
      gdouble       f)
{
	gdouble a = 0.0;
	gdouble b = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		gdouble w = 0.5 - 0.5 * cos (2.0 * G_PI * i / n);

		a += w * x[i] * cos (2.0 * G_PI * f * i / RATE);
		b += w * x[i] * sin (2.0 * G_PI * f * i / RATE);
	}
	return a * a + b * b;
}

/* One bubble: Minnaert's note, its decay, and p = rho V'' / (2 pi r). */
static void
test_bubble (void)
{
	const gdouble radius[] = { 0.001, 0.003, 0.02 };
	guint         k;

	for (k = 0; k < G_N_ELEMENTS (radius); k++)
	{
		g_autoptr(LrgLiquidSound) sound = lrg_liquid_sound_new (NULL, RATE, 1);
		g_autoptr(LrgLiquidSound) under = lrg_liquid_sound_new (NULL, RATE, 1);
		g_autoptr(LrgLiquid)      water = lrg_liquid_new_preset (NULL);
		static gfloat             x[RATE];
		static gfloat             y[RATE];
		const gdouble             r = radius[k];
		const gdouble             f = 3.283 / r;
		const gdouble             volume = 4.0 * G_PI * r * r * r * 0.02 * 4.0 * G_PI * G_PI * f * f;
		gdouble                   best = 0.0;
		gdouble                   at = 0.0;
		gdouble                   g;
		gdouble                   peak = 0.0;
		gdouble                   fall;
		guint                     n;
		guint                     i;

		g_assert_true (lrg_liquid_sound_add_bubble (sound, (gfloat) r, 0.02f, 0.01f));
		g_assert_true (lrg_liquid_sound_add_bubble (under, (gfloat) r, 0.02f, 0.01f));
		/* in odd pieces, as a sound card asks for them */
		for (i = 0; i < RATE; i += n)
		{
			n = MIN (511, RATE - i);
			lrg_liquid_sound_render (sound, FALSE, &x[i], n);
		}
		lrg_liquid_sound_render (under, TRUE, y, RATE);
		g_assert_cmpfloat (rms (x, 470), ==, 0.0);
		for (g = 0.9 * f; g < 1.1 * f; g += 0.002 * f)
		{
			gdouble p = tone (&x[480], 4800, g);

			if (p > best)
			{
				best = p;
				at = g;
			}
		}
		for (i = 0; i < RATE; i++)
			peak = MAX (peak, fabsf (x[i]));
		/* energy left after a while against the damping */
		n = (guint) (0.5 / lrg_liquid_bubble_damping (water, (gfloat) r) * RATE);
		fall = rms (&x[600 + n], 2 * n) / rms (&x[600], 2 * n);
		g_test_message ("bubble %.0f mm: %.0f Hz, true %.0f; %.4f Pa at first, true %.4f; falls to %.3f, true %.3f", r * 1000.0, at, f,
		                peak, 1.204 * volume / (2.0 * G_PI), fall, exp (-0.5));
		physics_check ("bubbles", physics_words ("Note of a bubble of %.0f mm", r * 1000.0), "Minnaert", "Hz", f,
		               at, 0.012 * f);
		g_assert_cmpfloat_with_epsilon (at, f, 0.012 * f);
		g_assert_cmpfloat (peak, <, 1.01 * 1.204 * volume / (2.0 * G_PI));
		g_assert_cmpfloat (peak, >, 0.75 * 1.204 * volume / (2.0 * G_PI));
		g_assert_cmpfloat_with_epsilon (fall, exp (-0.5), 0.05);
		/* in water: rho_water / 2 rho_air as much */
		g_assert_cmpfloat_with_epsilon (rms (y, RATE) / rms (x, RATE), 998.2 / 1.204 / 2.0, 1.0);
	}
}

/* A sheet over a weir: 74 to 78 dB of sound power for each metre of it was
 * measured at broad-crested ones with some 0.2 m2/s and a drop of 1 m (Hathway,
 * Kang and Johnson 2014); of 1 W in all directions 1 m gets 11 dB less than its
 * power.  For a tap nothing was found.  More liquid is louder, the same seed the
 * same sound. */
static void
test_pour (void)
{
	const gdouble rate[] = { 5e-5, 2e-4, 2e-3 };
	gdouble       level[3];
	static gfloat x[RATE * 2];
	static gfloat y[RATE * 2];
	guint         k;

	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgLiquidSound) sound = lrg_liquid_sound_new (NULL, RATE, 5);
		g_autoptr(LrgLiquidSound) twin = lrg_liquid_sound_new (NULL, RATE, 5);
		const gdouble             d = sqrt (rate[k] / 2.4 * 4.0 / G_PI);

		lrg_liquid_sound_set_pour (sound, (gfloat) rate[k], 2.4f, (gfloat) d, 0.3f);
		lrg_liquid_sound_set_pour (twin, (gfloat) rate[k], 2.4f, (gfloat) d, 0.3f);
		lrg_liquid_sound_render (sound, FALSE, x, RATE * 2);
		lrg_liquid_sound_render (twin, FALSE, y, RATE * 2);
		g_assert_cmpmem (x, sizeof x, y, sizeof y);
		level[k] = decibel (rms (x, RATE * 2));
		g_test_message ("%.2f l/s: %.1f dB at 1 m, %u bubbles at a time", rate[k] * 1000.0, level[k],
		                lrg_liquid_sound_get_n_bubbles (sound));
		lrg_liquid_sound_set_pour (sound, 0.0f, 0.0f, 0.0f, 0.0f);
		lrg_liquid_sound_render (sound, FALSE, x, RATE * 2);
		g_assert_cmpfloat (rms (&x[RATE], RATE), <, 1e-6);
	}
	g_assert_cmpfloat (level[1], >, 40.0);
	g_assert_cmpfloat (level[1], <, 60.0);
	g_assert_cmpfloat (level[1], >, level[0]);
	g_assert_cmpfloat (level[2], >, level[1]);
	{
		g_autoptr(LrgLiquidSound) weir = lrg_liquid_sound_new (NULL, RATE, 5);
		gdouble                   got;

		/* 5 m wide, 15 cm thick at 1.3 m/s, falling 0.91 m */
		lrg_liquid_sound_set_pour (weir, 1.0f, 4.43f, 0.15f, 0.914f);
		lrg_liquid_sound_render (weir, FALSE, x, RATE * 2);
		got = decibel (rms (x, RATE * 2)) + 11.0 - 10.0 * log10 (5.1);
		g_test_message ("weir: %.1f dB of power a metre, measured 74 to 78", got);
		physics_check ("bubbles", "Weir, power of a metre of it", "measured, 74 to 78", "dB", 76.0,
		               got, 2.0);
		g_assert_cmpfloat (got, >, 74.0);
		g_assert_cmpfloat (got, <, 78.0);
	}
}

/* It is as loud in blocks of an audio device as in one piece. */
static void
test_blocks (void)
{
	static const guint block[4] = { RATE * 4, 1024, 512, 100 };
	static gfloat      x[RATE * 4];
	gdouble            level[4];
	guint              k;

	for (k = 0; k < 4; k++)
	{
		g_autoptr(LrgLiquidSound) sound = lrg_liquid_sound_new (NULL, RATE, 5);
		guint                     i;

		lrg_liquid_sound_set_pour (sound, 2e-4f, 2.4f, 0.01f, 0.3f);
		for (i = 0; i + block[k] <= RATE * 4; i += block[k])
			lrg_liquid_sound_render (sound, FALSE, &x[i], block[k]);
		level[k] = decibel (rms (x, i));
		g_test_message ("0.2 l/s in blocks of %u: %.1f dB", block[k], level[k]);
		g_assert_cmpfloat_with_epsilon (level[k], level[0], 1.0);
	}
}

/* A vessel that is taken away rings out: no step in the sound. */
static void
test_vessel_gone (void)
{
	g_autoptr(LrgLiquidSound) sound = lrg_liquid_sound_new (NULL, RATE, 9);
	static gfloat             x[RATE];
	gdouble                   inside = 0.0;
	gdouble                   edge = 0.0;
	guint                     i;

	lrg_liquid_sound_set_vessel (sound, 0.035f, 0.05f);
	lrg_liquid_sound_set_pour (sound, 2e-4f, 2.4f, 0.01f, 0.3f);
	lrg_liquid_sound_render (sound, FALSE, x, RATE / 2);
	lrg_liquid_sound_set_vessel (sound, 0.0f, 0.0f);
	lrg_liquid_sound_set_pour (sound, 0.0f, 0.0f, 0.0f, 0.0f);
	lrg_liquid_sound_render (sound, FALSE, &x[RATE / 2], RATE / 2);
	for (i = 2; i < RATE - 1; i++)
	{
		const gdouble d = fabs (x[i + 1] - 3.0 * x[i] + 3.0 * x[i - 1] - x[i - 2]);

		if (i + 1 >= RATE / 2 && i + 1 <= RATE / 2 + 2)
			edge = MAX (edge, d);
		else if (i < RATE / 2)
			inside = MAX (inside, d);
	}
	g_test_message ("sharpest where it goes %.4f, before %.4f", edge, inside);
	g_assert_cmpfloat (edge, <, inside);
	g_assert_cmpfloat (rms (&x[RATE * 3 / 4], RATE / 4), <, 1e-4);
}

/* A glass that fills: its air column's note rises. */
static void
test_vessel (void)
{
	const gdouble air[2] = { 0.10, 0.03 };
	guint         k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgLiquidSound) sound = lrg_liquid_sound_new (NULL, RATE, 9);
		static gfloat             x[RATE * 4];
		const gdouble             f = 343.2 / (4.0 * (air[k] + 0.6 * 0.035));
		gdouble                   here = 0.0;
		gdouble                   beside = 0.0;
		guint                     i;

		lrg_liquid_sound_set_vessel (sound, 0.035f, (gfloat) air[k]);
		lrg_liquid_sound_set_pour (sound, 1e-4f, 1.8f, 0.008f, 0.2f);
		lrg_liquid_sound_render (sound, FALSE, x, RATE * 4);
		for (i = 1; i < 40; i++)
		{
			here += tone (&x[i * 4800], 4800, f);
			beside += 0.5 * (tone (&x[i * 4800], 4800, 0.7 * f) + tone (&x[i * 4800], 4800, 1.4 * f));
		}
		g_test_message ("%.0f mm of air ring at %.0f Hz, %.1f dB above the sound beside", air[k] * 1000.0, f,
		                10.0 * log10 (here / beside));
		g_assert_cmpfloat (here, >, 4.0 * beside);
	}
}

/* Splashes: heavier and faster is louder; the large bubble comes when the
 * cavity closes; everything ends. */
static void
test_splash (void)
{
	LrgLiquidSplash stone = { 0 };
	gdouble         level[3];
	gdouble         under[2];
	static gfloat   x[RATE * 3];
	guint           k;
	guint           i;

	for (k = 0; k < 3; k++)
	{
		g_autoptr(LrgLiquidSound) sound = lrg_liquid_sound_new (NULL, RATE, 3);
		gdouble                   peak = 0.0;

		stone.radius = k == 0 ? 0.01f : 0.09f;
		stone.mass = 2600.0f * 4.18879f * stone.radius * stone.radius * stone.radius;
		stone.velocity[1] = k == 2 ? -6.0f : -2.0f;
		stone.density = 998.2f;
		g_assert_true (lrg_liquid_sound_add_splash (sound, &stone, 0.1f));
		lrg_liquid_sound_render (sound, FALSE, x, RATE * 3);
		for (i = 0; i < RATE * 3; i++)
			peak = MAX (peak, fabsf (x[i]));
		level[k] = decibel (peak);
		g_test_message ("stone of %.0f mm at %.0f m/s: peak %.3f Pa, %.1f dB", stone.radius * 2000.0, -stone.velocity[1], peak, level[k]);
		g_assert_cmpfloat (rms (x, 4700), ==, 0.0);
		g_assert_cmpfloat (rms (&x[RATE * 2], RATE), <, 1e-4);
	}
	/* as a source it is heard in the air, or under water by the pressure there */
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgLiquidSound) sound = lrg_liquid_sound_new (NULL, RATE, 3);

		lrg_liquid_sound_set_below (sound, k == 1);
		g_assert_true (lrg_liquid_sound_add_splash (sound, &stone, 0.0f));
		memset (x, 0, sizeof x);
		g_assert_true (lrg_audio_source_render (LRG_AUDIO_SOURCE (sound), x, RATE, 1, RATE));
		under[k] = decibel (rms (x, RATE));
	}
	g_test_message ("%.1f dB in the air, %.1f under water", under[0], under[1]);
	g_assert_cmpfloat (under[1], >, under[0] + 40.0);
	g_assert_cmpfloat (level[1], >, level[0] + 6.0);
	g_assert_cmpfloat (level[2], >, level[1] + 3.0);
	g_assert_cmpfloat (level[2], <, 120.0);
}

/* A weir is heard where it falls. */
static void
test_flow (void)
{
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { 8.0f, 4.0f, 2.0f };
	const gfloat              half[3] = { 2.0f, 1.0f, 1.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirSnapshot) snapshot = NULL;
	g_autoptr(LrgLiquidFlow)  flow = NULL;
	g_autoptr(LrgLiquidSound) sound = lrg_liquid_sound_new (NULL, RATE, 2);
	gfloat                    m[16];
	gfloat                    at[3];
	gfloat                    x[4800];
	guint                     i;

	lrg_math3d_identity (m);
	m[12] = 2.0f;
	m[13] = 1.0f;
	m[14] = 1.0f;
	lrg_air_grid_add_box (grid, half, m, 1);
	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
	lrg_air_grid_update (grid);
	snapshot = lrg_air_grid_ref_snapshot (grid);
	flow = lrg_liquid_flow_new (NULL, snapshot, 1, NULL, NULL);
	g_assert_true (lrg_liquid_flow_get_snapshot (flow) == snapshot);
	lrg_liquid_flow_add_source (flow, (const gfloat[3]) { 1.0f, 2.5f, 1.0f }, 0.5f, 0.05f, NULL);
	for (i = 0; i < 1200; i++)
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_sound_listen_to_flow (sound, flow, (const gfloat[3]) { 4, 1, 1 }, 3.0f, at), 0.05, 0.005);
	g_test_message ("falls at %.2f %.2f %.2f", at[0], at[1], at[2]);
	g_assert_cmpfloat_with_epsilon (at[0], 4.0, 0.3);
	g_assert_cmpfloat (at[1], <, 0.5);
	lrg_liquid_sound_render (sound, FALSE, x, 4800);
	g_assert_cmpfloat (rms (x, 4800), >, 0.01);
	g_assert_cmpfloat (lrg_liquid_sound_listen_to_flow (sound, flow, (const gfloat[3]) { 40, 1, 1 }, 3.0f, NULL), ==, 0.0f);
}

/* A litre of air 10 m down comes up as two, at the speed of its bubbles; a
 * kettle steams with what the heat leaves: 2 kW make 0.886 g/s. */
static void
test_rising (void)
{
	const gfloat                lo[3] = { -5.0f, -20.0f, -5.0f };
	const gfloat                hi[3] = { 5.0f, 0.0f, 5.0f };
	const gfloat                deep[3] = { 0.0f, -10.0f, 0.0f };
	const gfloat                hot[3] = { 0.0f, -0.1f, 0.0f };
	g_autoptr(LrgLiquidBasin)   sea = lrg_liquid_basin_new (NULL, lo, hi);
	g_autoptr(LrgLiquidBubbles) air = lrg_liquid_bubbles_new (NULL, LRG_LIQUID_FIELD (sea), 20000, 1);
	g_autoptr(LrgLiquidBubbles) pot = lrg_liquid_bubbles_new (NULL, LRG_LIQUID_FIELD (sea), 20000, 1);
	g_autoptr(LrgLiquidSound)   sound = lrg_liquid_sound_new (NULL, RATE, 1);
	const gfloat               *b;
	gfloat                      x[800];
	guint                       n;
	guint                       i;
	gdouble                     out = 0.0;
	gdouble                     steam = 0.0;
	gdouble                     when = 0.0;
	gdouble                     loud = 0.0;

	g_assert_cmpuint (lrg_liquid_bubbles_add (air, deep, 0.5f, 1e-3f, 0.005f), ==, 15279);
	b = lrg_liquid_bubbles_get (air, &n);
	g_assert_cmpuint (n, ==, 4 * 15279);
	g_assert_cmpfloat_with_epsilon (b[3], 0.005, 1e-5);
	for (i = 0; i < 60 * 60 && out < 1.9e-3; i++)
	{
		gdouble gas;

		lrg_liquid_bubbles_advance (air, 1.0f / 60.0f, 101325.0f, &gas, NULL);
		out += gas;
		when = (i + 1) / 60.0;
	}
	g_test_message ("%.3f l after %.1f s, true %.3f l", out * 1000.0, when, 1.0 + 998.2 * 9.81 * 10.0 / 101325.0);
	g_assert_cmpfloat_with_epsilon (out, (1.0 + 998.2 * 9.81 * 10.0 / 101325.0) * 1e-3, 2e-5);
	/* 0.235 m/s after Clift, Grace and Weber */
	physics_check ("bubbles", "A litre of air let out 10 m down", "Boyle", "l", 1.0 + 998.2 * 9.81 * 10.0 / 101325.0,
	               out * 1e3, 0.02);
	g_assert_cmpfloat_with_epsilon (10.0 / when, 0.235, 0.02);

	lrg_liquid_bubbles_set_sound (pot, sound);
	lrg_liquid_bubbles_set_boiling (pot, hot, 0.08f, 1.0f, 372.0f, 2000.0f);
	for (i = 0; i < 60 * 20; i++)
	{
		gdouble s;
		guint   k;

		lrg_liquid_bubbles_advance (pot, 1.0f / 60.0f, 101325.0f, NULL, &s);
		steam += i >= 600 ? s : 0.0;
		lrg_liquid_sound_render (sound, FALSE, x, 800);
		for (k = 0; k < 800 && i >= 600; k++)
			loud += x[k] * x[k] / (600.0 * 800.0);
	}
	g_test_message ("%.3f g/s of steam at %.2f K, true 0.886; %.1f dB at 1 m", steam * 100.0,
	                lrg_liquid_bubbles_get_temperature (pot), decibel (sqrt (loud)));
	physics_check ("bubbles", "Steam of 2 kW", "latent heat", "g/s", 0.886,
	               steam * 100.0, 0.01);
	g_assert_cmpfloat_with_epsilon (steam * 100.0, 0.886, 0.01);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_bubbles_get_temperature (pot), 373.15, 0.01);
	g_assert_cmpfloat (decibel (sqrt (loud)), >, 35.0);
	g_assert_cmpfloat (decibel (sqrt (loud)), <, 80.0);
}

/* Ears that go under: each octave has the gain that was asked for, both ears the
 * same, it clicks neither way, and what never went under is not touched. */
static void
test_immersion (void)
{
	const guint                n = 48000;
	const gfloat               at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               beside[3] = { 1.0f, 0.0f, 0.0f };
	g_autoptr(LrgLiquid)       water = lrg_liquid_new_preset (NULL);
	LrgLiquidHearing           hearing;
	guint                      b;
	guint                      i;

	lrg_liquid_get_hearing (water, FALSE, TRUE, &hearing);
	g_assert_cmpfloat_with_epsilon (hearing.surface_gain, 2.0f, 0.01f);
	for (b = 0; b < 8; b++)
	{
		const gdouble          f = 62.5 * (1u << b);
		g_autoptr(LrgAirSound) sound = lrg_air_sound_new (48000, 4);
		g_autofree gfloat     *hum = g_new (gfloat, n);
		g_autofree gfloat     *out = g_new0 (gfloat, 2 * n);
		gdouble                dry = 0.0;
		gdouble                wet = 0.0;
		gdouble                step = 0.0;

		for (i = 0; i < n; i++)
			hum[i] = (gfloat) sin (2.0 * G_PI * f * i / n);
		lrg_air_sound_set_offline (sound, TRUE);
		lrg_air_sound_set_ears (sound, LRG_AIR_EARS_POINT);
		lrg_air_sound_set_listener (sound, at, NULL, NULL);
		g_assert_cmpuint (lrg_air_sound_play (sound, hum, n, TRUE, beside), !=, 0);
		for (i = 0; i < n; i += 800)
		{
			if (i == 24000)
				lrg_air_sound_set_immersion (sound, 1.0f, hearing.ear_gain);
			lrg_air_sound_update (sound);
			g_assert_true (lrg_audio_source_render (LRG_AUDIO_SOURCE (sound), out + 2 * i, 800, 2, 48000));
		}
		for (i = 9600; i < 24000; i++)
			dry += out[2 * i] * out[2 * i];
		for (i = 33600; i < 48000; i++)
		{
			wet += out[2 * i] * out[2 * i];
			g_assert_cmpfloat (out[2 * i], ==, out[2 * i + 1]);
		}
		for (i = 23000; i < 30000; i++)
			step = MAX (step, fabs ((gdouble) out[2 * i + 2] - out[2 * i]));
		g_test_message ("%5.0f Hz: %.1f dB, asked %.1f", f, 10.0 * log10 (wet / dry), 20.0 * log10 (hearing.ear_gain[b]));
		/* the notch at 4 kHz is narrower than its shelves can make it */
		g_assert_cmpfloat_with_epsilon (10.0 * log10 (wet / dry), 20.0 * log10 (hearing.ear_gain[b]), b == 6 ? 5.0 : 2.5);
		/* no step higher than the hum itself makes */
		g_assert_cmpfloat (step, <, 1.05 * sqrt (2.0 * dry / 14400.0) * 2.0 * sin (G_PI * f / n) + 1e-6);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/liquid/sound/bubble", test_bubble);
	g_test_add_func ("/liquid/sound/pour", test_pour);
	g_test_add_func ("/liquid/sound/blocks", test_blocks);
	g_test_add_func ("/liquid/sound/vessel", test_vessel);
	g_test_add_func ("/liquid/sound/vessel-gone", test_vessel_gone);
	g_test_add_func ("/liquid/sound/splash", test_splash);
	g_test_add_func ("/liquid/sound/flow", test_flow);
	g_test_add_func ("/liquid/bubbles/rising", test_rising);
	g_test_add_func ("/liquid/sound/immersion", test_immersion);
	return g_test_run ();
}
