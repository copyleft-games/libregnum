/* smoke-screen.c - a smoke grenade, shots through its smoke, and a hand grenade beside it
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The program throws two grenade3d and pulls the trigger of a firearm3d.  The smoke is that of the
 * level: bullets leave threads in it, and the blast tears it apart.
 */

#include <math.h>

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define THROWS   (1.0)
#define SHOTS    (4u)
#define SECOND   (27.0)       /* the other grenade */
#define SLOW     (10.0f)

/* s in the level at which each shot goes */
static const gdouble pulls[SHOTS] = { 13.0, 16.0, 18.0, 19.2 };

typedef struct
{
	LrgFirearmComponent *rifle;
	LrgGrenadeComponent *tin;
	LrgGrenadeComponent *round;
	gboolean             thrown[2];
	guint                shot;
	gdouble              last;           /* s in the level of the last shot */
	gdouble              bang;           /* s of the film at which the second went off, 0 before */
	gdouble              bangs;          /* the same in the level */
	gdouble              after;          /* s of the film since when nothing is slow any more */
	guint                holes[2];
	guint                through;        /* of the shots, the board behind the smoke */
	gdouble              most;           /* kg/s of smoke that went over the edge of its box */
	gfloat               at[3];          /* where the second one lay */
} Screen;

static void
on_hole (LrgFailureComponent  *board,
         const LrgFailureMark *mark,
         gpointer              at,
         gpointer              fly,
         gpointer              user_data)
{
	(void) board;
	(void) mark;
	(void) at;
	(void) fly;
	(*(guint *) user_data)++;
}

static void
open_screen (ExampleDrive *drive)
{
	Screen *screen = (Screen *) drive->own;
	guint   i;

	screen->tin = LRG_GRENADE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "SmokeGrenade"), LRG_TYPE_GRENADE_COMPONENT));
	screen->round = LRG_GRENADE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "FragGrenade"), LRG_TYPE_GRENADE_COMPONENT));
	{
		g_autoptr(GPtrArray) rifles = lrg_world3d_get_components_of_type (drive->world, LRG_TYPE_FIREARM_COMPONENT);

		screen->rifle = g_ptr_array_index (rifles, 0);
	}
	/* they are in a hand until they are thrown */
	for (i = 0; i < 2u; i++)
	{
		LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (i == 0 ? screen->tin : screen->round));

		g_object_set (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT), "gravity-factor", 0.0f, NULL);
		lrg_entity3d_set_visible (entity, FALSE);
	}
	for (i = 0; i < 2u; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Board%u", i);

		g_signal_connect (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, name), LRG_TYPE_FAILURE_COMPONENT), "struck", G_CALLBACK (on_hole), &screen->holes[i]);
	}
	g_object_set (screen->tin, "fuse", 2.2, NULL);
	g_object_set (screen->round, "fuse", 3.4, NULL);
	lrg_flame_component_set_offline (drive->world, TRUE);
}

static void
throw_it (LrgGrenadeComponent *grenade,
          const gfloat        *velocity)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (grenade));

	g_object_set (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT), "gravity-factor", 1.0f, NULL);
	lrg_entity3d_set_visible (entity, TRUE);
	(void) lrg_grenade_component_throw (grenade, velocity);
}

static void
step_screen (ExampleDrive *drive)
{
	static const gfloat first[3] = { 4.3f, 2.8f, -2.8f }, second[3] = { 2.6f, 3.0f, -2.95f };
	Screen             *screen = (Screen *) drive->own;
	const gdouble       clock = drive->clock;

	if (!screen->thrown[0] && clock >= THROWS)
	{
		throw_it (screen->tin, first);
		screen->thrown[0] = TRUE;
	}
	if (!screen->thrown[1] && clock >= SECOND)
	{
		screen->through = screen->holes[0];
		throw_it (screen->round, second);
		screen->thrown[1] = TRUE;
	}
	{
		const gboolean pulled = screen->shot < SHOTS && clock >= pulls[screen->shot];

		lrg_firearm_component_set_trigger (screen->rifle, pulled || (screen->shot > 0 && clock < pulls[screen->shot - 1u] + 0.25));
		if (pulled)
		{
			screen->last = clock;
			screen->shot++;
		}
	}
	if (screen->bang <= 0.0 && lrg_grenade_component_has_gone_off (screen->round))
	{
		screen->bang = drive->time;
		screen->bangs = clock;
	}
	if (screen->bang <= 0.0 && screen->thrown[1])
		lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (screen->round)), screen->at);
	/* slowly while a thread is young, and while the ball of fire grows */
	drive->slow = 1.0f;
	if (screen->shot > 0 && screen->shot <= 2u && clock >= screen->last - 0.01 && clock < screen->last + 0.45)
		drive->slow = SLOW;
	if (screen->thrown[1] && clock > SECOND + 3.38 && (screen->bang <= 0.0 || clock < screen->bangs + 0.40))
		drive->slow = SLOW;
}

