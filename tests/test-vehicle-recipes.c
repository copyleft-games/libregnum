/* test-vehicle-recipes.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The recipes of docs/guides/vehicle-recipes.org, read from that page and driven: each
 * does what is written beside it.  So does the car of docs/guides/build-a-vehicle.org,
 * with its level.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

typedef struct
{
	LrgDynamicsWorld *world;
	guint             body;
	LrgMotorVehicle  *car;
	LrgMotorControls  pedals;
	gdouble           left;             /* friction under the wheels of each side, and of the first axle */
	gdouble           right;
	gdouble           front;
	gfloat            at[3];
	gfloat            ahead[3];
	gfloat            nose;             /* rad */
} Drive;

static void
under (LrgMotorVehicle *vehicle,
       const LrgRayHit *hit,
       LrgMotorGround  *ground,
       gpointer         user_data)
{
	const Drive *drive = (const Drive *) user_data;

	ground->friction = hit->point[2] < drive->at[2] ? drive->left : drive->right;
	if (hit->point[0] > drive->at[0])
		ground->friction *= drive->front;
}

/* The text of the first block after the heading with this CUSTOM_ID. */
static gchar *
read_recipe (const gchar *id)
{
	static const gchar opening[] = "#+begin_src yaml\n";
	g_autofree gchar  *page = g_test_build_filename (G_TEST_DIST, "..", "docs", "guides", "vehicle-recipes.org", NULL);
	g_autofree gchar  *mark = g_strdup_printf (":CUSTOM_ID: %s\n", id);
	g_autofree gchar  *text = NULL;
	const gchar       *from;
	const gchar       *to;

	g_assert_true (g_file_get_contents (page, &text, NULL, NULL));
	from = strstr (text, mark);
	g_assert_nonnull (from);
	from = strstr (from, opening);
	g_assert_nonnull (from);
	from += strlen (opening);
	to = strstr (from, "#+end_src");
	g_assert_nonnull (to);
	return g_strndup (from, (gsize) (to - from));
}

