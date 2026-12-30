/* bulldozer.c - a crawler tractor that pushes earth to a heap
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Three times over the same slot: the blade goes in, cuts as deep as the tracks can push,
 * carries what it cut before it and leaves it on the heap at the end. Somebody in the cab
 * works the levers; what they do is only levers, the rest follows from the ground.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define PASSES 3u
#define STARTS 1.5             /* s */
#define BLADE  2.9f            /* m that the blade is before the machine, about */

typedef enum
{
	WAITS,
	CUTS,
	LIFTS,
	RETURNS,
	RESTS
} Phase;

typedef struct
{
	LrgEntity3D  *machine;
	LrgEntity3D  *edge;
	LrgComponent *tracks;
	LrgComponent *tool;
	LrgComponent *lifts[2];
	LrgGround    *ground;
	Phase         phase;
	guint         pass;
	gdouble       since;
	gfloat        speed;            /* of both levers, eased */
	gfloat        lever;
	gfloat        at[3];
	gfloat        before;
	gfloat        pace;             /* m/s */
	gfloat        force;            /* N */
	gfloat        deep;             /* m */
	gfloat        most;             /* N */
	gdouble       heap;
	gdouble       slot;
} Dozer;

static LrgComponent *
part_of (ExampleDrive *drive,
         const gchar  *name,
         GType         type)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (drive->world, name);
	LrgComponent *found = entity != NULL ? lrg_entity3d_get_component (entity, type) : NULL;

	if (found == NULL)
		g_error ("bulldozer: %s has no %s", name, g_type_name (type));
	return found;
}

static void
open_dozer (ExampleDrive *drive)
{
	Dozer     *dozer = (Dozer *) drive->own;
	ExampleCar cab = { 0 };

	example_drive_find (drive, &cab, "Machine", "tom");
	dozer->machine = cab.entity;
	dozer->edge = lrg_world3d_find_by_name (drive->world, "blade-tool");
	dozer->tracks = part_of (drive, "Machine", LRG_TYPE_TRACK_DRIVE_COMPONENT);
	dozer->tool = part_of (drive, "blade-tool", LRG_TYPE_GROUND_TOOL_COMPONENT);
	dozer->lifts[0] = part_of (drive, "lift-cylinder-left-barrel", LRG_TYPE_CYLINDER_COMPONENT);
	dozer->lifts[1] = part_of (drive, "lift-cylinder-right-barrel", LRG_TYPE_CYLINDER_COMPONENT);
	dozer->ground = lrg_ground_component_get_ground (LRG_GROUND_COMPONENT (part_of (drive, "Field", LRG_TYPE_GROUND_COMPONENT)));
	lrg_entity3d_get_world_position (dozer->machine, dozer->at);
	dozer->before = dozer->at[0];
}

static void
go (Dozer  *dozer,
    Phase   phase,
    gdouble now)
{
	dozer->phase = phase;
	dozer->since = now;
}

static void
step_dozer (ExampleDrive *drive)
{
	Dozer        *dozer = (Dozer *) drive->own;
	/* it ends a little earlier each time, on the near side of the heap */
	const gfloat  far = 11.5f - 1.0f * (gfloat) dozer->pass;
	const gfloat  floor_at = -0.12f * (gfloat) (dozer->pass + 1u);
	gfloat        speed = 0.0f;
	gfloat        lever = 0.0f;         /* positive lowers the blade */
	gfloat        edge[3];
	gfloat        up;
	guint         i;

	lrg_entity3d_get_world_position (dozer->machine, dozer->at);
	lrg_entity3d_get_world_position (dozer->edge, edge);
	dozer->pace += 0.1f * ((dozer->at[0] - dozer->before) / DRIVE_STEP - dozer->pace);
	dozer->before = dozer->at[0];
	g_object_get (dozer->tool, "depth", &dozer->deep, "force", &dozer->force, NULL);
	dozer->most = MAX (dozer->most, dozer->force);
	up = edge[1] - (dozer->at[1] + 0.0f);
	switch (dozer->phase)
	{
	case WAITS:
		if (drive->time > STARTS)
			go (dozer, CUTS, drive->time);
		break;
	case CUTS:
		/* down a ramp, along the floor of the slot, and up onto the heap */
		speed = 0.45f;
		{
			const gfloat gone = edge[0] - BLADE;
			const gfloat ramp = MAX (-0.10f * gone, floor_at);
			const gfloat wanted = edge[0] > far - 1.5f ? ramp + 0.30f * (edge[0] - far + 1.5f) : ramp;

			lever = CLAMP (6.0f * (edge[1] - wanted), -0.7f, 0.7f);
		}
		if (edge[0] > far || drive->time > dozer->since + 18.0)
			go (dozer, LIFTS, drive->time);
		break;
	case LIFTS:
		/* over the heap while it still goes ahead, so that it is spread */
		speed = drive->time < dozer->since + 0.7 ? 0.35f : 0.0f;
		lever = -0.9f;
		if (up > 0.65f || drive->time > dozer->since + 3.0)
			go (dozer, RETURNS, drive->time);
		break;
	case RETURNS:
		speed = -0.95f * CLAMP (1.2f * (dozer->at[0] - 0.1f), 0.15f, 1.0f);
		/* down again on the last metres */
		lever = dozer->at[0] < 3.0f && up > 0.22f && dozer->pass + 1u < PASSES ? 0.6f : 0.0f;
		if (dozer->at[0] < 0.3f)
		{
			dozer->pass++;
			go (dozer, dozer->pass < PASSES ? CUTS : RESTS, drive->time);
		}
		break;
	case RESTS:
	default:
		lever = up > 0.12f ? 0.4f : 0.0f;
		break;
	}
	dozer->speed += CLAMP (speed - dozer->speed, -0.03f, 0.03f);
	dozer->lever += CLAMP (lever - dozer->lever, -0.06f, 0.06f);
	g_object_set (dozer->tracks, "left", dozer->speed, "right", dozer->speed, NULL);
	for (i = 0; i < 2u; i++)
		g_object_set (dozer->lifts[i], "lever", dozer->lever, NULL);
	if (drive->frame % 10u == 0)
	{
		dozer->heap = dozer->slot = 0.0;
		for (i = 0; i < 200u; i++)
		{
			const gdouble high = lrg_ground_get_height (dozer->ground, 0.1 * i, 0.0);

			dozer->heap = MAX (dozer->heap, high);
			dozer->slot = MAX (dozer->slot, -high);
		}
	}
}

