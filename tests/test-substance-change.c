/* test-substance-change.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What becomes something else: LrgChange, LrgChanging, and the rules in
 * data/changes.
 */

#include "lrg-physics-check.h"
#include "substance-numbers.h"

#define R 8.314462618

static LrgChange *
rule (const gchar *name)
{
	g_autofree gchar  *path = g_strdup_printf ("../data/changes/%s.change.yaml", name);
	g_autoptr(GError)  error = NULL;
	LrgChange         *change = lrg_change_new_from_file (path, &error);

	g_assert_no_error (error);
	return change;
}

static LrgChanging *
thing (const gchar      *name,
       LrgChangingShape  shape,
       gdouble           size,
       guint             cells)
{
	g_autoptr(LrgChange) change = rule (name);

	return lrg_changing_new (change, shape, size, cells);
}

/* Held at a temperature, wrapped up. */
static void
hold (LrgChanging *self,
      gdouble      temperature,
      gdouble      seconds)
{
	LrgChangeAround around;

	lrg_change_around_init (&around);
	around.temperature = temperature;
	around.film = 1e5;
	around.vapour = -1.0;
	lrg_changing_set_temperature (self, temperature);
	lrg_changing_step (self, &around, seconds);
}

/* ==== heat and water ==== */

static const gchar *const inert =
	"type: change\nname: inert\nphases:\n  it: { density: 2000, heat-capacity: 1000, conductivity: 2, color: [1, 0.5, 0] }\n";

static void
test_heat (void)
{
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgChange)   change = lrg_change_new_from_data (inert, -1, &error);
	g_autoptr(LrgChanging) plate = lrg_changing_new (change, LRG_CHANGING_PLATE, 0.04, 20);
	LrgChangeAround        around;
	gdouble                series = 0.0;
	gdouble                heat;
	guint                  i;

	g_assert_no_error (error);
	/* A plate of 40 mm that is put into something at 400 K: Bi = h L / k = 1, Fo = a t
	 * / L2 = 1 after 400 s.  Roots of z tan z = 1: 0.8603, 3.4256, 6.4373. */
	lrg_change_around_init (&around);
	around.film = 100.0;
	around.emissivity = 0.0;
	around.temperature = 400.0;
	for (i = 0; i < 400; i++)
		lrg_changing_step (plate, &around, 1.0);
	for (i = 0; i < 3; i++)
	{
		static const gdouble z[] = { 0.860334, 3.425618, 6.437298 };

		series += 4.0 * sin (z[i]) / (2.0 * z[i] + sin (2.0 * z[i])) * exp (-z[i] * z[i]);
	}
	physics_check ("change", "middle of a plate of 40 mm after 400 s, Bi 1", "Fourier's series (Heisler 1947)", "K", 400.0 - 106.85 * series, lrg_changing_get_temperature (plate, 1.0), 0.5);
	lrg_changing_get_given (plate, NULL, NULL, &heat, NULL);
	g_assert_cmpfloat_with_epsilon (heat, 1000.0 * (lrg_changing_get_temperature (plate, -1.0) - 293.15), 1e-6 * heat);
}

static void
test_wet_bulb (void)
{
	static const gchar *const cloth = "type: change\nphases:\n  it: { density: 500, heat-capacity: 1300, conductivity: 0.2 }\nwater: 1.0\n";
	g_autoptr(LrgChange)      change = lrg_change_new_from_data (cloth, -1, NULL);
	g_autoptr(LrgChanging)    rag = lrg_changing_new (change, LRG_CHANGING_PLATE, 0.001, 1);
	LrgChangeAround           around;
	gdouble                   vapour;
	guint                     i;

	/* 30 C and 40 % of 4243 Pa: the psychrometric chart has a wet bulb of 20.1 C */
	lrg_change_around_init (&around);
	around.temperature = 303.15;
	around.vapour = 0.4 * 4243.0;
	around.film = 30.0;
	around.emissivity = 0.0;
	for (i = 0; i < 600; i++)
		lrg_changing_step (rag, &around, 1.0);
	physics_check ("change", "a wet rag in a wind of 30 C and 40 %", "wet bulb, psychrometric chart (ASHRAE)", "K", 293.25, lrg_changing_get_temperature (rag, 0.0), 0.5);
	lrg_changing_get_given (rag, &vapour, NULL, NULL, NULL);
	/* h (Ta - T) / L by m2, two faces of 0.25 kg each */
	physics_check ("change", "it loses in ten minutes", "h (Ta - Twb) / L", "kg/kg", 30.0 * 10.0 / 2.26e6 * 600.0 / 0.25, vapour, 0.03);
	/* dry in the end, and as warm as the air */
	for (i = 0; i < 200; i++)
		lrg_changing_step (rag, &around, 60.0);
	g_assert_cmpfloat (lrg_changing_get_water (rag, 0.0), <, 1e-6);
	g_assert_cmpfloat_with_epsilon (lrg_changing_get_temperature (rag, 0.0), 303.15, 0.1);
}

/* Nothing gets lost, whatever is done to anything. */
static void
test_kept (void)
{
	static const gchar *const names[] = { "steel", "concrete", "bread", "brick", "caramel", "iron" };
	guint                     n;
	guint                     s;

	for (n = 0; n < G_N_ELEMENTS (names); n++)
		for (s = 0; s < 4; s++)
		{
			g_autoptr(LrgChanging) it = thing (names[n], (LrgChangingShape) s, 0.05, 6 + s);
			g_autoptr(GRand)       rand = g_rand_new_with_seed (17 * n + s);
			const gdouble          mass = lrg_changing_get_mass (it);
			const gdouble          heat = lrg_changing_get_heat (it);
			gdouble                vapour;
			gdouble                gas;
			gdouble                in;
			gdouble                taken;
			guint                  i;

			for (i = 0; i < 40; i++)
			{
				LrgChangeAround around;

				lrg_change_around_init (&around);
				around.temperature = i % 4 == 1 ? g_rand_double_range (rand, 220.0, 275.0) : g_rand_double_range (rand, 280.0, 1500.0);
				around.film = pow (10.0, g_rand_double_range (rand, 0.0, 3.7));
				around.vapour = g_rand_double_range (rand, 0.0, 20000.0);
				around.mixing = g_rand_double_range (rand, 0.0, 20.0);
				lrg_changing_step (it, &around, pow (10.0, g_rand_double_range (rand, -2.0, 3.0)));
			}
			lrg_changing_get_given (it, &vapour, &gas, &in, &taken);
			g_assert_cmpfloat_with_epsilon (lrg_changing_get_mass (it) + vapour + gas, mass, 1e-9);
			g_assert_cmpfloat_with_epsilon (lrg_changing_get_heat (it) - heat, in - taken - vapour * 2.26e6, 1e-6 * (fabs (in) + heat));
			g_assert_cmpfloat (lrg_changing_get_mass (it), >=, 0.0);
			if (n == 2 && s == 0)
				physics_check ("change", "bread that is baked and burnt, with vapour and gas", "mass is kept", "kg", mass, lrg_changing_get_mass (it) + vapour + gas, 1e-9);
		}
}