/* The file under the heading with this CUSTOM_ID, on a road that rises by @slope rad. */
static Drive *
begin (const gchar *id,
       gdouble      slope)
{
	const gfloat                  up[3] = { 0.0f, 1.0f, 0.0f };
	const gfloat                  middle[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat                  straight[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gfloat                        corners[24];
	const gfloat                  down[3] = { -9.81f * (gfloat) sin (slope), -9.81f * (gfloat) cos (slope), 0.0f };
	g_autofree gchar             *file = read_recipe (id);
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgMotorVehicleDef) def = NULL;
	g_autoptr(LrgPhysicsShape)    shape = NULL;
	Drive                        *drive = g_new0 (Drive, 1);
	LrgMotorVehicleSpec           spec;
	LrgDriveAidsSpec              aids;
	guint                         ground;
	guint                         i;

	def = lrg_motor_vehicle_def_new_from_data (file, -1, id, &error);
	g_assert_no_error (error);
	drive->left = drive->right = drive->front = 1.0;
	drive->world = lrg_dynamics_world_new ();
	g_assert_true (lrg_dynamics_world_set_gravity (drive->world, down, NULL));
	g_assert_true (lrg_dynamics_world_add_plane (drive->world, up, 0.0f, &ground, &error));
	for (i = 0; i < 8; i++)
	{
		corners[3 * i] = (i & 1) != 0 ? 1.8f : -1.8f;
		corners[3 * i + 1] = (i & 2) != 0 ? 1.6f : 0.7f;
		corners[3 * i + 2] = (i & 4) != 0 ? 0.8f : -0.8f;
	}
	shape = lrg_physics_shape_new_convex_hull (corners, 24, 0, &error);
	g_assert_no_error (error);
	(void) lrg_dynamics_world_add_body (drive->world, shape, LRG_DYNAMICS_BODY_DYNAMIC, 1000.0f, middle, straight, &drive->body, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_motor_vehicle_def_prepare_body (def, drive->world, drive->body, &error));
	lrg_motor_vehicle_def_get_spec (def, &spec);
	lrg_motor_vehicle_def_get_aids (def, &aids);
	drive->car = lrg_motor_vehicle_new (&spec, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_motor_vehicle_attach (drive->car, drive->world, drive->body, &error));
	g_assert_true (lrg_drive_aids_set_spec (lrg_motor_vehicle_get_aids (drive->car), &aids, NULL));
	lrg_motor_vehicle_set_ground_func (drive->car, under, drive, NULL);
	lrg_motor_vehicle_start (drive->car);
	lrg_gearbox_set_mode (lrg_motor_vehicle_get_gearbox (drive->car), LRG_GEARBOX_MODE_DRIVE);
	drive->pedals.ignition = TRUE;
	drive->ahead[0] = 1.0f;
	return drive;
}

static void
end (Drive *drive)
{
	g_clear_object (&drive->car);
	g_clear_object (&drive->world);
	g_free (drive);
}

/* One step; where the body is afterwards. */
static LrgMotorReading
go (Drive  *drive,
    gdouble throttle,
    gdouble brake)
{
	LrgMotorReading now;
	gfloat          turn[4];

	drive->pedals.throttle = throttle;
	drive->pedals.brake = brake;
	lrg_motor_vehicle_set_controls (drive->car, &drive->pedals);
	lrg_dynamics_world_step (drive->world, STEP, NULL, NULL);
	g_assert_true (lrg_dynamics_world_get_position (drive->world, drive->body, drive->at, NULL));
	g_assert_true (lrg_dynamics_world_get_orientation (drive->world, drive->body, turn, NULL));
	drive->ahead[0] = 1.0f - 2.0f * (turn[1] * turn[1] + turn[2] * turn[2]);
	drive->ahead[1] = 2.0f * (turn[0] * turn[1] + turn[3] * turn[2]);
	drive->ahead[2] = 2.0f * (turn[0] * turn[2] - turn[3] * turn[1]);
	drive->nose = asinf (CLAMP (drive->ahead[1], -1.0f, 1.0f));
	lrg_motor_vehicle_read (drive->car, &now);
	return now;
}

/* s from standing to so many km/h; 1000 when it does not come there in @most s */
static gdouble
sprint (Drive  *drive,
        gdouble kmh,
        gdouble most)
{
	guint i;

	for (i = 0; i < 60; i++)
		(void) go (drive, 0.0, 1.0);
	for (i = 0; i < (guint) (most * 60.0); i++)
		if (go (drive, 1.0, 0.0).speed * 3.6 >= kmh)
			return i / 60.0;
	return 1000.0;
}

/* m to a stand with the pedal down */
static gdouble
stop (Drive *drive)
{
	const gfloat from = drive->at[0];
	guint        i;

	for (i = 0; i < 1800 && go (drive, 0.0, 1.0).speed > 0.05; i++)
		;
	return drive->at[0] - from;
}

/* m that it goes in so many s with this much throttle, brakes off */
static gdouble
pull (Drive  *drive,
      gdouble throttle,
      gdouble seconds)
{
	gfloat from;
	guint  i;

	for (i = 0; i < 60; i++)
		(void) go (drive, 0.0, 1.0);
	from = drive->at[0];
	for (i = 0; i < (guint) (seconds * 60.0); i++)
		(void) go (drive, throttle, 0.0);
	return drive->at[0] - from;
}

#define TELL(...) g_test_message (__VA_ARGS__)

static void
test_family (void)
{
	Drive        *drive = begin ("recipe-family", 0.0);
	const gdouble quick = sprint (drive, 100.0, 40.0);
	const gdouble far = stop (drive);

	TELL ("0 to 100 km/h in %.1f s, stops from it in %.0f m", quick, far);
	g_assert_cmpfloat (quick, >, 7.0);
	g_assert_cmpfloat (quick, <, 11.0);
	g_assert_cmpfloat (far, <, 45.0);
	end (drive);
}

/* As quick as its watts say; and how far it goes at a steady 100 km/h. */
static void
test_electric (void)
{
	Drive          *drive = begin ("recipe-electric", 0.0);
	const gdouble   quick = sprint (drive, 100.0, 40.0);
	gdouble         watts = 0.0, needs;
	gdouble         far;
	LrgMotorReading now;
	guint           i;

	for (i = 0; i < 900; i++)
	{
		lrg_motor_vehicle_read (drive->car, &now);
		(void) go (drive, CLAMP ((27.78 - now.speed) * 0.2 + 0.08, 0.0, 1.0), 0.0);
		watts += i >= 600 ? now.battery_power / 300.0 : 0.0;
	}
	g_assert_cmpfloat_with_epsilon (now.speed, 27.78, 0.8);
	needs = watts / now.speed * 1e5 / 3.6e6;
	far = stop (drive);
	TELL ("0 to 100 km/h in %.1f s, stops from it in %.0f m, takes %.1f kWh for 100 km at 100 km/h", quick, far, needs);
	g_assert_cmpfloat (quick, >, 6.0);
	g_assert_cmpfloat (quick, <, 9.0);
	g_assert_cmpfloat (far, <, 48.0);
	g_assert_cmpfloat (needs, >, 11.0);
	g_assert_cmpfloat (needs, <, 19.0);
	end (drive);
}

static void
test_hybrid (void)
{
	Drive        *drive = begin ("recipe-hybrid", 0.0);
	Drive        *plain = begin ("recipe-family", 0.0);
	const gdouble quick = sprint (drive, 100.0, 40.0);
	const gdouble slow = sprint (plain, 100.0, 40.0);

	TELL ("0 to 100 km/h in %.1f s, and without its motor in %.1f s", quick, slow);
	g_assert_cmpfloat (quick, <, slow - 0.8);
	end (plain);
	end (drive);
}

static void
test_sports (void)
{
	Drive        *drive = begin ("recipe-sports", 0.0);
	const gdouble quick = sprint (drive, 100.0, 20.0);
	const gdouble far = stop (drive);

	TELL ("0 to 100 km/h in %.1f s, stops from it in %.0f m", quick, far);
	g_assert_cmpfloat (quick, <, 5.0);
	g_assert_cmpfloat (far, <, 40.0);
	end (drive);
}

/* a setup for the car above: more grip, less understeer, a lower top speed */
static void
test_circuit (void)
{
	g_autofree gchar              *car = read_recipe ("recipe-sports");
	g_autofree gchar              *text = read_recipe ("recipe-circuit");
	g_autoptr(GError)              error = NULL;
	g_autoptr(LrgMotorVehicleDef)  def = lrg_motor_vehicle_def_new_from_data (car, -1, "recipe-sports", &error);
	g_autoptr(LrgVehicleSetup)     setup = NULL;
	LrgVehicleBenchResult          is[2];
	guint                          i;

	g_assert_no_error (error);
	setup = lrg_vehicle_setup_new_from_data (def, text, -1, "recipe-circuit", &error);
	g_assert_no_error (error);
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgMotorVehicleDef) one = i == 0 ? g_object_ref (def) : lrg_vehicle_setup_apply (setup, &error);
		g_autoptr(LrgVehicleBench)    bench = NULL;

		g_assert_no_error (error);
		bench = lrg_vehicle_bench_new (one);
		g_assert_true (lrg_vehicle_bench_run (bench, NULL, &error));
		lrg_vehicle_bench_get_result (bench, &is[i]);
		TELL ("%.2f s, %.0f km/h, %.1f m, %.3f g, %.2f degrees per g, answers in %.2f s", is[i].sprint, is[i].top_speed * 3.6, is[i].brakes, is[i].grip,
		      is[i].balance, is[i].response);
	}
	g_assert_cmpfloat (is[1].grip, >, is[0].grip + 0.04);
	g_assert_cmpfloat (is[1].balance, <, 0.6 * is[0].balance);
	g_assert_cmpfloat (is[1].brakes, <, is[0].brakes);
	g_assert_cmpfloat (is[1].top_speed, <, is[0].top_speed - 3.0);
}

