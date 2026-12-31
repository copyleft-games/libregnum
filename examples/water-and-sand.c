/* water-and-sand.c - what water and sand do to bullets, and bullets to them
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Into a tank from above: speed does not help a bullet that breaks, weight does.
 * Then a pistol that is fired under water, and three shots into sand.
 */

#include <math.h>

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define BEFORE  (0.9)       /* s until the trigger is pulled */
#define SURFACE (1.125f)    /* m */
#define SAND    (0.35f)
#define SAND_X  (8.0f)
#define HARMS   (100.0f)    /* m/s: how far it is faster than that is told */
#define FAST    (400.0f)    /* times slower, while it is in the water */
#define COMES   (60.0f)
#define AFTER   (12.0f)     /* while water and sand fly */
#define FALLS_IN (0.030)   /* s that a hollow in water takes to open and close */
#define SEEN    (150.0f)
#define FLIES   (0.55)      /* s in the level that they do */

enum { PISTOL, RIFLE_556, RIFLE_308, RIFLE_50, N_GUNS };

static const gchar *const guns[N_GUNS] = { "Pistol45", "Rifle556", "Rifle308", "Rifle50" };
/* m from the grip to where it is aimed at */
static const gfloat away[N_GUNS] = { 0.75f, 1.25f, 1.45f, 1.75f };

typedef struct
{
	guint        gun;
	const gchar *cartridge;
	const gchar *title;
	const gchar *words;
	gfloat       at[3];         /* where it meets the surface, or the grip of what is under water */
	gfloat       down;          /* radians */
	gboolean     sand, under;
} Part;

static const Part parts[] = {
	{ PISTOL, "45-acp-fmj", ".45 ACP", "Slow and heavy: it stays whole", { 0.62f, SURFACE, 0.0f }, 0.52f, FALSE, FALSE },
	{ RIFLE_556, "5-56x45-fmj", "5.56 mm", "Four times as fast, and it breaks: hardly further", { 0.62f, SURFACE, 0.05f }, 0.52f, FALSE, FALSE },
	{ RIFLE_308, "7-62x51-fmj", ".308", "It breaks too", { 0.62f, SURFACE, -0.05f }, 0.52f, FALSE, FALSE },
	{ RIFLE_50, "50-bmg-ball", ".50 BMG", "Heavy enough to reach the bottom", { 0.62f, SURFACE, 0.0f }, 0.52f, FALSE, FALSE },
	{ PISTOL, "45-acp-fmj", ".45 ACP, under water", "The barrel is full of water: slower from the start", { 0.35f, 0.62f, 0.0f }, 0.0f, FALSE, TRUE },
	{ PISTOL, "45-acp-fmj", ".45 ACP into sand", "", { SAND_X + 0.45f, SAND, 0.35f }, 0.70f, TRUE, FALSE },
	{ RIFLE_308, "7-62x51-fmj", ".308 into sand", "", { SAND_X + 1.15f, SAND, 0.15f }, 0.70f, TRUE, FALSE },
	{ RIFLE_50, "50-bmg-ball", ".50 BMG into sand", "", { SAND_X + 1.95f, SAND, 0.05f }, 0.70f, TRUE, FALSE },
};

typedef struct
{
	LrgFirearmComponent *gun[N_GUNS];
	LrgGround           *ground;
	gint                 part;
	gdouble              clock;
	gdouble              met;           /* s in the level that it met water or sand; below 0 before */
	gdouble              still;         /* s in the level since when nothing flies; below 0 before */
	gdouble              ends;
	gfloat               from[3];       /* where the way in the water begins */
	gdouble              speed[G_N_ELEMENTS (parts)];
	gdouble              went[G_N_ELEMENTS (parts)];
	gdouble              hole[G_N_ELEMENTS (parts)];
	gdouble              level;         /* m, of the sand before */
	guint                splashes;
} Pool;

static void
on_fired (LrgFirearmComponent *gun,
          gdouble              speed,
          gdouble              time,
          Pool                *pool)
{
	(void) gun;
	(void) time;
	if (pool->part >= 0)
		pool->speed[pool->part] = speed;
}

static void
on_splashes (LrgAirGunComponent *gun,
             gpointer            point,
             gdouble             energy,
             gdouble             time,
             Pool               *pool)
{
	(void) gun;
	(void) point;
	(void) energy;
	(void) time;
	pool->splashes++;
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
open_pool (ExampleDrive *drive)
{
	Pool  *pool = (Pool *) drive->own;
	guint  i;

	for (i = 0; i < N_GUNS; i++)
	{
		LrgEntity3D *gun = lrg_world3d_find_by_name (drive->world, guns[i]);

		pool->gun[i] = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (gun, LRG_TYPE_FIREARM_COMPONENT));
		g_signal_connect (pool->gun[i], "fired", G_CALLBACK (on_fired), pool);
		g_signal_connect (find_below (gun, LRG_TYPE_AIR_GUN_COMPONENT), "splashes", G_CALLBACK (on_splashes), pool);
	}
	pool->part = -1;
}

