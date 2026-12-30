/* test-tire-air.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTireAir beside the gas law, beside times worked out by hand and what is published of
 * tires, and in a car on a road.
 */

#include "lrg-test-car.h"
#include "lrg-physics-check.h"

#define STEP (1.0 / 60.0)
#define GAS  287.05
#define SEA  101325.0

static LrgTireAir *
new_car (void)
{
	LrgTireAirSpec    spec;
	g_autoptr(GError) error = NULL;
	LrgTireAir       *made;

	g_assert_true (lrg_tire_air_spec_init (&spec, 2));
	made = lrg_tire_air_new (&spec, &error);
	g_assert_no_error (error);
	return made;
}

static LrgTireAir *
new_dry (void)
{
	LrgTireAirSpec spec;

	/* nothing goes through the rubber, for what is worked out by hand */
	g_assert_true (lrg_tire_air_spec_init (&spec, 2));
	spec.seep = 0.0;
	return lrg_tire_air_new (&spec, NULL);
}

static void
stand (LrgTireAir       *air,
       gdouble           outside,
       gdouble           seconds,
       LrgTireAirOutput *out)
{
	guint i;

	for (i = 0; i < (guint) (seconds / STEP + 0.5); i++)
		lrg_tire_air_step (air, outside, SEA, 1.0, STEP, out);
}

static void
roll (LrgTireAir *air,
      gdouble     speed,
      gdouble     side)
{
	guint i;

	for (i = 0; i < 4; i++)
		g_assert_true (lrg_tire_air_set_wheel (air, i / 2, i % 2, 3500.0, side, speed));
}

/* ==========================================================================
 * What tires there can be
 * ========================================================================== */

static void
test_spec (void)
{
	LrgTireAirSpec     spec, own;
	guint              i;
	const struct
	{
		gsize   offset;
		gdouble value;
	} wrong[] = {
		{ G_STRUCT_OFFSET (LrgTireAirSpec, pressure), 0.0 }, { G_STRUCT_OFFSET (LrgTireAirSpec, volume), NAN },
		{ G_STRUCT_OFFSET (LrgTireAirSpec, surface), 0.0 }, { G_STRUCT_OFFSET (LrgTireAirSpec, mass), -1.0 },
		{ G_STRUCT_OFFSET (LrgTireAirSpec, load), 0.0 }, { G_STRUCT_OFFSET (LrgTireAirSpec, rolling), 2.0 },
		{ G_STRUCT_OFFSET (LrgTireAirSpec, burst), 240.0 }, { G_STRUCT_OFFSET (LrgTireAirSpec, seat), 0.0 },
		{ G_STRUCT_OFFSET (LrgTireAirSpec, seep), 1.0 }, { G_STRUCT_OFFSET (LrgTireAirSpec, compressor), -1.0 },
		{ G_STRUCT_OFFSET (LrgTireAirSpec, compressor_most), 0.0 }, { G_STRUCT_OFFSET (LrgTireAirSpec, valve), INFINITY }
	};
	GEnumClass *states = (GEnumClass *) g_type_class_ref (LRG_TYPE_TIRE_AIR_STATE);

	g_assert_cmpuint (states->n_values, ==, 5);
	g_type_class_unref (states);
	g_assert_false (lrg_tire_air_spec_init (&spec, 0));
	g_assert_false (lrg_tire_air_spec_init (&spec, 9));
	g_assert_true (lrg_tire_air_spec_init (&spec, 2));
	g_assert_true (lrg_tire_air_spec_check (&spec, NULL));
	/* 205/55R16: some 30 l of air and 9 kg */
	g_assert_cmpfloat_with_epsilon (spec.volume[0], 0.030, 0.003);
	g_assert_cmpfloat_with_epsilon (spec.mass[0], 9.0, 0.5);
	g_assert_cmpfloat (spec.seat[0], ==, 11120.0);
	g_assert_false (lrg_tire_air_spec_set_size (&spec, 8, 0.2, 0.1, 0.2, 230.0, 4000.0));
	g_assert_false (lrg_tire_air_spec_set_size (&spec, 0, 0.0, 0.1, 0.2, 230.0, 4000.0));
	g_assert_false (lrg_tire_air_spec_set_size (&spec, 0, 0.2, 0.1, 0.2, NAN, 4000.0));
	/* one of a truck: 315/80R22.5 */
	g_assert_true (lrg_tire_air_spec_set_size (&spec, 1, 0.315, 0.252, 0.286, 850.0, 36000.0));
	g_assert_cmpfloat (spec.burst[1], ==, 3400.0);
	g_assert_cmpfloat (spec.volume[1], >, 0.1);
	g_assert_true (lrg_tire_air_spec_check (&spec, NULL));

	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgTireAir) none = NULL;

		(void) lrg_tire_air_spec_init (&spec, 2);
		G_STRUCT_MEMBER (gdouble, &spec, wrong[i].offset) = wrong[i].value;
		none = lrg_tire_air_new (&spec, &error);
		g_assert_null (none);
		g_assert_error (error, LRG_TIRE_AIR_ERROR, LRG_TIRE_AIR_ERROR_VALUE);
	}
	{
		g_autoptr(LrgTireAir) air = new_car ();

		lrg_tire_air_get_spec (air, &own);
		g_assert_cmpuint (own.n_axles, ==, 2);
		g_assert_cmpfloat (own.pressure[1], ==, 230.0);
		/* there is no third axle */
		g_assert_false (lrg_tire_air_set_wheel (air, 2, 0, 1.0, 1.0, 1.0));
		g_assert_false (lrg_tire_air_set_wheel (air, 0, 2, 1.0, 1.0, 1.0));
		g_assert_false (lrg_tire_air_fill (air, 2, 0, 100.0));
		g_assert_false (lrg_tire_air_fill (air, 0, 0, -1.0));
		g_assert_false (lrg_tire_air_set_temperature (air, 0, 0, 1000.0));
		g_assert_false (lrg_tire_air_set_target (air, 0, 2, 100.0));
		g_assert_false (lrg_tire_air_set_target (air, 0, 0, NAN));
		g_assert_false (lrg_tire_air_set_valve (air, 0, 5, TRUE));
		g_assert_false (lrg_tire_air_set_hole (air, 0, 0, NAN));
		g_assert_false (lrg_tire_air_set_hole (air, 0, 0, 1e5));
		g_assert_false (lrg_tire_air_reseat (air, 0, 0));
		g_assert_false (lrg_tire_air_burst (air, 7, 0));
		g_assert_false (lrg_tire_air_replace (air, 7, 0));
		g_assert_cmpfloat (lrg_tire_air_get_hole (air, 7, 0), ==, 0.0);
		g_assert_cmpfloat (lrg_tire_air_get_damage (air, 7, 0), ==, 0.0);
		g_assert_cmpfloat (lrg_tire_air_get_target (air, 7, 0), ==, -1.0);
	}
}

