/* winch-out.c - a truck winches a 4x4 out of the mud, and then climbs over rocks
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A 4x4 with its tires as hard as on a road digs itself in. A truck stands on firm ground, its rope
 * is hooked on, and its winch pulls the car out: the rope shows how hard the mud holds it.
 * Then the truck crawls over rocks in low range, wheel by wheel, on three solid axles.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define PACE      5.0f          /* m/s that the foot in the 4x4 tries to hold */
#define GOES      1.0           /* s: it drives in */
#define GIVES_UP  13.0
#define HOOKED    15.0          /* the rope is on, and hangs */
#define REELS     17.0
#define FASTER    22.0          /* time runs six times as fast */
#define SLOWER    37.0
#define ROCKS     41.0          /* the truck stands in front of the rocks */
#define CRAWLS    42.0
#define END       72.0
#define LAPSE     6u
#define FIRM      36.3f         /* m: where the 4x4 stands on gravel */
#define LANE      40.0f         /* m: the rocks are there */
#define CRAWL     1.0f          /* m/s */

typedef struct
{
	ExampleCar                stuck;
	ExampleCar                truck;
	LrgVehicleWinchComponent *winch;
	guint                     part;
	gfloat                    dug;          /* m that it came by itself */
	gfloat                    pull;         /* N now */
	gfloat                    most;         /* N, the largest pull */
	gfloat                    out;          /* m of rope */
	gfloat                    twist;        /* degrees between the front axle and the rear one */
	gfloat                    twisted;      /* the most of it */
	gfloat                    freed;        /* m, where the winch left the 4x4 */
	gfloat                    start;        /* m, where the crawl began */
	gboolean                  snapped;
} Winch;

/* A rock is met where it is seen: what it is drawn with is what a tire feels. */
static void
harden_rocks (ExampleDrive *drive)
{
	/* the rocks of the level, in its order */
	static const gchar *const looks[] = { "low", "low", "high", "low", "high", "low", "long", "high", "high", "high", "low", "long", "high", "low" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (looks); i++)
	{
		g_autoptr(GError)      error = NULL;
		g_autofree gchar      *name = g_strdup_printf ("Rock%u", i + 1);
		g_autofree gchar      *file = g_strdup_printf ("rock-%s.mesh.yaml", looks[i]);
		g_autofree gchar      *path = g_build_filename (drive->data, "vehicles", "stage", file, NULL);
		g_autoptr(LrgMeshData) mesh = lrg_mesh_recipe_load_mesh (path, &error);
		LrgEntity3D           *rock = lrg_world3d_find_by_name (drive->world, name);
		const gfloat          *points;
		const guint32         *triangles;
		gsize                  n_points = 0, n_triangles = 0;

		if (mesh == NULL || rock == NULL)
			g_error ("%s: %s", name, error != NULL ? error->message : "not in the level");
		points = lrg_mesh_data_get_positions (mesh, &n_points);
		triangles = lrg_mesh_data_get_indices (mesh, &n_triangles);
		lrg_collider_component3d_set_mesh_data (LRG_COLLIDER_COMPONENT3D (lrg_entity3d_get_component (rock, LRG_TYPE_COLLIDER_COMPONENT3D)),
		                                        points, n_points, triangles, n_triangles);
	}
}

static void
open_winch (ExampleDrive *drive)
{
	Winch *own = (Winch *) drive->own;

	harden_rocks (drive);
	example_drive_find (drive, &own->stuck, "Stuck", "ada");
	example_drive_find (drive, &own->truck, "Truck", "tom");
	own->winch = LRG_VEHICLE_WINCH_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Winch"), LRG_TYPE_VEHICLE_WINCH_COMPONENT));
	if (drive->draws)
	{
		/* a rope of steel */
		g_autoptr(LrgMaterial) steel = lrg_material_new ();

		lrg_material_set_base_color (steel, 0.10f, 0.10f, 0.105f, 1.0f);
		lrg_material_set_metallic (steel, 0.6f);
		lrg_material_set_roughness (steel, 0.55f);
		lrg_mesh_renderer_component_set_material (LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (own->winch)),
		                                                                                                   LRG_TYPE_MESH_RENDERER_COMPONENT)), G_OBJECT (steel));
	}
}

