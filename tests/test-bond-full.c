/* test-bond-full.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Rooms and tanks whose last air goes: a pocket of nothing has to be as calm as one of
 * forty cubic metres, at any step.  And places made at random, where no wave may come
 * out of nothing.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G   (9.81)
#define RHO (998.2)
#define P0  (101325.0)

typedef struct
{
	LrgAirGrid     *grid;
	LrgAirSnapshot *snap;
	LrgAirGas      *gas;
	LrgLiquidFlow  *flow;
	LrgBond        *bond;
	gboolean        dirty;          /* its water carries mud, salt and heat */
} Place;

#define MUD  (5.0f)                 /* kg/m3 */
#define SALT (20.0f)
#define WARM (330.0f)               /* K */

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
	return lrg_air_grid_add_box (grid, half, m, 1);
}

static void
place_finish (Place *p)
{
	while (lrg_air_grid_update (p->grid))
		;
	p->snap = lrg_air_grid_ref_snapshot (p->grid);
	p->gas = lrg_air_gas_new (p->snap);
	p->flow = lrg_liquid_flow_new (NULL, p->snap, 1, NULL, NULL);
	p->bond = lrg_bond_new ();
	lrg_bond_set_air (p->bond, p->gas);
	lrg_bond_set_flow (p->bond, p->flow, NULL);
	if (p->dirty)
	{
		g_autoptr(LrgLiquidMatter) mud = lrg_liquid_matter_new_preset ("mud");
		g_autoptr(LrgLiquidMatter) salt = lrg_liquid_matter_new_preset ("salt");
		const gfloat               with[3] = { MUD, SALT, 0.0f };

		g_assert_cmpuint (lrg_liquid_flow_add_matter (p->flow, mud), ==, 0);
		g_assert_cmpuint (lrg_liquid_flow_add_matter (p->flow, salt), ==, 1);
		lrg_liquid_flow_set_added (p->flow, WARM, with);
	}
}

/* All that came brought so much mud, salt and warmth, and has it still or took it
 * along, whatever presses on it and wherever it was squeezed. */
static void
check_cargo (Place       *p,
             const gchar *when)
{
	LrgLiquidTotals now;
	LrgLiquidTotals left;
	gdouble         added;
	gdouble         out;
	gdouble         spilled;

	if (!p->dirty)
		return;
	lrg_liquid_flow_get_totals (p->flow, &now, &left);
	lrg_liquid_flow_get_passed_volume (p->flow, &added, &out, &spilled);
	g_test_message ("%s: %.6f kg of mud for %.6f, %.6f of salt for %.6f, %.3f K", when, now.matter[0] + left.matter[0], MUD * added,
	                now.matter[1] + left.matter[1], SALT * added, now.temperature);
	g_assert_cmpfloat (fabs (now.matter[0] + left.matter[0] - MUD * added), <, 1e-6 * MUD * added);
	g_assert_cmpfloat (fabs (now.matter[1] + left.matter[1] - SALT * added), <, 1e-6 * SALT * added);
	g_assert_cmpfloat (fabs (now.temperature - WARM), <, 0.01);
}

static void
place_step (Place   *p,
            gdouble  dt)
{
	lrg_bond_step (p->bond, dt);
	(void) lrg_liquid_flow_advance (p->flow, (gfloat) dt);
	lrg_air_gas_step (p->gas, dt);
}

static void
place_end (Place *p)
{
	g_clear_object (&p->bond);
	g_clear_object (&p->flow);
	g_clear_object (&p->gas);
	g_clear_pointer (&p->snap, lrg_air_snapshot_unref);
	g_clear_object (&p->grid);
}

/* kg of water that is, or has gone. */
static gdouble
water_of (Place *p)
{
	LrgBondLedger l;

	lrg_bond_get_ledger (p->bond, &l);
	return l.liquid[0] + l.liquid_left[0] - l.liquid_made[0];
}

