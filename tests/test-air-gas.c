/* test-air-gas.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirGas against analytic and published results: flow through doors,
 * hatches and nozzles, tanks that empty, ventilation, heat into walls,
 * flames, the speed of sound, and that mass and energy stay.
 */

#include <glib.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"
#include "lrg-test-pace.h"

static guint
box (LrgAirGrid *grid,
     gfloat      x0,
     gfloat      y0,
     gfloat      z0,
     gfloat      x1,
     gfloat      y1,
     gfloat      z1,
     guint       material)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       m[16];

	lrg_math3d_identity (m);
	m[12] = 0.5f * (x0 + x1);
	m[13] = 0.5f * (y0 + y1);
	m[14] = 0.5f * (z0 + z1);
	return lrg_air_grid_add_box (grid, half, m, material);
}

/* Two rooms of 4 x 3 x 4 m side by side along x, walls of 0.25 m on the cells:
 * a door of 1 x 2 m between them, windows of 1 x 1 m in the outer walls at
 * x = 0 and x = 8.25.  What closes a hole can be taken away. */
typedef struct
{
	LrgAirGrid     *grid;
	LrgAirSnapshot *snap;
	guint           door;
	guint           window[2];
	guint           room[2];
} House;

static const gfloat inside[2][3] = { { 2.0f, 1.5f, 0.6f }, { 6.25f, 1.5f, 0.6f } };

static void
look (House *h)
{
	guint i;

	while (lrg_air_grid_update (h->grid))
		;
	g_clear_pointer (&h->snap, lrg_air_snapshot_unref);
	h->snap = lrg_air_grid_ref_snapshot (h->grid);
	for (i = 0; i < 2; i++)
		h->room[i] = lrg_air_snapshot_get_room_at (h->snap, inside[i]);
}

static House
make_house (const gchar *material)
{
	const gfloat              min[3] = { -4.0f, -2.0f, -4.0f };
	const gfloat              size[3] = { 16.0f, 8.0f, 12.0f };
	g_autoptr(LrgAirMaterial) stuff = lrg_air_material_new_preset (material);
	House                     h;
	guint                     m;
	guint                     i;

	memset (&h, 0, sizeof h);
	h.grid = lrg_air_grid_new (min, size, 0.125f);
	m = lrg_air_grid_add_material (h.grid, stuff);
	box (h.grid, -0.25f, -0.25f, -0.25f, 8.5f, 0.0f, 4.25f, m);
	box (h.grid, -0.25f, 3.0f, -0.25f, 8.5f, 3.25f, 4.25f, m);
	box (h.grid, -0.25f, 0.0f, -0.25f, 8.5f, 3.0f, 0.0f, m);
	box (h.grid, -0.25f, 0.0f, 4.0f, 8.5f, 3.0f, 4.25f, m);
	for (i = 0; i < 2; i++)
	{
		gfloat x = i == 0 ? -0.25f : 8.25f;

		box (h.grid, x, 0.0f, 0.0f, x + 0.25f, 1.0f, 4.0f, m);
		box (h.grid, x, 2.0f, 0.0f, x + 0.25f, 3.0f, 4.0f, m);
		box (h.grid, x, 1.0f, 0.0f, x + 0.25f, 2.0f, 1.5f, m);
		box (h.grid, x, 1.0f, 2.5f, x + 0.25f, 2.0f, 4.0f, m);
		h.window[i] = box (h.grid, x, 1.0f, 1.5f, x + 0.25f, 2.0f, 2.5f, m);
	}
	box (h.grid, 4.0f, 2.0f, 0.0f, 4.25f, 3.0f, 4.0f, m);
	box (h.grid, 4.0f, 0.0f, 0.0f, 4.25f, 2.0f, 1.5f, m);
	box (h.grid, 4.0f, 0.0f, 2.5f, 4.25f, 2.0f, 4.0f, m);
	h.door = box (h.grid, 4.0f, 0.0f, 1.5f, 4.25f, 2.0f, 2.5f, m);
	look (&h);
	g_assert_cmpuint (h.room[0], !=, 0);
	g_assert_cmpuint (h.room[1], !=, 0);
	g_assert_cmpuint (h.room[0], !=, h.room[1]);
	return h;
}

static void
clear_house (House *h)
{
	g_clear_pointer (&h->snap, lrg_air_snapshot_unref);
	g_clear_object (&h->grid);
}

/* The opening between two rooms; 0 stands for the outside. */
static guint
opening_between (House *h,
                 guint  a,
                 guint  b)
{
	guint i;

	for (i = 0; i < lrg_air_snapshot_get_n_openings (h->snap); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (h->snap, i);
		guint                ra = lrg_air_snapshot_find_room (h->snap, o->room_a)->outside ? 0 : o->room_a;
		guint                rb = lrg_air_snapshot_find_room (h->snap, o->room_b)->outside ? 0 : o->room_b;

		if ((ra == a && rb == b) || (ra == b && rb == a))
			return i;
	}
	g_assert_not_reached ();
	return 0;
}

