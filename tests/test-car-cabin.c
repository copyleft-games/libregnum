/* test-car-cabin.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCabin: how it warms up, dries and steams, by hand and beside what others measured,
 * and as the cabin of a motor-vehicle3d.
 */

#include "lrg-test-car.h"
#include "lrg-physics-check.h"

#define DT   (1.0 / 60.0)
#define ZERO 273.15

static LrgCabin *
make (gdouble temperature,
      gdouble humidity)
{
	g_autoptr(GError) error = NULL;
	LrgCabinSpec      spec;
	LrgCabin         *it;

	g_assert_true (lrg_cabin_spec_init (&spec, 3.0));
	it = lrg_cabin_new (&spec, temperature + ZERO, humidity, &error);
	g_assert_no_error (error);
	return it;
}

static void
play (LrgCabin            *it,
      const LrgCabinInput *in,
      gdouble              seconds,
      LrgCabinOutput      *out)
{
	guint n = (guint) (seconds / DT + 0.5);

	while (n-- > 0)
		lrg_cabin_step (it, in, DT, out);
}

/* what came in less what went is what is there */
static void
check_water (LrgCabin *it)
{
	LrgCabinWater w;
	gdouble       in, out, is;

	lrg_cabin_get_water (it, &w);
	in = w.breathed + w.spilled + w.came;
	out = w.went + w.drained + w.panes;
	is = w.air + w.carpet + w.coil + w.pane;
	g_assert_cmpfloat_with_epsilon (in - out, is, 1e-9 * (1.0 + fabs (in) + fabs (out)));
	g_assert_true (w.air >= 0.0 && w.carpet >= 0.0 && w.coil >= 0.0 && w.pane >= 0.0);
}

static void
test_spec (void)
{
	LrgCabinSpec      spec, is;
	g_autoptr(GError) error = NULL;
	g_autoptr(LrgCabin) it = NULL;
	guint             i;

	g_assert_false (lrg_cabin_spec_init (&spec, 0.0));
	g_assert_false (lrg_cabin_spec_init (&spec, NAN));
	g_assert_true (lrg_cabin_spec_init (&spec, 3.0));
	g_assert_true (lrg_cabin_spec_check (&spec, &error));
	spec.trim = -1.0;
	g_assert_false (lrg_cabin_spec_check (&spec, &error));
	g_assert_error (error, LRG_CABIN_ERROR, LRG_CABIN_ERROR_VALUE);
	g_assert_nonnull (strstr (error->message, "trim"));
	g_clear_error (&error);
	g_assert_null (lrg_cabin_new (&spec, 290.0, 0.5, &error));
	g_assert_error (error, LRG_CABIN_ERROR, LRG_CABIN_ERROR_VALUE);
	g_clear_error (&error);
	it = make (20.0, 0.5);
	g_assert_false (lrg_cabin_set_spec (it, &spec, &error));
	g_clear_error (&error);
	(void) lrg_cabin_spec_init (&spec, 5.0);
	spec.people = 4;
	g_assert_true (lrg_cabin_set_spec (it, &spec, &error));
	lrg_cabin_get_spec (it, &is);
	g_assert_cmpmem (&is, sizeof is, &spec, sizeof spec);
	g_assert_cmpuint (lrg_cabin_get_people (it), ==, 1);
	check_water (it);
	for (i = 0; i < LRG_CABIN_FAULT_LAST; i++)
	{
		lrg_cabin_set_fault (it, i, 7.0);
		g_assert_cmpfloat (lrg_cabin_get_fault (it, i), ==, 1.0);
	}
	lrg_cabin_repair (it);
	g_assert_cmpfloat (lrg_cabin_get_fault (it, LRG_CABIN_FAULT_SEALS), ==, 0.0);
	{
		GEnumClass *names = g_type_class_ref (LRG_TYPE_CABIN_FAULT);

		g_assert_nonnull (g_enum_get_value_by_nick (names, "filter"));
		g_type_class_unref (names);
	}
}

/* Dew points as tables have them (e.g. DIN 4108-3): 20 °C at 50 %: 9.3 °C, 25 °C at 60 %:
 * 16.7 °C, 22 °C at 40 %: 7.8 °C. */
