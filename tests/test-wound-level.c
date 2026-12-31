/* test-wound-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Somebody in a level: switched on and off, hit by a gun, with all blood counted, saved
 * in the middle, and forty of them.
 */

#include <time.h>

#include <raylib.h>

#include "wound-street.h"

static void
test_off (void)
{
	Street street;

	open_street (&street, 1, FALSE);
	g_assert_cmpuint (shoot (&street, 0), ==, 0);
	let_go_on (&street, 0.5, 1.0 / 60.0);
	g_assert_cmpuint (street.hits, ==, 0);
	g_assert_cmpfloat (lrg_bleeding_get_loss (lrg_wound_component_get_bleeding (street.who[0])), ==, 0.0);
	g_assert_cmpuint (lrg_wound_level_component_get_n_floors (street.rules), ==, 0);
	/* one person may be switched on alone */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (lrg_component_get_entity (LRG_COMPONENT (street.who[0])))), "wounds", LRG_SUBSTANCE_SWITCH_ON);
	g_assert_cmpuint (shoot (&street, 0), ==, 1);
	let_go_on (&street, 0.5, 1.0 / 60.0);
	g_assert_nonnull (lrg_wound_component_get_anatomy (street.who[0]));
	g_assert_cmpuint (lrg_outfit_get_n (lrg_wound_component_get_outfit (street.who[0])), ==, 1);
	g_assert_nonnull (lrg_wound_component_get_settings (street.who[0]));
	g_assert_nonnull (lrg_wound_level_component_get_settings (street.rules));
	g_assert_null (lrg_wound_level_component_get_floor (street.rules, 0));
	{
		g_autoptr(LrgOutfit) nothing = lrg_outfit_new ();

		lrg_wound_component_set_outfit (street.who[0], nothing);
		g_assert_cmpuint (lrg_outfit_get_n (lrg_wound_component_get_outfit (street.who[0])), ==, 0);
	}
	/* wounds without bleeding */
	g_assert_cmpfloat (lrg_bleeding_get_loss (lrg_wound_component_get_bleeding (street.who[0])), ==, 0.0);
	close_street (&street);
}

static void
test_ledger (void)
{
	Street street;

	open_street (&street, 1, TRUE);
	g_assert_cmpuint (shoot (&street, 0), ==, 1);
	g_assert_cmpuint (street.hits, ==, 1);
	let_go_on (&street, 2.0, 1.0 / 60.0);
	check_ledger (&street);
	let_go_on (&street, 60.0, 0.1);
	check_ledger (&street);
	g_assert_cmpuint (street.landed, >, 10);
	let_go_on (&street, 200.0, 0.5);
	check_ledger (&street);
	{
		LrgWoundLedger l;

		lrg_wound_component_get_ledger (street.who[0], &l);
		g_assert_cmpfloat (l.clothes, >, 1e-3);
		g_assert_cmpfloat (l.floor, >, 1e-3);
	}
	close_street (&street);
}

/* A blow in a level: off with the wounds, told as a hit, and all blood is accounted for. */
static void
test_blow (void)
{
	Street           street;
	LrgBleedingFlow  flow;
	LrgBleeding     *blood;

	open_street (&street, 1, FALSE);
	g_assert_false (lrg_wound_component_injure (street.who[0], "head", 1.0, 1));
	close_street (&street);

	open_street (&street, 1, TRUE);
	g_assert_false (lrg_wound_component_injure (street.who[0], "tail", 1.0, 1));
	g_assert_true (lrg_wound_component_injure (street.who[0], "thigh.L", 1.0, 1));
	g_assert_true (lrg_wound_component_injure (street.who[0], "head", 1.0, 2));
	g_assert_cmpuint (street.hits, ==, 2);
	let_go_on (&street, 60.0, 0.1);
	check_ledger (&street);
	blood = lrg_wound_component_get_bleeding (street.who[0]);
	g_assert_cmpuint (lrg_bleeding_get_n_wounds (blood), ==, 2);
	g_assert_true (lrg_bleeding_get_flow (blood, 0, &flow));
	g_assert_cmpfloat (flow.kept, >, 1e-4);
	g_assert_cmpfloat_with_epsilon (flow.kept, flow.lost, 1e-12);
	/* a hand can be held to what is open only */
	g_assert_false (lrg_wound_component_hold (street.who[0], "hand.R", 0, 15000.0));
	g_assert_true (lrg_wound_component_hold (street.who[0], "hand.R", 1, 15000.0));
	{
		g_autoptr(GBytes) saved = lrg_wound_component_save (street.who[0]);
		g_autoptr(GError) error = NULL;

		g_assert_true (lrg_wound_component_load (street.who[0], saved, &error));
		g_assert_no_error (error);
	}
	let_go_on (&street, 5.0, 0.1);
	check_ledger (&street);
	close_street (&street);
}

/* Time that is let go fast does not change where the blood ends: ten minutes at different
 * speeds, with a frame of a sixtieth. */
