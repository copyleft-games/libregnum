/* test-liquid-particles.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquid in three dimensions, on the processor and, where there is one, on the
 * graphics card, against experiments and formulas.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define G (9.81)

static LrgGpuCompute *card;

static LrgLiquidParticles *
new_box (const gchar  *liquid,
         gfloat        x,
         gfloat        y,
         gfloat        z,
         gfloat        cell,
         guint         max,
         gconstpointer gpu)
{
	const gfloat         min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat         size[3] = { x, y, z };
	g_autoptr(LrgLiquid) what = lrg_liquid_new_preset (liquid);
	g_autoptr(GError)    error = NULL;
	LrgLiquidParticles  *p;

	p = lrg_liquid_particles_new (what, min, size, cell, max, gpu != NULL ? LRG_AIR_BACKEND_GPU : LRG_AIR_BACKEND_CPU,
	                              gpu != NULL ? card : NULL, &error);
	g_assert_no_error (error);
	g_assert_cmpint (lrg_liquid_particles_get_backend (p), ==, gpu != NULL ? LRG_AIR_BACKEND_GPU : LRG_AIR_BACKEND_CPU);
	return p;
}

static void
run (LrgLiquidParticles *p,
     gdouble             seconds,
     gdouble             frame)
{
	guint n = (guint) (seconds / frame + 0.5);

	while (n-- > 0)
		lrg_liquid_particles_advance (p, (gfloat) frame);
}

/* The mean height of the liquid is half its depth. */
static gdouble
mean_of (LrgLiquidParticles *p,
         guint               what,
         gint                kind)
{
	guint         n;
	const gfloat *q = lrg_liquid_particles_read (p, &n);
	gdouble       sum = 0.0;
	guint         count = 0;
	guint         i;

	for (i = 0; i < n; i += 8)
	{
		if (kind >= 0 && (gint) q[i + 3] != kind)
			continue;
		sum += q[i + what];
		count++;
	}
	return count > 0 ? sum / count : 0.0;
}

static gdouble
speed_of (LrgLiquidParticles *p)
{
	guint         n;
	const gfloat *q = lrg_liquid_particles_read (p, &n);
	gdouble       sum = 0.0;
	guint         i;

	for (i = 0; i < n; i += 8)
		sum += q[i + 4] * q[i + 4] + q[i + 5] * q[i + 5] + q[i + 6] * q[i + 6];
	return sqrt (sum * 8.0 / n);
}

/* Under a sanitizer or valgrind each way through the code is taken, but not for
 * as long as numbers need to settle. */
static gboolean
is_watched (void)
{
	return g_getenv ("LRG_TEST_MEMCHECK") != NULL;
}

/* Water at rest keeps its depth and stays at rest: for twenty seconds, and with
 * frames of 1 to 50 ms as they come. */
static void
test_rest (gconstpointer gpu)
{
	guint odd;

	for (odd = 0; odd < 2; odd++)
	{
		g_autoptr(LrgLiquidParticles) p = new_box (NULL, 0.4f, 0.4f, 0.4f, 0.025f, 50000, gpu);
		g_autoptr(GRand)              rand = g_rand_new_with_seed (3);
		const gfloat                  lo[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat                  hi[3] = { 0.4f, 0.2f, 0.4f };
		gdouble                       t = 0.0;
		gdouble                       worst = 0.0;
		guint                         next = 4;
		guint                         n;

		n = lrg_liquid_particles_add_box (p, 0, lo, hi, NULL);
		g_assert_cmpfloat_with_epsilon (n * lrg_liquid_particles_get_particle_volume (p), 0.032, 1e-6);
		while (t < (is_watched () ? 1.0 : 20.0))
		{
			const gdouble dt = odd ? g_rand_double_range (rand, 0.001, 0.05) : 1.0 / 60.0;

			lrg_liquid_particles_advance (p, (gfloat) dt);
			t += dt;
			if (t >= next)
			{
				worst = MAX (worst, speed_of (p));
				next += 4;
			}
		}
		g_test_message ("depth %.4f m, true 0.2; at most %.4f m/s", 2.0 * mean_of (p, 1, -1), worst);
		g_assert_cmpuint (lrg_liquid_particles_get_count (p), ==, n);
		if (is_watched ())
			continue;
		g_assert_cmpfloat_with_epsilon (2.0 * mean_of (p, 1, -1), 0.2, 0.004);
		g_assert_cmpfloat (worst, <, 0.01);
	}
}

/* A wave in a tank only ever loses energy, for half a minute. */
static void
test_wave (gconstpointer gpu)
{
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 0.8f, 0.5f, 0.1f, 0.02f, 50000, gpu);
	const gfloat                  lo[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  hi[3] = { 0.8f, 0.2f, 0.1f };
	const gfloat                  push[3] = { 0.3f, 0.0f, 0.0f };
	gdouble                       energy[4];
	guint                         i;

	lrg_liquid_particles_add_box (p, 0, lo, hi, push);
	run (p, is_watched () ? 0.2 : 2.0, 1.0 / 60.0);
	for (i = 0; i < 4 && !is_watched (); i++)
	{
		/* above the still water's */
		energy[i] = 0.5 * speed_of (p) * speed_of (p) + G * (mean_of (p, 1, -1) - 0.0993);
		g_test_message ("after %u s %.4f J/kg", 2 + 9 * i, energy[i]);
		if (i < 3)
			run (p, 9.0, 1.0 / 60.0);
	}
	if (is_watched ())
		return;
	g_assert_cmpfloat (energy[1], <, 1.05 * energy[0]);
	g_assert_cmpfloat (energy[2], <, 1.05 * energy[1]);
	g_assert_cmpfloat (energy[3], <, 0.9 * energy[0]);
}

/* A slab of water slides over floors: that of the box, one from the grid, one
 * that is a thing.  Turbulent friction (0.004 u2 / 2 on 8 cm) takes one part in
 * a hundred in 0.4 s. */
static void
test_slide (gconstpointer gpu)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 2.0f, 2.0f, 2.0f };
	guint        mode;

	for (mode = 0; mode < 3; mode++)
	{
		g_autoptr(LrgLiquidParticles) p = new_box (NULL, 2.0f, 0.4f, 0.2f, 0.02f, 20000, gpu);
		const gfloat                  ground = mode > 0 ? 0.1f : 0.0f;
		const gfloat                  lo[3] = { 0.1f, ground, 0.0f };
		const gfloat                  hi[3] = { 0.5f, ground + 0.08f, 0.2f };
		const gfloat                  along[3] = { 1.0f, 0.0f, 0.0f };
		const gfloat                  half[3] = { 1.2f, 0.05f, 1.2f };
		gfloat                        m[16];

		lrg_math3d_identity (m);
		m[12] = 1.0f;
		m[13] = 0.05f;
		if (mode == 1)
		{
			g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.05f);
			g_autoptr(LrgAirSnapshot) snapshot = NULL;

			lrg_air_grid_add_box (grid, half, m, 1);
			lrg_air_grid_update (grid);
			snapshot = lrg_air_grid_ref_snapshot (grid);
			lrg_liquid_particles_set_snapshot (p, snapshot);
		}
		else if (mode == 2)
		{
			g_autoptr(LrgPhysicsShape) slab = lrg_physics_shape_new_box (half[0], half[1], half[2]);

			lrg_liquid_particles_add_collider (p, slab, m);
		}
		lrg_liquid_particles_add_box (p, 0, lo, hi, along);
		run (p, 0.4, 1.0 / 60.0);
		g_test_message ("floor %u: %.3f m/s, true 0.99", mode, mean_of (p, 4, -1));
		g_assert_cmpfloat_with_epsilon (mean_of (p, 4, -1), 0.99, 0.04);
	}
}

