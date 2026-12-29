/* test-liquid-mix.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Several liquids in one place: those that part, those that blend, and what
 * they carry, on the processor and, where there is one, on the graphics card.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define G (9.81)

static LrgGpuCompute *card;

static LrgLiquidParticles *
new_box (const LrgLiquid *liquid,
         gfloat           x,
         gfloat           y,
         gfloat           z,
         gfloat           cell,
         gconstpointer    gpu)
{
	const gfloat        min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat        size[3] = { x, y, z };
	g_autoptr(GError)   error = NULL;
	LrgLiquidParticles *p;

	p = lrg_liquid_particles_new (liquid, min, size, cell, (guint) (x * y * z / (cell * cell * cell) * 9.0f) + 1000,
	                              gpu != NULL ? LRG_AIR_BACKEND_GPU : LRG_AIR_BACKEND_CPU, gpu != NULL ? card : NULL, &error);
	g_assert_no_error (error);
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

/* Eighths of cells of either liquid, as @share has it, from @low to @high. */
static void
stir_in (LrgLiquidParticles *p,
         guint               other,
         gdouble             share,
         const gfloat       *size,
         gfloat              low,
         gfloat              high)
{
	const gfloat     half = 0.5f * lrg_liquid_particles_get_cell_size (p);
	g_autoptr(GRand) rand = g_rand_new_with_seed (5);
	gint             x;
	gint             y;
	gint             z;

	for (z = 0; ((gfloat) z + 0.5f) * half < size[2]; z++)
		for (y = 0; ((gfloat) y + 0.5f) * half < high; y++)
			for (x = 0; ((gfloat) x + 0.5f) * half < size[0]; x++)
			{
				const gfloat min[3] = { (gfloat) x * half, (gfloat) y * half, (gfloat) z * half };
				const gfloat max[3] = { min[0] + half, min[1] + half, min[2] + half };

				if (((gfloat) y + 0.5f) * half > low)
					lrg_liquid_particles_add_box (p, g_rand_double (rand) < share ? other : 0, min, max, NULL);
			}
}

/* How much is in layers of a cell in which both are: 0 for two clean layers. */
static gdouble
mixed (LrgLiquidParticles *p,
       guint               other)
{
	const gfloat  dx = lrg_liquid_particles_get_cell_size (p);
	gdouble       all[128] = { 0.0 };
	gdouble       those[128] = { 0.0 };
	gdouble       sum = 0.0;
	const gfloat *q;
	guint         n;
	guint         i;

	q = lrg_liquid_particles_read (p, &n);
	for (i = 0; i < n; i += 8)
	{
		const guint k = (guint) CLAMP (q[i + 1] / dx, 0.0f, 127.0f);

		all[k] += 1.0;
		those[k] += (guint) q[i + 3] == other;
	}
	for (i = 0; i < 128; i++)
		if (all[i] > 0.0)
			sum += 4.0 * those[i] * (1.0 - those[i] / all[i]);
	return sum * 8.0 / n;
}

/* Two liquids shaken into each other part into layers without anything mixed
 * between them, whether they weigh nearly the same or thirteen times as
 * much. */
static void
part (gconstpointer gpu,
      guint         i)
{
	static const struct { const gchar *a; const gchar *b; gfloat density; gdouble seconds; } pairs[] = {
		{ "water", "oil", 0.0f, 5.0 }, { "water", "petrol", 0.0f, 4.0 }, { "petrol", "mercury", 0.0f, 3.0 }, { "water", "oil", 978.0f, 12.0 }
	};

	{
		const gfloat                  size[3] = { 0.06f, 0.10f, 0.06f };
		g_autoptr(LrgLiquid)          a = lrg_liquid_new_preset (pairs[i].a);
		g_autoptr(LrgLiquid)          b = lrg_liquid_new_preset (pairs[i].b);
		g_autoptr(LrgLiquidParticles) p = new_box (a, size[0], size[1], size[2], 0.005f, gpu);
		LrgLiquidTotals               totals;
		gdouble                       volume[2];
		gdouble                       left;
		guint                         other;

		if (pairs[i].density > 0.0f)
			b->density = pairs[i].density;
		g_assert_cmpuint (lrg_liquid_particles_get_n_liquids (p), ==, 1);
		other = lrg_liquid_particles_add_liquid (p, b);
		g_assert_cmpuint (lrg_liquid_particles_get_n_liquids (p), ==, 2);
		stir_in (p, other, 0.5, size, 0.0f, 0.06f);
		lrg_liquid_particles_get_totals (p, &totals);
		volume[0] = totals.volume[0];
		volume[1] = totals.volume[1];
		g_assert_cmpfloat (mixed (p, other), >, 0.9);
		run (p, pairs[i].seconds, 1.0 / 60.0);
		left = mixed (p, other);
		physics_check ("mixing", physics_words ("%s and %s, %.0f and %.0f kg/m³, mixed after %.0f s", pairs[i].a, pairs[i].b, (gdouble) a->density,
		                                        (gdouble) b->density, pairs[i].seconds), "two layers", "", 0.0, left, 0.03);
		lrg_liquid_particles_get_totals (p, &totals);
		g_assert_cmpfloat (totals.volume[0], ==, volume[0]);
		g_assert_cmpfloat (totals.volume[1], ==, volume[1]);
	}
}

