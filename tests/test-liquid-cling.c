/* test-liquid-cling.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Liquid that wets what is solid, on the processor and on the graphics card: how
 * a drop lies, how high a puddle is, how far water climbs between plates, how much
 * hangs under a ceiling, and what an edge holds on a slope.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

static LrgGpuCompute *card;

static LrgLiquidParticles *
new_box (const gfloat  *min,
         const gfloat  *size,
         gfloat         cell,
         gfloat         gravity,
         gconstpointer  gpu)
{
	const gfloat        g[3] = { 0.0f, -gravity, 0.0f };
	g_autoptr(GError)   error = NULL;
	LrgLiquidParticles *p = lrg_liquid_particles_new (NULL, min, size, cell, 200000, gpu != NULL ? LRG_AIR_BACKEND_GPU : LRG_AIR_BACKEND_CPU,
	                                                  gpu != NULL ? card : NULL, &error);

	g_assert_no_error (error);
	lrg_liquid_particles_set_gravity (p, g);
	lrg_liquid_particles_set_quality (p, 40, 16);
	return p;
}

static void
run (LrgLiquidParticles *p,
     gdouble             seconds)
{
	guint n = (guint) (seconds * 60.0 + 0.5);

	while (n-- > 0)
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
}

/* How a drop lies: over its middle, and the circle it covers. */
static void
measure (LrgLiquidParticles *p,
         gdouble             low,
         gdouble            *out_height,
         gdouble            *out_radius,
         gdouble            *out_x)
{
	guint         n;
	const gfloat *q = lrg_liquid_particles_read (p, &n);
	const gdouble cell = lrg_liquid_particles_get_cell_size (p);
	gdouble       x = 0.0;
	gdouble       z = 0.0;
	gdouble       sum = 0.0;
	guint         m = 0;
	guint         i;

	*out_height = 0.0;
	for (i = 0; i < n; i += 8)
	{
		x += q[i] * 8.0 / n;
		z += q[i + 2] * 8.0 / n;
	}
	for (i = 0; i < n; i += 8)
	{
		const gdouble d = hypot (q[i] - x, q[i + 2] - z);

		if (d < 1.5 * cell)
			*out_height = MAX (*out_height, q[i + 1] - low + 0.25 * cell);
		if (q[i + 1] < low + cell)
		{
			sum += d * d;
			m++;
		}
	}
	/* a disc has half the square of its radius as the mean of the squares */
	*out_radius = sqrt (2.0 * sum / MAX (m, 1));
	if (out_x != NULL)
		*out_x = x;
}

/* A ball of water that is put on a floor, without weight: a piece of a ball. */
static void
lie (gdouble       angle,
     gconstpointer gpu)
{
	const gfloat                  r = 0.007f;
	const gfloat                  min[3] = { -0.026f, 0.0f, -0.026f };
	const gfloat                  size[3] = { 0.052f, 0.018f, 0.052f };
	const gfloat                  at[3] = { 0.0f, 0.8f * r, 0.0f };
	g_autoptr(LrgLiquidParticles) p = new_box (min, size, 0.001f, 0.0f, gpu);
	gdouble                       want[2];
	gdouble                       height = 0.0;
	gdouble                       radius = 0.0;
	gdouble                       volume;
	guint                         i;

	lrg_liquid_particles_set_wetting (p, G_MAXUINT, angle, angle);
	volume = lrg_liquid_particles_add_ball (p, 0, at, r, NULL) * lrg_liquid_particles_get_particle_volume (p);
	lrg_sessile_get_shape (volume, angle, 1e3, &want[0], &want[1]);
	run (p, 1.4);
	for (i = 0; i < 12; i++)
	{
		gdouble h;
		gdouble b;

		run (p, 0.05);
		measure (p, 0.0, &h, &b, NULL);
		height += h / 12.0;
		radius += b / 12.0;
	}
	physics_check ("cling", physics_words ("Height of a drop that wets at %.0f degrees, no weight", angle), "a piece of a ball, Young 1805", "mm", want[1] * 1e3,
	               height * 1e3, 0.12 * want[1] * 1e3);
	physics_check ("cling", physics_words ("Radius of what it covers, %.0f degrees", angle), "a piece of a ball, Young 1805", "mm", want[0] * 1e3, radius * 1e3,
	               0.12 * want[0] * 1e3);
}

