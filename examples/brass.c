/* brass.c - seven guns at work, in slow motion and cut open
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Nothing in here is an animation. Powder burns, its pressure pushes slides, bolts and
 * barrels against their springs, and the models stand where those masses are. The film only
 * pulls triggers, puts one gun after the other on the post or in somebody's hands, and
 * lets time go slower.
 */

#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>

#include "lrg-example-drive.h"

/* the guns by their names in brass.rlevel; the first ones are held, the others on the post */
enum { PISTOL, BOLT, PUMP, CUT_1911, CUT_9, CUT_357, CUT_556, WHOLE_50, N_GUNS };

static const gchar *const names[N_GUNS] = { "Pistol", "Bolt", "Pump", "Cut1911", "Cut9", "Cut357", "Cut556", "Whole50" };

/* what of it can be seen in one part of the film */
typedef struct
{
	guint        gun;
	gdouble      seconds;           /* of film */
	gfloat       slow;              /* how much slower the slow shots are; 1 for none */
	gdouble      watch;             /* s in the level that it is slow after the trigger */
	gdouble      every;             /* s in the level from one pull to the next */
	guint        pulls;
	gfloat       eye[3];
	gfloat       target[3];
	gfloat       fov;
	const gchar *title;
	const gchar *words;
} Part;

static const Part parts[] = {
	{ PISTOL, 5.5, 1.0f, 0.0, 0.9, 3, { 1.45f, 1.62f, 1.55f }, { 0.42f, 1.47f, 0.0f }, 34.0f,
	  "1911 pattern, .45 ACP", "Three shots at the speed they have" },
	{ PISTOL, 8.0, 24.0f, 0.11, 0.8, 1, { 0.95f, 1.60f, 0.95f }, { 0.62f, 1.54f, 0.0f }, 24.0f,
	  "1911 pattern, .45 ACP", "Slide, brass and wrists" },
	{ CUT_1911, 10.0, 50.0f, 0.13, 0.9, 1, { 0.70f, 1.52f, 0.62f }, { 0.655f, 1.50f, 0.0f }, 24.0f,
	  "The same, cut open", "Barrel and slide go back together, then the link pulls the barrel down" },
	{ PISTOL, 7.5, 1.0f, 0.0, 0.45, 3, { 1.35f, 1.42f, 1.65f }, { 0.36f, 1.34f, 0.0f }, 36.0f,
	  "1911 pattern, .45 ACP", "After the seventh the slide stays back" },
	{ CUT_9, 7.5, 40.0f, 0.10, 0.9, 1, { 0.70f, 1.52f, 0.62f }, { 0.655f, 1.50f, 0.0f }, 24.0f,
	  "Striker-fired pistol, 9 mm", "The same idea with a cam instead of a link" },
	{ CUT_357, 7.5, 6.0f, 0.55, 1.2, 2, { 0.72f, 1.54f, 0.68f }, { 0.665f, 1.515f, 0.0f }, 24.0f,
	  "Revolver, .357 Magnum", "The finger turns the drum and cocks the hammer" },
	{ CUT_556, 8.0, 40.0f, 0.13, 0.8, 1, { 0.70f, 1.56f, 1.12f }, { 0.62f, 1.53f, 0.0f }, 28.0f,
	  "Self-loading rifle, 5.56", "Gas from the barrel drives the bolt; the bolt turns first" },
	{ BOLT, 8.0, 1.0f, 0.0, 3.0, 2, { 1.40f, 1.66f, 1.40f }, { 0.40f, 1.50f, 0.0f }, 34.0f,
	  "Bolt-action rifle, .308", "Here a hand does the work" },
	{ PUMP, 8.0, 1.0f, 0.0, 1.6, 4, { 1.70f, 1.62f, 1.45f }, { 0.50f, 1.47f, 0.0f }, 36.0f,
	  "Pump shotgun, 12 gauge", "And here both" },
	{ WHOLE_50, 9.0, 30.0f, 0.22, 1.0, 1, { 0.95f, 1.62f, 2.30f }, { 0.78f, 1.46f, 0.0f }, 36.0f,
	  "Rifle, .50", "The whole barrel goes back" },
	{ PISTOL, 7.0, 1.0f, 0.0, 0.4, 7, { 0.95f, 0.16f, 1.75f }, { -0.15f, 0.06f, 0.75f }, 38.0f,
	  "Brass", "Each case falls, rings and rolls by its own weight" },
};

