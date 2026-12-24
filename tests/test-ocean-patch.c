/* test-ocean-patch.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSeaPatch: wakes against Kelvin, and edges that let waves out.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G   9.80665
#define TAU (2.0 * G_PI)

/* Something that bobs sends out rings of one length; a square of 32 m against
 * one of 128 m, whose edges they have hardly reached. */
static void
test_edges (void)
{
	const struct
	{
		gdouble length;
		gdouble allowed;
	} rings[] = { { 2.0, 1.5 }, { 4.0, 1.5 }, { 8.0, 6.0 } };
	guint r;

	for (r = 0; r < G_N_ELEMENTS (rings); r++)
	{
		g_autoptr(LrgSeaPatch) small = lrg_sea_patch_new (64, 0.5f);
		g_autoptr(LrgSeaPatch) large = lrg_sea_patch_new (256, 0.5f);
		const gdouble          length = rings[r].length;
		const gdouble          w = sqrt (G * TAU / length);
		gdouble                off = 0.0;
		gdouble                all = 0.0;
		guint                  i;

		for (i = 0; i < 18 * 60; i++)
		{
			const gfloat volume = (gfloat) (0.1 + 0.05 * MIN (i / 240.0, 1.0) * sin (w * i / 60.0));
			gdouble      x, z;

			lrg_sea_patch_hold (small, 1, 0.0, 0.0, (gfloat) length / 8.0f, (gfloat) length / 8.0f, 0.0f, volume);
			lrg_sea_patch_hold (large, 1, 0.0, 0.0, (gfloat) length / 8.0f, (gfloat) length / 8.0f, 0.0f, volume);
			lrg_sea_patch_advance (small, 1.0 / 60.0);
			lrg_sea_patch_advance (large, 1.0 / 60.0);
			if (i < 14 * 60 || i % 30 != 0)
				continue;
			for (z = -9.0; z <= 9.0; z += 0.5)
				for (x = -9.0; x <= 9.0; x += 0.5)
				{
					gfloat a, b;

					if (hypot (x, z) > 9.0 || hypot (x, z) < 0.5 * length + 1.0)
						continue;
					lrg_sea_patch_sample (small, x, z, 0.0f, &a, NULL, NULL);
					lrg_sea_patch_sample (large, x, z, 0.0f, &b, NULL, NULL);
					off += (a - b) * (a - b);
					all += b * b;
				}
		}
		physics_check ("ocean", physics_words ("Of rings of %g m, what the edge of 32 m of near water sends back", length), "nothing", "% of the height",
		               0.0, 100.0 * sqrt (off / all), rings[r].allowed);
	}
}

/* Nothing is lost inside: a step is exact for every length of wave. */
static void
test_energy (void)
{
	g_autoptr(LrgSeaPatch) patch = lrg_sea_patch_new (256, 0.5f);
	gdouble                first;
	gdouble                sum = 0.0;
	const gfloat          *h;
	gsize                  n;
	gsize                  i;

	lrg_sea_patch_push (patch, 0.0, 0.0, 3.0f, 0.0f, 1.0f);
	lrg_sea_patch_advance (patch, 0.02);
	h = lrg_sea_patch_get_heights (patch, &n);
	for (i = 0; i < n; i++)
		sum += h[i] * 0.25;
	g_assert_cmpfloat_with_epsilon (sum, 1.0, 0.01);
	g_clear_object (&patch);
	/* a blow, which makes no waves as long as the square */
	patch = lrg_sea_patch_new (256, 0.25f);
	lrg_sea_patch_push (patch, 0.0, 0.0, 2.0f, 500.0f, 0.0f);
	lrg_sea_patch_advance (patch, 0.02);
	first = lrg_sea_patch_get_energy (patch);
	for (i = 0; i < 24; i++)
		lrg_sea_patch_advance (patch, 0.25);
	physics_check ("ocean", "Energy of rings on the water after 6 s", "the same", "%", 100.0, 100.0 * lrg_sea_patch_get_energy (patch) / first, 3.0);
}

/* A body at rest presses the water down by what it displaces and feels level
 * water. */
