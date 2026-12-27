/* test-circuit.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCircuit against what can be worked out by hand; what happens to it when parts
 * come and go; its ledger; its state; and what nonsense does.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

static guint
add (LrgCircuit     *circuit,
     LrgCircuitPart  part)
{
	g_autoptr(GError) error = NULL;
	const guint       id = lrg_circuit_add (circuit, &part, &error);

	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static LrgCircuitReading
now (LrgCircuit *circuit,
     guint       part)
{
	LrgCircuitReading reading;

	g_assert_true (lrg_circuit_read (circuit, part, &reading));
	return reading;
}

#define near(a, b, share) g_assert_cmpfloat (fabs ((a) - (b)), <=, (share) * MAX (fabs (b), 1e-9))

static void
test_series (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const guint           q = lrg_circuit_add_node (c);
	const guint           source = lrg_circuit_add_source (c, p, LRG_CIRCUIT_EARTH, 12.0, 0.5, 0.0);
	const guint           one = lrg_circuit_add_resistor (c, p, q, 2.5);

	(void) lrg_circuit_add_resistor (c, q, LRG_CIRCUIT_EARTH, 3.0);
	near (now (c, one).amps, 2.0, 1e-12);
	near (now (c, source).amps, -2.0, 1e-12);
	near (now (c, source).volts, 11.0, 1e-12);
	near (now (c, source).watts, -22.0, 1e-12);
	near (lrg_circuit_get_volts (c, q, LRG_CIRCUIT_EARTH), 6.0, 1e-12);
	near (lrg_circuit_get_volts (c, q, p), -5.0, 1e-12);
	/* in parallel with the last: 1.5 ohms */
	(void) lrg_circuit_add_resistor (c, q, LRG_CIRCUIT_EARTH, 3.0);
	near (now (c, one).amps, 12.0 / 4.5, 1e-12);
}

/* Wheatstone: balanced it carries nothing across; unbalanced by Thevenin. */
static void
test_bridge (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           top = lrg_circuit_add_node (c);
	const guint           left = lrg_circuit_add_node (c);
	const guint           right = lrg_circuit_add_node (c);
	guint                 meter;
	guint                 last;
	gdouble               open;
	gdouble               inner;

	(void) lrg_circuit_add_source (c, top, LRG_CIRCUIT_EARTH, 10.0, 0.0, 0.0);
	(void) lrg_circuit_add_resistor (c, top, left, 100.0);
	(void) lrg_circuit_add_resistor (c, left, LRG_CIRCUIT_EARTH, 200.0);
	(void) lrg_circuit_add_resistor (c, top, right, 150.0);
	last = lrg_circuit_add_resistor (c, right, LRG_CIRCUIT_EARTH, 300.0);
	meter = lrg_circuit_add_resistor (c, left, right, 50.0);
	g_assert_cmpfloat (fabs (now (c, meter).amps), <, 1e-12);
	g_assert_true (lrg_circuit_set_ohms (c, last, 100.0));
	open = 10.0 * (200.0 / 300.0 - 100.0 / 250.0);
	inner = 100.0 * 200.0 / 300.0 + 150.0 * 100.0 / 250.0;
	near (now (c, meter).amps, open / (inner + 50.0), 1e-6);
}