static void
test_flat (gconstpointer gpu)
{
	lie (45.0, gpu);
}

static void
test_sixty (gconstpointer gpu)
{
	lie (60.0, gpu);
}

static void
test_round (gconstpointer gpu)
{
	lie (120.0, gpu);
}

/* A puddle is as high as its angle lets it, however much there is. */
static void
test_puddle (gconstpointer gpu)
{
	static const gdouble angles[2] = { 60.0, 110.0 };
	guint                i;

	for (i = 0; i < 2; i++)
	{
		const gfloat                  min[3] = { -0.022f, 0.0f, -0.022f };
		const gfloat                  size[3] = { 0.044f, 0.009f, 0.044f };
		const gfloat                  lo[3] = { -0.008f, 0.0f, -0.008f };
		const gfloat                  hi[3] = { 0.008f, 0.005f, 0.008f };
		g_autoptr(LrgLiquidParticles) p = new_box (min, size, 0.0006f, 9.81f, gpu);
		gdouble                       want;
		gdouble                       height;
		gdouble                       radius;
		gdouble                       mean = 0.0;
		gdouble                       volume;
		guint                         k;

		lrg_liquid_particles_set_wetting (p, G_MAXUINT, angles[i], angles[i]);
		volume = lrg_liquid_particles_add_box (p, 0, lo, hi, NULL) * lrg_liquid_particles_get_particle_volume (p);
		lrg_sessile_get_shape (volume, angles[i], 0.002727, NULL, &want);
		run (p, 0.5);
		for (k = 0; k < 8; k++)
		{
			run (p, 0.04);
			measure (p, 0.0, &height, &radius, NULL);
			mean += height / 8.0;
		}
		physics_check ("cling", physics_words ("Height of a puddle of 1.3 ml that wets at %.0f degrees", angles[i]), "Young and Laplace", "mm", want * 1e3,
		               mean * 1e3, 0.14 * want * 1e3);
	}
}

/* Water climbs between two plates: h = 2 sigma cos (theta) / (rho g w). */
static void
test_climb (gconstpointer gpu)
{
	const gdouble                 gap = 0.005;
	const gfloat                  min[3] = { -0.0185f, 0.0f, -0.0015f };
	const gfloat                  size[3] = { 0.037f, 0.016f, 0.003f };
	const gfloat                  hi[3] = { 0.0185f, 0.005f, 0.0015f };
	g_autoptr(LrgLiquidParticles) p = new_box (min, size, 0.0005f, 9.81f, gpu);
	g_autoptr(LrgPhysicsShape)    plate = lrg_physics_shape_new_box (0.00125f, 0.0060f, 0.003f);
	gdouble                       in = 0.0;
	gdouble                       out = 0.0;
	gfloat                        m[16];
	guint                         k;

	/* two plates 5 mm apart that do not reach the floor, in a trough whose
	 * other walls are wetted at a right angle */
	lrg_liquid_particles_set_wetting (p, G_MAXUINT, 90.0, 90.0);
	for (k = 0; k < 2; k++)
	{
		guint number;

		lrg_math3d_identity (m);
		m[12] = k == 0 ? -0.00375f : 0.00375f;
		m[13] = 0.0085f;
		number = lrg_liquid_particles_add_collider (p, plate, m);
		g_assert_cmpuint (number, !=, G_MAXUINT);
		lrg_liquid_particles_set_wetting (p, number, 45.0, 45.0);
	}
	lrg_liquid_particles_add_box (p, 0, min, hi, NULL);
	run (p, 0.8);
	for (k = 0; k < 10; k++)
	{
		guint         n;
		const gfloat *q;
		gdouble       v[2] = { 0.0, 0.0 };
		guint         i;

		run (p, 0.03);
		q = lrg_liquid_particles_read (p, &n);
		/* how much stands over each: between the plates, and well beside */
		for (i = 0; i < n; i += 8)
			if (fabsf (q[i]) < 0.002f)
				v[0] += 1.0;
			else if (fabsf (q[i]) > 0.0125f && fabsf (q[i]) < 0.0175f)
				v[1] += 1.0;
		in += v[0] * lrg_liquid_particles_get_particle_volume (p) / (0.004 * 0.003) / 10.0;
		out += v[1] * lrg_liquid_particles_get_particle_volume (p) / (0.010 * 0.003) / 10.0;
	}
	g_test_message ("%.2f mm between the plates, %.2f beside", in * 1e3, out * 1e3);
	/* Outside, the plates' other sides draw it up as well: two capillary
	 * lengths away an eighth of that is left; and the last fifth of the gap
	 * beside the plates, where it stands highest, is not counted.  Both by
	 * Young and Laplace make 0.12 and 0.07 mm less than Jurin's mean */
	physics_check ("cling", "Water climbs between plates 5 mm apart that it wets at 45 degrees", "Jurin 1718", "mm",
	               1e3 * 2.0 * 0.0728 * cos (0.25 * G_PI) / (998.2 * 9.81 * gap), (in - out + 0.00019) * 1e3, 0.45);
}