static void
test_oil (gconstpointer gpu)
{
	part (gpu, 0);
}

static void
test_petrol (gconstpointer gpu)
{
	part (gpu, 1);
}

static void
test_mercury (gconstpointer gpu)
{
	part (gpu, 2);
}

/* Two hundredths lighter than water. */
static void
test_alike (gconstpointer gpu)
{
	part (gpu, 3);
}

/* A drop of petrol that is several cells wide rises in water, and joins the
 * petrol above.  Clift, Grace and Weber (1978) for drops that wobble. */
static void
test_drop (gconstpointer gpu)
{
	const gfloat                  size[3] = { 0.045f, 0.10f, 0.045f };
	/* ten cells across hold a drop together; five, which the processor does in
	 * time, let it tear */
	const gfloat                  cell = gpu != NULL ? 0.00125f : 0.0025f;
	const gint                    across = (gint) (0.045f / (0.5f * cell) + 0.5f);
	const gint                    top = (gint) (0.075f / (0.5f * cell) + 0.5f);
	const gfloat                  middle[3] = { 0.0225f, 0.02f, 0.0225f };
	g_autoptr(LrgLiquid)          water = lrg_liquid_new_preset (NULL);
	g_autoptr(LrgLiquid)          petrol = lrg_liquid_new_preset ("petrol");
	g_autoptr(LrgLiquidParticles) p = new_box (water, size[0], size[1], size[2], cell, gpu);
	const guint                   other = lrg_liquid_particles_add_liquid (p, petrol);
	const gdouble                 sigma = lrg_liquid_get_interfacial_tension (water, petrol);
	const gdouble                 less = water->density - petrol->density;
	gdouble                       d;
	gdouble                       eo;
	gdouble                       mo;
	gdouble                       h;
	gdouble                       j;
	gdouble                       want;
	gdouble                       from = -1.0;
	gdouble                       speed = 0.0;
	gdouble                       t = 0.0;
	gint                          x;
	gint                          y;
	gint                          z;

	d = lrg_liquid_particles_add_ball (p, other, middle, 0.006f, NULL) * lrg_liquid_particles_get_particle_volume (p);
	d = cbrt (6.0 * d / G_PI);
	for (z = 0; z < across; z++)
		for (y = 0; y < top + 8; y++)
			for (x = 0; x < across; x++)
			{
				const gfloat h2 = 0.5f * cell;
				const gfloat min[3] = { (gfloat) x * h2, (gfloat) y * h2, (gfloat) z * h2 };
				const gfloat max[3] = { min[0] + h2, min[1] + h2, min[2] + h2 };
				gfloat       r2 = 0.0f;
				guint        k;

				for (k = 0; k < 3; k++)
					r2 += (min[k] + 0.5f * h2 - middle[k]) * (min[k] + 0.5f * h2 - middle[k]);
				if (r2 >= 0.006f * 0.006f)
					lrg_liquid_particles_add_box (p, y >= top ? other : 0, min, max, NULL);
			}
	eo = G * less * d * d / sigma;
	mo = G * pow (water->viscosity, 4.0) * less / (water->density * water->density * pow (sigma, 3.0));
	h = 4.0 / 3.0 * eo * pow (mo, -0.149) * pow (water->viscosity / 0.9e-3, -0.14);
	j = h > 59.3 ? 3.42 * pow (h, 0.441) : 0.94 * pow (h, 0.757);
	want = water->viscosity / (water->density * d) * pow (mo, -0.149) * (j - 0.857);
	while (t < 1.2)
	{
		const gfloat *q;
		gdouble       sum = 0.0;
		guint         m = 0;
		guint         n;
		guint         i;

		run (p, 0.05, 1.0 / 120.0);
		t += 0.05;
		q = lrg_liquid_particles_read (p, &n);
		for (i = 0; i < n; i += 8)
			if ((guint) q[i + 3] == other && q[i + 1] < 0.067f)
			{
				sum += q[i + 1];
				m++;
			}
		if (m == 0)
			break;
		sum /= m;
		/* over the middle of the way */
		if (sum > 0.035 && from < 0.0)
		{
			from = t;
			speed = sum;
		}
		if (sum > 0.06 && from > 0.0)
		{
			speed = (sum - speed) / (t - from);
			from = -2.0;
			break;
		}
	}
	g_assert_cmpfloat (from, ==, -2.0);
	g_test_message ("drop of %.1f mm: %.3f m/s, true %.3f", d * 1e3, speed, want);
	g_assert_cmpfloat (speed, >, 0.05);
	if (gpu != NULL)
		physics_check ("mixing", physics_words ("Drop of petrol of %.1f mm rises in water", d * 1e3), "Clift, Grace and Weber 1978", "m/s", want, speed,
		               0.15 * want);
	/* and joins the layer */
	run (p, 0.8, 1.0 / 60.0);
	g_assert_cmpfloat (mixed (p, other), <, 0.02);
}

