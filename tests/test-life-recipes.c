/* test-life-recipes.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The recipes of docs/guides/life-recipes.org and the levels of the guides
 * living-world.org and npc-day.org, read from those pages and played: each does what is
 * written beside it.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

/* The level under the heading with this CUSTOM_ID of a guide.  A whole level is taken as it
 * is, a list of nodes gets a head. */
static LrgWorld3D *
load_from (const gchar *guide,
           const gchar *id)
{
	static const gchar            begin[] = "#+begin_src yaml :load level\n";
	g_autofree gchar             *page = g_test_build_filename (G_TEST_DIST, "..", "docs", "guides", guide, NULL);
	g_autofree gchar             *mark = g_strdup_printf (":CUSTOM_ID: %s\n", id);
	g_autofree gchar             *text = NULL;
	g_autofree gchar             *nodes = NULL;
	g_autofree gchar             *whole = NULL;
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = NULL;
	LrgWorld3D                   *world = lrg_world3d_new ();
	const gchar                  *from;
	const gchar                  *to;

	g_assert_true (g_file_get_contents (page, &text, NULL, &error));
	g_assert_no_error (error);
	from = strstr (text, mark);
	g_assert_nonnull (from);
	from = strstr (from, begin);
	g_assert_nonnull (from);
	from += strlen (begin);
	to = strstr (from, "#+end_src");
	g_assert_nonnull (to);
	nodes = g_strndup (from, (gsize) (to - from));
	whole = g_strconcat (g_str_has_prefix (nodes, "type: level") ? "" : "type: level\nname: recipe\nnodes:\n", nodes, NULL);
	level = lrg_level_serializer_load_from_data (serializer, whole, -1, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	return world;
}

static LrgWorld3D *
load_recipe (const gchar *id)
{
	return load_from ("life-recipes.org", id);
}

static void
play (LrgWorld3D *world,
      gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, STEP);
}

static gpointer
get (LrgWorld3D  *world,
     const gchar *name,
     GType        type)
{
	LrgEntity3D  *entity = lrg_world3d_find_by_name (world, name);
	LrgComponent *found;

	g_assert_nonnull (entity);
	found = lrg_entity3d_get_component (entity, type);
	g_assert_nonnull (found);
	return found;
}

static LrgLife *
life_of (LrgWorld3D *world)
{
	return lrg_life_component_get_life (lrg_life_component_find (world));
}

static LrgWorldClock *
clock_of (LrgWorld3D *world)
{
	return lrg_life_component_get_clock (lrg_life_component_find (world));
}

static LrgLifeReading
look_at (LrgWorld3D  *world,
         const gchar *name)
{
	LrgLifeReading now;

	g_assert_true (lrg_life_read (life_of (world), lrg_life_find (life_of (world), name), &now));
	return now;
}

static gdouble
watts_of (LrgWorld3D  *world,
          const gchar *name)
{
	LrgWiringReading now;

	g_assert_true (lrg_electric_part_component_read (get (world, name, LRG_TYPE_ELECTRIC_PART_COMPONENT), &now));
	return now.watts;
}

static gboolean
notices (LrgWorld3D  *world,
         const gchar *name,
         const gchar *kind)
{
	LrgLifePercept what[16];
	const guint    n = lrg_life_get_percepts (life_of (world), lrg_life_find (life_of (world), name), what, G_N_ELEMENTS (what));
	guint          i;

	for (i = 0; i < n; i++)
		if (g_str_equal (what[i].kind, kind))
			return TRUE;
	return FALSE;
}

static void
count (gpointer  object,
       guint    *times)
{
	(void) object;
	(*times)++;
}

/* ==========================================================================
 * Animals
 * ========================================================================== */

