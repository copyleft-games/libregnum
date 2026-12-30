/* offroad-run.c - gravel, mud and snow, with hard tires and with soft ones
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A 4x4 drives over ground that gives: gravel, mud that gets deeper, snow. With the
 * pressure of a road in its tires it digs itself in. Then the ground is made whole again,
 * air is let out, and the same car goes the same way with the same foot. In the end both
 * go side by side. Nothing here decides who gets through; the soil under the tires does.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define HARD       220.0        /* kPa, as on a road */
#define SOFT       60.0         /* kPa */
#define PACE       5.0f         /* m/s that both feet try to hold */
#define FIRST      2.5          /* s: the first drive begins */
#define FIRST_END  18.5
#define RESET      20.5         /* the ground is made whole */
#define LETS_OUT   21.3         /* air goes out of the tires */
#define IS_OUT     23.3
#define SECOND     24.5         /* the second drive begins */
#define SECOND_END 46.5
#define BESIDE     46.5         /* both begin */
#define END        63.5
#define LANE       3.0f         /* m from the middle, when there are two */

typedef struct
{
	ExampleCar car[2];
	LrgGround *ground;
	gdouble    pressure[2];
	gdouble    deepest[2];          /* m, of the ruts of this drive */
	gdouble    spin[2];             /* 0 to 1: how much of what the wheels turn is lost */
	gboolean   goes[2];
	gfloat     lane[2];
	gfloat     first;               /* m that each drive got */
	gfloat     second;
	gfloat     both[2];
	gdouble    nature[1200];        /* m, the ground of the course before anything drove there */
	gdouble    whole;               /* m, how far it is from that after the reset */
	guint      placed;
} Run;

/* Sets the air in all tires of a car. */
static void
fill_tires (Run     *run,
            guint    which,
            gdouble  pressure)
{
	LrgMotorVehicle *vehicle = lrg_motor_vehicle_component_get_vehicle (run->car[which].motor);
	guint            i;

	for (i = 0; i < 4; i++)
		(void) lrg_tire_set_pressure (lrg_motor_vehicle_get_tire (vehicle, i / 2, i % 2), pressure);
	run->pressure[which] = pressure;
}

/* Paints what is green on a car in another color. */
static void
paint_car (LrgEntity3D *entity,
           LrgMaterial *paint)
{
	LrgComponent *mesh = lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT);
	guint         i;

	if (mesh != NULL)
	{
		GObject *now = lrg_mesh_renderer_component_get_material (LRG_MESH_RENDERER_COMPONENT (mesh));

		if (LRG_IS_MATERIAL (now) && g_strcmp0 (lrg_material_get_name (LRG_MATERIAL (now)), "paint") == 0)
			lrg_mesh_renderer_component_set_material (LRG_MESH_RENDERER_COMPONENT (mesh), G_OBJECT (paint));
	}
	for (i = 0; i < lrg_entity3d_get_n_children (entity); i++)
		paint_car (lrg_entity3d_get_child (entity, i), paint);
}

/* Puts a car at the start of a lane with that much air, standing. */
static void
place_car (Run         *run,
           guint        which,
           gfloat       along,
           gfloat       lane,
           gdouble      pressure)
{
	ExampleCar      *car = &run->car[which];
	const gfloat     at[3] = { along, 0.0f, lane };
	const gfloat     none[3] = { 0.0f, 0.0f, 0.0f };

	lrg_entity3d_set_position (car->entity, at);
	lrg_entity3d_set_rotation_euler (car->entity, none);
	lrg_rigid_body_component_set_linear_velocity (car->body, none);
	lrg_rigid_body_component_set_angular_velocity (car->body, none);
	fill_tires (run, which, pressure);
	run->deepest[which] = 0.0;
	run->lane[which] = lane;
}

/* Holds the pace and the lane. */
static void
drive_car (Run   *run,
           guint  which)
{
	ExampleCar  *car = &run->car[which];
	const gfloat v = car->speed[0];
	const gfloat off = run->lane[which] - car->m[14];

	g_object_set (car->motor,
	              "throttle", run->goes[which] ? CLAMP (0.25f + (PACE - v) * 0.4f, 0.0f, 1.0f) : 0.0f,
	              "brake", run->goes[which] ? 0.0f : 1.0f,
	              "steer", CLAMP (off * 0.15f - car->m[2] * 1.5f, -1.0f, 1.0f), NULL);
}

