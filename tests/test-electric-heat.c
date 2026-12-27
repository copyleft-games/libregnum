/* test-electric-heat.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What goes wrong with cables: too much current, age, an axe; the sparks of it, and where
 * each joule went.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include "lrg-physics-check.h"

#define CELSIUS 273.15
#define YEAR    (8766.0 * 3600.0)
#define TICK    (1.0 / 60.0)

typedef struct
{
	guint   harms;              /* all that was told */
	guint   n_harms;
	guint   n_sparks;
	guint   n_opened;
	gdouble joules;
	gdouble where;
	gchar  *name;
} Heard;

static void
on_harmed (LrgWiring     *w,
           guint          id,
           const gchar   *name,
           LrgWiringHarm  harm,
           gpointer       data)
{
	Heard *heard = data;

	g_assert_cmpuint (lrg_wiring_find (w, name), ==, id);
	g_assert_cmpuint (harm, !=, 0);
	/* nothing is told twice */
	g_assert_cmpuint (heard->harms & harm, ==, 0);
	heard->harms |= harm;
	heard->n_harms++;
}

static void
on_spark (LrgWiring   *w,
          guint        id,
          const gchar *name,
          gdouble      where,
          gdouble      joules,
          gpointer     data)
{
	Heard *heard = data;

	g_assert_cmpuint (lrg_wiring_find (w, name), ==, id);
	g_assert_cmpfloat (joules, >, 0.0);
	heard->n_sparks++;
	heard->joules += joules;
	heard->where = where;
	g_free (heard->name);
	heard->name = g_strdup (name);
}

static void
on_opened (LrgWiring   *w,
           guint        id,
           const gchar *name,
           gpointer     data)
{
	(void) w;
	(void) id;
	(void) name;
	((Heard *) data)->n_opened++;
}

static void
listen (LrgWiring *w,
        Heard     *heard)
{
	memset (heard, 0, sizeof *heard);
	g_signal_connect (w, "harmed", G_CALLBACK (on_harmed), heard);
	g_signal_connect (w, "spark", G_CALLBACK (on_spark), heard);
	g_signal_connect (w, "opened", G_CALLBACK (on_opened), heard);
}

static LrgWiringPart
usual (LrgWiringKind kind)
{
	LrgWiringPart part;

	lrg_wiring_part_init (&part, kind);
	return part;
}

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

static LrgWiringReading
look (LrgWiring   *w,
      const gchar *name)
{
	LrgWiringReading now;

	g_assert_true (lrg_wiring_read (w, lrg_wiring_find (w, name), &now));
	return now;
}

/* Grid, a breaker or none, a cable and a heater of @watts behind it. */
static LrgWiring *
make_line (gboolean guarded,
           gdouble  watts)
{
	LrgWiring    *w = lrg_wiring_new ();
	LrgWiringPart part = usual (LRG_WIRING_KIND_HEATER);

	(void) put (w, "grid", NULL, usual (LRG_WIRING_KIND_SOURCE));
	if (guarded)
		(void) put (w, "breaker", "grid", usual (LRG_WIRING_KIND_BREAKER));
	(void) put (w, "cable", guarded ? "breaker" : "grid", usual (LRG_WIRING_KIND_CABLE));
	part.watts = watts;
	(void) put (w, "heater", "cable", part);
	return w;
}

static void
check_books (LrgWiring *w)
{
	LrgWiringHeat heat;

	lrg_wiring_get_heat (w, &heat);
	g_assert_cmpfloat_with_epsilon (heat.made, heat.held + heat.given, 1e-9 * (1.0 + heat.made + fabs (heat.given)));
}

/* Current in a cable that a source drives through it. */
static LrgWiring *
make_loop (const LrgWiringPart *cable,
           gdouble              amps)
{
	LrgWiring    *w = lrg_wiring_new ();
	LrgWiringPart part = usual (LRG_WIRING_KIND_SOURCE);
	guint         id;

	part.volts = 1e5;
	part.ohms = 1e5 / amps;
	part.hertz = 0.0;
	(void) put (w, "source", NULL, part);
	id = put (w, "cable", "source", *cable);
	(void) lrg_circuit_add_resistor (lrg_wiring_get_circuit (w), lrg_wiring_get_node (w, id, TRUE, 0), lrg_wiring_get_node (w, id, TRUE, 1), 1e-3);
	return w;
}

/* ----- Numbers ----- */

