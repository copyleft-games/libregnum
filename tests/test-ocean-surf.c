/* test-ocean-surf.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSurf: dams, bores and run-up against their formulas.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G   9.80665
#define TAU (2.0 * G_PI)

static gfloat
flat_ground (gfloat   x,
             gfloat   z,
             gpointer data)
{
	return -*(const gfloat *) data;
}

/* A bowl with an island and a wall. */
static gfloat
rough_ground (gfloat   x,
              gfloat   z,
              gpointer data)
{
	const gfloat r = hypotf (x - 3.0f, z + 2.0f);

	return -2.0f + 3.2f * expf (-r * r / 8.0f) + 0.3f * sinf (x) * cosf (0.7f * z) + (z > 9.0f ? 4.0f : 0.0f);
}

/* 5 m deep to x = 0, then up 1 in 19.85. */
static gfloat
beach (gfloat   x,
       gfloat   z,
       gpointer data)
{
	return -5.0f + MAX (x, 0.0f) / 19.85f;
}

static gdouble
cell_at (guint  i,
         guint  n,
         gfloat cell)
{
	return ((gdouble) i - (gdouble) (n / 2)) * cell;
}

/* Still water stays still, over any ground. */
static void
test_rest (void)
{
	g_autoptr(LrgSurf) surf = lrg_surf_new (64, 0.5f);
	gdouble            before;
	gdouble            most = 0.0;
	guint              i, j;

	lrg_surf_set_ground (surf, rough_ground, NULL, NULL);
	g_assert_true (lrg_surf_is_near (surf));
	before = lrg_surf_get_volume (surf);
	for (i = 0; i < 600; i++)
		lrg_surf_advance (surf, 1.0 / 60.0);
	for (j = 4; j < 60; j++)
		for (i = 4; i < 60; i++)
		{
			gfloat v[2], depth, y;

			lrg_surf_sample (surf, cell_at (i, 64, 0.5f), cell_at (j, 64, 0.5f), &y, &depth, v);
			if (depth > 0.01f)
				most = MAX (most, hypot (v[0], v[1]));
		}
	physics_check ("ocean", "Still water round an island after 10 s", "stays still", "mm/s", 0.0, 1e3 * most, 1.0);
	g_assert_cmpfloat_with_epsilon (lrg_surf_get_volume (surf), before, 1e-3 * before);
}

/* A dam breaks: into nothing (Ritter 1892) and into shallow water (Stoker 1957). */
static void
test_dam (void)
{
	gfloat             ground = 10.0f;     /* below the level: water is put in by hand */
	const guint        n = 128;
	const gfloat       cell = 0.25f;
	const gdouble      h0 = 2.0;
	g_autoptr(LrgSurf) surf = lrg_surf_new (n, cell);
	guint              i, j;
	gfloat             depth, v[2];

	lrg_surf_set_level (surf, -10.0f);
	lrg_surf_set_ground (surf, flat_ground, &ground, NULL);
	lrg_surf_set_roughness (surf, 0.0f);
	for (j = 0; j < n; j++)
		for (i = 0; i < n; i++)
			lrg_surf_set_depth (surf, cell_at (i, n, cell), cell_at (j, n, cell), i < n / 2 ? (gfloat) h0 : 0.0f, 0.0f, 0.0f);
	for (i = 0; i < 60; i++)
		lrg_surf_advance (surf, 1.0 / 60.0);
	lrg_surf_sample (surf, -0.125, 0.0, NULL, &depth, v);
	physics_check ("ocean", "Depth where a dam of 2 m stood", "Ritter 1892, 4/9", "m", 4.0 / 9.0 * h0, depth, 0.04);
	physics_check ("ocean", "Speed there", "Ritter 1892, 2/3 (g h)^1/2", "m/s", 2.0 / 3.0 * sqrt (G * h0), v[0], 0.1);

	/* into water of 0.4 m a bore runs: its height and speed from both sides */
	{
		const gdouble h1 = 0.4;
		gdouble       lo = h1, hi = h0;
		gdouble       middle, speed, at = 0.0;
		gdouble       x;

		for (i = 0; i < 60; i++)
		{
			const gdouble h = 0.5 * (lo + hi);
			const gdouble left = 2.0 * (sqrt (G * h0) - sqrt (G * h));
			const gdouble right = (h - h1) * sqrt (0.5 * G * (h + h1) / (h * h1));

			if (left > right)
				lo = h;
			else
				hi = h;
		}
		middle = 0.5 * (lo + hi);
		speed = sqrt (0.5 * G * middle * (middle + h1) / h1);
		for (j = 0; j < n; j++)
			for (i = 0; i < n; i++)
				lrg_surf_set_depth (surf, cell_at (i, n, cell), cell_at (j, n, cell), i < n / 2 ? (gfloat) h0 : (gfloat) h1, 0.0f, 0.0f);
		for (i = 0; i < 120; i++)
			lrg_surf_advance (surf, 1.0 / 60.0);
		lrg_surf_sample (surf, 4.0, 0.0, NULL, &depth, NULL);
		physics_check ("ocean", "Height behind the bore of a dam", "Stoker 1957", "m", middle, depth, 0.02);
		for (x = 0.0; x < 15.0; x += 0.05)
		{
			lrg_surf_sample (surf, x, 0.0, NULL, &depth, NULL);
			if (depth > 0.5 * (middle + h1))
				at = x;
		}
		physics_check ("ocean", "Speed of the bore", "Rankine-Hugoniot", "m/s", speed, (at + 0.125) / 2.0, 0.1);
	}
}

