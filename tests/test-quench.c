/* test-quench.c - fires that are fought: against published numbers, and in levels
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <glib/gstdio.h>
#include <math.h>
#include <raylib.h>
#include <rlgl.h>
#include <string.h>

#include "lrg-physics-check.h"

#define DT   (1.0f / 60.0f)
#define WIDE 960
#define HIGH 540

static GrlWindow *window;

/* ==========================================================================
 * The law
 * ========================================================================== */

/* s until @rate kg/s have put it out, or 1e9 when @most kg do not */
static gdouble
time_out (const LrgQuenchFire *fire,
          LrgQuenchAgent       agent,
          gdouble              rate,
          gdouble              most,
          LrgQuenchState      *out_state)
{
	LrgQuenchState state;
	LrgQuenching   what;
	gdouble        given = 0.0;
	guint          i;

	lrg_quench_state_init (&state);
	for (i = 1; given < most; i++)
	{
		lrg_quench_give (&state, agent, rate / 60.0);
		given += rate / 60.0;
		if (lrg_quench_step (&state, fire, 1.0 / 60.0, &what))
		{
			if (out_state != NULL)
				*out_state = state;
			return (gdouble) i / 60.0;
		}
	}
	if (out_state != NULL)
		*out_state = state;
	return 1e9;
}

/* Bryan and Smith 1945, as Särdqvist 1999 has them in table 2: a crib of 7.03 m2 of pine and a
 * jet of so many l/s; under control after so many seconds. */
static void
test_cribs (void)
{
	static const gdouble table[][2] = {
		{ 0.0118, 1040 }, { 0.0135, 700 }, { 0.0157, 336 }, { 0.0188, 216 }, { 0.0250, 100 }, { 0.0409, 49 }, { 0.0127, 1570 }, { 0.0129, 826 },
		{ 0.0144, 780 }, { 0.0144, 540 }, { 0.0166, 456 }, { 0.0173, 318 }, { 0.0210, 150 }, { 0.0250, 107 }, { 0.0401, 46 }
	};
	LrgQuenchFire fire;
	guint         i;

	lrg_quench_fire_init (&fire, LRG_QUENCH_FUEL_SOLIDS, 0.8e6, 0.78);
	fire.area = 7.03;
	/* "the least that puts it out is 0.011 l/s" */
	g_assert_cmpfloat_with_epsilon (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_WATER_JET), 0.011, 0.0005);
	for (i = 0; i < G_N_ELEMENTS (table); i++)
	{
		const gdouble t = time_out (&fire, LRG_QUENCH_AGENT_WATER_JET, table[i][0], 100.0, NULL);

		g_test_message ("%.4f l/s: %.0f s, measured %.0f", table[i][0], t, table[i][1]);
		/* 0.21 kg/m2 is fitted to this table, so only that one law does for all rates is a check */
		if (i == 4)
			physics_check ("fire", "0.025 l/s of water on a wood crib of 7 m2 puts it out (constant fitted to this series)", "Bryan and Smith 1945, in Sardqvist 1999", "s", table[i][1], t, 0.4 * table[i][1]);
		/* the four that barely do it differ among themselves by a factor of two */
		if (table[i][0] >= 0.0157)
		{
			g_assert_cmpfloat (t, >, 0.55 * table[i][1]);
			g_assert_cmpfloat (t, <, 1.5 * table[i][1]);
		}
		else
			g_assert_cmpfloat (t, <, 3.5 * table[i][1]);
	}
	g_assert_cmpfloat (time_out (&fire, LRG_QUENCH_AGENT_WATER_JET, 0.010, 50.0, NULL), ==, 1e9);

	/* Rasbash 1986: 1.3 to 3 g/m2 s for wood; by its heat that is about 0.02 kg/s for a MW */
	lrg_quench_fire_init (&fire, LRG_QUENCH_FUEL_AUTO, 1e6, 1.0);
	g_assert_cmpfloat (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_WATER_SPRAY) / fire.area, >, 1.3e-3);
	g_assert_cmpfloat (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_WATER_SPRAY) / fire.area, <, 3.0e-3);
	g_assert_cmpfloat (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_WATER_SPRAY), >, 0.010);
	g_assert_cmpfloat (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_WATER_SPRAY), <, 0.025);
	/* O'Dogherty, quoted there: 6 g/m2 s take about a minute */
	{
		const gdouble t = time_out (&fire, LRG_QUENCH_AGENT_WATER_SPRAY, 6e-3 * fire.area, 100.0, NULL);

		physics_check ("fire", "6 g/m2 s of water spray on burning wood", "O'Dogherty, in Rasbash 1986: about a minute", "s", 60.0, t, 30.0);
	}
	/* Magee and Reitz: what else shines on it has to be boiled away besides */
	fire.flux = 11e3;
	g_assert_cmpfloat_with_epsilon (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_WATER_SPRAY) / fire.area - 1.6e-3, 11e3 / 2.6e6, 1e-6);
}

/* EN 3-7: 13A is a crib 1.3 m long and so on, of sticks of 39 mm, 14 layers high and 0.5 m deep:
 * 7 with 5 along, 7 with one every 10 cm across */
static void
make_crib (LrgQuenchFire *fire,
           gdouble        rating)
{
	const gdouble long_ = 0.1 * rating, edge = 4.0 * 0.039;
	const gdouble faces = 7.0 * 5.0 * long_ * edge + 7.0 * (10.0 * long_) * 0.5 * edge;

	lrg_quench_fire_init (fire, LRG_QUENCH_FUEL_SOLIDS, 1.2e5 * faces, 0.0);
	g_assert_cmpfloat_with_epsilon (fire->area, faces, 0.01);
}

/* 233B is a tray with 233 l, 7.32 m2; what heptane gives there: 0.101 kg/m2 s, 44.6 MJ/kg and
 * k beta 1.1 /m (Babrauskas, SFPE Handbook), nine tenths of it burnt */
static void
make_tray (LrgQuenchFire *fire,
           gdouble        rating)
{
	const gdouble area = rating * G_PI / 100.0, wide = sqrt (4.0 * area / G_PI);

	lrg_quench_fire_init (fire, LRG_QUENCH_FUEL_LIQUID, 0.9 * 44.6e6 * 0.101 * (1.0 - exp (-1.1 * wide)) * area, wide);
}