/* ==========================================================================
 * Laws
 * ========================================================================== */

/* The same air, warm and cold, high and low. */
static void
test_gas (void)
{
	g_autoptr(LrgTireAir) air = new_dry ();
	LrgTireAirOutput      out;

	lrg_tire_air_read (air, &out);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], 230.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (out.temperature[0], 20.0, 1e-9);
	g_assert_cmpint (out.state[0], ==, LRG_TIRE_AIR_STATE_WELL);
	g_assert_true (lrg_tire_air_set_temperature (air, 0, 0, 60.0));
	lrg_tire_air_read (air, &out);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], (230e3 + SEA) * 333.15 / 293.15 * 1e-3 - SEA * 1e-3, 1e-6);
	/* a night in winter: the rule of thumb is 1 psi for each 10 °F, 1.24 kPa by K */
	lrg_tire_air_wait (air, -10.0, SEA, 86400.0);
	lrg_tire_air_read (air, &out);
	g_test_message ("at -10 degrees %.1f kPa", out.pressure[0]);
	g_assert_cmpfloat_with_epsilon (out.temperature[0], -10.0, 0.01);
	g_assert_cmpfloat_with_epsilon ((230.0 - out.pressure[0]) / 30.0, 1.24, 0.15);
	/* on a pass at 2500 m the gauge shows more */
	lrg_tire_air_wait (air, 20.0, 74700.0, 86400.0);
	lrg_tire_air_read (air, &out);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], 230.0 + (SEA - 74700.0) * 1e-3, 0.05);
}

/* On a motorway it gets some 4 psi more, which NHTSA has drivers reckon with. */
static void
test_warm (void)
{
	g_autoptr(LrgTireAir) air = new_dry ();
	LrgTireAirOutput      out;
	gdouble               half;

	roll (air, 100.0 / 3.6, 0.0);
	stand (air, 20.0, 600.0, &out);
	half = out.pressure[0] - 230.0;
	stand (air, 20.0, 2400.0, &out);
	g_test_message ("100 km/h: %.1f degrees, %.1f kPa more, %.1f after 10 minutes", out.temperature[0], out.pressure[0] - 230.0, half);
	g_assert_cmpfloat (out.pressure[0] - 230.0, >, 18.0);
	g_assert_cmpfloat (out.pressure[0] - 230.0, <, 35.0);
	g_assert_cmpfloat (half, >, 0.5 * (out.pressure[0] - 230.0));
	physics_check ("tire", "Pressure that a motorway adds", "NHTSA, 4 psi", "kPa", 27.6, out.pressure[0] - 230.0, 8.0);
	/* with a third less in it, it gets warmer */
	{
		g_autoptr(LrgTireAir) low = new_dry ();
		LrgTireAirOutput      its;

		g_assert_true (lrg_tire_air_fill (low, 0, 0, 150.0));
		roll (low, 100.0 / 3.6, 0.0);
		stand (low, 20.0, 3000.0, &its);
		g_assert_cmpfloat (its.temperature[0], >, out.temperature[0] + 2.0);
	}
}

/* A hole of 1 mm2, by the law of a nozzle at the speed of sound:
 * dm/dt = 0.8 * 0.6847 A p / sqrt (R T), so p falls by exp (-t / tau) with
 * tau = V / (0.8 * 0.6847 A sqrt (R T)), as long as p is over 1.89 of the air outside. */
static void
test_hole (void)
{
	g_autoptr(LrgTireAir) air = new_dry ();
	LrgTireAirSpec        spec;
	LrgTireAirOutput      out;
	gdouble               tau, by_hand, seconds;

	lrg_tire_air_get_spec (air, &spec);
	tau = spec.volume[0] / (0.8 * 0.6847 * 1e-6 * sqrt (GAS * 293.15));
	g_assert_true (lrg_tire_air_set_hole (air, 0, 0, 1.0));
	g_assert_cmpfloat_with_epsilon (lrg_tire_air_get_hole (air, 0, 0), 1.0, 1e-12);
	stand (air, 20.0, 60.0, &out);
	by_hand = ((230e3 + SEA) * exp (-60.0 / tau) - SEA) * 1e-3;
	g_test_message ("1 mm2 for a minute: %.2f kPa, by hand %.2f", out.pressure[0], by_hand);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], by_hand, 0.3);
	physics_check ("tire", "From 230 kPa through 1 mm² for a minute", "nozzle at the speed of sound", "kPa", by_hand, out.pressure[0], 0.3);
	g_assert_cmpfloat_with_epsilon (out.leaving[0], 0.8 * 0.6847 * 1e-6 * (out.pressure[0] * 1e3 + SEA) / sqrt (GAS * 293.15), 1e-6);
	for (seconds = 60.0; out.pressure[0] > 0.2 * 230.0; seconds += 1.0)
		stand (air, 20.0, 1.0, &out);
	g_test_message ("flat after %.0f s", seconds);
	g_assert_cmpint (out.state[0], ==, LRG_TIRE_AIR_STATE_FLAT);
	g_assert_cmpint (out.state[1], ==, LRG_TIRE_AIR_STATE_WELL);
	g_assert_true (out.low);
	/* it never goes below that outside */
	lrg_tire_air_wait (air, 20.0, SEA, 1e6);
	lrg_tire_air_read (air, &out);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], 0.0, 1e-6);
	/* a plug, and air */
	g_assert_true (lrg_tire_air_set_hole (air, 0, 0, 0.0));
	g_assert_true (lrg_tire_air_fill (air, 0, 0, 230.0));
	stand (air, 20.0, 60.0, &out);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], 230.0, 1e-6);
	g_assert_false (out.low);

	/* nail holes let 16 to 63 cm3/s through at 34.5 kPa (US patent 4216812): that is
	 * holes of 0.1 to 0.4 mm2 */
	g_assert_true (lrg_tire_air_fill (air, 0, 1, 34.5));
	g_assert_true (lrg_tire_air_set_hole (air, 0, 1, 0.2));
	stand (air, 20.0, STEP, &out);
	g_test_message ("0.2 mm2 at 34.5 kPa: %.1f cm3/s", out.leaving[1] / 1.204 * 1e6);
	g_assert_cmpfloat (out.leaving[1] / 1.204 * 1e6, >, 16.0);
	g_assert_cmpfloat (out.leaving[1] / 1.204 * 1e6, <, 63.0);
}

