/* convoy.c - three trucks and cars in a storm, on a road that is washed away
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A 4x4, a truck with crates and a tractor with a trailer of concrete go along a road in the
 * rain.  Water has taken a piece of the road.  A bulldozer pushes sand into the hole, a tire
 * with a nail in it gets air again meanwhile, and they go on.  Behind it the road is mud: the
 * heavy one does not get through, and the truck pulls it out by a strap.
 *
 * Nobody here is moved by the program.  Everybody has a driver with pedals and a wheel; the
 * program only says who goes when, as somebody with a radio would.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define END      92.0           /* s of the film */
#define STOP     38.0f          /* m: the first one stops there, before the washout */
#define HOLE     56.2f          /* m, its middle */
#define NAIL     22.0f          /* m: a nail lies there */
#define AHEAD    69.0f          /* m: the truck waits there for the last one */
#define CLEAR    76.0f          /* m: there the last wheels of the trailer are over the hole */
#define YARD     150.0f         /* m */
#define LAPSE    5u
#define FLASHES  5

enum
{
	COMES,          /* along the road */
	LOOKS,          /* they stand before the hole */
	FILLS,          /* the bulldozer works */
	CLEARS,         /* and goes out of the way */
	CROSSES,        /* one after the other, and through the mud */
	STUCK,          /* the last one does not get through */
	HOOKED,         /* the strap is on */
	PULLS,
	GOES_ON,
	N_PARTS
};

typedef struct
{
	ExampleCar                   scout, truck, hauler;
	LrgEntity3D                 *trailer, *dozer;
	LrgEntity3D                 *cargo[8];
	LrgMotorDriverComponent     *driver[3];
	LrgMachineOperatorComponent *operates;
	LrgTrackDriveComponent      *tracks;
	LrgTowLineComponent         *strap;
	LrgGround                   *ground;
	LrgLightComponent           *sun;
	LrgWeatherEffect            *rain;
	guint                        part;
	gdouble                      at[N_PARTS];       /* s of the film when each part began */
	gdouble                      still;             /* s that the last one has not moved */
	gboolean                     filled, nailed, mended;
	gdouble                      deep;              /* m, the hole before and after */
	gdouble                      left;
	gfloat                       pull, most;        /* N */
	gfloat                       stuck_at;          /* m */
	gfloat                       backs;             /* m that the bulldozer went back */
	gfloat                       left_from[3];
	gfloat                       eye[3], target[3], fov;
	/* what the storm sounds like */
	guint32                      noise;
	gfloat                       low[2][3];
	gdouble                      heard;
} Convoy;

static const gdouble flashes[FLASHES] = { 3.2, 15.5, 41.0, 66.0, 88.0 };

static void
filled (LrgMachineOperatorComponent *operates,
        gboolean                     good,
        Convoy                      *own)
{
	(void) operates;
	own->filled = good;
}

/* rain is noise, a thunder is the lowest part of it, some seconds after its flash */
static void
hear_storm (ExampleDrive *drive,
            gfloat       *samples,
            guint         n_frames)
{
	Convoy *own = (Convoy *) drive->own;
	guint   i, k, f;

	for (i = 0; i < n_frames; i++)
	{
		gfloat rolls = 0.0f;

		own->heard += 1.0 / EXAMPLE_FILM_RATE;
		for (f = 0; f < FLASHES; f++)
		{
			const gdouble t = own->heard - flashes[f] - 1.1 - 0.5 * (f % 3);

			if (t > 0.0 && t < 9.0)
				rolls += (gfloat) (MIN (t / 0.08, 1.0) * exp (-t / 1.7) * (0.7 + 0.3 * sin (9.0 * t + f) * sin (3.7 * t)));
		}
		for (k = 0; k < 2; k++)
		{
			gfloat white;

			own->noise = own->noise * 1664525u + 1013904223u;
			white = (gfloat) (gint32) own->noise / 2147483648.0f;
			own->low[k][0] += 0.32f * (white - own->low[k][0]);
			own->low[k][1] += 0.014f * (white - own->low[k][1]);
			own->low[k][2] += 0.010f * (own->low[k][1] - own->low[k][2]);
			samples[2 * i + k] += 0.040f * (own->low[k][0] - own->low[k][1]) + 5.0f * rolls * own->low[k][2];
		}
	}
}