typedef struct
{
	LrgFirearmComponent *gun[N_GUNS];
	LrgShooterComponent *shooter;
	LrgEntity3D         *sam;
	LrgEntity3D         *post;
	gint                 part;
	gdouble              began;             /* s of film */
	gdouble              clock;             /* s in the level when this part began */
	guint                shots[N_GUNS];
	guint                cases;
	guint                jams;
	gboolean             held_open;         /* the pistol, once */
	gdouble              back[N_GUNS];      /* the furthest that its slide or bolt was, 0 to 1 */
} Brass;

static guint
which_gun (Brass               *brass,
           LrgFirearmComponent *gun)
{
	guint i;

	for (i = 0; i < N_GUNS - 1 && brass->gun[i] != gun; i++)
		;
	return i;
}

static void
on_fired (LrgFirearmComponent *gun,
          gdouble              speed,
          gdouble              time,
          Brass               *brass)
{
	(void) speed;
	(void) time;
	brass->shots[which_gun (brass, gun)]++;
}

static void
on_thrown (LrgFirearmComponent *gun,
           gboolean             live,
           gdouble              speed,
           Brass               *brass)
{
	(void) gun;
	(void) speed;
	if (!live)
		brass->cases++;
}

static void
on_jammed (LrgFirearmComponent *gun,
           LrgActionJam         jam,
           Brass               *brass)
{
	g_printerr ("%s: jam %d\n", names[which_gun (brass, gun)], (gint) jam);
	brass->jams++;
}

static void
open_brass (ExampleDrive *drive)
{
	Brass *brass = (Brass *) drive->own;
	guint  i;

	for (i = 0; i < N_GUNS; i++)
	{
		LrgEntity3D *entity = lrg_world3d_find_by_name (drive->world, names[i]);

		brass->gun[i] = LRG_FIREARM_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_FIREARM_COMPONENT));
		g_signal_connect (brass->gun[i], "fired", G_CALLBACK (on_fired), brass);
		g_signal_connect (brass->gun[i], "thrown", G_CALLBACK (on_thrown), brass);
		g_signal_connect (brass->gun[i], "jammed", G_CALLBACK (on_jammed), brass);
	}
	brass->sam = lrg_world3d_find_by_name (drive->world, "Sam");
	brass->shooter = LRG_SHOOTER_COMPONENT (lrg_entity3d_get_component (brass->sam, LRG_TYPE_SHOOTER_COMPONENT));
	brass->post = lrg_world3d_find_by_name (drive->world, "Post");
	brass->part = -1;
}

/* the next gun: the others are out of the way, and time goes as ever */
static void
begin_part (ExampleDrive *drive,
            Brass        *brass)
{
	const Part *part = &parts[++brass->part];
	guint       i;

	for (i = 0; i < N_GUNS; i++)
	{
		lrg_firearm_component_set_trigger (brass->gun[i], FALSE);
		lrg_entity3d_set_visible (lrg_component_get_entity (LRG_COMPONENT (brass->gun[i])), i == part->gun);
	}
	lrg_entity3d_set_visible (brass->sam, part->gun < CUT_1911);
	if (brass->post != NULL)
		lrg_entity3d_set_visible (brass->post, part->gun >= CUT_1911);
	if (part->gun < CUT_1911)
		g_object_set (brass->shooter, "gun", names[part->gun], NULL);
	drive->slow = 1.0f;
	brass->began = drive->time;
	brass->clock = drive->clock;
}

