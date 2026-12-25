/* test-bond-extreme.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBond with many vessels and pipes in every state, with wild numbers, for hours, with
 * places that change under it: it stays finite and the books stay right.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

typedef struct
{
	gdouble liquid[LRG_BOND_MAX_LIQUIDS];
	gdouble gas[LRG_AIR_N_SPECIES];
	gdouble energy;
	gdouble mass;
} Books;

static void
read_books (LrgBond *bond,
            Books   *out)
{
	LrgBondLedger l;
	guint         i;

	memset (out, 0, sizeof *out);
	lrg_bond_get_ledger (bond, &l);
	for (i = 0; i < LRG_BOND_MAX_LIQUIDS; i++)
	{
		out->liquid[i] = l.liquid[i] + l.liquid_left[i] - l.liquid_made[i];
		out->mass += l.liquid[i] + fabs (l.liquid_left[i]);
	}
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
	{
		out->gas[i] = l.gas[i] + l.gas_left[i] - l.gas_made[i];
		out->mass += l.gas[i] + fabs (l.gas_left[i]);
	}
	out->energy = l.energy + l.energy_left - l.heat - l.work;
	g_assert_true (isfinite (out->mass) && isfinite (out->energy));
}

static void
compare_books (const Books *a,
               const Books *b,
               gdouble      within)
{
	const gdouble mass = MAX (MAX (a->mass, b->mass), 1.0);
	guint         i;

	for (i = 0; i < LRG_BOND_MAX_LIQUIDS; i++)
		g_assert_cmpfloat (fabs (a->liquid[i] - b->liquid[i]), <=, within * mass);
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		g_assert_cmpfloat (fabs (a->gas[i] - b->gas[i]), <=, within * mass);
	g_test_message ("energy %.3g J off, of %.3g kg", b->energy - a->energy, mass);
	/* joules are counted from 0 K: some 1e6 for a kg */
	g_assert_cmpfloat (fabs (a->energy - b->energy), <=, 10.0 * within * mass * 1e6);
}

static gdouble
between (GRand  *dice,
         gdouble a,
         gdouble b)
{
	return a * pow (b / a, g_rand_double (dice));
}

/* A tangle nobody would build: sizes over many powers of ten, all liquids, gases under
 * pressure and none, pumps, valves, crests. */