static void
open_convoy (ExampleDrive *drive)
{
	static const gchar *const names[3] = { "Scout", "Truck", "Hauler" };
	Convoy                   *own = (Convoy *) drive->own;
	LrgWorld3D               *world = drive->world;
	gdouble                   masses[LRG_GROUND_SOILS];
	guint                     i;
	gdouble                   x, z;

	example_drive_find (drive, &own->scout, "Scout", "ada");
	example_drive_find (drive, &own->truck, "Truck", "tom");
	example_drive_find (drive, &own->hauler, "Hauler", "bruno");
	for (i = 0; i < 3; i++)
		own->driver[i] = LRG_MOTOR_DRIVER_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, names[i]), LRG_TYPE_MOTOR_DRIVER_COMPONENT));
	for (i = 0; i < 8; i++)
	{
		g_autofree gchar *name = g_strdup_printf (i < 4 ? "Crate%u" : "Block%u", i % 4 + 1);

		own->cargo[i] = lrg_world3d_find_by_name (world, name);
	}
	own->trailer = lrg_world3d_find_by_name (world, "Trailer");
	own->dozer = lrg_world3d_find_by_name (world, "Dozer");
	own->operates = LRG_MACHINE_OPERATOR_COMPONENT (lrg_entity3d_get_component (own->dozer, LRG_TYPE_MACHINE_OPERATOR_COMPONENT));
	own->tracks = LRG_TRACK_DRIVE_COMPONENT (lrg_entity3d_get_component (own->dozer, LRG_TYPE_TRACK_DRIVE_COMPONENT));
	own->strap = LRG_TOW_LINE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Strap"), LRG_TYPE_TOW_LINE_COMPONENT));
	own->ground = lrg_ground_component_get_ground (LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Field"), LRG_TYPE_GROUND_COMPONENT)));
	g_signal_connect (own->operates, "finished", G_CALLBACK (filled), own);
	/* what the water did: a ditch across the road with washed sides, wider where it came from */
	for (z = -7.0; z <= 7.0; z += 0.2)
	{
		const gdouble wide = 3.8 + 0.07 * (z + 7.0);

		for (x = 0.0; x <= wide; x += 0.2)
			(void) lrg_ground_dig (own->ground, (gdouble) HOLE + x - 0.5 * wide + 0.35 * sin (0.9 * z), z, 0.25,
			                       -(0.45 + 0.05 * sin (2.1 * z + x)) * 0.5 * (1.0 - cos (2.0 * G_PI * (x + 0.1) / (wide + 0.2))), masses);
	}
	/* and the sand that was brought for it, beside the road */
	for (i = 0; i < 16; i++)
	{
		/* along the way from the bulldozer to the hole, and to both sides of it */
		const gdouble along = 2.4 + 0.45 * (i % 8), aside = i < 8 ? -0.75 : 0.75;

		(void) lrg_ground_pour (own->ground, 63.4 - 0.816 * along + 0.578 * aside, 5.1 - 0.578 * along - 0.816 * aside, 1.0, LRG_GROUND_SOIL_SAND, 700.0);
	}
	own->deep = -lrg_ground_get_height (own->ground, (gdouble) HOLE, 0.0);
	own->noise = 20261230u;
	drive->hear = hear_storm;
	if (drive->draws)
	{
		LrgRain *rain = lrg_rain_new ();

		own->rain = LRG_WEATHER_EFFECT (rain);
		lrg_weather_effect_set_space (own->rain, LRG_WEATHER_SPACE_WORLD);
		lrg_rain_set_drop_count (rain, 9000);
		lrg_rain_set_drop_thickness (rain, 0.007f);
		lrg_rain_set_color (rain, 196, 202, 210, 150);
		lrg_weather_effect_set_wind (own->rain, -2.4f, 0.8f);
		lrg_weather_effect_activate (own->rain);
		g_object_set_data_full (G_OBJECT (world), "rain", rain, g_object_unref);
		own->sun = LRG_LIGHT_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Sun"), LRG_TYPE_LIGHT_COMPONENT));
	}
}