/* 2 % of what is in it over that outside, in 30 days; and in one long wait what many short
 * ones give. */
static void
test_seep (void)
{
	g_autoptr(LrgTireAir) air = new_car ();
	g_autoptr(LrgTireAir) other = new_car ();
	LrgTireAirOutput      out, its;
	guint                 i;

	lrg_tire_air_wait (air, 20.0, SEA, 30.0 * 86400.0);
	lrg_tire_air_read (air, &out);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], 230.0 * 0.98, 0.01);
	for (i = 0; i < 30; i++)
		lrg_tire_air_wait (other, 20.0, SEA, 86400.0);
	lrg_tire_air_read (other, &its);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], its.pressure[0], 1e-6);
	/* a year without a look at them */
	lrg_tire_air_wait (air, 20.0, SEA, 335.0 * 86400.0);
	lrg_tire_air_read (air, &out);
	g_test_message ("after a year %.0f kPa", out.pressure[0]);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], 230.0 * pow (0.98, 365.0 / 30.0), 0.1);
	/* a slow leak, waited for or stepped through */
	lrg_tire_air_repair (air);
	lrg_tire_air_repair (other);
	(void) lrg_tire_air_set_hole (air, 0, 0, 0.3);
	(void) lrg_tire_air_set_hole (other, 0, 0, 0.3);
	lrg_tire_air_wait (air, 20.0, SEA, 300.0);
	stand (other, 20.0, 300.0, &its);
	lrg_tire_air_read (air, &out);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], its.pressure[0], 0.3);
}

/* The step does not matter to where it ends. */
static void
test_steps (void)
{
	const gdouble steps[] = { 1.0 / 240.0, 1.0 / 60.0, 0.1 };
	gdouble       ends[3], warm[3];
	guint         i, k;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgTireAir) air = new_car ();
		LrgTireAirOutput      out;

		(void) lrg_tire_air_set_hole (air, 0, 0, 2.0);
		roll (air, 25.0, 1000.0);
		for (k = 0; k < (guint) (90.0 / steps[i] + 0.5); k++)
			lrg_tire_air_step (air, 10.0, SEA, 1.0, steps[i], &out);
		ends[i] = out.pressure[0];
		warm[i] = out.temperature[0];
	}
	g_assert_cmpfloat_with_epsilon (ends[0], ends[1], 0.05);
	g_assert_cmpfloat_with_epsilon (ends[0], ends[2], 0.3);
	g_assert_cmpfloat_with_epsilon (warm[0], warm[2], 0.1);
}

/* ==========================================================================
 * Harm
 * ========================================================================== */

typedef struct
{
	guint bangs;
	guint offs;
	guint axle, side;
} Heard;

static void
on_bang (LrgTireAir *air,
         guint       axle,
         guint       side,
         gpointer    data)
{
	Heard *heard = (Heard *) data;

	heard->bangs++;
	heard->axle = axle;
	heard->side = side;
	/* who hears it may do what it likes */
	(void) lrg_tire_air_set_target (air, axle, (gint) side, -1.0);
}

static void
on_came_off (LrgTireAir *air,
             guint       axle,
             guint       side,
             gpointer    data)
{
	Heard *heard = (Heard *) data;

	(void) air;
	heard->offs++;
	heard->axle = axle;
	heard->side = side;
}

static void
test_burst (void)
{
	g_autoptr(LrgTireAir) air = new_car ();
	Heard                 heard = { 0 };
	LrgTireAirOutput      out;
	guint                 i;

	g_signal_connect (air, "bang", G_CALLBACK (on_bang), &heard);
	/* far more than it is for, and it holds; the mean of radials is 208 psi */
	g_assert_true (lrg_tire_air_fill (air, 1, 0, 1300.0));
	stand (air, 20.0, 1.0, &out);
	g_assert_cmpuint (out.bangs, ==, 0);
	g_assert_true (lrg_tire_air_fill (air, 1, 0, 1450.0));
	stand (air, 20.0, STEP, &out);
	g_assert_cmpuint (out.bangs, ==, 1);
	g_assert_cmpuint (heard.bangs, ==, 1);
	g_assert_cmpuint (heard.axle, ==, 1);
	g_assert_cmpuint (heard.side, ==, 0);
	g_assert_cmpint (out.state[2], ==, LRG_TIRE_AIR_STATE_TORN);
	for (i = 0; i < 60 && out.pressure[2] > 5.0; i++)
		stand (air, 20.0, STEP, &out);
	g_test_message ("empty after %.2f s", (i + 1) * STEP);
	g_assert_cmpfloat (out.pressure[2], <, 5.0);
	/* and only a new one helps */
	g_assert_false (lrg_tire_air_set_hole (air, 1, 0, 0.0));
	g_assert_false (lrg_tire_air_fill (air, 1, 0, 200.0));
	g_assert_false (lrg_tire_air_burst (air, 1, 0));
	g_assert_true (lrg_tire_air_replace (air, 1, 0));
	stand (air, 20.0, STEP, &out);
	g_assert_cmpfloat_with_epsilon (out.pressure[2], 230.0, 0.01);
	g_assert_true (lrg_tire_air_burst (air, 0, 1));
	g_assert_cmpuint (heard.bangs, ==, 2);

	/* heat takes its strength: one with 700 kPa holds cold and bursts in a fire */
	lrg_tire_air_repair (air);
	g_assert_true (lrg_tire_air_fill (air, 0, 0, 500.0));
	stand (air, 20.0, 1.0, &out);
	g_assert_cmpint (out.state[0], ==, LRG_TIRE_AIR_STATE_WELL);
	g_assert_true (lrg_tire_air_set_temperature (air, 0, 0, 190.0));
	stand (air, 20.0, STEP, &out);
	g_assert_cmpint (out.state[0], ==, LRG_TIRE_AIR_STATE_TORN);
}

