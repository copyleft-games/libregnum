/* crash-lab.c - cars run against a wall, and their fronts take it up
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

typedef struct
{
	ExampleCar coupe;
	gfloat     hardest;
} Lab;

static void
open_lab (ExampleDrive *drive)
{
	Lab *lab = (Lab *) drive->own;

	example_drive_find (drive, &lab->coupe, "Coupe", "bruno");
}

static void
step_lab (ExampleDrive *drive)
{
	Lab         *lab = (Lab *) drive->own;
	const gfloat before = lab->coupe.speed[0];
	const gfloat fast[3] = { 72.0f / 3.6f, 0.0f, 0.0f };

	example_drive_read (&lab->coupe);
	if (drive->time > 1.0)
		lab->hardest = MAX (lab->hardest, (before - lab->coupe.speed[0]) / DRIVE_STEP / 9.81f);
	if (drive->time > 1.5 && drive->time < 2.0 && g_getenv ("SAY") != NULL)
		g_print ("%.2f s: x %.2f, %.1f km/h\n", drive->time, (gdouble) lab->coupe.m[12], 3.6 * lab->coupe.speed[0]);
	if (drive->frame == 30 && g_getenv ("STAY") == NULL)
		lrg_rigid_body_component_set_linear_velocity (lab->coupe.body, fast);
}

static void
look_lab (ExampleDrive *drive,
          gfloat       *eye,
          gfloat       *target,
          gfloat       *fov)
{
	const gchar *view = g_getenv ("VIEW");
	Lab         *lab = (Lab *) drive->own;

	example_drive_place (&lab->coupe, 1.4f, 1.0f, view != NULL && view[0] == 'b' ? -3.4f : 3.4f, eye);
	if (view != NULL && view[0] == 'c')
		example_drive_place (&lab->coupe, 0.2f, 3.6f, 1.6f, eye);
	if (view != NULL && view[0] == 'd')
		example_drive_place (&lab->coupe, 4.2f, 1.6f, 2.2f, eye);
	example_drive_place (&lab->coupe, 1.4f, 0.6f, 0.0f, target);
	*fov = 45.0f;
}

static void
write_lab (ExampleDrive *drive)
{
	const Lab        *lab = (const Lab *) drive->own;
	g_autofree gchar *text = g_strdup_printf ("%.0f km/h   %.0f g", 3.6 * lab->coupe.speed[0], (gdouble) lab->hardest);

	example_drive_write (drive, TRUE, 60.0f, 60.0f, RAYWHITE, text);
}

static gboolean
check_lab (ExampleDrive *drive)
{
	const Lab  *lab = (const Lab *) drive->own;
	LrgCrumple *frame = lrg_motor_vehicle_component_get_crumple (lab->coupe.motor);

	g_print ("hardest %.0f g, a frame: %d, shorter by %.2f m\n", (gdouble) lab->hardest, frame != NULL, frame != NULL ? lrg_crumple_get_crush (frame, 0) : 0.0);
	return lab->hardest > 10.0f && lab->hardest < 60.0f;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"crash-lab", "Cars run against a wall: the crumple system of motor-vehicle3d.",
		"crash-lab.rlevel", 6.0, sizeof (Lab), open_lab, step_lab, look_lab, write_lab, check_lab
	};

	return example_drive_main (argc, argv, &show);
}