static void
test_rest (void)
{
	g_autoptr(LrgSeaPatch) patch = lrg_sea_patch_new (128, 0.5f);
	const gfloat          *h;
	gfloat                 height, felt;
	gdouble                sum = 0.0;
	gsize                  n;
	gsize                  i;

	lrg_sea_patch_hold (patch, 7, 1.0, 2.0, 2.0f, 1.0f, 0.5f, 1.5f);
	for (i = 0; i < 240; i++)
		lrg_sea_patch_advance (patch, 0.25);
	g_assert_true (lrg_sea_patch_sample (patch, 1.0, 2.0, 0.0f, &height, &felt, NULL));
	h = lrg_sea_patch_get_heights (patch, &n);
	for (i = 0; i < n; i++)
		sum -= h[i] * 0.25;
	g_test_message ("pressed down %.4f m, feels %.5f m, %.4f m3 away", (gdouble) height, (gdouble) felt, sum);
	g_assert_cmpfloat (height, <, -0.18f);
	g_assert_cmpfloat (fabsf (felt), <, 1e-3f);
	g_assert_cmpfloat_with_epsilon (sum, 1.5, 0.01);
	/* and gone it is as if it had never been there */
	lrg_sea_patch_hold (patch, 7, 0.0, 0.0, 0.0f, 0.0f, 0.0f, 0.0f);
	for (i = 0; i < 480; i++)
		lrg_sea_patch_advance (patch, 0.25);
	g_assert_true (lrg_sea_patch_is_calm (patch));
}

/* A boat that goes along: the waves behind it keep up with it, so they are as
 * long as its speed says, and stay inside Kelvin's angle. */
static void
test_wake (void)
{
	const gdouble          speed = 4.0;
	const gdouble          length = TAU * speed * speed / G;
	g_autoptr(LrgSeaPatch) patch = lrg_sea_patch_new (512, 0.25f);
	gdouble                x = -46.0;
	gdouble                last = 0.0;
	gdouble                first_up = 0.0;
	gdouble                last_up = 0.0;
	gdouble                all = 0.0;
	gdouble                outside = 0.0;
	guint                  ups = 0;
	guint                  i;

	for (i = 0; i < 60 * 23; i++)
	{
		x += speed / 60.0;
		lrg_sea_patch_hold (patch, 1, x, 0.0, 1.0f, 0.6f, 0.0f, 0.4f);
		lrg_sea_patch_advance (patch, 1.0 / 60.0);
	}
	/* rises through 0 along the middle, 3 to 40 m behind */
	for (i = 0; i < 740; i++)
	{
		const gdouble at = x - 8.0 - 0.05 * i;
		gfloat        h;

		g_assert_true (lrg_sea_patch_sample (patch, at, 0.0, 0.0f, &h, NULL, NULL));
		if (i > 0 && last <= 0.0 && h > 0.0f)
		{
			if (ups++ == 0)
				first_up = at;
			last_up = at;
		}
		last = h;
	}
	g_assert_cmpuint (ups, >=, 3);
	physics_check ("ocean", "Length of the waves behind a boat at 4 m/s", "Kelvin 1887, 2 pi v2 / g", "m", length, (first_up - last_up) / (ups - 1), 0.4);
	/* and nothing much is outside the angle, 22 degrees for the soft edge that
	 * it has two to four waves behind */
	for (i = 0; i < 40; i++)
	{
		const gdouble back = 18.0 + 0.5 * i;
		gdouble       z;

		for (z = 0.0; z < 0.7 * back; z += 0.25)
		{
			gfloat h;

			lrg_sea_patch_sample (patch, x - back, z, 0.0f, &h, NULL, NULL);
			all += h * h;
			if (z > back * tan (22.0 * G_PI / 180.0))
				outside += h * h;
		}
	}
	physics_check ("ocean", "Energy of a wake more than 22 degrees off its line", "Kelvin 1887, none beyond 19.5", "%", 0.0, 100.0 * outside / all, 3.0);
}

/* What the hull feels is the resistance of making the wake: its work is the
 * energy of the waves. */
static void
test_resistance (void)
{
	const gdouble          speed = 3.0;
	const gdouble          rho = 1025.0;
	g_autoptr(LrgSeaPatch) patch = lrg_sea_patch_new (512, 0.25f);
	gdouble                x = -40.0;
	gdouble                work = 0.0;
	gdouble                before = 0.0;
	guint                  i;

	lrg_sea_patch_set_water (patch, 1000.0f, (gfloat) rho);
	for (i = 0; i < 60 * 20; i++)
	{
		const gdouble heave = i < 300 ? i / 300.0 : 1.0;

		x += speed / 60.0;
		lrg_sea_patch_hold (patch, 1, x, 0.0, 1.0f, 1.0f, 0.0f, (gfloat) (0.3 * heave));
		lrg_sea_patch_advance (patch, 1.0 / 60.0);
		if (i == 600)
			before = lrg_sea_patch_get_energy (patch);
		if (i > 600)
		{
			/* - integral of p dh/dx, p as high as the body presses */
			gdouble pull = 0.0;
			gdouble u, v;

			for (v = -0.975; v < 1.0; v += 0.05)
				for (u = -0.975; u < 1.0; u += 0.05)
				{
					const gdouble p = rho * G * 0.3 / (4.0 * 0.64) * (1.0 - u * u * u * u) * (1.0 - v * v * v * v);
					gfloat        a, b;

					lrg_sea_patch_sample (patch, x + u + 0.05, v, 0.0f, NULL, &a, NULL);
					lrg_sea_patch_sample (patch, x + u - 0.05, v, 0.0f, NULL, &b, NULL);
					pull += p * (a - b) / 0.1 * 0.05 * 0.05;
				}
			work += pull * speed / 60.0;
		}
	}
	before = lrg_sea_patch_get_energy (patch) - before;
	g_test_message ("work %.1f J, waves %.1f J", work, before);
	physics_check ("ocean", "Work of a hull against its own wake, of the energy of the wake", "energy", "%", 100.0, 100.0 * work / before, 10.0);
}

