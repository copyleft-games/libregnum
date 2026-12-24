/* test-air-wave.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirWave against known results: the modes of a closed box, the speed of
 * a front, 1 / r, a wall of known absorption, Sabine and Eyring, an aperture
 * in a wall, reciprocity, energy, what the open sides send back, and the
 * graphics card against the processor.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

#define C 343.2

static LrgAirSnapshot *
empty_place (gfloat         x,
             gfloat         y,
             gfloat         z,
             gfloat         cell,
             LrgAirSides    sides)
{
	const gfloat          min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat          size[3] = { x, y, z };
	g_autoptr(LrgAirGrid) grid = lrg_air_grid_new (min, size, cell);

	lrg_air_grid_set_open_sides (grid, sides);
	lrg_air_grid_update (grid);
	return lrg_air_grid_ref_snapshot (grid);
}

static guint
box (LrgAirGrid *grid,
     gfloat      x0,
     gfloat      y0,
     gfloat      z0,
     gfloat      x1,
     gfloat      y1,
     gfloat      z1,
     guint       material)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       m[16];

	lrg_math3d_identity (m);
	m[12] = 0.5f * (x0 + x1);
	m[13] = 0.5f * (y0 + y1);
	m[14] = 0.5f * (z0 + z1);
	return lrg_air_grid_add_box (grid, half, m, material);
}

static LrgAirWave *
wave_on (LrgAirSnapshot *snap,
         guint           level)
{
	return lrg_air_wave_new (snap, level, NULL, NULL, (gfloat) C, LRG_AIR_BACKEND_CPU, NULL, NULL);
}

/* The size of the spectrum of @x at @f. */
static gdouble
tone (const gfloat *x,
      guint         n,
      gdouble       f,
      gdouble       rate,
      gdouble      *out_phase)
{
	gdouble re = 0.0;
	gdouble im = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		re += x[i] * cos (2.0 * G_PI * f * i / rate);
		im -= x[i] * sin (2.0 * G_PI * f * i / rate);
	}
	if (out_phase != NULL)
		*out_phase = atan2 (im, re);
	return sqrt (re * re + im * im);
}

/* The same under a window, for a peak that is not smeared by the ends. */
static gdouble
windowed_tone (const gfloat *x,
               guint         n,
               gdouble       f,
               gdouble       rate)
{
	gdouble re = 0.0;
	gdouble im = 0.0;
	guint   i;

	for (i = 0; i < n; i++)
	{
		gdouble w = 0.5 - 0.5 * cos (2.0 * G_PI * i / n);

		re += w * x[i] * cos (2.0 * G_PI * f * i / rate);
		im -= w * x[i] * sin (2.0 * G_PI * f * i / rate);
	}
	return sqrt (re * re + im * im);
}

/* ==========================================================================
 * The numbers
 * ========================================================================== */

static void
test_admittance (void)
{
	guint i;

	g_assert_cmpfloat_with_epsilon (lrg_air_speed_of_sound (293.15f), 343.2f, 0.05f);
	/* hard walls: alpha = 8 y */
	g_assert_cmpfloat_with_epsilon (lrg_air_wall_admittance (0.001f), 0.001f / 8.0f, 2e-6f);
	/* the largest absorption of a real admittance is 0.951, at impedance 1.567
	 * (Kuttruff, Room Acoustics, 2.42) */
	g_assert_cmpfloat_with_epsilon (1.0f / lrg_air_wall_admittance (1.0f), 1.567f, 0.002f);
	/* numbers of the integral of (1 - |R|^2) sin 2a over all directions */
	for (i = 1; i < 19; i++)
	{
		gdouble want = 0.05 * i;
		gdouble y = lrg_air_wall_admittance ((gfloat) want);
		gdouble sum = 0.0;
		guint   k;

		for (k = 0; k < 2000; k++)
		{
			gdouble a = (k + 0.5) / 2000.0 * G_PI / 2.0;
			gdouble r = (cos (a) - y) / (cos (a) + y);

			sum += (1.0 - r * r) * sin (2.0 * a) * G_PI / 4000.0;
		}
		g_assert_cmpfloat_with_epsilon (sum, want, 1e-3);
	}
}