/* Each part of the story begins once. */
static gboolean
is_time (ExampleDrive *drive,
         guint         part,
         gdouble       at)
{
	Winch *own = (Winch *) drive->own;

	if (own->part != part || drive->time < at)
		return FALSE;
	own->part++;
	return TRUE;
}

/* How far the first axle leans against the last one. */
static gfloat
read_twist (LrgMotorVehicle *vehicle)
{
	gfloat lean[2];
	guint  i;

	for (i = 0; i < 2; i++)
	{
		LrgMotorWheel left, right;

		lrg_motor_vehicle_get_wheel (vehicle, 2 * i, 0, &left);
		lrg_motor_vehicle_get_wheel (vehicle, 2 * i, 1, &right);
		lean[i] = (gfloat) (left.height - right.height) / 2.05f;
	}
	return fabsf (atanf (lean[0]) - atanf (lean[1])) * 57.29578f;
}

static void
step_winch (ExampleDrive *drive)
{
	Winch           *own = (Winch *) drive->own;
	LrgMotorVehicle *truck;
	gfloat           v;

	example_drive_read (&own->stuck);
	example_drive_read (&own->truck);
	truck = lrg_motor_vehicle_component_get_vehicle (own->truck.motor);
	v = own->stuck.speed[0];
	if (is_time (drive, 0, DRIVE_STEP))
		g_object_set (own->truck.motor, "brake", 0.6f, "hand-brake", 1.0f, "mode", LRG_GEARBOX_MODE_NEUTRAL, NULL);
	else if (is_time (drive, 1, GIVES_UP))
	{
		own->dug = own->stuck.m[12];
		g_object_set (own->stuck.motor, "mode", LRG_GEARBOX_MODE_NEUTRAL, "throttle", 0.0f, "brake", 0.0f, "steer", 0.0f, NULL);
	}
	else if (is_time (drive, 2, HOOKED))
		g_object_set (own->winch, "hooked", TRUE, NULL);
	else if (is_time (drive, 3, REELS))
		g_object_set (own->winch, "drive", 1.0f, NULL);
	else if (is_time (drive, 4, ROCKS))
	{
		const gfloat at[3] = { -2.0f, 0.0f, LANE };
		const gfloat none[3] = { 0.0f, 0.0f, 0.0f };

		own->freed = own->stuck.m[12];
		g_object_set (own->winch, "drive", 0.0f, "hooked", FALSE, NULL);
		lrg_entity3d_set_position (own->truck.entity, at);
		lrg_entity3d_set_rotation_euler (own->truck.entity, none);
		lrg_rigid_body_component_set_linear_velocity (own->truck.body, none);
		lrg_rigid_body_component_set_angular_velocity (own->truck.body, none);
	}
	else if (is_time (drive, 5, CRAWLS))
	{
		/* the driver picks the gear: a box that does so itself hunts between two */
		own->start = own->truck.m[12];
		(void) lrg_motor_vehicle_set_low (truck, TRUE);
		(void) lrg_gearbox_select_gear (lrg_motor_vehicle_get_gearbox (truck), 1);
	}
	drive->lapse = drive->time >= FASTER && drive->time < SLOWER ? LAPSE : 1u;
	if (own->part == 1)
		g_object_set (own->stuck.motor, "throttle", drive->time > GOES ? CLAMP (0.25f + (PACE - v) * 0.4f, 0.0f, 1.0f) : 0.0f,
		              "brake", drive->time > GOES ? 0.0f : 1.0f, "steer", CLAMP (-own->stuck.m[14] * 0.15f - own->stuck.m[2] * 1.5f, -1.0f, 1.0f), NULL);
	if (own->part == 3 || own->part == 4)
	{
		/* it is out: the winch stops, and the brakes hold it */
		if (own->stuck.m[12] > FIRM)
		{
			g_object_set (own->winch, "drive", 0.0f, NULL);
			g_object_set (own->stuck.motor, "brake", 1.0f, NULL);
		}
		g_object_get (own->winch, "tension", &own->pull, "out", &own->out, "snapped", &own->snapped, NULL);
		own->most = MAX (own->most, own->pull);
	}
	if (own->part >= 5)
	{
		const gfloat ahead = own->truck.speed[0];
		const gfloat off = LANE - own->truck.m[14];

		own->twist += 0.1f * (read_twist (truck) - own->twist);
		own->twisted = MAX (own->twisted, own->twist);
		if (own->part >= 6)
			g_object_set (own->truck.motor, "throttle", CLAMP (0.15f + (CRAWL - ahead) * 0.8f, 0.0f, 1.0f), "brake", CLAMP ((ahead - CRAWL - 0.3f) * 0.5f, 0.0f, 1.0f),
			              "hand-brake", 0.0f, "mode", LRG_GEARBOX_MODE_MANUAL, "steer", CLAMP (off * 0.4f - own->truck.m[2] * 2.0f, -1.0f, 1.0f), NULL);
	}
}