/* A solitary wave runs up a beach (Synolakis 1987), five times as large as in
 * his tank. */
static void
test_run_up (void)
{
	const guint        n = 256;
	const gfloat       cell = 1.25f;
	const gdouble      d = 5.0;
	const gdouble      h = 0.0185 * d;
	const gdouble      k = sqrt (0.75 * h / d) / d;
	const gdouble      at = -60.0;
	g_autoptr(LrgSurf) surf = lrg_surf_new (n, cell);
	gdouble            top = -1.0;
	guint              i, j;

	lrg_surf_set_ground (surf, beach, NULL, NULL);
	lrg_surf_set_roughness (surf, 0.0f);
	/* from 140 m before to 180 m behind the foot of the beach */
	lrg_surf_move_to (surf, 20.0, 0.0);
	for (j = 0; j < n; j++)
		for (i = 0; i < n; i++)
		{
			const gdouble x = 20.0 + cell_at (i, n, cell);
			const gdouble ground = beach ((gfloat) x, 0.0f, NULL);
			const gdouble y = h / pow (cosh (k * (x - at)), 2.0);

			if (x < 20.0)
				lrg_surf_set_depth (surf, x, cell_at (j, n, cell), (gfloat) (y - ground), (gfloat) (y * sqrt (G * d) / (d + y)), 0.0f);
		}
	for (i = 0; i < 300; i++)
	{
		gdouble x;

		lrg_surf_advance (surf, 0.2);
		for (x = 95.0; x < 125.0; x += 0.1)
		{
			gfloat depth;

			lrg_surf_sample (surf, x, 0.0, NULL, &depth, NULL);
			if (depth > 0.004f)
				top = MAX (top, (gdouble) beach ((gfloat) x, 0.0f, NULL));
		}
	}
	physics_check ("ocean", "Run-up of a wave of 9 cm over 5 m on a beach of 1 in 20", "Synolakis 1987, 2.831 (cot b)^1/2 (H/d)^5/4 d", "cm",
	               100.0 * d * 2.831 * sqrt (19.85) * pow (h / d, 1.25), 100.0 * top, 5.0);
}

static void
test_volume (void)
{
	g_autoptr(LrgSurf) surf = lrg_surf_new (64, 0.5f);
	gdouble            before;
	guint              i, j;

	lrg_surf_set_ground (surf, rough_ground, NULL, NULL);
	for (j = 20; j < 30; j++)
		for (i = 20; i < 30; i++)
			lrg_surf_set_depth (surf, cell_at (i, 64, 0.5f), cell_at (j, 64, 0.5f), 3.0f, 1.0f, -2.0f);
	before = lrg_surf_get_volume (surf);
	for (i = 0; i < 60 * 30; i++)
		lrg_surf_advance (surf, 1.0 / 60.0);
	physics_check ("ocean", "Water in a basin with walls after 30 s of waves", "the same", "%", 100.0, 100.0 * lrg_surf_get_volume (surf) / before, 0.1);
}

