/* test-air-layers.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirLayers against analytic and published results: gas that lies where its
 * weight puts it, the exchange through a doorway (Brown and Solvason 1962), a
 * gravity current that creeps through a gap at the floor (Benjamin 1968),
 * propane and carbon dioxide that run down into a cellar, methane that gathers
 * under a ceiling, diffusion that is as slow as it is, a flame that runs
 * through the layer that can burn and not through the rest, and that mass and
 * energy are kept.
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

static guint material = 1;

static guint
box (LrgAirGrid *grid,
     gfloat      x0,
     gfloat      y0,
     gfloat      z0,
     gfloat      x1,
     gfloat      y1,
     gfloat      z1)
{
	const gfloat half[3] = { 0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0) };
	gfloat       m[16];

	lrg_math3d_identity (m);
	m[12] = 0.5f * (x0 + x1);
	m[13] = 0.5f * (y0 + y1);
	m[14] = 0.5f * (z0 + z1);
	return lrg_air_grid_add_box (grid, half, m, material);
}

/* Two rooms of 4 x 3 x 4 m side by side along x with a doorway of 1 x 2 m, and
 * a cellar of 4 x 2.5 x 4 m under the first one with a stairwell of 1 x 1 m
 * through its floor.  @stairs and @door can be closed. */
typedef struct
{
	LrgAirGrid     *grid;
	LrgAirSnapshot *snap;
	LrgAirGas      *gas;
	LrgAirLayers   *layers;
	guint           door;
	guint           stairs;
	guint           room[2];
	guint           cellar;
} House;

static const gfloat at_a[3] = { 2.0f, 1.5f, 2.0f };
static const gfloat at_b[3] = { 6.25f, 1.5f, 2.0f };
static const gfloat at_cellar[3] = { 2.0f, -1.5f, 2.0f };

static void
look (House *h)
{
	while (lrg_air_grid_update (h->grid))
		;
	g_clear_pointer (&h->snap, lrg_air_snapshot_unref);
	h->snap = lrg_air_grid_ref_snapshot (h->grid);
	h->room[0] = lrg_air_snapshot_get_room_at (h->snap, at_a);
	h->room[1] = lrg_air_snapshot_get_room_at (h->snap, at_b);
	h->cellar = lrg_air_snapshot_get_room_at (h->snap, at_cellar);
	if (h->gas != NULL)
	{
		lrg_air_gas_set_snapshot (h->gas, h->snap);
		lrg_air_layers_set_snapshot (h->layers, h->snap);
	}
}

static void
make_house (House    *h,
            gboolean  with_cellar)
{
	const gfloat min[3] = { -2.0f, -4.0f, -2.0f };
	const gfloat size[3] = { 14.0f, 11.0f, 10.0f };

	g_autoptr(LrgAirMaterial) concrete = lrg_air_material_new_preset ("concrete");

	memset (h, 0, sizeof *h);
	h->grid = lrg_air_grid_new (min, size, 0.125f);
	material = lrg_air_grid_add_material (h->grid, concrete);
	/* the shell of the ground floor */
	box (h->grid, -0.25f, 3.0f, -0.25f, 8.5f, 3.25f, 4.25f);
	box (h->grid, -0.25f, 0.0f, -0.25f, 0.0f, 3.0f, 4.25f);
	if (with_cellar)
	{
		/* a window in the far wall of the second room, open, so that what a leak
		 * pushes out of the house goes through it and not down the stairs */
		box (h->grid, 8.25f, 0.0f, -0.25f, 8.5f, 1.0f, 4.25f);
		box (h->grid, 8.25f, 2.0f, -0.25f, 8.5f, 3.0f, 4.25f);
		box (h->grid, 8.25f, 1.0f, -0.25f, 8.5f, 2.0f, 1.5f);
		box (h->grid, 8.25f, 1.0f, 2.5f, 8.5f, 2.0f, 4.25f);
	}
	else
		box (h->grid, 8.25f, 0.0f, -0.25f, 8.5f, 3.0f, 4.25f);
	box (h->grid, 0.0f, 0.0f, -0.25f, 8.25f, 3.0f, 0.0f);
	box (h->grid, 0.0f, 0.0f, 4.0f, 8.25f, 3.0f, 4.25f);
	/* the wall between them, with a doorway */
	box (h->grid, 4.0f, 2.0f, 0.0f, 4.25f, 3.0f, 4.0f);
	box (h->grid, 4.0f, 0.0f, 0.0f, 4.25f, 2.0f, 1.5f);
	box (h->grid, 4.0f, 0.0f, 2.5f, 4.25f, 2.0f, 4.0f);
	h->door = box (h->grid, 4.0f, 0.0f, 1.5f, 4.25f, 2.0f, 2.5f);
	/* the floor, with a stairwell in the first room */
	box (h->grid, 4.25f, -0.25f, -0.25f, 8.5f, 0.0f, 4.25f);
	if (!with_cellar)
	{
		box (h->grid, -0.25f, -0.25f, -0.25f, 4.25f, 0.0f, 4.25f);
		lrg_air_grid_set_shape_enabled (h->grid, h->door, FALSE);
		look (h);
		return;
	}
	box (h->grid, -0.25f, -0.25f, -0.25f, 4.25f, 0.0f, 1.5f);
	box (h->grid, -0.25f, -0.25f, 2.5f, 4.25f, 0.0f, 4.25f);
	box (h->grid, -0.25f, -0.25f, 1.5f, 1.5f, 0.0f, 2.5f);
	box (h->grid, 2.5f, -0.25f, 1.5f, 4.25f, 0.0f, 2.5f);
	h->stairs = box (h->grid, 1.5f, -0.25f, 1.5f, 2.5f, 0.0f, 2.5f);
	/* the cellar: 4 x 2.5 x 4 m under it */
	box (h->grid, -0.25f, -3.0f, -0.25f, 4.25f, -2.75f, 4.25f);
	box (h->grid, -0.25f, -2.75f, -0.25f, 0.0f, -0.25f, 4.25f);
	box (h->grid, 4.0f, -2.75f, -0.25f, 4.25f, -0.25f, 4.25f);
	box (h->grid, 0.0f, -2.75f, -0.25f, 4.0f, -0.25f, 0.0f);
	box (h->grid, 0.0f, -2.75f, 4.0f, 4.0f, -0.25f, 4.25f);
	/* the doorway and the stairwell are open; a test that wants them closed
	 * says so */
	lrg_air_grid_set_shape_enabled (h->grid, h->door, FALSE);
	lrg_air_grid_set_shape_enabled (h->grid, h->stairs, FALSE);
	look (h);
}

static void
start_air (House *h)
{
	h->gas = lrg_air_gas_new (h->snap);
	g_object_set (h->gas, "wall-heat", FALSE, NULL);
	h->layers = lrg_air_layers_new (h->gas);
	lrg_air_layers_set_snapshot (h->layers, h->snap);
}

static void
step_house (House   *h,
            gdouble  dt)
{
	lrg_air_gas_step (h->gas, dt);
	lrg_air_layers_step (h->layers, dt);
}

static void
clear_house (House *h)
{
	g_clear_object (&h->layers);
	g_clear_object (&h->gas);
	g_clear_pointer (&h->snap, lrg_air_snapshot_unref);
	g_clear_object (&h->grid);
}

static void
near_share (const gchar *what,
            gdouble      got,
            gdouble      want,
            gdouble      share)
{
	g_test_message ("%s: %.6g, expected %.6g (%+.3f %%)", what, got, want, 100.0 * (got / want - 1.0));
	g_assert_cmpfloat (fabs (got - want), <=, share * fabs (want));
}

/* kg/m3 of a species at a height. */
static gdouble
at_height (House         *h,
           guint          room,
           gdouble        height,
           LrgAirSpecies  species)
{
	LrgAirSample air;

	if (!lrg_air_layers_get_at (h->layers, room, height, &air))
		return -1.0;
	return air.content[species];
}

/* The kg of a species in a room, from its layers. */
static gdouble
in_room (House         *h,
         guint          room,
         LrgAirSpecies  species)
{
	gdouble sum = 0.0;
	guint   i;

	for (i = 0; i < lrg_air_layers_get_n_layers (h->layers, room); i++)
	{
		LrgAirSample air;
		gdouble      volume;

		if (lrg_air_layers_get_layer (h->layers, room, i, &air, NULL, NULL, &volume))
			sum += (gdouble) air.content[species] * volume;
	}
	return sum;
}

/* ========================================================================== */

/* Gas lies where its weight puts it: propane (1.52 times as heavy as air) stays
 * on the floor, methane (0.55) under the ceiling, and neither is where the
 * other is. */
static void
test_profile (void)
{
	House   h;
	gdouble heavy[2];
	gdouble light[2];
	guint   i;

	make_house (&h, FALSE);
	g_assert_cmpuint (h.room[0], !=, 0);
	start_air (&h);
	g_assert_true (lrg_air_layers_get_gas (h.layers) == h.gas);
	g_assert_cmpuint (lrg_air_layers_get_n_layers (h.layers, h.room[0]), ==, 5);
	g_assert_cmpuint (lrg_air_layers_get_n_layers (h.layers, 0), ==, 0);

	/* half a kilogram each, let out where it would be */
	g_assert_cmpfloat (lrg_air_layers_release (h.layers, h.room[0], 0.15, LRG_AIR_PROPANE, 0.5, 288.0), >, 0.49);
	g_assert_cmpfloat (lrg_air_layers_release (h.layers, h.room[1], 2.85, LRG_AIR_METHANE, 0.5, 288.0), >, 0.49);
	for (i = 0; i < 60 * 60; i++)
		step_house (&h, 1.0 / 60.0);
	heavy[0] = at_height (&h, h.room[0], 0.3, LRG_AIR_PROPANE);
	heavy[1] = at_height (&h, h.room[0], 2.7, LRG_AIR_PROPANE);
	light[0] = at_height (&h, h.room[1], 0.3, LRG_AIR_METHANE);
	light[1] = at_height (&h, h.room[1], 2.7, LRG_AIR_METHANE);
	g_test_message ("after a minute: propane %.5f kg/m3 at 0.3 m, %.5f at 2.7; methane %.5f at 0.3 m, %.5f at 2.7",
	                heavy[0], heavy[1], light[0], light[1]);
	g_assert_cmpfloat (heavy[0], >, 10.0 * heavy[1]);
	g_assert_cmpfloat (light[1], >, 10.0 * light[0]);

	/* what a layer holds follows the ideal gas: its density is that of its
	 * mixture at the pressure and temperature it has */
	for (i = 0; i < 2; i++)
	{
		const gdouble height = i == 0 ? 0.3 : 2.7;
		LrgAirSample  air;
		gdouble       kmol = 0.0;
		gdouble       want;
		guint         s;
		static const gdouble molar[LRG_AIR_N_SPECIES] = { 28.154, 31.998, 44.010, 18.015, 28.010, 16.043,
			                                              44.097, 34.080, 70.906, 4.0026, 0.0, 0.0 };

		g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], height, &air));
		for (s = 0; s < LRG_AIR_N_SPECIES; s++)
			if (molar[s] > 0.0)
				kmol += (gdouble) air.content[s] / molar[s];
		want = kmol * 8314.462618 * (gdouble) air.temperature;
		near_share ("the ideal gas at that height", air.pressure, want, 3e-3);
	}
	clear_house (&h);
}

/* Brown and Solvason 1962, through a doorway of 1 x 2 m with the rooms at
 * different temperatures: Q = C/3 W H^1.5 sqrt (g d rho / rho) each way.  The
 * layers have to give the same answer as the room on its own, for the mixture
 * is the same at every height. */
