/* test-crash-test.c - the crash hall for a vehicle file
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

static LrgCrashTest *
make (const gchar *name)
{
	g_autofree gchar             *path = g_strdup_printf ("../data/vehicles/%s/%s.vehicle.yaml", name, name);
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	g_autofree gchar             *file = g_test_build_filename (G_TEST_DIST, path, NULL);

	def = lrg_motor_vehicle_def_new_from_file (file, &error);
	g_assert_no_error (error);
	return lrg_crash_test_new (def);
}

static void
crash (LrgCrashTest            *hall,
       const LrgCrashTestSetup *setup,
       LrgCrashTestResult      *out,
       const gchar             *says)
{
	g_autoptr(GError)          error = NULL;
	g_autofree gchar          *broken = NULL;

	g_assert_true (lrg_crash_test_run (hall, setup, &error));
	g_assert_no_error (error);
	lrg_crash_test_get_result (hall, out);
	broken = g_strjoinv (" ", (gchar **) lrg_crash_test_get_broken (hall));
	g_test_message ("driver: HIC %.0f, chest %.0f g, %.0f mm, neck %.0f and -%.0f N, thigh %.0f N, risk %.2f; passenger: HIC %.0f, risk %.2f", out->people[0].hic15, out->people[0].chest, 1000.0 * out->people[0].deflection, out->people[0].neck_tension,
	                out->people[0].neck_compression, out->people[0].femur, out->risk[0], out->people[1].hic15, out->risk[1]);
	g_test_message ("%s: %.0f g, %.0f g for %.0f ms, back at %.1f m/s, %.2f %.2f %.2f %.2f m shorter, %.0f kJ; %s", says, out->hardest, out->mean, 1000.0 * out->lasted, out->back,
	                out->crush[0], out->crush[1], out->crush[2], out->crush[3], out->bent / 1000.0, broken);
}

/* 56 km/h, with and without a frame: what is lost in speed is under the curve. */
static void
test_wall (void)
{
	g_autoptr(LrgCrashTest) hall = make ("hatchback");
	LrgCrashTestSetup       setup;
	LrgCrashTestResult      soft, stiff, none;
	const gfloat           *curve;
	gdouble                 sum = 0.0, hardest = 0.0;
	guint                   n, i;

	/* nothing yet */
	lrg_crash_test_get_result (hall, &none);
	g_assert_cmpfloat (none.hardest, ==, 0.0);
	g_assert_null (lrg_crash_test_get_curve (hall, &n));
	g_assert_cmpuint (n, ==, 0);
	g_assert_null (lrg_crash_test_get_broken (hall)[0]);

	lrg_crash_test_setup_init (&setup);
	crash (hall, &setup, &soft, "wall");
	g_assert_cmpfloat (soft.hardest, >, 18.0);
	g_assert_cmpfloat (soft.hardest, <, 40.0);
	g_assert_cmpfloat (soft.crush[0], >, 0.45);
	g_assert_cmpfloat (fabs (soft.crush[1]), <, 0.02);
	g_assert_cmpfloat (soft.back, >, -0.1);
	g_assert_cmpfloat (soft.back, <, 2.0);
	curve = lrg_crash_test_get_curve (hall, &n);
	g_assert_cmpuint (n, >=, (guint) (0.8 * LRG_CRASH_TEST_RATE) - 1);
	for (i = 0; i < n; i++)
	{
		sum += (gdouble) curve[i] * 9.81 / LRG_CRASH_TEST_RATE;
		hardest = MAX (hardest, (gdouble) curve[i]);
	}
	g_assert_cmpfloat_with_epsilon (sum, setup.speed + soft.back, 0.3);
	g_assert_cmpfloat (hardest, ==, soft.hardest);
	/* most of what it moved with went into the frame */
	g_assert_cmpfloat (soft.bent, >, 0.4 * 0.5 * 1000.0 * setup.speed * setup.speed);

	g_assert_true (g_strv_contains (lrg_crash_test_get_broken (hall), "cooling/radiator"));
	g_assert_cmpfloat (lrg_crash_test_get_amount (hall, "cooling/radiator"), >, 0.5);
	g_assert_cmpfloat (lrg_crash_test_get_amount (hall, "nothing/of-that"), ==, 0.0);

	setup.yields = FALSE;
	crash (hall, &setup, &stiff, "without a frame");
	g_assert_cmpfloat (stiff.hardest, >, 3.0 * soft.hardest);
	g_assert_cmpfloat (stiff.lasted, <, soft.lasted);
	g_assert_cmpfloat (stiff.crush[0], ==, 0.0);
	g_assert_null (lrg_crash_test_get_broken (hall)[0]);
}

/* The same numbers each time, in another hall too. */
static void
test_again (void)
{
	g_autoptr(LrgCrashTest) one = make ("coupe");
	g_autoptr(LrgCrashTest) two = make ("coupe");
	LrgCrashTestSetup       setup;
	LrgCrashTestResult      a, b;

	lrg_crash_test_setup_init (&setup);
	setup.speed = 12.0;
	setup.overlap = 0.4;
	crash (one, &setup, &a, "once");
	crash (one, &setup, &a, "and again");
	crash (two, &setup, &b, "elsewhere");
	g_assert_cmpmem (&a, sizeof a, &b, sizeof b);
}