static void
test_dew_point (void)
{
	static const gdouble rows[][3] = { { 20.0, 0.5, 9.3 }, { 25.0, 0.6, 16.7 }, { 22.0, 0.4, 7.8 }, { 10.0, 1.0, 10.0 } };
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
		g_assert_cmpfloat_with_epsilon (lrg_cabin_get_dew_point (rows[i][0] + ZERO, rows[i][1]) - ZERO, rows[i][2], 0.1);
}

/* A car that stood in the cold is driven off.  MAHLE's guide for workshops shows, for one
 * soaked at about -20 °C, some 10 °C after 20 minutes without and 18 °C with a heater of
 * its own.  Here from -10 °C, with a coolant that takes 8 minutes to 85 °C. */
static void
test_warm_up (void)
{
	g_autoptr(LrgCabin) it = make (-10.0, 0.8);
	LrgCabinInput       in;
	LrgCabinOutput      out;
	gdouble             at[31];
	guint               i;

	lrg_cabin_input_init (&in);
	in.temperature = ZERO - 10.0;
	in.humidity = 0.8;
	in.speed = 14.0;
	in.blower = 0.8;
	in.warmth = 1.0;
	in.rpm = 2000.0;
	for (i = 0; i <= 30; i++)
	{
		in.coolant = ZERO - 10.0 + 95.0 * (1.0 - exp (-(gdouble) i / 4.0));
		play (it, &in, 60.0, &out);
		at[i] = out.temperature - ZERO;
		g_test_message ("%2u min: %5.1f C, trim %5.1f, heater %5.0f W, vent %5.1f", i + 1, at[i], out.trim - ZERO, out.heater_watts, out.vent_temperature - ZERO);
		if (i > 0)
			g_assert_cmpfloat (at[i], >, at[i - 1]);
	}
	g_assert_cmpfloat (at[4], >, 5.0);
	g_assert_cmpfloat (at[4], <, 25.0);
	g_assert_cmpfloat (at[19], >, 18.0);
	g_assert_cmpfloat (at[19], <, 40.0);
	g_assert_cmpfloat (out.heater_watts, >, 2500.0);
	g_assert_cmpfloat (out.heater_watts, <, 9000.0);
	check_water (it);
	/* with a clogged core it stays colder */
	lrg_cabin_set_fault (it, LRG_CABIN_FAULT_HEATER, 0.9);
	play (it, &in, 900.0, &out);
	g_assert_cmpfloat (out.temperature - ZERO, <, at[30] - 10.0);
}

/* What goes in goes out: with all steady the heater gives what air and walls carry away. */
static void
test_balance_of_heat (void)
{
	g_autoptr(LrgCabin) it = make (0.0, 0.5);
	LrgCabinSpec        spec;
	LrgCabinInput       in;
	LrgCabinOutput      out;
	gdouble             lost;

	lrg_cabin_get_spec (it, &spec);
	lrg_cabin_input_init (&in);
	in.temperature = ZERO;
	in.humidity = 0.5;
	in.coolant = ZERO + 80.0;
	in.blower = 0.5;
	in.warmth = 0.5;
	in.panes = TRUE;
	play (it, &in, 6.0 * 3600.0, &out);
	/* all of the fresh air leaves as warm as the cabin; the walls by hand: 45 and 22 W/K
	 * and the skin behind each other */
	{
		const gdouble film = (5.0 + 6.0 * 0.5) * spec.trim_area;
		const gdouble walls = 1.0 / (1.0 / film + 1.0 / spec.link + 1.0 / spec.walls);
		const gdouble leaks = spec.volume * spec.leaks / 3600.0 * 101325.0 / (287.05 * out.temperature);

		lost = (out.vent_flow + leaks) * 1006.0 * (out.temperature - ZERO) + walls * (out.temperature - ZERO);
	}
	g_assert_cmpfloat_with_epsilon (out.heater_watts + 75.0, lost, 0.002 * lost);
}

/* A closed car in the sun: 20 to 30 K over outside within an hour (McLaren, Null and Quinn
 * 2005 measured 22 K on days of 22 to 36 °C). */
