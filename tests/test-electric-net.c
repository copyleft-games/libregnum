/* test-electric-net.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One installation on several machines: what the host tells a guest, and an
 * installation in a rollback session.
 */

#include <math.h>
#include <string.h>

#include "net-rollback.h"

#define STEP (1.0 / 60.0)

static const gchar house[] =
	"type: circuit\n"
	"parts:\n"
	"  grid:    { kind: source, volts: 230 }\n"
	"  main:    { kind: residual, from: grid }\n"
	"  light:   { kind: breaker, from: main, amps: 10 }\n"
	"  kitchen: { kind: breaker, from: main, amps: 16 }\n"
	"  old:     { kind: fuse, from: main, amps: 6 }\n"
	"  wall:    { kind: cable, from: light, length: 12, area: 1.5 }\n"
	"  thin:    { kind: cable, from: kitchen, length: 5, area: 0.35 }\n"
	"  hall:    { kind: switch, from: wall }\n"
	"  lamp:    { kind: lamp, from: hall, watts: 60 }\n"
	"  oven:    { kind: heater, from: thin, watts: 2000 }\n"
	"  boiler:  { kind: heater, from: old, watts: 900 }\n"
	"  pump:    { kind: load, from: kitchen, watts: 300, control: both }\n"
	"  car:     { kind: battery, volts: 12, watt-hours: 5 }\n"
	"  torch:   { kind: lamp, from: car, volts: 12, watts: 20 }\n"
	"controls:\n"
	"  want: { kind: input }\n"
	"  lit:  { kind: above, inputs: hall.amps, value: 0.1 }\n"
	"  both: { kind: and, inputs: [want, lit] }\n"
	"  n:    { kind: counter, inputs: want }\n";

typedef struct
{
	LrgWiring      *here;
	LrgWiring      *there;
	LrgElectricNet *host;
	LrgElectricNet *guest;
	guint           opened[2];
	guint           harmed[2];
	guint           changed[2];
	gsize           bytes;
} Pair;

static void
on_opened (LrgWiring *wiring, guint id, const gchar *name, gpointer data)
{
	++*(guint *) data;
}

static void
on_harmed (LrgWiring *wiring, guint id, const gchar *name, LrgWiringHarm harm, gpointer data)
{
	++*(guint *) data;
}

static void
on_changed (LrgControlNet *net, const gchar *name, gdouble value, gpointer data)
{
	++*(guint *) data;
}

static LrgWiring *
make_house (void)
{
	g_autoptr(GError) error = NULL;
	LrgWiring        *wiring = lrg_wiring_new ();

	g_assert_true (lrg_wiring_load_data (wiring, house, NULL, NULL, &error));
	g_assert_no_error (error);
	return wiring;
}

static void
pair_init (Pair *self)
{
	guint i;

	memset (self, 0, sizeof *self);
	self->here = make_house ();
	self->there = make_house ();
	self->host = lrg_electric_net_new (self->here, TRUE);
	self->guest = lrg_electric_net_new (self->there, FALSE);
	for (i = 0; i < 2; i++)
	{
		LrgWiring *wiring = i == 0 ? self->here : self->there;

		g_signal_connect (wiring, "opened", G_CALLBACK (on_opened), &self->opened[i]);
		g_signal_connect (wiring, "harmed", G_CALLBACK (on_harmed), &self->harmed[i]);
		g_signal_connect (lrg_wiring_get_controls (wiring), "changed", G_CALLBACK (on_changed), &self->changed[i]);
	}
}

static void
pair_clear (Pair *self)
{
	g_clear_object (&self->host);
	g_clear_object (&self->guest);
	g_clear_object (&self->here);
	g_clear_object (&self->there);
}

static void
give (Pair   *self,
      GBytes *message)
{
	g_autoptr(GError) error = NULL;

	if (message == NULL)
		return;
	self->bytes += g_bytes_get_size (message);
	lrg_electric_net_apply (self->guest, message, &error);
	g_assert_no_error (error);
}