#define NEAR(what, got, want, share) near (what, got, want, share)
static void
near (const gchar *what,
      gdouble      got,
      gdouble      want,
      gdouble      share)
{
	g_test_message ("%s: %.6g, expected %.6g (%+.2f %%)", what, got, want, 100.0 * (got / want - 1.0));
	g_assert_cmpfloat (fabs (got - want), <=, share * fabs (want));
}

/* ========================================================================== */

static void
test_air (void)
{
	LrgAirSample air;
	gboolean     rich;
	guint        i;

	lrg_air_sample_init_standard (&air, 101325.0, 288.15, 0.0);
	physics_check ("gas", "Density of dry air, 15 °C", "ISO 2533", "kg/m³",
	               1.225,
	               air.density, 0.001 * fabs (1.225));
	physics_check ("gas", "Speed of sound in air, 15 °C", "ISO 2533", "m/s",
	               340.29,
	               lrg_air_sample_get_speed_of_sound (&air), 0.002 * fabs (340.29));
	lrg_air_sample_init_standard (&air, 101325.0, 273.15, 0.0);
	physics_check ("gas", "Speed of sound in air, 0 °C", "tables", "m/s",
	               331.3,
	               lrg_air_sample_get_speed_of_sound (&air), 0.002 * fabs (331.3));
	NEAR ("oxygen", lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN), 0.2095, 0.001);
	lrg_air_sample_init_standard (&air, 101325.0, 293.15, 1.0);
	physics_check ("gas", "Water that air of 20 °C can hold", "steam tables", "kg/m³",
	               0.0173,
	               air.content[LRG_AIR_WATER_VAPOUR], 0.01 * fabs (0.0173));
	memset (air.content, 0, sizeof air.content);
	air.content[LRG_AIR_HELIUM] = air.density = 0.1664f;
	physics_check ("gas", "Speed of sound in helium, 20 °C", "tables", "m/s",
	               1007.0,
	               lrg_air_sample_get_speed_of_sound (&air), 0.002 * fabs (1007.0));
	memset (air.content, 0, sizeof air.content);
	air.content[LRG_AIR_CARBON_DIOXIDE] = air.density = 1.84f;
	physics_check ("gas", "Speed of sound in carbon dioxide, 20 °C", "tables", "m/s",
	               267.0,
	               lrg_air_sample_get_speed_of_sound (&air), 0.01 * fabs (267.0));

	/* Zabetakis' limits, and Le Chatelier's rule for a mixture of half and
	 * half methane and propane: 1 / (0.5 / 5 + 0.5 / 2.1) = 2.96 % */
	for (i = 0; i < 3; i++)
	{
		const gdouble fuel[3][2] = { { 0.05, 0.0 }, { 0.0, 0.021 }, { 0.0148, 0.0148 } };
		gdouble       kmol = 101325.0 / (8314.46 * 293.15);

		lrg_air_sample_init_standard (&air, 101325.0 * (1.0 - fuel[i][0] - fuel[i][1]), 293.15, 0.0);
		air.content[LRG_AIR_METHANE] = (gfloat) (kmol * fuel[i][0] * 16.043);
		air.content[LRG_AIR_PROPANE] = (gfloat) (kmol * fuel[i][1] * 44.097);
		NEAR ("limit of flames", lrg_air_sample_get_flammability (&air, &rich), 1.0, 0.002);
		g_assert_false (rich);
	}
	lrg_air_sample_init_standard (&air, 101325.0, 293.15, 0.0);
	g_assert_cmpfloat (lrg_air_sample_get_flammability (&air, NULL), ==, 0.0);
}

