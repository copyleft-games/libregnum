/* test-condition-water.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Water on a thing and in it: how fast it dries, soaks in, spreads, runs and stands,
 * held against measurements and formulas; which way is down for a thing that is
 * turned and for the parts of a body; rust that creeps under paint and runs down.
 */

#include "lrg-condition-exact.h"
#include "lrg-physics-check.h"

#define WATER 1
#define RUST  2
#define FILM  8

static const gfloat still[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

static LrgConditionHistory *
air_new (gdouble temperature,
         gdouble humidity,
         gdouble wind,
         gdouble rain)
{
	LrgConditionHistory *history = lrg_condition_history_new (0.0);
	LrgConditionWeather  weather;

	lrg_condition_weather_init (&weather);
	weather.temperature = temperature;
	weather.humidity = humidity;
	weather.wind = wind;
	weather.rain = rain;
	lrg_condition_history_set (history, 0.0, &weather);
	return history;
}

static gdouble
all_water (const LrgCondition *thing)
{
	return (lrg_condition_get (thing, WATER) + lrg_condition_get (thing, FILM)) * lrg_condition_get_area (thing);
}

/* A box of that size around the origin, each side with corners of its own; without a
 * lid, and with the sides seen from inside too, a tub. */
static LrgConditionSurface *
box_new (gfloat   wide,
         gfloat   high,
         gboolean tub,
         guint    cells)
{
	static const gint   sides[6][3] = { { 0, 1, 2 }, { 0, 2, 1 }, { 1, 2, 0 }, { 1, 0, 2 }, { 2, 0, 1 }, { 2, 1, 0 } };
	const gfloat        half[3] = { 0.5f * wide, 0.5f * high, 0.5f * wide };
	g_autoptr(GArray)   p = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)   index = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GError)   error = NULL;
	LrgConditionSurface *shape;
	guint               s;
	guint               turn;

	for (turn = 0; turn < (tub ? 2u : 1u); turn++)
		for (s = 0; s < 6; s++)
		{
			/* axis u, axis v, and the one it faces, forwards or back */
			const gint    n = sides[s][2];
			const gfloat  to = s % 2 == 0 ? 1.0f : -1.0f;
			const guint32 first = p->len / 3;
			const guint32 out[6] = { 0, 1, 2, 0, 2, 3 };
			const guint32 in[6] = { 0, 2, 1, 0, 3, 2 };
			guint         k;

			if (tub && n == 1 && to > 0.0f)
				continue;
			for (k = 0; k < 4; k++)
			{
				gfloat       at[3];
				const gfloat scale = turn == 0 ? 1.0f : 0.98f;

				at[sides[s][0]] = half[sides[s][0]] * (k == 1 || k == 2 ? scale : -scale);
				at[sides[s][1]] = half[sides[s][1]] * (k >= 2 ? scale : -scale);
				at[n] = half[n] * to * scale;
				g_array_append_vals (p, at, 3);
			}
			for (k = 0; k < 6; k++)
			{
				const guint32 i = first + (turn == 0 ? out[k] : in[k]);

				g_array_append_val (index, i);
			}
		}
	shape = lrg_condition_surface_new_mesh ((const gfloat *) (gconstpointer) p->data, p->len, NULL,
	                                        (const guint32 *) (gconstpointer) index->data, index->len, cells, &error);
	g_assert_no_error (error);
	return shape;
}

/* ==========================================================================
 * Drying
 * ========================================================================== */

/*
 * Rossi and others, Drying Performance of Fabrics on the Human Body, Materials 18, 2025:
 * eleven fabrics of 10 by 10 cm hung freely at 20 C, 65 % and 0.1 m/s lost 1.6 (+- 0.2)
 * g/(m2 min).  Chau, Tang and Kan, R. Soc. Open Sci. 5, 2018: wet cotton of 157 g/m2 with
 * 87 g/m2 of water lost it evenly for all of the 64 minutes they looked, down to 39.
 */