/* ==== steel ==== */

static void
test_steel (void)
{
	g_autoptr(LrgChanging) slow = thing ("steel", LRG_CHANGING_PLATE, 0.0005, 1);
	g_autoptr(LrgChanging) wire = thing ("steel", LRG_CHANGING_PLATE, 0.0005, 1);
	static const gdouble   tempered[3][3] = { { 477.6, 720.0, 61.0 }, { 699.8, 446.0, 45.0 }, { 922.0, 266.0, 25.0 } };
	LrgChangeAround        around;
	gdouble                low = 1.0;
	gdouble                high = 2000.0;
	gdouble                parameter;
	guint                  i;

	hold (slow, 1120.0, 400.0);
	g_assert_cmpfloat (lrg_changing_get_share (slow, "austenite", -1.0), >, 0.999);
	/* at 1200 F it begins within 5 s and is done after 30 */
	hold (slow, 922.0, 5.0);
	physics_check ("change", "steel at 1200 F has begun to change after 5 s", "NBS Monograph 18, figure 8", "", 0.01, lrg_changing_get_share (slow, "pearlite", -1.0), 0.004);
	hold (slow, 922.0, 25.0);
	physics_check ("change", "and is done after 30 s", "NBS Monograph 18, figure 8", "", 0.99, lrg_changing_get_share (slow, "pearlite", -1.0), 0.01);

	/* into water: no time for pearlite */
	hold (wire, 1120.0, 120.0);
	lrg_change_around_init (&around);
	around.film = 8000.0;
	lrg_changing_step (wire, &around, 5.0);
	physics_check ("change", "martensite in steel quenched to 20 C", "Koistinen and Marburger (1959), Ms 430 F", "", 1.0 - exp (-0.011 * (494.3 - 293.15)),
	               lrg_changing_get_share (wire, "martensite", -1.0), 0.005);
	g_assert_cmpfloat (lrg_changing_get_share (wire, "pearlite", -1.0), <, 0.01);
	/* colder still more of the rest goes; warm again nothing comes back */
	around.vapour = 0.0;            /* no frost */
	around.temperature = 200.0;
	lrg_changing_step (wire, &around, 5.0);
	g_assert_cmpfloat_with_epsilon (lrg_changing_get_share (wire, "martensite", -1.0), 1.0 - exp (-0.011 * 294.3), 0.005);
	around.temperature = 293.15;
	lrg_changing_step (wire, &around, 60.0);
	g_assert_cmpfloat_with_epsilon (lrg_changing_get_share (wire, "martensite", -1.0), 1.0 - exp (-0.011 * 294.3), 0.005);

	/* an hour each */
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgChanging) blade = thing ("steel", LRG_CHANGING_PLATE, 0.0005, 1);

		hold (blade, 1120.0, 120.0);
		around.temperature = 150.0;             /* all of it martensite, as far as it goes */
		lrg_changing_step (blade, &around, 5.0);
		hold (blade, tempered[i][0], 3600.0);
		physics_check ("change", physics_words ("steel tempered for an hour at %.0f K: %.0f HRC", tempered[i][0], tempered[i][2]), "NBS Monograph 18, figure 15; ASTM E140", "HV",
		               tempered[i][1], lrg_changing_ask (blade, "hardness", -1.0) / 9.80665e6, 0.05 * tempered[i][1]);
	}
	/* Hollomon and Jaffe: an hour at 600 K is as good as so many at 550 K */
	{
		g_autoptr(LrgChanging) blade = thing ("steel", LRG_CHANGING_PLATE, 0.0005, 1);
		const gdouble          hours = pow (10.0, 600.0 * 20.0 / 550.0 - 20.0);

		hold (blade, 550.0, hours * 3600.0);
		parameter = lrg_changing_get_ripeness (blade, 0.0);
		physics_check ("change", "tempering at 550 K for as long as counts for an hour at 600 K", "Hollomon and Jaffe (1945)", "1000 K", 0.6 * 20.0, parameter, 0.01);
		/* in pieces the same */
		hold (blade, 550.0, 1.0);
		g_assert_cmpfloat_with_epsilon (lrg_changing_get_ripeness (blade, 0.0), parameter, 1e-3);
	}
	/* how fast it has to be cooled */
	while (high / low > 1.02)
	{
		g_autoptr(LrgChanging) wire2 = thing ("steel", LRG_CHANGING_PLATE, 0.0005, 1);
		const gdouble          rate = sqrt (low * high);
		gdouble                t;

		hold (wire2, 1120.0, 120.0);
		for (t = 1000.0; t > 500.0; t -= 2.0)
			hold (wire2, t, 2.0 / rate);
		if (lrg_changing_get_share (wire2, "austenite", -1.0) > 0.99)
			high = rate;
		else
			low = rate;
	}
	/* read off a diagram; the rule of Scheil is known to be on the slow side */
	physics_check ("change", "slowest quench of it without pearlite", "Callister (1997), princeton.edu/~maelabs/hpt/materials/mater_50.htm: 140", "K/s", 140.0, high, 70.0);
	g_test_message ("slowest quench without pearlite: %.0f K/s", high);
	g_assert_cmpfloat (high, >, 70.0);
	g_assert_cmpfloat (high, <, 280.0);
}

/* Thick steel is hard outside only. */
static void
test_through (void)
{
	g_autoptr(LrgChanging) thin = thing ("steel", LRG_CHANGING_BAR, 0.006, 8);
	g_autoptr(LrgChanging) thick = thing ("steel", LRG_CHANGING_BAR, 0.08, 16);
	LrgChangeAround        water;

	lrg_change_around_init (&water);
	water.film = 6000.0;
	hold (thin, 1120.0, 200.0);
	hold (thick, 1120.0, 3000.0);
	lrg_changing_step (thin, &water, 60.0);
	lrg_changing_step (thick, &water, 600.0);
	/* NBS Monograph 18: a bar of half an inch hardens through in water, one of four
	 * inches does not */
	g_test_message ("martensite in the middle: %.2f of 6 mm, %.2f of 80 mm", lrg_changing_get_share (thin, "martensite", 1.0), lrg_changing_get_share (thick, "martensite", 1.0));
	g_assert_cmpfloat (lrg_changing_get_share (thin, "martensite", 1.0), >, 0.7);
	g_assert_cmpfloat (lrg_changing_get_share (thick, "martensite", 1.0), <, 0.1);
	g_assert_cmpfloat (lrg_changing_ask (thick, "hardness", 0.0), >, 1.5 * lrg_changing_ask (thick, "hardness", 1.0));
	g_assert_cmpstr (lrg_changing_get_name (thick, 0.0), ==, "martensite");
	g_assert_cmpstr (lrg_changing_get_name (thick, 1.0), !=, "martensite");
}

