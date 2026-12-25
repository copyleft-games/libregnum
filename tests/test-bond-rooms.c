/* test-bond-rooms.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgBond with the rooms of an LrgAirGas and the floors of an LrgLiquidFlow: air
 * that is trapped, floods that push it out, humidity, dew, fire in a room.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G   (9.81)
#define RHO (998.2)

typedef struct
{
	LrgAirGrid     *grid;
	LrgAirSnapshot *snap;
	LrgAirGas      *gas;
	LrgLiquidFlow  *flow;
	LrgBond        *bond;
} Place;

static void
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
	lrg_air_grid_add_box (grid, half, m, 1);
}

static void
place_begin (Place        *p,
             const gfloat *min,
             const gfloat *size,
             LrgAirSides   sides)
{
	memset (p, 0, sizeof *p);
	p->grid = lrg_air_grid_new (min, size, 0.125f);
	lrg_air_grid_set_open_sides (p->grid, sides);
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

typedef struct
{
	gdouble water;
	gdouble gas[LRG_AIR_N_SPECIES];
	gdouble energy;
	gdouble mass;
} Books;

static void
read_books (Place *p,
            Books *out)
{
	LrgBondLedger l;
	guint         i;

	lrg_bond_get_ledger (p->bond, &l);
	memset (out, 0, sizeof *out);
	out->water = l.liquid[0] + l.liquid_left[0] - l.liquid_made[0];
	out->mass = l.liquid[0];
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
	{
		out->gas[i] = l.gas[i] + l.gas_left[i] - l.gas_made[i];
		out->mass += l.gas[i];
	}
	out->energy = l.energy + l.energy_left - l.heat - l.work;
}

static void
compare_books (const Books *a,
               const Books *b,
               gdouble      within)
{
	guint i;

	g_test_message ("water %.3g kg, energy %.3g J of %.3g kg", b->water - a->water, b->energy - a->energy, a->mass);
	g_assert_cmpfloat (fabs (a->water - b->water), <, within * a->mass);
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		g_assert_cmpfloat (fabs (a->gas[i] - b->gas[i]), <, within * a->mass);
	g_assert_cmpfloat (fabs (a->energy - b->energy), <, within * a->mass * 1e6);
}

static gdouble
surface_at (Place *p,
            gfloat x,
            gfloat y,
            gfloat z)
{
	const gfloat    at[3] = { x, y, z };
	LrgLiquidSample s;

	return lrg_liquid_field_sample (LRG_LIQUID_FIELD (p->flow), at, &s) ? s.surface : -1e9;
}

/* A cabin of 4 x 2.5 x 4 m under the sea, whose surface is @deep over its floor, with
 * a hatch of 1 x 1 m in the floor; air can only get out at the hatch, or with
 * @vent through a pipe to the surface. */
static void
sink_cabin (Place   *p,
            gfloat   deep,
            gdouble  seconds,
            gboolean count)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 8.0f, 12.0f, 8.0f };
	gdouble      t;
	Books        before;
	Books        after;

	place_begin (p, min, size, (LrgAirSides) (LRG_AIR_SIDE_ALL & ~LRG_AIR_SIDE_Y_MIN));
	/* floor with the hatch, 2 m over the ground */
	box (p->grid, 1.75f, 1.75f, 1.75f, 3.5f, 2.0f, 6.25f);
	box (p->grid, 4.5f, 1.75f, 1.75f, 6.25f, 2.0f, 6.25f);
	box (p->grid, 3.5f, 1.75f, 1.75f, 4.5f, 2.0f, 3.5f);
	box (p->grid, 3.5f, 1.75f, 4.5f, 4.5f, 2.0f, 6.25f);
	box (p->grid, 1.75f, 4.5f, 1.75f, 6.25f, 4.75f, 6.25f);
	box (p->grid, 1.75f, 2.0f, 1.75f, 2.0f, 4.5f, 6.25f);
	box (p->grid, 6.0f, 2.0f, 1.75f, 6.25f, 4.5f, 6.25f);
	box (p->grid, 2.0f, 2.0f, 1.75f, 6.0f, 4.5f, 2.0f);
	box (p->grid, 2.0f, 2.0f, 6.0f, 6.0f, 4.5f, 6.25f);
	place_finish (p);
	lrg_liquid_flow_set_outer_level (p->flow, TRUE, 2.0f + deep);
	{
		const gfloat out[3] = { 0.5f, 0.5f, 0.5f };

		/* full outside at once, and the hatch shut by the air under it */
		(void) lrg_liquid_flow_fill (p->flow, out, 1.7f);
	}
	read_books (p, &before);
	for (t = 0.0; t < seconds; t += 1.0 / 60.0)
		place_step (p, 1.0 / 60.0);
	read_books (p, &after);
	if (count)
		compare_books (&before, &after, 1e-8);
}

