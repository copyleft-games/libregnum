/* dirty-gun.c - five ways to jam, what clears each, and a barrel that gets hot
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The film never says what jams. It loads a weak cartridge or a dud, throws sand in, or
 * goes on firing; what happens then follows from masses, springs and friction, and hands do
 * what the action asks for. Holes in the wall are counted for the groups.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

/* by their names in dirty-gun.rlevel; the first is held, the others are on the post */
enum { PISTOL, CUT_1911, CUT_556, RIFLE, N_GUNS };

static const gchar *const names[N_GUNS] = { "Pistol", "Cut1911", "Cut556", "Rifle" };

#define MOST_PULLS (4u)
#define GROUP      (10u)      /* shots of a group */
#define BURST      (320u)     /* shots of the hot barrel in all */
#define WALL       (24.4)     /* m from the muzzle to the wall */

/* one part of the film; times are s in the level since it began */
typedef struct
{
	guint        gun;
	gdouble      weak;              /* strength of the second cartridge */
	gdouble      sand;              /* kg in the action */
	gdouble      pulls[MOST_PULLS]; /* 0 for none */
	guint        slowly;            /* which of them is slow */
	gfloat       slow;
	gdouble      watch;             /* s in the level that it is */
	gdouble      clears;            /* hands begin */
	gdouble      strips;            /* it is taken apart; 0 for never */
	gdouble      until;
	LrgActionJam jam;               /* what is to come of it */
	gfloat       eye[3];
	gfloat       target[3];
	gfloat       fov;
	const gchar *title;
	const gchar *words;
} Part;

static const Part parts[] = {
	{ PISTOL, 0.35, 0.0, { 0.9, 1.9, 5.6, 6.4 }, 1, 24.0f, 0.10, 3.2, 0.0, 7.4, LRG_ACTION_JAM_STOVEPIPE,
	  { 0.98f, 1.62f, 0.85f }, { 0.60f, 1.54f, 0.0f }, 26.0f,
	  "A weak cartridge", "The slide comes back too slowly to throw the case out" },
	{ CUT_1911, 0.0, 0.0, { 0.9, 1.9, 5.4 }, 1, 12.0f, 0.12, 3.0, 0.0, 6.4, LRG_ACTION_JAM_NO_FIRE,
	  { 0.70f, 1.52f, 0.62f }, { 0.655f, 1.49f, 0.0f }, 24.0f,
	  "A dud", "The hammer falls, and nothing comes" },
	{ CUT_1911, 1.0, 0.0015, { 0.9 }, 0, 40.0f, 0.13, 3.0, 0.0, 7.6, LRG_ACTION_JAM_DOUBLE_FEED,
	  { 0.70f, 1.49f, 0.70f }, { 0.655f, 1.44f, 0.0f }, 26.0f,
	  "Sand in the chamber", "The case stays in, and the next one runs into it" },
	{ CUT_1911, 0.02, 0.0, { 0.9, 1.9, 11.6 }, 1, 12.0f, 0.12, 3.0, 0.0, 12.6, LRG_ACTION_JAM_SQUIB,
	  { 0.80f, 1.50f, 0.78f }, { 0.72f, 1.42f, 0.0f }, 27.0f,
	  "Hardly any powder", "The bullet is still in the barrel: nobody should fire now" },
	{ CUT_556, 1.0, 0.001, { 0.9, 13.0, 13.5, 14.0 }, 0, 40.0f, 0.13, 2.6, 5.0, 15.0, LRG_ACTION_JAM_FEED,
	  { 0.70f, 1.53f, 1.30f }, { 0.64f, 1.46f, 0.0f }, 31.0f,
	  "A gram of sand", "No hand gets this going again: it has to be taken apart" },
	{ RIFLE, 1.0, 0.0, { 0.0 }, 0, 1.0f, 0.0, 0.0, 0.0, 0.0, LRG_ACTION_JAM_NONE,
	  { 1.55f, 1.62f, 1.60f }, { 1.22f, 1.48f, 0.0f }, 39.0f,
	  "320 rounds without a pause", "The barrel gets hot, bends and wears, and the group opens" },
};