/* Many small drops, a tenth of the volume, cream: the clear water below them
 * grows at the speed of Richardson and Zaki. */
static void
test_cream (gconstpointer gpu)
{
	const gfloat                  size[3] = { 0.04f, 0.32f, 0.04f };
	g_autoptr(LrgLiquid)          water = lrg_liquid_new_preset (NULL);
	g_autoptr(LrgLiquid)          oil = lrg_liquid_new_preset ("oil");
	g_autoptr(LrgLiquidParticles) p = NULL;
	const gfloat                 *q;
	gdouble                       one;
	gdouble                       want;
	gdouble                       mean[2];
	guint                         other;
	guint                         k;
	guint                         n;
	guint                         i;

	/* drops of 3 mm, no tension: they do not run together */
	oil->surface_tension = water->surface_tension = 0.0f;
	p = new_box (water, size[0], size[1], size[2], 0.005f, gpu);
	other = lrg_liquid_particles_add_liquid (p, oil);
	stir_in (p, other, 0.1, size, 0.0f, 0.30f);
	one = -lrg_liquid_settling_speed (water, 0.003f, oil->density, (gfloat) G);
	want = one * pow (0.9, 4.45 * pow (water->density * one * 0.003 / water->viscosity, -0.1));
	for (k = 0; k < 2; k++)
	{
		gdouble sum = 0.0;
		guint   m = 0;

		run (p, k == 0 ? 0.25 : 0.5, 1.0 / 60.0);
		q = lrg_liquid_particles_read (p, &n);
		for (i = 0; i < n; i += 8)
			if ((guint) q[i + 3] == other)
			{
				sum += MIN (q[i + 1], 0.25f);
				m++;
			}
		mean[k] = sum / m;
	}
	/* those that began in the uppermost sixth had arrived before */
	physics_check ("mixing", "A tenth of oil in drops of 3 mm creams at", "Richardson and Zaki 1954", "cm/s", want * 100.0,
	               (mean[1] - mean[0]) / 0.5 * 100.0 * 0.30 / 0.25, 0.35 * want * 100.0);
}

static gdouble
share_above (LrgLiquidParticles *p,
             guint               what,
             gfloat              height,
             gboolean            above)
{
	guint         n;
	guint         m;
	const gfloat *q = lrg_liquid_particles_read (p, &n);
	const gfloat *l = lrg_liquid_particles_read_loads (p, &m);
	gdouble       sum = 0.0;
	guint         count = 0;
	guint         i;

	g_assert_cmpuint (n, ==, m);
	for (i = 0; i < n; i += 8)
		if ((q[i + 1] > height) == above)
		{
			sum += l[i + what];
			count++;
		}
	return sum / MAX (count, 1);
}

/* Alcohol on water stays there but for diffusion; water on alcohol falls
 * through it and both blend.  Nothing of either, of salt or of heat is made or
 * lost. */
