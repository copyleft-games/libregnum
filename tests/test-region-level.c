/* test-region-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * region3d: animals of a level that are counted far away and get bodies near a player.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

static const gchar body_text[] =
	"type: prefab\n"
	"name: deer\n"
	"nodes:\n"
	"  - name: DeerBody\n"
	"    guid: 9e000000-0000-4000-8000-000000000101\n"
	"    components:\n"
	"      - {type: creature3d, props: {species: deer, lift: 0.5}}\n"
	"    children:\n"
	"      - name: Antlers\n"
	"        guid: 9e000000-0000-4000-8000-000000000102\n"
	"        transform: {location: [0, 0.6, 0]}\n";

/* A meadow 3 km from the player, on ground that lies 5 m lower than its entity. */
static const gchar level_text[] =
	"type: level\n"
	"name: region-test\n"
	"nodes:\n"
	"  - name: Life\n"
	"    components:\n"
	"      - {type: life3d, props: {hour: 10, day-length: 1200, wind: '0 0', deterministic: true, eyes: Player, bodies: 'deer=%s'}}\n"
	"  - name: Ground\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 6000, half-extent-y: 1, half-extent-z: 6000, offset-y: -1}}\n"
	"  - name: Player\n"
	"  - name: Meadow\n"
	"    transform: {location: [4000, 5, 0]}\n"
	"    components:\n"
	"      - {type: region3d, props: {radius: 400, animals: 'deer: 8; wolf: 2', named: 'Bambi: deer'}}\n"
	"  - name: Tom\n"
	"    components:\n"
	"      - {type: creature3d, props: {species: person}}\n";

typedef struct
{
	gchar            *file;
	LrgWorld3D       *world;
	LrgLifeComponent *life;
	LrgEcology       *land;
} Fixture;

static void
go_on (LrgWorld3D *world,
       guint       steps)
{
	guint i;

	for (i = 0; i < steps; i++)
		lrg_world3d_step (world, STEP);
}

static LrgWorld3D *
make_world (Fixture *f)
{
	g_autofree gchar             *text = g_strdup_printf (level_text, f->file);
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	go_on (world, 2);
	return world;
}

static void
set_up (Fixture       *f,
        gconstpointer  data)
{
	gint fd = g_file_open_tmp ("lrg-XXXXXX.rprefab", &f->file, NULL);

	(void) data;
	g_assert_cmpint (fd, >=, 0);
	(void) g_close (fd, NULL);
	g_assert_true (g_file_set_contents (f->file, body_text, -1, NULL));
	f->world = make_world (f);
	f->life = lrg_life_component_find (f->world);
	f->land = lrg_life_component_get_ecology (f->life);
	g_assert_nonnull (f->land);
}

static void
tear_down (Fixture       *f,
           gconstpointer  data)
{
	(void) data;
	g_clear_object (&f->world);
	(void) g_unlink (f->file);
	g_free (f->file);
}

static LrgRegionComponent *
find_region (LrgWorld3D *world)
{
	return LRG_REGION_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Meadow"), LRG_TYPE_REGION_COMPONENT));
}

static void
put_player (LrgWorld3D *world,
            gfloat      x)
{
	const gfloat at[3] = { x, 0.0f, 0.0f };

	lrg_entity3d_set_world_position (lrg_world3d_find_by_name (world, "Player"), at);
}

/* Tom is one of them too. */
static guint
count_bodies (LrgWorld3D *world)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_CREATURE_COMPONENT);

	return all->len;
}