typedef struct
{
	LrgFirearmComponent *gun[N_GUNS];
	LrgShooterComponent *shooter;
	LrgEntity3D         *sam;
	LrgEntity3D         *post;
	gint                 part;
	gdouble              clock;                       /* s in the level when this part began */
	LrgActionJam         got[G_N_ELEMENTS (parts)];   /* the first jam of each part */
	guint                after[G_N_ELEMENTS (parts)]; /* shots after it */
	gfloat               apart;                       /* the furthest */
	guint                shots;                       /* of the hot rifle */
	guint                stops;                       /* its jams */
	gdouble              hits[2][GROUP][2];           /* m on the wall, to the right and up: cold, hot */
	guint                n_hits[2];
	gboolean             waits;                       /* a shot has not hit yet */
	guint                counts;                      /* the group that it is for, or 2 */
	gdouble              hottest;                     /* degrees C outside */
	gdouble              ends;                        /* s of film when the last shot was */
	guint                cooked;                      /* shots that nobody pulled the trigger for */
} Dirty;

static void
on_fired (LrgFirearmComponent *gun,
          gdouble              speed,
          gdouble              time,
          Dirty               *dirty)
{
	(void) speed;
	(void) time;
	if (dirty->part < 0 || gun != dirty->gun[parts[dirty->part].gun])
		return;
	if (dirty->got[dirty->part] != LRG_ACTION_JAM_NONE)
		dirty->after[dirty->part]++;
	if (parts[dirty->part].gun == RIFLE)
	{
		if (dirty->shots >= BURST)
			dirty->cooked++;
		dirty->counts = dirty->shots < GROUP ? 0u : dirty->shots >= BURST - GROUP && dirty->shots < BURST ? 1u : 2u;
		dirty->waits = TRUE;
		dirty->shots++;
	}
}

static void
on_jammed (LrgFirearmComponent *gun,
           LrgActionJam         jam,
           Dirty               *dirty)
{
	if (dirty->part < 0 || gun != dirty->gun[parts[dirty->part].gun])
		return;
	if (dirty->got[dirty->part] == LRG_ACTION_JAM_NONE)
		dirty->got[dirty->part] = jam;
	if (parts[dirty->part].gun == RIFLE)
		dirty->stops++;
}

/* the first thing that a shot hits is the wall; what flies off it is none of ours */
static void
on_hit (LrgAirGunComponent *muzzle,
        const LrgImpact    *blow,
        const gfloat       *at,
        const gfloat       *normal,
        guint               body,
        gdouble             time,
        Dirty              *dirty)
{
	(void) muzzle;
	(void) blow;
	(void) normal;
	(void) body;
	(void) time;
	if (!dirty->waits || at[0] < 20.0f)
		return;
	dirty->waits = FALSE;
	if (dirty->counts < 2u && dirty->n_hits[dirty->counts] < GROUP)
	{
		dirty->hits[dirty->counts][dirty->n_hits[dirty->counts]][0] = (gdouble) at[2];
		dirty->hits[dirty->counts][dirty->n_hits[dirty->counts]][1] = (gdouble) at[1];
		dirty->n_hits[dirty->counts]++;
	}
}

static LrgAirGunComponent *
find_muzzle (LrgEntity3D *entity)
{
	LrgComponent *found = lrg_entity3d_get_component (entity, LRG_TYPE_AIR_GUN_COMPONENT);
	guint         i;

	for (i = 0; found == NULL && i < lrg_entity3d_get_n_children (entity); i++)
		found = (LrgComponent *) find_muzzle (lrg_entity3d_get_child (entity, i));
	return (LrgAirGunComponent *) found;
}

static void
open_dirty (ExampleDrive *drive)
{
	Dirty *dirty = (Dirty *) drive->own;
	guint  i;

	for (i = 0; i < N_GUNS; i++)
	{
		LrgEntity3D *entity = lrg_world3d_find_by_name (drive->world, names[i]);

		dirty->gun[i] = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_FIREARM_COMPONENT));
		g_object_set (dirty->gun[i], "hands", FALSE, NULL);
		g_signal_connect (dirty->gun[i], "fired", G_CALLBACK (on_fired), dirty);
		g_signal_connect (dirty->gun[i], "jammed", G_CALLBACK (on_jammed), dirty);
		if (i == RIFLE)
			g_signal_connect (find_muzzle (entity), "hit", G_CALLBACK (on_hit), dirty);
	}
	dirty->sam = lrg_world3d_find_by_name (drive->world, "Sam");
	dirty->shooter = LRG_SHOOTER_COMPONENT (lrg_entity3d_get_component (dirty->sam, LRG_TYPE_SHOOTER_COMPONENT));
	dirty->post = lrg_world3d_find_by_name (drive->world, "Post");
	dirty->part = -1;
}

