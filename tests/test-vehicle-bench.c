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

/* The recipes, against the numbers that docs/guides/vehicle-recipes.org gives them. */
static LrgMotorVehicleDef *
load_recipe (const gchar *id)
{
	static const gchar  opening[] = "#+begin_src yaml\n";
	g_autofree gchar   *page = g_test_build_filename (G_TEST_DIST, "..", "docs", "guides", "vehicle-recipes.org", NULL);
	g_autofree gchar   *mark = g_strdup_printf (":CUSTOM_ID: %s\n", id);
	g_autofree gchar   *text = NULL, *file = NULL;
	g_autoptr(GError)   error = NULL;
	LrgMotorVehicleDef *def;
	const gchar        *from, *to;

	g_assert_true (g_file_get_contents (page, &text, NULL, &error));
	from = strstr (text, mark);
	g_assert_nonnull (from);
	from = strstr (from, opening);
	g_assert_nonnull (from);
	from += strlen (opening);
	to = strstr (from, "#+end_src");
	g_assert_nonnull (to);
	file = g_strndup (from, (gsize) (to - from));
	def = lrg_motor_vehicle_def_new_from_data (file, -1, id, &error);
	g_assert_no_error (error);
	return def;
}

static void
test_recipes (void)
{
	const struct
	{
		const gchar *id;
		gdouble      sprint, brakes, energy;
	} cars[] = {
		{ "recipe-family", 9.0, 42.0, 0.0 },
		{ "recipe-electric", 7.7, 0.0, 17.0 },
		{ "recipe-hybrid", 7.6, 0.0, 0.0 },
		{ "recipe-sports", 4.7, 38.0, 0.0 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cars); i++)
	{
		g_autoptr(LrgMotorVehicleDef) def = load_recipe (cars[i].id);
		g_autoptr(LrgVehicleBench)    bench = NULL;
		LrgVehicleBenchResult         result;

		bench = run (def, LRG_VEHICLE_BENCH_ALL, &result);
		tell (cars[i].id, &result);
		g_assert_cmpfloat_with_epsilon (result.sprint, cars[i].sprint, 0.4);
		if (cars[i].brakes > 0.0)
			g_assert_cmpfloat_with_epsilon (result.brakes, cars[i].brakes, 2.0);
		if (cars[i].energy > 0.0)
		{
			g_assert_cmpfloat_with_epsilon (result.energy, cars[i].energy, 1.0);
			g_assert_cmpfloat (result.fuel, ==, 0.0);
		}
	}
}

