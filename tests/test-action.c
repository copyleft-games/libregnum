/* test-action.c - slides, bolts and drums, and what jams them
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
make (LrgActionKind    kind,
      LrgCartridgeKind round)
{
	g_autoptr(LrgCartridge) cartridge = NULL;
	g_autoptr(GError)       error = NULL;
	LrgCartridgeSpec        spec;
	LrgActionSpec           parts;
	LrgAction              *self;

	lrg_cartridge_spec_init (&spec, round);
	cartridge = lrg_cartridge_new (&spec, &error);
	g_assert_no_error (error);
	lrg_action_spec_init (&parts, kind);
	self = lrg_action_new (&parts, cartridge, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_action_get_cartridge (self) == cartridge);
	return self;
}

static LrgActionEvent
wait (LrgAction *self,
      gdouble    seconds)
{
	LrgActionEvent all = 0;
	guint          i;

	for (i = 0; i < (guint) (seconds / 1e-3 + 0.5); i++)
		all |= lrg_action_step (self, 1e-3);
	return all;
}

/* hands do that, and it settles */
static LrgActionEvent
use_hand (LrgAction     *self,
          LrgActionHand  what)
{
	LrgActionEvent all = 0;
	guint          i;

	g_assert_true (lrg_action_do (self, what));
	g_assert_false (lrg_action_do (self, what));
	for (i = 0; i < 10000u && !(all & LRG_ACTION_EVENT_HAND); i++)
		all |= lrg_action_step (self, 1e-3);
	g_assert_true (all & LRG_ACTION_EVENT_HAND);
	return all | wait (self, 0.2);
}

static LrgActionEvent
pull (LrgAction *self)
{
	LrgActionEvent all;

	lrg_action_set_trigger (self, TRUE);
	all = wait (self, 0.1);
	lrg_action_set_trigger (self, FALSE);
	return all | wait (self, 0.15);
}

static LrgActionReading
look (LrgAction *self)
{
	LrgActionReading now;

	lrg_action_read (self, &now);
	return now;
}

/* does what somebody would do who knows it, until it is ready */
static guint
put_right (LrgAction *self,
           guint      most)
{
	guint n = 0;

	while (lrg_action_get_remedy (self) != LRG_ACTION_HAND_NONE)
	{
		g_assert_cmpuint (n, <, most);
		use_hand (self, lrg_action_get_remedy (self));
		n++;
	}
	return n;
}