typedef enum { SOFT, HARD, TEMPERED } Blade;

static LrgChanging *
forge (Blade how)
{
	LrgChanging    *blade = thing ("steel", LRG_CHANGING_PLATE, 0.003, 6);
	LrgChangeAround around;

	hold (blade, 1090.0, 120.0);
	lrg_change_around_init (&around);
	around.film = how == SOFT ? 15.0 : 1500.0;       /* air, oil */
	lrg_changing_step (blade, &around, how == SOFT ? 3600.0 : 60.0);
	if (how == TEMPERED)
	{
		/* a smith rubs it bright, to see its colours come */
		lrg_changing_polish (blade);
		around.film = 25.0;
		around.temperature = 593.0;             /* blue: a spring */
		lrg_changing_step (blade, &around, 5400.0);
		around.temperature = 293.15;
		lrg_changing_step (blade, &around, 3600.0);
	}
	return blade;
}

/* The same blade three times: one stays bent, one breaks, one springs back. */
static void
test_blades (void)
{
	g_autoptr(LrgChanging) soft = forge (SOFT);
	g_autoptr(LrgChanging) hard = forge (HARD);
	g_autoptr(LrgChanging) spring = forge (TEMPERED);
	LrgChanging           *blades[3];
	gdouble                stays[3];
	gdouble                broken[3];
	gdouble                color[2][3];
	const gdouble          kappa = 1.0 / 0.2;       /* round something of 40 cm */
	guint                  b;
	guint                  i;

	blades[0] = soft;
	blades[1] = hard;
	blades[2] = spring;
	for (b = 0; b < 3; b++)
	{
		g_autoptr(LrgSection) strip = lrg_changing_make_section (blades[b], 0.03);

		for (i = 1; i <= 100; i++)
			lrg_section_bend (strip, kappa * i / 100.0, 0.0, NULL);
		broken[b] = lrg_section_get_broken (strip);
		stays[b] = broken[b] > 0.5 ? 0.0 : lrg_section_get_curvature (strip, 0.0, NULL);
		g_test_message ("%s: %.0f HV, %.2f broken, %.2f of the bend stays", b == 0 ? "soft" : b == 1 ? "hard" : "tempered", lrg_changing_ask (blades[b], "hardness", 0.0) / 9.80665e6,
		                broken[b], stays[b] / kappa);
	}
	/* 1.54 GPa at the edge: soft steel yields at a third of it */
	g_assert_cmpfloat (broken[0], ==, 0.0);
	g_assert_cmpfloat (stays[0], >, 0.4 * kappa);
	g_assert_cmpfloat (broken[1], >, 0.5);
	g_assert_cmpfloat (broken[2], ==, 0.0);
	g_assert_cmpfloat (stays[2], <, 0.15 * kappa);
	/* and one sees which is which: blue */
	lrg_changing_get_color (spring, 0.0, color[0]);
	g_test_message ("its colour: %.3f %.3f %.3f", color[0][0], color[0][1], color[0][2]);
	g_assert_cmpfloat (color[0][2], >, 1.5 * color[0][0]);
	lrg_changing_polish (spring);
	lrg_changing_get_color (spring, 0.0, color[1]);
	g_assert_cmpfloat (color[1][2], <, 1.3 * color[1][0]);
}

/* ==== the others ==== */

/* How much of it has set: it weighs 1.037 then, for the water it has bound. */
static gdouble
set_of (LrgChanging *self)
{
	const gdouble share = lrg_changing_get_share (self, "stone", -1.0);

	return share / (1.037 - 0.037 * share);
}

static void
test_concrete (void)
{
	g_autoptr(LrgChanging) cold = thing ("concrete", LRG_CHANGING_PLATE, 0.01, 1);
	g_autoptr(LrgChanging) warm = thing ("concrete", LRG_CHANGING_PLATE, 0.01, 1);
	g_autoptr(LrgChanging) dried = thing ("concrete", LRG_CHANGING_PLATE, 0.05, 8);
	g_autoptr(LrgChanging) kept = thing ("concrete", LRG_CHANGING_PLATE, 0.05, 8);
	const gdouble          day = 86400.0;
	const gdouble          k = 2.894e-6;
	const gdouble          faster = exp (-40000.0 / R * (1.0 / 313.15 - 1.0 / 296.15));
	const gdouble          x = k * (7.0 * day - 18000.0);
	LrgChangeAround        wind;

	hold (cold, 296.15, 7.0 * day);
	physics_check ("change", "strength of concrete after 7 days at 23 C, by that in the end", "Carino (1984): k (t - t0) / (1 + k (t - t0))", "", x / (1.0 + x),
	               set_of (cold), 0.005);
	/* ASTM C1074: at 40 C it is as old after so much less */
	hold (warm, 313.15, 7.0 * day / faster);
	physics_check ("change", "the same age at 40 C", "ASTM C1074, 40 kJ/mol: 2.42 times as fast", "", x / (1.0 + x), set_of (warm), 0.005);
	/* in sun and wind its skin is dry before it is stone, and stays weak */
	lrg_change_around_init (&wind);
	wind.temperature = 308.0;
	wind.film = 30.0;
	wind.vapour = 800.0;
	lrg_changing_step (dried, &wind, 28.0 * day);
	wind.vapour = -1.0;             /* and under a sheet */
	lrg_changing_step (kept, &wind, 28.0 * day);
	g_assert_cmpfloat (lrg_changing_get_share (dried, "stone", 0.0), <, 0.85 * lrg_changing_get_share (kept, "stone", 0.0));
	g_assert_cmpfloat (lrg_changing_ask (dried, "compressive-strength", 0.0), <, 25e6);
	g_assert_cmpstr (lrg_changing_get_name (cold, -1.0), ==, "concrete");
}