/* the next gun: clean but for what this part is about, with its magazine full */
static void
begin_part (ExampleDrive *drive,
            Dirty        *dirty)
{
	const Part    *part = &parts[++dirty->part];
	LrgAction     *action = lrg_firearm_component_get_action (dirty->gun[part->gun]);
	LrgActionSpec  spec;
	LrgFirearmDirt dirt;
	gdouble        strengths[64];
	guint          i;

	for (i = 0; i < N_GUNS; i++)
	{
		lrg_firearm_component_set_trigger (dirty->gun[i], FALSE);
		lrg_entity3d_set_visible (lrg_component_get_entity (LRG_COMPONENT (dirty->gun[i])), i == part->gun);
	}
	lrg_entity3d_set_visible (dirty->sam, part->gun == PISTOL);
	lrg_entity3d_set_visible (dirty->post, part->gun != PISTOL);
	for (i = 0; i < G_N_ELEMENTS (strengths); i++)
		strengths[i] = 1.0;
	strengths[0] = part->weak;
	lrg_action_get_spec (action, &spec);
	lrg_action_load (action, strengths, MIN (spec.capacity, (guint) G_N_ELEMENTS (strengths)));
	lrg_firearm_dirt_init (&dirt);
	dirt.sand = part->sand;
	lrg_firearm_component_set_dirt (dirty->gun[part->gun], &dirt);
	/* the rifle changes its magazines itself */
	g_object_set (dirty->gun[part->gun], "hands", part->gun == RIFLE, NULL);
	drive->slow = 1.0f;
	drive->lapse = 1;
	dirty->clock = drive->clock;
}

/* ten shots, three hundred while time runs, and ten more */
static void
step_rifle (ExampleDrive *drive,
            Dirty        *dirty,
            gdouble       t)
{
	LrgFirearmComponent *gun = dirty->gun[RIFLE];
	LrgBarrelHeat        heat;
	const gboolean       fires = t > 1.0 && dirty->shots < BURST;

	/* a finger does six a second */
	lrg_firearm_component_set_trigger (gun, fires && fmod (t, 1.0 / 6.0) < 0.09);
	drive->lapse = dirty->shots >= GROUP && dirty->shots < BURST - GROUP ? 5u : 1u;
	lrg_firearm_component_get_heat (gun, &heat);
	dirty->hottest = MAX (dirty->hottest, heat.kelvin[LRG_BARREL_LAYERS - 1] - 273.15);
	if (dirty->shots < BURST)
		dirty->ends = drive->time;
	else
		/* nobody touches it any more */
		g_object_set (gun, "hands", FALSE, NULL);
}

static void
step_dirty (ExampleDrive *drive)
{
	Dirty               *dirty = (Dirty *) drive->own;
	const Part          *part;
	LrgFirearmComponent *gun;
	gboolean             pulled = FALSE, slowly = FALSE;
	gfloat               apart;
	gdouble              t;
	guint                i;

	if (dirty->part < 0 || (dirty->part + 1 < (gint) G_N_ELEMENTS (parts) && drive->clock - dirty->clock >= parts[dirty->part].until))
		begin_part (drive, dirty);
	part = &parts[dirty->part];
	gun = dirty->gun[part->gun];
	t = drive->clock - dirty->clock;
	if (part->gun == RIFLE)
	{
		step_rifle (drive, dirty, t);
		return;
	}
	for (i = 0; i < MOST_PULLS; i++)
	{
		const gdouble since = t - part->pulls[i];

		if (part->pulls[i] <= 0.0 || since < 0.0)
			continue;
		pulled = pulled || since < 0.25;
		slowly = slowly || (i == part->slowly && since < part->watch);
	}
	lrg_firearm_component_set_trigger (gun, pulled);
	drive->slow = slowly ? part->slow : 1.0f;
	if (part->strips > 0.0 && t >= part->strips && t < part->strips + 0.1)
		(void) lrg_firearm_component_clean (gun, 6.5);
	g_object_set (gun, "hands", t >= part->clears, NULL);
	g_object_get (gun, "apart", &apart, NULL);
	dirty->apart = MAX (dirty->apart, apart);
}