static gdouble
years_at (const gchar *insulation,
          gdouble      celsius)
{
	g_autoptr(LrgWiring) w = lrg_wiring_new ();
	LrgWiringPart        part = usual (LRG_WIRING_KIND_CABLE);

	g_assert_true (lrg_wiring_set_ambient (w, 0, celsius + CELSIUS));
	part.insulation = insulation;
	(void) put (w, "cable", NULL, part);
	lrg_wiring_step (w, 0.01 * YEAR);
	return 0.01 / look (w, "cable").worn;
}

static void
test_life (void)
{
	g_autoptr(LrgWiring) w = lrg_wiring_new ();
	Heard                heard;

	physics_check ("electric", "Life of PVC round a wire at 70 C", "IEC 943, commentary: 20 years", "years", 20.0, years_at ("pvc", 70.0), 0.5);
	physics_check ("electric", "Life of PVC round a wire at 78 C", "IEC 943, commentary: half for each 8 C", "years", 10.0, years_at ("pvc", 78.0), 0.3);
	physics_check ("electric", "Life of PVC round a wire at 94 C", "IEC 943, commentary: half for each 8 C", "years", 2.5, years_at ("pvc", 94.0), 0.2);
	/* the 5 s that are allowed in a short do next to nothing */
	g_assert_true (lrg_wiring_set_ambient (w, 0, CELSIUS + 160.0));
	listen (w, &heard);
	(void) put (w, "cable", NULL, usual (LRG_WIRING_KIND_CABLE));
	lrg_wiring_step (w, 5.0);
	g_assert_cmpfloat (look (w, "cable").worn, <, 0.011);
	g_assert_cmpfloat (look (w, "cable").worn, >, 0.009);
	g_assert_cmpuint (heard.n_harms, ==, 0);
	/* and 500 s are the end of it */
	lrg_wiring_step (w, 500.0);
	g_assert_cmpuint (heard.harms, ==, LRG_WIRING_HARM_SHORT);
	g_assert_cmpfloat (look (w, "cable").worn, ==, 1.0);
	g_assert_true (look (w, "cable").broken);
	/* what is made for more lasts longer; what nobody gave a limit has one all the same */
	g_assert_cmpfloat (years_at ("rubber", 60.0), >, 19.0);
	g_assert_cmpfloat (years_at ("rubber", 60.0), <, 21.0);
	g_assert_cmpfloat (years_at ("ptfe", 200.0), >, 20.0);
	g_assert_cmpfloat (years_at ("paper", 60.0), >, 1.0);
}

/* The amperes at which a bare wire in air melts: W. H. Preece, 1888. */
static void
test_preece (void)
{
	static const gdouble across[] = { 0.5, 1.0, 1.5, 2.0 };
	LrgWiringPart        part = usual (LRG_WIRING_KIND_CABLE);
	guint                i;

	part.insulation = "";
	part.cores = 2;
	part.cooling = 1.25;
	for (i = 0; i < G_N_ELEMENTS (across); i++)
	{
		const gdouble says = 80.0 * across[i] * sqrt (across[i]);
		gdouble       low = 0.3 * says;
		gdouble       high = 3.0 * says;
		guint         k;

		part.area = 0.25 * G_PI * across[i] * across[i];
		for (k = 0; k < 12; k++)
		{
			const gdouble        amps = 0.5 * (low + high);
			g_autoptr(LrgWiring) w = make_loop (&part, amps);
			guint                s;

			for (s = 0; s < 900 && !look (w, "cable").broken; s++)
				lrg_wiring_step (w, 1.0);
			check_books (w);
			if (look (w, "cable").broken)
				high = amps;
			else
				low = amps;
		}
		physics_check ("electric", physics_words ("Amperes that melt a bare copper wire of %g mm", across[i]), "Preece 1888: 80 d^1.5 in still air", "A", says,
		               0.5 * (low + high), 0.25 * says);
	}
}

/* ----- What happens ----- */

/* Far too much on a cable that nothing guards: its insulation goes, an arc burns, the
 * conductors melt and it is over. */