/* Waves of the sea come in at one side and go out at the other: no higher, no
 * lower, and none runs back. */
static void
test_edge (void)
{
	static gfloat      depth = 3.0f;
	g_autoptr(LrgSea)  sea = lrg_sea_new ();
	g_autoptr(LrgSurf) surf = lrg_surf_new (128, 0.75f);
	const gfloat       wave[5] = { 1.0f, 0.0f, 0.1f, 45.0f, 0.0f };
	gdouble            most = 0.0, least = 1e9, mean = 0.0;
	gdouble            top[81], low[81];
	guint              i, k;

	lrg_sea_set_depth (sea, depth);
	lrg_sea_set_waves (sea, wave, 5);
	lrg_surf_set_ground (surf, flat_ground, &depth, NULL);
	lrg_surf_set_sea (surf, sea);
	for (k = 0; k < 81; k++)
	{
		top[k] = -1e9;
		low[k] = 1e9;
	}
	for (i = 0; i < 60 * 60; i++)
	{
		lrg_sea_advance (sea, 1.0 / 60.0);
		lrg_surf_advance (surf, 1.0 / 60.0);
		if (i < 40 * 60)
			continue;
		for (k = 0; k < 81; k++)
		{
			gfloat y;

			g_assert_cmpfloat (lrg_surf_sample (surf, -30.0 + 0.75 * k, 0.0, &y, NULL, NULL), >, 0.99f);
			top[k] = MAX (top[k], y);
			low[k] = MIN (low[k], y);
		}
	}
	for (k = 0; k < 81; k++)
	{
		const gdouble a = 0.5 * (top[k] - low[k]);

		mean += a / 81.0;
		most = MAX (most, a);
		least = MIN (least, a);
	}
	physics_check ("ocean", "Waves of 45 m from the sea in the water of a beach, 0.1 m high", "as high as outside", "m", 0.1, mean, 0.008);
	/* a wave that runs back makes it higher here and lower there */
	physics_check ("ocean", "What runs back from the far side", "nothing", "% of the height", 0.0, 100.0 * (most - least) / (most + least), 4.0);
}

static gfloat
slope_ground (gfloat   x,
              gfloat   z,
              gpointer data)
{
	return CLAMP (0.05f * x + 0.2f * sinf (0.1f * z), -12.0f, 5.0f);
}

/* Surf at a beach that somebody walks along, for a long time. */
static void
test_beach (void)
{
	g_autoptr(LrgSea)  sea = lrg_sea_new ();
	g_autoptr(LrgSurf) surf = lrg_surf_new (128, 0.75f);
	gdouble            broke = 0.0;
	gint64             start;
	guint              i;

	lrg_sea_set_depth (sea, 12.0f);
	lrg_sea_set_wind (sea, 9.0f, 1.0f);
	lrg_sea_set_swell (sea, 0.8f, 9.0f, 1.0f, 0.1f);
	lrg_sea_settle (sea, -1.0f);
	lrg_surf_set_ground (surf, slope_ground, NULL, NULL);
	lrg_surf_set_sea (surf, sea);
	lrg_surf_move_to (surf, -20.0, 0.0);
	start = g_get_monotonic_time ();
	for (i = 0; i < 60 * 20; i++)
	{
		lrg_sea_advance (sea, 1.0 / 60.0);
		lrg_surf_move_to (surf, -20.0 + 10.0 * sin (i * 0.002), i * 0.05);
		lrg_surf_advance (surf, 1.0 / 60.0);
		broke += lrg_surf_get_breaking (surf) / 1200.0;
	}
	g_test_message ("%.2f ms a frame, %.1f kW break over 96 m", (gdouble) (g_get_monotonic_time () - start) / 1.2e6, broke / 1e3);
	/* the power that comes in, 1/8 rho g H2 c_g a metre of beach, about 2 kW/m here */
	g_assert_cmpfloat (broke, >, 1e4);
	g_assert_cmpfloat (broke, <, 1e6);
}

