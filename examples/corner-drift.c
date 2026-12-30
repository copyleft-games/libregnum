/* corner-drift.c - one car corners with grip, another one sideways
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two hairpins with a straight between them. The hatchback takes them tightly on the
 * inside with all its aids; the coupe goes round the outside without any, and is held
 * sideways by nothing but throttle and steering wheel. Neither is moved by this program:
 * it works the pedals and the wheel of a motor-vehicle3d, and the numbers in the picture
 * are what comes of it.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define STRAIGHT 40.0f         /* m between the middles of the two hairpins */
#define MIDDLE   25.0f         /* m from the outer lane to the line between them */
#define INSIDE   11.0f         /* m: radius of the inner lane */
#define SIDEWAYS 0.52f         /* rad that the coupe is to point into the corner */

typedef struct
{
	ExampleCar coupe;
	ExampleCar hatch;
	guint      pulled;          /* steps of the hand brake in this corner */
	gfloat     sum;             /* of what the check wants to know */
	gfloat     off;
	gfloat     grip_off;
	gfloat     grip_slip;
	guint      sideways;
	guint      cornering;
	guint      spun;
} Corner;

/* Where a point is on a lane of two hairpins: m outside of it, its direction there, and
 * the m that are left to the next hairpin, less than nothing inside one. */
static void
find_lane (gfloat  x,
           gfloat  z,
           gfloat  radius,
           gfloat *off,
           gfloat *way,
           gfloat *left)
{
	const gfloat side = z + MIDDLE;

	if (x > STRAIGHT || x < 0.0f)
	{
		const gfloat dx = x > STRAIGHT ? x - STRAIGHT : x;

		*off = hypotf (dx, side) - radius;
		*way = atan2f (dx, side);
		*left = -1.0f;
	}
	else if (side > 0.0f)
	{
		*off = side - radius;
		*way = 0.0f;
		*left = STRAIGHT - x;
	}
	else
	{
		*off = -side - radius;
		*way = (gfloat) G_PI;
		*left = x;
	}
}

/* Keeps to the lane with grip: steers by where the car is going, and brakes in time. */
static void
drive_tidy (ExampleCar *car,
            gfloat      radius,
            gfloat      corner,         /* m/s */
            gfloat      straight)
{
	const gfloat v = hypotf (car->speed[0], car->speed[2]);
	const gfloat course = v > 1.0f ? atan2f (-car->speed[2], car->speed[0]) : atan2f (-car->m[2], car->m[0]);
	gfloat       off, way, left, goal, steer;

	find_lane (car->m[12], car->m[14], radius, &off, &way, &left);
	goal = left < 0.0f ? corner : MIN (straight, sqrtf (corner * corner + 2.0f * 5.0f * MAX (left - 3.0f, 0.0f)));
	steer = -remainderf (way - course, 2.0f * (gfloat) G_PI) * 1.8f - off * 0.10f + 1.5f * car->slip;
	if (left < 0.35f * v)
		steer -= 4.2f / radius;
	g_object_set (car->motor, "steer", CLAMP (steer, -1.0f, 1.0f),
	              "throttle", CLAMP (0.15f + (goal - v) * 0.35f, 0.0f, 0.85f),
	              "brake", CLAMP ((v - goal - 0.5f) * 0.3f, 0.0f, 0.8f), NULL);
}

/* Holds the car sideways round the corner: more throttle and less steering against it
 * when it points too little into the corner, the other way round when too much. */
static void
drive_sideways (Corner *corner)
{
	ExampleCar  *car = &corner->coupe;
	const gfloat v = hypotf (car->speed[0], car->speed[2]);
	gfloat       off, way, left, wish, more;

	find_lane (car->m[12], car->m[14], MIDDLE, &off, &way, &left);
	if (left >= 0.0f && left > 0.55f * v)
	{
		corner->pulled = 0;
		g_object_set (car->motor, "hand-brake", 0.0f, NULL);
		drive_tidy (car, MIDDLE, 13.5f, 16.0f);
		return;
	}
	wish = SIDEWAYS + CLAMP (off * 0.0215f, -0.2f, 0.2f);
	more = wish - car->slip;
	g_object_set (car->motor,
	              "steer", CLAMP (-more * 1.12f + car->slip * 0.98f - (car->turning + v / MIDDLE) * 0.30f, -1.0f, 1.0f),
	              "throttle", CLAMP (1.49f + more * 0.25f + (13.0f - v) * 0.86f, 0.0f, 1.0f),
	              "brake", 0.0f,
	              "hand-brake", car->slip < 0.17f * SIDEWAYS && corner->pulled < 40 ? 1.0f : 0.0f, NULL);
	corner->pulled += car->slip < 0.17f * SIDEWAYS;
}

static void
open_corner (ExampleDrive *drive)
{
	Corner *corner = (Corner *) drive->own;

	example_drive_find (drive, &corner->coupe, "Coupe", "bruno");
	example_drive_find (drive, &corner->hatch, "Hatchback", "ada");
	g_object_set (corner->coupe.motor, "aids", "none", NULL);
}

static void
step_corner (ExampleDrive *drive)
{
	Corner *corner = (Corner *) drive->own;
	gfloat  off, way, left;

	example_drive_read (&corner->coupe);
	example_drive_read (&corner->hatch);
	if (drive->time < 1.0)
		return;
	drive_sideways (corner);
	drive_tidy (&corner->hatch, INSIDE, 8.8f, 14.0f);
	if (drive->time < 6.0)
		return;
	/* what the check wants to know: the middle of each corner */
	find_lane (corner->coupe.m[12], corner->coupe.m[14], MIDDLE, &off, &way, &left);
	corner->off = MAX (corner->off, fabsf (off));
	corner->spun += fabsf (corner->coupe.slip) > 1.2f;
	if (left < 0.0f && fabsf (corner->coupe.m[14] + MIDDLE) < 0.8f * MIDDLE)
	{
		corner->cornering++;
		corner->sideways += corner->coupe.slip > 0.3f;
		corner->sum += corner->coupe.slip;
	}
	find_lane (corner->hatch.m[12], corner->hatch.m[14], INSIDE, &off, &way, &left);
	corner->grip_off = MAX (corner->grip_off, fabsf (off));
	corner->grip_slip = MAX (corner->grip_slip, fabsf (corner->hatch.slip));
}

