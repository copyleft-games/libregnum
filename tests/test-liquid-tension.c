/* test-liquid-tension.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Drops without weight, on the processor and on the graphics card: they rest as
 * balls, press as Laplace says, swing after Rayleigh and Lamb, fly on, and run
 * together; and blood that is as thick as it flows.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

static LrgGpuCompute *card;

static const gfloat none[3] = { 0.0f, 0.0f, 0.0f };

/* What there is of a drop, or of all of them. */
typedef struct
{
	gdouble middle[3];
	gdouble speed[3];
	gdouble shake;        /* m/s, root mean square against that */
	gdouble aspect;       /* longest by shortest axis */
	gdouble size;         /* radius of the ball with that spread */
	gdouble far;          /* the last particle, from the middle */
	guint   n;
} Shape;

static LrgLiquidParticles *
new_space (const LrgLiquid *what,
           const gfloat    *min,
           const gfloat    *max,
           gfloat           cell,
           gconstpointer    gpu)
{
	const gfloat        size[3] = { max[0] - min[0], max[1] - min[1], max[2] - min[2] };
	g_autoptr(GError)   error = NULL;
	LrgLiquidParticles *p;

	p = lrg_liquid_particles_new (what, min, size, cell, 120000, gpu != NULL ? LRG_AIR_BACKEND_GPU : LRG_AIR_BACKEND_CPU,
	                              gpu != NULL ? card : NULL, &error);
	g_assert_no_error (error);
	lrg_liquid_particles_set_gravity (p, none);
	return p;
}

/* The longest and shortest axis of a symmetric matrix' ellipsoid, after Smith
 * 1961. */
static gdouble
aspect_of (gdouble (*c)[3])
{
	const gdouble mean = (c[0][0] + c[1][1] + c[2][2]) / 3.0;
	const gdouble a = c[0][0] - mean;
	const gdouble b = c[1][1] - mean;
	const gdouble d = c[2][2] - mean;
	const gdouble p = sqrt ((a * a + b * b + d * d + 2.0 * (c[0][1] * c[0][1] + c[0][2] * c[0][2] + c[1][2] * c[1][2])) / 6.0);
	gdouble       det;
	gdouble       phi;

	if (p < 1e-15)
		return 1.0;
	det = a * (b * d - c[1][2] * c[1][2]) - c[0][1] * (c[0][1] * d - c[1][2] * c[0][2]) + c[0][2] * (c[0][1] * c[1][2] - b * c[0][2]);
	phi = acos (CLAMP (det / (2.0 * p * p * p), -1.0, 1.0)) / 3.0;
	return sqrt ((mean + 2.0 * p * cos (phi)) / (mean + 2.0 * p * cos (phi + 2.0 * G_PI / 3.0)));
}

static void
look (LrgLiquidParticles *p,
      Shape              *out)
{
	guint         n;
	const gfloat *q = lrg_liquid_particles_read (p, &n);
	gdouble       c[3][3] = { { 0.0 } };
	guint         i;
	guint         a;
	guint         b;

	memset (out, 0, sizeof *out);
	out->n = n / 8;
	for (i = 0; i < n; i += 8)
		for (a = 0; a < 3; a++)
		{
			out->middle[a] += q[i + a] * 8.0 / n;
			out->speed[a] += q[i + 4 + a] * 8.0 / n;
		}
	for (i = 0; i < n; i += 8)
	{
		gdouble d[3];

		for (a = 0; a < 3; a++)
			d[a] = q[i + a] - out->middle[a];
		for (a = 0; a < 3; a++)
		{
			out->shake += pow (q[i + 4 + a] - out->speed[a], 2.0) * 8.0 / n;
			for (b = 0; b < 3; b++)
				c[a][b] += d[a] * d[b] * 8.0 / n;
		}
		out->far = MAX (out->far, sqrt (d[0] * d[0] + d[1] * d[1] + d[2] * d[2]));
	}
	out->shake = sqrt (out->shake);
	out->size = sqrt ((c[0][0] + c[1][1] + c[2][2]) * 5.0 / 3.0);
	out->aspect = aspect_of (c);
}

