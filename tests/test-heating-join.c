/* test-heating-join.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Heated and aged things joined to fire, air, liquid and to each other.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"
#include "lrg-substance-numbers.h"

static LrgHeating *
plate (const SubstanceNumber *numbers,
       gdouble                thickness)
{
	return lrg_heating_new (substance_numbers_ask, (gpointer) numbers, NULL, LRG_HEAT_PLATE, thickness, 0.0, 293.15, 0);
}

static gdouble
ask (const SubstanceNumber *numbers,
     const gchar           *name)
{
	const gdouble value = substance_numbers_ask ((gpointer) numbers, name, 293.15, 0.0, 0.0);

	return isfinite (value) ? value : 0.0;
}

/* J in gases and soot at 298.15 K, against 0 K as the air counts it: their heat at 300 K
 * (NIST-JANAF) and how it grows */
static gdouble
at_298 (const gdouble *kg)
{
	static const struct { guint species; gdouble cp, molar, slope; } of[] = {
		{ LRG_AIR_OXYGEN, 918.0, 31.998, 0.155 },
		{ LRG_AIR_CARBON_DIOXIDE, 846.0, 44.010, 0.309 },
		{ LRG_AIR_WATER_VAPOUR, 1864.0, 18.015, 0.569 },
		{ LRG_AIR_CARBON_MONOXIDE, 1040.0, 28.010, 0.155 },
		{ LRG_AIR_METHANE, 2226.0, 16.043, 3.0 }
	};
	gdouble joules = kg[LRG_AIR_SOOT] * (750.0 + 0.15 * 298.15) * 298.15;
	guint   i;

	for (i = 0; i < G_N_ELEMENTS (of); i++)
		joules += kg[of[i].species] * (of[i].cp - 8314.46 / of[i].molar - 300.0 * of[i].slope + 0.5 * of[i].slope * 298.15) * 298.15;
	return joules;
}

/* a shut room of 27 m3 */
static LrgAirGas *
shut_room (guint *out_room)
{
	const gfloat              min[3] = { -2.0f, -2.0f, -2.0f };
	const gfloat              size[3] = { 8.0f, 8.0f, 8.0f };
	const gfloat              middle[3] = { 1.5f, 1.5f, 1.5f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirMaterial) brick = lrg_air_material_new_preset ("brick");
	g_autoptr(LrgAirSnapshot) snap = NULL;
	const guint               solid = lrg_air_grid_add_material (grid, brick);
	guint                     k;

	for (k = 0; k < 3; k++)
	{
		gfloat half[3] = { 2.0f, 2.0f, 2.0f };
		gfloat m[16];

		/* a wall of 0.5 m before 0 and one after 3 */
		half[k] = 0.25f;
		lrg_math3d_identity (m);
		m[12] = m[13] = m[14] = 1.5f;
		m[12 + k] = -0.25f;
		lrg_air_grid_add_box (grid, half, m, solid);
		m[12 + k] = 3.25f;
		lrg_air_grid_add_box (grid, half, m, solid);
	}
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	*out_room = lrg_air_snapshot_get_room_at (snap, middle);
	return lrg_air_gas_new (snap);
}

/* A board burns in a shut room of 27 m3: what it gives off the room has, and when the
 * oxygen is used up it goes out. */
