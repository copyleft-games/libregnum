/* test-car-wear.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarWear beside how long things are said to last, and in a car that is driven badly.
 */

#include "lrg-test-car.h"
#include "lrg-test-stateful.h"

static LrgCarWear *
new_with (gdouble speed)
{
	g_autoptr(GError) error = NULL;
	LrgCarWearSpec    spec;
	LrgCarWear       *self;

	lrg_car_wear_spec_init (&spec, NULL, 1300.0);
	spec.speed = speed;
	self = lrg_car_wear_new (&spec, &error);
	g_assert_no_error (error);
	return self;
}

static LrgCarWearInput
cruising (void)
{
	LrgCarWearInput in = { 2200.0, 0.5, 90.0, 1.0, 20.0, -1.0, 25.0 };

	return in;
}

static void
go (LrgCarWear            *self,
    const LrgCarWearInput *in,
    gdouble                seconds,
    LrgCarWearOutput      *out)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 10.0 + 0.5); i++)
		lrg_car_wear_step (self, in, 0.1, out);
}

/* km at 60 km/h until @part is gone */
static gdouble
find_life (LrgCarWearPart         part,
           const LrgCarWearInput *in)
{
	/* a second is worth 10000 */
	g_autoptr(LrgCarWear) self = new_with (1e4);
	guint                 i;

	for (i = 0; lrg_car_wear_get_condition (self, part, 0) > 0.0 && i < 1000000; i++)
		lrg_car_wear_step (self, in, 0.1, NULL);
	return i * 0.1 * 1e4 / 60.0;
}

static void
test_lives (void)
{
	LrgCarWearInput in = cruising ();
	const gdouble   engine = find_life (LRG_CAR_WEAR_PART_ENGINE, &in);
	const gdouble   plugs = find_life (LRG_CAR_WEAR_PART_PLUGS, &in);
	const gdouble   belt = find_life (LRG_CAR_WEAR_PART_BELT, &in);
	gdouble         cold, dirty;

	in.coolant = 0.0;
	cold = find_life (LRG_CAR_WEAR_PART_ENGINE, &in);
	in.coolant = 90.0;
	in.grinds = 3.0;
	dirty = find_life (LRG_CAR_WEAR_PART_ENGINE, &in);
	g_test_message ("engine %.0f km, always cold %.0f, with old oil %.0f; plugs %.0f, belt %.0f", engine, cold, dirty, plugs, belt);
	g_assert_cmpfloat_with_epsilon (engine / 300000.0, 1.0, 0.02);
	g_assert_cmpfloat_with_epsilon (cold / engine, 0.2, 0.01);
	g_assert_cmpfloat_with_epsilon (dirty / engine, 1.0 / 3.0, 0.01);
	g_assert_cmpfloat_with_epsilon (plugs / 60000.0, 1.0, 0.03);
	g_assert_cmpfloat_with_epsilon (belt / 100000.0, 1.0, 0.03);
}

