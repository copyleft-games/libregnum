/* test-circuit-protect.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Fuses, breakers and residual-current devices against what their standards ask.
 */

#include <math.h>
#include <libregnum.h>

typedef struct
{
	guint n;
	guint last;
} Heard;

static void
on_opened (LrgCircuit *circuit,
           guint       part,
           gpointer    data)
{
	Heard *heard = data;

	(void) circuit;
	heard->n++;
	heard->last = part;
}

/* Seconds until @part opens, in steps of @step; at most @most. */
static gdouble
wait_for (LrgCircuit *c,
          guint       part,
          gdouble     step,
          gdouble     most)
{
	LrgCircuitReading r;
	guint             i;

	for (i = 0; i * step < most; i++)
	{
		g_assert_true (lrg_circuit_read (c, part, &r));
		if (!r.closed)
			return i * step;
		lrg_circuit_step (c, step);
	}
	return INFINITY;
}

/* IEC 269-1 (1986), tables II and III, every size there is. */
static void
test_gates (void)
{
	static const gdouble sizes[][5] = {
		{ 16, 33, 65, 85, 150 }, { 20, 42, 85, 110, 200 }, { 25, 52, 110, 150, 260 }, { 32, 75, 150, 200, 350 },
		{ 40, 95, 190, 260, 450 }, { 50, 125, 250, 350, 610 }, { 63, 160, 320, 450, 820 }, { 80, 215, 425, 610, 1100 },
		{ 100, 290, 580, 820, 1450 }, { 125, 355, 715, 1100, 1910 }, { 160, 460, 950, 1450, 2590 }, { 200, 610, 1250, 1910, 3420 },
		{ 250, 750, 1650, 2590, 4500 }, { 315, 1050, 2200, 3420, 6000 }, { 400, 1420, 2840, 4500, 8060 }, { 500, 1780, 3800, 6000, 10600 },
		{ 630, 2200, 5100, 8060, 14140 }, { 800, 3060, 7000, 10600, 19000 }
	};
	guint i;
	gdouble x;

	for (i = 0; i < G_N_ELEMENTS (sizes); i++)
	{
		const gdouble *s = sizes[i];

		g_assert_cmpfloat (lrg_circuit_get_trip_time (LRG_CIRCUIT_CURVE_GG, s[0], s[1]), >=, 10.0);
		g_assert_cmpfloat (lrg_circuit_get_trip_time (LRG_CIRCUIT_CURVE_GG, s[0], s[2]), <=, 5.0);
		g_assert_cmpfloat (lrg_circuit_get_trip_time (LRG_CIRCUIT_CURVE_GG, s[0], s[3]), >=, 0.1);
		g_assert_cmpfloat (lrg_circuit_get_trip_time (LRG_CIRCUIT_CURVE_GG, s[0], s[4]), <=, 0.1);
		g_assert_true (isinf (lrg_circuit_get_trip_time (LRG_CIRCUIT_CURVE_GG, s[0], 1.25 * s[0])));
		g_assert_cmpfloat (lrg_circuit_get_trip_time (LRG_CIRCUIT_CURVE_GG, s[0], 1.6 * s[0]), <=, 3600.0);
	}
	/* more is always sooner, without a jump, for sizes between them too */
	for (i = 0; i < 60; i++)
	{
		const gdouble rated = 2.0 * pow (1.12, i);
		gdouble       before = INFINITY;

		for (x = 1.26; x < 200.0; x *= 1.01)
		{
			const gdouble t = lrg_circuit_get_trip_time (LRG_CIRCUIT_CURVE_GG, rated, -x * rated);

			g_assert_cmpfloat (t, <, before);
			g_assert_cmpfloat (t, >, isinf (before) ? 0.0 : 0.8 * before);
			before = t;
		}
	}
}

/* IEC 60898-1 (2002), table 7. */
static void
test_breakers (void)
{
	static const gdouble holds[] = { 3.0, 5.0, 10.0 };
	guint                k;

	for (k = 0; k < 3; k++)
	{
		const LrgCircuitCurve curve = (LrgCircuitCurve) (LRG_CIRCUIT_CURVE_B + k);
		gdouble               t;

		g_assert_true (isinf (lrg_circuit_get_trip_time (curve, 16.0, 1.13 * 16.0)));
		g_assert_cmpfloat (lrg_circuit_get_trip_time (curve, 16.0, 1.45 * 16.0), <, 3600.0);
		{
			gdouble before = INFINITY;
			gdouble x;

			for (x = 1.131; x < 100.0; x *= 1.01)
			{
				t = lrg_circuit_get_trip_time (curve, 16.0, x * 16.0);
				g_assert_cmpfloat (t, <=, before);
				before = t;
			}
		}
		t = lrg_circuit_get_trip_time (curve, 16.0, 2.55 * 16.0);
		g_assert_cmpfloat (t, >, 1.0);
		g_assert_cmpfloat (t, <, 60.0);
		g_assert_cmpfloat (lrg_circuit_get_trip_time (curve, 16.0, holds[k] * 16.0), >, 0.1);
		g_assert_cmpfloat (lrg_circuit_get_trip_time (curve, 16.0, (k == 0 ? 5.0 : 2.0 * holds[k]) * 16.0), <, 0.1);
	}
}