static void
test_tangle (gconstpointer data)
{
	static const gchar *const names[] = { "water", "oil", "ethanol", "petrol", "mercury", "sea-water" };
	static const gdouble      steps[] = { 0.001, 1.0 / 60.0, 0.5, 0.1, 0.033, 0.25 };
	const guint               seed = GPOINTER_TO_UINT (data);
	g_autoptr(GRand)          dice = g_rand_new_with_seed (seed);
	g_autoptr(LrgBond)        bond = lrg_bond_new ();
	guint                     vessels[10];
	guint                     ways[20];
	Books                     before;
	Books                     after;
	guint                     i;
	guint                     k;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
		g_assert_cmpint (lrg_bond_find_liquid (bond, names[i]), ==, (gint) i);
	for (i = 0; i < G_N_ELEMENTS (vessels); i++)
	{
		const gfloat at[3] = { (gfloat) i, (gfloat) g_rand_double_range (dice, -5.0, 5.0), 0.0f };
		LrgAirSample air;
		const gdouble area = between (dice, 1e-3, 10.0);
		const gdouble height = between (dice, 0.05, 5.0);

		lrg_air_sample_init_standard (&air, g_rand_int_range (dice, 0, 4) == 0 ? 0.0 : between (dice, 1e3, 3e6), 293.15, 0.5);
		air.temperature = 293.15f;
		vessels[i] = lrg_bond_add_vessel (bond, at, area, height, &air);
		g_assert_cmpuint (vessels[i], !=, 0);
		for (k = 0; k < 2; k++)
			(void) lrg_bond_fill (bond, vessels[i], (guint) g_rand_int_range (dice, 0, G_N_ELEMENTS (names)),
			                      area * height * 1000.0 * g_rand_double_range (dice, 0.0, 0.8), g_rand_double_range (dice, 275.0, 360.0));
		if (g_rand_boolean (dice))
			lrg_bond_set_heat (bond, vessels[i], g_rand_double_range (dice, -100.0, 3000.0), 5.0);
	}
	for (i = 0; i < G_N_ELEMENTS (ways); i++)
	{
		LrgBondWay   way;
		const gfloat a[3] = { 0.0f, (gfloat) between (dice, 0.01, 2.0), 0.0f };
		const gfloat b[3] = { 0.0f, (gfloat) between (dice, 0.01, 2.0), 0.0f };

		lrg_bond_way_init (&way, vessels[g_rand_int_range (dice, 0, 10)], a, i % 7u == 0 ? 0 : vessels[g_rand_int_range (dice, 0, 10)], b,
		                   (gfloat) between (dice, 1e-3, 0.3), g_rand_boolean (dice) ? 0.0f : (gfloat) between (dice, 0.1, 100.0));
		way.crest = g_rand_int_range (dice, 0, 3) == 0 ? (gfloat) between (dice, 0.1, 12.0) : 0.0f;
		way.check = g_rand_int_range (dice, 0, 4) == 0;
		if (g_rand_int_range (dice, 0, 4) == 0)
		{
			way.pump_pressure = (gfloat) between (dice, 1e2, 1e6);
			way.pump_flow = (gfloat) between (dice, 1e-5, 0.1);
		}
		way.direction[1] = g_rand_int_range (dice, 0, 3) == 0 ? -1.0f : 0.0f;
		way.tall = g_rand_int_range (dice, 0, 4) == 0 && way.length <= 0.0f ? 0.2f : 0.0f;
		ways[i] = lrg_bond_add_way (bond, &way, g_rand_boolean (dice));
		g_assert_cmpuint (ways[i], !=, 0);
	}
	read_books (bond, &before);
	for (i = 0; i < 100; i++)
	{
		LrgBondVessel v;

		lrg_bond_step (bond, steps[i % G_N_ELEMENTS (steps)]);
		k = i % 10u;
		g_assert_true (lrg_bond_get_vessel (bond, vessels[k], &v));
		g_assert_true (isfinite (v.air.pressure) && isfinite (v.temperature) && isfinite (v.surface));
		g_assert_cmpfloat (v.temperature, >, 0.0);
		g_assert_cmpfloat (v.gas_volume, >, 0.0);
	}
	read_books (bond, &after);
	compare_books (&before, &after, 1e-7);
}

/* Walls and doors that come and go while it floods. */
static void
test_place_changes (void)
{
	const gfloat              min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              size[3] = { 8.0f, 4.0f, 4.0f };
	const gfloat              in[3] = { 1.0f, 1.0f, 2.0f };
	const gfloat              half[3] = { 0.125f, 2.0f, 2.0f };
	g_autoptr(LrgAirGrid)     grid = lrg_air_grid_new (min, size, 0.125f);
	g_autoptr(LrgAirSnapshot) first = NULL;
	g_autoptr(LrgAirGas)      gas = NULL;
	g_autoptr(LrgLiquidFlow)  flow = NULL;
	g_autoptr(LrgBond)        bond = lrg_bond_new ();
	gfloat                    m[16];
	guint                     wall;
	guint                     i;
	guint                     k;

	lrg_math3d_identity (m);
	m[12] = 4.125f;
	m[13] = 2.0f;
	m[14] = 2.0f;
	wall = lrg_air_grid_add_box (grid, half, m, 1);
	lrg_air_grid_set_open_sides (grid, LRG_AIR_SIDE_NONE);
	while (lrg_air_grid_update (grid))
		;
	first = lrg_air_grid_ref_snapshot (grid);
	gas = lrg_air_gas_new (first);
	flow = lrg_liquid_flow_new (NULL, first, 1, NULL, NULL);
	lrg_bond_set_air (bond, gas);
	lrg_bond_set_flow (bond, flow, NULL);
	(void) lrg_liquid_flow_add_source (flow, in, 0.3f, 0.05f, NULL);
	for (i = 0; i < 2400; i++)
	{
		if (i % 200 == 199)
		{
			g_autoptr(LrgAirSnapshot) now = NULL;

			lrg_air_grid_set_shape_enabled (grid, wall, (i / 200) % 2 == 1);
			while (lrg_air_grid_update (grid))
				;
			now = lrg_air_grid_ref_snapshot (grid);
			lrg_air_gas_set_snapshot (gas, now);
			lrg_liquid_flow_set_snapshot (flow, now);
		}
		lrg_bond_step (bond, 1.0 / 60.0);
		(void) lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		lrg_air_gas_step (gas, 1.0 / 60.0);
		{
			g_autoptr(LrgAirSnapshot) now = lrg_air_grid_ref_snapshot (grid);

			for (k = 0; k < lrg_air_snapshot_get_n_rooms (now); k++)
			{
				LrgAirSample air;

				g_assert_true (lrg_air_gas_get_room (gas, lrg_air_snapshot_get_room (now, k)->id, &air));
				g_assert_true (isfinite (air.pressure));
				/* 2 m3 into 128 of air: some percent more */
				g_assert_cmpfloat (air.pressure, >, 9e4);
				g_assert_cmpfloat (air.pressure, <, 1.3e5);
			}
		}
	}
	/* the bond may go before what it joined */
	g_clear_object (&bond);
	for (i = 0; i < 60; i++)
	{
		(void) lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		lrg_air_gas_step (gas, 1.0 / 60.0);
	}
}

