/* test-ai-driver-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * drive-line3d and motor-driver3d in a level: round a course, behind others, across
 * country, with a trailer, saved in both ways, and not there while nobody wants them.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>
#include <raylib.h>

#define STEP (1.0f / 60.0f)

#define CAR_A "d1000000-0000-4000-8000-000000000001"
#define CAR_B "d1000000-0000-4000-8000-000000000002"
#define ROAD  "d1000000-0000-4000-8000-000000000003"
#define TRAILER "d1000000-0000-4000-8000-000000000004"

static const gchar floor_text[] =
	"type: level\nname: roads\nnodes:\n"
	"  - name: Ground\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 400, half-extent-y: 0.5, half-extent-z: 400}}\n";

/* a car of data/vehicles at @x, @z; @more: further components, a line each */
static gchar *
say_car (const gchar *name,
         const gchar *guid,
         const gchar *kind,
         gdouble      x,
         gdouble      z,
         const gchar *driver)
{
	return g_strdup_printf ("  - name: %s\n    guid: %s\n    transform: {location: [%g, 0, %g]}\n    components:\n"
	                        "      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 77}}\n"
	                        "      - {type: collider3d, props: {kind: box, half-extent-x: 2.05, half-extent-y: 0.5, half-extent-z: 0.88, offset-y: 0.8}}\n"
	                        "      - {type: motor-vehicle3d, props: {vehicle-path: %s}}\n%s",
	                        name, guid, x, z, kind, driver);
}

typedef struct
{
	LrgWorld3D *world;
	guint       arrived, stuck;
} Level;

static void
open_level (Level       *level,
            const gchar *first,
            ...) G_GNUC_NULL_TERMINATED;

static void
open_level (Level       *level,
            const gchar *first,
            ...)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GString)            text = g_string_new (floor_text);
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           from = NULL;
	const gchar                  *piece;
	va_list                       pieces;

	va_start (pieces, first);
	for (piece = first; piece != NULL; piece = va_arg (pieces, const gchar *))
		g_string_append (text, piece);
	va_end (pieces);
	from = lrg_level_serializer_load_from_data (serializer, text->str, -1, &error);
	g_assert_no_error (error);
	memset (level, 0, sizeof *level);
	level->world = lrg_world3d_new ();
	lrg_world3d_ensure_physics (level->world);
	g_assert_true (lrg_level_instantiate_3d (from, level->world, NULL, &error));
	g_assert_no_error (error);
}

static gpointer
part_of (Level       *level,
         const gchar *name,
         GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (level->world, name);

	g_assert_nonnull (entity);
	return lrg_entity3d_get_component (entity, type);
}

static void
play (Level   *level,
      gdouble  seconds)
{
	guint n = (guint) (seconds * 60.0 + 0.5);

	while (n-- > 0)
		lrg_world3d_step (level->world, STEP);
}

static gdouble
get_number (gpointer     of,
            const gchar *name)
{
	gfloat out;

	g_object_get (of, name, &out, NULL);
	return (gdouble) out;
}

static LrgMotorDriverState
get_state (gpointer driver)
{
	LrgMotorDriverState out;

	g_object_get (driver, "state", &out, NULL);
	return out;
}

static void
get_place (Level       *level,
           const gchar *name,
           gfloat      *out)
{
	lrg_entity3d_get_world_position (lrg_world3d_find_by_name (level->world, name), out);
}

static void
count (gpointer  driver,
       guint    *times)
{
	(void) driver;
	(*times)++;
}

static const gchar oval[] =
	"  - name: Road\n    guid: " ROAD "\n    components:\n      - {type: drive-line3d, props: {closed: true, width: 8}}\n    children:\n"
	"      - {name: a, transform: {location: [0, 0, 0]}}\n      - {name: b, transform: {location: [30, 0, 0]}}\n"
	"      - {name: c, transform: {location: [60, 0, 0]}}\n      - {name: d, transform: {location: [78, 0, 18]}}\n"
	"      - {name: e, transform: {location: [60, 0, 36]}}\n      - {name: f, transform: {location: [30, 0, 36]}}\n"
	"      - {name: g, transform: {location: [0, 0, 36]}}\n      - {name: h, transform: {location: [-18, 0, 18]}}\n";
static const gchar straight[] =
	"  - name: Road\n    guid: " ROAD "\n    components:\n      - {type: drive-line3d, props: {points: \"0 0 0; 60 0 0; 120, 0, 0;\"}}\n";