static void
test_overload (void)
{
	g_autoptr(LrgWiring) w = make_line (FALSE, 30000.0);
	Heard                heard;
	LrgWiringHeat        heat;
	guint                first = 0;
	guint                i;

	listen (w, &heard);
	for (i = 0; i < 60 * 600 && (heard.harms & LRG_WIRING_HARM_CUT) == 0; i++)
	{
		const LrgWiringReading before = look (w, "cable");

		lrg_wiring_step (w, TICK);
		check_books (w);
		g_assert_cmpfloat (look (w, "cable").worn, >=, before.worn);
		if (first == 0 && heard.harms != 0)
		{
			first = i;
			g_assert_cmpuint (heard.harms, ==, LRG_WIRING_HARM_SHORT);
			g_assert_cmpfloat (look (w, "cable").where, ==, 0.5);
			g_assert_cmpfloat (look (w, "cable").kelvin, >, CELSIUS + 160.0);
			g_assert_cmpuint (heard.n_sparks, ==, 0);
		}
		else if (first != 0 && i == first + 1)
		{
			g_assert_cmpfloat (look (w, "cable").arc, >, 1000.0);
			g_assert_cmpfloat (heard.joules, >, 10.0);
			g_assert_cmpfloat (heard.where, ==, 0.5);
			g_assert_cmpstr (heard.name, ==, "cable");
			/* little is left for what is behind it */
			g_assert_cmpfloat (look (w, "heater").volts, <, 100.0);
		}
	}
	g_assert_cmpuint (first, !=, 0);
	g_assert_cmpuint (heard.harms & LRG_WIRING_HARM_CUT, !=, 0);
	lrg_wiring_step (w, TICK);
	lrg_wiring_step (w, TICK);
	g_assert_cmpfloat (look (w, "heater").volts, <, 1e-3);
	g_assert_cmpfloat (look (w, "cable").arc, <, 1e-6);
	lrg_wiring_get_heat (w, &heat);
	g_assert_cmpfloat_with_epsilon (heat.sparks, heard.joules, 1e-6 * heat.sparks);
	/* all of it cools down, and then all was given away */
	for (i = 0; i < 40; i++)
		lrg_wiring_step (w, 1000.0);
	lrg_wiring_get_heat (w, &heat);
	g_assert_cmpfloat (fabs (heat.held), <, 1e-3 * heat.made);
	check_books (w);
	g_free (heard.name);
}

/* Between the two: so hot for so long that the insulation burns before copper melts. */
static void
test_burns (void)
{
	LrgWiringPart        part = usual (LRG_WIRING_KIND_CABLE);
	g_autoptr(LrgWiring) w = NULL;
	Heard                heard;
	LrgWiringHeat        heat;
	gdouble              most = 0.0;
	guint                i;

	part.cores = 1;                   /* alone it has nothing to touch */
	part.length = 3.0;
	w = lrg_wiring_new ();
	(void) put (w, "cable", NULL, part);
	listen (w, &heard);
	g_assert_true (lrg_wiring_set_ambient (w, 0, CELSIUS + 380.0));
	for (i = 0; i < 1200; i++)
		lrg_wiring_step (w, 1.0);
	g_assert_cmpuint (heard.harms, ==, 0);
	g_assert_true (lrg_wiring_set_ambient (w, 0, CELSIUS + 420.0));
	for (i = 0; i < 1200; i++)
	{
		lrg_wiring_step (w, 1.0);
		most = MAX (most, look (w, "cable").fire);
	}
	g_assert_cmpuint (heard.harms, ==, LRG_WIRING_HARM_BURNT);
	g_assert_cmpfloat (look (w, "cable").fire, ==, 0.0);
	lrg_wiring_get_heat (w, &heat);
	/* 3 m of a ring of 0.735 mm round 1.38 mm: 20.7 g; 9.3 MJ/kg, nine hundredths char */
	g_assert_cmpfloat_with_epsilon (heat.burnt, 3.0 * G_PI * (1.38198 + 0.73472) * 0.73472e-6 * 1415.0 * 9.3e6 * 0.91, 1e-3 * heat.burnt);
	g_assert_cmpfloat_with_epsilon (most * 60.0, heat.burnt, 1e-6 * heat.burnt);
	check_books (w);
	g_assert_cmpfloat (heat.made, ==, 0.0);
	g_free (heard.name);
}