/* A step on both, and what happened from one to the other */
static void
pair_step (Pair *self)
{
	g_autoptr(GBytes) events = NULL;

	lrg_wiring_step (self->here, STEP);
	events = lrg_electric_net_take_events (self->host);
	give (self, events);
	lrg_wiring_step (self->there, STEP);
}

static guint
part (LrgWiring   *wiring,
      const gchar *name)
{
	const guint id = lrg_wiring_find (wiring, name);

	g_assert_cmpuint (id, !=, 0);
	return id;
}

static LrgWiringReading
reading_of (LrgWiring   *wiring,
            const gchar *name)
{
	LrgWiringReading reading;

	g_assert_true (lrg_wiring_read (wiring, part (wiring, name), &reading));
	return reading;
}

/* @near: how far volts may be apart, for heat and charge are worked out here */
static void
assert_alike (Pair    *self,
              gdouble  near)
{
	g_autofree guint *ids = NULL;
	guint             n = 0;
	guint             i;

	ids = lrg_wiring_list (self->here, &n);
	for (i = 0; i < n; i++)
	{
		const gchar     *name = lrg_wiring_get_name (self->here, ids[i]);
		LrgWiringReading a = reading_of (self->here, name);
		LrgWiringReading b = reading_of (self->there, name);

		if (a.closed != b.closed || a.broken != b.broken || a.harm != b.harm || a.where != b.where || fabs (a.volts - b.volts) > near)
			g_error ("%s: closed %d %d, broken %d %d, harm %d %d, volts %g %g", name, a.closed, b.closed, a.broken, b.broken,
			         (gint) a.harm, (gint) b.harm, a.volts, b.volts);
	}
}

/* ==========================================================================
 * Cases
 * ========================================================================== */

static void
test_switch (void)
{
	Pair              pair;
	g_autoptr(GBytes) nothing = NULL;
	guint             i;

	pair_init (&pair);
	g_assert_true (lrg_electric_net_is_host (pair.host));
	g_assert_false (lrg_electric_net_is_host (pair.guest));
	pair_step (&pair);
	pair.bytes = 0;
	for (i = 0; i < 60; i++)
		pair_step (&pair);
	/* what goes on by itself is not told */
	g_assert_cmpuint (pair.bytes, ==, 0);
	assert_alike (&pair, 1e-6);
	g_assert_cmpfloat (reading_of (pair.there, "lamp").volts, >, 200.0);

	g_assert_true (lrg_wiring_set_closed (pair.here, part (pair.here, "hall"), FALSE));
	pair_step (&pair);
	g_assert_cmpuint (pair.bytes, >, 0);
	g_assert_cmpuint (pair.bytes, <, 200);
	g_assert_false (reading_of (pair.there, "hall").closed);
	g_assert_cmpfloat (fabs (reading_of (pair.there, "lamp").volts), <, 1.0);
	assert_alike (&pair, 1e-3);
	/* another resistance of a source, and other watts */
	g_assert_true (lrg_wiring_set_volts (pair.here, part (pair.here, "grid"), 180.0));
	g_assert_true (lrg_wiring_set_watts (pair.here, part (pair.here, "oven"), 1000.0));
	pair_step (&pair);
	assert_alike (&pair, 0.5);
	g_assert_cmpfloat (reading_of (pair.there, "oven").volts, <, 181.0);
	nothing = lrg_electric_net_take_events (pair.host);
	g_assert_null (nothing);
	pair_clear (&pair);
}