static void
test_rub (void)
{
	g_autoptr(LrgCarWear) self = new_with (1.0);
	LrgCarWearInput       in = cruising ();
	LrgCarWearOutput      out;
	guint                 i;

	/* 84 kJ in front for each stop from 50 km/h: 50000 of them */
	for (i = 0; lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_PADS, 0) > 0.0; i++)
		g_assert_true (lrg_car_wear_rub (self, LRG_CAR_WEAR_PART_PADS, 0, 84e3, 120.0));
	g_test_message ("pads: %u stops, discs then %.2f", i, lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_DISCS, 0));
	g_assert_cmpfloat_with_epsilon (i / 50000.0, 1.0, 0.01);
	g_assert_cmpfloat_with_epsilon (lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_DISCS, 0), 0.5, 0.01);
	g_assert_cmpfloat (lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_PADS, 1), ==, 1.0);
	lrg_car_wear_read (self, &out);
	g_assert_true (out.warns_brakes);
	g_assert_cmpfloat_with_epsilon (out.brakes[0], 0.4, 1e-9);
	g_assert_cmpfloat (out.brakes[1], ==, 1.0);
	/* steel on iron eats the discs */
	for (i = 0; i < 2500; i++)
		(void) lrg_car_wear_rub (self, LRG_CAR_WEAR_PART_PADS, 0, 84e3, 120.0);
	g_assert_cmpfloat (lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_DISCS, 0), <, 1e-9);
	lrg_car_wear_read (self, &out);
	g_assert_cmpfloat_with_epsilon (out.brakes[0], 0.32, 1e-9);
	lrg_car_wear_repair (self, LRG_CAR_WEAR_PART_PADS, 0);
	lrg_car_wear_repair (self, LRG_CAR_WEAR_PART_DISCS, LRG_CAR_WEAR_AXLES);
	lrg_car_wear_read (self, &out);
	g_assert_cmpfloat (out.brakes[0], ==, 1.0);
	/* hot pads go faster */
	(void) lrg_car_wear_rub (self, LRG_CAR_WEAR_PART_PADS, 2, 1e8, 200.0);
	(void) lrg_car_wear_rub (self, LRG_CAR_WEAR_PART_PADS, 3, 1e8, 600.0);
	g_assert_cmpfloat_with_epsilon ((1.0 - lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_PADS, 3)) / (1.0 - lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_PADS, 2)),
	                                10.0, 1e-6);
	g_assert_false (lrg_car_wear_rub (self, LRG_CAR_WEAR_PART_ENGINE, 0, 1.0, 20.0));
	g_assert_false (lrg_car_wear_rub (self, LRG_CAR_WEAR_PART_PADS, LRG_CAR_WEAR_AXLES, 1.0, 20.0));

	/* 150000 starts of 20 kJ, some way apart */
	for (i = 0; lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_CLUTCH, 0) > 0.0; i++)
	{
		guint k;

		g_assert_true (lrg_car_wear_rub (self, LRG_CAR_WEAR_PART_CLUTCH, 0, 20e3, 0.0));
		for (k = 0; k < 4 && i % 20 == 0; k++)
			lrg_car_wear_step (self, &in, 0.25, NULL);
		if (i % 10 == 0)
		{
			/* the warmth of ten goes away */
			for (k = 0; k < 2400; k++)
				lrg_car_wear_step (self, &in, 0.25, NULL);
		}
		if (i == 300)
			break;
	}
	{
		const gdouble gone = 1.0 - lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_CLUTCH, 0);

		g_test_message ("a clutch: %.0f starts", i / gone);
		g_assert_cmpfloat_with_epsilon (i / gone / 150000.0, 1.0, 0.02);
	}
	/* half a minute of 40 kW burns it */
	for (i = 0; i < 300; i++)
	{
		(void) lrg_car_wear_rub (self, LRG_CAR_WEAR_PART_CLUTCH, 0, 4e3, 0.0);
		lrg_car_wear_step (self, &in, 0.1, &out);
	}
	g_test_message ("slipped for half a minute: %.0f °C, holds %.2f, %.2f left", out.clutch_temperature, out.clutch, lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_CLUTCH, 0));
	g_assert_cmpfloat (out.clutch_temperature, >, 250.0);
	g_assert_cmpfloat (out.clutch, <, 0.9);
	/* it holds again when it is cold, as far as something of it is left */
	go (self, &in, 1800.0, &out);
	g_assert_cmpfloat (out.clutch_temperature, <, 25.0);
	g_assert_cmpfloat (out.clutch, ==, 1.0);
	lrg_car_wear_set_condition (self, LRG_CAR_WEAR_PART_CLUTCH, 0, 0.0);
	lrg_car_wear_read (self, &out);
	g_assert_cmpfloat_with_epsilon (out.clutch, 0.15, 1e-9);
}

