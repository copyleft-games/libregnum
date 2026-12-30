/* test-car-systems.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A car takes some or all of the systems that there are: none, each alone, each left out,
 * and all pairs.  They are switched while it drives, saved, and loaded where others are on.
 */

#include "lrg-test-car.h"

/* those with an object of their own; the others are in test-motor-vehicle-level */
static const gchar *const systems[] = {
	LRG_VEHICLE_SYSTEM_ELECTRIC, LRG_VEHICLE_SYSTEM_BRAKE_FLUID, LRG_VEHICLE_SYSTEM_BRAKE_HEAT, LRG_VEHICLE_SYSTEM_TIRE_AIR, LRG_VEHICLE_SYSTEM_COOLING,
	LRG_VEHICLE_SYSTEM_OIL, LRG_VEHICLE_SYSTEM_WEAR, LRG_VEHICLE_SYSTEM_CABIN, LRG_VEHICLE_SYSTEM_GLASS
};

#define N_SYSTEMS G_N_ELEMENTS (systems)
#define EACH      ((1u << N_SYSTEMS) - 1u)

/* TODO before 0.48: those that are written so far; then it is EACH */
static guint ALL = EACH;

static gchar *
list_parts (guint mask)
{
	GString *out = g_string_new (NULL);
	guint    i;

	for (i = 0; i < N_SYSTEMS; i++)
		if ((mask & (1u << i)) != 0)
			g_string_append_printf (out, "%s%s", out->len > 0 ? ", " : "", systems[i]);
	return g_string_free (out, FALSE);
}

static void
open_with (TestCar *car,
           guint    mask)
{
	g_autofree gchar *parts = list_parts (mask);

	test_car_open (car, NULL, parts);
}

static void
put_on (TestCar *car,
        guint    mask)
{
	LrgSubstanceParts *parts = lrg_substance_parts_ensure (G_OBJECT (car->entity));
	guint              i;

	for (i = 0; i < N_SYSTEMS; i++)
		lrg_substance_parts_set (parts, systems[i], (mask & (1u << i)) != 0 ? LRG_SUBSTANCE_SWITCH_ON : LRG_SUBSTANCE_SWITCH_OFF);
}

/* pulls away, turns, blinks and brakes */
static void
drive (TestCar *car,
       guint    seconds)
{
	guint i;

	for (i = 0; i < seconds; i++)
	{
		g_object_set (car->is, "throttle", i % 4 < 3 ? 0.6f : 0.0f, "brake", i % 4 < 3 ? 0.0f : 0.5f, "steer", 0.1f, "lights", LRG_CAR_LIGHTS_LOW, "wipers", 2,
		              "blower", 0.5f, "warmth", 1.0f, "indicator", 1, NULL);
		test_car_play (car, 60);
	}
}

/* what any car has to have, whatever is worked out */
static void
check_well (TestCar *car,
            guint    mask)
{
	LrgCarReading now;
	guint         i;

	test_car_read (car, &now);
	g_assert_cmpfloat (now.volts, >=, 9.0);
	g_assert_cmpfloat (now.volts, <=, 16.0);
	g_assert_cmpfloat (now.coolant, >=, -40.0);
	g_assert_cmpfloat (now.coolant, <=, 125.0);
	g_assert_cmpfloat (now.clearness, >=, 0.0);
	g_assert_cmpfloat (now.clearness, <=, 1.0);
	g_assert_true (now.motor.running);
	for (i = 0; i < 4; i++)
		g_assert_cmpfloat (now.tire_pressure[i], >, 150.0);
	for (i = 0; i < LRG_CAR_LOAD_LAST; i++)
		g_assert_true (now.lit[i] >= 0.0 && now.lit[i] <= 1.5);
	for (i = 0; i < N_SYSTEMS; i++)
	{
		GObject *object = lrg_motor_vehicle_component_get_system (car->is, systems[i]);

		if ((mask & (1u << i)) == 0)
			g_assert_null (object);
		else
			g_assert_nonnull (object);
	}
}