/* once round and it stands; a car that has to start its engine first */
static void
test_round (void)
{
	g_autofree gchar *car = say_car ("Car", CAR_A, "hatchback", 0, 2, "      - {type: motor-driver3d, props: {line: Road, laps: 1, right: 2}}\n");
	Level             level;
	LrgMotorDriverComponent *driver;
	LrgDriveLineComponent   *road;
	LrgMotorReading          reading;
	gdouble                  most = 0.0, length;
	guint                    i, laps;

	open_level (&level, car, oval, NULL);
	driver = (LrgMotorDriverComponent *) part_of (&level, "Car", LRG_TYPE_MOTOR_DRIVER_COMPONENT);
	road = (LrgDriveLineComponent *) part_of (&level, "Road", LRG_TYPE_DRIVE_LINE_COMPONENT);
	g_object_set (part_of (&level, "Car", LRG_TYPE_MOTOR_VEHICLE_COMPONENT), "running", FALSE, NULL);
	g_signal_connect (driver, "arrived", G_CALLBACK (count), &level.arrived);
	g_signal_connect (driver, "stuck", G_CALLBACK (count), &level.stuck);
	length = lrg_drive_line_get_length (lrg_drive_line_component_get_line (road));
	g_assert_cmpfloat (get_number (road, "length"), ==, (gfloat) length);
	for (i = 0; i < 60 && get_state (driver) != LRG_MOTOR_DRIVER_STATE_ARRIVED; i++)
	{
		play (&level, 1.0);
		if (i > 3)
			most = MAX (most, fabs (get_number (driver, "off-line")));
	}
	g_object_get (driver, "laps-done", &laps, NULL);
	g_test_message ("round: %.0f m in %u s, %.2f m off at most", length, i, most);
	g_assert_cmpint (get_state (driver), ==, LRG_MOTOR_DRIVER_STATE_ARRIVED);
	g_assert_cmpuint (laps, ==, 1);
	g_assert_cmpuint (i, >, 20);
	g_assert_cmpfloat (most, <, 0.5);
	play (&level, 3.0);
	lrg_motor_vehicle_read (lrg_motor_vehicle_component_get_vehicle ((LrgMotorVehicleComponent *) part_of (&level, "Car", LRG_TYPE_MOTOR_VEHICLE_COMPONENT)), &reading);
	g_assert_cmpfloat (fabs (reading.speed), <, 0.05);
	g_assert_cmpuint (level.arrived, ==, 1);
	g_assert_cmpuint (level.stuck, ==, 0);
	g_object_unref (level.world);
}

/* behind a slower one, then behind something that lies there, and on when it is gone */
static void
test_queue (void)
{
	g_autofree gchar *first = say_car ("First", CAR_A, "hatchback", 14, 0, "      - {type: motor-driver3d, props: {line: Road, most: 6}}\n");
	g_autofree gchar *second = say_car ("Second", CAR_B, "coupe", 2, 0, "      - {type: motor-driver3d, props: {line: " ROAD "}}\n");
	Level             level;
	LrgMotorDriverComponent *drivers[2];
	LrgEntity3D             *crate;
	gdouble                  least = 1e9, gap;
	gfloat                   a[3], b[3], c[3];
	guint                    i;

	open_level (&level, first, second, straight,
	            "  - name: Crate\n    transform: {location: [90, 0.5, 0.6]}\n    components:\n"
	            "      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 300}}\n"
	            "      - {type: collider3d, props: {kind: box, half-extent-x: 0.5, half-extent-y: 0.5, half-extent-z: 0.5}}\n"
	            /* neither what is beside the lane, nor light, nor over it, counts */
	            "  - name: Aside\n    transform: {location: [40, 0.5, 3.0]}\n    components:\n"
	            "      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 300}}\n"
	            "      - {type: collider3d, props: {kind: box, half-extent-x: 0.5, half-extent-y: 0.5, half-extent-z: 0.5}}\n"
	            "  - name: Paper\n    transform: {location: [50, 0.05, 0]}\n    components:\n"
	            "      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 2}}\n"
	            "      - {type: collider3d, props: {kind: box, half-extent-x: 0.05, half-extent-y: 0.05, half-extent-z: 0.05}}\n"
	            "  - name: Crane\n    transform: {location: [60, 6, 0]}\n    components:\n"
	            "      - {type: rigid-body3d, props: {body-kind: kinematic}}\n"
	            "      - {type: collider3d, props: {kind: box, half-extent-x: 0.5, half-extent-y: 0.5, half-extent-z: 5}}\n", NULL);
	drivers[0] = (LrgMotorDriverComponent *) part_of (&level, "First", LRG_TYPE_MOTOR_DRIVER_COMPONENT);
	drivers[1] = (LrgMotorDriverComponent *) part_of (&level, "Second", LRG_TYPE_MOTOR_DRIVER_COMPONENT);
	g_assert_cmpuint (lrg_motor_driver_component_get_in_way (drivers[0], NULL), ==, LRG_PHYSICS_NO_BODY);
	for (i = 0; i < 1500; i++)
	{
		lrg_world3d_step (level.world, STEP);
		get_place (&level, "First", a);
		get_place (&level, "Second", b);
		least = MIN (least, (gdouble) (a[0] - b[0]) - 4.1);
	}
	get_place (&level, "Crate", c);
	g_assert_cmpuint (lrg_motor_driver_component_get_in_way (drivers[0], &gap), !=, LRG_PHYSICS_NO_BODY);
	g_test_message ("queue: %.2f m between the two at least; the first stands %.2f m before the crate (%.2f by its driver)", least, (gdouble) (c[0] - a[0]) - 2.55, gap);
	g_assert_cmpfloat (least, >, 2.0);
	g_assert_cmpfloat_with_epsilon (gap, (gdouble) (c[0] - a[0]) - 2.55, 0.1);
	g_assert_cmpfloat (gap, >, 2.0);
	g_assert_cmpfloat (gap, <, 6.0);
	g_assert_cmpint (get_state (drivers[0]), ==, LRG_MOTOR_DRIVER_STATE_WAITS);
	g_assert_cmpint (get_state (drivers[1]), ==, LRG_MOTOR_DRIVER_STATE_WAITS);

	crate = lrg_world3d_find_by_name (level.world, "Crate");
	lrg_world3d_remove_entity (level.world, crate);
	play (&level, 12.0);
	g_assert_cmpint (get_state (drivers[0]), ==, LRG_MOTOR_DRIVER_STATE_ARRIVED);
	get_place (&level, "First", a);
	g_assert_cmpfloat ((gdouble) a[0], >, 115.0);
	g_object_unref (level.world);
}

