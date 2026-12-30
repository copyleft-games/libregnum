/* test-gauges.c - what gauges show, how their needles move, their files and their pictures
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "lrg-test-car.h"

#define DATA "../data/vehicles/gauges"

static LrgGauge *
make (LrgGaugeShows shows,
      LrgGaugeStyle style)
{
	g_autoptr(GError) error = NULL;
	LrgGaugeSpec      spec;
	LrgGauge         *gauge;

	lrg_gauge_spec_init (&spec, shows, style);
	gauge = lrg_gauge_new (&spec, &error);
	g_assert_no_error (error);
	g_assert_nonnull (gauge);
	return gauge;
}

/* The folder of the files, from the folder of the tests or from that of the project */
static gchar *
find_data (void)
{
	return g_strdup (g_file_test (DATA, G_FILE_TEST_IS_DIR) ? DATA : "data/vehicles/gauges");
}

/* ==== numbers ==== */

/* Each gauge that can be made is one that can be, and shows the right number. */
static void
test_values (void)
{
	static const struct
	{
		LrgGaugeShows shows;
		gdouble       is;
		gdouble       shown;
	} cases[] = {
		{ LRG_GAUGE_SHOWS_SPEED, 25.0, 90.0 }, { LRG_GAUGE_SHOWS_RPM, 3500.0, 3.5 }, { LRG_GAUGE_SHOWS_FUEL, 0.25, 0.25 },
		{ LRG_GAUGE_SHOWS_COOLANT, 91.0, 91.0 }, { LRG_GAUGE_SHOWS_OIL_PRESSURE, 380.0, 3.8 }, { LRG_GAUGE_SHOWS_OIL_TEMPERATURE, 104.0, 104.0 },
		{ LRG_GAUGE_SHOWS_VOLTS, 13.7, 13.7 }, { LRG_GAUGE_SHOWS_AMPS, -22.0, -22.0 }, { LRG_GAUGE_SHOWS_BOOST, 80.0, 0.8 },
		{ LRG_GAUGE_SHOWS_TIRE_PRESSURE, 190.0, 1.9 }, { LRG_GAUGE_SHOWS_BRAKE_PRESSURE, 5100.0, 51.0 }, { LRG_GAUGE_SHOWS_BRAKE_AIR, 840.0, 8.4 },
		{ LRG_GAUGE_SHOWS_BRAKE_HEAT, 311.0, 311.0 }, { LRG_GAUGE_SHOWS_GEAR, 4.0, 4.0 }, { LRG_GAUGE_SHOWS_PITCH, 12.0, 12.0 },
		{ LRG_GAUGE_SHOWS_ROLL, -7.0, -7.0 }, { LRG_GAUGE_SHOWS_POWER, 61.0, 61.0 }, { LRG_GAUGE_SHOWS_HYDRAULICS, 25000.0, 250.0 }, { LRG_GAUGE_SHOWS_CABIN_TEMPERATURE, 21.0, 21.0 },
		{ LRG_GAUGE_SHOWS_OUTSIDE_TEMPERATURE, -8.0, -8.0 }, { LRG_GAUGE_SHOWS_ODOMETER, 12345678.0, 12345.678 },
		{ LRG_GAUGE_SHOWS_WARNINGS, 34.0, 34.0 }, { LRG_GAUGE_SHOWS_LAMPS, 5.0, 5.0 }
	};
	LrgCarReading car;
	guint         i;

	memset (&car, 0, sizeof car);
	car.motor.dial_speed = -25.0;           /* a dial does not go backwards */
	car.motor.rpm = 3500.0;
	car.motor.gear = 4;
	car.motor.battery_power = 61000.0;
	car.fuel = 0.25;
	car.coolant = 91.0;
	car.oil_pressure = 380.0;
	car.oil_temperature = 104.0;
	car.volts = 13.7;
	car.amps = -22.0;
	car.boost = 80.0;
	car.n_tires = 4;
	car.tire_pressure[0] = 230.0;
	car.tire_pressure[1] = 228.0;
	car.tire_pressure[2] = 190.0;
	car.tire_pressure[3] = 231.0;
	car.brake_pressure[0] = 5100.0;
	car.brake_pressure[1] = 1.0;
	car.brake_air = 840.0;
	car.brake_heat = 311.0;
	car.pitch = 12.0;
	car.roll = -7.0;
	car.hydraulics = 25000.0;
	car.cabin_temperature = 21.0;
	car.outside_temperature = -8.0;
	car.odometer = 12345678.0;
	car.warnings = LRG_CAR_WARNING_OIL | LRG_CAR_WARNING_FUEL;
	car.lit[LRG_CAR_LOAD_LEFT] = 1.0;
	car.lit[LRG_CAR_LOAD_HIGH] = 0.8;
	/* all but VALUE */
	g_assert_cmpuint (G_N_ELEMENTS (cases), ==, LRG_GAUGE_SHOWS_LAMPS);
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgGauge) gauge = make (cases[i].shows, (LrgGaugeStyle) (i % 5));

		g_assert_cmpfloat_with_epsilon (lrg_gauge_find_value (cases[i].shows, &car), cases[i].is, 1e-9);
		lrg_gauge_set_value (gauge, lrg_gauge_find_value (cases[i].shows, &car));
		lrg_gauge_jump (gauge);
		g_assert_cmpfloat_with_epsilon (lrg_gauge_get_shown (gauge), cases[i].shown, 1e-6);
	}
	g_assert_cmpfloat (lrg_gauge_find_value (LRG_GAUGE_SHOWS_VALUE, &car), ==, 0.0);
	/* no wheels, no pressure */
	car.n_tires = 0;
	g_assert_cmpfloat (lrg_gauge_find_value (LRG_GAUGE_SHOWS_TIRE_PRESSURE, &car), ==, 0.0);
}