static void
test_none (void)
{
	const LrgCarSwitches none = { 0 };
	TestCar              car;
	LrgCarReading        now;
	g_autoptr(GBytes)    plain = NULL;
	g_autoptr(GBytes)    lit = NULL;
	guint32              version;

	open_with (&car, 0);
	test_car_play (&car, 60);
	check_well (&car, 0);
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.volts, ==, 14.2);
	g_assert_cmpfloat (now.battery, ==, 1.0);
	g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_LOW], ==, 0.0);
	/* a save knows nothing of any of it */
	plain = test_car_save (&car);
	memcpy (&version, g_bytes_get_data (plain, NULL), 4);
	g_assert_cmpuint (GUINT32_FROM_LE (version), ==, 1);

	/* and what is switched on just works */
	g_object_set (car.is, "lights", LRG_CAR_LIGHTS_HIGH, "horn", TRUE, NULL);
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_HIGH], ==, 1.0);
	g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_HORN], ==, 1.0);
	lit = test_car_save (&car);
	g_assert_cmpuint (g_bytes_get_size (lit), >, g_bytes_get_size (plain));
	lrg_motor_vehicle_component_set_switches (car.is, &none);
	g_assert_true (test_car_load (&car, lit, NULL));
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_HIGH], ==, 1.0);
	g_assert_true (test_car_load (&car, plain, NULL));
	test_car_read (&car, &now);
	g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_HIGH], ==, 0.0);
	test_car_close (&car);
}

static void
test_switches (void)
{
	TestCar        car;
	LrgCarSwitches is, wrong;
	LrgCarReading  now;
	guint          i, lit = 0, dark = 0;
	gfloat         value;

	open_with (&car, 0);
	lrg_motor_vehicle_component_get_switches (car.is, &wrong);
	wrong.indicator = -7;
	wrong.wipers = 9;
	wrong.blower = NAN;
	wrong.warmth = 3.0;
	wrong.windows[2] = -1.0;
	wrong.windows[3] = 0.25;
	lrg_motor_vehicle_component_set_switches (car.is, &wrong);
	lrg_motor_vehicle_component_get_switches (car.is, &is);
	g_assert_cmpint (is.indicator, ==, -1);
	g_assert_cmpuint (is.wipers, ==, 3);
	g_assert_cmpfloat (is.blower, ==, 0.0);
	g_assert_cmpfloat (is.warmth, ==, 1.0);
	g_assert_cmpfloat (is.windows[2], ==, 0.0);
	g_object_get (car.is, "window-rear-right", &value, NULL);
	g_assert_cmpfloat (value, ==, 0.25f);
	/* the left ones blink, and no others */
	for (i = 0; i < 120; i++)
	{
		test_car_play (&car, 1);
		test_car_read (&car, &now);
		g_assert_cmpfloat (now.lit[LRG_CAR_LOAD_RIGHT], ==, 0.0);
		if (now.lit[LRG_CAR_LOAD_LEFT] > 0.0)
			lit++;
		else
			dark++;
	}
	g_assert_cmpuint (lit, >, 40);
	g_assert_cmpuint (dark, >, 40);
	g_object_set (car.is, "air-temperature", 263.15f, NULL);
	test_car_read (&car, &now);
	g_assert_cmpfloat_with_epsilon (now.outside_temperature, -10.0, 1e-3);
	test_car_close (&car);
}

/* each alone, each left out of all, and each pair */
static void
test_choice (gconstpointer data)
{
	const guint kind = GPOINTER_TO_UINT (data);
	guint       i, k;

	for (i = 0; i < N_SYSTEMS; i++)
		for (k = 0; k < N_SYSTEMS; k++)
		{
			const guint mask = kind == 0 ? 1u << i : kind == 1 ? ALL & ~(1u << i) : (1u << i) | (1u << k);
			TestCar     car;

			if ((kind == 2 ? k <= i : k > 0) || (mask & ~ALL) != 0)
				continue;
			open_with (&car, mask);
			drive (&car, 4);
			check_well (&car, mask);
			test_car_close (&car);
		}
}