/* Only the host decides; when the net is gone the installation is one of its own */
static void
test_guest_waits (void)
{
	Pair           pair;
	LrgControlNet *controls;
	guint          i;

	pair_init (&pair);
	pair_step (&pair);
	controls = lrg_wiring_get_controls (pair.there);
	g_assert_false (lrg_wiring_set_closed (pair.there, part (pair.there, "hall"), FALSE));
	g_assert_false (lrg_wiring_harm (pair.there, part (pair.there, "wall"), LRG_WIRING_HARM_CUT, 0.5));
	g_assert_false (lrg_wiring_renew (pair.there, part (pair.there, "old")));
	g_assert_false (lrg_control_net_set (controls, "want", 1.0));
	/* far too much for everything, on the guest alone */
	g_assert_true (lrg_wiring_set_watts (pair.there, part (pair.there, "oven"), 60000.0));
	g_assert_true (lrg_wiring_set_watts (pair.there, part (pair.there, "boiler"), 60000.0));
	for (i = 0; i < 1200; i++)
		lrg_wiring_step (pair.there, STEP);
	g_assert_cmpuint (pair.opened[1], ==, 0);
	g_assert_cmpuint (pair.harmed[1], ==, 0);
	g_assert_true (reading_of (pair.there, "kitchen").closed);
	g_assert_true (reading_of (pair.there, "old").closed);

	g_clear_object (&pair.guest);
	for (i = 0; i < 1200; i++)
		lrg_wiring_step (pair.there, STEP);
	g_assert_cmpuint (pair.opened[1] + pair.harmed[1], >=, 2);
	g_assert_true (reading_of (pair.there, "old").broken);
	g_assert_true (lrg_wiring_set_closed (pair.there, part (pair.there, "hall"), FALSE));
	pair_clear (&pair);
}

/* What trips, melts, burns and is mended on the host does so on the guest */
static void
test_trips (void)
{
	Pair  pair;
	guint i;

	pair_init (&pair);
	pair_step (&pair);
	g_assert_true (lrg_wiring_set_watts (pair.here, part (pair.here, "boiler"), 9000.0));
	for (i = 0; i < 1200; i++)
		pair_step (&pair);
	/* the fuse first: a short may open the main switch, too */
	g_assert_true (lrg_wiring_harm (pair.here, part (pair.here, "wall"), LRG_WIRING_HARM_SHORT, 0.25));
	for (i = 0; i < 120; i++)
		pair_step (&pair);
	g_assert_cmpuint (pair.opened[0], >=, 2);
	g_assert_cmpuint (pair.opened[1], ==, pair.opened[0]);
	g_assert_true (reading_of (pair.there, "old").broken);
	g_assert_cmpfloat (reading_of (pair.there, "wall").where, ==, 0.25);
	assert_alike (&pair, 2.0);
	/* what the game broke here is news there, where nobody saw it */
	g_assert_cmpuint (pair.harmed[0], ==, 0);
	g_assert_cmpuint (pair.harmed[1], ==, 1);

	g_assert_true (lrg_wiring_renew (pair.here, part (pair.here, "wall")));
	g_assert_true (lrg_wiring_renew (pair.here, part (pair.here, "old")));
	(void) lrg_wiring_set_closed (pair.here, part (pair.here, "light"), TRUE);
	(void) lrg_wiring_set_closed (pair.here, part (pair.here, "main"), TRUE);
	(void) lrg_wiring_set_watts (pair.here, part (pair.here, "boiler"), 900.0);
	pair_step (&pair);
	assert_alike (&pair, 2.0);
	g_assert_true (reading_of (pair.there, "old").closed);

	/* a cable that is far too thin: its own heat harms it, on the host */
	g_assert_true (lrg_wiring_set_watts (pair.here, part (pair.here, "oven"), 3800.0));
	for (i = 0; i < 60 * 1800 && pair.harmed[0] == 0; i++)
		pair_step (&pair);
	g_assert_cmpuint (pair.harmed[0], >, 0);
	g_assert_cmpuint (pair.harmed[1], ==, pair.harmed[0] + 1);
	/* the guest is a step ahead of what it was told, which in a short is a lot */
	for (i = 0; i < 60; i++)
		pair_step (&pair);
	assert_alike (&pair, 5.0);
	pair_clear (&pair);
}