static void
test_current (void)
{
	g_autoptr(LrgSeaPatch) patch = lrg_sea_patch_new (128, 0.5f);
	const gfloat          *h;
	gdouble                sum = 0.0, at = 0.0;
	gsize                  n, i;

	lrg_sea_patch_set_current (patch, 1.5f, 0.0f);
	lrg_sea_patch_push (patch, 0.0, 0.0, 2.0f, 0.0f, 0.5f);
	lrg_sea_patch_advance (patch, 0.25);
	for (i = 0; i < 11; i++)
		lrg_sea_patch_advance (patch, 0.25);
	h = lrg_sea_patch_get_heights (patch, &n);
	for (i = 0; i < n; i++)
	{
		sum += h[i] * h[i];
		at += h[i] * h[i] * (((gdouble) (i % 128)) - 64.0) * 0.5;
	}
	physics_check ("ocean", "Rings in a current of 1.5 m/s after 3 s", "carried along", "m", 4.5, at / sum, 0.15);
}

static void
test_nonsense (void)
{
	const gdouble          bad[] = { 0.0, -1.0, 1e-30, 1e30, NAN, INFINITY, -INFINITY, 1e300, 3.0 };
	g_autoptr(LrgSeaPatch) patch = lrg_sea_patch_new (0, NAN);
	const gfloat          *h;
	gsize                  n, k;
	guint                  i, j;

	g_assert_cmpuint (lrg_sea_patch_get_n_cells (patch), ==, 64);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (j = 0; j < G_N_ELEMENTS (bad); j++)
		{
			const gfloat a = (gfloat) bad[i], b = (gfloat) bad[j];
			gfloat       v[3], f;

			lrg_sea_patch_set_water (patch, a, b);
			lrg_sea_patch_set_current (patch, a, b);
			lrg_sea_patch_hold (patch, i, 1.0, bad[j], a, b, a, 1.0f);
			lrg_sea_patch_hold (patch, 100 + i, 1.0, 1.0, a, b, b, a);
			lrg_sea_patch_push (patch, 0.0, 0.0, a, b, a);
			lrg_sea_patch_push (patch, bad[i], bad[j], 1.0f, 1.0f, 1.0f);
			lrg_sea_patch_advance (patch, bad[i]);
			lrg_sea_patch_sample (patch, bad[i], bad[j], a, &f, NULL, v);
			g_assert_true (isfinite (f) && isfinite (v[0]) && isfinite (v[1]) && isfinite (v[2]));
			lrg_sea_patch_move_to (patch, bad[i], bad[j]);
		}
	lrg_sea_patch_advance (patch, 0.5);
	h = lrg_sea_patch_get_heights (patch, &n);
	for (k = 0; k < n; k++)
		g_assert_true (isfinite (h[k]));
}

static void
test_speed (void)
{
	const guint sizes[] = { 128, 256 };
	guint       i;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++)
	{
		g_autoptr(LrgSeaPatch) patch = lrg_sea_patch_new (sizes[i], 0.5f);
		gint64                 start;
		guint                  k;

		lrg_sea_patch_push (patch, 0.0, 0.0, 2.0f, 0.0f, 0.5f);
		lrg_sea_patch_advance (patch, 0.02);
		start = g_get_monotonic_time ();
		for (k = 0; k < 60; k++)
			lrg_sea_patch_advance (patch, 1.0 / 60.0);
		g_test_message ("%u cells a side: %.2f ms a step", sizes[i], (gdouble) (g_get_monotonic_time () - start) / 60e3);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ocean/patch/edges", test_edges);
	g_test_add_func ("/ocean/patch/energy", test_energy);
	g_test_add_func ("/ocean/patch/rest", test_rest);
	g_test_add_func ("/ocean/patch/wake", test_wake);
	g_test_add_func ("/ocean/patch/resistance", test_resistance);
	g_test_add_func ("/ocean/patch/current", test_current);
	g_test_add_func ("/ocean/patch/nonsense", test_nonsense);
	g_test_add_func ("/ocean/patch/speed", test_speed);
	return g_test_run ();
}