static void
test_drying (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionHistory) air = air_new (293.15, 0.65, 0.1, 0.0);
	static const gchar *const      stuffs[] = { "cotton", "wool" };
	guint                          k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgCondition) cloth = lrg_condition_new (kinds, 0.01, 0.0);
		LrgConditionTraits      traits;
		gdouble                 before;
		gdouble                 rate;
		gdouble                 half;
		guint                   i;

		g_assert_true (lrg_condition_traits_init (&traits, NULL, (gpointer) stuffs[k], k == 0 ? 7e-4 : 6.4e-4));
		lrg_condition_set (cloth, WATER, traits.capacity);
		before = all_water (cloth) / 0.01;
		lrg_condition_advance (cloth, &traits, air, 1.0, 3600.0, NULL);
		rate = (before - all_water (cloth) / 0.01) / 60.0;
		physics_check ("condition", k == 0 ? "Wet cotton hung up at 20 C, 65 %, 0.1 m/s loses" : "Wet wool the same",
		               "Rossi and others 2025, measured, 1.6 +- 0.2", "g/(m2 min)", 1.6, rate * 1e3, 0.2);

		/* all of the way down even, then ever slower: 5 % are left long after */
		for (i = 1; i < 100 && all_water (cloth) > 0.5 * 0.01 * before; i++)
			lrg_condition_advance (cloth, &traits, air, 1.0, 3600.0 + i * 600.0, NULL);
		half = all_water (cloth);
		lrg_condition_advance (cloth, &traits, air, 1.0, lrg_condition_get_time (cloth) + 600.0, NULL);
		g_assert_cmpfloat_with_epsilon ((half - all_water (cloth)) / 0.01 / 10.0, rate, 0.01 * rate);
	}
	{
		g_autoptr(LrgCondition) cloth = lrg_condition_new (kinds, 0.0144, 0.0);
		LrgConditionTraits      traits;
		gdouble                 quarter[4];
		gdouble                 before = 0.087;
		guint                   i;

		g_assert_true (lrg_condition_traits_init (&traits, NULL, (gpointer) "cotton", 2.8e-4));
		/* it lay on a bench: one side, and the rate they found */
		traits.sides = 0.0108e-3 / 60.0 / 0.0144 / 1.2e-5 * 0.5;
		lrg_condition_set (cloth, WATER, before);
		for (i = 0; i < 4; i++)
		{
			lrg_condition_advance (cloth, &traits, air, 1.0, (i + 1) * 960.0, NULL);
			quarter[i] = before - all_water (cloth) / 0.0144;
			before = all_water (cloth) / 0.0144;
		}
		physics_check ("condition", "Cotton with 87 g/m2 loses in the fourth quarter of an hour by the first", "Chau and others 2018, a straight line",
		               "", 1.0, quarter[3] / quarter[0], 0.05);
	}
}

/* ==========================================================================
 * Going in and along
 * ========================================================================== */

/* A strip with its end in water drinks S t^1/2 (Philip 1957), whatever makes it so. */
static void
test_soaking (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) strip = lrg_condition_surface_new_grid (200, 2, 0.2, 0.002);
	g_autoptr(LrgCondition)        thing = lrg_condition_new_on (kinds, strip, 0.0);
	g_autoptr(LrgConditionHistory) damp = air_new (293.15, 1.0, 0.0, 0.0);
	const gfloat                   none[3] = { 0.0f, 0.0f, 0.0f };
	LrgConditionTraits             cotton;
	gdouble                        drunk = 0.0;
	gdouble                        early = 0.0;
	guint                          i;

	g_assert_true (lrg_condition_traits_init (&cotton, NULL, (gpointer) "cotton", 4e-4));
	/* lying flat: no weight along it */
	lrg_condition_set_pose (thing, still, 1, none);
	for (i = 1; i <= 6000; i++)
	{
		guint row;

		for (row = 0; row < 2; row++)
		{
			const gfloat  end[3] = { 0.0005f, -0.0005f - 0.001f * (gfloat) row, 0.0f };
			const gdouble misses = cotton.capacity - lrg_condition_get_at (thing, WATER, lrg_condition_surface_find_cell (strip, end));

			if (misses > 0.0)
				drunk += lrg_condition_add (thing, WATER, end, 1e-4, misses * 1e-6);
		}
		lrg_condition_advance (thing, &cotton, damp, 1.0, i * 0.05, NULL);
		if (i == 1500)
			early = drunk;
	}
	/* by the section of the strip, 2 mm by 0.4 mm */
	physics_check ("condition", "A strip of cotton with its end in water has drunk after 5 minutes, by S t^1/2", "Philip 1957", "", 1.0,
	               drunk / (0.002 * 4e-4 * cotton.uptake * sqrt (300.0)), 0.06);
	physics_check ("condition", "That after 300 s by that after 75 s", "Philip 1957, the root of the time", "", 2.0, drunk / early, 0.15);

	/* through a thick wall, as one record, in one step and in many */
	{
		g_autoptr(LrgCondition) once = lrg_condition_new (kinds, 1.0, 0.0);
		g_autoptr(LrgCondition) often = lrg_condition_new (kinds, 1.0, 0.0);
		LrgConditionTraits      brick;

		g_assert_true (lrg_condition_traits_init (&brick, NULL, (gpointer) "brick", 0.1));
		brick.puddle = brick.film = 100.0;
		(void) lrg_condition_add (once, FILM, NULL, 0.0, 50.0);
		(void) lrg_condition_add (often, FILM, NULL, 0.0, 50.0);
		lrg_condition_advance (once, &brick, damp, 1.0, 3600.0, NULL);
		for (i = 1; i <= 100; i++)
			lrg_condition_advance (often, &brick, damp, 1.0, i * 36.0, NULL);
		physics_check ("condition", "A brick wall under water drinks in an hour", "S t^1/2, S = 0.2 of the library", "kg/m2",
		               brick.uptake * 60.0, lrg_condition_get (once, WATER), 0.01);
		g_assert_cmpfloat_with_epsilon (lrg_condition_get (often, WATER), lrg_condition_get (once, WATER), 1e-6);
	}
}