static void
test_wrong (void)
{
	LrgGaugeSpec good, spec;
	guint        i;

	lrg_gauge_spec_init (&good, LRG_GAUGE_SHOWS_SPEED, LRG_GAUGE_STYLE_CLASSIC);
	g_assert_true (lrg_gauge_spec_check (&good, NULL));
	for (i = 0; i < 15; i++)
	{
		g_autoptr(GError) error = NULL;

		spec = good;
		switch (i)
		{
		case 0: spec.scale = 0.0; break;
		case 1: spec.scale = NAN; break;
		case 2: spec.most = spec.least; break;
		case 3: spec.most = INFINITY; break;
		case 4: spec.red_above = NAN; break;
		case 5: spec.major = 0.0; break;
		case 6: spec.major = 1.0; break;
		case 7: spec.minor = 0; break;
		case 8: spec.sweep = 5.0; break;
		case 9: spec.sweep = 400.0; break;
		case 10: spec.digits = 4; break;
		case 11: spec.lag = -1.0; break;
		case 12: memset (spec.unit, 'x', sizeof spec.unit); break;
		case 13: spec.shape = LRG_GAUGE_SHAPE_ICONS; break;
		default: spec.style = (LrgGaugeStyle) 9; break;
		}
		g_assert_false (lrg_gauge_spec_check (&spec, &error));
		g_assert_error (error, LRG_GAUGE_ERROR, LRG_GAUGE_ERROR_SPEC);
		g_assert_null (lrg_gauge_new (&spec, NULL));
	}
}

/* A rev counter ends where the engine does. */
static void
test_fit (void)
{
	LrgMotorVehicleSpec car;
	LrgGaugeSpec        spec;
	gdouble             limit;

	lrg_motor_vehicle_spec_init (&car);
	for (limit = 2100.0; limit < 12000.0; limit += 700.0)
	{
		car.engine.limit_rpm = limit;
		lrg_gauge_spec_init (&spec, LRG_GAUGE_SHOWS_RPM, LRG_GAUGE_STYLE_RALLY);
		lrg_gauge_spec_fit (&spec, &car);
		g_assert_true (lrg_gauge_spec_check (&spec, NULL));
		g_assert_cmpfloat_with_epsilon (spec.red_above, limit * 0.001, 1e-9);
		g_assert_cmpfloat (spec.most, >=, limit * 0.00104 - 1e-6);
		g_assert_cmpfloat (spec.most, <=, limit * 0.00104 + spec.major);
		g_assert_cmpfloat (spec.most / spec.major, <=, 10.0);
	}
	/* a speedometer has nothing to do with the engine */
	lrg_gauge_spec_init (&spec, LRG_GAUGE_SHOWS_SPEED, LRG_GAUGE_STYLE_RALLY);
	lrg_gauge_spec_fit (&spec, &car);
	g_assert_cmpfloat (spec.most, ==, 220.0);
	/* an electric car: that of its motor */
	car.power = LRG_MOTOR_POWER_ELECTRIC;
	car.motor.limit_rpm = 15000.0;
	lrg_gauge_spec_init (&spec, LRG_GAUGE_SHOWS_RPM, LRG_GAUGE_STYLE_DIGITAL);
	lrg_gauge_spec_fit (&spec, &car);
	g_assert_cmpfloat_with_epsilon (spec.red_above, 15.0, 1e-9);
}

/* ==== the needle ==== */

