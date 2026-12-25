/* test-liquid-thick.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Thick liquids, from syrup to what has nearly set, against flows that are
 * known, on the processor and, where there is one, on the graphics card.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define G (9.81)

static LrgGpuCompute *card;

/* Honey with another viscosity, that stays what it is when it is warm. */
static LrgLiquid *
new_thick (gfloat viscosity)
{
	LrgLiquid *l = lrg_liquid_new_preset ("honey");

	l->viscosity = viscosity;
	l->viscosity_b = 0.0f;
	return l;
}

static LrgLiquidParticles *
new_box (const LrgLiquid *liquid,
         gfloat           x,
         gfloat           y,
         gfloat           z,
         gfloat           cell,
         guint            max,
         gconstpointer    gpu)
{
	const gfloat        min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat        size[3] = { x, y, z };
	g_autoptr(GError)   error = NULL;
	LrgLiquidParticles *p;

	p = lrg_liquid_particles_new (liquid, min, size, cell, max, gpu != NULL ? LRG_AIR_BACKEND_GPU : LRG_AIR_BACKEND_CPU,
	                              gpu != NULL ? card : NULL, &error);
	g_assert_no_error (error);
	return p;
}

/* How fast what is between two heights goes down, of one liquid or all. */
static gdouble
sinks (LrgLiquidParticles *p,
       gint                kind,
       gfloat              low,
       gfloat              high)
{
	guint         n;
	const gfloat *q = lrg_liquid_particles_read (p, &n);
	gdouble       sum = 0.0;
	guint         m = 0;
	guint         i;

	for (i = 0; i < n; i += 8)
		if ((kind < 0 || (gint) q[i + 3] == kind) && q[i + 1] >= low && q[i + 1] <= high)
		{
			sum -= q[i + 5];
			m++;
		}
	return sum / MAX (m, 1);
}

/* A film of 2 cm down a wall 4 cm wide between two others: half of what a
 * square pipe carries (Shah and London 1978: the mean speed is 0.035144 a2 g /
 * nu).  From 1 to 100000 Pa s, with the gravity that makes it as fast as is
 * asked for. */
static void
test_film (gconstpointer gpu)
{
	static const struct { gfloat viscosity; gdouble frame; gdouble speed; } rows[] = {
		{ 1.0f, 1.0 / 60.0, 1e-2 }, { 21.3f, 1.0 / 60.0, 1e-2 }, { 1000.0f, 1.0 / 60.0, 1e-3 }, { 100000.0f, 1.0 / 60.0, 1e-5 },
		{ 21.3f, 0.002, 1e-2 }, { 21.3f, 0.05, 1e-2 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgLiquid)          thick = new_thick (rows[i].viscosity);
		g_autoptr(LrgLiquidParticles) p = NULL;
		const gdouble                 nu = thick->viscosity / thick->density;
		const gfloat                  pull[3] = { 0.0f, (gfloat) (-rows[i].speed * nu / (0.035144 * 0.04 * 0.04)), 0.0f };
		/* three times as long as friction needs to cross it */
		const guint                   frames = (guint) ceil (MAX (3.0 * 0.4 * 0.02 * 0.02 / nu, 8.0 * rows[i].frame) / rows[i].frame);
		guint                         k;

		thick->surface_tension = 0.0f;
		p = new_box (thick, 0.04f, 0.30f, 0.04f, 0.004f, 60000, gpu);
		lrg_liquid_particles_set_gravity (p, pull);
		/* what is not a tolerance changes nothing, and a finer one little */
		lrg_liquid_particles_set_tolerance (p, NAN);
		if (i == 4)
			lrg_liquid_particles_set_tolerance (p, 0.001f);
		lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0.05f, 0 }, (const gfloat[3]) { 0.02f, 0.27f, 0.04f }, NULL);
		for (k = 0; k < frames; k++)
			lrg_liquid_particles_advance (p, (gfloat) rows[i].frame);
		physics_check ("thick", physics_words ("Film of %g Pa s down a wall, steps of %.0f ms", (gdouble) rows[i].viscosity, rows[i].frame * 1e3),
		               "Shah and London 1978", "µm/s", rows[i].speed * 1e6, sinks (p, -1, 0.12f, 0.20f) * 1e6,
		               0.1 * rows[i].speed * 1e6);
	}
}

/* A drop, as thick as the liquid it sinks in, in a pipe: Hadamard's speed
 * (1911), slowed by the wall as Haberman and Sayre have it (1958). */