/* On an upright plate in the rain the film is as thick as Nusselt has it, and a puddle
 * on a level one as deep as de Gennes has it. */
static void
test_running_and_standing (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) sheet = lrg_condition_surface_new_grid (64, 64, 1.0, 1.0);
	const gfloat                   middle[3] = { 0.5f, -0.5f, 0.0f };
	LrgConditionTraits             steel;
	guint                          i;

	g_assert_true (lrg_condition_traits_init (&steel, NULL, (gpointer) "mild-steel", 2e-3));
	{
		g_autoptr(LrgCondition)        plate = lrg_condition_new_on (kinds, sheet, 0.0);
		g_autoptr(LrgConditionHistory) rain = air_new (293.15, 1.0, 0.0, 50.0 / 3600.0);
		gdouble                        film = 0.0;

		(void) lrg_condition_add (plate, FILM, middle, 0.05, 0.001);
		for (i = 1; i <= 1500; i++)
			lrg_condition_advance (plate, &steel, rain, 0.0, i * 0.1, NULL);
		for (i = 0; i < 64; i++)
		{
			const gfloat at[3] = { ((gfloat) i + 0.5f) / 64.0f, -45.5f / 64.0f, 0.0f };

			film += lrg_condition_get_at (plate, FILM, lrg_condition_surface_find_cell (sheet, at)) / 64.0;
		}
		physics_check ("condition", "Film on a steel plate in 50 mm/h, 0.71 m below its top", "Nusselt 1916, (3 nu q / g)^1/3, and what clings", "mm",
		               1e3 * cbrt (3.0 * 1e-6 * 50.0 / 3600.0 * 1e-3 * 0.71 / 9.81) + steel.film, film, 0.02);
	}
	{
		/* a box with 3 litres on its lid of a quarter of a square metre, and tilted */
		g_autoptr(LrgConditionSurface) box = box_new (0.5f, 0.3f, FALSE, 2000);
		g_autoptr(LrgCondition)        thing = lrg_condition_new_on (kinds, box, 0.0);
		g_autoptr(LrgConditionHistory) damp = air_new (293.15, 1.0, 0.0, 0.0);
		const gfloat                   top[3] = { 0.0f, 0.15f, 0.0f };
		const gfloat                   tilted[16] = { 0.707f, 0.707f, 0, 0, -0.707f, 0.707f, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
		LrgConditionFlows              flows;
		gdouble                        off = 0.0;
		gdouble                        depth;

		(void) lrg_condition_add (thing, FILM, top, 0.2, 3.0);
		for (i = 1; i <= 1200; i++)
		{
			lrg_condition_advance (thing, &steel, damp, 1.0, i * 0.1, &flows);
			off += flows.dripped;
		}
		depth = lrg_condition_get_at (thing, FILM, lrg_condition_surface_find_cell (box, top));
		physics_check ("condition", "Water that stands on a level steel plate", "de Gennes, 2 lc sin (angle / 2)", "mm",
		               2.0 * 2.73 * sin (0.5 * 65.0 * G_PI / 180.0), depth, 0.5);
		g_assert_cmpfloat_with_epsilon (all_water (thing) + off, 3.0, 1e-3);
		g_assert_cmpfloat (off, >, 1.8);

		/* in one step it is the same */
		{
			g_autoptr(LrgCondition) once = lrg_condition_new_on (kinds, box, 0.0);

			(void) lrg_condition_add (once, FILM, top, 0.2, 3.0);
			lrg_condition_advance (once, &steel, damp, 1.0, 3600.0 * 5.0, &flows);
			g_assert_cmpfloat_with_epsilon (all_water (once) + flows.dripped, 3.0, 1e-3);
			g_assert_cmpfloat_with_epsilon (all_water (once), all_water (thing), 0.15 * all_water (thing));
		}

		/* tilted by 45 degrees only a film stays */
		lrg_condition_set_pose (thing, tilted, 1, NULL);
		for (i = 1; i <= 1200; i++)
			lrg_condition_advance (thing, &steel, damp, 1.0, 120.0 + i * 0.1, NULL);
		g_assert_cmpfloat (lrg_condition_get_at (thing, FILM, lrg_condition_surface_find_cell (box, top)), <, 0.1);
	}
	{
		/* a tub 20 cm deep keeps what is poured into it, until it is turned over */
		g_autoptr(LrgConditionSurface) tub = box_new (0.4f, 0.2f, TRUE, 2000);
		g_autoptr(LrgCondition)        thing = lrg_condition_new_on (kinds, tub, 0.0);
		g_autoptr(LrgConditionHistory) damp = air_new (293.15, 1.0, 0.0, 0.0);
		const gfloat                   floor[3] = { 0.0f, -0.098f, 0.0f };
		const gfloat                   over[16] = { 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1 };
		LrgConditionFlows              flows;

		(void) lrg_condition_add (thing, FILM, floor, 0.1, 10.0);
		for (i = 1; i <= 100; i++)
			lrg_condition_advance (thing, &steel, damp, 1.0, i * 0.5, NULL);
		lrg_condition_advance (thing, &steel, damp, 1.0, 86400.0, NULL);
		g_test_message ("of 10 litres in a tub %.2f are there a day later", all_water (thing));
		g_assert_cmpfloat (all_water (thing), >, 9.5);
		lrg_condition_set_pose (thing, over, 1, NULL);
		for (i = 1; i <= 600; i++)
			lrg_condition_advance (thing, &steel, damp, 1.0, 86400.0 + i * 0.5, &flows);
		g_assert_cmpfloat (all_water (thing), <, 0.2);
	}
}