static void
test_fast (void)
{
	static const gdouble times[] = { 60.0, 240.0 };
	LrgWoundLedger       first;
	guint                i;

	memset (&first, 0, sizeof first);
	for (i = 0; i < G_N_ELEMENTS (times); i++)
	{
		Street         street;
		LrgWoundLedger l;

		open_street (&street, 1, TRUE);
		lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (street.world)), "bleeding", times[i]);
		(void) shoot (&street, 0);
		let_go_on (&street, 600.0 / times[i], 1.0 / 60.0);
		g_test_message ("%.0f times as fast", times[i]);
		check_ledger (&street);
		lrg_wound_component_get_ledger (street.who[0], &l);
		if (i == 0)
			first = l;
		g_assert_cmpfloat (fabs (l.lost - first.lost), <, 0.05 * first.lost);
		g_assert_cmpfloat (fabs (l.clothes - first.clothes), <, 0.25 * first.clothes + 1e-3);
		g_assert_cmpfloat (fabs (l.skin - first.skin), <, 0.5 * first.skin + 1e-3);
		g_assert_cmpfloat (fabs (l.floor - first.floor), <, 0.25 * first.floor + 1e-3);
		close_street (&street);
	}
}

/* Each finer choice alone leaves the sum right. */
static void
test_choices (void)
{
	static const gchar *const names[] = { "drops", "soaking", "pools", "smears" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		Street street;

		open_street (&street, 1, TRUE);
		g_object_set (street.rules, names[i], LRG_WOUND_SWITCH_OFF, NULL);
		(void) shoot (&street, 0);
		let_go_on (&street, 20.0, 0.1);
		g_test_message ("without %s", names[i]);
		check_ledger (&street);
		close_street (&street);
	}
	/* bleeding goes on, and nothing of it is to be seen */
	for (i = 0; i < 3; i++)
	{
		Street         street;
		LrgWoundLedger l;

		open_street (&street, 1, TRUE);
		if (i == 0)
			g_object_set (street.rules, "level", LRG_WOUND_LEVEL_NONE, NULL);
		else if (i == 1)
			g_object_set (street.rules, "color", "dust", NULL);
		(void) shoot (&street, 0);
		let_go_on (&street, 20.0, 0.1);
		lrg_wound_component_get_ledger (street.who[0], &l);
		g_assert_cmpfloat (l.lost, >, 0.001);
		if (i < 2)
		{
			g_assert_cmpfloat (l.clothes + l.dried, ==, 0.0);
			/* less than a drop of 0.05 ml gathers at each end of it, and is not drawn */
			g_assert_cmpfloat (l.skin, <, 2.0 * 0.053e-3);
		}
		else
			g_assert_cmpfloat (l.clothes + l.skin, >, 0.0);
		g_assert_cmpuint (lrg_wound_level_component_get_n_floors (street.rules) > 0, ==, i == 2);
		check_ledger (&street);
		close_street (&street);
	}
}