/* What follows from power, weight, grip and drag without any driving. */
static void
test_by_hand (void)
{
	g_autoptr(LrgMotorVehicleDef) def = load ("coupe");
	g_autoptr(LrgVehicleBench)    bench = NULL;
	const LrgVehicleBenchPull    *pulls;
	const LrgVehicleBenchPoint   *points;
	LrgVehicleBenchResult         result;
	LrgMotorVehicleSpec           spec;
	const gdouble                 mass = lrg_motor_vehicle_def_get_mass (def, NULL, NULL);
	gdouble                       most = 0.0, top = 0.0, radius;
	guint                         g, i, n;

	bench = run (def, LRG_VEHICLE_BENCH_ALL, &result);
	lrg_motor_vehicle_def_get_spec (def, &spec);
	radius = spec.axles[1].tire.rim_radius + spec.axles[1].tire.sidewall;
	g_assert_cmpuint (lrg_vehicle_bench_get_n_gears (bench), ==, spec.gearbox.n_forward);
	g_assert_null (lrg_vehicle_bench_get_pulls (bench, 0, &n));
	g_assert_null (lrg_vehicle_bench_get_pulls (bench, spec.gearbox.n_forward + 1, &n));
	g_assert_cmpuint (n, ==, 0);
	for (g = 1; g <= spec.gearbox.n_forward; g++)
	{
		pulls = lrg_vehicle_bench_get_pulls (bench, g, &n);
		g_assert_cmpuint (n, >, 10);
		for (i = 0; i < n; i++)
		{
			const gdouble torque = lrg_combustion_spec_get_torque (&spec.engine, pulls[i].rpm) * spec.gearbox.forward[g - 1] * spec.axles[1].ratio * spec.gearbox.efficiency[g - 1];
			/* drag of the air and 1.2 % of its weight for rolling */
			const gdouble holds = 0.5 * 1.204 * spec.drag_area * pulls[i].speed * pulls[i].speed + 0.012 * mass * 9.81;

			g_assert_cmpfloat_with_epsilon (pulls[i].torque, torque, 1e-6);
			g_assert_cmpfloat_with_epsilon (pulls[i].force, torque / radius, 1e-6);
			g_assert_cmpfloat_with_epsilon (pulls[i].power, pulls[i].force * pulls[i].speed, 1e-6);
			g_assert_cmpfloat_with_epsilon (pulls[i].speed, pulls[i].rpm * G_PI / 30.0 * radius / spec.gearbox.forward[g - 1] / spec.axles[1].ratio, 1e-6);
			most = MAX (most, pulls[i].power);
			if (pulls[i].force > holds)
				top = MAX (top, pulls[i].speed);
		}
	}
	g_test_message ("%.0f kW at the wheels, %.0f km/h by hand and %.0f driven", most * 1e-3, top * 3.6, result.top_speed * 3.6);
	g_assert_cmpfloat (most, >, 0.85 * 220e3);
	g_assert_cmpfloat (most, <=, 220e3 * 1.001);
	g_assert_cmpfloat (fabs (result.top_speed / top - 1.0), <, 0.06);
	/* all power all the time would be quicker, and all grip all the time shorter */
	g_assert_cmpfloat (result.sprint, >, 0.5 * mass * pow (100.0 / 3.6, 2.0) / most);
	g_assert_cmpfloat (result.brakes, >, pow (100.0 / 3.6, 2.0) / (2.0 * 9.81 * 1.3));

	/* the points say the same as the numbers */
	points = lrg_vehicle_bench_get_points (bench, LRG_VEHICLE_BENCH_SPRINT, &n);
	for (i = 1; i < n && points[i].speed < 100.0 / 3.6; i++)
		;
	g_assert_cmpfloat (points[i].time, >=, result.sprint);
	g_assert_cmpfloat (points[i - 1].time, <=, result.sprint);
	g_assert_cmpfloat_with_epsilon (points[60].time - points[0].time, 1.0, 1e-9);
	points = lrg_vehicle_bench_get_points (bench, LRG_VEHICLE_BENCH_SKID_PAD, &n);
	for (i = 0, most = 0.0; i < n; i++)
		most = MAX (most, points[i].aside);
	g_assert_cmpfloat (most, >=, result.grip);
	g_assert_cmpfloat (most, <, result.grip + 0.15);
}