static void
test_controls (void)
{
	Pair           pair;
	LrgControlNet *a;
	LrgControlNet *b;
	gdouble        count = 0.0;
	guint          i;

	pair_init (&pair);
	a = lrg_wiring_get_controls (pair.here);
	b = lrg_wiring_get_controls (pair.there);
	for (i = 0; i < 5; i++)
		pair_step (&pair);
	for (i = 0; i < 3; i++)
	{
		g_assert_true (lrg_control_net_set (a, "want", 1.0));
		pair_step (&pair);
		pair_step (&pair);
		g_assert_true (lrg_control_net_is_on (b, "both"));
		g_assert_cmpfloat (reading_of (pair.there, "pump").watts, >, 250.0);
		g_assert_true (lrg_control_net_set (a, "want", 0.0));
		pair_step (&pair);
		pair_step (&pair);
		g_assert_false (lrg_control_net_is_on (b, "both"));
	}
	g_assert_true (lrg_control_net_get (b, "n", &count));
	g_assert_cmpfloat (count, ==, 3.0);
	g_assert_cmpuint (pair.changed[1], ==, pair.changed[0]);
	assert_alike (&pair, 0.5);
	pair_clear (&pair);
}

/* What is plugged in elsewhere on the host is so on the guest, who cannot do it */
static void
test_joined (void)
{
	Pair          pair;
	LrgWiringPart now;
	guint         i;

	pair_init (&pair);
	pair_step (&pair);
	g_assert_false (lrg_wiring_join (pair.there, part (pair.there, "boiler"), "kitchen", NULL));
	g_assert_true (lrg_wiring_join (pair.here, part (pair.here, "lamp"), "kitchen", NULL));
	g_assert_true (lrg_wiring_join (pair.here, part (pair.here, "boiler"), NULL, NULL));
	pair_step (&pair);
	g_assert_true (lrg_wiring_get (pair.there, part (pair.there, "lamp"), &now));
	g_assert_cmpstr (now.from, ==, "kitchen");
	g_assert_true (lrg_wiring_get (pair.there, part (pair.there, "boiler"), &now));
	g_assert_null (now.from);
	(void) lrg_wiring_set_closed (pair.here, part (pair.here, "hall"), FALSE);
	for (i = 0; i < 60; i++)
		pair_step (&pair);
	g_assert_cmpfloat (reading_of (pair.there, "lamp").volts, >, 200.0);
	g_assert_cmpfloat (fabs (reading_of (pair.there, "boiler").volts), <, 1.0);
	assert_alike (&pair, 0.5);
	g_clear_object (&pair.guest);
	g_assert_true (lrg_wiring_join (pair.there, part (pair.there, "boiler"), "kitchen", NULL));
	pair_clear (&pair);
}

/* A state says what a guest had missed, and only that */
static void
test_missed (void)
{
	Pair  pair;
	guint i;
	guint k;

	pair_init (&pair);
	pair_step (&pair);
	g_assert_true (lrg_wiring_harm (pair.here, part (pair.here, "wall"), LRG_WIRING_HARM_CUT, 0.5));
	(void) lrg_wiring_set_watts (pair.here, part (pair.here, "boiler"), 9000.0);
	for (i = 0; i < 1200; i++)
	{
		g_autoptr(GBytes) lost = NULL;

		lrg_wiring_step (pair.here, STEP);
		lost = lrg_electric_net_take_events (pair.host);
	}
	g_assert_true (reading_of (pair.here, "old").broken);
	for (k = 0; k < 3; k++)
	{
		g_autoptr(GBytes) state = lrg_electric_net_make_state (pair.host);

		give (&pair, state);
		g_assert_cmpuint (pair.opened[1], ==, 1);
		g_assert_cmpuint (pair.harmed[1], ==, 1);
	}
	pair_clear (&pair);
}

/* What a fuse has borne is put right by a state, or a guest that goes on alone would have
 * another one melt */
