/* test-life-brain.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Behaviour trees that think for creatures.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define DT (1.0 / 30.0)

typedef struct
{
	LrgLife       *life;
	LrgBlackboard *board;
	guint          deer;
} Fixture;

static void
set_up (Fixture       *f,
        gconstpointer  data)
{
	g_autoptr(LrgSpecies) deer = lrg_species_new ("deer");
	const gdouble         at[3] = { 0.0, 0.0, 0.0 };

	(void) data;
	f->life = lrg_life_new (NULL);
	g_assert_true (lrg_life_add_species (f->life, deer, NULL));
	f->deer = lrg_life_add (f->life, "deer", NULL, at, NULL);
	f->board = lrg_blackboard_new ();
	lrg_life_brain_set_creature (f->board, f->life, f->deer);
}

static void
tear_down (Fixture       *f,
           gconstpointer  data)
{
	(void) data;
	g_clear_object (&f->board);
	g_clear_object (&f->life);
}

static LrgBTStatus
tick (Fixture  *f,
      gpointer  node)
{
	return lrg_bt_node_tick (LRG_BT_NODE (node), f->board, (gfloat) DT);
}

static void
go_on (Fixture *f,
       gdouble  seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / DT + 0.5); i++)
		lrg_life_step (f->life, DT);
}

static LrgLifeReading
look_at (Fixture *f)
{
	LrgLifeReading now;

	g_assert_true (lrg_life_read (f->life, f->deer, &now));
	return now;
}

static void
test_needs (Fixture       *f,
            gconstpointer  data)
{
	g_autoptr(LrgBTLifeNeeds) hungry = lrg_bt_life_needs_new (LRG_LIFE_NEED_FOOD, 0.6);
	LrgLifeNeed               need;
	gdouble                   above;

	(void) data;
	g_object_get (hungry, "need", &need, "above", &above, NULL);
	g_assert_cmpint (need, ==, LRG_LIFE_NEED_FOOD);
	g_assert_cmpfloat (above, ==, 0.6);
	g_assert_true (lrg_life_set_need (f->life, f->deer, LRG_LIFE_NEED_FOOD, 0.0));
	go_on (f, 0.5);
	g_assert_cmpint (tick (f, hungry), ==, LRG_BT_STATUS_FAILURE);
	g_assert_true (lrg_life_set_need (f->life, f->deer, LRG_LIFE_NEED_FOOD, 72.0));
	go_on (f, 0.5);
	g_assert_cmpint (tick (f, hungry), ==, LRG_BT_STATUS_SUCCESS);
}

static void
test_knows (Fixture       *f,
            gconstpointer  data)
{
	g_autoptr(LrgBTLifeKnows) fire = lrg_bt_life_knows_new ("fire", 0.25);
	g_autoptr(LrgBTLifeKnows) anything = lrg_bt_life_knows_new (NULL, 0.0);
	g_autoptr(LrgBTLifeKnows) sure = lrg_bt_life_knows_new ("fire", 1.0);
	const gdouble             at[3] = { 8.0, 0.0, 1.0 };
	g_autofree gchar         *kind = NULL;
	gdouble                   where[3];

	(void) data;
	g_object_get (fire, "kind", &kind, NULL);
	g_assert_cmpstr (kind, ==, "fire");
	go_on (f, 0.5);
	g_assert_cmpint (tick (f, fire), ==, LRG_BT_STATUS_FAILURE);
	g_assert_cmpint (tick (f, anything), ==, LRG_BT_STATUS_FAILURE);
	g_assert_false (lrg_bt_destruction_get_vector (f->board, LRG_LIFE_KEY_WHERE, where));
	lrg_life_make_noise (f->life, "fire", 0, at, 90.0);
	go_on (f, 0.5);
	g_assert_cmpint (tick (f, fire), ==, LRG_BT_STATUS_SUCCESS);
	g_assert_cmpint (tick (f, anything), ==, LRG_BT_STATUS_SUCCESS);
	g_assert_true (lrg_bt_destruction_get_vector (f->board, LRG_LIFE_KEY_WHERE, where));
	g_assert_cmpfloat_with_epsilon (where[0], 8.0, 4.0);
	g_assert_cmpint (lrg_blackboard_get_int (f->board, LRG_LIFE_KEY_WHO, 7), ==, 0);
	/* it gets less sure of it */
	go_on (f, 20.0);
	g_assert_cmpint (tick (f, sure), ==, LRG_BT_STATUS_FAILURE);
}