static void
step_brass (ExampleDrive *drive)
{
	Brass           *brass = (Brass *) drive->own;
	const Part      *part;
	LrgActionReading now;
	gdouble          t, since;
	guint            pull;

	if (brass->part < 0 || (drive->time - brass->began >= parts[brass->part].seconds - 1e-6 && brass->part + 1 < (gint) G_N_ELEMENTS (parts)))
		begin_part (drive, brass);
	part = &parts[brass->part];
	/* a second to look, then the first pull */
	t = drive->clock - brass->clock - 1.0;
	pull = t >= 0.0 ? (guint) (t / part->every) : G_MAXUINT;
	since = t >= 0.0 ? t - part->every * pull : 0.0;
	lrg_firearm_component_set_trigger (brass->gun[part->gun], pull < part->pulls && since < 0.6 * part->every);
	drive->slow = pull < part->pulls && since < part->watch ? part->slow : 1.0f;
	lrg_action_read (lrg_firearm_component_get_action (brass->gun[part->gun]), &now);
	brass->back[part->gun] = MAX (brass->back[part->gun], now.slide);
	if (part->gun == PISTOL && now.held_open)
		brass->held_open = TRUE;
}

static void
look_brass (ExampleDrive *drive,
            gfloat       *eye,
            gfloat       *target,
            gfloat       *fov)
{
	Brass       *brass = (Brass *) drive->own;
	const Part  *part = &parts[MAX (brass->part, 0)];
	/* a little nearer all the time */
	const gfloat on = (gfloat) ((drive->time - brass->began) / part->seconds);
	guint        k;

	for (k = 0; k < 3; k++)
	{
		target[k] = part->target[k];
		eye[k] = part->eye[k] - 0.07f * on * (part->eye[k] - part->target[k]);
	}
	*fov = part->fov;
}

static void
write_brass (ExampleDrive *drive)
{
	Brass            *brass = (Brass *) drive->own;
	const Part       *part = &parts[MAX (brass->part, 0)];
	const Color       white = { 236, 238, 240, 255 }, amber = { 246, 176, 66, 255 };
	LrgActionReading  now;
	g_autofree gchar *slower = NULL;

	if (drive->frame < 3)
		return;
	example_drive_panel (drive, 50.0f, 896.0f, 1180.0f, 130.0f);
	example_drive_write (drive, FALSE, 80.0f, 910.0f, amber, part->title);
	example_drive_write (drive, FALSE, 80.0f, 962.0f, white, part->words);
	if (drive->slow <= 1.0f)
		return;
	lrg_action_read (lrg_firearm_component_get_action (brass->gun[part->gun]), &now);
	slower = g_strdup_printf ("%.0f times slower", (gdouble) drive->slow);
	example_drive_panel (drive, 1420.0f, 896.0f, 450.0f, 130.0f);
	example_drive_write (drive, FALSE, 1450.0f, 910.0f, amber, slower);
	{
		const gdouble     t = drive->clock - brass->clock - 1.0;
		g_autofree gchar *since = g_strdup_printf ("%.1f ms", 1e3 * (t - part->every * floor (t / part->every)));

		example_drive_write (drive, FALSE, 1450.0f, 962.0f, white, since);
	}
}

static gboolean
check_brass (ExampleDrive *drive)
{
	const Brass *brass = (const Brass *) drive->own;
	gboolean     good = brass->jams == 0 && brass->held_open;
	guint        i;

	for (i = 0; i < N_GUNS; i++)
	{
		g_print ("%s: %u shots\n", names[i], brass->shots[i]);
		good = good && brass->shots[i] > 0;
	}
	g_print ("%u cases, %u jams, the pistol was held open: %s\n", brass->cases, brass->jams, brass->held_open ? "yes" : "no");
	return good && brass->cases >= 20;
}

int
main (int   argc,
      char *argv[])
{
	static const ExampleDriveShow show = {
		"brass", "Seven guns at work: slides, bolts, drums and brass, in slow motion and cut open.",
		"brass.rlevel", 86.0, sizeof (Brass), open_brass, step_brass, look_brass, write_brass, check_brass
	};

	return example_drive_main (argc, argv, &show);
}