/* who does not look drives into it */
static void
test_blind (void)
{
	g_autofree gchar *car = say_car ("Car", CAR_A, "hatchback", 0, 0, "      - {type: motor-driver3d, props: {line: Road, watches: false, most: 8}}\n");
	Level             level;
	gfloat            at[3];

	open_level (&level, car, straight, "  - name: Crate\n    transform: {location: [30, 0.5, 0]}\n    components:\n"
	            "      - {type: rigid-body3d, props: {body-kind: dynamic, mass: 60}}\n"
	            "      - {type: collider3d, props: {kind: box, half-extent-x: 0.5, half-extent-y: 0.5, half-extent-z: 0.5}}\n", NULL);
	play (&level, 8.0);
	get_place (&level, "Crate", at);
	g_assert_cmpfloat ((gdouble) at[0], >, 32.0);
	g_object_unref (level.world);
}

static const gchar wall[] =
	"  - name: Wall\n    transform: {location: [30, 1, -10]}\n    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.3, half-extent-y: 1, half-extent-z: 20}}\n";

static gdouble
get_widest (LrgDriveLine *line)
{
	gdouble           widest = 0.0;
	LrgDriveLinePoint at;
	guint             i;

	for (i = 0; i <= 500; i++)
	{
		lrg_drive_line_sample (line, lrg_drive_line_get_length (line) * i / 500.0, &at);
		if (fabs (at.position[2]) > fabs (widest))
			widest = at.position[2];
	}
	return widest;
}

/* round a wall, and with hard tires round the mud too; a car drives there */
static void
test_country (void)
{
	g_autofree gchar        *car = say_car ("Car", CAR_A, "hatchback", 0, 0, "      - {type: motor-driver3d, props: {line: Way, most: 8}}\n");
	static const gchar       way[] = "  - name: Way\n    components:\n      - {type: drive-line3d, props: {points: \"0 0 0; 60 0 0\", finds-way: true, clearance: 1.6}}\n";
	static const gchar       field[] =
		"  - name: Field\n    transform: {location: [30, 0, 0]}\n    components:\n      - {type: ground3d, props: {size-x: 30, size-z: 50, soil: gravel, depth: 0.1}}\n"
		"  - name: Bed\n    transform: {location: [30, 0, 0]}\n    components:\n      - {type: ground-patch3d, props: {soil: %s, depth: 0.5, size-x: 10, size-z: 20, blend: 0.5}}\n";
	g_autofree gchar        *mud = g_strdup_printf (field, "mud"), *sand = g_strdup_printf (field, "loam");
	g_autoptr(GError)        error = NULL;
	Level                    level;
	LrgDriveLineComponent   *line;
	LrgMotorDriverComponent *driver;
	LrgDriveLine            *found;
	gdouble                  widest, soft, hard;
	gfloat                   at[3];

	open_level (&level, car, wall, way, NULL);
	line = (LrgDriveLineComponent *) part_of (&level, "Way", LRG_TYPE_DRIVE_LINE_COMPONENT);
	driver = (LrgMotorDriverComponent *) part_of (&level, "Car", LRG_TYPE_MOTOR_DRIVER_COMPONENT);
	play (&level, 0.1);
	found = lrg_drive_line_component_get_line (line);
	g_assert_nonnull (found);
	widest = get_widest (found);
	g_test_message ("country: %.1f m, out to %.1f m round the end of the wall at 10 m", lrg_drive_line_get_length (found), widest);
	g_assert_cmpfloat (widest, >, 11.3);
	g_assert_cmpfloat (widest, <, 14.5);
	g_assert_true (found == lrg_drive_line_component_get_line (line));
	play (&level, 25.0);
	g_assert_cmpint (get_state (driver), ==, LRG_MOTOR_DRIVER_STATE_ARRIVED);
	get_place (&level, "Car", at);
	g_assert_cmpfloat ((gdouble) at[0], >, 56.0);

	/* the end of the way goes into the wall: none, and the old one is not kept either */
	g_object_set (line, "points", "0 0 0; 30 0 0", NULL);
	g_test_expect_message (NULL, G_LOG_LEVEL_MESSAGE, "*drive-line3d*ends*");
	g_assert_null (lrg_drive_line_component_get_line (line));
	g_test_assert_expected_messages ();
	g_assert_null (lrg_drive_line_component_get_line (line));
	g_assert_false (lrg_drive_line_component_search (line, &error));
	g_assert_error (error, LRG_DRIVE_ROUTE_ERROR, LRG_DRIVE_ROUTE_ERROR_BLOCKED);
	g_clear_error (&error);
	g_object_set (line, "points", "", NULL);
	g_assert_false (lrg_drive_line_component_search (line, &error));
	g_assert_error (error, LRG_DRIVE_ROUTE_ERROR, LRG_DRIVE_ROUTE_ERROR_BOUNDS);
	g_object_set (line, "finds-way", FALSE, NULL);
	g_assert_true (lrg_drive_line_component_search (line, NULL));
	g_object_unref (level.world);

	open_level (&level, mud, way, NULL);
	play (&level, 0.1);
	line = (LrgDriveLineComponent *) part_of (&level, "Way", LRG_TYPE_DRIVE_LINE_COMPONENT);
	g_assert_cmpfloat (fabs (get_widest (lrg_drive_line_component_get_line (line))), >, 10.0);
	g_object_unref (level.world);

	open_level (&level, sand, way, NULL);
	play (&level, 0.1);
	line = (LrgDriveLineComponent *) part_of (&level, "Way", LRG_TYPE_DRIVE_LINE_COMPONENT);
	g_object_set (line, "pressure", 80.0f, NULL);
	soft = fabs (get_widest (lrg_drive_line_component_get_line (line)));
	g_object_set (line, "pressure", 700.0f, NULL);
	hard = fabs (get_widest (lrg_drive_line_component_get_line (line)));
	g_test_message ("a bed of loam: %.1f m beside the straight way with 80 kPa, %.1f m with 700 kPa", soft, hard);
	g_assert_cmpfloat (soft, <, 2.0);
	g_assert_cmpfloat (hard, >, 10.0);
	g_object_unref (level.world);
}