/* ==========================================================================
 * Down
 * ========================================================================== */

/* How far down, in the world, the middle of the water is from where it was thrown. */
static void
middle_of (const LrgCondition  *thing,
           LrgConditionSurface *shape,
           gdouble             *middle)
{
	gdouble all = 0.0;
	guint   i;
	guint   j;

	middle[0] = middle[1] = middle[2] = 0.0;
	for (i = 0; i < lrg_condition_surface_get_n_cells (shape); i++)
	{
		gfloat        p[3];
		gdouble       area;
		gdouble       w;

		(void) lrg_condition_surface_get_cell (shape, i, p, &area);
		w = (lrg_condition_get_at (thing, WATER, i) + lrg_condition_get_at (thing, FILM, i)) * area;
		for (j = 0; j < 3; j++)
			middle[j] += p[j] * w;
		all += w;
	}
	for (j = 0; j < 3; j++)
		middle[j] /= all;
}

/* An arm that hangs, and one that is raised: water runs to the hand, and to the
 * shoulder; without gravity it stays.  With two parts the elbow is the lowest. */
static void
test_down (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) arm = lrg_condition_surface_new_grid (16, 96, 0.1, 0.6);
	g_autoptr(LrgConditionHistory) damp = air_new (293.15, 1.0, 0.0, 0.0);
	const gfloat                   at[3] = { 0.05f, -0.3f, 0.0f };
	const gfloat                   raised[16] = { 1, 0, 0, 0, 0, -1, 0, 0, 0, 0, -1, 0, 0, 0, 0, 1 };
	const gfloat                   aside[16] = { 0, 1, 0, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
	const gfloat                   none[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                   corners[6] = { 0.05f, -0.1f, 0.0f, 0.05f, -0.5f, 0.0f };
	const guint8                   parts[2] = { 0, 1 };
	gfloat                         bent[32];
	LrgConditionTraits             skin;
	guint                          pose;
	guint                          i;

	g_assert_true (lrg_condition_traits_init (&skin, NULL, (gpointer) "skin", 5e-3));
	for (pose = 0; pose < 4; pose++)
	{
		g_autoptr(LrgCondition) thing = lrg_condition_new_on (kinds, arm, 0.0);
		gdouble                 middle[3];

		if (pose > 0)
			lrg_condition_set_pose (thing, pose == 1 ? raised : pose == 2 ? aside : still, 1, pose == 3 ? none : NULL);
		(void) lrg_condition_add (thing, FILM, at, 0.03, 0.002);
		for (i = 1; i <= 40; i++)
			lrg_condition_advance (thing, &skin, damp, 1.0, i * 0.1, NULL);
		middle_of (thing, arm, middle);
		g_test_message ("pose %u: the water is at %.3f %.3f", pose, middle[0], middle[1]);
		if (pose == 0)
			g_assert_cmpfloat (middle[1], <, -0.35);
		else if (pose == 1)
			g_assert_cmpfloat (middle[1], >, -0.25);
		else
			g_assert_cmpfloat_with_epsilon (middle[1], -0.3, 0.02);
		/* x points up then: to the lower edge */
		if (pose == 2)
			g_assert_cmpfloat (middle[0], <, 0.035);
	}

	/* bent up at the elbow: from both sides it comes to the middle, and drips there */
	lrg_condition_surface_set_parts (arm, corners, 6, parts);
	memcpy (bent, still, sizeof still);
	memcpy (bent + 16, raised, sizeof raised);
	bent[16 + 13] = -0.6f;
	{
		g_autoptr(LrgCondition) thing = lrg_condition_new_on (kinds, arm, 0.0);
		const gfloat            upper[3] = { 0.05f, -0.15f, 0.0f };
		const gfloat            lower[3] = { 0.05f, -0.45f, 0.0f };
		gdouble                 middle = 0.0;
		gdouble                 all = 0.0;

		lrg_condition_set_pose (thing, bent, 2, NULL);
		(void) lrg_condition_add (thing, FILM, upper, 0.03, 0.002);
		(void) lrg_condition_add (thing, FILM, lower, 0.03, 0.002);
		for (i = 1; i <= 100; i++)
			lrg_condition_advance (thing, &skin, damp, 1.0, i * 0.1, NULL);
		for (i = 0; i < lrg_condition_surface_get_n_cells (arm); i++)
		{
			gfloat        p[3];
			const gdouble w = lrg_condition_get_at (thing, FILM, i);

			(void) lrg_condition_surface_get_cell (arm, i, p, NULL);
			all += w;
			middle += w * fabs (p[1] + 0.3);
		}
		g_test_message ("bent: %.3f m from the elbow in the mean", middle / all);
		g_assert_cmpfloat (middle / all, <, 0.1);
	}
}

/* A glass of water on hanging cotton: wet below more than above, in tongues of uneven
 * length; and all of it is there. */
static void
test_tongues (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) sheet = lrg_condition_surface_new_grid (64, 80, 0.8, 1.0);
	g_autoptr(LrgCondition)        thing = lrg_condition_new_on (kinds, sheet, 0.0);
	g_autoptr(LrgConditionHistory) air = air_new (293.15, 0.6, 0.5, 0.0);
	const gfloat                   at[3] = { 0.4f, -0.35f, 0.0f };
	LrgConditionTraits             cotton;
	LrgConditionFlows              flows;
	gdouble                        gone = 0.0;
	gdouble                        above;
	gdouble                        below;
	guint                          shortest = 80;
	guint                          longest = 0;
	guint                          i;

	g_assert_true (lrg_condition_traits_init (&cotton, NULL, (gpointer) "cotton", 4e-4));
	(void) lrg_condition_add (thing, FILM, at, 0.12, 0.060);
	for (i = 1; i <= 300; i++)
	{
		lrg_condition_advance (thing, &cotton, air, 1.0, i * 0.1, &flows);
		gone += flows.dripped + flows.dried;
	}
	for (i = 24; i < 40; i++)
	{
		guint end = 0;
		guint y;

		for (y = 0; y < 80; y++)
		{
			const gfloat p[3] = { ((gfloat) i + 0.5f) * 0.0125f, -((gfloat) y + 0.5f) * 0.0125f, 0.0f };

			if (lrg_condition_get_at (thing, WATER, lrg_condition_surface_find_cell (sheet, p)) > 0.3 * cotton.capacity)
				end = y;
		}
		shortest = MIN (shortest, end);
		longest = MAX (longest, end);
	}
	g_test_message ("tongues end between %.2f and %.2f m", shortest * 0.0125, longest * 0.0125);
	g_assert_cmpuint (longest, >=, shortest + 6);

	for (i = 1; i <= 120; i++)
	{
		lrg_condition_advance (thing, &cotton, air, 1.0, 30.0 + i * 30.0, &flows);
		gone += flows.dripped + flows.dried;
	}
	g_assert_cmpfloat_with_epsilon (all_water (thing) + gone, 0.060, 1e-4);
	{
		const gfloat high[3] = { 0.4f, -0.30f, 0.0f };
		const gfloat low[3] = { 0.4f, -0.50f, 0.0f };

		above = lrg_condition_get_at (thing, WATER, lrg_condition_surface_find_cell (sheet, high));
		below = lrg_condition_get_at (thing, WATER, lrg_condition_surface_find_cell (sheet, low));
	}
	g_test_message ("an hour later %.0f g/m2 above, %.0f below", above * 1e3, below * 1e3);
	g_assert_cmpfloat (below, >, 1.3 * above);
}

