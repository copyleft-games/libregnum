/* test-car-oil.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLubrication beside data sheets of oils and what gauges of common cars show.
 */

#include "lrg-test-car.h"
#include "lrg-test-stateful.h"

static LrgLubrication *
new_at (gdouble temperature)
{
	g_autoptr(GError)  error = NULL;
	LrgLubricationSpec spec;
	LrgLubrication    *self;

	lrg_lubrication_spec_init (&spec, NULL);
	self = lrg_lubrication_new (&spec, temperature, &error);
	g_assert_no_error (error);
	return self;
}

static void
go (LrgLubrication            *self,
    const LrgLubricationInput *in,
    gdouble                    seconds,
    LrgLubricationOutput      *out)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 20.0 + 0.5); i++)
		lrg_lubrication_step (self, in, 0.05, out);
}

/* The friction of a 2.0 l: some 100 kPa and more at speed. */
static LrgLubricationInput
turning (gdouble rpm,
         gdouble coolant)
{
	LrgLubricationInput in = { 0 };

	in.friction = 2e-3 * (100e3 + 20.0 * rpm) * rpm / 120.0;
	in.rpm = rpm;
	in.coolant = coolant;
	in.outside = 20.0;
	in.fuel = 0.41 / 3600.0 * rpm / 750.0;
	return in;
}

static void
test_viscosity (void)
{
	LrgLubricationSpec spec;
	gdouble            last = 1e9;
	gint               t;

	lrg_lubrication_spec_init (&spec, NULL);
	/* its two points, and between them and below about what is measured of such oils: some 14 at
	 * 90 °C, 23 at 70, 160 at 20 */
	g_assert_cmpfloat_with_epsilon (lrg_lubrication_spec_get_viscosity (&spec, 40.0), 61.7, 1e-6);
	g_assert_cmpfloat_with_epsilon (lrg_lubrication_spec_get_viscosity (&spec, 100.0), 11.0, 1e-6);
	g_test_message ("5W-30: %.1f mm2/s at 90 °C, %.1f at 70, %.0f at 20, %.0f at 0, %.0f at -30", lrg_lubrication_spec_get_viscosity (&spec, 90.0),
	                lrg_lubrication_spec_get_viscosity (&spec, 70.0), lrg_lubrication_spec_get_viscosity (&spec, 20.0), lrg_lubrication_spec_get_viscosity (&spec, 0.0),
	                lrg_lubrication_spec_get_viscosity (&spec, -30.0));
	g_assert_cmpfloat_with_epsilon (lrg_lubrication_spec_get_viscosity (&spec, 90.0) / 14.0, 1.0, 0.1);
	g_assert_cmpfloat_with_epsilon (lrg_lubrication_spec_get_viscosity (&spec, 70.0) / 23.0, 1.0, 0.12);
	g_assert_cmpfloat_with_epsilon (lrg_lubrication_spec_get_viscosity (&spec, 20.0) / 160.0, 1.0, 0.15);
	for (t = -80; t <= 450; t += 5)
	{
		const gdouble is = lrg_lubrication_spec_get_viscosity (&spec, t);

		g_assert_true (is > 0.0 && is <= last);
		last = is;
	}
	/* a thicker grade is thicker */
	g_assert_true (lrg_lubrication_spec_set_grade (&spec, "20w-50"));
	g_assert_cmpfloat (lrg_lubrication_spec_get_viscosity (&spec, 100.0), >, 18.0);
	g_assert_false (lrg_lubrication_spec_set_grade (&spec, "lard"));
	g_assert_true (isfinite (lrg_lubrication_spec_get_viscosity (&spec, NAN)));
}

