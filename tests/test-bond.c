/* test-bond.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Vessels, pipes and what passes between liquid and air, against formulas and
 * measurements, and the books: nothing appears and nothing is lost.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

#define G   (9.81)
#define RHO (998.2)

static const gfloat origin[3] = { 0.0f, 0.0f, 0.0f };

static guint
add_tank (LrgBond *bond,
          gfloat   x,
          gfloat   y,
          gdouble  area,
          gdouble  height,
          gdouble  water)       /* m */
{
	const gfloat at[3] = { x, y, 0.0f };
	const guint  tank = lrg_bond_add_vessel (bond, at, area, height, NULL);

	g_assert_cmpuint (tank, !=, 0);
	/* these are about pressure, not about heat */
	lrg_bond_set_heat (bond, tank, 0.0, 0.0);
	if (water > 0.0)
		g_assert_cmpfloat_with_epsilon (lrg_bond_fill (bond, tank, 0, water * area * RHO, 293.15), water * area * RHO, 1e-6 * area * RHO);
	return tank;
}

/* A hole or pipe from a height in one vessel to a height in another, or to the world. */
static guint
join (LrgBond *bond,
      guint    from,
      gfloat   y0,
      guint    to,
      gfloat   x1,
      gfloat   y1,
      gfloat   diameter,
      gfloat   length,
      gboolean primed)
{
	const gfloat a[3] = { 0.0f, y0, 0.0f };
	const gfloat b[3] = { x1, y1, 0.0f };
	LrgBondWay   way;

	lrg_bond_way_init (&way, from, a, to, b, diameter, length);
	return lrg_bond_add_way (bond, &way, primed);
}

static void
open_top (LrgBond *bond,
          guint    tank,
          gfloat   x,
          gfloat   y,
          gdouble  area)
{
	LrgBondVessel v;
	gfloat        a[3] = { 0.0f, 0.0f, 0.0f };
	gfloat        b[3] = { x, 0.0f, 0.0f };
	LrgBondWay    way;

	g_assert_true (lrg_bond_get_vessel (bond, tank, &v));
	a[1] = (gfloat) v.height;
	b[1] = y + a[1];
	lrg_bond_way_init (&way, tank, a, 0, b, (gfloat) (2.0 * sqrt (area / G_PI)), 0.0f);
	way.direction[1] = 1.0f;
	g_assert_cmpuint (lrg_bond_add_way (bond, &way, FALSE), !=, 0);
}

static void
run (LrgBond *bond,
     gdouble  seconds,
     gdouble  dt)
{
	guint n = (guint) (seconds / dt + 0.5);

	while (n-- > 0)
		lrg_bond_step (bond, dt);
}

static gdouble
level (LrgBond *bond,
       guint    tank)
{
	LrgBondVessel v;

	g_assert_true (lrg_bond_get_vessel (bond, tank, &v));
	return v.surface - v.position[1];
}

static LrgBond * make_plant (void);

/* The sums that never change. */
typedef struct
{
	gdouble liquid[LRG_BOND_MAX_LIQUIDS];
	gdouble gas[LRG_AIR_N_SPECIES];
	gdouble energy;
	gdouble mass;
	gdouble scale;
} Books;

static void
read_books (LrgBond *bond,
            Books   *out)
{
	LrgBondLedger l;
	gdouble       made = 0.0;
	guint         i;

	memset (out, 0, sizeof *out);
	lrg_bond_get_ledger (bond, &l);
	for (i = 0; i < LRG_BOND_MAX_LIQUIDS; i++)
	{
		out->liquid[i] = l.liquid[i] + l.liquid_left[i] - l.liquid_made[i];
		out->mass += l.liquid[i];
		made += l.liquid_made[i];
	}
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
	{
		out->gas[i] = l.gas[i] + l.gas_left[i] - l.gas_made[i];
		out->mass += l.gas[i];
		made += l.gas_made[i];
	}
	/* what one loses the other gets */
	g_assert_cmpfloat (fabs (made), <, 1e-9 * MAX (out->mass, 1.0));
	out->energy = l.energy + l.energy_left - l.heat - l.work;
	out->scale = out->mass * 1e6;
}

static void
compare_books (const Books *a,
               const Books *b,
               gdouble      within)
{
	guint i;

	for (i = 0; i < LRG_BOND_MAX_LIQUIDS; i++)
		g_assert_cmpfloat (fabs (a->liquid[i] - b->liquid[i]), <, within * MAX (a->mass, 1.0));
	for (i = 0; i < LRG_AIR_N_SPECIES; i++)
		g_assert_cmpfloat (fabs (a->gas[i] - b->gas[i]), <, within * MAX (a->mass, 1.0));
	g_assert_cmpfloat (fabs (a->energy - b->energy), <, within * MAX (a->scale, 1e6));
}

/* ----- Laws ----- */

static void
test_vapour (void)
{
	g_autoptr(LrgVolatility) water = lrg_volatility_new_preset (NULL);
	g_autoptr(LrgVolatility) ethanol = lrg_volatility_new_preset ("ethanol");
	g_autoptr(LrgVolatility) petrol = lrg_volatility_new_preset ("petrol");
	static const gdouble     steam[][2] = { { 0.01, 611.7 }, { 25.0, 3169.9 }, { 60.0, 19946.0 }, { 100.0, 101418.0 }, { 150.0, 476160.0 } };
	guint                    i;

	for (i = 0; i < G_N_ELEMENTS (steam); i++)
		physics_check ("bond", physics_words ("Vapour pressure of water, %g °C", steam[i][0]), "steam tables (IAPWS)", "Pa", steam[i][1],
		               lrg_volatility_get_pressure (water, steam[i][0] + 273.15), 0.015 * steam[i][1]);
	physics_check ("bond", "Water boils at 70 kPa, 3000 m up", "steam tables", "°C", 89.93, lrg_volatility_get_boiling (water, 7e4) - 273.15, 0.3);
	physics_check ("bond", "Water boils at 2 bar", "steam tables", "°C", 120.2, lrg_volatility_get_boiling (water, 2e5) - 273.15, 0.3);
	physics_check ("bond", "Ethanol boils at", "CRC handbook", "°C", 78.3, lrg_volatility_get_boiling (ethanol, 101325.0) - 273.15, 0.3);
	physics_check ("bond", "Vapour pressure of petrol (Reid 10 psi), 60 °F", "EPA AP-42, table 7.1-2", "Pa", 5.2 * 6894.76,
	               lrg_volatility_get_pressure (petrol, 288.706), 1000.0);
	physics_check ("bond", "Latent heat of water, 25 °C", "steam tables", "kJ/kg", 2441.7, lrg_volatility_get_latent_heat (water, 298.15) * 1e-3, 25.0);
	physics_check ("bond", "Oxygen in water under air, 20 °C", "standard tables", "g/m³", 9.09,
	               1e3 * lrg_air_species_get_solubility (LRG_AIR_OXYGEN, 293.15) * 0.2095 * (101325.0 - 2339.0), 0.3);
	physics_check ("bond", "Carbon dioxide in water under a bar of it, 25 °C", "CRC handbook", "kg/m³", 1.45,
	               lrg_air_species_get_solubility (LRG_AIR_CARBON_DIOXIDE, 298.15) * 1e5, 0.05);
	g_assert_null (lrg_volatility_new_preset ("nonsense"));
}

static void
test_drying (void)
{
	g_autoptr(LrgVolatility) water = lrg_volatility_new_preset (NULL);
	LrgAirSample             air;
	gdouble                  rate;
	gdouble                  ps;
	gdouble                  pa;
	gdouble                  ashrae;

	/* Shah 2012, still air: E = C rho_w (rho_r - rho_w)^(1/3) (W_w - W_r) kg/(m2 h), C = 40 for
	 * differences of density below 0.02 kg/m3.  A pool of 28 C in a hall of 28 C, half humid. */
	lrg_air_sample_init_standard (&air, 101325.0, 301.15, 0.5);
	ps = lrg_volatility_get_pressure (water, 301.15);
	pa = lrg_air_sample_get_fraction (&air, LRG_AIR_WATER_VAPOUR) * 101325.0;
	{
		LrgAirSample  wet;
		const gdouble ww = 0.622 * ps / (101325.0 - ps);
		const gdouble wr = 0.622 * pa / (101325.0 - pa);

		lrg_air_sample_init_standard (&wet, 101325.0, 301.15, 1.0);
		rate = 40.0 * (wet.density - wet.content[LRG_AIR_WATER_VAPOUR]) * cbrt (air.density - wet.density) * (ww - wr) / 3600.0;
	}
	physics_check ("bond", "A pool of 28 °C dries in still air of 50 %", "Shah 2012", "g/(m² h)", rate * 3.6e6,
	               lrg_volatility_get_evaporation (water, 301.15, &air, 0.0, 10.0) * 3.6e6, 0.15 * rate * 3.6e6);
	/* Smith, Loef and Jones 1994: 82 % of the formula of ASHRAE at 2.2 m/s */
	ashrae = (0.089 + 0.0782 * 2.2) * (ps - pa) / lrg_volatility_get_latent_heat (water, 301.15);
	physics_check ("bond", "The same in a wind of 2.2 m/s", "Smith, Löf and Jones 1994", "g/(m² h)", 0.82 * ashrae * 3.6e6,
	               lrg_volatility_get_evaporation (water, 301.15, &air, 2.2, 10.0) * 3.6e6, 0.25 * 0.82 * ashrae * 3.6e6);
	/* damp air on cold water is dew */
	g_assert_cmpfloat (lrg_volatility_get_evaporation (water, 280.0, &air, 0.0, 1.0), <, 0.0);
}