static void
test_needle (void)
{
	g_autoptr(LrgGauge) slow = make (LRG_GAUGE_SHOWS_SPEED, LRG_GAUGE_STYLE_CLASSIC);
	g_autoptr(LrgGauge) fast = make (LRG_GAUGE_SHOWS_SPEED, LRG_GAUGE_STYLE_CLASSIC);
	LrgGaugeSpec        spec;
	gdouble             before = -1.0;
	guint               i;

	lrg_gauge_get_spec (slow, &spec);
	/* it begins at the lower end */
	g_assert_cmpfloat_with_epsilon (lrg_gauge_get_angle (slow), -135.0, 1e-9);
	lrg_gauge_set_value (slow, 110.0 / 3.6);
	lrg_gauge_set_value (fast, 110.0 / 3.6);
	g_assert_cmpfloat (lrg_gauge_get_shown (slow), ==, 0.0);
	/* one large step is as good as many small ones, and it never goes too far */
	for (i = 0; i < 150; i++)
	{
		(void) lrg_gauge_step (fast, 0.001);
		g_assert_cmpfloat (lrg_gauge_get_shown (fast), >, before);
		g_assert_cmpfloat (lrg_gauge_get_shown (fast), <=, 110.0);
		before = lrg_gauge_get_shown (fast);
	}
	(void) lrg_gauge_step (slow, 0.15);
	g_assert_cmpfloat_with_epsilon (lrg_gauge_get_shown (slow), lrg_gauge_get_shown (fast), 1e-6);
	/* nearly there after its lag */
	g_assert_cmpfloat (lrg_gauge_get_shown (slow), >, 0.97 * 110.0);
	lrg_gauge_jump (slow);
	g_assert_cmpfloat_with_epsilon (lrg_gauge_get_angle (slow), 0.0, 1e-6);
	/* a pin stops it a little beyond the end */
	lrg_gauge_set_value (slow, 1000.0);
	lrg_gauge_jump (slow);
	g_assert_cmpfloat (lrg_gauge_get_angle (slow), >, 135.0);
	g_assert_cmpfloat (lrg_gauge_get_angle (slow), <, 141.0);
	/* no number at all changes nothing */
	lrg_gauge_set_value (slow, NAN);
	lrg_gauge_jump (slow);
	g_assert_cmpfloat (lrg_gauge_get_angle (slow), <, 141.0);
}

/* A picture is only made anew when it is another one. */
static void
test_changes (void)
{
	g_autoptr(LrgGauge) gauge = make (LRG_GAUGE_SHOWS_VOLTS, LRG_GAUGE_STYLE_MODERN);
	g_autoptr(LrgGauge) gear = make (LRG_GAUGE_SHOWS_GEAR, LRG_GAUGE_STYLE_DIGITAL);
	guint               i, n = 0;

	lrg_gauge_set_value (gauge, 14.0);
	lrg_gauge_jump (gauge);
	g_assert_true (lrg_gauge_step (gauge, 1.0 / 60.0));
	for (i = 0; i < 100; i++)
		g_assert_false (lrg_gauge_step (gauge, 1.0 / 60.0));
	/* less than one can see */
	lrg_gauge_set_value (gauge, 14.002);
	for (i = 0; i < 100; i++)
		g_assert_false (lrg_gauge_step (gauge, 1.0 / 60.0));
	/* it moves, comes to rest and is left alone again */
	lrg_gauge_set_value (gauge, 11.0);
	for (i = 0; i < 300; i++)
		n += lrg_gauge_step (gauge, 1.0 / 60.0) ? 1 : 0;
	g_assert_cmpuint (n, >, 10);
	g_assert_cmpuint (n, <, 60);
	g_assert_false (lrg_gauge_step (gauge, 1.0 / 60.0));
	/* its lamps */
	lrg_gauge_set_light (gauge, 0.3);
	g_assert_true (lrg_gauge_step (gauge, 1.0 / 60.0));
	lrg_gauge_set_light (gauge, 0.3);
	g_assert_false (lrg_gauge_step (gauge, 1.0 / 60.0));
	/* a number is there at once */
	(void) lrg_gauge_step (gear, 1.0 / 60.0);
	lrg_gauge_set_value (gear, 2.0);
	g_assert_true (lrg_gauge_step (gear, 1.0 / 60.0));
	g_assert_cmpfloat (lrg_gauge_get_shown (gear), ==, 2.0);
}

/* ==== pictures ==== */

/* Every kind in every style and shape paints something, also at the ends, in a box of no
 * size and far off its scale.  No window is needed. */
