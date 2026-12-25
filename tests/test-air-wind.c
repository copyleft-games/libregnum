/* test-air-wind.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirWind: the speed-up over a hill, dead air behind a cube, a gap between
 * houses, the spectrum of gusts, and pressure on facades, against published
 * numbers.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

static guint
box (LrgAirGrid *grid,
     gfloat      x0,
     gfloat      y0,
     gfloat      z0,
     gfloat      x1,
     gfloat      y1,
     gfloat      z1)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       m[16];

	lrg_math3d_identity (m);
	m[12] = 0.5f * (x0 + x1);
	m[13] = 0.5f * (y0 + y1);
	m[14] = 0.5f * (z0 + z1);
	return lrg_air_grid_add_box (grid, half, m, 1);
}

static LrgAirSnapshot *
look (LrgAirGrid *grid)
{
	while (lrg_air_grid_update (grid))
		;
	return lrg_air_grid_ref_snapshot (grid);
}

static void
near (const gchar *what,
      gdouble      got,
      gdouble      want,
      gdouble      share)
{
	g_test_message ("%s: %.4g, expected %.4g (%+.1f %%)", what, got, want, 100.0 * (got / want - 1.0));
	g_assert_cmpfloat (fabs (got - want), <=, share * fabs (want));
}

/* Without a place: EN 1991-1-4, the logarithmic profile. */
static void
test_profile (void)
{
	g_autoptr(LrgAirWind) wind = lrg_air_wind_new ();
	const gfloat          low[3] = { 0.0f, 2.0f, 0.0f };
	const gfloat          high[3] = { 5.0f, 50.0f, -3.0f };
	gfloat                v[3];

	lrg_air_wind_sample (wind, low, v);
	g_assert_cmpfloat (v[0], ==, 0.0f);
	lrg_air_wind_set_velocity (wind, 0.0f, -10.0f);
	g_object_set (wind, "roughness", 0.05f, "turbulence", 0.0f, NULL);
	lrg_air_wind_sample (wind, low, v);
	physics_check ("wind", "Wind at 2 m, 10 m/s at 10 m", "EN 1991-1-4, log profile", "m/s",
	               10.0 * log (2.0 / 0.05) / log (10.0 / 0.05),
	               -v[2], 0.01 * fabs (10.0 * log (2.0 / 0.05) / log (10.0 / 0.05)));
	g_assert_cmpfloat (fabsf (v[0]), <, 1e-3f);
	lrg_air_wind_sample (wind, high, v);
	physics_check ("wind", "Wind at 50 m, 10 m/s at 10 m", "EN 1991-1-4, log profile", "m/s",
	               10.0 * log (50.0 / 0.05) / log (10.0 / 0.05),
	               -v[2], 0.01 * fabs (10.0 * log (50.0 / 0.05) / log (10.0 / 0.05)));
}

/* A round hill, 12 m high, 30 m from the top to where it is half as high.
 * Taylor and Lee 1984: near the ground the wind on the top is faster by
 * 1.6 h / L, and less so with the height: exp (-4 z / L). */