/* Flat: an ordinary one is gone after some km, a run-flat one goes home on it. */
static void
test_flat (void)
{
	LrgTireAirSpec spec;
	gdouble        ways[2], heat[2];
	guint          kind;

	for (kind = 0; kind < 2; kind++)
	{
		g_autoptr(LrgTireAir) air = NULL;
		LrgTireAirOutput      out;
		const gdouble         speed = 80.0 / 3.6;

		(void) lrg_tire_air_spec_init (&spec, 2);
		spec.run_flat = kind == 1;
		air = lrg_tire_air_new (&spec, NULL);
		(void) lrg_tire_air_set_hole (air, 0, 0, 5.0);
		(void) lrg_tire_air_fill (air, 0, 0, 0.0);
		roll (air, speed, 0.0);
		ways[kind] = 0.0;
		do
		{
			stand (air, 20.0, 1.0, &out);
			ways[kind] += speed;
		} while (out.state[0] != LRG_TIRE_AIR_STATE_TORN && ways[kind] < 1e5);
		heat[kind] = out.temperature[0];
		g_assert_cmpfloat (lrg_tire_air_get_damage (air, 0, 0), ==, 1.0);
		g_assert_cmpfloat (lrg_tire_air_get_damage (air, 1, 0), ==, 0.0);
		g_test_message ("flat at 80 km/h: gone after %.1f km, %.0f degrees", ways[kind] * 1e-3, heat[kind]);
	}
	g_assert_cmpfloat_with_epsilon (ways[0], 3000.0, 60.0);
	/* ISO 16992: 80 km at 80 km/h */
	g_assert_cmpfloat_with_epsilon (ways[1], 80000.0, 200.0);
	g_assert_cmpfloat (heat[0], >, 60.0);
}

/* Off its rim: the bead holds what FMVSS 139 asks at 180 kPa, and less with less air. */
static void
test_bead (void)
{
	LrgTireAirSpec spec;
	gdouble        last = 0.0;
	guint          k;

	for (k = 0; k < 4; k++)
	{
		const gdouble         kpa[] = { 0.0, 60.0, 120.0, 180.0 };
		g_autoptr(LrgTireAir) air = new_car ();
		Heard                 heard = { 0 };
		LrgTireAirOutput      out;
		gdouble               force;

		g_signal_connect (air, "came-off", G_CALLBACK (on_came_off), &heard);
		for (force = 100.0; force < 20000.0 && heard.offs == 0; force += 50.0)
		{
			g_assert_true (lrg_tire_air_fill (air, 0, 1, kpa[k]));
			(void) lrg_tire_air_set_wheel (air, 0, 1, 4000.0, k % 2 == 0 ? force : -force, 0.0);
			stand (air, 20.0, STEP, &out);
		}
		g_test_message ("%.0f kPa: comes off at %.0f N", kpa[k], force);
		g_assert_cmpuint (heard.offs, ==, 1);
		g_assert_cmpuint (heard.side, ==, 1);
		g_assert_cmpint (out.state[1], ==, LRG_TIRE_AIR_STATE_OFF_RIM);
		g_assert_cmpfloat (force, >, last);
		last = force;
		if (k == 3)
			g_assert_cmpfloat_with_epsilon (force, 11120.0, 200.0);

		(void) lrg_tire_air_set_wheel (air, 0, 1, 4000.0, 0.0, 0.0);
		stand (air, 20.0, 3.0, &out);
		g_assert_cmpfloat (out.pressure[1], <, 1.0);
		g_assert_false (lrg_tire_air_fill (air, 0, 1, 200.0));
		g_assert_true (lrg_tire_air_reseat (air, 0, 1));
		g_assert_true (lrg_tire_air_fill (air, 0, 1, 200.0));
		stand (air, 20.0, 3.0, &out);
		g_assert_cmpfloat_with_epsilon (out.pressure[1], 200.0, 0.1);
	}
	/* with a ring on it, never */
	(void) lrg_tire_air_spec_init (&spec, 2);
	spec.bead_lock = TRUE;
	{
		g_autoptr(LrgTireAir) air = lrg_tire_air_new (&spec, NULL);
		LrgTireAirOutput      out;

		(void) lrg_tire_air_fill (air, 0, 0, 40.0);
		(void) lrg_tire_air_set_wheel (air, 0, 0, 4000.0, 20000.0, 0.0);
		stand (air, 20.0, 1.0, &out);
		g_assert_cmpint (out.state[0], ==, LRG_TIRE_AIR_STATE_FLAT);
	}
}

/* ==========================================================================
 * Pumping up
 * ========================================================================== */

static void
test_pump (void)
{
	g_autoptr(LrgTireAir) air = new_dry ();
	LrgTireAirSpec        spec;
	LrgTireAirOutput      out;
	gdouble               seconds, by_hand;

	lrg_tire_air_get_spec (air, &spec);
	g_assert_false (lrg_tire_air_wants_compressor (air));
	g_assert_true (lrg_tire_air_fill (air, 0, 0, 100.0));
	g_assert_true (lrg_tire_air_set_target (air, 0, 0, 230.0));
	g_assert_cmpfloat (lrg_tire_air_get_target (air, 0, 0), ==, 230.0);
	g_assert_true (lrg_tire_air_wants_compressor (air));
	/* without current it does not run */
	lrg_tire_air_step (air, 20.0, SEA, 0.0, 1.0, &out);
	g_assert_false (out.pumping);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], 100.0, 1e-6);
	/* nor while the car drives */
	roll (air, 10.0, 0.0);
	g_assert_false (lrg_tire_air_wants_compressor (air));
	stand (air, 20.0, 1.0, &out);
	g_assert_false (out.pumping);
	roll (air, 0.0, 0.0);
	stand (air, 20.0, 1.0, &out);
	g_assert_true (out.pumping);
	for (seconds = 1.0; lrg_tire_air_wants_compressor (air) && seconds < 1000.0; seconds += 1.0)
		stand (air, 20.0, 1.0, &out);
	/* dp/dt = pa Q (1 - p / most) / V */
	by_hand = spec.volume[0] * 1e6 / (SEA * spec.compressor) * log ((1.0 - 0.1) / (1.0 - 0.23));
	g_test_message ("from 100 to 230 kPa in %.0f s, by hand %.0f", seconds, by_hand);
	g_assert_cmpfloat_with_epsilon (seconds, by_hand, 0.05 * by_hand);
	stand (air, 20.0, 1.0, &out);
	g_assert_false (out.pumping);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], 230.0, 0.5);
	g_assert_cmpfloat (lrg_tire_air_get_target (air, 0, 0), ==, -1.0);

	/* down for the sand, both of an axle */
	g_assert_true (lrg_tire_air_set_target (air, 1, -1, 120.0));
	for (seconds = 0.0; lrg_tire_air_get_target (air, 1, 0) >= 0.0 && seconds < 1000.0; seconds += 1.0)
		stand (air, 20.0, 1.0, &out);
	g_test_message ("from 230 to 120 kPa in %.0f s", seconds);
	g_assert_cmpfloat_with_epsilon (out.pressure[2], 120.0, 0.5);
	g_assert_cmpfloat_with_epsilon (out.pressure[3], 120.0, 0.5);
	g_assert_cmpfloat (seconds, <, 200.0);
	/* a valve that somebody holds open */
	g_assert_true (lrg_tire_air_set_valve (air, 0, 1, TRUE));
	stand (air, 20.0, 5.0, &out);
	g_assert_cmpfloat (out.pressure[1], <, 229.0);
	g_assert_true (lrg_tire_air_set_valve (air, 0, 1, FALSE));
	stand (air, 20.0, 1.0, &out);
	g_assert_cmpfloat (out.leaving[1], ==, 0.0);
	/* no more than it can */
	g_assert_true (lrg_tire_air_set_target (air, 0, 0, 1200.0));
	stand (air, 20.0, 3000.0, &out);
	g_assert_cmpfloat (out.pressure[0], <, 1000.0);
	g_assert_cmpfloat (out.pressure[0], >, 900.0);
	g_assert_true (lrg_tire_air_set_target (air, 0, 0, -1.0));
	g_assert_false (lrg_tire_air_wants_compressor (air));
}

