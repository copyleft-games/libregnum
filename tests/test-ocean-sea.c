/* test-ocean-sea.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSea against linear theory, Stokes and the spectra it is made of.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G   9.80665
#define TAU (2.0 * G_PI)

/* One wave along x. */
static LrgSea *
one_wave (gfloat amplitude,
          gfloat length,
          gfloat depth)
{
	LrgSea      *sea = lrg_sea_new ();
	const gfloat wave[5] = { 1.0f, 0.0f, amplitude, length, 0.0f };

	lrg_sea_set_depth (sea, depth);
	lrg_sea_set_waves (sea, wave, 5);
	return sea;
}

/* How far the crest near @from has come, to a millimetre. */
static gdouble
find_crest (LrgSea  *sea,
            gdouble  from,
            gdouble  reach)
{
	gdouble lo = from - reach;
	gdouble hi = from + reach;
	guint   round;

	for (round = 0; round < 6; round++)
	{
		gdouble best = -1e9;
		gdouble at = lo;
		guint   i;

		for (i = 0; i <= 40; i++)
		{
			const gdouble x = lo + (hi - lo) * i / 40.0;
			const gdouble y = lrg_sea_get_height (sea, (gfloat) x, 0.0f);

			if (y > best)
			{
				best = y;
				at = x;
			}
		}
		reach = (hi - lo) / 20.0;
		lo = at - reach;
		hi = at + reach;
	}
	return 0.5 * (lo + hi);
}

static void
test_speed (void)
{
	const struct
	{
		gfloat length;
		gfloat depth;
	} cases[] = { { 50.0f, 1000.0f }, { 6.0f, 1000.0f }, { 50.0f, 5.0f }, { 100.0f, 2.0f } };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgSea) sea = one_wave (0.004f * MIN (cases[i].length, 10.0f * cases[i].depth), cases[i].length, cases[i].depth);
		const gdouble     k = TAU / cases[i].length;
		const gdouble     speed = sqrt (G / k * tanh (k * cases[i].depth));
		gdouble           x;
		guint             j;

		x = find_crest (sea, 0.25 * cases[i].length, 0.25 * cases[i].length);
		for (j = 0; j < 100; j++)
			lrg_sea_advance (sea, 0.01);
		physics_check ("ocean", physics_words ("Speed of waves of %g m over %g m", cases[i].length, cases[i].depth),
		               "linear theory, (g/k tanh kh)^1/2", "m/s", speed, find_crest (sea, x + speed, 0.2 * cases[i].length) - x, 0.005 * speed);
	}
}

/* The largest speed of the water at a depth, over a wave. */
static gdouble
most_speed (LrgSea *sea,
            gfloat  y,
            gfloat  length,
            guint   axis)
{
	gdouble most = 0.0;
	guint   i;

	for (i = 0; i < 200; i++)
	{
		const gfloat p[3] = { length * (gfloat) i / 200.0f, y, 3.0f };
		LrgSeaPoint  at;

		lrg_sea_sample (sea, p, &at);
		most = MAX (most, fabs (at.velocity[axis]));
	}
	return most;
}