static void
test_air (void)
{
	guint                     room;
	g_autoptr(LrgAirGas)      gas = shut_room (&room);
	g_autoptr(LrgHeating)     board = plate (numbers_oak, 0.02);
	const gdouble             area = 3.0;
	LrgAirSample              before, after;
	LrgHeatFace               f;
	LrgHeatBooks              b;
	gdouble                   had[LRG_AIR_N_SPECIES], has[LRG_AIR_N_SPECIES], energy_before, energy_after;
	gdouble                   lasted = 0.0;
	gdouble                   gained = 0.0;
	gdouble                   lost, joules;
	guint                     i;
	guint                     k;

	g_assert_true (lrg_air_gas_get_room (gas, room, &before));
	g_assert_false (before.outside);
	lrg_air_gas_get_total (gas, had, &energy_before);

	lrg_heat_face_init (&f, 293.15, 10.0);
	f.flame = TRUE;
	f.flux = 45e3;
	lrg_heating_set_face (board, 0, &f);
	for (i = 0; i < 1200; i++)
	{
		lrg_heating_advance (board, 0.5);
		lrg_heating_join_air (board, gas, room, area);
		if (lrg_heating_is_burning (board, 0, NULL))
			lasted = 0.5 * i;
		lrg_heating_get_face (board, 0, &f);
		f.flux = 45e3;
		f.flame = TRUE;
		lrg_heating_set_face (board, 0, &f);
	}
	g_assert_true (lrg_air_gas_get_room (gas, room, &after));
	lrg_air_gas_get_total (gas, has, &energy_after);
	lrg_heating_get_books (board, &b);
	g_test_message ("it burnt until %.0f s; %.1f %% of oxygen left, %.0f K, %.2f g/m3 of smoke", lasted,
	                100.0 * lrg_air_sample_get_fraction (&after, LRG_AIR_OXYGEN), after.temperature, 1e3 * after.content[LRG_AIR_SOOT]);
	/* flames need 13 % of oxygen; char can glow in less */
	g_assert_cmpfloat (lrg_air_sample_get_fraction (&after, LRG_AIR_OXYGEN), <, 0.135);
	g_assert_cmpfloat (lasted, <, 550.0);
	g_assert_cmpfloat (after.temperature, >, 330.0);
	/* to the gram: what the board lost the room has */
	for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		gained += has[k] - had[k];
	lost = area * (b.steam + b.smoke + b.burnt + b.char_burnt);
	physics_check ("heating", "Room and board: mass the room gained", "conservation of mass", "kg", lost, gained, 1e-9 * lost);
	g_assert_cmpfloat_with_epsilon (had[LRG_AIR_OXYGEN] - has[LRG_AIR_OXYGEN], area * b.oxygen, 1e-6);
	/* the heat: each species counted from 298 K, as it is in the books */
	for (k = 0; k < LRG_AIR_N_SPECIES; k++)
		had[k] = has[k] - had[k];
	joules = area * (b.heat_flame + b.heat_off - b.heat_melt - 2.257e6 * b.steam - (b.heat_in - b.heat_shone));
	physics_check ("heating", "Room and board: heat the room gained", "conservation of energy", "MJ", 1e-6 * joules,
	               1e-6 * (energy_after - energy_before - at_298 (had)), 1e-6 * 1e-3 * fabs (joules));
	/* a room that is none, no area: nothing happens */
	lrg_heating_advance (board, 0.5);
	lrg_heating_join_air (board, gas, 9999, 1.0);
	lrg_heating_join_air (board, gas, room, (gdouble) NAN);
}

/* What smoulders without a flame gives gases that would still burn: their heat is that
 * the flame would have had. */
static void
test_unburnt (void)
{
	static const struct { const gchar *name; const SubstanceNumber *numbers; } of[] = {
		{ "oak", numbers_oak }, { "acrylic", numbers_acrylic }, { "polypropylene", numbers_polypropylene }
	};
	guint i;
	guint j;
	guint k;

	for (i = 0; i < G_N_ELEMENTS (of); i++)
	{
		guint                 room;
		g_autoptr(LrgAirGas)  gas = shut_room (&room);
		g_autoptr(LrgHeating) board = plate (of[i].numbers, 0.01);
		gdouble               had[LRG_AIR_N_SPECIES], has[LRG_AIR_N_SPECIES];
		LrgHeatFace           f;
		LrgHeatBooks          b;
		const gdouble         coal = MAX (ask (of[i].numbers, "char-share") - ask (of[i].numbers, "ash-share"), 0.0);
		const gdouble         wants = ask (of[i].numbers, "burning-heat") - coal * 32.8e6;

		lrg_air_gas_get_total (gas, had, NULL);
		lrg_heat_face_init (&f, 293.15, 10.0);
		f.oxygen = 0.0;
		f.flux = 40e3;
		for (j = 0; j < 400; j++)
		{
			lrg_heating_set_face (board, 0, &f);
			lrg_heating_set_face (board, 1, &f);
			lrg_heating_advance (board, 0.5);
			lrg_heating_join_air (board, gas, room, 1.0);
		}
		lrg_air_gas_get_total (gas, has, NULL);
		lrg_heating_get_books (board, &b);
		g_assert_cmpfloat (b.smoke, >, 0.5);
		g_assert_cmpfloat (b.burnt + b.char_burnt, ==, 0.0);
		for (k = 0; k < LRG_AIR_N_SPECIES; k++)
			g_assert_cmpfloat (has[k] - had[k], >=, -1e-9);
		/* as they burn in books (NIST), against what the material would have given */
		physics_check ("heating", physics_words ("Unburnt gas of %s would still give", of[i].name), "conservation of energy; heats of NIST", "MJ/kg",
		               1e-6 * wants / (1.0 - coal - ask (of[i].numbers, "ash-share")),
		               1e-6 * ((has[LRG_AIR_CARBON_MONOXIDE] - had[LRG_AIR_CARBON_MONOXIDE]) * 10.10e6 +
		                       (has[LRG_AIR_METHANE] - had[LRG_AIR_METHANE]) * 50.01e6 + (has[LRG_AIR_SOOT] - had[LRG_AIR_SOOT]) * 32.8e6) / b.smoke,
		               1e-6 * 0.07 * wants / (1.0 - coal));
	}
}