static void
test_drop (gconstpointer gpu)
{
	static const gfloat rows[] = { 1000.0f, 10.0f, 100000.0f };
	guint               i;

	/* a second or two each on the card */
	for (i = 0; i < (gpu != NULL ? 3 : 1); i++)
	{
		const gfloat                  cell = 0.004f;
		const gfloat                  middle[3] = { 0.072f, 0.15f, 0.072f };
		g_autoptr(LrgLiquid)          light = new_thick (rows[i]);
		g_autoptr(LrgLiquid)          heavy = new_thick (rows[i]);
		g_autoptr(LrgLiquidParticles) p = NULL;
		g_autoptr(LrgPhysicsShape)    pipe = lrg_physics_shape_new_cup (0.06f, 0.33f, 0.012f);
		gfloat                        m[16];
		gdouble                       a;
		gdouble                       want;
		gdouble                       by;
		gint                          x;
		gint                          y;
		gint                          z;
		guint                         k;

		/* two that do not mix, without tension */
		heavy->density += 1000.0f;
		heavy->family = LRG_LIQUID_FAMILY_METAL;
		heavy->surface_tension = light->surface_tension = 0.0f;
		p = new_box (light, 0.144f, 0.32f, 0.144f, cell, 500000, gpu);
		g_assert_cmpuint (lrg_liquid_particles_add_liquid (p, heavy), ==, 1);
		lrg_math3d_identity (m);
		m[12] = m[14] = 0.072f;
		m[13] = 0.004f;
		g_assert_cmpuint (lrg_liquid_particles_add_collider (p, pipe, m), ==, 0);
		a = lrg_liquid_particles_add_ball (p, 1, middle, 0.012f, NULL) * lrg_liquid_particles_get_particle_volume (p);
		a = cbrt (0.75 * a / G_PI);
		for (z = 0; z < 72; z++)
			for (y = 0; y < 148; y++)
				for (x = 0; x < 72; x++)
				{
					const gfloat half = 0.5f * cell;
					const gfloat min[3] = { (gfloat) x * half, (gfloat) y * half, (gfloat) z * half };
					const gfloat max[3] = { min[0] + half, min[1] + half, min[2] + half };
					gfloat       d[3];
					gfloat       r2 = 0.0f;

					for (k = 0; k < 3; k++)
					{
						d[k] = min[k] + 0.5f * half - middle[k];
						r2 += d[k] * d[k];
					}
					if (d[0] * d[0] + d[2] * d[2] < 0.06f * 0.06f && r2 >= 0.012f * 0.012f)
						lrg_liquid_particles_add_box (p, 0, min, max, NULL);
				}
		by = a / 0.06;
		want = 2.0 / 9.0 * 1000.0 * G * a * a / rows[i] * 6.0 / 5.0 * (1.0 - 0.7017 * 2.5 * by + 2.0865 * 0.5 * pow (by, 3.0) - 0.5689 * 1.5 * pow (by, 5.0));
		for (k = 0; k < 24; k++)
			lrg_liquid_particles_advance (p, 0.01f);
		physics_check ("thick", physics_words ("Drop of 24 mm in a pipe of 12 cm, both %g Pa s", (gdouble) rows[i]), "Haberman and Sayre 1958", "µm/s",
		               want * 1e6, sinks (p, 1, 0.0f, 1.0f) * 1e6, 0.12 * want * 1e6);
	}
}

/* A thread that falls on a floor stands straight while it is short, and winds
 * up when it is longer than 7.7 diameters (Cruickshank and Munson 1981; Tchavdarov,
 * Yarin and Radev 1993: 7.663). */
