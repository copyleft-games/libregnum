/* excavator.c - a crawler excavator that digs a hole
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Four buckets: each goes deeper, and is emptied on a heap beside the machine. Somebody in
 * the cab works the levers of boom, stick, bucket and swing (example-digger.h finds how far);
 * what the bucket holds weighs on the machine, and lies on the heap afterwards.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"
#include "example-digger.h"

#define SCOOPS 4u
#define STARTS 1.5             /* s */
#define SIDE   1.45f           /* rad to the heap */

/* Where the teeth go. @y is for the first bucket; @deeper goes down with each. */
typedef struct
{
	const gchar *what;
	gfloat       x, y, tilt, swing;
	gfloat       deeper;
	gfloat       seconds;
} Reach;

static const Reach way[] = {
	{ "reaches out",       7.0f,  0.5f,  0.45f, 0.0f, 0.4f, 2.2f },
	{ "goes in",           6.7f, -0.45f, 0.45f, 0.0f, 1.0f, 1.5f },
	{ "draws",             5.2f, -0.62f, 0.25f, 0.0f, 1.0f, 2.4f },
	{ "curls the bucket",  4.2f, -0.35f, -0.6f, 0.0f, 0.9f, 1.9f },
	{ "lifts",             4.8f,  1.6f,  -1.0f, 0.0f, 0.0f, 2.3f },
	{ "swings",            5.8f,  2.7f,  -0.9f, SIDE, 0.0f, 2.6f },
	{ "empties it",        6.7f,  2.7f,  1.45f, SIDE, 0.0f, 3.0f },
	{ "swings back",       6.5f,  2.0f,  0.4f,  0.0f, 0.0f, 2.3f }
};

typedef struct
{
	Digger        digger;
	LrgComponent *tool;
	LrgEntity3D  *teeth;
	LrgGround    *ground;
	guint         scoop;
	guint         at;               /* in the way */
	gdouble       since;
	gboolean      goes;
	gfloat        load;
	gfloat        most;
	gdouble       hole;
	gdouble       heap;
} Dig;