/* What hand extinguishers are rated for (data card of one maker, 2022) */
static void
test_ratings (void)
{
	static const struct
	{
		LrgQuenchAgent agent;
		gdouble        kg, rate;
		gdouble        does_a, not_a, does_b, not_b;
	} bottles[] = {
		{ LRG_QUENCH_AGENT_WATER_JET, 6.0, 0.20, 13, 34, 0, 21 },
		{ LRG_QUENCH_AGENT_FOAM, 6.0, 0.25, 21, 43, 144, 233 },
		{ LRG_QUENCH_AGENT_POWDER, 2.0, 0.25, 0, 0, 70, 233 },
		{ LRG_QUENCH_AGENT_POWDER, 6.0, 0.40, 0, 0, 233, 500 },
		{ LRG_QUENCH_AGENT_CO2, 2.0, 0.20, 0, 0, 34, 89 },
		{ LRG_QUENCH_AGENT_CO2, 5.0, 0.30, 0, 0, 70, 113 }
	};
	LrgQuenchState state;
	LrgQuenchFire  fire;
	guint          i;

	for (i = 0; i < G_N_ELEMENTS (bottles); i++)
	{
		g_test_message ("%.0f kg of %u", bottles[i].kg, (guint) bottles[i].agent);
		if (bottles[i].does_a > 0)
		{
			make_crib (&fire, bottles[i].does_a);
			g_assert_cmpfloat (time_out (&fire, bottles[i].agent, bottles[i].rate, bottles[i].kg, &state), <, 1e9);
			g_assert_cmpfloat (state.cool, >, 0.9);
			make_crib (&fire, bottles[i].not_a);
			g_assert_cmpfloat (time_out (&fire, bottles[i].agent, bottles[i].rate, bottles[i].kg, NULL), ==, 1e9);
		}
		if (bottles[i].does_b > 0)
		{
			make_tray (&fire, bottles[i].does_b);
			g_assert_cmpfloat (time_out (&fire, bottles[i].agent, bottles[i].rate, bottles[i].kg, NULL), <, 1e9);
		}
		make_tray (&fire, bottles[i].not_b);
		g_assert_cmpfloat (time_out (&fire, bottles[i].agent, bottles[i].rate, bottles[i].kg, NULL), ==, 1e9);
	}
	/* foam, ICAO: out in a minute with 2.5 l/min m2 on 4.5 m2 and with 1.56 on 7.32 */
	lrg_quench_fire_init (&fire, LRG_QUENCH_FUEL_LIQUID, 1e7, sqrt (4.0 * 4.5 / G_PI));
	g_assert_cmpfloat (time_out (&fire, LRG_QUENCH_AGENT_FOAM, 2.5 / 60.0 * 4.5, 1e3, NULL), <, 60.0);
	lrg_quench_fire_init (&fire, LRG_QUENCH_FUEL_LIQUID, 2e7, sqrt (4.0 * 7.32 / G_PI));
	g_assert_cmpfloat (time_out (&fire, LRG_QUENCH_AGENT_FOAM, 1.56 / 60.0 * 7.32, 1e3, NULL), <, 60.0);
	/* 6 kg of powder glaze 43A, 1 kg does not */
	make_crib (&fire, 43);
	lrg_quench_state_init (&state);
	for (i = 0; i < 2; i++)
	{
		LrgQuenching what;

		lrg_quench_state_init (&state);
		lrg_quench_give (&state, LRG_QUENCH_AGENT_POWDER, i == 0 ? 1.0 : 6.6);
		(void) lrg_quench_step (&state, &fire, 1.0, &what);
		if (i == 0)
			g_assert_cmpfloat (state.cover, <, 0.3);
		else
			g_assert_cmpfloat (state.cover, >, 0.97);
	}
}

/* A step after the other without anything; returns the last event that was one */
static LrgQuenchEvent
wait_for (LrgQuenchState      *state,
          const LrgQuenchFire *fire,
          gdouble              seconds)
{
	LrgQuenching what;
	guint        i;

	for (i = 0; i < (guint) (seconds * 10.0); i++)
	{
		(void) lrg_quench_step (state, fire, 0.1, &what);
		if (state->event != LRG_QUENCH_EVENT_NONE)
			return state->event;
	}
	return LRG_QUENCH_EVENT_NONE;
}

static void
test_liquids (void)
{
	LrgQuenchState state;
	LrgQuenchFire  fire;
	LrgQuenching   what;
	gdouble        most = 0.0, area = 0.25 * G_PI * 0.3 * 0.3, t;
	guint          i;

	/* Rasbash 1986, 30 cm of petrol: not with less than 130 g/m2 s, then in 2 to 12 s; and a
	 * flame lights it at once */
	lrg_quench_fire_init (&fire, LRG_QUENCH_FUEL_LIQUID, 0.54e6 * area, 0.3);
	g_assert_cmpfloat_with_epsilon (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_WATER_SPRAY) / area, 0.130, 0.005);
	g_assert_cmpfloat (time_out (&fire, LRG_QUENCH_AGENT_WATER_SPRAY, 0.10 * area, 1.0, NULL), ==, 1e9);
	fire.hottest = 1100.0;
	t = time_out (&fire, LRG_QUENCH_AGENT_WATER_SPRAY, 0.18 * area, 1.0, &state);
	physics_check ("fire", "180 g/m2 s of water spray on 30 cm of petrol (mixing time chosen for it)", "Rasbash 1986: 2 to 12 s", "s", 7.0, t, 5.0);
	g_assert_cmpint (wait_for (&state, &fire, 60.0), ==, LRG_QUENCH_EVENT_AGAIN);
	fire.hottest = 0.0;
	(void) time_out (&fire, LRG_QUENCH_AGENT_CO2, 0.1, 1.0, &state);
	g_assert_cmpint (wait_for (&state, &fire, 600.0), ==, LRG_QUENCH_EVENT_NONE);
	g_assert_true (state.dead);

	/* diesel: with 267 g/m2 s "a large upsurge of flame in the first 1-2 seconds", and out a few
	 * seconds later; 100 are the least that cools it */
	lrg_quench_fire_init (&fire, LRG_QUENCH_FUEL_OIL, 0.4e6 * area, 0.3);
	lrg_quench_state_init (&state);
	for (i = 0; i < 1200; i++)
	{
		lrg_quench_give (&state, LRG_QUENCH_AGENT_WATER_SPRAY, 0.267 * area / 60.0);
		if (lrg_quench_step (&state, &fire, 1.0 / 60.0, &what))
			break;
		if (state.splash > most)
		{
			most = state.splash;
			t = i / 60.0;
		}
	}
	g_assert_cmpfloat (t, <, 2.0);
	g_assert_cmpfloat (most, >, 0.2);
	g_assert_cmpuint (i, <, 600);
	g_assert_cmpfloat (time_out (&fire, LRG_QUENCH_AGENT_WATER_SPRAY, 0.05 * area, 5.0, NULL), ==, 1e9);
}