/* Somebody looks away two seconds after the splash and comes back a quarter of an hour
 * later: as much is in it as if he had stayed. */
static void
test_looks_away (void)
{
	static const gchar *const      stuffs[] = { "cotton", "wool", "oak", "waxed-cotton" };
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) sheet = lrg_condition_surface_new_grid (64, 80, 0.8, 1.0);
	g_autoptr(LrgConditionHistory) air = air_new (294.0, 0.55, 0.6, 0.0);
	const gfloat                   at[3] = { 0.4f, -0.36f, 0.0f };
	guint                          k;

	for (k = 0; k < G_N_ELEMENTS (stuffs); k++)
	{
		g_autoptr(LrgCondition) seen = lrg_condition_new_on (kinds, sheet, 0.0);
		LrgConditionTraits      traits;
		gdouble                 stayed = 0.0;
		guint                   way;
		guint                   i;

		g_assert_true (lrg_condition_traits_init (&traits, NULL, (gpointer) stuffs[k], k == 1 ? 1.5e-3 : k == 2 ? 0.02 : 5e-4));
		(void) lrg_condition_add (seen, FILM, at, 0.12, 0.150);
		for (i = 1; i <= 20; i++)
			lrg_condition_advance (seen, &traits, air, 1.0, i * 0.1, NULL);
		for (way = 0; way < 4; way++)
		{
			g_autoptr(LrgCondition) thing = lrg_condition_copy (seen);

			/* and as it is remembered: it counts to a hundredth of what is there */
			if (way == 1)
			{
				g_autoptr(GBytes) bytes = lrg_condition_to_bytes (thing);

				g_clear_pointer (&thing, lrg_condition_free);
				thing = lrg_condition_new_from_bytes (kinds, sheet, 0.0, bytes, NULL);
				g_assert_nonnull (thing);
			}
			/* in small steps, in one, in one with fewer spots, in one as one record, which
			 * does not know the way water took: that is good to a half */
			if (way >= 2)
				lrg_condition_set_detail (thing, way == 2 ? 256 : 1);
			for (i = 1; way == 0 && i < 9000; i++)
				lrg_condition_advance (thing, &traits, air, 1.0, 2.0 + i * 0.1, NULL);
			lrg_condition_advance (thing, &traits, air, 1.0, 902.0, NULL);
			if (way == 0)
				stayed = all_water (thing);
			g_test_message ("%s, way %u: %.1f g", stuffs[k], way, all_water (thing) * 1e3);
			g_assert_cmpfloat_with_epsilon (all_water (thing), stayed, (way < 3 ? 0.25 : 0.5) * stayed + 1.5e-3);
		}
	}
}

