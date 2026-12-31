/* gel-test.c - seven bullets into a block of ballistic gelatine
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The same block for each: a full metal jacket goes through and turns, a hollow point opens
 * and stays in, a small fast one breaks as it turns. The program loads the guns and lets
 * time go slower once a bullet is out; all else follows from what the bullets are made of.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define SLOW   (800.0f)
#define COMES  (100.0f)     /* how much slower it is until the bullet is there */
#define WATCH  (0.0105)     /* s in the level after it went in that are slow */
#define BEFORE (0.9)        /* s until the trigger is pulled */
#define AFTER  (2.8)        /* s in the level to look at what is left */

enum { PISTOL_45, PISTOL_9, RIFLE_556, RIFLE_308, N_GUNS };

static const gchar *const names[N_GUNS] = { "Pistol45", "Pistol9", "Rifle556", "Rifle308" };

typedef struct
{
	guint        gun;
	const gchar *cartridge;
	const gchar *title;
	const gchar *words;
} Part;

static const Part parts[] = {
	{ PISTOL_45, "45-acp-fmj", ".45 ACP, full metal jacket", "It keeps its shape, turns base first and goes far" },
	{ PISTOL_45, "45-acp-jhp", ".45 ACP, hollow point", "Gelatine fills the hole in its nose and pushes it open" },
	{ PISTOL_9, "9x19-fmj", "9 mm, full metal jacket", "Smaller, faster, and as deep" },
	{ PISTOL_9, "9x19-jhp", "9 mm, hollow point", "Open after some centimetres" },
	{ RIFLE_556, "5-56x45-fmj", "5.56 mm, full metal jacket", "It turns after a hand's breadth, and breaks" },
	{ RIFLE_308, "7-62x51-fmj", ".308, full metal jacket", "The same with more behind it" },
	{ RIFLE_308, "7-62x51-otm", ".308, open tip", "It does not wait until it turns" },
};

typedef struct
{
	LrgFirearmComponent *gun[N_GUNS];
	LrgGelatinComponent *block;
	LrgEntity3D         *posts[2];
	LrgEntity3D         *clear;        /* the gelatine itself, and the track in it */
	LrgEntity3D         *track;
	gint                 part;
	gdouble              clock;        /* s in the level when this part began */
	gdouble              fired;        /* s in the level of the shot, or below 0 */
	gdouble              met;          /* s in the level when the bullet went in, or below 0 */
	gdouble              ends;         /* s of film when the last part was over */
	LrgGelatinTrack      got[G_N_ELEMENTS (parts)];
	guint                tracks[G_N_ELEMENTS (parts)];
	gdouble              speed[G_N_ELEMENTS (parts)];
} Gel;

static void
on_fired (LrgFirearmComponent *gun,
          gdouble              speed,
          gdouble              time,
          Gel                 *gel)
{
	(void) gun;
	(void) time;
	gel->fired = 0.0;
	gel->speed[gel->part] = speed;
}

static void
on_shot (LrgGelatinComponent *block,
         guint                track,
         Gel                 *gel)
{
	if (gel->part < 0)
		return;
	gel->met = 0.0;
	(void) lrg_gelatin_get_track (lrg_gelatin_component_get_gelatin (block), track, &gel->got[gel->part]);
	gel->tracks[gel->part] = lrg_gelatin_get_n_tracks (lrg_gelatin_component_get_gelatin (block));
}

static void
open_gel (ExampleDrive *drive)
{
	Gel  *gel = (Gel *) drive->own;
	guint i;

	for (i = 0; i < N_GUNS; i++)
	{
		gel->gun[i] = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, names[i]), LRG_TYPE_FIREARM_COMPONENT));
		g_signal_connect (gel->gun[i], "fired", G_CALLBACK (on_fired), gel);
	}
	gel->block = LRG_GELATIN_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Block"), LRG_TYPE_GELATIN_COMPONENT));
	g_signal_connect (gel->block, "shot", G_CALLBACK (on_shot), gel);
	gel->posts[0] = lrg_world3d_find_by_name (drive->world, "Post");
	gel->posts[1] = lrg_world3d_find_by_name (drive->world, "PostLong");
	gel->part = -1;
}