/* The water in a box: how high it stands in a middle of its cells, and J of its motion. */
static gdouble
motion_of (Place        *p,
           const gfloat *min,
           const gfloat *size)
{
	const guint nx = (guint) (size[0] * 4.0f);
	const guint nz = (guint) (size[2] * 4.0f);
	gdouble     sum = 0.0;
	guint       i;

	for (i = 0; i < nx * nz; i++)
	{
		const gfloat    at[3] = { min[0] + 0.25f * ((gfloat) (i % nx) + 0.5f), min[1] + 0.3f, min[2] + 0.25f * ((gfloat) (i / nx) + 0.5f) };
		LrgLiquidSample s;

		if (!lrg_liquid_field_sample (LRG_LIQUID_FIELD (p->flow), at, &s))
			continue;
		g_assert_true (isfinite (s.surface) && isfinite (s.velocity[0]) && isfinite (s.velocity[2]));
		sum += 0.5 * RHO * 0.0625 * (s.surface - s.floor) * (s.velocity[0] * s.velocity[0] + s.velocity[2] * s.velocity[2]);
	}
	return sum;
}

/* The cabin of examples/air-water in its basin: open below, with a vent of 7 cm in the roof,
 * already half full. */
static void
cabin_begin (Place    *p,
             gfloat    vent,
             gboolean  dirty)
{
	const gfloat min[3] = { -4.25f, 0.0f, -2.25f };
	const gfloat size[3] = { 9.0f, 4.5f, 4.5f };
	const gfloat out[3] = { 0.3f, 0.5f, 0.0f };
	const gfloat in[3] = { -2.8f, 1.1f, 0.0f };
	const gfloat from[3] = { -1.3f, vent, -0.6f };
	const gfloat to[3] = { -1.3f, 3.94f, -0.6f };
	LrgBondWay   way;

	memset (p, 0, sizeof *p);
	p->dirty = dirty;
	p->grid = lrg_air_grid_new (min, size, 0.125f);
	lrg_air_grid_set_open_sides (p->grid, LRG_AIR_SIDE_Y_MAX);
	(void) box (p->grid, -4.0f, 0.0f, -2.0f, 4.5f, 3.75f, -1.75f);
	(void) box (p->grid, -4.0f, 0.0f, 1.25f, 4.5f, 3.75f, 1.5f);
	(void) box (p->grid, -4.0f, 0.0f, -1.75f, -3.75f, 3.75f, 1.25f);
	(void) box (p->grid, 4.25f, 0.0f, -1.75f, 4.5f, 3.75f, 1.25f);
	/* its floor with a hatch of 75 x 50 cm, roof and walls */
	(void) box (p->grid, -3.25f, 0.75f, -1.25f, -2.5f, 1.0f, 0.75f);
	(void) box (p->grid, -1.75f, 0.75f, -1.25f, -0.75f, 1.0f, 0.75f);
	(void) box (p->grid, -2.5f, 0.75f, -1.25f, -1.75f, 1.0f, -0.5f);
	(void) box (p->grid, -2.5f, 0.75f, 0.0f, -1.75f, 1.0f, 0.75f);
	(void) box (p->grid, -3.25f, 2.5f, -1.25f, -0.75f, 2.75f, 0.75f);
	(void) box (p->grid, -3.25f, 1.0f, -1.25f, -3.0f, 2.5f, 0.75f);
	(void) box (p->grid, -1.0f, 1.0f, -1.25f, -0.75f, 2.5f, 0.75f);
	(void) box (p->grid, -3.0f, 1.0f, -1.25f, -1.0f, 2.5f, -1.0f);
	(void) box (p->grid, -3.0f, 1.0f, 0.5f, -1.0f, 2.5f, 0.75f);
	place_finish (p);
	(void) lrg_liquid_flow_fill (p->flow, out, 0.7f);
	(void) lrg_liquid_flow_add_volume (p->flow, in, 0.9f, 2.6f, NULL);
	place_step (p, 1.0 / 60.0);
	/* 2.8 m outside at once: its air is pressed together, and the vent opened */
	(void) lrg_liquid_flow_fill (p->flow, out, 0.74f);
	{
		const guint tap = lrg_liquid_flow_add_source (p->flow, out, 1.5f, 4.0f, NULL);
		guint       i;

		for (i = 0; i < 60u * 10u; i++)
			place_step (p, 1.0 / 60.0);
		lrg_liquid_flow_set_source_rate (p->flow, tap, 0.0f);
		for (i = 0; i < 60u * 60u; i++)
			place_step (p, 1.0 / 60.0);
	}
	lrg_bond_way_init (&way, 0, from, 0, to, 0.07f, 1.5f);
	(void) lrg_bond_add_way (p->bond, &way, FALSE);
}