static void
test_decay (void)
{
	g_autoptr(LrgSea) deep = one_wave (0.2f, 40.0f, 1000.0f);
	g_autoptr(LrgSea) shallow = one_wave (0.05f, 40.0f, 4.0f);
	const gdouble     k = TAU / 40.0;
	const gdouble     w = sqrt (G * k);
	const gdouble     ws = sqrt (G * k * tanh (4.0 * k));
	gdouble           most = -1e9;
	gdouble           least = 1e9;
	guint             i;

	physics_check ("ocean", "Speed of the water at 20 m under waves of 40 m, 0.2 m high", "a w exp (-k d)", "mm/s", 200.0 * w * exp (-k * 20.0),
	               1e3 * most_speed (deep, -20.0f, 40.0f, 0), 0.2);
	physics_check ("ocean", "The same at 5 m, up and down", "a w exp (-k d)", "mm/s", 200.0 * w * exp (-k * 5.0),
	               1e3 * most_speed (deep, -5.0f, 40.0f, 1), 2.0);
	physics_check ("ocean", "Speed of the water at the ground, waves of 40 m, 5 cm high, over 4 m", "a w / sinh kh", "mm/s",
	               50.0 * ws / sinh (4.0 * k), 1e3 * most_speed (shallow, -3.999f, 40.0f, 0), 1.0);
	for (i = 0; i < 200; i++)
	{
		const gfloat p[3] = { 40.0f * (gfloat) i / 200.0f, -3.999f, 0.0f };
		LrgSeaPoint  at;

		lrg_sea_sample (shallow, p, &at);
		most = MAX (most, at.head);
		least = MIN (least, at.head);
	}
	physics_check ("ocean", "Pressure at the ground below them, crest to trough", "rho g H / cosh kh", "mm of water", 100.0 / cosh (4.0 * k),
	               1e3 * (most - least), 1.0);
}

/* Crests are higher than troughs are deep, and no water comes or goes. */
static void
test_shape (void)
{
	const gdouble     a = 1.0;
	const gdouble     length = 40.0;
	const gdouble     k = TAU / length;
	g_autoptr(LrgSea) sea = one_wave ((gfloat) a, (gfloat) length, 1000.0f);
	gdouble           sum = 0.0;
	gdouble           top = -1e9;
	gdouble           low = 1e9;
	guint             i;

	for (i = 0; i < 4000; i++)
	{
		const gdouble y = lrg_sea_get_height (sea, (gfloat) (length * i / 4000.0), 0.0f);

		sum += y / 4000.0;
		top = MAX (top, y);
		low = MIN (low, y);
	}
	physics_check ("ocean", "Crest of a wave 2 m high and 40 m long", "Stokes, a + k a2 / 2", "m", a + 0.5 * k * a * a, top, 0.01);
	physics_check ("ocean", "Its trough", "Stokes, -a + k a2 / 2", "m", -a + 0.5 * k * a * a, low, 0.01);
	physics_check ("ocean", "Mean level of steep waves", "the water that is there", "mm", 0.0, 1e3 * sum, 3.0);
}

/* What floats along goes with Stokes' drift. */
static void
test_drift (void)
{
	const gdouble     a = 0.5;
	const gdouble     length = 30.0;
	const gdouble     k = TAU / length;
	const gdouble     w = sqrt (G * k);
	const gdouble     period = TAU / w;
	g_autoptr(LrgSea) sea = one_wave ((gfloat) a, (gfloat) length, 1000.0f);
	const guint       steps = 200;
	/* where the water is at its mean depth */
	gfloat            p[3] = { (gfloat) (a * exp (-k * 2.0)), -2.0f, 0.0f };
	gfloat            from;
	guint             i;

	from = p[0];
	for (i = 0; i < 20 * steps; i++)
	{
		LrgSeaPoint at;
		gfloat      half[3];
		guint       j;

		lrg_sea_sample (sea, p, &at);
		for (j = 0; j < 3; j++)
			half[j] = p[j] + 0.5f * (gfloat) (period / steps) * at.velocity[j];
		lrg_sea_advance (sea, 0.5 * period / steps);
		lrg_sea_sample (sea, half, &at);
		for (j = 0; j < 3; j++)
			p[j] += (gfloat) (period / steps) * at.velocity[j];
		lrg_sea_advance (sea, 0.5 * period / steps);
	}
	physics_check ("ocean", "Drift of what is 2 m under waves of 1 m and 30 m", "Stokes 1847, a2 w k exp (-2kd)", "mm/s",
	               1e3 * a * a * w * k * exp (-2.0 * k * 2.0), 1e3 * (p[0] - from) / (20.0 * period), 1.0);
}

