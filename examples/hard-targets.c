/* hard-targets.c - four kinds of rifle bullet against concrete, then against mild steel
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Eight centimetres of concrete and fifteen millimetres of steel, two shots at each, from the
 * same rifle with four cartridges. Who gets through follows from core, target and speed.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define N_TARGETS (8u)
#define APART     (-1.8f)     /* m from one target to the next, along Z */
#define SHOTS     (2u)
#define BEFORE    (0.8)       /* s until the first pull */
#define SLOW      (250.0f)
#define COMES     (60.0f)
#define WATCH     (0.0085)    /* s in the level after a hit that are slow */
#define BETWEEN   (0.7)       /* s after a hit until the next pull: a hand works the bolt */
#define FRONT     (1.1)       /* s that the front is looked at in the end */
#define BACK      (1.7)

typedef struct
{
	const gchar *cartridge;
	const gchar *title;
	const gchar *words;
} Load;

static const Load loads[4] = {
	{ "7-62x51-fmj", "Full metal jacket", "Lead in copper: it flattens on what is hard" },
	{ "7-62x51-steel-tip", "Steel tip", "Lead pushes a short tip of steel" },
	{ "7-62x51-ap", "Armour piercing", "A core of hard steel goes on alone" },
	{ "7-62x51-api", "Armour piercing, incendiary", "The same with a flash" },
};

typedef struct
{
	LrgFirearmComponent *rifle;
	LrgEntity3D         *post;
	gint                 target;
	guint                shot;
	gdouble              clock;                  /* s in the level when this target began */
	gdouble              pull;                   /* s in the level of the next pull */
	gdouble              met;                    /* s of the last hit, or below 0 */
	gboolean             told;
	gdouble              ends;                   /* s of film when all was done */
	LrgFailureMark       marks[N_TARGETS][SHOTS];
	guint                n[N_TARGETS];
	guint                flashes;
} Hard;

static void
on_struck (LrgFailureComponent *panel,
           LrgFailureMark      *mark,
           gpointer             at,
           gpointer             way,
           Hard                *hard)
{
	(void) panel;
	(void) at;
	(void) way;
	if (hard->target < 0 || hard->told || hard->n[hard->target] >= SHOTS)
		return;
	hard->told = TRUE;
	hard->met = 0.0;
	hard->marks[hard->target][hard->n[hard->target]++] = *mark;
}

static void
on_goes_off (LrgAirGunComponent *gun,
             gpointer            point,
             gdouble             heat,
             gdouble             blast,
             gdouble             time,
             Hard               *hard)
{
	(void) gun;
	(void) point;
	(void) heat;
	(void) blast;
	(void) time;
	hard->flashes++;
}

static LrgComponent *
find_below (LrgEntity3D *entity,
            GType        type)
{
	LrgComponent *found = lrg_entity3d_get_component (entity, type);
	guint         i;

	for (i = 0; found == NULL && i < lrg_entity3d_get_n_children (entity); i++)
		found = find_below (lrg_entity3d_get_child (entity, i), type);
	return found;
}

static void
open_hard (ExampleDrive *drive)
{
	Hard        *hard = (Hard *) drive->own;
	LrgEntity3D *rifle = lrg_world3d_find_by_name (drive->world, "Rifle");
	guint        i;

	hard->rifle = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (rifle, LRG_TYPE_FIREARM_COMPONENT));
	hard->post = lrg_world3d_find_by_name (drive->world, "Post");
	g_signal_connect (find_below (rifle, LRG_TYPE_AIR_GUN_COMPONENT), "goes-off", G_CALLBACK (on_goes_off), hard);
	for (i = 0; i < N_TARGETS; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Target%u", i);

		g_signal_connect (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, name), LRG_TYPE_FAILURE_COMPONENT), "struck", G_CALLBACK (on_struck), hard);
	}
	hard->target = -1;
}

static void
begin_target (ExampleDrive *drive,
              Hard         *hard)
{
	gfloat at[3];

	hard->target++;
	lrg_entity3d_get_position (lrg_component_get_entity (LRG_COMPONENT (hard->rifle)), at);
	at[2] = APART * (gfloat) hard->target;
	at[1] = 1.15f;
	lrg_entity3d_set_position (lrg_component_get_entity (LRG_COMPONENT (hard->rifle)), at);
	lrg_entity3d_get_position (hard->post, at);
	at[2] = APART * (gfloat) hard->target;
	lrg_entity3d_set_position (hard->post, at);
	g_object_set (hard->rifle, "cartridge", loads[hard->target % 4].cartridge, NULL);
	drive->slow = 1.0f;
	hard->clock = drive->clock;
	hard->pull = drive->clock + BEFORE;
	hard->met = -1.0;
	hard->shot = 0;
}