static void
test_cabin (void)
{
	Place        p;
	const gfloat inside[3] = { 4.0f, 4.25f, 5.5f };
	LrgAirSample air;
	guint        room;
	gdouble      high;
	gdouble      level;
	const gdouble whole = 40.0;

	sink_cabin (&p, 6.0f, 90.0, TRUE);
	room = lrg_air_snapshot_get_room_at (p.snap, inside);
	g_assert_true (lrg_air_gas_get_room (p.gas, room, &air));
	level = surface_at (&p, 2.5f, 2.1f, 2.5f) - 2.0;
	/* p0 V T / T0 = (p0 + rho g (6 - x)) (V - 16 x), as warm as it is by then: pressing it
	 * together has warmed it, and the walls do not take all of that so soon */
	{
		const gdouble w = RHO * G;
		const gdouble c = 101325.0 + w * 6.0;
		const gdouble b = c + w * 2.5;

		high = (b - sqrt (b * b - 4.0 * w * 2.5 * (c - 101325.0 * air.temperature / 293.15))) / (2.0 * w);
	}
	g_test_message ("volume %g, pressure %g, temperature %g", whole, air.pressure, air.temperature);
	physics_check ("bond", "Water in a closed cabin of 2.5 m, open below, 6 m down", "ideal gas and hydrostatics", "m", high, level, 0.06);
	physics_check ("bond", "Pressure of its air", "p0 + rho g h", "hPa", 1e-2 * (101325.0 + RHO * G * (6.0 - level)), 1e-2 * air.pressure, 8.0);
	place_end (&p);
}

/* Two rooms, water pushed over by air: a gap under a wall joins a closed one with one
 * that is open above. */
static void
test_push (void)
{
	Place         p;
	const gfloat  min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat  size[3] = { 8.5f, 3.5f, 4.5f };
	const gfloat  left[3] = { 2.0f, 2.5f, 2.0f };
	const gfloat  right[3] = { 6.0f, 2.5f, 2.0f };
	LrgAirSample  a;
	LrgAirSample  b;
	gdouble       t;
	gdouble       ya;
	gdouble       yb;
	Books         before;
	Books         after;
	guint         room[2];

	place_begin (&p, min, size, LRG_AIR_SIDE_Y_MAX);
	/* walls 0.25 thick round two halls of 3.75 x 3 x 4, the second without a roof */
	box (p.grid, 0.0f, 0.0f, 0.0f, 8.5f, 0.25f, 4.5f);
	box (p.grid, 0.0f, 3.25f, 0.0f, 4.5f, 3.5f, 4.5f);
	box (p.grid, 0.0f, 0.0f, 0.0f, 0.25f, 3.5f, 4.5f);
	box (p.grid, 8.25f, 0.0f, 0.0f, 8.5f, 3.5f, 4.5f);
	box (p.grid, 0.0f, 0.0f, 0.0f, 8.5f, 3.5f, 0.25f);
	box (p.grid, 0.0f, 0.0f, 4.25f, 8.5f, 3.5f, 4.5f);
	/* the wall between, with 0.5 m open under it */
	box (p.grid, 4.0f, 0.75f, 0.0f, 4.5f, 3.5f, 4.5f);
	place_finish (&p);
	(void) lrg_liquid_flow_fill (p.flow, left, 1.5f);
	lrg_bond_step (p.bond, 1.0 / 60.0);
	room[0] = lrg_air_snapshot_get_room_at (p.snap, left);
	room[1] = lrg_air_snapshot_get_room_at (p.snap, right);
	g_assert_cmpuint (room[0], !=, room[1]);
	(void) lrg_air_gas_release (p.gas, room[0], LRG_AIR_NITROGEN, 6.0, 293.15);
	read_books (&p, &before);
	for (t = 0.0; t < 120.0; t += 1.0 / 60.0)
		place_step (&p, 1.0 / 60.0);
	read_books (&p, &after);
	compare_books (&before, &after, 1e-8);
	g_assert_true (lrg_air_gas_get_room (p.gas, room[0], &a));
	g_assert_true (lrg_air_gas_get_room (p.gas, room[1], &b));
	ya = surface_at (&p, 2.0f, 1.0f, 2.0f);
	yb = surface_at (&p, 6.5f, 1.0f, 2.0f);
	g_assert_cmpfloat (a.pressure - b.pressure, >, 2000.0);
	physics_check ("bond", "Levels in two halls with other pressures, joined under water", "p / (rho g)", "m", (a.pressure - b.pressure) / (RHO * G), yb - ya, 0.02);
	place_end (&p);
}