static void
test_blend (gconstpointer gpu)
{
	guint turn;

	for (turn = 0; turn < 2; turn++)
	{
		g_autoptr(LrgLiquid)          water = lrg_liquid_new_preset (NULL);
		g_autoptr(LrgLiquid)          spirit = lrg_liquid_new_preset ("ethanol");
		g_autoptr(LrgLiquidMatter)    salt = lrg_liquid_matter_new_preset ("salt");
		g_autoptr(LrgLiquidParticles) p = new_box (water, 0.06f, 0.09f, 0.06f, 0.005f, gpu);
		const guint                   other = lrg_liquid_particles_add_liquid (p, spirit);
		const gfloat                  rich[3] = { 10.0f, 0.0f, 0.0f };
		LrgLiquidTotals               before;
		LrgLiquidTotals               after;

		g_assert_cmpuint (lrg_liquid_particles_add_matter (p, salt), ==, 0);
		g_assert_nonnull (lrg_liquid_particles_get_matter (p, 0));
		g_assert_null (lrg_liquid_particles_get_matter (p, 1));
		lrg_liquid_particles_set_added (p, 290.0f, rich);
		lrg_liquid_particles_add_box (p, turn == 0 ? 0 : other, (const gfloat[3]) { 0, 0, 0 }, (const gfloat[3]) { 0.06f, 0.03f, 0.06f }, NULL);
		lrg_liquid_particles_set_added (p, 310.0f, NULL);
		lrg_liquid_particles_add_box (p, turn == 0 ? other : 0, (const gfloat[3]) { 0, 0.03f, 0 }, (const gfloat[3]) { 0.06f, 0.06f, 0.06f }, NULL);
		g_assert_true (lrg_liquid_particles_get_totals (p, &before));
		g_assert_cmpfloat_with_epsilon (before.matter[0], 10.0 * 0.06 * 0.06 * 0.03, 1e-8);
		run (p, 4.0, 1.0 / 60.0);
		g_assert_true (lrg_liquid_particles_get_totals (p, &after));
		g_assert_cmpfloat_with_epsilon (after.volume[0] / before.volume[0], 1.0, 1e-5);
		g_assert_cmpfloat_with_epsilon (after.volume[1] / before.volume[1], 1.0, 1e-5);
		g_assert_cmpfloat_with_epsilon (after.matter[0] / before.matter[0], 1.0, 1e-5);
		physics_check ("mixing", turn == 0 ? "Heat after alcohol lay on water" : "Heat after water fell through alcohol", "first law", "kJ",
		               before.heat * 1e-3, after.heat * 1e-3, 1e-5 * before.heat * 1e-3);
		if (turn == 0)
		{
			g_assert_cmpfloat (share_above (p, other, 0.03f, TRUE), >, 0.95);
			g_assert_cmpfloat (share_above (p, other, 0.03f, FALSE), <, 0.05);
		}
		else
			/* what is warm and light is above, and both are everywhere */
			g_assert_cmpfloat (fabs (share_above (p, other, 0.03f, TRUE) - share_above (p, other, 0.03f, FALSE)), <, 0.6);
	}
}

/* Heat goes from warm honey into cold as the error function has it. */
static void
test_conduction (gconstpointer gpu)
{
	g_autoptr(LrgLiquid)          honey = lrg_liquid_new_preset ("honey");
	g_autoptr(LrgLiquidParticles) p = NULL;
	const gdouble                 alpha = honey->conductivity / ((gdouble) honey->density * honey->heat_capacity);
	const gdouble                 t = gpu != NULL ? 30.0 : 60.0;
	gdouble                       worst = 0.0;
	guint                         k;

	/* at rest whatever its weight */
	honey->viscosity_b = 0.0f;
	honey->expansion[0] = 0.0f;
	p = new_box (honey, 0.012f, 0.048f, 0.012f, 0.002f, gpu);
	lrg_liquid_particles_set_gravity (p, (const gfloat[3]) { 0, 0, 0 });
	lrg_liquid_particles_set_added (p, 300.0f, NULL);
	lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0, 0 }, (const gfloat[3]) { 0.012f, 0.024f, 0.012f }, NULL);
	lrg_liquid_particles_set_added (p, 340.0f, NULL);
	lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0.024f, 0 }, (const gfloat[3]) { 0.012f, 0.048f, 0.012f }, NULL);
	run (p, t, 0.05);
	for (k = 4; k < 20; k++)
	{
		guint         n;
		guint         m;
		const gfloat *q = lrg_liquid_particles_read (p, &n);
		const gfloat *l = lrg_liquid_particles_read_loads (p, &m);
		gdouble       sum = 0.0;
		gdouble       y = (k + 0.5) * 0.002 - 0.024;
		guint         count = 0;
		guint         i;

		for (i = 0; i < n; i += 8)
			if ((guint) (q[i + 1] / 0.002f) == k)
			{
				sum += l[i + 7];
				count++;
			}
		worst = MAX (worst, fabs (sum / MAX (count, 1) - 320.0 - 20.0 * erf (y / (2.0 * sqrt (alpha * t)))));
	}
	physics_check ("mixing", physics_words ("Warm honey on cold for %g s, furthest off", t), "error function, 40 K apart", "K", 0.0, worst, 1.5);
}