static void
open_dig (ExampleDrive *drive)
{
	Dig       *dig = (Dig *) drive->own;
	ExampleCar cab = { 0 };

	example_drive_find (drive, &cab, "Machine", "tom");
	digger_init (&dig->digger, cab.entity);
	dig->teeth = lrg_world3d_find_by_name (drive->world, "bucket-tool");
	dig->tool = lrg_entity3d_get_component (dig->teeth, LRG_TYPE_GROUND_TOOL_COMPONENT);
	dig->ground = lrg_ground_component_get_ground (LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Field"), LRG_TYPE_GROUND_COMPONENT)));
	dig->since = STARTS;
}

static void
step_dig (ExampleDrive *drive)
{
	Dig  *dig = (Dig *) drive->own;
	guint i;

	if (drive->time >= STARTS && dig->scoop < SCOOPS)
	{
		const Reach *to = &way[dig->at];
		const gfloat down = 0.36f * (gfloat) dig->scoop * to->deeper;

		dig->goes = TRUE;
		(void) digger_reach (&dig->digger, to->x, to->y - down, to->tilt, to->swing);
		if (drive->time > dig->since + (gdouble) to->seconds + 0.5 * (gdouble) (down * to->deeper))
		{
			dig->since = drive->time;
			if (++dig->at == G_N_ELEMENTS (way))
			{
				dig->at = 0;
				dig->scoop++;
			}
		}
	}
	else if (dig->goes)
		(void) digger_reach (&dig->digger, 6.5f, 0.3f, 0.3f, 0.0f);
	g_object_get (dig->tool, "load", &dig->load, NULL);
	dig->most = MAX (dig->most, dig->load);
	if (drive->frame % 10u == 0)
	{
		dig->hole = dig->heap = 0.0;
		for (i = 0; i < 900u; i++)
		{
			const gdouble a = 0.2 * (gdouble) (i % 30u), b = 0.2 * (gdouble) (i / 30u);

			dig->hole = MAX (dig->hole, -lrg_ground_get_height (dig->ground, 3.0 + a, b - 3.0));
			dig->heap = MAX (dig->heap, lrg_ground_get_height (dig->ground, a - 3.0, -4.0 - b));
		}
	}
}

static void
look_dig (ExampleDrive *drive,
          gfloat       *eye,
          gfloat       *target,
          gfloat       *fov)
{
	const Dig    *dig = (const Dig *) drive->own;
	const gdouble t = drive->time;

	*fov = 48.0f;
	if (dig->scoop == 1 && dig->at < 4u)
	{
		/* into the hole */
		eye[0] = 8.6f;
		eye[1] = 1.9f;
		eye[2] = 3.6f;
		target[0] = 5.4f;
		target[1] = -0.2f;
		target[2] = 0.0f;
	}
	else if (dig->scoop == 1 && dig->at < 9u && dig->teeth != NULL)
	{
		/* what is in the bucket, and how it runs out */
		eye[0] = 5.2f;
		eye[1] = 3.6f;
		eye[2] = -10.6f;
		lrg_entity3d_get_world_position (dig->teeth, target);
		target[1] = 0.5f * target[1] + 0.3f;
	}
	else if (dig->scoop == 2 && dig->at < 5u)
	{
		/* over the shoulder of whoever works it */
		eye[0] = 2.9f;
		eye[1] = 3.0f;
		eye[2] = -2.6f;
		target[0] = 0.55f;
		target[1] = 2.05f;
		target[2] = -0.85f;
	}
	else if (dig->scoop == 2)
	{
		eye[0] = 7.6f;
		eye[1] = 2.2f;
		eye[2] = -10.5f;
		target[0] = 1.2f;
		target[1] = 1.3f;
		target[2] = -5.5f;
	}
	else if (dig->scoop >= SCOOPS)
	{
		const gfloat s = (gfloat) CLAMP ((t - dig->since) / 5.0, 0.0, 1.0);

		eye[0] = 10.5f - 1.5f * s;
		eye[1] = 4.2f + 1.0f * s;
		eye[2] = 5.0f - 8.0f * s;
		target[0] = 4.6f - 1.6f * s;
		target[1] = 0.0f;
		target[2] = -1.0f - 2.0f * s;
	}
	else
	{
		eye[0] = 12.0f;
		eye[1] = 4.0f;
		eye[2] = 8.6f;
		target[0] = 3.2f;
		target[1] = 1.5f;
		target[2] = -1.3f;
	}
}

static void
write_dig (ExampleDrive *drive)
{
	const Dig        *dig = (const Dig *) drive->own;
	const Color       white = { 236, 238, 240, 255 };
	g_autofree gchar *load = g_strdup_printf ("%.1f t in the bucket", (gdouble) dig->load / 1000.0);
	g_autofree gchar *hole = g_strdup_printf ("hole %.2f m, heap %.2f m", dig->hole, dig->heap);

	example_drive_panel (drive, 50.0f, 910.0f, 1300.0f, 110.0f);
	example_drive_write (drive, FALSE, 80.0f, 948.0f, white, drive->time < STARTS ? "ready" : dig->scoop < SCOOPS ? way[dig->at].what : "done");
	example_drive_write (drive, FALSE, 420.0f, 948.0f, white, load);
	example_drive_write (drive, FALSE, 800.0f, 948.0f, white, hole);
}

static gboolean
check_dig (ExampleDrive *drive)
{
	const Dig *dig = (const Dig *) drive->own;

	g_print ("%u buckets, the fullest %.0f kg; a hole of %.2f m and a heap of %.2f m\n", dig->scoop, (gdouble) dig->most, dig->hole, dig->heap);
	return dig->scoop == SCOOPS && dig->most > 1200.0f && dig->hole > 0.9 && dig->heap > 0.6 && lrg_ground_balances (dig->ground);
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"excavator", "A crawler excavator digs a hole and piles up what comes out.", "excavator.rlevel", 78.0, sizeof (Dig),
		open_dig, step_dig, look_dig, write_dig, check_dig
	};

	return example_drive_main (argc, argv, &show);
}
