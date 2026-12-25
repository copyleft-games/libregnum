/* test-ocean-swimmer.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSwimmer and LrgDecompression against what is known of people in water.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G 9.81

typedef struct
{
	LrgSwimmer     *who;
	LrgLiquidSample water;
	gfloat          p[3];
	gfloat          v[3];
} Pool;

static void
pool_open (Pool   *pool,
           gfloat  y)
{
	memset (pool, 0, sizeof *pool);
	pool->who = lrg_swimmer_new (75.0f, 1.78f, 0.18f);
	pool->water.density = 1025.0f;
	pool->water.floor = -200.0f;
	pool->water.viscosity = 1e-3f;
	pool->p[1] = y;
}

static void
pool_swim (Pool    *pool,
           gdouble  seconds)
{
	guint i, k;

	for (i = 0; i < (guint) (seconds * 60.0); i++)
	{
		gfloat f[3];

		lrg_swimmer_advance (pool->who, &pool->water, pool->p, pool->v, (gfloat) G, 1.0f / 60.0f, f);
		f[1] -= lrg_swimmer_get_mass (pool->who) * (gfloat) G;
		for (k = 0; k < 3; k++)
		{
			pool->v[k] += f[k] / lrg_swimmer_get_mass (pool->who) / 60.0f;
			pool->p[k] += pool->v[k] / 60.0f;
		}
	}
}

/* Full lungs carry, empty ones do not, and with depth they carry less. */
static void
test_floats (void)
{
	Pool            pool;
	LrgSwimmerState s;
	const gfloat    none[3] = { 0.0f, 0.0f, 0.0f };
	gfloat          last = 0.0f;
	gdouble         neutral = 0.0;
	gdouble         full;

	pool_open (&pool, 0.0f);
	lrg_swimmer_steer (pool.who, none, 0.0f, TRUE);
	pool_swim (&pool, 4.0);
	lrg_swimmer_get_state (pool.who, &s);
	/* the chest is a fifth of the height above the middle */
	full = s.lungs * (101325.0 - 6270.0 + 1025.0 * G * (-pool.p[1] - 0.2 * 1.78));
	g_test_message ("lungs %.2f l, %.0f N", 1e3 * s.lungs, s.lift);
	g_assert_cmpfloat (s.lift, >, 10.0f);
	/* held down step by step */
	pool.v[1] = 0.0f;
	while (pool.p[1] > -40.0f && neutral == 0.0)
	{
		gfloat f[3];

		pool.p[1] -= 0.1f;
		lrg_swimmer_advance (pool.who, &pool.water, pool.p, pool.v, (gfloat) G, 0.05f, f);
		lrg_swimmer_get_state (pool.who, &s);
		if (s.lift < 0.0f && last > 0.0f)
			neutral = -pool.p[1];
		last = s.lift;
	}
	/* by hand: tissue of 1.0577 kg/l, and the lungs by Boyle */
	{
		const gdouble need = 75.0 / 1025.0 - 75.0 / 1057.7;
		const gdouble depth = (full / need + 6270.0 - 101325.0) / (1025.0 * G);

		physics_check ("swimmer", "Where a man with full lungs neither rises nor sinks", "Boyle, Siri 1956", "m", depth, neutral - 0.2 * 1.78, 1.0);
	}
	g_object_unref (pool.who);
}