/* Closed box 8 x 4 x 6 m, cells of 0.25 m: f = c / 2 sqrt (sum (n / L)^2). */
static void
test_box_modes (void)
{
	static const gint         modes[][3] = { { 1, 0, 0 }, { 0, 0, 1 }, { 0, 1, 0 }, { 1, 0, 1 }, { 1, 1, 0 }, { 2, 0, 0 }, { 1, 1, 1 } };
	const gdouble             size[3] = { 8.0, 4.0, 6.0 };
	g_autoptr(LrgAirSnapshot) snap = empty_place (8.0f, 4.0f, 6.0f, 0.125f, LRG_AIR_SIDE_NONE);
	g_autoptr(LrgAirWave)     wave = wave_on (snap, 1);
	g_autofree gfloat        *click = NULL;
	const gfloat              from[3] = { 0.3f, 0.3f, 0.3f };
	const gfloat              to[3] = { 7.7f, 3.7f, 5.7f };
	const gfloat             *heard;
	const gdouble             rate = lrg_air_wave_get_rate (wave);
	guint                     n = 0;
	guint                     delay = 0;
	guint                     i;

	click = lrg_air_wave_make_impulse (wave, 150.0f, &n, &delay);
	g_assert_true (lrg_air_wave_play (wave, from, click, n));
	g_assert_cmpint (lrg_air_wave_add_listener (wave, to), ==, 0);
	lrg_air_wave_run (wave, (guint) (rate * 8.0));
	heard = lrg_air_wave_get_recording (wave, 0, TRUE, &n);
	for (i = 0; i < G_N_ELEMENTS (modes); i++)
	{
		gdouble f0 = 0.0;
		gdouble f;
		gdouble best = 0.0;
		gdouble at = 0.0;
		guint   k;

		for (k = 0; k < 3; k++)
			f0 += (modes[i][k] / size[k]) * (modes[i][k] / size[k]);
		f0 = 0.5 * C * sqrt (f0);
		for (f = f0 - 0.6; f <= f0 + 0.6; f += 0.02)
		{
			gdouble a = windowed_tone (heard, n, f, rate);

			if (a > best)
			{
				best = a;
				at = f;
			}
		}
		g_test_message ("mode %d %d %d: %.2f Hz, theory %.2f Hz, %+.2f %%", modes[i][0], modes[i][1], modes[i][2], at, f0,
		                100.0 * (at / f0 - 1.0));
		/* the scheme's own error at 6 cells a wave is 3 %, far less here */
		g_assert_cmpfloat (fabs (at / f0 - 1.0), <, 0.008);
	}
}

/* Walls that do not lie on the lattice: the volumes make up for it. */
static void
test_modes_off_lattice (void)
{
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { 8.0f, 4.0f, 6.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirMaterial) hard = lrg_air_material_new ("hard");
	const gfloat              none[LRG_AIR_N_BANDS] = { 0.0f, };
	g_autoptr(LrgAirSnapshot) snap = NULL;
	const gdouble             length = 5.27;
	const gfloat              a = 1.07f;
	const gfloat              b = a + 5.27f;
	const gfloat              from[3] = { a + 0.3f, 2.0f, 3.0f };
	const gfloat              to[3] = { b - 0.3f, 2.0f, 3.0f };
	guint                     level;
	guint                     material;

	lrg_air_material_set_absorption (hard, none);
	material = lrg_air_grid_add_material (grid, hard);
	box (grid, -1.0f, -1.0f, -1.0f, a, 5.0f, 7.0f, material);
	box (grid, b, -1.0f, -1.0f, 9.0f, 5.0f, 7.0f, material);
	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
	lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	for (level = 1; level <= 2; level++)
	{
		g_autoptr(LrgAirWave) wave = wave_on (snap, level);
		const gdouble         rate = lrg_air_wave_get_rate (wave);
		g_autofree gfloat    *click = NULL;
		const gfloat         *heard;
		const gdouble         f0 = 0.5 * C / length;
		gdouble               best = 0.0;
		gdouble               at = 0.0;
		gdouble               f;
		guint                 n;
		guint                 delay;

		click = lrg_air_wave_make_impulse (wave, 60.0f, &n, &delay);
		g_assert_true (lrg_air_wave_play (wave, from, click, n));
		lrg_air_wave_add_listener (wave, to);
		lrg_air_wave_run (wave, (guint) (rate * 6.0));
		heard = lrg_air_wave_get_recording (wave, 0, TRUE, &n);
		for (f = f0 - 2.0; f <= f0 + 2.0; f += 0.02)
		{
			gdouble s = windowed_tone (heard, n, f, rate);

			if (s > best)
			{
				best = s;
				at = f;
			}
		}
		g_test_message ("level %u: %.2f Hz between walls %.2f m apart, theory %.2f Hz, %+.2f %%", level, at, length, f0,
		                100.0 * (at / f0 - 1.0));
		g_assert_cmpfloat (fabs (at / f0 - 1.0), <, level == 1 ? 0.01 : 0.02);
	}
}