/* In slices or at once, twice the same to the bit; and only what was asked for. */
static void
test_same (void)
{
	g_autoptr(LrgMotorVehicleDef) def = load ("coupe");
	g_autoptr(LrgVehicleBench)    bench = NULL, slices = lrg_vehicle_bench_new (def);
	LrgVehicleBenchResult         a, b;
	LrgVehicleBenchSetup          setup;
	LrgVehicleBenchRow            row;
	const LrgVehicleBenchPoint   *points, *others;
	gdouble                       value;
	guint                         i, n, m, k;

	bench = run (def, LRG_VEHICLE_BENCH_ALL, &a);
	g_assert_false (lrg_vehicle_bench_work (slices, 10));
	g_assert_true (lrg_vehicle_bench_begin (slices, NULL, NULL));
	for (i = 1; lrg_vehicle_bench_work (slices, i % 97 + 1); i++)
		;
	lrg_vehicle_bench_get_result (slices, &b);
	g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
	g_assert_cmpint (a.done, ==, LRG_VEHICLE_BENCH_ALL);
	for (k = 1; k < (guint) LRG_VEHICLE_BENCH_ALL; k <<= 1)
	{
		points = lrg_vehicle_bench_get_points (bench, (LrgVehicleBenchTests) k, &n);
		others = lrg_vehicle_bench_get_points (slices, (LrgVehicleBenchTests) k, &m);
		g_assert_cmpuint (n, >, 60);
		g_assert_cmpmem (points, n * sizeof *points, others, m * sizeof *others);
	}
	g_clear_object (&bench);
	bench = run (def, LRG_VEHICLE_BENCH_BRAKES, &b);
	g_assert_cmpint (b.done, ==, LRG_VEHICLE_BENCH_BRAKES);
	g_assert_cmpfloat (b.brakes, ==, a.brakes);
	g_assert_null (lrg_vehicle_bench_get_points (bench, LRG_VEHICLE_BENCH_SPRINT, &n));
	for (i = 0; lrg_vehicle_bench_describe (i, &row); i++)
	{
		g_assert_true (lrg_vehicle_bench_result_get (&a, i, &value));
		g_assert_cmpint (lrg_vehicle_bench_result_get (&b, i, &value), ==, g_str_equal (row.name, "brakes"));
	}
	g_assert_cmpuint (i, ==, 12);
	g_assert_false (lrg_vehicle_bench_result_get (&a, i, &value));

	/* a wet road: longer, and slower round */
	lrg_vehicle_bench_setup_init (&setup);
	setup.friction = 0.6;
	setup.tests = LRG_VEHICLE_BENCH_BRAKES | LRG_VEHICLE_BENCH_SKID_PAD;
	g_assert_true (lrg_vehicle_bench_run (slices, &setup, NULL));
	lrg_vehicle_bench_get_result (slices, &b);
	tell ("wet coupe", &b);
	g_assert_cmpfloat (b.brakes, >, 1.4 * a.brakes);
	g_assert_cmpfloat (b.grip, <, 0.75 * a.grip);
	/* a speed that it never reaches is no result */
	setup.speed = 100.0;
	setup.tests = LRG_VEHICLE_BENCH_SPRINT | LRG_VEHICLE_BENCH_BRAKES;
	g_assert_true (lrg_vehicle_bench_run (slices, &setup, NULL));
	lrg_vehicle_bench_get_result (slices, &b);
	g_assert_cmpint (b.done, ==, 0);
	g_assert_cmpfloat (b.sprint, ==, 0.0);
	g_assert_cmpfloat (b.brakes, ==, 0.0);
}

/* What setups do to the numbers: each goes where it goes on a real car. */
static void
test_setups (void)
{
	g_autoptr(LrgMotorVehicleDef) def = load ("coupe");
	const struct
	{
		const gchar *name;
		const gchar *value;
		const gchar *number;
		gdouble      by;               /* at least so much more, or less */
	} rows[] = {
		{ "axle:1/bar", "9", "grip", -0.01 },          /* front tires bear more of the lean: */
		{ "axle:1/bar", "9", "limit", 0.3 },           /* it goes straight on earlier */
		{ "axle:1/bar", "36", "grip", 0.01 },
		{ "axle:0/bar", "16", "grip", 0.01 },
		{ "axle:0/bar", "0", "limit", -2.0 },
		{ "axle:0/pressure", "180", "balance", 0.05 }, /* a soft front follows less */
		{ "axle:0/pressure", "180", "fuel", 0.01 },
		{ "gearbox/final", "4.8", "top-speed", -10.0 },
		{ "gearbox/final", "4.8", "fuel", 0.2 },
		{ "engine/torque", "120", "sprint", -0.2 },
		{ "engine/torque", "120", "top-speed", 5.0 },
		{ "air/drag", "0.4", "top-speed", 5.0 },
		{ "air/drag", "0.4", "fuel", -0.3 },
		{ "brakes/balance", "50", "brakes", -0.5 }
	};
	LrgVehicleBenchResult plain;
	guint                 i, k;

	g_object_unref (run (def, LRG_VEHICLE_BENCH_ALL, &plain));
	tell ("plain", &plain);
	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgVehicleSetup)    setup = lrg_vehicle_setup_new (def);
		g_autoptr(LrgMotorVehicleDef) tuned = NULL;
		g_autoptr(GError)             error = NULL;
		LrgVehicleBenchResult         result;
		LrgVehicleBenchRow            row;
		gdouble                       was, is;

		(void) lrg_vehicle_setup_set_text (setup, rows[i].name, rows[i].value, &error);
		g_assert_no_error (error);
		tuned = lrg_vehicle_setup_apply (setup, &error);
		g_assert_no_error (error);
		for (k = 0; lrg_vehicle_bench_describe (k, &row) && !g_str_equal (row.name, rows[i].number); k++)
			;
		g_object_unref (run (tuned, row.test, &result));
		g_assert_true (lrg_vehicle_bench_result_get (&plain, k, &was));
		g_assert_true (lrg_vehicle_bench_result_get (&result, k, &is));
		g_test_message ("%s %s: %s from %.3f to %.3f %s", rows[i].name, rows[i].value, row.label, was, is, row.unit);
		if (rows[i].by > 0.0)
			g_assert_cmpfloat (is - was, >, rows[i].by);
		else
			g_assert_cmpfloat (is - was, <, rows[i].by);
	}
}