/* Lines to the wheels keep a tire that leaks at its pressure, while it drives. */
static void
test_central (void)
{
	LrgTireAirSpec        spec;
	g_autoptr(LrgTireAir) air = NULL;
	LrgTireAirOutput      out;
	guint                 i;

	(void) lrg_tire_air_spec_init (&spec, 3);
	for (i = 0; i < 3; i++)
		(void) lrg_tire_air_spec_set_size (&spec, i, 0.315, 0.252, 0.286, 850.0, 36000.0);
	spec.central = TRUE;
	spec.compressor = 0.5 / 60.0;
	spec.compressor_most = 3000.0;
	spec.valve = 2e-5;
	air = lrg_tire_air_new (&spec, NULL);
	for (i = 0; i < 6; i++)
		(void) lrg_tire_air_set_wheel (air, i / 2, i % 2, 30000.0, 0.0, 10.0);
	for (i = 0; i < 3; i++)
		g_assert_true (lrg_tire_air_set_target (air, i, -1, 850.0));
	g_assert_true (lrg_tire_air_set_hole (air, 1, 1, 3.0));
	stand (air, 20.0, 600.0, &out);
	g_test_message ("with a hole of 3 mm2 and lines to it: %.0f kPa", out.pressure[3]);
	g_assert_cmpfloat (out.pressure[3], >, 830.0);
	g_assert_cmpfloat (out.pressure[3], <, 860.0);
	/* for mud, all at once */
	for (i = 0; i < 3; i++)
		g_assert_true (lrg_tire_air_set_target (air, i, -1, 400.0));
	stand (air, 20.0, 600.0, &out);
	g_assert_cmpfloat_with_epsilon (out.pressure[0], 400.0, 6.0);
	g_assert_cmpfloat (lrg_tire_air_get_target (air, 0, 0), ==, 400.0);
}

/* ==========================================================================
 * Anything, and states
 * ========================================================================== */

static void
play (LrgTireAir *air,
      GRand      *dice,
      guint       steps)
{
	while (steps-- > 0)
	{
		const guint      axle = (guint) g_rand_int_range (dice, 0, 2);
		const guint      side = (guint) g_rand_int_range (dice, 0, 2);
		LrgTireAirOutput out;
		guint            i;

		switch (g_rand_int_range (dice, 0, 80))
		{
		case 0: (void) lrg_tire_air_set_hole (air, axle, side, g_rand_double_range (dice, 0.0, 200.0)); break;
		case 1: (void) lrg_tire_air_set_hole (air, axle, side, 0.0); break;
		case 2: (void) lrg_tire_air_fill (air, axle, side, g_rand_double_range (dice, 0.0, 1600.0)); break;
		case 3: (void) lrg_tire_air_set_target (air, axle, g_rand_int_range (dice, -1, 2), g_rand_double_range (dice, -100.0, 500.0)); break;
		case 4: (void) lrg_tire_air_set_valve (air, axle, side, g_rand_boolean (dice)); break;
		case 5: (void) lrg_tire_air_reseat (air, axle, side); break;
		case 6: (void) lrg_tire_air_replace (air, axle, side); break;
		case 7: (void) lrg_tire_air_set_temperature (air, axle, side, g_rand_double_range (dice, -90.0, 390.0)); break;
		case 8: lrg_tire_air_wait (air, 10.0, SEA, g_rand_double_range (dice, 0.0, 1e6)); break;
		case 9: (void) lrg_tire_air_set_wheel (air, axle, side, NAN, INFINITY, NAN); break;
		default: break;
		}
		if (g_rand_int_range (dice, 0, 10) == 0)
			(void) lrg_tire_air_set_wheel (air, axle, side, g_rand_double_range (dice, 0.0, 9000.0), g_rand_double_range (dice, -9000.0, 9000.0), g_rand_double_range (dice, -60.0, 60.0));
		lrg_tire_air_step (air, g_rand_double_range (dice, -40.0, 50.0), g_rand_double_range (dice, 50e3, 110e3), g_rand_double (dice), g_rand_double_range (dice, 1.0 / 240.0, 0.1), &out);
		for (i = 0; i < 4; i++)
		{
			g_assert_true (out.pressure[i] >= 0.0 && out.pressure[i] < 6000.0);
			g_assert_true (out.temperature[i] >= -100.1 && out.temperature[i] <= 400.1);
			g_assert_true (out.leaving[i] >= 0.0 && isfinite (out.leaving[i]));
		}
	}
}