static void
test_parts (void)
{
	g_autoptr(LrgCarWear) self = new_with (1.0);
	LrgCarWearInput       in = cruising ();
	LrgCarWearOutput      out;
	guint                 i;

	lrg_car_wear_step (self, &in, 0.1, &out);
	g_assert_cmpfloat_with_epsilon (out.strength, 1.0, 1e-6);
	g_assert_cmpfloat (out.belt, ==, 1.0);
	g_assert_false (out.warns_engine || out.warns_brakes || out.seized);
	lrg_car_wear_set_condition (self, LRG_CAR_WEAR_PART_ENGINE, 0, 0.0);
	lrg_car_wear_read (self, &out);
	g_assert_cmpfloat_with_epsilon (out.strength, 0.65, 1e-9);
	g_assert_cmpfloat (out.worn, ==, 1.0);
	g_assert_true (out.warns_engine);
	lrg_car_wear_repair (self, LRG_CAR_WEAR_PART_ENGINE, 0);
	lrg_car_wear_set_condition (self, LRG_CAR_WEAR_PART_PLUGS, 0, 0.0);
	lrg_car_wear_set_condition (self, LRG_CAR_WEAR_PART_BELT, 0, 0.0);
	lrg_car_wear_read (self, &out);
	g_assert_cmpfloat (out.misfires, ==, 1.0);
	g_assert_cmpfloat_with_epsilon (out.strength, 0.65, 1e-9);
	g_assert_cmpfloat (out.belt, ==, 0.0);
	/* each by its name */
	for (i = 0; i < LRG_CAR_WEAR_PART_LAST; i++)
	{
		const guint axle = i >= LRG_CAR_WEAR_PART_PADS ? 7 : 0;

		lrg_car_wear_set_condition (self, (LrgCarWearPart) i, axle, 0.4);
		g_assert_cmpfloat (lrg_car_wear_get_condition (self, (LrgCarWearPart) i, axle), ==, 0.4);
		lrg_car_wear_repair (self, (LrgCarWearPart) i, axle);
		g_assert_cmpfloat (lrg_car_wear_get_condition (self, (LrgCarWearPart) i, axle), ==, 1.0);
		lrg_car_wear_set_condition (self, (LrgCarWearPart) i, axle, NAN);
	}
	lrg_car_wear_repair (self, LRG_CAR_WEAR_PART_LAST, 0);
	for (i = 0; i < LRG_CAR_WEAR_PART_LAST; i++)
		g_assert_cmpfloat (lrg_car_wear_get_condition (self, (LrgCarWearPart) i, i >= LRG_CAR_WEAR_PART_PADS ? 7 : 0), ==, 1.0);
	/* a game that has no time, and one that has no wear */
	lrg_car_wear_set_speed (self, 0.0);
	go (self, &in, 100.0, &out);
	g_assert_cmpfloat (lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_ENGINE, 0), ==, 1.0);
	lrg_car_wear_set_speed (self, 1e5);
	go (self, &in, 100.0, &out);
	g_assert_cmpfloat (lrg_car_wear_get_condition (self, LRG_CAR_WEAR_PART_ENGINE, 0), <, 0.6);
}

static void
test_tank (void)
{
	g_autoptr(LrgCarWear) self = new_with (1.0);
	LrgCarWearInput       in = cruising ();
	LrgCarWearOutput      out;
	LrgCarLeak            leak;

	in.fuel = 50.0;
	lrg_car_wear_step (self, &in, 0.1, &out);
	g_assert_cmpuint (lrg_car_wear_get_leaks (self, &leak, 1), ==, 0);
	/* 5 mm2 under 0.2 m: 0.6 * 5e-6 * sqrt (2 g 0.2) = 5.9 ml/s */
	lrg_car_wear_set_leak (self, 5e-6);
	lrg_car_wear_step (self, &in, 0.1, &out);
	g_assert_cmpfloat_with_epsilon (out.fuel_leak, 5.94e-3, 2e-5);
	g_assert_cmpuint (lrg_car_wear_get_leaks (self, &leak, 1), ==, 1);
	g_assert_cmpstr (leak.liquid, ==, "petrol");
	g_assert_cmpfloat (leak.rate, ==, out.fuel_leak);
	g_assert_cmpuint (lrg_car_wear_get_leaks (self, NULL, 0), ==, 0);
	in.fuel = 0.0;
	lrg_car_wear_step (self, &in, 0.1, &out);
	g_assert_cmpfloat (out.fuel_leak, ==, 0.0);
	in.fuel = 50.0;
	lrg_car_wear_repair (self, LRG_CAR_WEAR_PART_TANK, 0);
	lrg_car_wear_set_condition (self, LRG_CAR_WEAR_PART_TANK, 0, 0.0);
	lrg_car_wear_step (self, &in, 0.1, &out);
	g_assert_cmpfloat (out.fuel_leak, >, 0.02);
}