/* What water makes worse, and what does not */
static void
test_worse (void)
{
	static const LrgQuenchFuel bad[] = { LRG_QUENCH_FUEL_FAT, LRG_QUENCH_FUEL_LIQUID, LRG_QUENCH_FUEL_METAL };
	LrgQuenchState             state;
	LrgQuenchFire              fire;
	LrgQuenching               what;
	guint                      i, k;

	for (k = 0; k < G_N_ELEMENTS (bad); k++)
	{
		gboolean told = FALSE;

		lrg_quench_fire_init (&fire, bad[k], 60e3, 0.3);
		g_assert_true (isinf (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_WATER_JET)));
		lrg_quench_state_init (&state);
		for (i = 0; i < 60; i++)
		{
			lrg_quench_give (&state, LRG_QUENCH_AGENT_WATER_JET, 0.2 / 60.0);
			g_assert_false (lrg_quench_step (&state, &fire, 1.0 / 60.0, &what));
			told = told || state.event == LRG_QUENCH_EVENT_FLARES;
		}
		g_assert_true (told);
		g_assert_cmpfloat (what.flames, >, 3.0);
		/* six times at the most, whatever is thrown on it */
		g_assert_cmpfloat (what.flames, <=, 6.0);
		g_assert_true ((what.spilt > 0.0) == (bad[k] != LRG_QUENCH_FUEL_METAL));
	}
	/* metal burns on in powder and carbon dioxide, not under sand */
	g_assert_true (isinf (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_CO2)));
	g_assert_true (isinf (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_POWDER)));
	g_assert_true (isinf (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_FOAM)));
	g_assert_cmpfloat (time_out (&fire, LRG_QUENCH_AGENT_CO2, 0.3, 5.0, NULL), ==, 1e9);
	g_assert_cmpfloat (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_SAND), ==, 0.0);
	g_assert_cmpfloat (time_out (&fire, LRG_QUENCH_AGENT_SAND, 2.0, 5.0, &state), <, 1e9);
	g_assert_cmpint (wait_for (&state, &fire, 60.0), ==, LRG_QUENCH_EVENT_NONE);
	g_assert_true (state.dead);

	/* fat: carbon dioxide for as long as it stays, a lid for good when it lies there long enough */
	lrg_quench_fire_init (&fire, LRG_QUENCH_FUEL_FAT, 60e3, 0.3);
	(void) time_out (&fire, LRG_QUENCH_AGENT_CO2, 0.1, 1.0, &state);
	g_assert_cmpint (wait_for (&state, &fire, 30.0), ==, LRG_QUENCH_EVENT_AGAIN);
	for (i = 0; i < 2; i++)
	{
		lrg_quench_state_init (&state);
		lrg_quench_cover (&state, 1.0);
		g_assert_true (lrg_quench_step (&state, &fire, 1.0 / 60.0, &what));
		g_assert_cmpfloat (what.flames, ==, 0.0);
		g_assert_cmpint (wait_for (&state, &fire, i == 0 ? 120.0 : 1200.0), ==, LRG_QUENCH_EVENT_NONE);
		lrg_quench_cover (&state, 0.0);
		g_assert_cmpint (wait_for (&state, &fire, 60.0), ==, i == 0 ? LRG_QUENCH_EVENT_AGAIN : LRG_QUENCH_EVENT_NONE);
	}

	/* gas goes out by powder, and a hot pipe lights it again; foam and sand do nothing to it */
	lrg_quench_fire_init (&fire, LRG_QUENCH_FUEL_GAS, 1e6, 0.1);
	g_assert_true (isinf (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_FOAM)));
	g_assert_true (isinf (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_SAND)));
	g_assert_cmpfloat (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_BLANKET), ==, 0.0);
	g_assert_cmpfloat (lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_WATER_JET), >, lrg_quench_get_critical (&fire, LRG_QUENCH_AGENT_WATER_SPRAY));
	g_assert_cmpfloat (time_out (&fire, LRG_QUENCH_AGENT_POWDER, 0.1, 2.0, NULL), <, 3.0);
	g_assert_cmpfloat (time_out (&fire, LRG_QUENCH_AGENT_SAND, 2.0, 20.0, NULL), ==, 1e9);
}

/* Embers of solids light it again after carbon dioxide, not after water or enough powder. */
static void
test_embers (void)
{
	LrgQuenchState state;
	LrgQuenchFire  fire;
	LrgQuenching   what;

	lrg_quench_fire_init (&fire, LRG_QUENCH_FUEL_SOLIDS, 1e5, 0.5);
	g_assert_cmpfloat (time_out (&fire, LRG_QUENCH_AGENT_CO2, 0.3, 5.0, &state), <, 3.0);
	g_assert_false (state.dead);
	g_assert_cmpint (wait_for (&state, &fire, 60.0), ==, LRG_QUENCH_EVENT_AGAIN);
	/* it grows again, not at once */
	(void) lrg_quench_step (&state, &fire, 0.1, &what);
	g_assert_cmpfloat (what.flames, <, 0.2);
	g_assert_cmpint (wait_for (&state, &fire, 20.0), ==, LRG_QUENCH_EVENT_NONE);
	(void) lrg_quench_step (&state, &fire, 0.1, &what);
	g_assert_cmpfloat (what.flames, >, 0.9);

	g_assert_cmpfloat (time_out (&fire, LRG_QUENCH_AGENT_WATER_JET, 0.05, 5.0, &state), <, 1e9);
	g_assert_cmpint (wait_for (&state, &fire, 3000.0), ==, LRG_QUENCH_EVENT_NONE);
	/* and it dries */
	g_assert_true (state.dead);
	g_assert_cmpfloat (state.cool, ==, 0.0);

	/* no more steam than the water that came, and than there is heat for */
	lrg_quench_state_init (&state);
	lrg_quench_give (&state, LRG_QUENCH_AGENT_WATER_SPRAY, 0.001);
	(void) lrg_quench_step (&state, &fire, 0.1, &what);
	g_assert_cmpfloat_with_epsilon (what.steam, 0.008, 1e-9);
	g_assert_cmpfloat_with_epsilon (what.taken, 0.008 * 2.6e6, 1e-3);
	lrg_quench_give (&state, LRG_QUENCH_AGENT_WATER_SPRAY, 100.0);
	(void) lrg_quench_step (&state, &fire, 0.1, &what);
	g_assert_cmpfloat (what.taken, <=, 1e5);
}