static void
begin_part (ExampleDrive *drive,
            Gel          *gel)
{
	const Part *part = &parts[++gel->part];
	guint       i;

	for (i = 0; i < N_GUNS; i++)
	{
		lrg_firearm_component_set_trigger (gel->gun[i], FALSE);
		lrg_entity3d_set_visible (lrg_component_get_entity (LRG_COMPONENT (gel->gun[i])), i == part->gun);
	}
	lrg_entity3d_set_visible (gel->posts[0], part->gun <= PISTOL_9);
	lrg_entity3d_set_visible (gel->posts[1], part->gun > PISTOL_9);
	g_object_set (gel->gun[part->gun], "cartridge", part->cartridge, NULL);
	lrg_gelatin_component_clear (gel->block);
	drive->slow = 1.0f;
	gel->clock = drive->clock;
	gel->fired = gel->met = -1.0;
}

static void
step_gel (ExampleDrive *drive)
{
	Gel           *gel = (Gel *) drive->own;
	const Part    *part;
	const gboolean last = gel->part + 1 >= (gint) G_N_ELEMENTS (parts);
	const gboolean over = gel->met > 0.0 && drive->clock - gel->met > WATCH + AFTER;
	LrgTrajectory  now;

	if (gel->part < 0 || (over && !last))
		begin_part (drive, gel);
	else if (over && gel->ends <= 0.0)
		gel->ends = drive->time;
	part = &parts[gel->part];
	/* a bullet that is whole is taken out to be looked at */
	if (gel->clear == NULL)
	{
		gel->clear = lrg_world3d_find_by_name (drive->world, "Gelatine");
		gel->track = lrg_world3d_find_by_name (drive->world, "Tracks");
	}
	if (gel->clear != NULL)
	{
		const gboolean out = gel->met > 0.0 && drive->clock - gel->met >= WATCH && gel->tracks[gel->part] == 1u && gel->ends <= 0.0;

		lrg_entity3d_set_visible (gel->clear, !out);
		lrg_entity3d_set_visible (gel->track, !out && gel->met > 0.0);
	}
	/* the signals come within a step */
	if (gel->fired == 0.0)
		gel->fired = drive->clock;
	if (gel->met == 0.0)
		gel->met = drive->clock;
	lrg_firearm_component_set_trigger (gel->gun[part->gun], drive->clock - gel->clock >= BEFORE && gel->fired < 0.0);
	/* slowly from the trigger on, or the bullet has gone by before anybody looked; and as slowly
	 * as it goes from a hand before the block */
	if (gel->met > 0.0)
		drive->slow = drive->clock - gel->met < WATCH ? SLOW : 1.0f;
	else if (gel->fired > 0.0)
		drive->slow = lrg_firearm_component_get_flying (gel->gun[part->gun], 0, &now) && now.position[0] > -0.36 ? SLOW : COMES;
	else
		drive->slow = drive->clock - gel->clock >= BEFORE - 0.02 ? 40.0f : 1.0f;
}

static void
look_gel (ExampleDrive *drive,
          gfloat       *eye,
          gfloat       *target,
          gfloat       *fov)
{
	Gel              *gel = (Gel *) drive->own;
	const gboolean    near = gel->fired >= 0.0;
	static const gfloat views[2][6] = { { -0.05f, 1.52f, 2.20f, -0.62f, 1.13f, 0.0f }, { 0.05f, 1.27f, 0.98f, 0.0f, 1.150f, 0.0f } };
	guint             k;

	for (k = 0; k < 3; k++)
	{
		eye[k] = views[near ? 1 : 0][k];
		target[k] = views[near ? 1 : 0][3 + k];
	}
	*fov = near ? 34.0f : 44.0f;
	/* and in the end what is left of the bullet */
	if (gel->met > 0.0 && drive->slow <= 1.0f && gel->ends <= 0.0 && !gel->got[gel->part].through)
	{
		const gboolean broke = gel->tracks[gel->part] > 1u;
		const gfloat   x = -0.30f + (gfloat) gel->got[gel->part].depth * (broke ? 0.78f : 1.0f);

		target[0] = x - 0.012f;
		target[1] = 1.183f;
		eye[0] = x + (broke ? 0.10f : 0.07f);
		eye[1] = broke ? 1.225f : 1.205f;
		eye[2] = broke ? 0.36f : 0.13f;
		*fov = broke ? 42.0f : 24.0f;
	}
}