static void
test_coil (gconstpointer gpu)
{
	static const struct { gfloat height; gboolean winds; } rows[] = { { 2.5f, FALSE }, { 14.0f, TRUE } };
	guint i;

	/* the long one takes the processor a minute */
	for (i = 0; i < (gpu != NULL ? 2 : 1); i++)
	{
		const gfloat                  cell = 0.002f;
		const gfloat                  radius = 0.005f;
		const gfloat                  height = rows[i].height * 2.0f * radius;
		const gfloat                  mouth[3] = { 0.0403f, height, 0.04f };
		const gfloat                  down[3] = { 0.0f, -0.05f, 0.0f };
		g_autoptr(LrgLiquid)          thick = new_thick (100.0f);
		g_autoptr(LrgLiquidParticles) p = new_box (thick, 0.08f, height + 0.01f, 0.08f, cell, 60000, gpu);
		gdouble                       far = 0.0;
		gdouble                       turns = 0.0;
		gdouble                       last = 0.0;
		guint                         frame;

		lrg_liquid_particles_add_jet (p, 0, mouth, down, radius);
		for (frame = 0; frame < (rows[i].winds ? 210 : 90); frame++)
		{
			lrg_liquid_particles_advance (p, 1.0f / 60.0f);
			if (frame % 3 == 2 && frame > 30)
			{
				guint         n;
				const gfloat *q = lrg_liquid_particles_read (p, &n);
				gdouble       at[2] = { 0.0, 0.0 };
				/* it winds near the heap; what must stand is looked at in the middle */
				const gdouble up = rows[i].winds ? 0.25 * height : 0.5 * height;
				guint         m = 0;
				guint         k;

				/* the thread at half its height */
				for (k = 0; k < n; k += 8)
					if (fabs (q[k + 1] - up) < cell)
					{
						at[0] += q[k];
						at[1] += q[k + 2];
						m++;
					}
				if (m > 0)
				{
					const gdouble angle = atan2 (at[1] / m - 0.04, at[0] / m - 0.0403);

					far = MAX (far, hypot (at[0] / m - 0.0403, at[1] / m - 0.04));
					turns += remainder (angle - last, 2.0 * G_PI) / (2.0 * G_PI);
					last = angle;
				}
			}
		}
		g_test_message ("a thread %.1f diameters high goes %.1f mm to the side, its radius is %.0f, and %.1f times round", (gdouble) rows[i].height, far * 1e3,
		                radius * 1e3, fabs (turns));
		if (rows[i].winds)
		{
			/* round and round, not off to one side */
			g_assert_cmpfloat (fabs (turns), >, 2.0);
			g_assert_cmpfloat (far, >, 0.8 * radius);
			g_assert_cmpfloat (far, <, 4.0 * radius);
		}
		else
			g_assert_cmpfloat (far, <, 0.15 * radius);
		/* and nothing of it is lost: 8 particles fill a cell */
		g_assert_cmpfloat_with_epsilon (lrg_liquid_particles_get_count (p) * lrg_liquid_particles_get_particle_volume (p),
		                                G_PI * radius * radius * 0.05 * frame / 60.0, 1e-8);
	}
}

/* A thread is one piece from its first drop on: between the mouth and its end
 * there is no height without liquid. */
static void
test_whole (gconstpointer gpu)
{
	const gfloat                  mouth[3] = { 0.03f, 0.11f, 0.03f };
	const gfloat                  down[3] = { 0.0f, -0.06f, 0.0f };
	g_autoptr(LrgLiquid)          honey = lrg_liquid_new_preset ("honey");
	g_autoptr(LrgLiquidParticles) p = new_box (honey, 0.06f, 0.12f, 0.06f, 0.002f, 20000, gpu);
	guint                         slices[60] = { 0 };
	gfloat                        low = 1.0f;
	const gfloat                 *q;
	guint                         n;
	guint                         k;

	lrg_liquid_particles_add_jet (p, 0, mouth, down, 0.005f);
	for (k = 0; k < 28; k++)
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
	q = lrg_liquid_particles_read (p, &n);
	for (k = 0; k < n; k += 8)
	{
		low = MIN (low, q[k + 1]);
		slices[CLAMP ((gint) (q[k + 1] / 0.002f), 0, 59)]++;
	}
	/* it hangs in the air, and what fell by itself would be 10 cm down */
	g_assert_cmpfloat (low, >, 0.02f);
	g_assert_cmpfloat (low, <, 0.09f);
	for (k = (guint) (low / 0.002f); k < 54; k++)
		g_assert_cmpuint (slices[k], >, 0);
}

/* A cylinder of something that stands 30 Pa slumps until its own weight no
 * longer moves it: Roussel and Coussot (2005) have the radius and the profile, a
 * parabola lying on its side. */