static void
step_hard (ExampleDrive *drive)
{
	Hard          *hard = (Hard *) drive->own;
	const gboolean last = hard->target + 1 >= (gint) N_TARGETS;
	const gboolean over = hard->shot >= SHOTS && hard->met > 0.0 && drive->clock - hard->met > WATCH + FRONT + BACK;
	gfloat         nearest = -10.0f;       /* m along X, of what flies towards it */
	guint          i;

	if (hard->target < 0 || (over && !last))
		begin_target (drive, hard);
	else if (over && hard->ends <= 0.0)
		hard->ends = drive->time;
	if (hard->met == 0.0)
	{
		hard->met = drive->clock;
		hard->shot++;
		if (hard->shot < SHOTS)
		{
			hard->pull = drive->clock + WATCH + BETWEEN + 0.9;
			/* the same place once more, where concrete is broken; beside it on steel */
			if (hard->target >= 4)
			{
				LrgEntity3D *rifle = lrg_component_get_entity (LRG_COMPONENT (hard->rifle));
				gfloat       at[3];

				lrg_entity3d_get_position (rifle, at);
				at[2] += 0.07f;
				at[1] += 0.03f;
				lrg_entity3d_set_position (rifle, at);
			}
		}
	}
	lrg_firearm_component_set_trigger (hard->rifle, hard->shot < SHOTS && drive->clock >= hard->pull && drive->clock < hard->pull + 0.3);
	if (hard->shot < SHOTS && drive->clock >= hard->pull && drive->clock < hard->pull + 0.05)
		hard->told = FALSE;
	/* what has gone through flies on behind it, and is none of ours */
	for (i = 0; i < lrg_firearm_component_get_n_flying (hard->rifle); i++)
	{
		LrgTrajectory now;

		if (lrg_firearm_component_get_flying (hard->rifle, i, &now) && now.position[0] < 0.0 && now.velocity[0] > 0.0)
			nearest = MAX (nearest, (gfloat) now.position[0]);
	}
	/* slowly while something flies towards it, and for a moment after it hit */
	if (hard->met > 0.0 && drive->clock - hard->met < WATCH)
		drive->slow = SLOW;
	else if (!hard->told && drive->clock >= hard->pull - 0.01 && drive->clock < hard->pull + 0.3)
		drive->slow = nearest > -0.45f ? SLOW : nearest > -5.0f ? COMES : 12.0f;
	else
		drive->slow = 1.0f;
}

static void
look_hard (ExampleDrive *drive,
           gfloat       *eye,
           gfloat       *target,
           gfloat       *fov)
{
	Hard         *hard = (Hard *) drive->own;
	const gfloat  z = APART * (gfloat) MAX (hard->target, 0);
	const gdouble since = hard->met > 0.0 ? drive->clock - hard->met : -1.0;
	/* the rifle, the side, the front, and the back in the end */
	static const gfloat views[4][7] = {
		{ -2.7f, 1.75f, 2.3f, -1.05f, 1.12f, 0.0f, 48.0f }, { -0.30f, 1.24f, 0.74f, -0.02f, 1.14f, 0.0f, 40.0f },
		{ -0.62f, 1.30f, 0.42f, 0.0f, 1.14f, 0.0f, 34.0f }, { 0.70f, 1.30f, 0.46f, 0.0f, 1.14f, 0.0f, 34.0f }
	};
	guint         view = 0, k;

	if (since >= 0.0 && since < WATCH + 0.25)
		view = 1;
	else if (hard->shot >= SHOTS && since >= 0.0)
		view = since < WATCH + FRONT ? 2 : 3;
	else if (drive->slow > 12.0f)
		view = 1;
	else if (hard->shot > 0)
		view = 2;
	for (k = 0; k < 3; k++)
	{
		eye[k] = views[view][k];
		target[k] = views[view][3 + k];
	}
	eye[2] += z;
	target[2] += z;
	/* a hole in steel is as wide as the core: closer */
	*fov = view > 1u && hard->target >= 4 ? 17.0f : views[view][6];
}

