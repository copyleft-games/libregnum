/* test-wiring.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWiring: names, cables that warm, files, saved games.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define CELSIUS 273.15

/* Adds a part; the texts may be NULL. */
static guint
put (LrgWiring     *w,
     const gchar   *name,
     const gchar   *from,
     LrgWiringPart  part)
{
	g_autoptr(GError) error = NULL;
	guint             id;

	part.from = from;
	id = lrg_wiring_add (w, name, &part, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (id, !=, 0);
	return id;
}

static LrgWiringPart
usual (LrgWiringKind kind)
{
	LrgWiringPart part;

	lrg_wiring_part_init (&part, kind);
	return part;
}

static LrgWiringReading
look (LrgWiring   *w,
      const gchar *name)
{
	LrgWiringReading r;

	g_assert_true (lrg_wiring_read (w, lrg_wiring_find (w, name), &r));
	return r;
}

/* A mains, a residual-current device, two breakers, a lamp behind a switch and a
 * kettle at a socket. */
static LrgWiring *
make_house (void)
{
	LrgWiring    *w = lrg_wiring_new ();
	LrgWiringPart part;

	(void) put (w, "grid", NULL, usual (LRG_WIRING_KIND_SOURCE));
	(void) put (w, "main", "grid", usual (LRG_WIRING_KIND_RESIDUAL));
	part = usual (LRG_WIRING_KIND_BREAKER);
	part.amps = 10.0;
	(void) put (w, "light", "main", part);
	(void) put (w, "kitchen", "main", usual (LRG_WIRING_KIND_BREAKER));
	part = usual (LRG_WIRING_KIND_CABLE);
	(void) put (w, "to switch", "light", part);
	part.area = 2.5;
	part.length = 20.0;
	part.to = "socket";
	(void) put (w, "to socket", "kitchen", part);
	(void) put (w, "switch", "to switch", usual (LRG_WIRING_KIND_SWITCH));
	(void) put (w, "lamp", "switch", usual (LRG_WIRING_KIND_LAMP));
	(void) put (w, "socket", NULL, usual (LRG_WIRING_KIND_JUNCTION));
	part = usual (LRG_WIRING_KIND_HEATER);
	part.watts = 2000.0;
	(void) put (w, "kettle", "socket", part);
	return w;
}

static void
test_house (void)
{
	g_autoptr(LrgWiring) w = make_house ();
	g_auto(GStrv)        loose = lrg_wiring_get_loose (w);
	LrgWiringReading     r;
	gdouble              given;
	guint                i;

	g_assert_cmpuint (g_strv_length (loose), ==, 0);
	for (i = 0; i < 100; i++)
		lrg_wiring_step (w, 0.02);
	r = look (w, "lamp");
	g_assert_cmpfloat (r.volts, >, 225.0);
	g_assert_cmpfloat (r.volts, <, 230.0);
	g_assert_cmpfloat (r.share, >, 0.95);
	g_assert_cmpfloat (r.share, <, 1.0);
	g_assert_cmpfloat (r.kelvin, >, 2500.0);
	g_assert_cmpfloat_with_epsilon (r.hertz, 50.0, 1e-9);
	/* the kettle by hand: 26.45 ohms behind the mains' 0.25 and 20 m there and back */
	r = look (w, "kettle");
	{
		const gdouble copper = 1.72e-8 * 20.0 / 2.5e-6;
		const gdouble all = 26.45 + 0.25 + 2.0 * copper + 0.02;

		g_assert_cmpfloat_with_epsilon (r.volts, 230.0 * 26.45 / all, 0.6);
		g_assert_cmpfloat_with_epsilon (r.amps, 230.0 / all, 0.05);
	}
	g_assert_cmpfloat_with_epsilon (look (w, "socket").amps, r.amps, 1e-6);
	g_assert_cmpfloat (look (w, "main").astray, <, 1e-6);
	g_assert_cmpfloat (fabs (look (w, "kettle").casing), <, 1e-6);
	/* what the mains gives goes into these and the wires */
	given = look (w, "grid").watts;
	g_assert_cmpfloat (given, >, look (w, "lamp").watts + r.watts + look (w, "to socket").watts);
	g_assert_cmpfloat (given, <, 1.03 * (look (w, "lamp").watts + r.watts + look (w, "to socket").watts));

	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "switch"), FALSE));
	lrg_wiring_step (w, 0.02);
	r = look (w, "lamp");
	g_assert_cmpfloat (fabs (r.amps), <, 1e-9);
	g_assert_cmpfloat (r.share, <, 1e-9);
	g_assert_false (look (w, "switch").closed);
	g_assert_cmpfloat (look (w, "kettle").share, >, 0.9);
}

typedef struct
{
	guint n;
	gchar name[32];
} Heard;

static void
on_opened (LrgWiring   *w,
           guint        id,
           const gchar *name,
           gpointer     data)
{
	Heard *heard = data;

	g_assert_cmpuint (lrg_wiring_find (w, name), ==, id);
	heard->n++;
	g_strlcpy (heard->name, name, sizeof heard->name);
	/* anything may be done here */
	g_assert_true (lrg_wiring_remove (w, lrg_wiring_find (w, "kettle")));
}

/* A short at the socket opens its breaker and no other; a casing that is live opens the
 * residual-current device. */
static void
test_faults (void)
{
	g_autoptr(LrgWiring) w = make_house ();
	Heard                heard = { 0, "" };
	LrgCircuit          *c = lrg_wiring_get_circuit (w);
	const guint          socket = lrg_wiring_find (w, "socket");
	guint                fault;
	guint                i;

	g_signal_connect (w, "opened", G_CALLBACK (on_opened), &heard);
	fault = lrg_circuit_add_resistor (c, lrg_wiring_get_node (w, socket, FALSE, 0), lrg_wiring_get_node (w, socket, TRUE, 1), 0.01);
	g_assert_cmpuint (fault, !=, 0);
	for (i = 0; i < 20 && heard.n == 0; i++)
		lrg_wiring_step (w, 0.01);
	g_assert_cmpuint (heard.n, ==, 1);
	g_assert_cmpstr (heard.name, ==, "kitchen");
	g_assert_cmpuint (lrg_wiring_find (w, "kettle"), ==, 0);
	g_assert_true (look (w, "main").closed);
	g_assert_true (lrg_circuit_remove (c, fault));
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "kitchen"), TRUE));
	g_signal_handlers_disconnect_by_data (w, &heard);
	(void) put (w, "kettle", "socket", usual (LRG_WIRING_KIND_HEATER));
	for (i = 0; i < 50; i++)
		lrg_wiring_step (w, 0.01);
	g_assert_true (look (w, "kitchen").closed);

	fault = lrg_circuit_add_resistor (c, lrg_wiring_get_node (w, socket, FALSE, 0), lrg_wiring_get_node (w, socket, FALSE, 2), 1000.0);
	g_assert_cmpuint (fault, !=, 0);
	lrg_wiring_step (w, 0.001);
	g_assert_cmpfloat_with_epsilon (look (w, "main").astray, 0.23, 0.01);
	for (i = 0; i < 40; i++)
		lrg_wiring_step (w, 0.01);
	g_assert_false (look (w, "main").closed);
	g_assert_true (look (w, "kitchen").closed);
	g_assert_cmpfloat (fabs (look (w, "lamp").volts), <, 1e-6);
}