static void
test_bread (void)
{
	g_autoptr(LrgChanging) held = thing ("bread", LRG_CHANGING_PLATE, 0.002, 1);
	g_autoptr(LrgChanging) loaf = thing ("bread", LRG_CHANGING_BALL, 0.11, 24);
	LrgChangeAround        oven;
	gdouble                vapour;
	gdouble                baked = 0.0;
	guint                  minutes = 0;
	guint                  i;

	hold (held, 348.15, 120.0);
	physics_check ("change", "starch in dough after 2 min at 75 C", "Zanoni et al. (1995): 2.8e18 / s, 138 kJ/mol", "", 1.0 - exp (-120.0 * 2.8e18 * exp (-138000.0 / (R * 348.15))),
	               lrg_changing_get_share (held, "crumb", -1.0), 0.005);
	lrg_change_around_init (&oven);
	oven.temperature = 493.0;
	oven.film = 15.0;
	oven.vapour = 5000.0;
	while (lrg_changing_get_share (loaf, "crumb", 1.0) < 0.98 && minutes < 200)
	{
		lrg_changing_step (loaf, &oven, 60.0);
		minutes++;
		/* its middle is never hotter than water boils */
		g_assert_cmpfloat (lrg_changing_get_temperature (loaf, 1.0), <, 374.0);
	}
	lrg_changing_get_given (loaf, &vapour, NULL, NULL, NULL);
	baked = lrg_changing_get_share (loaf, "crust", 0.0);
	g_test_message ("baked after %u min, %.1f %% lighter, crust %.2f, at its skin %.0f K", minutes, 100.0 * vapour / 1.7, baked, lrg_changing_get_temperature (loaf, 0.0));
	/* a pound of bread takes 25 to 45 minutes at 220 C and loses 8 to 15 % */
	g_assert_cmpuint (minutes, >, 20);
	g_assert_cmpuint (minutes, <, 55);
	g_assert_cmpfloat (vapour / 1.7, >, 0.05);
	g_assert_cmpfloat (vapour / 1.7, <, 0.2);
	g_assert_cmpfloat (baked, >, 0.2);
	g_assert_cmpfloat (lrg_changing_get_share (loaf, "char", 0.0), <, 0.2);
	g_assert_cmpstr (lrg_changing_get_name (loaf, 1.0), ==, "bread");
	/* forgotten */
	oven.temperature = 560.0;
	lrg_changing_step (loaf, &oven, 3.0 * 3600.0);
	for (i = 0; i < lrg_change_get_n_phases (lrg_changing_get_change (loaf)); i++)
		g_test_message ("burnt: %s %.3f, %.0f K", lrg_change_get_phase (lrg_changing_get_change (loaf), i),
		                lrg_changing_get_share (loaf, lrg_change_get_phase (lrg_changing_get_change (loaf), i), 0.0), lrg_changing_get_temperature (loaf, 0.0));
	g_assert_cmpfloat (lrg_changing_get_share (loaf, "char", 0.0), >, 0.8);
	g_assert_cmpstr (lrg_changing_get_name (loaf, 0.0), ==, "charcoal");
}

/* Hours pass and then a frame, as after a jump in time: the water that the clay set free
 * in the hours does not come off in the frame. */
static void
test_after_hours (void)
{
	g_autoptr(LrgChanging) kiln = thing ("brick", LRG_CHANGING_PLATE, 0.06, 12);
	LrgChangeAround        around;
	gdouble                t;

	lrg_change_around_init (&around);
	around.film = 6.0;
	around.vapour = 1600.0;
	lrg_changing_step (kiln, &around, 14.0 * 86400.0);
	around.film = 20.0;
	for (t = 0.0; t < 1.0; t += 0.005)
	{
		around.temperature = 293.0 + 1000.0 * t;
		lrg_changing_step (kiln, &around, 1000.0);
		lrg_changing_step (kiln, &around, 1.0 / 60.0);
		g_assert_cmpfloat (lrg_changing_get_flaw (kiln, "burst"), ==, 0.0);
	}
	g_assert_cmpfloat (lrg_changing_get_share (kiln, "clay", -1.0), <, 0.1);
}

/* Nothing gets hotter than what heats it, whatever boils off meanwhile and however the
 * time is cut. */
static void
test_no_hotter (void)
{
	static const gdouble cuts[] = { 0.1, 1.0, 20.0, 240.0 };
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (cuts); i++)
	{
		g_autoptr(LrgChanging) sugar = thing ("caramel", LRG_CHANGING_PLATE, 0.002, 1);
		LrgChangeAround        pan;
		gdouble                t;
		gdouble                hottest = 0.0;

		lrg_change_around_init (&pan);
		pan.film = 200.0;
		pan.emissivity = 0.0;
		pan.vapour = 0.0;
		pan.temperature = 470.0;
		for (t = 0.0; t < 480.0 - 1e-6; t += cuts[i])
		{
			lrg_changing_step (sugar, &pan, cuts[i]);
			hottest = MAX (hottest, lrg_changing_get_temperature (sugar, 0.0));
		}
		g_test_message ("in steps of %g s: %.1f K at most, %.3f sugar left", cuts[i], hottest, lrg_changing_get_share (sugar, "sugar", -1.0));
		g_assert_cmpfloat (hottest, <, 470.0 + 1e-3);
		g_assert_cmpfloat (lrg_changing_get_share (sugar, "sugar", -1.0), <, 1e-6);
	}
}