static void
begin_part (ExampleDrive *drive,
            guint         part)
{
	Convoy *own = (Convoy *) drive->own;

	own->part = part;
	own->at[part] = drive->time;
	if (!drive->draws)
		g_print ("%5.1f s: part %u; scout %.1f, truck %.1f, hauler %.1f m\n", drive->time, part, (gdouble) own->scout.m[12], (gdouble) own->truck.m[12], (gdouble) own->hauler.m[12]);
}

static void
say (Convoy            *own,
     guint              who,
     LrgMotorDriverJob  job)
{
	g_object_set (own->driver[who], "job", job, NULL);
}

/* 0 to 1: how bright a flash is just now */
static gfloat
read_flash (gdouble time)
{
	gfloat out = 0.0f;
	guint  i;

	for (i = 0; i < FLASHES; i++)
	{
		const gdouble t = time - flashes[i];

		if (t >= 0.0 && t < 0.6)
			out = MAX (out, (gfloat) (exp (-t / 0.05) + 0.7 * (t > 0.16 ? exp (-(t - 0.16) / 0.09) : 0.0)));
	}
	return MIN (out, 1.0f);
}

static void
step_convoy (ExampleDrive *drive)
{
	Convoy       *own = (Convoy *) drive->own;
	const gdouble since = drive->time - own->at[own->part];
	guint         i;

	example_drive_read (&own->scout);
	example_drive_read (&own->truck);
	example_drive_read (&own->hauler);
	if (drive->frame == 1)
	{
		ExampleCar *const cars[3] = { &own->scout, &own->truck, &own->hauler };

		for (i = 0; i < 3; i++)
			g_object_set (cars[i]->motor, "lights", LRG_CAR_LIGHTS_LOW, "wipers", 2, "rain", 12.0f, "air-temperature", 281.15f, "air-humidity", 0.95f, "blower", 0.5f, "screen", 1.0f, NULL);
	}
	/* a nail goes in, and the tire is soft when they stand */
	if (!own->nailed && own->scout.m[12] > NAIL)
	{
		own->nailed = TRUE;
		if (!lrg_motor_vehicle_component_set_fault (own->scout.motor, "tires/front-right", 0.75, NULL))
			g_warning ("no tire to break");
	}
	switch (own->part)
	{
	case COMES:
		if (drive->time > 1.0 && drive->time < 1.02)
			for (i = 0; i < 3; i++)
				say (own, i, LRG_MOTOR_DRIVER_JOB_FOLLOW);
		if (own->scout.m[12] > STOP)
			say (own, 0, LRG_MOTOR_DRIVER_JOB_REST);
		if (own->scout.m[12] > STOP && own->scout.speed[0] < 0.1f && own->truck.speed[0] < 1.2f)
			begin_part (drive, LOOKS);
		break;
	case LOOKS:
		if (since > 3.0)
		{
			g_object_set (own->operates, "job", LRG_MACHINE_JOB_FILL, NULL);
			begin_part (drive, FILLS);
		}
		break;
	case FILLS:
		drive->lapse = since > 5.5 ? LAPSE : 1u;
		if (!own->mended && since > 5.0)
		{
			own->mended = TRUE;
			lrg_motor_vehicle_component_repair (own->scout.motor);
		}
		if (lrg_component_get_enabled (LRG_COMPONENT (own->operates)) && own->filled)
		{
			drive->lapse = 1u;
			own->left = -lrg_ground_get_height (own->ground, (gdouble) HOLE, 0.0);
			g_object_set (own->operates, "job", LRG_MACHINE_JOB_REST, NULL);
			lrg_entity3d_get_world_position (own->dozer, own->left_from);
			begin_part (drive, CLEARS);
		}
		break;
	case CLEARS:
	{
		gfloat now[3];

		lrg_entity3d_get_world_position (own->dozer, now);
		own->backs = hypotf (now[0] - own->left_from[0], now[2] - own->left_from[2]);
		g_object_set (own->tracks, "left", own->backs < 4.0f ? -0.9f : 0.0f, "right", own->backs < 4.0f ? -0.9f : 0.0f, NULL);
		if (own->backs >= 4.0f || since > 8.0)
		{
			g_object_set (own->tracks, "left", 0.0f, "right", 0.0f, NULL);
			g_object_set (own->driver[0], "most", 5.0f, NULL);
			g_object_set (own->driver[1], "most", 4.5f, NULL);
			g_object_set (own->driver[2], "most", 4.0f, NULL);
			say (own, 0, LRG_MOTOR_DRIVER_JOB_FOLLOW);
			begin_part (drive, CROSSES);
		}
		break;
	}
	case CROSSES:
	{
		LrgMotorDriverState state;

		/* each one waits behind the hole for the next */
		if (own->scout.m[12] > AHEAD + 28.0f)
			say (own, 0, LRG_MOTOR_DRIVER_JOB_REST);
		if (own->truck.m[12] > AHEAD - 2.0f)
			say (own, 1, LRG_MOTOR_DRIVER_JOB_REST);
		g_object_get (own->driver[2], "state", &state, NULL);
		own->still = own->hauler.m[12] > HOLE - 12.0f && own->hauler.speed[0] < 0.25f ? own->still + DRIVE_STEP : MAX (own->still - DRIVE_STEP, 0.0);
		if (own->truck.m[12] > AHEAD - 2.0f && own->truck.speed[0] < 0.05f && (state == LRG_MOTOR_DRIVER_STATE_STUCK || own->still > 6.0))
		{
			own->stuck_at = own->hauler.m[12];
			say (own, 2, LRG_MOTOR_DRIVER_JOB_REST);
			begin_part (drive, STUCK);
		}
		break;
	}
	case STUCK:
		if (since > 3.0)
		{
			g_object_set (own->strap, "hooked", TRUE, NULL);
			begin_part (drive, HOOKED);
		}
		break;
	case HOOKED:
		if (since > 3.0)
		{
			/* who tows only pulls: to and fro would be into the one behind */
			g_object_set (own->driver[1], "most", 1.6f, "faster", 0.8f, "tries", 0u, NULL);
			g_object_set (own->driver[2], "most", 1.3f, "watches", FALSE, NULL);
			say (own, 1, LRG_MOTOR_DRIVER_JOB_FOLLOW);
			say (own, 2, LRG_MOTOR_DRIVER_JOB_FOLLOW);
			begin_part (drive, PULLS);
		}
		break;
	case PULLS:
		g_object_get (own->strap, "tension", &own->pull, NULL);
		own->most = MAX (own->most, own->pull);
		if (own->hauler.m[12] > CLEAR)
		{
			g_object_set (own->strap, "hooked", FALSE, NULL);
			g_object_set (own->driver[0], "most", 9.0f, NULL);
			g_object_set (own->driver[1], "most", 8.0f, "faster", 1.2f, "tries", 3u, NULL);
			g_object_set (own->driver[2], "most", 7.0f, "watches", TRUE, NULL);
			say (own, 0, LRG_MOTOR_DRIVER_JOB_FOLLOW);
			begin_part (drive, GOES_ON);
		}
		break;
	default:
		break;
	}
	if (own->rain != NULL)
	{
		const gfloat flash = read_flash (drive->time);

		lrg_weather_effect_update (own->rain, DRIVE_STEP);
		if (own->sun != NULL)
			g_object_set (own->sun, "intensity", 0.5f + 7.0f * flash, NULL);
	}
}

