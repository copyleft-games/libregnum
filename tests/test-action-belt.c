/* test-action-belt.c - belts and bolts that wait at the back
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#include "lrg-physics-check.h"

static LrgAction *
make_from (const LrgActionSpec *parts,
           LrgCartridge        *cartridge)
{
	g_autoptr(GError) error = NULL;
	LrgAction        *self = lrg_action_new (parts, cartridge, &error);

	g_assert_no_error (error);
	return self;
}

static LrgFirearm *
find_gun (void)
{
	g_autoptr(GError) error = NULL;
	LrgFirearm       *gun = lrg_firearm_find ("machine-gun-762", &error);

	g_assert_no_error (error);
	return gun;
}

static LrgAction *
make (void)
{
	g_autoptr(LrgFirearm) gun = find_gun ();
	LrgActionSpec         parts;

	lrg_firearm_get_action (gun, &parts);
	g_assert_true (parts.open_bolt && parts.belt && parts.full_auto);
	return make_from (&parts, lrg_firearm_get_cartridge (gun));
}

typedef struct
{
	guint          fired, thrown, links, clicks, jams;
	gdouble        first, last;       /* s of the first shot and the last */
	LrgActionEvent all;
} Tally;

static void
run (LrgAction *self,
     gdouble    seconds,
     Tally     *tally)
{
	const guint n = (guint) (seconds / 2.5e-4 + 0.5);
	guint       i;

	for (i = 0; i < n; i++)
	{
		const LrgActionEvent events = lrg_action_step (self, 2.5e-4);

		if (events & LRG_ACTION_EVENT_FIRED)
		{
			if (tally->fired++ == 0u)
				tally->first = 2.5e-4 * i;
			tally->last = 2.5e-4 * i;
		}
		tally->thrown += (events & LRG_ACTION_EVENT_EJECTED) != 0;
		tally->links += (events & LRG_ACTION_EVENT_LINK) != 0;
		tally->clicks += (events & LRG_ACTION_EVENT_CLICK) != 0;
		tally->jams += (events & LRG_ACTION_EVENT_JAMMED) != 0;
		tally->all |= events;
	}
}

static LrgActionReading
look (LrgAction *self)
{
	LrgActionReading now;

	lrg_action_read (self, &now);
	return now;
}

static void
use_hand (LrgAction     *self,
          LrgActionHand  what,
          Tally         *tally)
{
	g_assert_true (lrg_action_do (self, what));
	run (self, 5.0, tally);
	g_assert_cmpint (look (self).hand, ==, LRG_ACTION_HAND_NONE);
}

/* what hands do until it is ready, and how often that was something */
static guint
put_right (LrgAction *self,
           guint      most,
           Tally     *tally)
{
	guint n = 0;

	while (lrg_action_get_remedy (self) != LRG_ACTION_HAND_NONE)
	{
		g_assert_cmpuint (n++, <, most);
		use_hand (self, lrg_action_get_remedy (self), tally);
	}
	return n;
}