static void
test_sun (void)
{
	g_autoptr(LrgCabin) it = make (30.0, 0.4);
	LrgCabinInput       in;
	LrgCabinOutput      out;

	lrg_cabin_set_people (it, 0);
	lrg_cabin_input_init (&in);
	in.temperature = ZERO + 30.0;
	in.humidity = 0.4;
	in.sun = 900.0;
	play (it, &in, 3600.0, &out);
	g_test_message ("after an hour in the sun: %.1f C", out.temperature - ZERO);
	physics_check ("cabin", "An hour in the sun, over outside", "McLaren, Null and Quinn 2005, measured", "K", 22.0, out.temperature - ZERO - 30.0, 8.0);
	g_assert_cmpfloat (out.temperature - ZERO, >, 47.0);
	g_assert_cmpfloat (out.temperature - ZERO, <, 62.0);
	/* two windows wide open help */
	in.windows[0] = in.windows[1] = 1.0;
	in.speed = 2.0;
	play (it, &in, 1800.0, &out);
	g_assert_cmpfloat (out.temperature - ZERO, <, 42.0);
}

/* Air changes an hour, of Ott, Klepeis and Switzer (2008): below 1 closed and standing, 6.5
 * with one window open. */
static void
test_draught (void)
{
	g_autoptr(LrgCabin) it = make (20.0, 0.5);
	LrgCabinInput       in;
	LrgCabinOutput      out;
	gdouble             closed;

	lrg_cabin_input_init (&in);
	in.recirculate = TRUE;
	lrg_cabin_step (it, &in, DT, &out);
	g_assert_cmpfloat (out.fresh * 3600.0 / 3.0, <, 1.0);
	in.windows[0] = 1.0;
	lrg_cabin_step (it, &in, DT, &out);
	g_test_message ("one window open: %.1f changes an hour", out.fresh * 1200.0);
	g_assert_cmpfloat_with_epsilon (out.fresh * 1200.0, 6.5, 1.5);
	physics_check ("cabin", "Air changes, one window open, standing", "Ott, Klepeis and Switzer 2008, measured", "1/h", 6.5, out.fresh * 1200.0, 1.5);
	/* a gap of 7.6 cm of some 45 cm: 8 to 16 times those of a closed car while driving */
	in.windows[0] = 0.0;
	in.speed = 15.0;
	lrg_cabin_step (it, &in, DT, &out);
	closed = out.fresh;
	in.windows[0] = 7.6 / 45.0;
	lrg_cabin_step (it, &in, DT, &out);
	g_test_message ("a gap: %.1f times", out.fresh / closed);
	g_assert_cmpfloat (out.fresh / closed, >, 7.0);
	g_assert_cmpfloat (out.fresh / closed, <, 17.0);
	in.windows[0] = 0.0;
	lrg_cabin_set_fault (it, LRG_CABIN_FAULT_SEALS, 1.0);
	lrg_cabin_step (it, &in, DT, &out);
	g_assert_cmpfloat_with_epsilon (out.fresh, 10.0 * closed, 1e-9);
}

/* The air conditioning dries: by hand, 85 % of the air leaves the coil as at 3 °C. */
static void
test_cooler (void)
{
	g_autoptr(LrgCabin) it = make (30.0, 0.6);
	LrgCabinInput       in;
	LrgCabinOutput      out;
	LrgCabinWater       water;
	gdouble             was, wet;

	lrg_cabin_input_init (&in);
	in.temperature = ZERO + 30.0;
	in.humidity = 0.6;
	in.recirculate = TRUE;
	in.blower = 0.5;
	in.cooler = TRUE;
	/* the engine stands: nothing happens */
	play (it, &in, 60.0, &out);
	g_assert_cmpfloat (out.cooler_watts, ==, 0.0);
	g_assert_cmpfloat (out.compressor_watts, ==, 0.0);
	was = out.vapour;
	in.rpm = 2500.0;
	play (it, &in, 900.0, &out);
	g_test_message ("cooled: %.1f C, %.0f %%, takes %.0f W, compressor %.0f W", out.temperature - ZERO, 100.0 * out.humidity, out.cooler_watts, out.compressor_watts);
	g_assert_cmpfloat (out.temperature - ZERO, <, 22.0);
	g_assert_cmpfloat (out.vapour, <, 0.6 * was);
	g_assert_cmpfloat_with_epsilon (out.vent_temperature, out.temperature - 0.85 * (out.temperature - ZERO - 3.0), 0.1);
	g_assert_cmpfloat (out.compressor_watts, >, 200.0);
	g_assert_cmpfloat (out.compressor_watts, <, 5000.0 / 2.2 + 151.0);
	lrg_cabin_get_water (it, &water);
	g_assert_cmpfloat (water.coil, >, 0.05);
	/* switched off, the wet coil dampens the air again at once */
	wet = out.vapour;
	in.cooler = FALSE;
	play (it, &in, 60.0, &out);
	g_assert_cmpfloat (out.vapour, >, 1.2 * wet);
	check_water (it);
	/* without refrigerant, and below 2 °C outside, there is no cold */
	in.cooler = TRUE;
	lrg_cabin_set_fault (it, LRG_CABIN_FAULT_COOLER, 1.0);
	lrg_cabin_step (it, &in, DT, &out);
	g_assert_cmpfloat (out.cooler_watts, ==, 0.0);
	lrg_cabin_repair (it);
	in.temperature = ZERO + 1.0;
	lrg_cabin_step (it, &in, DT, &out);
	g_assert_cmpfloat (out.cooler_watts, ==, 0.0);
}