static void
test_worn (void)
{
	Pair              pair;
	g_autoptr(GBytes) state = NULL;
	guint             i;

	pair_init (&pair);
	pair_step (&pair);
	/* a load that it bears for some seconds */
	(void) lrg_wiring_set_watts (pair.here, part (pair.here, "boiler"), 2600.0);
	for (i = 0; i < 6000 && reading_of (pair.here, "old").worn < 0.1; i++)
		pair_step (&pair);
	g_assert_cmpfloat (reading_of (pair.here, "old").worn, >=, 0.1);
	g_assert_true (reading_of (pair.here, "old").closed);
	state = lrg_electric_net_make_state (pair.host);
	give (&pair, state);
	g_assert_cmpfloat (reading_of (pair.there, "old").worn, ==, reading_of (pair.here, "old").worn);
	pair_clear (&pair);
}

/* Values that do not go on or off are told when they have changed by more than one in a hundred */
static void
test_values (void)
{
	Pair           pair;
	LrgControlNet *a;
	LrgControlNet *b;
	LrgControlPart dial;
	gdouble        value = 0.0;
	guint          i;

	pair_init (&pair);
	g_clear_object (&pair.host);
	g_clear_object (&pair.guest);
	a = lrg_wiring_get_controls (pair.here);
	b = lrg_wiring_get_controls (pair.there);
	lrg_control_part_init (&dial, LRG_CONTROL_KIND_INPUT);
	dial.value = 20.0;
	g_assert_true (lrg_control_net_add (a, "dial", &dial, NULL));
	g_assert_true (lrg_control_net_add (b, "dial", &dial, NULL));
	pair.host = lrg_electric_net_new (pair.here, TRUE);
	pair.guest = lrg_electric_net_new (pair.there, FALSE);
	for (i = 0; i < 30; i++)
		pair_step (&pair);
	pair.bytes = 0;
	g_assert_true (lrg_control_net_set (a, "dial", 25.0));
	pair_step (&pair);
	g_assert_true (lrg_control_net_get (b, "dial", &value));
	g_assert_cmpfloat (value, ==, 25.0);
	/* a sensor that trembles costs nothing */
	pair.bytes = 0;
	for (i = 0; i < 100; i++)
	{
		g_assert_true (lrg_control_net_set (a, "dial", 25.0 + 0.001 * (gdouble) (i % 7)));
		pair_step (&pair);
	}
	g_assert_cmpuint (pair.bytes, ==, 0);
	/* one that creeps is never far off */
	for (i = 0; i < 200; i++)
	{
		g_assert_true (lrg_control_net_set (a, "dial", 25.0 + 0.1 * (gdouble) i));
		pair_step (&pair);
		g_assert_true (lrg_control_net_get (b, "dial", &value));
		g_assert_cmpfloat (fabs (value - (25.0 + 0.1 * (gdouble) i)), <, 0.6);
	}
	pair_clear (&pair);
}

/* A guest that goes on alone does not take what is on for something that has just come on */
static void
test_let_go (void)
{
	Pair           pair;
	LrgControlNet *b;
	gdouble        count = 0.0;
	guint          i;

	pair_init (&pair);
	b = lrg_wiring_get_controls (pair.there);
	for (i = 0; i < 5; i++)
		pair_step (&pair);
	g_assert_true (lrg_control_net_set (lrg_wiring_get_controls (pair.here), "want", 1.0));
	for (i = 0; i < 5; i++)
		pair_step (&pair);
	g_assert_true (lrg_control_net_get (b, "n", &count));
	g_assert_cmpfloat (count, ==, 1.0);
	g_clear_object (&pair.guest);
	for (i = 0; i < 60; i++)
		lrg_wiring_step (pair.there, STEP);
	g_assert_true (lrg_control_net_get (b, "n", &count));
	g_assert_cmpfloat (count, ==, 1.0);
	/* and counts on */
	g_assert_true (lrg_control_net_set (b, "want", 0.0));
	lrg_wiring_step (pair.there, STEP);
	g_assert_true (lrg_control_net_set (b, "want", 1.0));
	lrg_wiring_step (pair.there, STEP);
	g_assert_true (lrg_control_net_get (b, "n", &count));
	g_assert_cmpfloat (count, ==, 2.0);
	pair_clear (&pair);
}

