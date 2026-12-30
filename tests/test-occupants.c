/* test-occupants.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody on a seat in a crash (LrgOccupant), beside what dummies measured in real tests,
 * and the people of a motor-vehicle3d.
 */

#include <math.h>
#include <string.h>

#include "lrg-test-car.h"

#define STEP (1.0 / 1000.0)
#define G    9.81

/* A pulse as a car has it at a wall: up in a fifth of the time, flat, and down: @change m/s
 * in @lasts s.  m/s2 */
static gdouble
find_pulse (gdouble time,
            gdouble change,
            gdouble lasts)
{
	const gdouble u = time / lasts, most = change / (lasts * 0.79);

	if (u >= 1.0 || u < 0.0)
		return 0.0;
	return u < 0.18 ? most * u / 0.18 : u < 0.76 ? most : most * (1.0 - u) / 0.24;
}

static LrgOccupant *
seat (LrgOccupantSeat which,
      gboolean        belted,
      gboolean        bag)
{
	g_autoptr(GError) error = NULL;
	LrgOccupantSpec   spec;
	LrgOccupant      *self;

	lrg_occupant_spec_init (&spec, which, NULL);
	if (!bag)
		spec.bag_volume = spec.pretension = 0.0;
	self = lrg_occupant_new (&spec, &error);
	g_assert_no_error (error);
	lrg_occupant_set_belted (self, belted);
	g_assert_true (lrg_occupant_get_belted (self) == belted);
	return self;
}

/* Hits something: @way is where the car is pushed.  Returns when the bag was fired, or -1. */
static gdouble
hit (LrgOccupant   *self,
     gdouble        change,
     gdouble        lasts,
     const gdouble *way,
     gdouble        seconds)
{
	gdouble            fired = -1.0;
	LrgOccupantReading is;
	guint              i;

	lrg_occupant_read (self, &is);
	for (i = 0; i < (guint) (seconds / STEP + 0.5); i++)
	{
		const gdouble size = find_pulse (i * STEP, change, lasts);
		const gdouble felt[3] = { size * way[0], G + size * way[1], size * way[2] };

		lrg_occupant_step (self, felt, STEP);
		if (fired < 0.0 && !is.bag_fired)
		{
			lrg_occupant_read (self, &is);
			if (is.bag_fired)
				fired = i * STEP;
		}
	}
	return fired;
}

static const gdouble back[3] = { -1.0, 0.0, 0.0 };

/* ==== against tests ==== */

/* 56 km/h into a wall over the full width.  In tests of NHTSA (2016 to 2024: Crosstrek,
 * Envision, Santa Fe, ES350) the driver had HIC15 205 to 460, 43 to 48 g and 19 to 25 mm at
 * the chest and 0.7 to 2.8 kN along a thigh. */
static void
test_wall (void)
{
	g_autoptr(LrgOccupant) driver = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, TRUE);
	g_autoptr(LrgOccupant) passenger = seat (LRG_OCCUPANT_SEAT_PASSENGER, TRUE, TRUE);
	LrgOccupant           *who[2];
	guint                  i;

	who[0] = driver;
	who[1] = passenger;
	for (i = 0; i < 2; i++)
	{
		const gdouble    fired = hit (who[i], 17.2, 0.085, back, 0.3);
		LrgOccupantLoads loads;
		LrgOccupantRisks risks;

		lrg_occupant_get_loads (who[i], &loads);
		lrg_occupant_loads_get_risks (&loads, &risks);
		g_test_message ("%s: HIC15 %.0f, head %.1f g, chest %.1f g, %.1f mm, neck %.0f N, thigh %.0f N, belt %.0f N, bag at %.0f ms, risk %.3f", i == 0 ? "driver" : "passenger",
		                loads.hic15, loads.head, loads.chest, 1000.0 * loads.deflection, loads.neck_tension, loads.femur, loads.shoulder_belt, 1000.0 * fired, risks.any);
		g_assert_cmpfloat (loads.hic15, >, 150.0);
		g_assert_cmpfloat (loads.hic15, <, 500.0);
		g_assert_cmpfloat (loads.chest, >, 30.0);
		g_assert_cmpfloat (loads.chest, <, 50.0);
		g_assert_cmpfloat (loads.deflection, >, 0.015);
		g_assert_cmpfloat (loads.deflection, <, 0.030);
		g_assert_cmpfloat (loads.femur, >, 300.0);
		g_assert_cmpfloat (loads.femur, <, 3000.0);
		/* FMVSS 208 allows 4170 */
		g_assert_cmpfloat (loads.neck_tension, <, 3000.0);
		/* the limiter holds */
		g_assert_cmpfloat (loads.shoulder_belt, >, 3900.0);
		g_assert_cmpfloat (loads.shoulder_belt, <, 4100.0);
		/* sensors of cars take 10 to 30 ms for it */
		g_assert_cmpfloat (fired, >, 0.008);
		g_assert_cmpfloat (fired, <, 0.030);
		g_assert_cmpfloat (risks.any, <, 0.10);
	}
}

static void
test_unbelted (void)
{
	g_autoptr(LrgOccupant) held = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, TRUE), loose = seat (LRG_OCCUPANT_SEAT_DRIVER, FALSE, TRUE);
	g_autoptr(LrgOccupant) nothing = seat (LRG_OCCUPANT_SEAT_DRIVER, FALSE, FALSE), belt = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, FALSE);
	LrgOccupantLoads       with, without, bare, strapped;
	LrgOccupantRisks       good, bad, worst;

	(void) hit (held, 17.2, 0.085, back, 0.3);
	(void) hit (loose, 17.2, 0.085, back, 0.3);
	(void) hit (nothing, 17.2, 0.085, back, 0.3);
	(void) hit (belt, 17.2, 0.085, back, 0.3);
	lrg_occupant_get_loads (held, &with);
	lrg_occupant_get_loads (loose, &without);
	lrg_occupant_get_loads (nothing, &bare);
	lrg_occupant_get_loads (belt, &strapped);
	lrg_occupant_loads_get_risks (&with, &good);
	lrg_occupant_loads_get_risks (&without, &bad);
	lrg_occupant_loads_get_risks (&bare, &worst);
	g_test_message ("HIC15 %.0f, only the bag %.0f, only the belt %.0f, nothing %.0f; risk %.2f, %.2f, %.2f", with.hic15, without.hic15, strapped.hic15, bare.hic15, good.any, bad.any,
	                worst.any);
	g_assert_cmpfloat (bare.hic15, >, 1000.0);
	g_assert_cmpfloat (bare.hic15, >, 4.0 * with.hic15);
	g_assert_cmpfloat (without.hic15, <, bare.hic15);
	g_assert_cmpfloat (strapped.hic15, >, 2.0 * with.hic15);
	g_assert_cmpfloat (without.femur, >, 3.0 * with.femur);
	g_assert_cmpfloat (without.deflection, >, 2.0 * with.deflection);
	g_assert_cmpfloat (bare.shoulder_belt, ==, 0.0);
	g_assert_cmpfloat (bad.any, >, 0.5);
	g_assert_cmpfloat (worst.any, >, 0.9);
}

