/* campfire.c - a camp fire at night, and a wind that turns
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Seven logs with a flame3d each, which burn in one box.  The program only turns the wind of
 * the level's air-flow3d; flames, embers, light and sound follow.
 */

#include <math.h>

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

typedef struct
{
	LrgAirFlowComponent *air;
	LrgFlameComponent   *log;
	gdouble              watts;
	gdouble              highest;
	guint                n;
	gfloat               speed;          /* m/s, of the wind */
	gfloat               heading;        /* degrees from X to Z */
	gdouble              leans[2];       /* m that the light is off the middle: before the wind, and in it */
	guint                counted[2];
	gboolean             morning;
} Camp;

/* When the wind is what: it turns between them. */
static const struct { gdouble time; gfloat speed, heading; } winds[] = {
	{ 0.0, 0.5f, 0.0f }, { 12.0, 0.5f, 0.0f }, { 15.0, 2.2f, 0.0f }, { 24.0, 2.2f, 0.0f }, { 30.0, 2.2f, 180.0f }, { 38.0, 2.4f, 180.0f }, { 42.0, 4.5f, 235.0f },
	{ 48.0, 4.5f, 260.0f }, { 52.0, 0.5f, 260.0f }, { 62.0, 0.4f, 260.0f }, { 63.0, 0.9f, 330.0f }, { 90.0, 0.9f, 350.0f }
};

/* When it gets dark for a second, and hours go by */
#define NIGHT_ENDS (62.0)

/* The logs are gone, what glows is there, and the sky gets light. */
static void
make_morning (ExampleDrive *drive)
{
	static const gfloat up[3] = { 0.0f, 0.0f, 0.0f }, zenith[3] = { 0.16f, 0.24f, 0.42f }, horizon[3] = { 0.62f, 0.46f, 0.36f }, ground[3] = { 0.07f, 0.07f, 0.07f };
	static const gfloat around[3] = { 0.42f, 0.44f, 0.52f };
	LrgEnvironment     *sky = lrg_world3d_get_environment (drive->world);
	LrgLightComponent  *sun = LRG_LIGHT_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Sun"), LRG_TYPE_LIGHT_COMPONENT));
	const gfloat        low[3] = { 0.24f, 0.9f, 0.0f };
	guint               i;

	for (i = 0; i < 7; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Log%u", i), *fire = g_strdup_printf ("Log%uFire", i);

		lrg_flame_component_put_out (LRG_FLAME_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, fire), LRG_TYPE_FLAME_COMPONENT)));
		lrg_entity3d_set_active (lrg_world3d_find_by_name (drive->world, name), FALSE);
	}
	lrg_entity3d_set_position (lrg_world3d_find_by_name (drive->world, "Embers"), up);
	(void) lrg_flame_component_light (LRG_FLAME_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "LastFire"), LRG_TYPE_FLAME_COMPONENT)));
	lrg_light_component_set_intensity (LRG_LIGHT_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Glow"), LRG_TYPE_LIGHT_COMPONENT)), 0.5f);
	lrg_light_component_set_color (sun, 1.0f, 0.72f, 0.48f);
	lrg_light_component_set_intensity (sun, 0.9f);
	lrg_entity3d_set_rotation_euler (lrg_world3d_find_by_name (drive->world, "Sun"), low);
	if (sky != NULL)
	{
		lrg_environment_set_gradient (sky, zenith, horizon, ground);
		lrg_environment_set_ambient (sky, around, 1.0f);
	}
}

static void
open_camp (ExampleDrive *drive)
{
	Camp *camp = (Camp *) drive->own;

	camp->log = LRG_FLAME_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Log0Fire"), LRG_TYPE_FLAME_COMPONENT));
	/* a film waits for the graphics card */
	lrg_flame_component_set_offline (drive->world, TRUE);
}

static void
step_camp (ExampleDrive *drive)
{
	Camp         *camp = (Camp *) drive->own;
	LrgFlame     *flame = lrg_flame_component_get_flame (camp->log);
	LrgFlameState state;
	guint         i;

	if (!camp->morning && drive->time > NIGHT_ENDS)
	{
		make_morning (drive);
		camp->morning = TRUE;
	}
	for (i = 0; i + 2u < G_N_ELEMENTS (winds) && drive->time > winds[i + 1u].time; i++)
		;
	{
		const gfloat by = (gfloat) CLAMP ((drive->time - winds[i].time) / (winds[i + 1u].time - winds[i].time), 0.0, 1.0);
		const gfloat soft = by * by * (3.0f - 2.0f * by);

		camp->speed = winds[i].speed + soft * (winds[i + 1u].speed - winds[i].speed);
		camp->heading = winds[i].heading + soft * (winds[i + 1u].heading - winds[i].heading);
	}
	/* the air is there from the first step of the level */
	if (camp->air == NULL)
		camp->air = lrg_air_flow_component_find (drive->world);
	if (camp->air != NULL)
		g_object_set (camp->air, "wind-speed", (gdouble) camp->speed, "wind-heading", (gdouble) camp->heading, NULL);
	if (flame == NULL)
		return;
	lrg_flame_get_state (flame, &state);
	camp->watts += state.watts;
	camp->highest = MAX (camp->highest, state.height);
	camp->n++;
	if ((drive->time > 5.0 && drive->time < 12.0) || (drive->time > 17.0 && drive->time < 24.0))
	{
		camp->leans[drive->time > 12.0 ? 1 : 0] += state.middle[0];
		camp->counted[drive->time > 12.0 ? 1 : 0]++;
	}
}