/* ----- Pressure ----- */

static void
test_torricelli (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const guint        tank = add_tank (bond, 0.0f, 1.0f, 1.0, 2.5, 2.0);
	LrgBondFlow        flow;
	guint              hole;
	const gdouble      a = 0.25 * G_PI * 0.05 * 0.05;
	gdouble            root;

	open_top (bond, tank, 0.0f, 1.0f, 0.9);
	hole = join (bond, tank, 0.0f, 0, 0.0f, 1.0f, 0.05f, 0.0f, FALSE);
	lrg_bond_step (bond, 1.0 / 60.0);
	g_assert_true (lrg_bond_get_flow (bond, hole, &flow));
	physics_check ("bond", "Tank with 2 m of water, hole of 5 cm", "Torricelli, 0.61", "l/s", 610.0 * a * sqrt (2.0 * G * 2.0), 1e3 * flow.liquid, 0.03);
	run (bond, 180.0 - 1.0 / 60.0, 1.0 / 60.0);
	root = sqrt (2.0) - 0.61 * a * sqrt (0.5 * G) * 180.0;
	physics_check ("bond", "Its level after 3 minutes", "sqrt h falls evenly", "m", root * root, level (bond, tank), 0.01);
}

/* On the moon a column of water weighs a sixth; in a ship without weight only pressure
 * moves anything. */
static void
test_gravity (void)
{
	static const gdouble pulls[3] = { 9.81, 1.62, 0.0 };
	guint                i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgBond) bond = g_object_new (LRG_TYPE_BOND, "gravity", pulls[i], NULL);
		const guint        tank = add_tank (bond, 0.0f, 1.0f, 1.0, 2.5, 2.0);
		LrgBondFlow        flow;
		LrgBondVessel      v;
		guint              hole;

		open_top (bond, tank, 0.0f, 1.0f, 0.9);
		hole = join (bond, tank, 0.0f, 0, 0.0f, 1.0f, 0.05f, 0.0f, FALSE);
		run (bond, 0.1, 1.0 / 60.0);
		g_assert_true (lrg_bond_get_flow (bond, hole, &flow));
		g_assert_true (lrg_bond_get_vessel (bond, tank, &v));
		g_assert_cmpfloat_with_epsilon (flow.liquid, 0.61 * 0.0019635 * sqrt (2.0 * pulls[i] * 2.0), 3e-5);
		run (bond, 60.0, 0.1);
		g_assert_true (lrg_bond_get_vessel (bond, tank, &v));
		g_assert_true (isfinite (v.air.pressure));
	}
}

static void
test_pressed_tank (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	LrgAirSample       air;
	LrgBondFlow        flow;
	LrgBondVessel      v;
	guint              tank;
	guint              hole;
	const gdouble      a = 0.25 * G_PI * 0.02 * 0.02;
	gdouble            left;

	/* 4 bar over a metre of water */
	lrg_air_sample_init_standard (&air, 4e5, 293.15, 0.0);
	tank = lrg_bond_add_vessel (bond, origin, 0.5, 2.0, &air);
	lrg_bond_set_heat (bond, tank, 0.0, 0.0);
	(void) lrg_bond_fill (bond, tank, 0, 0.5 * RHO, 293.15);
	hole = join (bond, tank, 0.0f, 0, 0.0f, 0.0f, 0.02f, 0.0f, FALSE);
	lrg_bond_step (bond, 1.0 / 60.0);
	g_assert_true (lrg_bond_get_flow (bond, hole, &flow));
	physics_check ("bond", "Tank with 3 bar over the air outside, hole of 2 cm", "Bernoulli, 0.61", "l/s",
	               610.0 * a * sqrt (2.0 * ((4e5 - 101325.0) / RHO + G)), 1e3 * flow.liquid, 0.03);
	/* its gas grows without heat: p V^1.4; warm water gives some back */
	run (bond, 20.0, 1.0 / 60.0);
	g_assert_true (lrg_bond_get_vessel (bond, tank, &v));
	left = 4e5 * pow (0.5 / v.gas_volume, 1.4);
	physics_check ("bond", "Pressure in it after 20 s", "p V^1.4", "Pa", left, v.air.pressure, 0.03 * left);
}

/* A bell that is let down: Boyle, when it has had time to become as warm as the sea. */
static void
test_bell (void)
{
	g_autoptr(LrgBond)        bond = lrg_bond_new ();
	const gfloat              low[3] = { -50.0f, -40.0f, -50.0f };
	const gfloat              high[3] = { 50.0f, 0.0f, 50.0f };
	g_autoptr(LrgLiquidBasin) sea = lrg_liquid_basin_new (NULL, low, high);
	LrgAirSample              air;
	LrgBondVessel             v;
	LrgBondWay                mouth;
	gfloat                    at[3] = { 0.0f, 0.0f, 0.0f };
	guint                     bell;
	guint                     i;
	const gdouble             p0 = 101325.0 - 2339.0;
	gdouble                   head;
	gdouble                   high_water;
	Books                     before;
	Books                     after;

	lrg_bond_add_water (bond, LRG_LIQUID_FIELD (sea), NULL);
	lrg_air_sample_init_standard (&air, p0, 293.15, 1.0);
	bell = lrg_bond_add_vessel (bond, at, 3.0, 2.5, &air);
	lrg_bond_set_heat (bond, bell, 0.0, 50.0);
	lrg_bond_way_init (&mouth, bell, origin, 0, origin, 1.9544f, 0.0f);
	(void) lrg_bond_add_way (bond, &mouth, FALSE);
	/* the end outside goes down with it */
	mouth.to_point[1] = -10.0f;
	lrg_bond_set_way (bond, 2, &mouth);
	read_books (bond, &before);
	for (i = 0; i < 20 * 60; i++)
	{
		at[1] = -10.0f * MIN ((gfloat) i / 600.0f, 1.0f);
		lrg_bond_move_vessel (bond, bell, at);
		mouth.to_point[1] = at[1];
		lrg_bond_set_way (bond, 2, &mouth);
		lrg_bond_step (bond, 1.0 / 60.0);
	}
	run (bond, 600.0, 0.1);
	g_assert_true (lrg_bond_get_vessel (bond, bell, &v));
	/* p0 H = (p0 + rho g (d - x)) (H - x), x the height of the water in it; the vapour
	 * keeps its pressure, so p0 is that of the dry air */
	{
		const gdouble w = RHO * G;
		const gdouble b = p0 + w * 10.0 + w * 2.5;
		const gdouble c = (p0 + w * 10.0) * 2.5 - p0 * 2.5;

		high_water = (b - sqrt (b * b - 4.0 * w * c)) / (2.0 * w);
	}
	physics_check ("bond", "Water in a bell of 2.5 m, its mouth 10 m down", "Boyle", "m", high_water, v.surface + 10.0, 0.02);
	head = 101325.0 + RHO * G * (10.0 - (v.surface + 10.0));
	physics_check ("bond", "Pressure of its air", "p0 + rho g h", "Pa", head, v.air.pressure, 100.0);
	physics_check ("bond", "Force that lifts it", "Archimedes", "N", RHO * G * v.gas_volume, v.lift, 30.0);
	read_books (bond, &after);
	compare_books (&before, &after, 1e-9);
	/* up again: it has all its air back */
	for (i = 0; i < 20 * 60; i++)
	{
		at[1] = -10.0f + 10.0f * MIN ((gfloat) i / 600.0f, 1.0f);
		lrg_bond_move_vessel (bond, bell, at);
		mouth.to_point[1] = at[1];
		lrg_bond_set_way (bond, 2, &mouth);
		lrg_bond_step (bond, 1.0 / 60.0);
	}
	run (bond, 600.0, 0.1);
	g_assert_cmpfloat (level (bond, bell), <, 0.05);
}