/* With a breaker before it a nail through a cable is a spark and a dark room. */
static void
test_breaker (void)
{
	g_autoptr(LrgWiring) w = make_line (TRUE, 1000.0);
	const guint          id = lrg_wiring_find (w, "cable");
	Heard                heard;
	LrgWiringReading     before;
	guint                i;

	listen (w, &heard);
	for (i = 0; i < 60; i++)
		lrg_wiring_step (w, TICK);
	before = look (w, "heater");
	g_assert_cmpuint (heard.n_sparks, ==, 0);
	g_assert_true (lrg_wiring_harm (w, id, LRG_WIRING_HARM_SHORT, 0.25));
	for (i = 0; i < 60; i++)
		lrg_wiring_step (w, TICK);
	g_assert_cmpuint (heard.n_opened, ==, 1);
	g_assert_cmpuint (heard.n_sparks, >=, 1);
	g_assert_cmpuint (heard.n_sparks, <=, 3);
	g_assert_cmpfloat (heard.where, ==, 0.25);
	g_assert_cmpuint (heard.n_harms, ==, 0);
	g_assert_cmpfloat (look (w, "cable").kelvin, <, CELSIUS + 160.0);
	g_assert_cmpfloat (look (w, "heater").volts, <, 1e-6);
	/* it opens again until the cable is mended */
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "breaker"), TRUE));
	for (i = 0; i < 60; i++)
		lrg_wiring_step (w, TICK);
	g_assert_cmpuint (heard.n_opened, ==, 2);
	g_assert_true (lrg_wiring_renew (w, id));
	g_assert_cmpuint (look (w, "cable").harm, ==, 0);
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "breaker"), TRUE));
	for (i = 0; i < 60; i++)
		lrg_wiring_step (w, TICK);
	g_assert_cmpfloat_with_epsilon (look (w, "heater").watts, before.watts, 0.1);
	g_assert_cmpuint (heard.n_opened, ==, 2);
	check_books (w);
	g_free (heard.name);
}

/* Cut through: one end is live, the other is not. */
static void
test_cut (void)
{
	g_autoptr(LrgWiring) w = make_line (TRUE, 1000.0);
	const guint          id = lrg_wiring_find (w, "cable");
	LrgCircuit          *circuit = lrg_wiring_get_circuit (w);
	Heard                heard;
	guint                k;

	listen (w, &heard);
	lrg_wiring_step (w, TICK);
	for (k = 0; k < 3; k++)
		g_assert_cmpuint (lrg_wiring_get_end (w, id, FALSE, k), ==, 0);
	g_assert_true (lrg_wiring_harm (w, id, LRG_WIRING_HARM_CUT, 0.7));
	/* 20 V over 4.3 A for 10 ms */
	lrg_wiring_step (w, TICK);
	g_assert_cmpuint (heard.n_sparks, ==, 1);
	g_assert_cmpfloat_with_epsilon (heard.joules, 0.87, 0.02);
	g_assert_cmpfloat (heard.where, ==, 0.7);
	lrg_wiring_step (w, TICK);
	g_assert_cmpuint (heard.n_sparks, ==, 1);
	g_assert_cmpuint (heard.n_opened, ==, 0);
	for (k = 0; k < 3; k++)
	{
		g_assert_true (lrg_circuit_has_node (circuit, lrg_wiring_get_end (w, id, FALSE, k)));
		g_assert_true (lrg_circuit_has_node (circuit, lrg_wiring_get_end (w, id, TRUE, k)));
	}
	g_assert_cmpfloat_with_epsilon (lrg_circuit_get_volts (circuit, lrg_wiring_get_end (w, id, FALSE, 0), LRG_CIRCUIT_EARTH), 230.0, 0.1);
	g_assert_cmpfloat_with_epsilon (lrg_circuit_get_volts (circuit, lrg_wiring_get_end (w, id, TRUE, 0), LRG_CIRCUIT_EARTH), 0.0, 1e-3);
	/* touched to the ground through 10 ohms it is a fault that this breaker does not see at once */
	{
		const guint touch = lrg_circuit_add_resistor (circuit, lrg_wiring_get_end (w, id, FALSE, 0), LRG_CIRCUIT_EARTH, 10.0);

		lrg_wiring_step (w, TICK);
		g_assert_cmpfloat (look (w, "cable").amps, >, 10.0);
		/* the current is in the piece up to the end only: 0.7 of the ohms of a cable */
		g_assert_cmpfloat_with_epsilon (look (w, "cable").watts / (look (w, "cable").amps * look (w, "cable").amps), 0.7 * 10.0 * 1.72e-8 / 1.5e-6, 0.01 * 0.0803);
		g_assert_true (lrg_circuit_remove (circuit, touch));
	}
	/* a second blow does nothing, and one in it shorts nothing: its ends hang apart */
	g_assert_true (lrg_wiring_harm (w, id, LRG_WIRING_HARM_CUT, 0.1));
	g_assert_cmpfloat (look (w, "cable").where, ==, 0.7);
	g_assert_true (lrg_wiring_harm (w, id, LRG_WIRING_HARM_SHORT, 0.1));
	g_assert_cmpfloat (look (w, "cable").where, ==, 0.7);
	for (k = 0; k < 30; k++)
		lrg_wiring_step (w, TICK);
	g_assert_cmpuint (heard.n_opened, ==, 0);
	g_assert_cmpfloat (look (w, "cable").arc, ==, 0.0);
	check_books (w);
	g_free (heard.name);
}