/* The pistol in .45: seven shots, in the right order each, and it stays open. */
static void
test_pistol (void)
{
	g_autoptr(LrgAction) self = make (LRG_ACTION_KIND_RECOIL, LRG_CARTRIDGE_KIND_45_ACP);
	LrgActionThrown      thrown;
	LrgInteriorShot      shot;
	LrgActionReading     now = look (self);
	gdouble              fastest = 0.0, locked_until = 0.0;
	guint                i, t, n = 0;
	static const LrgActionEvent order[] = {
		LRG_ACTION_EVENT_FIRED, LRG_ACTION_EVENT_UNLOCKED, LRG_ACTION_EVENT_EXTRACTED, LRG_ACTION_EVENT_EJECTED, LRG_ACTION_EVENT_BACK, LRG_ACTION_EVENT_FED,
		LRG_ACTION_EVENT_CLOSED
	};

	g_assert_false (lrg_action_get_shot (self, &shot));
	g_assert_false (lrg_action_get_thrown (self, &thrown));
	g_assert_false (now.loaded);
	g_assert_cmpuint (now.left, ==, 7);
	/* an empty chamber and a hammer that is down */
	g_assert_cmpint (pull (self) & LRG_ACTION_EVENT_FIRED, ==, 0);
	use_hand (self, LRG_ACTION_HAND_RACK);
	now = look (self);
	g_assert_true (now.loaded);
	g_assert_cmpuint (now.left, ==, 6);
	g_assert_cmpfloat (now.hammer, ==, 1.0);
	/* one shot, looked at closely */
	lrg_action_set_trigger (self, TRUE);
	for (t = 0; t < 4000 && n < G_N_ELEMENTS (order); t++)
	{
		const LrgActionEvent events = lrg_action_step (self, 5e-5);

		for (i = 0; i < G_N_ELEMENTS (order); i++)
			if (events & order[i])
				g_assert_cmpuint (i, ==, n++);
		now = look (self);
		fastest = MAX (fastest, now.speed);
		if (now.unlocked < 0.1)
			locked_until = MAX (locked_until, now.barrel);
	}
	g_assert_cmpuint (n, ==, G_N_ELEMENTS (order));
	g_test_message ("slide at %.1f m/s, the barrel goes %.1f mm along before it tilts", fastest, locked_until * 1e3);
	/* 20 to 25 feet a second are measured */
	physics_check ("firearms", "slide of a pistol in .45", "high speed films, 20 to 25 ft/s", "m/s", 6.8, fastest, 0.9);
	g_assert_cmpfloat (locked_until, >, 0.0015);
	g_assert_true (lrg_action_get_shot (self, &shot));
	g_assert_cmpfloat_with_epsilon (shot.speed, 255.0, 4.0);
	g_assert_true (lrg_action_get_thrown (self, &thrown));
	g_assert_false (thrown.live);
	g_assert_cmpfloat (thrown.speed, >, 2.0);
	g_assert_cmpfloat (thrown.hot, >, 330.0);
	/* a finger that stays does not fire again */
	g_assert_cmpint (wait (self, 0.3) & LRG_ACTION_EVENT_FIRED, ==, 0);
	lrg_action_set_trigger (self, FALSE);
	wait (self, 0.1);
	for (i = 0; i < 6u; i++)
	{
		const LrgActionEvent events = pull (self);

		g_assert_true (events & LRG_ACTION_EVENT_FIRED);
		g_assert_cmpint ((events & LRG_ACTION_EVENT_HELD_OPEN) != 0, ==, i == 5u);
	}
	now = look (self);
	g_assert_true (now.held_open);
	g_assert_cmpfloat (now.slide, >, 0.04);
	g_assert_cmpuint (put_right (self, 3), ==, 3);
	g_assert_true (look (self).loaded);
}

/* What is wrong follows from what is done to it, and hands put it right. */
static void
test_jams (void)
{
	static const struct { LrgActionKind kind; LrgCartridgeKind round; gdouble strength; gdouble sticks; LrgActionJam jam; } cases[] = {
		{ LRG_ACTION_KIND_RECOIL, LRG_CARTRIDGE_KIND_45_ACP, 0.35, 25.0, LRG_ACTION_JAM_STOVEPIPE },
		{ LRG_ACTION_KIND_RECOIL, LRG_CARTRIDGE_KIND_45_ACP, 0.0, 25.0, LRG_ACTION_JAM_NO_FIRE },
		{ LRG_ACTION_KIND_RECOIL, LRG_CARTRIDGE_KIND_45_ACP, 0.02, 25.0, LRG_ACTION_JAM_SQUIB },
		{ LRG_ACTION_KIND_GAS, LRG_CARTRIDGE_KIND_5_56X45, 1.0, 400.0, LRG_ACTION_JAM_DOUBLE_FEED },
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgAction) self = make (cases[i].kind, cases[i].round);
		const gdouble        strengths[] = { cases[i].strength, 1.0, 1.0, 1.0 };
		LrgActionState       state;
		LrgActionEvent       events;
		guint                n;

		lrg_action_state_init (&state);
		lrg_action_load (self, strengths, 4);
		lrg_action_set_state (self, &state);
		use_hand (self, LRG_ACTION_HAND_RACK);
		state.sticks = cases[i].sticks;
		lrg_action_set_state (self, &state);
		events = pull (self);
		g_assert_true (events & LRG_ACTION_EVENT_JAMMED);
		g_assert_cmpint (look (self).jam, ==, cases[i].jam);
		/* and it does not fire like that */
		g_assert_cmpint (pull (self) & LRG_ACTION_EVENT_FIRED, ==, 0);
		n = put_right (self, 8);
		g_test_message ("jam %u: %u things to do", (guint) cases[i].jam, n);
		g_assert_cmpint (look (self).jam, ==, LRG_ACTION_JAM_NONE);
		lrg_action_set_state (self, NULL);
		g_assert_true (pull (self) & LRG_ACTION_EVENT_FIRED);
	}
}