static void
test_anything (void)
{
	g_autoptr(LrgTireAir) air = new_car ();
	g_autoptr(GRand)      dice = g_rand_new_with_seed (138);
	LrgTireAirOutput      out;

	play (air, dice, 60000);
	lrg_tire_air_step (air, NAN, NAN, NAN, NAN, &out);
	lrg_tire_air_step (air, NAN, INFINITY, NAN, 1e9, NULL);
	lrg_tire_air_wait (air, NAN, NAN, NAN);
	lrg_tire_air_repair (air);
	lrg_tire_air_read (air, &out);
	g_assert_true (isfinite (out.pressure[0]));
	g_assert_false (lrg_tire_air_wants_compressor (air));
	g_assert_cmpint (out.state[0], ==, LRG_TIRE_AIR_STATE_WELL);
}

static GBytes *
save (LrgTireAir *air)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (air), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (LrgTireAir  *air,
      GBytes      *state,
      GError     **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (state);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (air), buffer, error);
}

static void
test_saves (void)
{
	guint seed;

	for (seed = 0; seed < 8; seed++)
	{
		g_autoptr(GRand)      dice = g_rand_new_with_seed (seed);
		g_autoptr(GRand)      same = NULL;
		g_autoptr(LrgTireAir) air = new_car ();
		g_autoptr(LrgTireAir) other = new_car ();
		g_autoptr(GBytes)     middle = NULL;
		g_autoptr(GBytes)     first = NULL;
		g_autoptr(GBytes)     again = NULL;
		g_autoptr(GBytes)     at_once = NULL;
		g_autoptr(GError)     error = NULL;

		play (air, dice, 500);
		middle = save (air);
		same = g_rand_copy (dice);
		play (air, dice, 500);
		first = save (air);
		g_assert_true (load (other, middle, &error));
		g_assert_no_error (error);
		at_once = save (other);
		g_assert_true (g_bytes_equal (at_once, middle));
		play (other, same, 500);
		again = save (other);
		g_assert_true (g_bytes_equal (first, again));
	}
}

static void
test_damaged (void)
{
	g_autoptr(LrgTireAir) air = new_car ();
	g_autoptr(GRand)      dice = g_rand_new_with_seed (139);
	g_autoptr(GBytes)     state = NULL;
	const guint8         *data;
	gsize                 size;
	guint                 i, refused = 0;

	play (air, dice, 100);
	state = save (air);
	data = g_bytes_get_data (state, &size);
	for (i = 0; i < 3000; i++)
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		g_autoptr(GBytes)  piece = NULL;
		g_autoptr(GBytes)  before = save (air);
		g_autoptr(GBytes)  after = NULL;
		g_autoptr(GError)  error = NULL;

		bad[g_rand_int_range (dice, 0, (gint32) size)] ^= (guint8) (1u << g_rand_int_range (dice, 0, 8));
		piece = g_bytes_new (bad, i % 4 == 0 ? (gsize) g_rand_int_range (dice, 0, (gint32) size) : size);
		if (load (air, piece, &error))
		{
			play (air, dice, 3);
			continue;
		}
		g_assert_nonnull (error);
		refused++;
		after = save (air);
		g_assert_true (g_bytes_equal (before, after));
	}
	g_assert_cmpuint (refused, >, 700);
	/* one of a truck */
	{
		LrgTireAirSpec        spec;
		g_autoptr(LrgTireAir) truck = NULL;
		g_autoptr(GError)     error = NULL;

		(void) lrg_tire_air_spec_init (&spec, 3);
		truck = lrg_tire_air_new (&spec, NULL);
		g_assert_false (load (truck, state, &error));
		g_assert_error (error, LRG_TIRE_AIR_ERROR, LRG_TIRE_AIR_ERROR_STATE);
	}
}

/* ==========================================================================
 * In a car
 * ========================================================================== */

static LrgTireAir *
get_air (TestCar *car)
{
	return LRG_TIRE_AIR (lrg_motor_vehicle_component_get_system (car->is, LRG_VEHICLE_SYSTEM_TIRE_AIR));
}

static void
test_in_a_car (void)
{
	TestCar          car;
	LrgCarReading    now;
	LrgTireAir      *air;
	LrgTireAirOutput out;
	LrgMotorWheel    left, right;
	gdouble          still;
	guint            i;

	test_car_open (&car, NULL, "tire-air");
	g_object_set (car.is, "brake", 1.0f, NULL);
	test_car_play (&car, 60);
	air = get_air (&car);
	g_assert_true (LRG_IS_TIRE_AIR (air));
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.tire_pressure[0], >, 150.0);
	g_assert_cmpfloat (now.tire_pressure[0], ==, lrg_tire_get_pressure (lrg_motor_vehicle_get_tire (car.vehicle, 0, 0)));
	g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_TIRES, ==, 0);

	/* a cut in a front tire: it stands lower there, and the lamp tells */
	g_assert_true (lrg_tire_air_set_hole (air, 0, 0, 100.0));
	test_car_play (&car, 60 * 5);
	test_car_read (&car, &now);
	g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_TIRES, !=, 0);
	g_assert_cmpfloat (now.tire_pressure[0], <, 5.0);
	g_assert_true (lrg_motor_vehicle_get_wheel (car.vehicle, 0, 0, &left) && lrg_motor_vehicle_get_wheel (car.vehicle, 0, 1, &right));
	g_test_message ("hub at %.3f m with air and %.3f without", (gdouble) right.position[1], (gdouble) left.position[1]);
	g_assert_cmpfloat (left.position[1], <, right.position[1] - 0.01f);
	still = (gdouble) left.position[1];

	/* it stands still on it, and drives on it, without shaking to pieces */
	test_car_play (&car, 120);
	g_assert_true (lrg_motor_vehicle_get_wheel (car.vehicle, 0, 0, &left));
	g_assert_cmpfloat_with_epsilon ((gdouble) left.position[1], still, 0.002);
	g_object_set (car.is, "brake", 0.0f, "throttle", 0.6f, NULL);
	for (i = 0; i < 60 * 15; i++)
	{
		test_car_play (&car, 1);
		test_car_read (&car, &now);
		g_assert_true (isfinite (now.motor.speed) && fabs (now.motor.speed) < 60.0);
		g_assert_true (lrg_motor_vehicle_get_wheel (car.vehicle, 0, 0, &left));
		g_assert_cmpfloat (left.load, <, 40000.0);
	}
	lrg_tire_air_read (air, &out);
	g_test_message ("driven flat to %.1f m/s: %.0f degrees, damage %.2f", now.motor.speed, out.temperature[0], lrg_tire_air_get_damage (air, 0, 0));
	g_assert_cmpfloat (now.motor.speed, >, 5.0);
	g_assert_cmpfloat (lrg_tire_air_get_damage (air, 0, 0), >, 0.0);
	g_assert_cmpfloat (out.temperature[0], >, out.temperature[1]);

	/* off again: the pressure of the file */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car.entity)), LRG_VEHICLE_SYSTEM_TIRE_AIR, LRG_SUBSTANCE_SWITCH_OFF);
	test_car_play (&car, 2);
	g_assert_null (lrg_motor_vehicle_component_get_system (car.is, LRG_VEHICLE_SYSTEM_TIRE_AIR));
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.tire_pressure[0], ==, now.tire_pressure[1]);
	g_assert_cmpfloat (now.tire_pressure[0], >, 150.0);
	g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_TIRES, ==, 0);
	test_car_close (&car);
}