/* its rear steps out when the pedal goes down in a bend, and the family car's does not */
static gdouble
step_out (const gchar *id)
{
	Drive  *drive = begin (id, 0.0);
	gdouble most = 0.0;
	guint   i;

	(void) sprint (drive, 45.0, 20.0);
	for (i = 0; i < 90; i++)
	{
		gfloat  v[3];
		gdouble slip;

		drive->pedals.steer = -0.35;
		(void) go (drive, i < 30 ? 0.2 : 1.0, 0.0);
		g_assert_true (lrg_dynamics_world_get_linear_velocity (drive->world, drive->body, v, NULL));
		slip = atan2 (v[2], v[0]) - atan2 (drive->ahead[2], drive->ahead[0]);
		most = MAX (most, fabs (remainder (slip, 2.0 * G_PI)));
	}
	end (drive);
	return most * 57.2958;
}

static void
test_drift (void)
{
	const gdouble loose = step_out ("recipe-drift");
	const gdouble tidy = step_out ("recipe-family");

	TELL ("the drift car goes %.0f degrees sideways, the family car %.0f", loose, tidy);
	g_assert_cmpfloat (loose, >, 25.0);
	g_assert_cmpfloat (tidy, <, 5.0);
}

/* front wheels on ice, rear ones on asphalt */
static void
test_awd (void)
{
	Drive  *four = begin ("recipe-awd", 0.12);
	Drive  *two = begin ("recipe-family", 0.12);
	gdouble went, stuck;

	four->front = two->front = 0.08;
	went = pull (four, 0.5, 6.0);
	stuck = pull (two, 0.5, 6.0);
	TELL ("front wheels on ice, 12 %% uphill: %.0f m in 6 s with four driven wheels, %.0f m with two", went, stuck);
	g_assert_cmpfloat (went, >, 10.0);
	g_assert_cmpfloat (stuck, <, 1.0);
	end (four);
	end (two);
}