/* Who comes late gets all of it, and a lost state is made good by the next */
static void
test_state (void)
{
	Pair              pair;
	g_autoptr(GBytes) old = NULL;
	g_autoptr(GBytes) events = NULL;
	g_autoptr(GBytes) state = NULL;
	guint             i;

	pair_init (&pair);
	g_assert_true (lrg_wiring_harm (pair.here, part (pair.here, "wall"), LRG_WIRING_HARM_CUT, 0.7));
	g_assert_true (lrg_wiring_set_watts (pair.here, part (pair.here, "boiler"), 9000.0));
	(void) lrg_control_net_set (lrg_wiring_get_controls (pair.here), "want", 1.0);
	for (i = 0; i < 60 * 60 * 3; i++)
	{
		g_autoptr(GBytes) lost = NULL;

		lrg_wiring_step (pair.here, STEP);
		lost = lrg_electric_net_take_events (pair.host);
	}
	old = lrg_electric_net_make_state (pair.host);
	give (&pair, old);
	g_assert_cmpfloat (reading_of (pair.there, "car").level, ==, reading_of (pair.here, "car").level);
	g_assert_cmpfloat (reading_of (pair.there, "car").level, <, 0.95);
	g_assert_cmpfloat (fabs (reading_of (pair.there, "thin").kelvin - reading_of (pair.here, "thin").kelvin), <, 1e-9);
	/* filaments have to become hot first */
	for (i = 0; i < 60; i++)
		pair_step (&pair);
	assert_alike (&pair, 0.1);

	/* out of order: the events that are older than the state change nothing */
	(void) lrg_wiring_set_closed (pair.here, part (pair.here, "kitchen"), FALSE);
	lrg_wiring_step (pair.here, STEP);
	events = lrg_electric_net_take_events (pair.host);
	(void) lrg_wiring_set_closed (pair.here, part (pair.here, "kitchen"), TRUE);
	lrg_wiring_step (pair.here, STEP);
	state = lrg_electric_net_make_state (pair.host);
	give (&pair, state);
	give (&pair, events);
	give (&pair, old);
	g_assert_true (reading_of (pair.there, "kitchen").closed);
	/* a part more on one side, and one less */
	g_assert_true (lrg_wiring_remove (pair.there, part (pair.there, "torch")));
	(void) lrg_wiring_set_closed (pair.here, part (pair.here, "torch"), FALSE);
	pair_step (&pair);
	pair_clear (&pair);
}

/* A state that changes nothing costs nothing */
static void
test_cost (void)
{
	Pair    pair;
	guint64 before[3];
	guint64 after[3];
	guint   i;

	pair_init (&pair);
	(void) lrg_wiring_set_closed (pair.here, part (pair.here, "torch"), FALSE);
	for (i = 0; i < 1200; i++)
		pair_step (&pair);
	lrg_circuit_get_work (lrg_wiring_get_circuit (pair.there), &before[0], &before[1], &before[2]);
	for (i = 0; i < 10; i++)
	{
		g_autoptr(GBytes) state = lrg_electric_net_make_state (pair.host);

		give (&pair, state);
		(void) lrg_circuit_solve (lrg_wiring_get_circuit (pair.there));
	}
	lrg_circuit_get_work (lrg_wiring_get_circuit (pair.there), &after[0], &after[1], &after[2]);
	g_assert_cmpuint (after[1], ==, before[1]);
	pair_clear (&pair);
}