/* backward into a yard with a semi-trailer that hangs on a coupling3d */
static void
test_backs_up (void)
{
	g_autofree gchar *truck = say_car ("Truck", CAR_A, "truck6x4", 0, 0,
	                                   "      - {type: coupling3d, props: {target-guid: " TRAILER "}}\n"
	                                   "      - {type: motor-driver3d, props: {line: Back, job: reverse, backward: 1.5}}\n");
	g_autofree gchar *trailer = say_car ("Trailer", TRAILER, "trailer-semi", -9.72, 0, "");
	Level             level;
	LrgMotorDriverComponent *driver;
	LrgMotorDriverReading    is;
	gboolean                 holds;
	gdouble                  most = 0.0;
	gfloat                   at[3];
	guint                    i;

	open_level (&level, truck, trailer,
	            "  - name: Back\n    components:\n      - {type: drive-line3d, props: {points: \"-9.72 0 0; -25 0 0; -40 0 3; -55 0 10; -68 0 20; -78 0 32\"}}\n", NULL);
	driver = (LrgMotorDriverComponent *) part_of (&level, "Truck", LRG_TYPE_MOTOR_DRIVER_COMPONENT);
	for (i = 0; i < 100 * 60 && get_state (driver) != LRG_MOTOR_DRIVER_STATE_ARRIVED; i++)
	{
		lrg_world3d_step (level.world, STEP);
		if (i > 300)
			most = MAX (most, fabs (get_number (driver, "off-line")));
	}
	lrg_motor_driver_read (lrg_motor_driver_component_get_driver (driver), &is);
	get_place (&level, "Trailer", at);
	g_object_get (part_of (&level, "Truck", LRG_TYPE_COUPLING_COMPONENT), "holds", &holds, NULL);
	g_test_message ("backward: %u s, %.2f m off at most, the trailer at %.1f, %.1f, state %d", i / 60, most, (gdouble) at[0], (gdouble) at[2], (gint) is.state);
	g_assert_true (holds);
	g_assert_cmpint (is.state, ==, LRG_MOTOR_DRIVER_STATE_ARRIVED);
	g_assert_cmpfloat (most, <, 0.8);
	g_object_unref (level.world);
}

/* ==== saving ==== */

static guint
list_parts (Level           *level,
            LrgSimStateful **out)
{
	out[0] = LRG_SIM_STATEFUL (part_of (level, "Way", LRG_TYPE_DRIVE_LINE_COMPONENT));
	out[1] = LRG_SIM_STATEFUL (part_of (level, "Car", LRG_TYPE_MOTOR_DRIVER_COMPONENT));
	out[2] = LRG_SIM_STATEFUL (part_of (level, "Car", LRG_TYPE_MOTOR_VEHICLE_COMPONENT));
	return 3;
}

static guint64
sum_up (Level *level)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	LrgSimStateful           *parts[3];
	guint                     i, n = list_parts (level, parts);

	for (i = 0; i < n; i++)
		lrg_sim_stateful_save_state (parts[i], buffer);
	return lrg_state_buffer_checksum (buffer);
}