/* From one place to the next, softly. */
static void
between (const gfloat *a,
         const gfloat *b,
         gdouble       part,
         gfloat       *out)
{
	const gfloat t = (gfloat) CLAMP (part, 0.0, 1.0);
	const gfloat s = t * t * (3.0f - 2.0f * t);
	guint        k;

	for (k = 0; k < 3u; k++)
		out[k] = a[k] + (b[k] - a[k]) * s;
}

static void
look_dozer (ExampleDrive *drive,
            gfloat       *eye,
            gfloat       *target,
            gfloat       *fov)
{
	const Dozer  *dozer = (const Dozer *) drive->own;
	const gdouble t = drive->time;
	const gfloat  x = dozer->at[0];

	*fov = 45.0f;
	if (dozer->pass == 0 && dozer->phase <= CUTS && t < 5.0)
	{
		/* the cab first: a hand on each lever */
		const gfloat in[3] = { x + 1.9f, 2.75f, 1.9f }, out[3] = { x + 6.5f, 2.3f, 6.4f };
		const gfloat face[3] = { x - 0.6f, 2.05f, 0.0f }, blade[3] = { x + 2.6f, 0.5f, 0.0f };

		between (in, out, (t - 1.8) / 2.6, eye);
		between (face, blade, (t - 1.8) / 2.2, target);
		return;
	}
	if (dozer->phase == RESTS)
	{
		const gfloat a[3] = { 16.0f, 3.2f, 9.0f }, b[3] = { 17.5f, 5.0f, 3.0f };
		const gfloat to[3] = { 8.5f, 0.2f, 0.0f };

		between (a, b, (t - dozer->since) / 5.0, eye);
		memcpy (target, to, sizeof to);
		return;
	}
	if (dozer->pass == 0 || dozer->phase == RETURNS)
	{
		eye[0] = x + 6.5f;
		eye[1] = 2.3f;
		eye[2] = 6.4f;
		target[0] = x + 2.6f;
		target[1] = 0.5f;
		target[2] = 0.0f;
	}
	else if (dozer->pass == 1)
	{
		/* close to the blade, from the side */
		eye[0] = x + 4.6f;
		eye[1] = 1.5f;
		eye[2] = 4.4f;
		target[0] = x + 2.9f;
		target[1] = 0.5f;
		target[2] = 0.4f;
	}
	else
	{
		eye[0] = 17.0f;
		eye[1] = 2.6f;
		eye[2] = 5.0f;
		target[0] = 0.4f * (x + 3.0f) + 0.6f * 9.0f;
		target[1] = 0.7f;
		target[2] = 0.0f;
	}
}

static void
write_dozer (ExampleDrive *drive)
{
	static const gchar *const what[] = { "ready", "cuts and pushes", "lifts the blade", "goes back", "done" };
	const Dozer             *dozer = (const Dozer *) drive->own;
	const Color              white = { 236, 238, 240, 255 };
	g_autofree gchar        *pull = g_strdup_printf ("the soil holds it by %.0f kN", (gdouble) dozer->force / 1000.0);
	g_autofree gchar        *heap = g_strdup_printf ("slot %.0f cm, heap %.0f cm", 100.0 * dozer->slot, 100.0 * dozer->heap);

	example_drive_panel (drive, 50.0f, 910.0f, 1500.0f, 110.0f);
	example_drive_write (drive, FALSE, 80.0f, 948.0f, white, what[dozer->phase]);
	example_drive_write (drive, FALSE, 420.0f, 948.0f, white, pull);
	example_drive_write (drive, FALSE, 1010.0f, 948.0f, white, heap);
}

static gboolean
check_dozer (ExampleDrive *drive)
{
	const Dozer *dozer = (const Dozer *) drive->own;

	g_print ("%u passes, up to %.0f kN against the blade; a slot of %.2f m and a heap of %.2f m\n", dozer->pass, (gdouble) dozer->most / 1000.0, dozer->slot, dozer->heap);
	return dozer->pass == PASSES && dozer->most > 10e3f && dozer->slot > 0.2 && dozer->heap > 0.6 && lrg_ground_balances (dozer->ground);
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"bulldozer", "A crawler tractor pushes earth to a heap.", "bulldozer.rlevel", 43.0, sizeof (Dozer),
		open_dozer, step_dozer, look_dozer, write_dozer, check_dozer
	};

	return example_drive_main (argc, argv, &show);
}