static void
test_trough (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-trough");
	LrgLifePlace          trough;
	gdouble               left;

	play (world, 0.1);
	g_assert_true (lrg_life_set_need (life_of (world), lrg_life_find (life_of (world), "Berta"), LRG_LIFE_NEED_FOOD, 9.0));
	play (world, 200.0);
	g_assert_true (lrg_life_get_place (life_of (world), lrg_life_find_place (life_of (world), "Trough"), &trough));
	g_test_message ("%.1f kg left", trough.amount);
	g_assert_cmpfloat (trough.amount, <, 45.0);
	g_assert_cmpfloat (look_at (world, "Berta").unfed, <, 9.0);
	/* she is taken away, and there is more the day after */
	left = trough.amount;
	lrg_component_set_enabled (get (world, "Berta", LRG_TYPE_CREATURE_COMPONENT), FALSE);
	lrg_world_clock_skip (clock_of (world), 6.0 * 3600.0);
	play (world, 1.0);
	g_assert_true (lrg_life_get_place (life_of (world), lrg_life_find_place (life_of (world), "Trough"), &trough));
	g_assert_cmpfloat_with_epsilon (trough.amount, MIN (left + 10.0, 60.0), 0.5);
}

static void
on_shocked (LrgShockComponent *who,
            guint              zone,
            guint             *times)
{
	(void) who;
	(void) zone;
	(*times)++;
}

static void
test_pasture (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-pasture");
	guint                 shocks = 0;
	gdouble               farthest = 0.0;
	guint                 i;

	g_signal_connect (get (world, "Berta", LRG_TYPE_SHOCK_COMPONENT), "shocked", G_CALLBACK (on_shocked), &shocks);
	play (world, 0.1);
	g_assert_true (lrg_life_set_need (life_of (world), lrg_life_find (life_of (world), "Berta"), LRG_LIFE_NEED_FOOD, 9.0));
	for (i = 0; i < 240; i++)
	{
		play (world, 1.0);
		farthest = MAX (farthest, look_at (world, "Berta").position[0]);
	}
	g_assert_cmpuint (shocks, ==, 1);
	g_assert_cmpfloat (farthest, <, 11.0);
	g_assert_cmpfloat (look_at (world, "Berta").position[0], <, -50.0);
}

static void
test_watchdog (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-watchdog");
	guint                 barks = 0;

	g_signal_connect (get (world, "Rex", LRG_TYPE_CREATURE_COMPONENT), "called", G_CALLBACK (count), &barks);
	play (world, 60.0);
	g_assert_cmpuint (barks, >, 0);
	g_assert_true (look_at (world, "Rex").alive);
}

/* ==========================================================================
 * People
 * ========================================================================== */

static void
test_light (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-light");

	play (world, 5.0);
	g_assert_cmpfloat (watts_of (world, "Lamp"), <, 1e-6);
	lrg_world_clock_skip (clock_of (world), 3600.0);
	play (world, 20.0);
	g_assert_cmpstr (look_at (world, "Ada").task, ==, "work");
	g_assert_cmpfloat (watts_of (world, "Lamp"), >, 50.0);
	/* noon */
	lrg_world_clock_skip (clock_of (world), 4.0 * 3600.0);
	play (world, 30.0);
	g_assert_null (look_at (world, "Ada").task);
	g_assert_cmpfloat (watts_of (world, "Lamp"), <, 1e-6);
}

static void
test_own_room (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-own-room");
	guint                 opened = 0;

	g_signal_connect (get (world, "Door", LRG_TYPE_DOOR_COMPONENT), "opened", G_CALLBACK (count), &opened);
	play (world, 40.0);
	g_assert_cmpuint (opened, ==, 1);
	g_assert_cmpfloat (look_at (world, "Ada").position[2], >, 7.5);
	g_assert_cmpfloat (look_at (world, "Sam").position[0], >, 10.5);
	g_assert_cmpint (look_at (world, "Ada").action, ==, LRG_LIFE_ACTION_SLEEP);
	g_assert_cmpint (look_at (world, "Sam").action, ==, LRG_LIFE_ACTION_SLEEP);
	/* even one that is sent there does not get in */
	g_assert_true (lrg_life_send (life_of (world), lrg_life_find (life_of (world), "Sam"), (const gdouble[3]) { 0.0, 0.0, 4.0 }, 0.0));
	play (world, 20.0);
	g_assert_true (lrg_life_send (life_of (world), lrg_life_find (life_of (world), "Sam"), (const gdouble[3]) { 0.0, 0.0, 9.0 }, 0.0));
	play (world, 20.0);
	g_assert_cmpfloat (look_at (world, "Sam").position[2], <, 5.0);
	g_assert_cmpuint (opened, ==, 1);
}