/* How deep the rut behind a car is, and how much its wheels slip. */
static void
measure_car (Run   *run,
             guint  which)
{
	const ExampleCar *car = &run->car[which];
	LrgMotorVehicle  *vehicle = lrg_motor_vehicle_component_get_vehicle (car->motor);
	gdouble           rim = 0.0;
	gfloat            at[3];
	guint             i;

	for (i = 0; i < 2; i++)
	{
		example_drive_place (car, -2.1f, 0.0f, i == 0 ? -0.8f : 0.8f, at);
		run->deepest[which] = MAX (run->deepest[which], -lrg_ground_get_height (run->ground, at[0], at[2]));
	}
	for (i = 0; i < 4; i++)
	{
		LrgMotorWheel wheel;

		lrg_motor_vehicle_get_wheel (vehicle, i / 2, i % 2, &wheel);
		rim += 0.25 * wheel.spin * 0.43;
	}
	rim = rim > 0.3 ? CLAMP (1.0 - car->speed[0] / rim, 0.0, 1.0) : 0.0;
	run->spin[which] += 0.05 * (rim - run->spin[which]);
}

static void
open_run (ExampleDrive *drive)
{
	Run         *run = (Run *) drive->own;
	LrgEntity3D *field = lrg_world3d_find_by_name (drive->world, "Field");

	example_drive_find (drive, &run->car[0], "First", "ada");
	example_drive_find (drive, &run->car[1], "Second", "bruno");
	if (drive->draws)
	{
		g_autofree gchar       *path = g_build_filename (drive->data, "vehicles", "offroader", "paint.rmat", NULL);
		g_autoptr(LrgMaterial)  paint = lrg_material_new_from_file (path, NULL, NULL);

		if (paint != NULL)
		{
			lrg_material_set_base_color (paint, 0.62f, 0.50f, 0.33f, 1.0f);
			paint_car (run->car[1].entity, paint);
		}
	}
	run->ground = lrg_ground_component_get_ground (LRG_GROUND_COMPONENT (lrg_entity3d_get_component (field, LRG_TYPE_GROUND_COMPONENT)));
}

/* Each part of the story begins once. */
static gboolean
is_time (ExampleDrive *drive,
         guint         part,
         gdouble       at)
{
	Run *run = (Run *) drive->own;

	if (run->placed != part || drive->time < at)
		return FALSE;
	run->placed++;
	return TRUE;
}

static void
step_run (ExampleDrive *drive)
{
	Run         *run = (Run *) drive->own;
	LrgEntity3D *field = lrg_world3d_find_by_name (drive->world, "Field");
	guint        i;

	for (i = 0; i < 2; i++)
		example_drive_read (&run->car[i]);
	if (is_time (drive, 0, DRIVE_STEP))
	{
		for (i = 0; i < G_N_ELEMENTS (run->nature); i++)
			run->nature[i] = lrg_ground_get_height (run->ground, 4.0 + 0.05 * i, 0.8);
		place_car (run, 0, 0.0f, 0.0f, HARD);
		place_car (run, 1, -9.0f, 9.0f, SOFT);
	}
	else if (is_time (drive, 1, FIRST))
		run->goes[0] = TRUE;
	else if (is_time (drive, 2, FIRST_END))
	{
		run->first = run->car[0].m[12];
		run->goes[0] = FALSE;
		place_car (run, 0, 0.0f, 0.0f, HARD);
	}
	else if (is_time (drive, 3, RESET))
	{
		lrg_ground_component_reset (LRG_GROUND_COMPONENT (lrg_entity3d_get_component (field, LRG_TYPE_GROUND_COMPONENT)));
		for (i = 0; i < G_N_ELEMENTS (run->nature); i++)
			run->whole = MAX (run->whole, fabs (lrg_ground_get_height (run->ground, 4.0 + 0.05 * i, 0.8) - run->nature[i]));
		place_car (run, 0, 0.0f, 0.0f, HARD);
	}
	else if (is_time (drive, 4, SECOND))
		run->goes[0] = TRUE;
	else if (is_time (drive, 5, SECOND_END))
	{
		run->second = run->car[0].m[12];
		lrg_ground_component_reset (LRG_GROUND_COMPONENT (lrg_entity3d_get_component (field, LRG_TYPE_GROUND_COMPONENT)));
		place_car (run, 0, 6.0f, -LANE, HARD);
		place_car (run, 1, 6.0f, LANE, SOFT);
		run->goes[0] = run->goes[1] = FALSE;
	}
	else if (is_time (drive, 6, BESIDE + 0.8))
		run->goes[0] = run->goes[1] = TRUE;
	/* somebody lets the air out while we look at a tire */
	if (drive->time > LETS_OUT && drive->time < SECOND)
		fill_tires (run, 0, HARD + (SOFT - HARD) * CLAMP ((drive->time - LETS_OUT) / (IS_OUT - LETS_OUT), 0.0, 1.0));
	for (i = 0; i < 2 && drive->time > 0.1; i++)
	{
		drive_car (run, i);
		measure_car (run, i);
		run->both[i] = run->car[i].m[12];
	}
}

