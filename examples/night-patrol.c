/* night-patrol.c - two guards, footprints in the snow, and somebody who gets away behind smoke
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Only the stranger does as the program says.  What the two guards do is up to their fighter3d: one
 * is sent on his round, and what comes of that he decides.
 */

#include <math.h>

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

#define WAKES   (17.5)        /* s: until then the guard dozes, and the patrol is far off */
#define MISSES  (0.55f)       /* m that the stranger shoots beside them: he wants to get away */

typedef struct
{
	gfloat x, z;
} Place;

typedef struct
{
	LrgEntity3D         *who[3];         /* guard, patrol, stranger */
	LrgFighterComponent *mind[2];
	LrgFirearmComponent *gun[3];
	LrgShooterComponent *shooter;        /* of the stranger */
	LrgGrenadeComponent *tins[2];
	LrgFighterDoes       does[2];
	guint                did[2];         /* a bit for each thing they did */
	guint                shots[3];
	gdouble              tracked;        /* s: since then the patrol follows the trail, 0 before */
	gdouble              begins;         /* s at which the first shot fell, 0 before */
	guint                thrown;
	guint                leg;            /* of the way of the stranger */
	gfloat               at[3];
	gfloat               yaw;
	gfloat               eye[3], target[3];
	guint                scene;
	guint                lost;           /* steps in which smoke hid him from both */
} Night;

/* past the camp to a wall; and from there into the wood */
static const Place way[] = {
	{ -17.0f, -9.0f }, { -9.0f, -9.8f }, { -1.0f, -10.4f }, { 7.0f, -11.4f }, { 12.4f, -11.4f }, { 12.6f, -8.8f },
	{ 17.0f, -9.6f }, { 22.0f, -11.5f }, { 28.0f, -15.0f }, { 36.0f, -20.0f }
};
#define HIDES (5u)            /* the leg that ends behind the wall */

static void
on_shot (LrgFirearmComponent *gun,
         gdouble              speed,
         gdouble              time,
         gpointer             user_data)
{
	(void) gun;
	(void) speed;
	(void) time;
	(*(guint *) user_data)++;
}

static void
open_night (ExampleDrive *drive)
{
	static const gchar *const names[] = { "Guard", "Patrol", "Stranger" }, *const guns[] = { "GuardGun", "PatrolGun", "StrangerGun" };
	Night                    *night = (Night *) drive->own;
	guint                     i;

	for (i = 0; i < 3u; i++)
	{
		night->who[i] = lrg_world3d_find_by_name (drive->world, names[i]);
		night->gun[i] = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (drive->world, guns[i]), LRG_TYPE_FIREARM_COMPONENT));
		g_signal_connect (night->gun[i], "fired", G_CALLBACK (on_shot), &night->shots[i]);
		if (i < 2u)
			night->mind[i] = LRG_FIGHTER_COMPONENT (lrg_entity3d_get_component (night->who[i], LRG_TYPE_FIGHTER_COMPONENT));
	}
	night->shooter = LRG_SHOOTER_COMPONENT (lrg_entity3d_get_component (night->who[2], LRG_TYPE_SHOOTER_COMPONENT));
	for (i = 0; i < 2u; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("SmokeGrenade%u", i);
		LrgEntity3D      *entity = lrg_world3d_find_by_name (drive->world, name);

		night->tins[i] = LRG_GRENADE_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_GRENADE_COMPONENT));
		g_object_set (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT), "gravity-factor", 0.0f, NULL);
		lrg_entity3d_set_visible (entity, FALSE);
		g_object_set (night->tins[i], "fuse", 1.2, NULL);
	}
	lrg_entity3d_get_world_position (night->who[2], night->at);
	lrg_flame_component_set_offline (drive->world, TRUE);
}

