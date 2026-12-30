/* tnt-craters.c - charges of different size and depth, and the holes they leave
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Four charges go off one after the other: 1 kg and 8 kg that lie on the ground, 8 kg and
 * 40 kg in it. The craters are holes in the ground of the level and not decals: what was in
 * them flies as clods and lies around them afterwards. In the end the camera goes along all
 * four, with what was measured in each.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

typedef struct
{
	const gchar *name;
	const gchar *what;
	gfloat       x;
	gdouble      when;              /* s */
	gfloat       eye[3];            /* m from it */
} Shot;

static const Shot shots[] = {
	{ "Small", "1 kg of TNT, lying there", 0.0f, 2.0, { 1.6f, 2.6f, 6.0f } },
	{ "Laid", "8 kg, lying there", 11.0f, 7.5, { 2.6f, 4.4f, 10.0f } },
	{ "Buried", "8 kg, 0.95 m deep", 24.0f, 14.0, { -3.0f, 6.0f, 13.5f } },
	{ "Big", "40 kg, 1.5 m deep", 44.0f, 21.0, { 5.0f, 9.5f, 22.0f } }
};

#define SHOTS G_N_ELEMENTS (shots)
#define WALK  29.0             /* s: along the craters */
#define EACH  3.0

typedef struct
{
	LrgGround          *ground;
	LrgGroundComponent *field;
	guint               fired;
	gdouble             depth[SHOTS];       /* m below the ground as it was */
	gdouble             wide[SHOTS];        /* m across, where it was level */
	gdouble             lip[SHOTS];         /* m above it */
} Craters;

/* What is there now. */
static void
measure (Craters *craters,
         guint    which)
{
	gdouble a = 0.0;
	gdouble b = 0.0;
	gint    i;

	craters->depth[which] = craters->lip[which] = 0.0;
	for (i = -60; i <= 60; i++)
	{
		const gdouble x = 0.1 * i;
		const gdouble y = lrg_ground_get_height (craters->ground, (gdouble) shots[which].x + x, 0.0);

		craters->depth[which] = MAX (craters->depth[which], -y);
		craters->lip[which] = MAX (craters->lip[which], y);
		if (y < -0.02)
		{
			a = MIN (a, x);
			b = MAX (b, x);
		}
	}
	craters->wide[which] = b - a;
}

static void
open_craters (ExampleDrive *drive)
{
	Craters *craters = (Craters *) drive->own;

	craters->field = LRG_GROUND_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, "Field"), LRG_TYPE_GROUND_COMPONENT));
	craters->ground = lrg_ground_component_get_ground (craters->field);
}

static void
step_craters (ExampleDrive *drive)
{
	Craters *craters = (Craters *) drive->own;
	guint    i;

	if (craters->fired < SHOTS && drive->time >= shots[craters->fired].when)
	{
		LrgEntity3D *entity = lrg_world3d_find_by_name (drive->world, shots[craters->fired].name);

		(void) lrg_air_charge_component_detonate (LRG_AIR_CHARGE_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_AIR_CHARGE_COMPONENT)), 0.0);
		craters->fired++;
	}
	if (drive->frame % 6u == 0)
		for (i = 0; i < craters->fired; i++)
			measure (craters, i);
}

static void
look_craters (ExampleDrive *drive,
              gfloat       *eye,
              gfloat       *target,
              gfloat       *fov)
{
	const Craters *craters = (const Craters *) drive->own;
	const gdouble  t = drive->time;
	guint          i;

	if (t < WALK)
	{
		for (i = 0; i + 1u < SHOTS && t >= shots[i + 1u].when - 1.6; i++)
			;
		eye[0] = shots[i].x + shots[i].eye[0];
		eye[1] = shots[i].eye[1];
		eye[2] = shots[i].eye[2];
		target[0] = shots[i].x;
		target[1] = 0.07f * shots[i].eye[2];
		target[2] = 0.0f;
		*fov = 50.0f;
		return;
	}
	/* from one to the next, above each */
	{
		const gdouble at = MIN ((t - WALK) / EACH, (gdouble) SHOTS - 1e-6);
		const gfloat  part = (gfloat) (at - floor (at));
		const gfloat  goes = part < 0.7f ? 0.0f : (part - 0.7f) / 0.3f;
		const gfloat  ease = goes * goes * (3.0f - 2.0f * goes);
		const guint   next = MIN ((guint) at + 1u, (guint) SHOTS - 1u);
		gfloat        x;
		gfloat        size;

		i = (guint) at;
		x = shots[i].x + ease * (shots[next].x - shots[i].x);
		size = 2.2f + 1.05f * (gfloat) (craters->wide[i] + (gdouble) ease * (craters->wide[next] - craters->wide[i]));
		eye[0] = x + 0.25f * size;
		eye[1] = 0.75f * size;
		eye[2] = 0.95f * size;
		target[0] = x;
		target[1] = -0.2f;
		target[2] = 0.0f;
		*fov = 50.0f;
	}
}

static void
write_craters (ExampleDrive *drive)
{
	const Craters *craters = (const Craters *) drive->own;
	const Color    white = { 236, 238, 240, 255 };
	const gdouble  t = drive->time;
	guint          i;

	if (t < WALK)
		for (i = 0; i + 1u < SHOTS && t >= shots[i + 1u].when - 1.6; i++)
			;
	else
		i = (guint) MIN ((t - WALK) / EACH + 0.15, (gdouble) SHOTS - 1e-6);
	example_drive_panel (drive, 50.0f, 910.0f, 1300.0f, 110.0f);
	example_drive_write (drive, FALSE, 80.0f, 948.0f, white, shots[i].what);
	if (i < craters->fired && (t > shots[i].when + 1.0))
	{
		g_autofree gchar *text = g_strdup_printf ("%.1f m across, %.2f m deep, lip %.0f cm", craters->wide[i], craters->depth[i], 100.0 * craters->lip[i]);

		example_drive_write (drive, FALSE, 660.0f, 948.0f, white, text);
	}
}

static gboolean
check_craters (ExampleDrive *drive)
{
	const Craters   *craters = (const Craters *) drive->own;
	LrgGroundEjecta *ejecta = lrg_ground_component_get_ejecta (craters->field);
	gdouble          flies = 0.0;
	guint            i;

	for (i = 0; i < SHOTS; i++)
		g_print ("%s: %.1f m across, %.2f m deep, lip %.2f m\n", shots[i].what, craters->wide[i], craters->depth[i], craters->lip[i]);
	for (i = 0; ejecta != NULL && i < lrg_ground_get_n_soils (craters->ground); i++)
		flies += lrg_ground_ejecta_get_mass (ejecta, i, NULL);
	g_print ("%.1f kg still fly; the books of the ground %s\n", flies, lrg_ground_balances (craters->ground) ? "balance" : "DO NOT balance");
	return craters->wide[0] > 0.5 && craters->wide[1] > 1.3 * craters->wide[0] && craters->wide[2] > 1.3 * craters->wide[1]
	       && craters->wide[3] > 1.3 * craters->wide[2] && craters->depth[3] > craters->depth[0] && craters->lip[3] > 0.05
	       && flies <= 0.0 && lrg_ground_balances (craters->ground);
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"tnt-craters", "Charges of different size and depth, and the holes they leave.",
		"craters.rlevel", WALK + EACH * (gdouble) SHOTS + 0.5, sizeof (Craters), open_craters, step_craters, look_craters, write_craters, check_craters
	};

	return example_drive_main (argc, argv, &show);
}