/* 230 V to 12 V: what goes in comes out, and the copper is seen from the far side. */
static void
test_transformer (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           live = lrg_circuit_add_node (c);
	const guint           out = lrg_circuit_add_node (c);
	const guint           back = lrg_circuit_add_node (c);
	const guint           mains = lrg_circuit_add_source (c, live, LRG_CIRCUIT_EARTH, 230.0, 0.0, 50.0);
	const LrgCircuitPart  is = { .kind = LRG_CIRCUIT_KIND_TRANSFORMER, .a = live, .b = LRG_CIRCUIT_EARTH, .c = out, .d = back,
		                         .ohms = 0.1, .ratio = 12.0 / 230.0, .volts = 230.0, .watts = 2.0 };
	const guint           it = add (c, is);
	const guint           lamp = lrg_circuit_add_resistor (c, out, back, 1.1);

	near (now (c, lamp).amps, 10.0, 1e-4);
	near (now (c, it).second_amps, -10.0, 1e-4);
	near (now (c, it).amps, 10.0 * 12.0 / 230.0 + 2.0 / 230.0, 1e-4);
	near (now (c, it).watts, 10.0 + 2.0, 1e-3);
	near (now (c, mains).watts, -122.0, 1e-3);
	near (lrg_circuit_get_hertz (c, out), 50.0, 0.0);
	/* nothing joins its far side with the ground: who touches one end there is not
	 * shocked */
	g_assert_false (lrg_circuit_are_joined (c, out, LRG_CIRCUIT_EARTH));
	g_assert_cmpfloat (lrg_circuit_get_volts (c, out, LRG_CIRCUIT_EARTH), ==, 0.0);
	{
		const guint hand = lrg_circuit_add_resistor (c, out, LRG_CIRCUIT_EARTH, 1000.0);

		g_assert_cmpfloat (fabs (now (c, hand).amps), <, 1e-9);
		near (now (c, lamp).amps, 10.0, 1e-4);
	}
	/* fed from behind it steps up */
	g_assert_true (lrg_circuit_remove (c, mains));
	(void) lrg_circuit_add_source (c, out, back, 12.0, 0.01, 50.0);
	near (lrg_circuit_get_volts (c, live, LRG_CIRCUIT_EARTH), 230.0, 0.02);
	/* direct current is not transformed: it only heats the wire */
	{
		g_autoptr(LrgCircuit) d = lrg_circuit_new ();
		LrgCircuitPart        dc = is;
		guint                 far;

		dc.a = lrg_circuit_add_node (d);
		dc.c = lrg_circuit_add_node (d);
		dc.d = lrg_circuit_add_node (d);
		(void) lrg_circuit_add_source (d, dc.a, LRG_CIRCUIT_EARTH, 12.0, 0.1, 0.0);
		far = lrg_circuit_add_resistor (d, dc.c, dc.d, 1.0);
		(void) add (d, dc);
		g_assert_cmpfloat (now (d, far).amps, ==, 0.0);
		g_assert_cmpfloat (lrg_circuit_get_hertz (d, dc.c), ==, 0.0);
	}
}

/* Two sources against each other, and a loop without any. */
static void
test_sources (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const guint           x = lrg_circuit_add_node (c);
	const guint           y = lrg_circuit_add_node (c);
	const guint           strong = lrg_circuit_add_source (c, p, LRG_CIRCUIT_EARTH, 14.0, 0.1, 0.0);
	const guint           weak = lrg_circuit_add_source (c, p, LRG_CIRCUIT_EARTH, 12.0, 0.3, 0.0);
	const guint           loop = lrg_circuit_add_resistor (c, x, y, 5.0);

	(void) lrg_circuit_add_resistor (c, x, y, 7.0);
	near (now (c, strong).amps, -5.0, 1e-12);
	near (now (c, weak).amps, 5.0, 1e-12);
	near (now (c, weak).watts, 13.5 * 5.0, 1e-12);
	near (lrg_circuit_get_volts (c, p, LRG_CIRCUIT_EARTH), 13.5, 1e-12);
	g_assert_cmpfloat (now (c, loop).amps, ==, 0.0);
	g_assert_false (lrg_circuit_are_joined (c, x, p));
	g_assert_true (lrg_circuit_are_joined (c, x, y));
	g_assert_true (lrg_circuit_set_volts (c, strong, -14.0));
	near (now (c, strong).amps, 26.0 / 0.4, 1e-12);
}

/* A battery on the bench has no voltage against the ground until somebody joins
 * them. */