static void
test_doorway (void)
{
	House        h;
	LrgAirSample warm;
	LrgAirSample cold;
	gdouble      ab;
	gdouble      ba;
	gdouble      want;
	guint        door = 0;
	guint        i;

	make_house (&h, FALSE);
	start_air (&h);
	for (i = 0; i < lrg_air_snapshot_get_n_openings (h.snap); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (h.snap, i);

		if ((o->room_a == h.room[0] && o->room_b == h.room[1]) || (o->room_a == h.room[1] && o->room_b == h.room[0]))
			door = i;
	}
	lrg_air_sample_init_standard (&warm, 101325.0, 310.0, 0.0);
	lrg_air_sample_init_standard (&cold, 101325.0, 290.0, 0.0);
	g_assert_true (lrg_air_gas_fill (h.gas, h.room[0], &warm));
	g_assert_true (lrg_air_gas_fill (h.gas, h.room[1], &cold));
	lrg_air_layers_set_snapshot (h.layers, h.snap);
	step_house (&h, 0.01);
	g_assert_true (lrg_air_gas_get_flow (h.gas, door, &ab, &ba));
	want = 0.61 / 3.0 * 1.0 * pow (2.0, 1.5) * sqrt (9.81 * (cold.density - warm.density) / (0.5 * (cold.density + warm.density)));
	physics_check ("layers", "Doorway of 1 x 2 m, 20 K apart, each way, in layers", "Brown and Solvason 1962", "m³/s",
	               want,
	               0.5 * (ab + ba) / (0.5 * (cold.density + warm.density)), 0.03 * fabs (want));
	clear_house (&h);
}

/* A room full of dense gas beside a room of air, joined by a doorway of
 * 1 x 2 m: the gas runs out along the floor while air comes back in above it.
 * Brown and Solvason 1962 gives the flow each way as C/3 W H^1.5 sqrt (g d rho
 * / rho), and the mean speed of the current through the lower half of the
 * doorway is then 0.41 sqrt (g' H), against the 0.5 sqrt (g' H) of the front of
 * a gravity current (Benjamin 1968). */
static void
test_creep (void)
{
	House        h;
	LrgAirSample air;
	LrgAirSample dense;
	LrgAirSample light;
	gdouble      kmol;
	gdouble      ab;
	gdouble      ba;
	gdouble      neutral;
	gdouble      g_prime;
	gdouble      want;
	gdouble      middle;
	guint        door = 0;
	guint        i;

	make_house (&h, FALSE);
	start_air (&h);
	for (i = 0; i < lrg_air_snapshot_get_n_openings (h.snap); i++)
	{
		const LrgAirOpening *o = lrg_air_snapshot_get_opening (h.snap, i);

		if ((o->room_a == h.room[0] && o->room_b == h.room[1]) || (o->room_a == h.room[1] && o->room_b == h.room[0]))
			door = i;
	}
	/* 6 % of carbon dioxide by volume in the first room, at the same pressure
	 * and temperature as the air in the second */
	kmol = 101325.0 / (8314.462618 * 293.15);
	lrg_air_sample_init_standard (&dense, 101325.0 * 0.94, 293.15, 0.0);
	dense.content[LRG_AIR_CARBON_DIOXIDE] = (gfloat) (kmol * 0.06 * 44.010);
	dense.density += dense.content[LRG_AIR_CARBON_DIOXIDE];
	dense.pressure = 101325.0;
	lrg_air_sample_init_standard (&light, 101325.0, 293.15, 0.0);
	g_assert_true (lrg_air_gas_fill (h.gas, h.room[0], &dense));
	g_assert_true (lrg_air_gas_fill (h.gas, h.room[1], &light));
	lrg_air_layers_set_snapshot (h.layers, h.snap);
	/* a tenth of a second for the pressure of the two rooms to even out; what is
	 * left is what their weight does */
	for (i = 0; i < 10; i++)
		step_house (&h, 0.01);
	g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 1.0, &air));
	g_assert_true (lrg_air_layers_get_flow (h.layers, door, &ab, &ba, &neutral));
	g_prime = 9.81 * ((gdouble) dense.density - light.density) / (0.5 * ((gdouble) dense.density + light.density));
	want = 0.61 / 3.0 * 1.0 * pow (2.0, 1.5) * sqrt (g_prime);
	middle = 0.5 * ((gdouble) dense.density + light.density);
	g_test_message ("g' %.4f m/s2, %.4f kg/s out and %.4f kg/s back, it turns at %.2f m", g_prime, ab, ba, neutral);
	physics_check ("layers", "Dense gas out of a doorway of 1 x 2 m, 6 % of carbon dioxide", "Brown and Solvason 1962", "m³/s",
	               want,
	               0.5 * (ab + ba) / middle, 0.06 * fabs (want));
	physics_check ("layers", "Its speed through the lower half of that doorway", "Benjamin 1968 (0.5 sqrt (g' H))", "m/s",
	               0.5 * sqrt (g_prime * 2.0),
	               ab / (middle * 1.0 * 1.0), 0.25 * fabs (0.5 * sqrt (g_prime * 2.0)));
	/* it turns round near the middle of the doorway */
	g_assert_cmpfloat (neutral, >, 0.5);
	g_assert_cmpfloat (neutral, <, 1.5);
	/* and the gas goes out along the floor: more of it low than high */
	for (i = 0; i < 500; i++)
		step_house (&h, 0.01);
	g_assert_cmpfloat (at_height (&h, h.room[1], 0.3, LRG_AIR_CARBON_DIOXIDE), >,
	                   1.5 * at_height (&h, h.room[1], 2.7, LRG_AIR_CARBON_DIOXIDE));
	clear_house (&h);
}

/* Propane and carbon dioxide run down a stairwell and fill the cellar; methane
 * does not go down there at all. */
static void
test_cellar (void)
{
	House   h;
	gdouble down[2];
	gdouble up[2];
	gdouble deep[2];
	gdouble shallow[2];
	guint   turn;

	make_house (&h, TRUE);
	g_assert_cmpuint (h.cellar, !=, 0);
	g_assert_cmpuint (h.cellar, !=, h.room[0]);
	start_air (&h);
	for (turn = 0; turn < 2; turn++)
	{
		const LrgAirSpecies species = turn == 0 ? LRG_AIR_PROPANE : LRG_AIR_METHANE;
		guint               i;

		/* a bottle whose valve leaks at 1.5 m on the ground floor, 10 g/s for
		 * 300 s: 3 kg, as a bottle of 11 kg loses through a loose fitting */
		for (i = 0; i < 300 * 10; i++)
		{
			(void) lrg_air_layers_release (h.layers, h.room[0], 1.5, species, 0.01 * 0.1, 288.0);
			step_house (&h, 0.1);
		}
		down[turn] = in_room (&h, h.cellar, species);
		up[turn] = in_room (&h, h.room[0], species);
		deep[turn] = at_height (&h, h.cellar, -2.6, species);
		shallow[turn] = at_height (&h, h.cellar, -0.4, species);
		g_test_message ("  in the cellar %.5f kg/m3 at the floor, %.5f under its ceiling; on the ground floor %.5f at the floor,"
		                " %.5f at the ceiling", at_height (&h, h.cellar, -2.6, species), at_height (&h, h.cellar, -0.4, species),
		                at_height (&h, h.room[0], 0.2, species), at_height (&h, h.room[0], 2.8, species));
		g_test_message ("%s: %.4f kg in the cellar, %.4f kg on the ground floor", turn == 0 ? "propane" : "methane",
		                down[turn], up[turn]);
		/* out again for the next round */
		{
			LrgAirSample air;

			lrg_air_sample_init_standard (&air, 101325.0, 293.15, 0.0);
			(void) lrg_air_gas_fill (h.gas, 0, &air);
			lrg_air_layers_set_snapshot (h.layers, h.snap);
			step_house (&h, 0.0);
		}
	}
	/* a good part of the propane has run down the stairwell, and hardly any of
	 * the methane, which gathers under the ceiling instead */
	g_assert_cmpfloat (down[0], >, 0.2);
	g_assert_cmpfloat (down[0], >, 10.0 * down[1]);
	/* and in the cellar it lies on the floor, not where it came in */
	g_assert_cmpfloat (deep[0], >, 10.0 * shallow[0]);
	clear_house (&h);
}

/* A leak at waist height does not hang there: it rises or sinks as a plume
 * until it weighs as much as its surroundings (Morton, Taylor and Turner 1956),
 * so methane builds a layer under the ceiling that grows downward and propane a
 * pool on the floor.  The front of the layer that a plume fills a closed room
 * with falls as dh/dt = -Q (h - z0) / A with the plume's volume flux
 * Q = 0.16 F^(1/3) z^(5/3) (Baines and Turner 1969, the filling box). */

/* Where the methane of the layer under the ceiling gives way to clean air: the
 * height where it is half of what it is at the ceiling, between the middles of
 * the layers. */
static gdouble
front_of (House         *h,
          guint          room,
          LrgAirSpecies  species)
{
	const guint n = lrg_air_layers_get_n_layers (h->layers, room);
	gdouble     most = 0.0;
	guint       i;

	for (i = n; i-- > 0;)
	{
		LrgAirSample air;
		gdouble      low;
		gdouble      high;
		gdouble      share;

		g_assert_true (lrg_air_layers_get_layer (h->layers, room, i, &air, &low, &high, NULL));
		share = lrg_air_sample_get_fraction (&air, species);
		if (i + 1u == n)
		{
			most = share;
			continue;
		}
		if (share < 0.5 * most)
		{
			LrgAirSample above;
			gdouble      next_low;
			gdouble      next_high;
			gdouble      over;

			g_assert_true (lrg_air_layers_get_layer (h->layers, room, i + 1u, &above, &next_low, &next_high, NULL));
			over = lrg_air_sample_get_fraction (&above, species);
			/* between the middles of this layer and the one over it */
			return 0.5 * (low + high) + (0.5 * most - share) / MAX (over - share, 1e-9)
			       * (0.5 * (next_low + next_high) - 0.5 * (low + high));
		}
	}
	return 0.0;
}

/* The front of the filling box, worked out from the plume. */
static gdouble
filling_box (gdouble rate,          /* kg/s of the gas */
             gdouble density,       /* kg/m3 of it where it comes out */
             gdouble ambient,
             gdouble source,        /* height of the leak */
             gdouble ceiling,
             gdouble area,
             gdouble seconds)
{
	const gdouble volume = rate / density;
	const gdouble buoyancy = 9.81 * (ambient - density) / ambient * volume;
	gdouble       height = ceiling;
	gdouble       dt = 0.01;
	gdouble       t;

	for (t = 0.0; t < seconds; t += dt)
		height -= 0.16 * cbrt (fabs (buoyancy)) * pow (MAX (height - source, 1e-6), 5.0 / 3.0) / area * dt;
	return height;
}