/* Warm and cold, and something in the air: all of it stays. */
static void
test_conservation (void)
{
	House                h = make_house ("concrete");
	g_autoptr(LrgAirGas) gas = NULL;
	LrgAirSample         air;
	gdouble              before[LRG_AIR_N_SPECIES];
	gdouble              after[LRG_AIR_N_SPECIES];
	gdouble              energy;
	gdouble              now;
	guint                step;
	guint                i;

	gas = lrg_air_gas_new (h.snap);
	lrg_air_sample_init_standard (&air, 104000.0, 350.0, 0.2);
	g_assert_true (lrg_air_gas_fill (gas, h.room[0], &air));
	lrg_air_gas_release (gas, h.room[0], LRG_AIR_PROPANE, 1.0, 280.0);
	lrg_air_gas_release (gas, h.room[1], LRG_AIR_SOOT, 0.01, 280.0);
	lrg_air_gas_get_total (gas, before, &energy);

	lrg_air_grid_set_shape_enabled (h.grid, h.door, FALSE);
	lrg_air_grid_set_shape_enabled (h.grid, h.window[1], FALSE);
	look (&h);
	lrg_air_gas_set_snapshot (gas, h.snap);
	for (step = 0; step < 600; step++)
		lrg_air_gas_step (gas, 1.0 / 60.0);
	lrg_air_gas_get_total (gas, after, &now);
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		g_assert_cmpfloat (fabs (after[i] - before[i]), <=, 1e-9 * MAX (before[i], 1.0));
	g_test_message ("energy: %.3g of it lost", fabs (now / energy - 1.0));
	g_assert_cmpfloat (fabs (now / energy - 1.0), <, 1e-9);

	/* the balance alone does not show what a new place does to the rooms: two
	 * that become one hold in the mean what they held, and so again apart */
	{
		gdouble mean[3];
		guint   turn;

		lrg_air_grid_set_shape_enabled (h.grid, h.window[1], TRUE);
		lrg_air_grid_set_shape_enabled (h.grid, h.door, TRUE);
		for (turn = 0; turn < 3; turn++)
		{
			gdouble volume = 0.0;

			if (turn > 0)
				lrg_air_grid_set_shape_enabled (h.grid, h.door, turn == 2);
			look (&h);
			lrg_air_gas_set_snapshot (gas, h.snap);
			if (turn == 0)
				lrg_air_gas_release (gas, h.room[0], LRG_AIR_OXYGEN, 5.0, 290.0);
			mean[turn] = 0.0;
			for (i = 0; i < lrg_air_snapshot_get_n_rooms (h.snap); i++)
			{
				const LrgAirRoom *room = lrg_air_snapshot_get_room (h.snap, i);

				if (room->outside)
					continue;
				lrg_air_gas_get_room (gas, room->id, &air);
				mean[turn] += (gdouble) room->volume * air.content[LRG_AIR_OXYGEN];
				volume += room->volume;
			}
			mean[turn] /= volume;
		}
		g_test_message ("oxygen, kg/m3: %.5f apart, %.5f together, %.5f apart", mean[0], mean[1], mean[2]);
		g_assert_cmpfloat (fabs (mean[1] / mean[0] - 1.0), <, 2e-3);
		g_assert_cmpfloat (fabs (mean[2] / mean[0] - 1.0), <, 2e-3);
		/* what was released on the way is no loss */
		lrg_air_gas_get_total (gas, before, &energy);
	}

	/* doors and windows open and close at random, for 100 s: a room that opens
	 * to the outside gives its air to that, and the balance says so */
	{
		g_autoptr(GRand) rand = g_rand_new_with_seed (5);

		for (step = 0; step < 6000; step++)
		{
			if (step % 100 == 0)
			{
				lrg_air_grid_set_shape_enabled (h.grid, h.door, g_rand_boolean (rand));
				lrg_air_grid_set_shape_enabled (h.grid, h.window[0], g_rand_boolean (rand));
				lrg_air_grid_set_shape_enabled (h.grid, h.window[1], g_rand_boolean (rand));
				look (&h);
				lrg_air_gas_set_snapshot (gas, h.snap);
			}
			lrg_air_gas_step (gas, g_rand_double_range (rand, 1e-4, 0.04));
		}
	}
	lrg_air_gas_get_total (gas, after, &now);
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		g_assert_cmpfloat (fabs (after[i] - before[i]), <=, 1e-9 * MAX (before[i], 1.0));
	g_test_message ("energy after 60 changes of the rooms: %.3g of it lost", fabs (now / energy - 1.0));
	g_assert_cmpfloat (fabs (now / energy - 1.0), <, 1e-9);
	clear_house (&h);
}

/* Brown and Solvason 1962: Q = C/3 W H^1.5 sqrt (g d rho / rho) each way. */
static void
test_doorway (void)
{
	House                h = make_house ("concrete");
	g_autoptr(LrgAirGas) gas = NULL;
	LrgAirSample         warm;
	LrgAirSample         cold;
	gdouble              ab;
	gdouble              ba;
	gdouble              want;
	gdouble              area;
	guint                door;
	guint                i;

	lrg_air_grid_set_shape_enabled (h.grid, h.door, FALSE);
	look (&h);
	door = opening_between (&h, h.room[0], h.room[1]);
	area = lrg_air_snapshot_get_opening (h.snap, door)->area;
	NEAR ("door", area, 2.0, 0.03);
	gas = lrg_air_gas_new (h.snap);
	for (i = 0; i < 3; i++)
	{
		const gdouble t[3] = { 295.0, 310.0, 420.0 };

		lrg_air_sample_init_standard (&warm, 101325.0, t[i], 0.0);
		lrg_air_sample_init_standard (&cold, 101325.0, 290.0, 0.0);
		lrg_air_gas_fill (gas, h.room[0], &warm);
		lrg_air_gas_fill (gas, h.room[1], &cold);
		lrg_air_gas_step (gas, 0.01);
		g_assert_true (lrg_air_gas_get_flow (gas, door, &ab, &ba));
		want = 0.61 / 3.0 * 1.0 * pow (2.0, 1.5) * sqrt (9.81 * (cold.density - warm.density) / (0.5 * (cold.density + warm.density)));
		physics_check ("gas", physics_words ("Doorway of 1 x 2 m, %.0f K apart, each way", t[i] - 290.0), "Brown and Solvason 1962", "m³/s",
		               want,
		               0.5 * (ab + ba) / (0.5 * (cold.density + warm.density)), 0.02 * fabs (want));
	}
	clear_house (&h);
}

/* Epstein 1988: Q = 0.055 sqrt (g D^5 d rho / rho) through a hatch with cold
 * air above it. */