static void
test_floating (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           plus = lrg_circuit_add_node (c);
	const guint           minus = lrg_circuit_add_node (c);
	guint                 hand;

	(void) lrg_circuit_add_source (c, plus, minus, 400.0, 0.1, 0.0);
	near (lrg_circuit_get_volts (c, plus, minus), 400.0, 1e-12);
	g_assert_cmpfloat (lrg_circuit_get_volts (c, plus, LRG_CIRCUIT_EARTH), ==, 0.0);
	hand = lrg_circuit_add_resistor (c, plus, LRG_CIRCUIT_EARTH, 1000.0);
	g_assert_cmpfloat (fabs (now (c, hand).amps), <, 1e-12);
	near (lrg_circuit_get_volts (c, minus, LRG_CIRCUIT_EARTH), -400.0, 1e-12);
	/* with the other pole earthed it goes through him */
	(void) lrg_circuit_add_resistor (c, minus, LRG_CIRCUIT_EARTH, 1.0);
	near (now (c, hand).amps, 400.0 / 1001.1, 1e-9);
}

static void
test_empty (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	LrgCircuitReading     reading;
	LrgCircuitPart        part;
	guint                 n = 9;
	g_autofree guint     *none = NULL;
	guint                 alone;

	g_assert_true (lrg_circuit_solve (c));
	lrg_circuit_step (c, 1.0);
	g_assert_cmpfloat (lrg_circuit_get_volts (c, 0, 0), ==, 0.0);
	alone = lrg_circuit_add_node (c);
	g_assert_true (lrg_circuit_has_node (c, alone));
	g_assert_true (lrg_circuit_solve (c));
	g_assert_cmpfloat (lrg_circuit_get_volts (c, alone, 0), ==, 0.0);
	g_assert_false (lrg_circuit_read (c, 1, &reading));
	g_assert_false (lrg_circuit_get (c, 1, &part));
	g_assert_false (lrg_circuit_remove (c, 1));
	g_assert_false (lrg_circuit_remove_node (c, LRG_CIRCUIT_EARTH));
	none = lrg_circuit_list_parts (c, &n);
	g_assert_cmpuint (n, ==, 0);
}

/* Parts come and go while it runs; an old number never means a new part. */
static void
test_changes (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const guint           q = lrg_circuit_add_node (c);
	const guint           wire = lrg_circuit_add_resistor (c, p, q, 1.0);
	guint                 load;
	guint                 again;
	guint                 node;
	guint                 i;
	guint64               before[3];
	guint64               after[3];

	(void) lrg_circuit_add_source (c, p, 0, 10.0, 1.0, 0.0);
	load = lrg_circuit_add_resistor (c, q, 0, 8.0);
	near (now (c, load).amps, 1.0, 1e-12);
	g_assert_true (lrg_circuit_set_closed (c, wire, FALSE));
	g_assert_cmpfloat (now (c, load).amps, ==, 0.0);
	g_assert_false (now (c, wire).closed);
	g_assert_true (lrg_circuit_set_closed (c, wire, TRUE));
	near (now (c, load).amps, 1.0, 1e-12);
	g_assert_true (lrg_circuit_remove (c, wire));
	g_assert_false (lrg_circuit_remove (c, wire));
	g_assert_cmpfloat (now (c, load).amps, ==, 0.0);
	again = lrg_circuit_add_resistor (c, p, q, 1.0);
	g_assert_cmpuint (again, !=, wire);
	g_assert_false (lrg_circuit_set_closed (c, wire, FALSE));
	near (now (c, load).amps, 1.0, 1e-12);
	/* with a node go its parts */
	g_assert_true (lrg_circuit_remove_node (c, q));
	g_assert_false (lrg_circuit_set_closed (c, again, FALSE));
	g_assert_false (lrg_circuit_set_closed (c, load, FALSE));
	node = lrg_circuit_add_node (c);
	g_assert_cmpuint (node, !=, q);
	g_assert_cmpuint (lrg_circuit_add_resistor (c, p, q, 1.0), ==, 0);
	load = lrg_circuit_add_resistor (c, p, node, 9.0);
	(void) lrg_circuit_add_resistor (c, node, 0, 1e-9);
	near (now (c, load).amps, 1.0, 2e-6);

	/* at rest it does nothing; a voltage costs no factorisation */
	lrg_circuit_get_work (c, &before[0], &before[1], &before[2]);
	for (i = 0; i < 100; i++)
		lrg_circuit_step (c, 0.01);
	lrg_circuit_get_work (c, &after[0], &after[1], &after[2]);
	g_assert_cmpmem (before, sizeof before, after, sizeof after);
	{
		const guint second = lrg_circuit_add_source (c, p, 0, 10.0, 1.0, 0.0);

		(void) now (c, second);
		lrg_circuit_get_work (c, &before[0], &before[1], &before[2]);
		g_assert_true (lrg_circuit_set_volts (c, second, 11.0));
		(void) now (c, second);
		lrg_circuit_get_work (c, &after[0], &after[1], &after[2]);
		g_assert_cmpuint (after[0], ==, before[0]);
		g_assert_cmpuint (after[1], ==, before[1]);
		g_assert_cmpuint (after[2], ==, before[2] + 1);
	}
}