static void
look_run (ExampleDrive *drive,
          gfloat       *eye,
          gfloat       *target,
          gfloat       *fov)
{
	Run              *run = (Run *) drive->own;
	const ExampleCar *car = &run->car[0];
	const gdouble     t = drive->time;

	*fov = 48.0f;
	if (t < FIRST || (t >= RESET && t < SECOND))
	{
		/* close to a front tire, from the side and from the same place both times */
		eye[0] = 1.75f; eye[1] = 0.24f; eye[2] = 3.3f;
		target[0] = 1.42f; target[1] = 0.30f; target[2] = 0.8f;
		*fov = 25.0f;
	}
	else if (t < 6.5)
	{
		/* it comes, over the gravel */
		eye[0] = 13.0f; eye[1] = 1.1f; eye[2] = 5.0f;
		example_drive_place (car, 0.0f, 0.7f, 0.0f, target);
	}
	else if (t < 10.5)
	{
		/* beside the rear wheel */
		example_drive_place (car, -4.2f, 0.9f, 2.3f, eye);
		example_drive_place (car, -0.6f, 0.4f, 0.7f, target);
	}
	else if (t < FIRST_END)
	{
		/* where it gets stuck: round it */
		const gfloat turn = 0.6f + 0.11f * (gfloat) (t - 10.5);

		eye[0] = car->m[12] + 5.4f * cosf (turn);
		eye[1] = 1.5f;
		eye[2] = 5.4f * sinf (turn);
		example_drive_place (car, 0.0f, 0.5f, 0.0f, target);
	}
	else if (t < RESET)
	{
		/* over the ruts */
		eye[0] = 17.0f; eye[1] = 2.6f; eye[2] = 3.4f;
		target[0] = 25.0f; target[1] = 0.0f; target[2] = 0.0f;
	}
	else if (t < 28.5)
	{
		eye[0] = 9.0f; eye[1] = 0.7f; eye[2] = 3.4f;
		example_drive_place (car, 0.0f, 0.6f, 0.0f, target);
	}
	else if (t < 34.5)
	{
		/* in front of it, through the mud */
		example_drive_place (car, 5.6f, 1.2f, 3.0f, eye);
		example_drive_place (car, 0.4f, 0.6f, 0.0f, target);
	}
	else if (t < 38.5)
	{
		example_drive_place (car, -4.6f, 1.0f, -2.6f, eye);
		example_drive_place (car, 0.0f, 0.4f, -0.4f, target);
	}
	else if (t < SECOND_END)
	{
		/* the snow, and what lies behind */
		example_drive_place (car, 7.5f, 2.6f, 4.0f, eye);
		example_drive_place (car, -1.0f, 0.4f, 0.0f, target);
	}
	else
	{
		/* both, from the front and above; then along the ruts from beside the one that is
		 * stuck; then the other one, far ahead */
		const gfloat ahead = run->car[0].m[12];

		if (t < 54.5)
		{
			eye[0] = ahead + 11.0f; eye[1] = 4.6f; eye[2] = 8.0f;
			target[0] = ahead + 2.0f; target[1] = 0.3f; target[2] = 0.0f;
		}
		else if (t < 58.5)
		{
			eye[0] = ahead - 7.5f; eye[1] = 2.4f; eye[2] = -0.5f;
			target[0] = ahead + 6.0f; target[1] = 0.4f; target[2] = 0.6f;
		}
		else
		{
			example_drive_place (&run->car[1], 7.0f, 2.2f, -3.6f, eye);
			example_drive_place (&run->car[1], -2.0f, 0.4f, 0.0f, target);
		}
		*fov = 52.0f;
	}
}