/* The stranger goes along his way.  TRUE when he is at its end. */
static gboolean
walk (Night  *night,
      guint   last,
      gfloat  pace)
{
	const Place *to;
	gfloat       x, z, far, turn;
	gfloat       euler[3] = { 0.0f, 0.0f, 0.0f };

	if (night->leg >= last)
		return TRUE;
	to = &way[night->leg + 1u];
	x = to->x - night->at[0];
	z = to->z - night->at[2];
	far = hypotf (x, z);
	if (far < 0.12f)
	{
		night->leg++;
		return night->leg >= last;
	}
	turn = remainderf (atan2f (-z, x) - night->yaw, 2.0f * PI);
	night->yaw += CLAMP (turn, -2.6f * DRIVE_STEP, 2.6f * DRIVE_STEP);
	night->at[0] += pace * DRIVE_STEP * x / far;
	night->at[2] += pace * DRIVE_STEP * z / far;
	euler[1] = night->yaw;
	lrg_entity3d_set_position (night->who[2], night->at);
	lrg_entity3d_set_rotation_euler (night->who[2], euler);
	return FALSE;
}

static void
face (Night        *night,
      const gfloat *at)
{
	const gfloat turn = remainderf (atan2f (-(at[2] - night->at[2]), at[0] - night->at[0]) - night->yaw, 2.0f * PI);
	gfloat       euler[3] = { 0.0f, 0.0f, 0.0f };

	night->yaw += CLAMP (turn, -3.0f * DRIVE_STEP, 3.0f * DRIVE_STEP);
	euler[1] = night->yaw;
	lrg_entity3d_set_rotation_euler (night->who[2], euler);
}

static void
step_night (ExampleDrive *drive)
{
	/* the round of the patrol */
	static const Place round[] = { { -13.0f, 3.0f }, { -9.0f, 0.0f }, { -8.6f, -8.0f } };
	Night             *night = (Night *) drive->own;
	const gdouble      clock = drive->clock;
	gfloat             patrol[3], aim[3];
	guint              i;

	for (i = 0; i < 2u; i++)
	{
		LrgFighterView view;

		lrg_component_set_enabled (LRG_COMPONENT (night->mind[i]), clock >= WAKES);

		g_object_get (night->mind[i], "does", &night->does[i], NULL);
		night->did[i] |= 1u << night->does[i];
		lrg_fighter_component_get_view (night->mind[i], &view);
		if (i == 1 && lrg_grenade_component_has_gone_off (night->tins[0]) && !view.sees)
			night->lost++;
	}
	if (night->tracked <= 0.0 && night->does[1] == LRG_FIGHTER_DOES_TRACK)
		night->tracked = clock;
	/* once he has found something his round is forgotten */
	if (night->tracked <= 0.0)
	{
		const Place  *to = &round[clock < WAKES + 0.5 ? 0 : clock < WAKES + 3.0 ? 1 : 2];
		const gdouble post[3] = { (gdouble) to->x, 0.0, (gdouble) to->z };

		lrg_fighter_component_set_post (night->mind[1], post);
	}

	lrg_entity3d_get_world_position (night->who[1], patrol);
	memcpy (aim, patrol, sizeof aim);
	aim[1] += 1.2f + MISSES;
	aim[0] += 0.3f;
	if (clock > 1.0 && night->leg < HIDES)
		(void) walk (night, HIDES, 2.1f);
	else if (night->leg == HIDES)
	{
		/* out at the end of the wall for some shots, and back behind it: from when to when */
		static const struct
		{
			gdouble from, to;
		} peeks[] = { { 0.0, 1.9 }, { 4.6, 6.3 } };
		const gfloat  near = hypotf (patrol[0] - night->at[0], patrol[2] - night->at[2]);
		gdouble       since;
		gfloat        out = -8.8f;
		gboolean      shoots = FALSE;

		if (night->begins <= 0.0 && night->tracked > 0.0 && near < 10.5f)
			night->begins = clock;
		since = night->begins > 0.0 ? clock - night->begins : 0.0;
		for (i = 0; night->begins > 0.0 && i < G_N_ELEMENTS (peeks); i++)
			if (since >= peeks[i].from && since < peeks[i].to)
			{
				out = -6.9f;
				shoots = since > peeks[i].from + 0.8 && fmod (since - peeks[i].from, 0.3) < 0.15;
			}
		night->at[2] += CLAMP (out - night->at[2], -3.2f * DRIVE_STEP, 3.2f * DRIVE_STEP);
		lrg_entity3d_set_position (night->who[2], night->at);
		face (night, patrol);
		g_object_set (night->shooter, "raised", night->begins > 0.0 && since < 8.0, NULL);
		lrg_shooter_component_aim_at (night->shooter, aim);
		lrg_firearm_component_set_trigger (night->gun[2], shoots);
		if (night->begins > 0.0)
		{
			/* one to each end of the wall */
			if (night->thrown < 2u && since > (night->thrown == 0 ? 2.6 : 7.2))
			{
				static const gfloat goes[2][3] = { { 0.5f, 2.4f, 2.3f }, { 0.5f, 2.4f, -2.4f } };
				LrgEntity3D        *tin = lrg_component_get_entity (LRG_COMPONENT (night->tins[night->thrown]));
				const gfloat        from[3] = { night->at[0] + 0.5f, night->at[1] + 1.6f, night->at[2] };

				lrg_entity3d_set_position (tin, from);
				g_object_set (lrg_entity3d_get_component (tin, LRG_TYPE_RIGID_BODY_COMPONENT), "gravity-factor", 1.0f, NULL);
				lrg_entity3d_set_visible (tin, TRUE);
				(void) lrg_grenade_component_throw (night->tins[night->thrown], goes[night->thrown]);
				night->thrown++;
			}
			if (since > 8.8)
				night->leg++;
		}
	}
	else if (night->leg > HIDES && night->at[0] < 100.0f && walk (night, G_N_ELEMENTS (way) - 1u, 3.0f))
	{
		/* between the trees nobody finds him */
		night->at[0] = 400.0f;
		lrg_entity3d_set_position (night->who[2], night->at);
		lrg_entity3d_set_visible (night->who[2], FALSE);
		lrg_entity3d_set_visible (lrg_component_get_entity (LRG_COMPONENT (night->gun[2])), FALSE);
	}
}