/* Dirt first makes it slow, then it does not close any more; a bent magazine is late; a
 * tired spring does the same as dirt; soft primers are struck by a hammer that is braked. */
static void
test_wear (void)
{
	g_autoptr(LrgAction) self = make (LRG_ACTION_KIND_GAS, LRG_CARTRIDGE_KIND_5_56X45);
	LrgActionState       state;

	lrg_action_state_init (&state);
	use_hand (self, LRG_ACTION_HAND_RACK);
	g_assert_true (look (self).loaded);
	state.drag = 60.0;
	lrg_action_set_state (self, &state);
	g_assert_true (pull (self) & LRG_ACTION_EVENT_FIRED);
	g_assert_cmpint (look (self).jam, !=, LRG_ACTION_JAM_NONE);
	/* clean again */
	lrg_action_set_state (self, NULL);
	put_right (self, 4);
	g_assert_true (pull (self) & LRG_ACTION_EVENT_FIRED);
	g_assert_true (look (self).loaded);
	lrg_action_state_init (&state);
	state.primer = 1.0;
	state.drag = 100.0;
	lrg_action_set_state (self, &state);
	g_assert_true (pull (self) & LRG_ACTION_EVENT_CLICK);
	g_assert_cmpint (look (self).jam, ==, LRG_ACTION_JAM_NO_FIRE);
}

/* A chamber that is too hot fires what is in it, with no finger, and nothing when it is empty. */
static void
test_cook_off (void)
{
	g_autoptr(LrgAction) self = make (LRG_ACTION_KIND_RECOIL, LRG_CARTRIDGE_KIND_45_ACP);

	lrg_action_cook_off (self);
	g_assert_cmpint (wait (self, 0.2) & LRG_ACTION_EVENT_FIRED, ==, 0);
	use_hand (self, LRG_ACTION_HAND_RACK);
	g_assert_cmpint (wait (self, 0.2) & LRG_ACTION_EVENT_FIRED, ==, 0);
	lrg_action_cook_off (self);
	g_assert_true (wait (self, 0.2) & LRG_ACTION_EVENT_FIRED);
	/* once, and the next one lies ready */
	g_assert_cmpint (wait (self, 0.2) & LRG_ACTION_EVENT_FIRED, ==, 0);
	g_assert_true (look (self).loaded);
}

/* Bolt and pump wait for a hand, the drum for a finger. */
static void
test_by_hand (void)
{
	static const struct { LrgActionKind kind; LrgCartridgeKind round; guint n; } guns[] = {
		{ LRG_ACTION_KIND_BOLT, LRG_CARTRIDGE_KIND_7_62X51, 5 }, { LRG_ACTION_KIND_PUMP, LRG_CARTRIDGE_KIND_12_GAUGE, 6 }
	};
	guint i, k;

	for (i = 0; i < G_N_ELEMENTS (guns); i++)
	{
		g_autoptr(LrgAction) self = make (guns[i].kind, guns[i].round);

		for (k = 0; k < guns[i].n; k++)
		{
			use_hand (self, LRG_ACTION_HAND_RACK);
			g_assert_true (look (self).loaded);
			g_assert_true (pull (self) & LRG_ACTION_EVENT_FIRED);
			g_assert_true (look (self).spent);
			g_assert_cmpint (pull (self) & LRG_ACTION_EVENT_FIRED, ==, 0);
		}
		g_assert_cmpuint (look (self).left, ==, 0);
	}
	{
		g_autoptr(LrgAction) drum = make (LRG_ACTION_KIND_REVOLVER, LRG_CARTRIDGE_KIND_357_MAGNUM);
		const gdouble        strengths[] = { 1.0, 0.0, 1.0, 1.0, 1.0, 1.0 };

		lrg_action_load (drum, strengths, 6);
		/* a dud costs one more pull and nothing else */
		for (k = 0; k < 6u; k++)
			g_assert_cmpint ((pull (drum) & LRG_ACTION_EVENT_FIRED) != 0, ==, k != 1u);
		g_assert_cmpfloat_with_epsilon (look (drum).drum, 1.0, 1e-9);
	}
}

