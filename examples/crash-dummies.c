/* crash-dummies.c - who sits in a car as it hits a wall, slowed down
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define FAST  (56.0f / 3.6f)      /* m/s: the test every car is sold with */
#define SLOW  (1.0f / 24.0f)      /* of the time, while it happens */

typedef struct
{
	ExampleCar coupe;
	gboolean   opened;            /* body and glass are left out, to look in */
	gdouble    since;             /* s in the car since it touched the wall, -1 before */
	gdouble    most_belt;
} Lab;

/* Somebody on the seat beside the driver. */
static void
add_passenger (ExampleDrive *drive,
               ExampleCar   *car)
{
	g_autofree gchar              *path = g_strdup_printf ("%s/../examples/data/life/people/%s.person.yaml", drive->data, "ida");
	g_autoptr(LrgEntity3D)         seat = lrg_entity3d_new (), entity = lrg_entity3d_new ();
	g_autoptr(LrgPersonComponent)  person = NULL;
	LrgOccupantSpec                spec;
	LrgOccupant                   *is;
	gfloat                         at[3];

	lrg_world3d_step (drive->world, DRIVE_STEP);
	is = lrg_motor_vehicle_component_get_occupant (car->motor, LRG_OCCUPANT_SEAT_PASSENGER);
	if (is == NULL || !drive->draws || !g_file_test (path, G_FILE_TEST_EXISTS))
		return;
	lrg_occupant_get_spec (is, &spec);
	at[0] = (gfloat) spec.hip[0];
	at[1] = (gfloat) spec.hip[1];
	at[2] = (gfloat) spec.hip[2];
	lrg_entity3d_set_name (seat, "passenger");
	lrg_entity3d_set_position (seat, at);
	lrg_entity3d_add_child (car->entity, seat);
	person = lrg_person_component_new (path);
	lrg_entity3d_set_name (entity, "beside the driver");
	g_object_set (person, "seat", "passenger", "seat-time", 0.0, NULL);
	(void) lrg_entity3d_add_component (entity, LRG_COMPONENT (person));
	lrg_world3d_add_entity (drive->world, entity);
}

static void
open_lab (ExampleDrive *drive)
{
	Lab *lab = (Lab *) drive->own;

	lab->since = -1.0;
	example_drive_find (drive, &lab->coupe, "Coupe", "bruno");
	g_object_set (lab->coupe.motor, "people", "driver, passenger", "unbelted", g_getenv ("LOOSE") != NULL ? g_getenv ("LOOSE") : "none", NULL);
	add_passenger (drive, &lab->coupe);
}

/* Leaves out what is between the camera and the seats. */
static void
open_body (Lab *lab)
{
	static const gchar *const out[] = { "body-trim", "lining", "windscreen", "side-window-left", "side-window-right", "door-left", "door-right", "rear-window",
		                                "mirror-inside", "wiper-left", "wiper-right", "bonnet", "gear-lever" };
	LrgEntity3D              *body = lrg_entity3d_find_child (lab->coupe.entity, "body", TRUE);
	LrgComponent             *skin = body != NULL ? lrg_entity3d_get_component (body, LRG_TYPE_MESH_RENDERER_COMPONENT) : NULL;
	guint                     i;

	/* everything else hangs on it: only its own sheet goes */
	lab->opened = TRUE;
	if (skin != NULL)
		lrg_component_set_enabled (skin, FALSE);
	for (i = 0; i < G_N_ELEMENTS (out); i++)
	{
		LrgEntity3D *part = lrg_entity3d_find_child (lab->coupe.entity, out[i], TRUE);

		if (part != NULL)
			lrg_entity3d_set_visible (part, FALSE);
	}
}

static void
step_lab (ExampleDrive *drive)
{
	Lab               *lab = (Lab *) drive->own;
	const gfloat       fast[3] = { FAST, 0.0f, 0.0f };
	LrgOccupantReading now;

	example_drive_read (&lab->coupe);
	/* a rope pulls it, as in the hall */
	if (drive->frame >= 30 && !lab->opened)
		lrg_rigid_body_component_set_linear_velocity (lab->coupe.body, fast);
	if (!lab->opened && lab->coupe.m[12] > -2.5f)
	{
		open_body (lab);
		lrg_world3d_set_time_scale (drive->world, SLOW);
	}
	if (lab->since >= 0.0)
		lab->since += (gdouble) (DRIVE_STEP * lrg_world3d_get_time_scale (drive->world));
	else if (lab->opened && lab->coupe.speed[0] < FAST - 1.0f)
		lab->since = 0.0;
	/* all has happened: the rest at its own pace */
	if (lab->since > 0.22)
		lrg_world3d_set_time_scale (drive->world, MIN (1.0f, lrg_world3d_get_time_scale (drive->world) * 1.04f));
	lrg_occupant_read (lrg_motor_vehicle_component_get_occupant (lab->coupe.motor, LRG_OCCUPANT_SEAT_DRIVER), &now);
	if (g_getenv ("SAY") != NULL)
		g_print ("%u: %.1f ms, x %.2f, %.1f km/h, chest %.3f, head %.3f %.3f, bag %.2f, belt %.0f N, holds %d\n", drive->frame, 1000.0 * lab->since, (gdouble) lab->coupe.m[12], 3.6 * (gdouble) lab->coupe.speed[0],
		         now.chest[0], now.head[0], now.head[1], now.bag_fill, now.shoulder_belt, now.holds[0]);
	lab->most_belt = MAX (lab->most_belt, now.shoulder_belt);
}