static void
look_winch (ExampleDrive *drive,
            gfloat       *eye,
            gfloat       *target,
            gfloat       *fov)
{
	const Winch      *own = (const Winch *) drive->own;
	const ExampleCar *car = &own->stuck;
	const ExampleCar *truck = &own->truck;
	const gdouble     t = drive->time;

	*fov = 46.0f;
	if (t < 6.0)
	{
		eye[0] = 15.0f; eye[1] = 1.0f; eye[2] = 5.4f;
		example_drive_place (car, 0.0f, 0.7f, 0.0f, target);
	}
	else if (t < GIVES_UP)
	{
		/* beside the wheels that dig */
		example_drive_place (car, 3.6f, 1.1f, 3.6f, eye);
		example_drive_place (car, 0.0f, 0.4f, 0.0f, target);
	}
	else if (t < REELS + 1.0)
	{
		/* both, and the rope between them */
		eye[0] = 34.0f; eye[1] = 4.4f; eye[2] = 15.5f;
		target[0] = 35.5f; target[1] = 0.6f; target[2] = 0.0f;
		*fov = 58.0f;
	}
	else if (t < 24.0)
	{
		example_drive_place (car, 5.2f, 1.2f, 3.4f, eye);
		example_drive_place (car, 0.6f, 0.4f, 0.0f, target);
	}
	else if (t < 29.0)
	{
		/* over the winch, along the rope */
		example_drive_place (truck, 2.2f, 3.9f, 2.6f, eye);
		example_drive_place (car, 0.0f, 0.3f, 0.0f, target);
		*fov = 40.0f;
	}
	else if (t < ROCKS)
	{
		example_drive_place (car, 6.0f, 2.2f, 6.5f, eye);
		example_drive_place (car, 0.5f, 0.5f, 0.0f, target);
		*fov = 52.0f;
	}
	else if (t < 50.0)
	{
		/* low, in front of it */
		example_drive_place (truck, 8.0f, 0.0f, 3.8f, eye);
		eye[1] = 1.0f;
		example_drive_place (truck, 1.0f, 1.2f, 0.0f, target);
	}
	else if (t < 60.0)
	{
		/* beside the axles */
		example_drive_place (truck, -0.4f, 0.0f, 6.8f, eye);
		eye[1] = 1.0f;
		example_drive_place (truck, -0.2f, 1.0f, 0.0f, target);
		*fov = 56.0f;
	}
	else
	{
		example_drive_place (truck, -9.0f, 0.0f, 3.4f, eye);
		eye[1] = 1.7f;
		example_drive_place (truck, 0.0f, 1.1f, 0.0f, target);
	}
}