/* Four people in a closed car: carbon dioxide by hand, 0.0052 l/s each. */
static void
test_people (void)
{
	g_autoptr(LrgCabin) it = make (20.0, 0.4);
	LrgCabinInput       in;
	LrgCabinOutput      out;
	const gdouble       changes = 0.5 / 3600.0;
	gdouble             ends, wants;

	lrg_cabin_set_people (it, 4);
	lrg_cabin_input_init (&in);
	in.recirculate = TRUE;
	in.temperature = ZERO + 20.0;
	in.humidity = 0.4;
	play (it, &in, 1200.0, &out);
	/* 1.83 kg/m3 of it and 1.2 of air are both at 20 °C: parts by volume */
	ends = 4.0 * 0.0052e-3 / (3.0 * changes) * 1e6;
	wants = 425.0 + ends * (1.0 - exp (-1200.0 * changes));
	g_test_message ("20 min of four people: %.0f ppm, by hand %.0f; %.0f %%", out.carbon_dioxide, wants, 100.0 * out.humidity);
	g_assert_cmpfloat_with_epsilon (out.carbon_dioxide, wants, 0.04 * wants);
	g_assert_cmpfloat (out.humidity, >, 0.6);
	check_water (it);
	in.recirculate = FALSE;
	in.blower = 1.0;
	play (it, &in, 600.0, &out);
	g_assert_cmpfloat (out.carbon_dioxide, <, 800.0);
}

/* Water is neither made nor lost, whatever is switched. */
static void
test_moisture (void)
{
	g_autoptr(GRand)    dice = g_rand_new_with_seed (7);
	g_autoptr(LrgCabin) it = make (5.0, 0.9);
	LrgCabinInput       in;
	LrgCabinOutput      out;
	guint               i, k;

	lrg_cabin_add_water (it, 0.5);
	lrg_cabin_input_init (&in);
	for (i = 0; i < 400; i++)
	{
		const gdouble step = g_rand_double_range (dice, 1.0 / 240.0, 0.1);

		in.temperature = ZERO + g_rand_double_range (dice, -30.0, 45.0);
		in.humidity = g_rand_double (dice);
		in.speed = g_rand_double_range (dice, 0.0, 50.0);
		in.sun = g_rand_double_range (dice, 0.0, 1000.0);
		in.coolant = ZERO + g_rand_double_range (dice, -30.0, 110.0);
		in.blower = g_rand_double (dice);
		in.warmth = g_rand_double (dice);
		in.recirculate = g_rand_boolean (dice);
		in.cooler = g_rand_boolean (dice);
		in.rpm = g_rand_double_range (dice, 0.0, 6000.0);
		in.panes = g_rand_boolean (dice);
		for (k = 0; k < LRG_CABIN_WINDOWS; k++)
			in.windows[k] = g_rand_int_range (dice, 0, 3) == 0 ? g_rand_double (dice) : 0.0;
		for (k = 0; k < 100; k++)
			lrg_cabin_step (it, &in, step, &out);
		(void) lrg_cabin_exchange (it, g_rand_double_range (dice, -500.0, 500.0), g_rand_double_range (dice, -0.01, 0.05));
		check_water (it);
		g_assert_true (out.temperature > 220.0 && out.temperature < 400.0);
		g_assert_true (out.humidity >= 0.0 && out.humidity <= 1.0 && isfinite (out.carbon_dioxide));
	}
}