static void
test_hatch (void)
{
	const gfloat              min[3] = { -2.0f, -2.0f, -2.0f };
	const gfloat              size[3] = { 8.0f, 10.0f, 8.0f };
	const gfloat              low[3] = { 0.5f, 1.0f, 0.5f };
	const gfloat              high[3] = { 0.5f, 4.0f, 0.5f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgAirGas)      gas = NULL;
	LrgAirSample              warm;
	LrgAirSample              cold;
	guint                     room[2];
	gdouble                   ab;
	gdouble                   ba;
	gdouble                   d;
	guint                     i;

	/* 4 x 6 x 4 m outside to outside, a floor at 2.75 with a hole of 1 m2 */
	box (grid, -0.25f, -0.25f, -0.25f, 4.25f, 0.0f, 4.25f, 1);
	box (grid, -0.25f, 5.75f, -0.25f, 4.25f, 6.0f, 4.25f, 1);
	box (grid, -0.25f, 0.0f, -0.25f, 0.0f, 5.75f, 4.25f, 1);
	box (grid, 4.0f, 0.0f, -0.25f, 4.25f, 5.75f, 4.25f, 1);
	box (grid, 0.0f, 0.0f, -0.25f, 4.0f, 5.75f, 0.0f, 1);
	box (grid, 0.0f, 0.0f, 4.0f, 4.0f, 5.75f, 4.25f, 1);
	box (grid, 0.0f, 2.75f, 0.0f, 4.0f, 3.0f, 1.5f, 1);
	box (grid, 0.0f, 2.75f, 2.5f, 4.0f, 3.0f, 4.0f, 1);
	box (grid, 0.0f, 2.75f, 1.5f, 1.5f, 3.0f, 2.5f, 1);
	box (grid, 2.5f, 2.75f, 1.5f, 4.0f, 3.0f, 2.5f, 1);
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	room[0] = lrg_air_snapshot_get_room_at (snap, low);
	room[1] = lrg_air_snapshot_get_room_at (snap, high);
	g_assert_cmpuint (room[0], !=, room[1]);
	g_assert_cmpuint (lrg_air_snapshot_get_n_openings (snap), ==, 1);
	gas = lrg_air_gas_new (snap);
	lrg_air_sample_init_standard (&warm, 101325.0, 300.0, 0.0);
	lrg_air_sample_init_standard (&cold, 101325.0, 290.0, 0.0);
	lrg_air_gas_fill (gas, room[0], &warm);
	lrg_air_gas_fill (gas, room[1], &cold);
	for (i = 0; i < 20; i++)
		lrg_air_gas_step (gas, 0.01);
	lrg_air_gas_get_flow (gas, 0, &ab, &ba);
	d = 2.0 * sqrt (lrg_air_snapshot_get_opening (snap, 0)->area / G_PI);
	physics_check ("gas", "Hatch in a floor, cold above warm, each way", "Epstein 1988", "m³/s",
	               0.055 * sqrt (9.81 * pow (d, 5.0) * (cold.density - warm.density) / 1.195),
	               0.5 * (ab + ba) / 1.195, 0.06 * fabs (0.055 * sqrt (9.81 * pow (d, 5.0) * (cold.density - warm.density) / 1.195)));
	/* warm above cold: nothing moves */
	lrg_air_gas_fill (gas, room[1], &warm);
	lrg_air_gas_fill (gas, room[0], &cold);
	for (i = 0; i < 20; i++)
		lrg_air_gas_step (gas, 0.05);
	lrg_air_gas_get_flow (gas, 0, &ab, &ba);
	g_test_message ("the other way round: %g kg/s", ab + ba);
	g_assert_cmpfloat (ab + ba, <, 0.005);
}

/* A tank of 50 l at 200 bar that empties into the open through 1 cm2, while
 * the flow is choked: p = p0 (1 + (g - 1) / 2 t / tau)^(-2 g / (g - 1)) with
 * tau = V / (C A c0) ((g + 1) / 2)^((g + 1) / (2 (g - 1))) (any book on gas
 * dynamics). */
static void
test_tank (void)
{
	House                h = make_house ("concrete");
	g_autoptr(LrgAirGas) gas = lrg_air_gas_new (h.snap);
	const gfloat         at[3] = { -2.0f, 1.0f, 1.0f };
	const gdouble        g = 1.4;
	LrgAirSample         air;
	gdouble              tau;
	gdouble              c0;
	gdouble              rate;
	gdouble              before;
	gdouble              total[LRG_AIR_N_SPECIES];
	guint                tank;
	guint                i;

	memset (&air, 0, sizeof air);
	air.temperature = 293.15f;
	air.pressure = 20e6;
	air.density = air.content[LRG_AIR_HELIUM] = (gfloat) (20e6 / (8314.4626 / 4.0026 * 293.15));
	tank = lrg_air_gas_add_tank (gas, at, 0.05, &air);
	g_assert_true (lrg_air_gas_get_tank (gas, tank, &air, NULL));
	NEAR ("pressure of a full tank", air.pressure, 20e6, 1e-5);
	lrg_air_gas_remove (gas, tank);
	g_assert_false (lrg_air_gas_get_tank (gas, tank, &air, NULL));

	lrg_air_sample_init_standard (&air, 20e6, 293.15, 0.0);
	c0 = lrg_air_sample_get_speed_of_sound (&air);
	tank = lrg_air_gas_add_tank (gas, at, 0.05, &air);
	lrg_air_gas_set_hole (gas, tank, 1e-4);
	lrg_air_gas_get_total (gas, total, NULL);
	before = total[LRG_AIR_OXYGEN];
	tau = 0.05 / (0.61 * 1e-4 * c0) * pow ((g + 1.0) / 2.0, (g + 1.0) / (2.0 * (g - 1.0)));
	for (i = 1; i <= 300; i++)
	{
		lrg_air_gas_step (gas, 1.0 / 60.0);
		if (i % 60 == 0)
		{
			lrg_air_gas_get_tank (gas, tank, &air, &rate);
			physics_check ("gas", physics_words ("Bottle of 200 bar through 1 cm², after %u s", i / 60u), "isentropic flow", "bar",
			               200.0 * pow (1.0 + 0.5 * (g - 1.0) * (i / 60.0) / tau, -2.0 * g / (g - 1.0)),
			               air.pressure / 1e5, 0.02 * fabs (200.0 * pow (1.0 + 0.5 * (g - 1.0) * (i / 60.0) / tau, -2.0 * g / (g - 1.0))));
			g_assert_cmpfloat (rate, >, 0.0);
		}
	}
	lrg_air_gas_get_total (gas, total, NULL);
	g_assert_cmpfloat (fabs (total[LRG_AIR_OXYGEN] - before), <, 1e-9);
	clear_house (&h);
}