/* Contacts that part throw a spark, by the amperes; those without current or with a few
 * volts do not, nor do breakers. */
static void
test_sparks (void)
{
	g_autoptr(LrgWiring) w = lrg_wiring_new ();
	LrgWiringPart        part = usual (LRG_WIRING_KIND_BATTERY);
	Heard                heard;

	(void) put (w, "grid", NULL, usual (LRG_WIRING_KIND_SOURCE));
	(void) put (w, "switch", "grid", usual (LRG_WIRING_KIND_SWITCH));
	(void) put (w, "heater", "switch", usual (LRG_WIRING_KIND_HEATER));
	(void) put (w, "breaker", "grid", usual (LRG_WIRING_KIND_BREAKER));
	(void) put (w, "iron", "breaker", usual (LRG_WIRING_KIND_HEATER));
	part.volts = 3.0;
	(void) put (w, "cell", NULL, part);
	(void) put (w, "button", "cell", usual (LRG_WIRING_KIND_SWITCH));
	part = usual (LRG_WIRING_KIND_HEATER);
	part.volts = 3.0;
	part.watts = 3.0;
	(void) put (w, "bulb", "button", part);
	listen (w, &heard);
	lrg_wiring_step (w, TICK);
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "button"), FALSE));
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "breaker"), FALSE));
	lrg_wiring_step (w, TICK);
	g_assert_cmpuint (heard.n_sparks, ==, 0);
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "switch"), FALSE));
	lrg_wiring_step (w, TICK);
	g_assert_cmpuint (heard.n_sparks, ==, 1);
	g_assert_cmpstr (heard.name, ==, "switch");
	g_assert_cmpfloat (heard.where, ==, 0.0);
	g_assert_cmpfloat_with_epsilon (heard.joules, 0.87, 0.02);
	/* it is open: opened again, or closed, it throws none */
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "switch"), FALSE));
	lrg_wiring_step (w, TICK);
	g_assert_true (lrg_wiring_set_closed (w, lrg_wiring_find (w, "switch"), TRUE));
	lrg_wiring_step (w, TICK);
	g_assert_cmpuint (heard.n_sparks, ==, 1);
	/* a plug pulled out */
	g_assert_true (lrg_wiring_join (w, lrg_wiring_find (w, "heater"), NULL, NULL));
	lrg_wiring_step (w, TICK);
	g_assert_cmpuint (heard.n_sparks, ==, 2);
	g_assert_cmpstr (heard.name, ==, "heater");
	g_free (heard.name);
}

static void
test_errors (void)
{
	g_autoptr(LrgWiring) w = make_line (TRUE, 100.0);
	const guint          id = lrg_wiring_find (w, "cable");

	g_assert_false (lrg_wiring_harm (w, 0, LRG_WIRING_HARM_CUT, 0.5));
	g_assert_false (lrg_wiring_harm (w, lrg_wiring_find (w, "heater"), LRG_WIRING_HARM_CUT, 0.5));
	g_assert_false (lrg_wiring_harm (w, id, 0, 0.5));
	g_assert_false (lrg_wiring_harm (w, id, LRG_WIRING_HARM_BURNT, 0.5));
	g_assert_false (lrg_wiring_harm (w, id, (LrgWiringHarm) 64, 0.5));
	g_assert_false (lrg_wiring_harm (w, id, LRG_WIRING_HARM_CUT, -0.1));
	g_assert_false (lrg_wiring_harm (w, id, LRG_WIRING_HARM_CUT, 1.1));
	g_assert_false (lrg_wiring_harm (w, id, LRG_WIRING_HARM_CUT, NAN));
	g_assert_cmpuint (look (w, "cable").harm, ==, 0);
	g_assert_cmpuint (lrg_wiring_get_end (w, id, FALSE, 3), ==, 0);
	g_assert_cmpuint (lrg_wiring_get_end (w, 0, FALSE, 0), ==, 0);
	/* at its very end is a little before that */
	g_assert_true (lrg_wiring_harm (w, id, LRG_WIRING_HARM_CUT | LRG_WIRING_HARM_SHORT, 1.0));
	g_assert_cmpfloat (look (w, "cable").where, >, 0.99);
	g_assert_cmpfloat (look (w, "cable").where, <, 1.0);
	/* switched off, it stays so while it breaks and is mended */
	g_assert_true (lrg_wiring_renew (w, id));
	g_assert_true (lrg_wiring_set_closed (w, id, FALSE));
	g_assert_true (lrg_wiring_harm (w, id, LRG_WIRING_HARM_SHORT, 0.5));
	g_assert_false (look (w, "cable").closed);
	lrg_wiring_step (w, TICK);
	g_assert_cmpfloat (look (w, "cable").arc, <, 1e-6);
	g_assert_true (lrg_wiring_renew (w, id));
	g_assert_false (look (w, "cable").closed);
}