static void
test_watchman (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-watchman");

	play (world, 10.0);
	g_assert_cmpstr (look_at (world, "Bruno").task, ==, "guard");
	g_assert_cmpfloat (watts_of (world, "Yard Lamp"), >, 90.0);
	g_assert_false (notices (world, "Bruno", "lamp-out"));
	g_assert_true (lrg_electric_part_component_set_closed (get (world, "Fuse", LRG_TYPE_ELECTRIC_PART_COMPONENT), FALSE));
	play (world, 1.0);
	g_assert_true (notices (world, "Bruno", "lamp-out"));
}

static void
test_shop (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-shop");
	LrgComponent         *stall = get (world, "Stall", LRG_TYPE_PLACE_COMPONENT);
	guint                 opened = 0;
	guint                 closed = 0;

	g_signal_connect (stall, "occupied", G_CALLBACK (count), &opened);
	g_signal_connect (stall, "vacated", G_CALLBACK (count), &closed);
	play (world, 1.0);
	g_assert_cmpuint (opened, ==, 0);
	play (world, 20.0);
	g_assert_cmpuint (opened, ==, 1);
	g_assert_cmpuint (closed, ==, 0);
	/* it is past half past twelve */
	lrg_world_clock_skip (clock_of (world), 4.0 * 3600.0);
	play (world, 20.0);
	g_assert_cmpuint (closed, ==, 1);
}

/* ==========================================================================
 * From code
 * ========================================================================== */

/* How far the deer gets from a player who comes to it, having been fed @times. */
static gdouble
approach (guint times)
{
	static const gdouble  meadow[3] = { 0.0, 0.0, 0.0 };
	g_autoptr(LrgLife)    life = lrg_life_new (NULL);
	g_autoptr(LrgSpecies) deer = lrg_species_new_named ("deer", NULL);
	gdouble               at[3] = { 12.0, 0.0, 0.0 };
	LrgLifeReading        now;
	guint                 player;
	guint                 id;
	guint                 i;

	g_assert_true (lrg_life_add_species (life, deer, NULL));
	id = lrg_life_add (life, "deer", "Bella", meadow, NULL);
	player = lrg_life_set_thing (life, 0, "person", at, 1.7, 30.0, 0.5);
	for (i = 0; i < times; i++)
	{
		(void) lrg_life_set_need (life, id, LRG_LIFE_NEED_FOOD, 0.0);
		(void) lrg_life_change_opinion (life, id, player, 0.35);
	}
	for (i = 0; i < 20 * 60; i++)
		lrg_life_step (life, 1.0 / 60.0);
	g_assert_true (lrg_life_read (life, id, &now));
	return hypot (now.position[0] - at[0], now.position[2] - at[2]);
}

static void
test_tame (void)
{
	const gdouble wild = approach (0);
	const gdouble tame = approach (3);

	g_test_message ("%.0f m from a stranger, %.0f m from who fed it", wild, tame);
	g_assert_cmpfloat (wild, >, 60.0);
	g_assert_cmpfloat (tame, <, 25.0);
}