/* A cellar that is flooded through a pipe pushes its air out by a small hole. */
static void
test_vented (void)
{
	Place        p;
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 6.0f, 5.0f, 6.0f };
	const gfloat in[3] = { 3.0f, 1.0f, 3.0f };
	gdouble      t;
	gdouble      most = 0.0;
	gdouble      out;
	gdouble      into;
	guint        i;
	Books        before;
	Books        after;

	place_begin (&p, min, size, LRG_AIR_SIDE_Y_MAX);
	box (p.grid, 0.0f, 0.0f, 0.0f, 6.0f, 0.25f, 6.0f);
	box (p.grid, 0.0f, 0.0f, 0.0f, 0.25f, 3.0f, 6.0f);
	box (p.grid, 5.75f, 0.0f, 0.0f, 6.0f, 3.0f, 6.0f);
	box (p.grid, 0.0f, 0.0f, 0.0f, 6.0f, 3.0f, 0.25f);
	box (p.grid, 0.0f, 0.0f, 5.75f, 6.0f, 3.0f, 6.0f);
	/* the ceiling with a hole of 0.25 x 0.25 */
	box (p.grid, 0.0f, 2.75f, 0.0f, 1.0f, 3.0f, 6.0f);
	box (p.grid, 1.25f, 2.75f, 0.0f, 6.0f, 3.0f, 6.0f);
	box (p.grid, 1.0f, 2.75f, 0.0f, 1.25f, 3.0f, 1.0f);
	box (p.grid, 1.0f, 2.75f, 1.25f, 1.25f, 3.0f, 6.0f);
	place_finish (&p);
	place_step (&p, 1.0 / 60.0);
	g_assert_cmpuint (lrg_air_snapshot_get_n_openings (p.snap), >=, 1);
	(void) lrg_liquid_flow_add_source (p.flow, in, 0.3f, 0.2f, NULL);
	read_books (&p, &before);
	for (t = 0.0; t < 60.0; t += 1.0 / 60.0)
	{
		place_step (&p, 1.0 / 60.0);
		out = into = 0.0;
		for (i = 0; i < lrg_air_snapshot_get_n_openings (p.snap); i++)
		{
			gdouble a;
			gdouble b;

			(void) lrg_air_gas_get_flow (p.gas, i, &a, &b);
			out += lrg_air_snapshot_get_opening (p.snap, i)->normal[1] > 0.0f ? a - b : b - a;
			into += a;
		}
		most = t > 20.0 ? most + out / 60.0 : 0.0;
	}
	(void) into;
	physics_check ("bond", "Air that a flood of 0.2 m³/s pushes out of a cellar", "volume for volume", "kg/s", 0.2 * 1.199, most / 40.0, 0.01);
	read_books (&p, &after);
	compare_books (&before, &after, 1e-8);
	place_end (&p);
}