/* The vent takes all of the air, at steps from a two-hundredth to half a second: the pressure
 * goes down to that of the water, and the basin outside stays as it is. */
static void
test_vent (void)
{
	static const gdouble steps[5] = { 0.005, 1.0 / 60.0, 0.05, 0.1, 0.5 };
	const gfloat         min[3] = { -4.25f, 0.0f, -2.25f };
	const gfloat         size[3] = { 9.0f, 4.5f, 4.5f };
	const gfloat         inside[3] = { -2.0f, 2.35f, -0.5f };
	const gfloat         outside[3] = { 1.0f, 0.5f, 0.0f };
	const gfloat         floor[3] = { -2.8f, 1.05f, -0.8f };
	guint                k;

	for (k = 0; k < G_N_ELEMENTS (steps); k++)
	{
		Place           p;
		LrgLiquidSample s;
		LrgAirSample    air;
		guint           room;
		gdouble         t;
		gdouble         low = 1e9;
		gdouble         high = 0.0;
		gdouble         motion = 0.0;
		gdouble         before;
		gdouble         basin[2] = { 1e9, 0.0 };

		cabin_begin (&p, 2.499f, k == 1 || k == 3);
		room = lrg_air_snapshot_get_room_at (p.snap, inside);
		before = water_of (&p);
		for (t = 0.0; t < 40.0; t += steps[k])
		{
			place_step (&p, steps[k]);
			g_assert_true (lrg_air_gas_get_room (p.gas, room, &air));
			g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (p.flow), outside, &s));
			if (t < 3.0)
				continue;
			low = MIN (low, (gdouble) air.pressure);
			high = MAX (high, (gdouble) air.pressure);
			basin[0] = MIN (basin[0], (gdouble) s.surface);
			basin[1] = MAX (basin[1], (gdouble) s.surface);
			motion = MAX (motion, motion_of (&p, min, size));
		}
		g_test_message ("steps of %g s: %.0f to %.0f hPa, basin %.3f to %.3f m, never more than %.0f J", steps[k], 0.01 * low, 0.01 * high, basin[0],
		                basin[1], motion);
		/* before, this went from 1 to 6000 bar */
		g_assert_cmpfloat (low, >, 0.85 * P0);
		g_assert_cmpfloat (high, <, 1.35 * P0);
		g_assert_cmpfloat (motion, <, 200.0);
		g_assert_cmpfloat (fabs (water_of (&p) - before), <, 0.05);
		check_cargo (&p, "the cabin");
		g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (p.flow), floor, &s));
		/* a vent of 7 cm is slower when it is only asked twice a second */
		g_assert_cmpfloat (s.surface, >, steps[k] > 0.3 ? 2.35f : 2.49f);
		if (k == 1)
		{
			g_assert_true (lrg_liquid_field_sample (LRG_LIQUID_FIELD (p.flow), outside, &s));
			physics_check ("bond", "Pressure under the roof of a cabin whose vent has let all air out", "p0 + rho g h", "hPa",
			               0.01 * (P0 + RHO * G * (s.surface - 2.5)), 0.01 * air.pressure, 4.0);
			g_assert_cmpfloat (motion_of (&p, min, size), <, 10.0);
		}
		place_end (&p);
	}
}