/* It fires by the pulse: at a wall in time, and never at what only shakes. */
static void
test_sensor (void)
{
	static const struct
	{
		gdouble  change, lasts;
		gdouble  way[3];
		gboolean fires;
		gdouble  before;
	} cases[] = {
		{ 17.2, 0.085, { -1.0, 0.0, 0.0 }, TRUE, 0.030 },     /* 56 km/h */
		{ 7.8, 0.085, { -1.0, 0.0, 0.0 }, TRUE, 0.050 },      /* 25 km/h */
		{ 4.0, 0.090, { -1.0, 0.0, 0.0 }, FALSE, 0.0 },       /* 13 km/h */
		{ 1.6, 0.060, { -1.0, 0.0, 0.0 }, FALSE, 0.0 },       /* parking */
		{ 1.2, 0.030, { -0.4, 1.0, 0.0 }, FALSE, 0.0 },       /* a kerb */
		{ 4.0, 0.060, { 0.0, 1.0, 0.0 }, FALSE, 0.0 },        /* down from a jump */
		{ 10.0, 0.090, { 1.0, 0.0, 0.0 }, FALSE, 0.0 },       /* from behind */
		{ 8.0, 0.500, { -1.0, 0.0, 0.0 }, FALSE, 0.0 }        /* fast braking, slower than a crash */
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgOccupant) self = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, TRUE);
		const gdouble          fired = hit (self, cases[i].change, cases[i].lasts, cases[i].way, 0.8);
		LrgOccupantReading     is;

		lrg_occupant_read (self, &is);
		g_test_message ("%.1f m/s in %.0f ms: %.0f ms", cases[i].change, 1000.0 * cases[i].lasts, 1000.0 * fired);
		g_assert_true (is.bag_fired == cases[i].fires);
		if (cases[i].fires)
		{
			g_assert_cmpfloat (fired, <, cases[i].before);
			/* a second hit finds it empty */
			g_assert_false (lrg_occupant_fire_bag (self));
		}
	}
}

/* Once: after it the bag hangs there, and another crash is without it. */
static void
test_twice (void)
{
	g_autoptr(LrgOccupant) self = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, TRUE);
	LrgOccupantReading     full, empty, second;
	const gdouble          calm[3] = { 0.0, G, 0.0 };
	guint                  i;

	g_assert_true (lrg_occupant_fire_bag (self));
	g_assert_false (lrg_occupant_fire_bag (self));
	for (i = 0; i < 40; i++)
		lrg_occupant_step (self, calm, STEP);
	lrg_occupant_read (self, &full);
	g_assert_true (full.moves);
	g_assert_cmpfloat (full.bag_fill, >, 0.9);
	for (i = 0; i < 8000; i++)
		lrg_occupant_step (self, calm, STEP);
	lrg_occupant_read (self, &empty);
	g_assert_false (empty.moves);
	g_assert_true (empty.bag_fired);
	g_assert_cmpfloat (empty.bag_fill, <, 0.8);
	g_assert_cmpfloat (empty.bag_pressure, ==, 0.0);

	(void) hit (self, 17.2, 0.085, back, 0.1);
	lrg_occupant_read (self, &second);
	g_assert_true (second.moves);
	g_assert_cmpfloat (second.bag_pressure, ==, 0.0);
	g_assert_cmpfloat (second.bag_fill, <=, empty.bag_fill);
	{
		LrgOccupantLoads  loads;
		LrgOccupantLedger ledger;

		lrg_occupant_get_loads (self, &loads);
		lrg_occupant_get_ledger (self, &ledger);
		g_assert_cmpfloat (loads.shoulder_belt, >, 3900.0);
		g_assert_cmpfloat (ledger.bag, ==, 0.0);
	}
	lrg_occupant_reset (self);
	lrg_occupant_read (self, &second);
	g_assert_false (second.bag_fired);
	g_assert_false (second.thrown);
	g_assert_true (lrg_occupant_fire_bag (self));
}

/* Who sits with the chest at the wheel is hit by the bag: nothing else happens here. */
static void
test_too_close (void)
{
	gdouble deflection[2], neck[2];
	guint   i;

	for (i = 0; i < 2; i++)
	{
		g_autoptr(GError)      error = NULL;
		g_autoptr(LrgOccupant) self = NULL;
		LrgOccupantSpec        spec;
		LrgOccupantLoads       loads;
		const gdouble          calm[3] = { 0.0, G, 0.0 };
		guint                  k;

		lrg_occupant_spec_init (&spec, LRG_OCCUPANT_SEAT_DRIVER, NULL);
		if (i == 1)
		{
			spec.wheel[0] -= 0.36;
			spec.bag_at[0] -= 0.36;
			spec.recline = 0.1;
		}
		self = lrg_occupant_new (&spec, &error);
		g_assert_no_error (error);
		(void) lrg_occupant_fire_bag (self);
		for (k = 0; k < 200; k++)
			lrg_occupant_step (self, calm, STEP);
		lrg_occupant_get_loads (self, &loads);
		deflection[i] = loads.deflection;
		neck[i] = MAX (loads.neck_tension, loads.neck_compression);
		g_test_message ("%s: %.1f mm, %.1f g, neck %.0f N", i == 0 ? "as usual" : "too close", 1000.0 * loads.deflection, loads.chest, neck[i]);
	}
	g_assert_cmpfloat (deflection[0], <, 0.006);
	g_assert_cmpfloat (deflection[1], >, 2.0 * deflection[0]);
	g_assert_cmpfloat (deflection[1], >, 0.010);
	g_assert_cmpfloat (neck[1], >, 2.0 * neck[0]);
}