static void
test_drag (void)
{
	Drive  *drive = begin ("recipe-drag", 0.0);
	gdouble nose = 0.0, flying = 0.0, quick = 0.0;
	guint   i;

	for (i = 0; i < 60; i++)
		(void) go (drive, 0.0, 1.0);
	for (i = 0; i < 300; i++)
	{
		LrgMotorWheel wheel;

		/* lets off when it goes too high, as a driver would */
		if (go (drive, CLAMP (1.0 - (drive->nose - 0.2) * 7.0, 0.2, 1.0), 0.0).speed * 3.6 >= 100.0 && quick <= 0.0)
			quick = i / 60.0;
		nose = MAX (nose, drive->nose);
		g_assert_true (lrg_motor_vehicle_get_wheel (drive->car, 0, 0, &wheel));
		flying += wheel.on_ground ? 0.0 : (gdouble) STEP;
	}
	TELL ("0 to 100 km/h in %.1f s, nose %.0f degrees up, front wheels %.1f s in the air", quick, nose * 57.2958, flying);
	g_assert_cmpfloat (quick, >, 1.0);
	g_assert_cmpfloat (quick, <, 3.5);
	g_assert_cmpfloat (nose * 57.2958, >, 5.0);
	g_assert_cmpfloat (nose * 57.2958, <, 35.0);
	g_assert_cmpfloat (flying, >, 0.5);
	end (drive);
}