static void
test_plume (void)
{
	const gfloat valve[3] = { 1.0f, 1.1f, 2.0f };
	House        h;
	LrgAirSample air;
	gdouble      share[3];
	gdouble      density;
	gdouble      want;
	gdouble      got;
	guint        i;

	/* a leak of 20 g/s at 1.1 m in a sealed room of 4 x 3 x 4 m */
	make_house (&h, FALSE);
	lrg_air_grid_set_shape_enabled (h.grid, h.door, TRUE);
	look (&h);
	start_air (&h);
	g_assert_cmpuint (lrg_air_gas_add_source (h.gas, valve, LRG_AIR_METHANE, 0.02, 293.15, 0.0), !=, 0);
	for (i = 0; i < 240 * 60; i++)
		step_house (&h, 1.0 / 60.0);
	for (i = 0; i < 3; i++)
	{
		const gdouble height[3] = { 0.3, 1.1, 2.7 };

		g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], height[i], &air));
		share[i] = lrg_air_sample_get_fraction (&air, LRG_AIR_METHANE);
	}
	g_test_message ("methane after four minutes: %.4f at the floor, %.4f at the valve, %.4f under the ceiling", share[0],
	                share[1], share[2]);
	/* it is under the ceiling, not where it came out */
	g_assert_cmpfloat (share[2], >, 2.0 * share[1]);
	g_assert_cmpfloat (share[1], >, share[0]);
	g_assert_cmpfloat (share[0], <, 0.1 * share[2]);
	/* and the front of that layer has come down as the filling box says */
	density = 101325.0 * 16.043 / (8314.462618 * 293.15);
	want = filling_box (0.02, density, 1.2041, 1.1, 3.0, 16.0, 240.0);
	got = front_of (&h, h.room[0], LRG_AIR_METHANE);
	physics_check ("layers", "The front of a methane layer under a ceiling after four minutes",
	               "Baines and Turner 1969 with the plume of Morton, Taylor and Turner 1956", "m", want, got, 0.6);
	clear_house (&h);

	/* and the other way round: propane out of the same valve lies on the floor */
	make_house (&h, FALSE);
	lrg_air_grid_set_shape_enabled (h.grid, h.door, TRUE);
	look (&h);
	start_air (&h);
	g_assert_cmpuint (lrg_air_gas_add_source (h.gas, valve, LRG_AIR_PROPANE, 0.02, 293.15, 0.0), !=, 0);
	for (i = 0; i < 120 * 60; i++)
		step_house (&h, 1.0 / 60.0);
	for (i = 0; i < 3; i++)
	{
		const gdouble height[3] = { 0.3, 1.1, 2.7 };

		g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], height[i], &air));
		share[i] = lrg_air_sample_get_fraction (&air, LRG_AIR_PROPANE);
	}
	g_test_message ("propane after two minutes: %.4f at the floor, %.4f at the valve, %.4f under the ceiling", share[0],
	                share[1], share[2]);
	g_assert_cmpfloat (share[0], >, 2.0 * share[1]);
	g_assert_cmpfloat (share[2], <, 0.1 * share[0]);
	clear_house (&h);
}

/* A vent that takes gas out of a room takes it where there is some.  One at
 * the ceiling draws a pool off the floor once it has taken the little that is
 * up there: a room has one pressure, so what leaves it is what it holds, not
 * what happens to be at the height of the vent. */
static void
test_extractor (void)
{
	const gfloat vent[3] = { 3.0f, 2.8f, 2.0f };
	House        h;
	gdouble      mass[LRG_AIR_N_SPECIES];
	gdouble      energy;
	gdouble      before;
	gdouble      after;
	gdouble      floor_before;
	guint        i;

	make_house (&h, FALSE);
	lrg_air_grid_set_shape_enabled (h.grid, h.door, TRUE);
	look (&h);
	start_air (&h);
	/* two kilograms of carbon dioxide, lying on the floor */
	g_assert_cmpfloat (lrg_air_layers_release (h.layers, h.room[0], 0.2, LRG_AIR_CARBON_DIOXIDE, 2.0, 293.15), >, 1.9);
	for (i = 0; i < 600; i++)
		step_house (&h, 0.1);
	floor_before = at_height (&h, h.room[0], 0.3, LRG_AIR_CARBON_DIOXIDE);
	lrg_air_layers_get_total (h.layers, mass, &energy);
	before = mass[LRG_AIR_CARBON_DIOXIDE];
	g_assert_cmpfloat (at_height (&h, h.room[0], 2.8, LRG_AIR_CARBON_DIOXIDE), <, 0.01 * floor_before);

	/* a vent under the ceiling takes 10 g/s of it for a hundred seconds */
	g_assert_cmpuint (lrg_air_gas_add_source (h.gas, vent, LRG_AIR_CARBON_DIOXIDE, -0.01, 293.15, 0.0), !=, 0);
	for (i = 0; i < 1000; i++)
		step_house (&h, 0.1);
	lrg_air_layers_get_total (h.layers, mass, &energy);
	after = mass[LRG_AIR_CARBON_DIOXIDE];
	g_test_message ("the vent asked for 1 kg and took %.4f kg; the floor %.5f -> %.5f kg/m3", before - after, floor_before,
	                at_height (&h, h.room[0], 0.3, LRG_AIR_CARBON_DIOXIDE));
	/* all of what it asked for, and it came off the floor */
	near_share ("what the vent took", before - after, 1.0, 0.02);
	g_assert_cmpfloat (at_height (&h, h.room[0], 0.3, LRG_AIR_CARBON_DIOXIDE), <, 0.7 * floor_before);
	clear_house (&h);
}

/* Somebody walking through a room stirs its layers.  A body of frontal area A
 * at v m/s puts P = 1/2 rho C_d A v^3 into the air of the room; all of it ends
 * up as turbulence of the size of the body, which mixes with an eddy
 * diffusivity of K = 0.1 (eps l)^(1/3) l (Kolmogorov's scaling, Tennekes and
 * Lumley 1972).  A pool of carbon dioxide that lies still for an hour
 * (/air-layers/slow) is stirred up in a minute or two when somebody walks
 * through it, and :stirring 0 leaves it alone. */
static void
walk (LrgAirFlow *flow,
      gdouble     seconds,
      gboolean    anybody)
{
	const gdouble step = 1.0 / 60.0;
	guint         i;

	for (i = 0; i < (guint) (seconds / step); i++)
	{
		/* a person of 0.3 m walking up and down the room at 1.2 m/s */
		const gdouble t = (gdouble) i * step;
		const gfloat  where[3] = { (gfloat) (2.0 + 1.2 * sin (1.2 * t)), 0.9f, 2.0f };
		const gfloat  how[3] = { (gfloat) (1.2 * 1.2 * cos (1.2 * t)), 0.0f, 0.0f };

		if (anybody)
			lrg_air_flow_set_mover (flow, 1, where, 0.3f, how);
		lrg_air_flow_step (flow, step);
	}
}

/* The share of the carbon dioxide of a room that lies above @height. */
static gdouble
above (LrgAirLayers  *layers,
       guint          room,
       gdouble        height)
{
	gdouble all = 0.0;
	gdouble up = 0.0;
	guint   i;

	for (i = 0; i < lrg_air_layers_get_n_layers (layers, room); i++)
	{
		LrgAirSample air;
		gdouble      low;
		gdouble      high;
		gdouble      volume;
		gdouble      kg;

		g_assert_true (lrg_air_layers_get_layer (layers, room, i, &air, &low, &high, &volume));
		kg = (gdouble) air.content[LRG_AIR_CARBON_DIOXIDE] * volume;
		all += kg;
		if (0.5 * (low + high) > height)
			up += kg;
	}
	return all > 0.0 ? up / all : 0.0;
}

static void
test_stirred (void)
{
	const gfloat  low[3] = { 2.0f, 0.3f, 2.0f };
	House         h;
	LrgAirSample  air;
	gdouble       share[3] = { 0.0, 0.0, 0.0 };
	guint         room;
	guint         turn;

	for (turn = 0; turn < 3; turn++)
	{
		g_autoptr(LrgAirFlow) flow = NULL;
		LrgAirLayers         *layers;

		make_house (&h, FALSE);
		lrg_air_grid_set_shape_enabled (h.grid, h.door, TRUE);
		look (&h);
		flow = lrg_air_flow_new (h.grid);
		lrg_air_flow_set_layered (flow, TRUE);
		layers = lrg_air_flow_get_layers (flow);
		if (turn == 2)
			g_object_set (layers, "stirring", 0.0, NULL);
		g_assert_true (lrg_air_flow_sample (flow, low, &air));
		room = air.room;
		/* two kilograms of carbon dioxide on the floor, left to settle */
		g_assert_cmpfloat (lrg_air_layers_release (layers, room, 0.2, LRG_AIR_CARBON_DIOXIDE, 2.0, 293.15), >, 1.9);
		walk (flow, 10.0, FALSE);
		if (turn == 0)
			g_assert_cmpfloat (above (layers, room, 1.5), <, 0.02);
		/* two minutes with somebody walking through it, or without */
		walk (flow, 120.0, turn > 0);
		share[turn] = above (layers, room, 1.5);
		clear_house (&h);
	}
	g_test_message ("of the carbon dioxide, above 1.5 m: %.4f with nobody there, %.4f with somebody walking, %.4f with"
	                " stirring off", share[0], share[1], share[2]);
	/* nobody there: it stays on the floor.  Somebody walking: it is stirred up */
	g_assert_cmpfloat (share[0], <, 0.05);
	g_assert_cmpfloat (share[1], >, 5.0 * share[0]);
	g_assert_cmpfloat (share[1], >, 0.1);
	/* and a game that wants none of it says so */
	near_share ("stirring off against nobody there", share[2], share[0], 0.05);
}

/* Diffusion is as slow as it is: without wind or anybody stirring, a layer of
 * carbon dioxide on the floor is still there after an hour.  Molecular
 * diffusion spreads it sqrt (2 D t) = 0.39 m in an hour. */
static void
test_slow (void)
{
	House   h;
	gdouble floor_first;
	gdouble floor_last;
	gdouble ceiling;
	guint   i;

	make_house (&h, FALSE);
	/* the door closed: a room of its own, still air */
	lrg_air_grid_set_shape_enabled (h.grid, h.door, TRUE);
	look (&h);
	start_air (&h);
	g_assert_cmpfloat (lrg_air_layers_release (h.layers, h.room[0], 0.3, LRG_AIR_CARBON_DIOXIDE, 2.0, 293.15), >, 1.9);
	/* ten seconds for the pool to find its own depth: what it displaced upward
	 * went up at once, as the pressure says */
	for (i = 0; i < 100; i++)
		step_house (&h, 0.1);
	floor_first = at_height (&h, h.room[0], 0.3, LRG_AIR_CARBON_DIOXIDE);
	/* and then an hour in steps of a tenth of a second */
	for (i = 0; i < 36000; i++)
		step_house (&h, 0.1);
	floor_last = at_height (&h, h.room[0], 0.3, LRG_AIR_CARBON_DIOXIDE);
	ceiling = at_height (&h, h.room[0], 2.7, LRG_AIR_CARBON_DIOXIDE);
	g_test_message ("after ten seconds %.5f kg/m3 at 0.3 m; an hour later %.5f there and %.6f at 2.7 m", floor_first, floor_last,
	                ceiling);
	/* molecular diffusion spreads it sqrt (2 D t) = 0.39 m in an hour, which is
	 * less than a layer: what lies on the floor is still there */
	g_assert_cmpfloat (floor_last, >, 0.8 * floor_first);
	g_assert_cmpfloat (ceiling, <, 0.02 * floor_last);
	clear_house (&h);
}

/* A flame at the height of a pilot light: methane under the ceiling burns and
 * the air at the floor is left alone. */
static void
test_ignite (void)
{
	House        h;
	LrgAirSample air;
	gdouble      before;
	gdouble      low;
	gdouble      high;
	guint        i;

	make_house (&h, FALSE);
	start_air (&h);
	/* enough methane for 10 % of the top layer: over the limit there, under it
	 * in the room as a whole */
	g_assert_cmpfloat (lrg_air_layers_release (h.layers, h.room[0], 2.8, LRG_AIR_METHANE, 0.55, 293.15), >, 0.54);
	for (i = 0; i < 100; i++)
		step_house (&h, 0.01);
	g_assert_true (lrg_air_gas_get_room (h.gas, h.room[0], &air));
	g_test_message ("the room as a whole: %.2f of the limit of flames", lrg_air_sample_get_flammability (&air, NULL));
	g_assert_cmpfloat (lrg_air_sample_get_flammability (&air, NULL), <, 1.0);
	g_assert_false (lrg_air_gas_ignite (h.gas, h.room[0]));
	g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 2.7, &air));
	g_test_message ("under the ceiling: %.2f of the limit", lrg_air_sample_get_flammability (&air, NULL));
	g_assert_cmpfloat (lrg_air_sample_get_flammability (&air, NULL), >, 1.0);

	/* a pilot light at the floor finds nothing */
	g_assert_false (lrg_air_layers_ignite (h.layers, h.room[0], 0.3));
	before = at_height (&h, h.room[0], 2.7, LRG_AIR_METHANE);
	g_assert_cmpfloat (before, >, 0.0);
	/* one under the ceiling catches */
	g_assert_true (lrg_air_layers_ignite (h.layers, h.room[0], 2.7));
	g_assert_true (lrg_air_layers_get_burning (h.layers, h.room[0], &low, &high));
	for (i = 0; i < 400; i++)
		step_house (&h, 0.01);
	g_test_message ("it burnt from %.2f to %.2f m; methane under the ceiling %.5f -> %.5f kg/m3", low, high, before,
	                at_height (&h, h.room[0], 2.7, LRG_AIR_METHANE));
	g_assert_cmpfloat (at_height (&h, h.room[0], 2.7, LRG_AIR_METHANE), <, 0.2 * before);
	g_assert_cmpfloat (low, >, 1.0);
	/* the air at the floor still has its oxygen, and it is warm up there */
	g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 0.3, &air));
	g_assert_cmpfloat (lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN), >, 0.2);
	g_assert_cmpfloat (air.temperature, <, 350.0f);
	g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 2.7, &air));
	g_assert_cmpfloat (air.temperature, >, 500.0f);
	clear_house (&h);
}