static void
test_brick (void)
{
	g_autoptr(LrgChanging) good = thing ("brick", LRG_CHANGING_PLATE, 0.06, 12);
	g_autoptr(LrgChanging) hasty = thing ("brick", LRG_CHANGING_PLATE, 0.06, 12);
	g_autoptr(LrgChanging) wet = thing ("brick", LRG_CHANGING_PLATE, 0.06, 12);
	g_autoptr(LrgStateBuffer) hot = lrg_state_buffer_new ();
	LrgChangeAround        around;
	gdouble                t;

	/* two weeks in a shed, a day up, some hours at 1000 C, a day down */
	lrg_change_around_init (&around);
	around.film = 6.0;
	around.vapour = 1600.0;
	lrg_changing_step (good, &around, 14.0 * 86400.0);
	g_test_message ("dry: %.3f water, %.2f cracked", lrg_changing_get_water (good, -1.0), lrg_changing_get_flaw (good, "cracked"));
	g_assert_cmpfloat (lrg_changing_get_water (good, -1.0), <, 0.1);
	around.film = 20.0;
	for (t = 0.0; t < 1.0; t += 0.01)
	{
		around.temperature = 293.0 + 1000.0 * t;
		lrg_changing_step (good, &around, 2000.0);
	}
	lrg_changing_step (good, &around, 6.0 * 3600.0);
	lrg_changing_save_state (good, hot);
	lrg_state_buffer_rewind (hot);
	g_assert_true (lrg_changing_load_state (hasty, hot, NULL));
	for (t = 0.0; t < 1.0; t += 0.01)
	{
		around.temperature = 1293.0 - 1000.0 * t;
		lrg_changing_step (good, &around, 1000.0);
	}
	g_test_message ("slowly: brick %.2f, cracked %.2f, burst %.2f", lrg_changing_get_share (good, "brick", -1.0), lrg_changing_get_flaw (good, "cracked"), lrg_changing_get_flaw (good, "burst"));
	g_assert_cmpfloat (lrg_changing_get_share (good, "brick", -1.0), >, 0.9);
	g_assert_cmpfloat (lrg_changing_get_flaw (good, "burst"), ==, 0.0);
	g_assert_cmpfloat (lrg_changing_get_flaw (good, "cracked"), <, 0.2);
	g_assert_cmpfloat (lrg_changing_ask (good, "compressive-strength", -1.0), >, 2.5e7);
	g_assert_cmpstr (lrg_changing_get_name (good, -1.0), ==, "brick");
	/* wet into the fire */
	around.temperature = 1200.0;
	around.film = 40.0;
	lrg_changing_step (wet, &around, 3600.0);
	g_assert_cmpfloat (lrg_changing_get_flaw (wet, "burst"), >, 0.3);
	/* out of the fire into cold water */
	g_assert_cmpfloat (lrg_changing_get_flaw (hasty, "nothing"), ==, 0.0);
	around.temperature = 285.0;
	around.film = 3000.0;
	t = lrg_changing_get_flaw (hasty, "cracked");
	lrg_changing_step (hasty, &around, 20.0);
	g_assert_cmpfloat (lrg_changing_get_flaw (hasty, "cracked"), >, t);
}

static void
test_melts (void)
{
	g_autoptr(LrgChange)   melting = lrg_change_new_from_data ("type: change\nphases:\n  ice: { density: 917, heat-capacity: 2100, conductivity: 2.2 }\n"
	                                                           "  water: { density: 1000, heat-capacity: 4186, conductivity: 0.6 }\n"
	                                                           "steps:\n  - { from: ice, to: water, law: above, at: 273.15, heat: 334000 }\n", -1, NULL);
	g_autoptr(LrgChanging) ice = lrg_changing_new (melting, LRG_CHANGING_PLATE, 0.002, 1);
	g_autoptr(LrgChanging) sugar = thing ("caramel", LRG_CHANGING_PLATE, 0.002, 1);
	g_autoptr(LrgChanging) ore = thing ("iron", LRG_CHANGING_BALL, 0.05, 4);
	LrgChangeAround        pan;
	gdouble                taken;
	gdouble                gas;
	gdouble                flat = 0.0;
	gdouble                before;
	guint                  i;

	/* in water that is stirred, at 293.15 K */
	lrg_change_around_init (&pan);
	pan.film = 50.0;
	pan.emissivity = 0.0;
	pan.vapour = 0.0;
	lrg_changing_set_temperature (ice, 263.0);
	for (i = 0; i < 6000 && lrg_changing_get_share (ice, "ice", -1.0) > 1e-6; i++)
	{
		before = lrg_changing_get_temperature (ice, 0.0);
		lrg_changing_step (ice, &pan, 0.1);
		if (fabs (before - 273.15) < 0.2 && fabs (lrg_changing_get_temperature (ice, 0.0) - 273.15) < 0.2)
			flat += 0.1;
	}
	/* while it melts it gets no warmer: L rho d / (2 h dT) */
	before = 334000.0 * 917.0 * 0.001 / (50.0 * 20.0);
	physics_check ("change", "a sheet of ice of 2 mm in water of 20 C melts for", "its heat of melting by the heat that comes", "s", before, flat, 0.05 * before);
	/* Sugar in a pan: brown in some minutes, black when it is left there.  133 W/(m2 K)
	 * over 11 K bring in 1.5 kW/m2, and melting it, with the water that caramel gives
	 * off, takes 363 kJ/m2 from each side: four minutes after it is hot. */
	pan.temperature = 470.0;
	pan.film = 200.0;
	lrg_changing_step (sugar, &pan, 330.0);
	g_assert_cmpfloat (lrg_changing_get_share (sugar, "sugar", -1.0), <, 0.01);
	g_assert_cmpfloat (lrg_changing_get_share (sugar, "caramel", -1.0), >, 0.4);
	g_assert_cmpfloat (lrg_changing_get_share (sugar, "char", -1.0), <, 0.3);
	pan.temperature = 530.0;
	lrg_changing_step (sugar, &pan, 1200.0);
	g_assert_cmpstr (lrg_changing_get_name (sugar, 0.0), ==, "charcoal");

	hold (ore, 1373.0, 100.0 * 3600.0);
	lrg_changing_get_given (ore, NULL, &gas, NULL, &taken);
	physics_check ("change", "iron from ore with charcoal", "Fe2O3 + 3/2 C, 85 % of it", "kg/kg", 0.85 * 111.69 / 177.71, lrg_changing_get_share (ore, "iron", -1.0) * (1.0 - gas), 0.006);
	g_assert_cmpfloat_with_epsilon (gas, 0.32, 0.001);
	g_assert_cmpfloat (taken, >, 1.0e6);
}

/* ==== rules of games ==== */

static gdouble
sing (const LrgChangeCase *what,
      gpointer             user_data)
{
	(*(guint *) user_data)++;
	g_assert_true (LRG_IS_CHANGE (what->change));
	return what->temperature < 250.0 ? lrg_change_get_number (what->change, what->step, "how-much", 0.1) : 0.0;
}

static gdouble
bored (const LrgFlawCase *what,
       gpointer           user_data)
{
	return what->temperature / lrg_change_get_flaw_number (what->change, what->flaw, "at", 1e9);
}