/* An automatic one goes on, at the rate that its parts give it. */
static void
test_automatic (void)
{
	g_autoptr(LrgAction) self = make (LRG_ACTION_KIND_BLOWBACK, LRG_CARTRIDGE_KIND_9X19);
	guint                shots = 0, t;

	use_hand (self, LRG_ACTION_HAND_RACK);
	lrg_action_set_trigger (self, TRUE);
	for (t = 0; t < 1000; t++)
		shots += (lrg_action_step (self, 1e-3) & LRG_ACTION_EVENT_FIRED) != 0;
	g_test_message ("%u shots in the first second", shots);
	g_assert_cmpuint (shots, >, 8);
	g_assert_cmpuint (shots, <=, 24);
}

/* The size of the steps changes nothing, a saved one goes on as if nothing had been, and what
 * is damaged is refused whole. */
static void
test_state (void)
{
	g_autoptr(LrgAction)      a = make (LRG_ACTION_KIND_RECOIL, LRG_CARTRIDGE_KIND_45_ACP);
	g_autoptr(LrgAction)      b = make (LRG_ACTION_KIND_RECOIL, LRG_CARTRIDGE_KIND_45_ACP);
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) from = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;
	guint                     i;

	use_hand (a, LRG_ACTION_HAND_RACK);
	lrg_action_set_trigger (a, TRUE);
	for (i = 0; i < 6u; i++)
		lrg_action_step (a, 0.01);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (a), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	from = lrg_state_buffer_new_from_bytes (bytes);
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), from, &error));
	g_assert_no_error (error);
	for (i = 0; i < 100u; i++)
	{
		LrgActionReading one, other;

		if (i == 20u)
		{
			lrg_action_set_trigger (a, FALSE);
			lrg_action_set_trigger (b, FALSE);
		}
		g_assert_cmpint (lrg_action_step (a, 1.0 / 240.0), ==, lrg_action_step (b, 1.0 / 240.0));
		lrg_action_read (a, &one);
		lrg_action_read (b, &other);
		g_assert_cmpfloat (one.slide, ==, other.slide);
		g_assert_cmpuint (one.left, ==, other.left);
	}
	/* cut off at every place */
	for (i = 0; i < g_bytes_get_size (bytes); i += 7u)
	{
		g_autoptr(GBytes)         part = g_bytes_new_from_bytes (bytes, 0, i);
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_bytes (part);

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (b), cut, NULL));
	}
}