/* Long steps come out where short ones do. */
static void
test_steps (void)
{
	const gdouble  steps[] = { 1.0 / 240.0, 1.0 / 60.0, 0.1 };
	LrgCabinOutput out[3];
	LrgCabinInput  in;
	guint          i, k;

	lrg_cabin_input_init (&in);
	in.coolant = ZERO + 85.0;
	in.blower = in.warmth = 1.0;
	in.speed = 20.0;
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgCabin) it = make (-5.0, 0.8);

		for (k = 0; k < (guint) (300.0 / steps[i] + 0.5); k++)
			lrg_cabin_step (it, &in, steps[i], &out[i]);
		g_assert_cmpfloat_with_epsilon (out[i].temperature, out[0].temperature, 0.1);
		g_assert_cmpfloat_with_epsilon (out[i].vapour, out[0].vapour, 0.02 * out[0].vapour);
	}
}

static void
test_nonsense (void)
{
	g_autoptr(LrgCabin) it = make (20.0, 0.5);
	LrgCabinInput       in;
	LrgCabinOutput      out, same;
	guint               i;

	memset (&in, 0, sizeof in);
	in.temperature = NAN;
	in.pressure = -INFINITY;
	in.speed = INFINITY;
	in.coolant = NAN;
	in.windows[1] = NAN;
	for (i = 0; i < 100; i++)
		lrg_cabin_step (it, &in, 1.0, &out);
	g_assert_true (isfinite (out.temperature) && isfinite (out.vapour));
	lrg_cabin_step (it, &in, 0.0, &same);
	g_assert_cmpmem (&out, sizeof out, &same, sizeof same);
	lrg_cabin_read (it, &same);
	g_assert_cmpmem (&out, sizeof out, &same, sizeof same);
	g_assert_cmpfloat (lrg_cabin_exchange (it, NAN, 1.0), <, 1.0);
	lrg_cabin_add_water (it, -3.0);
	check_water (it);
}

static GBytes *
save (LrgCabin *it)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (it), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (LrgCabin  *it,
      GBytes    *state,
      GError   **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (state);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (it), buffer, error);
}

static void
test_state (void)
{
	g_autoptr(LrgCabin) it = make (0.0, 0.9);
	g_autoptr(LrgCabin) other = make (30.0, 0.1);
	g_autoptr(GBytes)   middle = NULL;
	g_autoptr(GBytes)   first = NULL;
	g_autoptr(GBytes)   again = NULL;
	g_autoptr(GRand)    dice = g_rand_new_with_seed (3);
	LrgCabinInput       in;
	LrgCabinOutput      out;
	const guint8       *data;
	gsize               size;
	guint               i, refused = 0;

	lrg_cabin_input_init (&in);
	in.blower = 0.7;
	in.warmth = 1.0;
	in.coolant = ZERO + 60.0;
	lrg_cabin_add_water (it, 0.3);
	lrg_cabin_set_people (it, 3);
	lrg_cabin_set_fault (it, LRG_CABIN_FAULT_FILTER, 0.25);
	play (it, &in, 20.0, &out);
	middle = save (it);
	play (it, &in, 20.0, &out);
	first = save (it);
	g_assert_true (load (other, middle, NULL));
	play (other, &in, 20.0, &out);
	again = save (other);
	g_assert_true (g_bytes_equal (first, again));

	data = g_bytes_get_data (first, &size);
	for (i = 0; i < 2000; i++)
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		g_autoptr(GBytes)  piece = NULL;
		g_autoptr(GBytes)  before = NULL;
		g_autoptr(GBytes)  after = NULL;
		g_autoptr(GError)  error = NULL;
		const gsize        ends = i % 4 == 0 ? (gsize) g_rand_int_range (dice, 0, (gint32) size) : size;

		bad[g_rand_int_range (dice, 0, (gint32) size)] = (guint8) g_rand_int_range (dice, 0, 256);
		piece = g_bytes_new (bad, ends);
		before = save (other);
		if (!load (other, piece, &error))
		{
			g_assert_nonnull (error);
			after = save (other);
			g_assert_true (g_bytes_equal (before, after));
			refused++;
		}
		else
			play (other, &in, DT, &out);
		g_assert_true (isfinite (out.temperature));
	}
	g_assert_cmpuint (refused, >, 400);
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		g_autoptr(GBytes)  piece = NULL;
		g_autoptr(GError)  error = NULL;

		bad[0] = 99;
		piece = g_bytes_new (bad, size);
		g_assert_false (load (other, piece, &error));
		g_assert_error (error, LRG_CABIN_ERROR, LRG_CABIN_ERROR_STATE);
	}
}

/* ==========================================================================
 * In a car
 * ========================================================================== */