static void
look_camp (ExampleDrive *drive,
           gfloat       *eye,
           gfloat       *target,
           gfloat       *fov)
{
	/* slowly round it, and closer in the end */
	const gfloat t = (gfloat) drive->time;
	const gfloat turn = 1.45f + 0.35f * sinf (0.05f * t);
	const gfloat closer = t > 50.0f ? CLAMP ((t - 50.0f) / 8.0f, 0.0f, 1.0f) : 0.0f;
	const gfloat away = 3.1f - 1.0f * closer * closer * (3.0f - 2.0f * closer);

	eye[0] = away * cosf (turn);
	eye[1] = 1.05f - 0.15f * closer;
	eye[2] = away * sinf (turn);
	target[0] = 0.0f;
	target[1] = 0.62f - 0.12f * closer;
	target[2] = 0.0f;
	*fov = 44.0f;
	if (t > (gfloat) NIGHT_ENDS)
	{
		/* near, and low */
		const gfloat on = t - (gfloat) NIGHT_ENDS;

		eye[0] = 1.75f * cosf (1.1f + 0.02f * on);
		eye[1] = 0.75f - 0.006f * on;
		eye[2] = 1.75f * sinf (1.1f + 0.02f * on);
		target[1] = 0.22f;
		*fov = 40.0f;
	}
}

static void
write_camp (ExampleDrive *drive)
{
	const Camp       *camp = (const Camp *) drive->own;
	const Color       white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	g_autofree gchar *wind = g_strdup_printf ("Wind %.1f m/s", (gdouble) camp->speed);
	/* where it blows, as the camera sees it */
	const gfloat      way = camp->heading * (gfloat) G_PI / 180.0f;

	/* a second of dark before the morning, and one after */
	{
		const gfloat dark = 1.0f - fabsf ((gfloat) (drive->time - NIGHT_ENDS)) / 1.3f;

		if (dark > 0.0f)
			DrawRectangle (0, 0, 7680, 4320, Fade (BLACK, CLAMP (1.5f * dark, 0.0f, 1.0f)));
	}
	if (drive->frame < 3)
		return;
	if (camp->morning && drive->time < NIGHT_ENDS + 6.0)
		example_drive_write (drive, TRUE, 80.0f, 80.0f, white, "Seven hours later");
	example_drive_panel (drive, 50.0f, 936.0f, 420.0f, 90.0f);
	example_drive_write (drive, FALSE, 150.0f, 958.0f, white, wind);
	{
		const gfloat scale = (gfloat) drive->height / 1080.0f, x = 100.0f * scale, y = 981.0f * scale, r = 26.0f * scale;
		const gfloat c = cosf (way), s = sinf (way);

		DrawLineEx ((Vector2) { x - r * c, y - r * s }, (Vector2) { x + r * c, y + r * s }, 4.0f * scale, amber);
		DrawLineEx ((Vector2) { x + r * c, y + r * s }, (Vector2) { x + 0.35f * r * c - 0.45f * r * s, y + 0.35f * r * s + 0.45f * r * c }, 4.0f * scale, amber);
		DrawLineEx ((Vector2) { x + r * c, y + r * s }, (Vector2) { x + 0.35f * r * c + 0.45f * r * s, y + 0.35f * r * s - 0.45f * r * c }, 4.0f * scale, amber);
	}
}

static gboolean
check_camp (ExampleDrive *drive)
{
	const Camp   *camp = (const Camp *) drive->own;
	const gdouble still = camp->leans[0] / MAX (camp->counted[0], 1u), blown = camp->leans[1] / MAX (camp->counted[1], 1u);

	if (camp->n == 0)
	{
		g_print ("no graphics card that computes: nothing burns here\n");
		return TRUE;
	}
	g_print ("%.1f kW in the mean, flames up to %.2f m; the light is %.0f mm off the middle in still air and %.0f in the wind\n", 1e-3 * camp->watts / camp->n, camp->highest,
	         1e3 * still, 1e3 * blown);
	return camp->watts / camp->n > 6e4 && camp->highest > 0.6 && blown > still + 0.05;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"campfire", "A camp fire at night, and a wind that turns.",
		"campfire.rlevel", 80.0, sizeof (Camp), open_camp, step_camp, look_camp, write_camp, check_camp
	};

	return example_drive_main (argc, argv, &show);
}