static void
test_swing (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const guint        a = add_tank (bond, 0.0f, 0.0f, 0.0785398, 2.0, 1.03);
	const guint        b = add_tank (bond, 5.0f, 0.0f, 0.0785398, 2.0, 0.97);
	gdouble            crossed[4] = { 0.0 };
	gdouble            was;
	guint              n = 0;
	guint              i;

	open_top (bond, a, 0.0f, 0.0f, 0.07);
	open_top (bond, b, 5.0f, 0.0f, 0.07);
	(void) join (bond, a, 0.0f, b, 0.0f, 0.0f, 0.1f, 10.0f, TRUE);
	was = level (bond, a) - level (bond, b);
	for (i = 1; i < 60 * 40 && n < 4; i++)
	{
		gdouble now;

		lrg_bond_step (bond, 1.0 / 60.0);
		now = level (bond, a) - level (bond, b);
		if ((now > 0.0) != (was > 0.0))
			crossed[n++] = (i - 1.0 + was / (was - now)) / 60.0;
		was = now;
	}
	g_assert_cmpuint (n, ==, 4);
	/* 2 g A / (S L) */
	physics_check ("bond", "Two tanks joined by 10 m of pipe swing", "2 pi sqrt (S L / (2 g A))", "s", 2.0 * G_PI / sqrt (2.0 * G * 0.1 / 10.0),
	               crossed[3] - crossed[1], 0.3);
}

/* Colebrook's formula, solved here. */
static gdouble
colebrook (gdouble reynolds,
           gdouble rough)
{
	gdouble x = 6.0;
	guint   i;

	for (i = 0; i < 50; i++)
		x = -2.0 * log10 (rough / 3.7 + 2.51 * x / reynolds);
	return 1.0 / (x * x);
}

static void
test_pipe (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const guint        a = add_tank (bond, 0.0f, 10.0f, 1000.0, 3.0, 2.0);
	const gfloat       end[3] = { 50.0f, 0.0f, 0.0f };
	LrgBondWay         way;
	LrgBondFlow        flow;
	guint              pipe;
	gdouble            v = 3.0;
	guint              i;

	open_top (bond, a, 0.0f, 10.0f, 900.0);
	lrg_bond_way_init (&way, a, origin, 0, end, 0.1f, 100.0f);
	way.roughness = 4.6e-5f;
	pipe = lrg_bond_add_way (bond, &way, TRUE);
	run (bond, 30.0, 1.0 / 60.0);
	g_assert_true (lrg_bond_get_flow (bond, pipe, &flow));
	for (i = 0; i < 50; i++)
		v = sqrt (2.0 * G * 12.0 / (1.5 + colebrook (RHO * v * 0.1 / 1.002e-3, 4.6e-4) * 1000.0));
	physics_check ("bond", "100 m of steel pipe, 10 cm wide, 12 m of head", "Darcy, Weisbach, Colebrook", "m/s", v, flow.speed, 0.02 * v);
}

static void
test_thick_pipe (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const gint         glycerol = lrg_bond_find_liquid (bond, "glycerol");
	const guint        a = add_tank (bond, 0.0f, 0.0f, 100.0, 2.0, 0.0);
	LrgBondFlow        flow;
	guint              pipe;
	gdouble            q;

	open_top (bond, a, 0.0f, 0.0f, 90.0);
	(void) lrg_bond_fill (bond, a, (guint) glycerol, 1261.0 * 100.0, 293.15);
	pipe = join (bond, a, 0.0f, 0, 2.0f, 0.0f, 0.02f, 2.0f, TRUE);
	run (bond, 5.0, 1.0 / 60.0);
	g_assert_true (lrg_bond_get_flow (bond, pipe, &flow));
	q = G_PI * pow (0.01, 4.0) * 1261.0 * G * 1.0 / (8.0 * 1.412 * 2.0);
	physics_check ("bond", "Glycerol through 2 m of pipe, 2 cm wide, 1 m of head", "Hagen and Poiseuille", "ml/s", q * 1e6, flow.liquid * 1e6, 0.02 * q * 1e6);
}

static void
test_siphon (void)
{
	static const gfloat crests[2] = { 8.0f, 10.6f };
	guint               k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgBond) bond = lrg_bond_new ();
		const guint        a = add_tank (bond, 0.0f, 0.0f, 100.0, 2.0, 1.0);
		const gfloat       from[3] = { 0.0f, 1.0f - 0.2f, 0.0f };
		const gfloat       to[3] = { 3.0f, -1.0f, 0.0f };
		LrgBondWay         way;
		LrgBondFlow        flow;
		guint              pipe;
		gdouble            v = 1.0;
		guint              i;

		open_top (bond, a, 0.0f, 0.0f, 90.0);
		lrg_bond_way_init (&way, a, from, 0, to, 0.05f, 25.0f);
		way.crest = crests[k] - 0.8f + 0.8f;
		pipe = lrg_bond_add_way (bond, &way, TRUE);
		run (bond, 20.0, 1.0 / 60.0);
		g_assert_true (lrg_bond_get_flow (bond, pipe, &flow));
		for (i = 0; i < 50; i++)
			v = sqrt (2.0 * G * 2.0 / (1.5 + colebrook (RHO * v * 0.05 / 1.002e-3, 3e-5) * 500.0));
		if (k == 0)
			physics_check ("bond", "Siphon over 8 m, 2 m of head", "Darcy and Weisbach", "m/s", v, flow.speed, 0.03 * v);
		else
			/* air holds 10.33 m of water up, less what it boils at */
			physics_check ("bond", "Siphon over 10.6 m", "Torricelli's 10.3 m", "m/s", 0.0, flow.speed, 1e-6);
	}
}

static void
test_siphon_breaks (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const guint        a = add_tank (bond, 0.0f, 0.0f, 0.1, 1.0, 0.5);
	const guint        b = add_tank (bond, 1.0f, -1.0f, 1.0, 1.0, 0.0);
	const gfloat       from[3] = { 0.0f, 0.1f, 0.0f };
	LrgBondWay         way;
	Books              before;
	Books              after;

	/* it takes all down to its end, then draws air and stops: what is over 0.1 m */
	open_top (bond, a, 0.0f, 0.0f, 0.09);
	open_top (bond, b, 1.0f, -1.0f, 0.9);
	lrg_bond_way_init (&way, a, from, b, origin, 0.02f, 2.5f);
	way.crest = 0.6f;
	(void) lrg_bond_add_way (bond, &way, FALSE);
	/* over the top it does not begin by itself */
	run (bond, 5.0, 1.0 / 60.0);
	g_assert_cmpfloat_with_epsilon (level (bond, a), 0.5, 2e-3);
	lrg_bond_remove_way (bond, 5);
	(void) lrg_bond_add_way (bond, &way, TRUE);
	read_books (bond, &before);
	run (bond, 300.0, 1.0 / 60.0);
	physics_check ("bond", "What a siphon leaves over", "the height of its end", "m", 0.1, level (bond, a), 0.002);
	read_books (bond, &after);
	compare_books (&before, &after, 1e-10);
}

static void
test_tube (void)
{
	static const gdouble pressures[2] = { 9e4, 0.0 };
	guint                k;

	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgBond)        bond = lrg_bond_new ();
		const gfloat              low[3] = { -5.0f, -5.0f, -5.0f };
		const gfloat              high[3] = { 5.0f, 0.0f, 5.0f };
		g_autoptr(LrgLiquidBasin) sea = lrg_liquid_basin_new (NULL, low, high);
		const gfloat              top[3] = { 0.0f, 14.5f, 0.0f };
		const gfloat              foot[3] = { 0.0f, -0.5f, 0.0f };
		LrgAirSample              air;
		LrgBondWay                way;
		LrgBondFlow               flow;
		guint                     tank;
		guint                     pipe;
		const gdouble             high_up = (101325.0 - pressures[k]) / (RHO * G);

		lrg_bond_add_water (bond, LRG_LIQUID_FIELD (sea), NULL);
		lrg_air_sample_init_standard (&air, pressures[k], 293.15, 0.0);
		air.temperature = 293.15f;
		/* so large that what the water pushes out of the pipe does not count */
		tank = lrg_bond_add_vessel (bond, top, 100.0, 10.0, &air);
		lrg_bond_set_heat (bond, tank, 0.0, 0.0);
		lrg_bond_way_init (&way, 0, foot, tank, origin, 0.03f, 15.0f);
		way.loss = 8.0f;
		pipe = lrg_bond_add_way (bond, &way, FALSE);
		run (bond, 300.0, 1.0 / 30.0);
		g_assert_true (lrg_bond_get_flow (bond, pipe, &flow));
		physics_check ("bond", k == 0 ? "Water in a pipe up to 900 hPa" : "Water in a pipe up to a vacuum", "p / (rho g)", "m", high_up,
		               flow.fill * 15.0 - 0.5, 0.05);
	}
}