/* Without an earth conductor the casing stays live. */
static void
test_casing (void)
{
	g_autoptr(LrgWiring) w = lrg_wiring_new ();
	LrgWiringPart        part = usual (LRG_WIRING_KIND_CABLE);
	guint                k;

	(void) put (w, "grid", NULL, usual (LRG_WIRING_KIND_SOURCE));
	part.cores = 2;
	(void) put (w, "old", "grid", part);
	part.cores = 3;
	(void) put (w, "new", "grid", part);
	(void) put (w, "a", "old", usual (LRG_WIRING_KIND_HEATER));
	(void) put (w, "b", "new", usual (LRG_WIRING_KIND_HEATER));
	for (k = 0; k < 2; k++)
	{
		const guint id = lrg_wiring_find (w, k == 0 ? "a" : "b");

		(void) lrg_circuit_add_resistor (lrg_wiring_get_circuit (w), lrg_wiring_get_node (w, id, FALSE, 0), lrg_wiring_get_node (w, id, FALSE, 2), 500.0);
	}
	lrg_wiring_step (w, 0.01);
	g_assert_cmpfloat (look (w, "a").casing, >, 220.0);
	g_assert_cmpfloat (look (w, "b").casing, <, 1.0);
}

/* A battery behind a transformer and a rectifier takes up; without the mains it feeds. */
static void
test_charger (void)
{
	g_autoptr(LrgWiring) w = lrg_wiring_new ();
	LrgWiringPart        part = usual (LRG_WIRING_KIND_TRANSFORMER);
	guint                grid = put (w, "grid", NULL, usual (LRG_WIRING_KIND_SOURCE));
	gdouble              before;
	guint                i;

	part.ratio = 16.0 / 230.0;
	part.ohms = 0.3;
	(void) put (w, "transformer", "grid", part);
	part = usual (LRG_WIRING_KIND_RECTIFIER);
	(void) put (w, "rectifier", "transformer", part);
	part = usual (LRG_WIRING_KIND_BATTERY);
	part.level = 0.5;
	part.to = "rectifier.out";
	(void) put (w, "battery", NULL, part);
	part = usual (LRG_WIRING_KIND_LAMP);
	part.volts = 12.0;
	part.watts = 20.0;
	(void) put (w, "lamp", "battery", part);
	for (i = 0; i < 60; i++)
		lrg_wiring_step (w, 1.0);
	g_assert_cmpfloat (look (w, "battery").level, >, 0.5);
	g_assert_cmpfloat (look (w, "battery").watts, <, 0.0);
	g_assert_cmpfloat (look (w, "lamp").share, >, 0.9);
	g_assert_cmpfloat (look (w, "transformer").volts, >, 225.0);
	g_assert_true (lrg_wiring_set_volts (w, grid, 0.0));
	before = look (w, "battery").level;
	for (i = 0; i < 60; i++)
		lrg_wiring_step (w, 1.0);
	g_assert_cmpfloat (look (w, "battery").level, <, before);
	g_assert_cmpfloat (look (w, "battery").watts, >, 15.0);
	/* nothing goes back into the mains */
	g_assert_cmpfloat (fabs (look (w, "rectifier").amps), <, 1e-3);
}

static void
test_names (void)
{
	g_autoptr(LrgWiring) w = lrg_wiring_new ();
	LrgWiringPart        part = usual (LRG_WIRING_KIND_LAMP);
	LrgWiringPart        got;
	LrgWiringReading     r;
	g_auto(GStrv)        loose = NULL;
	g_autofree guint    *ids = NULL;
	guint                lamp;
	guint                grid;
	guint                n = 0;

	lamp = put (w, "lamp", "grid", part);
	loose = lrg_wiring_get_loose (w);
	g_assert_cmpuint (g_strv_length (loose), ==, 1);
	g_assert_cmpstr (loose[0], ==, "lamp: grid");
	lrg_wiring_step (w, 0.1);
	g_assert_cmpfloat (look (w, "lamp").share, ==, 0.0);
	grid = put (w, "grid", NULL, usual (LRG_WIRING_KIND_SOURCE));
	(void) put (w, "other", NULL, usual (LRG_WIRING_KIND_JUNCTION));
	for (n = 0; n < 50; n++)
		lrg_wiring_step (w, 0.1);
	g_assert_cmpfloat (look (w, "lamp").share, >, 0.95);
	/* unplugged, plugged in where nothing is, and back */
	g_assert_true (lrg_wiring_join (w, lamp, "other", NULL));
	lrg_wiring_step (w, 0.1);
	g_assert_cmpfloat (look (w, "lamp").share, <, 1e-6);
	g_assert_true (lrg_wiring_join (w, lamp, NULL, "grid"));
	for (n = 0; n < 50; n++)
		lrg_wiring_step (w, 0.1);
	g_assert_cmpfloat (look (w, "lamp").share, >, 0.95);
	g_assert_true (lrg_wiring_get (w, lamp, &got));
	g_assert_null (got.from);
	g_assert_cmpstr (got.to, ==, "grid");
	g_assert_false (got.open);
	/* to itself: nothing */
	g_assert_true (lrg_wiring_join (w, lamp, "lamp", got.to));
	lrg_wiring_step (w, 0.1);
	g_assert_cmpfloat (look (w, "lamp").share, >, 0.95);

	g_assert_true (lrg_wiring_remove (w, grid));
	g_assert_false (lrg_wiring_remove (w, grid));
	g_assert_false (lrg_wiring_read (w, grid, &r));
	g_assert_false (lrg_wiring_get (w, grid, &got));
	g_assert_null (lrg_wiring_get_name (w, grid));
	g_assert_cmpuint (lrg_wiring_find (w, "grid"), ==, 0);
	g_assert_cmpuint (lrg_wiring_get_node (w, grid, FALSE, 0), ==, 0);
	g_assert_cmpuint (lrg_wiring_get_node (w, lamp, FALSE, 3), ==, 0);
	lrg_wiring_step (w, 0.1);
	g_assert_cmpfloat (look (w, "lamp").share, ==, 0.0);
	/* the place is used again, the number is not, and the lamp finds it */
	g_assert_cmpuint (put (w, "grid", NULL, usual (LRG_WIRING_KIND_SOURCE)), !=, grid);
	for (n = 0; n < 50; n++)
		lrg_wiring_step (w, 0.1);
	g_assert_cmpfloat (look (w, "lamp").share, >, 0.95);
	g_assert_cmpstr (lrg_wiring_get_name (w, lamp), ==, "lamp");
	ids = lrg_wiring_list (w, &n);
	g_assert_cmpuint (n, ==, 3);
	g_assert_cmpuint (ids[0], ==, lamp);
}