/* What the user of a rain jacket sees: hardly anything goes in, it runs off. */
static void
test_wax (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) sheet = lrg_condition_surface_new_grid (64, 80, 0.8, 1.0);
	g_autoptr(LrgCondition)        thing = lrg_condition_new_on (kinds, sheet, 0.0);
	const gfloat                   at[3] = { 0.4f, -0.35f, 0.0f };
	LrgConditionTraits             waxed;
	guint                          i;

	g_assert_true (lrg_condition_traits_init (&waxed, NULL, (gpointer) "waxed-cotton", 6e-4));
	(void) lrg_condition_add (thing, FILM, at, 0.12, 0.150);
	for (i = 1; i <= 300; i++)
		lrg_condition_advance (thing, &waxed, NULL, 1.0, i * 0.1, NULL);
	g_test_message ("of 150 g %.1f g are on it and %.1f g in it", lrg_condition_get (thing, FILM) * 800.0, lrg_condition_get (thing, WATER) * 800.0);
	g_assert_cmpfloat (all_water (thing), <, 0.05 * 0.150);
}

/* ==========================================================================
 * Rust
 * ========================================================================== */

/* From a scratch it goes under the paint, as far in one step as in many, and rain takes
 * some of it down in streaks. */
static void
test_creep (void)
{
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	g_autoptr(LrgConditionSurface) sheet = lrg_condition_surface_new_grid (96, 96, 0.48, 0.48);
	const guint                    paint = (guint) lrg_condition_kinds_find_layer (kinds, "paint");
	const guint                    stain = (guint) lrg_condition_kinds_find_layer (kinds, "rust-stain");
	LrgConditionTraits             steel;
	gdouble                        open[2] = { 0.0, 0.0 };
	guint                          way;

	g_assert_true (lrg_condition_traits_init (&steel, NULL, (gpointer) "mild-steel", 2e-3));
	for (way = 0; way < 3; way++)
	{
		g_autoptr(LrgCondition)        plate = lrg_condition_new_on (kinds, sheet, 0.0);
		g_autoptr(LrgConditionHistory) air = air_new (283.15, 0.9, 1.0, way == 2 ? 1e-5 : 0.0);
		const guint                    steps = way == 0 ? 1 : 20;
		gdouble                        lost;
		gdouble                        first = 0.0;
		guint                          i;

		lrg_condition_add_layer (plate, paint, NULL, 0.0, 0.1 * 0.48 * 0.48, 0.0);
		/* a scratch across, a spot wide, high up */
		for (i = 0; i < 96; i++)
		{
			const gfloat at[3] = { ((gfloat) i + 0.5f) * 0.005f, -0.1025f, 0.0f };

			(void) lrg_condition_wipe (plate, at, 0.003, 1.0);
		}
		for (i = 0; i < lrg_condition_surface_get_n_cells (sheet); i++)
			first += lrg_condition_get_layer (plate, 0, (gint) i, NULL, NULL) < 0.025 ? 1.0 : 0.0;
		for (i = 1; i <= steps; i++)
			lrg_condition_advance (plate, &steel, air, 0.0, 20.0 * EXACT_YEAR * i / steps, NULL);
		lost = lrg_condition_get_at (plate, RUST, lrg_condition_surface_find_cell (sheet, (const gfloat[3]) { 0.2425f, -0.1025f, 0.0f }));
		if (way < 2)
		{
			for (i = 0; i < lrg_condition_surface_get_n_cells (sheet); i++)
				open[way] += lrg_condition_get_layer (plate, 0, (gint) i, NULL, NULL) < 0.025 ? 1.0 : 0.0;
			/* rows on both sides, 5 mm each */
			g_test_message ("%2u steps: %.0f um lost, open %.1f mm to each side, from %.1f", steps, lost * 1e6,
			                (open[way] / 96.0 - 1.0) * 2.5, (first / 96.0 - 1.0) * 2.5);
			{
				/* 12 times what bare steel loses in a first year of 4000 damp hours, a year of these;
				 * it is damp all the time */
				const gdouble far = 12.0 * steel.corrosion * pow (4000.0 / 8766.0, steel.corrosion_power) * 20.0 * 8766.0 / 4000.0;

				g_assert_cmpfloat ((open[way] / 96.0 - 1.0) * 2.5e-3, >, 0.6 * far);
				g_assert_cmpfloat ((open[way] / 96.0 - 1.0) * 2.5e-3, <, 1.5 * far);
			}
			continue;
		}
		{
			gdouble above = 0.0;
			gdouble below = 0.0;
			guint   k;

			for (k = 0; k < lrg_condition_get_n_layers (plate); k++)
			{
				guint kind;

				(void) lrg_condition_get_layer (plate, k, -1, &kind, NULL);
				for (i = 0; kind == stain && i < lrg_condition_surface_get_n_cells (sheet); i++)
				{
					gfloat p[3];

					(void) lrg_condition_surface_get_cell (sheet, i, p, NULL);
					if (p[1] > -0.06f)
						above += lrg_condition_get_layer (plate, k, (gint) i, NULL, NULL);
					else if (p[1] < -0.16f)
						below += lrg_condition_get_layer (plate, k, (gint) i, NULL, NULL);
				}
			}
			g_test_message ("stains: %.3g above the scratch, %.3g below", above, below);
			g_assert_cmpfloat (below, >, 1.0);
			g_assert_cmpfloat (above, <, 1e-3 * below);
		}
	}
	g_assert_cmpfloat_with_epsilon (open[0], open[1], 0.25 * open[1]);

	/* sixty years in one step leave as much of the streaks as sixty steps do */
	{
		gdouble left[2] = { 0.0, 0.0 };
		guint   often;

		for (often = 0; often < 2; often++)
		{
			g_autoptr(LrgCondition)        plate = lrg_condition_new_on (kinds, sheet, 0.0);
			g_autoptr(LrgConditionHistory) air = air_new (283.15, 0.9, 1.0, 800.0 / EXACT_YEAR);
			const gfloat                   at[3] = { 0.24f, -0.1f, 0.0f };
			guint                          i;

			lrg_condition_add_layer (plate, paint, NULL, 0.0, 0.1 * 0.48 * 0.48, 0.0);
			(void) lrg_condition_wipe (plate, at, 0.02, 1.0);
			for (i = 1; i <= (often != 0 ? 60u : 1u); i++)
				lrg_condition_advance (plate, &steel, air, 0.0, 60.0 * EXACT_YEAR * i / (often != 0 ? 60 : 1), NULL);
			for (i = 0; i < lrg_condition_get_n_layers (plate); i++)
			{
				guint         kind;
				const gdouble amount = lrg_condition_get_layer (plate, i, -1, &kind, NULL);

				left[often] += kind == stain ? amount : 0.0;
			}
		}
		g_test_message ("stains after 60 years: %.3g in one step, %.3g in sixty", left[0], left[1]);
		g_assert_cmpfloat (left[1], >, 1e-4);
		g_assert_cmpfloat (left[0], >, 0.4 * left[1]);
		g_assert_cmpfloat (left[0], <, 2.5 * left[1]);
	}
}