static void
test_drowned (void)
{
	LrgCarWearInput  in = cruising ();
	LrgCarWearOutput out;
	guint            i;

	{
		/* slowly into it: it stops, and lives when it is dried */
		g_autoptr(LrgCarWear) self = new_with (1.0);

		in.rpm = 1000.0;
		in.under_water = -0.05;
		go (self, &in, 5.0, &out);
		g_assert_cmpfloat (out.water, ==, 0.0);
		in.under_water = 0.05;
		lrg_car_wear_step (self, &in, 0.02, &out);
		g_assert_cmpfloat (out.strength, ==, 0.0);
		g_assert_false (out.seized);
		g_assert_true (out.warns_engine);
		/* in the water nothing helps; out of it the starter pumps it dry */
		in.rpm = 250.0;
		go (self, &in, 30.0, &out);
		g_assert_cmpfloat (out.water, ==, 1.0);
		in.under_water = -1.0;
		go (self, &in, 10.0, &out);
		g_assert_cmpfloat (out.strength, ==, 0.0);
		go (self, &in, 4.0, &out);
		g_assert_cmpfloat (out.strength, >, 0.5);
		g_assert_cmpfloat (out.misfires, >, 0.0);
		go (self, &in, 3.0, &out);
		g_assert_cmpfloat (out.water, ==, 0.0);
		g_assert_cmpfloat (out.strength, >, 0.99);
	}
	{
		/* fast into it: a rod is bent, and drying it does not help */
		g_autoptr(LrgCarWear) self = new_with (1.0);

		in.rpm = 3000.0;
		in.under_water = 0.01;
		lrg_car_wear_step (self, &in, 0.02, &out);
		g_assert_true (out.seized);
		lrg_car_wear_dry (self);
		in.under_water = -1.0;
		lrg_car_wear_step (self, &in, 0.02, &out);
		g_assert_true (out.seized);
		g_assert_cmpfloat (out.water, ==, 0.0);
		g_assert_cmpfloat (out.strength, ==, 0.0);
		lrg_car_wear_repair (self, LRG_CAR_WEAR_PART_ENGINE, 0);
		lrg_car_wear_read (self, &out);
		g_assert_false (out.seized);
	}
	{
		/* one that stands in a flood fills by and by, and dries in an hour */
		g_autoptr(LrgCarWear) self = new_with (1.0);

		in.rpm = 0.0;
		in.under_water = 1.0;
		for (i = 0; i < 600 && (i == 0 || out.water < 1.0); i++)
			go (self, &in, 1.0, &out);
		g_assert_cmpuint (i, >, 50);
		g_assert_cmpuint (i, <, 70);
		in.under_water = -1.0;
		go (self, &in, 3601.0, &out);
		g_assert_cmpfloat (out.water, ==, 0.0);
	}
}