/* From behind it is the seat that catches them, and the neck that suffers without it. */
static void
test_behind (void)
{
	g_autoptr(LrgOccupant) self = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, TRUE);
	const gdouble          ahead[3] = { 1.0, 0.0, 0.0 };
	LrgOccupantReading     was, is;
	LrgOccupantLoads       loads;
	LrgOccupantLedger      ledger;
	gdouble                least = 0.0;
	guint                  i;

	lrg_occupant_read (self, &was);
	for (i = 0; i < 300; i++)
	{
		const gdouble felt[3] = { find_pulse (i * STEP, 7.0, 0.09) * ahead[0], G, 0.0 };

		lrg_occupant_step (self, felt, STEP);
		lrg_occupant_read (self, &is);
		least = MIN (least, is.chest[0] - was.chest[0]);
	}
	lrg_occupant_get_loads (self, &loads);
	lrg_occupant_get_ledger (self, &ledger);
	g_test_message ("chest %.0f mm into the seat, %.1f g, HIC15 %.0f, seat took %.0f of %.0f J", -1000.0 * least, loads.chest, loads.hic15, ledger.seat, ledger.given);
	g_assert_cmpfloat (least, <, -0.05);
	g_assert_cmpfloat (ledger.seat, >, 0.4 * ledger.given);
	g_assert_cmpfloat (loads.hic15, <, 200.0);
	g_assert_false (is.bag_fired);
}

/* ==== laws ==== */

static void
test_energy (void)
{
	static const gdouble ways[][3] = { { -1.0, 0.0, 0.0 }, { 1.0, 0.0, 0.0 }, { 0.0, 0.0, 1.0 }, { 0.0, 0.0, -1.0 }, { -0.8, 0.0, 0.6 }, { 0.0, -1.0, 0.0 }, { -0.6, 0.8, 0.0 } };
	guint                i, k;

	for (i = 0; i < G_N_ELEMENTS (ways); i++)
		for (k = 0; k < 8; k++)
		{
			g_autoptr(LrgOccupant) self = seat ((k & 1) != 0 ? LRG_OCCUPANT_SEAT_PASSENGER : LRG_OCCUPANT_SEAT_DRIVER, (k & 2) != 0, (k & 4) != 0);
			const gdouble          times[3] = { 0.05, 0.06, 7.0 };
			LrgOccupantLedger      is;
			gdouble                sum;
			guint                  t;

			for (t = 0; t < 3; t++)
			{
				/* the same crash goes on, then all comes to rest */
				if (t == 0)
					(void) hit (self, 14.0, 0.08, ways[i], times[t]);
				else
				{
					const gdouble calm[3] = { 0.0, G, 0.0 };
					guint         n;

					for (n = 0; n < (guint) (times[t] / STEP); n++)
						lrg_occupant_step (self, calm, STEP);
				}
				lrg_occupant_get_ledger (self, &is);
				sum = is.moving + is.belt + is.bag + is.padding + is.seat + is.body;
				g_assert_cmpfloat (fabs (sum - is.given), <=, 1e-6 * MAX (1000.0, fabs (is.given)));
			}
			/* what only yields has given nothing away */
			g_assert_cmpfloat (is.moving, ==, 0.0);
			g_assert_cmpfloat (is.belt, >=, (k & 4) != 0 ? -100.0 : -1e-6);
			g_assert_cmpfloat (is.padding, >=, -30.0);
			g_assert_cmpfloat (is.seat, >=, -30.0);
			g_assert_cmpfloat (is.body, >=, -30.0);
			if ((k & 4) == 0)
				g_assert_cmpfloat (is.bag, ==, 0.0);
			if ((k & 2) == 0)
				g_assert_cmpfloat (is.belt, ==, 0.0);
		}
}

/* Nobody moves in a car that drives, and it costs nothing: not even a number changes. */
static void
test_asleep (void)
{
	g_autoptr(LrgOccupant)    self = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, TRUE);
	g_autoptr(LrgStateBuffer) first = lrg_state_buffer_new (), later = lrg_state_buffer_new ();
	g_autoptr(GBytes)         a = NULL, b = NULL;
	LrgOccupantReading        was, is;
	LrgOccupantLoads          loads;
	guint                     i;

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self), first);
	lrg_occupant_read (self, &was);
	for (i = 0; i < 2000; i++)
	{
		/* a full stop, a bend, a rough road */
		const gdouble felt[3] = { -11.0, G + (i % 7) * 1.5, (i % 100) < 50 ? 9.0 : -9.0 };

		lrg_occupant_step (self, felt, 1.0 / 60.0);
	}
	lrg_occupant_read (self, &is);
	g_assert_false (is.moves);
	g_assert_cmpint (memcmp (&was, &is, sizeof is), ==, 0);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self), later);
	a = lrg_state_buffer_to_bytes (first);
	b = lrg_state_buffer_to_bytes (later);
	g_assert_true (g_bytes_equal (a, b));

	/* awake without a reason: all forces are in balance, so they stay where they sit */
	lrg_occupant_step (self, (const gdouble[3]) { 0.0, G * 4.5, 0.0 }, 0.00025);
	for (i = 0; i < 300; i++)
	{
		guint k;

		lrg_occupant_step (self, (const gdouble[3]) { 0.0, G, 0.0 }, STEP);
		lrg_occupant_read (self, &is);
		g_assert_true (is.moves);
		for (k = 0; k < 3; k++)
		{
			g_assert_cmpfloat (fabs (is.head[k] - was.head[k]), <, 0.002);
			g_assert_cmpfloat (fabs (is.pelvis[k] - was.pelvis[k]), <, 0.002);
		}
	}
	for (i = 0; i < 1000; i++)
		lrg_occupant_step (self, (const gdouble[3]) { 0.0, G, 0.0 }, STEP);
	lrg_occupant_read (self, &is);
	g_assert_false (is.moves);
	g_assert_false (is.thrown);
	lrg_occupant_get_loads (self, &loads);
	g_assert_cmpfloat (loads.hic15, <, 1.0);
}