static void
look_dirty (ExampleDrive *drive,
            gfloat       *eye,
            gfloat       *target,
            gfloat       *fov)
{
	Dirty       *dirty = (Dirty *) drive->own;
	const Part  *part = &parts[MAX (dirty->part, 0)];
	gfloat       apart = 0.0f;
	guint        k;

	/* a step back for what lies beside it */
	g_object_get (dirty->gun[part->gun], "apart", &apart, NULL);
	for (k = 0; k < 3; k++)
	{
		target[k] = part->target[k];
		eye[k] = part->eye[k];
	}
	*fov = part->fov * (1.0f + 0.12f * apart);
}

/* the size of a group: the largest distance between two of its holes, cm at 100 m */
static gdouble
measure (const Dirty *dirty,
         guint        group)
{
	gdouble most = 0.0;
	guint   i, k;

	for (i = 0; i < dirty->n_hits[group]; i++)
		for (k = 0; k < i; k++)
			most = MAX (most, hypot (dirty->hits[group][i][0] - dirty->hits[group][k][0], dirty->hits[group][i][1] - dirty->hits[group][k][1]));
	return most * 100.0 * 100.0 / WALL;
}

static void
write_target (ExampleDrive *drive,
              Dirty        *dirty)
{
	const Color       paper = { 238, 234, 222, 255 }, ink = { 60, 58, 54, 255 }, white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	const Color       dots[2] = { { 40, 90, 190, 255 }, { 214, 60, 30, 255 } };
	const gfloat      at[2] = { 1620.0f, 300.0f }, scale = 12.0f;      /* pixels for a cm at 100 m */
	gdouble           middle[2] = { 0.0, 0.0 };
	LrgBarrelHeat     heat;
	g_autofree gchar *hot = NULL;
	g_autofree gchar *count = NULL;
	guint             g, i, k;

	for (i = 0; i < dirty->n_hits[0]; i++)
		for (k = 0; k < 2u; k++)
			middle[k] += dirty->hits[0][i][k] / dirty->n_hits[0];
	example_drive_panel (drive, 1370.0f, 50.0f, 500.0f, 660.0f);
	DrawRectangle (1420, 100, 400, 400, paper);
	for (i = 1; i <= 3u; i++)
		DrawCircleLines ((gint) at[0], (gint) at[1], 5.0f * i * scale, ink);
	for (g = 0; g < 2u; g++)
		for (i = 0; i < dirty->n_hits[g]; i++)
			DrawCircleV ((Vector2) { at[0] + scale * (gfloat) ((dirty->hits[g][i][0] - middle[0]) * 1e4 / WALL),
			                         at[1] - scale * (gfloat) ((dirty->hits[g][i][1] - middle[1]) * 1e4 / WALL) }, 5.0f, dots[g]);
	example_drive_write (drive, FALSE, 1420.0f, 510.0f, white, "at 100 m, rings of 5 cm");
	for (g = 0; g < 2u; g++)
	{
		g_autofree gchar *text = dirty->n_hits[g] < GROUP ? g_strdup_printf ("%s %s", g == 0 ? "first" : "last", "ten: ...")
		                                                 : g_strdup_printf ("%s ten: %.0f cm", g == 0 ? "first" : "last", measure (dirty, g));

		DrawCircle (1430, 588 + 60 * (gint) g, 8.0f, dots[g]);
		example_drive_write (drive, FALSE, 1452.0f, 562.0f + 60.0f * g, white, text);
	}
	lrg_firearm_component_get_heat (dirty->gun[RIFLE], &heat);
	hot = g_strdup_printf ("barrel %.0f \302\260C", heat.kelvin[LRG_BARREL_LAYERS - 1] - 273.15);
	count = g_strdup_printf ("%u shots%s", dirty->shots, drive->lapse > 1u ? ", 5 times faster" : "");
	example_drive_panel (drive, 1370.0f, 896.0f, 500.0f, 130.0f);
	example_drive_write (drive, FALSE, 1400.0f, 910.0f, amber, hot);
	example_drive_write (drive, FALSE, 1400.0f, 962.0f, white, count);
}