static void
test_wild (void)
{
	g_autoptr(LrgCarWear) self = new_with (1e3);
	g_autoptr(GRand)      dice = g_rand_new_with_seed (12);
	LrgCarWearOutput      out;
	guint                 i, k;

	for (i = 0; i < 40000; i++)
	{
		LrgCarWearInput in;

		in.rpm = i % 83 == 0 ? NAN : g_rand_double_range (dice, -500.0, 9000.0);
		in.load = g_rand_double_range (dice, -1.0, 2.0);
		in.coolant = g_rand_double_range (dice, -60.0, 400.0);
		in.grinds = i % 79 == 0 ? NAN : g_rand_double_range (dice, -3.0, 50.0);
		in.outside = g_rand_double_range (dice, -60.0, 60.0);
		in.under_water = i % 200 < 190 ? -1.0 : g_rand_double_range (dice, -1.0, 1.0);
		in.fuel = g_rand_double_range (dice, -5.0, 60.0);
		if (i % 300 == 0)
			lrg_car_wear_repair (self, LRG_CAR_WEAR_PART_LAST, 0);
		if (i % 170 == 0)
			lrg_car_wear_set_leak (self, g_rand_double_range (dice, -1.0, 1.0));
		(void) lrg_car_wear_rub (self, i % 2 == 0 ? LRG_CAR_WEAR_PART_CLUTCH : LRG_CAR_WEAR_PART_PADS, i % 8, i % 61 == 0 ? INFINITY : g_rand_double_range (dice, -1e3, 1e5),
		                         g_rand_double_range (dice, -50.0, 900.0));
		lrg_car_wear_step (self, &in, g_rand_double_range (dice, 0.0, 0.3), &out);
		g_assert_true (out.strength >= 0.0 && out.strength <= 1.0 && out.clutch >= 0.0 && out.clutch <= 1.0 && out.worn >= 0.0 && out.worn <= 1.0);
		g_assert_true (isfinite (out.clutch_temperature) && out.clutch_temperature <= 1000.0 && out.fuel_leak >= 0.0 && isfinite (out.fuel_leak));
		for (k = 0; k < LRG_CAR_WEAR_AXLES; k++)
			g_assert_true (out.brakes[k] >= 0.3 && out.brakes[k] <= 1.0);
	}
	lrg_car_wear_step (self, &(LrgCarWearInput) { 0 }, NAN, NULL);
}

static void
test_spec (void)
{
	LrgCarWearSpec    good, bad;
	LrgCombustionSpec engine;
	guint             i;

	lrg_combustion_spec_init (&engine, LRG_COMBUSTION_KIND_DIESEL);
	lrg_car_wear_spec_init (&good, &engine, 1800.0);
	g_assert_true (good.diesel);
	g_assert_true (lrg_car_wear_spec_check (&good, NULL));
	for (i = 0; i < 4; i++)
	{
		g_autoptr(GError) error = NULL;

		bad = good;
		switch (i)
		{
		case 0: bad.speed = -1.0; break;
		case 1: bad.pads = 0.0; break;
		case 2: bad.intake = NAN; break;
		default: bad.tank_place[0] = 1e9; break;
		}
		g_assert_null (lrg_car_wear_new (&bad, &error));
		g_assert_error (error, LRG_CAR_WEAR_ERROR, LRG_CAR_WEAR_ERROR_VALUE);
	}
	{
		g_autoptr(LrgCarWear) self = lrg_car_wear_new (&good, NULL);
		LrgCarWearInput       in = cruising ();
		LrgCarWearSpec        is;
		LrgCarLeak            leak;

		lrg_car_wear_get_spec (self, &is);
		g_assert_cmpfloat (is.pads, ==, good.pads);
		lrg_car_wear_set_leak (self, 1e-6);
		lrg_car_wear_step (self, &in, 0.1, NULL);
		g_assert_cmpuint (lrg_car_wear_get_leaks (self, &leak, 1), ==, 1);
		g_assert_cmpstr (leak.liquid, ==, "diesel");
	}
	g_assert_nonnull (g_type_class_ref (LRG_TYPE_CAR_WEAR_PART));
}

static void
go_on (gpointer is)
{
	LrgCarWearInput in = cruising ();

	(void) lrg_car_wear_rub (is, LRG_CAR_WEAR_PART_CLUTCH, 0, 3e4, 0.0);
	(void) lrg_car_wear_rub (is, LRG_CAR_WEAR_PART_PADS, 1, 3e5, 400.0);
	go (is, &in, 1.0, NULL);
}