/* Chance switches, breaks and mends for ten minutes; some states get lost */
static void
test_random (void)
{
	static const gchar *const all[] = { "main", "light", "kitchen", "old", "wall", "thin", "hall", "pump" };
	guint                     seed;

	for (seed = 0; seed < 20; seed++)
	{
		g_autoptr(GRand) random = g_rand_new_with_seed (seed);
		Pair             pair;
		guint            i;

		pair_init (&pair);
		for (i = 0; i < 3000; i++)
		{
			if (g_rand_int_range (random, 0, 40) == 0)
			{
				const guint id = part (pair.here, all[g_rand_int_range (random, 0, (gint) G_N_ELEMENTS (all))]);

				switch (g_rand_int_range (random, 0, 5))
				{
				case 0:
				case 1:
					(void) lrg_wiring_set_closed (pair.here, id, g_rand_boolean (random));
					break;
				case 2:
					(void) lrg_wiring_harm (pair.here, id, g_rand_boolean (random) ? LRG_WIRING_HARM_CUT : LRG_WIRING_HARM_SHORT, g_rand_double (random));
					break;
				case 3:
					(void) lrg_wiring_renew (pair.here, id);
					break;
				default:
					(void) lrg_control_net_set (lrg_wiring_get_controls (pair.here), "want", (gdouble) g_rand_int_range (random, 0, 2));
					break;
				}
			}
			pair_step (&pair);
			if (i % 300 == 299 && g_rand_boolean (random))
			{
				g_autoptr(GBytes) state = lrg_electric_net_make_state (pair.host);

				give (&pair, state);
			}
		}
		/* what is hot carries less, and each has reckoned that for himself */
		assert_alike (&pair, 5.0);
		g_assert_cmpuint (pair.opened[0], ==, pair.opened[1]);
		g_assert_cmpuint (pair.changed[0], ==, pair.changed[1]);
		pair_clear (&pair);
	}
}

/* A handler takes the guest's net away while it is told */
static void
on_opened_leave (LrgWiring *wiring, guint id, const gchar *name, gpointer data)
{
	g_clear_object (&((Pair *) data)->guest);
}

static void
test_leaves (void)
{
	Pair              pair;
	g_autoptr(GBytes) events = NULL;
	guint             i;

	pair_init (&pair);
	g_signal_connect (pair.there, "opened", G_CALLBACK (on_opened_leave), &pair);
	(void) lrg_wiring_set_watts (pair.here, part (pair.here, "boiler"), 90000.0);
	for (i = 0; i < 600 && pair.opened[0] == 0; i++)
	{
		g_clear_pointer (&events, g_bytes_unref);
		lrg_wiring_step (pair.here, STEP);
		events = lrg_electric_net_take_events (pair.host);
	}
	give (&pair, events);
	g_assert_null (pair.guest);
	g_assert_true (lrg_wiring_set_closed (pair.there, part (pair.there, "hall"), FALSE));
	pair_clear (&pair);
}

static void
test_bad (void)
{
	Pair              pair;
	g_autoptr(GBytes) state = NULL;
	g_autoptr(GRand)  random = g_rand_new_with_seed (5);
	g_autofree gchar *before = NULL;
	const guint8     *data;
	gsize             size;
	gsize             i;

	pair_init (&pair);
	pair_step (&pair);
	state = lrg_electric_net_make_state (pair.host);
	data = g_bytes_get_data (state, &size);
	before = lrg_wiring_save (pair.there);
	/* cut at every length */
	for (i = 0; i < size; i++)
	{
		g_autoptr(GBytes) cut = g_bytes_new (data, i);
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_electric_net_apply (pair.guest, cut, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
	}
	{
		g_autofree guint8 *other = g_memdup2 (data, size);
		g_autoptr(GBytes)  bytes = NULL;
		g_autoptr(GError)  error = NULL;
		g_autofree gchar  *after = NULL;

		other[4]++;
		bytes = g_bytes_new (other, size);
		g_assert_false (lrg_electric_net_apply (pair.guest, bytes, &error));
		g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED);
		after = lrg_wiring_save (pair.there);
		g_assert_cmpstr (after, ==, before);
	}
	/* bits turned: refused, or something that can be */
	for (i = 0; i < 20000; i++)
	{
		g_autofree guint8 *other = g_memdup2 (data, size);
		g_autoptr(GBytes)  bytes = NULL;
		g_autoptr(GError)  error = NULL;
		guint              n = (guint) g_rand_int_range (random, 1, 4);

		while (n-- > 0)
			other[g_rand_int_range (random, 0, (gint) size)] ^= (guint8) (1u << g_rand_int_range (random, 0, 8));
		/* always a new one, or it is left alone */
		memset (other + 6, 0, 8);
		other[6] = (guint8) i;
		other[7] = (guint8) (i >> 8);
		bytes = g_bytes_new (other, size);
		if (!lrg_electric_net_apply (pair.guest, bytes, &error))
			g_assert_nonnull (error);
		if (i % 50 == 0)
		{
			LrgWiringReading reading;

			lrg_wiring_step (pair.there, STEP);
			reading = reading_of (pair.there, "lamp");
			g_assert_true (isfinite (reading.volts) && isfinite (reading.amps));
		}
	}
	pair_clear (&pair);
}