/* What is taken away is in the books as gone. */
static void
test_taken_away (void)
{
	g_autoptr(LrgBond)        bond = make_plant ();
	const gfloat              low[3] = { -5.0f, -5.0f, -5.0f };
	const gfloat              high[3] = { 5.0f, 0.0f, 5.0f };
	const gfloat              deep[3] = { 0.0f, -2.0f, 0.0f };
	g_autoptr(LrgLiquidBasin) sea = lrg_liquid_basin_new (NULL, low, high);
	LrgBondVessel             v;
	gboolean                  wet;
	Books                     before;
	Books                     after;
	guint                     i;

	lrg_bond_add_water (bond, LRG_LIQUID_FIELD (sea), NULL);
	physics_check ("bond", "Pressure 2 m under water", "p0 + rho g h", "Pa", 101325.0 + RHO * G * 2.0, lrg_bond_get_pressure (bond, deep, &wet), 5.0);
	g_assert_true (wet);
	lrg_bond_remove_water (bond, LRG_LIQUID_FIELD (sea));
	(void) lrg_bond_get_pressure (bond, deep, &wet);
	g_assert_false (wet);
	read_books (bond, &before);
	for (i = 4; i > 0; i--)
	{
		run (bond, 2.0, 1.0 / 60.0);
		lrg_bond_remove_vessel (bond, i);
		g_assert_false (lrg_bond_get_vessel (bond, i, &v));
		read_books (bond, &after);
		before.scale = MAX (before.scale, after.scale);
		compare_books (&before, &after, 1e-9);
	}
	run (bond, 1.0, 1.0 / 60.0);
}

static void
test_glug (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const guint        bottle = add_tank (bond, 0.0f, 1.0f, 0.25 * G_PI * 0.1 * 0.1, 0.5, 0.45);
	LrgBondWay         neck;
	gdouble            t = 0.0;
	gdouble            all;
	LrgBondVessel      v;

	{
		const gfloat out[3] = { 0.0f, 0.95f, 0.0f };

		lrg_bond_way_init (&neck, bottle, origin, 0, out, 0.03f, 0.0f);
	}
	neck.direction[1] = -1.0f;
	(void) lrg_bond_add_way (bond, &neck, FALSE);
	do
	{
		lrg_bond_step (bond, 1.0 / 60.0);
		t += 1.0 / 60.0;
		g_assert_true (lrg_bond_get_vessel (bond, bottle, &v));
	}
	while (v.surface > 1.01 && t < 200.0);
	all = 3.0 * 0.45 / sqrt (G * 0.1) * pow (0.1 / 0.03, 2.5);
	physics_check ("bond", "A bottle of 10 cm with a neck of 3 cm, upside down, is empty after", "Clanet and Searby 2004", "s", all, t, 0.15 * all);
	/* through a neck of 8 mm nothing comes: it hangs in there */
	{
		g_autoptr(LrgBond) other = lrg_bond_new ();
		const guint        flask = add_tank (other, 0.0f, 1.0f, 0.00785, 0.5, 0.45);

		neck.from = flask;
		neck.area = 0.25f * (gfloat) G_PI * 0.008f * 0.008f;
		(void) lrg_bond_add_way (other, &neck, FALSE);
		run (other, 60.0, 1.0 / 60.0);
		g_assert_cmpfloat (level (other, flask), >, 0.40);
	}
}

static void
test_pump (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const guint        a = add_tank (bond, 0.0f, 0.0f, 10.0, 3.0, 2.0);
	const guint        b = add_tank (bond, 5.0f, 10.0f, 0.05, 5.0, 0.0);
	const gfloat       in[3] = { 0.0f, 0.0f, 0.0f };
	LrgBondWay         way;
	LrgBondFlow        flow;
	guint              pipe;

	open_top (bond, a, 0.0f, 0.0f, 9.0);
	open_top (bond, b, 5.0f, 10.0f, 0.04);
	lrg_bond_way_init (&way, a, in, b, origin, 0.05f, 12.0f);
	way.pump_pressure = 1.2e5f;
	way.pump_flow = 0.004f;
	way.check = TRUE;
	pipe = lrg_bond_add_way (bond, &way, FALSE);
	run (bond, 600.0, 1.0 / 20.0);
	g_assert_true (lrg_bond_get_flow (bond, pipe, &flow));
	/* it stands still where the two columns are 1.2 bar apart */
	physics_check ("bond", "A pump of 1.2 bar lifts water by", "p / (rho g)", "m", 1.2e5 / (RHO * G), 10.0 + level (bond, b) - level (bond, a), 0.03);
	g_assert_cmpfloat (fabs (flow.liquid), <, 1e-5);
	/* switched off, the valve holds it */
	way.pump_pressure = 0.0f;
	lrg_bond_set_way (bond, pipe, &way);
	{
		const gdouble was = level (bond, b);

		run (bond, 60.0, 1.0 / 60.0);
		g_assert_cmpfloat_with_epsilon (level (bond, b), was, 1e-3);
	}
}

static void
test_gas_pipe (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	LrgAirSample       air;
	const gfloat       out[3] = { 100.0f, 0.0f, 0.0f };
	LrgBondFlow        flow;
	guint              tank;
	guint              pipe;
	gdouble            g2;
	gdouble            f = 0.02;
	guint              i;

	/* 5 bar through 100 m of 2.5 cm: p1^2 - p2^2 = G^2 R T (f L / D + K + 2 ln (p1 / p2)) */
	lrg_air_sample_init_standard (&air, 5e5, 293.15, 0.0);
	tank = lrg_bond_add_vessel (bond, origin, 100.0, 10.0, &air);
	lrg_bond_set_heat (bond, tank, 0.0, 0.0);
	{
		LrgBondWay way;

		lrg_bond_way_init (&way, tank, origin, 0, out, 0.025f, 100.0f);
		way.roughness = 4.6e-5f;
		pipe = lrg_bond_add_way (bond, &way, FALSE);
	}
	lrg_bond_step (bond, 1.0 / 60.0);
	g_assert_true (lrg_bond_get_flow (bond, pipe, &flow));
	for (i = 0; i < 30; i++)
	{
		g2 = (5e5 * 5e5 - 101325.0 * 101325.0) / (287.05 * 293.15 * (f * 4000.0 + 1.5 + 2.0 * log (5e5 / 101325.0)));
		f = colebrook (sqrt (g2) * 0.025 / 1.81e-5, 4.6e-5 / 0.025);
	}
	physics_check ("bond", "Air of 5 bar through 100 m of hose, 2.5 cm wide", "isothermal flow, Colebrook", "g/s",
	               1e3 * sqrt (g2) * 0.25 * G_PI * 0.025 * 0.025, 1e3 * flow.gas, 0.02 * 1e3 * sqrt (g2) * 4.9087e-4);
}

