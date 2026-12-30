/* drag-race.c - a quarter mile, and what the torque does to the body
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A dragster and a hatchback side by side: a burnout, the lights, and 402.3 m with the pedal
 * down. The dragster's nose rises because what turns the rear axle one way turns the body
 * the other way; there is no wheelie anywhere in this program, nor in the vehicle's file.
 * The hatchback with the same treatment stays down: it has not got the torque.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define QUARTER 402.336f       /* m */
#define EIGHTH  201.168f
#define SIXTY   18.288f        /* 60 feet */
#define BURNOUT 2.6            /* s: how long the wheels are spun */
#define LIGHTS  8.0            /* s */
#define LINE    3.0f           /* m: where the race begins */

typedef struct
{
	ExampleCar   car;
	const gchar *name;
	gfloat       lane;            /* z */
	gfloat       start;           /* x at the lights */
	gdouble      sixty;           /* s after green; 0: not yet */
	gdouble      eighth;
	gdouble      quarter;
	gdouble      trap;            /* m/s at the line */
	gdouble      nose;            /* rad, the most */
	gdouble      twist;           /* rad that it leaned at the start, the most */
	gdouble      flying;          /* s with both front wheels off the ground */
	gdouble      spun;            /* m/s: the most that a rear tire slid in the burnout */
	gdouble      strayed;         /* m */
} Runner;

typedef struct
{
	Runner        runners[2];
	LrgComponent *water;       /* the drive-surface3d under the dragster */
} Race;

static void
open_race (ExampleDrive *drive)
{
	Race *race = (Race *) drive->own;

	race->runners[0].name = "Dragster";
	race->runners[0].lane = -2.75f;
	race->runners[1].name = "Hatchback";
	race->runners[1].lane = 2.75f;
	example_drive_find (drive, &race->runners[0].car, "Dragster", "sam");
	example_drive_find (drive, &race->runners[1].car, "Hatchback", "ada");
	race->water = lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "WaterBox"), LRG_TYPE_DRIVE_SURFACE_COMPONENT);
	/* the rules of a drag strip: whoever drives does the work */
	g_object_set (race->runners[0].car.motor, "aids", "none", NULL);
}