/* Under a ceiling a drop hangs that is small enough, and a larger one falls. */
static void
test_hang (gconstpointer gpu)
{
	const gdouble most = lrg_sessile_get_most_hanging (60.0, 0.002727);
	guint         i;

	for (i = 0; i < 2; i++)
	{
		const gfloat                  min[3] = { -0.011f, 0.0f, -0.011f };
		const gfloat                  size[3] = { 0.022f, 0.022f, 0.022f };
		const gfloat                  r = cbrtf ((gfloat) (0.75 / G_PI * most * (i == 0 ? 0.55 : 1.7)));
		const gfloat                  at[3] = { 0.0f, 0.022f - 0.75f * r, 0.0f };
		const gfloat                  none[3] = { 0.0f, 0.0f, 0.0f };
		g_autoptr(LrgLiquidParticles) p = new_box (min, size, 0.0006f, 9.81f, gpu);
		guint                         n;
		const gfloat                 *q;
		guint                         fell = 0;
		guint                         k;

		lrg_liquid_particles_set_wetting (p, G_MAXUINT, 60.0, 60.0);
		lrg_liquid_particles_add_ball (p, 0, at, r, NULL);
		/* first without weight, until it has taken hold; then more and more */
		lrg_liquid_particles_set_gravity (p, none);
		run (p, 0.4);
		for (k = 0; k < 60; k++)
		{
			const gfloat g[3] = { 0.0f, -9.81f * (gfloat) (k + 1) / 60.0f, 0.0f };

			lrg_liquid_particles_set_gravity (p, g);
			lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		}
		run (p, 0.8);
		q = lrg_liquid_particles_read (p, &n);
		for (k = 0; k < n; k += 8)
			fell += q[k + 1] < 0.010f;
		g_test_message ("%.0f ul, %.2f of the most that hangs: %.0f %% fell", lrg_liquid_particles_get_count (p) * lrg_liquid_particles_get_particle_volume (p) * 1e9,
		                i == 0 ? 0.55 : 1.7, fell * 800.0 / n);
		if (i == 0)
			g_assert_cmpfloat (fell * 8.0 / n, <, 0.03);
		else
			/* Tate: a part of it stays */
			g_assert_cmpfloat (fell * 8.0 / n, >, 0.4);
	}
}

/* An edge holds a drop on a slope as long as the difference of its two angles
 * bears its weight. */