/* A closed bathroom becomes damp, a window in it steams up. */
static void
test_steam (void)
{
	Place         p;
	const gfloat  min[3] = { -1.0f, -1.0f, -1.0f };
	const gfloat  size[3] = { 6.0f, 5.0f, 6.0f };
	const gfloat  pot_at[3] = { 2.0f, 0.8f, 2.0f };
	const gfloat  before_pane[3] = { 0.2f, 1.5f, 2.0f };
	const gfloat  behind_pane[3] = { -0.8f, 1.5f, 2.0f };
	const gfloat  rim[3] = { 0.0f, 0.2f, 0.0f };
	const gfloat  over[3] = { 2.0f, 1.0f, 2.0f };
	g_autoptr(LrgVolatility) water = lrg_volatility_new_preset (NULL);
	LrgAirSample  cold;
	LrgAirSample  air;
	LrgBondWay    way;
	Books         a;
	Books         b;
	gdouble       dew;
	gdouble       temperature;
	gdouble       t;
	guint         pot;
	guint         pane;
	guint         room;

	place_begin (&p, min, size, LRG_AIR_SIDE_ALL);
	box (p.grid, -0.25f, -0.25f, -0.25f, 4.25f, 0.0f, 4.25f);
	box (p.grid, -0.25f, 3.0f, -0.25f, 4.25f, 3.25f, 4.25f);
	box (p.grid, -0.25f, 0.0f, -0.25f, 0.0f, 3.0f, 4.25f);
	box (p.grid, 4.0f, 0.0f, -0.25f, 4.25f, 3.0f, 4.25f);
	box (p.grid, 0.0f, 0.0f, -0.25f, 4.0f, 3.0f, 0.0f);
	box (p.grid, 0.0f, 0.0f, 4.0f, 4.0f, 3.0f, 4.25f);
	place_finish (&p);
	/* 5 C outside */
	lrg_air_sample_init_standard (&cold, 101325.0, 278.15, 0.8);
	lrg_air_gas_set_outside (p.gas, &cold);
	lrg_bond_step (p.bond, 1.0 / 60.0);
	pane = lrg_bond_add_pane (p.bond, before_pane, behind_pane, 1.0, 250.0, 8000.0);
	pot = lrg_bond_add_vessel (p.bond, pot_at, 0.0314, 0.2, NULL);
	lrg_bond_way_init (&way, pot, rim, 0, over, 0.2f, 0.0f);
	way.direction[1] = 1.0f;
	(void) lrg_bond_add_way (p.bond, &way, FALSE);
	(void) lrg_bond_fill (p.bond, pot, 0, 2.0, 353.15);
	read_books (&p, &a);
	/* the pane is cold and dry: 50 % at 20 C has its dew point at 9 C, the pane of single
	 * glass is near 9 too */
	lrg_bond_set_heat (p.bond, pot, 2000.0, 0.0);
	for (t = 0.0; t < 900.0; t += 1.0 / 30.0)
		place_step (&p, 1.0 / 30.0);
	room = lrg_air_snapshot_get_room_at (p.snap, over);
	g_assert_true (lrg_air_gas_get_room (p.gas, room, &air));
	g_assert_true (lrg_bond_get_pane (p.bond, pane, &dew, &temperature));
	g_test_message ("%.1f C, %.0f %% humid, dew %.1f g/m2 at %.1f C", air.temperature - 273.15,
	                100.0 * lrg_air_sample_get_fraction (&air, LRG_AIR_WATER_VAPOUR) * air.pressure
	                    / lrg_volatility_get_pressure (water, air.temperature), 1e3 * dew, temperature - 273.15);
	g_assert_cmpfloat (dew, >, 0.01);
	g_assert_cmpfloat (temperature, <, air.temperature);
	/* the fire out, the air of outside in: it dries */
	lrg_bond_set_heat (p.bond, pot, 0.0, 0.0);
	(void) lrg_bond_fill (p.bond, pot, 0, -5.0, 0.0);
	read_books (&p, &b);
	g_assert_cmpfloat (fabs (a.energy - b.energy), <, 2.0 * 1e7);     /* what was poured away */
	lrg_air_sample_init_standard (&air, 101325.0, 293.15, 0.2);
	for (t = 0.0; t < 3600.0; t += 0.1)
	{
		if (((guint) (t * 10.0)) % 100u == 0)
			(void) lrg_air_gas_fill (p.gas, room, &air);
		place_step (&p, 0.1);
	}
	g_assert_true (lrg_bond_get_pane (p.bond, pane, &dew, &temperature));
	g_assert_cmpfloat (dew, <, 1e-6);
	place_end (&p);
}