/* A tire that bursts at speed, and one that a bend takes off its rim. */
static void
test_on_the_road (void)
{
	TestCar          car;
	LrgCarReading    now;
	LrgTireAirOutput out;
	guint            i;

	test_car_open (&car, NULL, "tire-air");
	g_object_set (car.is, "throttle", 1.0f, NULL);
	for (i = 0, now.motor.speed = 0.0; i < 3600 && now.motor.speed < 25.0; i++)
	{
		test_car_play (&car, 1);
		test_car_read (&car, &now);
	}
	g_object_set (car.is, "throttle", 0.0f, NULL);
	g_assert_true (lrg_tire_air_burst (get_air (&car), 1, 0));
	for (i = 0; i < 60 * 8; i++)
	{
		gfloat m[16];

		test_car_play (&car, 1);
		test_car_read (&car, &now);
		g_assert_true (isfinite (now.motor.speed) && fabs (now.motor.speed) < 40.0);
		lrg_entity3d_get_world_matrix (car.entity, m);
		/* it stays on its wheels */
		g_assert_cmpfloat (m[5], >, 0.8f);
	}
	g_assert_cmpfloat (now.tire_pressure[2], <, 1.0);
	test_car_close (&car);

	/* 40 kPa all round, and the wheel pulled over at 20 m/s */
	test_car_open (&car, NULL, "tire-air");
	g_object_set (car.is, "throttle", 1.0f, NULL);
	for (i = 0, now.motor.speed = 0.0; i < 3600 && now.motor.speed < 20.0; i++)
	{
		test_car_play (&car, 1);
		test_car_read (&car, &now);
	}
	for (i = 0; i < 4; i++)
		g_assert_true (lrg_tire_air_fill (get_air (&car), i / 2, i % 2, 30.0));
	g_object_set (car.is, "throttle", 0.0f, "steer", 1.0f, NULL);
	test_car_play (&car, 60 * 3);
	lrg_tire_air_read (get_air (&car), &out);
	g_test_message ("30 kPa in a bend: %d %d %d %d", out.state[0], out.state[1], out.state[2], out.state[3]);
	g_assert_true (out.state[0] == LRG_TIRE_AIR_STATE_OFF_RIM || out.state[1] == LRG_TIRE_AIR_STATE_OFF_RIM);
	test_car_close (&car);
}

static void
test_files (void)
{
	static const gchar *const wrong[][2] = {
		{ "tire_air: {helium: 1}\n", "/tire_air/helium" },
		{ "tire_air: 7\n", "/tire_air" },
		{ "tire_air: {pressure: [1, 2]}\n", "/tire_air/pressure" },
		{ "tire_air: {burst: [2000]}\n", "/tire_air/burst" },
		{ "tire_air: {burst: [100, 100]}\n", "/tire_air" },
		{ "tire_air: {seep: 200}\n", "/tire_air/seep" },
		{ "tire_air: {central: 7}\n", "/tire_air/central" }
	};
	TestCar        car;
	LrgTireAirSpec spec;
	LrgCarReading  now;
	guint          i;

	test_car_open (&car,
	               "tire_air:\n"
	               "  pressure: [220, 240]\n"
	               "  volume: [31, 33]\n"
	               "  burst: [1200, 1300]\n"
	               "  seat: [9000, 9500]\n"
	               "  seep: 3\n"
	               "  run_flat: 1\n"
	               "  bead_lock: 1\n"
	               "  central: 1\n"
	               "  compressor: 100\n"
	               "  compressor_most: 800\n",
	               "tire-air");
	test_car_play (&car, 1);
	lrg_tire_air_get_spec (get_air (&car), &spec);
	g_assert_cmpfloat (spec.pressure[1], ==, 240.0);
	g_assert_cmpfloat_with_epsilon (spec.volume[0], 0.031, 1e-9);
	g_assert_cmpfloat (spec.burst[0], ==, 1200.0);
	g_assert_cmpfloat (spec.seat[1], ==, 9500.0);
	g_assert_cmpfloat_with_epsilon (spec.seep, 0.03, 1e-12);
	g_assert_cmpfloat_with_epsilon (spec.compressor, 0.1 / 60.0, 1e-12);
	g_assert_cmpfloat (spec.compressor_most, ==, 800.0);
	/* what lines to the wheels have when nothing is said */
	g_assert_cmpfloat_with_epsilon (spec.valve, 2e-5, 1e-12);
	g_assert_true (spec.run_flat && spec.bead_lock && spec.central);
	/* the compressor takes current while it runs */
	g_assert_true (lrg_tire_air_set_target (get_air (&car), 0, 0, 300.0));
	test_car_play (&car, 2);
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_COMPRESSOR], >, 0.5);
	test_car_close (&car);

	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autofree gchar             *text = g_strdup_printf ("mass: 900\ncenter: [0, 0.5, 0]\n%saxles: [{along: 1, driven: true}, {along: -1}]\n", wrong[i][0]);
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (text, -1, NULL, &error);

		g_assert_null (def);
		g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_FILE);
		g_assert_nonnull (strstr (error->message, wrong[i][1]));
	}
}

/* ==========================================================================
 * Heard
 * ========================================================================== */

static gdouble
hear (LrgTireAirSound *sound,
      gfloat          *into,
      gdouble         *peak)
{
	gdouble sum = 0.0;
	guint   i;

	memset (into, 0, 48000 * sizeof (gfloat));
	for (i = 0; i < 48000; i += 480)
		g_assert_true (lrg_audio_source_render (LRG_AUDIO_SOURCE (sound), into + i, 480, 1, 48000));
	*peak = 0.0;
	for (i = 0; i < 48000; i++)
	{
		g_assert_true (isfinite (into[i]));
		sum += (gdouble) into[i] * (gdouble) into[i];
		*peak = MAX (*peak, fabs ((gdouble) into[i]));
	}
	return sum > 0.0 ? 10.0 * log10 (sum / 48000.0 / 4e-10) : 0.0;
}