static void
test_state (void)
{
	g_autoptr(LrgCarWear) self = new_with (50.0);
	guint                 i;

	lrg_car_wear_set_leak (self, 1e-6);
	for (i = 0; i < 20; i++)
		test_state_goes_on (self, go_on);
	test_state_damaged (self, go_on, 483);
	{
		g_autoptr(GBytes)  state = test_state_of (self);
		g_autofree guint8 *data = g_memdup2 (g_bytes_get_data (state, NULL), g_bytes_get_size (state));
		g_autoptr(GBytes)  bad = NULL;
		g_autoptr(GError)  error = NULL;

		data[0] ^= 0x40;
		bad = g_bytes_new (data, g_bytes_get_size (state));
		g_assert_false (test_put_state (self, bad, &error));
		g_assert_error (error, LRG_CAR_WEAR_ERROR, LRG_CAR_WEAR_ERROR_STATE);
	}
}

/* ==========================================================================
 * In a car
 * ========================================================================== */

static LrgCarWear *
get_wear (TestCar *car)
{
	return (LrgCarWear *) lrg_motor_vehicle_component_get_system (car->is, LRG_VEHICLE_SYSTEM_WEAR);
}

/* m from 90 km/h or so to a stand */
static gdouble
stop (TestCar *car,
      gdouble *front,
      gdouble *all)
{
	LrgCarReading now;
	gdouble       way = 0.0, from;

	g_object_set (car->is, "throttle", 1.0f, "brake", 0.0f, NULL);
	do
	{
		test_car_play (car, 1);
		test_car_read (car, &now);
	}
	while (now.motor.speed < 25.0);
	from = now.motor.speed;
	g_object_set (car->is, "throttle", 0.0f, "brake", 1.0f, NULL);
	while (now.motor.speed > 0.5)
	{
		test_car_play (car, 1);
		test_car_read (car, &now);
		way += now.motor.speed / 60.0;
		if (front != NULL)
			*front += lrg_motor_vehicle_get_brake_work (car->vehicle, 0);
		if (all != NULL)
			*all += lrg_motor_vehicle_get_brake_work (car->vehicle, 0) + lrg_motor_vehicle_get_brake_work (car->vehicle, 1);
	}
	return way * 625.0 / (from * from);
}

static void
test_brakes (void)
{
	TestCar       car;
	LrgCarReading now;
	gdouble       good, bad, off, again, front = 0.0, work = 0.0;

	test_car_open (&car, NULL, NULL);
	off = stop (&car, NULL, NULL);
	test_car_close (&car);
	test_car_open (&car, NULL, "mechanical-wear");
	good = stop (&car, &front, &work);
	/* what the brakes made warm is what the car had: 1200 kg at 90 km/h have 375 kJ */
	g_test_message ("the brakes took %.0f kJ, %.0f in front", work / 1e3, front / 1e3);
	g_assert_cmpfloat (work, >, 200e3);
	g_assert_cmpfloat (work, <, 400e3);
	g_assert_cmpfloat_with_epsilon (1.0 - lrg_car_wear_get_condition (get_wear (&car), LRG_CAR_WEAR_PART_PADS, 0),
	                                front / (4.2e9 * 1200.0 / 1300.0), 1e-7);
	/* pads that are gone */
	lrg_car_wear_set_condition (get_wear (&car), LRG_CAR_WEAR_PART_PADS, 0, 0.0);
	lrg_car_wear_set_condition (get_wear (&car), LRG_CAR_WEAR_PART_PADS, 1, 0.0);
	bad = stop (&car, NULL, NULL);
	test_car_read (&car, &now);
	g_test_message ("from 90 km/h: %.1f m, new pads %.1f, none %.1f", off, good, bad);
	g_assert_true ((now.warnings & LRG_CAR_WARNING_BRAKES) != 0);
	g_assert_cmpfloat_with_epsilon (good / off, 1.0, 0.04);
	g_assert_cmpfloat (bad, >, 1.3 * good);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car.entity)), LRG_VEHICLE_SYSTEM_WEAR, LRG_SUBSTANCE_SWITCH_OFF);
	again = stop (&car, NULL, NULL);
	g_assert_cmpfloat_with_epsilon (again / good, 1.0, 0.1);
	test_car_close (&car);
}