static void
test_go (Fixture       *f,
         gconstpointer  data)
{
	g_autoptr(LrgBTLifeGo)   go = lrg_bt_life_go_new ("post", 3.0, 0.0);
	g_autoptr(LrgBTLifeGo)   apart = lrg_bt_life_go_new (NULL, 0.0, 6.0);
	g_autoptr(LrgBTLifeFree) leave = lrg_bt_life_free_new ();
	const gdouble            post[3] = { 12.0, 0.0, 0.0 };
	g_autofree gchar        *key = NULL;
	LrgLifeReading           now;
	gdouble                  pace;
	gdouble                  keep;
	guint                    i;

	(void) data;
	g_object_get (apart, "key", &key, "pace", &pace, "keep", &keep, NULL);
	g_assert_null (key);
	g_assert_cmpfloat (pace, ==, 0.0);
	g_assert_cmpfloat (keep, ==, 6.0);
	/* nowhere to go to yet */
	g_assert_cmpint (tick (f, go), ==, LRG_BT_STATUS_FAILURE);
	lrg_bt_destruction_set_vector (f->board, "post", post);
	for (i = 0; i < 300 && tick (f, go) == LRG_BT_STATUS_RUNNING; i++)
	{
		go_on (f, DT);
		if (i == 30)
			g_assert_cmpint (look_at (f).action, ==, LRG_LIFE_ACTION_GO);
	}
	g_assert_cmpuint (i, >, 60);
	g_assert_cmpuint (i, <, 300);
	g_assert_cmpfloat_with_epsilon (look_at (f).position[0], 12.0, 1.6);
	/* it is let go when it has come, and when the tree turns away */
	go_on (f, 0.6);
	g_assert_cmpint (look_at (f).action, !=, LRG_LIFE_ACTION_GO);
	now = look_at (f);
	lrg_bt_destruction_set_vector (f->board, LRG_LIFE_KEY_WHERE, now.position);
	g_assert_cmpint (tick (f, apart), ==, LRG_BT_STATUS_RUNNING);
	go_on (f, 0.6);
	g_assert_cmpint (look_at (f).action, ==, LRG_LIFE_ACTION_GO);
	lrg_bt_node_abort (LRG_BT_NODE (apart));
	go_on (f, 0.6);
	g_assert_cmpint (look_at (f).action, !=, LRG_LIFE_ACTION_GO);
	/* who is too near goes away, to the distance it is to keep */
	for (i = 0; i < 600 && tick (f, apart) == LRG_BT_STATUS_RUNNING; i++)
		go_on (f, DT);
	g_assert_cmpfloat_with_epsilon (hypot (look_at (f).position[0] - (gdouble) lrg_blackboard_get_float (f->board, "life.where.x", 0.0f),
	                                       look_at (f).position[2] - (gdouble) lrg_blackboard_get_float (f->board, "life.where.z", 0.0f)), 6.0, 1.6);
	/* life_free ends what somebody else ordered */
	g_assert_true (lrg_life_send (f->life, f->deer, post, 0.0));
	go_on (f, 0.6);
	g_assert_cmpint (look_at (f).action, ==, LRG_LIFE_ACTION_GO);
	g_assert_cmpint (tick (f, leave), ==, LRG_BT_STATUS_SUCCESS);
	go_on (f, 0.6);
	g_assert_cmpint (look_at (f).action, !=, LRG_LIFE_ACTION_GO);
}

/* Nobody there, or somebody dead: all fail, and none of them warns. */
static void
test_nobody (Fixture       *f,
             gconstpointer  data)
{
	const gdouble post[3] = { 12.0, 0.0, 0.0 };
	LrgBTNode    *all[4];
	guint         round;
	guint         i;

	(void) data;
	all[0] = LRG_BT_NODE (lrg_bt_life_needs_new (LRG_LIFE_NEED_FOOD, 0.0));
	all[1] = LRG_BT_NODE (lrg_bt_life_knows_new (NULL, 0.0));
	all[2] = LRG_BT_NODE (lrg_bt_life_go_new ("post", 0.0, 0.0));
	all[3] = LRG_BT_NODE (lrg_bt_life_free_new ());
	lrg_bt_destruction_set_vector (f->board, "post", post);
	g_assert_cmpint (tick (f, all[2]), ==, LRG_BT_STATUS_RUNNING);
	for (round = 0; round < 3; round++)
	{
		if (round == 0)
			g_assert_false (lrg_life_hurt (f->life, f->deer, 1.0, "trap", 0, NULL));
		else if (round == 1)
			lrg_life_brain_set_creature (f->board, f->life, 4711);
		else
			lrg_blackboard_remove (f->board, LRG_LIFE_KEY_LIFE);
		for (i = 0; i < G_N_ELEMENTS (all); i++)
			g_assert_cmpint (tick (f, all[i]), ==, LRG_BT_STATUS_FAILURE);
	}
	for (i = 0; i < G_N_ELEMENTS (all); i++)
		g_object_unref (all[i]);
}