static void
run (LrgLiquidParticles *p,
     gdouble             seconds)
{
	guint n = (guint) (seconds * 60.0 + 0.5);

	while (n-- > 0)
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
}

/* A drop at rest stays a ball where it is: for as long as the test may take.  What moves in it is
 * measured by the speed of ripples as long as a cell, sigma / (rho dx). */
typedef struct
{
	const gchar *liquid;
	gfloat       radius;
	gfloat       cell;
	gfloat       seconds;
} Rest;

static const Rest rests[] = {
	{ "water",   0.010f, 0.004f, 20.0f },      /* 2.5 cells: later it may wander into a wall */
	{ "blood",   0.014f, 0.004f, 24.0f },
	{ "water",   0.010f, 0.002f, 8.0f },
	{ "mercury", 0.010f, 0.002f, 8.0f },
	{ "honey",   0.010f, 0.004f, 10.0f },
	{ "blood",   0.005f, 0.001f, 4.0f },
	{ "water",   0.012f, 0.001f, 0.5f }        /* 12 cells */
};

static void
rest (const Rest    *r,
      gconstpointer  gpu)
{
	const gfloat                  h = 1.5f * r->radius + 5.0f * r->cell + (r->cell > 0.003f ? 0.05f : 0.0f);
	const gfloat                  min[3] = { -h, -h, -h };
	const gfloat                  max[3] = { h, h, h };
	g_autoptr(LrgLiquid)          what = lrg_liquid_new_preset (r->liquid);
	g_autoptr(LrgLiquidParticles) p = new_space (what, min, max, r->cell, gpu);
	const gdouble                 ripple = sqrt (what->surface_tension / (what->density * r->cell));
	const guint                   n = lrg_liquid_particles_add_ball (p, 0, none, r->radius, NULL);
	guint                         i;

	for (i = 0; i < 4; i++)
	{
		Shape   s;
		gdouble off;

		run (p, 0.25 * r->seconds);
		look (p, &s);
		off = sqrt (s.middle[0] * s.middle[0] + s.middle[1] * s.middle[1] + s.middle[2] * s.middle[2]);
		g_test_message ("%s, %.1f cells of %.0f mm, %5.1f s: aspect %.3f, last at %.2f r, %.2f mm/s (ripples %.0f), middle %.2f mm off", r->liquid,
		                r->radius / r->cell, r->cell * 1e3, 0.25 * (i + 1) * r->seconds, s.aspect, s.far / r->radius, s.shake * 1e3,
		                ripple * 1e3, off * 1e3);
		g_assert_cmpuint (s.n, ==, n);
		/* under three cells there are spells of unrest, which pass */
		g_assert_cmpfloat (s.aspect, <, r->radius < 3.0f * r->cell ? 1.25 : 1.08);
		g_assert_cmpfloat (s.far, <, 1.3 * r->radius);
		g_assert_cmpfloat (s.shake, <, (r->radius < 3.0f * r->cell ? 0.08 : 0.03) * ripple);
		/* The grid pushes a drop by a hundredth of what its surface pulls:
		 * those of five cells stay, the smallest and stiff ones creep. */
		if (r->radius > 4.5f * r->cell)
			g_assert_cmpfloat (off, <, 0.5 * r->cell);
		else
			g_assert_cmpfloat (sqrt (s.speed[0] * s.speed[0] + s.speed[1] * s.speed[1] + s.speed[2] * s.speed[2]), <, 0.012);
	}
}

#define REST(k) \
	static void \
	test_rest_ ## k (gconstpointer gpu) \
	{ \
		rest (&rests[k], gpu); \
	}
REST (0)
REST (1)
REST (2)
REST (3)
REST (4)
REST (5)
REST (6)