static void
test_door (void)
{
	g_autoptr(LrgBond)        bond = lrg_bond_new ();
	const gfloat              low[3] = { 0.0f, 0.0f, -5.0f };
	const gfloat              high[3] = { 5.0f, 2.0f, 5.0f };
	g_autoptr(LrgLiquidBasin) flood = lrg_liquid_basin_new (NULL, low, high);
	const gfloat              middle[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat              across[3] = { -1.0f, 0.0f, 0.0f };
	const gfloat              up[3] = { 0.0f, 1.0f, 0.0f };
	gfloat                    at[3];
	gdouble                   force;

	lrg_bond_add_water (bond, LRG_LIQUID_FIELD (flood), NULL);
	force = lrg_bond_get_load (bond, middle, across, up, 1.0, 2.0, 0.2, at);
	physics_check ("bond", "A door of 1 x 2 m with 2 m of water before it", "rho g w h² / 2", "N", 0.5 * RHO * G * 4.0, force, 60.0);
	physics_check ("bond", "where that acts, over its foot", "h / 3", "m", 2.0 / 3.0, at[1], 0.01);
}

/* ----- Heat ----- */

static void
test_kettle (void)
{
	g_autoptr(LrgBond)       bond = lrg_bond_new ();
	g_autoptr(LrgVolatility) water = lrg_volatility_new_preset (NULL);
	const guint              pot = add_tank (bond, 0.0f, 0.0f, 0.0314, 0.15, 0.0);
	LrgBondVessel            v;
	Books                    before;
	Books                    after;
	gdouble                  had;

	open_top (bond, pot, 0.0f, 0.0f, 0.03);
	(void) lrg_bond_fill (bond, pot, 0, 2.0, 293.15);
	lrg_bond_set_heat (bond, pot, 2000.0, 0.0);
	read_books (bond, &before);
	/* 2 kg x 4184 x 80 K are 335 s, and some for what evaporates before */
	run (bond, 300.0, 1.0 / 60.0);
	g_assert_true (lrg_bond_get_vessel (bond, pot, &v));
	g_assert_cmpfloat (v.temperature, <, 373.0);
	physics_check ("bond", "2 l of water on 2 kW after 5 minutes", "Q / (m c), less what dries", "°C", 20.0 + 2000.0 * 300.0 / (2.0 * 4184.0),
	               v.temperature - 273.15, 4.0);
	run (bond, 120.0, 1.0 / 60.0);
	g_assert_true (lrg_bond_get_vessel (bond, pot, &v));
	physics_check ("bond", "It boils at", "steam tables", "°C", 99.97, v.temperature - 273.15, 0.3);
	had = v.liquid[0];
	run (bond, 300.0, 1.0 / 60.0);
	g_assert_true (lrg_bond_get_vessel (bond, pot, &v));
	physics_check ("bond", "and gives off in 5 minutes", "Q / L", "g", 1e3 * 2000.0 * 300.0 / 2.257e6, 1e3 * (had - v.liquid[0]), 8.0);
	read_books (bond, &after);
	compare_books (&before, &after, 1e-10);
	/* until it is dry, and hours after */
	run (bond, 4000.0, 0.1);
	g_assert_true (lrg_bond_get_vessel (bond, pot, &v));
	g_assert_cmpfloat (v.liquid[0], ==, 0.0);
	read_books (bond, &after);
	compare_books (&before, &after, 1e-8);
}

static void
test_pressure_cooker (void)
{
	g_autoptr(LrgBond)       bond = lrg_bond_new ();
	g_autoptr(LrgVolatility) water = lrg_volatility_new_preset (NULL);
	const guint              pot = add_tank (bond, 0.0f, 0.0f, 0.0314, 0.2, 0.0);
	LrgBondVessel            v;
	gdouble                  steam;

	/* closed: the steam and the air in it press together (Dalton) */
	(void) lrg_bond_fill (bond, pot, 0, 2.0, 293.15);
	lrg_bond_set_heat (bond, pot, 1000.0, 0.0);
	run (bond, 850.0, 1.0 / 60.0);
	lrg_bond_set_heat (bond, pot, 0.0, 0.0);
	run (bond, 7200.0, 0.1);
	g_assert_true (lrg_bond_get_vessel (bond, pot, &v));
	steam = lrg_volatility_get_pressure (water, v.temperature);
	g_assert_cmpfloat (v.temperature, >, 385.0);
	physics_check ("bond", "Steam in a closed pot after a quarter of an hour on 1 kW", "Antoine, at its temperature", "Pa", steam,
	               lrg_air_sample_get_fraction (&v.air, LRG_AIR_WATER_VAPOUR) * v.air.pressure, 0.02 * steam);
}

static void
test_humid (void)
{
	g_autoptr(LrgBond)       bond = lrg_bond_new ();
	g_autoptr(LrgVolatility) water = lrg_volatility_new_preset (NULL);
	g_autoptr(LrgVolatility) ethanol = lrg_volatility_new_preset ("ethanol");
	const guint              box = add_tank (bond, 0.0f, 0.0f, 1.0, 2.0, 0.1);
	const guint              other = add_tank (bond, 5.0f, 0.0f, 1.0, 2.0, 0.0);
	LrgBondVessel            v;
	gdouble                  full;

	/* a closed box with water in it ends as humid as it can be */
	run (bond, 7200.0, 0.1);
	g_assert_true (lrg_bond_get_vessel (bond, box, &v));
	full = lrg_volatility_get_pressure (water, v.temperature);
	physics_check ("bond", "Vapour in a closed box over water", "Antoine", "Pa", full,
	               lrg_air_sample_get_fraction (&v.air, LRG_AIR_WATER_VAPOUR) * v.air.pressure, 0.02 * full);
	/* alcohol makes a vapour that burns, and heavier air */
	(void) lrg_bond_fill (bond, other, (guint) lrg_bond_find_liquid (bond, "ethanol"), 5.0, 293.15);
	/* that lies on it and lets little through: hours */
	run (bond, 6.0 * 3600.0, 0.1);
	g_assert_true (lrg_bond_get_vessel (bond, other, &v));
	full = lrg_volatility_get_pressure (ethanol, v.temperature);
	physics_check ("bond", "Vapour in a closed box over alcohol", "Antoine", "Pa", full,
	               lrg_air_sample_get_fraction (&v.air, LRG_AIR_ETHANOL_VAPOUR) * v.air.pressure, 0.02 * full);
	g_assert_cmpfloat (lrg_air_sample_get_flammability (&v.air, NULL), >, 1.0);
}

/* ----- Bubbles ----- */

static void
test_bubbles (void)
{
	g_autoptr(LrgBond)        bond = lrg_bond_new ();
	g_autoptr(LrgLiquid)      water = lrg_liquid_new_preset ("water");
	const gfloat              low[3] = { -50.0f, -40.0f, -50.0f };
	const gfloat              high[3] = { 50.0f, 0.0f, 50.0f };
	g_autoptr(LrgLiquidBasin) sea = lrg_liquid_basin_new (NULL, low, high);
	const gfloat              leak[3] = { 0.0f, -20.0f, 0.0f };
	LrgBondLedger             books;
	const gfloat             *b;
	guint                     n;
	gdouble                   t = 0.0;
	gdouble                   expected = 0.0;
	gdouble                   y;
	gdouble                   first;

	lrg_bond_add_water (bond, LRG_LIQUID_FIELD (sea), NULL);
	lrg_bond_release (bond, leak, LRG_AIR_PROPANE, 1.0, 283.15, 0.01);
	/* the way up, bubble by bubble: its width by Boyle, its speed by Clift, Grace and Weber */
	for (y = -20.0; y < 0.0; y += 0.01)
	{
		const gdouble d = 0.01 * cbrt ((101325.0 + RHO * G * 20.0) / (101325.0 - RHO * G * y));

		expected += 0.01 / lrg_liquid_bubble_rise_speed (water, (gfloat) d, 9.81f);
	}
	do
	{
		lrg_bond_step (bond, 1.0 / 60.0);
		t += 1.0 / 60.0;
		b = lrg_bond_get_bubbles (bond, &n);
		if (n > 0 && b[1] > -0.2f)
			first = b[5];
	}
	while (n > 0 && t < 300.0);
	(void) first;
	physics_check ("bond", "Bubbles of 1 cm come up from 20 m in", "Clift, Grace and Weber, Boyle", "s", expected, t, 0.02 * expected);
	lrg_bond_get_ledger (bond, &books);
	/* some stays in the water; the rest came out: all of it is on the outside of the books */
	g_assert_cmpfloat (fabs (books.gas_left[LRG_AIR_PROPANE]), <, 1e-12);
}

static void
test_muffled (void)
{
	g_autoptr(LrgBond)        bond = lrg_bond_new ();
	g_autoptr(LrgLiquid)      water = lrg_liquid_new_preset ("water");
	const gfloat              low[3] = { -50.0f, -40.0f, -50.0f };
	const gfloat              high[3] = { 50.0f, 0.0f, 50.0f };
	g_autoptr(LrgLiquidBasin) sea = lrg_liquid_basin_new (NULL, low, high);
	const gfloat              leak[3] = { 0.0f, -3.0f, 0.0f };
	const gfloat              left[3] = { -2.0f, -2.9f, 0.0f };
	const gfloat              right[3] = { 2.0f, -2.9f, 0.0f };
	const gfloat              off[3] = { -2.0f, -2.9f, 5.0f };
	const gfloat              off2[3] = { 2.0f, -2.9f, 5.0f };
	gfloat                    clear[8];
	gfloat                    gain[8];
	guint                     i;

	/* Wood 1930: 1 / c2 = rho (x / (1.4 p)) with half of each */
	physics_check ("bond", "Sound in water that is half air", "Wood 1930", "m/s", sqrt (1.4 * 101325.0 / (0.25 * (998.2 + 1.2))),
	               lrg_liquid_bubbly_sound_speed (water, 0.5, 101325.0), 0.5);
	physics_check ("bond", "Sound in water with 1 % of air", "Wood 1930", "m/s", sqrt (1.4 * 101325.0 / (0.01 * 0.99 * 998.2)),
	               lrg_liquid_bubbly_sound_speed (water, 0.01, 101325.0), 1.5);
	g_assert_cmpfloat_with_epsilon (lrg_liquid_bubbly_sound_speed (water, 0.0, 101325.0), 1482.0, 1.0);
	lrg_bond_add_water (bond, LRG_LIQUID_FIELD (sea), NULL);
	lrg_bond_get_muffling (bond, left, right, clear);
	for (i = 0; i < 8; i++)
		g_assert_cmpfloat (clear[i], ==, 1.0f);
	/* 20 l of air in bubbles of 4 mm */
	for (i = 0; i < 30; i++)
	{
		lrg_bond_release (bond, leak, LRG_AIR_NITROGEN, 0.001, 290.0, 0.004);
		lrg_bond_step (bond, 1.0 / 60.0);
	}
	lrg_bond_get_muffling (bond, left, right, gain);
	/* notes near that of the bubbles, 1.6 kHz, are swallowed */
	g_test_message ("%.3f %.3f %.3f %.3f %.3f %.3f %.3f %.3f", (gdouble) gain[0], (gdouble) gain[1], (gdouble) gain[2], (gdouble) gain[3], (gdouble) gain[4],
	                (gdouble) gain[5], (gdouble) gain[6], (gdouble) gain[7]);
	for (i = 0; i < 8; i++)
	{
		g_assert_cmpfloat (gain[i], >=, 0.0f);
		g_assert_cmpfloat (gain[i], <=, 1.0f);
	}
	g_assert_cmpfloat (gain[5], <, 0.1f);
	/* what goes past it is not touched */
	lrg_bond_get_muffling (bond, off, off2, gain);
	g_assert_cmpfloat (gain[5], ==, 1.0f);
}

/* Everything that is copied and named. */
static void
test_boxed (void)
{
	g_autoptr(LrgBond)       bond = lrg_bond_new ();
	g_autoptr(LrgVolatility) oil = lrg_volatility_new_preset ("oil");
	g_autoptr(LrgVolatility) same = lrg_volatility_copy (oil);
	LrgBondWay               way;
	LrgBondFlow              flow = { 1.0, 0.0, 0.0, 0.0, 0.0 };
	LrgBondVessel            vessel;
	LrgBondSlick             slick;
	LrgBondLedger            ledger;
	gpointer                 copy;

	g_assert_cmpfloat (same->burn_rate, ==, oil->burn_rate);
	g_assert_cmpfloat (lrg_volatility_get_burn_rate (oil, 1.0, 0.10), ==, 0.0);
	g_assert_cmpstr (lrg_bond_get_liquid_name (bond, 0), ==, "water");
	g_assert_null (lrg_bond_get_liquid_name (bond, 3));
	g_assert_cmpint (lrg_bond_find_liquid (bond, "nonsense"), ==, -1);
	lrg_bond_way_init (&way, 0, origin, 0, origin, 0.1f, 1.0f);
	copy = lrg_bond_way_copy (&way);
	g_assert_cmpfloat (((LrgBondWay *) copy)->area, ==, way.area);
	lrg_bond_way_free (copy);
	copy = lrg_bond_flow_copy (&flow);
	g_assert_cmpfloat (((LrgBondFlow *) copy)->liquid, ==, 1.0);
	lrg_bond_flow_free (copy);
	memset (&vessel, 0, sizeof vessel);
	lrg_bond_vessel_free (lrg_bond_vessel_copy (&vessel));
	memset (&slick, 0, sizeof slick);
	lrg_bond_slick_free (lrg_bond_slick_copy (&slick));
	lrg_bond_get_ledger (bond, &ledger);
	lrg_bond_ledger_free (lrg_bond_ledger_copy (&ledger));
	g_assert_cmpstr (g_type_name (LRG_TYPE_BOND_WAY), ==, "LrgBondWay");
	g_assert_cmpstr (g_type_name (LRG_TYPE_VOLATILITY), ==, "LrgVolatility");
}

/* ----- Fire ----- */

static LrgBondSlick
first_slick (LrgBond *bond)
{
	GArray      *all = lrg_bond_get_slicks (bond);
	LrgBondSlick none;

	memset (&none, 0, sizeof none);
	return all->len > 0 ? g_array_index (all, LrgBondSlick, 0) : none;
}

static void
test_pool_fire (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const guint        pan = add_tank (bond, 0.0f, 0.0f, 0.25 * G_PI, 0.2, 0.0);
	const guint        petrol = (guint) lrg_bond_find_liquid (bond, "petrol");
	const gfloat       spark[3] = { 0.0f, 0.25f, 0.0f };
	LrgBondVessel      v;
	Books              before;
	Books              after;
	gdouble            had;
	const gdouble      rate = 0.055 * (1.0 - exp (-2.1));

	open_top (bond, pan, 0.0f, 0.0f, 0.75);
	(void) lrg_bond_fill (bond, pan, petrol, 40.0, 293.15);
	read_books (bond, &before);
	g_assert_true (lrg_bond_ignite (bond, spark, 0.1));
	run (bond, 60.0, 1.0 / 60.0);
	g_assert_true (lrg_bond_get_vessel (bond, pan, &v));
	had = v.liquid[petrol];
	physics_check ("bond", "Fire of petrol in a pan of 1 m", "Babrauskas 1983", "MW", rate * 0.25 * G_PI * 43.7, 1e-6 * v.fire, 0.02);
	run (bond, 60.0, 1.0 / 60.0);
	g_assert_true (lrg_bond_get_vessel (bond, pan, &v));
	physics_check ("bond", "What it takes a minute", "Babrauskas 1983", "kg", rate * 0.25 * G_PI * 60.0, had - v.liquid[petrol], 0.03);
	read_books (bond, &after);
	compare_books (&before, &after, 1e-10);
}

/* How much of a gas put into air puts a flame out. */
static gdouble
smother (LrgAirSpecies species)
{
	gdouble share;

	for (share = 0.0; share < 0.6; share += 0.0025)
	{
		g_autoptr(LrgBond) bond = lrg_bond_new ();
		LrgAirSample       air;
		LrgAirSample       other;
		const gfloat       spark[3] = { 0.0f, 0.5f, 0.0f };
		guint              box;
		guint              i;

		lrg_air_sample_init_standard (&air, 101325.0 * (1.0 - share), 293.15, 0.0);
		lrg_air_sample_init_standard (&other, 101325.0 * share, 293.15, 0.0);
		air.pressure = 101325.0;
		{
			const gdouble molar = species == LRG_AIR_CARBON_DIOXIDE ? 44.01 : 28.154;
			const gdouble kg = 101325.0 * share / (8314.46 * 293.15) * molar;

			air.content[species] += (gfloat) kg;
		}
		for (i = 0, air.density = 0.0f; i < LRG_AIR_N_SPECIES; i++)
			air.density += air.content[i];
		box = lrg_bond_add_vessel (bond, origin, 1.0, 10.0, &air);
		(void) lrg_bond_fill (bond, box, (guint) lrg_bond_find_liquid (bond, "petrol"), 1.0, 293.15);
		if (!lrg_bond_ignite (bond, spark, 0.5))
			return share;
	}
	return share;
}

static void
test_smother (void)
{
	physics_check ("bond", "Carbon dioxide in the air that puts out petrol", "cup burner, NFPA 2001", "%", 21.5,
	               100.0 * smother (LRG_AIR_CARBON_DIOXIDE), 2.0);
	physics_check ("bond", "Nitrogen that does", "cup burner, NFPA 2001", "%", 32.0, 100.0 * smother (LRG_AIR_NITROGEN), 2.0);
}

static void
test_oil_on_water (void)
{
	g_autoptr(LrgBond)        bond = lrg_bond_new ();
	const gfloat              low[3] = { -50.0f, -40.0f, -50.0f };
	const gfloat              high[3] = { 50.0f, 0.0f, 50.0f };
	g_autoptr(LrgLiquidBasin) sea = lrg_liquid_basin_new (NULL, low, high);
	const guint               crude = (guint) lrg_bond_find_liquid (bond, "crude-oil");
	LrgBondSlick              s;
	Books                     before;
	Books                     after;
	gdouble                   radius;
	const gdouble             volume = 0.1;

	/* 100 l, for 10 minutes: r = 0.98 (d g V2 / sqrt nu)^(1/6) t^(1/4) (Fay 1971) */
	lrg_bond_add_water (bond, LRG_LIQUID_FIELD (sea), NULL);
	read_books (bond, &before);
	lrg_bond_pour (bond, origin, crude, volume * 860.0, 293.15);
	run (bond, 600.0, 0.1);
	s = first_slick (bond);
	g_assert_true (s.on_water);
	radius = 0.98 * pow ((1.0 - 860.0 / RHO) * G * volume * volume / 1e-3, 1.0 / 6.0) * pow (600.0, 0.25);
	physics_check ("bond", "A slick of 100 l of crude oil after 10 minutes, its radius", "Fay 1971", "m", radius, s.radius, 0.05 * radius);
	/* thinner than a millimetre it does not burn; as thick as a boom holds it, it does */
	g_assert_cmpfloat (s.thickness, <, 1e-3);
	g_assert_false (lrg_bond_ignite (bond, origin, 1.0));
	read_books (bond, &after);
	compare_books (&before, &after, 1e-10);
	{
		g_autoptr(LrgBond) other = lrg_bond_new ();
		gdouble            had;

		lrg_bond_add_water (other, LRG_LIQUID_FIELD (sea), NULL);
		(void) lrg_bond_find_liquid (other, "crude-oil");
		lrg_bond_pour (other, origin, 1, 2000.0, 293.15);
		run (other, 1.0, 0.1);
		read_books (other, &before);
		g_assert_true (lrg_bond_ignite (other, origin, 1.0));
		run (other, 5.0, 0.1);
		had = first_slick (other).fire;
		g_assert_cmpfloat (had, >, 1e6);
		run (other, 1800.0, 0.5);
		/* it goes out by itself with some left */
		s = first_slick (other);
		g_assert_cmpfloat (s.fire, ==, 0.0);
		g_assert_cmpfloat (s.mass, >, 10.0);
		read_books (other, &after);
		compare_books (&before, &after, 1e-9);
	}
}

static void
test_fat_fire (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const guint        oil = (guint) lrg_bond_find_liquid (bond, "oil");
	LrgBondSlick       s;
	gdouble            quiet;
	guint              i;
	gdouble            most = 0.0;

	/* oil of 380 C lights itself */
	lrg_bond_pour (bond, origin, oil, 2.0, 653.0);
	run (bond, 2.0, 0.1);
	s = first_slick (bond);
	quiet = s.fire;
	g_assert_cmpfloat (quiet, >, 1e3);
	/* a cup of water makes it worse */
	lrg_bond_pour (bond, origin, 0, 0.2, 293.15);
	for (i = 0; i < 20; i++)
	{
		run (bond, 0.1, 0.1);
		most = MAX (most, first_slick (bond).fire);
	}
	g_assert_cmpfloat (most, >, 5.0 * quiet);
	/* cold oil does not burn, and a spark does not light it */
	{
		g_autoptr(LrgBond) cold = lrg_bond_new ();

		lrg_bond_pour (cold, origin, (guint) lrg_bond_find_liquid (cold, "oil"), 2.0, 293.15);
		run (cold, 1.0, 0.1);
		g_assert_false (lrg_bond_ignite (cold, origin, 1.0));
	}
}

/* ----- Panes ----- */

static void
test_pane (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const gfloat       behind[3] = { 1.0f, 0.0f, 0.0f };
	guint              pane;
	gdouble            dew;
	gdouble            temperature;

	/* both sides in one air: no dew */
	pane = lrg_bond_add_pane (bond, origin, behind, 1.0, 250.0, 8000.0);
	run (bond, 60.0, 0.1);
	g_assert_true (lrg_bond_get_pane (bond, pane, &dew, &temperature));
	g_assert_cmpfloat (dew, ==, 0.0);
	g_assert_cmpfloat_with_epsilon (temperature, 293.15, 0.01);
	lrg_bond_remove_pane (bond, pane);
	g_assert_false (lrg_bond_get_pane (bond, pane, NULL, NULL));
}

/* ----- Long runs, odd numbers ----- */

static LrgBond *
make_plant (void)
{
	LrgBond     *bond = lrg_bond_new ();
	const guint  a = add_tank (bond, 0.0f, 0.0f, 1.0, 2.0, 1.5);
	const guint  b = add_tank (bond, 3.0f, 1.0f, 0.5, 1.0, 0.2);
	const guint  c = add_tank (bond, 6.0f, -1.0f, 0.2, 3.0, 0.0);
	const guint  t = add_tank (bond, 3.0f, 0.0f, 0.01, 0.1, 0.05);       /* a small junction */
	LrgBondWay   way;

	lrg_bond_set_heat (bond, b, 3000.0, 5.0);
	(void) lrg_bond_fill (bond, a, (guint) lrg_bond_find_liquid (bond, "oil"), 100.0, 300.0);
	(void) lrg_bond_fill (bond, b, (guint) lrg_bond_find_liquid (bond, "ethanol"), 20.0, 300.0);
	(void) join (bond, a, 0.0f, t, 0.0f, 0.0f, 0.03f, 3.0f, TRUE);
	(void) join (bond, t, 0.0f, b, 0.0f, 0.0f, 0.03f, 2.0f, TRUE);
	(void) join (bond, t, 0.05f, c, 0.0f, 2.0f, 0.02f, 4.0f, FALSE);
	(void) join (bond, b, 0.95f, a, 0.0f, 1.9f, 0.02f, 3.0f, FALSE);     /* steam goes round */
	{
		const gfloat from[3] = { 0.0f, 0.0f, 0.0f };
		const gfloat to[3] = { 0.0f, 0.5f, 0.0f };

		lrg_bond_way_init (&way, c, from, a, to, 0.02f, 5.0f);
		way.pump_pressure = 6e4f;
		way.pump_flow = 0.002f;
		way.check = TRUE;
		(void) lrg_bond_add_way (bond, &way, FALSE);
	}
	return bond;
}

static void
test_long (void)
{
	static const gdouble steps[5] = { 0.001, 1.0 / 60.0, 0.5, 0.1, 0.033 };
	g_autoptr(LrgBond)   bond = make_plant ();
	Books                before;
	Books                after;
	guint                i;

	/* closed: hours of boiling, pumping and dripping round */
	read_books (bond, &before);
	for (i = 0; i < 60000; i++)
		lrg_bond_step (bond, steps[i % 5]);
	read_books (bond, &after);
	g_test_message ("%.3g kg, %.3g J off", after.mass - before.mass, after.energy - before.energy);
	compare_books (&before, &after, 1e-9);
}

static void
test_save (void)
{
	g_autoptr(LrgBond) bond = make_plant ();
	g_autoptr(LrgBond) other = make_plant ();
	g_autofree gchar  *text = NULL;
	g_autofree gchar  *again = NULL;
	g_autofree gchar  *same = NULL;
	guint              i;

	run (bond, 30.0, 1.0 / 60.0);
	text = lrg_bond_save (bond);
	g_assert_true (lrg_bond_load (other, text, NULL));
	run (bond, 10.0, 1.0 / 60.0);
	run (other, 10.0, 1.0 / 60.0);
	for (i = 1; i <= 4; i++)
		g_assert_cmpfloat_with_epsilon (level (bond, i), level (other, i), 1e-3);
	/* a damaged text changes nothing */
	again = lrg_bond_save (other);
	for (i = 0; i < strlen (text); i += 37)
	{
		g_autofree gchar *cut = g_strndup (text, i);
		g_autofree gchar *bent = g_strdup (text);

		bent[i] = 'x';
		(void) lrg_bond_load (other, cut, NULL);
		if (lrg_bond_load (other, bent, NULL))
			g_assert_true (lrg_bond_load (other, again, NULL));
	}
	g_assert_false (lrg_bond_load (other, "", NULL));
	g_assert_false (lrg_bond_load (other, NULL, NULL));
	g_assert_true (lrg_bond_load (other, again, NULL));
	same = lrg_bond_save (other);
	g_assert_cmpstr (same, ==, again);
}

/* Vessel @i of a plant, wherever it is, with a key, a name and a pipe that lets it out. */
static guint
add_known (LrgBond *bond,
           guint    i,
           gdouble  height,
           gdouble  water,
           gboolean keyed)
{
	const guint       tank = add_tank (bond, 3.0f * i, 1.0f, 0.5, height, water);
	const guint       pipe = join (bond, tank, 0.0f, 0, 3.0f * i, 0.0f, 0.02f, 1.0f, FALSE);
	g_autofree gchar *key = g_strdup_printf ("key %u", i);
	g_autofree gchar *name = g_strdup_printf ("Level/Tank \"%u\"\n#0", i);

	lrg_bond_set_key (bond, tank, keyed ? key : NULL, name);
	lrg_bond_set_key (bond, pipe, keyed ? key : NULL, name);
	return tank;
}

/* Another order, things that are only there or only here, other sizes: each has its own
 * again, and what does not fit is told. */
static void
test_save_keys (void)
{
	guint k;

	/* by key, and by name when nothing has the key */
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgBond) bond = lrg_bond_new ();
		g_autoptr(LrgBond) other = lrg_bond_new ();
		g_autofree gchar  *text = NULL;
		g_autofree gchar  *whole = NULL;
		g_auto(GStrv)      unfit = NULL;
		Books              before;
		Books              after;
		guint              tank[4];
		guint              i;

		for (i = 0; i < 3; i++)
			(void) add_known (bond, i, 1.0, 0.2 + 0.2 * i, TRUE);
		text = lrg_bond_save (bond);
		for (i = 4; i > 1; i--)
			tank[i - 1u] = add_known (other, i - 1u, i == 3 ? 0.5 : 1.0, 0.1, k == 0);
		read_books (other, &before);
		g_assert_true (lrg_bond_load (other, text, &unfit));
		read_books (other, &after);
		compare_books (&before, &after, 1e-9);
		g_assert_cmpfloat_with_epsilon (level (other, tank[1]), 0.4, 1e-6);
		g_assert_cmpfloat_with_epsilon (level (other, tank[2]), 0.5, 1e-3);          /* too small for 0.6 m: full */
		g_assert_cmpfloat_with_epsilon (level (other, tank[3]), 0.1, 1e-6);          /* new: as it was */
		whole = g_strjoinv ("|", unfit);
		g_assert_cmpuint (g_strv_length (unfit), ==, 4);
		g_assert_nonnull (strstr (whole, "vessel Level/Tank \"0\""));
		g_assert_nonnull (strstr (whole, "way Level/Tank \"3\""));
		run (other, 0.1, 0.01);
	}
	/* more gas than there can be is no vessel, and the rest is still loaded */
	{
		g_autoptr(LrgBond) bond = lrg_bond_new ();
		g_autofree gchar  *bent = NULL;
		g_auto(GStrv)      unfit = NULL;
		const guint        a = add_known (bond, 0, 1.0, 0.2, TRUE);
		const guint        b = add_known (bond, 1, 1.0, 0.4, TRUE);
		g_autofree gchar  *text = lrg_bond_save (bond);
		g_auto(GStrv)      lines = g_strsplit (text, "\n", -1);
		guint              i;

		for (i = 0; lines[i] != NULL && !g_str_has_prefix (lines[i], "vessel "); i++)
			;
		g_assert_nonnull (lines[i]);
		{
			g_auto(GStrv) words = g_strsplit (lines[i], " ", -1);

			g_free (words[11]);
			words[11] = g_strdup ("9e14");
			g_free (lines[i]);
			lines[i] = g_strjoinv (" ", words);
		}
		bent = g_strjoinv ("\n", lines);
		(void) lrg_bond_fill (bond, a, 0, 50.0, 293.15);
		(void) lrg_bond_fill (bond, b, 0, 50.0, 293.15);
		g_assert_true (lrg_bond_load (bond, bent, &unfit));
		g_assert_cmpuint (g_strv_length (unfit), ==, 1);
		g_assert_cmpfloat (level (bond, a), >, 0.29);
		g_assert_cmpfloat_with_epsilon (level (bond, b), 0.4, 1e-6);
	}
}