static void
test_state (void)
{
	g_autofree gchar         *car = say_car ("Car", CAR_A, "hatchback", 0, 0, "      - {type: motor-driver3d, props: {line: Way, right: 0.5}}\n");
	static const gchar        way[] = "  - name: Way\n    guid: " ROAD "\n    components:\n      - {type: drive-line3d, props: {points: \"0 0 0; 60 0 0\", finds-way: true, clearance: 1.6}}\n";
	g_autoptr(LrgStateBuffer) was = lrg_state_buffer_new ();
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save (), from = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	LrgSimStateful           *parts[3];
	Level                     level, next;
	guint64                   went;
	guint                     i, k, n;
	gfloat                    a[3], b[3];

	open_level (&level, car, wall, way, NULL);
	play (&level, 3.0);
	n = list_parts (&level, parts);
	for (i = 0; i < n; i++)
	{
		lrg_sim_stateful_save_state (parts[i], was);
		lrg_save_context_begin_section (context, lrg_saveable_get_save_id (LRG_SAVEABLE (parts[i])));
		g_assert_true (lrg_saveable_save (LRG_SAVEABLE (parts[i]), context, &error));
		lrg_save_context_end_section (context);
	}
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	play (&level, 4.0);
	went = sum_up (&level);
	get_place (&level, "Car", a);

	/* back again, although it was told to do something else in the meantime */
	g_object_set (parts[1], "job", LRG_MOTOR_DRIVER_JOB_REST, "line", "Nowhere", "right", 1.0f, NULL);
	g_object_set (parts[0], "clearance", 3.0f, NULL);
	play (&level, 1.0);
	g_object_set (parts[0], "clearance", 1.6f, NULL);
	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_sim_stateful_load_state (parts[i], was, &error));
		g_assert_no_error (error);
	}
	play (&level, 4.0);
	g_assert_cmpuint (sum_up (&level), ==, went);

	/* a saved game, where the wall has fallen down: the way that was found stays */
	open_level (&next, car, way, NULL);
	from = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	n = list_parts (&next, parts);
	for (i = 0; i < n; i++)
	{
		g_assert_true (lrg_save_context_enter_section (from, lrg_saveable_get_save_id (LRG_SAVEABLE (parts[i]))));
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (parts[i]), from, &error));
		g_assert_no_error (error);
		lrg_save_context_leave_section (from);
	}
	play (&next, 4.0);
	get_place (&next, "Car", b);
	g_test_message ("saved: at %.2f, %.2f and at %.2f, %.2f", (gdouble) a[0], (gdouble) a[2], (gdouble) b[0], (gdouble) b[2]);
	g_assert_cmpfloat ((gdouble) a[2], >, 2.0);
	g_assert_cmpfloat_with_epsilon ((gdouble) a[0], (gdouble) b[0], 0.1);
	g_assert_cmpfloat_with_epsilon ((gdouble) a[2], (gdouble) b[2], 0.1);

	/* what is cut off or spoiled changes nothing, or is another good state */
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgStateBuffer) whole = lrg_state_buffer_new ();
		const guint8             *data;
		gsize                     size;
		guint                     good = 0;

		lrg_sim_stateful_save_state (parts[k], whole);
		data = lrg_state_buffer_get_data (whole, &size);
		for (i = 0; i < size; i++)
		{
			g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (data, i), odd = NULL;
			g_autofree guint8        *copy = (guint8 *) g_memdup2 (data, size);

			g_assert_false (lrg_sim_stateful_load_state (parts[k], cut, &error));
			g_assert_nonnull (error);
			g_clear_error (&error);
			copy[i] ^= 0x80;
			odd = lrg_state_buffer_new_from_data (copy, size);
			good += lrg_sim_stateful_load_state (parts[k], odd, &error) ? 1u : 0u;
			g_clear_error (&error);
		}
		g_assert_cmpuint (good, <, size);
		lrg_state_buffer_rewind (whole);
		g_assert_true (lrg_sim_stateful_load_state (parts[k], whole, &error));
	}
	play (&next, 0.5);
	g_object_unref (next.world);
	g_object_unref (level.world);
}

/* ==== nobody there ==== */

static void
test_off (void)
{
	g_autofree gchar *plain = say_car ("Car", CAR_A, "hatchback", 0, 0, "");
	g_autofree gchar *with = say_car ("Car", CAR_A, "hatchback", 0, 0, "      - {type: motor-driver3d, enabled: false, props: {line: Road}}\n");
	Level             levels[2];
	LrgStateBuffer   *states[2];
	gsize             size[2];
	const guint8     *data[2];
	guint             k;

	open_level (&levels[0], plain, NULL);
	open_level (&levels[1], with, straight, NULL);
	for (k = 0; k < 2; k++)
	{
		gpointer car = part_of (&levels[k], "Car", LRG_TYPE_MOTOR_VEHICLE_COMPONENT);

		if (k == 1)
			lrg_component_set_enabled ((LrgComponent *) part_of (&levels[1], "Car", LRG_TYPE_MOTOR_DRIVER_COMPONENT), FALSE);
		g_object_set (car, "throttle", 0.4f, "steer", 0.2f, NULL);
		play (&levels[k], 4.0);
		states[k] = lrg_state_buffer_new ();
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (car), states[k]);
		data[k] = lrg_state_buffer_get_data (states[k], &size[k]);
	}
	g_assert_cmpmem (data[0], size[0], data[1], size[1]);
	for (k = 0; k < 2; k++)
	{
		g_object_unref (states[k]);
		g_object_unref (levels[k].world);
	}
}

/* no line, one that is no line, one that goes away, one of somebody's own */
static void
test_lines (void)
{
	static const gfloat      other[] = { 0, 0, 0, 20, 0, 0, 40, 0, 10 };
	g_autofree gchar        *car = say_car ("Car", CAR_A, "hatchback", 0, 0, "      - {type: motor-driver3d, props: {line: Nowhere}}\n");
	g_autoptr(LrgDriveLine)  own = lrg_drive_line_new (other, G_N_ELEMENTS (other), FALSE, 5.0, NULL);
	Level                    level;
	LrgMotorDriverComponent *driver;
	LrgDriveLineComponent   *road;
	gfloat                   at[3];

	open_level (&level, car, straight, NULL);
	driver = (LrgMotorDriverComponent *) part_of (&level, "Car", LRG_TYPE_MOTOR_DRIVER_COMPONENT);
	play (&level, 1.0);
	g_assert_cmpint (get_state (driver), ==, LRG_MOTOR_DRIVER_STATE_RESTS);
	g_object_set (driver, "line", "Road", NULL);
	play (&level, 3.0);
	g_assert_cmpint (get_state (driver), ==, LRG_MOTOR_DRIVER_STATE_DRIVES);
	lrg_world3d_remove_entity (level.world, lrg_world3d_find_by_name (level.world, "Road"));
	play (&level, 6.0);
	g_assert_cmpint (get_state (driver), ==, LRG_MOTOR_DRIVER_STATE_RESTS);
	get_place (&level, "Car", at);
	g_assert_cmpfloat ((gdouble) at[0], <, 60.0);
	lrg_motor_driver_component_set_drive_line (driver, own);
	g_assert_nonnull (lrg_motor_driver_get_line (lrg_motor_driver_component_get_driver (driver)));
	lrg_motor_driver_component_set_drive_line (driver, NULL);
	g_assert_null (lrg_motor_driver_get_line (lrg_motor_driver_component_get_driver (driver)));
	g_object_unref (level.world);

	road = lrg_drive_line_component_new ();
	g_assert_null (lrg_drive_line_component_get_line (road));
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*are no places*");
	g_object_set (road, "points", "1 2; 3 4 5", NULL);
	g_test_assert_expected_messages ();
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*are no places*");
	g_object_set (road, "points", "1 2 nan; 3 4 5", NULL);
	g_test_assert_expected_messages ();
	g_object_unref (road);
	driver = lrg_motor_driver_component_new ();
	g_object_set (driver, "most", 12.0f, "gap", 3.0f, "tries", 2, NULL);
	g_assert_cmpfloat (get_number (driver, "most"), ==, 12.0);
	g_object_unref (driver);
}