static void
test_own (void)
{
	static const gchar *const text = "type: change\nname: spell\nphases:\n  lead: { density: 11340 }\n  gold: { becomes: gold, density: 19300, glitter: 3 }\n"
	                                 "steps:\n  - { from: lead, to: gold, law: singing, how-much: 0.5 }\nflaws:\n  - { name: dull, law: boredom, at: 400 }\n";
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgChange)   change = NULL;
	g_autoptr(LrgChanging) it = NULL;
	g_autoptr(LrgStuff)    stuff = NULL;
	g_auto(GStrv)          laws = NULL;
	LrgChangeAround        around;
	const gdouble         *rows;
	guint                  calls = 0;
	guint                  n;

	g_assert_null (lrg_change_new_from_data (text, -1, &error));
	g_assert_error (error, LRG_CHANGE_ERROR, LRG_CHANGE_ERROR_UNKNOWN);
	g_clear_error (&error);
	lrg_change_register_law ("singing", sing, &calls, NULL);
	lrg_change_register_flaw ("boredom", bored, NULL, NULL);
	laws = lrg_change_list_laws ();
	g_assert_cmpuint (g_strv_length (laws), ==, 9);
	change = lrg_change_new_from_data (text, -1, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_change_get_name (change), ==, "spell");
	g_assert_cmpuint (lrg_change_get_n_phases (change), ==, 2);
	g_assert_cmpstr (lrg_change_get_phase (change, 1), ==, "gold");
	g_assert_cmpint (lrg_change_find_phase (change, "lead"), ==, 0);
	g_assert_cmpint (lrg_change_find_phase (change, "tin"), ==, -1);
	g_assert_cmpuint (lrg_change_get_n_steps (change), ==, 1);
	g_assert_false (lrg_change_get_table (change, 0, &n, &rows));
	it = lrg_changing_new (change, LRG_CHANGING_BALL, 0.1, 3);
	g_assert_true (lrg_changing_get_change (it) == change);
	lrg_change_around_init (&around);
	lrg_changing_step (it, &around, 1.0);
	g_assert_cmpfloat (lrg_changing_get_share (it, "gold", -1.0), ==, 0.0);
	g_assert_cmpfloat (lrg_changing_get_flaw (it, "dull"), ==, 0.0);
	hold (it, 200.0, 1.0);
	g_assert_cmpuint (calls, >, 0);
	g_assert_cmpfloat (lrg_changing_get_share (it, "gold", -1.0), >=, 0.49);
	stuff = lrg_changing_get_stuff (it, -1.0);
	/* only one of the two has it */
	g_assert_cmpfloat (lrg_stuff_ask (stuff, "glitter"), ==, 3.0);
	g_assert_true (isnan (lrg_stuff_ask (stuff, "taste")));
	hold (it, 500.0, 1.0);
	g_assert_cmpfloat (lrg_changing_get_flaw (it, "dull"), ==, 1.0);
}

static void
test_bad_files (void)
{
	static const gchar *const bad[] = {
		"type: material\nphases: { a: {} }\n", "type: change\n", "type: change\nphases: {}\n", "type: change\nphases: { a: { density: heavy } }\n",
		"type: change\nphases: { a: {} }\nsteps: [ { from: a, to: b, law: above } ]\n", "type: change\nphases: { a: {}, b: {} }\nsteps: [ { from: a, to: b } ]\n",
		"type: change\nphases: { a: {}, b: {} }\nsteps: [ { from: a, to: b, law: above, water: 0.7, gas: 0.7 } ]\n",
		"type: change\nphases: { a: {}, b: {} }\nsteps: [ { from: a, to: b, law: nose, times: [[500, 1, 5], [400, 1, 5]] } ]\n",
		"type: change\nphases: { a: {}, b: {} }\nsteps: [ { from: a, to: b, law: nose, times: [[500, 5, 1]] } ]\n",
		"type: change\nphases: { a: { stiffness: { by: mood, points: [[1, 2]] } } }\n", "type: change\nphases: { a: { stiffness: { by: ripeness, points: [[2, 2], [1, 1]] } } }\n",
		"type: change\nphases: { a: { stiffness: { by: ripeness, points: [] } } }\n", "type: change\nphases: { a: {} }\nwhatever: 3\n", "type: change\nphases: { a: {} }\nstarts-as: b\n",
		"type: change\nphases: { a: {} }\nflaws: [ { law: nobody } ]\n", "type: change\nphases: { a: {} }\nwater: -1\n", "type: change\nphases: { a: { color: [1] } }\n", "[]", "" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) error = NULL;

		if (lrg_change_new_from_data (bad[i], -1, &error) != NULL)
			g_error ("this was read: %s", bad[i]);
		g_assert_nonnull (error);
	}
	g_assert_cmpuint (lrg_change_error_quark (), !=, 0);
}

/* @n times @line after @before, each with its number for "@": refused, but not with one less */
static void
one_too_many (const gchar *before,
              const gchar *line,
              guint        n)
{
	guint i;
	guint k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(GString)   text = g_string_new (before);
		g_autoptr(GError)    error = NULL;
		g_autoptr(LrgChange) change = NULL;

		for (i = 0; i < n - k; i++)
		{
			g_autofree gchar *number = g_strdup_printf ("%u", i + 1);

			g_string_append (text, line);
			g_string_replace (text, "@", number, 0);
		}
		change = lrg_change_new_from_data (text->str, -1, &error);
		if (k == 0)
			g_assert_error (error, LRG_CHANGE_ERROR, LRG_CHANGE_ERROR_INVALID);
		else
			g_assert_no_error (error);
		g_assert_true ((change != NULL) == (k == 1));
	}
}