/* the steepest hill, in percent of 5, that it still goes up from standing */
static guint
climbs (const gchar *id,
        gboolean     low,
        gboolean     locked,
        gdouble      left)
{
	guint percent;

	for (percent = 5; percent <= 100; percent += 5)
	{
		Drive  *drive = begin (id, atan (percent / 100.0));
		gdouble went;

		drive->left = left;
		if (low)
			g_assert_true (lrg_motor_vehicle_set_low (drive->car, TRUE));
		if (!locked)
			lrg_motor_vehicle_set_locked (drive->car, 1, FALSE);
		went = pull (drive, 1.0, 5.0);
		end (drive);
		if (went < 1.0)
			return percent - 5;
	}
	return 100;
}

static void
test_offroad (void)
{
	const guint high = climbs ("recipe-offroad", FALSE, TRUE, 1.0);
	const guint low = climbs ("recipe-offroad", TRUE, TRUE, 1.0);
	const guint ice = climbs ("recipe-offroad", TRUE, TRUE, 0.05);
	const guint open = climbs ("recipe-offroad", TRUE, FALSE, 0.05);

	TELL ("climbs %u %% in high range, %u %% in low; left wheels on ice: %u %% with the rear axle locked, %u %% with it open", high, low, ice, open);
	g_assert_cmpuint (low, >=, 60);
	g_assert_cmpuint (low, >=, high);
	g_assert_cmpuint (ice, >, open);
	end (begin ("recipe-offroad", 0.0));
}

static void
test_truck (void)
{
	Drive        *drive = begin ("recipe-truck", 0.0);
	const gdouble quick = sprint (drive, 60.0, 90.0);
	const gdouble far = stop (drive);
	const guint   hill = climbs ("recipe-truck", FALSE, TRUE, 1.0);

	TELL ("24 t: 0 to 60 km/h in %.0f s, stops from it in %.0f m, pulls away on %u %%", quick, far, hill);
	g_assert_cmpfloat (quick, >, 12.0);
	g_assert_cmpfloat (quick, <, 40.0);
	g_assert_cmpfloat (far, <, 36.0);
	g_assert_cmpuint (hill, >=, 60);
	end (drive);
}

static void
test_6x6 (void)
{
	gdouble went, slow;

	went = climbs ("recipe-6x6", TRUE, TRUE, 0.1);
	slow = climbs ("recipe-truck", FALSE, TRUE, 0.1);
	TELL ("left wheels on slippery ground: %.0f %% with six driven wheels, %.0f %% for the 6x4", went, slow);
	g_assert_cmpfloat (went, >, slow + 5.0);
}

/* what stands between the opening of a block and its end, after a heading's id */
static gchar *
cut_out (const gchar *text,
         const gchar *id,
         const gchar *opening)
{
	g_autofree gchar *mark = g_strdup_printf (":CUSTOM_ID: %s\n", id);
	const gchar      *from = strstr (text, mark);
	const gchar      *to;

	g_assert_nonnull (from);
	from = strstr (from, opening);
	g_assert_nonnull (from);
	from += strlen (opening);
	to = strstr (from, "#+end_src");
	g_assert_nonnull (to);
	return g_strndup (from, (gsize) (to - from));
}

