/* test-liquid-cargo.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What liquid on floors has with it: mud, heat, and a film of oil on top.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define G (9.81)

static guint
add_box (LrgAirGrid *grid,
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
	m[12] = x0 + half[0];
	m[13] = y0 + half[1];
	m[14] = z0 + half[2];
	return lrg_air_grid_add_box (grid, half, m, 1);
}

static LrgAirGrid *
new_grid (gfloat      x,
          gfloat      y,
          gfloat      z,
          gfloat      cell,
          LrgAirSides open)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { x, y, z };
	LrgAirGrid  *grid = lrg_air_grid_new (min, size, cell);

	lrg_air_grid_set_open_sides (grid, open);
	return grid;
}

static LrgLiquidFlow *
new_flow (const LrgLiquid *liquid,
          LrgAirGrid      *grid)
{
	g_autoptr(LrgAirSnapshot) snapshot = NULL;

	lrg_air_grid_update (grid);
	snapshot = lrg_air_grid_ref_snapshot (grid);
	return lrg_liquid_flow_new (liquid, snapshot, 0, NULL, NULL);
}

static void
run (LrgLiquidFlow *flow,
     gdouble        seconds,
     gdouble        frame)
{
	guint n = (guint) (seconds / frame + 0.5);

	while (n-- > 0)
		lrg_liquid_flow_advance (flow, (gfloat) frame);
}

/* A dam of muddy, salty, warm water with oil on it breaks, runs through a door
 * and partly over an open side: every gram, joule and drop is there or has
 * left. */
static void
test_books (void)
{
	g_autoptr(LrgAirGrid)      grid = new_grid (16.0f, 4.0f, 8.0f, 0.25f, LRG_AIR_SIDE_X_MAX | LRG_AIR_SIDE_Y_MAX);
	g_autoptr(LrgLiquid)       oil = lrg_liquid_new_preset ("oil");
	g_autoptr(LrgLiquidMatter) mud = lrg_liquid_matter_new_preset ("mud");
	g_autoptr(LrgLiquidMatter) salt = lrg_liquid_matter_new_preset ("salt");
	g_autoptr(LrgAirSnapshot)  changed = NULL;
	g_autoptr(LrgLiquidFlow)   flow = NULL;
	const gfloat               dirty[3] = { 5.0f, 20.0f, 0.0f };
	const gfloat               here[3] = { 1.5f, 0.5f, 4.0f };
	LrgLiquidTotals            before;
	LrgLiquidTotals            now;
	LrgLiquidTotals            left;
	guint                      door;
	guint                      k;

	add_box (grid, 4.0f, 0.0f, 0.0f, 4.25f, 4.0f, 3.0f);
	add_box (grid, 4.0f, 0.0f, 5.0f, 4.25f, 4.0f, 8.0f);
	door = add_box (grid, 4.0f, 0.0f, 3.0f, 4.25f, 4.0f, 5.0f);
	flow = new_flow (NULL, grid);
	g_assert_cmpuint (lrg_liquid_flow_add_matter (flow, mud), ==, 0);
	g_assert_cmpuint (lrg_liquid_flow_add_matter (flow, salt), ==, 1);
	lrg_liquid_flow_set_added (flow, 320.0f, dirty);
	lrg_liquid_flow_fill (flow, here, 1.0f);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_add_film (flow, oil, here, 1.0f, 0.05), 0.05, 1e-12);
	g_assert_nonnull (lrg_liquid_flow_get_film (flow));
	lrg_liquid_flow_get_totals (flow, &before, NULL);
	g_assert_cmpfloat_with_epsilon (before.matter[0], 5.0 * before.volume[0], 1e-6);
	g_assert_cmpfloat_with_epsilon (before.matter[1], 20.0 * before.volume[0], 1e-6);
	run (flow, 1.0, 1.0 / 60.0);
	lrg_air_grid_set_shape_enabled (grid, door, FALSE);
	lrg_air_grid_update (grid);
	changed = lrg_air_grid_ref_snapshot (grid);
	lrg_liquid_flow_set_snapshot (flow, changed);
	for (k = 0; k < 6; k++)
	{
		run (flow, 5.0, k & 1 ? 0.004 : 0.03);
		lrg_liquid_flow_get_totals (flow, &now, &left);
		g_assert_cmpfloat_with_epsilon ((now.matter[0] + left.matter[0]) / before.matter[0], 1.0, 1e-9);
		g_assert_cmpfloat_with_epsilon ((now.matter[1] + left.matter[1]) / before.matter[1], 1.0, 1e-9);
		g_assert_cmpfloat_with_epsilon ((now.volume[1] + left.volume[1]) / before.volume[1], 1.0, 1e-9);
		g_assert_cmpfloat_with_epsilon ((now.heat + left.heat) / before.heat, 1.0, 1e-9);
	}
	/* most of the water has gone, and took what floats in it along */
	g_test_message ("left: %.0f %% of the water, %.0f %% of the salt, %.0f %% of the oil", 100.0 * left.volume[0] / before.volume[0],
	                100.0 * left.matter[1] / before.matter[1], 100.0 * left.volume[1] / before.volume[1]);
	g_assert_cmpfloat (left.volume[0] / before.volume[0], >, 0.3);
	g_assert_cmpfloat_with_epsilon (left.matter[1] / before.matter[1], left.volume[0] / before.volume[0], 0.01);
	physics_check ("mixing", "Salt that a dam break leaves in the house and outside", "what was in the tank", "kg", before.matter[1],
	               now.matter[1] + left.matter[1], 1e-6);
}