/* A load draws its watts whatever the voltage, until its supply cannot. */
static void
test_load (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const guint           source = lrg_circuit_add_source (c, p, 0, 230.0, 2.0, 50.0);
	const LrgCircuitPart  is = { .kind = LRG_CIRCUIT_KIND_LOAD, .a = p, .volts = 230.0, .watts = 1000.0, .power_factor = 0.8 };
	const guint           load = add (c, is);
	const gdouble         volts = 0.5 * (230.0 + sqrt (230.0 * 230.0 - 4.0 * 2.0 * 1250.0));

	g_assert_true (lrg_circuit_solve (c));
	near (now (c, load).volts, volts, 1e-6);
	near (now (c, load).watts, 1000.0, 1e-6);
	near (now (c, load).volt_amps, 1250.0, 1e-6);
	near (now (c, source).watts, -1000.0 - 0.0, 1e-1);
	/* 2 ohms let 6612 VA through at most: it breaks down, but to an answer */
	g_assert_true (lrg_circuit_set_watts (c, load, 20000.0));
	(void) lrg_circuit_solve (c);
	g_assert_cmpfloat (now (c, load).volts, <, 115.0);
	g_assert_cmpfloat (now (c, load).volts, >, 1.0);
	g_assert_cmpfloat (now (c, load).watts, <, 6612.6);
	g_assert_true (lrg_circuit_set_watts (c, load, 0.0));
	near (now (c, load).volts, 230.0, 1e-9);
	g_assert_false (lrg_circuit_set_watts (c, source, 1.0));
	g_assert_false (lrg_circuit_set_volts (c, load, 1.0));
	g_assert_false (lrg_circuit_set_ohms (c, load, 1.0));
}

static void
test_one_way (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const guint           q = lrg_circuit_add_node (c);
	const guint           source = lrg_circuit_add_source (c, p, 0, 12.0, 0.0, 0.0);
	const LrgCircuitPart  is = { .kind = LRG_CIRCUIT_KIND_ONE_WAY, .a = p, .b = q, .ohms = 0.01, .volts = 0.7 };
	const guint           diode = add (c, is);
	const guint           load = lrg_circuit_add_resistor (c, q, 0, 11.29);

	near (now (c, load).amps, 1.0, 1e-5);
	near (now (c, diode).volts, 0.71, 1e-4);
	g_assert_true (lrg_circuit_set_volts (c, source, -12.0));
	g_assert_cmpfloat (now (c, load).amps, ==, 0.0);
	g_assert_true (lrg_circuit_set_volts (c, source, 0.5));
	g_assert_cmpfloat (now (c, load).amps, ==, 0.0);
	g_assert_true (lrg_circuit_solve (c));
}