static void
test_drive (void)
{
	static const gdouble  stable[3] = { 120.0, 0.0, 0.0 };
	g_autoptr(LrgLife)    life = lrg_life_new (NULL);
	g_autoptr(LrgSpecies) cow = lrg_species_new_named ("cow", NULL);
	LrgLifeReading        now;
	guint                 ids[6];
	guint                 i;

	g_assert_true (lrg_life_add_species (life, cow, NULL));
	for (i = 0; i < G_N_ELEMENTS (ids); i++)
	{
		const gdouble at[3] = { 6.0 * (gdouble) (i % 3), 0.0, 6.0 * (gdouble) (i / 3) };

		ids[i] = lrg_life_add (life, "cow", NULL, at, NULL);
	}
	for (i = 0; i < 20 * 60; i++)
		lrg_life_step (life, 1.0 / 60.0);
	g_assert_true (lrg_life_read (life, ids[3], &now));
	g_assert_true (lrg_life_send (life, now.herd, stable, 0.0));
	for (i = 0; i < 240 * 60; i++)
		lrg_life_step (life, 1.0 / 60.0);
	for (i = 0; i < G_N_ELEMENTS (ids); i++)
	{
		g_assert_true (lrg_life_read (life, ids[i], &now));
		g_test_message ("%.0f %.0f", now.position[0], now.position[2]);
		g_assert_cmpfloat (hypot (now.position[0] - stable[0], now.position[2]), <, 45.0);
	}
}

static void
test_wait (void)
{
	g_autoptr(LrgWorld3D) world = load_recipe ("recipe-light");
	LrgWorldClock        *clock = clock_of (world);
	gdouble               unfed;
	gdouble               hours;

	play (world, 1.0);
	unfed = look_at (world, "Ada").unfed;
	hours = 6.0 - lrg_world_clock_get_hours (clock);
	lrg_world_clock_skip (clock, (hours > 0.0 ? hours : hours + 24.0) * 3600.0);
	g_assert_cmpfloat_with_epsilon (lrg_world_clock_get_hours (clock), 6.0, 1e-6);
	play (world, 0.1);
	g_test_message ("%.1f h without food, then %.1f", unfed, look_at (world, "Ada").unfed);
	/* she has eaten at some time */
	g_assert_cmpfloat (unfed, <, 2.5);
	g_assert_cmpfloat_with_epsilon (look_at (world, "Ada").unfed, 2.5, 0.1);
	g_assert_cmpfloat (hypot (look_at (world, "Ada").position[0], look_at (world, "Ada").position[2]), <, 2.0);
}

/* ==========================================================================
 * The guides
 * ========================================================================== */

/* A day of one deer: it eats, drinks and sleeps, and lives. */
static void
test_one_deer (void)
{
	g_autoptr(LrgWorld3D) world = load_from ("living-world.org", "living-one");
	gboolean              did[32] = { FALSE };
	guint                 i;

	for (i = 0; i < 1200; i++)
	{
		LrgLifeReading now;

		play (world, 1.0);
		now = look_at (world, "Bella");
		g_assert_true (now.alive);
		did[MIN ((guint) now.action, G_N_ELEMENTS (did) - 1)] = TRUE;
	}
	g_assert_true (did[LRG_LIFE_ACTION_EAT]);
	g_assert_true (did[LRG_LIFE_ACTION_DRINK]);
	g_assert_true (did[LRG_LIFE_ACTION_SLEEP]);
}

static void
test_guide_herd (void)
{
	g_autoptr(LrgWorld3D) world = load_from ("living-world.org", "living-herd");
	static const gchar   *names[] = { "Bella", "Fern", "Hazel", "Moss", "Birch" };
	guint                 herd;
	guint                 i;

	play (world, 120.0);
	herd = look_at (world, names[0]).herd;
	for (i = 1; i < G_N_ELEMENTS (names); i++)
		g_assert_cmpuint (look_at (world, names[i]).herd, ==, herd);
}

static void
test_guide_wolf (void)
{
	g_autoptr(LrgWorld3D) world = load_from ("living-world.org", "living-wolf");
	guint                 i;

	for (i = 0; i < 120 && !notices (world, "Bella", "wolf") && !notices (world, "Fern", "wolf"); i++)
		play (world, 1.0);
	g_test_message ("noticed after %u s", i);
	g_assert_cmpuint (i, >, 15);
	g_assert_cmpuint (i, <, 60);
	play (world, 30.0);
	g_assert_cmpfloat (look_at (world, "Bella").position[0], >, 50.0);
}