/* Open space: p = p(1 m) / r, r / c later. */
static void
test_open_space (void)
{
	g_autoptr(LrgAirSnapshot) snap = empty_place (24.0f, 12.0f, 12.0f, 0.125f, LRG_AIR_SIDE_ALL);
	g_autoptr(LrgAirWave)     wave = wave_on (snap, 1);
	const gdouble             rate = lrg_air_wave_get_rate (wave);
	const gfloat              from[3] = { 4.0f, 6.0f, 6.0f };
	static const gfloat       far[] = { 2.0f, 4.0f, 8.0f, 16.0f };
	g_autofree gfloat        *click = NULL;
	guint                     n = 0;
	guint                     delay = 0;
	guint                     i;
	guint                     k;

	click = lrg_air_wave_make_impulse (wave, 120.0f, &n, &delay);
	g_assert_true (lrg_air_wave_play (wave, from, click, n));
	for (i = 0; i < G_N_ELEMENTS (far); i++)
	{
		const gfloat to[3] = { 4.0f + far[i], 6.0f, 6.0f };

		g_assert_cmpint (lrg_air_wave_add_listener (wave, to), ==, (gint) i);
	}
	lrg_air_wave_run (wave, (guint) (rate * 0.25));
	for (i = 0; i < G_N_ELEMENTS (far); i++)
	{
		static const gdouble tones[] = { 20.0, 40.0, 63.0, 100.0 };
		guint                count = 0;
		const gfloat        *heard = lrg_air_wave_get_recording (wave, i, TRUE, &count);

		for (k = 0; k < G_N_ELEMENTS (tones); k++)
		{
			gdouble sent_phase;
			gdouble phase;
			gdouble sent = tone (click, n, tones[k], rate, &sent_phase);
			gdouble got = tone (heard, count, tones[k], rate, &phase);
			gdouble db = 20.0 * log10 (got / sent * far[i]);
			gdouble turn = 2.0 * G_PI * tones[k] * far[i] / C;
			gdouble late = remainder (sent_phase - phase - turn, 2.0 * G_PI);
			gdouble speed = turn / (turn + late) * C;

			g_test_message ("%4.0f m, %3.0f Hz: %+.2f dB of 1 / r, %.1f m/s", (gdouble) far[i], tones[k], db, speed);
			g_assert_cmpfloat (fabs (db), <, 0.5);
			/* the phase of a wave along an axis: 3 % late at six cells, here at
			 * least 13.7 */
			if (turn > 1.0)
				g_assert_cmpfloat_with_epsilon (speed, C, 0.015 * C);
		}
	}
}

/* What open sides send back, against a place so large that nothing returns in
 * time. */
static void
test_open_sides (void)
{
	g_autoptr(LrgAirSnapshot) small = empty_place (8.0f, 8.0f, 8.0f, 0.25f, LRG_AIR_SIDE_ALL);
	g_autoptr(LrgAirSnapshot) large = empty_place (64.0f, 64.0f, 64.0f, 0.25f, LRG_AIR_SIDE_ALL);
	g_autoptr(LrgAirWave)     a = wave_on (small, 1);
	g_autoptr(LrgAirWave)     b = wave_on (large, 1);
	const gfloat              from[3] = { 4.0f, 4.0f, 4.0f };
	const gfloat              to[3] = { 7.25f, 6.75f, 4.25f };
	const gfloat              from_b[3] = { 32.0f, 32.0f, 32.0f };
	const gfloat              to_b[3] = { 35.25f, 34.75f, 32.25f };
	g_autofree gfloat        *click = NULL;
	const gfloat             *x;
	const gfloat             *y;
	static const gdouble      tones[] = { 15.0, 31.5, 63.0, 100.0 };
	guint                     n = 0;
	guint                     delay = 0;
	guint                     steps = (guint) (lrg_air_wave_get_rate (a) * 0.16);
	g_autofree gfloat        *diff = g_new (gfloat, steps);
	guint                     i;

	click = lrg_air_wave_make_impulse (a, 0.0f, &n, &delay);
	g_assert_true (lrg_air_wave_play (a, from, click, n));
	g_assert_true (lrg_air_wave_play (b, from_b, click, n));
	lrg_air_wave_add_listener (a, to);
	lrg_air_wave_add_listener (b, to_b);
	lrg_air_wave_run (a, steps);
	lrg_air_wave_run (b, steps);
	x = lrg_air_wave_get_recording (a, 0, TRUE, &n);
	y = lrg_air_wave_get_recording (b, 0, TRUE, &n);
	for (i = 0; i < steps; i++)
		diff[i] = x[i] - y[i];
	for (i = 0; i < G_N_ELEMENTS (tones); i++)
	{
		gdouble db = 20.0 * log10 (tone (diff, steps, tones[i], lrg_air_wave_get_rate (a), NULL)
		                           / tone (y, steps, tones[i], lrg_air_wave_get_rate (a), NULL));

		g_test_message ("%.1f Hz: open sides send back %.1f dB of the direct sound", tones[i], db);
		g_assert_cmpfloat (db, <, -30.0);
	}
}