/* A motor is volts of its own behind its winding: it takes what the two leave, and
 * gives when its own are more. */
static void
test_motor (void)
{
	g_autoptr(LrgWiring) w = lrg_wiring_new ();
	g_autoptr(LrgWiring) other = lrg_wiring_new ();
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *text = NULL;
	LrgWiringPart        part = usual (LRG_WIRING_KIND_SOURCE);
	guint                motor;
	gdouble              volts;
	gdouble              ohms;

	part.volts = 100.0;
	part.ohms = 1.0;
	(void) put (w, "grid", NULL, part);
	(void) put (w, "switch", "grid", usual (LRG_WIRING_KIND_SWITCH));
	part = usual (LRG_WIRING_KIND_HEATER);
	part.volts = 100.0;
	part.watts = 1000.0;
	(void) put (w, "heater", "switch", part);
	part = usual (LRG_WIRING_KIND_MOTOR);
	part.ohms = 4.0;
	motor = put (w, "motor", "switch", part);
	/* 100 V behind 1 ohm, the switch's 2 mohm and some of contacts; 10 ohms beside it */
	g_assert_true (lrg_wiring_get_supply (w, motor, &volts, &ohms));
	g_assert_cmpfloat_with_epsilon (volts, 100.0 * 10.0 / 11.002, 0.05);
	g_assert_cmpfloat_with_epsilon (ohms, 1.002 * 10.0 / 11.002, 0.005);
	/* held, at 50 V, and driven on by what turns it */
	lrg_wiring_step (w, 0.01);
	g_assert_cmpfloat_with_epsilon (look (w, "motor").amps, volts / (ohms + 4.0), 1e-4);
	g_assert_cmpfloat (look (w, "motor").watts, >, 0.0);
	g_assert_true (lrg_wiring_set_volts (w, motor, 50.0));
	lrg_wiring_step (w, 0.01);
	g_assert_cmpfloat_with_epsilon (look (w, "motor").amps, (volts - 50.0) / (ohms + 4.0), 1e-4);
	g_assert_true (lrg_wiring_set_volts (w, motor, 150.0));
	lrg_wiring_step (w, 0.01);
	g_assert_cmpfloat (look (w, "motor").watts, <, 0.0);
	/* what it sees does not go by what it makes */
	{
		gdouble now;

		g_assert_true (lrg_wiring_get_supply (w, motor, &now, &ohms));
		g_assert_cmpfloat_with_epsilon (now, volts, 1e-6);
	}
	g_assert_true (lrg_wiring_set_ohms (w, motor, 1e12));
	lrg_wiring_step (w, 0.01);
	g_assert_cmpfloat (fabs (look (w, "motor").amps), <, 1e-6);
	g_assert_false (lrg_wiring_set_ohms (w, motor, -1.0));
	g_assert_false (lrg_wiring_set_ohms (w, motor, NAN));
	g_assert_false (lrg_wiring_set_ohms (w, lrg_wiring_find (w, "heater"), 5.0));
	g_assert_false (lrg_wiring_set_ohms (w, 999, 5.0));
	/* switched off there is the heater and nothing before it */
	g_assert_true (lrg_wiring_set_ohms (w, motor, 4.0));
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "switch"), FALSE));
	g_assert_true (lrg_wiring_get_supply (w, motor, &volts, &ohms));
	g_assert_cmpfloat (fabs (volts), <, 1e-6);
	g_assert_cmpfloat_with_epsilon (ohms, 10.0, 0.01);
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "heater"), FALSE));
	g_assert_true (lrg_wiring_get_supply (w, motor, &volts, &ohms));
	g_assert_true (isinf (ohms));
	g_assert_false (lrg_wiring_get_supply (w, 999, &volts, &ohms));
	/* as text, and what it makes is saved */
	g_assert_true (lrg_wiring_load_data (other, "type: circuit\nparts:\n  motor: {kind: motor, ohms: 2}\n", NULL, NULL, &error));
	g_assert_no_error (error);
	text = lrg_wiring_save (w);
	g_assert_true (lrg_wiring_load (other, text, NULL, &error));
	g_assert_no_error (error);
	{
		LrgWiringPart now;

		g_assert_true (lrg_wiring_get (other, lrg_wiring_find (other, "motor"), &now));
		g_assert_true (now.kind == LRG_WIRING_KIND_MOTOR);
		g_assert_cmpfloat (now.volts, ==, 150.0);
	}
}