static void
look_lab (ExampleDrive *drive,
          gfloat       *eye,
          gfloat       *target,
          gfloat       *fov)
{
	const gchar *view = g_getenv ("VIEW");
	Lab         *lab = (Lab *) drive->own;

	*fov = 40.0f;
	if (!lab->opened)
	{
		example_drive_place (&lab->coupe, 3.6f, 1.5f, -4.6f, eye);
		example_drive_place (&lab->coupe, 0.3f, 0.6f, 0.0f, target);
		return;
	}
	example_drive_place (&lab->coupe, 0.75f, 1.25f, -2.1f, eye);
	example_drive_place (&lab->coupe, -0.18f, 0.66f, 0.0f, target);
	if (view != NULL && view[0] == 'f')
	{
		example_drive_place (&lab->coupe, 1.7f, 1.45f, -0.1f, eye);
		example_drive_place (&lab->coupe, -0.3f, 0.70f, 0.0f, target);
	}
	if (view != NULL && view[0] == 's')
	{
		example_drive_place (&lab->coupe, -0.1f, 0.85f, -2.3f, eye);
		example_drive_place (&lab->coupe, -0.1f, 0.66f, 0.0f, target);
	}
	if (view != NULL && view[0] == 'p')
	{
		example_drive_place (&lab->coupe, 0.75f, 1.25f, 2.1f, eye);
		example_drive_place (&lab->coupe, -0.18f, 0.66f, 0.0f, target);
	}
	if (view != NULL && view[0] == 'n')
	{
		example_drive_place (&lab->coupe, 0.35f, 1.15f, -1.25f, eye);
		example_drive_place (&lab->coupe, -0.35f, 0.72f, -0.35f, target);
	}
}

static void
write_lab (ExampleDrive *drive)
{
	static const gchar *const names[] = { "driver", "passenger" };
	const Lab                *lab = (const Lab *) drive->own;
	g_autofree gchar         *text = lab->since >= 0.0 ? g_strdup_printf ("%.0f km/h   %.0f ms", 3.6 * lab->coupe.speed[0], 1000.0 * lab->since)
	                                                  : g_strdup_printf ("%.0f km/h", 3.6 * lab->coupe.speed[0]);
	guint                     i;

	example_drive_panel (drive, 40.0f, 44.0f, lab->since >= 0.0 ? 1180.0f : 280.0f, lab->since >= 0.0 ? 180.0f : 90.0f);
	example_drive_write (drive, TRUE, 60.0f, 60.0f, RAYWHITE, text);
	if (lab->since < 0.0)
		return;
	for (i = 0; i < 2; i++)
	{
		LrgOccupant       *is = lrg_motor_vehicle_component_get_occupant (lab->coupe.motor, (LrgOccupantSeat) i);
		LrgOccupantLoads   loads;
		LrgOccupantRisks   risks;
		g_autofree gchar  *line = NULL;

		if (is == NULL)
			continue;
		lrg_occupant_get_loads (is, &loads);
		lrg_occupant_loads_get_risks (&loads, &risks);
		line = g_strdup_printf ("%s: HIC %.0f   chest %.0f g, %.0f mm   thigh %.1f kN   belt %.1f kN   serious injury %.0f %%", names[i], loads.hic15, loads.chest,
		                        1000.0 * loads.deflection, 0.001 * loads.femur, 0.001 * loads.shoulder_belt, 100.0 * risks.any);
		example_drive_write (drive, FALSE, 60.0f, 130.0f + 40.0f * (gfloat) i, RAYWHITE, line);
	}
}

static gboolean
check_lab (ExampleDrive *drive)
{
	const Lab          *lab = (const Lab *) drive->own;
	LrgOccupant        *driver = lrg_motor_vehicle_component_get_occupant (lab->coupe.motor, LRG_OCCUPANT_SEAT_DRIVER);
	LrgOccupantReading  now;
	LrgOccupantLoads    loads;

	lrg_occupant_read (driver, &now);
	lrg_occupant_get_loads (driver, &loads);
	g_print ("driver: airbag %d, belt %.1f kN, HIC15 %.0f, chest %.0f g and %.0f mm\n", now.bag_fired, 0.001 * lab->most_belt, loads.hic15, loads.chest, 1000.0 * loads.deflection);
	return now.bag_fired && lab->most_belt > 2000.0 && loads.hic15 < 700.0 && loads.chest < 60.0;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"crash-dummies", "Belt and airbag catch two people at 56 km/h: the occupants system of motor-vehicle3d.",
		"crash-dummies.rlevel", 13.0, sizeof (Lab), open_lab, step_lab, look_lab, write_lab, check_lab
	};

	return example_drive_main (argc, argv, &show);
}
