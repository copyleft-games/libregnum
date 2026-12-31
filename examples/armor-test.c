/* armor-test.c - a soft vest, a plate of steel and one of ceramic, against what gets worse
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Behind each piece of armour stands a block of gelatine: what comes through is seen in it.
 * How deep the armour that held is pushed in is what is measured in clay.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define APART   (-6.0f)     /* m from one bench to the next, along Z */
#define BEFORE  (0.9)       /* s until the trigger is pulled */
#define SLOW    (300.0f)
#define COMES   (60.0f)
#define WATCH   (0.0085)    /* s in the level after the hit that are slow */
#define AFTER   (2.6)       /* s to look at it */

enum { SOFT, STEEL, CERAMIC, N_ARMOURS };
enum { PISTOL, REVOLVER, RIFLE_556, RIFLE_308, N_GUNS };

static const struct { const gchar *name; const gchar *title; gdouble weight; } armours[N_ARMOURS] = {
	{ "Soft", "Soft vest, 7 mm of aramid", 5.6 }, { "Steel", "Plate of hard steel, 6.4 mm", 50.0 }, { "Ceramic", "Boron carbide over a soft vest", 34.0 }
};
static const gchar *const guns[N_GUNS] = { "Pistol9", "Revolver", "Rifle556", "Rifle308" };

typedef struct
{
	guint        armour;
	guint        gun;
	const gchar *cartridge;
	const gchar *bullet;
	gfloat       up, side;          /* m from the middle of the armour */
	gboolean     holds;             /* what is expected */
} Part;

static const Part parts[] = {
	{ SOFT, PISTOL, "9x19-fmj", "9 mm, full metal jacket", 0.03f, -0.045f, TRUE },
	{ SOFT, REVOLVER, "357-magnum-jsp", ".357 Magnum, soft point", 0.03f, 0.045f, TRUE },
	{ SOFT, RIFLE_556, "5-56x45-fmj", "5.56 mm, full metal jacket", -0.04f, 0.0f, FALSE },
	{ STEEL, RIFLE_308, "7-62x51-fmj", ".308, full metal jacket", 0.02f, -0.045f, TRUE },
	{ STEEL, RIFLE_308, "7-62x51-ap", ".308, armour piercing", -0.02f, 0.04f, FALSE },
	{ CERAMIC, RIFLE_308, "7-62x51-ap", ".308, armour piercing", 0.0f, -0.02f, TRUE },
	{ CERAMIC, RIFLE_308, "7-62x51-ap", "The same, beside the first", 0.005f, -0.005f, FALSE },
};

typedef struct
{
	LrgFirearmComponent *gun[N_GUNS];
	LrgEntity3D         *post;
	LrgGelatin          *block[N_ARMOURS];
	gint                 part;
	gdouble              clock;
	gdouble              met;                      /* s in the level of the hit, 0 within its step, below 0 before */
	gdouble              ends;
	LrgLoad              load;                     /* what is in the gun, as it leaves it */
	gboolean             through[G_N_ELEMENTS (parts)];
	gboolean             hit[G_N_ELEMENTS (parts)];
	gdouble              behind[G_N_ELEMENTS (parts)];     /* m/s in the gelatine */
	gdouble              dent[G_N_ELEMENTS (parts)];       /* m */
	guint                before;                   /* tracks in the block when this part began */
} Armor;

static void
on_fired (LrgFirearmComponent *gun,
          gdouble              speed,
          gdouble              time,
          Armor               *armor)
{
	LrgProjectile *made = lrg_cartridge_get_projectile (lrg_firearm_get_cartridge (lrg_firearm_component_get_firearm (gun)));

	(void) time;
	if (made != NULL)
		lrg_projectile_make_load (made, speed, &armor->load);
}

static void
on_struck (LrgFailureComponent *panel,
           LrgFailureMark      *mark,
           gpointer             at,
           gpointer             way,
           Armor               *armor)
{
	(void) panel;
	(void) mark;
	(void) at;
	(void) way;
	if (armor->part < 0 || armor->met >= 0.0)
		return;
	armor->met = 0.0;
	armor->hit[armor->part] = TRUE;
	armor->dent[armor->part] = lrg_load_get_backface (&armor->load, armours[parts[armor->part].armour].weight);
}