/* Moved by nearly all of it, any way, it knows the same ground as one that was
 * there from the start.  (Memory checks see what is written beside it.) */
static void
test_moves (void)
{
	const gdouble cell = 0.75;
	gint          by, way, x, z;

	for (by = 30; by <= 33; by++)
		for (way = 0; way < 4; way++)
		{
			g_autoptr(LrgSurf) moved = lrg_surf_new (32, (gfloat) cell);
			g_autoptr(LrgSurf) there = lrg_surf_new (32, (gfloat) cell);
			const gdouble      to[2] = { way == 0 ? by * cell : way == 1 ? -by * cell : 0.0, way == 2 ? by * cell : way == 3 ? -by * cell : 0.0 };

			lrg_surf_set_ground (moved, rough_ground, NULL, NULL);
			lrg_surf_set_ground (there, rough_ground, NULL, NULL);
			lrg_surf_move_to (moved, 0.0, 0.0);
			lrg_surf_move_to (moved, to[0], to[1]);
			lrg_surf_move_to (there, to[0], to[1]);
			for (z = -14; z <= 14; z++)
				for (x = -14; x <= 14; x++)
				{
					gfloat y, h[2];

					(void) lrg_surf_sample (moved, to[0] + x * cell, to[1] + z * cell, &y, &h[0], NULL);
					(void) lrg_surf_sample (there, to[0] + x * cell, to[1] + z * cell, &y, &h[1], NULL);
					g_assert_cmpfloat_with_epsilon (h[0], h[1], 1e-3f);
				}
		}
}

static void
test_nonsense (void)
{
	const gdouble      bad[] = { 0.0, -1.0, 1e-30, 1e30, NAN, INFINITY, -INFINITY, 1e300, 3.0 };
	g_autoptr(LrgSea)  sea = lrg_sea_new ();
	g_autoptr(LrgSurf) surf = lrg_surf_new (0, INFINITY);
	guint              i, j;

	lrg_surf_advance (surf, 1.0);
	lrg_surf_set_ground (surf, rough_ground, NULL, NULL);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (j = 0; j < G_N_ELEMENTS (bad); j++)
		{
			gfloat v[2], y, h;

			lrg_surf_set_level (surf, (gfloat) bad[i]);
			lrg_surf_set_roughness (surf, (gfloat) bad[j]);
			lrg_surf_set_depth (surf, bad[i], 0.0, (gfloat) bad[j], (gfloat) bad[i], (gfloat) bad[j]);
			lrg_surf_set_depth (surf, 0.0, 0.0, (gfloat) bad[j], (gfloat) bad[i], (gfloat) bad[j]);
			lrg_surf_advance (surf, bad[i]);
			lrg_surf_move_to (surf, bad[i], bad[j]);
			lrg_surf_sample (surf, bad[j], bad[i], &y, &h, v);
			g_assert_true (isfinite (y) && isfinite (h) && isfinite (v[0]) && isfinite (v[1]));
			if (i == 4)
				lrg_surf_set_sea (surf, j % 2 ? sea : NULL);
		}
	g_assert_true (isfinite (lrg_surf_get_volume (surf)) && isfinite (lrg_surf_get_breaking (surf)));
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ocean/surf/rest", test_rest);
	g_test_add_func ("/ocean/surf/dam", test_dam);
	g_test_add_func ("/ocean/surf/run-up", test_run_up);
	g_test_add_func ("/ocean/surf/volume", test_volume);
	g_test_add_func ("/ocean/surf/edge", test_edge);
	g_test_add_func ("/ocean/surf/beach", test_beach);
	g_test_add_func ("/ocean/surf/moves", test_moves);
	g_test_add_func ("/ocean/surf/nonsense", test_nonsense);
	return g_test_run ();
}