/* Against the wind nothing is noticed. */
static void
test_guide_upwind (void)
{
	g_autoptr(LrgWorld3D) world = load_from ("living-world.org", "living-wolf");
	guint                 i;

	g_object_set (lrg_life_component_find (world), "wind", "-4 0", NULL);
	for (i = 0; i < 120; i++)
	{
		play (world, 1.0);
		g_assert_false (notices (world, "Bella", "wolf"));
		g_assert_false (notices (world, "Fern", "wolf"));
	}
}

static void
test_guide_land (void)
{
	g_autoptr(LrgWorld3D) world = load_from ("living-world.org", "living-land");
	LrgEntity3D          *player = lrg_world3d_find_by_name (world, "Player");
	g_autoptr(GArray)     ids = NULL;

	play (world, 5.0);
	ids = lrg_life_list (life_of (world));
	g_assert_cmpuint (ids->len, ==, 0);
	lrg_entity3d_set_position_xyz (player, 100.0f, 0.0f, 0.0f);
	play (world, 5.0);
	g_clear_pointer (&ids, g_array_unref);
	ids = lrg_life_list (life_of (world));
	/* the forty, and Bella besides */
	g_assert_cmpuint (ids->len, ==, 41);
	g_assert_cmpuint (lrg_life_find (life_of (world), "Bella"), !=, 0);
}

/* The baker of the guide, at five, at eight and at eleven in the evening. */
static void
test_baker (void)
{
	g_autoptr(LrgWorld3D) world = load_from ("npc-day.org", "npc-bakery");

	/* 100 s of the game are a second */
	play (world, 72.0);
	g_assert_cmpstr (look_at (world, "Tom").task, ==, "bake");
	g_assert_cmpfloat (hypot (look_at (world, "Tom").position[0], look_at (world, "Tom").position[2] - 9.0), <, 2.5);
	g_assert_cmpfloat (watts_of (world, "Lamp"), >, 50.0);
	lrg_world_clock_skip (clock_of (world), 3.0 * 3600.0);
	play (world, 40.0);
	g_assert_cmpstr (look_at (world, "Tom").task, ==, "sell");
	g_assert_cmpfloat (look_at (world, "Tom").position[0], >, 9.0);
	g_assert_cmpfloat (watts_of (world, "Lamp"), <, 1e-6);
	lrg_world_clock_skip (clock_of (world), 13.0 * 3600.0);
	play (world, 40.0);
	g_assert_cmpfloat (look_at (world, "Tom").position[0], <, -10.0);
	g_assert_cmpint (look_at (world, "Tom").action, ==, LRG_LIFE_ACTION_SLEEP);
}

static void
test_somebody (void)
{
	g_autoptr(LrgWorld3D) world = load_from ("npc-day.org", "npc-somebody");

	play (world, 30.0);
	g_assert_true (look_at (world, "Tom").alive);
	g_assert_null (look_at (world, "Tom").task);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));

	g_test_add_func ("/life-recipes/trough", test_trough);
	g_test_add_func ("/life-recipes/pasture", test_pasture);
	g_test_add_func ("/life-recipes/watchdog", test_watchdog);
	g_test_add_func ("/life-recipes/light", test_light);
	g_test_add_func ("/life-recipes/own-room", test_own_room);
	g_test_add_func ("/life-recipes/watchman", test_watchman);
	g_test_add_func ("/life-recipes/shop", test_shop);
	g_test_add_func ("/life-recipes/tame", test_tame);
	g_test_add_func ("/life-recipes/drive", test_drive);
	g_test_add_func ("/life-recipes/wait", test_wait);
	g_test_add_func ("/life-recipes/guide-one-deer", test_one_deer);
	g_test_add_func ("/life-recipes/guide-herd", test_guide_herd);
	g_test_add_func ("/life-recipes/guide-wolf", test_guide_wolf);
	g_test_add_func ("/life-recipes/guide-upwind", test_guide_upwind);
	g_test_add_func ("/life-recipes/guide-land", test_guide_land);
	g_test_add_func ("/life-recipes/guide-somebody", test_somebody);
	g_test_add_func ("/life-recipes/guide-baker", test_baker);
	return g_test_run ();
}
