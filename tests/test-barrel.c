/* test-barrel.c - heat, dirt and wear of a gun
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

/* a carbine */
static const LrgBarrelSpec carbine = { 0.37, 5.56e-3, 0.0185, 0.178, 2.5e-4, 0.3 };

static void
fire (LrgCartridge  *cartridge,
      LrgBarrelHeat *heat,
      guint          n,
      gdouble        pause)
{
	const LrgBarrelAir air = { 293.15, 0.0, 0.0 };
	guint              i;

	for (i = 0; i < n; i++)
	{
		LrgInteriorSetup setup;
		LrgInteriorShot  shot;

		lrg_interior_setup_init (&setup, carbine.length);
		setup.wall = heat->kelvin[0];
		lrg_interior_fire (cartridge, &setup, &shot);
		lrg_barrel_heat_fire (heat, &carbine, &shot);
		/* 800 a minute, and a pause for a new magazine */
		lrg_barrel_heat_step (heat, &carbine, &air, (i + 1u) % 30u == 0 ? pause : 60.0 / 800.0);
	}
}

/* A magazine makes it too hot to hold, a few make cartridges go off by themselves, and at
 * some 500 without a pause it is red: the army's carbines failed at 740 °C after 540. */
static void
test_heat (void)
{
	g_autoptr(LrgCartridge) cartridge = NULL;
	LrgCartridgeSpec        spec;
	LrgBarrelHeat           heat;
	const LrgBarrelAir      still = { 293.15, 0.0, 0.0 };
	const LrgBarrelAir      wind = { 293.15, 8.0, 0.0 };
	const LrgBarrelAir      water = { 288.15, 0.0, 1.0 };
	LrgBarrelHeat           a, b, c;
	gdouble                 cold;

	lrg_cartridge_spec_init (&spec, LRG_CARTRIDGE_KIND_5_56X45);
	cartridge = lrg_cartridge_new (&spec, NULL);
	lrg_barrel_heat_init (&heat, 293.15);
	cold = lrg_barrel_heat_get_spread (&heat, &carbine);
	g_assert_cmpfloat (cold, ==, carbine.spread);
	g_assert_cmpfloat (lrg_barrel_heat_get_cook_off (&heat), ==, G_MAXDOUBLE);
	fire (cartridge, &heat, 30, 4.0);
	g_test_message ("30 rounds: %.0f °C", heat.kelvin[5] - 273.15);
	g_assert_cmpfloat (heat.kelvin[5], >, 333.0);
	g_assert_cmpfloat (heat.kelvin[5], <, 413.0);
	fire (cartridge, &heat, 120, 4.0);
	g_test_message ("150 rounds: %.0f °C, a cartridge goes off after %.1f s", heat.kelvin[5] - 273.15, lrg_barrel_heat_get_cook_off (&heat));
	g_assert_cmpfloat (lrg_barrel_heat_get_cook_off (&heat), <, 30.0);
	{
		LrgBarrelHeat glows = heat;

		/* the case has to get warm, however hot it is */
		glows.kelvin[2] = 1000.0;
		g_assert_cmpfloat_with_epsilon (lrg_barrel_heat_get_cook_off (&glows), 1.5, 0.01);
		glows.kelvin[2] = 503.0;
		g_assert_cmpfloat_with_epsilon (lrg_barrel_heat_get_cook_off (&glows), 10.0, 1e-6);
	}
	g_assert_cmpfloat (lrg_barrel_heat_get_spread (&heat, &carbine), >, 1.3 * cold);
	g_assert_cmpfloat (lrg_barrel_heat_get_bend (&heat, &carbine), >, 0.0);
	/* air, wind and water */
	a = b = c = heat;
	g_assert_cmpfloat (lrg_barrel_heat_step (&a, &carbine, &still, 60.0), >, 10.0);
	lrg_barrel_heat_step (&b, &carbine, &wind, 60.0);
	lrg_barrel_heat_step (&c, &carbine, &water, 60.0);
	g_assert_cmpfloat (b.kelvin[3], <, a.kelvin[3]);
	g_assert_cmpfloat (c.kelvin[3], <, 300.0);
	g_assert_cmpfloat (c.kelvin[5], >=, 288.0);
	fire (cartridge, &heat, 390, 4.0);
	g_test_message ("540 rounds: %.0f °C, worn %.2f", heat.kelvin[5] - 273.15, heat.worn);
	physics_check ("firearms", "a carbine after 540 rounds without a pause", "US Army, M4: it failed at 1360 F", "C", 738.0, heat.kelvin[5] - 273.15, 80.0);
	g_assert_cmpfloat (heat.worn, >, 0.2);
}