/* The bolt waits at the back with an empty chamber; the finger lets it go and it fires. */
static void
test_open_bolt (void)
{
	static const LrgActionEvent order[] = {
		LRG_ACTION_EVENT_FED, LRG_ACTION_EVENT_CLOSED, LRG_ACTION_EVENT_FIRED, LRG_ACTION_EVENT_UNLOCKED, LRG_ACTION_EVENT_EXTRACTED, LRG_ACTION_EVENT_EJECTED,
		LRG_ACTION_EVENT_BACK, LRG_ACTION_EVENT_HELD_OPEN
	};
	g_autoptr(LrgAction) self = make ();
	LrgActionReading     now = look (self);
	Tally                tally = { 0 };
	guint                i, t, n = 0;

	/* closed on nothing: a finger does nothing */
	g_assert_cmpfloat (now.slide, ==, 0.0);
	lrg_action_set_trigger (self, TRUE);
	run (self, 0.2, &tally);
	lrg_action_set_trigger (self, FALSE);
	run (self, 0.1, &tally);
	g_assert_cmpint (tally.all, ==, 0);
	g_assert_cmpint (lrg_action_get_remedy (self), ==, LRG_ACTION_HAND_RACK);
	use_hand (self, LRG_ACTION_HAND_RACK, &tally);
	now = look (self);
	g_assert_true (now.held_open);
	g_assert_false (now.loaded);
	g_assert_cmpuint (now.left, ==, 100);
	g_assert_cmpfloat (now.slide, >, 0.1);
	g_assert_cmpfloat (now.belt, ==, 0.0);
	g_assert_cmpint (lrg_action_get_remedy (self), ==, LRG_ACTION_HAND_NONE);
	/* nothing to go off by itself, however hot it is */
	lrg_action_cook_off (self);
	run (self, 0.5, &tally);
	g_assert_cmpuint (tally.fired, ==, 0);
	/* a tap: one shot, and what happens in its order */
	lrg_action_set_trigger (self, TRUE);
	for (t = 0; t < 8000u && n < G_N_ELEMENTS (order); t++)
	{
		const LrgActionEvent events = lrg_action_step (self, 5e-5);

		if (events & LRG_ACTION_EVENT_FIRED)
			lrg_action_set_trigger (self, FALSE);
		for (i = 0; i < G_N_ELEMENTS (order); i++)
			if (events & order[i])
				g_assert_cmpuint (i, ==, n++);
	}
	g_assert_cmpuint (n, ==, G_N_ELEMENTS (order));
	now = look (self);
	g_assert_true (now.held_open);
	g_assert_cmpuint (now.left, ==, 99);
	g_assert_false (now.loaded || now.spent);
	/* and it can wait there for ever */
	memset (&tally, 0, sizeof tally);
	run (self, 1.0, &tally);
	g_assert_cmpint (tally.all, ==, 0);
}

/* 200 rounds without a jam, and as fast as such guns are. */
static void
test_burst (void)
{
	g_autoptr(LrgAction) self = make ();
	Tally                tally = { 0 };
	LrgInteriorShot      shot;
	gdouble              rate;
	guint                i;

	use_hand (self, LRG_ACTION_HAND_RACK, &tally);
	for (i = 0; i < 2u; i++)
	{
		LrgActionReading now;

		memset (&tally, 0, sizeof tally);
		lrg_action_set_trigger (self, TRUE);
		run (self, 12.0, &tally);
		lrg_action_set_trigger (self, FALSE);
		run (self, 0.2, &tally);
		g_assert_cmpuint (tally.jams, ==, 0);
		g_assert_cmpuint (tally.fired, ==, 100);
		g_assert_cmpuint (tally.thrown, ==, 100);
		/* the last link lies in the tray, and the bolt has closed on nothing */
		g_assert_cmpuint (tally.links, ==, 99);
		g_assert_cmpuint (tally.clicks, ==, 1);
		now = look (self);
		g_assert_cmpuint (now.left, ==, 0);
		g_assert_true (now.link);
		g_assert_cmpfloat (now.slide, ==, 0.0);
		rate = 60.0 * (tally.fired - 1u) / (tally.last - tally.first);
		g_test_message ("%.0f rounds a minute", rate);
		physics_check ("firearms", "rate of a machine gun in 7.62x51", "army manuals of such guns, 650 to 950 rounds a minute", "1/min", 750.0, rate, 100.0);
		/* a new belt, and the handle back */
		g_assert_cmpint (lrg_action_get_remedy (self), ==, LRG_ACTION_HAND_INSERT);
		g_assert_cmpuint (put_right (self, 2, &tally), ==, 2);
		g_assert_cmpuint (tally.links, ==, 100);
		now = look (self);
		g_assert_cmpuint (now.left, ==, 100);
		g_assert_true (now.held_open);
		g_assert_false (now.link);
	}
	g_assert_true (lrg_action_get_shot (self, &shot));
	physics_check ("firearms", "speed out of a machine gun in 7.62x51", "army manuals, ball out of 630 mm", "m/s", 840.0, shot.speed, 20.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/action-belt/open-bolt", test_open_bolt);
	g_test_add_func ("/action-belt/burst", test_burst);
	return g_test_run ();
}