/* What is no number, no time, no such agent */
static void
test_nonsense (void)
{
	LrgQuenchState state, before;
	LrgQuenchFire  fire;
	LrgQuenching   what;

	lrg_quench_fire_init (&fire, LRG_QUENCH_FUEL_LIQUID, NAN, -3.0);
	g_assert_cmpfloat (fire.watts, ==, 0.0);
	g_assert_cmpfloat (fire.area, ==, 0.0);
	lrg_quench_state_init (&state);
	lrg_quench_give (&state, LRG_QUENCH_AGENT_FOAM, NAN);
	lrg_quench_give (&state, LRG_QUENCH_AGENT_FOAM, -1.0);
	lrg_quench_cover (&state, NAN);
	g_assert_cmpfloat (state.cover, ==, 0.0);
	lrg_quench_cover (&state, 7.0);
	g_assert_cmpfloat (state.cover, ==, 1.0);
	lrg_quench_cover (&state, 0.0);
	before = state;
	g_assert_false (lrg_quench_step (&state, &fire, 0.0, &what));
	g_assert_false (lrg_quench_step (&state, &fire, NAN, &what));
	g_assert_cmpmem (&state, sizeof state, &before, sizeof before);
	/* a fire of nothing goes out by a breath, and gives no numbers that are none */
	lrg_quench_give (&state, LRG_QUENCH_AGENT_POWDER, 0.1);
	(void) lrg_quench_step (&state, &fire, 1.0, &what);
	g_assert_true (isfinite (what.flames) && isfinite (what.steam) && isfinite (state.gas));
	g_assert_true (isinf (lrg_quench_get_critical (&fire, (LrgQuenchAgent) 42)));
	g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*agent*");
	lrg_quench_give (&state, (LrgQuenchAgent) 42, 1.0);
	g_test_assert_expected_messages ();
	g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_QUENCH_AGENT));
	g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_QUENCH_FUEL));
	g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_QUENCH_EVENT));
	g_assert_true (G_TYPE_IS_ENUM (LRG_TYPE_SPRAYER_PRESET));
}

/* ==========================================================================
 * Levels
 * ========================================================================== */

static LrgWorld3D *
load (const gchar *switches,
      const gchar *nodes)
{
	g_autofree gchar   *dir = g_dir_make_tmp ("quench-XXXXXX", NULL);
	g_autofree gchar   *path = g_build_filename (dir, "field.rlevel", NULL);
	g_autofree gchar   *text = g_strconcat ("type: level\nname: field\ndefault_view: 3d\n", switches,
	                                        "environment:\n  sky: {source: gradient, zenith: [0.05, 0.07, 0.10], horizon: [0.10, 0.12, 0.15], ground: [0.03, 0.03, 0.03]}\n"
	                                        "  ambient: {color: [0.5, 0.5, 0.55], intensity: 1.0}\nnodes:\n"
	                                        "  - {name: Sun, transform: {rotation: [-0.9, 0.9, 0]}, visual: {kind: light, params: {light_type: directional, intensity: 1.2}}}\n", nodes, NULL);
	g_autoptr(LrgLevel) level = NULL;
	g_autoptr(GError)   error = NULL;
	LrgWorld3D         *world = lrg_world3d_new ();

	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);
	return world;
}

static LrgFlameComponent *
flame_of (LrgWorld3D *world)
{
	return LRG_FLAME_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Fire"), LRG_TYPE_FLAME_COMPONENT));
}

static LrgSprayerComponent *
sprayer_of (LrgWorld3D *world)
{
	return LRG_SPRAYER_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Nozzle"), LRG_TYPE_SPRAYER_COMPONENT));
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, DT);
}

static gdouble
heat_of (LrgWorld3D *world)
{
	return lrg_flame_component_get_heat (flame_of (world), NULL, NULL, NULL);
}

/* The nozzle stands 3 m before the fire, 1 m high, and looks down at it */
#define FLOOR  "  - name: Floor\n    transform: {location: [0, -0.25, 0]}\n    visual: {kind: primitive, primitive: cube, material: {color: [0.16, 0.15, 0.14, 1]}, params: {size_x: 40, size_y: 0.5, size_z: 40}}\n    physics: {body: static, shapes: [{kind: box, half_extents: [20, 0.25, 20]}]}\n"
#define FIRE   "  - name: Fire\n    transform: {location: [0, 0.1, 0]}\n    components:\n      - {type: flame3d, props: {%s}}\n"
/* rotations are in radians */
#define NOZZLE "  - name: Nozzle\n    transform: {location: [0, 1.0, 3.0], rotation: [-0.2, 0, 0]}\n    components:\n      - {type: sprayer3d, props: {%s}}\n"
#define WALL   "  - name: Wall\n    transform: {location: [0, 1, 1.5]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 6, size_y: 2.4, size_z: 0.2}}\n    physics: {body: static, shapes: [{kind: box, half_extents: [3, 1.2, 0.1]}]}\n"
#define WOOD   "kind: wood, watts: 150000, radius: 0.35"
#define PETROL "kind: petrol, watts: 200000, radius: 0.3"
#define FAT    "kind: oil, fuel-class: fat, watts: 60000, radius: 0.15"

typedef struct
{
	guint quenched, flared, empty, out, caught;
} Heard;

static void on_quenches (LrgSprayerComponent *sprayer, LrgEntity3D *entity, Heard *heard) { (void) sprayer; (void) entity; heard->quenched++; }
static void on_flares (LrgSprayerComponent *sprayer, LrgEntity3D *entity, Heard *heard) { (void) sprayer; g_assert_nonnull (entity); heard->flared++; }
static void on_empty (LrgSprayerComponent *sprayer, Heard *heard) { (void) sprayer; heard->empty++; }
static void on_out (LrgFlameComponent *flame, gboolean burnt, Heard *heard) { (void) flame; g_assert_false (burnt); heard->out++; }
static void on_caught (LrgFlameComponent *flame, Heard *heard) { (void) flame; heard->caught++; }

static LrgWorld3D *
fight (const gchar *fire,
       const gchar *nozzle,
       const gchar *more,
       Heard       *heard)
{
	g_autofree gchar *a = g_strdup_printf (FIRE, fire);
	g_autofree gchar *b = g_strdup_printf (NOZZLE, nozzle);
	g_autofree gchar *all = g_strconcat (FLOOR, a, b, more, NULL);
	LrgWorld3D       *world = load ("", all);

	memset (heard, 0, sizeof *heard);
	g_signal_connect (sprayer_of (world), "quenches", G_CALLBACK (on_quenches), heard);
	g_signal_connect (sprayer_of (world), "flares-up", G_CALLBACK (on_flares), heard);
	g_signal_connect (sprayer_of (world), "empty", G_CALLBACK (on_empty), heard);
	g_signal_connect (flame_of (world), "went-out", G_CALLBACK (on_out), heard);
	g_signal_connect (flame_of (world), "caught", G_CALLBACK (on_caught), heard);
	return world;
}