static void
test_grown_sea (void)
{
	g_autoptr(LrgSea) sea = lrg_sea_new ();
	const gdouble     wind = 10.0;
	gdouble           sum = 0.0;
	gdouble           squares = 0.0;
	gdouble           last = 0.0;
	gdouble           peak;
	guint             ups = 0;
	const guint       n = 60000;
	guint             i;

	lrg_sea_set_spectrum (sea, LRG_SEA_SPECTRUM_PIERSON_MOSKOWITZ, 1.0f);
	lrg_sea_set_wind (sea, (gfloat) wind, 0.0f);
	lrg_sea_settle (sea, -1.0f);
	peak = lrg_sea_get_peak_period (sea);
	for (i = 0; i < n; i++)
	{
		const gdouble y = lrg_sea_get_height (sea, 12.0f, -40.0f);

		sum += y;
		squares += y * y;
		if (i > 0 && last <= 0.0 && y > 0.0)
			ups++;
		last = y;
		lrg_sea_advance (sea, 0.2);
	}
	physics_check ("ocean", "Significant height of a sea grown by 10 m/s", "Pierson and Moskowitz 1964, 0.21 U2 / g", "m",
	               0.21 * 102.6 * 1.026 / G, 4.0 * sqrt (squares / n - sum * sum / n / n), 0.12);
	physics_check ("ocean", "Its peak", "0.877 g / U at 19.5 m", "s", TAU / (0.877 * G / 10.26), peak, 0.1);
	physics_check ("ocean", "From one rise through the mean to the next", "0.71 of the peak period", "s", 0.71 * peak, n * 0.2 / ups, 0.35);
}

static void
test_growing_sea (void)
{
	g_autoptr(LrgSea) sea = lrg_sea_new ();
	gfloat            hour;
	gfloat            settled;
	guint             i;

	/* 15 m/s off a coast 100 km away */
	lrg_sea_set_fetch (sea, 1e5f);
	lrg_sea_set_wind (sea, 15.0f, 0.0f);
	lrg_sea_settle (sea, -1.0f);
	physics_check ("ocean", "Peak period 100 km off a coast, 15 m/s", "JONSWAP 1973, U / (3.5 g) X^0.33", "s",
	               15.0 / G / 3.5 * pow (G * 1e5 / 225.0, 0.33), lrg_sea_get_peak_period (sea), 0.01);
	physics_check ("ocean", "Significant height there", "JONSWAP 1973, 0.0016 X^1/2 U2 / g", "m", 0.0016 * sqrt (G * 1e5 / 225.0) * 225.0 / G,
	               lrg_sea_get_significant_height (sea), 0.35);

	/* a sea that grows by the second is the sea that was given the hour */
	lrg_sea_settle (sea, 0.0f);
	g_assert_cmpfloat (lrg_sea_get_significant_height (sea), <, 0.2f);
	for (i = 0; i < 3600; i++)
		lrg_sea_advance (sea, 1.0);
	hour = lrg_sea_get_significant_height (sea);
	lrg_sea_settle (sea, 1.0f);
	settled = lrg_sea_get_significant_height (sea);
	g_test_message ("after an hour %.3f m, settled %.3f m", (gdouble) hour, (gdouble) settled);
	g_assert_cmpfloat_with_epsilon (hour, settled, 0.03f * settled);
	g_assert_cmpfloat (settled, >, 0.5f);

	/* and dies away without wind */
	lrg_sea_set_wind (sea, 0.0f, 0.0f);
	for (i = 0; i < 7200; i++)
		lrg_sea_advance (sea, 1.0);
	g_assert_cmpfloat (lrg_sea_get_significant_height (sea), <, 0.1f * settled);
}

static void
blow (LrgSea *sea,
      gfloat  wind,
      guint   seconds)
{
	const guint n = MIN (seconds * 10, 3000);
	guint       i;

	lrg_sea_set_wind (sea, wind, 0.0f);
	for (i = 0; i < n; i++)
		lrg_sea_advance (sea, (gdouble) seconds / n);
}