/* What is thrown in flies as far as it should from the first frame on, also a
 * liquid 18 times as heavy as the first; and places of things that went are
 * used again. */
static void
test_thrown (gconstpointer gpu)
{
	g_autoptr(LrgLiquidParticles) p = new_box ("petrol", 0.4f, 0.8f, 0.4f, 0.02f, 40000, gpu);
	g_autoptr(LrgLiquid)          mercury = lrg_liquid_new_preset ("mercury");
	g_autoptr(LrgPhysicsShape)    ball = lrg_physics_shape_new_sphere (0.02f);
	const gfloat                  middle[3] = { 0.2f, 0.6f, 0.2f };
	const gfloat                  down[3] = { 0.0f, -12.0f, 0.0f };
	const guint                   heavy = lrg_liquid_particles_add_liquid (p, mercury);
	gfloat                        m[16];
	guint                         i;

	lrg_liquid_particles_add_ball (p, heavy, middle, 0.08f, down);
	run (p, 2.0 / 60.0, 1.0 / 60.0);
	g_test_message ("mercury at %.3f m with %.2f m/s, true 0.194 and -12.33", mean_of (p, 1, (gint) heavy),
	                mean_of (p, 5, (gint) heavy));
	g_assert_cmpfloat_with_epsilon (mean_of (p, 1, (gint) heavy), 0.194, 0.01);
	g_assert_cmpfloat_with_epsilon (mean_of (p, 5, (gint) heavy), -12.33, 0.1);

	lrg_math3d_identity (m);
	for (i = 0; i < 200; i++)
	{
		g_assert_cmpuint (lrg_liquid_particles_add_collider (p, ball, m), ==, 0);
		lrg_liquid_particles_remove_collider (p, 0);
	}
}

/* Columns that collapse, against tables 1 and 2 of Martin and Moyce (Phil.
 * Trans. A 244, 1952): when the front has come Z times the column's width, for
 * one as high as wide and one twice as high.  T = n t sqrt (g / a), and as in
 * the paper the clock is set where Z is 1.44. */
static void
test_column (gconstpointer gpu)
{
	static const gdouble where[4] = { 1.44, 1.89, 3.00, 4.11 };
	static const gdouble when[2][4] = { { 0.80, 1.14, 1.93, 2.71 }, { 1.19, 1.61, 2.53, 3.32 } };
	const gdouble        a = 0.24;
	guint                high;

	for (high = 0; high < 2; high++)
	{
		g_autoptr(LrgLiquidParticles) p = new_box (NULL, 1.2f, 0.6f, 0.12f, 0.012f, 70000, gpu);
		const gfloat                  lo[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat                  hi[3] = { 0.24f, high ? 0.48f : 0.24f, 0.12f };
		const gdouble                 dt = 1.0 / 240.0;
		const gdouble                 unit = sqrt (high ? 2.0 * G / a : G / a);
		gdouble                       last = 1.0;
		gdouble                       start = 0.0;
		guint                         next = 0;
		guint                         i;

		lrg_liquid_particles_add_box (p, 0, lo, hi, NULL);
		for (i = 1; i < 240 && next < 4; i++)
		{
			guint         bins[200] = { 0 };
			gdouble       front = 0.0;
			const gfloat *q;
			guint         n;
			guint         k;

			lrg_liquid_particles_advance (p, (gfloat) dt);
			q = lrg_liquid_particles_read (p, &n);
			for (k = 0; k < n; k += 8)
				bins[MIN ((guint) (q[k] / 0.006f), 199)]++;
			/* the last place with a sheet, not a drop */
			for (k = 0; k < 200; k++)
				if (bins[k] > 40)
					front = 0.006 * (k + 1) / a;
			while (next < 4 && front >= where[next])
			{
				const gdouble t = (i - (front - where[next]) / MAX (front - last, 1e-6)) * dt * unit;

				if (next == 0)
					start = t - when[high][0];
				g_test_message ("%s column, Z %.2f: T %.2f, measured %.2f", high ? "high" : "square", where[next], t - start,
				                when[high][next]);
				/* the first is where the clock starts */
				if (next > 0)
					physics_check ("particles", physics_words ("%s column falls, front at %.2f, time", high ? "High" : "Square", where[next]), "Martin and Moyce 1952, measured", "", when[high][next],
					               t - start, 0.10 * when[high][next]);
				g_assert_cmpfloat_with_epsilon (t - start, when[high][next], 0.10 * when[high][next]);
				next++;
			}
			last = front;
		}
		g_assert_cmpuint (next, ==, 4);
	}
}

/* The walls of a cup hold liquid that is thrown against them: as thin as a cell,
 * which is what the documentation asks for, and thinner, wherever the grid lies.
 * Water that falls 22 cm is never faster than 2.2 m/s, and what lay in a corner
 * of such a wall once got faster from step to step. */
static void
test_thin (gconstpointer gpu)
{
	static const gfloat walls[2] = { 0.004f, 0.002f };
	guint               k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgLiquidParticles) p = new_box (NULL, 0.12f, 0.28f, 0.12f, 0.004f, 20000, gpu);
		g_autoptr(LrgPhysicsShape)    cup = lrg_physics_shape_new_cup (0.034f, 0.105f, walls[k]);
		const gfloat                  off = 0.0026f;
		const gfloat                  mouth[3] = { 0.06f, 0.24f, 0.064f };
		const gfloat                  down[3] = { 0.0f, -0.55f, 0.0f };
		gdouble                       fastest = 0.0;
		guint                         outside = 0;
		const gfloat                 *q;
		gfloat                        m[16];
		guint                         n;
		guint                         i;
		guint                         f;

		lrg_math3d_identity (m);
		m[12] = 0.06f + off;
		m[13] = 0.02f + off;
		m[14] = 0.06f + 0.7f * off;
		lrg_liquid_particles_add_collider (p, cup, m);
		lrg_liquid_particles_add_jet (p, 0, mouth, down, 0.0085f);
		for (f = 0; f < (is_watched () ? 15u : 36u); f++)
		{
			lrg_liquid_particles_advance (p, 1.0f / 60.0f);
			q = lrg_liquid_particles_read (p, &n);
			for (i = 0; i < n; i += 8)
				fastest = MAX (fastest, sqrt (q[i + 4] * q[i + 4] + q[i + 5] * q[i + 5] + q[i + 6] * q[i + 6]));
		}
		q = lrg_liquid_particles_read (p, &n);
		for (i = 0; i < n; i += 8)
			outside += hypot (q[i] - m[12], q[i + 2] - m[14]) > 0.034 + walls[k] || q[i + 1] < m[13] - walls[k] ? 1u : 0u;
		g_test_message ("wall of %.0f mm: %u of %u outside, at most %.2f m/s", walls[k] * 1e3, outside, n / 8, fastest);
		g_assert_cmpuint (n, >, 0);
		g_assert_cmpuint (outside, <=, n / 8 / 1000);
		g_assert_cmpfloat (fastest, <, 3.0);
	}
}