/* A fire on a floor: what it leaves goes up with its heat, so the air under the
 * ceiling is the foul one and the air at the fire the good one, which is why one
 * crawls out of a burning room.  13.1 MJ for a kg of oxygen (Huggett 1980), and
 * nothing burns below 13 % of it. */
static void
test_fire (void)
{
	House        h;
	LrgAirSample air;
	gdouble      given = 0.0;
	gdouble      low;
	gdouble      high;
	guint        i;

	make_house (&h, FALSE);
	lrg_air_grid_set_shape_enabled (h.grid, h.door, TRUE);
	look (&h);
	start_air (&h);
	/* 60 kW on the floor for two minutes, which is a chair burning */
	for (i = 0; i < 1200; i++)
	{
		given += lrg_air_layers_burn (h.layers, h.room[0], 0.2, 60e3 * 0.1, 0.02);
		step_house (&h, 0.1);
	}
	g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 0.2, &air));
	low = lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN);
	g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 2.8, &air));
	high = lrg_air_sample_get_fraction (&air, LRG_AIR_OXYGEN);
	g_test_message ("the fire gave %.2f MJ of 7.2; oxygen %.1f %% at the fire and %.1f %% under the ceiling", given / 1e6,
	                100.0 * low, 100.0 * high);
	g_assert_cmpfloat (low, >, high + 0.005);
	/* and in all it used what it burnt */
	{
		gdouble fresh = lrg_air_snapshot_find_room (h.snap, h.room[0])->volume;

		lrg_air_gas_get_outside (h.gas, &air);
		fresh *= air.content[LRG_AIR_OXYGEN];
		near_share ("kg of oxygen it used", fresh - in_room (&h, h.room[0], LRG_AIR_OXYGEN), given / 13.1e6, 0.05);
	}
	g_assert_cmpfloat (given, >, 1e6);
	/* and a fire in a room without layers at all is the gas's business */
	g_assert_cmpfloat (lrg_air_layers_burn (h.layers, 60000, 0.2, 1e3, 0.02), ==, 1e3);
	clear_house (&h);
}

/* The room of Steckler, Quintiere and Rinkinen, "Flow induced by fire in a
 * compartment", NBSIR 82-2520 (1982), table A-1: 2.8 x 2.8 x 2.18 m behind
 * insulation, a gas burner flush with the middle of its floor and a door 1.83 m
 * high.  What they measured after half an hour, and what stands here after five
 * minutes: the kg of air a second that come in by the door, where the flow turns
 * round, and how much hotter than outside the upper and the lower air are.  Their walls took some of the heat and
 * the flame shone some away; here all of it is in the air, so the upper layer has
 * to be a little hotter than theirs. */
typedef struct
{
	const gchar *name;
	guint        wide;                /* cells of 0.122 m of the door */
	gdouble      kilowatts;
	gdouble      flow;                /* kg/s */
	gdouble      neutral;             /* of the height of the door */
	gdouble      interface;           /* m */
	gdouble      upper;               /* K over what is outside */
	gdouble      lower;
} RoomFire;

static void
burn_a_room (const RoomFire *fire,
             gdouble         thickness)
{
	const gfloat              c = 0.122f;
	const gfloat              min[3] = { -8.0f * c, -8.0f * c, -8.0f * c };
	const gfloat              size[3] = { 48.0f * c, 40.0f * c, 40.0f * c };
	const gfloat              middle[3] = { 11.5f * c, 9.0f * c, 11.5f * c };
	const gfloat              side = 0.5f * (23.0f - (gfloat) fire->wide) - 0.5f * (gfloat) ((23u - fire->wide) % 2u);
	const gfloat              other = side + (gfloat) fire->wide;
	g_autoptr(LrgAirMaterial) wool = lrg_air_material_new_preset ("concrete");
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, c);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgAirGas)      gas = NULL;
	g_autoptr(LrgAirLayers)   layers = NULL;
	const gdouble             most = 1.05 * fire->kilowatts / (1.01 * fire->flow);
	LrgAirSample              air;
	gdouble                   hot[2] = { 0.0, 0.0 };
	gdouble                   part[2] = { 0.0, 0.0 };
	gdouble                   in = 0.0;
	gdouble                   out = 0.0;
	gdouble                   neutral = 0.0;
	gdouble                   before = 0.0;
	gdouble                   pressure = 0.0;
	gdouble                   height = 0.0;
	guint                     room;
	guint                     door = G_MAXUINT;
	guint                     i;

	material = lrg_air_grid_add_material (grid, wool);
	box (grid, -2 * c, -2 * c, -2 * c, 25 * c, 0.0f, 25 * c);
	box (grid, -2 * c, 18 * c, -2 * c, 25 * c, 20 * c, 25 * c);
	box (grid, -2 * c, 0.0f, -2 * c, 0.0f, 18 * c, 25 * c);
	box (grid, 0.0f, 0.0f, -2 * c, 25 * c, 18 * c, 0.0f);
	box (grid, 0.0f, 0.0f, 23 * c, 25 * c, 18 * c, 25 * c);
	box (grid, 23 * c, 0.0f, 0.0f, 25 * c, 18 * c, side * c);
	box (grid, 23 * c, 0.0f, other * c, 25 * c, 18 * c, 23 * c);
	box (grid, 23 * c, 15 * c, side * c, 25 * c, 18 * c, other * c);
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	room = lrg_air_snapshot_get_room_at (snap, middle);
	for (i = 0; i < lrg_air_snapshot_get_n_openings (snap); i++)
		if (lrg_air_snapshot_get_opening (snap, i)->room_a == room || lrg_air_snapshot_get_opening (snap, i)->room_b == room)
			door = i;
	g_assert_cmpuint (door, !=, G_MAXUINT);
	gas = lrg_air_gas_new (snap);
	g_object_set (gas, "wall-heat", FALSE, NULL);
	layers = lrg_air_layers_new (gas);
	g_object_set (layers, "thickness", thickness, NULL);
	lrg_air_layers_set_snapshot (layers, snap);
	for (i = 0; i < 3000; i++)
	{
		(void) lrg_air_layers_burn (layers, room, 0.02, fire->kilowatts * 100.0, 0.0);
		lrg_air_gas_step (gas, 0.1);
		lrg_air_layers_step (layers, 0.1);
	}
	g_assert_true (lrg_air_layers_get_flow (layers, door, &in, &out, &neutral));
	lrg_air_gas_get_outside (gas, &air);
	for (i = 0; i < lrg_air_layers_get_n_layers (layers, room); i++)
	{
		LrgAirSample here;
		gdouble      low;
		gdouble      high;
		gdouble      volume;
		guint        k;

		g_assert_true (lrg_air_layers_get_layer (layers, room, i, &here, &low, &high, &volume));
		g_test_message ("%s: %.2f to %.2f m: %.1f K", fire->name, low, high, (gdouble) here.temperature - (gdouble) air.temperature);
		/* nowhere is a layer hotter than the one above it, but for the last bit
		 * under the ceiling that the plume may not reach */
		g_assert_cmpfloat (here.temperature, >, before - 0.03 * fire->upper);
		/* and the pressure is the weight of the air above, not a wind of its own */
		if (i > 0)
			g_assert_cmpfloat (fabs (pressure - here.pressure - 9.81 * here.density * (0.5 * (low + high) - height)), <, 2.0);
		pressure = here.pressure;
		height = 0.5 * (low + high);
		before = here.temperature;
		k = 0.5 * (low + high) > fire->interface ? 1u : 0u;
		hot[k] += volume * ((gdouble) here.temperature - (gdouble) air.temperature);
		part[k] += volume;
	}
	in = MIN (in, out);
	neutral /= 1.83;
	hot[0] /= part[0];
	hot[1] /= part[1];
	g_test_message ("%s: %.3f kg/s (%.3f), neutral %.3f (%.3f), above %.0f K (%.0f), below %.0f K (%.0f)", fire->name, in,
	                fire->flow, neutral, fire->neutral, hot[1], fire->upper, hot[0], fire->lower);
	/* two thick layers are coarser than nine thin ones */
	g_assert_cmpfloat (fabs (in - fire->flow), <, (thickness < 0.3 ? 0.12 : 0.2) * fire->flow);
	/* between what they measured and what there would be with nothing lost, which
	 * is Q / (m cp) */
	g_assert_cmpfloat (hot[1], >, 0.9 * fire->upper);
	g_assert_cmpfloat (hot[1], <, most);
	g_assert_cmpfloat (hot[0], <, 0.45 * hot[1]);
	if (thickness > 0.3)
		return;
	physics_check ("layers", physics_words ("Room fire of %s: air through the door", fire->name), "Steckler 1982, NBSIR 82-2520",
	               "kg/s", fire->flow, in, 0.12 * fire->flow);
	physics_check ("layers", physics_words ("Room fire of %s: upper air over the outside", fire->name),
	               "Steckler 1982, NBSIR 82-2520", "K", fire->upper, hot[1], most - fire->upper);
	g_assert_cmpfloat (fabs (neutral - fire->neutral), <, 0.12);
}