/* A cup's worth of water cools in air: Newton's law. */
static void
test_cooling (gconstpointer gpu)
{
	g_autoptr(LrgLiquid)          water = lrg_liquid_new_preset (NULL);
	g_autoptr(LrgLiquidParticles) p = NULL;
	LrgLiquidTotals               totals;
	gdouble                       want;

	water->emissivity = 0.0f;
	water->conductivity = 100.0f;        /* well stirred */
	p = new_box (water, 0.04f, 0.04f, 0.04f, 0.005f, gpu);
	lrg_liquid_particles_set_added (p, 353.15f, NULL);
	lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0, 0 }, (const gfloat[3]) { 0.04f, 0.02f, 0.04f }, NULL);
	lrg_liquid_particles_set_surroundings (p, 293.15f, 500.0f, 293.15f, 0.0f);
	run (p, 60.0, 1.0 / 30.0);
	lrg_liquid_particles_get_totals (p, &totals);
	/* the surface is 4 x 4 cm, 2 cm deep */
	want = 293.15 + 60.0 * exp (-500.0 * 60.0 / (0.02 * water->density * water->heat_capacity));
	physics_check ("mixing", "2 cm of water of 80 °C for a minute in air, 500 W/(m² K)", "Newton's law of cooling", "K", want, totals.temperature,
	               0.1 * (353.15 - want));
}

/* Ice takes the heat of melting before it gets warmer; chocolate sets. */
static void
test_melting (gconstpointer gpu)
{
	g_autoptr(LrgLiquid)          chocolate = lrg_liquid_new_preset ("chocolate");
	g_autoptr(LrgLiquidParticles) p = new_box (chocolate, 0.04f, 0.04f, 0.04f, 0.005f, gpu);
	const gfloat                  middle[3] = { 0.02f, 0.02f, 0.02f };
	LrgLiquidTotals               totals;
	gdouble                       mass;
	gdouble                       heat;

	lrg_liquid_particles_set_added (p, 313.15f, NULL);
	lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0, 0 }, (const gfloat[3]) { 0.04f, 0.02f, 0.04f }, NULL);
	lrg_liquid_particles_get_totals (p, &totals);
	mass = totals.volume[0] * chocolate->density;
	/* to 290 K: all of it has set, 10 K below where that begins */
	heat = mass * (chocolate->heat_capacity * (313.15 - 290.0) + chocolate->fusion_heat);
	lrg_liquid_particles_give_heat (p, middle, 0.1f, -heat);
	run (p, 1.0, 1.0 / 60.0);
	lrg_liquid_particles_get_totals (p, &totals);
	physics_check ("mixing", "Chocolate of 40 °C without the heat it takes to set, at", "16.85 °C, by its heats", "K", 290.0, totals.temperature, 0.2);
	/* on its side it stays where it is */
	lrg_liquid_particles_set_gravity (p, (const gfloat[3]) { 9.81f, 0, 0 });
	run (p, 2.0, 1.0 / 60.0);
	{
		guint         n;
		const gfloat *q = lrg_liquid_particles_read (p, &n);
		gdouble       x = 0.0;
		guint         i;

		for (i = 0; i < n; i += 8)
			x += q[i] * 8.0 / n;
		g_assert_cmpfloat_with_epsilon (x, 0.02, 0.0015);
	}
	/* and warm again it runs */
	lrg_liquid_particles_give_heat (p, middle, 0.1f, heat);
	run (p, 6.0, 1.0 / 60.0);
	lrg_liquid_particles_get_totals (p, &totals);
	g_assert_cmpfloat_with_epsilon (totals.temperature, 313.15, 0.5);
	{
		guint         n;
		const gfloat *q = lrg_liquid_particles_read (p, &n);
		gdouble       x = 0.0;
		guint         i;

		for (i = 0; i < n; i += 8)
			x += q[i] * 8.0 / n;
		g_assert_cmpfloat (x, >, 0.0235);
	}
}