/* Wind on two windows with a door between them: all three in a row take
 * Q = C A' sqrt (2 dp / rho), 1 / A'^2 = sum of 1 / A^2.  And a tracer that a
 * fan carries out: c = c0 exp (- Q t / V). */
static gdouble
side_wind (const gfloat *point,
           const gfloat *normal,
           gpointer      user_data)
{
	return normal[0] < -0.5f ? 30.0 : normal[0] > 0.5f ? -20.0 : 0.0;
}

static void
test_ventilation (void)
{
	House                h = make_house ("concrete");
	g_autoptr(LrgAirGas) gas = NULL;
	const gfloat         away[3] = { -2.0f, 1.5f, 2.0f };
	const gfloat         here[3] = { -1.0f, -5.0f, 0.0f };
	LrgAirSample         air;
	gdouble              ab;
	gdouble              ba;
	gdouble              sum = 0.0;
	gdouble              kg;
	gfloat               v[3];
	guint                fan;
	guint                window;
	guint                i;

	lrg_air_grid_set_shape_enabled (h.grid, h.door, FALSE);
	lrg_air_grid_set_shape_enabled (h.grid, h.window[0], FALSE);
	lrg_air_grid_set_shape_enabled (h.grid, h.window[1], FALSE);
	look (&h);
	gas = lrg_air_gas_new (h.snap);
	lrg_air_gas_set_wind_func (gas, side_wind, NULL, NULL);
	for (i = 0; i < 300; i++)
		lrg_air_gas_step (gas, 1.0 / 60.0);
	for (i = 0; i < 3; i++)
	{
		window = opening_between (&h, h.room[i / 2u], i == 1 ? h.room[1] : 0);
		sum += pow (lrg_air_snapshot_get_opening (h.snap, window)->area, -2.0);
	}
	lrg_air_gas_get_outside (gas, &air);
	lrg_air_gas_get_flow (gas, window, &ab, &ba);
	physics_check ("gas", "Wind of 50 Pa through two windows and a door", "orifices in a row", "m³/s",
	               0.61 / sqrt (sum) * sqrt (2.0 * 50.0 / air.density),
	               fabs (ab - ba) / air.density, 0.02 * fabs (0.61 / sqrt (sum) * sqrt (2.0 * 50.0 / air.density)));
	/* it comes in as a jet, and goes to the door */
	{
		const gfloat behind[3] = { 0.5f, 1.5f, 2.0f };

		g_assert_true (lrg_air_gas_get_velocity (gas, behind, v));
		g_test_message ("behind the window %.2f %.2f %.2f m/s", (gdouble) v[0], (gdouble) v[1], (gdouble) v[2]);
		g_assert_cmpfloat (v[0], >, 3.0f);
		g_assert_false (lrg_air_gas_get_velocity (gas, away, v));
	}
	clear_house (&h);

	h = make_house ("concrete");
	lrg_air_grid_set_shape_enabled (h.grid, h.window[0], FALSE);
	look (&h);
	g_object_unref (gas);
	gas = lrg_air_gas_new (h.snap);
	kg = lrg_air_gas_release (gas, h.room[0], LRG_AIR_TRACER, 1e-3, 293.15);
	fan = lrg_air_gas_add_fan (gas, inside[0], here, 0.2, 100.0);
	g_assert_cmpuint (fan, !=, 0);
	for (i = 0; i < 240 * 60; i++)
		lrg_air_gas_step (gas, 1.0 / 60.0);
	lrg_air_gas_get_room (gas, h.room[0], &air);
	physics_check ("gas", "Tracer left after 240 s of a fan", "exp (-Q t / V)", "kg",
	               kg * exp (-0.2 * 240.0 / lrg_air_snapshot_find_room (h.snap, h.room[0])->volume),
	               air.content[LRG_AIR_TRACER] * lrg_air_snapshot_find_room (h.snap, h.room[0])->volume, 0.02 * fabs (kg * exp (-0.2 * 240.0 / lrg_air_snapshot_find_room (h.snap, h.room[0])->volume)));
	clear_house (&h);
}

