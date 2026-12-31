/* test-footstep.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFootstep: louder with speed, weight and hard soles, softer with care; what crunches is
 * bright and what is boggy is dull; the same step is the same samples.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define RATE (48000)

static gdouble
level_of (const LrgFootstep *step)
{
	guint              n = 0, i;
	g_autofree gfloat *samples = lrg_footstep_synthesize (step, RATE, &n);

	g_assert_nonnull (samples);
	g_assert_cmpuint (n, >, RATE / 10);
	for (i = 0; i < n; i++)
	{
		g_assert_true (isfinite (samples[i]));
		g_assert_cmpfloat (fabsf (samples[i]), <, 20.0f);
	}
	g_assert_cmpfloat (fabsf (samples[n - 1]), <, 1e-4f);
	return lrg_footstep_get_level (samples, n, RATE);
}

/* Hz: how fast it goes up and down */
static gdouble
brightness_of (LrgFootstepGround ground)
{
	LrgFootstep        step;
	guint              n, i;
	g_autofree gfloat *samples = NULL;
	gdouble            ways = 0.0, squares = 0.0;

	lrg_footstep_init (&step, ground);
	step.sunk = ground == LRG_FOOTSTEP_GROUND_MUD ? 0.02 : 0.0;
	samples = lrg_footstep_synthesize (&step, RATE, &n);
	for (i = 1; i < n; i++)
	{
		ways += (gdouble) (samples[i] - samples[i - 1]) * (samples[i] - samples[i - 1]);
		squares += (gdouble) samples[i] * samples[i];
	}
	return sqrt (ways / squares) * RATE / (2.0 * G_PI);
}

static void
test_louder (void)
{
	GEnumClass *kinds = g_type_class_ref (LRG_TYPE_FOOTSTEP_GROUND);
	guint       i;

	g_assert_cmpuint (kinds->n_values, ==, 13);
	for (i = 0; i < kinds->n_values; i++)
	{
		LrgFootstep usual, step;
		gdouble     walk, run, sneak, heavy;

		lrg_footstep_init (&usual, (LrgFootstepGround) i);
		walk = level_of (&usual);
		step = usual;
		step.speed = 3.0;
		step.duty = 0.35;
		step.seconds = 0.25;
		run = level_of (&step);
		step = usual;
		step.speed = 0.5;
		step.seconds = 0.9;
		step.care = 1.0;
		sneak = level_of (&step);
		step = usual;
		step.weight *= 1.5;
		heavy = level_of (&step);
		g_test_message ("%s: walk %.0f dB, run %.0f, sneak %.0f, with 40 kg %.0f", kinds->values[i].value_nick, walk, run, sneak, heavy);
		g_assert_cmpfloat (walk, >, 25.0);
		g_assert_cmpfloat (walk, <, 75.0);
		g_assert_cmpfloat (run, >, walk);
		g_assert_cmpfloat (sneak, <, walk - 5.0);
		g_assert_cmpfloat (heavy, >, walk);
	}
	g_type_class_unref (kinds);
}

static void
test_soles (void)
{
	const LrgFootstepGround hard[] = { LRG_FOOTSTEP_GROUND_STONE, LRG_FOOTSTEP_GROUND_TILE, LRG_FOOTSTEP_GROUND_BOARDS, LRG_FOOTSTEP_GROUND_METAL };
	guint                   i;

	for (i = 0; i < G_N_ELEMENTS (hard); i++)
	{
		LrgFootstep soft, heel;

		lrg_footstep_init (&soft, hard[i]);
		heel = soft;
		heel.hardness = 90.0;
		heel.shoe = 0.5;
		g_assert_cmpfloat (level_of (&heel), >, level_of (&soft) + 4.0);
	}
	/* on what gives they are alike */
	{
		LrgFootstep soft, heel;

		lrg_footstep_init (&soft, LRG_FOOTSTEP_GROUND_SNOW);
		heel = soft;
		heel.hardness = 90.0;
		g_assert_cmpfloat (fabs (level_of (&heel) - level_of (&soft)), <, 1.5);
	}
}

/* The blow of a heel by hand: a mass that stops, on a spring of rubber. */
static void
test_blow (void)
{
	LrgFootstep step;
	gdouble     seconds, soft;

	lrg_footstep_init (&step, LRG_FOOTSTEP_GROUND_STONE);
	/* 1.6 kg of leg and 0.35 of shoe at 0.08 + 0.3 * 1.3 m/s */
	physics_check ("walking", "Blow of a heel at 1.3 m/s", "mass by speed", "N s", 1.95 * 0.47, lrg_footstep_get_blow (&step, &seconds), 0.002);
	soft = seconds;
	step.hardness = 90.0;
	(void) lrg_footstep_get_blow (&step, &seconds);
	/* Gent (1958): 15 times as stiff, so a quarter of the time or so */
	g_assert_cmpfloat (seconds, <, 0.45 * soft);
	step.care = 1.0;
	g_assert_cmpfloat_with_epsilon (lrg_footstep_get_blow (&step, NULL), 0.1 * 1.95 * 0.47, 1e-3);
}