static void
test_setters (void)
{
	g_autoptr(LrgWiring) w = make_house ();
	LrgWiringPart        part = usual (LRG_WIRING_KIND_LOAD);
	const guint          lamp = lrg_wiring_find (w, "lamp");
	const guint          kettle = lrg_wiring_find (w, "kettle");
	const guint          grid = lrg_wiring_find (w, "grid");
	guint                load;
	guint                i;

	load = put (w, "radio", "socket", part);
	g_assert_true (lrg_wiring_set_watts (w, load, 300.0));
	g_assert_true (lrg_wiring_set_watts (w, kettle, 500.0));
	g_assert_false (lrg_wiring_set_watts (w, kettle, -1.0));
	g_assert_false (lrg_wiring_set_watts (w, kettle, NAN));
	g_assert_false (lrg_wiring_set_watts (w, lamp, 5.0));
	g_assert_false (lrg_wiring_set_watts (w, 999, 5.0));
	g_assert_false (lrg_wiring_set_volts (w, lamp, 5.0));
	g_assert_false (lrg_wiring_set_volts (w, grid, NAN));
	g_assert_false (lrg_wiring_set_closed (w, lrg_wiring_find (w, "socket"), FALSE));
	g_assert_false (lrg_wiring_renew (w, kettle));
	lrg_wiring_step (w, 0.1);
	g_assert_cmpfloat_with_epsilon (look (w, "radio").watts, 300.0, 1e-3);
	g_assert_cmpfloat_with_epsilon (look (w, "kettle").watts, 500.0, 15.0);
	g_assert_true (lrg_wiring_set_watts (w, kettle, 0.0));
	lrg_wiring_step (w, 0.1);
	g_assert_cmpfloat (look (w, "kettle").watts, ==, 0.0);
	/* a cable may be cut as a switch is */
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "to socket"), FALSE));
	lrg_wiring_step (w, 0.1);
	g_assert_cmpfloat (fabs (look (w, "radio").watts), <, 1e-6);
	/* the lamp at twice its volts burns out within the minute, and a new one lights */
	g_assert_true (lrg_wiring_set_volts (w, grid, 520.0));
	for (i = 0; i < 6000 && !look (w, "lamp").broken; i++)
		lrg_wiring_step (w, 0.1);
	g_assert_true (look (w, "lamp").broken);
	g_assert_true (lrg_wiring_set_volts (w, grid, 230.0));
	g_assert_false (lrg_wiring_set_closed (w, lamp, TRUE));
	g_assert_true (lrg_wiring_renew (w, lamp));
	for (i = 0; i < 50; i++)
		lrg_wiring_step (w, 0.1);
	g_assert_cmpfloat (look (w, "lamp").share, >, 0.9);
	g_assert_true (lrg_wiring_set_ambient (w, 0, 260.0));
	g_assert_true (lrg_wiring_set_ambient (w, lrg_wiring_find (w, "to switch"), 300.0));
	g_assert_false (lrg_wiring_set_ambient (w, lamp, 300.0));
	g_assert_false (lrg_wiring_set_ambient (w, 0, 0.0));
	lrg_wiring_step (w, 1e6);
	g_assert_cmpfloat_with_epsilon (look (w, "to socket").kelvin, 260.0, 0.5);
	g_assert_cmpfloat_with_epsilon (look (w, "to switch").kelvin, 300.0, 0.5);
}

static void
refuse (LrgWiring           *w,
        const gchar         *name,
        const LrgWiringPart *part,
        gint                 code)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *before = lrg_wiring_to_data (w);
	g_autofree gchar *after = NULL;
	/* what was begun of it in the circuit is gone again */
	g_autoptr(LrgStateBuffer) nodes = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) left = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_wiring_get_circuit (w)), nodes);
	g_assert_cmpuint (lrg_wiring_add (w, name, part, &error), ==, 0);
	g_assert_error (error, LRG_WIRING_ERROR, code);
	after = lrg_wiring_to_data (w);
	g_assert_cmpstr (before, ==, after);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_wiring_get_circuit (w)), left);
	g_assert_cmpuint (lrg_state_buffer_get_size (left), <=, lrg_state_buffer_get_size (nodes) + 8 * 16);
}

static void
test_errors (void)
{
	g_autoptr(LrgWiring) w = make_house ();
	const LrgWiringPart  cable = usual (LRG_WIRING_KIND_CABLE);
	LrgWiringPart        part = cable;

	refuse (w, NULL, &part, LRG_WIRING_ERROR_NAME);
	refuse (w, "", &part, LRG_WIRING_ERROR_NAME);
	refuse (w, "\xff", &part, LRG_WIRING_ERROR_NAME);
	refuse (w, "lamp", &part, LRG_WIRING_ERROR_NAME);
	part.length = 0.0;
	refuse (w, "x", &part, LRG_WIRING_ERROR_VALUE);
	part = cable;
	part.area = NAN;
	refuse (w, "x", &part, LRG_WIRING_ERROR_VALUE);
	part = cable;
	part.cores = 4;
	refuse (w, "x", &part, LRG_WIRING_ERROR_VALUE);
	part = cable;
	part.cooling = -1.0;
	refuse (w, "x", &part, LRG_WIRING_ERROR_VALUE);
	part = cable;
	part.conductor = "no such metal";
	refuse (w, "x", &part, LRG_WIRING_ERROR_SUBSTANCE);
	part.conductor = "pvc";
	refuse (w, "x", &part, LRG_WIRING_ERROR_SUBSTANCE);
	part = cable;
	part.insulation = "no such plastic";
	refuse (w, "x", &part, LRG_WIRING_ERROR_SUBSTANCE);
	part = usual (LRG_WIRING_KIND_HEATER);
	part.volts = 0.0;
	refuse (w, "x", &part, LRG_WIRING_ERROR_VALUE);
	part = usual (LRG_WIRING_KIND_BREAKER);
	part.amps = -1.0;
	refuse (w, "x", &part, LRG_WIRING_ERROR_VALUE);
	part = usual (LRG_WIRING_KIND_SOURCE);
	part.earth_ohms = NAN;
	refuse (w, "x", &part, LRG_WIRING_ERROR_VALUE);
	part = cable;
	part.from = "\xff";
	refuse (w, "x", &part, LRG_WIRING_ERROR_VALUE);
	g_assert_false (lrg_wiring_join (w, lrg_wiring_find (w, "lamp"), "\xff", NULL));
	part.from = NULL;
	part.kind = (LrgWiringKind) 99;
	refuse (w, "x", &part, LRG_WIRING_ERROR_VALUE);
}

static void
test_full (void)
{
	g_autoptr(LrgWiring) w = lrg_wiring_new ();
	const LrgWiringPart  part = usual (LRG_WIRING_KIND_JUNCTION);
	g_autoptr(GError)    error = NULL;
	guint                i;

	for (i = 0; error == NULL; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("%u", i);

		g_assert_cmpuint (i, <=, 65535);
		if (lrg_wiring_add (w, name, &part, &error) == 0)
			break;
	}
	g_assert_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FULL);
	g_assert_cmpuint (i, >, 20000);
	g_assert_true (lrg_wiring_remove (w, lrg_wiring_find (w, "17")));
	(void) put (w, "again", NULL, part);
}

/* ----- Heat ----- */

/* IS 732:2019, table 21 and 22, the numbers of IEC 60364-5-52: two loaded conductors in
 * air of 30 C. */