static void
test_room_fires (void)
{
	static const RoomFire fires[] = {
		{ "62.9 kW, door of 0.74 m", 6, 62.9, 0.563, 0.562, 0.97, 100.0, 19.0 },
		{ "31.6 kW, door of 0.74 m", 6, 31.6, 0.446, 0.569, 0.97, 57.0, 12.0 },
		{ "158 kW, door of 0.74 m", 6, 158.0, 0.688, 0.535, 0.91, 207.0, 45.0 },
		{ "62.9 kW, door of 0.24 m", 2, 62.9, 0.251, 0.499, 0.57, 164.0, 46.0 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (fires); i++)
	{
		burn_a_room (&fires[i], 0.25);
		burn_a_room (&fires[i], 0.6);
	}
}

/* What comes in goes where it belongs by itself, not in the mean of all that comes
 * in: a heater beside a leak of propane does not have its heat lie on the floor
 * with the propane, exhaust that is hot rises though it is carbon dioxide, and a
 * hot ceiling that gives its heat to the walls does not have the cool air by the
 * floor pay for it. */
static void
test_together (void)
{
	static const gfloat low[3] = { 1.0f, 0.2f, 1.0f };
	static const gfloat other[3] = { 3.0f, 0.3f, 3.0f };
	static const gfloat waist[3] = { 2.0f, 1.0f, 2.0f };
	static const gfloat high[3] = { 1.0f, 2.7f, 2.0f };
	guint               turn;

	for (turn = 0; turn < 5; turn++)
	{
		House        h;
		LrgAirSample floor;
		LrgAirSample ceiling;
		gdouble      first;
		guint        i;

		make_house (&h, FALSE);
		lrg_air_grid_set_shape_enabled (h.grid, h.door, TRUE);
		look (&h);
		start_air (&h);
		g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 0.2, &floor));
		first = floor.temperature;
		if (turn == 0)
		{
			(void) lrg_air_gas_add_source (h.gas, low, LRG_AIR_PROPANE, 0.005, first, 0.0);
			(void) lrg_air_gas_add_source (h.gas, other, LRG_AIR_NITROGEN, 0.0, first, 5000.0);
		}
		else if (turn == 1)
			(void) lrg_air_gas_add_source (h.gas, waist, LRG_AIR_CARBON_DIOXIDE, 0.005, 900.0, 0.0);
		else if (turn == 4)
			/* an air conditioner on the wall */
			(void) lrg_air_gas_add_source (h.gas, high, LRG_AIR_NITROGEN, 0.0, first, -2000.0);
		else if (turn == 3)
		{
			/* what a charge leaves on the floor of a room */
			lrg_air_layers_heat (h.layers, h.room[0], 0.3, 2e6);
			(void) lrg_air_layers_release (h.layers, h.room[0], 0.3, LRG_AIR_SOOT, 0.05, first);
		}
		else
		{
			g_object_set (h.gas, "wall-heat", TRUE, NULL);
			(void) lrg_air_gas_add_source (h.gas, other, LRG_AIR_NITROGEN, 0.0, first, 40000.0);
		}
		for (i = 0; i < 3600; i++)
			step_house (&h, 1.0 / 60.0);
		g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 0.2, &floor));
		g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 2.8, &ceiling));
		g_test_message ("%s: %+.1f K at the floor, %+.1f K under the ceiling; propane %.4f and %.4f, carbon dioxide %.4f and %.4f",
		                turn == 0 ? "a heater and a leak" : turn == 1 ? "hot exhaust" : turn == 2 ? "a fire between walls" : turn == 3 ? "a charge" : "cold",
		                (gdouble) floor.temperature - first, (gdouble) ceiling.temperature - first,
		                (gdouble) floor.content[LRG_AIR_PROPANE], (gdouble) ceiling.content[LRG_AIR_PROPANE],
		                (gdouble) floor.content[LRG_AIR_CARBON_DIOXIDE], (gdouble) ceiling.content[LRG_AIR_CARBON_DIOXIDE]);
		g_assert_cmpfloat (ceiling.temperature, >, floor.temperature + 1.0f);
		if (turn < 4)
			g_assert_cmpfloat (floor.temperature, >, first - 0.5);
		if (turn == 0)
			g_assert_cmpfloat (floor.content[LRG_AIR_PROPANE], >, 5.0f * ceiling.content[LRG_AIR_PROPANE]);
		if (turn == 3)
			g_assert_cmpfloat (ceiling.content[LRG_AIR_SOOT], >, 2.0f * floor.content[LRG_AIR_SOOT]);
		if (turn == 1)
			g_assert_cmpfloat (ceiling.content[LRG_AIR_CARBON_DIOXIDE], >, 1.5f * floor.content[LRG_AIR_CARBON_DIOXIDE]);
		clear_house (&h);
	}
}

/* A large level has cells of a quarter of a metre and more, and its layers may be
 * thinner than two of them: every layer has the room it has all the same, and air
 * that nothing touches stays as it is. */
static void
test_coarse_cells (void)
{
	static const gdouble thick[3] = { 0.25, 0.3, 0.4 };
	const gfloat         min[3] = { -1.0f, -1.0f, -1.0f };
	const gfloat         size[3] = { 6.0f, 5.0f, 6.0f };
	guint                k;

	for (k = 0; k < G_N_ELEMENTS (thick); k++)
	{
		g_autoptr(LrgAirMaterial) concrete = lrg_air_material_new_preset ("concrete");
		g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.5f);
		g_autoptr(LrgAirSnapshot) snap = NULL;
		g_autoptr(LrgAirGas)      gas = NULL;
		g_autoptr(LrgAirLayers)   layers = NULL;
		guint                     room;
		guint                     i;

		material = lrg_air_grid_add_material (grid, concrete);
		box (grid, -0.5f, -0.5f, -0.5f, 4.5f, 0.0f, 4.5f);
		box (grid, -0.5f, 3.0f, -0.5f, 4.5f, 3.5f, 4.5f);
		box (grid, -0.5f, 0.0f, -0.5f, 0.0f, 3.0f, 4.5f);
		box (grid, 4.0f, 0.0f, -0.5f, 4.5f, 3.0f, 4.5f);
		box (grid, 0.0f, 0.0f, -0.5f, 4.0f, 3.0f, 0.0f);
		box (grid, 0.0f, 0.0f, 4.0f, 4.0f, 3.0f, 4.5f);
		while (lrg_air_grid_update (grid))
			;
		snap = lrg_air_grid_ref_snapshot (grid);
		room = lrg_air_snapshot_get_room_at (snap, at_a);
		gas = lrg_air_gas_new (snap);
		layers = lrg_air_layers_new (gas);
		g_object_set (layers, "thickness", thick[k], NULL);
		lrg_air_layers_set_snapshot (layers, snap);
		for (i = 0; i < 120; i++)
		{
			lrg_air_gas_step (gas, 1.0 / 60.0);
			lrg_air_layers_step (layers, 1.0 / 60.0);
		}
		g_assert_cmpuint (lrg_air_layers_get_n_layers (layers, room), >=, 8);
		for (i = 0; i < lrg_air_layers_get_n_layers (layers, room); i++)
		{
			LrgAirSample air;
			gdouble      low;
			gdouble      high;
			gdouble      volume;

			g_assert_true (lrg_air_layers_get_layer (layers, room, i, &air, &low, &high, &volume));
			g_assert_cmpfloat (fabs (volume - 16.0 * (high - low)), <, 0.02 * volume);
			g_assert_cmpfloat (fabs ((gdouble) air.temperature - 293.15), <, 0.5);
			g_assert_cmpfloat (fabs (air.pressure - 101325.0), <, 100.0);
		}
	}
}

/* A duct that draws from the floor of the cellar and blows out above the roof
 * takes the propane that lies there, and one from under its ceiling does not. */
static void
test_duct (void)
{
	const gfloat out[3] = { 2.0f, 4.5f, 6.5f };
	gdouble      left[2];
	guint        turn;

	for (turn = 0; turn < 2; turn++)
	{
		const gfloat from[3] = { 1.0f, turn == 0 ? -2.6f : -0.4f, 1.0f };
		House        h;
		guint        i;

		make_house (&h, TRUE);
		start_air (&h);
		g_assert_cmpfloat (lrg_air_layers_release (h.layers, h.cellar, -2.6, LRG_AIR_PROPANE, 0.5, 293.15), >, 0.49);
		g_assert_cmpuint (lrg_air_gas_add_fan (h.gas, from, out, 0.05, 200.0), !=, 0);
		for (i = 0; i < 60 * 120; i++)
			step_house (&h, 1.0 / 60.0);
		left[turn] = in_room (&h, h.cellar, LRG_AIR_PROPANE);
		clear_house (&h);
	}
	g_test_message ("propane left of 0.5 kg: %.4f kg with the duct at the floor, %.4f kg with it under the ceiling", left[0], left[1]);
	/* of an even room of 40 m3 it would be 0.5 exp (-6 / 40) */
	g_assert_cmpfloat (left[0], <, 0.8 * 0.43);
	g_assert_cmpfloat (left[1], >, 0.48);
}

/* Mass and energy stay what they are: odd frame times, a cellar, doors and
 * stairwells that open and close, gas that comes in and out. */
static void
test_conservation (void)
{
	House            h;
	g_autoptr(GRand) rand = g_rand_new_with_seed (7);
	gdouble          before[LRG_AIR_N_SPECIES];
	gdouble          after[LRG_AIR_N_SPECIES];
	gdouble          energy;
	gdouble          now;
	gdouble          over_mass;
	gdouble          over_energy;
	guint            i;
	guint            s;

	make_house (&h, TRUE);
	start_air (&h);
	(void) lrg_air_layers_release (h.layers, h.room[0], 0.2, LRG_AIR_PROPANE, 1.0, 288.0);
	(void) lrg_air_layers_release (h.layers, h.cellar, -2.5, LRG_AIR_CARBON_DIOXIDE, 0.5, 290.0);
	(void) lrg_air_layers_release (h.layers, h.room[1], 2.9, LRG_AIR_METHANE, 0.2, 300.0);
	lrg_air_layers_get_total (h.layers, before, &energy);
	for (i = 0; i < 2000; i++)
	{
		if (i % 200 == 0)
		{
			lrg_air_grid_set_shape_enabled (h.grid, h.door, g_rand_boolean (rand));
			lrg_air_grid_set_shape_enabled (h.grid, h.stairs, g_rand_boolean (rand));
			look (&h);
		}
		if (i % 7 == 0)
			lrg_air_layers_stir (h.layers, h.room[0], 0.01);
		step_house (&h, g_rand_double_range (rand, 1e-3, 0.5));
	}
	lrg_air_layers_get_total (h.layers, after, &now);
	lrg_air_layers_get_handover (h.layers, &over_mass, &over_energy);
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
	{
		g_test_message ("species %u: %.9g -> %.9g kg", s, before[s], after[s]);
		g_assert_cmpfloat (fabs (after[s] - before[s]), <=, 1e-9 * MAX (before[s], 1.0));
	}
	g_test_message ("energy %.9g -> %.9g (%.3g of it), handover %.4g kg and %.4g J", energy, now, fabs (now / energy - 1.0),
	                over_mass, over_energy);
	g_assert_cmpfloat (fabs (now / energy - 1.0), <, 1e-9);
	clear_house (&h);
}

static gdouble storm;

static gdouble
storm_wind (const gfloat *point,
            const gfloat *normal,
            gpointer      user_data)
{
	return normal[0] < 0.0f ? storm : -0.6 * storm;
}

/* A hall of 12 x 6 x 20 m with a gate of 4 x 4 m at each end: what comes in from
 * outside is as much as the gas says, for the outside does not run out.  With layers
 * the pressure is that without them, whatever the step is, and mass and energy
 * stay. */
static void
test_from_outside (void)
{
	const gfloat              min[3] = { -3.0f, -1.0f, -2.0f };
	const gfloat              size[3] = { 26.0f, 10.0f, 16.0f };
	const gfloat              middle[3] = { 10.0f, 3.0f, 6.0f };
	static const gdouble      winds[] = { 0.0, 60.0, 250.0 };       /* 0: half empty instead */
	static const gdouble      steps[] = { 1.0 / 60.0, 0.1 };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirMaterial) concrete = lrg_air_material_new_preset ("concrete");
	g_autoptr(LrgAirSnapshot) snap = NULL;
	guint                     room;
	guint                     i;
	guint                     k;

	material = lrg_air_grid_add_material (grid, concrete);
	box (grid, -0.5f, -0.5f, -0.5f, 20.5f, 0.0f, 12.5f);
	box (grid, -0.5f, 6.0f, -0.5f, 20.5f, 6.5f, 12.5f);
	box (grid, -0.5f, 0.0f, -0.5f, 20.5f, 6.0f, 0.0f);
	box (grid, -0.5f, 0.0f, 12.0f, 20.5f, 6.0f, 12.5f);
	for (i = 0; i < 2; i++)
	{
		const gfloat x = i == 0 ? -0.5f : 20.0f;

		box (grid, x, 0.0f, 0.0f, x + 0.5f, 6.0f, 4.0f);
		box (grid, x, 0.0f, 8.0f, x + 0.5f, 6.0f, 12.0f);
		box (grid, x, 4.0f, 4.0f, x + 0.5f, 6.0f, 8.0f);
	}
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	room = lrg_air_snapshot_get_room_at (snap, middle);
	g_assert_false (lrg_air_snapshot_find_room (snap, room)->outside);

	for (i = 0; i < G_N_ELEMENTS (winds); i++)
		for (k = 0; k < G_N_ELEMENTS (steps); k++)
		{
			g_autoptr(LrgAirGas)    plain = lrg_air_gas_new (snap);
			g_autoptr(LrgAirGas)    gas = lrg_air_gas_new (snap);
			g_autoptr(LrgAirLayers) layers = NULL;
			LrgAirSample            a;
			LrgAirSample            b;
			gdouble                 before[LRG_AIR_N_SPECIES];
			gdouble                 after[LRG_AIR_N_SPECIES];
			gdouble                 energy;
			gdouble                 now;
			gdouble                 t;
			gdouble                 apart = 0.0;
			guint                   s;

			storm = winds[i];
			g_object_set (plain, "wall-heat", FALSE, NULL);
			g_object_set (gas, "wall-heat", FALSE, NULL);
			lrg_air_gas_set_wind_func (plain, storm_wind, NULL, NULL);
			lrg_air_gas_set_wind_func (gas, storm_wind, NULL, NULL);
			if (storm <= 0.0)
			{
				lrg_air_sample_init_standard (&a, 50000.0, 293.15, 0.0);
				lrg_air_gas_fill (plain, room, &a);
				lrg_air_gas_fill (gas, room, &a);
			}
			layers = lrg_air_layers_new (gas);
			lrg_air_layers_set_snapshot (layers, snap);
			lrg_air_layers_get_total (layers, before, &energy);
			for (t = 0.0; t < 5.0; t += steps[k])
			{
				lrg_air_gas_step (plain, steps[k]);
				lrg_air_gas_step (gas, steps[k]);
				lrg_air_layers_step (layers, steps[k]);
				lrg_air_gas_get_room (plain, room, &a);
				lrg_air_gas_get_room (gas, room, &b);
				apart = MAX (apart, fabs (a.pressure - b.pressure));
			}
			lrg_air_layers_get_total (layers, after, &now);
			g_test_message ("%s %.0f Pa, steps of %.4f s: %.1f Pa apart at most, %.1f at the end", storm > 0.0 ? "wind" : "half empty,", storm,
			                steps[k], apart, fabs (a.pressure - b.pressure));
			g_assert_cmpfloat (fabs (a.pressure - b.pressure), <, 15.0);
			/* an implosion takes a fifth of a second; it was one and a half */
			g_assert_cmpfloat (apart, <, storm > 0.0 ? 30.0 : 5000.0);
			for (s = 0; s < LRG_AIR_N_SPECIES; s++)
				g_assert_cmpfloat (fabs (after[s] - before[s]), <=, 1e-9 * MAX (before[s], 1.0));
			g_assert_cmpfloat (fabs (now / energy - 1.0), <, 1e-9);
		}
}