static void
test_bright (void)
{
	const gdouble gravel = brightness_of (LRG_FOOTSTEP_GROUND_GRAVEL), sand = brightness_of (LRG_FOOTSTEP_GROUND_SAND);
	const gdouble mud = brightness_of (LRG_FOOTSTEP_GROUND_MUD), boards = brightness_of (LRG_FOOTSTEP_GROUND_BOARDS), snow = brightness_of (LRG_FOOTSTEP_GROUND_SNOW);

	g_test_message ("sand %.0f Hz, gravel %.0f, mud %.0f, snow %.0f, boards %.0f", sand, gravel, mud, snow, boards);
	g_assert_cmpfloat (sand, >, gravel);
	g_assert_cmpfloat (gravel, >, 1.5 * mud);
	g_assert_cmpfloat (gravel, >, snow);
	g_assert_cmpfloat (mud, >, boards);
}

/* A longer board is lower, water splashes, a slip scrapes, mud smacks as the foot goes. */
static void
test_more (void)
{
	LrgFootstep        step, other;
	g_autofree gfloat *one = NULL, *two = NULL;
	guint              n, m, i, down;
	gdouble            late = 0.0, before = 0.0;

	lrg_footstep_init (&step, LRG_FOOTSTEP_GROUND_STONE);
	other = step;
	other.water = 0.01;
	g_assert_cmpfloat (level_of (&other), >, level_of (&step) + 2.0);
	other = step;
	other.slid = 0.15;
	g_assert_cmpfloat (level_of (&other), >, level_of (&step));
	lrg_footstep_init (&step, LRG_FOOTSTEP_GROUND_MUD);
	step.sunk = 0.04;
	one = lrg_footstep_synthesize (&step, RATE, &n);
	down = (guint) (step.seconds * RATE);
	for (i = 0; i < n; i++)
	{
		if (i > 0.9 * down)
			late += (gdouble) one[i] * one[i];
		else if (i > 0.4 * down && i < 0.7 * down)
			before += (gdouble) one[i] * one[i];
	}
	g_assert_cmpfloat (late, >, 4.0 * before);
	/* the same, and another take */
	two = lrg_footstep_synthesize (&step, RATE, &m);
	g_assert_cmpuint (n, ==, m);
	g_assert_cmpmem (one, n * sizeof *one, two, m * sizeof *two);
	g_free (g_steal_pointer (&two));
	step.seed = 2;
	two = lrg_footstep_synthesize (&step, RATE, &m);
	g_assert_true (memcmp (one, two, n * sizeof *one) != 0);
}

/* The level of a tone that is known, and steps that cannot be. */
static void
test_wild (void)
{
	g_autofree gfloat *tone = g_new (gfloat, RATE);
	g_autoptr(GRand)   rand = g_rand_new_with_seed (3);
	guint              i;

	for (i = 0; i < RATE; i++)
		tone[i] = 0.02f * sqrtf (2.0f) * sinf (2.0f * (gfloat) G_PI * 1000.0f * i / RATE);
	physics_check ("walking", "A tone of 60 dB and 1 kHz, weighted as ears hear", "IEC 61672", "dB", 60.0, lrg_footstep_get_level (tone, RATE, RATE), 1.0);
	for (i = 0; i < RATE; i++)
		tone[i] = 0.02f * sqrtf (2.0f) * sinf (2.0f * (gfloat) G_PI * 100.0f * i / RATE);
	physics_check ("walking", "The same of 100 Hz", "IEC 61672, 19.1 dB less", "dB", 40.9, lrg_footstep_get_level (tone, RATE, RATE), 1.0);
	g_assert_cmpfloat (lrg_footstep_get_level (tone, 0, RATE), ==, 0.0);
	for (i = 0; i < 60; i++)
	{
		LrgFootstep step;
		gdouble    *numbers = &step.weight;
		guint       k;

		lrg_footstep_init (&step, (LrgFootstepGround) g_rand_int_range (rand, -2, 16));
		for (k = 0; k < 11; k++)
			numbers[k] = g_rand_boolean (rand) ? numbers[k] : g_rand_boolean (rand) ? NAN : g_rand_double_range (rand, -5.0, 50.0);
		(void) level_of (&step);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/footstep/louder", test_louder);
	g_test_add_func ("/footstep/soles", test_soles);
	g_test_add_func ("/footstep/blow", test_blow);
	g_test_add_func ("/footstep/bright", test_bright);
	g_test_add_func ("/footstep/more", test_more);
	g_test_add_func ("/footstep/wild", test_wild);
	return g_test_run ();
}