static void
test_wood (void)
{
	Heard          heard;
	LrgWorld3D    *world = fight (WOOD, "preset: water, on: true", "", &heard);
	LrgQuenchState how;
	gfloat         lands[3];
	gdouble        before;

	run (world, 0.1);
	g_assert_true (lrg_sprayer_component_get_landing (sprayer_of (world), lands));
	g_test_message ("it lands at %.2f %.2f %.2f", (gdouble) lands[0], (gdouble) lands[1], (gdouble) lands[2]);
	g_assert_cmpfloat (fabsf (lands[2]), <, 0.8f);
	run (world, 0.5);
	before = heat_of (world);
	run (world, 1.0);
	/* it shrinks while it is fought */
	g_assert_cmpfloat (heat_of (world), <, before);
	run (world, 25.0);
	g_assert_cmpfloat (heat_of (world), ==, 0.0);
	g_assert_cmpint (lrg_flame_component_get_phase (flame_of (world)), ==, LRG_BURN_PHASE_COLD);
	g_assert_true (lrg_flame_component_get_fought (flame_of (world), &how));
	g_assert_true (how.dead);
	run (world, 40.0);
	g_assert_cmpuint (heard.quenched, ==, 1);
	g_assert_cmpuint (heard.out, ==, 1);
	g_assert_cmpuint (heard.caught, ==, 0);
	g_assert_cmpuint (heard.empty, ==, 1);
	g_assert_cmpfloat (heat_of (world), ==, 0.0);
	/* a flame held to it lights it again, wet as it is; the bottle is empty */
	g_assert_true (lrg_flame_component_light (flame_of (world)));
	g_assert_false (lrg_flame_component_get_fought (flame_of (world), NULL));
	g_object_set (sprayer_of (world), "on", TRUE, NULL);
	run (world, 1.0);
	g_assert_cmpfloat (heat_of (world), >, 1e5);
	g_object_unref (world);

	/* too little, from behind a wall, beside it, or off */
	{
		static const gchar *const nozzles[] = { "rate: 0.001, on: true", "preset: water, on: true", "preset: water, on: true, reach: 1.5", "preset: water" };
		guint                     i;

		for (i = 0; i < G_N_ELEMENTS (nozzles); i++)
		{
			world = fight (WOOD, nozzles[i], i == 1 ? WALL : "", &heard);
			run (world, 40.0);
			g_test_message ("%s: %.0f W", nozzles[i], heat_of (world));
			g_assert_cmpfloat (heat_of (world), >, i == 0 ? 1.0e5 : 1.49e5);
			g_assert_cmpuint (heard.quenched, ==, 0);
			g_object_unref (world);
		}
	}
}

static guint
count_flames (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_FLAME_COMPONENT);

	return all->len;
}

/* Water on fat and petrol: larger, and it spreads; foam, a lid and carbon dioxide do it. */
static void
test_wrong (void)
{
	static const gchar *const fires[] = { FAT, PETROL };
	Heard                     heard;
	LrgWorld3D               *world;
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (fires); i++)
	{
		gdouble before;

		world = fight (fires[i], "preset: water", "", &heard);
		run (world, 1.0);
		before = heat_of (world);
		g_object_set (sprayer_of (world), "on", TRUE, NULL);
		run (world, 5.0);
		g_test_message ("%.0f kW with water, %.0f before; %u fires", 1e-3 * heat_of (world), 1e-3 * before, count_flames (world));
		g_assert_cmpfloat (heat_of (world), >, 2.0 * before);
		/* its puddles may do so, too */
		g_assert_cmpuint (heard.flared, >=, 1);
		g_assert_cmpuint (heard.quenched, ==, 0);
		g_assert_cmpuint (count_flames (world), >, 1);
		run (world, 24.0);
		/* never more than six puddles, and their own do not throw any */
		g_assert_cmpuint (count_flames (world), <=, 7);
		g_assert_cmpfloat (heat_of (world), >, 0.8 * before);
		g_object_unref (world);

		world = fight (fires[i], "preset: foam, on: true", "", &heard);
		run (world, 30.0);
		g_assert_cmpfloat (heat_of (world), ==, 0.0);
		g_assert_cmpuint (heard.quenched, ==, 1);
		g_object_unref (world);
	}
	/* a lid on the pan, taken off too early and after long enough */
	world = fight (FAT, "preset: none", "", &heard);
	run (world, 0.5);
	lrg_flame_component_cover (flame_of (world), 1.0);
	run (world, 60.0);
	g_assert_cmpfloat (heat_of (world), ==, 0.0);
	g_assert_cmpint (lrg_flame_component_get_phase (flame_of (world)), ==, LRG_BURN_PHASE_STARVED);
	lrg_flame_component_cover (flame_of (world), 0.0);
	run (world, 5.0);
	g_assert_cmpfloat (heat_of (world), >, 5e4);
	g_assert_cmpuint (heard.caught, ==, 1);
	lrg_flame_component_cover (flame_of (world), 1.0);
	run (world, 1100.0);
	lrg_flame_component_cover (flame_of (world), 0.0);
	run (world, 5.0);
	g_assert_cmpfloat (heat_of (world), ==, 0.0);
	g_assert_false (lrg_flame_component_get_fought (flame_of (world), NULL));
	g_object_unref (world);
}

/* A shut room of 3 x 2.5 x 3 m with a wood fire: carbon dioxide puts it out and takes the place of
 * the air; in the open embers light it again. */