static void
test_sound (void)
{
	g_autoptr(LrgTireAirSound) sound = lrg_tire_air_sound_new (48000, 7);
	g_autofree gfloat         *heard = g_new (gfloat, 48000);
	gdouble                    peak, one, ten;

	g_assert_cmpfloat (hear (sound, heard, &peak), ==, 0.0);
	/* 1 mm2 of a tire with 230 kPa, 0.62 g/s */
	lrg_tire_air_sound_set (sound, 6.2e-4f);
	(void) hear (sound, heard, &peak);
	one = hear (sound, heard, &peak);
	lrg_tire_air_sound_set (sound, 6.2e-3f);
	(void) hear (sound, heard, &peak);
	ten = hear (sound, heard, &peak);
	g_test_message ("a hole of 1 mm2: %.0f dB at 1 m", one);
	g_assert_cmpfloat_with_epsilon (one, 70.0, 6.0);
	g_assert_cmpfloat_with_epsilon (ten - one, 10.0, 0.5);
	lrg_tire_air_sound_set (sound, NAN);
	(void) hear (sound, heard, &peak);
	g_assert_cmpfloat (hear (sound, heard, &peak), ==, 0.0);
	lrg_tire_air_sound_bang (sound, 7000.0f);
	(void) hear (sound, heard, &peak);
	g_test_message ("a burst: %.0f dB at its peak", 20.0 * log10 (peak / 2e-5));
	g_assert_cmpfloat_with_epsilon (20.0 * log10 (peak / 2e-5), 140.0, 2.0);
	/* once and not again */
	g_assert_cmpfloat (hear (sound, heard, &peak), <, 30.0);
	lrg_tire_air_sound_bang (sound, 7000.0f);
	lrg_audio_source_reset (LRG_AUDIO_SOURCE (sound));
	g_assert_cmpfloat (hear (sound, heard, &peak), ==, 0.0);
}

/* With a vehicle-sound3d and ears in the level a tire that loses air is one more voice. */
static void
test_heard_in_a_car (void)
{
	TestCar                             car;
	g_autoptr(LrgEntity3D)              ears = lrg_entity3d_new ();
	g_autoptr(LrgAirSoundComponent)     system = NULL;
	g_autoptr(LrgVehicleSoundComponent) sounds = lrg_vehicle_sound_component_new ();
	LrgVehicleSoundReading              now;
	guint                               before;

	test_car_open (&car, NULL, "tire-air");
	g_object_set (car.is, "brake", 1.0f, NULL);
	system = g_object_new (LRG_TYPE_AIR_SOUND_COMPONENT, "size-x", 20.0f, "size-y", 10.0f, "size-z", 20.0f, "cell", 0.5f, "live-cell", 0.0f, NULL);
	lrg_entity3d_add_component (ears, LRG_COMPONENT (system));
	lrg_world3d_add_entity (car.world, ears);
	lrg_entity3d_add_component (car.entity, LRG_COMPONENT (sounds));
	test_car_play (&car, 90);
	lrg_vehicle_sound_component_read (sounds, &now);
	before = now.n_playing;
	g_assert_true (lrg_tire_air_set_hole (get_air (&car), 0, 1, 2.0));
	test_car_play (&car, 3);
	lrg_vehicle_sound_component_read (sounds, &now);
	g_assert_cmpuint (now.n_playing, ==, before + 1);
	g_assert_true (lrg_tire_air_set_hole (get_air (&car), 0, 1, 0.0));
	test_car_play (&car, 120);
	lrg_vehicle_sound_component_read (sounds, &now);
	g_assert_cmpuint (now.n_playing, ==, before);
	g_assert_true (lrg_tire_air_burst (get_air (&car), 1, 1));
	test_car_play (&car, 2);
	lrg_vehicle_sound_component_read (sounds, &now);
	g_assert_cmpuint (now.n_playing, ==, before + 1);
	test_car_close (&car);
}

static void
test_cost (void)
{
	guint kind;

	if (!g_test_perf ())
	{
		g_test_skip ("only with -m perf");
		return;
	}
	for (kind = 0; kind < 3; kind++)
	{
		g_autoptr(LrgTireAir) air = new_car ();
		LrgTireAirOutput      out;
		gint64                start;

		if (kind > 0)
			roll (air, 25.0, 500.0);
		if (kind > 1)
			(void) lrg_tire_air_set_hole (air, 0, 0, 0.05);
		start = g_get_monotonic_time ();
		stand (air, 20.0, 1000.0, &out);
		g_test_message ("%s: %.2f us a step", kind == 0 ? "stands" : kind == 1 ? "rolls" : "with a hole", (gdouble) (g_get_monotonic_time () - start) / 60000.0);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);

	g_test_add_func ("/tire-air/spec", test_spec);
	g_test_add_func ("/tire-air/gas", test_gas);
	g_test_add_func ("/tire-air/warm", test_warm);
	g_test_add_func ("/tire-air/hole", test_hole);
	g_test_add_func ("/tire-air/seep", test_seep);
	g_test_add_func ("/tire-air/steps", test_steps);
	g_test_add_func ("/tire-air/burst", test_burst);
	g_test_add_func ("/tire-air/flat", test_flat);
	g_test_add_func ("/tire-air/bead", test_bead);
	g_test_add_func ("/tire-air/pump", test_pump);
	g_test_add_func ("/tire-air/central", test_central);
	g_test_add_func ("/tire-air/anything", test_anything);
	g_test_add_func ("/tire-air/saves", test_saves);
	g_test_add_func ("/tire-air/damaged", test_damaged);
	g_test_add_func ("/tire-air/in-a-car", test_in_a_car);
	g_test_add_func ("/tire-air/on-the-road", test_on_the_road);
	g_test_add_func ("/tire-air/files", test_files);
	g_test_add_func ("/tire-air/sound", test_sound);
	g_test_add_func ("/tire-air/heard-in-a-car", test_heard_in_a_car);
	g_test_add_func ("/tire-air/cost", test_cost);

	return g_test_run ();
}