static void
write_run (ExampleDrive *drive)
{
	const Run    *run = (const Run *) drive->own;
	const Color   white = { 236, 238, 240, 255 };
	const Color   amber = { 246, 176, 66, 255 };
	const gdouble t = drive->time;
	const guint   n = t < SECOND_END ? 1 : 2;
	guint         i;

	if (t < FIRST || (t >= FIRST_END && t < SECOND))
	{
		g_autofree gchar *air = g_strdup_printf ("%s: %.0f kPa", t < FIRST ? "Tires as on a road" : "The ground is reset, and air let out", run->pressure[0]);

		example_drive_panel (drive, 50.0f, 910.0f, 1080.0f, 110.0f);
		example_drive_write (drive, FALSE, 80.0f, 948.0f, white, t >= FIRST_END && t < RESET ? "What 220 kPa left behind" : air);
		return;
	}
	example_drive_panel (drive, 50.0f, n == 1 ? 910.0f : 850.0f, 1080.0f, n == 1 ? 110.0f : 170.0f);
	for (i = 0; i < n; i++)
	{
		const gfloat      y = n == 1 ? 948.0f : 884.0f + 66.0f * (gfloat) i;
		const Color       color = run->pressure[i] > 100.0 ? amber : white;
		g_autofree gchar *air = g_strdup_printf ("Tires at %.0f kPa", run->pressure[i]);
		g_autofree gchar *speed = g_strdup_printf ("%.0f km/h", MAX (3.6 * (gdouble) run->car[i].speed[0], 0.0));
		g_autofree gchar *spin = g_strdup_printf ("%.0f %% wheelspin", 100.0 * run->spin[i]);
		g_autofree gchar *deep = g_strdup_printf ("ruts to %.0f cm", MAX (100.0 * run->deepest[i], 0.0));

		example_drive_write (drive, FALSE, 80.0f, y, color, air);
		example_drive_write (drive, FALSE, 390.0f, y, color, speed);
		example_drive_write (drive, FALSE, 560.0f, y, color, spin);
		example_drive_write (drive, FALSE, 860.0f, y, color, deep);
	}
}

static gboolean
check_run (ExampleDrive *drive)
{
	const Run *run = (const Run *) drive->own;

	g_print ("alone: %.0f m at %.0f kPa, %.0f m at %.0f kPa\n", (gdouble) run->first, HARD, (gdouble) run->second, SOFT);
	g_print ("side by side: %.0f m and %.0f m\n", (gdouble) run->both[0], (gdouble) run->both[1]);
	g_print ("after the reset the ground is off by %g m; its books %s\n", run->whole, lrg_ground_balances (run->ground) ? "balance" : "DO NOT balance");
	return run->first > 25.0f && run->first < 45.0f && run->second > 75.0f && run->both[0] < 45.0f && run->both[1] > run->both[0] + 15.0f
	       && run->whole == 0.0 && lrg_ground_balances (run->ground);
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"offroad-run", "Gravel, mud that gets deeper, snow: once with hard tires, once with soft ones.",
		"offroad.rlevel", END, sizeof (Run), open_run, step_run, look_run, write_run, check_run
	};

	return example_drive_main (argc, argv, &show);
}