static void
test_hill (void)
{
	const gfloat              min[3] = { -96.0f, -4.0f, -96.0f };
	const gfloat              size[3] = { 192.0f, 64.0f, 192.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.5f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgAirWind)     wind = lrg_air_wind_new ();
	g_autoptr(GArray)         positions = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)         indices = g_array_new (FALSE, FALSE, sizeof (guint32));
	const gint                n = 64;
	gfloat                    v[3];
	gfloat                    before[3];
	gint                      x;
	gint                      z;
	guint                     i;

	/* a closed body under h / (1 + (r / L)^2)^1.5 ... of the bell kind */
	for (i = 0; i < 2; i++)
		for (z = 0; z <= n; z++)
			for (x = 0; x <= n; x++)
			{
				gfloat p[3] = { -100.0f + 200.0f * (gfloat) x / (gfloat) n, -10.0f, -100.0f + 200.0f * (gfloat) z / (gfloat) n };

				if (i == 0)
					p[1] = 12.0f / (1.0f + (p[0] * p[0] + p[2] * p[2]) / 900.0f);
				g_array_append_vals (positions, p, 3);
			}
	for (i = 0; i < 2; i++)
		for (z = 0; z < n; z++)
			for (x = 0; x < n; x++)
			{
				guint32 a = (guint32) (i * (guint) ((n + 1) * (n + 1)) + (guint) (z * (n + 1) + x));
				guint32 b = a + 1u;
				guint32 c = a + (guint32) n + 1u;
				guint32 up[6] = { a, c, b, b, c, c + 1u };
				guint32 down[6] = { a, b, c, b, c + 1u, c };

				g_array_append_vals (indices, i == 0 ? up : down, 6);
			}
	for (x = 0; x < n; x++)
	{
		const guint32 row = (guint32) n + 1u;
		const guint32 under = row * row;
		guint32       edge[4][2] = { { (guint32) x, (guint32) x + 1u },
			                         { row * (guint32) n + (guint32) x + 1u, row * (guint32) n + (guint32) x },
			                         { row * ((guint32) x + 1u), row * (guint32) x },
			                         { row * (guint32) x + (guint32) n, row * ((guint32) x + 1u) + (guint32) n } };

		for (i = 0; i < 4; i++)
		{
			guint32 t[6] = { edge[i][0], edge[i][1], under + edge[i][0], edge[i][1], under + edge[i][1], under + edge[i][0] };

			g_array_append_vals (indices, t, 6);
		}
	}
	lrg_air_grid_add_mesh (grid, (const gfloat *) (gpointer) positions->data, positions->len,
	                       (const guint32 *) (gpointer) indices->data, indices->len, NULL, 1, NULL);
	snap = look (grid);
	lrg_air_wind_set_velocity (wind, 10.0f, 0.0f);
	g_object_set (wind, "turbulence", 0.0f, NULL);
	lrg_air_wind_set_snapshot (wind, snap);
	lrg_air_wind_finish (wind);
	for (i = 0; i < 2; i++)
	{
		gfloat       up = i == 0 ? 4.0f : 15.0f;
		const gfloat top[3] = { 0.0f, 12.0f + up, 0.0f };
		gdouble      open = 10.0 * log ((up + 0.05) / 0.05) / log (10.05 / 0.05);
		/* right over it the wind is a third too slow; higher up it is right */
		gdouble      allowed = i == 0 ? 0.13 : 0.05;
		gdouble      more;

		lrg_air_wind_sample (wind, top, v);
		more = v[0] / open - 1.0;
		g_test_message ("%.0f m above the top: faster by %.3f, Taylor and Lee %.3f", (gdouble) up, more,
		                1.6 * 12.0 / 30.0 * exp (-4.0 * up / 30.0));
		physics_check ("wind", physics_words ("%.0f m over a hill of 12 m, faster by", (gdouble) up), "Taylor and Lee 1984", "", 1.6 * 12.0 / 30.0 * exp (-4.0 * up / 30.0),
		               more, allowed);
		g_assert_cmpfloat (more, >, 0.0);
	}
	{
		const gfloat foot[3] = { -40.0f, 12.0f / (1.0f + 1600.0f / 900.0f) + 4.0f, 0.0f };

		/* slower at the foot, and upwards on the slope */
		lrg_air_wind_sample (wind, foot, before);
		g_test_message ("on the slope: %.2f %.2f %.2f", (gdouble) before[0], (gdouble) before[1], (gdouble) before[2]);
		g_assert_cmpfloat (before[0], <, 9.0f);
		g_assert_cmpfloat (before[1], >, 0.5f);
	}
}

/* A cube of 8 m.  Behind it the air turns back; in wind tunnels it lies on the
 * ground again 1.4 to 1.6 sides behind (Castro and Robins 1977: 1.4 in thick
 * boundary layers; Martinuzzi and Tropea 1993: 1.6 in a channel). */