/* Cold it takes many times its current; hot it takes its watts. */
static void
test_lamp (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const guint           source = lrg_circuit_add_source (c, p, 0, 230.0, 0.1, 50.0);
	const LrgCircuitPart  is = { .kind = LRG_CIRCUIT_KIND_LAMP, .a = p, .volts = 230.0, .watts = 60.0 };
	const guint           lamp = add (c, is);
	const gdouble         hot = 60.0 / 230.0;
	gdouble               at[2];
	guint                 i;

	physics_check ("electric", "Current of a cold lamp by that of a hot one", "tungsten, 5.6 and 80 uohm cm; makers give 10 to 15", "", 14.0,
	               now (c, lamp).amps / hot, 1.5);
	for (i = 0; i < 100; i++)
		lrg_circuit_step (c, 0.01);
	near (now (c, lamp).kelvin, 2700.0, 0.01);
	near (now (c, lamp).watts, 60.0, 0.01);
	at[0] = now (c, lamp).amps;
	g_assert_true (lrg_circuit_set_volts (c, source, 115.0));
	for (i = 0; i < 300; i++)
		lrg_circuit_step (c, 0.01);
	at[1] = now (c, lamp).amps;
	physics_check ("electric", "Exponent of a lamp's current by its voltage", "makers' rule, 0.55 to 0.6", "", 0.575, log (at[0] / at[1]) / log (2.0), 0.03);
	/* the same in one long step */
	{
		g_autoptr(LrgCircuit) d = lrg_circuit_new ();
		guint                 other;
		LrgCircuitPart        same = is;

		same.a = lrg_circuit_add_node (d);
		(void) lrg_circuit_add_source (d, same.a, 0, 115.0, 0.1, 50.0);
		other = add (d, same);
		lrg_circuit_step (d, 1e4);
		near (now (d, other).kelvin, now (c, lamp).kelvin, 1e-3);
	}
	/* twice its voltage is the end of it */
	g_assert_true (lrg_circuit_set_volts (c, source, 460.0));
	for (i = 0; i < 1000 && !now (c, lamp).broken; i++)
		lrg_circuit_step (c, 1.0);
	physics_check ("electric", "Life of a lamp of 1000 h at twice its volts", "= makers' rule, V^-13", "s", 3.6e6 / 8192.0, i, 8.0);
	g_assert_cmpfloat (now (c, lamp).amps, ==, 0.0);
	g_assert_false (lrg_circuit_set_closed (c, lamp, TRUE));
	g_assert_true (lrg_circuit_renew (c, lamp));
	g_assert_cmpfloat (now (c, lamp).kelvin, <, 300.0);
	g_assert_cmpfloat (now (c, lamp).amps, >, 2.0);
}

static void
test_battery (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const LrgCircuitPart  is = { .kind = LRG_CIRCUIT_KIND_BATTERY, .a = p, .volts = 12.0, .ohms = 0.02, .watt_hours = 24.0, .level = 1.0 };
	const guint           battery = add (c, is);
	const guint           load = lrg_circuit_add_resistor (c, p, 0, 5.98);
	guint                 charger;
	guint                 minutes;
	LrgCircuitLedger      ledger;

	near (now (c, battery).volts, 12.7 * 5.98 / 6.0, 1e-9);
	for (minutes = 0; minutes < 600 && now (c, battery).level > 0.0; minutes++)
		lrg_circuit_step (c, 60.0);
	/* 25 W from 24 Wh */
	physics_check ("electric", "Minutes that 24 Wh feed 6 ohms from a battery of 12 V", "= 24 Wh by the mean of E^2 / R", "", 24.0 * 60.0 / (150.13 / 6.0), minutes, 1.0);
	lrg_circuit_get_ledger (c, &ledger);
	near (ledger.given, 24.0 * 3600.0, 0.02);
	near (ledger.heat, ledger.given, 1e-9);
	/* empty it gives nothing, but takes */
	near (now (c, load).amps, 0.0, 1e-12);
	charger = lrg_circuit_add_source (c, p, 0, 13.8, 0.1, 0.0);
	g_assert_cmpfloat (now (c, battery).amps, >, 5.0);
	for (minutes = 0; minutes < 600 && now (c, battery).level < 1.0; minutes++)
		lrg_circuit_step (c, 60.0);
	g_assert_cmpfloat (now (c, battery).level, ==, 1.0);
	g_assert_cmpfloat (fabs (now (c, battery).amps), <, 1e-9);
	near (now (c, load).amps, 13.8 / 6.08, 1e-6);
	lrg_circuit_get_ledger (c, &ledger);
	near (ledger.given, ledger.stored + ledger.heat + ledger.used, 1e-9);
	near (ledger.stored, 24.0 * 3600.0, 0.02);
	/* without the charger it takes over at once */
	g_assert_true (lrg_circuit_remove (c, charger));
	near (now (c, load).amps, 12.7 / 6.0, 1e-9);
	g_assert_true (lrg_circuit_renew (c, battery));
}