static void
test_slope (gconstpointer gpu)
{
	const gdouble volume = 60e-9;
	gdouble       radius;
	gdouble       limit;
	guint         i;

	lrg_sessile_get_shape (volume, 80.0, 0.002727, &radius, NULL);
	limit = asin (lrg_sessile_get_grip (0.0728, 2.0 * radius, 60.0, 100.0) / (998.2 * 9.81 * volume)) * 180.0 / G_PI;
	for (i = 0; i < 2; i++)
	{
		const gdouble                 slope = limit * (i == 0 ? 0.3 : 1.35) * G_PI / 180.0;
		const gfloat                  min[3] = { -0.008f, 0.0f, -0.008f };
		const gfloat                  size[3] = { 0.034f, 0.008f, 0.016f };
		const gfloat                  at[3] = { 0.0f, 0.0024f, 0.0f };
		const gfloat                  g[3] = { (gfloat) (9.81 * sin (slope)), (gfloat) (-9.81 * cos (slope)), 0.0f };
		g_autoptr(LrgLiquidParticles) p = new_box (min, size, 0.0005f, 9.81f, gpu);
		gdouble                       h;
		gdouble                       r;
		gdouble                       x[2];

		lrg_liquid_particles_set_wetting (p, G_MAXUINT, 100.0, 60.0);
		lrg_liquid_particles_add_ball (p, 0, at, 0.00243f, NULL);
		run (p, 1.0);
		measure (p, 0.0, &h, &r, &x[0]);
		lrg_liquid_particles_set_gravity (p, g);
		run (p, 1.0);
		measure (p, 0.0, &h, &r, &x[1]);
		g_test_message ("at %.1f degrees (Furmidge: holds to %.1f) it goes %.2f mm in a second", slope * 180.0 / G_PI, limit, (x[1] - x[0]) * 1e3);
		if (i == 0)
			g_assert_cmpfloat (x[1] - x[0], <, 0.0007);
		else
			g_assert_cmpfloat (x[1] - x[0], >, 0.006);
	}
}

/* What hangs under a plate goes along with it. */
/* How far a drop goes with the plate it hangs from, m. */
static gdouble
carry (gconstpointer gpu)
{
	const gfloat                  min[3] = { -0.015f, 0.0f, -0.015f };
	const gfloat                  size[3] = { 0.050f, 0.024f, 0.030f };
	const gfloat                  at[3] = { 0.0f, 0.0165f, 0.0f };
	g_autoptr(LrgLiquidParticles) p = new_box (min, size, 0.0008f, 9.81f, gpu);
	g_autoptr(LrgPhysicsShape)    plate = lrg_physics_shape_new_box (0.010f, 0.0016f, 0.010f);
	gfloat                        m[16];
	gdouble                       h;
	gdouble                       r;
	gdouble                       x;
	guint                         number;
	guint                         k;
	guint                         n;
	const gfloat                 *q;
	guint                         low = 0;

	lrg_math3d_identity (m);
	m[13] = 0.0200f;
	number = lrg_liquid_particles_add_collider (p, plate, m);
	lrg_liquid_particles_set_wetting (p, number, 70.0, 40.0);
	lrg_liquid_particles_add_ball (p, 0, at, 0.0022f, NULL);
	run (p, 0.5);
	/* 2 cm in 1.3 s, gently */
	for (k = 0; k < 80; k++)
	{
		m[12] = 0.010f * (1.0f - cosf ((gfloat) G_PI * (gfloat) (k + 1) / 80.0f));
		lrg_liquid_particles_move_collider (p, number, m);
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
	}
	run (p, 0.3);
	measure (p, 0.0, &h, &r, &x);
	q = lrg_liquid_particles_read (p, &n);
	for (k = 0; k < n; k += 8)
		low += q[k + 1] < 0.010f;
	g_test_message ("the plate went 20 mm, the drop under it %.1f mm; %u of %u particles fell", x * 1e3, low, n / 8);
	g_assert_cmpuint (low, <, n / 8 / 20);
	return x;
}

static void
test_carry (gconstpointer gpu)
{
	gdouble x[3];
	guint   i;

	if (gpu == NULL)
	{
		g_assert_cmpfloat (fabs (carry (gpu) - 0.020), <, 0.0025);
		return;
	}
	/* The card adds in another order each time, and this drop of 690 particles goes
	 * 16.7 to 19.1 mm: the middle one of three. */
	for (i = 0; i < 3; i++)
		x[i] = carry (gpu);
	g_assert_cmpfloat (fabs (MAX (MIN (x[0], x[1]), MIN (MAX (x[0], x[1]), x[2])) - 0.020), <, 0.0025);
}