/* A long duct ending in a wall: R = (1 - y) / (1 + y) at right angles. */
static void
test_wall (void)
{
	static const gchar *const names[] = { "tile", "wood", "carpet", "mineral-wool" };
	guint                     m;

	for (m = 0; m < G_N_ELEMENTS (names); m++)
	{
		const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat              size[3] = { 64.0f, 2.0f, 2.0f };
		static const gdouble      tones[] = { 63.0, 125.0 };
		LrgAirMaterial           *kinds[2];
		const gfloat              rigid[LRG_AIR_N_BANDS] = { 0.0f, };
		gfloat                   *heard[2];
		guint                     n = 0;
		guint                     delay;
		guint                     k;
		gdouble                   rate = 0.0;
		guint                     steps = 0;

		kinds[0] = lrg_air_material_new ("rigid");
		lrg_air_material_set_absorption (kinds[0], rigid);
		kinds[1] = lrg_air_material_new_preset (names[m]);
		for (k = 0; k < 2; k++)
		{
			g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
			g_autoptr(LrgAirSnapshot) snap = NULL;
			g_autoptr(LrgAirWave)     wave = NULL;
			g_autofree gfloat        *click = NULL;
			const gfloat              from[3] = { 38.0f, 1.0f, 1.0f };
			const gfloat              to[3] = { 48.0f, 1.0f, 1.0f };
			const gfloat             *record;

			lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
			box (grid, 60.0f, -1.0f, -1.0f, 66.0f, 3.0f, 3.0f, lrg_air_grid_add_material (grid, kinds[k]));
			lrg_air_grid_update (grid);
			snap = lrg_air_grid_ref_snapshot (grid);
			wave = wave_on (snap, 1);
			rate = lrg_air_wave_get_rate (wave);
			/* below the first cross mode of the duct at 86 Hz there are plane
			 * waves only; above it 125 Hz has some of others, the same in both */
			click = lrg_air_wave_make_impulse (wave, 200.0f, &n, &delay);
			lrg_air_wave_play (wave, from, click, n);
			lrg_air_wave_add_listener (wave, to);
			/* until the other end answers: 38 + 48 m */
			steps = (guint) (rate * 0.24);
			lrg_air_wave_run (wave, steps);
			record = lrg_air_wave_get_recording (wave, 0, TRUE, &n);
			heard[k] = g_memdup2 (record, steps * sizeof (gfloat));
		}
		for (k = 0; k < G_N_ELEMENTS (tones); k++)
		{
			/* the direct wave ends 10 m, the reflected one begins 34 m after */
			guint   cut = (guint) (rate * (22.0 / C + 0.02));
			gdouble r = tone (heard[1] + cut, steps - cut, tones[k], rate, NULL)
			            / tone (heard[0] + cut, steps - cut, tones[k], rate, NULL);
			gdouble y = lrg_air_wall_admittance (lrg_air_material_get_absorption (kinds[1], k));
			gdouble want = (1.0 - y) / (1.0 + y);

			g_test_message ("%s, %.0f Hz: reflects %.3f, from its absorption %.3f", names[m], tones[k], r, want);
			g_assert_cmpfloat_with_epsilon (r, want, 0.05);
		}
		for (k = 0; k < 2; k++)
		{
			g_free (heard[k]);
			g_object_unref (kinds[k]);
		}
	}
}

/* The decay of a room with even walls against Sabine and Eyring: T60 in the
 * band around 80 Hz from Schroeder's backward integral. */
static void
test_reverberation (void)
{
	static const gdouble absorption[] = { 0.05, 0.1, 0.2 };
	guint                a;

	for (a = 0; a < G_N_ELEMENTS (absorption); a++)
	{
		const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat              size[3] = { 14.0f, 10.0f, 12.0f };
		const gdouble             volume = 12.1 * 7.3 * 9.7;
		const gdouble             surface = 2.0 * (12.1 * 7.3 + 12.1 * 9.7 + 7.3 * 9.7);
		g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
		g_autoptr(LrgAirMaterial) material = lrg_air_material_new ("even");
		g_autoptr(LrgAirSnapshot) snap = NULL;
		g_autoptr(LrgAirWave)     wave = NULL;
		gfloat                    bands[LRG_AIR_N_BANDS];
		g_autofree gfloat        *click = NULL;
		static const gfloat       from[3] = { 2.3f, 1.9f, 2.1f };
		static const gfloat       points[4][3] = { { 11.0f, 6.9f, 9.3f }, { 9.4f, 3.1f, 4.2f }, { 4.1f, 6.2f, 8.8f }, { 7.0f, 2.4f, 9.9f } };
		gdouble                   rate;
		gdouble                   sabine;
		gdouble                   eyring;
		gdouble                   sum = 0.0;
		guint                     number;
		guint                     n;
		guint                     delay;
		guint                     i;
		guint                     steps;

		for (i = 0; i < LRG_AIR_N_BANDS; i++)
			bands[i] = (gfloat) absorption[a];
		lrg_air_material_set_absorption (material, bands);
		number = lrg_air_grid_add_material (grid, material);
		box (grid, -1.0f, -1.0f, -1.0f, 15.0f, 1.0f, 13.0f, number);
		box (grid, -1.0f, 8.3f, -1.0f, 15.0f, 11.0f, 13.0f, number);
		box (grid, -1.0f, -1.0f, -1.0f, 1.0f, 11.0f, 13.0f, number);
		box (grid, 13.1f, -1.0f, -1.0f, 15.0f, 11.0f, 13.0f, number);
		box (grid, -1.0f, -1.0f, -1.0f, 15.0f, 11.0f, 1.0f, number);
		box (grid, -1.0f, -1.0f, 10.7f, 15.0f, 11.0f, 13.0f, number);
		/* things in it mix the directions, as the formulas ask for */
		box (grid, 5.0f, 1.0f, 3.0f, 6.2f, 5.2f, 4.7f, number);
		box (grid, 9.0f, 5.2f, 6.4f, 11.1f, 8.3f, 7.7f, number);
		box (grid, 2.5f, 1.0f, 7.0f, 3.9f, 3.6f, 10.0f, number);
		lrg_air_grid_update (grid);
		snap = lrg_air_grid_ref_snapshot (grid);
		wave = wave_on (snap, 1);
		rate = lrg_air_wave_get_rate (wave);
		{
			const LrgAirRoom *room = lrg_air_snapshot_find_room (snap, lrg_air_snapshot_get_room_at (snap, from));

			g_assert_nonnull (room);
			/* with what stands in it */
			sabine = 24.0 * log (10.0) / C * room->volume / (room->surface * absorption[a]);
			eyring = 24.0 * log (10.0) / C * room->volume / (-room->surface * log (1.0 - absorption[a]));
			g_test_message ("%.0f m3 (box %.0f), %.0f m2 (box %.0f)", room->volume, volume, room->surface, surface);
		}
		click = lrg_air_wave_make_impulse (wave, 180.0f, &n, &delay);
		g_assert_true (lrg_air_wave_play (wave, from, click, n));
		for (i = 0; i < 4; i++)
			g_assert_cmpint (lrg_air_wave_add_listener (wave, points[i]), ==, (gint) i);
		steps = (guint) (rate * MIN (eyring * 0.8, 3.0));
		lrg_air_wave_run (wave, steps);
		for (i = 0; i < 4; i++)
		{
			const gfloat      *heard = lrg_air_wave_get_recording (wave, i, TRUE, &n);
			g_autofree gdouble *left = g_new (gdouble, n + 1u);
			gdouble            sx = 0.0;
			gdouble            sy = 0.0;
			gdouble            sxx = 0.0;
			gdouble            sxy = 0.0;
			guint              count = 0;
			guint              s;

			left[n] = 0.0;
			for (s = n; s > 0; s--)
				left[s - 1u] = left[s] + (gdouble) heard[s - 1u] * heard[s - 1u];
			/* from -5 to -25 dB (T20, ISO 3382) */
			for (s = 0; s < n; s++)
			{
				gdouble db = 10.0 * log10 (left[s] / left[0]);

				if (db > -5.0 || db < -25.0)
					continue;
				sx += s / rate;
				sy += db;
				sxx += s / rate * s / rate;
				sxy += s / rate * db;
				count++;
			}
			sum += -60.0 / ((count * sxy - sx * sy) / (count * sxx - sx * sx));
		}
		sum /= 4.0;
		g_test_message ("absorption %.2f: T60 %.2f s; Sabine %.2f s, Eyring %.2f s (%+.0f %%)", absorption[a], sum, sabine, eyring,
		                100.0 * (sum / eyring - 1.0));
		g_assert_cmpfloat (fabs (sum / eyring - 1.0), <, 0.25);
	}
}