static void
look_convoy (ExampleDrive *drive,
             gfloat       *eye,
             gfloat       *target,
             gfloat       *fov)
{
	Convoy       *own = (Convoy *) drive->own;
	const gdouble t = drive->time, since = t - own->at[own->part];
	guint         k;

	*fov = 48.0f;
	switch (own->part)
	{
	case COMES:
		if (t < 6.5)
		{
			/* they come out of the rain */
			eye[0] = 24.0f; eye[1] = 1.1f; eye[2] = 4.6f;
			example_drive_place (&own->scout, 0.0f, 1.0f, 0.0f, target);
			target[2] -= 0.8f;
			*fov = 38.0f;
		}
		else
		{
			/* beside them */
			example_drive_place (&own->truck, 9.0f, 0.0f, 9.5f, eye);
			eye[1] = 2.6f;
			example_drive_place (&own->truck, -2.0f, 1.2f, 0.0f, target);
			*fov = 60.0f;
		}
		break;
	case LOOKS:
		eye[0] = HOLE + 4.8f; eye[1] = 2.7f; eye[2] = -5.4f;
		target[0] = HOLE - 4.0f; target[1] = 0.2f; target[2] = 0.4f;
		*fov = 58.0f;
		break;
	case FILLS:
		if (since > 1.5 && since < 5.5)
		{
			/* the tire with the nail */
			example_drive_place (&own->scout, 2.5f, 0.45f, 2.5f, eye);
			example_drive_place (&own->scout, 1.42f, 0.36f, 0.8f, target);
			*fov = 36.0f;
			break;
		}
		eye[0] = HOLE - 4.5f; eye[1] = 3.4f; eye[2] = -5.5f;
		target[0] = HOLE + 3.6f; target[1] = 0.2f; target[2] = 2.0f;
		*fov = 52.0f;
		break;
	case CLEARS:
		eye[0] = HOLE - 4.5f; eye[1] = 3.4f; eye[2] = -5.5f;
		target[0] = HOLE + 3.6f; target[1] = 0.2f; target[2] = 2.0f;
		*fov = 52.0f;
		break;
	case CROSSES:
		if (since < 6.0)
		{
			eye[0] = HOLE + 6.5f; eye[1] = 0.9f; eye[2] = -4.2f;
			example_drive_place (&own->scout, 0.0f, 0.7f, 0.0f, target);
		}
		else if (own->truck.m[12] < HOLE + 7.0f)
		{
			/* through the wheels of the truck, over what was a hole */
			eye[0] = HOLE + 5.5f; eye[1] = 1.2f; eye[2] = -6.0f;
			example_drive_place (&own->truck, 0.0f, 1.0f, 0.0f, target);
			*fov = 56.0f;
		}
		else if (own->hauler.m[12] < HOLE - 13.0f)
		{
			example_drive_place (&own->truck, 7.5f, 0.0f, 4.6f, eye);
			eye[1] = 1.5f;
			example_drive_place (&own->truck, 0.0f, 1.1f, 0.0f, target);
			*fov = 54.0f;
		}
		else
		{
			example_drive_place (&own->hauler, 7.0f, 0.0f, 4.8f, eye);
			eye[1] = 1.4f;
			example_drive_place (&own->hauler, -1.0f, 1.0f, 0.0f, target);
			*fov = 54.0f;
		}
		break;
	case STUCK:
		/* the wheels that dug themselves in */
		example_drive_place (&own->hauler, -0.2f, 0.0f, 4.4f, eye);
		eye[1] = 0.8f;
		example_drive_place (&own->hauler, -2.2f, 0.4f, 0.8f, target);
		break;
	case HOOKED:
	case PULLS:
		if (since < 8.0 || own->part == HOOKED)
		{
			/* both, and the strap */
			eye[0] = 0.5f * (own->hauler.m[12] + own->truck.m[12]) + 1.0f; eye[1] = 2.6f; eye[2] = -12.0f;
			target[0] = eye[0] - 1.0f; target[1] = 0.9f; target[2] = 0.0f;
			*fov = 66.0f;
		}
		else
		{
			example_drive_place (&own->hauler, 8.0f, 0.0f, 3.8f, eye);
			eye[1] = 1.6f;
			example_drive_place (&own->hauler, -1.0f, 1.0f, 0.0f, target);
			*fov = 56.0f;
		}
		break;
	default:
		if (since < 7.0)
		{
			/* what it looks like for who drives first */
			example_drive_place (&own->scout, -0.55f, 1.42f, 0.02f, eye);
			example_drive_place (&own->scout, 8.0f, 0.9f, -0.1f, target);
			*fov = 62.0f;
		}
		else
		{
			eye[0] = YARD + 21.0f; eye[1] = 2.8f; eye[2] = 7.0f;
			example_drive_place (&own->truck, 4.0f, 1.2f, 0.0f, target);
			*fov = 44.0f;
		}
		break;
	}
	for (k = 0; k < 3; k++)
	{
		own->eye[k] = eye[k];
		own->target[k] = target[k];
	}
	own->fov = *fov;
}