/* the hole that a shot left: m below what was there */
static gdouble
measure_hole (Pool       *pool,
              const Part *part)
{
	gdouble low = pool->level;
	gint    i, k;

	for (i = -12; i <= 12; i++)
		for (k = -12; k <= 12; k++)
			low = MIN (low, lrg_ground_get_height (pool->ground, (gdouble) part->at[0] + 0.01 * i, (gdouble) part->at[2] + 0.01 * k));
	return pool->level - low;
}

static void
begin_part (ExampleDrive *drive,
            Pool         *pool)
{
	const Part *part = &parts[++pool->part];
	/* along -Z as made; turned to +X, then down */
	static const gfloat up[3] = { 0.0f, 1.0f, 0.0f }, side[3] = { 1.0f, 0.0f, 0.0f };
	gfloat              yaw[4], pitch[4], turn[4], at[3];
	const gfloat        back = part->under ? 0.0f : away[part->gun];
	guint               i;

	for (i = 0; i < N_GUNS; i++)
	{
		lrg_firearm_component_set_trigger (pool->gun[i], FALSE);
		lrg_entity3d_set_visible (lrg_component_get_entity (LRG_COMPONENT (pool->gun[i])), i == part->gun);
	}
	lrg_math3d_quat_from_axis_angle (up, -0.5f * (gfloat) G_PI, yaw);
	lrg_math3d_quat_from_axis_angle (side, -part->down, pitch);
	lrg_math3d_quat_multiply (yaw, pitch, turn);
	at[0] = part->at[0] - back * cosf (part->down);
	at[1] = part->at[1] + back * sinf (part->down);
	at[2] = part->at[2];
	lrg_entity3d_set_position (lrg_component_get_entity (LRG_COMPONENT (pool->gun[part->gun])), at);
	lrg_entity3d_set_rotation (lrg_component_get_entity (LRG_COMPONENT (pool->gun[part->gun])), turn);
	g_object_set (pool->gun[part->gun], "cartridge", part->cartridge, NULL);
	if (pool->ground == NULL)
		pool->ground = lrg_ground_component_get_ground (LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Beach"), LRG_TYPE_GROUND_COMPONENT)));
	pool->level = lrg_ground_get_height (pool->ground, (gdouble) part->at[0], (gdouble) part->at[2]);
	pool->clock = drive->clock;
	pool->met = pool->still = -1.0;
	drive->slow = 1.0f;
}

static void
step_pool (ExampleDrive *drive)
{
	Pool          *pool = (Pool *) drive->own;
	const gboolean last = pool->part + 1 >= (gint) G_N_ELEMENTS (parts);
	const gboolean over = pool->still >= 0.0 && drive->clock - pool->still > FLIES + 1.2;
	const Part    *part;
	gboolean       flies = FALSE, wet = FALSE;
	gdouble        t;
	guint          i, k;

	if (pool->part < 0 || (over && !last))
		begin_part (drive, pool);
	else if (over && pool->ends <= 0.0)
		pool->ends = drive->time;
	part = &parts[pool->part];
	t = drive->clock - pool->clock;
	lrg_firearm_component_set_trigger (pool->gun[part->gun], t >= BEFORE && pool->speed[pool->part] <= 0.0);
	for (i = 0; i < lrg_firearm_component_get_n_flying (pool->gun[part->gun]); i++)
	{
		LrgTrajectory now;
		gdouble       way = 0.0;

		if (!lrg_firearm_component_get_flying (pool->gun[part->gun], i, &now))
			continue;
		flies = TRUE;
		/* above it still, or thrown out of it */
		if ((now.position[1] > (gdouble) part->at[1] + 0.02 && !part->under) || (!part->sand && (now.position[0] < 0.0 || now.position[0] > 3.0)))
			continue;
		if (pool->met < 0.0)
		{
			pool->met = drive->clock;
			for (k = 0; k < 3; k++)
				pool->from[k] = part->under ? (gfloat) now.position[k] : part->at[k];
		}
		wet = TRUE;
		for (k = 0; k < 3; k++)
			way += (now.position[k] - (gdouble) pool->from[k]) * (now.position[k] - (gdouble) pool->from[k]);
		if (now.velocity[0] * now.velocity[0] + now.velocity[1] * now.velocity[1] + now.velocity[2] * now.velocity[2] > (gdouble) (HARMS * HARMS))
			pool->went[pool->part] = MAX (pool->went[pool->part], sqrt (way));
	}
	if (pool->speed[pool->part] > 0.0 && !flies && pool->still < 0.0)
		pool->still = drive->clock;
	if (part->sand && pool->still >= 0.0 && drive->clock - pool->still > FLIES)
		pool->hole[pool->part] = measure_hole (pool, part);
	if (pool->still >= 0.0)
		drive->slow = !part->sand && drive->clock - pool->still < FALLS_IN ? SEEN : drive->clock - pool->still < FLIES ? AFTER : 1.0f;
	else if (wet && !part->sand)
		drive->slow = FAST;
	else if (t >= BEFORE - 0.01)
		drive->slow = flies ? (part->under ? FAST : COMES * 3.0f) : 12.0f;
	else
		drive->slow = 1.0f;
}

static void
look_pool (ExampleDrive *drive,
           gfloat       *eye,
           gfloat       *target,
           gfloat       *fov)
{
	Pool       *pool = (Pool *) drive->own;
	const Part *part = &parts[MAX (pool->part, 0)];

	if (!part->sand)
	{
		eye[0] = 1.30f;
		eye[1] = 1.32f;
		eye[2] = 2.75f;
		target[0] = 1.30f;
		target[1] = 0.98f;
		target[2] = 0.0f;
		*fov = 44.0f;
	}
	else
	{
		eye[0] = part->at[0] + 0.5f;
		eye[1] = 1.05f;
		eye[2] = 2.4f;
		target[0] = part->at[0] - 0.05f;
		target[1] = 0.62f;
		target[2] = part->at[2];
		*fov = 40.0f;
	}
}

static void
write_pool (ExampleDrive *drive)
{
	Pool             *pool = (Pool *) drive->own;
	const guint       is = (guint) MAX (pool->part, 0);
	const Color       white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	guint             i;

	if (drive->frame < 3)
		return;
	if (pool->ends > 0.0)
	{
		example_drive_panel (drive, 380.0f, 90.0f, 1160.0f, 740.0f);
		for (i = 0; i < G_N_ELEMENTS (parts); i++)
		{
			const gfloat      y = 112.0f + 86.0f * (gfloat) i;
			g_autofree gchar *what = parts[i].sand ? g_strdup_printf ("a hole of %.0f mm", 1e3 * pool->hole[i]) : g_strdup_printf ("slow after %.2f m", pool->went[i]);
			g_autofree gchar *fast = g_strdup_printf ("%.0f m/s", pool->speed[i]);

			example_drive_write (drive, FALSE, 410.0f, y, white, parts[i].title);
			example_drive_write (drive, FALSE, 900.0f, y, white, fast);
			example_drive_write (drive, FALSE, 1120.0f, y, amber, what);
		}
		return;
	}
	example_drive_panel (drive, 50.0f, 896.0f, 1180.0f, 130.0f);
	example_drive_write (drive, FALSE, 80.0f, 910.0f, amber, parts[is].title);
	example_drive_write (drive, FALSE, 80.0f, 962.0f, white, parts[is].words);
	if (!(pool->speed[is] > 0.0))
		return;
	first = g_strdup_printf ("%.0f m/s", pool->speed[is]);
	if (drive->slow > 1.0f)
		second = g_strdup_printf ("%.0f times slower", (gdouble) drive->slow);
	else if (parts[is].sand)
		second = g_strdup_printf ("a hole of %.0f mm", 1e3 * pool->hole[is]);
	else
		second = g_strdup_printf ("slow after %.2f m", pool->went[is]);
	example_drive_panel (drive, 1370.0f, 896.0f, 500.0f, 130.0f);
	example_drive_write (drive, FALSE, 1400.0f, 910.0f, amber, first);
	example_drive_write (drive, FALSE, 1400.0f, 962.0f, white, second);
}

static gboolean
check_pool (ExampleDrive *drive)
{
	const Pool *pool = (const Pool *) drive->own;
	guint       i;

	for (i = 0; i < G_N_ELEMENTS (parts); i++)
		g_print ("%s: %.0f m/s, %.2f m of water, a hole of %.0f mm\n", parts[i].title, pool->speed[i], pool->went[i], 1e3 * pool->hole[i]);
	g_print ("%u splashes, done at %.1f s\n", pool->splashes, pool->ends);
	/* the light one breaks, the heavy one goes furthest, and water in the barrel costs speed */
	return pool->ends > 0.0 && pool->splashes == 4u && pool->went[1] < 2.0 * pool->went[0] && pool->went[3] > 1.8 * pool->went[2] && pool->speed[4] < 0.9 * pool->speed[0]
	       && pool->hole[5] > 0.003 && pool->hole[7] > pool->hole[5];
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"water-and-sand", "What water and sand do to bullets, and bullets to them.",
		"water-and-sand.rlevel", 129.0, sizeof (Pool), open_pool, step_pool, look_pool, write_pool, check_pool
	};

	return example_drive_main (argc, argv, &show);
}