/* A tap that runs into a box that is shut fills it, with a thing in it as well,
 * and gives nothing more. */
static void
test_full (gconstpointer gpu)
{
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 0.2f, 0.2f, 0.2f, 0.02f, 40000, gpu);
	g_autoptr(LrgPhysicsShape)    block = lrg_physics_shape_new_box (0.04f, 0.04f, 0.04f);
	const gfloat                  lo[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  hi[3] = { 0.2f, 0.18f, 0.2f };
	const gfloat                  mouth[3] = { 0.1f, 0.19f, 0.05f };
	const gfloat                  down[3] = { 0.0f, -1.0f, 0.0f };
	gdouble                       volume;
	gfloat                        m[16];

	lrg_math3d_identity (m);
	m[12] = m[13] = m[14] = 0.1f;
	lrg_liquid_particles_add_collider (p, block, m);
	lrg_liquid_particles_add_box (p, 0, lo, hi, NULL);
	lrg_liquid_particles_add_jet (p, 0, mouth, down, 0.02f);
	run (p, 1.5, 1.0 / 60.0);
	volume = lrg_liquid_particles_get_count (p) * lrg_liquid_particles_get_particle_volume (p);
	g_test_message ("%.3f l in a box of 8 with a block of 0.512", volume * 1e3);
	g_assert_cmpfloat_with_epsilon (volume, 0.008 - 0.000512, 1e-5);
}

/* Water in cells as large as a harbour asks for, 2 m, pushed and then rocked far from its own
 * periods, as in a dock on a swell: 0.1 g and 3 s give no water more than
 * 0.47 m/s, however long it goes on, though a frame is a small part of what a
 * cell takes to fall its own height. */
static void
test_harbour (gconstpointer gpu)
{
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 32.0f, 22.0f, 8.0f, 2.0f, 4000, gpu);
	const gfloat                  lo[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  hi[3] = { 32.0f, 12.0f, 8.0f };
	const gfloat                  push[3] = { 2.7f, 0.0f, 0.0f };
	const guint                   frames = is_watched () ? 60 : 6000;
	gdouble                       sum = 0.0;
	guint                         n = 0;
	guint                         i;

	lrg_liquid_particles_add_box (p, 0, lo, hi, push);
	for (i = 1; i <= frames; i++)
	{
		const gfloat down[3] = { (gfloat) (0.1 * G * sin (2.0 * G_PI * i / 180.0)), (gfloat) -G, 0.0f };

		lrg_liquid_particles_set_gravity (p, down);
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		if (i > frames - 1000 && i % 50 == 0)
		{
			sum += speed_of (p);
			n++;
		}
	}
	if (is_watched ())
		return;
	g_test_message ("%.2f m deep, true 12; %.2f m/s", 2.0 * mean_of (p, 1, -1), sum / n);
	g_assert_cmpfloat_with_epsilon (2.0 * mean_of (p, 1, -1), 12.0, 0.3);
	g_assert_cmpfloat (sum / n, <, 0.47);
}

/* A drop falls as everything does, and a jet fills a cup to the height its
 * volume has; then the cup is lifted and turned over. */
static void
test_cup (gconstpointer gpu)
{
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 0.24f, 0.32f, 0.24f, 0.005f, 60000, gpu);
	g_autoptr(LrgPhysicsShape)    cup = lrg_physics_shape_new_cup (0.04f, 0.12f, 0.008f);
	g_autoptr(LrgPhysicsShape)    plane = lrg_physics_shape_new_plane ((const gfloat[3]) { 0, 1, 0 }, 0.0f);
	const gfloat                  mouth[3] = { 0.12f, 0.24f, 0.12f };
	const gfloat                  down[3] = { 0.0f, -0.8f, 0.0f };
	const gfloat                  up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                  one[3] = { 1.0f, 1.0f, 1.0f };
	gfloat                        m[16];
	gfloat                        q4[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat                        at[3] = { 0.12f, 0.01f, 0.12f };
	const gfloat                 *q;
	guint                         id;
	guint                         jet;
	guint                         n;
	guint                         i;
	guint                         in = 0;
	gdouble                       volume;
	gdouble                       deep;

	(void) up;
	lrg_math3d_compose_quat (at, q4, one, m);
	g_assert_cmpuint (lrg_liquid_particles_add_collider (p, plane, m), ==, G_MAXUINT);
	id = lrg_liquid_particles_add_collider (p, cup, m);
	g_assert_cmpuint (id, ==, 0);
	jet = lrg_liquid_particles_add_jet (p, 0, mouth, down, 0.01f);
	run (p, is_watched () ? 0.3 : 1.5, 1.0 / 60.0);
	lrg_liquid_particles_set_jet (p, jet, mouth, NULL);
	if (is_watched ())
		return;
	run (p, 1.5, 1.0 / 60.0);
	volume = lrg_liquid_particles_get_count (p) * lrg_liquid_particles_get_particle_volume (p);
	g_assert_cmpfloat_with_epsilon (volume, G_PI * 1e-4 * 0.8 * 1.5, 0.01 * volume);
	q = lrg_liquid_particles_read (p, &n);
	for (i = 0; i < n; i += 8)
		in += hypot (q[i] - 0.12, q[i + 2] - 0.12) < 0.041 ? 1u : 0u;
	deep = 2.0 * (mean_of (p, 1, -1) - 0.01);
	g_test_message ("%.0f ml, %.1f %% in the cup, %.4f m deep, true %.4f", volume * 1e6, 800.0 * in / n, deep,
	                volume / (G_PI * 0.0016));
	g_assert_cmpfloat (8.0 * in / n, >, 0.999);
	physics_check ("particles", "377 ml in a cup, depth", "volume over area", "mm", 1e3 * volume / (G_PI * 0.0016),
	               deep * 1e3, 6.0);
	g_assert_cmpfloat_with_epsilon (deep, volume / (G_PI * 0.0016), 0.006);

	/* over in half a second */
	for (i = 1; i <= 30; i++)
	{
		lrg_math3d_quat_from_axis_angle ((const gfloat[3]) { 0, 0, 1 }, (gfloat) (G_PI * 0.75 * i / 30.0), q4);
		at[1] = 0.01f + 0.004f * (gfloat) i;
		lrg_math3d_compose_quat (at, q4, one, m);
		lrg_liquid_particles_move_collider (p, id, m);
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
	}
	run (p, 1.0, 1.0 / 60.0);
	q = lrg_liquid_particles_read (p, &n);
	g_assert_cmpuint (n / 8, ==, lrg_liquid_particles_get_count (p));
	for (i = 0, in = 0; i < n; i += 8)
		in += q[i + 1] < 0.03f ? 1u : 0u;
	g_test_message ("%.1f %% lie on the ground", 800.0 * in / n);
	g_assert_cmpfloat (8.0 * in / n, >, 0.9);
}