static void
test_paint (void)
{
	g_autoptr(LrgPaintList) list = lrg_paint_list_new ();
	guint                   shows, style, shape, i;

	for (shows = 0; shows <= LRG_GAUGE_SHOWS_LAMPS; shows++)
		for (style = 0; style <= LRG_GAUGE_STYLE_TRUCK; style++)
			for (shape = 0; shape <= LRG_GAUGE_SHAPE_ICONS; shape++)
			{
				static const gdouble values[] = { -1e7, -1.0, 0.0, 0.4, 14.0, 90.0, 1e7 };
				g_autoptr(LrgGauge)  gauge = NULL;
				LrgGaugeSpec         spec;

				lrg_gauge_spec_init (&spec, (LrgGaugeShows) shows, (LrgGaugeStyle) style);
				spec.shape = (LrgGaugeShape) shape;
				if (!lrg_gauge_spec_check (&spec, NULL))
				{
					g_assert_cmpuint (shape, ==, LRG_GAUGE_SHAPE_ICONS);
					continue;
				}
				gauge = lrg_gauge_new (&spec, NULL);
				for (i = 0; i < G_N_ELEMENTS (values); i++)
				{
					lrg_gauge_set_value (gauge, values[i]);
					lrg_gauge_jump (gauge);
					lrg_paint_list_clear (list);
					lrg_gauge_paint (gauge, list, 10.0f, 10.0f, 200.0f, 100.0f);
					g_assert_cmpuint (lrg_paint_list_get_n_instances (list), >, 0);
				}
				lrg_paint_list_clear (list);
				lrg_gauge_paint (gauge, list, 10.0f, 10.0f, 0.0f, 100.0f);
				g_assert_cmpuint (lrg_paint_list_get_n_instances (list), ==, 0);
			}
}

/* ==== sets ==== */

static void
test_files (void)
{
	static const gchar *const names[] = { "street", "modern", "digital", "rally", "truck", "offroad", "machine" };
	g_autofree gchar         *folder = find_data ();
	g_autoptr(LrgPaintList)   list = lrg_paint_list_new ();
	guint                     i, k;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autofree gchar      *path = g_strdup_printf ("%s/%s.gauges.yaml", folder, names[i]);
		g_autoptr(GError)      error = NULL;
		g_autoptr(LrgGaugeSet) set = lrg_gauge_set_new_from_file (path, &error);
		LrgCarReading          car;
		gdouble                wide, high;

		g_assert_no_error (error);
		g_assert_nonnull (set);
		lrg_gauge_set_get_size (set, &wide, &high);
		g_assert_cmpfloat (wide, >, high);
		g_assert_cmpuint (lrg_gauge_set_get_n_gauges (set), >=, 4);
		g_assert_null (lrg_gauge_set_find (set, "nothing"));
		g_assert_null (lrg_gauge_set_get_gauge (set, lrg_gauge_set_get_n_gauges (set)));
		memset (&car, 0, sizeof car);
		car.motor.rpm = 2000.0;
		lrg_gauge_set_set_reading (set, &car);
		lrg_gauge_set_set_light (set, 0.5);
		for (k = 0; k < 120; k++)
			(void) lrg_gauge_set_step (set, 1.0 / 60.0);
		if (lrg_gauge_set_find (set, "revs") != NULL)
			g_assert_cmpfloat_with_epsilon (lrg_gauge_get_shown (lrg_gauge_set_find (set, "revs")), 2.0, 0.001);
		lrg_gauge_set_jump (set);
		(void) lrg_gauge_set_step (set, 1.0);
		g_assert_false (lrg_gauge_set_step (set, 1.0));
		lrg_paint_list_clear (list);
		lrg_gauge_set_paint (set, list, 0.0f, 0.0f, 800.0f, 300.0f);
		g_assert_cmpuint (lrg_paint_list_get_n_instances (list), >, 50);
	}
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_gauge_set_new_from_file ("/no/such.gauges.yaml", &error));
		g_assert_error (error, G_FILE_ERROR, G_FILE_ERROR_NOENT);
	}
}