/* What the wind and a heater make of a room of 3 x 3 x 6 m with a gate of 2 x 2 m at
 * each end, in @seconds of steps of @dt: the pascal and kelvin more than outside, and
 * the kelvin under the ceiling. */
static void
blow_through (LrgAirSnapshot *snap,
              guint           room,
              gdouble         watts,
              gdouble         seconds,
              gdouble         dt,
              gdouble        *out_pressure,
              gdouble        *out_warmer,
              gdouble        *out_top)
{
	g_autoptr(LrgAirGas)    gas = lrg_air_gas_new (snap);
	g_autoptr(LrgAirLayers) layers = NULL;
	LrgAirSample            air;
	LrgAirSample            outside;
	LrgAirSample            top;
	gdouble                 before[LRG_AIR_N_SPECIES];
	gdouble                 after[LRG_AIR_N_SPECIES];
	gdouble                 energy;
	gdouble                 now;
	gdouble                 given = 0.0;
	const guint             n = (guint) (seconds / dt + 0.5);
	guint                   i;
	guint                   s;

	g_object_set (gas, "wall-heat", FALSE, NULL);
	lrg_air_gas_set_wind_func (gas, storm_wind, NULL, NULL);
	layers = lrg_air_layers_new (gas);
	lrg_air_layers_set_snapshot (layers, snap);
	lrg_air_layers_get_total (layers, before, &energy);
	for (i = 0; i < n; i++)
	{
		if (watts > 0.0)
			lrg_air_layers_heat (layers, room, 0.3, watts * dt);
		given += watts * dt;
		lrg_air_gas_step (gas, dt);
		lrg_air_layers_step (layers, dt);
	}
	lrg_air_layers_get_total (layers, after, &now);
	lrg_air_gas_get_room (gas, room, &air);
	lrg_air_gas_get_outside (gas, &outside);
	lrg_air_layers_get_layer (layers, room, lrg_air_layers_get_n_layers (layers, room) - 1u, &top, NULL, NULL, NULL);
	*out_pressure = air.pressure - outside.pressure;
	*out_warmer = air.temperature - outside.temperature;
	*out_top = top.temperature - outside.temperature;
	g_test_message ("wind %.0f Pa, %.0f W, steps of %.4f s: %.2f Pa and %.3f K more than outside, %.3f K under the ceiling",
	                storm, watts, dt, *out_pressure, *out_warmer, *out_top);
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		g_assert_cmpfloat (fabs (after[s] - before[s]), <=, 1e-9 * MAX (before[s], 1.0));
	g_assert_cmpfloat (fabs (now / (energy + given) - 1.0), <, 1e-9);
}

/* Wind changes the air of a small room several times a second.  That warms nothing,
 * and a step of a minute ends where 3600 small ones do. */
static void
test_draught (void)
{
	const gfloat              min[3] = { -3.0f, -1.5f, -2.0f };
	const gfloat              size[3] = { 12.0f, 7.0f, 7.0f };
	const gfloat              middle[3] = { 3.0f, 1.5f, 1.5f };
	static const gdouble      steps[] = { 1.0 / 60.0, 0.1, 1.0, 10.0, 60.0 };
	static const gdouble      winds[] = { 0.0, 60.0, 400.0 };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirMaterial) concrete = lrg_air_material_new_preset ("concrete");
	g_autoptr(LrgAirSnapshot) snap = NULL;
	guint                     room;
	guint                     i;
	guint                     k;

	material = lrg_air_grid_add_material (grid, concrete);
	box (grid, -0.5f, -0.5f, -0.5f, 6.5f, 0.0f, 3.5f);
	box (grid, -0.5f, 3.0f, -0.5f, 6.5f, 3.5f, 3.5f);
	box (grid, -0.5f, 0.0f, -0.5f, 6.5f, 3.0f, 0.0f);
	box (grid, -0.5f, 0.0f, 3.0f, 6.5f, 3.0f, 3.5f);
	for (i = 0; i < 2; i++)
	{
		const gfloat x = i == 0 ? -0.5f : 6.0f;

		box (grid, x, 0.0f, 0.0f, x + 0.5f, 3.0f, 0.5f);
		box (grid, x, 0.0f, 2.5f, x + 0.5f, 3.0f, 3.0f);
		box (grid, x, 2.0f, 0.5f, x + 0.5f, 3.0f, 2.5f);
	}
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	room = lrg_air_snapshot_get_room_at (snap, middle);
	g_assert_false (lrg_air_snapshot_find_room (snap, room)->outside);

	for (i = 0; i < G_N_ELEMENTS (winds); i++)
	{
		gdouble small = 0.0;
		gdouble warm = 0.0;
		gdouble hot = 0.0;

		storm = winds[i];
		for (k = 0; k < G_N_ELEMENTS (steps); k++)
		{
			gdouble pressure;
			gdouble warmer;
			gdouble top;

			/* nothing warms it: 2 K at 60 steps a second, 13 K and more with longer ones */
			blow_through (snap, room, 0.0, 60.0, steps[k], &pressure, &warmer, &top);
			if (k == 0)
				small = pressure;
			g_assert_cmpfloat (fabs (warmer), <, 0.05);
			g_assert_cmpfloat (fabs (top), <, 0.1);
			g_assert_cmpfloat (fabs (pressure - small), <, 3.0);

			/* a heater of 20 kW for ten minutes, at every step the same */
			if (steps[k] < 0.05)
				continue;
			blow_through (snap, room, 20000.0, 600.0, steps[k], &pressure, &warmer, &top);
			if (warm == 0.0)
			{
				warm = warmer;
				hot = top;
			}
			g_assert_cmpfloat (fabs (warmer / warm - 1.0), <, 0.04);
			g_assert_cmpfloat (fabs (top / hot - 1.0), <, 0.04);
		}
	}
	/* an hour in a storm ends, and as the gas has it */
	{
		gdouble pressure;
		gdouble warmer;
		gdouble top;

		blow_through (snap, room, 0.0, 7200.0, 3600.0, &pressure, &warmer, &top);
		g_assert_cmpfloat (fabs (warmer), <, 0.05);
		g_assert_cmpfloat (fabs (pressure), <, 200.0);
	}
}

/* A step that the gas takes in many parts moves what all of them moved, not the
 * last part times all of the time. */
static void
test_long_steps (void)
{
	House        h;
	LrgAirSample air;
	guint        i;

	make_house (&h, TRUE);
	start_air (&h);
	lrg_air_layers_heat (h.layers, h.room[0], 1.0, 2e8);
	for (i = 0; i < 100; i++)
		step_house (&h, i < 50 ? 1.0 : 30.0);
	for (i = 0; i < 3; i++)
	{
		lrg_air_gas_get_room (h.gas, i == 2 ? h.cellar : h.room[i], &air);
		g_test_message ("room %u: %.0f Pa, %.1f K", i, air.pressure, (gdouble) air.temperature);
		g_assert_cmpfloat (fabs (air.pressure - 101325.0), <, 2000.0);
	}
	clear_house (&h);
}

/* Numbers that are none, heights that are nowhere, rooms that do not exist, a
 * place without a grid at all, and steps of every length. */
static void
test_numbers (void)
{
	static const gdouble nonsense[] = { (gdouble) NAN, (gdouble) INFINITY, (gdouble) -INFINITY, 1e30, -1e30 };
	House                h;
	g_autoptr(LrgAirGas) alone = lrg_air_gas_new (NULL);
	LrgAirSample         air;
	gdouble              mass[LRG_AIR_N_SPECIES];
	gdouble              before[LRG_AIR_N_SPECIES];
	gdouble              energy;
	gdouble              was;
	GLogLevelFlags       fatal;
	guint                i;
	guint                s;

	/* no place and no rooms: everything answers and nothing breaks */
	{
		g_autoptr(LrgAirLayers) empty = lrg_air_layers_new (alone);
		const gfloat            point[3] = { 0.0f, 1.0f, 0.0f };

		lrg_air_layers_set_snapshot (empty, NULL);
		lrg_air_layers_step (empty, 1.0 / 60.0);
		g_assert_cmpuint (lrg_air_layers_get_n_layers (empty, 1), ==, 0);
		g_assert_false (lrg_air_layers_get_layer (empty, 1, 0, &air, NULL, NULL, NULL));
		g_assert_false (lrg_air_layers_get_at (empty, 1, 1.0, &air));
		g_assert_false (lrg_air_layers_sample (empty, point, &air));
		g_assert_false (lrg_air_layers_ignite (empty, 1, 1.0));
		g_assert_false (lrg_air_layers_get_burning (empty, 1, NULL, NULL));
		g_assert_cmpfloat (lrg_air_layers_release (empty, 1, 1.0, LRG_AIR_PROPANE, 1.0, 290.0), ==, 0.0);
		lrg_air_layers_stir (empty, 0, 1.0);
		lrg_air_layers_get_total (empty, mass, &energy);
		g_assert_cmpfloat (energy, ==, 0.0);
	}

	/* one that a script made by its type has a gas of its own */
	{
		g_autoptr(LrgAirLayers) bare = g_object_new (LRG_TYPE_AIR_LAYERS, NULL);
		g_autoptr(LrgAirLayers) given = g_object_new (LRG_TYPE_AIR_LAYERS, "gas", alone, NULL);
		g_autoptr(LrgAirGas)    has = NULL;

		g_assert_nonnull (lrg_air_layers_get_gas (bare));
		lrg_air_layers_set_snapshot (bare, NULL);
		lrg_air_layers_step (bare, 1.0 / 60.0);
		g_object_get (given, "gas", &has, NULL);
		g_assert_true (has == alone);
	}

	make_house (&h, TRUE);
	start_air (&h);
	lrg_air_layers_get_total (h.layers, before, &was);
	/* nonsense is refused with a warning, which is not the end of the world */
	fatal = g_log_set_always_fatal (G_LOG_LEVEL_ERROR);
	for (i = 0; i < G_N_ELEMENTS (nonsense); i++)
	{
		const gfloat point[3] = { (gfloat) nonsense[i], (gfloat) nonsense[i], (gfloat) nonsense[i] };

		g_assert_cmpfloat (lrg_air_layers_release (h.layers, h.room[0], nonsense[i], LRG_AIR_PROPANE, 1e-6, 290.0), >=, 0.0);
		(void) lrg_air_layers_get_at (h.layers, h.room[0], nonsense[i], &air);
		(void) lrg_air_layers_sample (h.layers, point, &air);
		(void) lrg_air_layers_ignite (h.layers, h.room[0], nonsense[i]);
		lrg_air_layers_stir (h.layers, h.room[0], 0.0);
	}
	g_log_set_always_fatal (fatal);
	/* a room that is not there, and the outside */
	g_assert_false (lrg_air_layers_get_at (h.layers, 60000, 1.0, &air));
	g_assert_false (lrg_air_layers_get_at (h.layers, 0, 1.0, &air));
	g_assert_cmpfloat (lrg_air_layers_release (h.layers, 60000, 1.0, LRG_AIR_PROPANE, 1.0, 290.0), ==, 0.0);
	/* steps from a microsecond to half a minute */
	for (i = 0; i < 40; i++)
		step_house (&h, i % 4 == 0 ? 1e-6 : i % 4 == 1 ? 1.0 / 60.0 : i % 4 == 2 ? 0.5 : 30.0);
	lrg_air_layers_get_total (h.layers, mass, &energy);
	for (s = 0; s < LRG_AIR_N_SPECIES; s++)
		g_assert_true (isfinite (mass[s]) && mass[s] >= 0.0);
	g_assert_true (isfinite (energy) && energy > 0.0);
	g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 1.5, &air));
	g_assert_true (isfinite (air.pressure) && air.pressure > 1000.0);
	g_assert_true (isfinite (air.temperature) && air.temperature > 100.0f);
	clear_house (&h);
}