static void
fill_flat (LrgAirGrid   *grid,
           gboolean      furnished)
{
	g_autoptr(LrgAirMaterial) wood = lrg_air_material_new_preset ("wood");
	g_autoptr(LrgAirMaterial) board = lrg_air_material_new_preset ("gypsum-board");
	guint                     a = lrg_air_grid_add_material (grid, wood);
	guint                     b = lrg_air_grid_add_material (grid, board);

	box (grid, -1.0f, -1.0f, -1.0f, 13.0f, 0.4f, 9.0f, a);
	box (grid, 1.9f, 0.4f, 1.3f, 10.1f, 3.1f, 1.43f, b);
	box (grid, 1.9f, 0.4f, 6.0f, 10.1f, 3.1f, 6.1f, b);
	box (grid, 1.9f, 0.4f, 1.3f, 2.0f, 3.1f, 6.1f, b);
	box (grid, 1.9f, 3.0f, 1.3f, 10.1f, 3.1f, 6.1f, b);
	box (grid, 5.95f, 0.4f, 1.3f, 6.05f, 3.1f, 3.2f, b);
	box (grid, 5.95f, 0.4f, 4.1f, 6.05f, 3.1f, 6.1f, b);
	if (furnished)
		box (grid, 7.0f, 0.4f, 4.9f, 8.1f, 1.7f, 6.0f, a);
}

/* A place with a doorway, an open end, wood and board. */
static LrgAirSnapshot *
make_flat (gboolean furnished)
{
	const gfloat          min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat          size[3] = { 12.0f, 4.0f, 8.0f };
	g_autoptr(LrgAirGrid) grid = lrg_air_grid_new (min, size, 0.125f);

	fill_flat (grid, furnished);
	lrg_air_grid_update (grid);
	return lrg_air_grid_ref_snapshot (grid);
}

/* What A hears of B is what B hears of A. */
static void
test_reciprocity (void)
{
	g_autoptr(LrgAirSnapshot) snap = make_flat (TRUE);
	const gfloat              a[3] = { 3.1f, 1.7f, 2.6f };
	const gfloat              b[3] = { 11.2f, 2.3f, 7.1f };
	gfloat                   *heard[2];
	guint                     n = 0;
	guint                     delay;
	guint                     i;
	gdouble                   peak = 0.0;
	gdouble                   worst = 0.0;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgAirWave) wave = wave_on (snap, 1);
		g_autofree gfloat    *click = lrg_air_wave_make_impulse (wave, 0.0f, &n, &delay);

		g_assert_true (lrg_air_wave_play (wave, i == 0 ? a : b, click, n));
		lrg_air_wave_add_listener (wave, i == 0 ? b : a);
		lrg_air_wave_run (wave, 1200);
		heard[i] = g_memdup2 (lrg_air_wave_get_recording (wave, 0, TRUE, &n), 1200 * sizeof (gfloat));
	}
	for (i = 0; i < 1200; i++)
	{
		peak = MAX (peak, fabs (heard[0][i]));
		worst = MAX (worst, fabs ((gdouble) heard[0][i] - heard[1][i]));
	}
	g_test_message ("reciprocity: worst difference %.2e of the peak", worst / peak);
	g_assert_cmpfloat (peak, >, 1e-3);
	g_assert_cmpfloat (worst, <, 1e-3 * peak);
	g_free (heard[0]);
	g_free (heard[1]);
}