static void
test_ampacity (void)
{
	static const gdouble copper[][2] = { { 1.5, 19.5 }, { 2.5, 27 }, { 4, 36 }, { 6, 46 }, { 10, 63 }, { 16, 85 }, { 25, 112 }, { 50, 168 }, { 120, 299 } };
	static const gdouble aluminium[][2] = { { 2.5, 21 }, { 4, 28 }, { 6, 36 }, { 10, 49 }, { 16, 66 }, { 25, 83 } };
	static const gdouble xlpe[][2] = { { 1.5, 24 }, { 2.5, 33 }, { 4, 45 }, { 6, 58 }, { 10, 80 }, { 16, 107 }, { 25, 138 } };
	LrgWiringPart        part = usual (LRG_WIRING_KIND_CABLE);
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (copper); i++)
	{
		part.area = copper[i][0];
		physics_check ("electric", physics_words ("Amperes of copper, %g mm2 in PVC on a wall", part.area), "= IEC 60364-5-52, method C, 70 C in 30 C", "A",
		               copper[i][1], lrg_wiring_get_ampacity (&part, CELSIUS + 30.0, CELSIUS + 70.0), 0.05 * copper[i][1]);
	}
	part.conductor = "pure-aluminium";
	for (i = 0; i < G_N_ELEMENTS (aluminium); i++)
	{
		part.area = aluminium[i][0];
		physics_check ("electric", physics_words ("Amperes of aluminium, %g mm2 in PVC on a wall", part.area), "IEC 60364-5-52, method C, 70 C in 30 C", "A",
		               aluminium[i][1], lrg_wiring_get_ampacity (&part, CELSIUS + 30.0, CELSIUS + 70.0), 0.06 * aluminium[i][1]);
	}
	/* big ones carry less than the rule by the area says */
	part.area = 50.0;
	physics_off ("electric", "Amperes of aluminium, 50 mm2 in PVC on a wall", "IEC 60364-5-52, method C, 70 C in 30 C", "A", 125.0,
	             lrg_wiring_get_ampacity (&part, CELSIUS + 30.0, CELSIUS + 70.0), 7.5, 13.0);
	part.conductor = "copper";
	for (i = 0; i < G_N_ELEMENTS (xlpe); i++)
	{
		part.area = xlpe[i][0];
		physics_check ("electric", physics_words ("Amperes of copper, %g mm2 at 90 C on a wall", part.area), "IEC 60364-5-52, method C, XLPE in 30 C", "A",
		               xlpe[i][1], lrg_wiring_get_ampacity (&part, CELSIUS + 30.0, CELSIUS + 90.0), 0.06 * xlpe[i][1]);
	}
	part.cooling = 0.55;
	part.area = 1.5;
	physics_check ("electric", "Amperes of copper, 1.5 mm2 inside an insulated wall", "IEC 60364-5-52, method A1, with cooling 0.55", "A", 14.5,
	               lrg_wiring_get_ampacity (&part, CELSIUS + 30.0, CELSIUS + 70.0), 0.7);
	g_assert_true (isnan (lrg_wiring_get_ampacity (&part, 300.0, 300.0)));
	g_assert_true (isnan (lrg_wiring_get_ampacity (&part, NAN, 340.0)));
	part.conductor = "pvc";
	g_assert_true (isnan (lrg_wiring_get_ampacity (&part, 300.0, 340.0)));
	part.kind = LRG_WIRING_KIND_LAMP;
	g_assert_true (isnan (lrg_wiring_get_ampacity (&part, 300.0, 340.0)));
}

/* A cable that a source drives @amps through. */
static LrgWiring *
make_loop (const LrgWiringPart *cable,
           gdouble              amps,
           gdouble              ambient)
{
	LrgWiring    *w = lrg_wiring_new ();
	LrgWiringPart part = usual (LRG_WIRING_KIND_SOURCE);

	g_assert_true (lrg_wiring_set_ambient (w, 0, ambient));
	part.volts = 1e5;
	part.ohms = 1e5 / amps;
	part.hertz = 0.0;
	(void) put (w, "source", NULL, part);
	(void) put (w, "cable", "source", *cable);
	(void) lrg_circuit_add_resistor (lrg_wiring_get_circuit (w), lrg_wiring_get_node (w, lrg_wiring_find (w, "cable"), TRUE, 0),
	                                 lrg_wiring_get_node (w, lrg_wiring_find (w, "cable"), TRUE, 1), 1e-3);
	return w;
}

/* Amperes, held as long as a breaker lets them, warm by what the metal holds: the k of
 * IEC 60364-4-43.  And what a cable may carry warms it so far in the end. */
static void
test_short_heat (void)
{
	static const struct { const gchar *metal; gdouble k; } metals[] = { { "copper", 115.0 }, { "pure-aluminium", 76.0 } };
	LrgWiringPart part = usual (LRG_WIRING_KIND_CABLE);
	guint         i;
	guint         k;

	for (i = 0; i < G_N_ELEMENTS (metals); i++)
	{
		g_autoptr(LrgWiring) w = NULL;
		const gdouble        amps = metals[i].k * 16.0 / sqrt (0.1);

		part.conductor = metals[i].metal;
		part.area = 16.0;
		w = make_loop (&part, amps, CELSIUS + 70.0);
		for (k = 0; look (w, "cable").kelvin < CELSIUS + 160.0; k++)
		{
			g_assert_cmpuint (k, <, 10000);
			lrg_wiring_step (w, 0.0005);
		}
		physics_check ("electric", physics_words ("k of %s in PVC, from 70 to 160 C", metals[i].metal), "IEC 60364-4-43, table 43A", "A s^0.5/mm2", metals[i].k,
		               amps * sqrt (k * 0.0005) / 16.0, 0.05 * metals[i].k);
	}
	part = usual (LRG_WIRING_KIND_CABLE);
	{
		const gdouble        amps = lrg_wiring_get_ampacity (&part, CELSIUS + 30.0, CELSIUS + 70.0);
		g_autoptr(LrgWiring) w = make_loop (&part, amps, CELSIUS + 30.0);

		for (k = 0; k < 7200; k++)
			lrg_wiring_step (w, 1.0);
		g_assert_cmpfloat_with_epsilon (look (w, "cable").kelvin, CELSIUS + 70.0, 0.3);
		/* one long step ends there too */
		g_assert_true (lrg_wiring_set_ambient (w, 0, CELSIUS + 30.0));
		lrg_wiring_step (w, 1e6);
		g_assert_cmpfloat_with_epsilon (look (w, "cable").kelvin, CELSIUS + 70.0, 0.3);
	}
	/* bare, it glows and finds an end */
	part.insulation = "";
	{
		g_autoptr(LrgWiring) w = make_loop (&part, 70.0, 293.15);

		for (k = 0; k < 3600; k++)
			lrg_wiring_step (w, 1.0);
		g_assert_cmpfloat (look (w, "cable").kelvin, >, 600.0);
		g_assert_cmpfloat (look (w, "cable").kelvin, <, 1357.0);
		g_assert_false (look (w, "cable").broken);
	}
}