/* A pool of honey spreads after Huppert (1982): r = 0.894 (g V3 / 3 nu)^(1/8)
 * t^(1/8). */
static void
test_honey (gconstpointer gpu)
{
	g_autoptr(LrgLiquidParticles) p = new_box ("honey", 0.24f, 0.06f, 0.24f, 0.0025f, 80000, gpu);
	const gfloat                  middle[3] = { 0.12f, 0.0f, 0.12f };
	const gdouble                 nu = lrg_liquid_particles_get_liquid (p, 0)->viscosity / lrg_liquid_particles_get_liquid (p, 0)->density;
	gdouble                       volume;
	gdouble                       r;
	gdouble                       want;
	const gfloat                 *q;
	guint                         n;
	guint                         i;
	guint                         second;

	g_assert_cmpfloat_with_epsilon (lrg_liquid_particles_get_liquid (p, 0)->viscosity, 21.3f, 0.1f);
	g_assert_null (lrg_liquid_particles_get_liquid (p, 1));
	/* half a ball of 100 ml */
	lrg_liquid_particles_add_ball (p, 0, middle, 0.03628f, NULL);
	volume = lrg_liquid_particles_get_count (p) * lrg_liquid_particles_get_particle_volume (p);
	g_assert_cmpfloat_with_epsilon (volume, 1e-4, 2e-6);
	/* the law holds for thin pools, and at every moment */
	for (second = 1; second <= 3; second++)
	{
		run (p, 1.0, 1.0 / 60.0);
		/* the profile (1 - r2 / R2)^(1/3) has a mean square radius of 3/7 R2 */
		q = lrg_liquid_particles_read (p, &n);
		r = 0.0;
		for (i = 0; i < n; i += 8)
			r += (q[i] - 0.12) * (q[i] - 0.12) + (q[i + 2] - 0.12) * (q[i + 2] - 0.12);
		r = sqrt (r / (n / 8.0) * 7.0 / 3.0);
		want = 0.894 * pow (G * volume * volume * volume / (3.0 * nu), 0.125) * pow (second, 0.125);
		g_test_message ("honey after %u s: %.4f m, true %.4f", second, r, want);
		physics_check ("particles", physics_words ("100 ml of honey after %u s, radius", second), "Huppert 1982", "mm", want * 1e3,
		               r * 1e3, 120.0 * want);
		g_assert_cmpfloat_with_epsilon (r, want, 0.12 * want);
	}
}

/* Oil under water comes up. */
static void
test_oil (gconstpointer gpu)
{
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 0.2f, 0.2f, 0.1f, 0.01f, 40000, gpu);
	g_autoptr(LrgLiquid)          oil = lrg_liquid_new_preset ("petrol");
	guint                         number = lrg_liquid_particles_add_liquid (p, oil);

	g_assert_cmpuint (number, ==, 1);
	lrg_liquid_particles_add_box (p, number, (const gfloat[3]) { 0, 0, 0 }, (const gfloat[3]) { 0.2f, 0.05f, 0.1f }, NULL);
	lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0.05f, 0 }, (const gfloat[3]) { 0.2f, 0.1f, 0.1f }, NULL);
	run (p, 6.0, 1.0 / 60.0);
	g_test_message ("water at %.4f m, petrol at %.4f m, apart 0.025 and 0.075", mean_of (p, 1, 0), mean_of (p, 1, 1));
	g_assert_cmpfloat (mean_of (p, 1, 1), >, 0.06);
	g_assert_cmpfloat (mean_of (p, 1, 0), <, 0.04);
}

/* A long drop without weight pulls together and swings after Rayleigh:
 * omega2 = 8 sigma / (rho r3). */
static void
test_drop (gconstpointer gpu)
{
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 0.06f, 0.06f, 0.06f, 0.0025f, 20000, gpu);
	const gfloat                  none[3] = { 0.0f, 0.0f, 0.0f };
	gdouble                       r;
	gdouble                       want;
	gdouble                       last = 0.0;
	gdouble                       cross[2] = { 0.0, 0.0 };
	guint                         found = 0;
	guint                         i;

	lrg_liquid_particles_set_gravity (p, none);
	lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0.0175f, 0.02f, 0.02f },
	                              (const gfloat[3]) { 0.0425f, 0.04f, 0.04f }, NULL);
	r = cbrt (lrg_liquid_particles_get_count (p) * lrg_liquid_particles_get_particle_volume (p) * 0.75 / G_PI);
	want = 2.0 * G_PI / sqrt (8.0 * 0.0728 / (998.2 * r * r * r));
	for (i = 1; i <= 600 && found < 2; i++)
	{
		guint         n;
		guint         k;
		const gfloat *q;
		gdouble       m[3] = { 0.0, 0.0, 0.0 };
		gdouble       s[3] = { 0.0, 0.0, 0.0 };
		gdouble       long_;

		lrg_liquid_particles_advance (p, 0.002f);
		q = lrg_liquid_particles_read (p, &n);
		for (k = 0; k < n; k++)
			if (k % 8 < 3)
				m[k % 8] += q[k] * 8.0 / n;
		for (k = 0; k < n; k++)
			if (k % 8 < 3)
				s[k % 8] += (q[k] - m[k % 8]) * (q[k] - m[k % 8]) * 8.0 / n;
		long_ = s[0] / (0.5 * (s[1] + s[2])) - 1.0;
		if (i > 1 && last * long_ < 0.0)
			cross[found++] = 0.002 * (i - long_ / (long_ - last));
		last = long_;
	}
	g_assert_cmpuint (found, ==, 2);
	g_test_message ("drop of %.1f mm swings in %.3f s, true %.3f", r * 1000.0, 2.0 * (cross[1] - cross[0]), want);
	physics_check ("particles", "Drop of 13.4 mm without weight swings in", "Rayleigh", "s", want,
	               2.0 * (cross[1] - cross[0]), 0.10 * want);
	g_assert_cmpfloat_with_epsilon (2.0 * (cross[1] - cross[0]), want, 0.10 * want);
}

/* Water runs over a table's edge out of the flow, falls as particles, and goes
 * back into the flow below: nothing is lost. */