static void
test_yaml (void)
{
	static const gchar good[] =
		"size: [4, 2]\nstyle: rally\nback: [0.1, 0.1, 0.1]\ncorner: 0.2\ngauges:\n"
		"  - {name: a, shows: speed, at: [0, 0, 2, 2], scale: 2.237, most: 140, unit: mph, minor: 2, digits: 1, lag: 0.5, red_above: 120, start: -90, sweep: 180}\n"
		"  - {shows: value, style: digital, shape: bar, at: [2, 0, 2, 1], ends: [LOW, HIGH]}\n";
	static const gchar *const wrong[] = {
		"[1, 2]", "size: [4, 2]", "gauges: [{shows: rpm, at: [0, 0, 1, 1]}]", "size: [4, 0]\ngauges: [{shows: rpm, at: [0, 0, 1, 1]}]", "size: [4, 2]\ngauges: []",
		"size: [4, 2]\nsyle: rally\ngauges: [{shows: rpm, at: [0, 0, 1, 1]}]", "size: [4, 2]\nback: [2, 0, 0]\ngauges: [{shows: rpm, at: [0, 0, 1, 1]}]",
		"size: [4, 2]\ngauges: [{at: [0, 0, 1, 1]}]", "size: [4, 2]\ngauges: [{shows: rpm}]", "size: [4, 2]\ngauges: [{shows: rpms, at: [0, 0, 1, 1]}]",
		"size: [4, 2]\ngauges: [{shows: rpm, at: [0, 0, 1]}]", "size: [4, 2]\ngauges: [{shows: rpm, at: [0, 0, 1, -1]}]",
		"size: [4, 2]\ngauges: [{shows: rpm, at: [0, 0, 1, 1], red: 5}]", "size: [4, 2]\ngauges: [{shows: rpm, at: [0, 0, 1, 1], most: -5}]",
		"size: [4, 2]\ngauges: [{shows: rpm, at: [0, 0, 1, 1], minor: 0}]", "size: [4, 2]\ngauges: [{shows: rpm, at: [0, 0, 1, 1], ends: [A]}]",
		"size: [4, 2]\ngauges: [{shows: rpm, at: [0, 0, 1, 1], unit: a word that is far too long}]", "size: [4, 2]\ngauges: [{shows: rpm, at: [0, 0, 1, 1], major: many}]",
		"size: [4, 2\n"
	};
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgGaugeSet) set = lrg_gauge_set_new_from_data (good, -1, "good", &error);
	LrgGaugeSpec           spec;
	guint                  i;

	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gauge_set_get_n_gauges (set), ==, 2);
	lrg_gauge_get_spec (lrg_gauge_set_find (set, "a"), &spec);
	g_assert_cmpint (spec.style, ==, LRG_GAUGE_STYLE_RALLY);
	g_assert_cmpfloat (spec.scale, ==, 2.237);
	g_assert_cmpfloat (spec.most, ==, 140.0);
	/* the numbers fit the new range */
	g_assert_cmpfloat (spec.major, ==, 20.0);
	g_assert_cmpstr (spec.unit, ==, "mph");
	lrg_gauge_get_spec (lrg_gauge_set_get_gauge (set, 1), &spec);
	g_assert_cmpint (spec.style, ==, LRG_GAUGE_STYLE_DIGITAL);
	g_assert_cmpint (spec.shape, ==, LRG_GAUGE_SHAPE_BAR);
	g_assert_cmpstr (spec.ends[1], ==, "HIGH");
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError) why = NULL;

		if (lrg_gauge_set_new_from_data (wrong[i], -1, NULL, &why) != NULL)
			g_error ("this is read: %s", wrong[i]);
		g_assert_error (why, LRG_GAUGE_ERROR, LRG_GAUGE_ERROR_FILE);
	}
}

/* The block of the guide under the heading with this CUSTOM_ID. */
static gchar *
read_guide (const gchar *id)
{
	g_autofree gchar  *page = g_test_build_filename (G_TEST_DIST, "..", "docs", "guides", "dashboard.org", NULL);
	g_autofree gchar  *mark = g_strdup_printf (":CUSTOM_ID: %s\n", id);
	g_autofree gchar  *text = NULL;
	g_autoptr(GError)  error = NULL;
	const gchar       *from, *to;

	g_assert_true (g_file_get_contents (page, &text, NULL, &error));
	g_assert_no_error (error);
	from = strstr (text, mark);
	g_assert_nonnull (from);
	from = strstr (from, "#+begin_src yaml");
	g_assert_nonnull (from);
	from = strchr (from, '\n') + 1;
	to = strstr (from, "#+end_src");
	g_assert_nonnull (to);
	return g_strndup (from, (gsize) (to - from));
}

static void
test_guide (void)
{
	g_autofree gchar             *file = read_guide ("dashboard-cluster");
	g_autofree gchar             *nodes = read_guide ("dashboard-one");
	g_autofree gchar             *text = g_strconcat ("type: level\nname: guide\nnodes:\n", nodes, NULL);
	g_autofree gchar             *data = g_test_build_filename (G_TEST_DIST, "..", "data", "vehicles", NULL);
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgGaugeSet)        set = lrg_gauge_set_new_from_data (file, -1, "guide", &error);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	LrgComponent                 *car, *revs, *speed;
	gfloat                        goes, turns;
	guint                         i;

	g_assert_no_error (error);
	g_assert_cmpuint (lrg_gauge_set_get_n_gauges (set), ==, 5);
	level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	g_assert_no_error (error);
	g_setenv ("LRG_VEHICLE_PATH", data, TRUE);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	car = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Car"), LRG_TYPE_MOTOR_VEHICLE_COMPONENT);
	revs = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "dial-revs"), LRG_TYPE_GAUGE_COMPONENT);
	speed = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "dial-speed"), LRG_TYPE_GAUGE_COMPONENT);
	g_object_set (car, "throttle", 0.5f, NULL);
	for (i = 0; i < 300; i++)
		lrg_world3d_step (world, TEST_CAR_STEP);
	g_object_get (car, "speed", &goes, "rpm", &turns, NULL);
	g_assert_cmpfloat (goes, >, 5.0f);
	g_assert_cmpfloat_with_epsilon (lrg_gauge_get_shown (lrg_gauge_set_get_gauge (lrg_gauge_component_get_set (LRG_GAUGE_COMPONENT (speed)), 0)), goes * 3.6, 4.0);
	g_assert_cmpfloat_with_epsilon (lrg_gauge_get_shown (lrg_gauge_set_get_gauge (lrg_gauge_component_get_set (LRG_GAUGE_COMPONENT (revs)), 0)), turns * 0.001, 0.4);
	g_unsetenv ("LRG_VEHICLE_PATH");
}