static void
test_speeds (void)
{
	Pool            pool;
	LrgSwimmerState s;
	const gfloat    along[3] = { 1.0f, 0.0f, 0.0f };
	const gfloat    none[3] = { 0.0f, 0.0f, 0.0f };
	gfloat          from;
	gdouble         hard, easy;

	/* gliding: what is left of a push after v0 m k / m */
	pool_open (&pool, -5.0f);
	lrg_swimmer_steer (pool.who, along, 0.02f, TRUE);
	pool_swim (&pool, 3.0);
	pool.v[0] = 2.0f;
	pool.p[1] = -5.0f;
	{
		const gdouble before = pool.v[0];
		gfloat        f[3];

		lrg_swimmer_steer (pool.who, none, 0.0f, TRUE);
		pool.v[1] = pool.v[2] = 0.0f;
		lrg_swimmer_advance (pool.who, &pool.water, pool.p, pool.v, (gfloat) G, 1e-3f, f);
		(void) before;
		/* the water that goes along takes a tenth more to stop */
		physics_check ("swimmer", "Drag of a body towed at 2 m/s", "five studies of passive drag", "N", 110.0 * 1.025, -f[0] * 1.10, 12.0);
	}
	g_object_unref (pool.who);

	pool_open (&pool, -0.3f);
	lrg_swimmer_steer (pool.who, along, 1.0f, FALSE);
	pool_swim (&pool, 15.0);
	from = pool.p[0];
	pool_swim (&pool, 20.0);
	hard = (pool.p[0] - from) / 20.0;
	lrg_swimmer_get_state (pool.who, &s);
	g_assert_cmpuint (s.stroke, ==, LRG_SWIMMER_STROKE_CRAWL);
	g_object_unref (pool.who);
	pool_open (&pool, -0.3f);
	lrg_swimmer_steer (pool.who, along, 0.4f, FALSE);
	pool_swim (&pool, 15.0);
	from = pool.p[0];
	pool_swim (&pool, 60.0);
	easy = (pool.p[0] - from) / 60.0;
	lrg_swimmer_get_state (pool.who, &s);
	g_test_message ("hard %.2f m/s, easy %.2f m/s at %.0f W", hard, easy, (gdouble) s.power);
	/* people who can swim do 0.6 to 1 m/s for long and 1.0 to 1.5 for a while */
	g_assert_cmpfloat (hard, >, 1.0);
	g_assert_cmpfloat (hard, <, 1.5);
	g_assert_cmpfloat (easy, >, 0.6);
	g_assert_cmpfloat (easy, <, 1.0);
	g_assert_cmpfloat (s.oxygen, >, 0.93f);
	g_assert_true (s.conscious);
	g_object_unref (pool.who);
}

/* Upright he keeps his mouth above the water, and breathes. */
static void
test_treads (void)
{
	Pool            pool;
	LrgSwimmerState s;
	guint           i;
	gdouble         under = 0.0;

	pool_open (&pool, -0.6f);
	pool_swim (&pool, 5.0);
	for (i = 0; i < 100; i++)
	{
		pool_swim (&pool, 0.6);
		lrg_swimmer_get_state (pool.who, &s);
		under += s.depth > 0.0f ? 0.01 : 0.0;
	}
	g_test_message ("mouth %.2f m above, %.0f W, oxygen %.3f, urge %.2f", (gdouble) -s.depth, (gdouble) s.power, (gdouble) s.oxygen, (gdouble) s.urge);
	g_assert_cmpfloat (under, <, 0.05);
	g_assert_cmpuint (s.stroke, ==, LRG_SWIMMER_STROKE_TREAD);
	g_assert_cmpfloat (s.oxygen, >, 0.93f);
	g_assert_cmpfloat (s.urge, <, 0.6f);
	/* with 12 kg of tools he does not */
	lrg_swimmer_set_load (pool.who, 14.0f, 0.002f);
	pool_swim (&pool, 20.0);
	g_assert_cmpfloat (pool.p[1], <, -2.0f);
	g_object_unref (pool.who);
	/* a vest carries who does nothing */
	pool_open (&pool, -0.6f);
	lrg_swimmer_set_load (pool.who, 1.0f, 0.016f);
	pool_swim (&pool, 10.0);
	lrg_swimmer_get_state (pool.who, &s);
	g_assert_cmpfloat (s.depth, <, 0.0f);
	g_assert_cmpfloat (s.power, <, 250.0f);
	g_object_unref (pool.who);
}

