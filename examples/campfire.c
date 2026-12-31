/* campfire.c - a camp fire at night, and a wind that turns
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

typedef struct
{
	LrgAirFlowComponent *air;
	gdouble              watts;
	gdouble              highest;
	guint                n;
} Camp;

static void
open_camp (ExampleDrive *drive)
{
	Camp *camp = (Camp *) drive->own;

	camp->air = lrg_air_flow_component_find (drive->world);
	lrg_flame_component_set_offline (drive->world, TRUE);
}

static void
step_camp (ExampleDrive *drive)
{
	Camp              *camp = (Camp *) drive->own;
	LrgFlameComponent *log = LRG_FLAME_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Log0Fire"), LRG_TYPE_FLAME_COMPONENT));
	LrgFlame          *flame = lrg_flame_component_get_flame (log);

	if (flame != NULL)
	{
		LrgFlameState state;

		lrg_flame_get_state (flame, &state);
		camp->watts += state.watts;
		camp->highest = MAX (camp->highest, state.height);
		camp->n++;
		if (camp->n % 60 == 0 && g_getenv ("DBG")) { guint n[3]; gsize k; gfloat *o = lrg_flame_read (flame, n); gdouble hot = 0, soot = 0; for (k = 0; k < (gsize) n[0] * n[1] * n[2]; k++) { hot = MAX (hot, o[7 * k + 3]); soot = MAX (soot, o[7 * k + 6]); } g_printerr ("%.1f kW %.2f m, hottest %.0f soot %.4f\n", state.watts / 1e3, state.height, hot, soot); g_free (o); }
	}
}

static void
look_camp (ExampleDrive *drive,
           gfloat       *eye,
           gfloat       *target,
           gfloat       *fov)
{
	(void) drive;
	eye[0] = 0.4f;
	eye[1] = 1.05f;
	eye[2] = 3.4f;
	target[0] = 0.0f;
	target[1] = 0.62f;
	target[2] = 0.0f;
	*fov = 42.0f;
}

static void
write_camp (ExampleDrive *drive)
{
	(void) drive;
}

static gboolean
check_camp (ExampleDrive *drive)
{
	const Camp *camp = (const Camp *) drive->own;

	g_print ("%.1f kW in the mean, flames up to %.2f m\n", 1e-3 * camp->watts / MAX (camp->n, 1u), camp->highest);
	return TRUE;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"campfire", "A camp fire at night, and a wind that turns.",
		"campfire.rlevel", 20.0, sizeof (Camp), open_camp, step_camp, look_camp, write_camp, check_camp
	};

	return example_drive_main (argc, argv, &show);
}