static void
test_stands (gconstpointer gpu)
{
	const gfloat                  cell = 0.005f;
	const gfloat                  middle = 0.11f;
	const gdouble                 yield = 30.0;
	g_autoptr(LrgLiquid)          paste = lrg_liquid_new_preset ("chocolate");
	g_autoptr(LrgLiquidParticles) p = NULL;
	const gfloat                 *q;
	gdouble                       volume;
	gdouble                       rise;
	gdouble                       radius;
	gdouble                       out = 0.0;
	gdouble                       height = 0.0;
	gdouble                       fast = 0.0;
	guint                         m = 0;
	guint                         n;
	guint                         i;
	guint                         k;

	paste->yield_stress = (gfloat) yield;
	paste->viscosity = 0.5f;
	paste->surface_tension = 0.0f;
	p = new_box (paste, 2.0f * middle, 0.07f, 2.0f * middle, cell, 40000, gpu);
	for (k = 0; k < 88; k++)
		for (i = 0; i < 88; i++)
		{
			const gfloat min[3] = { (gfloat) i * 0.5f * cell, 0.0f, (gfloat) k * 0.5f * cell };
			const gfloat max[3] = { min[0] + 0.5f * cell, 0.05f, min[2] + 0.5f * cell };

			if (hypotf (min[0] + 0.25f * cell - middle, min[2] + 0.25f * cell - middle) < 0.05f)
				lrg_liquid_particles_add_box (p, 0, min, max, NULL);
		}
	for (k = 0; k < 60; k++)
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
	q = lrg_liquid_particles_read (p, &n);
	for (k = 0; k < n; k += 8)
	{
		const gdouble r = hypot (q[k] - middle, q[k + 2] - middle);

		out += r * r * 8.0 / n;
		fast = MAX (fast, sqrt (q[k + 4] * q[k + 4] + q[k + 5] * q[k + 5] + q[k + 6] * q[k + 6]));
		if (r < 3.0 * cell)
		{
			height += 2.0 * q[k + 1];
			m++;
		}
	}
	volume = lrg_liquid_particles_get_count (p) * lrg_liquid_particles_get_particle_volume (p);
	rise = sqrt (2.0 * yield / (paste->density * G));
	radius = pow (15.0 * volume / (8.0 * G_PI * rise), 0.4);
	/* the mean of r2 of that profile is 8/21 of the radius' square */
	physics_check ("thick", "400 ml of a paste of 30 Pa come to rest, radius", "Roussel and Coussot 2005", "mm", radius * 1e3,
	               sqrt (out * 21.0 / 8.0) * 1e3, 0.1 * radius * 1e3);
	physics_check ("thick", "and height in the middle", "Roussel and Coussot 2005", "mm", rise * sqrt (radius) * 1e3, height / MAX (m, 1) * 1e3,
	               0.12 * rise * sqrt (radius) * 1e3);
	g_assert_cmpfloat (fast, <, 0.002);
}

/* What has set stays where it is, whichever way is down; and numbers that are
 * too large for the equations are as hard as it gets, no more. */
static void
test_hard (gconstpointer gpu)
{
	static const gfloat rows[] = { 1e6f, 1e10f };
	guint               i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgLiquid)          hard = new_thick (rows[i]);
		g_autoptr(LrgLiquidParticles) p = new_box (hard, 0.04f, 0.04f, 0.04f, 0.005f, 5000, gpu);
		gdouble                       x = 0.0;
		const gfloat                 *q;
		guint                         n;
		guint                         k;

		lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0, 0 }, (const gfloat[3]) { 0.04f, 0.02f, 0.04f }, NULL);
		lrg_liquid_particles_set_gravity (p, (const gfloat[3]) { 9.81f, 0, 0 });
		for (k = 0; k < 180; k++)
			lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		q = lrg_liquid_particles_read (p, &n);
		for (k = 0; k < n; k += 8)
		{
			x += q[k] * 8.0 / n;
			g_assert_cmpfloat (fabsf (q[k + 4]), <, 0.001f);
		}
		g_assert_cmpfloat_with_epsilon (x, 0.02, 0.0002);
	}
}

/* Thick liquid that falls as a lump falls like one: friction inside of it does
 * not hold it, and it keeps turning. */
static void
test_free (gconstpointer gpu)
{
	g_autoptr(LrgLiquid)          thick = new_thick (1000.0f);
	g_autoptr(LrgLiquidParticles) p = new_box (thick, 0.08f, 0.60f, 0.08f, 0.005f, 20000, gpu);
	const gfloat                  middle[3] = { 0.04f, 0.55f, 0.04f };
	guint                         k;

	lrg_liquid_particles_add_ball (p, 0, middle, 0.025f, NULL);
	for (k = 0; k < 18; k++)
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
	physics_check ("thick", "A lump of 1000 Pa s after 0.3 s of falling", "Galilei", "m/s", G * 0.3, sinks (p, -1, 0.0f, 1.0f), 0.01 * G * 0.3);
}

/* A lump that is thrown keeps going while somebody turns the ship around it, so
 * that nothing is known of the pressure in any step, and while more is added. */