static void
test_save (void)
{
	Street                 a;
	Street                 b;
	g_autoptr(GBytes)      one = NULL;
	g_autoptr(GBytes)      floor = NULL;
	g_autoptr(GError)      error = NULL;
	LrgWoundLedger         before;
	LrgWoundLedger         after;

	open_street (&a, 1, TRUE);
	open_street (&b, 1, TRUE);
	(void) shoot (&a, 0);
	let_go_on (&a, 30.0, 0.1);
	one = lrg_wound_component_save (a.who[0]);
	floor = lrg_wound_level_component_save (a.rules);
	g_test_message ("%" G_GSIZE_FORMAT " bytes a person, %" G_GSIZE_FORMAT " the floor", g_bytes_get_size (one), g_bytes_get_size (floor));
	g_assert_true (lrg_wound_component_load (b.who[0], one, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_wound_level_component_load (b.rules, floor, &error));
	g_assert_no_error (error);
	lrg_wound_component_get_ledger (a.who[0], &before);
	lrg_wound_component_get_ledger (b.who[0], &after);
	g_assert_cmpfloat (fabs (before.lost - after.lost), <, 1e-9);
	g_assert_cmpfloat (fabs (before.clothes - after.clothes), <, 0.03 * before.clothes);
	g_assert_cmpfloat (fabs (before.floor - after.floor), <, 0.01 * before.floor);
	let_go_on (&b, 10.0, 0.1);
	lrg_wound_component_get_ledger (b.who[0], &after);
	g_assert_cmpfloat (after.lost, >, before.lost);
	{
		g_autoptr(GBytes) odd = g_bytes_new (g_bytes_get_data (one, NULL), g_bytes_get_size (one) / 2);

		g_assert_false (lrg_wound_component_load (b.who[0], odd, &error));
		g_clear_error (&error);
		g_assert_false (lrg_wound_level_component_load (b.rules, odd, &error));
		g_clear_error (&error);
	}
	close_street (&a);
	close_street (&b);
}

/* What the host tells gives another player the same wound. */
static void
tell_other (LrgWoundComponent   *who,
            const LrgWoundTrack *track,
            guint                seed,
            LrgWoundComponent   *there)
{
	lrg_wound_component_add_track (there, track, seed);
}

static void
test_players (void)
{
	Street         host;
	Street         guest;
	LrgWoundLedger a;
	LrgWoundLedger b;

	open_street (&host, 1, TRUE);
	open_street (&guest, 1, TRUE);
	g_signal_connect (host.who[0], "hit", G_CALLBACK (tell_other), guest.who[0]);
	(void) shoot (&host, 0);
	let_go_on (&host, 20.0, 0.1);
	let_go_on (&guest, 20.0, 0.1);
	lrg_wound_component_get_ledger (host.who[0], &a);
	lrg_wound_component_get_ledger (guest.who[0], &b);
	g_assert_cmpfloat (a.lost, >, 0.0);
	g_assert_cmpfloat (a.lost, ==, b.lost);
	g_assert_cmpfloat (fabs (a.clothes - b.clothes), <, 1e-6);
	close_street (&host);
	close_street (&guest);
}

/* Somebody steps out of what lies under their feet, and leaves prints. */
static void
test_steps (void)
{
	Street                 street;
	LrgBloodFloor         *floor;
	LrgEntity3D           *entity;
	const gfloat           under[3] = { 0.03f, 0.0f, -0.107f };
	guint                  before;
	guint                  i;

	open_street (&street, 1, TRUE);
	entity = lrg_component_get_entity (LRG_COMPONENT (street.who[0]));
	(void) shoot (&street, 0);
	let_go_on (&street, 5.0, 0.1);
	floor = lrg_wound_level_component_get_floor (street.rules, 0);
	g_assert_nonnull (floor);
	lrg_blood_floor_pour (floor, under, 0.12, 60e-6);
	/* up, on, and down again, twice */
	for (i = 0; i < 2; i++)
	{
		gfloat at[3] = { 0.8f * (gfloat) i, 0.5f, 0.0f };

		lrg_entity3d_set_position (entity, at);
		let_go_on (&street, 0.2, 1.0 / 60.0);
		at[1] = 0.0f;
		lrg_entity3d_set_position (entity, at);
		before = lrg_blood_floor_get_n_stains (floor);
		let_go_on (&street, 0.2, 1.0 / 60.0);
	}
	g_test_message ("%u stains, %u before the second step", lrg_blood_floor_get_n_stains (floor), before);
	g_assert_cmpuint (lrg_blood_floor_get_n_stains (floor), >, before);
	close_street (&street);
}

/* A bullet of a gun of the level finds them. */
static void
test_gun (void)
{
	Street                        street;
	g_autoptr(LrgEntity3D)        entity = lrg_entity3d_new_with_name ("gun");
	g_autoptr(LrgAirGunComponent) gun = lrg_air_gun_component_new ("pistol-9mm");
	const gfloat                  at[3] = { 4.0f, 1.300f, -0.282f };
	const gfloat                  turn[4] = { 0.0f, 0.70710678f, 0.0f, 0.70710678f };

	open_street (&street, 1, TRUE);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (gun));
	g_object_set (gun, "spread", 0.0, NULL);
	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_set_rotation (entity, turn);
	lrg_world3d_add_entity (street.world, entity);
	lrg_world3d_step (street.world, 1.0f / 60.0f);
	(void) lrg_air_gun_component_fire (gun, 1, 0.0);
	let_go_on (&street, 0.1, 1.0 / 60.0);
	g_assert_cmpuint (street.hits, ==, 1);
	g_assert_cmpint (lrg_bleeding_get_track (lrg_wound_component_get_bleeding (street.who[0]), 0)->outcome, ==, LRG_WOUND_OUTCOME_THROUGH);
	close_street (&street);
}