static void
look_corner (ExampleDrive *drive,
             gfloat       *eye,
             gfloat       *target,
             gfloat       *fov)
{
	Corner           *corner = (Corner *) drive->own;
	const ExampleCar *coupe = &corner->coupe;
	const ExampleCar *hatch = &corner->hatch;
	const gdouble     t = drive->time;

	if (t < 6.0)
	{
		/* both leave, from beside the hairpin they come to */
		eye[0] = 62.0f; eye[1] = 1.3f; eye[2] = 4.0f;
		example_drive_place (coupe, 0.0f, 0.6f, 0.0f, target);
		*fov = 34.0f;
	}
	else if (t < 11.0)
	{
		/* beside the hatchback's front wheel */
		example_drive_place (hatch, 2.6f, 0.75f, -3.0f, eye);
		example_drive_place (hatch, 0.4f, 0.55f, 0.0f, target);
		*fov = 52.0f;
	}
	else if (t < 17.0)
	{
		/* in front of the coupe, against its slide */
		const gfloat v = MAX (hypotf (coupe->speed[0], coupe->speed[2]), 1.0f);

		eye[0] = coupe->m[12] + coupe->speed[0] / v * 7.0f;
		eye[1] = 0.8f;
		eye[2] = coupe->m[14] + coupe->speed[2] / v * 7.0f;
		example_drive_place (coupe, 0.0f, 0.6f, 0.0f, target);
		*fov = 46.0f;
	}
	else if (t < 22.0)
	{
		/* from above, to see both lines; the course lies above the panel */
		eye[0] = 20.0f; eye[1] = 60.0f; eye[2] = 16.0f;
		target[0] = 20.0f; target[1] = 0.0f; target[2] = -13.0f;
		*fov = 62.0f;
	}
	else if (t < 27.0)
	{
		/* who does it, and how they hold the wheel */
		example_drive_place (coupe, 0.02f, 1.0f, 0.1f, eye);
		example_drive_place (coupe, 0.02f, 0.74f, -0.38f, target);
		*fov = 70.0f;
	}
	else
	{
		/* at the cones of the hairpin that the coupe is at */
		const gboolean far = coupe->m[12] > 0.5f * STRAIGHT;

		eye[0] = far ? 54.0f : -14.0f; eye[1] = 0.6f; eye[2] = -MIDDLE;
		example_drive_place (coupe, 0.0f, 0.5f, 0.0f, target);
		*fov = 40.0f;
	}
}

static void
write_corner (ExampleDrive *drive)
{
	const Corner *corner = (const Corner *) drive->own;
	const Color   white = { 236, 238, 240, 255 };
	const Color   amber = { 246, 176, 66, 255 };
	const struct { const gchar *name; const ExampleCar *car; Color color; gfloat y; } rows[] = {
		{ "Coupe, rear drive, no aids", &corner->coupe, amber, 900.0f },
		{ "Hatchback, front drive, all aids", &corner->hatch, white, 980.0f }
	};
	guint         i;

	example_drive_panel (drive, 50.0f, 880.0f, 1060.0f, 150.0f);
	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autofree gchar *speed = g_strdup_printf ("%.0f km/h", 3.6 * hypot (rows[i].car->speed[0], rows[i].car->speed[2]));
		g_autofree gchar *angle = g_strdup_printf ("%.0f\302\260 sideways", fabs (rows[i].car->slip * 57.2958));
		g_autofree gchar *pull = g_strdup_printf ("%.1f g", fabs (rows[i].car->aside));

		example_drive_write (drive, FALSE, 80.0f, rows[i].y, rows[i].color, rows[i].name);
		example_drive_write (drive, FALSE, 580.0f, rows[i].y, rows[i].color, speed);
		example_drive_write (drive, FALSE, 760.0f, rows[i].y, rows[i].color, angle);
		example_drive_write (drive, FALSE, 1000.0f, rows[i].y, rows[i].color, pull);
	}
}

static gboolean
check_corner (ExampleDrive *drive)
{
	const Corner *corner = (const Corner *) drive->own;
	const gdouble mean = corner->cornering > 0 ? corner->sum / corner->cornering * 57.2958 : 0.0;
	const gdouble share = corner->cornering > 0 ? 100.0 * corner->sideways / corner->cornering : 0.0;

	g_print ("coupe: %.0f degrees sideways in the corners, for %.0f %% of them; at most %.1f m off its line, %u steps spun\n",
	         mean, share, (gdouble) corner->off, corner->spun);
	g_print ("hatchback: at most %.1f m off its line, %.0f degrees sideways\n", (gdouble) corner->grip_off, corner->grip_slip * 57.2958);
	/* the lane is 7.5 m wide on each side of its middle, the car 0.9 m */
	return share > 85.0 && mean > 20.0 && corner->spun == 0 && corner->off < 6.6f && corner->grip_off < 2.0f && corner->grip_slip < 0.2f;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"corner-drift", "One car corners with grip, another one sideways: throttle and steering wheel of motor-vehicle3d.",
		"corner.rlevel", 32.0, sizeof (Corner), open_corner, step_corner, look_corner, write_corner, check_corner
	};

	return example_drive_main (argc, argv, &show);
}