static void
open_armor (ExampleDrive *drive)
{
	Armor *armor = (Armor *) drive->own;
	guint  i;

	for (i = 0; i < N_GUNS; i++)
	{
		armor->gun[i] = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, guns[i]), LRG_TYPE_FIREARM_COMPONENT));
		g_signal_connect (armor->gun[i], "fired", G_CALLBACK (on_fired), armor);
	}
	for (i = 0; i < N_ARMOURS; i++)
	{
		g_autofree gchar *plate = g_strconcat ("Armour", armours[i].name, NULL);
		g_autofree gchar *block = g_strconcat ("Block", armours[i].name, NULL);

		g_signal_connect (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, plate), LRG_TYPE_FAILURE_COMPONENT), "struck", G_CALLBACK (on_struck), armor);
		armor->block[i] = lrg_gelatin_component_get_gelatin (LRG_GELATIN_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, block), LRG_TYPE_GELATIN_COMPONENT)));
	}
	armor->post = lrg_world3d_find_by_name (drive->world, "Post");
	armor->part = -1;
}

static void
begin_part (ExampleDrive *drive,
            Armor        *armor)
{
	const Part *part = &parts[++armor->part];
	gfloat      at[3], post[3];
	guint       i;

	for (i = 0; i < N_GUNS; i++)
	{
		lrg_firearm_component_set_trigger (armor->gun[i], FALSE);
		lrg_entity3d_set_visible (lrg_component_get_entity (LRG_COMPONENT (armor->gun[i])), i == part->gun);
	}
	lrg_entity3d_get_position (lrg_component_get_entity (LRG_COMPONENT (armor->gun[part->gun])), at);
	at[1] = 1.20f + part->up;
	at[2] = APART * (gfloat) part->armour + part->side;
	lrg_entity3d_set_position (lrg_component_get_entity (LRG_COMPONENT (armor->gun[part->gun])), at);
	lrg_entity3d_get_position (armor->post, post);
	post[0] = at[0] - 0.015f;
	post[2] = at[2];
	lrg_entity3d_set_position (armor->post, post);
	g_object_set (armor->gun[part->gun], "cartridge", part->cartridge, NULL);
	armor->clock = drive->clock;
	armor->met = -1.0;
	armor->before = lrg_gelatin_get_n_tracks (armor->block[part->armour]);
	drive->slow = 1.0f;
}

static void
step_armor (ExampleDrive *drive)
{
	Armor         *armor = (Armor *) drive->own;
	const gboolean last = armor->part + 1 >= (gint) G_N_ELEMENTS (parts);
	const gboolean over = armor->met > 0.0 && drive->clock - armor->met > WATCH + AFTER;
	const Part    *part;
	gdouble        t;
	gfloat         nearest = -10.0f;
	guint          i;

	if (armor->part < 0 || (over && !last))
		begin_part (drive, armor);
	else if (over && armor->ends <= 0.0)
		armor->ends = drive->time;
	part = &parts[armor->part];
	if (armor->met == 0.0)
		armor->met = drive->clock;
	/* what comes through is in the block a moment later */
	if (armor->met > 0.0 && !armor->through[armor->part] && lrg_gelatin_get_n_tracks (armor->block[part->armour]) > armor->before)
	{
		LrgGelatinTrack track;

		armor->through[armor->part] = TRUE;
		if (lrg_gelatin_get_track (armor->block[part->armour], armor->before, &track))
			armor->behind[armor->part] = track.speed_in;
	}
	t = drive->clock - armor->clock;
	lrg_firearm_component_set_trigger (armor->gun[part->gun], t >= BEFORE && armor->met < 0.0);
	for (i = 0; i < lrg_firearm_component_get_n_flying (armor->gun[part->gun]); i++)
	{
		LrgTrajectory now;

		if (lrg_firearm_component_get_flying (armor->gun[part->gun], i, &now) && now.position[0] < 0.0 && now.velocity[0] > 0.0)
			nearest = MAX (nearest, (gfloat) now.position[0]);
	}
	if (armor->met > 0.0)
		drive->slow = drive->clock - armor->met < WATCH ? SLOW : 1.0f;
	else if (t >= BEFORE - 0.01)
		drive->slow = nearest > -0.30f ? SLOW : nearest > -5.0f ? COMES : 12.0f;
	else
		drive->slow = 1.0f;
}

