/* brake-failure.c - a mountain road, old brake fluid and a line that breaks
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A sports car comes down a long pass and has braked for some kilometres already. This
 * program only works the pedals, the lever and the wheel, and cuts one brake line. That
 * the rear brakes are gone then, that the front ones get hotter for it until the old
 * fluid in them boils, that the pedal goes to the floor, and where a bed of gravel stops
 * the car is what the brakes, the tires and the ground make of it.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define PACE    16.0f           /* m/s that the driver wants */
#define CUT     13.0            /* s */
#define LIFT    26.0            /* s: when the foot comes off for four seconds */
#define REST    0.06f           /* of the pedal: the foot that has rested on it all the way */
#define FOOT    0.7f            /* as hard as it presses at the end */
#define LANE    1.75f           /* m to the right of the middle of the road */
#define SOAK    840u            /* s that the discs were hot already: the way down to here */
#define N_WAY   1200u

/* the road from above the start to the flat place, as in data/pass.landscape.yaml, and then
 * straight on into the bed */
static const gfloat road[][2] = {
	{ -186, 590 }, { -176, 540 }, { -182, 500 }, { -210, 466 }, { -245, 441 }, { -279, 404 }, { -306, 362 }, { -323, 315 },
	{ -331, 266 }, { -330, 216 }, { -318, 168 }, { -297, 123 }, { -267, 82 }, { -230, 49 }, { -187, 24 }, { -139, 8 },
	{ -90, 0 }, { -45, -1.75f }, { 0, -1.75f }, { 60, -1.75f }, { 120, -1.75f }, { 180, -1.75f }
};

typedef struct
{
	ExampleCar      car;
	LrgCarReading   now;
	LrgBrakes      *brakes;
	LrgBrakesOutput does;
	gfloat          way[N_WAY][2];
	guint           at;             /* the piece of the way it is on */
	gfloat          pedal;
	gfloat          sum;            /* what the foot has learned */
	gdouble         lost;           /* s: when the rear circuit was gone; 0: not yet */
	gdouble         floor;          /* s: when the pedal was down and did nothing */
	gdouble         bed;            /* s: when it came into the bed */
	gdouble         stood;
	gfloat          fastest;        /* m/s */
	gfloat          stopped_at;     /* m */
	guint           view;
} Failure;

/* The curve through the points of the road, as the landscape makes it, in even steps. */
static void
make_way (Failure *failure)
{
	const guint n = G_N_ELEMENTS (road) - 3u;
	guint       i, k;

	for (i = 0; i < N_WAY; i++)
	{
		const gfloat  s = (gfloat) i * (gfloat) n / (gfloat) (N_WAY - 1u);
		const guint   j = MIN ((guint) s, n - 1u);
		const gfloat  t = s - (gfloat) j;
		const gfloat *a = road[j], *b = road[j + 1], *c = road[j + 2], *d = road[j + 3];

		for (k = 0; k < 2; k++)
			failure->way[i][k] = 0.5f * (2.0f * b[k] + (c[k] - a[k]) * t + (2.0f * a[k] - 5.0f * b[k] + 4.0f * c[k] - d[k]) * t * t
			                             + (3.0f * b[k] - a[k] - 3.0f * c[k] + d[k]) * t * t * t);
	}
}