/* Those that show a value of the game keep it. */
static void
test_by_hand (void)
{
	g_autoptr(LrgGaugeSet)   set = lrg_gauge_set_new (2.0, 1.0);
	g_autoptr(LrgGauge)      own = make (LRG_GAUGE_SHOWS_VALUE, LRG_GAUGE_STYLE_TRUCK);
	g_autoptr(LrgGauge)      fuel = make (LRG_GAUGE_SHOWS_FUEL, LRG_GAUGE_STYLE_TRUCK);
	g_autoptr(LrgGaugePanel) panel = NULL;
	g_autoptr(LrgCanvas)     canvas = lrg_canvas_new ();
	g_autoptr(LrgPaintList)  list = lrg_paint_list_new ();
	g_autoptr(LrgGaugeSet)   got = NULL;
	LrgCarReading            car;

	lrg_gauge_set_add (set, "own", own, 0.0, 0.0, 1.0, 1.0);
	lrg_gauge_set_add (set, NULL, fuel, 1.0, 0.0, 1.0, 1.0);
	lrg_gauge_set_value (own, 42.0);
	memset (&car, 0, sizeof car);
	car.fuel = 0.75;
	lrg_gauge_set_set_reading (set, &car);
	lrg_gauge_set_jump (set);
	g_assert_cmpfloat (lrg_gauge_get_shown (own), ==, 42.0);
	g_assert_cmpfloat (lrg_gauge_get_shown (fuel), ==, 0.75);

	panel = lrg_gauge_panel_new (set);
	g_assert_true (lrg_gauge_panel_get_set (panel) == set);
	g_object_get (panel, "set", &got, NULL);
	g_assert_true (got == set);
	lrg_widget_set_width (LRG_WIDGET (panel), 400.0f);
	lrg_widget_set_height (LRG_WIDGET (panel), 200.0f);
	LRG_WIDGET_GET_CLASS (panel)->paint (LRG_WIDGET (panel), list);
	g_assert_cmpuint (lrg_paint_list_get_n_instances (list), >, 20);
	lrg_gauge_panel_set_set (panel, NULL);
	lrg_paint_list_clear (list);
	LRG_WIDGET_GET_CLASS (panel)->paint (LRG_WIDGET (panel), list);
	g_assert_cmpuint (lrg_paint_list_get_n_instances (list), ==, 0);
}

/* ==== on a dashboard ==== */

static LrgGaugeComponent *
add_dial (TestCar     *car,
          const gchar *name,
          const gchar *value)
{
	g_autoptr(LrgEntity3D)       entity = lrg_entity3d_new ();
	g_autoptr(LrgGaugeComponent) dial = lrg_gauge_component_new (LRG_GAUGE_SHOWS_RPM, LRG_GAUGE_STYLE_CLASSIC);

	if (name != NULL)
		g_object_set (dial, name, value, NULL);
	(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (dial));
	lrg_entity3d_add_child (car->entity, entity);
	return dial;
}

