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
tell (LrgWoundComponent   *who,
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
	g_signal_connect (host.who[0], "hit", G_CALLBACK (tell), guest.who[0]);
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

int
main (int    argc,
      char **argv)
{
	gint status;

	g_test_init (&argc, &argv, NULL);
	make_files ();
	g_test_add_func ("/wound-level/off", test_off);
	g_test_add_func ("/wound-level/ledger", test_ledger);
	g_test_add_func ("/wound-level/fast", test_fast);
	g_test_add_func ("/wound-level/choices", test_choices);
	g_test_add_func ("/wound-level/save", test_save);
	g_test_add_func ("/wound-level/players", test_players);
	g_test_add_func ("/wound-level/gun", test_gun);
	g_test_add_func ("/wound-level/steps", test_steps);
	g_test_add_func ("/wound-level/changes", test_changes);
	g_test_add_func ("/wound-level/street", test_street);
	status = g_test_run ();
	drop_files ();
	return status;
}