static void
step_race (ExampleDrive *drive)
{
	Race         *race = (Race *) drive->own;
	const gdouble t = drive->time;
	guint         i;

	/* tires that spin throw the water out in about a second.  What is left is hot
	 * rubber on firm ground, and smoke */
	if (t >= 1.0 && t < 1.0 + BURNOUT)
	{
		const gfloat left = (gfloat) CLAMP (1.9 - t, 0.0, 1.0);

		g_object_set (race->water, "wetness", left, NULL);
	}
	for (i = 0; i < G_N_ELEMENTS (race->runners); i++)
	{
		Runner       *runner = &race->runners[i];
		ExampleCar   *car = &runner->car;
		const gfloat *m = car->m;
		gfloat        steer, most, v, nose, heading;
		gdouble       gone;

		example_drive_read (car);
		v = hypotf (car->speed[0], car->speed[2]);
		nose = asinf (CLAMP (m[1], -1.0f, 1.0f));
		heading = atan2f (m[2], m[0]);
		/* back to the middle of the lane, with a lighter hand the faster it goes */
		steer = (CLAMP ((runner->lane - m[14]) * 0.05f, -0.06f, 0.06f) - heading) * 2.2f - car->turning * 0.35f;
		most = CLAMP (45.0f / (v * v + 1.0f) + 0.02f, 0.02f, 0.4f);
		steer = CLAMP (steer, -most, most);
		if (t < 1.0)
			g_object_set (car->motor, "throttle", 0.0f, "brake", 1.0f, "steer", 0.0f, NULL);
		else if (t < 1.0 + BURNOUT)
		{
			/* the line lock holds the front wheels, the rear ones stand in water */
			g_object_set (car->motor, "throttle", i == 0 ? 0.7f : 0.0f, "brake", i == 0 ? 0.0f : 1.0f,
			              "hand-brake", i == 0 ? 1.0f : 0.0f, "steer", 0.0f, NULL);
			if (lrg_motor_vehicle_component_get_vehicle (car->motor) != NULL)
			{
				LrgMotorWheel wheel;

				(void) lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (car->motor), 1, 0, &wheel);
				runner->spun = MAX (runner->spun, wheel.slide_speed);
			}
		}
		else if (t < LIGHTS)
		{
			/* out of the water and to the line */
			const gfloat wish = t < 1.6 + BURNOUT ? 0.0f : CLAMP ((LINE - m[12]) * 1.5f, 0.0f, 1.6f);

			g_object_set (car->motor, "throttle", CLAMP ((wish - car->speed[0]) * 0.12f, 0.0f, 0.2f),
			              "brake", wish < 0.05f ? 1.0f : CLAMP ((car->speed[0] - wish) * 0.6f, 0.0f, 1.0f),
			              "hand-brake", 0.0f, "steer", steer, NULL);
			runner->start = m[12];
		}
		else if (runner->quarter > 0.0)
			g_object_set (car->motor, "throttle", 0.0f, "brake", 0.45f, "steer", steer, NULL);
		else
			/* off the pedal a little when the nose goes too high to steer, or aside */
			g_object_set (car->motor, "throttle", CLAMP (1.0f - MAX (nose - 0.24f, 0.0f) * 7.0f - MAX (fabsf (heading) - 0.02f, 0.0f) * 8.0f, 0.25f, 1.0f),
			              "brake", 0.0f, "steer", steer, NULL);
		if (t < LIGHTS || lrg_motor_vehicle_component_get_vehicle (car->motor) == NULL)
			continue;
		gone = m[12] - runner->start;
		if (runner->quarter <= 0.0)
		{
			LrgMotorWheel left;
			LrgMotorWheel right;

			(void) lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (car->motor), 0, 0, &left);
			(void) lrg_motor_vehicle_get_wheel (lrg_motor_vehicle_component_get_vehicle (car->motor), 0, 1, &right);
			runner->flying += !left.on_ground && !right.on_ground ? (gdouble) DRIVE_STEP : 0.0;
			runner->nose = MAX (runner->nose, asin (CLAMP (m[1], -1.0f, 1.0f)));
			if (t < LIGHTS + 1.0)
				runner->twist = MAX (runner->twist, fabs (asin (CLAMP (m[9], -1.0f, 1.0f))));
			runner->strayed = MAX (runner->strayed, fabsf (m[14] - runner->lane));
		}
		if (gone >= (gdouble) SIXTY && runner->sixty <= 0.0)
			runner->sixty = t - LIGHTS;
		if (gone >= (gdouble) EIGHTH && runner->eighth <= 0.0)
			runner->eighth = t - LIGHTS;
		if (gone >= (gdouble) QUARTER && runner->quarter <= 0.0)
		{
			runner->quarter = t - LIGHTS;
			runner->trap = (gdouble) car->speed[0];
		}
	}
}

static void
look_race (ExampleDrive *drive,
           gfloat       *eye,
           gfloat       *target,
           gfloat       *fov)
{
	Race             *race = (Race *) drive->own;
	const ExampleCar *fast = &race->runners[0].car;
	const ExampleCar *slow = &race->runners[1].car;
	const gdouble     t = drive->time;

	if (t < 1.0 + BURNOUT)
	{
		/* low behind the wheels that spin */
		eye[0] = -4.2f; eye[1] = 0.55f; eye[2] = -5.2f;
		target[0] = -0.6f; target[1] = 0.55f; target[2] = -2.6f;
		*fov = 48.0f;
	}
	else if (t < LIGHTS)
	{
		/* both at the line */
		eye[0] = 9.5f; eye[1] = 1.5f; eye[2] = -5.5f;
		target[0] = 0.0f; target[1] = 0.6f; target[2] = 0.0f;
		*fov = 50.0f;
	}
	else if (t < LIGHTS + 3.6)
	{
		/* beside the dragster, level with its front wheels */
		eye[0] = fast->m[12] + 1.0f; eye[1] = 0.8f; eye[2] = -8.2f;
		target[0] = fast->m[12] + 0.3f; target[1] = 0.85f; target[2] = -2.75f;
		*fov = 50.0f;
	}
	else if (t < LIGHTS + 6.5)
	{
		/* behind both */
		eye[0] = slow->m[12] - 9.0f; eye[1] = 2.6f; eye[2] = 0.0f;
		target[0] = fast->m[12]; target[1] = 0.8f; target[2] = 0.0f;
		*fov = 42.0f;
	}
	else
	{
		/* ahead of who is still on the way, and at the line when it comes: the dragster
		 * first, then the other one */
		const gboolean    done = race->runners[0].quarter > 0.0 && race->runners[0].quarter < t - LIGHTS - 1.0;
		const ExampleCar *who = done ? slow : fast;

		if (who->m[12] < 325.0f)
		{
			eye[0] = who->m[12] + 7.5f; eye[1] = 0.9f; eye[2] = who->m[14] + (done ? -2.6f : 2.6f);
			example_drive_place (who, 0.0f, 0.65f, 0.0f, target);
			*fov = 44.0f;
		}
		else
		{
			eye[0] = 416.0f; eye[1] = 1.3f; eye[2] = done ? -1.5f : 1.5f;
			example_drive_place (who, 0.0f, 0.7f, 0.0f, target);
			*fov = 38.0f;
		}
	}
}