/* In a circuit it opens when the curve says so, and is told of once. */
static void
test_in_circuit (void)
{
	static const gdouble times[] = { 1.6, 2.0, 3.0, 6.0 };
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (times); i++)
	{
		g_autoptr(LrgCircuit) c = lrg_circuit_new ();
		const guint           p = lrg_circuit_add_node (c);
		const guint           q = lrg_circuit_add_node (c);
		const LrgCircuitPart  is = { .kind = LRG_CIRCUIT_KIND_FUSE, .a = p, .b = q, .amps = 16.0, .ohms = 0.01 };
		const gdouble         wants = lrg_circuit_get_trip_time (LRG_CIRCUIT_CURVE_GG, 16.0, 16.0 * times[i]);
		const gdouble         step = wants / 500.0;
		Heard                 heard = { 0, 0 };
		guint                 fuse;
		gdouble               took;

		(void) lrg_circuit_add_source (c, p, 0, 230.0, 0.0, 50.0);
		(void) lrg_circuit_add_resistor (c, q, 0, 230.0 / (16.0 * times[i]) - 0.01);
		fuse = lrg_circuit_add (c, &is, NULL);
		g_signal_connect (c, "opened", G_CALLBACK (on_opened), &heard);
		took = wait_for (c, fuse, step, 2.0 * wants);
		g_assert_cmpfloat (fabs (took - wants), <=, 0.01 * wants);
		lrg_circuit_step (c, 1.0);
		g_assert_cmpuint (heard.n, ==, 1);
		g_assert_cmpuint (heard.last, ==, fuse);
		g_assert_false (lrg_circuit_set_closed (c, fuse, TRUE));
		g_assert_true (lrg_circuit_renew (c, fuse));
		g_assert_true (isfinite (wait_for (c, fuse, step, 2.0 * wants)));
		g_assert_cmpuint (heard.n, ==, 2);
	}
}

/* A start takes a fuse half of the way; a rest lets it forget. */
static void
test_rest (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const guint           q = lrg_circuit_add_node (c);
	const LrgCircuitPart  is = { .kind = LRG_CIRCUIT_KIND_BREAKER, .a = p, .b = q, .amps = 10.0, .ohms = 0.01, .curve = LRG_CIRCUIT_CURVE_C };
	const gdouble         takes = lrg_circuit_get_trip_time (LRG_CIRCUIT_CURVE_C, 10.0, 30.0);
	LrgCircuitReading     r;
	guint                 breaker;
	guint                 load;
	guint                 i;

	(void) lrg_circuit_add_source (c, p, 0, 230.0, 0.0, 50.0);
	load = lrg_circuit_add_resistor (c, q, 0, 230.0 / 30.0 - 0.01);
	breaker = lrg_circuit_add (c, &is, NULL);
	for (i = 0; i < 10; i++)
		lrg_circuit_step (c, takes * 0.05);
	(void) lrg_circuit_read (c, breaker, &r);
	g_assert_cmpfloat (fabs (r.worn - 0.5), <, 0.01);
	(void) lrg_circuit_set_closed (c, load, FALSE);
	for (i = 0; i < 600; i++)
		lrg_circuit_step (c, 1.0);
	(void) lrg_circuit_read (c, breaker, &r);
	g_assert_cmpfloat (r.worn, <, 0.001);
	g_assert_true (r.closed);
	(void) lrg_circuit_set_closed (c, load, TRUE);
	g_assert_cmpfloat (fabs (wait_for (c, breaker, takes / 200.0, 2.0 * takes) - takes), <, 0.02 * takes);
	/* it can be thrown again, and opens again */
	g_assert_true (lrg_circuit_set_closed (c, breaker, TRUE));
	g_assert_true (isfinite (wait_for (c, breaker, takes / 200.0, 2.0 * takes)));
}

/* Two in a row: the one before the short goes, the one before the house stays. */
static void
test_selective (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const guint           q = lrg_circuit_add_node (c);
	const guint           s = lrg_circuit_add_node (c);
	const LrgCircuitPart  house = { .kind = LRG_CIRCUIT_KIND_FUSE, .a = p, .b = q, .amps = 63.0, .ohms = 0.002 };
	const LrgCircuitPart  room = { .kind = LRG_CIRCUIT_KIND_FUSE, .a = q, .b = s, .amps = 16.0, .ohms = 0.01 };
	LrgCircuitReading     r;
	guint                 ids[2];
	guint                 i;

	(void) lrg_circuit_add_source (c, p, 0, 230.0, 0.3, 50.0);
	ids[0] = lrg_circuit_add (c, &house, NULL);
	ids[1] = lrg_circuit_add (c, &room, NULL);
	(void) lrg_circuit_add_resistor (c, s, 0, 0.1);
	for (i = 0; i < 100; i++)
		lrg_circuit_step (c, 0.001);
	(void) lrg_circuit_read (c, ids[1], &r);
	g_assert_true (r.broken);
	(void) lrg_circuit_read (c, ids[0], &r);
	g_assert_true (r.closed);
	g_assert_cmpfloat (r.worn, <, 0.2);
}