/* A fire in the grid of the destruction module heats a steel plate, and a burning board
 * lights that grid. */
static void
test_fire (void)
{
	g_autoptr(LrgDestructionWorld) world = lrg_destruction_world_new ();
	g_autoptr(LrgFireSystem)       fire = lrg_fire_system_new (world);
	g_autoptr(LrgHeating)          steel = plate (numbers_steel, 0.005);
	g_autoptr(LrgHeating)          board = plate (numbers_oak, 0.02);
	const gdouble                  here[3] = { 0.25, 0.25, 0.25 };
	const gdouble                  there[3] = { 10.25, 0.25, 0.25 };
	LrgHeatFace                    f;
	guint                          i;

	g_assert_cmpfloat (lrg_heating_join_fire (steel, 0, fire, here, 0.2), ==, 293.15);
	lrg_heating_advance (steel, 60.0);
	g_assert_cmpfloat_with_epsilon (lrg_heating_get_temperature (steel, NAN), 293.15, 0.1);
	for (i = 0; i < 600; i++)
	{
		lrg_fire_system_ignite (fire, here, 0.3, 1200.0);
		lrg_heating_join_fire (steel, 0, fire, here, 0.2);
		lrg_heating_join_fire (steel, 1, fire, here, 0.2);
		lrg_heating_advance (steel, 0.5);
	}
	g_assert_cmpfloat (lrg_heating_get_temperature (steel, NAN), >, 850.0);

	lrg_heat_face_init (&f, 293.15, 10.0);
	f.flame = TRUE;
	f.flux = 50e3;
	lrg_heating_set_face (board, 0, &f);
	for (i = 0; i < 400 && !lrg_heating_is_burning (board, 0, NULL); i++)
		lrg_heating_advance (board, 0.5);
	g_assert_true (lrg_heating_is_burning (board, 0, NULL));
	lrg_heating_join_fire (board, 0, fire, there, 0.2);
	g_assert_cmpfloat (lrg_fire_system_sample_temperature (fire, there), >, 1000.0);
}

/* Aluminium melts into a pan: every gram that runs off is in the drops or waits, with its
 * warmth, and what lies there sets. */