/* A tank of 4 x 3 x 4 m without any opening that is half full from one moment to the
 * next, and whose air has layers: they are all as warm as the air was.  Then 50 kW
 * under its ceiling: the air there is hot, and that over the water keeps to the
 * water. */
static void
test_half_full (void)
{
	const gfloat            min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat            size[3] = { 5.0f, 4.0f, 5.0f };
	const gfloat            in[3] = { 2.5f, 0.75f, 2.5f };
	g_autoptr(LrgAirLayers) layers = NULL;
	Place                   p;
	Books                   before;
	Books                   after;
	LrgAirSample            air;
	gdouble                 low = 0.0;
	gdouble                 high = 0.0;
	guint                   room;
	guint                   i;
	guint                   k;

	place_begin (&p, min, size, LRG_AIR_SIDE_ALL);
	box (p.grid, 0.25f, 0.25f, 0.25f, 4.75f, 0.5f, 4.75f);
	box (p.grid, 0.25f, 3.5f, 0.25f, 4.75f, 3.75f, 4.75f);
	box (p.grid, 0.25f, 0.5f, 0.25f, 0.5f, 3.5f, 4.75f);
	box (p.grid, 4.5f, 0.5f, 0.25f, 4.75f, 3.5f, 4.75f);
	box (p.grid, 0.5f, 0.5f, 0.25f, 4.5f, 3.5f, 0.5f);
	box (p.grid, 0.5f, 0.5f, 4.5f, 4.5f, 3.5f, 4.75f);
	place_finish (&p);
	room = lrg_air_snapshot_get_room_at (p.snap, in);
	layers = lrg_air_layers_new (p.gas);
	lrg_air_layers_set_snapshot (layers, p.snap);
	(void) lrg_liquid_flow_fill (p.flow, in, 2.0f);
	for (i = 0; i < 3900; i++)
	{
		place_step (&p, 1.0 / 60.0);
		lrg_air_layers_step (layers, 1.0 / 60.0);
		if (i < 300)
		{
			for (k = 0; k < lrg_air_layers_get_n_layers (layers, room); k++)
			{
				g_assert_true (lrg_air_layers_get_layer (layers, room, k, &air, NULL, NULL, NULL));
				g_assert_cmpfloat (fabs ((gdouble) air.temperature - 293.15), <, 2.0);
				g_assert_cmpfloat (fabs (air.pressure - 101325.0), <, 500.0);
			}
			if (i + 1u == 300)
				read_books (&p, &before);
			continue;
		}
		lrg_air_layers_heat (layers, room, 3.2, 50e3 / 60.0);
	}
	g_assert_cmpuint (lrg_air_layers_get_n_layers (layers, room), ==, 3);
	g_assert_true (lrg_air_layers_get_layer (layers, room, 0, &air, NULL, NULL, NULL));
	low = air.temperature - 273.15;
	g_assert_true (lrg_air_layers_get_layer (layers, room, 2, &air, NULL, NULL, NULL));
	high = air.temperature - 273.15;
	read_books (&p, &after);
	g_test_message ("a minute of 50 kW: %.1f C over the water, %.1f C under the ceiling; water %.3g kg", low, high,
	                after.water - before.water);
	g_assert_cmpfloat (low, >, 19.0);
	g_assert_cmpfloat (low, <, 60.0);
	g_assert_cmpfloat (high, >, low + 50.0);
	g_assert_cmpfloat (fabs (after.water - before.water), <, 1e-6);
	place_end (&p);
}