static void
test_dashboard (void)
{
	TestCar             car;
	LrgGaugeComponent  *dial, *one, *lost;
	LrgGaugeSpec        spec;
	LrgMotorReading     now;
	LrgMotorVehicleSpec of;
	g_autofree gchar   *folder = find_data ();
	g_autofree gchar   *path = g_build_filename (folder, "street.gauges.yaml", NULL);
	guint               i;

	test_car_open (&car, NULL, NULL);
	dial = add_dial (&car, NULL, NULL);
	one = add_dial (&car, "file", path);
	g_object_set (one, "gauge", "speed", NULL);
	lost = add_dial (&car, "file", "./nothing.gauges.yaml");
	test_car_play (&car, 60);
	lrg_motor_vehicle_get_spec (car.vehicle, &of);
	lrg_gauge_get_spec (lrg_gauge_set_get_gauge (lrg_gauge_component_get_set (dial), 0), &spec);
	g_assert_cmpfloat_with_epsilon (spec.red_above, of.engine.limit_rpm * 0.001, 1e-9);
	g_assert_null (lrg_gauge_component_get_set (lost));
	g_object_set (car.is, "throttle", 0.6f, NULL);
	for (i = 0; i < 180; i++)
	{
		gdouble shown;

		test_car_play (&car, 1);
		lrg_motor_vehicle_read (car.vehicle, &now);
		shown = lrg_gauge_get_shown (lrg_gauge_set_get_gauge (lrg_gauge_component_get_set (dial), 0));
		/* behind it by no more than its lag */
		g_assert_cmpfloat (fabs (shown - now.rpm * 0.001), <, 0.9);
	}
	g_assert_cmpuint (lrg_gauge_set_get_n_gauges (lrg_gauge_component_get_set (one)), ==, 1);
	g_assert_cmpfloat (lrg_gauge_get_shown (lrg_gauge_set_get_gauge (lrg_gauge_component_get_set (one), 0)), >, 10.0);
	g_assert_cmpfloat_with_epsilon (lrg_gauge_get_shown (lrg_gauge_set_find (lrg_gauge_component_get_set (one), "speed")), fabs (now.dial_speed) * 3.6, 3.0);
	/* the key is off: the needle falls when the engine stands */
	g_object_set (car.is, "throttle", 0.0f, "brake", 1.0f, "ignition", FALSE, NULL);
	test_car_play (&car, 900);
	g_assert_cmpfloat (lrg_gauge_get_shown (lrg_gauge_set_get_gauge (lrg_gauge_component_get_set (dial), 0)), <, 0.05);
	/* another property makes another gauge */
	g_object_set (dial, "shows", LRG_GAUGE_SHOWS_SPEED, "most", 90.0f, "unit", "KMH", "red-above", 80.0f, "major", 15.0f, NULL);
	test_car_play (&car, 2);
	lrg_gauge_get_spec (lrg_gauge_set_get_gauge (lrg_gauge_component_get_set (dial), 0), &spec);
	g_assert_cmpfloat (spec.most, ==, 90.0);
	g_assert_cmpfloat (spec.major, ==, 15.0);
	g_assert_cmpfloat (spec.red_above, ==, 80.0);
	g_assert_cmpstr (spec.unit, ==, "KMH");
	test_car_close (&car);
}