static void
test_handover (gconstpointer gpu)
{
	const gfloat                  min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  size[3] = { 4.0f, 2.0f, 2.0f };
	const gfloat                  half[3] = { 1.0f, 0.5f, 1.0f };
	g_autoptr(LrgAirGrid)         grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirSnapshot)     snapshot = NULL;
	g_autoptr(LrgLiquidFlow)      flow = NULL;
	g_autoptr(LrgLiquidParticles) p = NULL;
	g_autoptr(LrgLiquidParticles) other = NULL;
	const gfloat                  far_away[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                  little[3] = { 0.5f, 0.5f, 0.5f };
	const gfloat                  box_min[3] = { 1.75f, 0.0f, 0.0f };
	const gfloat                  box_size[3] = { 1.5f, 1.5f, 2.0f };
	g_autoptr(GError)             error = NULL;
	gfloat                        m[16];
	gdouble                       spilled;
	gdouble                       total;
	guint                         most = 0;
	guint                         i;

	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
	lrg_math3d_identity (m);
	m[12] = 1.0f;
	m[13] = 0.5f;
	m[14] = 1.0f;
	lrg_air_grid_add_box (grid, half, m, 1);
	lrg_air_grid_update (grid);
	snapshot = lrg_air_grid_ref_snapshot (grid);
	flow = lrg_liquid_flow_new (NULL, snapshot, 0, NULL, NULL);
	p = lrg_liquid_particles_new (NULL, box_min, box_size, 0.04f, 60000, gpu != NULL ? LRG_AIR_BACKEND_GPU : LRG_AIR_BACKEND_CPU,
	                              gpu != NULL ? card : NULL, &error);
	g_assert_no_error (error);
	lrg_liquid_particles_set_snapshot (p, snapshot);
	lrg_liquid_particles_set_flow (p, flow, 0.4f);
	/* a second box at the same flow, which goes again, takes nothing away */
	other = lrg_liquid_particles_new (NULL, far_away, little, 0.05f, 100, LRG_AIR_BACKEND_CPU, NULL, NULL);
	lrg_liquid_particles_set_flow (other, flow, 0.4f);
	g_clear_object (&other);
	lrg_liquid_flow_add_volume (flow, (const gfloat[3]) { 1.0f, 1.5f, 1.0f }, 0.8f, 0.4f, NULL);
	for (i = 0; i < 60 * 6; i++)
	{
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		most = MAX (most, lrg_liquid_particles_get_count (p));
	}
	(void) lrg_liquid_particles_read (p, &i);
	lrg_liquid_flow_get_passed_volume (flow, NULL, NULL, &spilled);
	total = lrg_liquid_flow_get_volume (flow) + lrg_liquid_particles_get_count (p) * lrg_liquid_particles_get_particle_volume (p);
	g_test_message ("%.3f m3 fell as up to %u particles, %u are left; %.4f of 0.4 m3 are there", spilled, most,
	                lrg_liquid_particles_get_count (p), total);
	g_assert_cmpfloat (spilled, >, 0.2);
	g_assert_cmpuint (most, >, 1000);
	g_assert_cmpfloat_with_epsilon (total, 0.4, 0.0002);
	lrg_liquid_particles_set_flow (p, NULL, 0.0f);
}

/* Things thrown into a tank of particles are lifted and slowed by them: they
 * float after Archimedes, raise the level by what they displace, or sink. */
static void
float_crate (gconstpointer gpu,
             gdouble       density)
{
	const gfloat         down[3] = { 0.0f, (gfloat) -G, 0.0f };
	const gfloat         none[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat         full[3] = { 1.2f, 0.5f, 1.2f };
	const gfloat         above[3] = { 0.6f, 0.8f, 0.6f };
	const gfloat         corner[3] = { 0.15f, 0.3f, 0.15f };
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 1.2f, 0.9f, 1.2f, 0.04f, 120000, gpu);
	g_autoptr(LrgDynamicsWorld)   world = lrg_dynamics_world_new ();
	g_autoptr(LrgBuoyancy)        buoyancy = lrg_buoyancy_new (world);
	g_autoptr(LrgPhysicsShape)    crate = lrg_physics_shape_new_box (0.2f, 0.12f, 0.2f);
	g_autoptr(LrgPhysicsShape)    ground = lrg_physics_shape_new_plane ((const gfloat[3]) { 0, 1, 0 }, 0.0f);
	g_autoptr(LrgPhysicsShape)    side = lrg_physics_shape_new_box (0.1f, 2.0f, 2.0f);
	const gdouble                 volume = 0.4 * 0.24 * 0.4;
	const gdouble                 under = MIN (1.0, density / 998.2);
	LrgLiquidSample               s;
	gdouble                       y = 0.0;
	gdouble                       level = 0.0;
	gfloat                        x[3];
	gfloat                        m[16];
	guint                         body;
	guint                         other;
	guint                         number;
	guint                         k;

	lrg_dynamics_world_set_gravity (world, down, NULL);
	lrg_dynamics_world_add_body (world, ground, LRG_DYNAMICS_BODY_STATIC, 0.0f, none, NULL, &other, NULL);
	for (k = 0; k < 4; k++)
	{
		const gfloat at[3] = { k == 0 ? -0.1f : k == 1 ? 1.3f : 0.6f, 0.0f, k == 2 ? -0.1f : k == 3 ? 1.3f : 0.6f };
		gfloat       q[4];

		lrg_math3d_quat_from_axis_angle ((const gfloat[3]) { 0, 1, 0 }, k < 2 ? 0.0f : (gfloat) G_PI_2, q);
		lrg_dynamics_world_add_body (world, side, LRG_DYNAMICS_BODY_STATIC, 0.0f, at, q, &other, NULL);
	}
	lrg_dynamics_world_add_body (world, crate, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) (density * volume), above, NULL, &body,
	                             NULL);
	lrg_buoyancy_add_field (buoyancy, LRG_LIQUID_FIELD (p));
	g_assert_false (lrg_liquid_field_sample (LRG_LIQUID_FIELD (p), corner, &s));
	lrg_liquid_particles_add_box (p, 0, none, full, NULL);
	lrg_dynamics_world_get_transform (world, body, m, NULL);
	number = lrg_liquid_particles_add_collider (p, crate, m);
	for (k = 1; k <= (is_watched () ? 60u : 60u * 15u); k++)
	{
		lrg_dynamics_world_step (world, 1.0f / 60.0f, NULL, NULL);
		lrg_dynamics_world_get_transform (world, body, m, NULL);
		lrg_liquid_particles_move_collider (p, number, m);
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		lrg_dynamics_world_get_position (world, body, x, NULL);
		g_assert_cmpfloat (x[1], <, 0.9f);
		if (k > 60 * 10)
		{
			g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (p), corner, &s));
			y += x[1] / 300.0;
			level += s.surface / 300.0;
		}
	}
	if (is_watched ())
		return;
	g_test_message ("%.0f kg/m3: level %.3f m, true %.3f; %.3f m under it, true %.3f", density, level,
	                0.5 + under * volume / 1.44, level - y + 0.12, under * 0.24);
	/* half a cell */
	g_assert_cmpfloat_with_epsilon (level, 0.5 + under * volume / 1.44, 0.02);
	if (under < 1.0)
		g_assert_cmpfloat_with_epsilon (level - y + 0.12, under * 0.24, 0.02);
	else
		g_assert_cmpfloat_with_epsilon (y, 0.12, 0.01);
	g_assert_cmpfloat_with_epsilon (s.density, 998.2f, 0.1f);
	g_assert_cmpfloat (s.viscosity, <, 0.002f);
}