static void
test_clutch (void)
{
	/* one that pulls away with a clutch and not with a converter */
	static const gchar text[] =
		"mass: 1200\ncenter: [0.2, 0.5, 0]\ntank: 45\ngearbox: {kind: dual-clutch}\nwear: {speed: 100}\n"
		"axles:\n  - {along: 1.3, driven: true, steer: 0.6}\n  - {along: -1.3}\n";
	gdouble      way[2];
	guint        i;

	for (i = 0; i < 2; i++)
	{
		TestCar       car;
		LrgCarReading now;
		gdouble       slipped = 0.0;
		guint         k;

		g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (text, -1, NULL, NULL);

		g_assert_nonnull (def);
		test_car_open (&car, NULL, "mechanical-wear");
		lrg_motor_vehicle_component_set_def (car.is, def);
		test_car_play (&car, 1);
		car.vehicle = lrg_motor_vehicle_component_get_vehicle (car.is);
		if (i == 1)
			lrg_car_wear_set_condition (get_wear (&car), LRG_CAR_WEAR_PART_CLUTCH, 0, 0.02);
		g_object_set (car.is, "throttle", 1.0f, NULL);
		for (k = 0; k < 600; k++)
		{
			test_car_play (&car, 1);
			slipped += lrg_motor_vehicle_get_clutch_work (car.vehicle);
		}
		test_car_read (&car, &now);
		way[i] = now.motor.speed;
		g_test_message ("%s: %.1f m/s after 10 s, the clutch took %.0f kJ, %.4f left, rpm %.0f", i == 0 ? "new clutch" : "worn", now.motor.speed,
		                slipped / 1e3, lrg_car_wear_get_condition (get_wear (&car), LRG_CAR_WEAR_PART_CLUTCH, 0), now.motor.rpm);
		test_car_close (&car);
	}
	g_assert_cmpfloat (way[1], <, way[0]);
}

static void
test_engine (void)
{
	TestCar       car;
	LrgCarReading now;

	test_car_open (&car, "wear: {intake: 0.9, begin: {engine: 0.2, plugs: 0.1, tank: 0.2}}\n", "mechanical-wear, fuel, oil, cooling");
	test_car_play (&car, 60);
	test_car_read (&car, &now);
	g_assert_true (now.motor.running);
	g_assert_true ((now.warnings & LRG_CAR_WARNING_ENGINE) != 0);
	g_assert_cmpfloat (lrg_combustion_get_strength (lrg_motor_vehicle_get_engine (car.vehicle), LRG_COMBUSTION_FACTOR_WEAR), <, 0.7);
	{
		const gdouble was = now.motor.fuel;

		test_car_play (&car, 600);
		test_car_read (&car, &now);
		g_test_message ("a holed tank lost %.3f l in 10 s", was - now.motor.fuel);
		g_assert_cmpfloat (was - now.motor.fuel, >, 0.1);
	}
	/* a torn belt: the lamp, and the pump stands */
	lrg_car_wear_set_condition (get_wear (&car), LRG_CAR_WEAR_PART_BELT, 0, 0.0);
	test_car_play (&car, 3);
	test_car_read (&car, &now);
	g_assert_true ((now.warnings & LRG_CAR_WARNING_BATTERY) != 0);
	{
		LrgCoolingOutput cools;

		lrg_cooling_read ((LrgCooling *) lrg_motor_vehicle_component_get_system (car.is, LRG_VEHICLE_SYSTEM_COOLING), &cools);
		g_assert_cmpfloat (cools.flow, ==, 0.0);
	}
	test_car_close (&car);
}