/* Bubbles and slicks without end, and things poured where nothing is. */
static void
test_heaps (void)
{
	const gfloat              low[3] = { -50.0f, -40.0f, -50.0f };
	const gfloat              high[3] = { 50.0f, 0.0f, 50.0f };
	g_autoptr(LrgLiquidBasin) sea = lrg_liquid_basin_new (NULL, low, high);
	g_autoptr(LrgBond)        bond = lrg_bond_new ();
	g_autoptr(GRand)          dice = g_rand_new_with_seed (3);
	Books                     before;
	Books                     after;
	guint                     i;
	guint                     n;

	lrg_bond_add_water (bond, LRG_LIQUID_FIELD (sea), NULL);
	(void) lrg_bond_find_liquid (bond, "petrol");
	read_books (bond, &before);
	for (i = 0; i < 6000; i++)
	{
		const gfloat p[3] = { (gfloat) g_rand_double_range (dice, -60.0, 60.0), (gfloat) g_rand_double_range (dice, -45.0, 5.0),
			                  (gfloat) g_rand_double_range (dice, -60.0, 60.0) };

		lrg_bond_release (bond, p, (LrgAirSpecies) g_rand_int_range (dice, 0, LRG_AIR_N_SPECIES), between (dice, 1e-9, 10.0),
		                  between (dice, 100.0, 2000.0), between (dice, 1e-6, 2.0));
		if (i % 20 == 0)
			lrg_bond_pour (bond, p, (guint) g_rand_int_range (dice, 0, 2), between (dice, 1e-6, 1e3), between (dice, 250.0, 500.0));
		if (i % 100 == 0)
			(void) lrg_bond_ignite (bond, p, 20.0);
		lrg_bond_step (bond, 1.0 / 60.0);
		(void) lrg_bond_get_bubbles (bond, &n);
		g_assert_cmpuint (n / 6u, <=, 600);
	}
	read_books (bond, &after);
	compare_books (&before, &after, 1e-7);
}

/* As large as the property of a vessel lets it be, with its open top. */
static void
test_widest (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const gfloat       at[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat       up[3] = { 0.0f, 1.0f, 0.0f };
	LrgBondWay         way;
	guint              vessel = lrg_bond_add_vessel (bond, at, 1e6, 1.0, NULL);

	g_assert_cmpuint (vessel, !=, 0);
	lrg_bond_way_init (&way, vessel, up, 0, up, 0.1f, 0.0f);
	way.area = 1e6f;
	g_assert_cmpuint (lrg_bond_add_way (bond, &way, FALSE), !=, 0);
	lrg_bond_step (bond, 1.0 / 60.0);
}

int
main (int    argc,
      char **argv)
{
	guint i;

	g_test_init (&argc, &argv, NULL);
	for (i = 1; i <= 12; i++)
	{
		g_autofree gchar *path = g_strdup_printf ("/bond/extreme/tangle/%u", i);

		g_test_add_data_func (path, GUINT_TO_POINTER (i), test_tangle);
	}
	g_test_add_func ("/bond/extreme/place-changes", test_place_changes);
	g_test_add_func ("/bond/extreme/heaps", test_heaps);
	g_test_add_func ("/bond/extreme/widest", test_widest);
	return g_test_run ();
}