static void
test_co2 (void)
{
	static const gdouble walls[][6] = {
		{ -1.7, -0.2, -1.7, 1.7, 0.0, 1.7 }, { -1.7, 2.5, -1.7, 1.7, 2.7, 1.7 }, { -1.7, 0.0, -1.7, -1.5, 2.5, 1.7 },
		{ 1.5, 0.0, -1.7, 1.7, 2.5, 1.7 }, { -1.5, 0.0, -1.7, 1.5, 2.5, -1.5 }, { -1.5, 0.0, 1.5, 1.5, 2.5, 1.7 }
	};
	g_autoptr(GString)    s = g_string_new ("  - name: Air\n    transform: {location: [0, -1, 0]}\n    components:\n"
	                                        "      - {type: air-flow3d, props: {size-x: 8, size-y: 6, size-z: 8, cell: 0.25, wind-speed: 0}}\n"
	                                        "  - name: Fire\n    transform: {location: [0, 0.1, 0]}\n    components:\n      - {type: flame3d, props: {kind: wood, watts: 20000, radius: 0.2}}\n"
	                                        "  - name: Nozzle\n    transform: {location: [0, 0.8, 1.0], rotation: [-0.6, 0, 0]}\n    components:\n      - {type: sprayer3d, props: {preset: co2}}\n");
	g_autoptr(LrgWorld3D) world = NULL;
	LrgWorld3D           *open;
	LrgAirSample          before, after;
	LrgAirFlow           *flow;
	const gfloat          middle[3] = { 0.3f, 0.6f, 0.3f };
	Heard                 heard;
	guint                 i;

	for (i = 0; i < G_N_ELEMENTS (walls); i++)
		g_string_append_printf (s, "  - name: Wall %u\n    transform: {location: [%.3f, %.3f, %.3f]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [%.3f, %.3f, %.3f]}]}\n"
		                           "    visual: {kind: primitive, primitive: cube, params: {size_x: %.3f, size_y: %.3f, size_z: %.3f}}\n"
		                           "    components:\n      - {type: air-surface3d, props: {material: concrete}}\n",
		                        i, 0.5 * (walls[i][0] + walls[i][3]), 0.5 * (walls[i][1] + walls[i][4]), 0.5 * (walls[i][2] + walls[i][5]),
		                        0.5 * (walls[i][3] - walls[i][0]), 0.5 * (walls[i][4] - walls[i][1]), 0.5 * (walls[i][5] - walls[i][2]),
		                        walls[i][3] - walls[i][0], walls[i][4] - walls[i][1], walls[i][5] - walls[i][2]);
	world = load ("", s->str);
	run (world, 2.0);
	flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world));
	g_assert_true (lrg_air_flow_sample (flow, middle, &before));
	g_assert_false (before.outside);
	g_assert_cmpfloat (heat_of (world), >, 1e4);
	g_object_set (sprayer_of (world), "on", TRUE, NULL);
	run (world, 18.0);
	g_assert_true (lrg_air_flow_sample (flow, middle, &after));
	g_test_message ("oxygen %.3f, then %.3f of the air", (gdouble) (before.content[LRG_AIR_OXYGEN] / before.density), (gdouble) (after.content[LRG_AIR_OXYGEN] / after.density));
	g_assert_cmpfloat (heat_of (world), ==, 0.0);
	g_assert_cmpfloat (after.content[LRG_AIR_OXYGEN] / after.density, <, 0.95f * before.content[LRG_AIR_OXYGEN] / before.density);
	g_assert_cmpfloat (after.content[LRG_AIR_CARBON_DIOXIDE], >, 5.0f * before.content[LRG_AIR_CARBON_DIOXIDE]);

	/* in the open */
	open = fight ("kind: wood, watts: 100000, radius: 0.35", "preset: co2, reach: 4, left: 1.5, on: true", "", &heard);
	run (open, 5.0);
	g_assert_cmpfloat (heat_of (open), ==, 0.0);
	g_assert_cmpuint (heard.out, ==, 1);
	g_assert_cmpint (lrg_flame_component_get_phase (flame_of (open)), ==, LRG_BURN_PHASE_STARVED);
	run (open, 40.0);
	g_assert_cmpuint (heard.caught, ==, 1);
	g_assert_cmpfloat (heat_of (open), >, 9e4);
	g_object_unref (open);
}

/* Planks that burn cell by cell: water puts all of them out, a trickle does not. */
static void
test_cells (void)
{
	static const gchar *const nozzles[] = { "preset: hose, rate: 1.0, spread: 20, on: false", "preset: water, rate: 0.002, on: false", "preset: powder, spread: 20, on: false" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (nozzles); i++)
	{
		g_autofree gchar     *b = g_strdup_printf (NOZZLE, nozzles[i]);
		g_autofree gchar     *all = g_strconcat (FLOOR, b,
		                                         "  - name: Crate\n    transform: {location: [0, 0.4, 0]}\n    visual: {kind: primitive, primitive: cube, params: {size_x: 0.8, size_y: 0.8, size_z: 0.8}}\n"
		                                         "    destructible: {kind: mesh, material: wood, structure: crate}\n"
		                                         "  - name: Hearth\n    transform: {location: [0, 0.4, 0]}\n    components:\n      - {type: fire3d, props: {lit: false, cell-size: 0.25}}\n", NULL);
		g_autoptr(LrgWorld3D) world = load ("", all);
		const gdouble         at[3] = { 0.0, 0.4, 0.0 };
		LrgFireSystem        *cells;
		Heard                 heard;
		guint                 before, after;

		memset (&heard, 0, sizeof heard);
		run (world, 0.2);
		cells = lrg_fire_component_find (world);
		g_assert_nonnull (cells);
		/* or the crate falls apart before anybody comes */
		g_object_set (cells, "damage-fraction", 0.0, NULL);
		(void) lrg_fire_system_ignite (cells, at, 0.6, 1200.0);
		run (world, 1.0);
		before = lrg_fire_system_get_burning_count (cells);
		g_assert_cmpuint (before, >, 4);
		g_signal_connect (sprayer_of (world), "quenches", G_CALLBACK (on_quenches), &heard);
		g_object_set (sprayer_of (world), "on", TRUE, NULL);
		run (world, 3.0);
		after = lrg_fire_system_get_burning_count (cells);
		g_test_message ("%s: %u cells burnt, %u still do", nozzles[i], before, after);
		if (i == 1)
		{
			g_assert_cmpuint (after, >=, before / 2u);
			g_assert_cmpuint (heard.quenched, ==, 0);
		}
		else
		{
			g_assert_cmpuint (after, ==, 0);
			g_assert_cmpuint (heard.quenched, >, 0);
		}
	}
}

/* With air that counts outdoors it is missing where carbon dioxide was blown */
static void
test_open_air (void)
{
	g_autofree gchar     *nozzle = g_strdup_printf (NOZZLE, "preset: co2, on: true");
	g_autoptr(LrgWorld3D) off = load ("", nozzle);
	g_autoptr(LrgWorld3D) on = load ("materials: {air-outdoors: on}\n", nozzle);

	run (off, 1.0);
	run (on, 1.0);
	g_assert_cmpfloat (lrg_open_air_get_missing (lrg_open_air_of (off)), ==, 0.0);
	g_assert_cmpfloat (lrg_open_air_get_missing (lrg_open_air_of (on)), >, 0.1);
}

/* What is wet does not catch fire */
static void
test_wet (void)
{
	static const gchar *const nodes = FLOOR "  - name: Fire\n    transform: {location: [0, 0.1, 0]}\n    components:\n"
	                                  "      - {type: flame3d, props: {material: pine, watts: 60000, radius: 0.3, lit: false, catches: true}}\n"
	                                  "  - name: Other\n    transform: {location: [1.0, 0.1, 0]}\n    components:\n      - {type: flame3d, props: {kind: wood, watts: 900000, radius: 0.4}}\n";
	g_autoptr(LrgWorld3D) dry = load ("", nodes);
	g_autoptr(LrgWorld3D) wet = load ("", nodes);
	guint                 i;

	run (dry, 40.0);
	for (i = 0; i < 40 * 60; i++)
	{
		lrg_flame_component_quench (flame_of (wet), LRG_QUENCH_AGENT_WATER_SPRAY, 0.05 / 60.0);
		lrg_world3d_step (wet, DT);
	}
	g_assert_cmpint (lrg_flame_component_get_phase (flame_of (dry)), ==, LRG_BURN_PHASE_BURNING);
	g_assert_cmpint (lrg_flame_component_get_phase (flame_of (wet)), ==, LRG_BURN_PHASE_COLD);
}

static GBytes *
state_of (gpointer thing)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (thing), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load_into (gpointer  thing,
           GBytes   *bytes,
           GError  **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (thing), buffer, error);
}

/* One that goes on from what was saved in the middle is the same as one that never stopped, to
 * the bit, by state and by saved game. */