static void
look_armor (ExampleDrive *drive,
            gfloat       *eye,
            gfloat       *target,
            gfloat       *fov)
{
	Armor             *armor = (Armor *) drive->own;
	const gint         is = MAX (armor->part, 0);
	const gfloat       z = APART * (gfloat) parts[is].armour;
	const gdouble      since = armor->met > 0.0 ? drive->clock - armor->met : -1.0;
	/* the gun, the side, and the front in the end */
	static const gfloat views[3][7] = {
		{ -1.35f, 1.75f, 2.7f, -1.05f, 1.12f, 0.0f, 50.0f }, { 0.02f, 1.36f, 0.98f, 0.12f, 1.19f, 0.0f, 34.0f }, { -0.62f, 1.40f, 0.50f, 0.02f, 1.20f, 0.0f, 36.0f }
	};
	const guint        view = since >= 0.0 ? (since < WATCH + 0.9 ? 1u : 2u) : drive->slow > 12.0f ? 1u : 0u;
	guint              k;

	for (k = 0; k < 3; k++)
	{
		eye[k] = views[view][k];
		target[k] = views[view][3 + k];
	}
	eye[2] += z;
	target[2] += z;
	/* what lead leaves on steel is small */
	*fov = view == 2u && parts[is].armour != SOFT ? 22.0f : views[view][6];
}

static void
write_armor (ExampleDrive *drive)
{
	Armor            *armor = (Armor *) drive->own;
	const guint       is = (guint) MAX (armor->part, 0);
	const Color       white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	g_autofree gchar *first = NULL;
	g_autofree gchar *second = NULL;
	guint             i;

	if (drive->frame < 3)
		return;
	if (armor->ends > 0.0)
	{
		example_drive_panel (drive, 230.0f, 90.0f, 1460.0f, 650.0f);
		for (i = 0; i < G_N_ELEMENTS (parts); i++)
		{
			const gfloat      y = 115.0f + 86.0f * (gfloat) i;
			g_autofree gchar *what = armor->through[i] ? g_strdup_printf ("through, %.0f m/s", armor->behind[i]) : g_strdup_printf ("held, %.0f mm into clay", 1e3 * armor->dent[i]);

			example_drive_write (drive, FALSE, 260.0f, y, amber, armours[parts[i].armour].name);
			example_drive_write (drive, FALSE, 460.0f, y, white, parts[i].bullet);
			example_drive_write (drive, FALSE, 1180.0f, y, white, what);
		}
		return;
	}
	example_drive_panel (drive, 50.0f, 896.0f, 1180.0f, 130.0f);
	example_drive_write (drive, FALSE, 80.0f, 910.0f, amber, armours[parts[is].armour].title);
	example_drive_write (drive, FALSE, 80.0f, 962.0f, white, parts[is].bullet);
	if (armor->met < 0.0)
		return;
	first = g_strdup (armor->through[is] ? "through" : "held");
	if (drive->slow > 1.0f)
		second = g_strdup_printf ("%.0f times slower", (gdouble) drive->slow);
	else if (armor->through[is])
		second = g_strdup_printf ("%.0f m/s behind it", armor->behind[is]);
	else
		second = g_strdup_printf ("%.0f mm into clay", 1e3 * armor->dent[is]);
	example_drive_panel (drive, 1370.0f, 896.0f, 500.0f, 130.0f);
	example_drive_write (drive, FALSE, 1400.0f, 910.0f, amber, first);
	example_drive_write (drive, FALSE, 1400.0f, 962.0f, white, second);
}

static gboolean
check_armor (ExampleDrive *drive)
{
	const Armor *armor = (const Armor *) drive->own;
	gboolean     good = armor->ends > 0.0;
	guint        i;

	for (i = 0; i < G_N_ELEMENTS (parts); i++)
	{
		g_print ("%s, %s: %s, %.0f m/s behind it, %.0f mm\n", armours[parts[i].armour].name, parts[i].bullet, !armor->hit[i] ? "missed" : armor->through[i] ? "through" : "held",
		         armor->behind[i], 1e3 * armor->dent[i]);
		good = good && armor->hit[i] && armor->through[i] != parts[i].holds;
	}
	g_print ("done at %.1f s\n", armor->ends);
	return good;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"armor-test", "A soft vest, a plate of steel and one of ceramic, against what gets worse.",
		"armor-test.rlevel", 56.0, sizeof (Armor), open_armor, step_armor, look_armor, write_armor, check_armor
	};

	return example_drive_main (argc, argv, &show);
}