/* Grains settle with their speed, lie on the floor, and none are lost. */
static void
test_settle (gconstpointer gpu)
{
	g_autoptr(LrgLiquid)          water = lrg_liquid_new_preset (NULL);
	g_autoptr(LrgLiquidMatter)    silt = lrg_liquid_matter_new_preset ("mud");
	g_autoptr(LrgLiquidParticles) p = new_box (water, 0.03f, 0.12f, 0.03f, 0.005f, gpu);
	const gfloat                  thin[3] = { 1.0f, 0.0f, 0.0f };
	LrgLiquidTotals               before;
	LrgLiquidTotals               after;
	gdouble                       speed;
	gdouble                       deep[2] = { 0.0, 0.0 };
	gdouble                       most = 0.0;
	guint                         k;

	silt->diameter = 60e-6f;       /* 3.2 mm/s */
	lrg_liquid_particles_add_matter (p, silt);
	lrg_liquid_particles_set_added (p, 293.15f, thin);
	lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0, 0 }, (const gfloat[3]) { 0.03f, 0.10f, 0.03f }, NULL);
	lrg_liquid_particles_get_totals (p, &before);
	speed = lrg_liquid_matter_get_settling_speed (silt, water, 1.0f, (gfloat) G);
	for (k = 0; k < 2; k++)
	{
		guint         n;
		guint         m;
		guint         i;
		const gfloat *q;
		const gfloat *l;
		gdouble       all = 0.0;

		run (p, k == 0 ? 2.0 : 8.0, 1.0 / 30.0);
		q = lrg_liquid_particles_read (p, &n);
		l = lrg_liquid_particles_read_loads (p, &m);
		for (i = 0; i < n; i += 8)
		{
			deep[k] += l[i + 4] * q[i + 1];
			all += l[i + 4];
			most = MAX (most, l[i + 4]);
		}
		deep[k] /= all;
	}
	/* The middle of what sinks: while h of it are still on their way, all at
	 * one speed, it falls by speed times h / depth. */
	{
		const gdouble h0 = 0.10 - 2.0 * speed;
		const gdouble h1 = 0.10 - 10.0 * speed;
		const gdouble want = 0.5 * (h0 * h0 - h1 * h1) / 0.10;

		physics_check ("mixing", "Silt of 60 µm, in 8 s its middle sinks", "Ferguson and Church 2004", "mm", want * 1e3, (deep[0] - deep[1]) * 1e3,
		               0.2 * want * 1e3);
	}
	run (p, 40.0, 1.0 / 30.0);
	lrg_liquid_particles_get_totals (p, &after);
	g_assert_cmpfloat_with_epsilon (after.matter[0] / before.matter[0], 1.0, 1e-5);
	g_assert_cmpfloat (share_above (p, 4, 0.02f, TRUE), <, 0.1);
	g_assert_cmpfloat (share_above (p, 4, 0.01f, FALSE), >, 5.0);
}

/* What is given goes to liquid that is in reach, or waits for it. */
static void
test_gifts (gconstpointer gpu)
{
	g_autoptr(LrgLiquidMatter)    dye = lrg_liquid_matter_new_preset ("dye");
	g_autoptr(LrgLiquidParticles) p = new_box (NULL, 0.05f, 0.08f, 0.05f, 0.005f, gpu);
	const gfloat                  middle[3] = { 0.025f, 0.01f, 0.025f };
	const gfloat                  nowhere[3] = { 0.025f, 0.07f, 0.025f };
	LrgLiquidTotals               totals;
	guint                         k;

	/* before there is a matter, and for one that is none */
	lrg_liquid_particles_give_matter (p, middle, 0.01f, 0, 1e-6);
	g_assert_false (lrg_liquid_particles_get_totals (p, &totals));
	lrg_liquid_particles_add_matter (p, dye);
	lrg_liquid_particles_give_matter (p, middle, 0.01f, 7, 1e-6);
	lrg_liquid_particles_give_matter (p, middle, 0.01f, 0, 1e-6);
	run (p, 0.2, 1.0 / 60.0);
	lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0, 0 }, (const gfloat[3]) { 0.05f, 0.04f, 0.05f }, NULL);
	for (k = 0; k < 100; k++)
	{
		lrg_liquid_particles_give_matter (p, middle, 0.01f, 0, 1e-7);
		lrg_liquid_particles_give_matter (p, nowhere, 0.005f, 0, 1.0);
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		/* so that the card can tell */
		if (k % 5 == 0)
			lrg_liquid_particles_get_totals (p, &totals);
	}
	run (p, 0.5, 1.0 / 60.0);
	lrg_liquid_particles_get_totals (p, &totals);
	g_test_message ("%.4g kg of dye of 11e-6", totals.matter[0]);
	g_assert_cmpfloat (totals.matter[0], <, 11.01e-6);
	g_assert_cmpfloat (totals.matter[0], >, 1e-6);
}

/* Matter given on and on: no more lies in the liquid than can, and light matter
 * does not take its weight away. */