/* A spill of oil on a pool: Fay's second stage. */
static void
test_fay (void)
{
	g_autoptr(LrgAirGrid)    grid = new_grid (32.0f, 4.0f, 32.0f, 0.5f, LRG_AIR_SIDE_Y_MAX);
	g_autoptr(LrgLiquid)     water = lrg_liquid_new_preset (NULL);
	g_autoptr(LrgLiquid)     oil = lrg_liquid_new_preset ("oil");
	g_autoptr(LrgLiquidFlow) flow = new_flow (NULL, grid);
	const gfloat             middle[3] = { 16.0f, 1.0f, 16.0f };
	const gdouble            volume = 0.1;
	const gdouble            delta = 1.0 - oil->density / water->density;
	const gdouble            nu = water->viscosity / water->density;
	static const gdouble     times[] = { 100.0, 400.0, 1200.0 };
	gdouble                  t = 0.0;
	guint                    i;

	lrg_liquid_flow_fill (flow, middle, 0.5f);
	g_assert_cmpfloat (lrg_liquid_flow_add_film (flow, water, middle, 1.0f, 0.1), ==, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_flow_add_film (flow, oil, middle, 1.0f, volume), volume, 1e-12);
	for (i = 0; i < G_N_ELEMENTS (times); i++)
	{
		const gdouble want = 1.45 * pow (G * delta * volume * volume * pow (times[i], 1.5) / sqrt (nu), 1.0 / 6.0);
		gdouble       sum = 0.0;
		gdouble       r2 = 0.0;
		gdouble       r;
		gint          x;
		gint          z;

		run (flow, times[i] - t, 0.1);
		t = times[i];
		for (z = 0; z < 64; z++)
			for (x = 0; x < 64; x++)
			{
				const gfloat  p[3] = { 0.5f * (gfloat) x + 0.25f, 0.25f, 0.5f * (gfloat) z + 0.25f };
				LrgLiquidLoad load;

				g_assert_true (lrg_liquid_flow_get_load (flow, p, &load));
				sum += load.film;
				r2 += load.film * ((p[0] - 16.0) * (p[0] - 16.0) + (p[2] - 16.0) * (p[2] - 16.0));
			}
		/* of the profile (1 - r2 / R2)^(1/2) the mean of r2 is 2/5 R2 */
		r = sqrt (2.5 * r2 / sum);
		physics_check ("mixing", physics_words ("100 l of oil on water after %.0f s, radius", times[i]), "Fay 1971", "m", want, r, 0.08 * want);
	}
}