/* Somebody touches the live wire: 30 mA are too much, a socket with a leaking
 * kettle of 10 mA is not. */
static void
test_residual (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	const guint           live = lrg_circuit_add_node (c);
	const guint           back = lrg_circuit_add_node (c);
	const LrgCircuitPart  is = { .kind = LRG_CIRCUIT_KIND_RESIDUAL, .a = p, .b = live, .c = 0, .d = back, .amps = 0.03, .ohms = 0.001 };
	LrgCircuitReading     r;
	guint                 device;
	guint                 hand;

	g_assert_true (isinf (lrg_circuit_get_residual_time (0.03, 0.015)));
	g_assert_cmpfloat (lrg_circuit_get_residual_time (0.03, 0.030), <=, 0.3);
	g_assert_cmpfloat (lrg_circuit_get_residual_time (0.03, -0.060), <=, 0.15);
	g_assert_cmpfloat (lrg_circuit_get_residual_time (0.03, 0.150), <=, 0.04);
	g_assert_cmpfloat (lrg_circuit_get_residual_time (0.03, 100.0), >, 0.0);

	(void) lrg_circuit_add_source (c, p, 0, 230.0, 0.1, 50.0);
	device = lrg_circuit_add (c, &is, NULL);
	(void) lrg_circuit_add_resistor (c, live, back, 23.0);
	hand = lrg_circuit_add_resistor (c, live, 0, 23000.0);
	(void) lrg_circuit_read (c, device, &r);
	g_assert_cmpfloat (fabs (r.amps + r.second_amps - 0.01), <, 1e-3);
	g_assert_true (isinf (wait_for (c, device, 0.01, 60.0)));
	g_assert_true (lrg_circuit_set_ohms (c, hand, 1000.0));
	/* IEC 61008-1, table 1: five times and more */
	g_assert_cmpfloat (wait_for (c, device, 0.001, 1.0), <=, 0.04);
	(void) lrg_circuit_read (c, hand, &r);
	g_assert_cmpfloat (r.amps, ==, 0.0);
	(void) lrg_circuit_read (c, device, &r);
	g_assert_cmpfloat (r.second_amps, ==, 0.0);
	g_assert_false (r.broken);
	g_assert_true (lrg_circuit_set_closed (c, device, TRUE));
}

/* Whoever hears of it may take everything apart. */
static void
take_apart (LrgCircuit *circuit,
            guint       part,
            gpointer    data)
{
	guint            *n = data;
	guint             many = 0;
	g_autofree guint *ids = lrg_circuit_list_parts (circuit, &many);
	guint             i;

	(void) part;
	for (i = 0; i < many; i++)
		g_assert_true (lrg_circuit_remove (circuit, ids[i]));
	(*n)++;
}

static void
test_in_signal (void)
{
	g_autoptr(LrgCircuit) c = lrg_circuit_new ();
	const guint           p = lrg_circuit_add_node (c);
	LrgCircuitPart        is = { .kind = LRG_CIRCUIT_KIND_FUSE, .a = p, .amps = 1.0, .ohms = 0.1 };
	guint                 n = 0;
	guint                 left;
	g_autofree guint     *ids = NULL;

	(void) lrg_circuit_add_source (c, p, 0, 230.0, 0.01, 50.0);
	(void) lrg_circuit_add (c, &is, NULL);
	(void) lrg_circuit_add (c, &is, NULL);
	g_signal_connect (c, "opened", G_CALLBACK (take_apart), &n);
	lrg_circuit_step (c, 1.0);
	/* both opened in that step, but the second is gone when it would be told of */
	g_assert_cmpuint (n, ==, 1);
	ids = lrg_circuit_list_parts (c, &left);
	g_assert_cmpuint (left, ==, 0);
	lrg_circuit_step (c, 1.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/circuit-protect/gates", test_gates);
	g_test_add_func ("/circuit-protect/breakers", test_breakers);
	g_test_add_func ("/circuit-protect/in-circuit", test_in_circuit);
	g_test_add_func ("/circuit-protect/rest", test_rest);
	g_test_add_func ("/circuit-protect/selective", test_selective);
	g_test_add_func ("/circuit-protect/residual", test_residual);
	g_test_add_func ("/circuit-protect/in-signal", test_in_signal);
	return g_test_run ();
}