/* Every joule is somewhere, with every kind of part. */
static LrgCircuit *
make_house (guint *lamp,
            guint *fuse)
{
	LrgCircuit          *c = lrg_circuit_new ();
	guint                n[8];
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (n); i++)
		n[i] = lrg_circuit_add_node (c);
	(void) lrg_circuit_add_source (c, n[0], 0, 235.0, 0.2, 50.0);
	{
		const LrgCircuitPart parts[] = {
			{ .kind = LRG_CIRCUIT_KIND_RESIDUAL, .a = n[0], .b = n[1], .c = 0, .d = n[2], .ohms = 0.001, .amps = 0.03 },
			{ .kind = LRG_CIRCUIT_KIND_BREAKER, .a = n[1], .b = n[3], .ohms = 0.005, .amps = 16.0, .curve = LRG_CIRCUIT_CURVE_B },
			{ .kind = LRG_CIRCUIT_KIND_FUSE, .a = n[1], .b = n[4], .ohms = 0.005, .amps = 16.0 },
			{ .kind = LRG_CIRCUIT_KIND_LAMP, .a = n[3], .b = n[2], .volts = 230.0, .watts = 100.0 },
			{ .kind = LRG_CIRCUIT_KIND_LOAD, .a = n[3], .b = n[2], .volts = 230.0, .watts = 400.0, .power_factor = 0.7 },
			{ .kind = LRG_CIRCUIT_KIND_SWITCH, .a = n[4], .b = n[5], .ohms = 0.01 },
			{ .kind = LRG_CIRCUIT_KIND_TRANSFORMER, .a = n[5], .b = n[2], .c = n[6], .d = 0, .ohms = 0.05, .volts = 230.0, .ratio = 0.07, .watts = 3.0 },
			{ .kind = LRG_CIRCUIT_KIND_ONE_WAY, .a = n[6], .b = n[7], .ohms = 0.02, .volts = 1.4 },
			{ .kind = LRG_CIRCUIT_KIND_BATTERY, .a = n[7], .volts = 12.0, .ohms = 0.05, .watt_hours = 500.0, .level = 0.4 },
			{ .kind = LRG_CIRCUIT_KIND_RESISTOR, .a = n[7], .ohms = 6.0 }
		};
		guint ids[G_N_ELEMENTS (parts)];

		for (i = 0; i < G_N_ELEMENTS (parts); i++)
			ids[i] = add (c, parts[i]);
		*fuse = ids[2];
		*lamp = ids[3];
	}
	return c;
}

static void
test_ledger (void)
{
	guint                 lamp;
	guint                 fuse;
	g_autoptr(LrgCircuit) c = make_house (&lamp, &fuse);
	LrgCircuitLedger      l;
	guint                 i;

	for (i = 0; i < 2000; i++)
	{
		if (i == 700)
			g_assert_true (lrg_circuit_set_closed (c, fuse, FALSE));
		if (i == 1500)
			g_assert_true (lrg_circuit_set_closed (c, fuse, TRUE));
		lrg_circuit_step (c, 0.02);
	}
	lrg_circuit_get_ledger (c, &l);
	g_test_message ("%.1f J given, %.1f stored, %.1f heat, %.1f used", l.given, l.stored, l.heat, l.used);
	near (l.used, 500.0 * 40.0, 0.05);
	g_assert_cmpfloat (l.stored, >, 100.0);
	near (l.given, l.stored + l.heat + l.used, 1e-6);
}