/* Without losses the energy stays, with walls it only falls. */
static void
test_energy (void)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 12.0f, 4.0f, 8.0f };
	guint        lossy;

	for (lossy = 0; lossy < 2; lossy++)
	{
		g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
		g_autoptr(LrgAirSnapshot) snap = NULL;
		g_autoptr(LrgAirWave)     wave = NULL;
		g_autofree gfloat        *click = NULL;
		const gfloat              from[3] = { 3.1f, 1.7f, 2.6f };
		gdouble                   first;
		gdouble                   last;
		guint                     n;
		guint                     delay;
		guint                     i;

		lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
		if (lossy)
			fill_flat (grid, TRUE);
		else
		{
			g_autoptr(LrgAirMaterial) hard = lrg_air_material_new ("hard");
			const gfloat              none[LRG_AIR_N_BANDS] = { 0.0f, };
			gfloat                    m[16];
			gfloat                    q[4];
			const gfloat              euler[3] = { 0.3f, 0.7f, 0.2f };
			const gfloat              at[3] = { 7.0f, 2.0f, 4.0f };
			const gfloat              one[3] = { 1.0f, 1.0f, 1.0f };
			const gfloat              half[3] = { 1.4f, 0.9f, 0.05f };

			/* a slanted plate cuts cells into slivers */
			lrg_air_material_set_absorption (hard, none);
			lrg_math3d_euler_to_quat (euler, q);
			lrg_math3d_compose_quat (at, q, one, m);
			lrg_air_grid_add_box (grid, half, m, lrg_air_grid_add_material (grid, hard));
		}
		lrg_air_grid_update (grid);
		snap = lrg_air_grid_ref_snapshot (grid);
		wave = wave_on (snap, 1);
		click = lrg_air_wave_make_impulse (wave, 0.0f, &n, &delay);
		g_assert_true (lrg_air_wave_play (wave, from, click, n));
		lrg_air_wave_run (wave, n);
		first = last = lrg_air_wave_get_energy (wave);
		g_assert_cmpfloat (first, >, 0.0);
		for (i = 0; i < 60; i++)
		{
			gdouble now;

			lrg_air_wave_run (wave, 100);
			now = lrg_air_wave_get_energy (wave);
			/* the rounding of 32-bit numbers */
			g_assert_cmpfloat (now, <, last * (1.0 + 2e-4));
			last = now;
		}
		g_test_message ("%s: %.5f of the energy is left after %.1f s", lossy ? "wood and board" : "hard walls", last / first,
		                6000.0 / lrg_air_wave_get_rate (wave));
		if (lossy)
			g_assert_cmpfloat (last, <, 0.01 * first);
		else
			g_assert_cmpfloat_with_epsilon (last / first, 1.0, 5e-3);
	}
}

/* Low notes through a hole much smaller than the wave: a hole of area S in a
 * thin wall passes as much as a tube of conductivity 2 sqrt (S / pi) (Rayleigh);
 * with a source and a mirror behind it on one side the pressure on the other
 * is p = P K / (2 pi r), P the pressure at the closed wall. */
static void
test_aperture (void)
{
	static const gfloat wide[] = { 0.5f, 1.0f, 1.5f };
	guint               w;

	for (w = 0; w < G_N_ELEMENTS (wide); w++)
	{
		const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat              size[3] = { 20.0f, 16.0f, 16.0f };
		g_autoptr(LrgAirMaterial) hard = lrg_air_material_new ("hard");
		const gfloat              none[LRG_AIR_N_BANDS] = { 0.0f, };
		const gfloat              s = 0.5f * wide[w];
		const gfloat              from[3] = { 6.0f, 8.0f, 8.0f };
		const gfloat              at_wall[3] = { 9.9f, 8.0f, 8.0f };
		const gfloat              behind[3] = { 13.0f, 8.0f, 8.0f };
		const gdouble             k = 2.0 * sqrt (wide[w] * wide[w] / G_PI);
		gfloat                   *heard[2] = { NULL, NULL };
		gdouble                   rate = 0.0;
		gdouble                   passed;
		gdouble                   want;
		guint                     i;
		guint                     n;

		lrg_air_material_set_absorption (hard, none);
		for (i = 0; i < 2; i++)
		{
			g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
			g_autoptr(LrgAirSnapshot) snap = NULL;
			g_autoptr(LrgAirWave)     wave = NULL;
			g_autofree gfloat        *click = NULL;
			guint                     m = lrg_air_grid_add_material (grid, hard);
			guint                     delay;

			lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_ALL);
			if (i == 0)
				box (grid, 9.98f, -9.0f, -9.0f, 10.0f, 30.0f, 30.0f, m);
			else
			{
				box (grid, 9.98f, -9.0f, -9.0f, 10.0f, 30.0f, 8.0f - s, m);
				box (grid, 9.98f, -9.0f, 8.0f + s, 10.0f, 30.0f, 30.0f, m);
				box (grid, 9.98f, -9.0f, 8.0f - s, 10.0f, 8.0f - s, 8.0f + s, m);
				box (grid, 9.98f, 8.0f + s, 8.0f - s, 10.0f, 30.0f, 8.0f + s, m);
			}
			lrg_air_grid_update (grid);
			snap = lrg_air_grid_ref_snapshot (grid);
			wave = wave_on (snap, 1);
			rate = lrg_air_wave_get_rate (wave);
			click = lrg_air_wave_make_impulse (wave, 100.0f, &n, &delay);
			lrg_air_wave_play (wave, from, click, n);
			lrg_air_wave_add_listener (wave, i == 0 ? at_wall : behind);
			lrg_air_wave_run (wave, 1000);
			heard[i] = g_memdup2 (lrg_air_wave_get_recording (wave, 0, TRUE, &n), 1000 * sizeof (gfloat));
		}
		passed = tone (heard[1], 1000, 20.0, rate, NULL);
		want = tone (heard[0], 1000, 20.0, rate, NULL) * k / (2.0 * G_PI * 3.0);
		g_test_message ("hole %.1f m wide at 20 Hz: %+.1f dB of Rayleigh's conductivity", wide[w], 20.0 * log10 (passed / want));
		g_assert_cmpfloat (fabs (20.0 * log10 (passed / want)), <, 3.0);
		g_free (heard[0]);
		g_free (heard[1]);
	}
}