/* Breathing at the height of the head: a pit full of carbon dioxide is good
 * air for somebody standing beside it and not for a child in it.  The numbers
 * of the doses are Purser's (SFPE Handbook). */
static void
test_breathing (void)
{
	House        h;
	LrgAirSample air;
	LrgAirBreath breath;
	gdouble      kmol = 101325.0 / (8314.462618 * 293.15);
	guint        i;

	/* what the formulas say, before any level is in the way */
	lrg_air_sample_init_standard (&air, 101325.0, 293.15, 0.0);
	lrg_air_breath_measure (&air, &breath);
	near_share ("oxygen of ordinary air", breath.oxygen, 0.2095, 0.002);
	physics_check ("layers", "Oxygen at sea level", "partial pressure", "kPa",
	               21.2,
	               breath.oxygen_pressure / 1000.0, 0.2);
	near_share ("narcosis up here", breath.narcosis, 1.0, 0.01);
	g_assert_true (breath.good);
	g_assert_cmpfloat (breath.dose * 3600.0, <, 0.01);

	/* 2000 ppm of carbon monoxide: a dose in a quarter of an hour */
	air.content[LRG_AIR_CARBON_MONOXIDE] = (gfloat) (kmol * 2e-3 * 28.010);
	air.density += air.content[LRG_AIR_CARBON_MONOXIDE];
	lrg_air_breath_measure (&air, &breath);
	/* 3.317e-5 C^1.036 RMV / D a minute, with RMV 25 l/min and D 30 %: 0.0728,
	 * so 13.7 minutes; here 4 % faster, for Purser's own formula has somebody
	 * breathing 1.04 times as hard in air that holds no carbon dioxide to speak
	 * of */
	physics_check ("layers", "Carbon monoxide of 2000 ppm, a dose in", "Purser, SFPE Handbook", "min",
	               13.74,
	               1.0 / (breath.dose * 60.0), 1.0);
	g_assert_false (breath.good);

	/* 5 % of carbon dioxide: one breathes 2.7 times as deeply */
	lrg_air_sample_init_standard (&air, 101325.0 * 0.95, 293.15, 0.0);
	air.content[LRG_AIR_CARBON_DIOXIDE] = (gfloat) (kmol * 0.05 * 44.010);
	air.density += air.content[LRG_AIR_CARBON_DIOXIDE];
	air.pressure = 101325.0;
	lrg_air_breath_measure (&air, &breath);
	near_share ("carbon dioxide of it", breath.carbon_dioxide, 0.05, 0.01);
	physics_check ("layers", "How much harder one breathes at 5 % of carbon dioxide", "Purser, SFPE Handbook", "x",
	               exp (0.1903 * 5.0 + 2.0004) / 7.1,
	               breath.breathing, 0.02);

	/* and in a level: carbon dioxide let out in the cellar */
	make_house (&h, TRUE);
	start_air (&h);
	(void) lrg_air_layers_release (h.layers, h.cellar, -2.6, LRG_AIR_CARBON_DIOXIDE, 20.0, 293.15);
	for (i = 0; i < 600; i++)
		step_house (&h, 0.1);
	g_assert_true (lrg_air_layers_get_at (h.layers, h.cellar, -2.4, &air));
	lrg_air_breath_measure (&air, &breath);
	g_test_message ("by the floor of the cellar: %.1f %% of carbon dioxide, %.1f %% of oxygen, a dose in %.1f min, good %d",
	                100.0 * (gdouble) breath.carbon_dioxide, 100.0 * (gdouble) breath.oxygen, 1.0 / (breath.dose * 60.0),
	                breath.good);
	g_assert_false (breath.good);
	g_assert_cmpfloat (breath.carbon_dioxide, >, 0.03f);
	/* a head at 1.7 m on the ground floor is in good air */
	g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 1.7, &air));
	lrg_air_breath_measure (&air, &breath);
	g_test_message ("at the height of a head upstairs: %.2f %% of carbon dioxide, good %d",
	                100.0 * (gdouble) breath.carbon_dioxide, breath.good);
	g_assert_true (breath.good);
	clear_house (&h);
}

/* Through LrgAirFlow, which is how a level has it: every answer is that of the
 * height it is asked at, and the speed of sound with it. */
static void
test_level (void)
{
	House                  h;
	g_autoptr(LrgAirFlow)  flow = NULL;
	LrgAirLayers          *layers;
	const gfloat           low[3] = { 2.0f, 0.3f, 2.0f };
	const gfloat           high[3] = { 2.0f, 2.7f, 2.0f };
	LrgAirSample           air;
	LrgAirBreath           breath;
	gdouble                sound[2];
	guint                  room;
	guint                  i;

	make_house (&h, FALSE);
	lrg_air_grid_set_shape_enabled (h.grid, h.door, TRUE);
	look (&h);
	flow = lrg_air_flow_new (h.grid);
	g_assert_null (lrg_air_flow_get_layers (flow));
	lrg_air_flow_set_layered (flow, TRUE);
	layers = lrg_air_flow_get_layers (flow);
	g_assert_nonnull (layers);
	g_object_set (layers, "thickness", 0.5, NULL);
	{
		g_autoptr(LrgAirSnapshot) snap = lrg_air_grid_ref_snapshot (h.grid);

		lrg_air_layers_set_snapshot (layers, snap);
	}
	g_assert_true (lrg_air_flow_sample (flow, low, &air));
	room = air.room;
	g_assert_cmpuint (room, !=, 0);
	g_assert_cmpuint (lrg_air_layers_get_n_layers (layers, room), ==, 6);
	/* helium under the ceiling and carbon dioxide on the floor */
	g_assert_cmpfloat (lrg_air_layers_release (layers, room, 2.8, LRG_AIR_HELIUM, 0.3, 293.15), >, 0.29);
	g_assert_cmpfloat (lrg_air_layers_release (layers, room, 0.2, LRG_AIR_CARBON_DIOXIDE, 3.0, 293.15), >, 2.9);
	for (i = 0; i < 600; i++)
		lrg_air_flow_step (flow, 1.0 / 60.0);
	g_assert_true (lrg_air_flow_sample (flow, low, &air));
	sound[0] = lrg_air_sample_get_speed_of_sound (&air);
	lrg_air_breath_measure (&air, &breath);
	g_assert_cmpfloat (air.content[LRG_AIR_CARBON_DIOXIDE], >, 0.02f);
	g_assert_cmpfloat (air.content[LRG_AIR_HELIUM], <, 1e-4f);
	g_assert_false (breath.good);
	g_assert_true (lrg_air_flow_sample (flow, high, &air));
	sound[1] = lrg_air_sample_get_speed_of_sound (&air);
	lrg_air_breath_measure (&air, &breath);
	g_assert_cmpfloat (air.content[LRG_AIR_HELIUM], >, 1e-3f);
	g_assert_cmpfloat (air.content[LRG_AIR_CARBON_DIOXIDE], <, 0.005f);
	g_test_message ("sound: %.1f m/s by the floor, %.1f m/s under the ceiling; the head %s", sound[0], sound[1],
	                breath.good ? "breathes" : "chokes");
	/* heavy gas below slows sound down, helium above speeds it up */
	g_assert_cmpfloat (sound[0], <, 340.0);
	g_assert_cmpfloat (sound[1], >, 350.0);

	/* heat at the floor rises: a fire, or what a box of smoke gives back at the
	 * height it came out at.  It goes up as a plume, so the ceiling is hot and the
	 * floor is not */
	{
		LrgAirSample bottom;
		LrgAirSample top;
		gfloat       first;

		g_assert_true (lrg_air_layers_get_at (layers, room, 2.7, &top));
		first = top.temperature;
		lrg_air_layers_heat (layers, room, 0.3, 4e6);
		g_assert_true (lrg_air_layers_get_at (layers, room, 0.3, &bottom));
		g_assert_cmpfloat (bottom.temperature, >, 320.0f);
		g_assert_true (lrg_air_layers_get_at (layers, room, 2.7, &top));
		g_assert_cmpfloat (fabs (top.temperature - first), <, 1.0f);
		for (i = 0; i < 1800; i++)
			lrg_air_flow_step (flow, 1.0 / 60.0);
		g_assert_true (lrg_air_layers_get_at (layers, room, 0.3, &bottom));
		g_assert_true (lrg_air_layers_get_at (layers, room, 2.7, &top));
		g_test_message ("half a minute after the heat: %.1f C at the floor, %.1f C under the ceiling (it began at %.1f)",
		                (gdouble) bottom.temperature - 273.15, (gdouble) top.temperature - 273.15,
		                (gdouble) first - 273.15);
		g_assert_cmpfloat (top.temperature, >, first + 40.0f);
		g_assert_cmpfloat (top.temperature, >, bottom.temperature + 20.0f);
	}

	/* switched off the room is even again and keeps what it holds */
	lrg_air_flow_set_layered (flow, FALSE);
	g_assert_null (lrg_air_flow_get_layers (flow));
	lrg_air_flow_step (flow, 1.0 / 60.0);
	g_assert_true (lrg_air_flow_sample (flow, low, &air));
	sound[0] = lrg_air_sample_get_speed_of_sound (&air);
	g_assert_true (lrg_air_flow_sample (flow, high, &air));
	g_test_message ("without layers: %.1f and %.1f m/s", sound[0], lrg_air_sample_get_speed_of_sound (&air));
	g_assert_cmpfloat (fabs (sound[0] - lrg_air_sample_get_speed_of_sound (&air)), <, 1.0);
	clear_house (&h);
}

/* From a level file, as a game has it: air-flow3d with layers, and a source
 * that leaks propane low down. */