/* Two in one car do not know of each other: any order, and any beat, gives the same. */
static void
test_order (void)
{
	g_autoptr(LrgOccupant)    a = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, TRUE), b = seat (LRG_OCCUPANT_SEAT_PASSENGER, FALSE, TRUE);
	g_autoptr(LrgOccupant)    c = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, TRUE), d = seat (LRG_OCCUPANT_SEAT_PASSENGER, FALSE, TRUE);
	LrgOccupant              *all[4];
	GBytes                   *bytes[4];
	guint                     i;

	all[0] = a;
	all[1] = b;
	all[2] = c;
	all[3] = d;
	for (i = 0; i < 400; i++)
	{
		const gdouble size = find_pulse (i * STEP, 15.0, 0.08), felt[3] = { -size, G, 0.3 * size };

		lrg_occupant_step (a, felt, STEP);
		lrg_occupant_step (b, felt, STEP);
		lrg_occupant_step (d, felt, STEP);
		lrg_occupant_step (c, felt, STEP);
	}
	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (all[i]), buffer);
		bytes[i] = lrg_state_buffer_to_bytes (buffer);
	}
	g_assert_true (g_bytes_equal (bytes[0], bytes[2]));
	g_assert_true (g_bytes_equal (bytes[1], bytes[3]));
	g_assert_false (g_bytes_equal (bytes[0], bytes[1]));
	for (i = 0; i < 4; i++)
		g_bytes_unref (bytes[i]);
}

/* ==== measuring ==== */

/* As it is defined, with nothing saved: every beginning, every end. */
static gdouble
slow_criterion (const gdouble *g,
                guint          n,
                gdouble        step,
                gdouble        window)
{
	gdouble worst = 0.0;
	guint   from, to, i;

	for (from = 0; from < n; from++)
		for (to = from + 1; to <= n && (to - from) * step <= window * (1.0 + 1e-9); to++)
		{
			gdouble sum = 0.0;

			for (i = from; i < to; i++)
				sum += g[i] * step;
			sum /= (to - from) * step;
			worst = MAX (worst, (to - from) * step * pow (sum, 2.5));
		}
	return worst;
}

static void
test_criterion (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (4901);
	gdouble          g[400];
	guint            round, i;

	/* 100 g for 15 ms by hand: 0.015 * 100^2.5 */
	for (i = 0; i < 400; i++)
		g[i] = 100.0;
	g_assert_cmpfloat (fabs (lrg_head_injury_criterion (g, 400, 0.00025, 0.015) - 1500.0), <, 1e-6);
	g_assert_cmpfloat (fabs (lrg_head_injury_criterion (g, 400, 0.00025, 0.036) - 3600.0), <, 1e-6);
	g_assert_cmpfloat (lrg_head_injury_criterion (NULL, 0, 0.001, 0.015), ==, 0.0);
	for (round = 0; round < 1000; round++)
	{
		const guint   n = (guint) g_rand_int_range (rand, 1, 160);
		const gdouble step = g_rand_double_range (rand, 0.0001, 0.003), window = g_rand_boolean (rand) ? 0.015 : 0.036;
		gdouble       level = 0.0, fast, slow;

		for (i = 0; i < n; i++)
		{
			level += g_rand_double_range (rand, -25.0, 27.0);
			level = CLAMP (level, 0.0, 300.0);
			g[i] = level;
		}
		fast = lrg_head_injury_criterion (g, n, step, window);
		slow = slow_criterion (g, n, step, window);
		g_assert_cmpfloat (fabs (fast - slow), <=, 1e-9 * MAX (1.0, slow));
	}
}

/* Points of the published curves. */
static void
test_risks (void)
{
	LrgOccupantLoads loads;
	LrgOccupantRisks risks;

	memset (&loads, 0, sizeof loads);
	lrg_occupant_loads_get_risks (&loads, &risks);
	g_assert_cmpfloat (risks.any, <, 0.005);
	g_assert_cmpfloat (risks.head, ==, 0.0);
	/* one half where the logarithm of it is 7.45231, and 11 % at the limit of 700 */
	loads.hic15 = exp (7.45231);
	loads.deflection = 0.063;
	loads.femur = 5795.0 / 0.5196;
	loads.neck_tension = 10974.5 / 2.375;
	lrg_occupant_loads_get_risks (&loads, &risks);
	g_assert_cmpfloat (fabs (risks.head - 0.5), <, 1e-6);
	g_assert_cmpfloat (fabs (risks.femur - 0.5), <, 1e-9);
	g_assert_cmpfloat (fabs (risks.neck - 0.5), <, 1e-9);
	g_assert_cmpfloat (fabs (risks.chest - 0.5), <, 0.03);
	g_assert_cmpfloat (fabs (risks.any - (1.0 - 0.125 * (1.0 - risks.chest))), <, 1e-6);
	loads.hic15 = 700.0;
	lrg_occupant_loads_get_risks (&loads, &risks);
	g_assert_cmpfloat (fabs (risks.head - 0.111), <, 0.002);
}

/* ==== saves ==== */

static GBytes *
save (LrgOccupant *self)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (self), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (LrgOccupant *self,
      GBytes      *bytes)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
	g_autoptr(GError)         error = NULL;
	const gboolean            good = lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (self), buffer, &error);

	g_assert_true (good == (error == NULL));
	return good;
}

static void
test_state (void)
{
	static const guint at[] = { 0, 12, 30, 61, 150, 900 };
	guint              i, k;

	for (i = 0; i < G_N_ELEMENTS (at); i++)
	{
		g_autoptr(LrgOccupant) whole = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, TRUE), other = seat (LRG_OCCUPANT_SEAT_PASSENGER, FALSE, FALSE);
		g_autoptr(GBytes)      half = NULL, a = NULL, b = NULL;
		const gdouble          step = 1.0 / 240.0;

		for (k = 0; k < 1200; k++)
		{
			const gdouble felt[3] = { -find_pulse (k * step, 16.0, 0.09), G, 0.0 };

			if (k == at[i])
			{
				half = save (whole);
				g_assert_true (load (other, half));
			}
			lrg_occupant_step (whole, felt, step);
			if (k >= at[i])
				lrg_occupant_step (other, felt, step);
		}
		a = save (whole);
		b = save (other);
		g_assert_true (g_bytes_equal (a, b));
	}
}