/* ----- Files ----- */

static const gchar box[] =
	"type: circuit\n"
	"parts:\n"
	"  main:    { kind: residual, from: feed }\n"
	"  light:   { kind: breaker, from: main, amps: 10, curve: C }\n"
	"  kitchen: { kind: fuse, from: main.out, amps: 16 }\n"
	"  spare:   { kind: breaker, from: main, open: true }\n";

static void
test_file (void)
{
	g_autoptr(LrgWiring) w = lrg_wiring_new ();
	g_autoptr(LrgWiring) again = lrg_wiring_new ();
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *data = NULL;
	g_autofree gchar    *data2 = NULL;
	g_autofree gchar    *dir = g_dir_make_tmp ("lrg-wiring-XXXXXX", NULL);
	g_autofree gchar    *path = g_build_filename (dir, "box.rcircuit", NULL);
	LrgWiringPart        part;

	(void) put (w, "grid", NULL, usual (LRG_WIRING_KIND_SOURCE));
	g_assert_true (lrg_wiring_load_data (w, box, "cellar", "grid", &error));
	g_assert_no_error (error);
	g_assert_true (g_file_set_contents (path, box, -1, NULL));
	g_assert_true (lrg_wiring_load_file (w, path, "attic", "cellar/light", &error));
	g_assert_no_error (error);
	(void) put (w, "say \"hi\"\n", "attic/kitchen", usual (LRG_WIRING_KIND_LAMP));
	g_assert_true (lrg_wiring_get (w, lrg_wiring_find (w, "cellar/light"), &part));
	g_assert_cmpstr (part.from, ==, "cellar/main");
	g_assert_cmpfloat (part.amps, ==, 10.0);
	g_assert_cmpint (part.curve, ==, LRG_CIRCUIT_CURVE_C);
	g_assert_true (lrg_wiring_get (w, lrg_wiring_find (w, "cellar/kitchen"), &part));
	g_assert_cmpstr (part.from, ==, "cellar/main.out");
	g_assert_true (lrg_wiring_get (w, lrg_wiring_find (w, "attic/main"), &part));
	g_assert_cmpstr (part.from, ==, "cellar/light");
	g_assert_true (lrg_wiring_get (w, lrg_wiring_find (w, "attic/spare"), &part));
	g_assert_true (part.open);
	lrg_wiring_step (w, 1.0);
	g_assert_cmpfloat (look (w, "say \"hi\"\n").volts, >, 225.0);

	data = lrg_wiring_to_data (w);
	g_assert_true (lrg_wiring_load_data (again, data, NULL, NULL, &error));
	g_assert_no_error (error);
	data2 = lrg_wiring_to_data (again);
	g_assert_cmpstr (data, ==, data2);
	/* the same names cannot come twice; nothing of it stays */
	g_assert_false (lrg_wiring_load_data (w, box, "cellar", "grid", &error));
	g_assert_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_NAME);
	g_clear_error (&error);
	(void) g_remove (path);
	g_assert_false (lrg_wiring_load_file (w, path, NULL, NULL, &error));
	g_assert_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_FILE);
	(void) g_rmdir (dir);
}

static void
test_file_errors (void)
{
	static const struct { const gchar *data; gint code; const gchar *says; } bad[] = {
		{ "", LRG_WIRING_ERROR_FILE, "no circuit" },
		{ "[ 1, 2", LRG_WIRING_ERROR_FILE, NULL },
		{ "type: level\nparts: {}\n", LRG_WIRING_ERROR_FILE, "no circuit" },
		{ "type: circuit\n", LRG_WIRING_ERROR_FILE, "no \"parts\"" },
		{ "type: circuit\nparts: 3\n", LRG_WIRING_ERROR_FILE, "no \"parts\"" },
		{ "type: circuit\nparts: { a: { kind: lamp }, b: 3 }\n", LRG_WIRING_ERROR_FILE, "\"b\" has no kind" },
		{ "type: circuit\nparts: { a: { kind: lamp }, b: { kind: laser } }\n", LRG_WIRING_ERROR_FILE, "\"b\" has no kind" },
		{ "type: circuit\nparts: { a: { kind: lamp }, b: { kind: lamp, amps: 3 } }\n", LRG_WIRING_ERROR_FILE, "a lamp has no \"amps\"" },
		{ "type: circuit\nparts: { a: { kind: lamp }, b: { kind: lamp, watts: many } }\n", LRG_WIRING_ERROR_FILE, "what is \"watts\"" },
		{ "type: circuit\nparts: { a: { kind: lamp }, b: { kind: lamp, open: 3 } }\n", LRG_WIRING_ERROR_FILE, "what is \"open\"" },
		{ "type: circuit\nparts: { a: { kind: lamp }, b: { kind: cable, cores: -1 } }\n", LRG_WIRING_ERROR_FILE, "what is \"cores\"" },
		{ "type: circuit\nparts: { a: { kind: lamp }, b: { kind: fuse, curve: Z } }\n", LRG_WIRING_ERROR_FILE, "what is \"curve\"" },
		{ "type: circuit\nparts: { a: { kind: lamp }, b: { kind: lamp, from: [ a ] } }\n", LRG_WIRING_ERROR_FILE, "what is \"from\"" },
		{ "type: circuit\nparts: { a: { kind: lamp }, b: { kind: cable, length: -2 } }\n", LRG_WIRING_ERROR_VALUE, "\"b\"" },
		{ "type: circuit\nparts: { a: { kind: lamp }, b: { kind: cable, conductor: air } }\n", LRG_WIRING_ERROR_SUBSTANCE, "\"b\"" }
	};
	const gsize size = strlen (box);
	GRand      *rand = g_rand_new_with_seed (42);
	guint       i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgWiring) w = make_house ();
		g_autofree gchar    *before = lrg_wiring_to_data (w);
		g_autofree gchar    *after = NULL;
		g_autoptr(GError)    error = NULL;

		g_test_message ("%s", bad[i].data);
		g_assert_false (lrg_wiring_load_data (w, bad[i].data, NULL, NULL, &error));
		g_assert_error (error, LRG_WIRING_ERROR, bad[i].code);
		if (bad[i].says != NULL && strstr (error->message, bad[i].says) == NULL)
			g_error ("\"%s\" does not say \"%s\"", error->message, bad[i].says);
		after = lrg_wiring_to_data (w);
		g_assert_cmpstr (before, ==, after);
	}
	/* cut short anywhere, and with letters changed: all or nothing, and no crash */
	for (i = 0; i < 3000; i++)
	{
		g_autoptr(LrgWiring) w = lrg_wiring_new ();
		g_autofree gchar    *data = i < size ? g_strndup (box, i) : g_strdup (box);
		g_autoptr(GError)    error = NULL;
		g_autofree guint    *ids = NULL;
		guint                n = 0;

		if (i >= size)
			data[g_rand_int_range (rand, 0, (gint32) size)] = (gchar) g_rand_int_range (rand, 1, 128);
		if (!lrg_wiring_load_data (w, data, NULL, NULL, &error))
		{
			g_assert_nonnull (error);
			ids = lrg_wiring_list (w, &n);
			g_assert_cmpuint (n, ==, 0);
		}
		lrg_wiring_step (w, 0.1);
	}
	g_rand_free (rand);
}