/* Closed rooms with a flood, a pot, a leak under water and a fire, for a long time and in
 * frames of every length. */
static void
test_long (void)
{
	static const gdouble steps[5] = { 0.001, 1.0 / 60.0, 0.5, 0.1, 0.033 };
	Place         p;
	const gfloat  min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat  size[3] = { 8.5f, 3.5f, 4.5f };
	const gfloat  left[3] = { 2.0f, 2.5f, 2.0f };
	const gfloat  leak[3] = { 2.0f, 0.4f, 2.0f };
	const gfloat  floor_right[3] = { 6.0f, 2.0f, 2.0f };
	const gfloat  pot_at[3] = { 6.0f, 2.0f, 1.0f };
	const gfloat  rim[3] = { 0.0f, 0.3f, 0.0f };
	const gfloat  over[3] = { 6.0f, 2.3f, 1.0f };
	LrgBondWay    way;
	Books         a;
	Books         b;
	guint         pot;
	guint         i;

	place_begin (&p, min, size, LRG_AIR_SIDE_NONE);
	box (p.grid, 0.0f, 0.0f, 0.0f, 8.5f, 0.25f, 4.5f);
	box (p.grid, 0.0f, 3.25f, 0.0f, 8.5f, 3.5f, 4.5f);
	box (p.grid, 0.0f, 0.0f, 0.0f, 0.25f, 3.5f, 4.5f);
	box (p.grid, 8.25f, 0.0f, 0.0f, 8.5f, 3.5f, 4.5f);
	box (p.grid, 0.0f, 0.0f, 0.0f, 8.5f, 3.5f, 0.25f);
	box (p.grid, 0.0f, 0.0f, 4.25f, 8.5f, 3.5f, 4.5f);
	box (p.grid, 4.0f, 1.0f, 0.0f, 4.5f, 3.5f, 4.5f);
	place_finish (&p);
	(void) lrg_liquid_flow_fill (p.flow, left, 1.2f);
	place_step (&p, 1.0 / 60.0);
	pot = lrg_bond_add_vessel (p.bond, pot_at, 0.1, 0.3, NULL);
	lrg_bond_way_init (&way, pot, rim, 0, over, 0.35f, 0.0f);
	way.direction[1] = 1.0f;
	(void) lrg_bond_add_way (p.bond, &way, FALSE);
	/* it pumps itself full again */
	lrg_bond_way_init (&way, 0, leak, pot, rim, 0.02f, 3.0f);
	way.pump_pressure = 3e4f;
	way.pump_flow = 2e-5f;
	(void) lrg_bond_add_way (p.bond, &way, FALSE);
	(void) lrg_bond_fill (p.bond, pot, 0, 10.0, 350.0);
	lrg_bond_set_heat (p.bond, pot, 3000.0, 5.0);
	lrg_bond_pour (p.bond, floor_right, (guint) lrg_bond_find_liquid (p.bond, "petrol"), 0.5, 293.15);
	(void) lrg_bond_find_liquid (p.bond, "petrol");
	read_books (&p, &a);
	for (i = 0; i < 6000; i++)
	{
		if (i % 500 == 100)
			lrg_bond_release (p.bond, leak, LRG_AIR_PROPANE, 0.01, 290.0, 0.005);
		if (i == 1000)
			(void) lrg_bond_ignite (p.bond, floor_right, 3.0);
		place_step (&p, steps[i % 5]);
	}
	read_books (&p, &b);
	compare_books (&a, &b, 1e-7);
	place_end (&p);
}

/* Gas that leaks into a closed room and is lit, and a fire of wood: the ledger has what
 * they made, with layers and without. */