/* A guard dog in a level: it goes to look at whatever makes a noise, and back to its own
 * business; its tree is a file that the `ai` component beside it runs. */
static void
test_level (void)
{
	static const gchar tree[] =
		"type: behavior-tree\n"
		"root:\n"
		"  type: selector\n"
		"  children:\n"
		"    - type: sequence\n"
		"      children:\n"
		"        - {type: life_knows, kind: bell, certainty: 0.3}\n"
		"        - {type: life_go, pace: 4, keep: 3}\n"
		"    - {type: life_needs, need: water, above: 0.99}\n"
		"    - {type: life_free}\n";
	g_autofree gchar             *dir = g_dir_make_tmp ("lrg-brain-XXXXXX", NULL);
	g_autofree gchar             *path = g_build_filename (dir, "guard.rbt", NULL);
	g_autofree gchar             *text = g_strdup_printf (
		"type: level\nname: brain\nnodes:\n"
		"  - {name: Life, components: [{type: life3d, props: {hour: 12, wind: '0 0', species: ''}}]}\n"
		"  - name: Rex\n    components:\n"
		"      - {type: creature3d, props: {species: dog}}\n"
		"      - {type: ai, props: {tree-path: '%s', use-fixed-update: true}}\n", path);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = NULL;
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autoptr(GError)             error = NULL;
	const gdouble                 bell[3] = { 20.0, 0.0, 0.0 };
	LrgLife                      *life;
	LrgLifeReading                now;
	guint                         rex;
	guint                         i;

	g_assert_true (g_file_set_contents (path, tree, -1, NULL));
	level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	for (i = 0; i < 30; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	life = lrg_life_component_get_life (lrg_life_component_find (world));
	rex = lrg_life_find (life, "Rex");
	g_assert_cmpuint (rex, !=, 0);
	lrg_life_make_noise (life, "bell", 0, bell, 90.0);
	for (i = 0; i < 60 * 8; i++)
	{
		lrg_world3d_step (world, 1.0f / 60.0f);
		if (i == 60)
		{
			g_assert_true (lrg_life_read (life, rex, &now));
			g_assert_cmpint (now.action, ==, LRG_LIFE_ACTION_GO);
		}
	}
	g_assert_true (lrg_life_read (life, rex, &now));
	g_test_message ("the dog is at %.1f, %.1f", now.position[0], now.position[2]);
	g_assert_cmpfloat (now.position[0], >, 10.0);
	for (i = 0; i < 60 * 60; i++)
		lrg_world3d_step (world, 1.0f / 60.0f);
	g_assert_true (lrg_life_read (life, rex, &now));
	g_assert_cmpint (now.action, !=, LRG_LIFE_ACTION_GO);
	(void) g_unlink (path);
	(void) g_rmdir (dir);
}

/* The names are known to files, and asking twice changes nothing. */
static void
test_names (void)
{
	static const gchar *const names[] = { "life_needs", "life_knows", "life_go", "life_free" };
	guint                     i;

	lrg_life_brain_register_node_types ();
	lrg_life_brain_register_node_types ();
	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		LrgBtNodeKind kind = LRG_BT_NODE_KIND_COMPOSITE;

		g_assert_true (lrg_bt_lookup_node_type (names[i], &kind));
		g_assert_cmpint (kind, ==, LRG_BT_NODE_KIND_LEAF);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
#define ADD(name, func) g_test_add ("/life-brain/" name, Fixture, NULL, set_up, func, tear_down)
	ADD ("needs", test_needs);
	ADD ("knows", test_knows);
	ADD ("go", test_go);
	ADD ("nobody", test_nobody);
#undef ADD
	g_test_add_func ("/life-brain/level", test_level);
	g_test_add_func ("/life-brain/names", test_names);
	return g_test_run ();
}