/* Laplace: 2 sigma / r more inside. */
static void
test_pressure (gconstpointer gpu)
{
	static const gfloat radii[2] = { 0.010f, 0.020f };
	guint               i;

	for (i = 0; i < 2; i++)
	{
		const gfloat                  h = 1.3f * radii[i] + 0.008f;
		const gfloat                  min[3] = { -h, -h, -h };
		const gfloat                  max[3] = { h, h, h };
		g_autoptr(LrgLiquid)          water = lrg_liquid_new_preset ("water");
		g_autoptr(LrgLiquidParticles) p = new_space (water, min, max, 0.002f, gpu);
		const gfloat                  outside[3] = { 0.98f * h, 0.0f, 0.0f };
		const gdouble                 want = 2.0 * water->surface_tension / radii[i];
		gdouble                       sum = 0.0;
		guint                         k;

		lrg_liquid_particles_add_ball (p, 0, none, radii[i], NULL);
		run (p, 0.5);
		for (k = 0; k < 30; k++)
		{
			const gfloat at[3] = { 0.001f * (gfloat) (k % 3), 0.001f * (gfloat) (k % 5), 0.0f };

			lrg_liquid_particles_advance (p, 1.0f / 60.0f);
			sum += lrg_liquid_particles_get_pressure (p, at) / 30.0;
		}
		g_assert_cmpfloat (lrg_liquid_particles_get_pressure (p, outside), ==, 0.0f);
		physics_check ("tension", i == 0 ? "Pressure in a drop of 10 mm, 5 cells" : "Pressure in a drop of 20 mm, 10 cells", "Laplace", "Pa",
		               want, sum, 0.10 * want);
	}
}

/* A slightly long drop: how long a swing takes, and how it dies away. */
static void
swing (gdouble        viscosity,
       gdouble        seconds,
       gconstpointer  gpu,
       gdouble       *out_period,
       gdouble       *out_damping)
{
	const gdouble                 r = 0.02;
	const gdouble                 b[3] = { r * 1.1, r / sqrt (1.1), r / sqrt (1.1) };
	const gfloat                  h = 0.034f;
	const gfloat                  min[3] = { -h, -h, -h };
	const gfloat                  max[3] = { h, h, h };
	const gdouble                 step = 0.001;
	g_autoptr(LrgLiquid)          water = lrg_liquid_new_preset ("water");
	g_autoptr(LrgLiquidParticles) p = NULL;
	gdouble                       cross[32];
	gdouble                       peak[32];
	gdouble                       top = 0.0;
	gdouble                       last = 0.0;
	guint                         found = 0;
	guint                         i;
	gdouble                       x;
	gdouble                       y;
	gdouble                       z;

	if (viscosity > 0.0)
		water->viscosity = (gfloat) viscosity;
	water->viscosity_b = water->viscosity_c = 0.0f;
	p = new_space (water, min, max, 0.002f, gpu);
	for (x = -h + 0.5 * step; x < h; x += step)
		for (y = -h + 0.5 * step; y < h; y += step)
			for (z = -h + 0.5 * step; z < h; z += step)
				if (x * x / (b[0] * b[0]) + (y * y + z * z) / (b[1] * b[2]) < 1.0)
				{
					const gfloat lo[3] = { (gfloat) (x - 0.2 * step), (gfloat) (y - 0.2 * step), (gfloat) (z - 0.2 * step) };
					const gfloat hi[3] = { (gfloat) (x + 0.2 * step), (gfloat) (y + 0.2 * step), (gfloat) (z + 0.2 * step) };

					lrg_liquid_particles_add_box (p, 0, lo, hi, NULL);
				}
	for (i = 0; i < (guint) (seconds * 60.0) && found < G_N_ELEMENTS (cross); i++)
	{
		guint         n;
		const gfloat *q;
		gdouble       m[3] = { 0.0, 0.0, 0.0 };
		gdouble       s[3] = { 0.0, 0.0, 0.0 };
		gdouble       e;
		guint         k;

		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		q = lrg_liquid_particles_read (p, &n);
		for (k = 0; k < n; k++)
			if (k % 8 < 3)
				m[k % 8] += q[k] * 8.0 / n;
		for (k = 0; k < n; k++)
			if (k % 8 < 3)
				s[k % 8] += (q[k] - m[k % 8]) * (q[k] - m[k % 8]) * 8.0 / n;
		e = sqrt (2.0 * s[0] / (s[1] + s[2])) - 1.0;
		if (i > 0 && last * e < 0.0)
		{
			cross[found] = (i + 1.0 - e / (e - last)) / 60.0;
			peak[found++] = top;
			top = 0.0;
		}
		top = MAX (top, fabs (e));
		last = e;
	}
	g_assert_cmpuint (found, >=, 3);
	*out_period = cross[2] - cross[0];
	/* From where it was let go to its next peak on that side, long ones and
	 * flat ones differ a little; later ones of thick liquid drown in noise. */
	*out_damping = log (peak[0] / peak[2]) / (2.0 * (cross[1] - cross[0]));
}