/* Cold honey is a thicker film than warm honey on the same slope. */
static void
test_warm (void)
{
	static const gfloat kelvin[2] = { 293.15f, 313.15f };
	gdouble             h[2];
	gdouble             nu[2];
	guint               i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgAirGrid)    grid = new_grid (16.0f, 4.0f, 4.0f, 0.25f, LRG_AIR_SIDE_X_MAX | LRG_AIR_SIDE_Y_MAX);
		g_autoptr(LrgLiquid)     honey = lrg_liquid_new_preset ("honey");
		g_autoptr(LrgLiquid)     warm = lrg_liquid_at_temperature (honey, kelvin[i]);
		g_autoptr(LrgLiquidFlow) flow = NULL;
		const gfloat             half[3] = { 12.0f, 1.0f, 3.0f };
		const gfloat             one[3] = { 1.0f, 1.0f, 1.0f };
		const gfloat             at[3] = { 8.0f, 1.0f, 2.0f };
		const gfloat             p[3] = { 7.0f, 3.5f, 2.0f };
		LrgLiquidSample          s;
		gfloat                   q[4];
		gfloat                   m[16];

		lrg_math3d_quat_from_axis_angle ((const gfloat[3]) { 0, 0, 1 }, -atanf (0.1f), q);
		lrg_math3d_compose_quat (at, q, one, m);
		lrg_air_grid_add_box (grid, half, m, 1);
		flow = new_flow (honey, grid);
		lrg_liquid_flow_set_added (flow, kelvin[i], NULL);
		lrg_liquid_flow_add_source (flow, (const gfloat[3]) { 1.0f, 3.9f, 2.0f }, 2.0f, 0.004f, NULL);
		run (flow, i == 0 ? 500.0 : 120.0, 0.05);
		g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (flow), p, &s));
		h[i] = s.surface - s.floor;
		nu[i] = warm->viscosity / warm->density;
	}
	physics_check ("mixing", "Honey of 20 °C on a slope is thicker than of 40 °C by", "Nusselt's film, Munro 1943", "", cbrt (nu[0] / nu[1]),
	               h[0] / h[1], 0.1 * cbrt (nu[0] / nu[1]));
}

/* A pool cools, silt sinks to its floor, and a flood takes it up again. */
static void
test_pool (void)
{
	g_autoptr(LrgAirGrid)      grid = new_grid (8.0f, 4.0f, 4.0f, 0.25f, LRG_AIR_SIDE_Y_MAX);
	g_autoptr(LrgLiquid)       water = lrg_liquid_new_preset (NULL);
	g_autoptr(LrgLiquidMatter) silt = lrg_liquid_matter_new_preset ("mud");
	g_autoptr(LrgLiquidFlow)   flow = NULL;
	const gfloat               dirty[3] = { 2.0f, 0.0f, 0.0f };
	const gfloat               here[3] = { 4.0f, 0.2f, 2.0f };
	LrgLiquidLoad              load;
	gdouble                    speed;
	gdouble                    before;

	water->emissivity = 0.0f;
	flow = new_flow (water, grid);
	silt->diameter = 60e-6f;
	speed = lrg_liquid_matter_get_settling_speed (silt, water, 2.0f, (gfloat) G);
	lrg_liquid_flow_add_matter (flow, silt);
	lrg_liquid_flow_set_added (flow, 333.15f, dirty);
	lrg_liquid_flow_fill (flow, here, 0.5f);
	lrg_liquid_flow_set_surroundings (flow, 293.15f, 100.0f, 293.15f, 50.0f);
	run (flow, 100.0, 0.1);
	g_assert_true (lrg_liquid_flow_get_load (flow, here, &load));
	physics_check ("mixing", "Half a metre of stirred water with silt clears in 100 s to", "exp (- speed t / depth)", "kg/m³",
	               2.0 * exp (-speed * 100.0 / 0.5), load.matter[0], 0.05);
	physics_check ("mixing", "and cools from 60 °C to", "Newton's law of cooling", "K",
	               293.15 + 40.0 * exp (-150.0 * 100.0 / (0.5 * water->density * water->heat_capacity)), load.temperature, 0.05);
	before = load.settled[0];
	g_assert_cmpfloat (before, >, 0.3);
	/* something that runs over it at 2 m/s */
	{
		const gfloat fast[3] = { 3.0f, 0.0f, 0.0f };
		const gfloat side[3] = { 1.0f, 0.5f, 2.0f };

		lrg_liquid_flow_set_added (flow, 293.15f, NULL);
		lrg_liquid_flow_add_volume (flow, side, 2.0f, 12.0f, fast);
	}
	run (flow, 2.0, 1.0 / 60.0);
	lrg_liquid_flow_get_load (flow, here, &load);
	g_assert_cmpfloat (load.settled[0], <, before);
}

/* What falls out of a flow as particles has its mud and warmth with it, and the
 * floor below gets them. */