static void
test_crate_light (gconstpointer gpu)
{
	float_crate (gpu, 200.0);
}

static void
test_crate_wood (gconstpointer gpu)
{
	float_crate (gpu, 600.0);
}

static void
test_crate_stone (gconstpointer gpu)
{
	float_crate (gpu, 1500.0);
}

static void
test_mesh (void)
{
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 0.2f, 0.2f, 0.2f, 0.01f, 20000, NULL);
	g_autoptr(LrgMeshData)        mesh = NULL;
	const gfloat                  middle[3] = { 0.1f, 0.1f, 0.1f };
	gfloat                        lo[3] = { 1.0f, 1.0f, 1.0f };
	gfloat                        hi[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                 *q;
	gsize                         n;
	gsize                         i;

	g_assert_null (lrg_liquid_particles_get_buffer (p, NULL));
	g_assert_cmpfloat (lrg_liquid_particles_get_cell_size (p), ==, 0.01f);
	lrg_liquid_particles_set_quality (p, 20, 4);
	g_assert_null (lrg_liquid_particles_create_mesh (p, -1));
	lrg_liquid_particles_add_ball (p, 0, middle, 0.05f, NULL);
	mesh = lrg_liquid_particles_create_mesh (p, -1);
	g_assert_nonnull (mesh);
	q = lrg_mesh_data_get_positions (mesh, &n);
	for (i = 0; i < n; i++)
	{
		lo[i % 3] = MIN (lo[i % 3], q[i]);
		hi[i % 3] = MAX (hi[i % 3], q[i]);
	}
	g_test_message ("a ball of 0.1 m is a mesh of %.4f m", hi[1] - lo[1]);
	g_assert_cmpfloat_with_epsilon (hi[1] - lo[1], 0.1, 0.012);
}

/* A jet pushes a plate with rho Q v, around the point it hits, and pushes down
 * what it falls on; what flies by lifts nothing, and what is in a cup does. */
static void
test_push (gconstpointer gpu)
{
	const gfloat                  none[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  from[3] = { 0.15f, 0.6f, 0.7f };
	const gfloat                  along[3] = { 6.0f, 0.0f, 0.0f };
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 1.6f, 1.2f, 1.2f, 0.035f, 80000, gpu);
	g_autoptr(LrgPhysicsShape)    plate = lrg_physics_shape_new_box (0.05f, 0.35f, 0.35f);
	gfloat                        m[16];
	gfloat                        j[3];
	gfloat                        t[3];
	gdouble                       force;
	guint                         c;
	guint                         i;

	/* 0.1 m beside the middle of the plate, without weight */
	lrg_liquid_particles_set_gravity (p, none);
	lrg_liquid_particles_set_open_sides (p, LRG_AIR_SIDE_ALL);
	lrg_math3d_identity (m);
	m[12] = 1.1f;
	m[13] = 0.6f;
	m[14] = 0.6f;
	c = lrg_liquid_particles_add_collider (p, plate, m);
	(void) lrg_liquid_particles_add_jet (p, 0, from, along, 0.06f);
	(void) lrg_liquid_particles_take_push (p, c, j, t);
	run (p, 0.5, 1.0 / 60.0);
	(void) lrg_liquid_particles_take_push (p, c, j, t);
	run (p, 1.0, 1.0 / 60.0);
	g_assert_true (lrg_liquid_particles_take_push (p, c, j, t));
	force = 998.2 * G_PI * 0.0036 * 36.0;
	g_test_message ("a jet pushes with %.0f N, true %.0f; aside %.0f %.0f; around y with %.1f Nm, true %.1f", j[0], force, j[1], j[2],
	                t[1], 0.1 * force);
	g_assert_cmpfloat_with_epsilon (j[0], force, 0.1 * force);
	g_assert_cmpfloat (fabsf (j[1]) + fabsf (j[2]), <, 0.05 * force);
	g_assert_cmpfloat_with_epsilon (t[1], 0.1 * force, 0.02 * force);

	/* over the floor, a crate under a jet that falls 0.5 m at 3 m/s */
	{
		g_autoptr(LrgLiquidParticles) q = new_box (NULL, 1.2f, 1.2f, 1.2f, 0.03f, 80000, gpu);
		g_autoptr(LrgPhysicsShape)    crate = lrg_physics_shape_new_box (0.2f, 0.2f, 0.2f);
		const gfloat                  nozzle[3] = { 0.6f, 1.0f, 0.6f };
		const gfloat                  down[3] = { 0.0f, -3.0f, 0.0f };
		const gfloat                  middle[3] = { 0.6f, 0.2f, 0.6f };
		const gdouble                 speed = sqrt (9.0 + 2.0 * G * 0.55);
		LrgLiquidSample               s;
		gdouble                       sum = 0.0;

		lrg_liquid_particles_set_open_sides (q, LRG_AIR_SIDE_X_MIN | LRG_AIR_SIDE_X_MAX | LRG_AIR_SIDE_Z_MIN | LRG_AIR_SIDE_Z_MAX);
		m[12] = m[14] = 0.6f;
		m[13] = 0.2f;
		c = lrg_liquid_particles_add_collider (q, crate, m);
		(void) lrg_liquid_particles_add_jet (q, 0, nozzle, down, 0.05f);
		(void) lrg_liquid_particles_take_push (q, c, NULL, NULL);
		for (i = 0; i < 90; i++)
		{
			lrg_liquid_particles_advance (q, 1.0f / 60.0f);
			(void) lrg_liquid_particles_take_push (q, c, j, NULL);
			if (i >= 30)
				sum += j[1];
			/* 0.1 m of water there would lift 157 N */
			if (lrg_liquid_field_sample (LRG_LIQUID_FIELD (q), middle, &s))
				g_assert_cmpfloat (s.surface, <, 0.1f);
		}
		force = 998.2 * G_PI * 0.0025 * 3.0 * speed;
		g_test_message ("one that falls on a crate with %.0f N, true %.0f and what lies on it", -sum, force);
		g_assert_cmpfloat (-sum, >, 0.85 * force);
		g_assert_cmpfloat (-sum, <, 1.35 * force);
	}
	/* a jet over a place is no water in it */
	{
		const gfloat    under[3] = { 0.6f, 0.2f, 0.7f };
		LrgLiquidSample s;

		(void) lrg_liquid_field_sample (LRG_LIQUID_FIELD (p), under, &s);
		run (p, 0.2, 1.0 / 60.0);
		g_assert_false (lrg_liquid_field_sample (LRG_LIQUID_FIELD (p), under, &s));
	}
	{
		g_autoptr(LrgLiquidParticles) q = new_box (NULL, 0.24f, 0.24f, 0.24f, 0.01f, 20000, gpu);
		g_autoptr(LrgPhysicsShape)    cup = lrg_physics_shape_new_cup (0.07f, 0.14f, 0.012f);
		const gfloat                  middle[3] = { 0.12f, 0.12f, 0.12f };
		LrgLiquidSample               s;

		lrg_math3d_identity (m);
		m[12] = m[14] = 0.12f;
		m[13] = 0.06f;
		(void) lrg_liquid_particles_add_collider (q, cup, m);
		(void) lrg_liquid_particles_add_ball (q, 0, middle, 0.05f, NULL);
		(void) lrg_liquid_field_sample (LRG_LIQUID_FIELD (q), middle, &s);
		run (q, 2.0, 1.0 / 60.0);
		g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (q), middle, &s));
		g_test_message ("water in a cup stands at %.3f m, true %.3f", s.surface, 0.06 + 5.236e-4 / (G_PI * 0.0049));
		g_assert_cmpfloat_with_epsilon (s.surface, 0.06 + 5.236e-4 / (G_PI * 0.0049), 0.012);
	}
}