static void
test_hostile (void)
{
	g_autoptr(LrgOccupant) self = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, TRUE), victim = seat (LRG_OCCUPANT_SEAT_DRIVER, TRUE, TRUE);
	g_autoptr(GBytes)      good = NULL, before = NULL;
	g_autoptr(GRand)       rand = g_rand_new_with_seed (17);
	const guint8          *data;
	gsize                  size, cut;
	guint                  round, refused = 0;

	(void) hit (self, 17.0, 0.085, back, 0.07);
	good = save (self);
	before = save (victim);
	data = g_bytes_get_data (good, &size);
	for (cut = 0; cut < size; cut += 13)
	{
		g_autoptr(GBytes) part = g_bytes_new (data, cut), after = NULL;

		g_assert_false (load (victim, part));
		after = save (victim);
		g_assert_true (g_bytes_equal (before, after));
	}
	for (round = 0; round < 3000; round++)
	{
		g_autofree guint8 *bent = g_memdup2 (data, size);
		g_autoptr(GBytes)  bytes = NULL;
		const guint        n = (guint) g_rand_int_range (rand, 1, 6);
		guint              i;

		for (i = 0; i < n; i++)
			bent[g_rand_int_range (rand, 0, (gint32) size)] = (guint8) g_rand_int (rand);
		bytes = g_bytes_new (bent, size);
		if (!load (victim, bytes))
			refused++;
		else
		{
			LrgOccupantReading is;
			const gdouble      felt[3] = { -200.0, G, 30.0 };

			/* what is taken has to go on and stay a number */
			for (i = 0; i < 20; i++)
				lrg_occupant_step (victim, felt, STEP);
			lrg_occupant_read (victim, &is);
			g_assert_true (isfinite (is.head[0]) && isfinite (is.chest[1]) && isfinite (is.pelvis[2]) && isfinite (is.hands[0]));
		}
	}
	g_test_message ("%u of 3000 refused", refused);
	g_assert_cmpuint (refused, >, 100);
	/* any shaking at all */
	lrg_occupant_reset (victim);
	for (round = 0; round < 500; round++)
	{
		const gdouble felt[3] = { g_rand_double_range (rand, -9e9, 9e9), round % 50 == 0 ? NAN : g_rand_double_range (rand, -5000.0, 5000.0), g_rand_double_range (rand, -5000.0, 5000.0) };
		LrgOccupantReading is;

		lrg_occupant_step (victim, felt, 0.002);
		lrg_occupant_read (victim, &is);
		g_assert_true (isfinite (is.head[0]) && isfinite (is.chest[1]) && isfinite (is.pelvis[2]) && isfinite (is.hands[5]));
	}
}

static void
test_spec (void)
{
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgOccupant) self = NULL;
	LrgOccupantSpec        spec, is;
	const gdouble          hip[3] = { -0.44, 0.36, 0.35 };

	lrg_occupant_spec_init (&spec, LRG_OCCUPANT_SEAT_PASSENGER, hip);
	g_assert_false (spec.has_wheel);
	g_assert_cmpfloat (spec.belt_upper[2], >, 0.35);
	self = lrg_occupant_new (&spec, &error);
	g_assert_no_error (error);
	lrg_occupant_get_spec (self, &is);
	g_assert_cmpfloat (is.hip[1], ==, 0.36);
	g_assert_cmpfloat (is.bag_volume, ==, spec.bag_volume);

	spec.mass = NAN;
	g_assert_null (lrg_occupant_new (&spec, &error));
	g_assert_error (error, LRG_OCCUPANT_ERROR, LRG_OCCUPANT_ERROR_VALUE);
	g_clear_error (&error);
	lrg_occupant_spec_init (&spec, LRG_OCCUPANT_SEAT_DRIVER, NULL);
	spec.wheel[0] = spec.hip[0] - 1.0;
	g_assert_null (lrg_occupant_new (&spec, &error));
	g_assert_error (error, LRG_OCCUPANT_ERROR, LRG_OCCUPANT_ERROR_VALUE);
	g_assert_cmpstr (g_type_name (LRG_TYPE_OCCUPANT_SEAT), ==, "LrgOccupantSeat");
}

/* ==== in a car ==== */

static LrgDynamicsWorld *
get_physics (TestCar *car,
             guint   *body)
{
	LrgDynamicsWorld *physics = NULL;

	if (lrg_motor_vehicle_get_body (car->vehicle, NULL) == LRG_PHYSICS_NO_BODY)
		test_car_play (car, 1);
	*body = lrg_motor_vehicle_get_body (car->vehicle, &physics);
	g_assert_nonnull (physics);
	return physics;
}

/* A wall ahead of it, and off it goes. */
static void
send_off (TestCar *car,
          gfloat   speed)
{
	guint                      body, wall = 0;
	LrgDynamicsWorld          *physics = get_physics (car, &body);
	g_autoptr(LrgPhysicsShape) shape = lrg_physics_shape_new_box (1.0f, 1.0f, 3.0f);
	const gfloat               at[3] = { 5.0f, 1.02f, 0.0f }, to[3] = { speed, 0.0f, 0.0f };

	g_assert_true (lrg_dynamics_world_add_body (physics, shape, LRG_DYNAMICS_BODY_STATIC, 0.0f, at, NULL, &wall, NULL));
	g_assert_true (lrg_dynamics_world_set_linear_velocity (physics, body, to, NULL));
}

static void
test_car_crash (void)
{
	TestCar            car;
	LrgOccupant       *driver, *passenger;
	LrgOccupantLoads   held, loose;
	LrgOccupantReading is;
	LrgCarReading      dials;

	test_car_open (&car, NULL, "crumple, occupants");
	g_object_set (car.is, "people", "driver, passenger", "unbelted", "passenger", NULL);
	test_car_play (&car, 60);
	driver = lrg_motor_vehicle_component_get_occupant (car.is, LRG_OCCUPANT_SEAT_DRIVER);
	passenger = lrg_motor_vehicle_component_get_occupant (car.is, LRG_OCCUPANT_SEAT_PASSENGER);
	g_assert_nonnull (driver);
	g_assert_nonnull (passenger);
	g_assert_true (lrg_occupant_get_belted (driver));
	g_assert_false (lrg_occupant_get_belted (passenger));
	test_car_read (&car, &dials);
	g_assert_cmpuint (dials.warnings & LRG_CAR_WARNING_BELT, ==, 0);

	send_off (&car, 56.0f / 3.6f);
	/* setting its speed by hand is no crash */
	test_car_play (&car, 2);
	lrg_occupant_read (driver, &is);
	g_assert_false (is.moves);
	test_car_play (&car, 300);
	lrg_occupant_get_loads (driver, &held);
	lrg_occupant_get_loads (passenger, &loose);
	lrg_occupant_read (driver, &is);
	g_test_message ("driver HIC15 %.0f, %.1f g, %.1f mm; passenger without a belt HIC15 %.0f, %.1f g, thigh %.0f N", held.hic15, held.chest, 1000.0 * held.deflection, loose.hic15,
	                loose.chest, loose.femur);
	g_assert_true (is.bag_fired);
	g_assert_cmpfloat (held.hic15, >, 100.0);
	g_assert_cmpfloat (held.hic15, <, 700.0);
	g_assert_cmpfloat (held.chest, <, 60.0);
	g_assert_cmpfloat (loose.femur, >, 2.0 * held.femur);
	g_assert_cmpfloat (loose.shoulder_belt, ==, 0.0);
	test_car_close (&car);
}

