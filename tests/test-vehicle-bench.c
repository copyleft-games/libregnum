/* test-vehicle-bench.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The test track: its numbers against those that other tests drive and that can be worked
 * out by hand.
 */

#include <math.h>
#include <string.h>

#include <libregnum.h>

static LrgMotorVehicleDef *
load (const gchar *name)
{
	g_autofree gchar   *file = g_strconcat (name, ".vehicle.yaml", NULL);
	g_autofree gchar   *path = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", name, file, NULL);
	g_autoptr(GError)   error = NULL;
	LrgMotorVehicleDef *def = lrg_motor_vehicle_def_new_from_file (path, &error);

	g_assert_no_error (error);
	return def;
}

static void
tell (const gchar                 *name,
      const LrgVehicleBenchResult *result)
{
	GString           *text = g_string_new (name);
	LrgVehicleBenchRow row;
	gdouble            value;
	guint              i;

	for (i = 0; lrg_vehicle_bench_describe (i, &row); i++)
		if (lrg_vehicle_bench_result_get (result, i, &value))
			g_string_append_printf (text, "; %s %.2f %s", row.name, value, row.unit);
	g_test_message ("%s%s", text->str, result->tips ? "; tips over" : "");
	g_string_free (text, TRUE);
}

static LrgVehicleBench *
run (LrgMotorVehicleDef    *def,
     LrgVehicleBenchTests   tests,
     LrgVehicleBenchResult *result)
{
	g_autoptr(GError)    error = NULL;
	LrgVehicleBench     *bench = lrg_vehicle_bench_new (def);
	LrgVehicleBenchSetup setup;

	lrg_vehicle_bench_setup_init (&setup);
	setup.tests = tests;
	g_assert_true (lrg_vehicle_bench_run (bench, &setup, &error));
	g_assert_no_error (error);
	lrg_vehicle_bench_get_result (bench, result);
	if (g_test_verbose ())
	{
		const LrgVehicleBenchPoint *points;
		guint                       t, i, n;

		for (t = 1; t < (guint) LRG_VEHICLE_BENCH_ALL; t <<= 1)
		{
			points = lrg_vehicle_bench_get_points (bench, (LrgVehicleBenchTests) t, &n);
			for (i = 0; i < n; i += 60)
				g_test_message ("%u: %5.1f s %7.1f m %6.2f m/s %5.0f rpm gear %d, %5.2f g ahead %5.2f aside, steer %5.2f", t, points[i].time, points[i].way,
				                points[i].speed, points[i].rpm, points[i].gear, points[i].forward, points[i].aside, points[i].steer);
		}
	}
	return bench;
}

/* The cars that come with the engine: 0 to 100 km/h as docs/modules/automotive/component.org
 * has it, and the rest in the range of such cars. */
static void
test_shipped (void)
{
	const struct
	{
		const gchar *name;
		gdouble      sprint, slack;
		gdouble      top[2], stop[2], grip[2];
	} cars[] = {
		{ "hatchback", 8.8, 0.4, { 170.0, 230.0 }, { 34.0, 46.0 }, { 0.75, 1.05 } },
		{ "coupe", 6.2, 0.4, { 230.0, 300.0 }, { 32.0, 44.0 }, { 0.8, 1.15 } },
		{ "dragster", 2.2, 0.3, { 200.0, 420.0 }, { 25.0, 60.0 }, { 0.5, 1.6 } }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cars); i++)
	{
		g_autoptr(LrgMotorVehicleDef) def = load (cars[i].name);
		g_autoptr(LrgVehicleBench)    bench = NULL;
		const gint64                  began = g_get_monotonic_time ();
		LrgVehicleBenchResult         result;

		bench = run (def, LRG_VEHICLE_BENCH_ALL, &result);
		tell (cars[i].name, &result);
		g_test_message ("%.0f ms", (gdouble) (g_get_monotonic_time () - began) / 1000.0);
		g_assert_cmpfloat_with_epsilon (result.sprint, cars[i].sprint, cars[i].slack);
		g_assert_cmpfloat (result.top_speed * 3.6, >, cars[i].top[0]);
		g_assert_cmpfloat (result.top_speed * 3.6, <, cars[i].top[1]);
		g_assert_cmpfloat (result.brakes, >, cars[i].stop[0]);
		g_assert_cmpfloat (result.brakes, <, cars[i].stop[1]);
		g_assert_cmpfloat (result.grip, >, cars[i].grip[0]);
		g_assert_cmpfloat (result.grip, <, cars[i].grip[1]);
		g_assert_false (result.tips);
		g_assert_cmpfloat (result.quarter, >, result.sprint);
		g_assert_cmpfloat (result.fuel, >, 3.0);
		g_assert_cmpfloat (result.energy, ==, 0.0);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/vehicle-bench/shipped", test_shipped);
	return g_test_run ();
}