static void
write_race (ExampleDrive *drive)
{
	const Race   *race = (const Race *) drive->own;
	const Color   white = { 236, 238, 240, 255 };
	const Color   amber = { 246, 176, 66, 255 };
	const Color   green = { 90, 220, 110, 255 };
	const gdouble t = drive->time;
	guint         i;

	if (t > LIGHTS - 1.5 && t < LIGHTS + 1.0)
	{
		const gfloat unit = (gfloat) drive->height / 1080.0f;

		for (i = 0; i < 3; i++)
			DrawCircleV ((Vector2) { (900.0f + 60.0f * i) * unit, 90.0f * unit }, 22.0f * unit,
			             t >= LIGHTS ? green : t > LIGHTS - 1.5 + 0.5 * i ? amber : (Color) { 60, 60, 60, 255 });
	}
	example_drive_panel (drive, 50.0f, 880.0f, 900.0f, 150.0f);
	for (i = 0; i < G_N_ELEMENTS (race->runners); i++)
	{
		const Runner     *runner = &race->runners[i];
		const Color       color = i == 0 ? amber : white;
		const gfloat      y = 900.0f + 80.0f * i;
		g_autofree gchar *speed = g_strdup_printf ("%.0f km/h", 3.6 * (gdouble) fabsf (runner->car.speed[0]));
		g_autofree gchar *engine = g_strdup_printf ("%.0f rpm, gear %d", runner->car.now.rpm, runner->car.now.gear);
		g_autofree gchar *nose = g_strdup_printf ("nose %.0f\302\260", MAX (asin (CLAMP (runner->car.m[1], -1.0f, 1.0f)) * 57.2958, 0.0));
		g_autofree gchar *slip = g_strdup_printf ("%.2f s   %.0f km/h", runner->quarter, runner->trap * 3.6);

		example_drive_write (drive, FALSE, 80.0f, y, color, runner->name);
		example_drive_write (drive, FALSE, 290.0f, y, color, speed);
		example_drive_write (drive, FALSE, 470.0f, y, color, engine);
		example_drive_write (drive, FALSE, 750.0f, y, color, nose);
		if (runner->quarter > 0.0)
			example_drive_write (drive, TRUE, 960.0f, y - 14.0f, color, slip);
	}
}

static gboolean
check_race (ExampleDrive *drive)
{
	const Race   *race = (const Race *) drive->own;
	const Runner *fast = &race->runners[0];
	const Runner *slow = &race->runners[1];
	guint         i;

	for (i = 0; i < G_N_ELEMENTS (race->runners); i++)
	{
		const Runner *runner = &race->runners[i];

		g_print ("%s: 60 ft %.2f s, 1/8 mile %.2f s, 1/4 mile %.2f s at %.0f km/h; nose %.1f degrees, leaned %.1f, front wheels %.1f s in the air, tires spun %.0f m/s, %.1f m aside\n",
		         runner->name, runner->sixty, runner->eighth, runner->quarter, runner->trap * 3.6, runner->nose * 57.2958, runner->twist * 57.2958, runner->flying, runner->spun, runner->strayed);
	}
	return fast->quarter > 8.0 && fast->quarter < 11.0 && slow->quarter > fast->quarter && fast->nose > 0.1 && fast->flying > 0.5
	       && fast->nose < 0.6 && slow->flying <= 0.0 && fast->strayed < 1.8 && slow->strayed < 1.8 && fast->spun > 5.0;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"drag-race", "A quarter mile of a dragster and a hatchback: burnout, start, wheelie by torque alone, time slip.",
		"strip.rlevel", 28.0, sizeof (Race), open_race, step_race, look_race, write_race, check_race
	};

	return example_drive_main (argc, argv, &show);
}