static void
test_pour (void)
{
	const gfloat                  min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  size[3] = { 0.15f, 0.4f, 0.15f };
	const gfloat                  lip[3] = { 0.075f, 0.32f, 0.075f };
	SubstanceNumber               dirty[26];
	g_autoptr(LrgHeating)         sheet = NULL;
	g_autoptr(LrgHeating)         stone = plate (numbers_glass, 0.01);
	g_autoptr(LrgLiquid)          melt = NULL;
	g_autoptr(LrgLiquid)          slag = NULL;
	g_autoptr(LrgLiquid)          none = NULL;
	g_autoptr(LrgLiquidParticles) pan = NULL;
	LrgHeatFace                   f;
	LrgHeatBooks                  b;
	LrgLiquidTotals               totals;
	gdouble                       poured = 0.0, waits, waiting;
	gdouble                       heights[2] = { 0.0, 0.0 };
	guint                         counts[2] = { 0, 0 };
	const gfloat                 *p;
	guint                         n;
	guint                         i;

	memset (dirty, 0, sizeof dirty);
	for (i = 0; numbers_aluminium[i].name != NULL && i < 23; i++)
		dirty[i] = numbers_aluminium[i];
	dirty[i].name = "slag-share";
	dirty[i].value = 0.15;
	/* a slag as light as a salt that is used as flux: that of steel would sink in aluminium */
	dirty[i + 1].name = "melt-density";
	dirty[i + 1].value = 2375.0;
	sheet = plate (dirty, 0.004);
	melt = lrg_heating_create_melt (sheet, FALSE);
	slag = lrg_heating_create_melt (sheet, TRUE);
	none = lrg_heating_create_melt (stone, FALSE);
	g_assert_null (none);
	g_assert_cmpint (melt->family, ==, LRG_LIQUID_FAMILY_METAL);
	g_assert_cmpfloat (slag->density, <, melt->density);
	g_assert_false (lrg_liquid_mixes_with (melt, slag));
	g_assert_cmpfloat (lrg_liquid_get_solid_share (melt, 1000.0f), ==, 0.0f);
	g_assert_cmpfloat (lrg_liquid_get_solid_share (melt, 800.0f), ==, 1.0f);

	pan = lrg_liquid_particles_new (melt, min, size, 0.0125f, 60000, LRG_AIR_BACKEND_CPU, NULL, NULL);
	g_assert_nonnull (pan);
	g_assert_cmpuint (lrg_liquid_particles_add_liquid (pan, slag), ==, 1);
	lrg_heat_face_init (&f, 1150.0, 40.0);
	f.flux = 60e3;
	f.fall = 0.3;
	lrg_heating_set_face (sheet, 0, &f);
	lrg_heating_set_face (sheet, 1, &f);
	for (i = 0; i < 700; i++)
	{
		lrg_heating_advance (sheet, 0.25);
		poured += lrg_heating_pour (sheet, pan, 0, 1, lip, 0.03f, 0.12);
		if (poured > 0.0)
			lrg_liquid_particles_advance (pan, 1.0f / 60.0f);
	}
	for (i = 0; i < 90; i++)
		lrg_liquid_particles_advance (pan, 1.0f / 60.0f);
	lrg_heating_get_books (sheet, &b);
	waits = 0.12 * lrg_heating_take_melt (sheet, &waiting, NULL);
	waits += 0.12 * waiting;
	g_assert_cmpfloat_with_epsilon (poured + waits, 0.12 * (b.melt + b.slag), 1e-9);
	g_assert_cmpfloat (fabs (waits), <, 0.02 * poured);
	g_assert_true (lrg_liquid_particles_get_totals (pan, &totals));
	g_assert_cmpfloat_with_epsilon (totals.volume[0] * melt->density + totals.volume[1] * slag->density, poured, 1e-3 * poured);
	g_test_message ("%.2f kg of melt and slag in the pan at %.0f K", poured, totals.temperature);
	/* The heat that went off with the melt is in the pan.  The liquid counts it from
	 * liquid at 0 degrees C, the thing from solid at 20: between them lie what warms the
	 * solid to 933.5 K (658.2 kJ/kg by the numbers above) and what melts it, 397 kJ/kg. */
	{
		const gdouble all = 0.12 * (b.melt + b.slag);
		const gdouble over = 0.12 * b.heat_melt / all - 658.2e3 - 397e3;

		physics_check ("heating", "Heat of melted aluminium in a pan", "conservation of energy", "MJ",
		               1e-6 * poured * (over + melt->heat_capacity * (933.5 - 273.15)), 1e-6 * totals.heat, 0.03e-6 * poured * 754e3);
	}
	g_assert_cmpfloat (totals.temperature, >, 900.0);
	/* the slag floats */
	p = lrg_liquid_particles_read (pan, &n);
	for (i = 0; i < n; i += 8)
	{
		const guint kind = p[i + 3] > 0.5f ? 1 : 0;

		heights[kind] += p[i + 1];
		counts[kind]++;
	}
	g_assert_cmpuint (counts[0], >, 100);
	g_assert_cmpuint (counts[1], >, 20);
	g_test_message ("the melt lies at %.1f mm on the mean, the slag at %.1f", 1e3 * heights[0] / counts[0], 1e3 * heights[1] / counts[1]);
	g_assert_cmpfloat (heights[1] / counts[1], >, heights[0] / counts[0]);
}