/* The same with a firearm3d whose bullets take their time: it hits once and comes out behind. */
static void
test_firearm (void)
{
	Street                         street;
	g_autoptr(LrgEntity3D)         entity = lrg_entity3d_new_with_name ("gun");
	g_autoptr(LrgEntity3D)         end = lrg_entity3d_new_with_name ("Muzzle");
	g_autoptr(LrgAirGunComponent)  muzzle = lrg_air_gun_component_new ("pistol-45");
	g_autoptr(LrgFirearmComponent) gun = lrg_firearm_component_new ("pistol-1911");
	const gfloat                   at[3] = { 4.0f, 1.300f, -0.282f };
	const gfloat                   turn[4] = { 0.0f, 0.70710678f, 0.0f, 0.70710678f };
	const LrgWoundTrack           *track;
	LrgTrajectory                  one;
	const gdouble                  strengths[1] = { 1.0 };
	guint                          i, k, behind = 0;

	open_street (&street, 1, TRUE);
	g_object_set (gun, "chambered", FALSE, "hands", FALSE, NULL);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (street.world)), LRG_FIREARM_SYSTEM_TRAJECTORY, LRG_SUBSTANCE_SWITCH_ON);
	lrg_entity3d_add_component (end, LRG_COMPONENT (muzzle));
	lrg_entity3d_add_child (entity, end);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (gun));
	lrg_entity3d_set_position (entity, at);
	lrg_entity3d_set_rotation (entity, turn);
	lrg_world3d_add_entity (street.world, entity);
	let_go_on (&street, 0.1, 1.0 / 60.0);
	lrg_action_load (lrg_firearm_component_get_action (gun), strengths, 1);
	lrg_action_do (lrg_firearm_component_get_action (gun), LRG_ACTION_HAND_RACK);
	let_go_on (&street, 1.5, 1.0 / 60.0);
	lrg_firearm_component_set_trigger (gun, TRUE);
	for (i = 0; i < 30u; i++)
	{
		let_go_on (&street, 1.0 / 60.0, 1.0 / 60.0);
		for (k = 0; lrg_firearm_component_get_flying (gun, k, &one); k++)
			if (one.position[0] < -1.0)
				behind++;
	}
	g_assert_cmpuint (street.hits, ==, 1);
	track = lrg_bleeding_get_track (lrg_wound_component_get_bleeding (street.who[0]), 0);
	g_assert_cmpint (track->outcome, ==, LRG_WOUND_OUTCOME_THROUGH);
	g_assert_cmpuint (behind, >, 0);
	close_street (&street);
}

/* Forty people hit within a second or two; levels that come and go. */
static void
test_street (void)
{
	Street       street;
	const guint  frames = 60;
	clock_t      begin;
	gint64       wall;
	guint        i;

	open_street (&street, 40, TRUE);
	for (i = 0; i < 40; i++)
	{
		g_assert_cmpuint (shoot (&street, i), >=, 1);
		let_go_on (&street, 0.05, 0.05);
	}
	let_go_on (&street, 5.0, 0.1);
	begin = clock ();
	wall = g_get_monotonic_time ();
	let_go_on (&street, frames / 60.0, 1.0 / 60.0);
	g_test_message ("forty people bleed: %.2f ms of the thread of the level a frame, %.2f ms of all processors",
	                1e-3 * (gdouble) (g_get_monotonic_time () - wall) / frames, 1e3 * (gdouble) (clock () - begin) / CLOCKS_PER_SEC / frames);
	/* some go, while it drips */
	for (i = 0; i < 20; i++)
		lrg_world3d_remove_entity (street.world, lrg_component_get_entity (LRG_COMPONENT (street.who[i])));
	let_go_on (&street, 0.5, 0.05);
	close_street (&street);
}

/* People who come and go, change clothes and rules, are saved, loaded and asked, while
 * their cloth is worked on by other threads.  What this holds is told by ThreadSanitizer
 * (TSAN=1, docs/building.org); without it, that all blood is there. */
static void
test_changes (void)
{
	Street                 street;
	g_autofree gchar      *person = g_build_filename (folder, "somebody.person.yaml", NULL);
	g_autofree gchar      *outfit = g_build_filename (folder, "somebody.outfit.yaml", NULL);
	g_autofree gchar      *coat = g_build_filename (folder, "coat.outfit.yaml", NULL);
	const guint            rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 40 : 120;
	guint                  i;

	g_assert_true (g_file_set_contents (coat, "worn:\n  - {name: shirt, layers: cotton 0.25 mm, covers: upper-arm*, part: sleeve}\n"
	                                          "  - {name: coat, layers: wool 3 mm, covers: chest upper-arm*, part: sleeve}\n", -1, NULL));
	open_street (&street, 6, TRUE);
	for (i = 0; i < 6; i++)
		g_assert_cmpuint (shoot (&street, i), >=, 1);
	for (i = 0; i < rounds; i++)
	{
		const guint        k = i % 6;
		LrgWoundComponent *who = street.who[k];
		LrgWoundLedger     l;

		let_go_on (&street, 0.05, 1.0 / 60.0);
		switch (i % 9)
		{
		case 0:
			g_object_set (who, "outfit-path", i % 2 == 0 ? coat : outfit, NULL);
			break;
		case 1:
			lrg_wound_settings_set_constant (lrg_wound_component_get_settings (who), "seep", 1e-5 * (i % 17 + 1));
			break;
		case 2:
			(void) shoot (&street, k);
			break;
		case 3:
			g_object_set (street.rules, "soaking", i % 2 == 0 ? LRG_WOUND_SWITCH_OFF : LRG_WOUND_SWITCH_ON, NULL);
			break;
		case 4:
		{
			g_autoptr(GBytes) bytes = lrg_wound_component_save (who);

			g_assert_true (lrg_wound_component_load (who, bytes, NULL));
			break;
		}
		case 5:
		{
			/* one goes in the middle of it, and another comes */
			g_autoptr(LrgEntity3D)       entity = lrg_entity3d_new_with_name ("another");
			g_autoptr(LrgPersonComponent) looks = lrg_person_component_new (person);
			const gfloat                 at[3] = { 0.0f, 0.0f, 1.5f * (gfloat) k };

			lrg_world3d_remove_entity (street.world, lrg_component_get_entity (LRG_COMPONENT (who)));
			g_object_unref (who);
			street.who[k] = lrg_wound_component_new ();
			g_object_set (street.who[k], "outfit-path", outfit, NULL);
			lrg_entity3d_add_component (entity, LRG_COMPONENT (looks));
			lrg_entity3d_add_component (entity, LRG_COMPONENT (street.who[k]));
			lrg_entity3d_set_position (entity, at);
			lrg_world3d_add_entity (street.world, entity);
			lrg_world3d_step (street.world, 1.0f / 60.0f);
			(void) shoot (&street, k);
			break;
		}
		case 6:
			lrg_wound_component_wet (who, 0, 0.5);
			break;
		case 7:
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (street.world)), "bleeding", i % 2 == 0 ? LRG_SUBSTANCE_SWITCH_OFF : LRG_SUBSTANCE_SWITCH_ON);
			break;
		default:
			lrg_wound_component_get_ledger (who, &l);
			g_assert_true (isfinite (l.lost + l.clothes + l.skin + l.dried + l.unseen));
			break;
		}
	}
	g_unlink (coat);
	close_street (&street);
}