/* Off: nobody is there, and saves are as they were before there were any. */
static void
test_car_off (void)
{
	TestCar           car, plain;
	LrgCarReading     dials;
	g_autoptr(GBytes) a = NULL, b = NULL;

	test_car_open (&car, "occupants: {driver: {mass: 60}}\n", NULL);
	test_car_open (&plain, NULL, NULL);
	send_off (&car, 12.0f);
	send_off (&plain, 12.0f);
	test_car_play (&car, 120);
	test_car_play (&plain, 120);
	g_assert_null (lrg_motor_vehicle_component_get_occupant (car.is, LRG_OCCUPANT_SEAT_DRIVER));
	a = test_car_save (&car);
	b = test_car_save (&plain);
	g_assert_true (g_bytes_equal (a, b));
	g_object_set (car.is, "unbelted", "driver", NULL);
	test_car_play (&car, 2);
	test_car_read (&car, &dials);
	g_assert_cmpuint (dials.warnings & LRG_CAR_WARNING_BELT, ==, 0);
	test_car_close (&car);
	test_car_close (&plain);
}

/* The lamp, who gets in and out, and what a file says of the seats. */
static void
test_car_people (void)
{
	static const gchar yaml[] =
		"occupants:\n"
		"  dash: [0.6, 0.94]\n"
		"  screen: [1.0, 0.95]\n"
		"  tilt: 30\n"
		"  roof: 1.4\n"
		"  driver: {hip: [-0.1, 0.52, -0.36], wheel: [0.37, 0.88, -0.36], column: 26, radius: 0.19, mass: 60, recline: 20, knees: 0.2, door: 0.2,\n"
		"           belt: {slack: 0.05, limit: 6000, pull: 0}, airbag: {volume: 50, depth: 0.3, radius: 0.3, time: 25, pressure: 30, vent: 25}}\n"
		"  passenger: {airbag: {volume: 0, at: [0.7, 0.9, 0.3], rise: 45}}\n";
	TestCar         car;
	LrgCarReading   dials;
	LrgOccupantSpec spec;
	g_autofree gchar *people = NULL, *unbelted = NULL;

	test_car_open (&car, yaml, "occupants");
	test_car_play (&car, 2);
	g_object_get (car.is, "people", &people, "unbelted", &unbelted, NULL);
	g_assert_cmpstr (people, ==, "driver");
	g_assert_cmpstr (unbelted, ==, "none");
	g_assert_null (lrg_motor_vehicle_component_get_occupant (car.is, LRG_OCCUPANT_SEAT_PASSENGER));
	lrg_occupant_get_spec (lrg_motor_vehicle_component_get_occupant (car.is, LRG_OCCUPANT_SEAT_DRIVER), &spec);
	g_assert_cmpfloat (spec.mass, ==, 60.0);
	g_assert_cmpfloat (fabs (spec.hip[1] - 0.52), <, 1e-6);
	g_assert_cmpfloat (fabs (spec.wheel[0] - 0.37), <, 1e-6);
	g_assert_cmpfloat (fabs (spec.bag_at[0] - 0.37), <, 1e-6);
	g_assert_cmpfloat (fabs (spec.column - 26.0 * G_PI / 180.0), <, 1e-6);
	g_assert_cmpfloat (fabs (spec.bag_volume - 0.05), <, 1e-9);
	g_assert_cmpfloat (fabs (spec.bag_vent - 0.0025), <, 1e-9);
	g_assert_cmpfloat (spec.pretension, ==, 0.0);
	g_assert_cmpfloat (spec.limit, ==, 6000.0);

	/* the lamp, while the ignition is on */
	g_object_set (car.is, "unbelted", "driver", "people", "driver, passenger", NULL);
	test_car_play (&car, 2);
	test_car_read (&car, &dials);
	g_assert_cmpuint (dials.warnings & LRG_CAR_WARNING_BELT, !=, 0);
	lrg_occupant_get_spec (lrg_motor_vehicle_component_get_occupant (car.is, LRG_OCCUPANT_SEAT_PASSENGER), &spec);
	g_assert_cmpfloat (fabs (spec.hip[2] - 0.36), <, 1e-6);
	g_assert_cmpfloat (spec.bag_volume, ==, 0.0);
	g_assert_cmpfloat (fabs (spec.bag_at[2] - 0.3), <, 1e-6);
	g_object_set (car.is, "ignition", FALSE, NULL);
	test_car_play (&car, 2);
	test_car_read (&car, &dials);
	g_assert_cmpuint (dials.warnings & LRG_CAR_WARNING_BELT, ==, 0);
	g_object_set (car.is, "ignition", TRUE, "unbelted", "none", "people", "none", NULL);
	test_car_play (&car, 2);
	test_car_read (&car, &dials);
	g_assert_cmpuint (dials.warnings & LRG_CAR_WARNING_BELT, ==, 0);
	g_assert_null (lrg_motor_vehicle_component_get_occupant (car.is, LRG_OCCUPANT_SEAT_DRIVER));
	test_car_close (&car);
}

typedef struct
{
	guint n[LRG_OCCUPANT_SEAT_LAST];
	gchar what[LRG_OCCUPANT_SEAT_LAST][64];
} Told;