static void
test_from_a_level (void)
{
	static const gdouble walls[][6] = {
		{ -0.25, -0.25, -0.25, 4.25, 0.0, 4.25 }, { -0.25, 3.0, -0.25, 4.25, 3.25, 4.25 },
		{ -0.25, 0.0, -0.25, 0.0, 3.0, 4.25 }, { 4.0, 0.0, -0.25, 4.25, 3.0, 4.25 },
		{ 0.0, 0.0, -0.25, 4.0, 3.0, 0.0 }, { 0.0, 0.0, 4.0, 4.0, 3.0, 4.25 }
	};
	g_autoptr(GString)      text = g_string_new ("type: level\nname: layers\ndefault_view: 3d\nnodes:\n");
	g_autofree gchar       *dir = g_dir_make_tmp ("air-layers-XXXXXX", NULL);
	g_autofree gchar       *path = g_build_filename (dir, "layers.rlevel", NULL);
	g_autoptr(LrgLevel)     level = NULL;
	g_autoptr(GError)       error = NULL;
	g_autoptr(LrgWorld3D)   world = lrg_world3d_new ();
	LrgAirFlowComponent    *component;
	LrgAirFlow             *flow = NULL;
	LrgAirSample            low;
	LrgAirSample            high;
	const gfloat            at_low[3] = { 2.0f, 0.3f, 2.0f };
	const gfloat            at_high[3] = { 2.0f, 2.7f, 2.0f };
	guint                   i;

	g_string_append (text, "  - name: Air\n    transform: {location: [2, 0, 2]}\n    components:\n"
	                       "      - {type: air-flow3d, props: {size-x: 10, size-y: 6, size-z: 10, cell: 0.125, layers: true,"
	                       " layer-thickness: 0.5, smoke: false}}\n");
	for (i = 0; i < G_N_ELEMENTS (walls); i++)
	{
		const gdouble *w = walls[i];

		g_string_append_printf (text, "  - name: Wall %u\n    transform: {location: [%.3f, %.3f, %.3f]}\n"
		                              "    visual: {kind: primitive, primitive: cube, params: {size_x: %.3f, size_y: %.3f,"
		                              " size_z: %.3f}}\n"
		                              "    physics: {body: static, shapes: [{kind: box, half_extents: [%.3f, %.3f, %.3f]}]}\n",
		                        i, 0.5 * (w[0] + w[3]), 0.5 * (w[1] + w[4]), 0.5 * (w[2] + w[5]), w[3] - w[0], w[4] - w[1],
		                        w[5] - w[2], 0.5 * (w[3] - w[0]), 0.5 * (w[4] - w[1]), 0.5 * (w[5] - w[2]));
	}
	g_string_append (text, "  - name: Bottle\n    transform: {location: [1.0, 0.2, 2.0]}\n    components:\n"
	                       "      - {type: air-source3d, props: {species: propane, rate: 4, temperature: 288}}\n");
	g_assert_true (g_file_set_contents (path, text->str, -1, NULL));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	g_remove (path);
	g_rmdir (dir);

	component = lrg_air_flow_component_find (world);
	g_assert_nonnull (component);
	/* the grid is made on a thread of its own: it takes a few steps */
	for (i = 0; i < 2000 && flow == NULL; i++)
	{
		lrg_world3d_step (world, 1.0f / 60.0f);
		flow = lrg_air_flow_component_get_flow (component);
	}
	g_assert_nonnull (flow);
	g_assert_nonnull (lrg_air_flow_get_layers (flow));
	for (i = 0; i < 60 * 60; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_true (lrg_air_flow_sample (flow, at_low, &low));
	g_assert_true (lrg_air_flow_sample (flow, at_high, &high));
	g_test_message ("from a level: propane %.5f kg/m3 at 0.3 m, %.5f at 2.7 m", (gdouble) low.content[LRG_AIR_PROPANE],
	                (gdouble) high.content[LRG_AIR_PROPANE]);
	g_assert_cmpfloat (low.content[LRG_AIR_PROPANE], >, 1e-3f);
	g_assert_cmpfloat (low.content[LRG_AIR_PROPANE], >, 5.0f * high.content[LRG_AIR_PROPANE]);
}

/* A saved game, a host or lrg_air_gas_fill() puts other air into the rooms:
 * the layers take it instead of writing what they had back over it. */
static void
test_taken_from_the_gas (void)
{
	House        h;
	LrgAirSample air;
	LrgAirSample low;
	LrgAirSample high;
	gdouble      before[LRG_AIR_N_SPECIES];
	gdouble      after[LRG_AIR_N_SPECIES];
	gdouble      energy;
	gdouble      now;
	guint        i;

	make_house (&h, FALSE);
	start_air (&h);
	g_assert_cmpfloat (lrg_air_layers_release (h.layers, h.room[0], 0.2, LRG_AIR_PROPANE, 1.0, 290.0), >, 0.9);
	for (i = 0; i < 60; i++)
		step_house (&h, 1.0 / 60.0);
	lrg_air_layers_get_total (h.layers, before, &energy);

	/* a saved game: helium in both rooms, nothing else */
	memset (&air, 0, sizeof air);
	air.temperature = 293.15f;
	air.density = air.content[LRG_AIR_HELIUM] = 0.1664f;
	air.pressure = 101325.0;
	g_assert_true (lrg_air_gas_fill (h.gas, 0, &air));
	lrg_air_layers_take_from_gas (h.layers);
	for (i = 0; i < 60; i++)
		step_house (&h, 1.0 / 60.0);
	g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 0.3, &low));
	g_assert_true (lrg_air_layers_get_at (h.layers, h.room[0], 2.7, &high));
	g_test_message ("after the load: helium %.4f and %.4f kg/m3, propane %.6f and %.6f", (gdouble) low.content[LRG_AIR_HELIUM],
	                (gdouble) high.content[LRG_AIR_HELIUM], (gdouble) low.content[LRG_AIR_PROPANE],
	                (gdouble) high.content[LRG_AIR_PROPANE]);
	g_assert_cmpfloat (low.content[LRG_AIR_HELIUM], >, 0.1f);
	g_assert_cmpfloat (low.content[LRG_AIR_PROPANE], <, 1e-6f);
	/* and the ledger says what the saved game brought and took */
	lrg_air_layers_get_total (h.layers, after, &now);
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		g_assert_cmpfloat (fabs (after[i] - before[i]), <=, 1e-9 * MAX (before[i], 1.0));
	g_assert_cmpfloat (fabs (now / energy - 1.0), <, 1e-9);
	clear_house (&h);
}

/* A building of five floors: what the layers cost a frame beside the gas. */
static void
test_speed (void)
{
	const gfloat              min[3] = { -1.0f, -1.0f, -1.0f };
	const gfloat              size[3] = { 64.0f, 16.0f, 16.0f };
	g_autoptr(LrgAirMaterial) concrete = lrg_air_material_new_preset ("concrete");
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.25f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	g_autoptr(LrgAirGas)      gas = NULL;
	g_autoptr(LrgAirLayers)   layers = NULL;
	LrgAirSample              air;
	gint64                    start;
	gdouble                   with = G_MAXDOUBLE;
	gdouble                   without = G_MAXDOUBLE;
	guint                     round;
	guint                     f;
	guint                     x;
	guint                     z;
	guint                     i;

	material = lrg_air_grid_add_material (grid, concrete);
	/* 5 floors of 6 x 2 rooms of 5 x 2.5 x 6 m, doors along x and z, windows */
	for (f = 0; f <= 5; f++)
		box (grid, 0.0f, 2.75f * f, 0.0f, 31.0f, 2.75f * f + 0.25f, 12.75f);
	for (f = 0; f < 5; f++)
	{
		gfloat y0 = 2.75f * f + 0.25f;
		gfloat y1 = y0 + 2.5f;

		for (x = 0; x <= 6; x++)
			for (z = 0; z < 2; z++)
			{
				gfloat x0 = 5.125f * x;
				gfloat z0 = 0.25f + 6.25f * z;

				box (grid, x0, y0, z0, x0 + 0.25f, y1, z0 + 2.5f);
				box (grid, x0, y0, z0 + 3.5f, x0 + 0.25f, y1, z0 + 6.25f);
				box (grid, x0, y0 + 2.0f, z0 + 2.5f, x0 + 0.25f, y1, z0 + 3.5f);
			}
		for (z = 0; z <= 2; z++)
			for (x = 0; x < 6; x++)
			{
				gfloat x0 = 5.125f * x;
				gfloat z0 = 6.25f * z;

				box (grid, x0, y0, z0, x0 + 2.0f, y1, z0 + 0.25f);
				box (grid, x0 + 3.0f, y0, z0, x0 + 5.375f, y1, z0 + 0.25f);
				box (grid, x0 + 2.0f, y0, z0, x0 + 3.0f, y0 + 1.0f, z0 + 0.25f);
			}
	}
	while (lrg_air_grid_update (grid))
		;
	snap = lrg_air_grid_ref_snapshot (grid);
	gas = lrg_air_gas_new (snap);
	layers = lrg_air_layers_new (gas);
	lrg_air_layers_set_snapshot (layers, snap);
	lrg_air_sample_init_standard (&air, 101325.0, 300.0, 0.5);
	(void) lrg_air_gas_fill (gas, 0, &air);
	lrg_air_layers_set_snapshot (layers, snap);
	for (i = 0; i < 60; i++)
	{
		lrg_air_gas_step (gas, 1.0 / 60.0);
		lrg_air_layers_step (layers, 1.0 / 60.0);
	}
	/* one after the other and the best of ten, so that another program that
	 * comes or goes in between does not decide whether this passes */
	for (round = 0; round < 10; round++)
	{
		start = g_get_monotonic_time ();
		for (i = 0; i < 30; i++)
			lrg_air_gas_step (gas, 1.0 / 60.0);
		without = MIN (without, (gdouble) (g_get_monotonic_time () - start) / 30.0);
		start = g_get_monotonic_time ();
		for (i = 0; i < 30; i++)
		{
			lrg_air_gas_step (gas, 1.0 / 60.0);
			lrg_air_layers_step (layers, 1.0 / 60.0);
		}
		with = MIN (with, (gdouble) (g_get_monotonic_time () - start) / 30.0);
	}
	g_test_message ("%u rooms, %u openings, %u layers each: %.0f us a frame for the gas, %.0f with the layers (%.1f times)",
	                lrg_air_snapshot_get_n_rooms (snap), lrg_air_snapshot_get_n_openings (snap),
	                lrg_air_layers_get_n_layers (layers, lrg_air_snapshot_get_room (snap, 1)->id), without, with, with / without);
	g_assert_cmpuint (lrg_air_snapshot_get_n_rooms (snap), >, 40);
	/* against the gas itself, so that another program on the machine does not
	 * decide whether this passes */
	if (g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		g_assert_cmpfloat (with, <, 12.0 * without);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* a level file makes its components through the registry */
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/air-layers/profile", test_profile);
	g_test_add_func ("/air-layers/doorway", test_doorway);
	g_test_add_func ("/air-layers/creep", test_creep);
	g_test_add_func ("/air-layers/cellar", test_cellar);
	g_test_add_func ("/air-layers/plume", test_plume);
	g_test_add_func ("/air-layers/extractor", test_extractor);
	g_test_add_func ("/air-layers/stirred", test_stirred);
	g_test_add_func ("/air-layers/slow", test_slow);
	g_test_add_func ("/air-layers/ignite", test_ignite);
	g_test_add_func ("/air-layers/fire", test_fire);
	g_test_add_func ("/air-layers/room-fires", test_room_fires);
	g_test_add_func ("/air-layers/together", test_together);
	g_test_add_func ("/air-layers/coarse-cells", test_coarse_cells);
	g_test_add_func ("/air-layers/duct", test_duct);
	g_test_add_func ("/air-layers/conservation", test_conservation);
	g_test_add_func ("/air-layers/from-outside", test_from_outside);
	g_test_add_func ("/air-layers/draught", test_draught);
	g_test_add_func ("/air-layers/long-steps", test_long_steps);
	g_test_add_func ("/air-layers/numbers", test_numbers);
	g_test_add_func ("/air-layers/breathing", test_breathing);
	g_test_add_func ("/air-layers/level", test_level);
	g_test_add_func ("/air-layers/from-a-level", test_from_a_level);
	g_test_add_func ("/air-layers/taken-from-the-gas", test_taken_from_the_gas);
	g_test_add_func ("/air-layers/speed", test_speed);
	return g_test_run ();
}