static void
test_saving (void)
{
	static const struct { const gchar *fire, *nozzle; gdouble at; } cases[] = {
		{ WOOD ", growth: 20, mass: 30", "preset: water, on: true", 4.0 },
		{ WOOD, "preset: co2, reach: 4, left: 1.5, on: true", 5.5 },
		{ PETROL, "preset: foam, on: true", 0.6 },
		{ FAT, "preset: water, spread: 20, on: true", 0.2 }
	};
	guint i, how;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
		for (how = 0; how < 2; how++)
		{
			Heard              heard;
			LrgWorld3D        *a = fight (cases[i].fire, cases[i].nozzle, "", &heard);
			LrgWorld3D        *b = fight (cases[i].fire, cases[i].nozzle, "", &heard);
			g_autoptr(GBytes)  fire = NULL, nozzle = NULL, fire_a = NULL, fire_b = NULL, nozzle_a = NULL, nozzle_b = NULL;
			g_autoptr(GError)  error = NULL;

			run (a, cases[i].at);
			/* the floor is there for rays after the first step */
			lrg_world3d_step (b, DT);
			if (how == 0)
			{
				fire = state_of (flame_of (a));
				nozzle = state_of (sprayer_of (a));
				g_assert_true (load_into (flame_of (b), fire, &error));
				g_assert_true (load_into (sprayer_of (b), nozzle, &error));
			}
			else
			{
				g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
				g_autoptr(LrgSaveContext) again = NULL;
				g_autofree gchar         *yaml = NULL;

				g_assert_nonnull (lrg_saveable_get_save_id (LRG_SAVEABLE (sprayer_of (a))));
				lrg_save_context_begin_section (context, "fire");
				g_assert_true (lrg_saveable_save (LRG_SAVEABLE (flame_of (a)), context, &error));
				lrg_save_context_end_section (context);
				lrg_save_context_begin_section (context, "nozzle");
				g_assert_true (lrg_saveable_save (LRG_SAVEABLE (sprayer_of (a)), context, &error));
				lrg_save_context_end_section (context);
				yaml = lrg_save_context_to_string (context, &error);
				g_assert_no_error (error);
				again = lrg_save_context_new_for_load (yaml, &error);
				g_assert_no_error (error);
				g_assert_true (lrg_save_context_enter_section (again, "fire"));
				g_assert_true (lrg_saveable_load (LRG_SAVEABLE (flame_of (b)), again, &error));
				lrg_save_context_leave_section (again);
				g_assert_true (lrg_save_context_enter_section (again, "nozzle"));
				g_assert_true (lrg_saveable_load (LRG_SAVEABLE (sprayer_of (b)), again, &error));
				lrg_save_context_leave_section (again);
			}
			g_assert_no_error (error);
			run (a, 20.0);
			run (b, 20.0);
			fire_a = state_of (flame_of (a));
			fire_b = state_of (flame_of (b));
			nozzle_a = state_of (sprayer_of (a));
			nozzle_b = state_of (sprayer_of (b));
			g_test_message ("%s: %s", cases[i].fire, cases[i].nozzle);
			g_assert_cmpmem (g_bytes_get_data (fire_a, NULL), g_bytes_get_size (fire_a), g_bytes_get_data (fire_b, NULL), g_bytes_get_size (fire_b));
			g_assert_cmpmem (g_bytes_get_data (nozzle_a, NULL), g_bytes_get_size (nozzle_a), g_bytes_get_data (nozzle_b, NULL), g_bytes_get_size (nozzle_b));
			g_object_unref (a);
			g_object_unref (b);
		}
}