static void
test_swing (gconstpointer gpu)
{
	const gdouble want = 2.0 * G_PI / sqrt (8.0 * 0.0728 / (998.2 * 0.02 * 0.02 * 0.02));
	gdouble       period;
	gdouble       damping;

	swing (0.0, 1.6, gpu, &period, &damping);
	physics_check ("tension", "A drop of water of 20 mm, 10 cells, swings in", "Rayleigh", "s", want, period, 0.06 * want);
	/* what the grid takes besides: nothing here is as thin as water */
	g_test_message ("it loses %.2f/s, Lamb %.3f", damping, 5.0 * 1.0e-6 / (0.02 * 0.02));
	g_assert_cmpfloat (damping, <, 0.6);
}

static void
test_damping (gconstpointer gpu)
{
	const gdouble want = 5.0 * 1.0e-4 / (0.02 * 0.02);
	gdouble       period;
	gdouble       damping;
	gdouble       grid;

	/* water loses next to nothing by itself: what it loses is the grid's */
	swing (0.0, 1.6, gpu, &period, &grid);
	swing (0.09982, 1.6, gpu, &period, &damping);
	g_test_message ("it loses %.2f/s, water %.2f", damping, grid);
	physics_check ("tension", "One a hundred times thicker loses more than water by", "Lamb", "1/s", want, damping - grid, 0.35 * want);
}

/* Two that touch become one ball at rest, two that miss go on. */
static void
test_meet (gconstpointer gpu)
{
	guint miss;

	for (miss = 0; miss < 2; miss++)
	{
		const gfloat                  min[3] = { -0.06f, -0.04f, -0.04f };
		const gfloat                  max[3] = { 0.06f, 0.075f, 0.04f };
		const gfloat                  a[3] = { -0.018f, 0.0f, 0.0f };
		const gfloat                  b[3] = { 0.018f, miss ? 0.036f : 0.004f, 0.0f };
		const gfloat                  va[3] = { 0.03f, 0.0f, 0.0f };
		const gfloat                  vb[3] = { -0.03f, 0.0f, 0.0f };
		g_autoptr(LrgLiquid)          what = lrg_liquid_new_preset ("blood");
		g_autoptr(LrgLiquidParticles) p = new_space (what, min, max, 0.003f, gpu);
		const guint                   n = lrg_liquid_particles_add_ball (p, 0, a, 0.012f, va);
		Shape                         s;

		lrg_liquid_particles_add_ball (p, 0, b, 0.012f, vb);
		if (miss)
		{
			const gfloat *q;
			gdouble       x[2] = { 0.0, 0.0 };
			guint         count[2] = { 0, 0 };
			guint         k;
			guint         i;

			run (p, 1.0);
			q = lrg_liquid_particles_read (p, &k);
			for (i = 0; i < k; i += 8)
			{
				const guint which = q[i + 1] > 0.018f;

				x[which] += q[i];
				count[which]++;
			}
			g_test_message ("apart: %u and %u particles, at %.1f and %.1f mm", count[0], count[1], 1e3 * x[0] / count[0], 1e3 * x[1] / count[1]);
			g_assert_cmpuint (count[0], ==, n);
			g_assert_cmpfloat_with_epsilon (x[0] / count[0], 0.012, 0.002);
			g_assert_cmpfloat_with_epsilon (x[1] / count[1], -0.012, 0.002);
			continue;
		}
		run (p, 10.0);
		look (p, &s);
		g_test_message ("one of %.2f mm, true %.2f, aspect %.3f, %.2f mm/s", s.size * 1e3, 12.0 * cbrt (2.0), s.aspect, s.shake * 1e3);
		g_assert_cmpfloat_with_epsilon (s.size, 0.012 * cbrt (2.0), 0.0008);
		g_assert_cmpfloat (s.aspect, <, 1.1);
		g_assert_cmpfloat (s.shake, <, 0.004);
	}
}