static void
test_burns (gconstpointer data)
{
	Place         p;
	const gfloat  min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat  size[3] = { 4.5f, 3.0f, 4.5f };
	const gfloat  in[3] = { 2.0f, 1.0f, 2.0f };
	g_autoptr(LrgAirLayers) layers = NULL;
	LrgBondLedger l;
	Books         a;
	Books         b;
	guint         room;
	guint         i;

	place_begin (&p, min, size, LRG_AIR_SIDE_NONE);
	box (p.grid, 0.0f, 0.0f, 0.0f, 4.5f, 0.25f, 4.5f);
	box (p.grid, 0.0f, 2.75f, 0.0f, 4.5f, 3.0f, 4.5f);
	box (p.grid, 0.0f, 0.0f, 0.0f, 0.25f, 3.0f, 4.5f);
	box (p.grid, 4.25f, 0.0f, 0.0f, 4.5f, 3.0f, 4.5f);
	box (p.grid, 0.0f, 0.0f, 0.0f, 4.5f, 3.0f, 0.25f);
	box (p.grid, 0.0f, 0.0f, 4.25f, 4.5f, 3.0f, 4.5f);
	place_finish (&p);
	if (data != NULL)
	{
		layers = lrg_air_layers_new (p.gas);
		lrg_air_layers_set_snapshot (layers, p.snap);
	}
	place_step (&p, 1.0 / 60.0);
	room = lrg_air_snapshot_get_room_at (p.snap, in);
	g_assert_cmpfloat (lrg_air_gas_release (p.gas, room, LRG_AIR_PROPANE, 3.0, 293.15), >, 2.9);
	if (layers != NULL)
		lrg_air_layers_stir (layers, room, 1.0);
	for (i = 0; i < 60; i++)
	{
		place_step (&p, 1.0 / 60.0);
		if (layers != NULL)
			lrg_air_layers_step (layers, 1.0 / 60.0);
	}
	read_books (&p, &a);
	if (layers != NULL)
	{
		gboolean lit = FALSE;

		/* it has begun to part: where it is neither too thin nor too rich */
		for (i = 0; i < 25 && !lit; i++)
			lit = lrg_air_layers_ignite (layers, room, 0.3 + 0.1 * i);
		g_assert_true (lit);
	}
	else
		g_assert_true (lrg_air_gas_ignite (p.gas, room));
	for (i = 0; i < 120; i++)
	{
		place_step (&p, 1.0 / 60.0);
		if (layers != NULL)
			lrg_air_layers_step (layers, 1.0 / 60.0);
	}
	lrg_bond_get_ledger (p.bond, &l);
	g_test_message ("%.2f kg of propane burnt, %.3g J", -l.gas_made[LRG_AIR_PROPANE], l.heat);
	g_assert_cmpfloat (l.gas_made[LRG_AIR_PROPANE], <, -0.5);
	g_assert_cmpfloat (l.gas_made[LRG_AIR_CARBON_DIOXIDE], >, 1.5);
	g_assert_cmpfloat (l.heat, >, 2e7);
	read_books (&p, &b);
	compare_books (&a, &b, 1e-7);
	/* wood brings something of its own */
	if (layers == NULL)
	{
		LrgAirSample fresh;

		lrg_air_sample_init_standard (&fresh, 101325.0, 293.15, 0.5);
		(void) lrg_air_gas_fill (p.gas, room, &fresh);
		read_books (&p, &a);
		g_assert_cmpfloat (lrg_air_gas_burn (p.gas, room, 1e7, 0.02), >, 9e6);
		read_books (&p, &b);
		compare_books (&a, &b, 1e-7);
	}
	lrg_bond_get_ledger (p.bond, &l);
	{
		gdouble made = 0.0;

		for (i = 0; i < LRG_BOND_MAX_LIQUIDS; i++)
			made += l.liquid_made[i];
		for (i = 0; i < LRG_AIR_N_SPECIES; i++)
			made += l.gas_made[i];
		g_assert_cmpfloat (fabs (made), <, 1e-9);
	}
	place_end (&p);
}

/* Two that divide the air of the same rooms: the last one says what is where, also
 * when the one before it goes.  A tank with little in it draws from under the hot
 * ceiling. */