/* A handler that mends, takes away or breaks what it hears of. */
static void
on_harmed_meddle (LrgWiring     *w,
                  guint          id,
                  const gchar   *name,
                  LrgWiringHarm  harm,
                  gpointer       data)
{
	(void) name;
	(void) harm;
	if (GPOINTER_TO_UINT (data) == 0)
		g_assert_true (lrg_wiring_remove (w, id));
	else
		g_assert_true (lrg_wiring_renew (w, id));
}

static void
on_spark_meddle (LrgWiring   *w,
                 guint        id,
                 const gchar *name,
                 gdouble      where,
                 gdouble      joules,
                 gpointer     data)
{
	(void) name;
	(void) where;
	(void) joules;
	(void) data;
	g_assert_true (lrg_wiring_remove (w, id));
}

static void
test_handlers (void)
{
	guint way;
	guint i;

	for (way = 0; way < 2; way++)
	{
		g_autoptr(LrgWiring) w = make_line (FALSE, 60000.0);

		g_signal_connect (w, "harmed", G_CALLBACK (on_harmed_meddle), GUINT_TO_POINTER (way));
		for (i = 0; i < 2000; i++)
			lrg_wiring_step (w, TICK);
		g_assert_cmpuint (lrg_wiring_find (w, "cable") != 0, ==, way == 1);
		check_books (w);
	}
	{
		g_autoptr(LrgWiring) w = make_line (TRUE, 1000.0);

		g_signal_connect (w, "spark", G_CALLBACK (on_spark_meddle), NULL);
		lrg_wiring_step (w, TICK);
		g_assert_true (lrg_wiring_harm (w, lrg_wiring_find (w, "cable"), LRG_WIRING_HARM_SHORT, 0.5));
		lrg_wiring_step (w, TICK);
		lrg_wiring_step (w, TICK);
		g_assert_cmpuint (lrg_wiring_find (w, "cable"), ==, 0);
		check_books (w);
	}
}

/* ----- Saved ----- */

static GBytes *
state_of (LrgWiring *w)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (w), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load_state (LrgWiring *w,
            GBytes    *bytes)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
	g_autoptr(GError)         error = NULL;
	const gboolean            good = lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (w), buffer, &error);

	g_assert_true (good == (error == NULL));
	return good;
}

static void
play (LrgWiring *w,
      guint      tick)
{
	if (tick == 20)
		(void) lrg_wiring_harm (w, lrg_wiring_find (w, "second"), LRG_WIRING_HARM_CUT, 0.3);
	if (tick == 60)
		(void) lrg_wiring_renew (w, lrg_wiring_find (w, "second"));
	lrg_wiring_step (w, 0.1);
}

static LrgWiring *
make_story (void)
{
	LrgWiring    *w = make_line (FALSE, 40000.0);
	LrgWiringPart part = usual (LRG_WIRING_KIND_HEATER);

	(void) put (w, "second", "grid", usual (LRG_WIRING_KIND_CABLE));
	(void) put (w, "iron", "second", part);
	return w;
}