/* A drop that drifts keeps its shape and speed, whichever way it goes. */
static void
test_drift (gconstpointer gpu)
{
	static const gfloat ways[4][3] = { { 0.2f, 0.0f, 0.0f }, { 0.0f, 0.0f, -0.05f }, { 0.07f, 0.07f, 0.0f }, { 0.06f, -0.06f, 0.05f } };
	static const gchar *liquids[2] = { "blood", "honey" };
	guint               i;
	guint               k;

	for (i = 0; i < 5; i++)
	{
		const gfloat                 *v = ways[MIN (i, 3)];
		const gfloat                  seconds = 1.5f;
		g_autoptr(LrgLiquid)          what = lrg_liquid_new_preset (liquids[i == 4]);
		g_autoptr(LrgLiquidParticles) p = NULL;
		gfloat                        min[3];
		gfloat                        max[3];
		gdouble                       speed = 0.0;
		gdouble                       off = 0.0;
		Shape                         s;

		for (k = 0; k < 3; k++)
		{
			min[k] = MIN (v[k] * seconds, 0.0f) - 0.03f;
			max[k] = MAX (v[k] * seconds, 0.0f) + 0.03f;
			speed += v[k] * v[k];
		}
		p = new_space (what, min, max, 0.003f, gpu);
		lrg_liquid_particles_add_ball (p, 0, none, 0.015f, v);
		run (p, seconds);
		look (p, &s);
		for (k = 0; k < 3; k++)
			off += pow (s.middle[k] - v[k] * seconds, 2.0);
		speed = sqrt (speed);
		off = sqrt (off);
		g_test_message ("%s at %.0f, %.0f, %.0f mm/s: is at %.1f, %.1f, %.1f, %.1f mm off after %.0f, aspect %.3f, %.2f mm/s", liquids[i == 4],
		                v[0] * 1e3, v[1] * 1e3, v[2] * 1e3, s.speed[0] * 1e3, s.speed[1] * 1e3, s.speed[2] * 1e3, off * 1e3,
		                speed * seconds * 1e3, s.aspect, s.shake * 1e3);
		g_assert_cmpfloat (off, <, 0.05 * speed * seconds + 0.001);
		g_assert_cmpfloat (s.aspect, <, 1.08);
		g_assert_cmpfloat (s.far, <, 1.25 * 0.015);
	}
}

/* With one step where it would take many, it is still a ball. */
static void
test_hurry (gconstpointer gpu)
{
	const gfloat                  h = 0.012f;
	const gfloat                  min[3] = { -h, -h, -h };
	const gfloat                  max[3] = { h, h, h };
	g_autoptr(LrgLiquid)          water = lrg_liquid_new_preset ("water");
	g_autoptr(LrgLiquidParticles) p = new_space (water, min, max, 0.001f, gpu);
	Shape                         s;
	guint                         i;

	lrg_liquid_particles_set_quality (p, 40, 1);
	lrg_liquid_particles_add_ball (p, 0, none, 0.006f, NULL);
	for (i = 0; i < 300; i++)
		g_assert_cmpuint (lrg_liquid_particles_advance (p, 1.0f / 30.0f), ==, 1);
	look (p, &s);
	g_test_message ("aspect %.3f, %.2f mm/s", s.aspect, s.shake * 1e3);
	g_assert_cmpfloat (s.aspect, <, 1.08);
	g_assert_cmpfloat (s.far, <, 1.3 * 0.006);
}

/* Blood that falls slowly between two plates, against Casson's law: friction
 * carries the weight, rho g x from the middle. */