/* ==========================================================================
 * Nothing is lost
 * ========================================================================== */

/* Any shape, any stuff, steps of a millisecond to ten years, two liquids, turned over
 * and made coarse at any moment: what came is there or has left. */
static void
test_mass (void)
{
	static const gchar *const      stuffs[] = { "cotton", "wool", "waxed-cotton", "mild-steel", "oak", "concrete", "skin", "sand", "ice", "felt" };
	g_autoptr(LrgConditionKinds)   kinds = lrg_condition_kinds_new ();
	const gint                     other = lrg_condition_kinds_add_liquid (kinds, "ethanol", NULL);
	guint32                        state = 77;
	gdouble                        worst = 0.0;
	guint                          run;

	g_assert_cmpint (other, >, 0);
#define ANY (exact_random (&state) % 100000 / 100000.0)
	for (run = 0; run < 150; run++)
	{
		const gdouble                  wide = 0.02 + 3.0 * ANY;
		const gdouble                  high = 0.02 + 3.0 * ANY;
		g_autoptr(LrgConditionSurface) shape = run % 5 == 4 ? box_new ((gfloat) wide, (gfloat) high, run % 2 == 0, 300)
		                                                    : lrg_condition_surface_new_grid (2 + exact_random (&state) % 60, 2 + exact_random (&state) % 60, wide, high);
		g_autoptr(LrgCondition)        thing = lrg_condition_new_on (kinds, shape, 0.0);
		g_autoptr(LrgConditionHistory) history = lrg_condition_history_new (0.0);
		const gdouble                  area = lrg_condition_surface_get_area (shape);
		LrgConditionTraits             traits;
		gdouble                        came = 0.0;
		gdouble                        left = 0.0;
		gdouble                        now = 0.0;
		guint                          i;

		g_assert_true (lrg_condition_traits_init (&traits, NULL, (gpointer) stuffs[run % G_N_ELEMENTS (stuffs)], pow (10.0, -4.0 + 3.0 * ANY)));
		for (i = 0; i < 30; i++)
		{
			LrgConditionWeather weather;
			LrgConditionFlows   flows;
			const gdouble       turn = 2.0 * G_PI * ANY;
			const gfloat        at[3] = { (gfloat) (wide * ANY), (gfloat) (-high * ANY), 0.0f };
			const gfloat        pose[16] = { (gfloat) cos (turn), (gfloat) sin (turn), 0, 0, (gfloat) -sin (turn), (gfloat) cos (turn), 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

			lrg_condition_weather_init (&weather);
			weather.rain = ANY < 0.3 ? 0.02 * ANY : 0.0;
			weather.temperature = 250.0 + 60.0 * ANY;
			weather.humidity = ANY;
			weather.wind = 10.0 * ANY;
			lrg_condition_history_set (history, now, &weather);
			if (ANY < 0.7)
				came += lrg_condition_add (thing, i % 3 == 0 ? (guint) other : i % 3 == 1 ? WATER : FILM, at, 0.3 * ANY, 2.0 * area * ANY);
			if (ANY < 0.3)
				lrg_condition_set_pose (thing, pose, 1, NULL);
			lrg_condition_set_detail (thing, 1u << (exact_random (&state) % 13));
			now += pow (10.0, -3.0 + 11.5 * ANY * ANY);
			lrg_condition_advance (thing, &traits, history, 0.0, now, &flows);
			came += flows.soaked;
			left += flows.dripped + flows.dried;
		}
		left += all_water (thing) + lrg_condition_get (thing, (guint) other) * area;
		worst = MAX (worst, fabs (came - left) / came);
	}
#undef ANY
	g_test_message ("the worst of 150: %.1e of what came", worst);
	g_assert_cmpfloat (worst, <, 1e-4);
}

/* Given all over and nowhere in particular a film runs off as one does that was poured
 * somewhere: as sheets of water drain, 2/3 (nu L / g t)^1/2 (Jeffreys 1930), and as much in
 * one long step as in many short ones. */
static void
test_film_all_over (void)
{
	static const guint         steps[] = { 1, 5, 300 };
	g_autoptr(LrgConditionKinds) kinds = lrg_condition_kinds_new ();
	gdouble                    left[G_N_ELEMENTS (steps)];
	guint                      i, k;

	for (i = 0; i < G_N_ELEMENTS (steps); i++)
	{
		g_autoptr(LrgConditionSurface) sheet = lrg_condition_surface_new_grid (32, 32, 0.8, 0.8);
		g_autoptr(LrgConditionHistory) air = air_new (293.15, 1.0, 0.0, 0.0);
		g_autoptr(LrgCondition)        thing = lrg_condition_new_on (kinds, sheet, 0.0);
		LrgConditionTraits             steel;

		g_assert_true (lrg_condition_traits_init (&steel, NULL, (gpointer) "mild-steel", 0.003));
		(void) lrg_condition_add (thing, FILM, NULL, 0.0, 0.128);
		for (k = 1; k <= steps[i]; k++)
			lrg_condition_advance (thing, &steel, air, 0.0, 5.0 * k / steps[i], NULL);
		left[i] = lrg_condition_get (thing, FILM);
		g_assert_cmpfloat (fabs (left[i] - left[0]), <, 0.02 * left[0]);
	}
	physics_check ("condition", "0.2 kg/m2 of water all over a sheet of 0.8 m that stands, after 5 s", "Jeffreys 1930, 2/3 (nu L / g t)^1/2", "g/m2",
	               1e6 * 2.0 / 3.0 * sqrt (1.0e-6 * 0.8 / (9.80665 * 5.0)), 1e3 * left[0], 15.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/condition-water/drying", test_drying);
	g_test_add_func ("/condition-water/soaking", test_soaking);
	g_test_add_func ("/condition-water/running", test_running_and_standing);
	g_test_add_func ("/condition-water/film-all-over", test_film_all_over);
	g_test_add_func ("/condition-water/down", test_down);
	g_test_add_func ("/condition-water/tongues", test_tongues);
	g_test_add_func ("/condition-water/looks-away", test_looks_away);
	g_test_add_func ("/condition-water/wax", test_wax);
	g_test_add_func ("/condition-water/creep", test_creep);
	g_test_add_func ("/condition-water/mass", test_mass);
	return g_test_run ();
}