/* A pipe whose end goes along with its vessel spills there, and not beside the middle of
 * the world. */
static void
test_spills_there (void)
{
	g_autoptr(LrgBond)        bond = lrg_bond_new ();
	const gfloat              low[3] = { 95.0f, -5.0f, -5.0f };
	const gfloat              high[3] = { 105.0f, 0.0f, 5.0f };
	const gfloat              in[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat              out[3] = { 0.0f, -1.0f, 0.0f };
	g_autoptr(LrgLiquidBasin) sea = lrg_liquid_basin_new (NULL, low, high);
	const guint               tank = add_tank (bond, 100.0f, 0.5f, 0.5, 1.0, 0.0);
	LrgBondWay                way;
	guint                     pipe;

	lrg_bond_add_water (bond, LRG_LIQUID_FIELD (sea), NULL);
	(void) lrg_bond_fill (bond, tank, (guint) lrg_bond_find_liquid (bond, "crude-oil"), 100.0, 293.15);
	lrg_bond_way_init (&way, tank, in, 0, out, 0.1f, 1.0f);
	way.follows = TRUE;
	pipe = lrg_bond_add_way (bond, &way, TRUE);
	g_assert_cmpuint (lrg_bond_get_slicks (bond)->len, ==, 0);
	lrg_bond_remove_way (bond, pipe);
	g_assert_cmpuint (lrg_bond_get_slicks (bond)->len, ==, 1);
	g_assert_cmpfloat_with_epsilon (g_array_index (lrg_bond_get_slicks (bond), LrgBondSlick, 0).position[0], 100.0f, 0.01f);
}

/* The last drop of a tank over far too great a fire is gone, and not colder than cold. */
static void
test_last_drop (void)
{
	g_autoptr(LrgBond) bond = make_plant ();
	LrgBondVessel      v;
	Books              before;
	Books              after;
	guint              i;

	for (i = 1; i <= 4; i++)
		lrg_bond_set_heat (bond, i, 1e12, 0.0);
	read_books (bond, &before);
	for (i = 0; i < 240; i++)
	{
		lrg_bond_step (bond, 1.0 / 60.0);
		g_assert_true (lrg_bond_get_vessel (bond, 1 + i % 4, &v));
		g_assert_cmpfloat (v.temperature, >, 50.0f);
		g_assert_cmpfloat (v.air.temperature, >, 50.0f);
	}
	read_books (bond, &after);
	before.scale = MAX (before.scale, after.scale);
	compare_books (&before, &after, 1e-9);
}

static void
test_nonsense (void)
{
	static const gdouble bad[] = { 0.0, -1.0, 1e-30, 1e30, NAN, INFINITY, -INFINITY, 1e308 };
	g_autoptr(LrgBond)   bond = make_plant ();
	LrgBondWay           way;
	Books                before;
	Books                after;
	guint                i;

	read_books (bond, &before);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		const gfloat  p[3] = { (gfloat) bad[i], 0.0f, 0.0f };
		const gdouble x = bad[i];
		guint         n;

		g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*");
		(void) lrg_bond_add_vessel (bond, origin, x, NAN, NULL);
		g_test_assert_expected_messages ();
		lrg_bond_way_init (&way, 1, origin, 2, origin, 0.01f, 1.0f);
		way.area = (gfloat) x;
		if (!(x >= 0.0) || (gfloat) x > 1e6f)
		{
			g_test_expect_message (NULL, G_LOG_LEVEL_CRITICAL, "*");
			g_assert_cmpuint (lrg_bond_add_way (bond, &way, FALSE), ==, 0);
			g_test_assert_expected_messages ();
		}
		else
			lrg_bond_remove_way (bond, lrg_bond_add_way (bond, &way, FALSE));
		(void) lrg_bond_get_pressure (bond, p, NULL);
		(void) lrg_bond_get_load (bond, p, origin, origin, x, x, x, NULL);
		(void) lrg_bond_get_bubbles (bond, &n);
		lrg_bond_move_vessel (bond, 99, p);
	}
	run (bond, 10.0, 1.0 / 60.0);
	read_books (bond, &after);
	compare_books (&before, &after, 1e-9);
	lrg_bond_step (bond, 0.0);
	lrg_bond_step (bond, 1e-12);
	/* a day in one step */
	lrg_bond_step (bond, 86400.0);
	read_books (bond, &after);
	compare_books (&before, &after, 1e-8);
}