static void
on_injured (LrgMotorVehicleComponent *car,
            guint                     seat,
            const gchar              *what,
            Told                     *told)
{
	(void) car;
	g_assert_cmpuint (seat, <, LRG_OCCUPANT_SEAT_LAST);
	/* each once */
	g_assert_null (strstr (told->what[seat], what));
	told->n[seat]++;
	g_strlcat (told->what[seat], what, sizeof told->what[seat]);
	g_strlcat (told->what[seat], " ", sizeof told->what[seat]);
}

/* A crash hurts whom it should, when it is asked to: by the same luck the same, the wound goes
 * to who sits there, and a save in the middle changes nothing. */
static void
test_car_injuries (void)
{
	static const struct { gboolean on; const gchar *unbelted; gfloat speed; } cases[] = {
		{ FALSE, "driver, passenger", 25.0f }, { TRUE, "driver, passenger", 25.0f }, { TRUE, "driver, passenger", 25.0f }, { TRUE, "none", 5.0f }
	};
	Told  told[G_N_ELEMENTS (cases)];
	guint i, hurt = 0;

	memset (told, 0, sizeof told);
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		TestCar                       car;
		g_autofree gchar             *rig = g_canonicalize_filename ("../examples/data/photoreal-game/people/sam.person.yaml", NULL);
		g_autoptr(LrgEntity3D)        sam = lrg_entity3d_new_with_name ("Sam"), place = lrg_entity3d_new_with_name ("driver");
		g_autoptr(LrgPersonComponent) person = NULL;
		g_autoptr(LrgWoundComponent)  wounds = lrg_wound_component_new ();
		const gfloat                  at[3] = { -0.3f, 0.55f, -0.36f };
		gboolean                      on;
		guint                         luck;

		test_car_open (&car, NULL, "crumple, occupants");
		lrg_entity3d_set_position (place, at);
		lrg_entity3d_add_child (car.entity, place);
		g_object_set (car.is, "people", "driver, passenger", "unbelted", cases[i].unbelted, "injuries", cases[i].on, "luck", 3u, NULL);
		g_object_get (car.is, "injuries", &on, "luck", &luck, NULL);
		g_assert_cmpint (on, ==, cases[i].on);
		g_assert_cmpuint (luck, ==, 3);
		g_signal_connect (car.is, "injured", G_CALLBACK (on_injured), &told[i]);
		person = lrg_person_component_new (rig);
		g_object_set (person, "drives", "Car", "seat-time", 0.1, NULL);
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (sam)), "wounds", LRG_SUBSTANCE_SWITCH_ON);
		lrg_entity3d_add_component (sam, LRG_COMPONENT (person));
		lrg_entity3d_add_component (sam, LRG_COMPONENT (wounds));
		lrg_world3d_add_entity (car.world, sam);
		test_car_play (&car, 60);
		send_off (&car, cases[i].speed);
		if (i == 2)
		{
			/* in the middle of it */
			g_autoptr(GBytes)         saved = NULL;
			g_autoptr(LrgStateBuffer) buffer = NULL;
			g_autoptr(GError)         error = NULL;

			test_car_play (&car, 12);
			saved = test_car_save (&car);
			buffer = lrg_state_buffer_new_from_bytes (saved);
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (car.is), buffer, &error));
			g_assert_no_error (error);
			test_car_play (&car, 288);
		}
		else
			test_car_play (&car, 300);
		g_test_message ("case %u: driver %s, passenger %s; %u wounds", i, told[i].what[0], told[i].what[1], lrg_bleeding_get_n_wounds (lrg_wound_component_get_bleeding (wounds)));
		/* all but the neck go to who sits there */
		g_assert_true (lrg_person_component_is_seated (person));
		g_assert_cmpuint (lrg_bleeding_get_n_wounds (lrg_wound_component_get_bleeding (wounds)), ==,
		                  told[i].n[0] - (strstr (told[i].what[0], "neck") != NULL ? 1 : 0));
		test_car_close (&car);
	}
	g_assert_cmpuint (told[0].n[0] + told[0].n[1], ==, 0);
	g_assert_cmpuint (told[1].n[0], >, 0);
	g_assert_cmpuint (told[1].n[1], >, 0);
	g_assert_cmpstr (told[2].what[0], ==, told[1].what[0]);
	g_assert_cmpstr (told[2].what[1], ==, told[1].what[1]);
	g_assert_cmpuint (told[3].n[0] + told[3].n[1], ==, 0);

	/* over many lucks, as many are hurt as the risk says */
	for (i = 0; i < 60; i++)
	{
		TestCar          car;
		Told             one;
		LrgOccupantLoads loads;
		LrgOccupantRisks risks;
		static gdouble   expected = 0.0;

		memset (&one, 0, sizeof one);
		test_car_open (&car, NULL, "crumple, occupants");
		g_object_set (car.is, "injuries", TRUE, "unbelted", "driver", "luck", i, NULL);
		g_signal_connect (car.is, "injured", G_CALLBACK (on_injured), &one);
		test_car_play (&car, 5);
		send_off (&car, 13.0f);
		test_car_play (&car, 60);
		lrg_occupant_get_loads (lrg_motor_vehicle_component_get_occupant (car.is, LRG_OCCUPANT_SEAT_DRIVER), &loads);
		lrg_occupant_loads_get_risks (&loads, &risks);
		expected += risks.any;
		hurt += one.n[0] > 0;
		test_car_close (&car);
		if (i == 59)
		{
			const gdouble p = expected / 60.0;

			g_test_message ("%u of 60 hurt, %.1f expected", hurt, expected);
			g_assert_cmpfloat (fabs ((gdouble) hurt - expected), <, 3.0 * sqrt (60.0 * p * (1.0 - p)) + 1.5);
		}
	}
}