static void
test_packed (gconstpointer gpu)
{
	const gfloat middle[3] = { 0.1f, 0.05f, 0.1f };
	guint        light;

	for (light = 0; light < 2; light++)
	{
		g_autoptr(LrgLiquidMatter)    matter = lrg_liquid_matter_new_preset (light ? "dye" : "mud");
		g_autoptr(LrgLiquidParticles) p = new_box (NULL, 0.2f, 0.2f, 0.2f, 0.02f, gpu);
		LrgLiquidTotals               totals;
		const gfloat                 *q;
		gdouble                       most;
		gdouble                       sum = 0.0;
		guint                         n;
		guint                         i;

		if (light)
			matter->density = 500.0f;
		most = matter->density * matter->packing * 0.004;
		lrg_liquid_particles_add_matter (p, matter);
		lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0, 0 }, (const gfloat[3]) { 0.2f, 0.1f, 0.2f }, NULL);
		/* a little in one place, then much everywhere: what has room takes more */
		lrg_liquid_particles_give_matter (p, middle, 0.04f, 0, 0.1);
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		lrg_liquid_particles_give_matter (p, middle, 1.0f, 0, 0.9 * most - 0.1);
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		lrg_liquid_particles_get_totals (p, &totals);
		g_assert_cmpfloat_with_epsilon (totals.matter[0], 0.9 * most, 0.001 * most);
		for (i = 0; i < 30; i++)
		{
			lrg_liquid_particles_give_matter (p, middle, 1.0f, 0, 0.5 * most);
			lrg_liquid_particles_advance (p, 1.0f / 60.0f);
			/* so that the card can tell */
			lrg_liquid_particles_get_totals (p, &totals);
		}
		g_test_message ("%s: %.3f kg of %.3f there is room for", light ? "light" : "mud", totals.matter[0], most);
		g_assert_cmpfloat (totals.matter[0], <, 1.001 * most);
		g_assert_cmpfloat (totals.matter[0], >, 0.99 * most);
		q = lrg_liquid_particles_read_loads (p, &n);
		g_assert_cmpuint (n, >, 0);
		for (i = 0; i < n; i += 8)
			g_assert_cmpfloat (q[i + 4], <, 1.02 * matter->density * matter->packing);

		/* what is above falls, however light it has become */
		if (light)
		{
			g_autoptr(LrgLiquidParticles) up = new_box (NULL, 0.2f, 0.4f, 0.2f, 0.02f, gpu);
			const gfloat                  high[3] = { 0.1f, 0.3f, 0.1f };

			lrg_liquid_particles_add_matter (up, matter);
			lrg_liquid_particles_add_ball (up, 0, high, 0.06f, NULL);
			lrg_liquid_particles_give_matter (up, high, 1.0f, 0, 10.0);
			/* nine steps, each with the speed at its end */
			run (up, 0.15, 1.0 / 60.0);
			q = lrg_liquid_particles_read (up, &n);
			for (i = 0; i < n; i += 8)
				sum += q[i + 1] * 8.0 / n;
			g_test_message ("a ball fell %.4f m, true %.4f", 0.3 - sum, G * 45.0 / 3600.0);
			g_assert_cmpfloat_with_epsilon (0.3 - sum, G * 45.0 / 3600.0, 0.002);
		}
	}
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
	test_gifts (GINT_TO_POINTER (1));
	test_packed (GINT_TO_POINTER (1));
}