/* A room that loses its air through 1 m2 into a vacuum: while it is choked the
 * same law as for the tank.  The window counts as it was measured. */
static void
test_decompression (void)
{
	House                h = make_house ("concrete");
	g_autoptr(LrgAirGas) gas = lrg_air_gas_new (h.snap);
	const gdouble        g = 1.4;
	LrgAirSample         nothing;
	LrgAirSample         air;
	gdouble              tau;
	gdouble              c0;
	gdouble              area;
	gdouble              start;
	gfloat               v[3];
	guint                i;

	g_object_set (gas, "gravity", 0.0, "wall-heat", FALSE, NULL);
	memset (&nothing, 0, sizeof nothing);
	lrg_air_gas_set_outside (gas, &nothing);
	lrg_air_gas_get_room (gas, h.room[1], &air);
	start = air.pressure;
	lrg_air_gas_get_room (gas, h.room[0], &air);
	c0 = lrg_air_sample_get_speed_of_sound (&air);
	lrg_air_grid_set_shape_enabled (h.grid, h.window[0], FALSE);
	look (&h);
	lrg_air_gas_set_snapshot (gas, h.snap);
	area = lrg_air_snapshot_get_opening (h.snap, opening_between (&h, h.room[0], 0))->area;
	tau = lrg_air_snapshot_find_room (h.snap, h.room[0])->volume / (0.61 * area * c0)
	      * pow ((g + 1.0) / 2.0, (g + 1.0) / (2.0 * (g - 1.0)));
	for (i = 1; i <= 120; i++)
	{
		lrg_air_gas_step (gas, 1.0 / 60.0);
		if (i % 30 != 0)
			continue;
		lrg_air_gas_get_room (gas, h.room[0], &air);
		/* within half a hundredth of what it began with */
		{
			gdouble want = 101325.0 * pow (1.0 + 0.5 * (g - 1.0) * (i / 60.0) / tau, -2.0 * g / (g - 1.0));

			g_test_message ("%.1f s: %.1f hPa left, expected %.1f", i / 60.0, air.pressure / 100.0, want / 100.0);
			if (i == 30)
				physics_check ("gas", "Room that opens to a vacuum, after 0.5 s", "isentropic flow", "hPa", want / 100.0,
			               air.pressure / 100.0, 5.07);
			g_assert_cmpfloat (fabs (air.pressure - want), <, 0.005 * 101325.0);
		}
		if (i == 30)
		{
			/* a body a metre from the hole is drawn to it */
			const gfloat near_it[3] = { 1.0f, 1.5f, 2.0f };

			g_assert_true (lrg_air_gas_get_velocity (gas, near_it, v));
			/* the flow through half a ball round the hole */
			{
				guint                o = opening_between (&h, h.room[0], 0);
				const LrgAirOpening *hole = lrg_air_snapshot_get_opening (h.snap, o);
				gdouble              far = near_it[0] - hole->center[0];
				gdouble              ab;
				gdouble              ba;

				lrg_air_gas_get_flow (gas, o, &ab, &ba);
				NEAR ("m/s in front of the hole", -v[0], (ab + ba) / air.density / (2.0 * G_PI * far * far + hole->area), 0.02);
				g_assert_cmpfloat (v[0], <, -8.0f);
			}
		}
	}
	/* the room next to it keeps its air */
	lrg_air_gas_get_room (gas, h.room[1], &air);
	NEAR ("next door", air.pressure, start, 1e-6);
	clear_house (&h);
}

/* A hot room for ten minutes: the heat its walls take, against a wall of 400
 * layers worked out here. */
static void
test_walls (void)
{
	House                h = make_house ("brick");
	g_autoptr(LrgAirGas) gas = lrg_air_gas_new (h.snap);
	const gdouble        k = 0.77;
	const gdouble        rho_c = 1700.0 * 840.0;
	const gdouble        thick = 0.25;
	const guint          n = 400;
	const gdouble        dx = thick / n;
	const gdouble        dt = 0.2;
	g_autofree gdouble  *t = g_new (gdouble, n);
	g_autofree gdouble  *u = g_new (gdouble, n);
	LrgAirSample         air;
	gdouble              gas_t;
	gdouble              capacity;
	guint                step;
	guint                i;

	lrg_air_gas_get_room (gas, h.room[0], &air);
	/* the same mass at constant volume: heat it at once */
	capacity = (gdouble) lrg_air_snapshot_find_room (h.snap, h.room[0])->volume * air.density;
	lrg_air_gas_heat (gas, h.room[0], capacity * 730.0 * 200.0);
	lrg_air_gas_get_room (gas, h.room[0], &air);
	gas_t = air.temperature;
	for (i = 0; i < n; i++)
		t[i] = 293.15;
	/* 84 m2 of surface: 48 upright, 16 floor, 16 ceiling, with Walton's
	 * coefficients; one wall with their mean, that is as good as three */
	for (step = 0; step < (guint) (600.0 / dt); step++)
	{
		gdouble d = cbrt (MAX (gas_t - t[0], 0.0));
		gdouble up = 1.31 * d;
		gdouble ceiling = 9.482 * d / (7.283 - 1.0);
		gdouble floor = 1.81 * d / (1.382 + 1.0);
		gdouble c = (48.0 * up + 16.0 * ceiling + 16.0 * floor) / 80.0;
		gdouble flux = c * (gas_t - t[0]);
		guint   part;

		gas_t -= flux * 80.0 * dt / (capacity * (725.0 + 0.16 * (gas_t - 290.0)));
		for (part = 0; part < 4; part++)
		{
			memcpy (u, t, n * sizeof *t);
			for (i = 0; i < n; i++)
			{
				gdouble in = i == 0 ? flux : k * (u[i - 1] - u[i]) / dx;
				gdouble out = i + 1 == n ? 0.0 : k * (u[i] - u[i + 1]) / dx;

				t[i] += 0.25 * dt * (in - out) / (rho_c * dx);
			}
		}
	}
	for (step = 0; step < 6000; step++)
		lrg_air_gas_step (gas, 0.1);
	lrg_air_gas_get_room (gas, h.room[0], &air);
	physics_check ("gas", "Hot room in brick, warmer after 10 min by", "a wall of 400 layers", "K",
	               gas_t - 293.15,
	               air.temperature - 293.15, 0.10 * fabs (gas_t - 293.15));
	clear_house (&h);
}