static void
test_pressure (void)
{
	static const struct
	{
		gdouble rpm, at, least, most;
	} gauge[] = {
		/* hot: a bar or so at idle, 3 to 4.5 bar at 3000; cold: on the valve at any speed */
		{ 750.0, 100.0, 70.0, 150.0 }, { 3000.0, 100.0, 300.0, 460.0 }, { 750.0, 20.0, 400.0, 460.0 }, { 3000.0, 0.0, 420.0, 460.0 }, { 750.0, 130.0, 40.0, 80.0 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (gauge); i++)
	{
		g_autoptr(LrgLubrication) self = new_at (gauge[i].at);
		LrgLubricationInput       in = turning (gauge[i].rpm, gauge[i].at);
		LrgLubricationOutput      out;

		go (self, &in, 5.0, &out);
		g_test_message ("%g rpm at %g °C: %.0f kPa", gauge[i].rpm, gauge[i].at, out.pressure);
		g_assert_cmpfloat (out.pressure, >, gauge[i].least);
		g_assert_cmpfloat (out.pressure, <, gauge[i].most);
		g_assert_false (out.warns);
		g_assert_cmpfloat (lrg_lubrication_get_condition (self, LRG_LUBRICATION_PART_BEARINGS), >, 0.999);
	}
	{
		/* it takes a moment to come, longer in frost, and then the lamp goes out */
		g_autoptr(LrgLubrication) warm = new_at (90.0);
		g_autoptr(LrgLubrication) cold = new_at (-20.0);
		LrgLubricationInput       in = turning (900.0, 90.0);
		LrgLubricationOutput      out;
		guint                     n[2] = { 0, 0 };

		lrg_lubrication_step (warm, &in, 0.01, &out);
		g_assert_true (out.warns);
		for (; out.warns; n[0]++)
			lrg_lubrication_step (warm, &in, 0.01, &out);
		in.coolant = -20.0;
		do
			lrg_lubrication_step (cold, &in, 0.01, &out);
		while (n[1]++, out.warns);
		g_test_message ("the lamp goes out after %.2f s warm, %.2f s at -20 °C", n[0] * 0.01, n[1] * 0.01);
		g_assert_cmpuint (n[0], <, 100);
		g_assert_cmpuint (n[1], <, 300);
		lrg_lubrication_settle (warm, 3000.0);
		lrg_lubrication_read (warm, &out);
		g_assert_cmpfloat (out.pressure, >, 400.0);
	}
}

/* On a motorway it is a little warmer than the coolant; at full speed much more so. */
static void
test_warmth (void)
{
	g_autoptr(LrgLubrication) self = new_at (20.0);
	LrgLubricationInput       in = turning (3000.0, 90.0);
	LrgLubricationOutput      out;

	in.air_speed = 33.0;
	go (self, &in, 1800.0, &out);
	g_test_message ("3000 rpm: %.1f °C", out.temperature);
	g_assert_cmpfloat (out.temperature, >, 85.0);
	g_assert_cmpfloat (out.temperature, <, 105.0);
	in = turning (6000.0, 100.0);
	in.air_speed = 50.0;
	go (self, &in, 1800.0, &out);
	g_test_message ("6000 rpm: %.1f °C", out.temperature);
	g_assert_cmpfloat (out.temperature, >, 105.0);
	g_assert_cmpfloat (out.temperature, <, 145.0);
	/* and by the balance of its heat: what comes in goes to coolant and air */
	{
		LrgLubricationSpec spec;
		gdouble            in_all, out_all;

		lrg_lubrication_get_spec (self, &spec);
		in_all = spec.friction_share * in.friction;
		out_all = spec.coolant_conductance * (out.temperature - in.coolant) + spec.loss * (1.0 + 0.15 * in.air_speed) * (out.temperature - in.outside);
		g_assert_cmpfloat_with_epsilon (in_all / out_all, 1.0, 1e-3);
	}
}

/* A hole in the sump: the lamp, then a minute or two, then silence. */
static void
test_dry (void)
{
	g_autoptr(LrgLubrication) self = new_at (95.0);
	LrgLubricationInput       in = turning (3000.0, 90.0);
	LrgLubricationOutput      out;
	LrgCarLeak                leaks[2];
	gdouble                   lamp = -1.0, seized = -1.0, sum = 0.0, was;
	guint                     i;

	go (self, &in, 5.0, &out);
	g_assert_cmpuint (lrg_lubrication_get_leaks (self, leaks, 2), ==, 0);
	g_assert_false (lrg_lubrication_set_leak (self, LRG_LUBRICATION_PART_PUMP, 1e-6));
	/* a drain plug that is lost: 14 mm are 1.5 cm2, and it is empty in half a minute */
	g_assert_true (lrg_lubrication_set_leak (self, LRG_LUBRICATION_PART_SUMP, 1.5e-4));
	lrg_lubrication_step (self, &in, 0.05, &out);
	/* 0.6 sqrt (2 g 0.12 m) by 1.5 cm2 is 0.138 l/s */
	g_assert_cmpfloat_with_epsilon (out.leaks, 0.138, 0.004);
	g_assert_cmpuint (lrg_lubrication_get_leaks (self, leaks, 2), ==, 1);
	g_assert_cmpstr (leaks[0].liquid, ==, "engine-oil");
	g_assert_cmpfloat_with_epsilon (leaks[0].rate, out.leaks, 1e-12);
	was = out.level;
	for (i = 0; i < 20000 && seized < 0.0; i++)
	{
		lrg_lubrication_step (self, &in, 0.05, &out);
		sum += out.leaks * 0.05 + out.burns / 0.82 * 0.05;
		if (out.warns && lamp < 0.0)
			lamp = i * 0.05;
		if (out.seized)
			seized = i * 0.05;
	}
	g_test_message ("lamp after %.0f s, seized after %.0f s", lamp, seized);
	g_assert_cmpfloat (lamp, >, 10.0);
	g_assert_cmpfloat (lamp, <, 60.0);
	g_assert_cmpfloat (seized, >, lamp + 60.0);
	g_assert_cmpfloat (seized, <, lamp + 300.0);
	g_assert_cmpfloat (out.strength, ==, 0.0);
	{
		LrgLubricationSpec spec;

		lrg_lubrication_get_spec (self, &spec);
		g_assert_cmpfloat_with_epsilon ((was - out.level) * spec.volume, sum, 1e-6);
	}
	/* oil alone does not help any more */
	lrg_lubrication_change (self);
	lrg_lubrication_step (self, &in, 0.05, &out);
	g_assert_true (out.seized);
	lrg_lubrication_repair (self, LRG_LUBRICATION_PART_LAST);
	go (self, &in, 5.0, &out);
	g_assert_false (out.seized);
	g_assert_cmpfloat (out.strength, ==, 1.0);
	g_assert_cmpfloat (out.pressure, >, 300.0);
	g_assert_cmpfloat_with_epsilon (out.level, 1.0, 3e-3);

	/* at idle a dry one lasts half an hour */
	(void) lrg_lubrication_fill (self, -100.0);
	in = turning (750.0, 90.0);
	for (i = 0, seized = -1.0; i < 80000 && seized < 0.0; i++)
	{
		lrg_lubrication_step (self, &in, 0.05, &out);
		if (out.seized)
			seized = i * 0.05;
	}
	g_test_message ("dry at idle: %.0f min", seized / 60.0);
	g_assert_cmpfloat (seized, >, 900.0);
	g_assert_cmpfloat (seized, <, 2700.0);
}

static void
test_parts (void)
{
	g_autoptr(LrgLubrication) self = new_at (95.0);
	LrgLubricationInput       in = turning (3000.0, 90.0);
	LrgLubricationOutput      out, other;
	LrgCarLeak                leaks[2];
	gdouble                   was;
	guint                     i;

	/* a filter that is loose sprays with the pump and drips without it */
	go (self, &in, 5.0, &out);
	lrg_lubrication_set_condition (self, LRG_LUBRICATION_PART_FILTER, 0.0);
	lrg_lubrication_step (self, &in, 0.05, &out);
	g_assert_cmpuint (lrg_lubrication_get_leaks (self, leaks, 2), ==, 1);
	g_test_message ("filter: %.0f ml/s", out.leaks * 1e3);
	g_assert_cmpfloat (out.leaks, >, 0.2);
	in.rpm = 0.0;
	go (self, &in, 10.0, &other);
	g_assert_cmpfloat (other.leaks, <, 0.01 * out.leaks);
	g_assert_true (other.warns);
	g_assert_cmpfloat (lrg_lubrication_get_condition (self, LRG_LUBRICATION_PART_BEARINGS), >, 0.999);
	lrg_lubrication_change (self);
	g_assert_cmpfloat (lrg_lubrication_get_condition (self, LRG_LUBRICATION_PART_FILTER), ==, 1.0);
	g_assert_cmpuint (lrg_lubrication_get_leaks (self, NULL, 0), ==, 0);
	/* a pump that is worn, and bearings */
	in = turning (2000.0, 90.0);
	go (self, &in, 10.0, &out);
	lrg_lubrication_set_condition (self, LRG_LUBRICATION_PART_PUMP, 0.5);
	go (self, &in, 10.0, &other);
	g_assert_cmpfloat_with_epsilon (other.pressure / out.pressure, 0.5, 0.02);
	lrg_lubrication_repair (self, LRG_LUBRICATION_PART_PUMP);
	lrg_lubrication_set_condition (self, LRG_LUBRICATION_PART_BEARINGS, 0.25);
	go (self, &in, 10.0, &other);
	g_assert_cmpfloat (other.pressure, <, 0.6 * out.pressure);
	g_assert_cmpfloat_with_epsilon (other.strength, 0.75, 1e-2);
	lrg_lubrication_repair (self, LRG_LUBRICATION_PART_BEARINGS);

	/* low on oil it sucks air in a bend, and not on a straight */
	(void) lrg_lubrication_fill (self, -0.5 * 4.2);
	go (self, &in, 5.0, &out);
	in.aside = 9.0;
	go (self, &in, 5.0, &other);
	g_test_message ("half full: %.0f kPa, in a bend of 0.9 g %.0f", out.pressure, other.pressure);
	g_assert_cmpfloat (out.pressure, >, 200.0);
	g_assert_cmpfloat (other.pressure, <, 0.6 * out.pressure);
	g_assert_cmpfloat (other.grinds, >=, out.grinds);
	in.aside = 0.0;

	/* what is old wears an engine faster and lasts one life */
	lrg_lubrication_change (self);
	lrg_lubrication_set_quality (self, 0.0);
	go (self, &in, 5.0, &out);
	g_assert_cmpfloat_with_epsilon (out.grinds, 3.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_lubrication_fill (self, -2.1), -2.1, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_lubrication_fill (self, 2.1), 2.1, 1e-3);
	lrg_lubrication_read (self, &out);
	g_assert_cmpfloat_with_epsilon (out.quality, 0.5, 1e-2);
	g_assert_cmpfloat (lrg_lubrication_fill (self, 50.0), <, 0.5);

	/* a worn engine burns it: some litres in 1000 km at 6 l of petrol for 100, 45 kg */
	lrg_lubrication_change (self);
	in.fuel = 1e-3;
	lrg_lubrication_step (self, &in, 0.05, &out);
	g_test_message ("new: %.3f l of oil in 1000 km", out.burns / in.fuel * 45.0 / 0.82);
	g_assert_cmpfloat (out.burns / in.fuel * 45.0 / 0.82, <, 0.1);
	in.worn = 1.0;
	lrg_lubrication_step (self, &in, 0.05, &out);
	g_test_message ("worn out: %.2f l", out.burns / in.fuel * 45.0 / 0.82);
	g_assert_cmpfloat (out.burns / in.fuel * 45.0 / 0.82, >, 1.0);

	for (i = 0; i < LRG_LUBRICATION_PART_LAST; i++)
	{
		lrg_lubrication_set_condition (self, (LrgLubricationPart) i, 0.3);
		g_assert_cmpfloat (lrg_lubrication_get_condition (self, (LrgLubricationPart) i), ==, 0.3);
		lrg_lubrication_repair (self, (LrgLubricationPart) i);
		g_assert_cmpfloat (lrg_lubrication_get_condition (self, (LrgLubricationPart) i), ==, 1.0);
	}
	/* oil that has a life of turns: a hundredth of it takes a hundredth */
	was = 3.3e7 / 100.0 / (2000.0 / 60.0);
	lrg_lubrication_change (self);
	for (i = 0; i < (guint) (was / 0.25); i++)
		lrg_lubrication_step (self, &in, 0.25, &out);
	g_assert_cmpfloat_with_epsilon (out.quality, 0.99, 1e-4);
}

static void
test_wild (void)
{
	const gdouble             each[] = { 1.0 / 240.0, 1.0 / 60.0, 0.1 };
	g_autoptr(LrgLubrication) self = new_at (20.0);
	g_autoptr(GRand)          dice = g_rand_new_with_seed (11);
	LrgLubricationOutput      out, still;
	gdouble                   is[3];
	guint                     i, k;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgLubrication) by = new_at (0.0);
		LrgLubricationInput       in = turning (2500.0, 90.0);

		for (k = 0; k < (guint) (60.0 / each[i] + 0.5); k++)
			lrg_lubrication_step (by, &in, each[i], &out);
		is[i] = out.temperature;
	}
	g_assert_cmpfloat_with_epsilon (is[1], is[0], 0.1);
	g_assert_cmpfloat_with_epsilon (is[2], is[0], 0.3);
	for (i = 0; i < 40000; i++)
	{
		LrgLubricationInput in;

		in.friction = g_rand_double_range (dice, -100.0, 5e4);
		in.rpm = i % 89 == 0 ? NAN : g_rand_double_range (dice, -100.0, 9000.0);
		in.coolant = g_rand_double_range (dice, -60.0, 200.0);
		in.outside = g_rand_double_range (dice, -60.0, 60.0);
		in.air_speed = g_rand_double_range (dice, -90.0, 90.0);
		in.fuel = g_rand_double_range (dice, -0.01, 0.02);
		in.worn = g_rand_double_range (dice, -0.5, 1.5);
		in.aside = i % 71 == 0 ? INFINITY : g_rand_double_range (dice, -20.0, 20.0);
		if (i % 400 == 0)
			lrg_lubrication_set_condition (self, (LrgLubricationPart) g_rand_int_range (dice, 0, LRG_LUBRICATION_PART_LAST), g_rand_double (dice));
		if (i % 1100 == 0)
			lrg_lubrication_repair (self, LRG_LUBRICATION_PART_LAST);
		if (i % 600 == 0)
			(void) lrg_lubrication_fill (self, g_rand_double_range (dice, -5.0, 5.0));
		lrg_lubrication_step (self, &in, g_rand_double_range (dice, 0.0, 0.3), &out);
		g_assert_true (isfinite (out.temperature) && isfinite (out.pressure) && isfinite (out.viscosity));
		g_assert_true (out.pressure >= 0.0 && out.pressure <= 451.0 && out.level >= 0.0 && out.level <= 1.1001);
		g_assert_true (out.strength >= 0.0 && out.strength <= 1.0 && out.grinds >= 1.0 && out.quality >= 0.0);
	}
	lrg_lubrication_step (self, &(LrgLubricationInput) { 0 }, 0.0, &still);
	g_assert_true (memcmp (&out, &still, sizeof out) == 0);
	lrg_lubrication_step (self, &(LrgLubricationInput) { 0 }, 0.1, NULL);
}