static GBytes *
state_of (LrgCircuit *c)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (c), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (LrgCircuit  *c,
      GBytes      *bytes,
      GError     **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (c), buffer, error);
}

/* One that is saved, loaded into a new one and goes on is the one that never
 * stopped, to the bit, at every step. */
static void
test_state (void)
{
	guint                 lamp;
	guint                 fuse;
	g_autoptr(LrgCircuit) c = make_house (&lamp, &fuse);
	g_autoptr(LrgCircuit) d = lrg_circuit_new ();
	guint                 i;

	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (c)), ==, "circuit");
	for (i = 0; i < 300; i++)
	{
		g_autoptr(GBytes) a = state_of (c);
		g_autoptr(GBytes) b = NULL;
		g_autoptr(GBytes) e = NULL;
		g_autoptr(GError) error = NULL;

		g_assert_true (load (d, a, &error));
		g_assert_no_error (error);
		if (i % 50 == 20)
		{
			g_assert_true (lrg_circuit_set_closed (c, fuse, i % 100 != 20));
			g_assert_true (lrg_circuit_set_closed (d, fuse, i % 100 != 20));
		}
		lrg_circuit_step (c, 0.02);
		lrg_circuit_step (d, 0.02);
		b = state_of (c);
		e = state_of (d);
		g_assert_true (g_bytes_equal (b, e));
		g_assert_cmpfloat (now (c, lamp).amps, ==, now (d, lamp).amps);
	}
}

/* Cut off anywhere or with any bit turned, a state is refused or gives a circuit
 * that works; one that is refused changes nothing. */
static void
test_damage (void)
{
	guint                 lamp;
	guint                 fuse;
	g_autoptr(LrgCircuit) c = make_house (&lamp, &fuse);
	g_autoptr(GBytes)     good = state_of (c);
	gsize                 length;
	const guint8         *data = g_bytes_get_data (good, &length);
	gsize                 i;
	guint                 refused = 0;

	for (i = 0; i < length; i++)
	{
		g_autoptr(GBytes) cut = g_bytes_new (data, i);
		g_autoptr(GError) error = NULL;

		g_assert_false (load (c, cut, &error));
		g_assert_nonnull (error);
	}
	for (i = 0; i < length * 8; i++)
	{
		g_autofree guint8    *turned = g_memdup2 (data, length);
		g_autoptr(GBytes)     bytes = NULL;
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgCircuit) d = lrg_circuit_new ();

		turned[i / 8] ^= (guint8) (1u << i % 8);
		bytes = g_bytes_new (turned, length);
		if (!load (d, bytes, &error))
		{
			g_assert_nonnull (error);
			refused++;
			continue;
		}
		lrg_circuit_step (d, 0.02);
		g_assert_true (isfinite (lrg_circuit_get_volts (d, 1, 0)));
		{
			/* what was let in stays something that can be saved */
			g_autoptr(GBytes)     again = state_of (d);
			g_autoptr(LrgCircuit) next = lrg_circuit_new ();

			g_assert_true (load (next, again, &error));
			g_assert_no_error (error);
		}
	}
	g_test_message ("%u of %" G_GSIZE_FORMAT " refused", refused, length * 8);
	{
		g_autoptr(GBytes) after = state_of (c);
		g_autofree guint8 *other = g_memdup2 (data, length);
		g_autoptr(GBytes) version = NULL;
		g_autoptr(GError) error = NULL;

		g_assert_true (g_bytes_equal (good, after));
		other[0]++;
		version = g_bytes_new (other, length);
		g_assert_false (load (c, version, &error));
		g_assert_error (error, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_STATE);
	}
}