static void
write_convoy (ExampleDrive *drive)
{
	Convoy       *own = (Convoy *) drive->own;
	const Color   white = { 236, 238, 240, 255 };
	const Color   amber = { 246, 176, 66, 255 };
	const gdouble since = drive->time - own->at[own->part];
	const gboolean inside = own->part == GOES_ON && since < 7.0;
	const gfloat  flash = read_flash (drive->time);
	const gchar  *says = NULL;

	if (own->rain != NULL && !inside)
	{
		const Camera3D            camera = { { own->eye[0], own->eye[1], own->eye[2] }, { own->target[0], own->target[1], own->target[2] }, { 0.0f, 1.0f, 0.0f }, own->fov, CAMERA_PERSPECTIVE };
		g_autoptr(GrlVector3)     at = grl_vector3_new (own->eye[0], own->eye[1], own->eye[2]);

		BeginMode3D (camera);
		/* the depth of the scene is not kept until here, and what is left there hides all */
		rlDrawRenderBatchActive ();
		rlColorMask (false, false, false, false);
		rlClearScreenBuffers ();
		rlColorMask (true, true, true, true);
		lrg_weather_effect_render_world (own->rain, at);
		EndMode3D ();
	}
	if (flash > 0.02f)
		DrawRectangle (0, 0, 16384, 16384, (Color) { 200, 214, 255, (guint8) (46.0f * flash) });
	switch (own->part)
	{
	case COMES: says = "Three on the road, each with a driver of its own"; break;
	case LOOKS: says = "The water has taken the road"; break;
	case FILLS: says = since > 1.5 && since < 5.5 ? "A nail: the tire is flat, and gets air meanwhile" : "A bulldozer pushes sand into the hole"; break;
	case CLEARS: says = "Good enough to drive on"; break;
	case CROSSES: says = own->hauler.m[12] > HOLE - 8.0f ? "Now the heavy one, on sand that nobody has rolled" : "One after the other"; break;
	case STUCK: says = "It tried to and fro, and gave up"; break;
	case HOOKED: says = "A strap from the truck ahead"; break;
	case PULLS: says = "Both pull"; break;
	default: says = "On to the yard"; break;
	}
	example_drive_panel (drive, 50.0f, 910.0f, 1000.0f, 110.0f);
	example_drive_write (drive, FALSE, 80.0f, 948.0f, white, says);
	if (drive->lapse > 1)
		example_drive_write (drive, FALSE, 860.0f, 948.0f, amber, "5 x as fast");
	else if (own->part == PULLS)
	{
		g_autofree gchar *pull = g_strdup_printf ("strap: %.0f kN", (gdouble) own->pull / 1000.0);

		example_drive_write (drive, FALSE, 780.0f, 948.0f, own->pull > 60000.0f ? amber : white, pull);
	}
}