static void
put (gfloat *out,
     gfloat  x,
     gfloat  y,
     gfloat  z)
{
	out[0] = x;
	out[1] = y;
	out[2] = z;
}

static void
look_night (ExampleDrive *drive,
            gfloat       *eye,
            gfloat       *target,
            gfloat       *fov)
{
	Night        *night = (Night *) drive->own;
	const gdouble clock = drive->clock, since = night->begins > 0.0 ? clock - night->begins : -1.0;
	gfloat        patrol[3], guard[3], want[2][3];
	guint         scene, k;

	lrg_entity3d_get_world_position (night->who[1], patrol);
	lrg_entity3d_get_world_position (night->who[0], guard);
	scene = clock < 6.0 ? 0u : clock < 16.0 ? 1u : since < 0.0 ? (night->tracked > 0.0 && clock > night->tracked + 1.0 ? 3u : 2u) : since < 3.4 ? 4u : since < 12.5 ? 5u : since < 19.0 || guard[0] < 19.5f ? 6u : 7u;
	*fov = 42.0f;
	switch (scene)
	{
	case 0:
		/* the camp, slowly closer */
		put (want[0], -5.6f + 0.18f * (gfloat) clock, 1.9f, 9.0f - 0.22f * (gfloat) clock);
		put (want[1], 0.6f, 0.95f, -2.0f);
		break;
	case 1:
		/* beside the stranger, low over the snow */
		put (want[0], night->at[0] - 3.4f, 0.75f, night->at[2] - 2.5f);
		put (want[1], night->at[0] + 0.5f, 0.75f, night->at[2]);
		break;
	case 2:
	case 3:
		/* over the shoulder of the patrol, the prints before him */
		put (want[0], patrol[0] - (scene == 2 ? 2.6f : 3.4f), 1.95f, patrol[2] + (scene == 2 ? 3.4f : 1.5f));
		put (want[1], patrol[0] + (scene == 2 ? 0.3f : 2.0f), 0.55f, patrol[2] - (scene == 2 ? 2.0f : 0.7f));
		break;
	case 4:
		/* past the end of the wall: him before the eye, the other one where he aims */
		put (want[0], 15.6f, 1.9f, -4.4f);
		put (want[1], 8.6f, 1.05f, -8.8f);
		break;
	case 5:
		/* from the side, all of them */
		put (want[0], 2.0f, 3.0f, 6.0f);
		put (want[1], 7.4f, 0.9f, -7.0f);
		*fov = 50.0f;
		break;
	case 6:
		/* smoke between those who shoot and him who runs */
		put (want[0], 15.5f, 3.4f, 1.5f);
		put (want[1], 18.5f, 0.9f, -10.5f);
		*fov = 54.0f;
		break;
	default:
		/* what is left: a trail into the dark, and who goes along it */
		if (patrol[0] > guard[0])
			memcpy (guard, patrol, sizeof guard);
		put (want[0], guard[0] - 2.6f, 2.1f, guard[2] + 3.6f);
		put (want[1], guard[0] + 3.2f, 0.45f, guard[2] - 2.0f);
		break;
	}
	/* a cut from scene to scene, and calm in between */
	for (k = 0; k < 3; k++)
	{
		const gfloat by = drive->frame < 2 || scene != night->scene ? 1.0f : 0.06f;

		night->eye[k] += by * (want[0][k] - night->eye[k]);
		night->target[k] += by * (want[1][k] - night->target[k]);
		eye[k] = night->eye[k];
		target[k] = night->target[k];
	}
	night->scene = scene;
}