static gpointer
splash (gpointer unused)
{
	const gfloat                  min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  size[3] = { 0.03f, 0.025f, 0.025f };
	const gfloat                  at[3] = { 0.01f, 0.01f, 0.0125f };
	g_autoptr(LrgLiquidParticles) p = new_box (min, size, 0.001f, 9.81f, NULL);
	const gfloat                 *q;
	guint                         i;
	guint                         n;

	(void) unused;
	lrg_liquid_particles_set_wetting (p, G_MAXUINT, 70.0, 40.0);
	lrg_liquid_particles_add_ball (p, 0, at, 0.006f, NULL);
	for (i = 0; i < 40; i++)
		lrg_liquid_particles_advance (p, 1.0f / 120.0f);
	q = lrg_liquid_particles_read (p, &n);
	return g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guchar *) q, n * sizeof *q);
}

/* It goes the same way each time, however busy the processor is: six at once push the
 * threads of each other aside. */
static void
test_same (gconstpointer gpu)
{
	GThread *threads[6];
	gchar   *sums[6];
	guint    i;

	if (gpu != NULL)
	{
		g_test_skip ("the card adds in another order each time");
		return;
	}
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
		threads[i] = g_thread_new ("splash", splash, NULL);
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
		sums[i] = g_thread_join (threads[i]);
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
	{
		g_assert_cmpstr (sums[i], ==, sums[0]);
		if (i > 0)
			g_free (sums[i]);
	}
	g_free (sums[0]);
}

/* Nobody who does not ask for it gets any of this; and nonsense does no harm. */
static void
test_odd (gconstpointer gpu)
{
	const gfloat                  min[3] = { -0.01f, 0.0f, -0.01f };
	const gfloat                  size[3] = { 0.02f, 0.01f, 0.02f };
	const gfloat                  at[3] = { 0.0f, 0.003f, 0.0f };
	const gdouble                 odd[] = { NAN, INFINITY, -INFINITY, -5.0, 1000.0, 0.0, 180.0 };
	const gfloat                  dts[] = { 0.001f, 0.5f, 0.05f, 0.2f };
	g_autoptr(LrgLiquidParticles) p = new_box (min, size, 0.001f, 9.81f, gpu);
	const guint                   n = lrg_liquid_particles_add_ball (p, 0, at, 0.003f, NULL);
	guint                         i;

	lrg_liquid_particles_set_wetting (p, 77, 60.0, 60.0);
	for (i = 0; i < 28; i++)
	{
		guint         m;
		const gfloat *q;
		guint         k;

		lrg_liquid_particles_set_wetting (p, G_MAXUINT, odd[i % 7], odd[i * 3 % 7]);
		lrg_liquid_particles_advance (p, dts[i % 4]);
		q = lrg_liquid_particles_read (p, &m);
		g_assert_cmpuint (m, ==, n * 8);
		for (k = 0; k < m; k++)
			g_assert_true (isfinite (q[k]));
	}
}

int
main (int    argc,
      char **argv)
{
	static const struct
	{
		const gchar      *name;
		GTestDataFunc     func;
	} tests[] = {
		{ "flat", test_flat }, { "sixty", test_sixty }, { "round", test_round }, { "puddle", test_puddle }, { "climb", test_climb },
		{ "hang", test_hang }, { "slope", test_slope }, { "carry", test_carry }, { "same", test_same }, { "odd", test_odd }
	};
	guint i;

	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", TRUE);
	g_test_init (&argc, &argv, NULL);
	for (i = 0; i < G_N_ELEMENTS (tests); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/liquid/cling/%s", tests[i].name);

		g_test_add_data_func (path, NULL, tests[i].func);
	}
	if (g_getenv ("LRG_TEST_REAL_GPU") != NULL && (card = lrg_gpu_compute_new_windowless (NULL)) != NULL)
	{
		for (i = 0; i < G_N_ELEMENTS (tests); i++)
		{
			g_autofree gchar *path = g_strdup_printf ("/liquid/cling/card/%s", tests[i].name);

			g_test_add_data_func (path, GINT_TO_POINTER (1), tests[i].func);
		}
	}
	i = (guint) g_test_run ();
	g_clear_object (&card);
	return (int) i;
}