/* A belt is worth it, and so is a frame that yields. */
static void
test_people (void)
{
	g_autoptr(LrgCrashTest) hall = make ("hatchback");
	LrgCrashTestSetup       setup;
	LrgCrashTestResult      belted, loose, stiff;
	guint                   i;

	lrg_crash_test_setup_init (&setup);
	crash (hall, &setup, &belted, "belted");
	setup.belted = FALSE;
	crash (hall, &setup, &loose, "unbelted");
	setup.belted = TRUE;
	setup.yields = FALSE;
	crash (hall, &setup, &stiff, "belted in a stiff car");
	for (i = 0; i < LRG_OCCUPANT_SEAT_LAST; i++)
	{
		g_assert_cmpfloat (belted.risk[i], <, 0.25);
		g_assert_cmpfloat (loose.risk[i], >, belted.risk[i]);
		g_assert_cmpfloat (stiff.risk[i], >, 2.0 * belted.risk[i]);
		g_assert_cmpfloat (belted.people[i].shoulder_belt, >, 1000.0);
		g_assert_cmpfloat (loose.people[i].shoulder_belt, ==, 0.0);
	}
}

/* What is hit is what gets shorter, and part of the front jams the door behind it. */
static void
test_sides (void)
{
	static const gchar *const names[4] = { "front", "rear", "left", "right" };
	g_autoptr(LrgCrashTest)   hall = make ("hatchback");
	LrgCrashTestSetup         setup;
	LrgCrashTestResult        is;
	guint                     side, k;

	lrg_crash_test_setup_init (&setup);
	for (side = 0; side < 4; side++)
	{
		setup.side = (LrgCrashSide) side;
		setup.speed = side < 2 ? 12.0 : 8.0;
		crash (hall, &setup, &is, names[side]);
		for (k = 0; k < 4; k++)
			if (k != side)
				g_assert_cmpfloat (is.crush[side], >, 2.0 * fabs (is.crush[k]));
		/* the seat catches them from behind; their head does not get to the roof */
		if (side == LRG_CRASH_SIDE_REAR)
			g_assert_cmpfloat (is.people[0].neck_compression, <, 1500.0);
	}
	setup.side = LRG_CRASH_SIDE_FRONT;
	setup.speed = 50.0 / 3.6;
	setup.overlap = 0.4;
	for (k = 0; k < 2; k++)
	{
		setup.from_right = k == 1;
		crash (hall, &setup, &is, k == 0 ? "two fifths, left" : "two fifths, right");
		g_assert_cmpfloat (lrg_crash_test_get_amount (hall, k == 0 ? "body/door-left" : "body/door-right"), >=, 0.5);
		g_assert_cmpfloat (lrg_crash_test_get_amount (hall, k == 0 ? "body/door-right" : "body/door-left"), <, 0.5);
	}
}

/* A light block goes away, a heavy one is a wall, and two alike are a wall to each other. */
static void
test_obstacles (void)
{
	g_autoptr(LrgCrashTest) hall = make ("hatchback");
	LrgCrashTestSetup       setup;
	LrgCrashTestResult      wall, light, heavy, other;

	lrg_crash_test_setup_init (&setup);
	setup.speed = 12.0;
	crash (hall, &setup, &wall, "wall");
	setup.obstacle = LRG_CRASH_OBSTACLE_BLOCK;
	setup.mass = 300.0;
	crash (hall, &setup, &light, "300 kg");
	setup.mass = 100000.0;
	crash (hall, &setup, &heavy, "100 t");
	setup.obstacle = LRG_CRASH_OBSTACLE_VEHICLE;
	crash (hall, &setup, &other, "itself");
	/* it goes on with most of its speed */
	g_assert_cmpfloat (light.back, <, -5.0);
	g_assert_cmpfloat (light.crush[0], <, 0.8 * wall.crush[0]);
	g_assert_cmpfloat_with_epsilon (heavy.crush[0], wall.crush[0], 0.08);
	g_assert_cmpfloat_with_epsilon (other.crush[0], wall.crush[0], 0.15);
	g_assert_cmpfloat (fabs (other.back), <, 2.5);
}