static void
test_come_and_go (Fixture       *f,
                  gconstpointer  data)
{
	g_autoptr(GPtrArray) all = NULL;
	LrgEntity3D         *bambi;
	guint                antlers = 0;
	guint                i;

	(void) data;
	g_assert_cmpstr (lrg_region_component_get_region (find_region (f->world)), ==, "Meadow");
	g_assert_cmpuint (lrg_ecology_count (f->land, "Meadow", "deer"), ==, 9);
	g_assert_cmpuint (lrg_ecology_count (f->land, "Meadow", "wolf"), ==, 2);
	g_assert_cmpuint (count_bodies (f->world), ==, 1);

	put_player (f->world, 3500.0f);
	go_on (f->world, 3);
	g_assert_true (lrg_ecology_is_near (f->land, "Meadow"));
	g_assert_cmpuint (count_bodies (f->world), ==, 12);
	bambi = lrg_world3d_find_by_name (f->world, "Bambi");
	g_assert_nonnull (bambi);
	all = lrg_world3d_get_components_of_type (f->world, LRG_TYPE_CREATURE_COMPONENT);
	for (i = 0; i < all->len; i++)
	{
		LrgEntity3D *entity = lrg_component_get_entity (g_ptr_array_index (all, i));
		const guint  id = lrg_creature_component_get_id (g_ptr_array_index (all, i));
		gfloat       at[3];

		g_assert_cmpuint (id, !=, 0);
		g_assert_true (lrg_life_component_find_creature (f->life, id) == entity);
		lrg_entity3d_get_world_position (entity, at);
		/* on the ground, not as high as the region; deer by the lift of their prefab */
		if (lrg_entity3d_get_n_children (entity) > 0)
		{
			antlers++;
			g_assert_cmpfloat_with_epsilon (at[1], 0.5f, 0.02f);
		}
		else
			g_assert_cmpfloat_with_epsilon (at[1], 0.0f, 0.02f);
	}
	g_assert_cmpuint (antlers, ==, 9);

	put_player (f->world, 0.0f);
	go_on (f->world, 60);
	g_assert_false (lrg_ecology_is_near (f->land, "Meadow"));
	g_assert_cmpuint (count_bodies (f->world), ==, 1);
	g_assert_cmpuint (lrg_ecology_count (f->land, "Meadow", "deer"), ==, 9);
	g_assert_null (lrg_world3d_find_by_name (f->world, "Bambi"));
}

static LrgStateBuffer *
save (LrgLifeComponent *life)
{
	LrgStateBuffer *buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (life), buffer);
	return buffer;
}

static void
assert_same (LrgLifeComponent *a,
             LrgLifeComponent *b)
{
	g_autoptr(LrgStateBuffer) one = save (a);
	g_autoptr(LrgStateBuffer) other = save (b);
	gsize                     n;
	gsize                     m;
	const guint8             *x = lrg_state_buffer_get_data (one, &n);
	const guint8             *y = lrg_state_buffer_get_data (other, &m);

	g_assert_cmpmem (x, n, y, m);
}

/* Another world that loads goes on as the first one does, wherever its own player was. */
static void
test_save (Fixture       *f,
           gconstpointer  data)
{
	guint round;

	(void) data;
	for (round = 0; round < 4; round++)
	{
		g_autoptr(LrgWorld3D)     other = make_world (f);
		LrgLifeComponent         *life = lrg_life_component_find (other);
		g_autoptr(LrgStateBuffer) state = NULL;
		g_autoptr(GError)         error = NULL;

		/* near or far here, near or far there */
		put_player (f->world, (round & 1) != 0 ? 3500.0f : 0.0f);
		go_on (f->world, 200);
		put_player (other, (round & 2) != 0 ? 3500.0f : 0.0f);
		go_on (other, 30);
		state = save (f->life);
		lrg_state_buffer_rewind (state);
		g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (life), state, &error));
		g_assert_no_error (error);
		put_player (other, (round & 1) != 0 ? 3500.0f : 0.0f);
		assert_same (f->life, life);
		g_assert_cmpuint (count_bodies (other), ==, count_bodies (f->world));
		go_on (f->world, 400);
		go_on (other, 400);
		assert_same (f->life, life);
	}
}

/* One that is cut off anywhere is refused, and all is as it was. */
static void
test_damaged (Fixture       *f,
              gconstpointer  data)
{
	g_autoptr(LrgStateBuffer) state = NULL;
	const guint8             *bytes;
	gsize                     size;
	gsize                     n;

	(void) data;
	put_player (f->world, 3500.0f);
	go_on (f->world, 10);
	state = save (f->life);
	bytes = lrg_state_buffer_get_data (state, &size);
	go_on (f->world, 10);
	for (n = 0; n < size; n += 1 + size / 300)
	{
		g_autoptr(LrgStateBuffer) before = save (f->life);
		g_autoptr(LrgStateBuffer) after = NULL;
		g_autoptr(LrgStateBuffer) cut = lrg_state_buffer_new_from_data (bytes, n);
		g_autoptr(GError)         error = NULL;
		const guint8             *x;
		const guint8             *y;
		gsize                     a;
		gsize                     b;

		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (f->life), cut, &error));
		g_assert_nonnull (error);
		after = save (f->life);
		x = lrg_state_buffer_get_data (before, &a);
		y = lrg_state_buffer_get_data (after, &b);
		g_assert_cmpmem (x, a, y, b);
		g_assert_cmpuint (count_bodies (f->world), ==, 12);
	}
}