static void
write_winch (ExampleDrive *drive)
{
	const Winch *own = (const Winch *) drive->own;
	const Color   white = { 236, 238, 240, 255 };
	const Color   amber = { 246, 176, 66, 255 };
	const gdouble t = drive->time;

	example_drive_panel (drive, 50.0f, 910.0f, 1180.0f, 110.0f);
	if (own->part <= 1)
	{
		g_autofree gchar *speed = g_strdup_printf ("%.0f km/h", MAX (3.6 * (gdouble) own->stuck.speed[0], 0.0));

		example_drive_write (drive, FALSE, 80.0f, 948.0f, white, t < 6.0 ? "Tires as hard as on a road, deep mud" : "The harder it tries, the deeper it digs");
		example_drive_write (drive, FALSE, 900.0f, 948.0f, white, speed);
	}
	else if (own->part <= 4)
	{
		g_autofree gchar *pull = g_strdup_printf ("rope: %.1f kN", (gdouble) own->pull / 1000.0);
		g_autofree gchar *out = g_strdup_printf ("%.1f m out", (gdouble) own->out);

		if (own->part < 3)
			example_drive_write (drive, FALSE, 80.0f, 948.0f, white, "Stuck. A truck stands on firm ground");
		else
		{
			example_drive_write (drive, FALSE, 80.0f, 948.0f, white, own->stuck.m[12] > FIRM ? "Out" : own->part == 3 ? "The rope is hooked on" : "The winch pulls");
			example_drive_write (drive, FALSE, 460.0f, 948.0f, own->pull > 20000.0f ? amber : white, pull);
			example_drive_write (drive, FALSE, 780.0f, 948.0f, white, out);
			if (drive->lapse > 1)
				example_drive_write (drive, FALSE, 1010.0f, 948.0f, amber, "6 x as fast");
		}
	}
	else
	{
		g_autofree gchar *twist = g_strdup_printf ("axles twisted by %.0f\u00b0", (gdouble) own->twist);
		g_autofree gchar *speed = g_strdup_printf ("%.1f km/h", MAX (3.6 * (gdouble) own->truck.speed[0], 0.0));

		example_drive_write (drive, FALSE, 80.0f, 948.0f, white, "Low range, first gear, all locked");
		example_drive_write (drive, FALSE, 650.0f, 948.0f, white, twist);
		example_drive_write (drive, FALSE, 1040.0f, 948.0f, white, speed);
	}
}

static gboolean
check_winch (ExampleDrive *drive)
{
	const Winch *own = (const Winch *) drive->own;
	const gfloat crawled = own->truck.m[12] - own->start;

	g_print ("stuck after %.1f m; pulled out to %.1f m with up to %.1f kN%s\n", (gdouble) own->dug, (gdouble) own->freed, (gdouble) own->most / 1000.0,
	         own->snapped ? "; the rope broke" : "");
	g_print ("the truck crawled %.1f m over the rocks, %.1f m beside its lane, its axles twisted by up to %.0f degrees\n", (gdouble) crawled,
	         (gdouble) fabsf (own->truck.m[14] - LANE), (gdouble) own->twisted);
	return own->dug > 12.0f && own->dug < 32.0f && own->freed > FIRM - 0.5f && !own->snapped && own->most > 5000.0f && own->most < 80000.0f
	       && crawled > 20.0f && fabsf (own->truck.m[14] - LANE) < 1.5f && own->twisted > 6.0f && own->truck.m[5] > 0.9f;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"winch-out", "A truck winches a 4x4 out of the mud, then crawls over rocks: vehicle-winch3d and three solid axles.",
		"recovery.rlevel", END, sizeof (Winch), open_winch, step_winch, look_winch, write_winch, check_winch
	};

	return example_drive_main (argc, argv, &show);
}