static void
test_thrown (gconstpointer gpu)
{
	g_autoptr(LrgLiquid)          thick = new_thick (100.0f);
	g_autoptr(LrgLiquidParticles) p = new_box (thick, 0.08f, 0.60f, 0.08f, 0.005f, 20000, gpu);
	const gfloat                  middle[3] = { 0.04f, 0.10f, 0.04f };
	const gfloat                  other[3] = { 0.04f, 0.55f, 0.04f };
	const gfloat                  up[3] = { 0.0f, 1.0f, 0.0f };
	guint                         k;

	lrg_liquid_particles_add_ball (p, 0, middle, 0.025f, up);
	for (k = 0; k < 18; k++)
	{
		const gfloat pull[3] = { k & 1 ? 1e-4f : -1e-4f, -1.0f, 0.0f };

		lrg_liquid_particles_set_gravity (p, pull);
		if (k == 9)
			lrg_liquid_particles_add_ball (p, 0, other, 0.01f, NULL);
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
	}
	physics_check ("thick", "One thrown up at 1 m/s where 1 m/s2 pulls it down, after 0.3 s", "Galilei", "m/s", 0.7, -sinks (p, -1, 0.0f, 0.45f), 0.02);
}

/* Hot lava is shot at lava that has set, in a box so small and in steps so long
 * that it goes eight cells at once: what comes back is no faster than what
 * came, and whatever heat is taken nothing gets colder than nothing. */
static void
test_shot (gconstpointer gpu)
{
	const gfloat                  mouth[3] = { 0.004f, 0.013f, 0.008f };
	const gfloat                  way[3] = { 0.3f, -1.0f, 0.2f };
	const gfloat                  middle[3] = { 0.008f, 0.004f, 0.008f };
	g_autoptr(LrgLiquid)          lava = lrg_liquid_new_preset ("lava");
	g_autoptr(LrgLiquid)          oil = lrg_liquid_new_preset ("oil");
	g_autoptr(LrgLiquidParticles) p = new_box (lava, 0.016f, 0.016f, 0.016f, 0.001f, 20000, gpu);
	LrgLiquidTotals               totals;
	guint                         n;
	guint                         i;
	guint                         k;

	lrg_liquid_particles_add_liquid (p, oil);
	lrg_liquid_particles_set_added (p, 400.0f, NULL);
	lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0, 0 }, (const gfloat[3]) { 0.016f, 0.005f, 0.016f }, NULL);
	lrg_liquid_particles_give_heat (p, middle, 0.02f, -1e6);
	lrg_liquid_particles_set_added (p, 1480.0f, NULL);
	lrg_liquid_particles_add_jet (p, 0, mouth, way, 0.0015f);
	for (k = 0; k < 30; k++)
	{
		const gfloat *q;

		lrg_liquid_particles_advance (p, k % 3 == 0 ? 0.0635f : k % 3 == 1 ? 0.008f : 0.3f);
		q = lrg_liquid_particles_read (p, &n);
		for (i = 0; i < n; i += 8)
			g_assert_cmpfloat (hypotf (hypotf (q[i + 4], q[i + 5]), q[i + 6]), <, 20.0f);
		g_assert_true (lrg_liquid_particles_get_totals (p, &totals));
		g_assert_cmpfloat (totals.temperature, >=, 0.0);
		g_assert_cmpfloat (totals.temperature, <, 1500.0);
	}
}

int
main (int   argc,
      char *argv[])
{
	static const struct { const gchar *name; GTestDataFunc func; } both[] = {
		{ "film", test_film }, { "drop", test_drop }, { "coil", test_coil }, { "whole", test_whole }, { "stands", test_stands },
		{ "hard", test_hard }, { "shot", test_shot }, { "free", test_free }, { "thrown", test_thrown }
	};
	guint i;

	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", FALSE);
	g_test_init (&argc, &argv, NULL);
	for (i = 0; i < G_N_ELEMENTS (both); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/liquid/thick/%s", both[i].name);

		g_test_add_data_func (path, NULL, both[i].func);
	}
	card = lrg_gpu_compute_new_windowless (NULL);
	/* software takes minutes for all of them */
	for (i = 0; card != NULL && i < G_N_ELEMENTS (both); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/liquid/thick/card/%s", both[i].name);

		if (!lrg_gpu_compute_is_software (card) || both[i].func == test_free || both[i].func == test_thrown || both[i].func == test_whole)
			g_test_add_data_func (path, GINT_TO_POINTER (1), both[i].func);
	}
	i = (guint) g_test_run ();
	g_clear_object (&card);
	return (int) i;
}