/* ==========================================================================
 * Changes, and where it runs
 * ========================================================================== */

/* A door that shuts while the sound is on its way; the same steps as in a
 * field made with it shut stay the same afterwards in kind: finite, falling. */
static void
test_change (void)
{
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { 12.0f, 4.0f, 8.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirSnapshot) open = NULL;
	g_autoptr(LrgAirSnapshot) shut = NULL;
	g_autoptr(LrgAirWave)     moved = NULL;
	g_autoptr(LrgAirWave)     from_start = NULL;
	g_autofree gfloat        *click = NULL;
	const gfloat              from[3] = { 3.1f, 1.7f, 2.6f };
	const gfloat              to[3] = { 8.0f, 2.3f, 2.6f };
	const gfloat             *x;
	const gfloat             *y;
	guint                     door;
	guint                     n;
	guint                     delay;
	guint                     i;
	gdouble                   before = 0.0;
	gdouble                   after = 0.0;

	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
	fill_flat (grid, FALSE);
	box (grid, 9.9f, 0.0f, 0.0f, 12.0f, 4.0f, 8.0f, 1);
	door = box (grid, 5.98f, 0.4f, 3.2f, 6.02f, 3.0f, 4.1f, 1);
	lrg_air_grid_set_shape_enabled (grid, door, FALSE);
	lrg_air_grid_update (grid);
	open = lrg_air_grid_ref_snapshot (grid);
	lrg_air_grid_set_shape_enabled (grid, door, TRUE);
	lrg_air_grid_update (grid);
	shut = lrg_air_grid_ref_snapshot (grid);
	/* a field that is told of the change before it starts is the one made with
	 * it */
	moved = wave_on (open, 1);
	from_start = wave_on (shut, 1);
	lrg_air_wave_set_snapshot (moved, shut);
	click = lrg_air_wave_make_impulse (moved, 0.0f, &n, &delay);
	lrg_air_wave_play (moved, from, click, n);
	lrg_air_wave_play (from_start, from, click, n);
	lrg_air_wave_add_listener (moved, from);
	lrg_air_wave_add_listener (moved, to);
	lrg_air_wave_add_listener (from_start, from);
	lrg_air_wave_run (moved, 400);
	lrg_air_wave_run (from_start, 400);
	x = lrg_air_wave_get_recording (moved, 0, TRUE, &n);
	y = lrg_air_wave_get_recording (from_start, 0, TRUE, &n);
	g_assert_cmpmem (x, 400 * sizeof (gfloat), y, 400 * sizeof (gfloat));
	{
		gfloat corner[3];

		g_assert_cmpuint (lrg_air_wave_get_step (moved), ==, 400);
		g_assert_cmpfloat_with_epsilon (lrg_air_wave_get_max_frequency (moved), C / 1.5, 0.1);
		/* one closed cell around a place with closed sides */
		g_assert_cmpfloat (lrg_air_wave_get_origin (moved, corner), ==, 0.25f);
		g_assert_cmpfloat (corner[0], ==, -0.25f);
	}
	/* nothing passes the shut door, much does once it opens */
	x = lrg_air_wave_get_recording (moved, 1, TRUE, &n);
	for (i = 0; i < n; i++)
		before = MAX (before, fabs (x[i]));
	g_assert_cmpfloat (before, ==, 0.0);
	{
		g_autoptr(LrgAirSnapshot) again = NULL;

		lrg_air_grid_set_shape_enabled (grid, door, FALSE);
		lrg_air_grid_update (grid);
		again = lrg_air_grid_ref_snapshot (grid);
		lrg_air_wave_set_snapshot (moved, again);
	}
	lrg_air_wave_run (moved, 400);
	x = lrg_air_wave_get_recording (moved, 1, TRUE, &n);
	for (i = 400; i < n; i++)
		after = MAX (after, fabs (x[i]));
	g_assert_cmpfloat (after, >, 1e-3);
	g_assert_cmpfloat (after, <, 10.0);
}