/* Those that are heavy and high.  One of them may fall over, and says so. */
static void
test_heavy (void)
{
	static const gchar *const names[] = { "offroader", "truck6x4", "truck6x6" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autoptr(LrgMotorVehicleDef) def = load (names[i]);
		g_autoptr(LrgVehicleBench)    bench = lrg_vehicle_bench_new (def);
		LrgVehicleBenchSetup          setup;
		LrgVehicleBenchResult         result;

		lrg_vehicle_bench_setup_init (&setup);
		setup.speed = setup.turn_speed = setup.cruise_speed = 60.0 / 3.6;
		g_assert_true (lrg_vehicle_bench_run (bench, &setup, NULL));
		lrg_vehicle_bench_get_result (bench, &result);
		tell (names[i], &result);
		g_assert_cmpint (result.done, ==, LRG_VEHICLE_BENCH_ALL);
		g_assert_cmpfloat (result.brakes, >, 10.0);
		g_assert_cmpfloat (result.brakes, <, 36.0);
		g_assert_cmpfloat (result.grip, >, 0.3);
		g_assert_cmpfloat (result.grip, <, 1.0);
	}
}

static void
test_refused (void)
{
	g_autoptr(LrgMotorVehicleDef) def = load ("coupe"), trailer = load ("trailer-semi");
	g_autoptr(LrgVehicleBench)    bench = NULL, towed = lrg_vehicle_bench_new (trailer);
	g_autoptr(GError)             error = NULL;
	LrgVehicleBenchSetup          setup;
	LrgVehicleBenchResult         before, after;
	guint                         i, n;

	bench = run (def, LRG_VEHICLE_BENCH_BRAKES, &before);
	for (i = 0; i < 7; i++)
	{
		lrg_vehicle_bench_setup_init (&setup);
		if (i == 0)
			setup.speed = 0.0;
		else if (i == 1)
			setup.speed = NAN;
		else if (i == 2)
			setup.turn_speed = 100.0;
		else if (i == 3)
			setup.cruise_speed = 1.0;
		else if (i == 4)
			setup.friction = 0.0;
		else if (i == 5)
			setup.tests = 0;
		else
			setup.tests = (LrgVehicleBenchTests) 0x40;
		g_assert_false (lrg_vehicle_bench_run (bench, &setup, &error));
		g_assert_error (error, LRG_VEHICLE_BENCH_ERROR, LRG_VEHICLE_BENCH_ERROR_SETUP);
		g_clear_error (&error);
	}
	lrg_vehicle_bench_get_result (bench, &after);
	g_assert_cmpmem (&before, sizeof before, &after, sizeof after);
	g_assert_false (lrg_vehicle_bench_run (towed, NULL, &error));
	g_assert_error (error, LRG_VEHICLE_BENCH_ERROR, LRG_VEHICLE_BENCH_ERROR_VEHICLE);
	g_assert_cmpuint (lrg_vehicle_bench_get_n_gears (towed), ==, 0);
	g_assert_null (lrg_vehicle_bench_get_pulls (towed, 1, &n));
	g_assert_true (G_TYPE_IS_FLAGS (LRG_TYPE_VEHICLE_BENCH_TESTS));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/vehicle-bench/shipped", test_shipped);
	g_test_add_func ("/vehicle-bench/recipes", test_recipes);
	g_test_add_func ("/vehicle-bench/by-hand", test_by_hand);
	g_test_add_func ("/vehicle-bench/same", test_same);
	g_test_add_func ("/vehicle-bench/setups", test_setups);
	g_test_add_func ("/vehicle-bench/heavy", test_heavy);
	g_test_add_func ("/vehicle-bench/refused", test_refused);
	return g_test_run ();
}