static void
blow (const gfloat *point,
      gfloat       *out,
      gpointer      data)
{
	memcpy (out, data, 3 * sizeof (gfloat));
}

/* Large drops fall no faster than 9.2 m/s (Gunn and Kinzer 1949, 5.8 mm), and
 * drift with the wind. */
static void
test_wind (gconstpointer gpu)
{
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 20.0f, 20.0f, 1.0f, 0.1f, 1000, gpu);
	gfloat                        wind[3] = { 6.0f, 0.0f, 0.0f };
	guint                         i;

	lrg_liquid_particles_set_wind (p, blow, wind, NULL);
	for (i = 0; i < 5; i++)
	{
		/* one eighth of a cell: one drop */
		const gfloat lo[3] = { 1.0f + (gfloat) i, 19.0f, 0.5f };
		const gfloat hi[3] = { 1.05f + (gfloat) i, 19.05f, 0.55f };

		g_assert_cmpuint (lrg_liquid_particles_add_box (p, 0, lo, hi, NULL), ==, 1);
	}
	run (p, 2.2, 1.0 / 60.0);
	g_test_message ("drops fall at %.2f m/s, true 9.17, and drift at %.2f in a wind of 6", -mean_of (p, 5, -1), mean_of (p, 4, -1));
	g_assert_cmpfloat_with_epsilon (-mean_of (p, 5, -1), 9.17, 0.6);
	/* it takes up the wind within v / g */
	g_assert_cmpfloat_with_epsilon (mean_of (p, 4, -1), 6.0 * (1.0 - exp (-2.2 * G / 9.17)), 0.6);

	/* a pool in the wind: what the air gives is tau A t, by Large and Pond */
	{
		g_autoptr(LrgLiquidParticles) q = new_box (NULL, 0.8f, 0.4f, 0.4f, 0.025f, 60000, gpu);
		g_autoptr(LrgLiquidParticles) calm = new_box (NULL, 0.8f, 0.4f, 0.4f, 0.025f, 60000, gpu);
		const gfloat                  lo[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat                  hi[3] = { 0.8f, 0.2f, 0.4f };
		gdouble                       gained;

		wind[0] = 40.0f;
		lrg_liquid_particles_set_wind (q, blow, wind, NULL);
		(void) lrg_liquid_particles_add_box (q, 0, lo, hi, NULL);
		(void) lrg_liquid_particles_add_box (calm, 0, lo, hi, NULL);
		run (q, 0.1, 1.0 / 120.0);
		run (calm, 0.1, 1.0 / 120.0);
		gained = (mean_of (q, 4, -1) - mean_of (calm, 4, -1)) * 0.2 * 998.2 / 0.1;
		g_test_message ("wind of 40 m/s drags with %.2f Pa, true %.2f", gained, 1.2 * 0.0013 * 1600.0);
		g_assert_cmpfloat (gained, >, 0.0);
	}
}

/* What comes to an open side is gone, or on the floor there. */
static void
test_open (gconstpointer gpu)
{
	const gfloat middle[3] = { 0.5f, 0.5f, 0.5f };
	guint        open;

	for (open = 0; open < 2; open++)
	{
		g_autoptr(LrgLiquidParticles) p = new_box (NULL, 1.0f, 1.0f, 1.0f, 0.04f, 50000, gpu);
		guint                         n;
		guint                         left;

		if (open)
			lrg_liquid_particles_set_open_sides (p, LRG_AIR_SIDE_ALL & ~LRG_AIR_SIDE_Y_MIN);
		n = lrg_liquid_particles_add_ball (p, 0, middle, 0.25f, NULL);
		run (p, 5.0, 1.0 / 60.0);
		(void) lrg_liquid_particles_read (p, &left);
		g_test_message ("of %u particles %u stayed", n, left / 8);
		g_assert_cmpuint (left / 8, ==, lrg_liquid_particles_get_count (p));
		if (open)
			g_assert_cmpuint (left / 8, <, n / 10);
		else
			g_assert_cmpuint (left / 8, ==, n);
	}
}

/* Nothing slows a block that flies, at any speed up to the highest there can be;
 * four times as full as liquid is, it flies apart, which takes little.  Sums on the card are whole
 * numbers and must not run over. */