static const gchar *
tell (LrgFighterDoes does)
{
	switch (does)
	{
	case LRG_FIGHTER_DOES_WATCH:  return "has noticed something";
	case LRG_FIGHTER_DOES_SEARCH: return "looks for him";
	case LRG_FIGHTER_DOES_TRACK:  return "follows footprints";
	case LRG_FIGHTER_DOES_FIGHT:  return "shoots";
	case LRG_FIGHTER_DOES_HIDE:   return "keeps his head down";
	case LRG_FIGHTER_DOES_RELOAD: return "changes the magazine";
	case LRG_FIGHTER_DOES_CLEAR:  return "clears a jam";
	case LRG_FIGHTER_DOES_FLEE:   return "gets away from there";
	case LRG_FIGHTER_DOES_WAIT:
	default:                      return "on watch";
	}
}

static void
write_night (ExampleDrive *drive)
{
	const Night      *night = (const Night *) drive->own;
	const Color       white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	g_autofree gchar *one = NULL, *two = NULL;

	if (drive->frame < 3)
		return;
	one = g_strdup_printf ("The patrol %s", night->does[1] == LRG_FIGHTER_DOES_WAIT ? (drive->clock < WAKES ? "is far off" : "makes his round") : tell (night->does[1]));
	two = g_strdup_printf ("The guard at the fire %s", night->does[0] == LRG_FIGHTER_DOES_WAIT ? (drive->clock < WAKES ? "dozes" : "is on watch") : tell (night->does[0]));
	example_drive_panel (drive, 50.0f, 896.0f, 800.0f, 130.0f);
	example_drive_write (drive, FALSE, 80.0f, 910.0f, amber, one);
	example_drive_write (drive, FALSE, 80.0f, 962.0f, white, two);
}

static gboolean
check_night (ExampleDrive *drive)
{
	const Night *night = (const Night *) drive->own;

	g_print ("the patrol found the trail at %.1f s, the first shot fell at %.1f s; guard, patrol and stranger fired %u, %u and %u; did %x and %x; smoke hid him for %u steps\n", night->tracked, night->begins, night->shots[0],
	         night->shots[1], night->shots[2], night->did[0], night->did[1], night->lost);
	return night->tracked > 0.0 && night->begins > 0.0 && night->shots[2] >= 4u && (night->did[1] & (1u << LRG_FIGHTER_DOES_HIDE)) != 0 && night->shots[0] + night->shots[1] > 0 && night->lost > 60u;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"night-patrol", "Two guards, footprints in the snow, and somebody who gets away behind smoke.",
		"night-patrol.rlevel", 76.0, sizeof (Night), open_night, step_night, look_night, write_night, check_night
	};

	return example_drive_main (argc, argv, &show);
}