static void
test_spec (void)
{
	LrgLubricationSpec good, bad;
	LrgCombustionSpec  engine;
	guint              i;

	lrg_combustion_spec_init (&engine, LRG_COMBUSTION_KIND_DIESEL);
	engine.displacement = 12.0;
	lrg_lubrication_spec_init (&good, &engine);
	g_assert_cmpfloat_with_epsilon (good.volume, 33.0, 1e-9);
	g_assert_true (lrg_lubrication_spec_check (&good, NULL));
	for (i = 0; i < 5; i++)
	{
		g_autoptr(GError) error = NULL;

		bad = good;
		switch (i)
		{
		case 0: bad.volume = -1.0; break;
		case 1: bad.viscosity_40 = bad.viscosity_100; break;
		case 2: bad.low = bad.volume; break;
		case 3: bad.life = NAN; break;
		default: bad.sump_place[2] = 1e9; break;
		}
		g_assert_null (lrg_lubrication_new (&bad, 20.0, &error));
		g_assert_error (error, LRG_LUBRICATION_ERROR, LRG_LUBRICATION_ERROR_VALUE);
	}
	g_assert_nonnull (g_type_class_ref (LRG_TYPE_LUBRICATION_PART));
}

static void
go_on (gpointer is)
{
	LrgLubricationInput in = turning (2800.0, 92.0);

	go (is, &in, 1.0, NULL);
}