/* Loaded at any step it goes on as if nothing had been. */
static void
test_state (void)
{
	g_autoptr(LrgWiring) w = make_story ();
	g_autoptr(LrgWiring) other = make_story ();
	g_autoptr(GPtrArray) states = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
	guint                i;
	guint                k;

	for (i = 0; i < 200; i++)
	{
		g_ptr_array_add (states, state_of (w));
		play (w, i);
	}
	g_assert_cmpuint (look (w, "cable").harm & LRG_WIRING_HARM_CUT, !=, 0);
	for (i = 0; i + 3 < states->len; i++)
	{
		g_assert_true (load_state (other, g_ptr_array_index (states, i)));
		for (k = 0; k < 3; k++)
		{
			g_autoptr(GBytes) now = state_of (other);

			g_assert_true (g_bytes_equal (now, g_ptr_array_index (states, i + k)));
			play (other, i + k);
		}
	}
	/* damaged ones are refused and change nothing */
	{
		GBytes            *whole = g_ptr_array_index (states, 150);
		g_autoptr(GBytes)  before = state_of (other);
		gsize              n;
		const guint8      *data = g_bytes_get_data (whole, &n);
		g_autoptr(GRand)   rand = g_rand_new_with_seed (5);

		for (i = 0; i < n; i += 7)
		{
			g_autoptr(GBytes) part = g_bytes_new (data, i);
			g_autoptr(GBytes) after = NULL;

			g_assert_false (load_state (other, part));
			after = state_of (other);
			g_assert_true (g_bytes_equal (before, after));
		}
		for (i = 0; i < 3000; i++)
		{
			g_autofree guint8 *bad = g_memdup2 (data, n);
			g_autoptr(GBytes)  bytes = NULL;

			bad[g_rand_int_range (rand, 0, (gint32) n)] ^= (guint8) (1u << g_rand_int_range (rand, 0, 8));
			bytes = g_bytes_new (bad, n);
			if (load_state (other, bytes))
				for (k = 0; k < 3; k++)
					lrg_wiring_step (other, 0.1);
		}
	}
}