/* A sea takes hours to grow and to die, whatever the wind does for seconds. */
static void
test_gusts (void)
{
	g_autoptr(LrgSea) sea = lrg_sea_new ();
	const gfloat      full = 0.21f * 100.0f / 9.80665f;
	gfloat            before;
	gfloat            hour;

	lrg_sea_set_wind (sea, 10.0f, 0.0f);
	lrg_sea_settle (sea, -1.0f);
	before = lrg_sea_get_significant_height (sea);

	/* a lull of ten seconds is not felt by a sea that took a day */
	blow (sea, 4.0f, 10);
	blow (sea, 10.0f, 900);
	g_assert_cmpfloat_with_epsilon (lrg_sea_get_significant_height (sea), before, 0.07f * before);
	blow (sea, 0.0f, 10);
	blow (sea, 10.0f, 900);
	g_assert_cmpfloat_with_epsilon (lrg_sea_get_significant_height (sea), before, 0.10f * before);

	/* nor does a gust, nor half an hour of more wind, make it full at once: by the
	 * law of growth with time it has then a tenth more */
	lrg_sea_settle (sea, -1.0f);
	blow (sea, 15.0f, 1800);
	g_assert_cmpfloat (lrg_sea_get_significant_height (sea), >, 0.98f * before);
	g_assert_cmpfloat (lrg_sea_get_significant_height (sea), <, 0.75f * full * 2.25f);

	/* after a day of calm it begins anew, like one that never had any wind */
	blow (sea, 0.0f, 86400);
	g_assert_cmpfloat (lrg_sea_get_significant_height (sea), <, 0.01f);
	blow (sea, 10.0f, 3600);
	hour = lrg_sea_get_significant_height (sea);
	lrg_sea_settle (sea, 1.0f);
	g_assert_cmpfloat_with_epsilon (hour, lrg_sea_get_significant_height (sea), 0.05f * hour);
	g_assert_cmpfloat (hour, <, 0.3f * full);
}

static void
test_shallow_spectrum (void)
{
	g_autoptr(LrgSea) sea = lrg_sea_new ();
	gdouble           deep;

	lrg_sea_set_wind (sea, 12.0f, 0.0f);
	lrg_sea_settle (sea, -1.0f);
	deep = lrg_sea_get_spectrum_at (sea, 0.11);
	lrg_sea_set_spectrum (sea, LRG_SEA_SPECTRUM_TMA, 3.3f);
	lrg_sea_set_depth (sea, 5.0f);
	/* where kh is small it is half of (kh)^2 */
	{
		const gdouble k = lrg_sea_wave_number (TAU * 0.11, 5.0);
		const gdouble t = tanh (k * 5.0);

		physics_check ("ocean", "What 5 m of depth leave of a spectrum at 0.11 Hz", "Kitaigorodskii 1975", "",
		               t * t / (1.0 + 2.0 * k * 5.0 / sinh (2.0 * k * 5.0)), lrg_sea_get_spectrum_at (sea, 0.11) / deep, 0.005);
	}
	g_assert_cmpfloat_with_epsilon (lrg_sea_wave_number (1.0, 1e6), 1.0 / G, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_sea_wave_number (0.1, 1.0), 0.1 / sqrt (G), 1e-4);
}

/* A turn of the wind and a change of its strength make no jump. */
static void
test_smooth (void)
{
	g_autoptr(LrgSea) sea = lrg_sea_new ();
	gfloat            last;
	gfloat            most = 0.0f;
	guint             i;

	lrg_sea_set_wind (sea, 10.0f, 0.0f);
	lrg_sea_settle (sea, -1.0f);
	last = lrg_sea_get_height (sea, 5e5f, -3e5f);
	for (i = 0; i < 12000; i++)
	{
		const gfloat way = (gfloat) i / 3000.0f;
		gfloat       now;

		if (i % 60 == 0)
			lrg_sea_set_wind (sea, (10.0f + 5.0f * sinf (3.0f * way)) * cosf (way), 10.0f * sinf (way));
		lrg_sea_advance (sea, 1.0 / 60.0);
		now = lrg_sea_get_height (sea, 5e5f, -3e5f);
		most = MAX (most, fabsf (now - last));
		last = now;
	}
	g_test_message ("largest step %.4f m in a 60th", (gdouble) most);
	g_assert_cmpfloat (most, <, 0.08f);
}