/* Holds the breath at rest, just under water. */
static void
hold_breath (gfloat   training,
             gfloat   temperature,
             gdouble *out_urge,
             gdouble *out_o2,
             gdouble *out_faint)
{
	Pool            pool;
	LrgSwimmerState s;
	const gfloat    none[3] = { 0.0f, 0.0f, 0.0f };
	guint           i;

	pool_open (&pool, 0.0f);
	lrg_swimmer_set_training (pool.who, training);
	lrg_swimmer_set_surroundings (pool.who, 101325.0f, 0.2095f, temperature);
	lrg_swimmer_steer (pool.who, none, 0.0f, TRUE);
	pool_swim (&pool, 3.0);
	*out_urge = *out_faint = 0.0;
	for (i = 0; i < 9000 && *out_faint == 0.0; i++)
	{
		gfloat f[3];

		pool.p[1] = -1.2f;
		memset (pool.v, 0, sizeof pool.v);
		lrg_swimmer_advance (pool.who, &pool.water, pool.p, pool.v, (gfloat) G, 0.1f, f);
		lrg_swimmer_get_state (pool.who, &s);
		if (s.urge >= 1.0f && *out_urge == 0.0)
		{
			*out_urge = s.held;
			*out_o2 = s.oxygen;
		}
		if (!s.conscious)
			*out_faint = i * 0.1;
	}
	g_object_unref (pool.who);
}

static void
test_breath (void)
{
	gdouble urge, o2, faint, cold, trained;

	hold_breath (0.0f, 299.0f, &urge, &o2, &faint);
	g_test_message ("urge after %.0f s with %.3f, faints after %.0f s", urge, o2, faint);
	/* saturation at 62 mmHg is 0.91 */
	physics_check ("swimmer", "Oxygen in the blood when a held breath is broken", "Lin and others 1974, 62 mmHg", "%", 91.2, 100.0 * o2, 5.0);
	/* one to two minutes for most, and blackout minutes later */
	g_assert_cmpfloat (urge, >, 45.0);
	g_assert_cmpfloat (urge, <, 130.0);
	g_assert_cmpfloat (faint, >, 1.4 * urge);
	g_assert_cmpfloat (faint, <, 420.0);
	hold_breath (1.0f, 299.0f, &trained, &o2, &faint);
	g_assert_cmpfloat (trained, >, 1.3 * urge);
	/* in water of 8 degrees some 10 to 30 s (Tipton 1989) */
	hold_breath (0.0f, 281.0f, &cold, &o2, &faint);
	g_test_message ("trained %.0f s, in cold water %.0f s", trained, cold);
	g_assert_cmpfloat (cold, <, 35.0);
}

/* Who has fainted sinks where he is, in still water. */
static void
test_limp (void)
{
	Pool            pool;
	LrgSwimmerState s;
	const gfloat    along[3] = { 1.0f, 0.0f, 0.0f };
	gfloat          from[3];

	pool_open (&pool, -0.3f);
	lrg_swimmer_set_load (pool.who, 15.0f, 0.002f);
	lrg_swimmer_steer (pool.who, along, 0.4f, FALSE);
	pool_swim (&pool, 60.0);
	lrg_swimmer_get_state (pool.who, &s);
	g_assert_false (s.conscious);
	memcpy (from, pool.p, sizeof from);
	pool_swim (&pool, 60.0);
	g_test_message ("down %.1f m, aside %.2f m", from[1] - pool.p[1], hypot (pool.p[0] - from[0], pool.p[2] - from[2]));
	g_assert_cmpfloat (from[1] - pool.p[1], >, 10.0);
	g_assert_cmpfloat (hypot (pool.p[0] - from[0], pool.p[2] - from[2]), <, 1.0);
	g_object_unref (pool.who);
}