/* The guide's buggy: its file and its level as they are in the page. */
static void
test_guide (void)
{
	static const gchar *const     wheels[] = { "wheel-front-left", "wheel-front-right", "wheel-rear-left", "wheel-rear-right" };
	g_autofree gchar             *page = g_test_build_filename (G_TEST_DIST, "..", "docs", "guides", "build-a-vehicle.org", NULL);
	g_autofree gchar             *folder = g_dir_make_tmp ("lrg-buggy-XXXXXX", NULL);
	g_autofree gchar             *file = g_build_filename (folder, "buggy", "buggy.vehicle.yaml", NULL);
	g_autofree gchar             *own = g_build_filename (folder, "buggy", NULL);
	g_autofree gchar             *text = NULL, *vehicle = NULL, *nodes = NULL, *level_text = NULL;
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(GError)             error = NULL;
	LrgEntity3D                  *car;
	GObject                      *motor;
	gfloat                        at[3], hand[3], seat[3], speed;
	guint                         i, k;

	g_assert_true (g_file_get_contents (page, &text, NULL, &error));
	vehicle = cut_out (text, "build-vehicle-file", "#+begin_src yaml\n");
	nodes = cut_out (text, "build-vehicle-level", "#+begin_src yaml :load level\n");
	g_assert_cmpint (g_mkdir (own, 0700), ==, 0);
	g_assert_true (g_file_set_contents (file, vehicle, -1, &error));
	g_setenv ("LRG_VEHICLE_PATH", folder, TRUE);
	level_text = g_strconcat ("type: level\nname: guide\nnodes:\n", nodes, NULL);
	level = lrg_level_serializer_load_from_data (serializer, level_text, -1, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	car = lrg_world3d_find_by_name (world, "Buggy");
	motor = G_OBJECT (lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_VEHICLE_COMPONENT));
	for (i = 0; i < 120; i++)
		lrg_world3d_step (world, STEP);
	/* it stands on its wheels, which are where the page puts them */
	lrg_entity3d_get_world_position (car, at);
	g_assert_cmpfloat (fabsf (at[1]), <, 0.04f);
	for (k = 0; k < G_N_ELEMENTS (wheels); k++)
	{
		lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, wheels[k]), at);
		g_assert_cmpfloat (fabsf (at[1] - 0.33f), <, 0.05f);
	}
	/* and somebody can reach its steering wheel: the numbers of step 3 */
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "steering-wheel"), hand);
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (world, "driver"), seat);
	g_assert_cmpfloat (hand[0] - seat[0], >, 0.465f);
	g_assert_cmpfloat (hand[0] - seat[0], <, 0.505f);
	g_assert_cmpfloat (hand[1] - seat[1], >, 0.325f);
	g_assert_cmpfloat (hand[1] - seat[1], <, 0.385f);
	g_object_set (motor, "throttle", 1.0f, NULL);
	/* the ground of the page ends after 200 m */
	for (i = 0; i < 360; i++)
		lrg_world3d_step (world, STEP);
	g_object_get (motor, "speed", &speed, NULL);
	TELL ("the buggy goes %.0f km/h after 6 s", (gdouble) speed * 3.6);
	g_assert_cmpfloat (speed * 3.6f, >, 70.0f);
	g_object_set (motor, "throttle", 0.0f, "brake", 1.0f, NULL);
	for (i = 0; i < 360; i++)
		lrg_world3d_step (world, STEP);
	g_object_get (motor, "speed", &speed, NULL);
	g_assert_cmpfloat (fabsf (speed), <, 0.1f);
	g_unsetenv ("LRG_VEHICLE_PATH");
	(void) g_unlink (file);
	(void) g_rmdir (own);
	(void) g_rmdir (folder);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* components of a level are known once the engine has started */
	if (!lrg_engine_startup (lrg_engine_get_default (), NULL))
		return 1;
	g_test_add_func ("/vehicle-recipes/family", test_family);
	g_test_add_func ("/vehicle-recipes/electric", test_electric);
	g_test_add_func ("/vehicle-recipes/hybrid", test_hybrid);
	g_test_add_func ("/vehicle-recipes/sports", test_sports);
	g_test_add_func ("/vehicle-recipes/circuit", test_circuit);
	g_test_add_func ("/vehicle-recipes/drift", test_drift);
	g_test_add_func ("/vehicle-recipes/awd", test_awd);
	g_test_add_func ("/vehicle-recipes/drag", test_drag);
	g_test_add_func ("/vehicle-recipes/offroad", test_offroad);
	g_test_add_func ("/vehicle-recipes/truck", test_truck);
	g_test_add_func ("/vehicle-recipes/6x6", test_6x6);
	g_test_add_func ("/vehicle-recipes/guide", test_guide);
	return g_test_run ();
}