/* Water that is let into a room below through a hole in its wall comes against the air in it, and
 * swings: as an ideal gas on a plug of water, and dies away. */
static void
test_cushion (void)
{
	guint k;
	gdouble peak[3];

	for (k = 0; k < 3; k++)
	{
		static const gdouble steps[3] = { 0.002, 1.0 / 60.0, 0.1 };
		const gfloat         tank_at[3] = { 0.0f, 10.0f, 0.0f };
		const gfloat         low_at[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat         bottom[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat         top[3] = { 0.0f, 0.9999f, 0.0f };
		const gfloat         out[3] = { 1.0f, 13.0f, 0.0f };
		const gfloat         above[3] = { 0.0f, 2.0f, 0.0f };
		const gfloat         sky[3] = { 0.0f, 12.02f, 0.0f };
		g_autoptr(LrgBond)   bond = lrg_bond_new ();
		LrgBondWay           way;
		LrgBondVessel        v;
		guint                high;
		guint                below;
		gdouble              t;

		high = lrg_bond_add_vessel (bond, tank_at, 4.0, 2.0, NULL);
		below = lrg_bond_add_vessel (bond, low_at, 1.0, 1.0, NULL);
		(void) lrg_bond_fill (bond, high, 0, 4.0 * RHO, 293.15);
		lrg_bond_way_init (&way, high, above, 0, sky, 0.3f, 0.0f);
		(void) lrg_bond_add_way (bond, &way, FALSE);
		lrg_bond_way_init (&way, high, bottom, below, bottom, 0.05f, 10.0f);
		(void) lrg_bond_add_way (bond, &way, FALSE);
		lrg_bond_way_init (&way, below, top, 0, out, 0.02f, 13.0f);
		(void) lrg_bond_add_way (bond, &way, FALSE);
		peak[k] = 0.0;
		for (t = 0.0; t < 400.0; t += steps[k])
		{
			lrg_bond_step (bond, steps[k]);
			g_assert_true (lrg_bond_get_vessel (bond, below, &v));
			peak[k] = MAX (peak[k], (gdouble) v.air.pressure);
		}
		/* it is full, and stands under the weight of the pipe */
		g_assert_cmpfloat (fabs (v.air.pressure - (P0 + RHO * G * 9.75)), <, 0.02 * v.air.pressure);
	}
	g_test_message ("a tank that fills to the brim under 10 m of pipe: at most %.3f, %.3f and %.3f bar", 1e-5 * peak[0], 1e-5 * peak[1], 1e-5 * peak[2]);
	for (k = 0; k < 3; k++)
	{
		/* what the pipe's water has of speed goes into the last air: more than the weight, and less than
		 * Joukowsky's rho c v of a pipe that is shut at once, 14.8 bar for each m/s */
		g_assert_cmpfloat (peak[k], >, P0 + RHO * G * 9.75);
		g_assert_cmpfloat (peak[k], <, 10e5);
		g_assert_cmpfloat (fabs (peak[k] / peak[0] - 1.0), <, 0.15);
	}
}

/* A valve lets a long column of water run against the air in a small tank: it is pressed together far
 * beyond the weight of the water, until that stands.  What the water gains on its way is what the air
 * takes up: p_r (v0 - v) = p0 v0 ((v0 / v)^(g - 1) - 1) / (g - 1). */
static void
test_trapped (void)
{
	const gfloat       high[3] = { 0.0f, 20.0f, 0.0f };
	const gfloat       low[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat       bottom[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat       top[3] = { 0.0f, 2.0f, 0.0f };
	const gfloat       sky[3] = { 0.0f, 22.02f, 0.0f };
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const gdouble      drives = P0 + RHO * G * 20.5;
	gdouble            most = 0.0;
	gdouble            a = 1e-3;
	gdouble            b = 1.0;
	LrgBondWay         way;
	LrgBondVessel      v;
	guint              tank;
	guint              small;
	guint              i;

	tank = lrg_bond_add_vessel (bond, high, 100.0, 2.0, NULL);
	small = lrg_bond_add_vessel (bond, low, 1.0, 0.5, NULL);
	/* no warmth goes into its walls so soon */
	lrg_bond_set_heat (bond, small, 0.0, 0.0);
	(void) lrg_bond_fill (bond, tank, 0, 50.0 * RHO, 293.15);
	lrg_bond_way_init (&way, tank, top, 0, sky, 0.5f, 0.0f);
	(void) lrg_bond_add_way (bond, &way, FALSE);
	lrg_bond_way_init (&way, tank, bottom, small, bottom, 0.5f, 20.0f);
	way.loss = 0.01f;
	way.roughness = 0.0f;
	(void) lrg_bond_add_way (bond, &way, TRUE);
	for (i = 0; i < 60u * 20u; i++)
	{
		lrg_bond_step (bond, 1.0 / 60.0);
		g_assert_true (lrg_bond_get_vessel (bond, small, &v));
		most = MAX (most, (gdouble) v.air.pressure);
	}
	/* the share of the room that is left when all speed is gone */
	for (i = 0; i < 80; i++)
	{
		const gdouble c = 0.5 * (a + b);

		if (drives * (1.0 - c) > P0 * (pow (c, -0.4) - 1.0) / 0.4)
			b = c;
		else
			a = c;
	}
	physics_check ("bond", "Air that 20 m of water in a pipe run against, from 20 m above: at most", "energy, as Martin 1976", "bar", 1e-5 * P0 * pow (a, -1.4),
	               1e-5 * most, 1.0);
	g_assert_cmpfloat (most, >, 1.5 * drives);
}

/* A wall for the water, the air and what floats. */
static void
wall (Place            *p,
      LrgDynamicsWorld *world,
      gfloat            x0,
      gfloat            y0,
      gfloat            z0,
      gfloat            x1,
      gfloat            y1,
      gfloat            z1)
{
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (0.5f * (x1 - x0), 0.5f * (y1 - y0), 0.5f * (z1 - z0));
	const gfloat               at[3] = { 0.5f * (x0 + x1), 0.5f * (y0 + y1), 0.5f * (z0 + z1) };
	guint                      id;

	(void) box (p->grid, x0, y0, z0, x1, y1, z1);
	g_assert_true (lrg_dynamics_world_add_body (world, shape, LRG_DYNAMICS_BODY_STATIC, 0.0f, at, NULL, &id, NULL));
}

/* Rooms, holes, vents, taps, crates and doors at random in a tank of water, at steps of every length.  Nothing is
 * lost, nothing is not a number, no pressure is absurd, and once nobody does anything more, what moves
 * becomes less. */
static void
random_place (guint   seed,
              gdouble seconds)
{
	const gfloat               min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat               size[3] = { 6.0f, 4.0f, 4.0f };
	const gfloat               down[3] = { 0.0f, (gfloat) -G, 0.0f };
	g_autoptr(GRand)           rand = g_rand_new_with_seed (seed);
	g_autoptr(LrgDynamicsWorld) world = lrg_dynamics_world_new ();
	g_autoptr(LrgBuoyancy)     buoyancy = lrg_buoyancy_new (world);
	g_autoptr(LrgPhysicsShape) crate = lrg_physics_shape_new_box (0.2f, 0.2f, 0.2f);
	Place                      p;
	const gfloat               x0 = 1.0f + 0.25f * (gfloat) g_rand_int_range (rand, 0, 6);
	const gfloat               y0 = 0.25f * (gfloat) g_rand_int_range (rand, 1, 4);
	const gfloat               high = 0.25f * (gfloat) g_rand_int_range (rand, 3, 7);
	const gfloat               hole = 0.25f * (gfloat) g_rand_int_range (rand, 1, 4);
	const gfloat               out[3] = { 0.5f, 0.2f, 0.5f };
	const gfloat               block[3] = { 0.62f, 2.0f, 3.4f };
	gdouble                    t = 0.0;
	gdouble                    before = 0.0;
	gdouble                    added;
	gdouble                    motion[2] = { 0.0, 0.0 };
	guint                      weight[2] = { 0, 0 };
	guint                      door;
	guint                      tap;
	guint                      id;
	guint                      k;

	memset (&p, 0, sizeof p);
	p.dirty = (seed & 1u) != 0;
	p.grid = lrg_air_grid_new (min, size, 0.125f);
	lrg_air_grid_set_open_sides (p.grid, LRG_AIR_SIDE_Y_MAX);
	/* a basin, and in it a box 2 m long with a hole in its floor and one in its side that has a door */
	wall (&p, world, 0.0f, 0.0f, 0.0f, 6.0f, 3.5f, 0.25f);
	wall (&p, world, 0.0f, 0.0f, 3.75f, 6.0f, 3.5f, 4.0f);
	wall (&p, world, 0.0f, 0.0f, 0.0f, 0.25f, 3.5f, 4.0f);
	wall (&p, world, 5.75f, 0.0f, 0.0f, 6.0f, 3.5f, 4.0f);
	wall (&p, world, x0, y0, 1.0f, x0 + 1.0f, y0 + 0.25f, 3.0f);
	wall (&p, world, x0 + 1.0f + hole, y0, 1.0f, x0 + 2.0f, y0 + 0.25f, 3.0f);
	wall (&p, world, x0, y0 + 0.25f + high, 1.0f, x0 + 2.0f, y0 + 0.5f + high, 3.0f);
	wall (&p, world, x0, y0, 0.75f, x0 + 2.0f, y0 + 0.5f + high, 1.0f);
	wall (&p, world, x0, y0, 3.0f, x0 + 2.0f, y0 + 0.5f + high, 3.25f);
	wall (&p, world, x0 - 0.25f, y0, 0.75f, x0, y0 + 0.5f + high, 3.25f);
	wall (&p, world, x0 + 2.0f, y0 + 0.75f, 0.75f, x0 + 2.25f, y0 + 0.5f + high, 3.25f);
	door = box (p.grid, x0 + 2.0f, y0, 0.75f, x0 + 2.25f, y0 + 0.75f, 3.25f);
	{
		const gfloat               ground[3] = { 3.0f, -0.5f, 2.0f };
		g_autoptr(LrgPhysicsShape) slab = lrg_physics_shape_new_box (3.0f, 0.5f, 2.0f);

		g_assert_true (lrg_dynamics_world_add_body (world, slab, LRG_DYNAMICS_BODY_STATIC, 0.0f, ground, NULL, &id, NULL));
	}
	place_finish (&p);
	lrg_dynamics_world_set_gravity (world, down, NULL);
	lrg_buoyancy_add_field (buoyancy, LRG_LIQUID_FIELD (p.flow));
	g_assert_true (lrg_dynamics_world_add_body (world, crate, LRG_DYNAMICS_BODY_DYNAMIC, (gfloat) g_rand_double_range (rand, 10.0, 50.0), block, NULL, &id, NULL));
	(void) lrg_liquid_flow_fill (p.flow, out, 0.2f);
	{
		const gfloat from[3] = { x0 + 0.4f, y0 + 0.25f + high - (gfloat) g_rand_double_range (rand, 0.001, 0.2), 1.6f };
		const gfloat to[3] = { x0 + 0.4f, 3.9f, 1.6f };
		LrgBondWay   way;

		lrg_bond_way_init (&way, 0, from, 0, to, (gfloat) g_rand_double_range (rand, 0.02, 0.15), 3.9f - from[1]);
		(void) lrg_bond_add_way (p.bond, &way, FALSE);
	}
	tap = lrg_liquid_flow_add_source (p.flow, out, 0.5f, (gfloat) g_rand_double_range (rand, 0.5, 2.0), NULL);
	added = g_rand_double_range (rand, 0.2, 0.4) * seconds;
	for (k = 0; t < seconds; k++)
	{
		/* a millisecond to half a second, mostly a frame */
		const gdouble dt = g_rand_int_range (rand, 0, 4) > 0 ? 1.0 / 60.0 : pow (10.0, g_rand_double_range (rand, -3.0, -0.31));
		LrgBondLedger l;
		LrgAirSample  air;
		gdouble       e;
		guint         i;

		if ((t < added && t + dt >= added) || lrg_liquid_flow_get_volume (p.flow) > 48.0)
			lrg_liquid_flow_set_source_rate (p.flow, tap, 0.0f);
		/* the door opens and shuts for a while */
		if (t < 0.45 * seconds && k % 400u == 399u)
		{
			lrg_air_grid_set_shape_enabled (p.grid, door, k % 800u != 399u);
			while (lrg_air_grid_update (p.grid))
				;
			g_clear_pointer (&p.snap, lrg_air_snapshot_unref);
			p.snap = lrg_air_grid_ref_snapshot (p.grid);
			lrg_air_gas_set_snapshot (p.gas, p.snap);
			lrg_liquid_flow_set_snapshot (p.flow, p.snap);
		}
		g_assert_true (lrg_dynamics_world_step (world, (gfloat) MIN (dt, 0.05), NULL, NULL));
		place_step (&p, dt);
		t += dt;
		lrg_bond_get_ledger (p.bond, &l);
		g_assert_true (isfinite (l.energy) && isfinite (l.liquid[0]));
		for (i = 0; i < lrg_air_snapshot_get_n_rooms (p.snap); i++)
		{
			const LrgAirRoom *room = lrg_air_snapshot_get_room (p.snap, i);

			if (!lrg_air_gas_get_room (p.gas, room->id, &air))
				continue;
			g_assert_true (isfinite (air.pressure) && isfinite (air.temperature));
			if (air.pressure > 6.0 * P0 || air.pressure < 0.02 * P0)
				g_error ("place %u after %.2f s, step %g s: %.0f Pa", seed, t, dt, (gdouble) air.pressure);
		}
		if (k == 0)
			before = water_of (&p);
		e = motion_of (&p, min, size);
		/* two spans in which nobody does anything */
		if (t > 0.5 * seconds && t < 0.6 * seconds)
		{
			motion[0] += e;
			weight[0]++;
		}
		else if (t > 0.9 * seconds)
		{
			motion[1] += e;
			weight[1]++;
		}
	}
	motion[0] /= MAX (weight[0], 1u);
	motion[1] /= MAX (weight[1], 1u);
	g_test_message ("place %u: %.1f m3, %.3g J and later %.3g J, water off by %.2g kg", seed, lrg_liquid_flow_get_volume (p.flow), motion[0], motion[1],
	                water_of (&p) - before);
	/* it dies away, and waves in a basin take their time: 200 J in 20 tons are 14 cm/s */
	g_assert_cmpfloat (motion[1], <, MAX (motion[0], 200.0));
	g_assert_cmpfloat (fabs (water_of (&p) - before), <, 1e-6 * 48.0 * RHO);
	check_cargo (&p, "a place at random");
	lrg_buoyancy_remove_field (buoyancy, LRG_LIQUID_FIELD (p.flow));
	place_end (&p);
}

static void
test_random (void)
{
	/* LRG_TEST_LONG: an hour of them, for whoever changes something here */
	const gboolean all = g_getenv ("LRG_TEST_LONG") != NULL;
	guint          i;

	for (i = 0; i < (all ? 40u : 5u); i++)
		random_place (100u + i, all ? 90.0 : 60.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/bond/full/vent", test_vent);
	g_test_add_func ("/bond/full/cushion", test_cushion);
	g_test_add_func ("/bond/full/trapped", test_trapped);
	g_test_add_func ("/bond/full/random", test_random);
	return g_test_run ();
}