/* Methane, 9.5 % of a closed room.  Worked out with the heat capacities of
 * this model and no splitting of molecules the pressure rises 8.9 to 9.6
 * times; equilibrium gives 8.9 bar, bombs 7.1 to 8 (NFPA 68). */
static void
test_flames (void)
{
	House                h = make_house ("concrete");
	g_autoptr(LrgAirGas) gas = lrg_air_gas_new (h.snap);
	LrgAirSample         air;
	gdouble              volume = lrg_air_snapshot_find_room (h.snap, h.room[0])->volume;
	gdouble              kmol = 101325.0 / (8314.46 * 293.15) * volume;
	gdouble              start;
	gdouble              most = 0.0;
	gdouble              time = 0.0;
	gdouble              wanted;
	guint                i;

	g_object_set (gas, "wall-heat", FALSE, NULL);
	g_assert_false (lrg_air_gas_ignite (gas, h.room[0]));
	lrg_air_gas_release (gas, h.room[0], LRG_AIR_METHANE, 0.03 * kmol * 16.043, 293.15);
	g_assert_false (lrg_air_gas_ignite (gas, h.room[0]));
	lrg_air_sample_init_standard (&air, 101325.0 * 0.905, 293.15, 0.0);
	lrg_air_gas_fill (gas, h.room[0], &air);
	lrg_air_gas_release (gas, h.room[0], LRG_AIR_METHANE, 0.095 * kmol * 16.043, 293.15);
	lrg_air_gas_get_room (gas, h.room[0], &air);
	start = air.pressure;
	NEAR ("filled to", start, 101325.0, 0.002);
	g_assert_true (lrg_air_gas_ignite (gas, h.room[0]));
	for (i = 0; i < 200; i++)
	{
		lrg_air_gas_step (gas, 0.01);
		lrg_air_gas_get_room (gas, h.room[0], &air);
		if (air.pressure > most * 1.0001)
			time = 0.01 * (i + 1);
		most = MAX (most, air.pressure);
	}
	g_test_message ("%.2f times the pressure after %.2f s, %.0f K", most / start, time, (gdouble) air.temperature);
	physics_check ("gas", "Methane of 9.5 % in a closed room, pressure up by", "NFPA 68 (molecules split: 8.9)", "x", 8.9,
	               most / start, 0.9);
	g_assert_cmpfloat (most / start, >, 8.0);
	g_assert_cmpfloat (most / start, <, 9.7);
	/* no oxygen and no methane is left */
	g_assert_cmpfloat (air.content[LRG_AIR_METHANE], <, 0.002f);

	/* a fire of 100 kW in a closed room uses it up to 13 % and stops: from
	 * 17 % down it takes 300 s for a factor of e */
	lrg_air_sample_init_standard (&air, 101325.0, 293.15, 0.0);
	lrg_air_gas_fill (gas, h.room[0], &air);
	wanted = 0.0;
	for (i = 0; i < 10 * 1800; i++)
	{
		wanted += lrg_air_gas_burn (gas, h.room[0], 100e3 / 10.0, 0.01);
		lrg_air_gas_step (gas, 0.1);
	}
	lrg_air_gas_get_room (gas, h.room[0], &air);
	g_test_message ("the fire gave %.1f MJ, %.1f %% oxygen left", wanted / 1e6, 100.0 * lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN));
	g_assert_cmpfloat (lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN), <, 0.137);
	g_assert_cmpfloat (lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN), >, 0.129);
	clear_house (&h);
}

/* However long a step is, a leaky room in the wind is as it was; more than an hour is
 * an hour. */