/* Off, on, taken away, changed; and a region that the game added stays. */
static void
test_leave (Fixture       *f,
            gconstpointer  data)
{
	const gdouble       there[3] = { -4000.0, 0.0, 0.0 };
	LrgEcologyRegion    own;
	LrgRegionComponent *region = find_region (f->world);
	LrgComponent       *life = LRG_COMPONENT (f->life);
	guint               creatures;

	(void) data;
	lrg_ecology_region_init (&own, "Own", there, 300.0);
	g_assert_true (lrg_ecology_add_region (f->land, &own, NULL));
	put_player (f->world, 3500.0f);
	go_on (f->world, 3);
	g_assert_cmpuint (lrg_ecology_get_n_regions (f->land), ==, 2);
	lrg_component_set_enabled (LRG_COMPONENT (region), FALSE);
	g_assert_null (lrg_region_component_get_region (region));
	go_on (f->world, 1);
	g_assert_cmpuint (lrg_ecology_get_n_regions (f->land), ==, 1);
	g_assert_cmpuint (count_bodies (f->world), ==, 1);

	lrg_component_set_enabled (LRG_COMPONENT (region), TRUE);
	g_object_set (region, "animals", "deer: 3", "named", NULL, NULL);
	go_on (f->world, 3);
	g_assert_cmpuint (count_bodies (f->world), ==, 4);
	/* changed while it is there: it begins again */
	g_object_set (region, "animals", "deer: 5", NULL);
	go_on (f->world, 3);
	g_assert_cmpuint (count_bodies (f->world), ==, 6);
	g_assert_cmpuint (lrg_ecology_count (f->land, "Meadow", "deer"), ==, 5);

	lrg_component_set_enabled (life, FALSE);
	g_assert_cmpuint (count_bodies (f->world), ==, 1);
	g_assert_null (lrg_life_component_get_ecology (f->life));
	creatures = lrg_life_count (lrg_life_component_get_life (f->life), NULL);
	g_assert_cmpuint (creatures, ==, 0);
	lrg_component_set_enabled (life, TRUE);
	go_on (f->world, 3);
	g_assert_cmpuint (count_bodies (f->world), ==, 6);

	/* the entity of the region goes, and all of it */
	g_assert_true (lrg_world3d_remove_entity (f->world, lrg_world3d_find_by_name (f->world, "Meadow")));
	go_on (f->world, 1);
	g_assert_cmpuint (count_bodies (f->world), ==, 1);
	g_assert_cmpuint (lrg_ecology_get_n_regions (lrg_life_component_get_ecology (f->life)), ==, 0);
}

/* What is written wrong is said once, and the rest of it holds. */
static void
test_wrong (Fixture       *f,
            gconstpointer  data)
{
	LrgRegionComponent *region = find_region (f->world);
	guint               i;

	(void) data;
	g_object_set (region, "animals", "deer: many; deer: 4; unicorn: 1", "named", "Rex", NULL);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*\"deer: many\" should be as \"deer: 40\"*");
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*unicorn*");
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*\"Rex\" should be as \"Bambi: deer\"*");
	go_on (f->world, 1);
	g_test_assert_expected_messages ();
	g_assert_cmpuint (lrg_ecology_count (f->land, "Meadow", "deer"), ==, 4);

	/* without its prefab a body is an entity with nothing to see; said once, not four times */
	g_object_set (f->life, "bodies", "deer=/nowhere/deer.rprefab", NULL);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*the body of \"deer\"*");
	put_player (f->world, 3500.0f);
	go_on (f->world, 3);
	g_test_assert_expected_messages ();
	g_assert_cmpuint (count_bodies (f->world), ==, 5);

	/* two of one name */
	for (i = 0; i < 2; i++)
	{
		g_autoptr(LrgEntity3D)        entity = lrg_entity3d_new_with_name ("Wood");
		g_autoptr(LrgRegionComponent) wood = lrg_region_component_new ("deer: 2");

		g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (wood)));
		lrg_world3d_add_entity (f->world, entity);
	}
	go_on (f->world, 1);
	g_assert_cmpuint (lrg_ecology_count (f->land, "Wood", "deer"), ==, 2);
	g_assert_cmpuint (lrg_ecology_count (f->land, "Wood#2", "deer"), ==, 2);
}