static void
test_falls (void)
{
	g_autoptr(LrgAirGrid)         grid = new_grid (4.0f, 4.0f, 2.0f, 0.125f, LRG_AIR_SIDE_Y_MAX);
	g_autoptr(LrgLiquidMatter)    mud = lrg_liquid_matter_new_preset ("mud");
	g_autoptr(LrgLiquidFlow)      flow = NULL;
	g_autoptr(LrgLiquidParticles) p = NULL;
	const gfloat                  min[3] = { 1.5f, 0.0f, 0.0f };
	const gfloat                  size[3] = { 1.5f, 2.5f, 2.0f };
	const gfloat                  dirty[3] = { 3.0f, 0.0f, 0.0f };
	const gfloat                  here[3] = { 1.0f, 2.2f, 1.0f };
	LrgLiquidTotals               before;
	LrgLiquidTotals               now;
	LrgLiquidTotals               left;
	LrgLiquidTotals               flying;
	guint                         k;

	add_box (grid, 0.0f, 0.0f, 0.0f, 2.0f, 2.0f, 2.0f);
	flow = new_flow (NULL, grid);
	p = lrg_liquid_particles_new (NULL, min, size, 0.05f, 60000, LRG_AIR_BACKEND_CPU, NULL, NULL);
	lrg_liquid_particles_set_snapshot (p, lrg_liquid_flow_get_snapshot (flow));
	lrg_liquid_particles_set_open_sides (p, LRG_AIR_SIDE_ALL & ~LRG_AIR_SIDE_Y_MIN);
	lrg_liquid_particles_set_flow (p, flow, 0.3f);
	lrg_liquid_flow_add_matter (flow, mud);
	lrg_liquid_flow_set_added (flow, 330.0f, dirty);
	g_assert_cmpfloat (lrg_liquid_flow_add_volume (flow, here, 0.8f, 0.3f, NULL), >, 0.29f);
	lrg_liquid_flow_get_totals (flow, &before, NULL);
	memset (&flying, 0, sizeof flying);
	for (k = 0; k < 60 * 6; k++)
	{
		lrg_liquid_flow_advance (flow, 1.0f / 60.0f);
		lrg_liquid_particles_advance (p, 1.0f / 60.0f);
		if (k == 40)
		{
			lrg_liquid_particles_get_totals (p, &flying);
			g_test_message ("%.1f l fly with %.0f g of mud at %.1f K", flying.volume[0] * 1e3, flying.matter[0] * 1e3, flying.temperature);
			g_assert_cmpfloat (flying.volume[0], >, 0.01);
			g_assert_cmpfloat_with_epsilon (flying.temperature, 330.0, 0.5);
			g_assert_cmpfloat_with_epsilon (flying.matter[0] / flying.volume[0], 3.0, 0.1);
		}
	}
	lrg_liquid_flow_get_totals (flow, &now, &left);
	lrg_liquid_particles_get_totals (p, &flying);
	/* everything has come down but a few drops; what left with the falls came
	 * back, and is on both sides of the books */
	g_test_message ("on the floors %.4f kg of %.4f, still flying %.4f", now.matter[0], before.matter[0], flying.matter[0]);
	g_assert_cmpfloat_with_epsilon ((now.matter[0] + flying.matter[0]) / before.matter[0], 1.0, 0.02);
	g_assert_cmpfloat (now.matter[0], >, 0.9 * before.matter[0]);
}