static void
test_refused (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const LrgCircuitPart  bad[] = {
		{ .kind = (LrgCircuitKind) 99, .a = p }, { .kind = LRG_CIRCUIT_KIND_RESISTOR, .a = p, .ohms = -1.0 },
		{ .kind = LRG_CIRCUIT_KIND_RESISTOR, .a = p, .ohms = NAN }, { .kind = LRG_CIRCUIT_KIND_SOURCE, .a = p, .volts = INFINITY },
		{ .kind = LRG_CIRCUIT_KIND_SOURCE, .a = p, .volts = 1.0, .hertz = -50.0 }, { .kind = LRG_CIRCUIT_KIND_ONE_WAY, .a = p, .volts = -1.0 },
		{ .kind = LRG_CIRCUIT_KIND_LAMP, .a = p, .volts = 230.0 }, { .kind = LRG_CIRCUIT_KIND_LAMP, .a = p, .watts = 60.0 },
		{ .kind = LRG_CIRCUIT_KIND_LOAD, .a = p, .volts = 230.0, .watts = -1.0 },
		{ .kind = LRG_CIRCUIT_KIND_LOAD, .a = p, .volts = 230.0, .watts = 1.0, .power_factor = 1.5 },
		{ .kind = LRG_CIRCUIT_KIND_FUSE, .a = p }, { .kind = LRG_CIRCUIT_KIND_BREAKER, .a = p, .amps = 16.0, .curve = (LrgCircuitCurve) 9 },
		{ .kind = LRG_CIRCUIT_KIND_RESIDUAL, .a = p, .c = p }, { .kind = LRG_CIRCUIT_KIND_TRANSFORMER, .a = p, .c = p, .volts = 230.0 },
		{ .kind = LRG_CIRCUIT_KIND_BATTERY, .a = p, .volts = 12.0 }, { .kind = LRG_CIRCUIT_KIND_BATTERY, .a = p, .volts = 12.0, .watt_hours = 1.0, .level = 2.0 }
	};
	guint                 i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_cmpuint (lrg_circuit_add (c, &bad[i], &error), ==, 0);
		g_assert_error (error, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_VALUE);
	}
	{
		const LrgCircuitPart nowhere = { .a = p, .b = 77, .ohms = 1.0 };
		const LrgCircuitPart same = { .a = p, .b = p, .ohms = 1.0 };
		g_autoptr(GError)    one = NULL;
		g_autoptr(GError)    two = NULL;

		g_assert_cmpuint (lrg_circuit_add (c, &nowhere, &one), ==, 0);
		g_assert_error (one, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_NODE);
		g_assert_cmpuint (lrg_circuit_add (c, &same, &two), ==, 0);
		g_assert_error (two, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_NODE);
	}
	for (i = 0; i < LRG_CIRCUIT_MAX_NODES; i++)
		g_assert_cmpuint (lrg_circuit_add_resistor (c, p, 0, 1.0), !=, 0);
	{
		const LrgCircuitPart more = { .a = p, .ohms = 1.0 };
		g_autoptr(GError)    error = NULL;

		g_assert_cmpuint (lrg_circuit_add (c, &more, &error), ==, 0);
		g_assert_error (error, LRG_CIRCUIT_ERROR, LRG_CIRCUIT_ERROR_FULL);
	}
	for (i = 1; i < LRG_CIRCUIT_MAX_NODES; i++)
		g_assert_cmpuint (lrg_circuit_add_node (c), !=, 0);
	g_assert_cmpuint (lrg_circuit_add_node (c), ==, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/circuit/series", test_series);
	g_test_add_func ("/circuit/bridge", test_bridge);
	g_test_add_func ("/circuit/transformer", test_transformer);
	g_test_add_func ("/circuit/sources", test_sources);
	g_test_add_func ("/circuit/floating", test_floating);
	g_test_add_func ("/circuit/empty", test_empty);
	g_test_add_func ("/circuit/changes", test_changes);
	g_test_add_func ("/circuit/load", test_load);
	g_test_add_func ("/circuit/one-way", test_one_way);
	g_test_add_func ("/circuit/lamp", test_lamp);
	g_test_add_func ("/circuit/battery", test_battery);
	g_test_add_func ("/circuit/ledger", test_ledger);
	g_test_add_func ("/circuit/state", test_state);
	g_test_add_func ("/circuit/damage", test_damage);
	g_test_add_func ("/circuit/refused", test_refused);
	return g_test_run ();
}