static gdouble
dead_air (gfloat          half_width,
          LrgAirWind    **out_wind)
{
	const gfloat              min[3] = { -32.0f, -4.0f, -40.0f };
	const gfloat              size[3] = { 96.0f, 32.0f, 80.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	LrgAirWind               *wind = lrg_air_wind_new ();
	gfloat                    v[3];
	gfloat                    far;
	gfloat                    end = 0.0f;
	gfloat                    p[3] = { 0.0f, 1.0f, 0.0f };
	gint64                    start;

	box (grid, -40.0f, -4.0f, -50.0f, 80.0f, 0.0f, 50.0f);
	box (grid, -8.0f, 0.0f, -half_width, 0.0f, 8.0f, half_width);
	snap = look (grid);
	lrg_air_wind_set_velocity (wind, 10.0f, 0.0f);
	g_object_set (wind, "turbulence", 0.0f, NULL);
	lrg_air_wind_set_snapshot (wind, snap);
	start = g_get_monotonic_time ();
	lrg_air_wind_finish (wind);
	g_test_message ("place and flow: %.0f ms", (gdouble) (g_get_monotonic_time () - start) / 1000.0);
	for (far = 1.0f; far < 48.0f; far += 0.5f)
	{
		p[0] = far;
		lrg_air_wind_sample (wind, p, v);
		if (v[0] < 0.0f)
			end = far;
	}
	*out_wind = wind;
	return end / 8.0;
}

static void
test_cube (void)
{
	g_autoptr(LrgAirWind) wind = NULL;
	gfloat                v[3];
	gfloat                p[3] = { 40.0f, 1.0f, 0.0f };

	/* a house three times as wide: Fackrell 1984, 1.8 W / (1 + 0.24 W / H) =
	 * 3.14 heights */
	physics_check ("wind", "Dead air behind a house three times as wide", "Fackrell 1984", "heights",
	               3.14,
	               dead_air (12.0f, &wind), 0.2 * fabs (3.14));
	g_clear_object (&wind);
	physics_check ("wind", "Dead air behind a cube", "Castro and Robins 1977; Martinuzzi and Tropea 1993", "heights",
	               1.5,
	               dead_air (4.0f, &wind), 0.15 * fabs (1.5));
	lrg_air_wind_sample (wind, p, v);
	g_test_message ("5 sides behind: %.1f m/s at 1 m", (gdouble) v[0]);
	g_assert_cmpfloat (v[0], >, 3.0f);
	/* faster beside and above */
	p[0] = -4.0f;
	p[1] = 11.0f;
	lrg_air_wind_sample (wind, p, v);
	g_assert_cmpfloat (v[0], >, 10.0f);
	p[1] = 2.0f;
	p[2] = 7.0f;
	lrg_air_wind_sample (wind, p, v);
	g_test_message ("beside it: %.1f %.1f %.1f m/s", (gdouble) v[0], (gdouble) v[1], (gdouble) v[2]);
	g_assert_cmpfloat (v[0], >, 7.1f);
	/* in the wall there is none */
	p[2] = 0.0f;
	lrg_air_wind_sample (wind, p, v);
	g_assert_cmpfloat (fabsf (v[0]), <, 0.01f);
}

/* What goes in goes out: the flow over a place with two long houses and a gap
 * of 4 m, and the wind in the gap. */
static void
test_gap (void)
{
	const gfloat              min[3] = { -32.0f, -4.0f, -48.0f };
	const gfloat              size[3] = { 64.0f, 32.0f, 96.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgAirWind)     wind = lrg_air_wind_new ();
	const gfloat              gap[3] = { 0.0f, 3.0f, 0.0f };
	const gfloat              wall[3] = { 3.99f, 3.0f, 12.0f };
	const gfloat              behind[3] = { 9.0f, 3.0f, 14.0f };
	const gfloat              west[3] = { -1.0f, 0.0f, 0.0f };
	const gfloat              east[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat              front[3] = { -4.0f, 3.0f, 12.0f };
	const gfloat              third[3] = { 15.0f, 2.0f, 14.0f };
	gfloat                    v[3];
	gdouble                   free_push;

	box (grid, -40.0f, -4.0f, -60.0f, 40.0f, 0.0f, 60.0f);
	box (grid, -4.0f, 0.0f, 2.0f, 4.0f, 8.0f, 26.0f);
	box (grid, -4.0f, 0.0f, -26.0f, 4.0f, 8.0f, -2.0f);
	box (grid, 15.0f, 0.0f, 11.0f, 21.0f, 4.0f, 17.0f);     /* in the lee */
	snap = look (grid);
	lrg_air_wind_set_velocity (wind, 10.0f, 0.0f);
	g_object_set (wind, "turbulence", 0.0f, NULL);
	lrg_air_wind_set_snapshot (wind, snap);
	lrg_air_wind_finish (wind);
	lrg_air_wind_sample (wind, gap, v);
	g_test_message ("gap: %.1f m/s, over open land %.1f", (gdouble) v[0], 10.0 * log (3.05 / 0.05) / log (10.05 / 0.05));
	g_assert_cmpfloat (v[0], >, 1.15f * 10.0f * logf (3.05f / 0.05f) / logf (10.05f / 0.05f));
	lrg_air_wind_sample (wind, behind, v);
	g_test_message ("in the lee: %.1f m/s", (gdouble) v[0]);
	g_assert_cmpfloat (v[0], <, 2.0f);

	/* the walls */
	free_push = 0.5 * 1.2 * pow (10.0 * log (8.05 / 0.05) / log (10.05 / 0.05), 2.0);
	physics_check ("wind", "Push on the front of a house", "Swami and Chandra 1988", "Pa",
	               0.603 * free_push,
	               lrg_air_wind_get_pressure (wind, front, west), 0.02 * fabs (0.603 * free_push));
	g_assert_cmpfloat (lrg_air_wind_get_pressure (wind, wall, east), <, -0.2 * free_push);
	g_test_message ("on a house in the lee: %.1f Pa", lrg_air_wind_get_pressure (wind, third, west));
	g_assert_cmpfloat (lrg_air_wind_get_pressure (wind, third, west), <, 0.15 * free_push);

	/* a wind that turns finds its own flow */
	lrg_air_wind_set_velocity (wind, 0.0f, 10.0f);
	lrg_air_wind_finish (wind);
	lrg_air_wind_sample (wind, gap, v);
	g_test_message ("wind along the houses, in the gap: %.1f %.1f", (gdouble) v[0], (gdouble) v[2]);
	g_assert_cmpfloat (fabsf (v[2]), <, 5.0f);
}

/* Swami and Chandra 1988, worked out by hand: 0.6 ln (2.734), 0.6 ln (0.4785)
 * and 0.6 ln (0.545) for a square house. */
static void
test_coefficients (void)
{
	near ("front", lrg_air_wind_get_pressure_coefficient (0.0, 1.0), 0.6035, 0.002);
	near ("side", lrg_air_wind_get_pressure_coefficient (90.0, 1.0), -0.4423, 0.005);
	near ("back", lrg_air_wind_get_pressure_coefficient (180.0, 1.0), -0.3642, 0.005);
}

/* 40 minutes of gusts at a point.  The strength: sigma = 2.5 u* with u* from
 * the profile (EN 1991-1-4).  The spectrum: von Karman's,
 * n S / sigma^2 = 4 f / (1 + 70.8 f^2)^(5/6), f = n L / U. */
static void
test_gusts (void)
{
	g_autoptr(LrgAirWind) wind = lrg_air_wind_new ();
	const gfloat          p[3] = { 3.0f, 10.0f, 7.0f };
	const guint           n = 48000;
	const gdouble         dt = 0.05;
	const gdouble         speed = 12.0;
	const gdouble         length = 300.0 * pow (0.05, 0.67 + 0.05 * log (0.05));
	const gdouble         sigma = speed / log (10.05 / 0.05);
	g_autofree gdouble   *u = g_new (gdouble, n);
	gdouble               mean[3] = { 0.0, 0.0, 0.0 };
	gdouble               square[3] = { 0.0, 0.0, 0.0 };
	const gdouble         bands[5][2] = { { 0.06, 0.12 }, { 0.12, 0.3 }, { 0.3, 0.7 }, { 0.8, 1.6 }, { 1.6, 2.6 } };
	guint                 i;
	guint                 k;
	guint                 b;

	lrg_air_wind_set_velocity (wind, (gfloat) speed, 0.0f);
	for (i = 0; i < n; i++)
	{
		gfloat v[3];

		lrg_air_wind_step (wind, dt);
		lrg_air_wind_sample (wind, p, v);
		u[i] = v[0];
		for (k = 0; k < 3; k++)
		{
			mean[k] += v[k] / n;
			square[k] += (gdouble) v[k] * v[k] / n;
		}
	}
	near ("mean", mean[0], speed, 0.03);
	{
		gfloat calm[2][3];

		/* without gusts: the same at any time */
		lrg_air_wind_sample_mean (wind, p, calm[0]);
		lrg_air_wind_step (wind, 7.0);
		lrg_air_wind_sample_mean (wind, p, calm[1]);
		near ("mean without gusts", calm[0][0], speed, 0.01);
		for (k = 0; k < 3; k++)
			g_assert_cmpfloat (calm[0][k], ==, calm[1][k]);
	}
	/* waves of more than 256 m are not in it */
	g_test_message ("sigma %.2f %.2f %.2f m/s; whole spectrum %.2f %.2f %.2f", sqrt (square[0] - mean[0] * mean[0]),
	                sqrt (square[1] - mean[1] * mean[1]), sqrt (square[2] - mean[2] * mean[2]), sigma, 0.55 * sigma, 0.78 * sigma);
	g_assert_cmpfloat (sqrt (square[0] - mean[0] * mean[0]), >, 0.75 * sigma);
	g_assert_cmpfloat (sqrt (square[0] - mean[0] * mean[0]), <, 1.1 * sigma);
	for (b = 0; b < 5; b++)
	{
		const guint piece = 2000;          /* 100 s, Hann's window */
		gdouble     got = 0.0;
		gdouble     want = 0.0;
		guint       first = (guint) ceil (bands[b][0] * piece * dt);
		guint       last = (guint) floor (bands[b][1] * piece * dt);
		guint       f;

		for (f = first; f <= last; f++)
		{
			gdouble hz = f / (piece * dt);
			gdouble x = hz * length / speed;
			guint   at;

			want += 4.0 * length / speed * sigma * sigma / pow (1.0 + 70.8 * x * x, 5.0 / 6.0) / (last - first + 1u);
			for (at = 0; at + piece <= n; at += piece)
			{
				gdouble re = 0.0;
				gdouble im = 0.0;
				gdouble c = cos (2.0 * G_PI * f / piece);
				gdouble s = sin (2.0 * G_PI * f / piece);
				gdouble cr = 1.0;
				gdouble ci = 0.0;

				for (i = 0; i < piece; i++)
				{
					gdouble w = 0.5 - 0.5 * cos (2.0 * G_PI * i / piece);
					gdouble next = cr * c - ci * s;

					re += w * (u[at + i] - mean[0]) * cr;
					im += w * (u[at + i] - mean[0]) * ci;
					ci = cr * s + ci * c;
					cr = next;
				}
				got += 2.0 * dt / (0.375 * piece) * (re * re + im * im) / ((last - first + 1u) * (n / piece));
			}
		}
		g_test_message ("%.2f to %.2f Hz: %.4f m2/s, von Karman %.4f", bands[b][0], bands[b][1], got, want);
		physics_check ("wind", physics_words ("Gusts of %.2g to %.2g Hz, against the spectrum", bands[b][0], bands[b][1]), "von Karman", "x", 1.0,
		               got / want, got > want ? 0.5 : 0.35);
		g_assert_cmpfloat (got / want, >, 0.65);
		g_assert_cmpfloat (got / want, <, 1.5);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air-wind/profile", test_profile);
	g_test_add_func ("/air-wind/hill", test_hill);
	g_test_add_func ("/air-wind/cube", test_cube);
	g_test_add_func ("/air-wind/gap", test_gap);
	g_test_add_func ("/air-wind/coefficients", test_coefficients);
	g_test_add_func ("/air-wind/gusts", test_gusts);
	return g_test_run ();
}