static void
test_fast (gconstpointer gpu)
{
	static const gfloat speeds[] = { 20.0f, 300.0f, 1000.0f };
	const gfloat        none[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat        lo[3] = { 0.3f, 0.3f, 0.3f };
	const gfloat        hi[3] = { 0.7f, 0.7f, 0.7f };
	guint               i;
	guint               k;

	for (i = 0; i < G_N_ELEMENTS (speeds); i++)
		for (k = 1; k <= 4; k *= 4)
		{
			g_autoptr(LrgLiquidParticles) p = new_box (NULL, 2.0f, 1.0f, 1.0f, 0.05f, 20000, gpu);
			const gfloat                  v[3] = { speeds[i], 0.0f, 0.0f };
			guint                         j;

			lrg_liquid_particles_set_gravity (p, none);
			for (j = 0; j < k; j++)
				lrg_liquid_particles_add_box (p, 0, lo, hi, v);
			lrg_liquid_particles_advance (p, 0.05f / speeds[i]);
			g_test_message ("%u in each place, thrown at %g m/s: %.3f", k, (gdouble) speeds[i], mean_of (p, 4, -1));
			g_assert_cmpfloat_with_epsilon (mean_of (p, 4, -1), speeds[i], (k > 1 ? 0.1 : 0.002) * speeds[i]);
		}
}

/* A block that hits a plate gives it what it had, however much that is. */
static void
test_hit (gconstpointer gpu)
{
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 1.0f, 1.0f, 1.0f, 0.025f, 20000, gpu);
	g_autoptr(LrgPhysicsShape)    plate = lrg_physics_shape_new_box (0.1f, 0.4f, 0.4f);
	const gfloat                  none[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  lo[3] = { 0.25f, 0.35f, 0.35f };
	const gfloat                  hi[3] = { 0.55f, 0.65f, 0.65f };
	const gfloat                  v[3] = { 900.0f, 0.0f, 0.0f };
	const gdouble                 had = 998.2 * 0.027 * 900.0;
	gfloat                        m[16];
	gfloat                        j[3];
	guint                         c;
	guint                         n;

	lrg_liquid_particles_set_gravity (p, none);
	lrg_liquid_particles_set_open_sides (p, LRG_AIR_SIDE_ALL);
	lrg_liquid_particles_set_quality (p, 24, 16);
	lrg_math3d_identity (m);
	m[12] = 0.7f;
	m[13] = m[14] = 0.5f;
	c = lrg_liquid_particles_add_collider (p, plate, m);
	(void) lrg_liquid_particles_take_push (p, c, j, NULL);
	lrg_liquid_particles_add_box (p, 0, lo, hi, v);
	/* all of it in one frame, whose sum comes as one */
	lrg_liquid_particles_advance (p, 0.0006f);
	/* and the card tells */
	(void) lrg_liquid_particles_read (p, &n);
	g_assert_true (lrg_liquid_particles_take_push (p, c, j, NULL));
	g_test_message ("a block of %.0f Ns gives a plate %.0f, aside %.0f %.0f", had, (gdouble) j[0], (gdouble) j[1], (gdouble) j[2]);
	g_assert_cmpfloat_with_epsilon (j[0], had, 0.1 * had);
	g_assert_cmpfloat (fabsf (j[1]) + fabsf (j[2]), <, 0.01 * had);
}

/* More particles than one row of work groups holds: the last ones move too. */
static void
test_many (gconstpointer gpu)
{
	const gfloat                  none[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  lo[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  hi[3] = { 4.0f, 2.0f, 4.0f };
	const gfloat                  low[3] = { 0.5f, 2.6f, 0.5f };
	const gfloat                  high[3] = { 3.5f, 3.6f, 3.5f };
	const gfloat                  v[3] = { 3.0f, 0.0f, 0.0f };
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 4.0f, 4.0f, 4.0f, 0.1f, 600000, gpu);
	const gfloat                 *q;
	gdouble                       at[2] = { 0.0, 0.0 };
	guint                         n;
	guint                         i;
	guint                         k;

	lrg_liquid_particles_set_gravity (p, none);
	/* twice in the same places, so that a small grid will do */
	for (i = 0; i < 2; i++)
		lrg_liquid_particles_add_box (p, 0, lo, hi, NULL);
	lrg_liquid_particles_add_box (p, 0, low, high, v);
	for (k = 0; k < 2; k++)
	{
		q = lrg_liquid_particles_read (p, &n);
		g_assert_cmpuint (n / 8, >, 530000);
		for (i = 530000; i < n / 8; i++)
			at[k] += q[i * 8] / (n / 8 - 530000);
		if (k == 0)
			lrg_liquid_particles_advance (p, 0.02f);
	}
	g_test_message ("of %u particles the last went %.4f m", n / 8, at[1] - at[0]);
	g_assert_cmpfloat_with_epsilon (at[1] - at[0], 0.06, 0.003);
}

/* The programs as OpenGL ES 3.1 has them, in a process of its own, for Mesa has
 * to be told before its first context. */
static void
test_es (void)
{
	if (!g_test_subprocess ())
	{
		/* a child that skips counts as one that failed: so it is asked here */
		if (card == NULL)
		{
			g_test_skip ("no graphics card with compute");
			return;
		}
		g_setenv ("MESA_GL_VERSION_OVERRIDE", "3.3", TRUE);
		g_setenv ("MESA_GLES_VERSION_OVERRIDE", "3.1", TRUE);
		g_test_trap_subprocess (NULL, 0, G_TEST_SUBPROCESS_INHERIT_STDERR);
		g_unsetenv ("MESA_GL_VERSION_OVERRIDE");
		g_unsetenv ("MESA_GLES_VERSION_OVERRIDE");
		g_test_trap_assert_passed ();
		return;
	}
	if (card == NULL || !lrg_gpu_compute_get_version (card, NULL, NULL))
	{
		g_print ("# this driver has only desktop OpenGL\n");
		return;
	}
	test_slide (GINT_TO_POINTER (1));
	test_handover (GINT_TO_POINTER (1));
	test_open (GINT_TO_POINTER (1));
	test_fast (GINT_TO_POINTER (1));
	/* thick */
	{
		const gfloat lo[3] = { 0.05f, 0.0f, 0.05f };
		const gfloat hi[3] = { 0.1f, 0.08f, 0.1f };
		gdouble      high[2];
		guint        i;

		for (i = 0; i < 2; i++)
		{
			g_autoptr(LrgLiquidParticles) p = new_box ("honey", 0.15f, 0.1f, 0.15f, 0.01f, 5000, GUINT_TO_POINTER (i));

			lrg_liquid_particles_add_box (p, 0, lo, hi, NULL);
			run (p, 0.3, 1.0 / 60.0);
			high[i] = mean_of (p, 1, -1);
		}
		g_test_message ("honey stands %.4f m high, on the processor %.4f", high[1], high[0]);
		g_assert_cmpfloat_with_epsilon (high[1], high[0], 0.001);
	}
}

int
main (int   argc,
      char *argv[])
{
	static const struct { const gchar *name; GTestDataFunc func; } both[] = {
		{ "rest", test_rest }, { "column", test_column }, { "wave", test_wave }, { "slide", test_slide }, { "thrown", test_thrown }, { "cup", test_cup }, { "honey", test_honey }, { "oil", test_oil },
		{ "drop", test_drop }, { "handover", test_handover },
		{ "crate/light", test_crate_light }, { "crate/wood", test_crate_wood }, { "crate/stone", test_crate_stone },
		{ "push", test_push }, { "wind", test_wind }, { "open", test_open },
		{ "thin", test_thin }, { "full", test_full }, { "harbour", test_harbour },
		{ "fast", test_fast }, { "hit", test_hit }
	};
	guint i;

	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", FALSE);
	g_test_init (&argc, &argv, NULL);
	for (i = 0; i < G_N_ELEMENTS (both); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/liquid/particles/%s", both[i].name);

		g_test_add_data_func (path, NULL, both[i].func);
	}
	g_test_add_func ("/liquid/particles/mesh", test_mesh);
	g_test_add_func ("/liquid/particles/es", test_es);
	card = lrg_gpu_compute_new_windowless (NULL);
	if (card != NULL)
		g_test_add_data_func ("/liquid/particles/card/many", GINT_TO_POINTER (1), test_many);
	/* software takes minutes for all of them */
	for (i = 0; card != NULL && i < G_N_ELEMENTS (both); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/liquid/particles/card/%s", both[i].name);

		if (!lrg_gpu_compute_is_software (card) || both[i].func == test_handover || both[i].func == test_slide || both[i].func == test_open || both[i].func == test_fast || both[i].func == test_hit)
			g_test_add_data_func (path, GINT_TO_POINTER (1), both[i].func);
	}
	i = (guint) g_test_run ();
	g_clear_object (&card);
	return (int) i;
}