static void
test_too_much (void)
{
	g_autoptr(GString) text = g_string_new ("type: change\nphases: { a: {} }\n");
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *folder = g_dir_make_tmp ("lrg-change-XXXXXX", &error);
	g_autofree gchar  *path = g_build_filename (folder, "much.change.yaml", NULL);
	guint              i;

	g_assert_no_error (error);
	one_too_many ("type: change\nphases:\n", "  p@: {}\n", 33);
	one_too_many ("type: change\nphases:\n  a:\n", "    number-@: 1\n", 65);
	one_too_many ("type: change\nphases: { a: {}, b: {} }\nsteps:\n  - from: a\n    to: b\n    law: nose\n    times:\n", "      - [@, 1, 5]\n", 1001);
	one_too_many ("type: change\nphases: { a: {} }\ntints:\n", "  - [@, 0, 0, 0, 0]\n", 257);
	for (i = 0; i < 3000; i++)
		g_string_append_printf (text, "#%99s\n", "");
	g_assert_true (g_file_set_contents (path, text->str, -1, NULL));
	g_assert_null (lrg_change_new_from_file (path, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE);
	remove (path);
	remove (folder);
}

static void
test_saved (void)
{
	g_autoptr(LrgChanging)     loaf = thing ("bread", LRG_CHANGING_BALL, 0.1, 10);
	g_autoptr(LrgChanging)     again = thing ("bread", LRG_CHANGING_BALL, 0.1, 10);
	g_autoptr(LrgChanging)     other = thing ("bread", LRG_CHANGING_BALL, 0.1, 9);
	g_autoptr(LrgStateBuffer)  buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer)  empty = lrg_state_buffer_new ();
	g_autoptr(GError)          error = NULL;
	g_autoptr(LrgChangeAround) copy = NULL;
	LrgChangeAround            oven;

	lrg_change_around_init (&oven);
	oven.temperature = 500.0;
	copy = lrg_change_around_copy (&oven);
	g_assert_cmpfloat (copy->temperature, ==, 500.0);
	lrg_changing_step (loaf, &oven, 1200.0);
	lrg_changing_save_state (loaf, buffer);
	lrg_state_buffer_rewind (buffer);
	g_assert_true (lrg_changing_load_state (again, buffer, &error));
	g_assert_no_error (error);
	lrg_changing_step (loaf, &oven, 1200.0);
	lrg_changing_step (again, &oven, 1200.0);
	g_assert_cmpfloat (lrg_changing_get_temperature (loaf, 1.0), ==, lrg_changing_get_temperature (again, 1.0));
	g_assert_cmpfloat (lrg_changing_get_share (loaf, "crust", 0.0), ==, lrg_changing_get_share (again, "crust", 0.0));
	lrg_state_buffer_rewind (buffer);
	g_assert_false (lrg_changing_load_state (other, buffer, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_false (lrg_changing_load_state (other, empty, &error));
	g_assert_nonnull (error);
}

/* The same bread whatever a picture takes. */
/* A loaf in the oven: it rises until its starch has set, gets a crust above and one on the
 * stone below, and somebody forgets it there. */
static void
test_loaf (void)
{
	g_autoptr(LrgChanging) loaf = thing ("bread", LRG_CHANGING_LAYER, 0.06, 40);
	g_autoptr(LrgChanging) none = thing ("caramel", LRG_CHANGING_LAYER, 0.01, 4);
	LrgChangeAround        oven;
	LrgChangeAround        stone;
	gdouble                density;
	gdouble                top;
	gdouble                heat[2];
	gdouble                vapour;
	gdouble                gas;
	gdouble                taken;
	gdouble                stored;

	lrg_change_around_init (&oven);
	oven.temperature = 493.0;
	oven.film = 20.0;
	oven.vapour = 4000.0;
	stone = oven;
	stone.film = 60.0;
	stone.emissivity = 0.0;
	stored = lrg_changing_get_heat (loaf);
	lrg_changing_set_below (loaf, &stone);
	lrg_changing_step (loaf, &oven, 300.0);
	/* not set yet within, and growing */
	g_assert_cmpfloat (lrg_changing_get_swell (loaf, 0.0), >, 1.05);
	lrg_changing_step (loaf, &oven, 35.0 * 60.0);
	density = 226.0 * lrg_changing_get_mass (loaf) / lrg_changing_get_swell (loaf, -1.0);
	physics_check ("change", "a litre of baked bread, by its weight", "white pan bread 4.0 cm3/g (Food Sci. Technol. Res. 23, 181), 3 to 4 (American Society of Baking)", "cm3/g", 4.0, 1e3 / density, 0.8);
	top = lrg_changing_get_depth_of (loaf, "crust", 0.3);
	g_test_message ("swell %.2f, crust %.1f mm above, %.2f of its bottom, middle %.0f K, water within %.2f", lrg_changing_get_swell (loaf, -1.0), 1e3 * top,
	                lrg_changing_get_share (loaf, "crust", 1.0), lrg_changing_get_temperature (loaf, 0.5), lrg_changing_get_water (loaf, 0.5));
	g_assert_cmpfloat (top, >, 0.0005);
	g_assert_cmpfloat (top, <, 0.012);
	g_assert_cmpfloat (lrg_changing_get_share (loaf, "crust", 1.0), >, 0.15);        /* the stone browns it too */
	g_assert_cmpfloat (lrg_changing_get_share (loaf, "crumb", 0.5), >, 0.95);
	g_assert_cmpfloat (lrg_changing_get_share (loaf, "crust", 0.5), <, 0.01);
	g_assert_cmpfloat (lrg_changing_get_water (loaf, 0.5), >, 0.5);
	g_assert_cmpfloat (lrg_changing_get_depth_of (loaf, "nonsense", 0.5), ==, 0.0);
	/* cooled it keeps its size; dough that is taken out early falls in */
	{
		const gdouble baked = lrg_changing_get_swell (loaf, 0.5);

		LrgChangeAround kitchen;

		lrg_change_around_init (&kitchen);
		lrg_changing_set_below (loaf, NULL);
		lrg_changing_step (loaf, &kitchen, 12.0 * 3600.0);
		g_assert_cmpfloat (lrg_changing_get_temperature (loaf, 0.5), <, 300.0);
		g_assert_cmpfloat_with_epsilon (lrg_changing_get_swell (loaf, 0.5), baked, 0.03 * baked);
		lrg_changing_set_below (loaf, &stone);
	}
	/* a night in the oven: coal, and nothing is lost of it from the books */
	lrg_changing_step (loaf, &oven, 12.0 * 3600.0);
	oven.temperature = stone.temperature = 573.0;
	lrg_changing_set_below (loaf, &stone);
	lrg_changing_step (loaf, &oven, 24.0 * 3600.0);
	g_assert_cmpfloat (lrg_changing_get_share (loaf, "char", -1.0), >, 0.95);
	g_assert_cmpstr (lrg_changing_get_name (loaf, -1.0), ==, "charcoal");
	lrg_changing_get_given (loaf, &vapour, &gas, &heat[0], &taken);
	g_assert_cmpfloat_with_epsilon (lrg_changing_get_mass (loaf) + vapour + gas, 1.7, 1e-9);
	heat[1] = lrg_changing_get_heat (loaf) - stored;
	g_assert_cmpfloat_with_epsilon (heat[1], heat[0] - taken - vapour * 2.26e6, 1e-6 * fabs (heat[0]));
	/* what does not rise does not */
	hold (none, 500.0, 600.0);
	g_assert_cmpfloat (lrg_changing_get_swell (none, -1.0), ==, 1.0);
}

/* Water in a thing freezes at 273.15 K and holds it there. */
static void
test_frost (void)
{
	const gdouble          day = 86400.0;
	g_autoptr(LrgChanging) wet = thing ("concrete", LRG_CHANGING_PLATE, 0.01, 1);
	g_autoptr(LrgChanging) first = thing ("concrete", LRG_CHANGING_PLATE, 0.15, 6);
	g_autoptr(LrgChanging) third = thing ("concrete", LRG_CHANGING_PLATE, 0.15, 6);
	g_autoptr(LrgChanging) never = thing ("concrete", LRG_CHANGING_PLATE, 0.15, 6);
	LrgChangeAround        night;
	LrgChangeAround        mild;
	gdouble                heat;
	gdouble                strengths[3];
	gdouble                seconds = 0.0;

	lrg_change_around_init (&night);
	night.temperature = 253.15;
	night.film = 20.0;
	night.emissivity = 0.0;
	night.vapour = -1.0;
	lrg_changing_set_temperature (wet, 273.15);
	while (lrg_changing_get_ice (wet, -1.0) < 0.9999 * lrg_changing_get_water (wet, -1.0) && seconds < 1e5)
	{
		lrg_changing_step (wet, &night, 2.0);
		seconds += 2.0;
	}
	/* 5 mm on each side, 2175 kg/m3 with 0.08 of water: L w rho x / dT, through the wind's film and half of it */
	heat = 334e3 * 0.08 * 2175.0 * 0.005 / 20.0 * (1.0 / 20.0 + 0.0025 / 1.448);
	physics_check ("change", "10 mm of wet concrete at 0 C freeze in a wind of -20 C after", "heat of freezing by what the wind takes", "s", heat, seconds, 0.03 * heat);
	g_assert_cmpfloat_with_epsilon (lrg_changing_get_temperature (wet, 0.0), 273.15, 1.5);

	/* the first night outdoors at -12 C, and after three days in the warm */
	mild = night;
	mild.temperature = 293.15;
	night.temperature = 261.0;
	lrg_changing_step (first, &night, 0.5 * day);
	lrg_changing_step (third, &mild, 3.0 * day);
	lrg_changing_step (third, &night, 0.5 * day);
	lrg_changing_step (first, &mild, 28.0 * day);
	lrg_changing_step (third, &mild, 25.0 * day);
	lrg_changing_step (never, &mild, 28.0 * day);
	strengths[0] = lrg_changing_ask (first, "compressive-strength", -1.0);
	strengths[1] = lrg_changing_ask (third, "compressive-strength", -1.0);
	strengths[2] = lrg_changing_ask (never, "compressive-strength", -1.0);
	g_test_message ("after 28 days: %.1f MPa when it froze on its first night (%.2f of it), %.1f when on its third (%.2f), %.1f", strengths[0] / 1e6, lrg_changing_get_flaw (first, "frozen"),
	                strengths[1] / 1e6, lrg_changing_get_flaw (third, "frozen"), strengths[2] / 1e6);
	physics_check ("change", "concrete that froze on its first night by that which did not", "PCA: up to half is lost", "", 0.5, strengths[0] / strengths[2], 0.03);
	g_assert_cmpfloat (strengths[1], >, 0.97 * strengths[2]);
	g_assert_cmpfloat (lrg_changing_get_ice (first, -1.0), ==, 0.0);
}

static void
test_steps (void)
{
	static const gdouble steps[] = { 0.02, 0.5, 60.0, 2400.0 };
	gdouble              water[4];
	gdouble              crust[4];
	guint                s;

	for (s = 0; s < 4; s++)
	{
		g_autoptr(LrgChanging) loaf = thing ("bread", LRG_CHANGING_BALL, 0.08, 8);
		LrgChangeAround        oven;
		guint                  i;

		lrg_change_around_init (&oven);
		oven.temperature = 500.0;
		oven.film = 15.0;
		for (i = 0; i < (guint) lrint (2400.0 / steps[s]); i++)
			lrg_changing_step (loaf, &oven, steps[s]);
		water[s] = lrg_changing_get_water (loaf, -1.0);
		crust[s] = lrg_changing_get_share (loaf, "crust", -1.0);
		g_test_message ("steps of %g s: water %.4f, crust %.4f", steps[s], water[s], crust[s]);
		g_assert_cmpfloat_with_epsilon (water[s], water[0], 0.02);
		g_assert_cmpfloat_with_epsilon (crust[s], crust[0], 0.03);
	}
}

static void
test_extremes (void)
{
	static const gchar *const names[] = { "steel", "concrete", "bread", "brick", "caramel", "iron" };
	guint64                   seed = 11;
	guint                     i;

	for (i = 0; i < 120; i++)
	{
		g_autoptr(LrgChanging) it = thing (names[i % 6u], (LrgChangingShape) (i % 4u), test_pick (&seed), i % 9u);
		guint                  j;
		gdouble                color[3];

		lrg_changing_set_temperature (it, test_pick (&seed));
		lrg_changing_set_water (it, test_pick (&seed));
		for (j = 0; j < 4; j++)
		{
			LrgChangeAround around;
			gdouble         seconds = test_pick (&seed);

			around.temperature = test_pick (&seed);
			around.film = test_pick (&seed);
			around.emissivity = test_pick (&seed);
			around.vapour = test_pick (&seed);
			around.pressure = test_pick (&seed);
			around.press = test_pick (&seed);
			around.mixing = test_pick (&seed);
			lrg_changing_step (it, &around, seconds > 1e6 ? 1e6 : seconds);
			g_assert_true (isfinite (lrg_changing_get_temperature (it, 0.0)));
			g_assert_true (isfinite (lrg_changing_get_water (it, -1.0)));
			g_assert_true (isfinite (lrg_changing_get_stress (it, 0.5)));
			g_assert_true (isfinite (lrg_changing_get_ripeness (it, -1.0)));
			g_assert_cmpfloat (lrg_changing_get_mass (it), >=, 0.0);
		}
		lrg_changing_get_color (it, 0.0, color);
		g_assert_true (isfinite (color[0]));
		{
			g_autoptr(LrgSection) strip = lrg_changing_make_section (it, 0.1);

			g_assert_true (isfinite (lrg_section_bend (strip, 1.0, 0.0, NULL)));
		}
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	lrg_change_around_free (NULL);
	g_test_add_func ("/substance/change/heat", test_heat);
	g_test_add_func ("/substance/change/wet-bulb", test_wet_bulb);
	g_test_add_func ("/substance/change/kept", test_kept);
	g_test_add_func ("/substance/change/steel", test_steel);
	g_test_add_func ("/substance/change/through", test_through);
	g_test_add_func ("/substance/change/blades", test_blades);
	g_test_add_func ("/substance/change/concrete", test_concrete);
	g_test_add_func ("/substance/change/bread", test_bread);
	g_test_add_func ("/substance/change/brick", test_brick);
	g_test_add_func ("/substance/change/after-hours", test_after_hours);
	g_test_add_func ("/substance/change/no-hotter", test_no_hotter);
	g_test_add_func ("/substance/change/melts", test_melts);
	g_test_add_func ("/substance/change/own", test_own);
	g_test_add_func ("/substance/change/bad-files", test_bad_files);
	g_test_add_func ("/substance/change/too-much", test_too_much);
	g_test_add_func ("/substance/change/saved", test_saved);
	g_test_add_func ("/substance/change/loaf", test_loaf);
	g_test_add_func ("/substance/change/frost", test_frost);
	g_test_add_func ("/substance/change/steps", test_steps);
	g_test_add_func ("/substance/change/extremes", test_extremes);
	return g_test_run ();
}