static gfloat
ease (gdouble t)
{
	const gfloat x = (gfloat) CLAMP (t, 0.0, 1.0);

	return x * x * (3.0f - 2.0f * x);
}

static void
mix_views (const gfloat *a,
           const gfloat *b,
           gfloat        by,
           gfloat       *eye,
           gfloat       *target,
           gfloat       *fov)
{
	guint k;

	for (k = 0; k < 3; k++)
	{
		eye[k] = a[k] + by * (b[k] - a[k]);
		target[k] = a[3 + k] + by * (b[3 + k] - a[3 + k]);
	}
	*fov = a[6] + by * (b[6] - a[6]);
}

static void
look_screen (ExampleDrive *drive,
             gfloat       *eye,
             gfloat       *target,
             gfloat       *fov)
{
	/* where the thrower stands; over the rifle; wide; and the board */
	static const gfloat hand[7] = { -5.4f, 1.8f, 7.2f, -2.6f, 0.8f, 0.0f, 48.0f }, over[7] = { 0.62f, 1.46f, 5.0f, 0.62f, 1.13f, 0.0f, 31.0f };
	static const gfloat wide[7] = { -0.6f, 1.9f, 8.8f, 1.2f, 1.15f, 0.2f, 50.0f }, board[7] = { 2.75f, 1.25f, 1.35f, 4.1f, 1.02f, 2.3f, 44.0f };
	const Screen       *screen = (const Screen *) drive->own;
	const gdouble       clock = drive->clock;

	if (clock < 21.0)
		mix_views (hand, over, ease ((clock - 6.0) / 5.0), eye, target, fov);
	else if (screen->bang <= 0.0 || clock < screen->bangs + 7.0)
		mix_views (over, wide, ease ((clock - 21.0) / 3.0), eye, target, fov);
	else
		mix_views (wide, board, ease ((clock - screen->bangs - 7.0) / 3.0), eye, target, fov);
}

static void
write_screen (ExampleDrive *drive)
{
	const Screen     *screen = (const Screen *) drive->own;
	const Color       white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	g_autofree gchar *second = NULL;
	const gchar      *first = NULL;

	if (drive->frame < 3)
		return;
	if (drive->clock < 9.0)
	{
		first = "Smoke grenade";
		second = g_strdup ("a minute of smoke");
	}
	else if (drive->clock > 12.4 && drive->clock < 21.0)
	{
		first = "7.62x51 through the smoke";
		second = drive->slow > 1.0f ? g_strdup_printf ("%.0f times slower", (gdouble) drive->slow) : g_strdup_printf ("shot %u", MAX (screen->shot, 1u));
	}
	else if (screen->thrown[1])
	{
		first = "Hand grenade beside it";
		second = drive->slow > 1.0f ? g_strdup_printf ("%.0f times slower", (gdouble) drive->slow)
		       : screen->bang > 0.0 && drive->clock > screen->bangs + 7.0 ? g_strdup_printf ("%u pieces hit this board", screen->holes[1]) : g_strdup ("180 g and a casing of steel");
	}
	if (first == NULL)
		return;
	example_drive_panel (drive, 50.0f, 896.0f, 760.0f, 130.0f);
	example_drive_write (drive, FALSE, 80.0f, 910.0f, amber, first);
	example_drive_write (drive, FALSE, 80.0f, 962.0f, white, second);
}

static gboolean
check_screen (ExampleDrive *drive)
{
	const Screen *screen = (const Screen *) drive->own;

	/* those that follow go through the hole of the first */
	g_print ("%u shots, %u of them made a hole in the board behind the smoke; the grenade went off at %.1f s and %.1f %.1f %.1f, %u of its pieces hit the board beside it\n", screen->shot, screen->through,
	         screen->bangs, (gdouble) screen->at[0], (gdouble) screen->at[1], (gdouble) screen->at[2], screen->holes[1]);
	return lrg_grenade_component_has_gone_off (screen->tin) && screen->shot == SHOTS && screen->through >= 1u && screen->bang > 0.0 && screen->holes[1] >= 2u;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"smoke-screen", "A smoke grenade, shots through its smoke, and a hand grenade beside it.",
		"smoke-screen.rlevel", 58.0, sizeof (Screen), open_screen, step_screen, look_screen, write_screen, check_screen
	};

	return example_drive_main (argc, argv, &show);
}