/* ==========================================================================
 * Rollback
 * ========================================================================== */

static gpointer
rollback_make (LrgSimulation *simulation,
               guint64        seed)
{
	LrgWiring *wiring = make_house ();

	lrg_simulation_add_object (simulation, G_OBJECT (wiring));
	return wiring;
}

static void
rollback_tick (gpointer       game,
               LrgSimulation *simulation,
               gdouble        step)
{
	static const gchar *const names[] = { "hall", "kitchen", "light", "main" };
	LrgWiring                *wiring = game;
	guint                     p;
	guint                     k;

	for (p = 0; p < ROLLBACK_PLAYERS; p++)
	{
		for (k = 0; k < G_N_ELEMENTS (names); k++)
			if (lrg_simulation_is_pressed (simulation, p, rollback_actions[k]))
			{
				const guint id = part (wiring, names[k]);

				(void) lrg_wiring_set_closed (wiring, id, !reading_of (wiring, names[k]).closed);
			}
		if (lrg_simulation_is_pressed (simulation, p, "e"))
			(void) lrg_wiring_harm (wiring, part (wiring, "wall"), p == 0 ? LRG_WIRING_HARM_CUT : LRG_WIRING_HARM_SHORT, 0.1 + 0.3 * p);
		if (lrg_simulation_is_pressed (simulation, p, "f"))
			(void) lrg_wiring_renew (wiring, part (wiring, "wall"));
		if (lrg_simulation_is_pressed (simulation, p, "g"))
			(void) lrg_wiring_set_watts (wiring, part (wiring, "boiler"), 900.0 + 9000.0 * p);
	}
	(void) lrg_control_net_set (lrg_wiring_get_controls (wiring), "want", lrg_simulation_is_down (simulation, 1, "h") ? 1.0 : 0.0);
	lrg_wiring_step (wiring, step);
}

static void
test_rollback (void)
{
	static const RollbackGame game = { rollback_make, rollback_tick, g_object_unref, 8 };
	const guint               seeds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 6 : 60;
	guint                     seed;

	for (seed = 0; seed < seeds; seed++)
		rollback_check (&game, seed, 400);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/electric-net/switch", test_switch);
	g_test_add_func ("/electric-net/guest-waits", test_guest_waits);
	g_test_add_func ("/electric-net/trips", test_trips);
	g_test_add_func ("/electric-net/controls", test_controls);
	g_test_add_func ("/electric-net/state", test_state);
	g_test_add_func ("/electric-net/joined", test_joined);
	g_test_add_func ("/electric-net/missed", test_missed);
	g_test_add_func ("/electric-net/worn", test_worn);
	g_test_add_func ("/electric-net/values", test_values);
	g_test_add_func ("/electric-net/let-go", test_let_go);
	g_test_add_func ("/electric-net/cost", test_cost);
	g_test_add_func ("/electric-net/random", test_random);
	g_test_add_func ("/electric-net/leaves", test_leaves);
	g_test_add_func ("/electric-net/bad", test_bad);
	g_test_add_func ("/electric-net/rollback", test_rollback);

	return g_test_run ();
}