static void
test_specs (void)
{
	g_autoptr(GError) error = NULL;
	LrgActionSpec     spec;
	guint             i;

	for (i = 0; i <= (guint) LRG_ACTION_KIND_REVOLVER; i++)
	{
		g_autoptr(LrgAction) self = make ((LrgActionKind) i, LRG_CARTRIDGE_KIND_9X19);
		LrgActionSpec        back;

		lrg_action_spec_init (&spec, (LrgActionKind) i);
		g_assert_true (lrg_action_spec_check (&spec, NULL));
		lrg_action_get_spec (self, &back);
		g_assert_cmpfloat (back.travel, ==, spec.travel);
	}
#define WRONG(change) \
	lrg_action_spec_init (&spec, LRG_ACTION_KIND_GAS); \
	change; \
	g_assert_false (lrg_action_spec_check (&spec, &error)); \
	g_assert_error (error, LRG_FIREARM_ERROR, LRG_FIREARM_ERROR_SPEC); \
	g_clear_error (&error)
	WRONG (spec.capacity = 0);
	WRONG (spec.moving = NAN);
	WRONG (spec.travel = 0.05);
	WRONG (spec.port = 0.0);
	WRONG (spec.preload = 0.0);
	WRONG (spec.kind = (LrgActionKind) 99);
#undef WRONG
	g_assert_cmpuint (LRG_TYPE_ACTION_KIND, !=, LRG_TYPE_ACTION_JAM);
	g_assert_cmpuint (LRG_TYPE_ACTION_HAND, !=, LRG_TYPE_ACTION_EVENT);
}

/* Cartridges differ a little; one seed gives the same ones, and a saved action goes on with
 * those that would have come. */
static void
test_varies (void)
{
	g_autoptr(LrgAction) one = NULL, other = NULL, third = NULL;
	LrgAction           *all[3];
	LrgCartridgeSpec     round;
	LrgActionSpec        parts;
	g_autoptr(LrgCartridge) cartridge = NULL;
	gdouble              speeds[3][40];
	gdouble              mean = 0.0, squares = 0.0;
	guint                i, k;

	lrg_cartridge_spec_init (&round, LRG_CARTRIDGE_KIND_45_ACP);
	cartridge = lrg_cartridge_new (&round, NULL);
	lrg_action_spec_init (&parts, LRG_ACTION_KIND_RECOIL);
	parts.capacity = 40;
	for (k = 0; k < 3u; k++)
	{
		all[k] = lrg_action_new (&parts, cartridge, NULL);
		lrg_action_set_seed (all[k], k < 2u ? 5u : 6u);
		lrg_action_load (all[k], NULL, 40);
		(void) lrg_action_do (all[k], LRG_ACTION_HAND_RACK);
		for (i = 0; i < 4u; i++)
			(void) lrg_action_step (all[k], 0.5);
		for (i = 0; i < 40u; i++)
		{
			LrgInteriorShot shot;

			lrg_action_set_trigger (all[k], TRUE);
			(void) lrg_action_step (all[k], 0.2);
			lrg_action_set_trigger (all[k], FALSE);
			(void) lrg_action_step (all[k], 0.2);
			g_assert_true (lrg_action_get_shot (all[k], &shot));
			speeds[k][i] = shot.speed;
		}
	}
	one = all[0];
	other = all[1];
	third = all[2];
	g_assert_cmpmem (speeds[0], sizeof speeds[0], speeds[1], sizeof speeds[1]);
	g_assert_cmpfloat (speeds[0][3], !=, speeds[2][3]);
	for (i = 0; i < 40u; i++)
	{
		mean += speeds[0][i] / 40.0;
		squares += speeds[0][i] * speeds[0][i] / 40.0;
	}
	g_test_message ("%.1f m/s, standard deviation %.2f", mean, sqrt (squares - mean * mean));
	g_assert_cmpfloat (sqrt (squares - mean * mean), >, 1.0);
	g_assert_cmpfloat (sqrt (squares - mean * mean), <, 7.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/action/specs", test_specs);
	g_test_add_func ("/action/pistol", test_pistol);
	g_test_add_func ("/action/jams", test_jams);
	g_test_add_func ("/action/wear", test_wear);
	g_test_add_func ("/action/cook-off", test_cook_off);
	g_test_add_func ("/action/by-hand", test_by_hand);
	g_test_add_func ("/action/automatic", test_automatic);
	g_test_add_func ("/action/state", test_state);
	g_test_add_func ("/action/varies", test_varies);
	return g_test_run ();
}