static void
compare_backends (LrgGpuCompute *compute)
{
	g_autoptr(LrgAirSnapshot) snap = make_flat (TRUE);
	g_autoptr(LrgAirWave)     cpu = wave_on (snap, 1);
	g_autoptr(LrgAirWave)     gpu = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gfloat        *click = NULL;
	g_autofree gfloat        *p = NULL;
	g_autofree gfloat        *q = NULL;
	const gfloat              from[3] = { 3.1f, 1.7f, 2.6f };
	static const gfloat       points[3][3] = { { 4.9f, 1.2f, 5.0f }, { 8.8f, 1.7f, 2.2f }, { 11.4f, 3.5f, 7.6f } };
	guint                     total;
	guint                     n;
	guint                     delay;
	guint                     i;
	guint                     s;
	gdouble                   peak = 0.0;
	gdouble                   worst = 0.0;

	gpu = lrg_air_wave_new (snap, 1, NULL, NULL, (gfloat) C, LRG_AIR_BACKEND_GPU, compute, &error);
	g_assert_no_error (error);
	g_assert_cmpint (lrg_air_wave_get_backend (gpu), ==, LRG_AIR_BACKEND_GPU);
	g_assert_cmpint (lrg_air_wave_get_backend (cpu), ==, LRG_AIR_BACKEND_CPU);
	click = lrg_air_wave_make_impulse (cpu, 0.0f, &n, &delay);
	g_assert_true (lrg_air_wave_play (cpu, from, click, n));
	g_assert_true (lrg_air_wave_play (gpu, from, click, n));
	for (i = 0; i < 3; i++)
	{
		g_assert_cmpint (lrg_air_wave_add_listener (cpu, points[i]), ==, (gint) i);
		g_assert_cmpint (lrg_air_wave_add_listener (gpu, points[i]), ==, (gint) i);
	}
	/* in unequal pieces: what is recorded does not depend on them */
	lrg_air_wave_run (cpu, 1300);
	lrg_air_wave_run (gpu, 17);
	lrg_air_wave_run (gpu, 1283);
	for (i = 0; i < 3; i++)
	{
		guint         m;
		const gfloat *x = lrg_air_wave_get_recording (cpu, i, TRUE, &n);
		const gfloat *y = lrg_air_wave_get_recording (gpu, i, TRUE, &m);

		g_assert_cmpuint (n, ==, 1300);
		g_assert_cmpuint (m, ==, 1300);
		peak = worst = 0.0;
		for (s = 0; s < n; s++)
		{
			peak = MAX (peak, fabs (x[s]));
			worst = MAX (worst, fabs ((gdouble) x[s] - y[s]));
		}
		g_test_message ("listener %u: the backends differ by %.1e of the peak", i, worst / peak);
		g_assert_cmpfloat (peak, >, 0.0);
		g_assert_cmpfloat (worst, <, 1e-4 * peak);
	}
	total = lrg_air_wave_get_n_cells (cpu, NULL);
	p = g_new (gfloat, total);
	q = g_new (gfloat, total);
	lrg_air_wave_read_pressure (cpu, p);
	lrg_air_wave_read_pressure (gpu, q);
	for (i = 0, worst = 0.0; i < total; i++)
		worst = MAX (worst, fabs ((gdouble) p[i] - q[i]));
	g_assert_cmpfloat (worst, <, 1e-4);
	g_assert_cmpfloat_with_epsilon (lrg_air_wave_get_energy (gpu) / lrg_air_wave_get_energy (cpu), 1.0, 1e-3);
	lrg_air_wave_reset (gpu);
	g_assert_cmpfloat (lrg_air_wave_get_energy (gpu), ==, 0.0);
}

static void
test_backends (void)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgGpuCompute) compute = lrg_gpu_compute_new_windowless (&error);

	if (compute == NULL)
	{
		g_test_skip (error->message);
		return;
	}
	g_test_message ("%s", lrg_gpu_compute_get_renderer (compute));
	compare_backends (compute);
}

int
main (int   argc,
      char *argv[])
{
	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", TRUE);
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air-wave/admittance", test_admittance);
	g_test_add_func ("/air-wave/box-modes", test_box_modes);
	g_test_add_func ("/air-wave/modes-off-lattice", test_modes_off_lattice);
	g_test_add_func ("/air-wave/open-space", test_open_space);
	g_test_add_func ("/air-wave/open-sides", test_open_sides);
	g_test_add_func ("/air-wave/wall", test_wall);
	g_test_add_func ("/air-wave/reverberation", test_reverberation);
	g_test_add_func ("/air-wave/reciprocity", test_reciprocity);
	g_test_add_func ("/air-wave/energy", test_energy);
	g_test_add_func ("/air-wave/aperture", test_aperture);
	g_test_add_func ("/air-wave/change", test_change);
	g_test_add_func ("/air-wave/backends", test_backends);
	return g_test_run ();
}