static void
test_long_steps (void)
{
	House                  h = make_house ("concrete");
	static const gdouble   steps[] = { 100.0, LRG_AIR_GAS_LONGEST_STEP, 1e6, 1e12 };
	guint                  i;
	guint                  k;

	for (i = 0; i < G_N_ELEMENTS (steps); i++)
	{
		g_autoptr(LrgAirGas) gas = lrg_air_gas_new (h.snap);
		g_autoptr(LrgAirGas) hour = lrg_air_gas_new (h.snap);
		LrgAirSample         air;
		LrgAirSample         same;

		lrg_air_gas_set_wind_func (gas, side_wind, NULL, NULL);
		lrg_air_gas_set_wind_func (hour, side_wind, NULL, NULL);
		(void) lrg_air_gas_heat (gas, h.room[0], 1e6);
		(void) lrg_air_gas_heat (hour, h.room[0], 1e6);
		for (k = 0; k < 10; k++)
		{
			lrg_air_gas_step (gas, steps[i]);
			lrg_air_gas_step (hour, MIN (steps[i], LRG_AIR_GAS_LONGEST_STEP));
		}
		lrg_air_gas_get_room (gas, h.room[0], &air);
		lrg_air_gas_get_room (hour, h.room[0], &same);
		g_test_message ("%g s: %.0f Pa, %.2f K", steps[i], air.pressure, (gdouble) air.temperature);
		g_assert_cmpfloat (air.pressure, ==, same.pressure);
		g_assert_cmpfloat (fabs (air.pressure - 101325.0), <, 1000.0);
	}
	clear_house (&h);
}

/* A row of 60 rooms with open doors: what a building costs. */
static void
test_speed (void)
{
	const gfloat              min[3] = { -1.0f, -1.0f, -1.0f };
	const gfloat              size[3] = { 64.0f, 16.0f, 16.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgAirGas)      gas = NULL;
	LrgAirSample              air;
	gint64                    start;
	gdouble                   us = G_MAXDOUBLE;
	guint                     f;
	guint                     x;
	guint                     z;
	guint                     i;

	/* 5 floors of 6 x 2 rooms of 5 x 2.5 x 6 m, doors along x and z, windows */
	for (f = 0; f <= 5; f++)
		box (grid, 0.0f, 2.75f * f, 0.0f, 31.0f, 2.75f * f + 0.25f, 12.75f, 1);
	for (f = 0; f < 5; f++)
	{
		gfloat y0 = 2.75f * f + 0.25f;
		gfloat y1 = y0 + 2.5f;

		for (x = 0; x <= 6; x++)
			for (z = 0; z < 2; z++)
			{
				gfloat x0 = 5.125f * x;
				gfloat z0 = 0.25f + 6.25f * z;

				box (grid, x0, y0, z0, x0 + 0.25f, y1, z0 + 2.5f, 1);
				box (grid, x0, y0, z0 + 3.5f, x0 + 0.25f, y1, z0 + 6.25f, 1);
				box (grid, x0, y0 + 2.0f, z0 + 2.5f, x0 + 0.25f, y1, z0 + 3.5f, 1);
			}
		for (z = 0; z <= 2; z++)
			for (x = 0; x < 6; x++)
			{
				gfloat x0 = 5.125f * x;
				gfloat z0 = 6.25f * z;

				box (grid, x0, y0, z0, x0 + 2.0f, y1, z0 + 0.25f, 1);
				box (grid, x0 + 3.0f, y0, z0, x0 + 5.375f, y1, z0 + 0.25f, 1);
				box (grid, x0 + 2.0f, y0, z0, x0 + 3.0f, y0 + 1.0f, z0 + 0.25f, 1);
			}
	}
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	gas = lrg_air_gas_new (snap);
	lrg_air_gas_set_wind_func (gas, side_wind, NULL, NULL);
	lrg_air_sample_init_standard (&air, 101325.0, 300.0, 0.5);
	lrg_air_gas_fill (gas, 0, &air);
	for (i = 0; i < 60; i++)
		lrg_air_gas_step (gas, 1.0 / 60.0);
	for (i = 0; i < 300; i++)
	{
		start = g_get_monotonic_time ();
		lrg_air_gas_step (gas, 1.0 / 60.0);
		us = MIN (us, (gdouble) (g_get_monotonic_time () - start));
	}
	g_test_message ("%u rooms, %u openings, %u walls: %.0f us a frame", lrg_air_snapshot_get_n_rooms (snap),
	                lrg_air_snapshot_get_n_openings (snap), lrg_air_snapshot_get_n_walls (snap), us);
	g_assert_cmpuint (lrg_air_snapshot_get_n_rooms (snap), >, 40);
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		g_assert_cmpfloat (us, <, 4000.0 * lrg_test_pace ());
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/air-gas/air", test_air);
	g_test_add_func ("/air-gas/conservation", test_conservation);
	g_test_add_func ("/air-gas/doorway", test_doorway);
	g_test_add_func ("/air-gas/hatch", test_hatch);
	g_test_add_func ("/air-gas/tank", test_tank);
	g_test_add_func ("/air-gas/ventilation", test_ventilation);
	g_test_add_func ("/air-gas/decompression", test_decompression);
	g_test_add_func ("/air-gas/walls", test_walls);
	g_test_add_func ("/air-gas/flames", test_flames);
	g_test_add_func ("/air-gas/long-steps", test_long_steps);
	g_test_add_func ("/air-gas/speed", test_speed);
	return g_test_run ();
}