static void
test_two_layers (void)
{
	const gfloat min[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat size[3] = { 5.0f, 4.0f, 5.0f };
	const gfloat in[3] = { 2.5f, 0.75f, 2.5f };
	const gfloat below[3] = { 2.5f, -20.0f, 2.5f };
	const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };
	gdouble      kelvin[3];
	guint        i;
	guint        k;

	/* at the ceiling, that with another one gone, at the floor */
	for (i = 0; i < 3; i++)
	{
		const gfloat            mouth[3] = { 2.5f, i < 2 ? 3.3f : 0.6f, 2.5f };
		g_autoptr(LrgAirLayers) older = NULL;
		g_autoptr(LrgAirLayers) layers = NULL;
		Place                   p;
		LrgAirSample            air;
		LrgBondVessel           v;
		LrgBondWay              way;
		guint                   room;
		guint                   tank;

		place_begin (&p, min, size, LRG_AIR_SIDE_ALL);
		box (p.grid, 0.25f, 0.25f, 0.25f, 4.75f, 0.5f, 4.75f);
		box (p.grid, 0.25f, 3.5f, 0.25f, 4.75f, 3.75f, 4.75f);
		box (p.grid, 0.25f, 0.5f, 0.25f, 0.5f, 3.5f, 4.75f);
		box (p.grid, 4.5f, 0.5f, 0.25f, 4.75f, 3.5f, 4.75f);
		box (p.grid, 0.5f, 0.5f, 0.25f, 4.5f, 3.5f, 0.5f);
		box (p.grid, 0.5f, 0.5f, 4.5f, 4.5f, 3.5f, 4.75f);
		place_finish (&p);
		room = lrg_air_snapshot_get_room_at (p.snap, in);
		if (i == 1)
			older = lrg_air_layers_new (p.gas);
		layers = lrg_air_layers_new (p.gas);
		g_clear_object (&older);
		lrg_air_layers_set_snapshot (layers, p.snap);
		for (k = 0; k < 600; k++)
		{
			lrg_air_layers_heat (layers, room, 3.2, 50e3 / 60.0);
			place_step (&p, 1.0 / 60.0);
			lrg_air_layers_step (layers, 1.0 / 60.0);
		}
		lrg_air_sample_init_standard (&air, 1000.0, 293.15, 0.0);
		tank = lrg_bond_add_vessel (p.bond, below, 0.1, 1.0, &air);
		lrg_bond_set_heat (p.bond, tank, 0.0, 0.0);
		lrg_bond_way_init (&way, 0, mouth, tank, origin, 0.02f, 0.0f);
		(void) lrg_bond_add_way (p.bond, &way, FALSE);
		for (k = 0; k < 60; k++)
		{
			place_step (&p, 1.0 / 60.0);
			lrg_air_layers_step (layers, 1.0 / 60.0);
		}
		g_assert_true (lrg_bond_get_vessel (p.bond, tank, &v));
		g_assert_cmpfloat (v.air.pressure, >, 20e3);
		kelvin[i] = v.air.temperature;
		place_end (&p);
	}
	g_test_message ("from the ceiling %.1f K, with the other gone %.1f K, from the floor %.1f K", kelvin[0], kelvin[1], kelvin[2]);
	g_assert_cmpfloat (kelvin[0], ==, kelvin[1]);
	g_assert_cmpfloat (kelvin[0], >, kelvin[2] + 20.0);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/bond/rooms/cabin", test_cabin);
	g_test_add_func ("/bond/rooms/push", test_push);
	g_test_add_func ("/bond/rooms/vented", test_vented);
	g_test_add_func ("/bond/rooms/steam", test_steam);
	g_test_add_func ("/bond/rooms/half-full", test_half_full);
	g_test_add_func ("/bond/rooms/two-layers", test_two_layers);
	g_test_add_func ("/bond/rooms/long", test_long);
	g_test_add_data_func ("/bond/rooms/burns/even", NULL, test_burns);
	g_test_add_data_func ("/bond/rooms/burns/layers", "", test_burns);
	return g_test_run ();
}