static void
test_nonsense (void)
{
	const gfloat      bad[] = { 0.0f, -0.0f, 1e-30f, -1.0f, 1e30f, NAN, INFINITY, -INFINITY, G_MAXFLOAT };
	g_autoptr(LrgSea) sea = lrg_sea_new ();
	LrgSeaPoint       at;
	guint             i;
	guint             j;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		for (j = 0; j < G_N_ELEMENTS (bad); j++)
		{
			const gfloat p[3] = { bad[i], bad[j], bad[(i + j) % G_N_ELEMENTS (bad)] };
			gfloat       waves[10];
			guint        k;

			lrg_sea_set_wind (sea, bad[i], bad[j]);
			lrg_sea_set_fetch (sea, bad[j]);
			lrg_sea_set_depth (sea, bad[i]);
			lrg_sea_set_swell (sea, bad[i], bad[j], bad[j], bad[i]);
			lrg_sea_set_level (sea, isfinite (bad[i]) && fabsf (bad[i]) > 1e6f ? 0.0f : bad[i]);
			lrg_sea_set_growth (sea, bad[j]);
			lrg_sea_settle (sea, bad[i]);
			lrg_sea_advance (sea, bad[j]);
			lrg_sea_sample (sea, p, &at);
			for (k = 0; k < 3; k++)
				g_assert_true (isfinite (at.velocity[k]) && isfinite (at.acceleration[k]));
			g_assert_true (isfinite (at.surface) && isfinite (at.head) && isfinite (at.slope[0]) && isfinite (at.fold));
			for (k = 0; k < 10; k++)
				waves[k] = bad[(i + j + k) % G_N_ELEMENTS (bad)];
			lrg_sea_set_waves (sea, waves, 10);
			lrg_sea_sample (sea, p, &at);
			g_assert_true (isfinite (at.surface) && isfinite (at.velocity[0]));
		}
	}
	lrg_sea_set_waves (sea, NULL, 0);
	g_assert_cmpfloat (lrg_sea_get_significant_height (sea), ==, 0.0f);
	/* days of it */
	lrg_sea_set_depth (sea, 200.0f);
	lrg_sea_set_wind (sea, 8.0f, 2.0f);
	lrg_sea_set_growth (sea, 1.0f);
	lrg_sea_settle (sea, -1.0f);
	lrg_sea_advance (sea, 1e7);
	lrg_sea_advance (sea, 0.5);
	g_assert_true (isfinite (lrg_sea_get_height (sea, 1.0f, 1.0f)));
	g_assert_cmpfloat (lrg_sea_get_significant_height (sea), >, 0.5f);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ocean/sea/speed", test_speed);
	g_test_add_func ("/ocean/sea/decay", test_decay);
	g_test_add_func ("/ocean/sea/shape", test_shape);
	g_test_add_func ("/ocean/sea/drift", test_drift);
	g_test_add_func ("/ocean/sea/grown", test_grown_sea);
	g_test_add_func ("/ocean/sea/growing", test_growing_sea);
	g_test_add_func ("/ocean/sea/gusts", test_gusts);
	g_test_add_func ("/ocean/sea/shallow", test_shallow_spectrum);
	g_test_add_func ("/ocean/sea/smooth", test_smooth);
	g_test_add_func ("/ocean/sea/nonsense", test_nonsense);
	return g_test_run ();
}