/* Steers for a place on the way that is ahead. */
static gfloat
steer_for (Failure *failure)
{
	const ExampleCar *car = &failure->car;
	const gfloat      v = hypotf (car->speed[0], car->speed[2]);
	const gfloat      ahead = 5.0f + 0.55f * v;
	gfloat            best = G_MAXFLOAT, dx, dz, along, right, lane;
	gfloat            goal[2];
	guint             i, from = failure->at;

	for (i = from; i < (from == 0 ? N_WAY : MIN (from + 40u, N_WAY)); i++)
	{
		const gfloat d = hypotf (failure->way[i][0] - car->m[12], failure->way[i][1] - car->m[14]);

		if (d < best)
		{
			best = d;
			failure->at = i;
		}
	}
	for (i = failure->at; i + 2u < N_WAY && hypotf (failure->way[i][0] - car->m[12], failure->way[i][1] - car->m[14]) < ahead; i++)
		;
	dx = failure->way[i + 1][0] - failure->way[i][0];
	dz = failure->way[i + 1][1] - failure->way[i][1];
	lane = LANE / MAX (hypotf (dx, dz), 1e-3f);
	goal[0] = failure->way[i][0] - dz * lane;
	goal[1] = failure->way[i][1] + dx * lane;
	dx = goal[0] - car->m[12];
	dz = goal[1] - car->m[14];
	along = dx * car->m[0] + dz * car->m[2];
	right = dx * car->m[8] + dz * car->m[10];
	/* the turn that a wheelbase of 2.55 m needs for that arc, of 0.6 rad at the most */
	return CLAMP (atanf (2.0f * 2.55f * right / MAX (along * along + right * right, 1.0f)) / 0.6f, -1.0f, 1.0f);
}

static void
step_failure (ExampleDrive *drive)
{
	Failure          *failure = (Failure *) drive->own;
	ExampleCar       *car = &failure->car;
	const gdouble     t = drive->time;
	gfloat            v, more, pedal;
	gboolean          gone;

	example_drive_read (car);
	(void) lrg_motor_vehicle_component_read_car (car->motor, &failure->now);
	lrg_brakes_read (failure->brakes, &failure->does);
	v = car->now.speed;
	failure->fastest = MAX (failure->fastest, v);
	if (t >= CUT)
		(void) lrg_motor_vehicle_component_set_fault (car->motor, "brakes/rear-left", 1.0, NULL);
	if (failure->lost == 0.0 && failure->does.lost)
		failure->lost = t;
	/* the pedal is down, and it goes faster all the same */
	gone = failure->floor > 0.0;
	if (!gone && failure->pedal > 0.95f * FOOT && failure->does.travel > 0.98 && v > PACE + 1.0f)
		failure->floor = t;
	if (failure->bed == 0.0 && car->m[12] > -8.0f && fabsf (car->m[14]) < 5.0f)
		failure->bed = t;
	if (failure->bed > 0.0 && failure->stood == 0.0 && fabsf (v) < 0.1f)
	{
		failure->stood = t;
		failure->stopped_at = car->m[12];
	}
	/* holds it with a foot that stays on the pedal, as one should not; then lets go for a
	 * moment to take the bend */
	more = v - PACE;
	failure->sum = CLAMP (failure->sum + more * 0.02f * DRIVE_STEP, 0.0f, 0.5f);
	pedal = t < LIFT || t >= LIFT + 4.0 ? CLAMP (more * (t < LIFT ? 0.12f : 0.4f) + failure->sum, 0.0f, FOOT) : 0.0f;
	failure->pedal += CLAMP (pedal - failure->pedal, -5.0f * DRIVE_STEP, 3.0f * DRIVE_STEP);
	if (gone)
		/* stands on it, and it does not help. (Pumping would: pressure turns the vapour back
		 * into fluid.) */
		failure->pedal = failure->bed > 0.0 ? 0.0f : FOOT;
	g_object_set (car->motor, "steer", steer_for (failure), "brake", failure->pedal,
	              "throttle", v < PACE - 0.5f && !gone && t < CUT ? 0.25f : 0.0f,
	              "hand-brake", failure->bed > 0.0 && v < 3.0f ? 1.0f : gone && t > failure->floor + 5.0 ? 0.12f : 0.0f, NULL);
	if (g_getenv ("SAY") != NULL && drive->time > 0.0 && drive->frame % 120u == 0)
		g_print ("%4.0f  x %6.1f y %5.1f z %6.1f  v %5.1f gear %d  pedal %.2f travel %.2f  %5.0f %5.0f kPa  fluid %.2f  %3.0f %3.0f | %3.0f %3.0f C  fluid %3.0f %3.0f  air %.1f %.1f %s\n", t, car->m[12], car->m[13], car->m[14], v,
		         car->now.gear, failure->pedal, failure->does.travel, failure->does.pressure[0] / 1e3, failure->does.pressure[1] / 1e3, failure->does.fluid,
		         failure->does.heat[0], failure->does.heat[1], failure->does.heat[2], failure->does.heat[3],
		         lrg_brakes_get_fluid_heat (failure->brakes, 0, 0), lrg_brakes_get_fluid_heat (failure->brakes, 1, 0),
		         lrg_brakes_get_air (failure->brakes, 2), lrg_brakes_get_air (failure->brakes, 4), failure->does.lost ? "lost" : "");
}