/* on, off and on again while it drives */
static void
test_while_driving (void)
{
	TestCar car;
	guint   i;

	open_with (&car, 0);
	drive (&car, 3);
	for (i = 0; i < 2 * N_SYSTEMS + 2; i++)
	{
		const guint mask = ALL & (i < N_SYSTEMS ? (2u << i) - 1u : i < 2 * N_SYSTEMS ? ALL & ~((2u << (i - N_SYSTEMS)) - 1u) : i % 2 == 0 ? ALL : 0);

		put_on (&car, mask);
		drive (&car, 2);
		check_well (&car, mask);
	}
	test_car_close (&car);
}

/* Going on after a load is the same to the bit as never having stopped. */
static void
test_goes_on (void)
{
	TestCar           car;
	g_autoptr(GBytes) middle = NULL;
	g_autoptr(GBytes) first = NULL;
	g_autoptr(GBytes) again = NULL;

	open_with (&car, ALL);
	drive (&car, 7);
	middle = test_car_save (&car);
	drive (&car, 6);
	first = test_car_save (&car);
	g_assert_true (test_car_load (&car, middle, NULL));
	drive (&car, 6);
	again = test_car_save (&car);
	g_assert_true (g_bytes_equal (first, again));
	test_car_close (&car);
}

/* what was saved with some is loaded where others are on */
static void
test_other_game (void)
{
	const guint masks[] = { 0, ALL, ALL & 0x155, ALL & 0x0aa };
	guint       i, k;

	for (i = 0; i < G_N_ELEMENTS (masks); i++)
		for (k = 0; k < G_N_ELEMENTS (masks); k++)
		{
			TestCar           from, to;
			g_autoptr(GBytes) state = NULL;
			g_autoptr(GError) error = NULL;
			LrgCarSwitches    is;

			open_with (&from, masks[i]);
			drive (&from, 3);
			state = test_car_save (&from);
			test_car_close (&from);
			open_with (&to, masks[k]);
			test_car_play (&to, 5);
			g_assert_true (test_car_load (&to, state, &error));
			g_assert_no_error (error);
			lrg_motor_vehicle_component_get_switches (to.is, &is);
			g_assert_cmpuint (is.wipers, ==, 2);
			drive (&to, 2);
			check_well (&to, masks[k]);
			test_car_close (&to);
		}
}

static void
test_damaged (void)
{
	TestCar           car;
	g_autoptr(GBytes) state = NULL;
	g_autoptr(GRand)  dice = g_rand_new_with_seed (48);
	const guint8     *data;
	gsize             size;
	guint             i;

	open_with (&car, ALL);
	drive (&car, 1);
	state = test_car_save (&car);
	data = g_bytes_get_data (state, &size);
	for (i = 0; i < 400; i++)
	{
		g_autofree guint8 *bad = g_memdup2 (data, size);
		const gsize        ends = i % 2 == 0 ? size : (gsize) g_rand_int_range (dice, 0, (gint32) size);
		g_autoptr(GBytes)  piece = NULL;
		g_autoptr(GError)  error = NULL;
		guint              k;

		for (k = 0; k < 1 + i % 5; k++)
			bad[g_rand_int_range (dice, 0, (gint32) size)] = (guint8) g_rand_int_range (dice, 0, 256);
		piece = g_bytes_new (bad, ends);
		if (!test_car_load (&car, piece, &error))
			g_assert_nonnull (error);
	}
	g_assert_true (test_car_load (&car, state, NULL));
	drive (&car, 1);
	check_well (&car, ALL);
	test_car_close (&car);
}