static gboolean
check_convoy (ExampleDrive *drive)
{
	Convoy  *own = (Convoy *) drive->own;
	guint    i, there = 0;

	for (i = 0; i < 8; i++)
	{
		const gfloat *on = i < 4 ? own->truck.m : NULL;
		gfloat        at[3], m[16];

		if (own->cargo[i] == NULL)
			continue;
		if (on == NULL)
		{
			lrg_entity3d_get_world_matrix (own->trailer, m);
			on = m;
		}
		lrg_entity3d_get_world_position (own->cargo[i], at);
		/* still on it, and not beside it on the road */
		if (at[1] > 1.2f && fabsf (at[0] - on[12]) < 10.0f && fabsf (at[2] - on[14]) < 1.5f)
			there++;
	}
	g_print ("the hole: %.2f m deep, then %.2f m; stuck at %.1f m, pulled with up to %.0f kN\n", own->deep, own->left, (gdouble) own->stuck_at, (gdouble) own->most / 1000.0);
	g_print ("the tire %s; at the end at %.1f, %.1f and %.1f m with %u of 8 pieces of cargo\n", own->mended ? "was mended" : "is flat", (gdouble) own->scout.m[12], (gdouble) own->truck.m[12], (gdouble) own->hauler.m[12], there);
	return own->part == GOES_ON && own->deep > 0.35 && fabs (own->left) < 0.2 && own->mended && own->stuck_at > HOLE - 12.0f && own->most > 5000.0f && there == 8
	       && own->scout.m[12] > YARD && own->hauler.m[12] > CLEAR + 20.0f;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"convoy", "A convoy in a storm: drivers with pedals, a bulldozer that mends the road, and a truck that pulls another out of the sand.",
		"convoy.rlevel", END, sizeof (Convoy), open_convoy, step_convoy, look_convoy, write_convoy, check_convoy
	};

	return example_drive_main (argc, argv, &show);
}