/* In the middle of a crash: a load goes on as if nothing had been, also who sits there. */
static void
test_car_state (void)
{
	static const guint at[] = { 10, 17, 22, 40, 200 };
	guint              i;

	for (i = 0; i < G_N_ELEMENTS (at); i++)
	{
		TestCar           whole, other;
		g_autoptr(GBytes) half = NULL, a = NULL, b = NULL;
		g_autoptr(GError) error = NULL;
		g_autofree gchar *unbelted = NULL;

		test_car_open (&whole, NULL, "occupants");
		test_car_open (&other, NULL, "occupants");
		g_object_set (whole.is, "people", "driver, passenger", "unbelted", "passenger", NULL);
		send_off (&whole, 14.0f);
		send_off (&other, 3.0f);
		test_car_play (&whole, at[i]);
		test_car_play (&other, 5);
		half = test_car_save (&whole);
		g_assert_true (test_car_load (&other, half, &error));
		g_assert_no_error (error);
		a = test_car_save (&other);
		g_assert_true (g_bytes_equal (half, a));
		g_clear_pointer (&a, g_bytes_unref);
		g_object_get (other.is, "unbelted", &unbelted, NULL);
		g_assert_cmpstr (unbelted, ==, "passenger");
		{
			/* what they feel from here on is the same; contacts of the stiff body are not
			 * in the state of a car, so they are given the same shaking */
			LrgOccupant           *one = lrg_motor_vehicle_component_get_occupant (whole.is, LRG_OCCUPANT_SEAT_PASSENGER);
			LrgOccupant           *two = lrg_motor_vehicle_component_get_occupant (other.is, LRG_OCCUPANT_SEAT_PASSENGER);
			g_autoptr(GBytes)      c = NULL, d = NULL;
			guint                  k;

			for (k = 0; k < 300; k++)
			{
				const gdouble felt[3] = { k < 20 ? -150.0 : 0.0, G, 0.0 };

				lrg_occupant_step (one, felt, 1.0 / 60.0);
				lrg_occupant_step (two, felt, 1.0 / 60.0);
			}
			c = save (one);
			d = save (two);
			g_assert_true (g_bytes_equal (c, d));
		}
		test_car_close (&whole);
		test_car_close (&other);
	}
}

/* From a save just ahead of the wall both run into it, and it is the same crash. */
static void
test_car_goes_on (void)
{
	TestCar           whole, other;
	g_autoptr(GBytes) half = NULL, a = NULL, b = NULL;
	g_autoptr(GError) error = NULL;
	LrgOccupantLoads  loads;

	test_car_open (&whole, NULL, "occupants");
	test_car_open (&other, NULL, "occupants");
	send_off (&whole, 14.0f);
	send_off (&other, 0.0f);
	test_car_play (&whole, 6);
	test_car_play (&other, 1);
	half = test_car_save (&whole);
	g_assert_true (test_car_load (&other, half, &error));
	g_assert_no_error (error);
	test_car_play (&whole, 400);
	test_car_play (&other, 400);
	lrg_occupant_get_loads (lrg_motor_vehicle_component_get_occupant (whole.is, LRG_OCCUPANT_SEAT_DRIVER), &loads);
	g_assert_cmpfloat (loads.shoulder_belt, >, 1000.0);
	a = test_car_save (&whole);
	b = test_car_save (&other);
	g_assert_true (g_bytes_equal (a, b));
	test_car_close (&whole);
	test_car_close (&other);
}

/* The other kind of save, and a file with mistakes. */
static void
test_car_saveable (void)
{
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save (), from = NULL;
	g_autofree gchar         *text = NULL;
	g_autoptr(GError)         error = NULL;
	TestCar                   one, two;
	LrgOccupantReading        was, is;
	static const gchar *const wrong[] = { "occupants: 3\n", "occupants: {drivr: {}}\n", "occupants: {driver: {mass: 5}}\n", "occupants: {driver: {airbag: {volume: 999}}}\n",
		                                  "occupants: {dash: [1]}\n", "occupants: {driver: {belt: tight}}\n" };
	guint                     i;

	test_car_open (&one, NULL, "occupants");
	test_car_open (&two, NULL, "occupants");
	send_off (&one, 14.0f);
	send_off (&two, 0.0f);
	test_car_play (&one, 400);
	lrg_save_context_begin_section (context, "car");
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (one.is), context, &error));
	g_assert_no_error (error);
	lrg_save_context_end_section (context);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	from = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_save_context_enter_section (from, "car"));
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (two.is), from, &error));
	g_assert_no_error (error);
	test_car_play (&two, 1);
	lrg_occupant_read (lrg_motor_vehicle_component_get_occupant (one.is, LRG_OCCUPANT_SEAT_DRIVER), &was);
	lrg_occupant_read (lrg_motor_vehicle_component_get_occupant (two.is, LRG_OCCUPANT_SEAT_DRIVER), &is);
	g_assert_true (was.bag_fired);
	g_assert_true (is.bag_fired);
	g_assert_cmpfloat (fabs (was.head[0] - is.head[0]), <, 1e-9);
	test_car_close (&one);
	test_car_close (&two);

	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autofree gchar              *file = g_strconcat ("name: X\nmass: 1200\ncenter: [0, 0.5, 0]\naxles:\n  - {along: 1.3}\n  - {along: -1.3, driven: true}\n", wrong[i], NULL);
		g_autoptr(LrgMotorVehicleDef)  def = lrg_motor_vehicle_def_new_from_data (file, -1, NULL, &error);

		g_assert_null (def);
		g_assert_nonnull (error);
		g_assert_nonnull (strstr (error->message, "occupants"));
		g_clear_error (&error);
	}
}

int
main (int    argc,
      char **argv)
{
	g_autoptr(GError) error = NULL;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_assert_no_error (error);
	g_test_add_func ("/occupants/wall", test_wall);
	g_test_add_func ("/occupants/unbelted", test_unbelted);
	g_test_add_func ("/occupants/sensor", test_sensor);
	g_test_add_func ("/occupants/twice", test_twice);
	g_test_add_func ("/occupants/too-close", test_too_close);
	g_test_add_func ("/occupants/behind", test_behind);
	g_test_add_func ("/occupants/energy", test_energy);
	g_test_add_func ("/occupants/asleep", test_asleep);
	g_test_add_func ("/occupants/order", test_order);
	g_test_add_func ("/occupants/criterion", test_criterion);
	g_test_add_func ("/occupants/risks", test_risks);
	g_test_add_func ("/occupants/state", test_state);
	g_test_add_func ("/occupants/hostile", test_hostile);
	g_test_add_func ("/occupants/spec", test_spec);
	g_test_add_func ("/occupants/car/crash", test_car_crash);
	g_test_add_func ("/occupants/car/off", test_car_off);
	g_test_add_func ("/occupants/car/people", test_car_people);
	g_test_add_func ("/occupants/car/injuries", test_car_injuries);
	g_test_add_func ("/occupants/car/state", test_car_state);
	g_test_add_func ("/occupants/car/goes-on", test_car_goes_on);
	g_test_add_func ("/occupants/car/saveable", test_car_saveable);
	return g_test_run ();
}