/* Others hold the outfit too, and put more on somebody over what they wear. */
static void
test_outfit_grows (void)
{
	Street    street;
	LrgOutfit *worn;
	guint      i;

	open_street (&street, 1, TRUE);
	(void) shoot (&street, 0);
	let_go_on (&street, 0.2, 1.0 / 60.0);
	worn = lrg_wound_component_get_outfit (street.who[0]);
	for (i = 0; i < 40; i++)
	{
		g_autoptr(GError) error = NULL;

		(void) lrg_outfit_add (worn, "shawl", "wool 0.2 mm", "chest shoulder* upper-arm*", "sleeve", &error);
		g_assert_no_error (error);
	}
	g_assert_cmpuint (shoot (&street, 0), >=, 1);
	let_go_on (&street, 1.0, 1.0 / 60.0);
	check_ledger (&street);
	close_street (&street);
}

typedef struct
{
	Street *street;
	guint   times;
} Told;

static void
shoot_again (LrgWoundLevelComponent *rules,
             gdouble                 x,
             gdouble                 y,
             gdouble                 z,
             gdouble                 volume,
             gdouble                 speed,
             Told                   *told)
{
	guint i;

	if (told->times++ < 40)
		for (i = 0; i < 5; i++)
			(void) shoot (told->street, 0);
}

static void
clear_all (LrgWoundLevelComponent *rules,
           gdouble                 x,
           gdouble                 y,
           gdouble                 z,
           gdouble                 volume,
           gdouble                 speed,
           Told                   *told)
{
	if (told->times++ == 0)
		lrg_world3d_clear (told->street->world);
}

static void
take_away (LrgBleeding *blood,
           guint        what,
           Told        *told)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (told->street->who[0]));

	told->times++;
	if (entity != NULL)
		lrg_world3d_remove_entity (told->street->world, entity);
}

/* Who is told of something may do anything with the level: shoot, empty it, take away the
 * one it is about. */
static void
test_told (void)
{
	guint i;

	for (i = 0; i < 4; i++)
	{
		Street street;
		Told   told = { &street, 0 };
		guint  k;

		open_street (&street, 1, TRUE);
		if (i < 2)
			g_signal_connect (street.rules, "landed", i == 0 ? G_CALLBACK (shoot_again) : G_CALLBACK (clear_all), &told);
		else
		{
			/* it is about who bleeds, not about where all of that goes */
			lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (street.world)), "bleeding", 200.0);
			g_object_set (street.rules, "pools", LRG_WOUND_SWITCH_OFF, "soaking", LRG_WOUND_SWITCH_OFF, "drops", LRG_WOUND_SWITCH_OFF, NULL);
			g_signal_connect (lrg_wound_component_get_bleeding (street.who[0]), i == 2 ? "stage" : "stopped", G_CALLBACK (take_away), &told);
			for (k = 0; k < 39; k++)
				(void) shoot (&street, 0);
		}
		g_assert_cmpuint (shoot (&street, 0), >=, 1);
		/* the one is told at once, the other when nothing comes any more */
		for (k = 0; k < 600 && told.times == 0; k++)
			let_go_on (&street, i < 2 ? 1.0 / 60.0 : 0.1, i < 2 ? 1.0 / 60.0 : 0.1);
		let_go_on (&street, i == 0 ? 1.0 : 0.2, 1.0 / 60.0);
		g_test_message ("%u: told %u times", i, told.times);
		g_assert_cmpuint (told.times, >, 0);
		if (i > 0)
			g_assert_null (lrg_component_get_entity (LRG_COMPONENT (street.who[0])));
		close_street (&street);
	}
}