/* the racing line of a course, and points that move */
static void
test_moves (void)
{
	Level                  level;
	LrgDriveLineComponent *road;
	LrgDriveLine          *line, *racing;
	const gfloat           there[3] = { 60.0f, 0.0f, -10.0f };
	gdouble                length;

	open_level (&level, oval, NULL);
	road = (LrgDriveLineComponent *) part_of (&level, "Road", LRG_TYPE_DRIVE_LINE_COMPONENT);
	line = lrg_drive_line_component_get_line (road);
	length = lrg_drive_line_get_length (line);
	g_object_set (road, "racing", TRUE, "margin", 1.0f, NULL);
	racing = lrg_drive_line_component_get_line (road);
	g_assert_cmpfloat (lrg_drive_line_get_length (racing), <, length);
	g_object_set (road, "racing", FALSE, NULL);
	g_assert_cmpfloat (lrg_drive_line_get_length (lrg_drive_line_component_get_line (road)), ==, length);
	lrg_entity3d_set_world_position (lrg_world3d_find_by_name (level.world, "c"), there);
	g_assert_cmpfloat (lrg_drive_line_get_length (lrg_drive_line_component_get_line (road)), >, length + 2.0);
	g_object_unref (level.world);
}

/* ==== the agent of a road network ==== */

/* a block of 80 by 60 m with a street through its middle, both ways everywhere but there */
static LrgRoadNetwork *
make_streets (void)
{
	static const struct { const gchar *name; gfloat points[4][2]; guint n; gfloat limit; } roads[] = {
		{ "south", { { 0, 0 }, { 20, 0 }, { 40, 0 } }, 3, 12 },
		{ "south-east", { { 40, 0 }, { 60, 0 }, { 80, 0 } }, 3, 12 },
		{ "east", { { 80, 0 }, { 80, 30 }, { 80, 60 } }, 3, 12 },
		{ "north", { { 80, 60 }, { 40, 60 } }, 2, 12 },
		{ "north-west", { { 40, 60 }, { 0, 60 } }, 2, 12 },
		{ "west", { { 0, 60 }, { 0, 30 }, { 0, 0 } }, 3, 12 },
		{ "middle", { { 40, 60 }, { 40, 30 }, { 40, 0 } }, 3, 8 },
		{ "island", { { 300, 0 }, { 340, 0 } }, 2, 12 }
	};
	static const struct { const gchar *a; gboolean a_end; const gchar *b; gboolean b_end; } joins[] = {
		{ "south", TRUE, "south-east", FALSE }, { "south-east", TRUE, "east", FALSE }, { "east", TRUE, "north", FALSE },
		{ "north", TRUE, "north-west", FALSE }, { "north-west", TRUE, "west", FALSE }, { "west", TRUE, "south", FALSE },
		{ "north", TRUE, "middle", FALSE }, { "north-west", FALSE, "middle", FALSE },
		{ "middle", TRUE, "south", TRUE }, { "middle", TRUE, "south-east", FALSE }
	};
	LrgRoadNetwork *network = lrg_road_network_new ();
	guint           i, k;

	for (i = 0; i < G_N_ELEMENTS (roads); i++)
	{
		LrgRoad *road = lrg_road_new (roads[i].name);

		for (k = 0; k < roads[i].n; k++)
			lrg_road_add_waypoint (road, roads[i].points[k][0], 0.0f, roads[i].points[k][1], 7.0f, roads[i].limit);
		lrg_road_set_lane_count (road, g_str_equal (roads[i].name, "middle") ? 1u : 2u);
		lrg_road_set_one_way (road, g_str_equal (roads[i].name, "middle"));
		g_assert_true (lrg_road_network_add_road (network, road));
	}
	for (i = 0; i < G_N_ELEMENTS (joins); i++)
	{
		g_assert_true (lrg_road_network_connect (network, joins[i].a, joins[i].a_end, joins[i].b, joins[i].b_end));
		g_assert_true (lrg_road_network_connect (network, joins[i].b, joins[i].b_end, joins[i].a, joins[i].a_end));
	}
	return network;
}

typedef struct
{
	LrgTrafficAgent *agent;
	GString         *roads;         /* it was on, in their order */
	guint            seen;          /* obstacles */
	guint            arrived;
} Trip;

static void
arrived_there (LrgTrafficAgent *agent,
               Trip            *trip)
{
	(void) agent;
	trip->arrived++;
}

static void
saw_something (LrgTrafficAgent *agent,
               gfloat           distance,
               Trip            *trip)
{
	(void) agent;
	(void) distance;
	trip->seen++;
}