static void
write_gel (ExampleDrive *drive)
{
	Gel              *gel = (Gel *) drive->own;
	const Part       *part = &parts[MAX (gel->part, 0)];
	const Color       white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	guint             i;

	if (drive->frame < 3)
		return;
	if (gel->ends > 0.0)
	{
		/* all of them */
		example_drive_panel (drive, 330.0f, 90.0f, 1260.0f, 660.0f);
		example_drive_write (drive, FALSE, 370.0f, 110.0f, amber, "In 10 % gelatine");
		example_drive_write (drive, FALSE, 1000.0f, 110.0f, amber, "deep");
		example_drive_write (drive, FALSE, 1190.0f, 110.0f, amber, "wide");
		example_drive_write (drive, FALSE, 1390.0f, 110.0f, amber, "hollow");
		for (i = 0; i < G_N_ELEMENTS (parts); i++)
		{
			const LrgGelatinTrack *got = &gel->got[i];
			g_autofree gchar      *deep = got->through ? g_strdup ("through") : g_strdup_printf ("%.0f cm", 100.0 * got->depth);
			g_autofree gchar      *wide = gel->tracks[i] > 1u ? g_strdup ("broke") : g_strdup_printf ("%.1f mm", 1e3 * got->diameter);
			g_autofree gchar      *open = g_strdup_printf ("%.0f cm", 200.0 * got->widest);
			const gfloat           y = 185.0f + 78.0f * (gfloat) i;

			example_drive_write (drive, FALSE, 370.0f, y, white, parts[i].title);
			example_drive_write (drive, FALSE, 1000.0f, y, white, deep);
			example_drive_write (drive, FALSE, 1190.0f, y, white, wide);
			example_drive_write (drive, FALSE, 1390.0f, y, white, open);
		}
		return;
	}
	example_drive_panel (drive, 50.0f, 896.0f, 1180.0f, 130.0f);
	example_drive_write (drive, FALSE, 80.0f, 910.0f, amber, part->title);
	example_drive_write (drive, FALSE, 80.0f, 962.0f, white, part->words);
	if (gel->fired <= 0.0)
		return;
	example_drive_panel (drive, 1370.0f, 896.0f, 500.0f, 130.0f);
	if (drive->slow > 1.0f)
	{
		first = g_strdup_printf ("%.0f m/s", gel->speed[gel->part]);
		second = g_strdup_printf ("%.1f ms, %.0f times slower", 1e3 * (gel->met > 0.0 ? drive->clock - gel->met : 0.0), (gdouble) drive->slow);
	}
	else
	{
		const LrgGelatinTrack *got = &gel->got[gel->part];

		first = got->through ? g_strdup ("through the block") : g_strdup_printf ("%.0f cm deep", 100.0 * got->depth);
		second = gel->tracks[gel->part] > 1u ? g_strdup_printf ("in %u pieces", gel->tracks[gel->part]) : g_strdup_printf ("%.1f mm wide, was %.1f", 1e3 * got->diameter, 1e3 * got->diameter_in);
	}
	example_drive_write (drive, FALSE, 1400.0f, 910.0f, amber, first);
	example_drive_write (drive, FALSE, 1400.0f, 962.0f, white, second);
}

static gboolean
check_gel (ExampleDrive *drive)
{
	const Gel *gel = (const Gel *) drive->own;
	guint      i;
	gboolean   good = gel->ends > 0.0;

	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		const LrgGelatinTrack *got = &gel->got[i];

		g_print ("%s: %.0f m/s, %.1f cm%s, %.1f mm wide, %u tracks, hollow of %.1f cm\n", parts[i].title, gel->speed[i], 100.0 * got->depth, got->through ? " and out" : "",
		         1e3 * got->diameter, gel->tracks[i], 200.0 * got->widest);
		good = good && got->depth > 0.0;
	}
	g_print ("done at %.1f s\n", gel->ends);
	/* hollow points are wider and not as deep, and rifle bullets break */
	return good && gel->got[1].depth < 0.8 * gel->got[0].depth && gel->got[3].depth < 0.8 * gel->got[2].depth && gel->got[1].diameter > 0.016 && gel->tracks[4] > 3u
	       && gel->tracks[0] == 1u;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"gel-test", "Seven bullets into a block of ballistic gelatine, three hundred times slower.",
		"gel-test.rlevel", 112.0, sizeof (Gel), open_gel, step_gel, look_gel, write_gel, check_gel
	};

	return example_drive_main (argc, argv, &show);
}