static const gchar *
name_jam (LrgActionJam jam)
{
	switch (jam)
	{
	case LRG_ACTION_JAM_NO_FIRE:     return "it did not fire";
	case LRG_ACTION_JAM_SQUIB:       return "bullet in the barrel";
	case LRG_ACTION_JAM_STOVEPIPE:   return "stovepipe";
	case LRG_ACTION_JAM_FEED:        return "failure to feed";
	case LRG_ACTION_JAM_DOUBLE_FEED: return "double feed";
	case LRG_ACTION_JAM_STUCK_CASE:  return "stuck case";
	case LRG_ACTION_JAM_NOT_CLOSED:  return "not closed";
	case LRG_ACTION_JAM_NONE:
	default:                         return "ready";
	}
}

static const gchar *
name_hand (LrgActionHand hand)
{
	switch (hand)
	{
	case LRG_ACTION_HAND_RACK:    return "rack it";
	case LRG_ACTION_HAND_TAP:     return "tap the magazine";
	case LRG_ACTION_HAND_PUSH:    return "push it shut";
	case LRG_ACTION_HAND_DROP:    return "magazine out";
	case LRG_ACTION_HAND_INSERT:  return "a full magazine";
	case LRG_ACTION_HAND_RELEASE: return "let the slide go";
	case LRG_ACTION_HAND_POUND:   return "pull hard";
	case LRG_ACTION_HAND_ROD:     return "a rod through the barrel";
	case LRG_ACTION_HAND_NONE:
	default:                      return "";
	}
}

static void
write_dirty (ExampleDrive *drive)
{
	Dirty            *dirty = (Dirty *) drive->own;
	const Part       *part = &parts[MAX (dirty->part, 0)];
	const Color       white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	LrgActionReading  now;
	g_autofree gchar *slower = NULL;
	gfloat            apart = 0.0f;

	if (drive->frame < 3)
		return;
	example_drive_panel (drive, 50.0f, 896.0f, 1240.0f, 130.0f);
	example_drive_write (drive, FALSE, 80.0f, 910.0f, amber, part->title);
	example_drive_write (drive, FALSE, 80.0f, 962.0f, white, part->gun == RIFLE && dirty->shots >= BURST ? "Nobody pulls the trigger now: the chamber sets the next ones off" : part->words);
	if (part->gun == RIFLE)
	{
		write_target (drive, dirty);
		return;
	}
	lrg_action_read (lrg_firearm_component_get_action (dirty->gun[part->gun]), &now);
	g_object_get (dirty->gun[part->gun], "apart", &apart, NULL);
	slower = drive->slow > 1.0f ? g_strdup_printf ("%.0f times slower", (gdouble) drive->slow) : NULL;
	example_drive_panel (drive, 1370.0f, 896.0f, 500.0f, 130.0f);
	example_drive_write (drive, FALSE, 1400.0f, 910.0f, amber, apart > 0.0f ? "in pieces" : now.hand != LRG_ACTION_HAND_NONE ? "what clears it" : name_jam (now.jam));
	example_drive_write (drive, FALSE, 1400.0f, 962.0f, white, apart > 0.0f ? "clean and oil it" : slower != NULL ? slower : name_hand (now.hand));
}

static gboolean
check_dirty (ExampleDrive *drive)
{
	const Dirty *dirty = (const Dirty *) drive->own;
	gboolean     good = TRUE;
	guint        i;

	for (i = 0; i + 1u < G_N_ELEMENTS (parts); i++)
	{
		g_print ("%s: %s, and %u shots after it\n", parts[i].title, name_jam (dirty->got[i]), dirty->after[i]);
		good = good && dirty->got[i] == parts[i].jam && (parts[i].pulls[1] <= 0.0 || dirty->after[i] > 0);
	}
	g_print ("%u shots without a pause: %.0f degrees, %u jams, %u went off by themselves, groups of %.1f and %.1f cm at 100 m, done at %.1f s\n", dirty->shots, dirty->hottest,
	         dirty->stops, dirty->cooked, measure (dirty, 0), measure (dirty, 1), dirty->ends);
	g_print ("taken apart: %.2f\n", (gdouble) dirty->apart);
	return good && dirty->apart > 0.99f && dirty->shots >= BURST && dirty->hottest > 450.0 && dirty->cooked > 0 && measure (dirty, 1) > 1.5 * measure (dirty, 0);
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"dirty-gun", "Five jams and what clears them, a rifle in pieces, and a barrel that gets hot.",
		"dirty-gun.rlevel", 103.0, sizeof (Dirty), open_dirty, step_dirty, look_dirty, write_dirty, check_dirty
	};

	return example_drive_main (argc, argv, &show);
}