/* Through a saved game, into a level begun anew. */
static void
test_save_game (Fixture       *f,
                gconstpointer  data)
{
	g_autoptr(LrgSaveContext) context = lrg_save_context_new_for_save ();
	g_autoptr(LrgWorld3D)     other = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;

	(void) data;
	put_player (f->world, 3500.0f);
	go_on (f->world, 100);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (f->life), context, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (context, &error);
	g_assert_no_error (error);
	other = make_world (f);
	{
		g_autoptr(LrgSaveContext) read = lrg_save_context_new_for_load (text, &error);

		g_assert_no_error (error);
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_life_component_find (other)), read, &error));
		g_assert_no_error (error);
	}
	/* a saved game is taken up at the next step */
	put_player (other, 3500.0f);
	go_on (other, 1);
	go_on (f->world, 1);
	assert_same (f->life, lrg_life_component_find (other));
	g_assert_cmpuint (count_bodies (other), ==, 12);
}

/* A game that takes one of them away beside the player: its body goes too, and the level can
 * be saved at any time. */
static void
test_taken (Fixture       *f,
            gconstpointer  data)
{
	LrgLife                *life = lrg_life_component_get_life (f->life);
	guint                   had;
	guint                   way;

	(void) data;
	put_player (f->world, 4000.0f);
	go_on (f->world, 5);
	had = count_bodies (f->world);
	g_assert_cmpuint (had, ==, 12);
	for (way = 0; way < 3; way++)
	{
		g_autoptr(GArray)         ids = lrg_life_list (life);
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
		g_autoptr(GError)         error = NULL;
		guint                     id = 0;
		guint                     i;

		for (i = 0; i < ids->len; i++)
		{
			LrgLifeReading now;

			g_assert_true (lrg_life_read (life, g_array_index (ids, guint, i), &now));
			if (strcmp (now.species, "deer") == 0 && now.name == NULL)
				id = g_array_index (ids, guint, i);
		}
		g_assert_cmpuint (id, !=, 0);
		if (way == 0)
			g_assert_true (lrg_life_remove (life, id));
		else if (way == 1)
		{
			/* its component let go of it and takes hold again: it is no deer more */
			LrgComponent *creature = lrg_entity3d_get_component (lrg_life_component_find_creature (f->life, id), LRG_TYPE_CREATURE_COMPONENT);

			lrg_component_set_enabled (creature, FALSE);
			lrg_component_set_enabled (creature, TRUE);
		}
		else
			lrg_component_set_enabled (LRG_COMPONENT (find_region (f->world)), FALSE);
		lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (f->life), buffer);
		if (way < 2)
		{
			g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (f->life), buffer, &error));
			g_assert_no_error (error);
		}
		go_on (f->world, 3);
		if (way < 2)
			g_assert_cmpuint (count_bodies (f->world), ==, had - way - 1);
		else
			g_assert_cmpuint (count_bodies (f->world), ==, 1);
	}
}

/* The entity of the life goes and comes back: the herd is there once. */
static void
test_life_again (Fixture       *f,
                 gconstpointer  data)
{
	g_autoptr(LrgEntity3D) entity = g_object_ref (lrg_component_get_entity (LRG_COMPONENT (f->life)));
	guint                  had;

	(void) data;
	put_player (f->world, 4000.0f);
	go_on (f->world, 5);
	had = count_bodies (f->world);
	g_assert_cmpuint (had, ==, 12);
	(void) lrg_world3d_remove_entity (f->world, entity);
	go_on (f->world, 3);
	lrg_world3d_add_entity (f->world, entity);
	go_on (f->world, 5);
	g_assert_cmpuint (count_bodies (f->world), ==, had);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	(void) lrg_engine_startup (lrg_engine_get_default (), NULL);

#define ADD(path, func) g_test_add ("/region-level/" path, Fixture, NULL, set_up, func, tear_down)
	ADD ("taken", test_taken);
	ADD ("life-again", test_life_again);
	ADD ("come-and-go", test_come_and_go);
	ADD ("save", test_save);
	ADD ("damaged", test_damaged);
	ADD ("leave", test_leave);
	ADD ("wrong", test_wrong);
	ADD ("save-game", test_save_game);
#undef ADD
	return g_test_run ();
}