static void
write_hard (ExampleDrive *drive)
{
	Hard                 *hard = (Hard *) drive->own;
	const guint           is = (guint) MAX (hard->target, 0);
	const Load           *load = &loads[is % 4];
	const Color           white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	g_autofree gchar     *title = NULL;
	g_autofree gchar     *first = NULL;
	g_autofree gchar     *second = NULL;
	guint                 i;

	if (drive->frame < 3)
		return;
	if (hard->ends > 0.0)
	{
		example_drive_panel (drive, 330.0f, 120.0f, 1260.0f, 480.0f);
		example_drive_write (drive, FALSE, 370.0f, 140.0f, amber, "7.62x51");
		example_drive_write (drive, FALSE, 930.0f, 140.0f, amber, "8 cm concrete");
		example_drive_write (drive, FALSE, 1290.0f, 140.0f, amber, "15 mm steel");
		for (i = 0; i < 4u; i++)
		{
			guint t;

			example_drive_write (drive, FALSE, 370.0f, 225.0f + 85.0f * (gfloat) i, white, loads[i].title);
			for (t = 0; t < 2u; t++)
			{
				const LrgFailureMark *mark = &hard->marks[i + 4u * t][0];
				g_autofree gchar     *what = mark->through ? g_strdup ("through") : g_strdup_printf ("%.0f mm deep", 1e3 * mark->depth);

				example_drive_write (drive, FALSE, t == 0 ? 930.0f : 1290.0f, 225.0f + 85.0f * (gfloat) i, white, what);
			}
		}
		return;
	}
	title = g_strdup_printf ("%s, %s", load->title, is < 4u ? "8 cm of concrete" : "15 mm of mild steel");
	example_drive_panel (drive, 50.0f, 896.0f, 1240.0f, 130.0f);
	example_drive_write (drive, FALSE, 80.0f, 910.0f, amber, title);
	example_drive_write (drive, FALSE, 80.0f, 962.0f, white, load->words);
	if (hard->n[is] == 0)
		return;
	{
		const LrgFailureMark *mark = &hard->marks[is][hard->n[is] - 1u];

		first = mark->through ? g_strdup_printf ("shot %u: through", hard->n[is]) : g_strdup_printf ("shot %u: held", hard->n[is]);
		if (drive->slow > 1.0f)
			second = g_strdup_printf ("%.0f times slower", (gdouble) drive->slow);
		else if (mark->through)
			second = g_strdup_printf ("%.0f m/s behind it", mark->speed_out);
		else
			second = g_strdup_printf ("%.0f mm deep", 1e3 * mark->depth);
	}
	example_drive_panel (drive, 1370.0f, 896.0f, 500.0f, 130.0f);
	example_drive_write (drive, FALSE, 1400.0f, 910.0f, amber, first);
	example_drive_write (drive, FALSE, 1400.0f, 962.0f, white, second);
}

static gboolean
check_hard (ExampleDrive *drive)
{
	const Hard *hard = (const Hard *) drive->own;
	guint       i, k;
	gboolean    good = hard->ends > 0.0;

	for (i = 0; i < N_TARGETS; i++)
		for (k = 0; k < hard->n[i]; k++)
		{
			const LrgFailureMark *mark = &hard->marks[i][k];

			g_print ("%s, %s, shot %u: %s, %.0f mm deep, %.0f m/s behind it\n", loads[i % 4u].title, i < 4u ? "concrete" : "steel", k + 1u, mark->through ? "through" : "held",
			         1e3 * mark->depth, mark->speed_out);
		}
	g_print ("%u flashes, done at %.1f s\n", hard->flashes, hard->ends);
	/* ball holds on both the first time, hard cores go through steel, and only incendiaries flash */
	return good && !hard->marks[0][0].through && !hard->marks[4][0].through && hard->marks[6][0].through && hard->marks[7][0].through && hard->flashes == 2u * SHOTS;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"hard-targets", "Four kinds of rifle bullet against concrete and mild steel.",
		"hard-targets.rlevel", 97.0, sizeof (Hard), open_hard, step_hard, look_hard, write_hard, check_hard
	};

	return example_drive_main (argc, argv, &show);
}