static void
remove_once (LrgWoundComponent   *who,
             const LrgWoundTrack *track,
             guint                seed,
             Street              *street)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (who));

	if (entity != NULL)
		lrg_world3d_remove_entity (street->world, entity);
}

/* The one who is hit is gone with the first word of it, and what is asked of them then is
 * answered. */
static void
test_told_hit (void)
{
	Street street;

	open_street (&street, 2, TRUE);
	(void) shoot (&street, 0);
	let_go_on (&street, 5.0, 1.0 / 30.0);
	{
		/* until there is some on their skin, which a save has to say where it is */
		LrgWoundLedger l;
		guint          i;

		for (i = 0, l.skin = 0.0; i < 600 && l.skin < 1e-5; i++)
		{
			let_go_on (&street, 0.1, 0.1);
			lrg_wound_component_get_ledger (street.who[0], &l);
		}
		g_assert_cmpfloat (l.skin, >=, 1e-5);
	}
	g_signal_connect (street.who[0], "hit", G_CALLBACK (remove_once), &street);
	g_assert_cmpuint (shoot (&street, 0), >=, 1);
	g_assert_null (lrg_component_get_entity (LRG_COMPONENT (street.who[0])));
	{
		g_autoptr(GBytes) bytes = lrg_wound_component_save (street.who[0]);

		g_assert_nonnull (bytes);
	}
	let_go_on (&street, 0.5, 1.0 / 60.0);
	close_street (&street);
}

/* Blood of the others falls also when the first one's wounds are off, their component is,
 * or they are not there. */
static void
test_first (void)
{
	guint i;

	for (i = 0; i < 4; i++)
	{
		Street         street;
		LrgWoundLedger l;
		LrgEntity3D   *first;
		LrgEntity3D   *floor;

		open_street (&street, 2, TRUE);
		floor = lrg_component_get_entity (LRG_COMPONENT (street.rules));
		first = lrg_component_get_entity (LRG_COMPONENT (street.who[0]));
		lrg_entity3d_remove_component (floor, LRG_COMPONENT (street.rules));
		if (i == 1)
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (first)), "wounds", LRG_SUBSTANCE_SWITCH_OFF);
		else if (i == 2)
			lrg_component_set_enabled (LRG_COMPONENT (street.who[0]), FALSE);
		else if (i == 3)
			lrg_entity3d_set_active (first, FALSE);
		(void) shoot (&street, 1);
		let_go_on (&street, 20.0, 1.0 / 30.0);
		lrg_wound_component_get_ledger (street.who[1], &l);
		g_test_message ("%u: %.4f g on the floor, %.4f g in the air", i, 1e3 * l.floor, 1e3 * l.air);
		g_assert_cmpfloat (l.floor, >, 1e-6);
		close_street (&street);
	}
}

/* Somebody becomes another person whose parts have another order: what their clothes and
 * skin had is not on the wrong ones, and none of it is lost from the sums. */
static void
test_another (void)
{
	Street              street;
	g_autofree gchar   *path = g_build_filename (folder, "other.person.yaml", NULL);
	g_autofree gchar   *rig = g_canonicalize_filename ("../examples/data/photoreal-game/people/person.rig.yaml", NULL);
	g_autofree gchar   *text = g_strdup_printf ("version: 1\nname: Other\nrig: %s\nparts:\n"
	                                            "  - {name: arm, mesh: arm.mesh.yaml, material: skin.rmat, bones: lower_arm.L hand.L}\n"
	                                            "  - {name: sleeve, mesh: sleeve.mesh.yaml, material: cloth.rmat, bones: upper_arm.L}\n", rig);
	LrgComponent       *looks;
	LrgWoundLedger      before;
	LrgWoundLedger      after;

	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	open_street (&street, 1, TRUE);
	looks = lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (street.who[0])), LRG_TYPE_PERSON_COMPONENT);
	(void) shoot (&street, 0);
	let_go_on (&street, 10.0, 0.05);
	lrg_wound_component_get_ledger (street.who[0], &before);
	g_assert_cmpfloat (before.clothes, >, 1e-5);
	g_object_set (looks, "person-path", path, NULL);
	let_go_on (&street, 0.2, 1.0 / 60.0);
	lrg_wound_component_get_ledger (street.who[0], &after);
	g_assert_cmpfloat (after.clothes, <, 0.5 * before.clothes);
	check_ledger (&street);
	/* and they are hit and bleed as before */
	g_assert_cmpuint (shoot (&street, 0), >=, 1);
	let_go_on (&street, 10.0, 0.05);
	check_ledger (&street);
	close_street (&street);
	g_unlink (path);
}