/* The screen of an excavator, without any car. */
static void
test_machine (void)
{
	static const gchar yaml[] =
		"type: level\nname: pit\nnodes:\n"
		"  - name: Digger\n"
		"    transform: {location: [0, 0, 0], rotation: [0, 0, 0.2]}\n"
		"    components:\n"
		"      - {type: hydraulics3d, props: {pressure: 250}}\n"
		"    children:\n"
		"      - name: Screen\n"
		"        components:\n"
		"          - {type: gauge3d, props: {file: \"%s\"}}\n"
		"      - name: Other\n"
		"        components:\n"
		"          - {type: gauge3d, props: {shows: value}}\n";
	g_autofree gchar             *folder = find_data ();
	g_autofree gchar             *whole = g_canonicalize_filename (folder, NULL);
	g_autofree gchar             *path = g_build_filename (whole, "machine.gauges.yaml", NULL);
	g_autofree gchar             *text = g_strdup_printf (yaml, path);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	LrgGaugeComponent            *screen;
	LrgComponent                 *pump;
	LrgGaugeSet                  *set;
	gfloat                        feed;
	guint                         i;

	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	screen = (LrgGaugeComponent *) lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Screen"), LRG_TYPE_GAUGE_COMPONENT);
	pump = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Digger"), LRG_TYPE_HYDRAULICS_COMPONENT);
	for (i = 0; i < 120; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	set = lrg_gauge_component_get_set (screen);
	g_object_get (pump, "feed", &feed, NULL);
	g_assert_cmpfloat_with_epsilon (lrg_gauge_get_shown (lrg_gauge_set_find (set, "pressure")), feed, 1.0);
	g_assert_cmpfloat_with_epsilon (lrg_gauge_get_shown (lrg_gauge_set_find (set, "pitch")), 0.2 * 180.0 / G_PI, 0.1);
	g_assert_cmpfloat_with_epsilon (lrg_gauge_get_shown (lrg_gauge_set_find (set, "roll")), 0.0, 0.1);
	g_assert_cmpfloat (lrg_gauge_get_shown (lrg_gauge_set_find (set, "speed")), ==, 0.0);
}

/* Nothing of the car knows that it has a dashboard. */
static void
test_only_looks (void)
{
	g_autoptr(GBytes) with = NULL;
	g_autoptr(GBytes) without = NULL;
	guint             i;

	for (i = 0; i < 2; i++)
	{
		TestCar car;

		test_car_open (&car, NULL, NULL);
		if (i == 1)
			(void) add_dial (&car, NULL, NULL);
		g_object_set (car.is, "throttle", 0.5f, "steer", 0.1f, NULL);
		test_car_play (&car, 240);
		*(i == 0 ? &without : &with) = test_car_save (&car);
		test_car_close (&car);
	}
	g_assert_true (g_bytes_equal (with, without));
}

/* The dial in the picture of a level is another one when its needle has moved. */
static void
test_picture (void)
{
	g_autoptr(GrlWindow)          window = NULL;
	g_autoptr(LrgWorld3D)         world = NULL;
	g_autoptr(LrgEntity3D)        entity = NULL;
	g_autoptr(LrgGaugeComponent)  dial = NULL;
	g_autoptr(LrgWorld3DRenderer) renderer = NULL;
	g_autoptr(LrgCamera3D)        camera = NULL;
	g_autoptr(GrlRenderTexture)   canvas = NULL;
	guint                         frame, round, red[2] = { 0, 0 };
	gdouble                       middle[2] = { 0.0, 0.0 };

	if (g_getenv ("DISPLAY") == NULL)
	{
		g_test_skip ("no display");
		return;
	}
	window = grl_window_new (256, 256, "gauges");
	if (window == NULL || !grl_window_is_ready (window))
	{
		g_test_skip ("no window");
		return;
	}
	world = lrg_world3d_new ();
	entity = lrg_entity3d_new ();
	dial = lrg_gauge_component_new (LRG_GAUGE_SHOWS_VALUE, LRG_GAUGE_STYLE_DIGITAL);
	g_object_set (dial, "width", 1.0f, "height", 1.0f, "pixels", 256u, "glow", 2.0f, NULL);
	(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (dial));
	lrg_world3d_add_entity (world, entity);
	renderer = lrg_world3d_renderer_new ();
	canvas = grl_render_texture_new (256, 256);
	camera = lrg_camera3d_new ();
	/* from +Y, with +X up in the picture */
	lrg_camera3d_set_position_xyz (camera, 0.0f, 1.3f, 0.0f);
	lrg_camera3d_set_target_xyz (camera, 0.0f, 0.0f, 0.0f);
	lrg_camera3d_set_up_xyz (camera, 1.0f, 0.0f, 0.0f);
	lrg_camera3d_set_fovy (camera, 45.0f);
	for (round = 0; round < 2; round++)
	{
		g_autoptr(GrlImage)   image = NULL;
		g_autoptr(GrlTexture) seen = NULL;
		gint                  x, y;

		for (frame = 0; frame < 40; frame++)
		{
			LrgGaugeSet *set = lrg_gauge_component_get_set (dial);

			lrg_gauge_set_value (lrg_gauge_set_get_gauge (set, 0), round == 0 ? 25.0 : 90.0);
			lrg_world3d_step (world, 1.0f / 60.0f);
			grl_window_begin_drawing (window);
			lrg_world3d_renderer_render (renderer, world, camera, canvas, 0, 0);
			grl_window_end_drawing (window);
		}
		seen = grl_render_texture_get_texture (canvas);
		image = grl_texture_to_image (seen);
		for (y = 0; y < 256; y++)
			for (x = 0; x < 256; x++)
			{
				g_autoptr(GrlColor) is = grl_image_get_pixel (image, x, y);

				/* the light of its blocks */
				if (is->g > is->r + 90)
				{
					red[round]++;
					middle[round] += x;
				}
			}
	}
	/* more blocks shine, and they go on to the right side */
	g_assert_cmpuint (red[0], >, 200);
	g_assert_cmpuint (red[1], >, red[0] + red[0] / 3);
	g_assert_cmpfloat (middle[0] / red[0], <, middle[1] / red[1] - 5.0);
}

int
main (int    argc,
      char **argv)
{
	g_autoptr(GError) error = NULL;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_assert_no_error (error);
	g_test_add_func ("/gauges/values", test_values);
	g_test_add_func ("/gauges/wrong", test_wrong);
	g_test_add_func ("/gauges/fit", test_fit);
	g_test_add_func ("/gauges/needle", test_needle);
	g_test_add_func ("/gauges/changes", test_changes);
	g_test_add_func ("/gauges/paint", test_paint);
	g_test_add_func ("/gauges/files", test_files);
	g_test_add_func ("/gauges/yaml", test_yaml);
	g_test_add_func ("/gauges/by-hand", test_by_hand);
	g_test_add_func ("/gauges/dashboard", test_dashboard);
	g_test_add_func ("/gauges/guide", test_guide);
	g_test_add_func ("/gauges/machine", test_machine);
	g_test_add_func ("/gauges/only-looks", test_only_looks);
	g_test_add_func ("/gauges/gpu/picture", test_picture);
	return g_test_run ();
}