/* A saved game has the broken cable, and the worn one. */
static void
test_saved (void)
{
	g_autoptr(LrgWiring) w = make_story ();
	g_autoptr(LrgWiring) other = make_story ();
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *text = NULL;
	g_autofree gchar    *again = NULL;
	guint                i;

	for (i = 0; i < 40; i++)
		play (w, i);
	g_assert_cmpfloat (look (w, "cable").worn, >, 0.0);
	text = lrg_wiring_save (w);
	g_assert_true (lrg_wiring_load (other, text, NULL, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (look (other, "second").harm, ==, LRG_WIRING_HARM_CUT);
	g_assert_cmpfloat (look (other, "second").where, ==, 0.3);
	g_assert_cmpfloat (look (other, "cable").worn, ==, look (w, "cable").worn);
	again = lrg_wiring_save (other);
	g_assert_cmpstr (text, ==, again);
	/* what is broken does not spark by being loaded, and its books close */
	{
		Heard heard;

		listen (other, &heard);
		lrg_wiring_step (other, 0.1);
		lrg_wiring_step (w, 0.1);
		g_assert_cmpfloat_with_epsilon (look (other, "cable").kelvin, look (w, "cable").kelvin, 0.2);
		g_assert_cmpuint (heard.n_sparks, ==, look (w, "cable").arc > 0.0 ? 1 : 0);
		check_books (other);
		g_free (heard.name);
	}
	/* a harm that is none is damage */
	{
		g_auto(GStrv)     halves = g_strsplit (text, ", 1, 0.29999999999999999", 2);
		g_autofree gchar *bad = NULL;

		g_assert_cmpuint (g_strv_length (halves), ==, 2);
		bad = g_strconcat (halves[0], ", 77, 0.29999999999999999", halves[1], NULL);
		g_assert_false (lrg_wiring_load (other, bad, NULL, &error));
		g_assert_error (error, LRG_WIRING_ERROR, LRG_WIRING_ERROR_STATE);
	}
}

/* ----- Any installation ----- */

/* Whatever happens to it: each joule of a source is once somewhere. */
static void
test_random (void)
{
	const guint32    seed = (guint32) g_test_rand_int ();
	g_autoptr(GRand) rand = g_rand_new_with_seed (seed);
	guint            round;
	guint            harmed = 0;

	g_test_message ("seed %u", seed);
	for (round = 0; round < 1000; round++)
	{
		g_autoptr(LrgWiring) w = lrg_wiring_new ();
		const guint          n = (guint) g_rand_int_range (rand, 1, 7);
		LrgCircuitLedger     energy;
		LrgWiringHeat        heat;
		Heard                heard;
		gdouble              sparks = 0.0;
		guint                i;
		guint                step;

		(void) put (w, "grid", NULL, usual (LRG_WIRING_KIND_SOURCE));
		for (i = 0; i < n; i++)
		{
			g_autofree gchar *name = g_strdup_printf ("cable%u", i);
			g_autofree gchar *from = i == 0 || g_rand_boolean (rand) ? g_strdup ("grid") : g_strdup_printf ("cable%u", (guint) g_rand_int_range (rand, 0, (gint32) i));
			g_autofree gchar *what = g_strdup_printf ("heater%u", i);
			LrgWiringPart     part = usual (LRG_WIRING_KIND_CABLE);

			part.area = g_rand_double_range (rand, 0.5, 6.0);
			part.length = g_rand_double_range (rand, 0.1, 50.0);
			part.cores = (guint) g_rand_int_range (rand, 2, 4);
			part.insulation = g_rand_int_range (rand, 0, 4) == 0 ? "" : "pvc";
			(void) put (w, name, from, part);
			part = usual (LRG_WIRING_KIND_HEATER);
			part.watts = g_rand_double_range (rand, 10.0, 20000.0);
			(void) put (w, what, name, part);
		}
		listen (w, &heard);
		for (step = 0; step < 40; step++)
		{
			g_autofree gchar *name = g_strdup_printf ("cable%d", g_rand_int_range (rand, 0, (gint32) n));
			const guint       id = lrg_wiring_find (w, name);
			gdouble           volts;

			switch (g_rand_int_range (rand, 0, 12))
			{
			case 0:
				g_assert_true (lrg_wiring_harm (w, id, (LrgWiringHarm) g_rand_int_range (rand, 1, 4), g_rand_double (rand)));
				harmed++;
				break;
			case 1:
				g_assert_true (lrg_wiring_renew (w, id));
				heard.harms = 0;
				break;
			case 2:
				g_assert_true (lrg_wiring_set_closed (w, id, g_rand_boolean (rand)));
				break;
			default:
				break;
			}
			/* one signal of a kind for each cable: they are not told apart here */
			heard.harms = 0;
			g_signal_handlers_block_by_func (w, on_harmed, &heard);
			lrg_wiring_step (w, g_rand_double_range (rand, 0.001, 2.0));
			g_signal_handlers_unblock_by_func (w, on_harmed, &heard);
			volts = look (w, "grid").volts;
			if (!(volts >= 0.0 && volts <= 230.001))
				g_error ("seed %u round %u step %u: %g V", seed, round, step, volts);
			lrg_wiring_get_heat (w, &heat);
			if (fabs (heat.made - heat.held - heat.given) > 1e-9 * (1.0 + heat.made + fabs (heat.given)))
				g_error ("seed %u round %u step %u: %.12g J made, %.12g held and %.12g given", seed, round, step, heat.made, heat.held, heat.given);
			sparks = heard.joules;
			if (fabs (heat.sparks - sparks) > 1e-9 * (1.0 + sparks))
				g_error ("seed %u round %u step %u: %.12g J of sparks, heard of %.12g", seed, round, step, heat.sparks, sparks);
		}
		/* heat of cables and arcs is in the books of the circuit, not beside them */
		lrg_circuit_get_ledger (lrg_wiring_get_circuit (w), &energy);
		if (heat.made > (energy.heat + energy.used) * (1.0 + 1e-9) + 1e-6)
			g_error ("seed %u round %u: %.12g J in cables of %.12g", seed, round, heat.made, energy.heat + energy.used);
		g_free (heard.name);
	}
	g_assert_cmpuint (harmed, >, 500);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/electric-heat/life", test_life);
	g_test_add_func ("/electric-heat/preece", test_preece);
	g_test_add_func ("/electric-heat/overload", test_overload);
	g_test_add_func ("/electric-heat/burns", test_burns);
	g_test_add_func ("/electric-heat/breaker", test_breaker);
	g_test_add_func ("/electric-heat/cut", test_cut);
	g_test_add_func ("/electric-heat/sparks", test_sparks);
	g_test_add_func ("/electric-heat/errors", test_errors);
	g_test_add_func ("/electric-heat/handlers", test_handlers);
	g_test_add_func ("/electric-heat/state", test_state);
	g_test_add_func ("/electric-heat/saved", test_saved);
	g_test_add_func ("/electric-heat/random", test_random);
	return g_test_run ();
}