static void
test_thin (gconstpointer gpu)
{
	gdouble thin[2] = { 0.0, 0.0 };
	guint   yields;

	for (yields = 0; yields < 2; yields++)
	{
		const gfloat                  min[3] = { -0.004f, -0.03f, -0.012f };
		const gfloat                  max[3] = { 0.004f, 0.03f, 0.012f };
		const gfloat                  lo[3] = { -0.004f, -0.012f, -0.012f };
		const gfloat                  hi[3] = { 0.004f, 0.028f, 0.012f };
		const gfloat                  down[3] = { 0.0f, -0.0057f, 0.0f };
		g_autoptr(LrgLiquid)          blood = lrg_liquid_new_preset ("blood");
		g_autoptr(LrgLiquidParticles) p = NULL;
		const gfloat                 *q;
		gdouble                       want = 0.0;
		gdouble                       v = 0.0;
		gdouble                       got = 0.0;
		guint                         count = 0;
		guint                         n;
		guint                         i;

		if (!yields)
			blood->yield_stress = 0.0f;
		/* the edge where three meet would hold what weighs so little */
		blood->surface_tension = 0.0f;
		/* the mean over the gap, of speeds summed from the plate on */
		for (i = 0; i < 4000; i++)
		{
			const gdouble stress = blood->density * 0.0057 * 0.004 * (1.0 - (i + 0.5) / 4000.0);
			const gdouble root = MAX (sqrt (stress) - sqrt (blood->yield_stress), 0.0);

			v += root * root / blood->viscosity * 0.004 / 4000.0;
			want += v / 4000.0;
		}
		p = new_space (blood, min, max, 0.001f, gpu);
		lrg_liquid_particles_set_gravity (p, down);
		lrg_liquid_particles_add_box (p, 0, lo, hi, NULL);
		run (p, 3.0);
		q = lrg_liquid_particles_read (p, &n);
		for (i = 0; i < n; i += 8)
			if (fabsf (q[i + 2]) < 0.006f && fabsf (q[i + 1]) < 0.006f)
			{
				got -= q[i + 5];
				count++;
			}
		got /= count;
		if (!yields)
		{
			g_test_message ("without a yield stress: %.2f mm/s, Newton %.2f", got * 1e3, want * 1e3);
			g_assert_cmpfloat_with_epsilon (got, want, 0.25 * want);
			thin[0] = got;
			thin[1] = want;
			continue;
		}
		/* against each other; eight cells over the gap give 0.21, sixteen 0.28 */
		physics_check ("tension", "Blood that falls slowly between plates, by one that is as thin at every speed", "Casson", "", want / thin[1],
		               got / thin[0], 0.3 * want / thin[1]);
	}
}

int
main (int    argc,
      char **argv)
{
	static const struct { const gchar *name; GTestDataFunc func; } both[] = {
		{ "rest-water-2.5", test_rest_0 }, { "rest-blood-3.5", test_rest_1 }, { "rest-water-5", test_rest_2 },
		{ "rest-mercury-5", test_rest_3 }, { "rest-honey-2.5", test_rest_4 }, { "rest-blood-5", test_rest_5 }, { "rest-water-12", test_rest_6 },
		{ "pressure", test_pressure }, { "swing", test_swing }, { "damping", test_damping }, { "meet", test_meet }, { "drift", test_drift },
		{ "hurry", test_hurry }, { "thin", test_thin }
	};
	guint i;

	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", TRUE);
	g_test_init (&argc, &argv, NULL);
	for (i = 0; i < G_N_ELEMENTS (both); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/liquid/tension/%s", both[i].name);

		g_test_add_data_func (path, NULL, both[i].func);
	}
	if (g_getenv ("LRG_TEST_REAL_GPU") != NULL && (card = lrg_gpu_compute_new_windowless (NULL)) != NULL)
	{
		for (i = 0; i < G_N_ELEMENTS (both); i++)
		{
			g_autofree gchar *path = g_strdup_printf ("/liquid/tension/card/%s", both[i].name);

			g_test_add_data_func (path, GINT_TO_POINTER (1), both[i].func);
		}
	}
	i = (guint) g_test_run ();
	g_clear_object (&card);
	return (int) i;
}