static void
open_failure (ExampleDrive *drive)
{
	Failure *failure = (Failure *) drive->own;
	gfloat   speed[3];
	guint    side, i;

	make_way (failure);
	example_drive_find (drive, &failure->car, "Coupe", "bruno");
	lrg_world3d_step (drive->world, DRIVE_STEP);
	failure->brakes = (LrgBrakes *) lrg_motor_vehicle_component_get_system (failure->car.motor, LRG_VEHICLE_SYSTEM_BRAKE_FLUID);
	if (failure->brakes == NULL)
		g_error ("brake-failure: the car has no brakes");
	/* some two years old, and hot from the kilometres above */
	(void) lrg_brakes_change_fluid (failure->brakes, LRG_BRAKES_FLUID_DOT_3, 6.0);
	for (i = 0; i < SOAK; i++)
	{
		LrgBrakesInput  in = { REST, 0.0, TRUE, 1500.0, PACE, 15.0 };
		LrgBrakesOutput out;

		for (side = 0; side < 2; side++)
		{
			(void) lrg_brakes_set_heat (failure->brakes, 0, side, 640.0);
			(void) lrg_brakes_set_heat (failure->brakes, 1, side, 430.0);
		}
		lrg_brakes_step (failure->brakes, &in, 1.0, &out);
	}
	failure->pedal = failure->sum = REST;
	/* it comes from farther up, so it rolls when the film begins */
	lrg_entity3d_get_world_matrix (failure->car.entity, failure->car.m);
	for (i = 0; i < 3; i++)
		speed[i] = PACE * failure->car.m[i];
	lrg_rigid_body_component_set_linear_velocity (failure->car.body, speed);
	for (i = 0; i < 120; i++)
	{
		step_failure (drive);
		lrg_world3d_step (drive->world, DRIVE_STEP);
	}
}

static void
look_failure (ExampleDrive *drive,
              gfloat       *eye,
              gfloat       *target,
              gfloat       *fov)
{
	const Failure *failure = (const Failure *) drive->own;

	example_drive_place (&failure->car, -7.0f, 2.2f, 1.2f, eye);
	example_drive_place (&failure->car, 4.0f, 0.6f, 0.0f, target);
	*fov = 50.0f;
}

static void
write_failure (ExampleDrive *drive)
{
}

static gboolean
check_failure (ExampleDrive *drive)
{
	const Failure *failure = (const Failure *) drive->own;

	g_print ("the rear circuit was gone at %.1f s, the pedal at %.1f s\n", failure->lost, failure->floor);
	g_print ("%.0f km/h at the most; into the bed at %.1f s, and stood after %.1f m of it\n", failure->fastest * 3.6, failure->bed, failure->stopped_at + 8.0);
	return failure->lost > CUT && failure->floor > failure->lost && failure->bed > failure->floor &&
	       failure->stood > failure->bed && failure->fastest > PACE + 2.0f && failure->stopped_at < 80.0f;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"brake-failure", "A long way down with old brake fluid and a broken line, and the bed of gravel that ends it.",
		"pass.rlevel", 70.0, sizeof (Failure), open_failure, step_failure, look_failure, write_failure, check_failure
	};

	return example_drive_main (argc, argv, &show);
}