static void
travel (Level   *level,
        Trip    *trip,
        gdouble  seconds,
        guint    until)
{
	guint i;

	for (i = 0; i < (guint) (60.0 * seconds) && trip->arrived < until; i++)
	{
		const gchar *road;

		lrg_traffic_agent_update (trip->agent, STEP);
		lrg_world3d_step (level->world, STEP);
		road = lrg_traffic_agent_get_current_road (trip->agent);
		if (road != NULL && (!g_str_has_suffix (trip->roads->str, road) || trip->roads->str[trip->roads->len - strlen (road) - 1u] != ' '))
			g_string_append_printf (trip->roads, " %s", road);
	}
}

static void
test_agent (void)
{
	Level                      level;
	Trip                       trip;
	g_autoptr(LrgRoadNetwork)  network = make_streets ();
	g_autoptr(LrgTrafficAgent) agent = lrg_traffic_agent_new ();
	g_autofree gchar          *text = say_car ("Car", "d4000000-0000-4000-8000-0000000000a1", "hatchback", 10.0, 1.75, "");
	LrgEntity3D               *car;
	gfloat                     at[3];
	guint                      i;

	open_level (&level, text, NULL);
	lrg_world3d_step (level.world, STEP);
	car = lrg_world3d_find_by_name (level.world, "Car");
	memset (&trip, 0, sizeof trip);
	trip.agent = agent;
	trip.roads = g_string_new ("");
	g_signal_connect (agent, "destination-reached", G_CALLBACK (arrived_there), &trip);
	g_signal_connect (agent, "obstacle-detected", G_CALLBACK (saw_something), &trip);

	/* it gets a driver, who rests until there is somewhere to go */
	g_object_set (agent, "entity", car, "road-network", network, NULL);
	g_assert_true (lrg_traffic_agent_get_entity (agent) == car);
	g_assert_nonnull (lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_DRIVER_COMPONENT));
	travel (&level, &trip, 1.0, 1);
	get_place (&level, "Car", at);
	g_assert_cmpfloat (fabs ((gdouble) at[0] - 10.0), <, 0.3);

	/* once round to a place behind it: the street in the middle is the wrong way for a short cut */
	lrg_traffic_agent_start (agent);
	g_assert_true (lrg_traffic_agent_set_destination (agent, "west", 0.5f));
	travel (&level, &trip, 90.0, 1);
	get_place (&level, "Car", at);
	g_test_message ("agent:%s, at %.2f %.2f", trip.roads->str, (gdouble) at[0], (gdouble) at[2]);
	g_assert_cmpuint (trip.arrived, ==, 1);
	g_assert_cmpstr (trip.roads->str, ==, " south south-east east north north-west west");
	/* in the right-hand lane, going to where z is 0 */
	g_assert_cmpfloat (fabs ((gdouble) at[0] - 1.75), <, 0.5);
	g_assert_cmpfloat (fabs ((gdouble) at[2] - 30.0), <, 3.0);
	/* it went on by itself, to anywhere it can get to */
	g_assert_true (lrg_traffic_agent_has_destination (agent));

	/* a stone in its lane; one beside the road is none of its business */
	lrg_traffic_agent_add_obstacle (agent, 7.0f, 0.0f, 25.0f, 1.0f);
	g_assert_true (lrg_traffic_agent_set_destination (agent, "south", 0.9f));
	travel (&level, &trip, 0.5, 9);
	g_assert_cmpuint (trip.seen, ==, 0);
	lrg_traffic_agent_add_obstacle (agent, 25.0f, 0.0f, 1.75f, 0.5f);
	travel (&level, &trip, 25.0, 9);
	get_place (&level, "Car", at);
	g_test_message ("agent stops at %.2f %.2f, saw it %u times", (gdouble) at[0], (gdouble) at[2], trip.seen);
	g_assert_cmpuint (trip.seen, >, 0);
	g_assert_cmpint (lrg_traffic_agent_get_state (agent), ==, LRG_TRAFFIC_STATE_STOPPED);
	g_assert_cmpfloat ((gdouble) at[0], <, 24.5 - 3.0);
	g_assert_cmpfloat ((gdouble) at[0], >, 24.5 - 9.0);
	lrg_traffic_agent_clear_obstacles (agent);
	travel (&level, &trip, 25.0, 2);
	g_assert_cmpuint (trip.arrived, ==, 2);

	/* where no road leads it does not go, and it says so by standing */
	g_assert_true (lrg_traffic_agent_set_destination (agent, "island", 0.5f));
	travel (&level, &trip, 6.0, 9);
	g_assert_cmpint (lrg_traffic_agent_get_state (agent), ==, LRG_TRAFFIC_STATE_STOPPED);
	/* with nowhere to go: to the end of the road */
	lrg_traffic_agent_clear_destination (agent);
	for (i = 0; i < 3; i++)
	{
		lrg_traffic_agent_set_behavior (agent, (LrgTrafficBehavior) i);
		travel (&level, &trip, 3.0, 9);
	}
	get_place (&level, "Car", at);
	g_test_message ("agent stands at %.2f %.2f", (gdouble) at[0], (gdouble) at[2]);
	g_assert_cmpuint (trip.arrived, ==, 2);

	/* the driver was the agent's: it goes with it, and the brakes are on */
	lrg_traffic_agent_stop (agent);
	lrg_traffic_agent_set_entity (agent, NULL);
	g_assert_null (lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_DRIVER_COMPONENT));
	g_assert_cmpfloat (get_number (lrg_entity3d_get_component (car, LRG_TYPE_MOTOR_VEHICLE_COMPONENT), "brake"), ==, 1.0);
	/* and a car that goes away takes nothing with it */
	lrg_traffic_agent_set_entity (agent, car);
	lrg_traffic_agent_start (agent);
	travel (&level, &trip, 0.2, 9);
	lrg_world3d_remove_entity (level.world, car);
	g_assert_null (lrg_traffic_agent_get_entity (agent));
	lrg_traffic_agent_update (agent, STEP);
	g_string_free (trip.roads, TRUE);
	g_object_unref (level.world);
}