/* The oxygen of a dive is enough below and not on the way up. */
static void
test_blackout (void)
{
	Pool            pool;
	LrgSwimmerState s;
	const gfloat    none[3] = { 0.0f, 0.0f, 0.0f };
	gfloat          below = 0.0f;
	guint           i;

	pool_open (&pool, 0.0f);
	lrg_swimmer_set_training (pool.who, 1.0f);
	lrg_swimmer_set_surroundings (pool.who, 101325.0f, 0.2095f, 300.0f);
	lrg_swimmer_steer (pool.who, none, 0.0f, TRUE);
	pool_swim (&pool, 3.0);
	for (i = 0; i < 6000; i++)
	{
		gfloat f[3];

		pool.p[1] = -30.0f;
		memset (pool.v, 0, sizeof pool.v);
		lrg_swimmer_advance (pool.who, &pool.water, pool.p, pool.v, (gfloat) G, 0.1f, f);
		lrg_swimmer_get_state (pool.who, &s);
		if (s.oxygen < 0.82f)
			break;
	}
	below = s.oxygen;
	g_assert_true (s.conscious);
	for (i = 0; i < 280; i++)
	{
		gfloat f[3];

		pool.p[1] += 0.1f;
		lrg_swimmer_advance (pool.who, &pool.water, pool.p, pool.v, (gfloat) G, 0.1f, f);
	}
	lrg_swimmer_get_state (pool.who, &s);
	g_test_message ("oxygen %.2f at 30 m, %.2f at 2 m, 28 s later", (gdouble) below, (gdouble) s.oxygen);
	g_assert_cmpfloat (s.oxygen, <, below - 0.12f);
	g_object_unref (pool.who);
}

static void
test_cold (void)
{
	const gfloat temperatures[] = { 5.0f, 10.0f, 15.0f };
	guint        t;

	for (t = 0; t < 3; t++)
	{
		Pool            pool;
		LrgSwimmerState s;
		gfloat          first;
		guint           i;

		pool_open (&pool, -0.7f);
		lrg_swimmer_set_load (pool.who, 1.0f, 0.020f);        /* a vest: nobody has to tread */
		lrg_swimmer_set_surroundings (pool.who, 101325.0f, 0.2095f, 273.15f + temperatures[t]);
		pool_swim (&pool, 60.0);
		lrg_swimmer_get_state (pool.who, &s);
		first = s.core;
		for (i = 0; i < 30 * 60 * 5; i++)
		{
			gfloat f[3];

			pool.p[1] = -0.7f;
			memset (pool.v, 0, sizeof pool.v);
			lrg_swimmer_advance (pool.who, &pool.water, pool.p, pool.v, (gfloat) G, 0.2f, f);
		}
		lrg_swimmer_get_state (pool.who, &s);
		physics_check ("swimmer", physics_words ("How fast one cools in water of %g degrees", (gdouble) temperatures[t]), "Hayward and others 1975", "K an hour",
		               60.0 * (0.0785 - 0.0034 * temperatures[t]), 2.0 * (first - s.core), 0.45);
		g_object_unref (pool.who);
	}
}