static void
test_in_car (void)
{
	TestCar        car;
	LrgCarReading  now;
	LrgCabin      *cabin;
	LrgCabinOutput out;
	LrgCombustionOutput burns;
	gdouble        slow, idle;

	test_car_open (&car, "cabin: {volume: 2.8, people: 2, begin: -5, humidity: 0.7}\n", "cabin");
	g_object_set (car.is, "air-temperature", 263.15f, "blower", 1.0f, "warmth", 1.0f, "ignition", TRUE, NULL);
	test_car_play (&car, 2);
	cabin = LRG_CABIN (lrg_motor_vehicle_component_get_system (car.is, "cabin"));
	g_assert_cmpuint (lrg_cabin_get_people (cabin), ==, 2);
	test_car_read (&car, &now);
	g_assert_cmpfloat_with_epsilon (now.cabin_temperature, -5.0, 1.0);
	/* the stand-in of the coolant is warm */
	test_car_play (&car, 60 * 60);
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.cabin_temperature, >, 5.0);
	lrg_cabin_read (cabin, &out);
	g_assert_cmpfloat_with_epsilon (out.temperature - ZERO, now.cabin_temperature, 1e-9);
	g_assert_cmpfloat (out.heater_watts, >, 2000.0);

	/* the compressor holds the engine back: it burns more for the same speed */
	g_object_set (car.is, "air-temperature", 303.15f, "warmth", 0.0f, "air-humidity", 0.7f, NULL);
	test_car_play (&car, 600);
	test_car_read (&car, &now);
	lrg_combustion_read (lrg_motor_vehicle_get_engine (car.vehicle), &burns);
	idle = burns.fuel_rate;
	slow = now.motor.rpm;
	g_object_set (car.is, "cooler", TRUE, NULL);
	test_car_play (&car, 600);
	test_car_read (&car, &now);
	lrg_combustion_read (lrg_motor_vehicle_get_engine (car.vehicle), &burns);
	lrg_cabin_read (cabin, &out);
	g_test_message ("idle %.0f rpm %.3f g/s, with the compressor (%.0f W) %.0f rpm %.3f g/s", slow, 1000.0 * idle, out.compressor_watts, now.motor.rpm, 1000.0 * burns.fuel_rate);
	g_assert_cmpfloat (out.compressor_watts, >, 300.0);
	g_assert_true (now.motor.running);
	g_assert_cmpfloat (burns.fuel_rate, >, 1.1 * idle);
	test_car_close (&car);

	/* off: the usual numbers, and no object */
	test_car_open (&car, NULL, NULL);
	test_car_play (&car, 5);
	g_assert_null (lrg_motor_vehicle_component_get_system (car.is, "cabin"));
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.cabin_temperature, ==, 21.0);
	test_car_close (&car);
}

static void
test_cost (void)
{
	g_autoptr(LrgCabin) it = make (0.0, 0.5);
	LrgCabinInput       in;
	LrgCabinOutput      out;
	gint64              began;
	guint               i;

	lrg_cabin_input_init (&in);
	in.blower = in.warmth = 1.0;
	in.coolant = ZERO + 80.0;
	began = g_get_monotonic_time ();
	for (i = 0; i < 100000; i++)
		lrg_cabin_step (it, &in, DT, &out);
	g_test_message ("a step of a cabin: %.2f us", (g_get_monotonic_time () - began) / 100000.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);

	g_test_add_func ("/car-cabin/spec", test_spec);
	g_test_add_func ("/car-cabin/dew-point", test_dew_point);
	g_test_add_func ("/car-cabin/warm-up", test_warm_up);
	g_test_add_func ("/car-cabin/balance-of-heat", test_balance_of_heat);
	g_test_add_func ("/car-cabin/sun", test_sun);
	g_test_add_func ("/car-cabin/draught", test_draught);
	g_test_add_func ("/car-cabin/cooler", test_cooler);
	g_test_add_func ("/car-cabin/people", test_people);
	g_test_add_func ("/car-cabin/moisture", test_moisture);
	g_test_add_func ("/car-cabin/steps", test_steps);
	g_test_add_func ("/car-cabin/nonsense", test_nonsense);
	g_test_add_func ("/car-cabin/state", test_state);
	g_test_add_func ("/car-cabin/in-car", test_in_car);
	g_test_add_func ("/car-cabin/cost", test_cost);
	return g_test_run ();
}