/* raylib keeps what an automation event does to a key, so this needs no window */
static void
press (gint     key,
       gboolean down)
{
	AutomationEvent event;

	memset (&event, 0, sizeof event);
	event.type = down ? 2u : 1u;    /* its INPUT_KEY_DOWN and INPUT_KEY_UP */
	event.params[0] = key;
	PlayAutomationEvent (event);
}

static void
race (Level               *level,
      LrgRacing3DTemplate *race,
      gdouble              seconds)
{
	guint n = (guint) (seconds * 60.0 + 0.5);

	while (n-- > 0)
	{
		LRG_RACING_3D_TEMPLATE_GET_CLASS (race)->update_vehicle (race, (gdouble) STEP);
		lrg_world3d_step (level->world, STEP);
	}
}

/* the racing template with a real car under it: held before the start, driven by the keys after */
static void
test_template (void)
{
	Level                          level;
	g_autoptr(LrgRacing3DTemplate) game = lrg_racing_3d_template_new ();
	g_autofree gchar              *text = say_car ("Car", CAR_A, "hatchback", 0.0, 0.0, "");
	LrgEntity3D                   *car;
	gfloat                         at[3], x, y, z, arcade;

	open_level (&level, text, NULL);
	lrg_world3d_step (level.world, STEP);
	car = lrg_world3d_find_by_name (level.world, "Car");
	g_assert_null (lrg_racing_3d_template_get_entity (game));
	g_assert_null (lrg_racing_3d_template_get_controller (game));
	g_object_set (game, "entity", car, NULL);
	g_assert_true (lrg_racing_3d_template_get_entity (game) == car);
	g_assert_true (lrg_vehicle_controller_get_entity (lrg_racing_3d_template_get_controller (game)) == car);
	/* +X, as degrees from +Z */
	g_assert_cmpfloat (fabs ((gdouble) lrg_racing_3d_template_get_rotation (game) - 90.0), <, 1.0);

	press (KEY_W, TRUE);
	race (&level, game, 2.0);
	g_assert_cmpfloat (fabs ((gdouble) lrg_racing_3d_template_get_speed (game)), <, 0.05);
	lrg_racing_3d_template_set_race_state (game, LRG_RACING_3D_RACE_STATE_RACING);
	race (&level, game, 6.0);
	get_place (&level, "Car", at);
	lrg_racing_3d_template_get_position (game, &x, &y, &z);
	g_test_message ("template: %.1f m on, %.1f m/s", (gdouble) x, (gdouble) lrg_racing_3d_template_get_speed (game));
	g_assert_cmpfloat ((gdouble) at[0], >, 20.0);
	g_assert_cmpfloat (fabs ((gdouble) (at[0] - x)), <, 0.6);
	g_assert_cmpfloat ((gdouble) lrg_racing_3d_template_get_speed (game), >, 8.0);
	g_assert_true (lrg_racing_3d_template_is_grounded (game));
	press (KEY_D, TRUE);
	race (&level, game, 1.0);
	press (KEY_D, FALSE);
	lrg_racing_3d_template_get_position (game, &x, &y, &z);
	/* to the right, which is less from +Z on */
	g_assert_cmpfloat ((gdouble) lrg_racing_3d_template_get_rotation (game), <, 88.0);
	g_assert_cmpfloat ((gdouble) z, >, 0.0);
	press (KEY_W, FALSE);
	press (KEY_S, TRUE);
	race (&level, game, 4.0);
	press (KEY_S, FALSE);
	g_assert_cmpfloat ((gdouble) lrg_racing_3d_template_get_speed (game), <, 1.0);

	/* without it the arcade car goes on from there */
	lrg_racing_3d_template_set_entity (game, NULL);
	g_assert_null (lrg_racing_3d_template_get_controller (game));
	lrg_racing_3d_template_set_speed (game, 10.0f);
	lrg_racing_3d_template_get_position (game, &x, &y, &z);
	race (&level, game, 0.5);
	lrg_racing_3d_template_get_position (game, &arcade, &y, &z);
	g_assert_cmpfloat ((gdouble) (arcade - x), >, 2.0);
	lrg_racing_3d_template_set_entity (game, car);
	lrg_world3d_remove_entity (level.world, car);
	g_assert_null (lrg_racing_3d_template_get_entity (game));
	race (&level, game, 0.1);
	g_object_unref (level.world);
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GError) error = NULL;
	gint              result;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_assert_no_error (error);
	g_test_add_func ("/ai-driver-level/round", test_round);
	g_test_add_func ("/ai-driver-level/queue", test_queue);
	g_test_add_func ("/ai-driver-level/blind", test_blind);
	g_test_add_func ("/ai-driver-level/country", test_country);
	g_test_add_func ("/ai-driver-level/backs-up", test_backs_up);
	g_test_add_func ("/ai-driver-level/state", test_state);
	g_test_add_func ("/ai-driver-level/off", test_off);
	g_test_add_func ("/ai-driver-level/lines", test_lines);
	g_test_add_func ("/ai-driver-level/moves", test_moves);
	g_test_add_func ("/ai-driver-level/agent", test_agent);
	g_test_add_func ("/ai-driver-level/template", test_template);
	result = g_test_run ();
	lrg_engine_shutdown (lrg_engine_get_default ());
	return result;
}