/* Steel that has rusted for thirty years at the sea, then a fire, then the rain again. */
static gdouble
wet_get (const gchar *name,
         gpointer     user_data)
{
	return strcmp (name, "wetness") == 0 ? *(gdouble *) user_data : NAN;
}

static void
loss_set (const gchar *name,
          gdouble      value,
          gpointer     user_data)
{
	if (strcmp (name, "thickness-loss") == 0)
		*(gdouble *) user_data = value;
}

static void
test_ageing (void)
{
	g_autoptr(LrgClimate) sea = lrg_climate_new ("sea");
	g_autoptr(LrgAgeing)  old = lrg_ageing_new (substance_numbers_ask, (gpointer) numbers_steel, NULL, 0.006, 2);
	g_autoptr(LrgAgeing)  paint = lrg_ageing_new (substance_numbers_ask, (gpointer) numbers_paint, NULL, 1e-4, 1);
	g_autoptr(LrgAgeing)  beam = lrg_ageing_new (substance_numbers_ask, (gpointer) numbers_oak, NULL, 0.1, 2);
	g_autoptr(LrgHeating) fresh = plate (numbers_steel, 0.006);
	g_autoptr(LrgHeating) burnt = NULL;
	g_autoptr(LrgHeating) worn = NULL;
	LrgHeatFace           f;
	gdouble               left, gone, wet = 0.05, loss = -1.0;

	lrg_ageing_set_climate (old, sea);
	lrg_ageing_look (old, 30 * LRG_YEAR);
	left = lrg_ageing_get_thickness (old);
	g_assert_cmpfloat (left, <, 0.0052);
	/* thinner, it bears less by the square, whoever asks */
	worn = lrg_heating_new (lrg_ageing_ask, g_object_ref (old), g_object_unref, LRG_HEAT_PLATE, left, 0.0, 293.15, 0);
	g_assert_cmpfloat_with_epsilon (lrg_heating_get_moment (worn) / lrg_heating_get_moment (fresh), pow (left / 0.006, 2.0), 1e-3);

	/* a beam that burns, and is thinner for ever */
	g_assert_true (lrg_ageing_add_coat (beam, paint));
	burnt = lrg_heating_new (lrg_ageing_ask, g_object_ref (beam), g_object_unref, LRG_HEAT_PLATE, 0.1, 0.12, 293.15, 0);
	lrg_heat_face_init (&f, 1150.0, 25.0);
	f.flame = TRUE;
	lrg_heating_set_face (burnt, 0, &f);
	lrg_heating_set_face (burnt, 1, &f);
	lrg_heating_advance (burnt, 1200.0);
	gone = lrg_heating_leave (burnt, beam);
	g_test_message ("20 minutes of fire took %.0f mm of the beam", 1e3 * gone);
	g_assert_cmpfloat (gone, >, 0.02);
	g_assert_cmpfloat_with_epsilon (lrg_ageing_get_thickness (beam), 0.1 - gone, 1e-12);
	g_assert_null (lrg_ageing_get_coat (beam, 0));

	/* one that is kept dry does not rot where another does, whatever the climate */
	lrg_ageing_exchange (beam, 40 * LRG_YEAR, wet_get, &wet, loss_set, &loss);
	g_assert_cmpfloat (lrg_ageing_get_amount (beam, "rot", NULL), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (loss, gone, 1e-9);
	wet = 0.5;
	lrg_ageing_exchange (beam, 80 * LRG_YEAR, wet_get, &wet, loss_set, &loss);
	g_assert_cmpfloat (lrg_ageing_get_amount (beam, "rot", NULL), >, 0.0);
	lrg_ageing_exchange (beam, 81 * LRG_YEAR, NULL, NULL, NULL, NULL);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* everything is off until somebody wants it (test-ageing-settings.c) */
	(void) lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "decay, heat", NULL);
	g_test_add_func ("/heating-join/air", test_air);
	g_test_add_func ("/heating-join/unburnt", test_unburnt);
	g_test_add_func ("/heating-join/fire", test_fire);
	g_test_add_func ("/heating-join/pour", test_pour);
	g_test_add_func ("/heating-join/ageing", test_ageing);
	return g_test_run ();
}