/* A weak one whose wounds no longer make them fall has their strength back. */
static void
test_stands (void)
{
	Street         street;
	LrgComponent  *looks;
	gfloat         strength = 1.0f;
	const gfloat   from[3] = { 3.0f, 0.740f, -0.080f };
	const gfloat   way[3] = { -1.0f, 0.0f, 0.0f };
	LrgLoad        load;
	guint          i;

	open_street (&street, 1, TRUE);
	looks = lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (street.who[0])), LRG_TYPE_PERSON_COMPONENT);
	g_object_set (street.who[0], "falls", TRUE, NULL);
	lrg_substance_parts_set_factor (lrg_substance_parts_ensure (G_OBJECT (street.world)), "bleeding", 10.0);
	g_object_set (street.rules, "pools", LRG_WOUND_SWITCH_OFF, "soaking", LRG_WOUND_SWITCH_OFF, "drops", LRG_WOUND_SWITCH_OFF, NULL);
	/* the artery of the thigh */
	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.008, 0.00901, 360.0, 100e6);
	load.length = 0.0155;
	g_assert_cmpuint (lrg_wound_component_strike (street.who[0], from, way, &load), >=, 1);
	for (i = 0; i < 600 && strength >= 1.0f; i++)
	{
		let_go_on (&street, 0.1, 0.1);
		g_object_get (looks, "strength", &strength, NULL);
	}
	g_assert_cmpfloat (strength, <, 1.0f);
	g_object_set (street.who[0], "falls", FALSE, NULL);
	g_object_get (looks, "strength", &strength, NULL);
	g_assert_cmpfloat (strength, ==, 1.0f);
	close_street (&street);
}

/* A save with more drops in the air than there may be: the newest are kept, and the rest
 * is counted. */
static void
test_drops_limit (void)
{
	Street              street;
	GVariantBuilder     floors;
	GVariantBuilder     drops;
	g_autoptr(GVariant) all = NULL;
	g_autoptr(GBytes)   bytes = NULL;
	g_autoptr(GBytes)   again = NULL;
	const guint         n = 20000;
	guint               i;

	open_street (&street, 1, TRUE);
	g_object_set (street.rules, "most-drops", 16, NULL);
	let_go_on (&street, 0.1, 1.0 / 60.0);
	g_variant_builder_init (&floors, G_VARIANT_TYPE ("a((ddd)(ddd)say)"));
	g_variant_builder_init (&drops, G_VARIANT_TYPE ("a((ddd)(ddd)dd)"));
	for (i = 0; i < n; i++)
		g_variant_builder_add (&drops, "((ddd)(ddd)dd)", 0.0, 1.0, 0.0, 0.0, 0.0, 0.0, 1e-9, 0.0);
	all = g_variant_ref_sink (g_variant_new ("(yda((ddd)(ddd)say)a((ddd)(ddd)dd))", (guchar) 1, 0.0, &floors, &drops));
	bytes = g_variant_get_data_as_bytes (all);
	g_assert_true (lrg_wound_level_component_load (street.rules, bytes, NULL));
	again = lrg_wound_level_component_save (street.rules);
	g_assert_cmpuint (g_bytes_get_size (again), <, g_bytes_get_size (bytes) / 10);
	{
		LrgWoundLedger l;

		lrg_wound_component_get_ledger (street.who[0], &l);
		g_assert_cmpfloat (fabs (l.air + l.unseen - n * 1e-9 * 1060.0), <, 1e-6);
	}
	close_street (&street);
}

/* What the parts of somebody look like in the next picture, and how many things of ours are
 * in it. */
static guint
look_at (Street      *street,
         guint       *changed)
{
	g_autoptr(LrgRenderList)  list = lrg_render_list_new ();
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (street->who[0]));
	LrgPerson                *person = lrg_person_component_get_person (LRG_PERSON_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_PERSON_COMPONENT)));
	LrgSkinnedModelComponent *model;
	guint                     things = 0;
	guint                     i;
	guint                     k;

	/* the first call puts them on, the next picture shows them */
	for (i = 0; i < 3; i++)
	{
		lrg_render_list_clear (list);
		lrg_world3d_collect_render (street->world, NULL, list);
		lrg_world3d_step (street->world, 1.0f / 60.0f);
	}
	for (k = 0; k < LRG_RENDER_CATEGORY_SHADOW_CASTER; k++)
		for (i = 0; i < lrg_render_list_get_n_items (list, (LrgRenderCategory) k); i++)
		{
			const LrgRenderItem *item = lrg_render_list_get_item (list, (LrgRenderCategory) k, i);

			things += item->component == LRG_COMPONENT (street->who[0]) || item->component == LRG_COMPONENT (street->rules);
		}
	*changed = 0;
	model = LRG_SKINNED_MODEL_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_SKINNED_MODEL_COMPONENT));
	for (i = 0; i < lrg_skinned_model_component_get_n_submesh_materials (model); i++)
	{
		LrgMaterial *now = lrg_skinned_model_component_get_submesh_material (model, i);
		gboolean     own = now == NULL;

		for (k = 0; k < lrg_person_get_n_parts (person); k++)
			own |= now == lrg_person_get_part_material (person, k);
		*changed += !own;
	}
	return things;
}