/* No heat gets lost but to the outside, and long steps go where short ones do. */
static void
test_books (void)
{
	LrgInteriorShot    shot;
	LrgBarrelHeat      a, b;
	const LrgBarrelAir vacuum = { 293.15, 0.0, 0.0 };
	guint              i;

	memset (&shot, 0, sizeof shot);
	shot.heat = 5000.0;
	lrg_barrel_heat_init (&a, 293.15);
	lrg_barrel_heat_fire (&a, &carbine, &shot);
	b = a;
	g_assert_cmpfloat (a.kelvin[0], >, a.kelvin[1]);
	lrg_barrel_heat_step (&a, &carbine, &vacuum, 2.0);
	for (i = 0; i < 200u; i++)
		lrg_barrel_heat_step (&b, &carbine, &vacuum, 0.01);
	for (i = 0; i < LRG_BARREL_LAYERS; i++)
	{
		g_assert_cmpfloat_with_epsilon (a.kelvin[i], b.kelvin[i], 0.05);
		g_assert_cmpfloat_with_epsilon (a.kelvin[i], a.kelvin[0], 2.0);
	}
}

/* Dirt comes with each shot, makes a rifle fail after a thousand or so, and goes with a rag. */
static void
test_dirt (void)
{
	g_autoptr(LrgCartridge) cartridge = NULL;
	LrgCartridgeSpec        spec;
	LrgActionSpec           action;
	LrgActionState          state, clean;
	LrgInteriorSetup        setup;
	LrgInteriorShot         shot;
	LrgFirearmDirt          dirt;
	guint                   i, fails = 0;

	lrg_cartridge_spec_init (&spec, LRG_CARTRIDGE_KIND_5_56X45);
	cartridge = lrg_cartridge_new (&spec, NULL);
	lrg_action_spec_init (&action, LRG_ACTION_KIND_GAS);
	lrg_interior_setup_init (&setup, action.barrel);
	lrg_interior_fire (cartridge, &setup, &shot);
	lrg_firearm_dirt_init (&dirt);
	lrg_action_state_init (&clean);
	state = clean;
	state.spring = 0.8;
	lrg_firearm_dirt_get_state (&dirt, NULL, &action, &spec, &state);
	g_assert_cmpfloat (state.drag, ==, 0.0);
	g_assert_cmpfloat (state.spring, ==, 0.8);
	for (i = 1; i <= 3000u && fails == 0; i++)
	{
		lrg_firearm_dirt_fire (&dirt, &action, &spec, &shot);
		lrg_firearm_dirt_get_state (&dirt, NULL, &action, &spec, &state);
		/* the spring has to push a cartridge up against it */
		if (action.preload < state.drag + action.rubs + 5.0)
			fails = i;
	}
	g_test_message ("a rifle fails after %u rounds without cleaning", fails);
	g_assert_cmpuint (fails, >, 400);
	g_assert_cmpuint (fails, <, 2500);
	g_assert_cmpfloat (state.bore, >, 1e6);
	lrg_firearm_dirt_clean (&dirt, 0.95, TRUE);
	lrg_firearm_dirt_get_state (&dirt, NULL, &action, &spec, &state);
	g_assert_cmpfloat (state.drag, <, 2.0);
	/* two grams of sand are worse than all of that */
	dirt.sand = 0.002;
	lrg_firearm_dirt_get_state (&dirt, NULL, &action, &spec, &state);
	g_assert_cmpfloat (state.drag, >, 40.0);
	g_assert_cmpfloat (state.sticks, >, action.holds);
	/* water stands in the barrel, and dries */
	lrg_firearm_dirt_init (&dirt);
	dirt.water = 0.01;
	lrg_firearm_dirt_get_state (&dirt, NULL, &action, &spec, &state);
	g_assert_cmpfloat (state.block, >, 0.002);
	lrg_firearm_dirt_step (&dirt, 293.15, 7200.0);
	g_assert_cmpfloat (dirt.water, <, 0.001);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/barrel/heat", test_heat);
	g_test_add_func ("/barrel/books", test_books);
	g_test_add_func ("/barrel/dirt", test_dirt);
	return g_test_run ();
}