/* Into a ford: with the intake above it the car goes on, and lower it stops. */
static void
test_ford (void)
{
	const gdouble intake[] = { 1.2, 0.5 };
	guint         i;

	for (i = 0; i < 2; i++)
	{
		g_autofree gchar *part = g_strdup_printf ("wear: {intake: %g}\n", intake[i]);
		TestCar           car;
		LrgCarReading     now;
		LrgCarWearOutput  is;
		LrgEntity3D      *lake = lrg_entity3d_new ();
		LrgEntity3D      *floats = lrg_entity3d_new ();
		LrgComponent     *water;
		LrgComponent     *liquid;

		test_car_open (&car, part, "mechanical-wear");
		/* still, 0.65 m deep, all around the car */
		water = g_object_new (LRG_TYPE_WATER_COMPONENT, NULL);
		lrg_water_body_set_wave_count (lrg_water_component_get_body (LRG_WATER_COMPONENT (water)), 0);
		lrg_water_component_rebuild (LRG_WATER_COMPONENT (water));
		liquid = g_object_new (LRG_TYPE_LIQUID_COMPONENT, "water-depth", 0.65f, NULL);
		lrg_entity3d_set_position_xyz (lake, 0.0f, 0.65f, 0.0f);
		lrg_entity3d_add_component (lake, water);
		lrg_entity3d_add_component (floats, liquid);
		lrg_world3d_add_entity (car.world, lake);
		lrg_world3d_add_entity (car.world, floats);
		test_car_play (&car, 120);
		test_car_read (&car, &now);
		lrg_car_wear_read (get_wear (&car), &is);
		g_test_message ("intake at %g m in 0.65 m of water: %s, water %.2f", intake[i], now.motor.running ? "runs" : "stands", is.water);
		g_assert_true (now.motor.running == (i == 0));
		g_assert_true ((is.water > 0.5) == (i == 1));
		test_car_close (&car);
		g_object_unref (lake);
		g_object_unref (floats);
		g_object_unref (water);
		g_object_unref (liquid);
	}
}

static void
test_file (void)
{
	static const struct
	{
		const gchar *part;
		const gchar *at;
	} wrong[] = {
		{ "wear: 1", "/wear" }, { "wear: {tires: 4}", "/wear/tires" }, { "wear: {speed: -2}", "/wear/speed" }, { "wear: {begin: 0.5}", "/wear/begin" },
		{ "wear: {begin: {roof: 0.5}}", "/wear/begin/roof" }, { "wear: {begin: {pads: 7}}", "/wear/begin/pads" }, { "wear: {tank_at: 3}", "/wear/tank_at" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autofree gchar             *text = g_strdup_printf ("mass: 900\ncenter: [0, 0.5, 0]\n%s\naxles: [{along: 1, driven: true}, {along: -1}]\n", wrong[i].part);
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgMotorVehicleDef) def = lrg_motor_vehicle_def_new_from_data (text, -1, NULL, &error);

		g_assert_null (def);
		g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_FILE);
		g_assert_nonnull (strstr (error->message, wrong[i].at));
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	g_test_add_func ("/car-wear/lives", test_lives);
	g_test_add_func ("/car-wear/rub", test_rub);
	g_test_add_func ("/car-wear/parts", test_parts);
	g_test_add_func ("/car-wear/tank", test_tank);
	g_test_add_func ("/car-wear/drowned", test_drowned);
	g_test_add_func ("/car-wear/wild", test_wild);
	g_test_add_func ("/car-wear/spec", test_spec);
	g_test_add_func ("/car-wear/state", test_state);
	g_test_add_func ("/car-wear/brakes", test_brakes);
	g_test_add_func ("/car-wear/clutch", test_clutch);
	g_test_add_func ("/car-wear/engine", test_engine);
	g_test_add_func ("/car-wear/ford", test_ford);
	g_test_add_func ("/car-wear/file", test_file);
	return g_test_run ();
}