/* Blood is there, and then somebody switches it off: with the next picture nothing of it is
 * seen, on them or on the floor, whichever of the switches it was. */
static void
test_gone_from_sight (void)
{
	GrlWindow *window = NULL;
	guint      i;

	if (g_getenv ("DISPLAY") != NULL)
	{
		SetTraceLogLevel (LOG_WARNING);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (64, 64, "wounds");
		if (!IsWindowReady ())
			g_clear_object (&window);
	}
	if (window == NULL)
	{
		g_test_skip ("no window");
		return;
	}
	/* in a folder of its own: work of the test before may hold its person for a moment yet,
	 * and somebody of the same file is shared as long as anyone has them */
	drop_files ();
	make_files ();
	write_person (TRUE);
	for (i = 0; i < 5; i++)
	{
		Street            street;
		guint             changed = 0;
		guint             things = 0;
		guint             k;
		g_autoptr(GBytes) unhurt = NULL;

		open_street (&street, 1, TRUE);
		unhurt = lrg_wound_component_save (street.who[0]);
		things = look_at (&street, &changed);
		g_assert_cmpuint (things, ==, 0);
		g_assert_cmpuint (changed, ==, 0);
		(void) shoot (&street, 0);
		for (k = 0; k < 1000 && (things == 0 || changed == 0); k++)
		{
			if (k < 200)
				let_go_on (&street, 0.1, 1.0 / 60.0);
			/* it is painted on other threads, which a busy machine may keep waiting */
			g_usleep (k < 200 ? 2000 : 40000);
			things = look_at (&street, &changed);
		}
		g_assert_cmpuint (things, >, 0);
		g_assert_cmpuint (changed, >, 0);
		switch (i)
		{
		case 0:
			lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (street.world)), "wounds", LRG_SUBSTANCE_SWITCH_OFF);
			break;
		case 1:
			g_object_set (street.rules, "level", LRG_WOUND_LEVEL_NONE, NULL);
			break;
		case 2:
			g_object_set (street.rules, "pools", LRG_WOUND_SWITCH_OFF, "drops", LRG_WOUND_SWITCH_OFF, NULL);
			break;
		case 3:
			/* a save of before is loaded */
			g_assert_true (lrg_wound_component_load (street.who[0], unhurt, NULL));
			break;
		default:
			/* only this one: the floor is of the level, and still shown */
			lrg_wound_settings_set_level (lrg_wound_component_get_settings (street.who[0]), LRG_WOUND_LEVEL_NONE);
			break;
		}
		things = look_at (&street, &changed);
		g_test_message ("%u: %u things and %u parts are still seen", i, things, changed);
		if (i < 3)
			g_assert_cmpuint (things, ==, 0);
		if (i != 2)
			g_assert_cmpuint (changed, ==, 0);
		close_street (&street);
	}
	write_person (FALSE);
	g_object_unref (window);
}

int
main (int    argc,
      char **argv)
{
	gint status;

	if (g_getenv ("LRG_TEST_REAL_GPU") == NULL)
		g_setenv ("LIBGL_ALWAYS_SOFTWARE", "1", TRUE);
	g_test_init (&argc, &argv, NULL);
	make_files ();
	g_test_add_func ("/wound-level/off", test_off);
	g_test_add_func ("/wound-level/ledger", test_ledger);
	g_test_add_func ("/wound-level/blow", test_blow);
	g_test_add_func ("/wound-level/fast", test_fast);
	g_test_add_func ("/wound-level/choices", test_choices);
	g_test_add_func ("/wound-level/save", test_save);
	g_test_add_func ("/wound-level/players", test_players);
	g_test_add_func ("/wound-level/gun", test_gun);
	g_test_add_func ("/wound-level/firearm", test_firearm);
	g_test_add_func ("/wound-level/steps", test_steps);
	g_test_add_func ("/wound-level/changes", test_changes);
	g_test_add_func ("/wound-level/street", test_street);
	g_test_add_func ("/wound-level/outfit-grows", test_outfit_grows);
	g_test_add_func ("/wound-level/told", test_told);
	g_test_add_func ("/wound-level/told-hit", test_told_hit);
	g_test_add_func ("/wound-level/first", test_first);
	g_test_add_func ("/wound-level/another", test_another);
	g_test_add_func ("/wound-level/stands", test_stands);
	g_test_add_func ("/wound-level/drops-limit", test_drops_limit);
	g_test_add_func ("/wound-level/gone-from-sight", test_gone_from_sight);
	status = g_test_run ();
	drop_files ();
	return status;
}