/* Traced: honey is amber, a cloud of ink in water dark, mercury a mirror. */
static void
test_traced (void)
{
	static const gchar *const names[3] = { "honey", "water", "mercury" };
	gfloat                    seen[3][3];
	guint                     i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgLiquid)          liquid = lrg_liquid_new_preset (names[i]);
		g_autoptr(LrgLiquidParticles) p = new_box (liquid, 0.04f, 0.04f, 0.04f, 0.005f, NULL);
		g_autoptr(LrgPathTracer)      tracer = lrg_path_tracer_new ();
		g_autoptr(LrgCamera3D)        camera = lrg_camera3d_new ();
		g_autoptr(GError)             error = NULL;
		LrgHdrCanvas                 *canvas;
		const gfloat                  middle[3] = { 0.02f, 0.02f, 0.02f };
		guint                         x;
		guint                         y;
		guint                         k;

		if (i == 1)
		{
			g_autoptr(LrgLiquidMatter) ink = lrg_liquid_matter_new_preset ("ink");

			lrg_liquid_particles_add_matter (p, ink);
		}
		lrg_liquid_particles_add_box (p, 0, (const gfloat[3]) { 0, 0, 0 }, (const gfloat[3]) { 0.04f, 0.04f, 0.04f }, NULL);
		if (i == 1)
			lrg_liquid_particles_give_matter (p, middle, 0.012f, 0, 3e-6);
		run (p, 0.05, 1.0 / 60.0);
		lrg_path_tracer_settings_set_size (lrg_path_tracer_get_settings (tracer), 32, 32);
		g_object_set (lrg_path_tracer_get_settings (tracer), "samples", 32, NULL);
		lrg_path_tracer_set_sky_color (tracer, 1.0f, 1.0f, 1.0f);
		g_assert_cmpuint (lrg_path_tracer_add_liquid (tracer, p), ==, 1);
		if (i == 1)
		{
			/* another one with a cloud, beside the picture, takes nothing from this */
			const gfloat                  aside[3] = { 1.0f, 0.0f, 0.0f };
			const gfloat                  size[3] = { 0.04f, 0.04f, 0.04f };
			g_autoptr(LrgLiquidParticles) other = lrg_liquid_particles_new (liquid, aside, size, 0.005f, 6000, LRG_AIR_BACKEND_CPU, NULL, NULL);
			g_autoptr(LrgLiquidMatter)    ink = lrg_liquid_matter_new_preset ("ink");

			lrg_liquid_particles_add_matter (other, ink);
			lrg_liquid_particles_add_box (other, 0, aside, (const gfloat[3]) { 1.04f, 0.04f, 0.04f }, NULL);
			run (other, 0.05, 1.0 / 60.0);
			g_assert_cmpuint (lrg_path_tracer_add_liquid (tracer, other), ==, 1);
		}
		lrg_camera3d_set_position_xyz (camera, 0.02f, 0.02f, 0.16f);
		lrg_camera3d_set_target_xyz (camera, 0.02f, 0.02f, 0.02f);
		lrg_camera3d_set_fovy (camera, 12.0f);
		lrg_path_tracer_set_camera (tracer, camera, NULL);
		g_assert_true (lrg_path_tracer_render (tracer, NULL, &error));
		g_assert_no_error (error);
		canvas = lrg_path_tracer_get_canvas (tracer, LRG_PATH_TRACER_OUTPUT_COLOR);
		g_assert_nonnull (canvas);
		memset (seen[i], 0, sizeof seen[i]);
		for (y = 12; y < 20; y++)
			for (x = 12; x < 20; x++)
			{
				gfloat c[4];

				lrg_hdr_canvas_get_pixel (canvas, x, y, c);
				for (k = 0; k < 3; k++)
					seen[i][k] += c[k] / 64.0f;
			}
		g_test_message ("%s: %.3f %.3f %.3f", names[i], (gdouble) seen[i][0], (gdouble) seen[i][1], (gdouble) seen[i][2]);
	}
	/* 4 cm of it, seen against white */
	g_assert_cmpfloat (seen[0][0], >, 4.0f * seen[0][2]);
	g_assert_cmpfloat (seen[0][0], >, 1.5f * seen[0][1]);
	/* ink takes red */
	g_assert_cmpfloat (seen[1][0], <, 0.6f);
	g_assert_cmpfloat (seen[1][2], >, seen[1][0]);
	g_assert_cmpfloat (seen[2][0], >, 0.4f);
	{
		g_autoptr(LrgLiquid)   lava = lrg_liquid_new_preset ("lava");
		g_autoptr(LrgLiquid)   water = lrg_liquid_new_preset (NULL);
		g_autoptr(LrgMaterial) material = lrg_material_new ();

		lrg_liquid_setup_material (lava, material);
		g_assert_cmpfloat (lrg_material_get_transmission (material), ==, 0.0f);
		g_assert_cmpfloat (lrg_material_get_emission_strength (material), >, 0.0f);
		lrg_liquid_setup_material (water, material);
		g_assert_cmpfloat (lrg_material_get_transmission (material), ==, 1.0f);
		g_assert_cmpfloat_with_epsilon (lrg_material_get_ior (material), 1.333f, 1e-4f);
	}
}

int
main (int   argc,
      char *argv[])
{
	static const struct { const gchar *name; GTestDataFunc func; } both[] = {
		{ "oil", test_oil }, { "petrol", test_petrol }, { "mercury", test_mercury }, { "alike", test_alike }, { "drop", test_drop }, { "cream", test_cream }, { "blend", test_blend }, { "conduction", test_conduction },
		{ "cooling", test_cooling }, { "melting", test_melting }, { "settle", test_settle }, { "gifts", test_gifts }, { "packed", test_packed }
	};
	guint i;

	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", FALSE);
	g_test_init (&argc, &argv, NULL);
	for (i = 0; i < G_N_ELEMENTS (both); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/liquid/mix/%s", both[i].name);

		g_test_add_data_func (path, NULL, both[i].func);
	}
	g_test_add_func ("/liquid/mix/traced", test_traced);
	g_test_add_func ("/liquid/mix/es", test_es);
	card = lrg_gpu_compute_new_windowless (NULL);
	/* software takes minutes for all of them */
	for (i = 0; card != NULL && i < G_N_ELEMENTS (both); i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/liquid/mix/card/%s", both[i].name);

		if (!lrg_gpu_compute_is_software (card) || both[i].func == test_gifts || both[i].func == test_packed)
			g_test_add_data_func (path, GINT_TO_POINTER (1), both[i].func);
	}
	i = (guint) g_test_run ();
	g_clear_object (&card);
	return (int) i;
}