/* ----- Saving ----- */

static void
count_spark (LrgWiring   *w,
             guint        id,
             const gchar *name,
             gdouble      where,
             gdouble      joules,
             gpointer     data)
{
	(void) w;
	(void) id;
	(void) name;
	(void) where;
	(void) joules;
	(*(guint *) data)++;
}

/* Loading puts a plug back where it was: nobody pulled it, so nothing sparks. */
static void
test_save_quiet (void)
{
	g_autoptr(LrgWiring) w = make_house ();
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *text = NULL;
	guint                kettle = lrg_wiring_find (w, "kettle");
	guint                sparks = 0;

	g_signal_connect (w, "spark", G_CALLBACK (count_spark), &sparks);
	lrg_wiring_step (w, 1.0);
	text = lrg_wiring_save (w);
	/* pulled by hand it does */
	g_assert_true (lrg_wiring_join (w, kettle, "switch", NULL));
	lrg_wiring_step (w, 1.0);
	g_assert_cmpuint (sparks, ==, 1);
	g_assert_true (lrg_wiring_load (w, text, NULL, &error));
	g_assert_no_error (error);
	lrg_wiring_step (w, 1.0);
	g_assert_cmpuint (sparks, ==, 1);
	/* nor what jumped before */
	g_assert_true (lrg_wiring_join (w, kettle, "switch", NULL));
	g_assert_true (lrg_wiring_load (w, text, NULL, &error));
	lrg_wiring_step (w, 1.0);
	g_assert_cmpuint (sparks, ==, 1);
}

static void
test_save (void)
{
	g_autoptr(LrgWiring) w = make_house ();
	g_autoptr(LrgWiring) other = make_house ();
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *text = NULL;
	g_autofree gchar    *text2 = NULL;
	g_auto(GStrv)        unfit = NULL;
	LrgWiringPart        part = usual (LRG_WIRING_KIND_BATTERY);
	guint                i;

	part.level = 0.7;
	(void) put (w, "battery", NULL, part);
	part.level = 1.0;
	(void) put (other, "battery", NULL, part);
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "switch"), FALSE));
	g_assert_true (lrg_wiring_set_watts (w, lrg_wiring_find (w, "kettle"), 3000.0));
	g_assert_true (lrg_wiring_join (w, lrg_wiring_find (w, "lamp"), "socket", NULL));
	for (i = 0; i < 600; i++)
		lrg_wiring_step (w, 1.0);
	text = lrg_wiring_save (w);
	g_assert_true (lrg_wiring_load (other, text, &unfit, &error));
	g_assert_no_error (error);
	g_assert_null (unfit);
	text2 = lrg_wiring_save (other);
	g_assert_cmpstr (text, ==, text2);
	lrg_wiring_step (w, 1.0);
	lrg_wiring_step (other, 1.0);
	g_assert_false (look (other, "switch").closed);
	g_assert_cmpfloat_with_epsilon (look (other, "kettle").watts, look (w, "kettle").watts, 0.5);
	g_assert_cmpfloat_with_epsilon (look (other, "lamp").kelvin, look (w, "lamp").kelvin, 0.5);
	g_assert_cmpfloat_with_epsilon (look (other, "to socket").kelvin, look (w, "to socket").kelvin, 0.01);
	g_assert_cmpfloat (look (other, "to socket").kelvin, >, 300.0);
	g_assert_cmpfloat_with_epsilon (look (other, "battery").level, 0.7, 1e-6);

	/* a level that has changed since: what fits is taken */
	g_assert_true (lrg_wiring_remove (other, lrg_wiring_find (other, "kettle")));
	g_assert_true (lrg_wiring_remove (other, lrg_wiring_find (other, "lamp")));
	(void) put (other, "lamp", "switch", usual (LRG_WIRING_KIND_HEATER));
	(void) put (other, "toaster", "socket", usual (LRG_WIRING_KIND_HEATER));
	g_assert_true (lrg_wiring_set_closed (other, lrg_wiring_find (other, "switch"), TRUE));
	g_assert_true (lrg_wiring_load (other, text, &unfit, &error));
	g_assert_nonnull (unfit);
	g_assert_cmpuint (g_strv_length (unfit), ==, 3);
	g_assert_true (g_strv_contains ((const gchar *const *) unfit, "kettle"));
	g_assert_true (g_strv_contains ((const gchar *const *) unfit, "lamp"));
	g_assert_true (g_strv_contains ((const gchar *const *) unfit, "toaster"));
	g_assert_false (look (other, "switch").closed);
}

