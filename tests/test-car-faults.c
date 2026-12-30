/* test-car-faults.c - all that can break in a car, by name
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

#include "lrg-test-car.h"

#define SYSTEMS "car-electric, cooling, oil, mechanical-wear, brake-fluid, brake-heat, tire-air, cabin, glass"

static gboolean
is_electric (const gchar *name)
{
	return g_str_has_prefix (name, "electric/");
}

/* Each: whole at first, broken when it is told so, whole again; and nothing else is touched. */
static void
test_each (void)
{
	static const gchar *const wanted[] = {
		"electric/fuse:horn", "electric/belt", "cooling/radiator", "cooling/thermostat", "oil/bearings", "wear/tank",
		"wear/pads-front", "wear/discs-rear", "brakes/circuit-1", "brakes/rear-right", "tires/front-left",
		"cabin/cooler", "glass/blades"
	};
	TestCar       car;
	g_auto(GStrv) all = NULL;
	guint         i, k;

	test_car_open (&car, NULL, SYSTEMS);
	test_car_play (&car, 2);
	all = lrg_motor_vehicle_component_list_faults (car.is);
	for (i = 0; i < G_N_ELEMENTS (wanted); i++)
		g_assert_true (g_strv_contains ((const gchar *const *) all, wanted[i]));
	for (i = 0; all[i] != NULL; i++)
	{
		g_autoptr(GError) error = NULL;

		g_test_message ("%s", all[i]);
		g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, all[i]), <, 1e-6);
		g_assert_true (lrg_motor_vehicle_component_set_fault (car.is, all[i], 0.6, &error));
		g_assert_no_error (error);
		g_assert_cmpfloat_with_epsilon (lrg_motor_vehicle_component_get_fault (car.is, all[i]), is_electric (all[i]) ? 1.0 : 0.6, 1e-6);
		g_assert_true (lrg_motor_vehicle_component_set_fault (car.is, all[i], 1.0, &error));
		g_assert_cmpfloat_with_epsilon (lrg_motor_vehicle_component_get_fault (car.is, all[i]), 1.0, 1e-6);
		/* a wire that is shorted takes its fuse with it, but only in a step */
		for (k = 0; all[k] != NULL; k++)
			if (k != i)
				g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, all[k]), <, 1e-6);
		g_assert_true (lrg_motor_vehicle_component_set_fault (car.is, all[i], 0.0, &error));
		g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, all[i]), <, 1e-6);
	}
	test_car_close (&car);
}

/* All of it at once, driven on, and repaired: then it goes as a new one. */
static void
test_repair (void)
{
	TestCar       car;
	LrgCarReading is;
	g_auto(GStrv) all = NULL;
	guint         i;

	test_car_open (&car, NULL, SYSTEMS);
	test_car_play (&car, 2);
	all = lrg_motor_vehicle_component_list_faults (car.is);
	for (i = 0; all[i] != NULL; i++)
		g_assert_true (lrg_motor_vehicle_component_set_fault (car.is, all[i], 1.0, NULL));
	/* each time that the pedal comes up, the reservoir fills what the last push lost: so a
	 * driver who pumps loses all of it, and one who stands on it next to nothing */
	for (i = 0; i < 20; i++)
	{
		g_object_set (car.is, "brake", i % 2 == 0 ? 1.0f : 0.0f, NULL);
		test_car_play (&car, 30);
	}
	g_object_set (car.is, "brake", 0.0f, NULL);
	g_assert_true (lrg_motor_vehicle_component_read_car (car.is, &is));
	g_assert_cmpfloat (is.tire_pressure[0], <, 20.0);
	g_test_message ("%.3f of the brake fluid is left", is.brake_fluid);
	g_assert_cmpfloat (is.brake_fluid, <, 0.95);
	lrg_motor_vehicle_component_repair (car.is);
	for (i = 0; all[i] != NULL; i++)
		if (lrg_motor_vehicle_component_get_fault (car.is, all[i]) > 1e-6)
			g_error ("%s is still broken: %g", all[i], lrg_motor_vehicle_component_get_fault (car.is, all[i]));
	test_car_play (&car, 5);
	g_assert_true (lrg_motor_vehicle_component_read_car (car.is, &is));
	g_assert_cmpfloat (is.tire_pressure[0], >, 150.0);
	g_assert_cmpfloat (is.brake_fluid, >, 0.99);
	test_car_close (&car);
}

/* What a car does not have cannot break, and that is said. */
static void
test_not_there (void)
{
	static const gchar *const bad[] = { "", "/", "hose", "cooling", "cooling/", "cooling/hosepipe", "coolin/hose", "tires/middle-left", "tires/front", "wear/pads", "wear/pads-axle-9", "brakes/", "electric/fuse:", "oil/fuse:horn" };
	TestCar           car;
	g_auto(GStrv)     all = NULL;
	g_autoptr(GError) error = NULL;
	guint             i;

	test_car_open (&car, NULL, SYSTEMS);
	test_car_play (&car, 1);
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_assert_false (lrg_motor_vehicle_component_set_fault (car.is, bad[i], 1.0, &error));
		g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE);
		g_clear_error (&error);
		g_assert_cmpfloat (lrg_motor_vehicle_component_get_fault (car.is, bad[i]), ==, 0.0);
	}
	g_assert_false (lrg_motor_vehicle_component_set_fault (car.is, "cooling/hose", 1.1, &error));
	g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE);
	g_clear_error (&error);
	g_assert_false (lrg_motor_vehicle_component_set_fault (car.is, "cooling/hose", (gdouble) NAN, NULL));
	test_car_close (&car);

	/* only one system is on */
	test_car_open (&car, NULL, "oil");
	test_car_play (&car, 1);
	all = lrg_motor_vehicle_component_list_faults (car.is);
	g_assert_cmpuint (g_strv_length (all), ==, LRG_LUBRICATION_PART_LAST);
	g_assert_false (lrg_motor_vehicle_component_set_fault (car.is, "cooling/hose", 1.0, &error));
	g_assert_error (error, LRG_MOTOR_VEHICLE_ERROR, LRG_MOTOR_VEHICLE_ERROR_VALUE);
	g_assert_nonnull (strstr (error->message, "cooling of this vehicle is off"));
	lrg_motor_vehicle_component_repair (car.is);
	test_car_close (&car);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);

	g_test_add_func ("/car-faults/each", test_each);
	g_test_add_func ("/car-faults/repair", test_repair);
	g_test_add_func ("/car-faults/not-there", test_not_there);
	return g_test_run ();
}