/* What nobody fights is saved as before, that loads, and what is broken does not */
static void
test_versions (void)
{
	Heard                 heard;
	g_autoptr(LrgWorld3D) world = fight (WOOD, "preset: water", "", &heard);
	g_autoptr(GBytes)     old = NULL, now = NULL, nozzle = NULL;
	g_autoptr(GError)     error = NULL;
	const guint8         *data;
	gsize                 size, i;

	run (world, 0.5);
	old = state_of (flame_of (world));
	data = g_bytes_get_data (old, &size);
	/* version, flags, wait and nine numbers */
	g_assert_cmpuint (size, ==, 4 + 1 + 4 + 72);
	g_assert_cmpuint (data[0], ==, 1);
	g_object_set (sprayer_of (world), "on", TRUE, NULL);
	run (world, 1.0);
	now = state_of (flame_of (world));
	data = g_bytes_get_data (now, NULL);
	g_assert_cmpuint (data[0], ==, 2);
	g_assert_true (lrg_flame_component_get_fought (flame_of (world), NULL));
	g_assert_true (load_into (flame_of (world), old, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_flame_component_get_fought (flame_of (world), NULL));

	nozzle = state_of (sprayer_of (world));
	for (i = 0; i < 2; i++)
	{
		gpointer          thing = i == 0 ? (gpointer) flame_of (world) : (gpointer) sprayer_of (world);
		GBytes           *good = i == 0 ? now : nozzle;
		gsize             n;
		g_autofree guint8 *bytes = g_memdup2 (g_bytes_get_data (good, &n), g_bytes_get_size (good));
		g_autoptr(GBytes) cut = g_bytes_new (bytes, n - 3u);
		g_autoptr(GBytes) wrong = NULL, later = NULL;

		g_assert_false (load_into (thing, cut, &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		bytes[4] = 0xff;
		wrong = g_bytes_new (bytes, n);
		g_assert_false (load_into (thing, wrong, &error));
		g_assert_error (error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_PARSE);
		g_clear_error (&error);
		bytes[0] = 9;
		later = g_bytes_new (bytes, n);
		g_assert_false (load_into (thing, later, &error));
		g_assert_error (error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_VERSION);
		g_clear_error (&error);
	}
}

/* A preset leaves what somebody has set, in either order */
static void
test_presets (void)
{
	g_autoptr(LrgSprayerComponent) sprayer = lrg_sprayer_component_new (LRG_SPRAYER_PRESET_POWDER);
	g_autoptr(LrgSprayerComponent) other = NULL;
	LrgSprayerPreset               preset;
	LrgQuenchAgent                 agent;
	gdouble                        rate, left;
	gfloat                         speed, spread, reach, loudness, at[3];
	gboolean                       on;

	g_object_get (sprayer, "preset", &preset, "agent", &agent, "rate", &rate, "left", &left, "speed", &speed, "spread", &spread, "reach", &reach, "loudness", &loudness, "on", &on, NULL);
	g_assert_cmpint (preset, ==, LRG_SPRAYER_PRESET_POWDER);
	g_assert_cmpint (agent, ==, LRG_QUENCH_AGENT_POWDER);
	g_assert_cmpfloat (left, ==, 6.0);
	g_assert_cmpfloat (left / rate, ==, 15.0);
	g_assert_cmpfloat (speed, >, 0.0f);
	g_assert_cmpfloat (spread, >, 0.0f);
	g_assert_cmpfloat (reach, >, 0.0f);
	g_assert_cmpfloat (loudness, ==, 1.0f);
	g_assert_false (on);
	other = g_object_new (LRG_TYPE_SPRAYER_COMPONENT, "rate", 1.5, "preset", LRG_SPRAYER_PRESET_HOSE, "reach", 9.0f, NULL);
	g_object_get (other, "rate", &rate, "reach", &reach, "left", &left, NULL);
	g_assert_cmpfloat (rate, ==, 1.5);
	g_assert_cmpfloat (reach, ==, 9.0f);
	g_assert_cmpfloat (left, <, 0.0);
	/* in no level it ends nowhere */
	g_assert_false (lrg_sprayer_component_get_landing (other, at));
	/* an empty one does not go on */
	g_object_set (other, "left", 0.0, "on", TRUE, NULL);
	g_object_get (other, "on", &on, NULL);
	g_assert_false (on);
}

/* ==========================================================================
 * Pictures
 * ========================================================================== */

static gboolean
ensure_window (void)
{
	if (g_getenv ("DISPLAY") == NULL && g_getenv ("WAYLAND_DISPLAY") == NULL)
	{
		g_test_skip ("no display");
		return FALSE;
	}
	if (window == NULL)
	{
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (WIDE, HIGH, "test-quench");
	}
	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return FALSE;
	}
	return TRUE;
}

static guint8 *
draw (LrgWorld3D  *world,
      const gchar *name)
{
	g_autoptr(LrgWorld3DRenderer) renderer = lrg_world3d_renderer_new ();
	g_autoptr(GrlRenderTexture)   target = grl_render_texture_new (WIDE, HIGH);
	g_autoptr(LrgCamera3D)        camera = lrg_camera3d_new ();
	guint8                       *pixels, *out;
	guint                         i;

	lrg_camera3d_set_position_xyz (camera, 4.2f, 1.6f, 2.4f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.7f, 1.3f);
	lrg_camera3d_set_fovy (camera, 45.0f);
	for (i = 0; i < 2; i++)
		(void) lrg_world3d_renderer_render (renderer, world, camera, target, WIDE, HIGH);
	rlDrawRenderBatchActive ();
	grl_render_texture_begin (target);
	pixels = rlReadScreenPixels (WIDE, HIGH);
	grl_render_texture_end (target);
	out = g_memdup2 (pixels, WIDE * HIGH * 4u);
	MemFree (pixels);
	if (g_getenv ("LRG_TEST_PICTURES") != NULL)
	{
		g_autofree gchar *path = g_strdup_printf ("%s/quench-%s.png", g_getenv ("LRG_TEST_PICTURES"), name);
		const Image       image = { out, WIDE, HIGH, 1, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8 };

		(void) ExportImage (image, path);
	}
	return out;
}

/* Each agent is seen, and none of it changes what is decided. */
static void
test_seen (void)
{
	static const gchar *const nozzles[] = { "preset: water", "preset: water, agent: water-spray, spread: 14", "preset: powder", "preset: co2, reach: 4", "preset: foam", "preset: water, agent: sand, rate: 1.5" };
	static const gchar *const names[] = { "water", "spray", "powder", "co2", "foam", "sand" };
	g_autofree guint8        *off = NULL;
	guint                     i, k;

	if (!ensure_window ())
		return;
	for (i = 0; i < G_N_ELEMENTS (nozzles) && g_getenv ("LRG_TEST_SHOT") == NULL; i++)
	{
		Heard                 heard;
		g_autoptr(LrgWorld3D) world = fight (i == 4 ? PETROL : WOOD, nozzles[i], "", &heard);
		g_autofree guint8    *on = NULL;
		guint                 changed = 0;

		lrg_flame_component_set_offline (world, TRUE);
		/* without the fire: only the spray differs */
		lrg_flame_component_put_out (flame_of (world));
		run (world, 0.2);
		if (off == NULL)
			off = draw (world, "off");
		g_object_set (sprayer_of (world), "on", TRUE, NULL);
		run (world, 1.0);
		on = draw (world, names[i]);
		for (k = 0; k < WIDE * HIGH; k++)
			changed += abs ((gint) on[4u * k] - (gint) off[4u * k]) > 12;
		g_test_message ("%s: %u pixels", names[i], changed);
		g_assert_cmpuint (changed, >, 300);
	}
	if (g_getenv ("LRG_TEST_PICTURES") != NULL)
	{
		static const struct { const gchar *fire, *nozzle, *name; gdouble at; } shots[] = {
			{ WOOD, "preset: water, on: true", "wood-water", 1.0 },
			{ FAT, "preset: water, on: true", "fat-water", 1.2 },
			{ PETROL, "preset: foam, on: true", "petrol-foam", 0.7 },
			{ WOOD, "preset: powder, on: true", "wood-powder", 0.35 }
		};

		for (i = 0; i < G_N_ELEMENTS (shots); i++)
		if (g_getenv ("LRG_TEST_SHOT") == NULL || strcmp (g_getenv ("LRG_TEST_SHOT"), shots[i].name) == 0)
		{
			Heard                 heard;
			g_autoptr(LrgWorld3D) world = fight (shots[i].fire, shots[i].nozzle, "", &heard);
			g_autofree guint8    *picture = NULL;

			lrg_flame_component_set_offline (world, TRUE);
			g_object_set (sprayer_of (world), "on", FALSE, NULL);
			run (world, 1.5);
			g_object_set (sprayer_of (world), "on", TRUE, NULL);
			run (world, shots[i].at);
			picture = draw (world, shots[i].name);
		}
	}
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	SetTraceLogLevel (LOG_WARNING);
	g_test_add_func ("/quench/cribs", test_cribs);
	g_test_add_func ("/quench/ratings", test_ratings);
	g_test_add_func ("/quench/liquids", test_liquids);
	g_test_add_func ("/quench/worse", test_worse);
	g_test_add_func ("/quench/embers", test_embers);
	g_test_add_func ("/quench/nonsense", test_nonsense);
	g_test_add_func ("/quench/presets", test_presets);
	g_test_add_func ("/quench/wood", test_wood);
	g_test_add_func ("/quench/wrong", test_wrong);
	g_test_add_func ("/quench/co2", test_co2);
	g_test_add_func ("/quench/cells", test_cells);
	g_test_add_func ("/quench/open-air", test_open_air);
	g_test_add_func ("/quench/wet", test_wet);
	g_test_add_func ("/quench/saving", test_saving);
	g_test_add_func ("/quench/versions", test_versions);
	/* the last one: with a window the flames of all others would be drawn, too */
	g_test_add_func ("/quench/seen", test_seen);
	result = g_test_run ();
	g_clear_object (&window);
	return result;
}