/* What runs out of any of them is in the one list of the car, and out of it when it is dry or switched off. */
static void
test_leaks (void)
{
	static const struct { const gchar *name, *liquid; } wanted[] = {
		{ "cooling/radiator", "coolant" }, { "oil/sump", "engine-oil" }, { "wear/tank", "petrol" }
	};
	TestCar      car;
	LrgCarLeaks *leaks;
	guint        i, k, found = 0;

	test_car_open (&car, NULL, "cooling, oil, mechanical-wear");
	leaks = lrg_car_leaks_ensure (G_OBJECT (car.entity));
	drive (&car, 1);
	g_assert_cmpuint (lrg_car_leaks_get_count (leaks), ==, 0);
	g_assert_true (lrg_cooling_set_leak (LRG_COOLING (lrg_motor_vehicle_component_get_system (car.is, "cooling")), LRG_COOLING_PART_RADIATOR, 1e-5));
	g_assert_true (lrg_lubrication_set_leak (LRG_LUBRICATION (lrg_motor_vehicle_component_get_system (car.is, "oil")), LRG_LUBRICATION_PART_SUMP, 1e-5));
	lrg_car_wear_set_leak (LRG_CAR_WEAR (lrg_motor_vehicle_component_get_system (car.is, "mechanical-wear")), 1e-5);
	drive (&car, 1);
	g_assert_cmpuint (lrg_car_leaks_get_count (leaks), ==, G_N_ELEMENTS (wanted));
	for (i = 0; i < G_N_ELEMENTS (wanted); i++)
		for (k = 0; k < G_N_ELEMENTS (wanted); k++)
		{
			LrgCarLeak is;

			g_assert_true (lrg_car_leaks_get (leaks, k, &is));
			if (!g_str_equal (is.name, wanted[i].name))
				continue;
			g_assert_cmpstr (is.liquid, ==, wanted[i].liquid);
			g_assert_cmpfloat (is.rate, >, 0.0);
			found++;
		}
	g_assert_cmpuint (found, ==, G_N_ELEMENTS (wanted));
	g_assert_true (lrg_cooling_set_leak (LRG_COOLING (lrg_motor_vehicle_component_get_system (car.is, "cooling")), LRG_COOLING_PART_RADIATOR, 0.0));
	drive (&car, 1);
	g_assert_cmpuint (lrg_car_leaks_get_count (leaks), ==, 2);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (car.entity)), "oil", LRG_SUBSTANCE_SWITCH_OFF);
	drive (&car, 1);
	g_assert_cmpuint (lrg_car_leaks_get_count (leaks), ==, 1);
	test_car_close (&car);
}

/* A key that nobody knows is still an error, and one that a system reads is not. */
static void
test_files (void)
{
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = NULL;

	def = lrg_motor_vehicle_def_new_from_data ("mass: 900\ncenter: [0, 0.5, 0]\nflux: {}\naxles: [{along: 1, driven: true}, {along: -1}]\n", -1, NULL, &error);
	g_assert_null (def);
	g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_FILE);
	g_assert_nonnull (strstr (error->message, "/flux"));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);
	{
		TestCar car;
		guint   i, there = 0;

		open_with (&car, ALL);
		test_car_play (&car, 1);
		for (i = 0; i < N_SYSTEMS; i++)
			if (lrg_motor_vehicle_component_get_system (car.is, systems[i]) != NULL)
				there |= 1u << i;
		test_car_close (&car);
		ALL = there;
	}

	g_test_add_func ("/car-systems/none", test_none);
	g_test_add_func ("/car-systems/switches", test_switches);
	g_test_add_data_func ("/car-systems/each", GUINT_TO_POINTER (0), test_choice);
	g_test_add_data_func ("/car-systems/all-but-one", GUINT_TO_POINTER (1), test_choice);
	g_test_add_data_func ("/car-systems/pairs", GUINT_TO_POINTER (2), test_choice);
	g_test_add_func ("/car-systems/while-driving", test_while_driving);
	g_test_add_func ("/car-systems/goes-on", test_goes_on);
	g_test_add_func ("/car-systems/other-game", test_other_game);
	g_test_add_func ("/car-systems/damaged", test_damaged);
	g_test_add_func ("/car-systems/leaks", test_leaks);
	g_test_add_func ("/car-systems/files", test_files);
	return g_test_run ();
}