static void
test_decompression (void)
{
	g_autoptr(LrgDecompression) body = lrg_decompression_new ();
	const gdouble               deep = 101325.0 + 1025.0 * G * 30.0;
	gdouble                     first, now, left;

	g_assert_cmpfloat (lrg_decompression_get_ceiling (body), <, 101325.0);
	lrg_decompression_get_tissue (body, 0, &first, NULL);
	left = lrg_decompression_get_time_left (body, deep, 0.2098, 0.0, 101325.0);
	g_test_message ("30 m: %.1f min", left / 60.0);
	/* tables have 17 to 25 minutes, the Navy's divers bore 30 */
	g_assert_cmpfloat (left, >, 13.0 * 60.0);
	g_assert_cmpfloat (left, <, 25.0 * 60.0);
	g_assert_cmpfloat (lrg_decompression_get_time_left (body, 101325.0 + 1025.0 * G * 6.0, 0.2098, 0.0, 101325.0), ==, G_MAXDOUBLE);
	lrg_decompression_advance (body, deep, 0.2098, 0.0, 300.0);
	lrg_decompression_get_tissue (body, 0, &now, NULL);
	physics_check ("swimmer", "Nitrogen in a tissue after its half-time at 30 m", "Haldane 1908, half way", "kPa", 0.5e-3 * (first + 0.7902 * (deep - 6270.0)),
	               1e-3 * now, 0.1);
	lrg_decompression_advance (body, deep, 0.2098, 0.0, left - 300.0 - 2.0);
	g_assert_cmpfloat (lrg_decompression_get_strain (body, 101325.0), <=, 1.0f);
	lrg_decompression_advance (body, deep, 0.2098, 0.0, 600.0);
	g_assert_cmpfloat (lrg_decompression_get_strain (body, 101325.0), >, 1.0f);
	g_assert_cmpfloat (lrg_decompression_get_ceiling (body), >, 101325.0);
	g_assert_cmpfloat_with_epsilon (lrg_decompression_get_strain (body, lrg_decompression_get_ceiling (body)), 1.0, 1e-3);
	/* and it goes out again */
	lrg_decompression_advance (body, 101325.0, 0.2098, 0.0, 1e6);
	lrg_decompression_get_tissue (body, 0, &now, NULL);
	g_assert_cmpfloat_with_epsilon (now, first, 10.0);
}

static void
test_nonsense (void)
{
	const gfloat bad[] = { 0.0f, -1.0f, 1e-30f, 1e30f, NAN, INFINITY, -INFINITY, 1.0f };
	guint        i, j, k;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
		for (j = 0; j < G_N_ELEMENTS (bad); j++)
		{
			g_autoptr(LrgSwimmer) who = lrg_swimmer_new (bad[i], bad[j], bad[i]);
			const gfloat          p[3] = { bad[i], bad[j], 0.0f };
			const gfloat          v[3] = { bad[j], bad[i], 1.0f };
			LrgLiquidSample       w = { 0 };
			LrgSwimmerState       s;
			gfloat                f[3];

			w.surface = bad[i];
			w.density = bad[j];
			w.velocity[0] = bad[i];
			w.acceleration[1] = bad[j];
			lrg_swimmer_set_clothes (who, bad[i], bad[j], bad[i]);
			lrg_swimmer_set_load (who, bad[j], bad[i]);
			lrg_swimmer_set_bottle (who, bad[i], bad[j], bad[i], bad[j]);
			lrg_swimmer_set_training (who, bad[i]);
			lrg_swimmer_set_surroundings (who, bad[i], bad[j], bad[i]);
			lrg_swimmer_steer (who, p, bad[j], i % 2);
			for (k = 0; k < 20; k++)
				lrg_swimmer_advance (who, k % 3 ? &w : NULL, p, v, bad[i], k % 2 ? bad[j] : 0.5f, f);
			lrg_swimmer_get_state (who, &s);
			g_assert_true (isfinite (f[0]) && isfinite (f[1]) && isfinite (f[2]) && isfinite (s.oxygen) && isfinite (s.core) && isfinite (s.lungs) &&
			               isfinite (s.urge) && isfinite (s.pitch) && isfinite (s.power));
		}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/ocean/swimmer/floats", test_floats);
	g_test_add_func ("/ocean/swimmer/speeds", test_speeds);
	g_test_add_func ("/ocean/swimmer/treads", test_treads);
	g_test_add_func ("/ocean/swimmer/breath", test_breath);
	g_test_add_func ("/ocean/swimmer/limp", test_limp);
	g_test_add_func ("/ocean/swimmer/blackout", test_blackout);
	g_test_add_func ("/ocean/swimmer/cold", test_cold);
	g_test_add_func ("/ocean/swimmer/decompression", test_decompression);
	g_test_add_func ("/ocean/swimmer/nonsense", test_nonsense);
	return g_test_run ();
}