static void
test_save_damaged (void)
{
	g_autoptr(LrgWiring) w = make_house ();
	g_autofree gchar    *text = lrg_wiring_save (w);
	const gsize          size = strlen (text);
	GRand               *rand = g_rand_new_with_seed (7);
	guint                i;
	guint                refused = 0;

	for (i = 0; i < size; i++)
	{
		g_autofree gchar *cut = g_strndup (text, i);
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_wiring_load (w, cut, NULL, &error));
		g_assert_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_STATE);
	}
	for (i = 0; i < 2000; i++)
	{
		g_autofree gchar *bent = g_strdup (text);
		g_autofree gchar *before = lrg_wiring_save (w);
		g_autofree gchar *after = NULL;
		g_autoptr(GError) error = NULL;

		bent[g_rand_int_range (rand, 0, (gint32) size)] = (gchar) g_rand_int_range (rand, 32, 127);
		if (!lrg_wiring_load (w, bent, NULL, &error))
		{
			refused++;
			after = lrg_wiring_save (w);
			g_assert_cmpstr (before, ==, after);
		}
		lrg_wiring_step (w, 0.02);
	}
	g_assert_cmpuint (refused, >, 100);
	g_rand_free (rand);
}

static GBytes *
state_of (LrgWiring *w)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (w), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
take_state (LrgWiring  *w,
            GBytes     *bytes,
            GError    **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w), buffer, error);
}

/* What happens to a house in 200 steps. */
static void
play (LrgWiring *w,
      guint      i)
{
	const guint socket = lrg_wiring_find (w, "socket");

	if (i == 20)
		(void) lrg_wiring_set_closed (w, lrg_wiring_find (w, "switch"), FALSE);
	if (i == 40)
		(void) put (w, "oven", "socket", usual (LRG_WIRING_KIND_HEATER));
	if (i == 60)
		(void) lrg_wiring_remove (w, lrg_wiring_find (w, "kettle"));
	if (i == 80)
		(void) lrg_wiring_join (w, lrg_wiring_find (w, "lamp"), "socket", NULL);
	if (i == 100)
		(void) lrg_circuit_add_resistor (lrg_wiring_get_circuit (w), lrg_wiring_get_node (w, socket, FALSE, 0), lrg_wiring_get_node (w, socket, FALSE, 1), 0.05);
	if (i == 140)
		(void) put (w, "kettle", "main", usual (LRG_WIRING_KIND_HEATER));
	lrg_wiring_step (w, 0.02);
}

static void
test_state (void)
{
	g_autoptr(LrgWiring) w = make_house ();
	g_autoptr(LrgWiring) other = lrg_wiring_new ();
	LrgCircuit          *circuit = lrg_wiring_get_circuit (other);
	guint                i;

	g_assert_cmpstr (lrg_sim_stateful_get_state_id (LRG_SIM_STATEFUL (w)), ==, "wiring");
	/* other is loaded anew before each step */
	for (i = 0; i < 200; i++)
	{
		g_autoptr(GError) error = NULL;
		g_autoptr(GBytes) a = state_of (w);
		g_autoptr(GBytes) b = NULL;
		g_autoptr(GBytes) c = NULL;

		g_assert_true (take_state (other, a, &error));
		g_assert_no_error (error);
		b = state_of (other);
		g_assert_true (g_bytes_equal (a, b));
		play (w, i);
		play (other, i);
		g_clear_pointer (&a, g_bytes_unref);
		g_clear_pointer (&b, g_bytes_unref);
		a = state_of (w);
		b = state_of (other);
		if (!g_bytes_equal (a, b))
			g_error ("they part at step %u", i);
	}
	g_assert_true (lrg_wiring_get_circuit (other) == circuit);
	g_assert_false (look (w, "kitchen").closed);
}

static void
test_state_damaged (void)
{
	g_autoptr(LrgWiring) w = make_house ();
	g_autoptr(GBytes)    good = NULL;
	const guint8        *data;
	gsize                size;
	GRand               *rand = g_rand_new_with_seed (11);
	guint                i;

	for (i = 0; i < 10; i++)
		lrg_wiring_step (w, 0.1);
	good = state_of (w);
	data = g_bytes_get_data (good, &size);
	for (i = 0; i < size; i += i < 200 || i + 200 > size ? 1 : 7)
	{
		g_autoptr(GBytes) cut = g_bytes_new (data, i);
		g_autoptr(GBytes) after = NULL;
		g_autoptr(GError) error = NULL;

		g_assert_false (take_state (w, cut, &error));
		g_assert_nonnull (error);
		after = state_of (w);
		g_assert_true (g_bytes_equal (good, after));
	}
	for (i = 0; i < 4000; i++)
	{
		g_autoptr(LrgWiring) other = lrg_wiring_new ();
		g_autofree guint8   *bent = g_memdup2 (data, size);
		g_autoptr(GBytes)    bytes = NULL;
		g_autoptr(GError)    error = NULL;

		bent[g_rand_int_range (rand, 0, (gint32) size)] ^= (guint8) (1 << g_rand_int_range (rand, 0, 8));
		bytes = g_bytes_new (bent, size);
		if (take_state (other, bytes, &error))
		{
			g_autofree gchar *text = NULL;

			lrg_wiring_step (other, 0.1);
			{
				/* what was let in stays something that can be saved */
				g_autoptr(GBytes)    again = state_of (other);
				g_autoptr(LrgWiring) next = lrg_wiring_new ();

				g_assert_true (take_state (next, again, &error));
				g_assert_no_error (error);
			}
			text = lrg_wiring_save (other);
			(void) lrg_wiring_remove (other, lrg_wiring_find (other, "main"));
			lrg_wiring_step (other, 0.1);
		}
		else
			g_assert_nonnull (error);
	}
	g_rand_free (rand);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/wiring/house", test_house);
	g_test_add_func ("/wiring/faults", test_faults);
	g_test_add_func ("/wiring/casing", test_casing);
	g_test_add_func ("/wiring/charger", test_charger);
	g_test_add_func ("/wiring/names", test_names);
	g_test_add_func ("/wiring/motor", test_motor);
	g_test_add_func ("/wiring/setters", test_setters);
	g_test_add_func ("/wiring/errors", test_errors);
	g_test_add_func ("/wiring/full", test_full);
	g_test_add_func ("/wiring/ampacity", test_ampacity);
	g_test_add_func ("/wiring/short-heat", test_short_heat);
	g_test_add_func ("/wiring/file", test_file);
	g_test_add_func ("/wiring/file/errors", test_file_errors);
	g_test_add_func ("/wiring/save", test_save);
	g_test_add_func ("/wiring/save-quiet", test_save_quiet);
	g_test_add_func ("/wiring/save/damaged", test_save_damaged);
	g_test_add_func ("/wiring/state", test_state);
	g_test_add_func ("/wiring/state/damaged", test_state_damaged);
	return g_test_run ();
}