/* Out of its range, no number at all, and a vehicle that falls over. */
static void
test_wrong (void)
{
	static const gchar            tall[] = "name: Tall\nmass: 1000\ncenter: [0, 1, 1.5]\naxles:\n  - {along: 0.2, suspension: {track: 0.3}}\n  - {along: -0.2, suspension: {track: 0.3}}\n";
	g_autoptr(LrgCrashTest)       hall = make ("hatchback");
	g_autoptr(LrgCrashTest)       falls = NULL;
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	g_autoptr(GError)             error = NULL;
	LrgCrashTestSetup             setup;
	LrgCrashTestResult            was, is;
	guint                         i;

	lrg_crash_test_setup_init (&setup);
	setup.speed = 5.0;
	crash (hall, &setup, &was, "before");
	for (i = 0; i < 10; i++)
	{
		lrg_crash_test_setup_init (&setup);
		if (i == 0)
			setup.speed = 1.0;
		else if (i == 1)
			setup.speed = (gdouble) NAN;
		else if (i == 2)
			setup.overlap = 0.0;
		else if (i == 3)
			setup.mass = -1.0;
		else if (i == 4)
			setup.seconds = 100.0;
		else if (i == 5)
			setup.side = (LrgCrashSide) 9;
		else if (i == 6)
			setup.obstacle = (LrgCrashObstacle) 7;
		else if (i == 7)
			setup.half[1] = 0.5;
		else if (i == 8)
			setup.half[0] = setup.half[1] = setup.half[2] = 0.5, setup.middle[0] = 1e9;
		else
			setup.speed = (gdouble) INFINITY;
		g_assert_false (lrg_crash_test_run (hall, &setup, &error));
		g_assert_error (error, LRG_CRASH_TEST_ERROR, LRG_CRASH_TEST_ERROR_SETUP);
		g_clear_error (&error);
	}
	/* the last one stays */
	lrg_crash_test_get_result (hall, &is);
	g_assert_cmpmem (&is, sizeof is, &was, sizeof was);

	def = lrg_motor_vehicle_def_new_from_data (tall, -1, NULL, &error);
	g_assert_no_error (error);
	falls = lrg_crash_test_new (def);
	lrg_crash_test_setup_init (&setup);
	/* its box is a pole that lies in the road */
	setup.half[0] = setup.half[2] = 0.2;
	setup.half[1] = 0.5;
	setup.middle[0] = 0.0;
	setup.middle[1] = -0.4;
	setup.middle[2] = 0.6;
	g_assert_false (lrg_crash_test_run (falls, &setup, &error));
	g_assert_error (error, LRG_CRASH_TEST_ERROR, LRG_CRASH_TEST_ERROR_VEHICLE);
}

/* The box of its own: twice as long before its axles has as much more to fold. */
static void
test_box (void)
{
	g_autoptr(LrgCrashTest) hall = make ("hatchback");
	LrgCrashTestSetup       setup;
	LrgCrashTestResult      is;

	lrg_crash_test_setup_init (&setup);
	setup.half[0] = 1.85;
	setup.half[1] = 0.4;
	setup.half[2] = 0.8;
	setup.middle[1] = 0.75;
	crash (hall, &setup, &is, "a box of its own");
	g_assert_cmpfloat (is.hardest, >, 15.0);
	g_assert_cmpfloat (is.hardest, <, 45.0);
	g_assert_cmpint (g_type_from_name ("LrgCrashSide"), ==, 0);
	g_assert_true (g_type_is_a (LRG_TYPE_CRASH_SIDE, G_TYPE_ENUM));
	g_assert_true (g_type_is_a (LRG_TYPE_CRASH_OBSTACLE, G_TYPE_ENUM));
}

/* All that is shipped can be crashed, and who sits in it has a seat there. */
static void
test_shipped (void)
{
	static const gchar *const names[] = { "hatchback", "coupe", "dragster", "offroader", "truck6x6", "truck6x4", "trailer-semi", "trailer-drawbar" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autoptr(LrgCrashTest) hall = make (names[i]);
		LrgCrashTestSetup       setup;
		LrgCrashTestResult      is;

		lrg_crash_test_setup_init (&setup);
		setup.speed = 50.0 / 3.6;
		crash (hall, &setup, &is, names[i]);
		g_assert_cmpfloat (is.hardest, >, 8.0);
		g_assert_cmpfloat (is.hardest, <, 80.0);
		g_assert_cmpfloat (is.crush[0], >, 0.2);
		g_assert_cmpfloat (is.crush[0], <, 1.2);
		/* a trailer has nobody in it, and neither bonnet nor radiator */
		g_assert_true ((is.people[0].hic15 > 0.0) == (i < 6));
		g_assert_true (g_strv_contains (lrg_crash_test_get_broken (hall), "body/bonnet") == (i < 6));
		g_assert_true (g_strv_contains (lrg_crash_test_get_broken (hall), "cooling/radiator") == (i < 6));
		/* with belts and at this speed most walk away */
		g_assert_cmpfloat (is.risk[0], <, 0.3);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/crash-test/wall", test_wall);
	g_test_add_func ("/crash-test/again", test_again);
	g_test_add_func ("/crash-test/people", test_people);
	g_test_add_func ("/crash-test/sides", test_sides);
	g_test_add_func ("/crash-test/obstacles", test_obstacles);
	g_test_add_func ("/crash-test/wrong", test_wrong);
	g_test_add_func ("/crash-test/box", test_box);
	g_test_add_func ("/crash-test/shipped", test_shipped);
	return g_test_run ();
}