/* A tank that is full to the brim and pumped into: its walls hold, nothing flies off. */
static void
test_full (void)
{
	g_autoptr(LrgBond) bond = lrg_bond_new ();
	const guint        a = add_tank (bond, 0.0f, 0.0f, 10.0, 2.0, 1.5);
	const guint        b = add_tank (bond, 3.0f, 0.0f, 0.1, 1.0, 0.5);
	LrgBondWay         way;
	LrgBondVessel      v;
	Books              before;
	Books              after;
	guint              i;

	open_top (bond, a, 0.0f, 0.0f, 9.0);
	lrg_bond_way_init (&way, a, origin, b, origin, 0.05f, 2.0f);
	way.pump_pressure = 1e6f;
	way.pump_flow = 0.05f;
	(void) lrg_bond_add_way (bond, &way, FALSE);
	read_books (bond, &before);
	for (i = 0; i < 60 * 60; i++)
	{
		lrg_bond_step (bond, 1.0 / 60.0);
		g_assert_true (lrg_bond_get_vessel (bond, b, &v));
		g_assert_true (isfinite (v.air.pressure));
		/* what the pump has, and the weight of the water */
		g_assert_cmpfloat (v.air.pressure, <, 1.5e6);
	}
	physics_check ("bond", "Pressure in a closed tank that a pump of 10 bar fills", "pump and weight", "Pa", 1e6 + 101325.0 + RHO * G * (level (bond, a) - level (bond, b)),
	               v.air.pressure, 2e4);
	read_books (bond, &after);
	compare_books (&before, &after, 1e-10);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/bond/vapour", test_vapour);
	g_test_add_func ("/bond/drying", test_drying);
	g_test_add_func ("/bond/torricelli", test_torricelli);
	g_test_add_func ("/bond/gravity", test_gravity);
	g_test_add_func ("/bond/pressed-tank", test_pressed_tank);
	g_test_add_func ("/bond/bell", test_bell);
	g_test_add_func ("/bond/swing", test_swing);
	g_test_add_func ("/bond/pipe", test_pipe);
	g_test_add_func ("/bond/thick-pipe", test_thick_pipe);
	g_test_add_func ("/bond/siphon", test_siphon);
	g_test_add_func ("/bond/siphon-breaks", test_siphon_breaks);
	g_test_add_func ("/bond/tube", test_tube);
	g_test_add_func ("/bond/taken-away", test_taken_away);
	g_test_add_func ("/bond/glug", test_glug);
	g_test_add_func ("/bond/pump", test_pump);
	g_test_add_func ("/bond/gas-pipe", test_gas_pipe);
	g_test_add_func ("/bond/door", test_door);
	g_test_add_func ("/bond/kettle", test_kettle);
	g_test_add_func ("/bond/pressure-cooker", test_pressure_cooker);
	g_test_add_func ("/bond/humid", test_humid);
	g_test_add_func ("/bond/bubbles", test_bubbles);
	g_test_add_func ("/bond/muffled", test_muffled);
	g_test_add_func ("/bond/boxed", test_boxed);
	g_test_add_func ("/bond/pool-fire", test_pool_fire);
	g_test_add_func ("/bond/smother", test_smother);
	g_test_add_func ("/bond/oil-on-water", test_oil_on_water);
	g_test_add_func ("/bond/fat-fire", test_fat_fire);
	g_test_add_func ("/bond/pane", test_pane);
	g_test_add_func ("/bond/full", test_full);
	g_test_add_func ("/bond/long", test_long);
	g_test_add_func ("/bond/save", test_save);
	g_test_add_func ("/bond/save-keys", test_save_keys);
	g_test_add_func ("/bond/spills-there", test_spills_there);
	g_test_add_func ("/bond/last-drop", test_last_drop);
	g_test_add_func ("/bond/nonsense", test_nonsense);
	return g_test_run ();
}