/* Places, amounts and temperatures that are none. */
static void
test_nonsense (void)
{
	const gfloat               bad[] = { NAN, INFINITY, -INFINITY, -1.0f, 1e30f, 0.0f };
	g_autoptr(LrgAirGrid)      grid = new_grid (4.0f, 4.0f, 4.0f, 0.25f, LRG_AIR_SIDE_NONE);
	g_autoptr(LrgLiquid)       lava = lrg_liquid_new_preset ("lava");
	g_autoptr(LrgLiquid)       oil = lrg_liquid_new_preset ("oil");
	g_autoptr(LrgLiquidMatter) mud = lrg_liquid_matter_new_preset ("mud");
	const gfloat               here[3] = { 2.0f, 0.5f, 2.0f };
	guint                      i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgLiquidFlow) flow = new_flow (i & 1 ? lava : NULL, grid);
		const gfloat             odd[3] = { bad[i], bad[i], bad[i] };
		LrgLiquidTotals          t;
		LrgLiquidLoad            load;

		lrg_liquid_flow_add_matter (flow, mud);
		lrg_liquid_flow_set_added (flow, bad[i], odd);
		lrg_liquid_flow_set_surroundings (flow, bad[i], bad[i], bad[i], bad[i]);
		lrg_liquid_flow_give_matter (flow, here, 1.0f, 0, 1.0);
		lrg_liquid_flow_fill (flow, here, 0.5f);
		lrg_liquid_flow_give_matter (flow, odd, 1.0f, 0, 1.0);
		lrg_liquid_flow_give_matter (flow, here, bad[i], 0, bad[i]);
		lrg_liquid_flow_give_matter (flow, here, 1.0f, 9, 1.0);
		lrg_liquid_flow_give_heat (flow, here, 1.0f, bad[i]);
		lrg_liquid_flow_add_film (flow, oil, here, 1.0f, bad[i]);
		lrg_liquid_flow_add_film (flow, NULL, odd, bad[i], 0.1);
		run (flow, 1.0, 0.5);
		run (flow, 0.1, 0.001);
		lrg_liquid_flow_get_totals (flow, &t, NULL);
		g_assert_true (isfinite (t.volume[0]) && isfinite (t.volume[1]) && isfinite (t.matter[0]) && isfinite (t.heat));
		g_assert_cmpfloat_with_epsilon (t.volume[0], 8.0, 1e-3);
		lrg_liquid_flow_get_load (flow, odd, &load);
		g_assert_true (lrg_liquid_flow_get_load (flow, here, &load));
		g_assert_true (isfinite (load.temperature) && load.temperature > 0.0f);
	}
}

/* The whole place is filled in: what was there is nowhere, and in the books. */
static void
test_buried (void)
{
	g_autoptr(LrgAirGrid)      grid = new_grid (4.0f, 4.0f, 4.0f, 0.25f, LRG_AIR_SIDE_NONE);
	g_autoptr(LrgLiquidMatter) mud = lrg_liquid_matter_new_preset ("mud");
	g_autoptr(LrgLiquidMatter) dye = lrg_liquid_matter_new_preset ("dye");
	g_autoptr(LrgAirSnapshot)  after = NULL;
	g_autoptr(LrgLiquidFlow)   flow = NULL;
	const gfloat               here[3] = { 1.0f, 0.1f, 1.0f };
	LrgLiquidTotals            there;
	LrgLiquidTotals            left;
	guint                      rock = add_box (grid, 0.0f, 0.0f, 0.0f, 4.0f, 4.0f, 4.0f);

	lrg_air_grid_set_shape_enabled (grid, rock, FALSE);
	flow = new_flow (NULL, grid);
	g_assert_cmpuint (lrg_liquid_flow_add_matter (flow, mud), ==, 0);
	g_assert_cmpuint (lrg_liquid_flow_add_matter (flow, dye), ==, 1);
	/* the same again is no other */
	g_assert_cmpuint (lrg_liquid_flow_add_matter (flow, mud), ==, 0);
	lrg_liquid_flow_fill (flow, here, 1.0f);
	g_assert_cmpfloat (lrg_liquid_flow_give_matter (flow, here, 1.0f, 0, 10.0), ==, 10.0);
	run (flow, 2.0, 1.0 / 60.0);
	lrg_air_grid_set_shape_enabled (grid, rock, TRUE);
	lrg_air_grid_update (grid);
	after = lrg_air_grid_ref_snapshot (grid);
	lrg_liquid_flow_set_snapshot (flow, after);
	lrg_liquid_flow_get_totals (flow, &there, &left);
	g_assert_cmpfloat (there.volume[0], ==, 0.0);
	g_assert_cmpfloat (there.matter[0], ==, 0.0);
	g_assert_cmpfloat_with_epsilon (left.volume[0], 16.0, 1e-3);
	g_assert_cmpfloat_with_epsilon (left.matter[0], 10.0, 1e-6);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/liquid/cargo/books", test_books);
	g_test_add_func ("/liquid/cargo/buried", test_buried);
	g_test_add_func ("/liquid/cargo/fay", test_fay);
	g_test_add_func ("/liquid/cargo/warm", test_warm);
	g_test_add_func ("/liquid/cargo/pool", test_pool);
	g_test_add_func ("/liquid/cargo/falls", test_falls);
	g_test_add_func ("/liquid/cargo/nonsense", test_nonsense);
	return g_test_run ();
}