static void
test_state (void)
{
	g_autoptr(LrgLubrication) self = new_at (30.0);
	guint                     i;

	(void) lrg_lubrication_set_leak (self, LRG_LUBRICATION_PART_SUMP, 2e-5);
	for (i = 0; i < 20; i++)
		test_state_goes_on (self, go_on);
	test_state_damaged (self, go_on, 482);
	{
		g_autoptr(GBytes)  state = test_state_of (self);
		g_autofree guint8 *data = g_memdup2 (g_bytes_get_data (state, NULL), g_bytes_get_size (state));
		g_autoptr(GBytes)  bad = NULL;
		g_autoptr(GError)  error = NULL;

		data[0] ^= 0x40;
		bad = g_bytes_new (data, g_bytes_get_size (state));
		g_assert_false (test_put_state (self, bad, &error));
		g_assert_error (error, LRG_LUBRICATION_ERROR, LRG_LUBRICATION_ERROR_STATE);
	}
}

static LrgLubrication *
get_oil (TestCar *car)
{
	return (LrgLubrication *) lrg_motor_vehicle_component_get_system (car->is, LRG_VEHICLE_SYSTEM_OIL);
}

static void
test_in_car (void)
{
	TestCar            car;
	LrgCarReading      now;
	LrgLubricationSpec spec;

	/* off, there is always enough */
	test_car_open (&car, "oil: {level: 0}\n", NULL);
	test_car_play (&car, 120);
	test_car_read (&car, &now);
	g_assert_true (now.motor.running);
	g_assert_cmpfloat (now.oil_pressure, >, 100.0);
	g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_OIL, ==, 0);
	test_car_close (&car);

	test_car_open (&car, "oil: {grade: 10W-40, litres: 5, sump_at: [1.1, 0.15, 0.1]}\n", "oil");
	test_car_play (&car, 60);
	test_car_read (&car, &now);
	g_test_message ("idling in a car: %.0f kPa at %.0f °C", now.oil_pressure, now.oil_temperature);
	g_assert_cmpfloat (now.oil_pressure, >, 60.0);
	g_assert_cmpfloat (now.oil_pressure, <, 200.0);
	g_assert_cmpuint (now.warnings & LRG_CAR_WARNING_OIL, ==, 0);
	lrg_lubrication_get_spec (get_oil (&car), &spec);
	g_assert_cmpfloat (spec.volume, ==, 5.0);
	g_assert_cmpfloat_with_epsilon (spec.low, 1.2, 1e-9);
	g_assert_cmpfloat (spec.viscosity_40, ==, 96.0);
	/* empty: the lamp, and in the end it stands */
	(void) lrg_lubrication_fill (get_oil (&car), -5.0);
	test_car_play (&car, 120);
	test_car_read (&car, &now);
	g_assert_true ((now.warnings & LRG_CAR_WARNING_OIL) != 0);
	g_assert_true (now.motor.running);
	lrg_lubrication_set_condition (get_oil (&car), LRG_LUBRICATION_PART_BEARINGS, 0.0);
	g_object_set (car.is, "starter", TRUE, NULL);
	test_car_play (&car, 180);
	test_car_read (&car, &now);
	g_assert_false (now.motor.running);
	g_assert_cmpfloat (now.motor.rpm, <, 1.0);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car.entity)), LRG_VEHICLE_SYSTEM_OIL, LRG_SUBSTANCE_SWITCH_OFF);
	test_car_play (&car, 5);
	g_assert_cmpfloat (lrg_combustion_get_strength (lrg_motor_vehicle_get_engine (car.vehicle), LRG_COMBUSTION_FACTOR_WEAR), ==, 1.0);
	test_car_close (&car);

	/* old and little at first */
	test_car_open (&car, "oil: {level: 0.5, quality: 0.25, begin: 40, viscosity: [100, 14]}\n", "oil");
	test_car_play (&car, 2);
	{
		LrgLubricationOutput is;

		lrg_lubrication_read (get_oil (&car), &is);
		g_assert_cmpfloat_with_epsilon (is.level, 0.5, 1e-3);
		g_assert_cmpfloat_with_epsilon (is.quality, 0.25, 1e-3);
		g_assert_cmpfloat_with_epsilon (is.temperature, 40.0, 0.5);
	}
	test_car_close (&car);
}

static void
test_file (void)
{
	static const struct
	{
		const gchar *part;
		const gchar *at;
	} wrong[] = {
		{ "oil: thick", "/oil" }, { "oil: {liters: 4}", "/oil/liters" }, { "oil: {grade: lard}", "/oil/grade" }, { "oil: {viscosity: [10, 60]}", "/oil" },
		{ "oil: {viscosity: 10}", "/oil/viscosity" }, { "oil: {level: 2}", "/oil/level" }, { "oil: {sump_at: low}", "/oil/sump_at" }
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
	g_test_add_func ("/car-oil/viscosity", test_viscosity);
	g_test_add_func ("/car-oil/pressure", test_pressure);
	g_test_add_func ("/car-oil/warmth", test_warmth);
	g_test_add_func ("/car-oil/dry", test_dry);
	g_test_add_func ("/car-oil/parts", test_parts);
	g_test_add_func ("/car-oil/wild", test_wild);
	g_test_add_func ("/car-oil/spec", test_spec);
	g_test_add_func ("/car-oil/state", test_state);
	g_test_add_func ("/car-oil/in-car", test_in_car);
	g_test_add_func ("/car-oil/file", test_file);
	return g_test_run ();
}
