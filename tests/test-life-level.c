/* test-life-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Creatures in levels: written as text, played, moved by others, killed in their own
 * signals, saved, rolled back.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

static const gchar deer_text[] =
	"type: creature\n"
	"name: deer\n"
	"food: [grass]\n"
	"call: bark.wav\n";
static const gchar wolf_text[] =
	"type: creature\n"
	"name: wolf\n"
	"mass: 40\n"
	"run: 16\n"
	"bite: 240\n"
	"food: [deer]\n";

/* Two %s are the files; a floor at 0 with a step of half a metre from x = 10 on, and a
 * wall at x = -20. */
static const gchar level_text[] =
	"type: level\n"
	"name: life-test\n"
	"nodes:\n"
	"  - name: Life\n"
	"    components:\n"
	"      - {type: life3d, props: {hour: 12, species: '%s;%s', seed: 7, wind: '0 0'}}\n"
	"  - name: Floor\n"
	"    transform: {location: [0, -0.5, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 100, half-extent-y: 0.5, half-extent-z: 100}}\n"
	"  - name: Step\n"
	"    transform: {location: [60, 0, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 50, half-extent-y: 0.5, half-extent-z: 100}}\n"
	"  - name: Wall\n"
	"    transform: {location: [-20, 2, 0]}\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: static}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 0.2, half-extent-y: 3, half-extent-z: 20}}\n"
	"  - name: Doe\n"
	"    transform: {location: [0, 1, 0]}\n"
	"    components:\n"
	"      - {type: creature3d, props: {species: deer, lift: 1}}\n"
	"  - name: Doe\n"
	"    transform: {location: [3, 0, 0]}\n"
	"    components:\n"
	"      - {type: creature3d, props: {species: deer}}\n";

typedef struct
{
	gchar      *dir;
	gchar      *deer;
	gchar      *wolf;
	LrgWorld3D *world;
} Fixture;

static LrgWorld3D *
load_level (const gchar *text)
{
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(GError)             error = NULL;
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, &error);
	LrgWorld3D                   *world = lrg_world3d_new ();

	g_assert_no_error (error);
	g_assert_true (lrg_level_instantiate_3d (level, world, NULL, &error));
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	return world;
}

static LrgWorld3D *
make_world (Fixture *f)
{
	g_autofree gchar *text = g_strdup_printf (level_text, f->deer, f->wolf);

	return load_level (text);
}

static void
set_up (Fixture       *f,
        gconstpointer  data)
{
	(void) data;
	f->dir = g_dir_make_tmp ("lrg-life-XXXXXX", NULL);
	f->deer = g_build_filename (f->dir, "deer.creature.yaml", NULL);
	f->wolf = g_build_filename (f->dir, "wolf.creature.yaml", NULL);
	g_assert_true (g_file_set_contents (f->deer, deer_text, -1, NULL));
	g_assert_true (g_file_set_contents (f->wolf, wolf_text, -1, NULL));
	f->world = make_world (f);
}

static void
tear_down (Fixture       *f,
           gconstpointer  data)
{
	(void) data;
	g_clear_object (&f->world);
	(void) g_unlink (f->deer);
	(void) g_unlink (f->wolf);
	(void) g_rmdir (f->dir);
	g_free (f->deer);
	g_free (f->wolf);
	g_free (f->dir);
}

static void
go_on (LrgWorld3D *world,
       gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / (gdouble) STEP + 0.5); i++)
		lrg_world3d_step (world, STEP);
}

static LrgCreatureComponent *
find_creature (LrgWorld3D *world,
               guint       index)
{
	g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_CREATURE_COMPONENT);

	g_assert_cmpuint (all->len, >, index);
	return g_ptr_array_index (all, index);
}

static LrgLifeReading
look_at (LrgWorld3D *world,
         guint       index)
{
	LrgLifeReading reading;

	g_assert_true (lrg_creature_component_read (find_creature (world, index), &reading));
	return reading;
}

static LrgEntity3D *
add_creature (LrgWorld3D  *world,
              const gchar *name,
              const gchar *species,
              gfloat       x,
              gfloat       z)
{
	LrgEntity3D                    *entity = lrg_entity3d_new ();
	g_autoptr(LrgCreatureComponent) creature = lrg_creature_component_new (species);

	lrg_entity3d_set_name (entity, name);
	lrg_entity3d_set_position_xyz (entity, x, 0.0f, z);
	lrg_entity3d_add_component (entity, LRG_COMPONENT (creature));
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);
	return entity;
}

static void
test_level (Fixture       *f,
            gconstpointer  data)
{
	LrgLifeComponent *life = lrg_life_component_find (f->world);
	LrgLife          *is;
	const gdouble     there[3] = { 30.0, 0.0, 0.0 };
	LrgLifeReading    now;
	gfloat            at[3];
	gfloat            ahead[3];

	(void) data;
	g_assert_nonnull (life);
	is = lrg_life_component_get_life (life);
	g_assert_cmpuint (lrg_creature_component_get_id (find_creature (f->world, 0)), ==, 0);
	g_assert_null (lrg_creature_component_get_life (find_creature (f->world, 0)));
	go_on (f->world, 0.5);
	g_assert_cmpuint (lrg_life_count (is, "deer"), ==, 2);
	g_assert_true (lrg_creature_component_get_life (find_creature (f->world, 0)) == is);
	g_assert_cmpstr (look_at (f->world, 0).name, ==, "Doe");
	g_assert_cmpstr (look_at (f->world, 1).name, ==, "Doe#2");
	g_assert_true (lrg_life_component_find_creature (life, lrg_life_find (is, "Doe#2")) ==
	               lrg_component_get_entity (LRG_COMPONENT (find_creature (f->world, 1))));
	g_assert_null (lrg_life_component_find_creature (life, 999));
	g_assert_cmpfloat_with_epsilon (lrg_world_clock_get_hours (lrg_life_component_get_clock (life)), 12.0 + 0.5 * 24.0 / 1200.0, 1e-3);

	/* it walks where it is sent, up the step, with its origin 1 m over its feet, and
	 * looks where it goes */
	g_assert_true (lrg_life_send (is, lrg_creature_component_get_id (find_creature (f->world, 0)), there, 5.0));
	go_on (f->world, 3.0);
	lrg_entity3d_get_forward (lrg_component_get_entity (LRG_COMPONENT (find_creature (f->world, 0))), ahead);
	g_assert_cmpfloat (ahead[0], >, 0.9f);
	go_on (f->world, 7.0);
	now = look_at (f->world, 0);
	g_assert_true (now.busy);
	lrg_entity3d_get_world_position (lrg_component_get_entity (LRG_COMPONENT (find_creature (f->world, 0))), at);
	g_assert_cmpfloat_with_epsilon (at[0], 30.0f, 1.5f);
	g_assert_cmpfloat_with_epsilon (at[1], 1.5f, 0.01f);
	g_assert_cmpfloat_with_epsilon (now.position[1], 0.5, 0.01);
}

/* A wolf behind a wall is not seen; one before it is. */
static void
on_action (LrgCreatureComponent *creature,
           LrgLifeAction         action,
           gpointer              user_data)
{
	gboolean *fled = user_data;

	(void) creature;
	if (action == LRG_LIFE_ACTION_FLEE)
		*fled = TRUE;
}

static void
on_called (LrgCreatureComponent *creature,
           gpointer              user_data)
{
	guint *calls = user_data;

	(void) creature;
	(*calls)++;
}

static void
test_wall (Fixture       *f,
           gconstpointer  data)
{
	guint round;

	(void) data;
	for (round = 0; round < 2; round++)
	{
		g_autoptr(LrgWorld3D) world = make_world (f);
		LrgLife              *life = lrg_life_component_get_life (lrg_life_component_find (world));
		gboolean              fled = FALSE;
		guint                 calls = 0;

		g_object_set (find_creature (world, 0), "guided", TRUE, NULL);
		g_object_set (find_creature (world, 1), "guided", TRUE, NULL);
		g_signal_connect (find_creature (world, 0), "action-changed", G_CALLBACK (on_action), &fled);
		g_signal_connect (find_creature (world, 0), "called", G_CALLBACK (on_called), &calls);
		go_on (world, 0.5);
		g_assert_true (lrg_species_set_number (lrg_life_get_species (life, "deer"), "field", 360.0, NULL));
		g_object_set (find_creature (world, 0), "facing", 0.0f, NULL);
		(void) add_creature (world, "Wolf", "wolf", round == 0 ? -25.0f : -15.0f, 0.0f);
		g_object_set (find_creature (world, 2), "guided", TRUE, NULL);
		go_on (world, 2.0);
		g_assert_cmpint (fled, ==, round == 1);
		g_assert_cmpuint (calls, ==, round);
	}
}

/* Killed, taken out and thrown away in its own signal. */
static void
on_died (LrgCreatureComponent *creature,
         const gchar          *cause,
         gpointer              user_data)
{
	LrgWorld3D *world = user_data;

	g_assert_cmpstr (cause, ==, "trap");
	g_assert_true (lrg_world3d_remove_entity (world, lrg_component_get_entity (LRG_COMPONENT (creature))));
}

static void
test_gone (Fixture       *f,
           gconstpointer  data)
{
	LrgLifeComponent *component = lrg_life_component_find (f->world);
	LrgLife          *life = lrg_life_component_get_life (component);

	(void) data;
	go_on (f->world, 0.1);
	g_signal_connect (find_creature (f->world, 0), "died", G_CALLBACK (on_died), f->world);
	g_assert_false (lrg_life_hurt (life, lrg_creature_component_get_id (find_creature (f->world, 0)), 1.0, "trap", 0, NULL));
	go_on (f->world, 0.1);
	g_assert_cmpuint (lrg_life_count (life, NULL), ==, 1);
	g_assert_cmpuint (lrg_life_find (life, "Doe"), ==, 0);
	/* one that is switched off lives no more, and comes back */
	lrg_component_set_enabled (LRG_COMPONENT (find_creature (f->world, 0)), FALSE);
	g_assert_cmpuint (lrg_life_count (life, NULL), ==, 0);
	lrg_component_set_enabled (LRG_COMPONENT (find_creature (f->world, 0)), TRUE);
	go_on (f->world, 0.1);
	g_assert_cmpuint (lrg_life_count (life, NULL), ==, 1);
	/* and without life3d nobody lives */
	lrg_component_set_enabled (LRG_COMPONENT (component), FALSE);
	g_assert_null (lrg_life_component_find (f->world));
	g_assert_cmpuint (lrg_life_count (life, NULL), ==, 0);
	g_assert_null (lrg_creature_component_get_life (find_creature (f->world, 0)));
	go_on (f->world, 0.1);
}

static GBytes *
save_state (LrgWorld3D *world)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_life_component_find (world)), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static void
load_state (LrgWorld3D *world,
            GBytes     *bytes)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
	g_autoptr(GError)         error = NULL;

	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_life_component_find (world)), buffer, &error));
	g_assert_no_error (error);
}

/* Rolled back at any step and played again, all is the same; and so in another copy. */
static void
test_rollback (Fixture       *f,
               gconstpointer  data)
{
	g_autoptr(LrgWorld3D) other = make_world (f);
	guint                 round;

	(void) data;
	g_object_set (lrg_life_component_find (f->world), "deterministic", TRUE, "changing", TRUE, NULL);
	g_object_set (lrg_life_component_find (other), "deterministic", TRUE, "changing", TRUE, NULL);
	(void) add_creature (f->world, "Wolf", "wolf", 40.0f, 10.0f);
	(void) add_creature (other, "Wolf", "wolf", 40.0f, 10.0f);
	go_on (f->world, 1.0);
	for (round = 0; round < 20; round++)
	{
		g_autoptr(GBytes) before = save_state (f->world);
		g_autoptr(GBytes) once = NULL;
		g_autoptr(GBytes) twice = NULL;
		g_autoptr(GBytes) there = NULL;

		go_on (f->world, 1.0);
		once = save_state (f->world);
		load_state (f->world, before);
		go_on (f->world, 1.0);
		twice = save_state (f->world);
		load_state (other, before);
		go_on (other, 1.0);
		there = save_state (other);
		g_assert_true (g_bytes_equal (once, twice));
		g_assert_true (g_bytes_equal (once, there));
	}
	/* one with a weather is none for a level without */
	{
		g_autoptr(GBytes)         bytes = save_state (f->world);
		g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);
		g_autoptr(GError)         error = NULL;

		g_object_set (lrg_life_component_find (other), "changing", FALSE, NULL);
		g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_life_component_find (other)), buffer, &error));
		g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE);
	}
}

/* A saved game, loaded into the level as its file has it. */
static void
test_saved (Fixture       *f,
            gconstpointer  data)
{
	g_autoptr(LrgWorld3D)     other = make_world (f);
	g_autoptr(LrgSaveContext) out = NULL;
	g_autoptr(LrgSaveContext) in = NULL;
	g_autofree gchar         *text = NULL;
	g_autoptr(GError)         error = NULL;
	LrgSaveable              *saveable = LRG_SAVEABLE (lrg_life_component_find (f->world));
	LrgLife                  *life = lrg_life_component_get_life (lrg_life_component_find (f->world));

	(void) data;
	go_on (f->world, 5.0);
	/* the first one dies and is taken away before the game is saved */
	(void) lrg_life_hurt (life, lrg_life_find (life, "Doe"), 1.0, NULL, 0, NULL);
	g_assert_true (lrg_life_remove (life, lrg_life_find (life, "Doe")));
	g_assert_true (lrg_life_set_need (life, lrg_life_find (life, "Doe#2"), LRG_LIFE_NEED_FOOD, 5.0));
	g_assert_true (g_str_has_prefix (lrg_saveable_get_save_id (saveable), "life-"));
	out = lrg_save_context_new_for_save ();
	g_assert_true (lrg_saveable_save (saveable, out, &error));
	g_assert_no_error (error);
	text = lrg_save_context_to_string (out, &error);
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_life_component_find (other)), in, &error));
	go_on (other, 0.05);
	g_assert_cmpfloat_with_epsilon (look_at (other, 1).unfed, 5.0, 0.01);
	g_assert_cmpfloat_with_epsilon (lrg_world_clock_get_hours (lrg_life_component_get_clock (lrg_life_component_find (other))), 12.1, 0.01);
}

static gdouble
find_x (LrgWorld3D *world,
        guint       index)
{
	const LrgLifeReading one = look_at (world, index);

	return one.position[0];
}

/* The ground of the level on one side of its middle, with the wall, to walk on. */
static LrgNavPolyMesh *
bake_ground (void)
{
	g_autoptr(LrgNavBake) bake = lrg_nav_bake_new ();
	g_autoptr(GError)     error = NULL;
	LrgNavPolyMesh       *mesh;
	const gfloat          tris[] = {
		-60, 0, -35,  9, 0, -35,  9, 0, 35,      -60, 0, -35,  9, 0, 35,  -60, 0, 35,
		-20.2f, 3, -20,  -19.8f, 3, -20,  -19.8f, 3, 20,   -20.2f, 3, -20,  -19.8f, 3, 20,  -20.2f, 3, 20,
		-20.2f, 0, -20,  -20.2f, 0, 20,  -20.2f, 3, 20,   -20.2f, 0, -20,  -20.2f, 3, 20,  -20.2f, 3, -20,
		-19.8f, 0, -20,  -19.8f, 0, 20,  -19.8f, 3, 20,   -19.8f, 0, -20,  -19.8f, 3, 20,  -19.8f, 3, -20
	};

	lrg_nav_bake_add_triangles (bake, tris, G_N_ELEMENTS (tris), TRUE);
	mesh = lrg_nav_bake_bake (bake, NULL, NULL, &error);
	g_assert_no_error (error);
	return mesh;
}

/* Eight deer with agents; the third has a tree that counts for itself. */
static LrgWorld3D *
make_herd (Fixture        *f,
           LrgNavPolyMesh *mesh)
{
	static const gchar tree[] = "version: 1\nroot:\n  type: sequence\n  children:\n  - {type: wait, duration: 1.3}\n  - {type: set, key: waited, value: true}\n  - {type: wait, duration: 0.7}\n";
	LrgWorld3D        *world = make_world (f);
	guint              i;

	for (i = 0; i < 6; i++)
		(void) add_creature (world, "Deer", "deer", -8.0f + 3.0f * (gfloat) (i % 3), 4.0f + 3.0f * (gfloat) (i / 3));
	for (i = 0; i < 8; i++)
	{
		LrgEntity3D                     *entity = lrg_component_get_entity (LRG_COMPONENT (find_creature (world, i)));
		g_autoptr(LrgNavAgentComponent)  agent = lrg_nav_agent_component_new ();

		g_object_set (agent, "base-offset", i == 0 ? 1.0f : 0.0f, NULL);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (agent));
		if (i == 2)
		{
			g_autoptr(LrgAiComponent) ai = lrg_ai_component_new ();
			g_autoptr(LrgBtAsset)     asset = lrg_bt_asset_new_from_data (tree, -1, NULL);

			g_object_set (ai, "tree", asset, "use-fixed-update", TRUE, NULL);
			lrg_entity3d_add_component (entity, LRG_COMPONENT (ai));
		}
	}
	lrg_world3d_set_navigation (world, mesh);
	g_object_set (lrg_life_component_find (world), "deterministic", TRUE, NULL);
	return world;
}

/* A herd goes round a wall after its leader, nobody through it; rolled back in the middle
 * of it, its agents and trees too, all is the same again. */
static void
test_herd (Fixture       *f,
           gconstpointer  data)
{
	g_autoptr(LrgNavPolyMesh) mesh = bake_ground ();
	g_autoptr(LrgWorld3D)     world = make_herd (f, mesh);
	g_autoptr(LrgWorld3D)     other = make_herd (f, mesh);
	LrgLife                  *life = lrg_life_component_get_life (lrg_life_component_find (world));
	const gdouble             there[3] = { -42.0, 0.0, 0.0 };
	guint                     seen = 0;
	guint                     ahead = 0;
	guint                     leader;
	guint                     i;
	guint                     k;

	(void) data;
	go_on (world, 10.0);
	leader = look_at (world, 0).herd;
	for (i = 0; i < 8; i++)
		g_assert_cmpuint (look_at (world, i).herd, ==, leader);
	g_assert_true (lrg_life_send (life, leader, there, 2.0));
	for (k = 0; k < 60; k++)
	{
		g_autoptr(GBytes) before = save_state (world);
		g_autoptr(GBytes) once = NULL;
		g_autoptr(GBytes) twice = NULL;
		g_autoptr(GBytes) else_ = NULL;

		go_on (world, 1.0);
		once = save_state (world);
		if (k % 6 == 0)
		{
			load_state (world, before);
			go_on (world, 1.0);
			twice = save_state (world);
			g_assert_true (g_bytes_equal (once, twice));
			load_state (other, before);
			go_on (other, 1.0);
			else_ = save_state (other);
			g_assert_true (g_bytes_equal (once, else_));
		}
		for (i = 0; i < 8; i++)
		{
			const LrgLifeReading one = look_at (world, i);

			g_assert_false (fabs (one.position[0] + 20.0) < 0.2 && fabs (one.position[2]) < 20.0);
			/* it looks to where it walks, though its agent would have it backwards */
			if (k > 5 && hypot (one.velocity[0], one.velocity[2]) > 1.5)
			{
				seen++;
				ahead += one.velocity[0] * one.heading[0] + one.velocity[2] * one.heading[2] > 0.0 ? 1 : 0;
			}
		}
	}
	for (i = 0; i < 8; i++)
		g_assert_cmpfloat (find_x (world, i), <, -20.0);
	g_assert_cmpuint (seen, >, 50);
	g_assert_cmpuint (ahead * 20, >=, seen * 19);
}

/* A game saved after one of them was gone, loaded into the level with all of its agents,
 * and one saved with another tree: the rest is there, where it was. */
static void
test_herd_saved (Fixture       *f,
                 gconstpointer  data)
{
	g_autoptr(LrgNavPolyMesh) mesh = bake_ground ();
	g_autoptr(LrgWorld3D)     world = make_herd (f, mesh);
	g_autoptr(LrgWorld3D)     other = make_herd (f, mesh);
	g_autoptr(LrgBtAsset)     changed = lrg_bt_asset_new_from_data ("version: 1\nroot: {type: wait, duration: 9}\n", -1, NULL);
	LrgLife                  *life = lrg_life_component_get_life (lrg_life_component_find (world));
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autoptr(GBytes)         state = NULL;
	g_autoptr(LrgStateBuffer) buffer = NULL;
	g_autofree gchar         *text = NULL;
	g_autoptr(GError)         error = NULL;
	LrgEntity3D              *entity;
	guint                     i;

	(void) data;
	go_on (world, 5.0);
	entity = lrg_component_get_entity (LRG_COMPONENT (find_creature (world, 7)));
	g_assert_true (lrg_world3d_remove_entity (world, entity));
	go_on (world, 5.0);
	g_assert_cmpuint (lrg_life_count (life, NULL), ==, 7);
	g_assert_true (lrg_saveable_save (LRG_SAVEABLE (lrg_life_component_find (world)), out, &error));
	text = lrg_save_context_to_string (out, &error);
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	go_on (other, 0.1);
	g_object_set (lrg_entity3d_get_component (lrg_component_get_entity (LRG_COMPONENT (find_creature (other, 2))), LRG_TYPE_AI_COMPONENT), "tree", changed, NULL);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_life_component_find (other)), in, &error));
	g_assert_no_error (error);
	go_on (other, 0.05);
	for (i = 0; i < 7; i++)
	{
		const LrgLifeReading one = look_at (world, i);
		const LrgLifeReading is = look_at (other, i);

		g_assert_cmpuint (is.herd, ==, one.herd);
		g_assert_cmpfloat (hypot (one.position[0] - is.position[0], one.position[2] - is.position[2]), <, 0.5);
	}
	/* a state for going back is strict about it */
	state = save_state (world);
	buffer = lrg_state_buffer_new_from_bytes (state);
	g_assert_false (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_life_component_find (other)), buffer, &error));
	g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE);
}

/* Two of them: the first counts, and the second takes over when that goes. */
static void
test_two (Fixture       *f,
          gconstpointer  data)
{
	LrgLifeComponent            *first = lrg_life_component_find (f->world);
	g_autoptr(LrgLifeComponent)  second = lrg_life_component_new ();
	LrgEntity3D                 *entity = lrg_entity3d_new ();

	(void) data;
	lrg_entity3d_add_component (entity, LRG_COMPONENT (second));
	lrg_world3d_add_entity (f->world, entity);
	g_object_unref (entity);
	go_on (f->world, 0.1);
	g_assert_true (lrg_life_component_find (f->world) == first);
	g_assert_cmpuint (lrg_life_count (lrg_life_component_get_life (second), NULL), ==, 0);
	lrg_component_set_enabled (LRG_COMPONENT (first), FALSE);
	go_on (f->world, 0.1);
	g_assert_true (lrg_life_component_find (f->world) == second);
	g_assert_cmpuint (lrg_life_count (lrg_life_component_get_life (second), "deer"), ==, 2);
}

/* What a level says wrongly is said, once, and harms nothing. */
static void
test_wrong (Fixture       *f,
            gconstpointer  data)
{
	LrgLifeComponent     *life = lrg_life_component_find (f->world);
	LrgCreatureComponent *creature;

	(void) data;
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*2026-02-30*is no day*");
	g_object_set (life, "date", "2026-02-30", NULL);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*no climate \"moon\"*");
	g_object_set (life, "climate", "moon", NULL);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*is no wind*");
	g_object_set (life, "wind", "400 3", NULL);
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*no species called \"bear\"*");
	(void) add_creature (f->world, "Bear", "bear", 0.0f, 9.0f);
	go_on (f->world, 0.2);
	g_test_assert_expected_messages ();
	creature = find_creature (f->world, 2);
	g_assert_cmpuint (lrg_creature_component_get_id (creature), ==, 0);
	/* set right it lives */
	g_object_set (creature, "species-path", f->wolf, NULL);
	go_on (f->world, 0.2);
	g_assert_cmpstr (look_at (f->world, 2).species, ==, "wolf");
}

/* An entity that sleeps takes its creature out of the life, or gives up all of them when it
 * is that of the life. */
static void
test_inactive (Fixture       *f,
               gconstpointer  data)
{
	LrgLifeComponent            *first = lrg_life_component_find (f->world);
	g_autoptr(LrgLifeComponent)  second = lrg_life_component_new ();
	LrgEntity3D                 *entity = lrg_entity3d_new ();
	LrgEntity3D                 *deer = lrg_component_get_entity (LRG_COMPONENT (find_creature (f->world, 0)));

	(void) data;
	go_on (f->world, 0.1);
	{
		const guint had = lrg_life_count (lrg_life_component_get_life (first), NULL);

		lrg_entity3d_set_active (deer, FALSE);
		go_on (f->world, 0.1);
		g_assert_cmpuint (lrg_life_count (lrg_life_component_get_life (first), NULL), ==, had - 1);
		lrg_entity3d_set_active (deer, TRUE);
		go_on (f->world, 0.1);
		g_assert_cmpuint (lrg_life_count (lrg_life_component_get_life (first), NULL), ==, had);
		lrg_entity3d_add_component (entity, LRG_COMPONENT (second));
		lrg_world3d_add_entity (f->world, entity);
		g_object_unref (entity);
		lrg_entity3d_set_active (lrg_component_get_entity (LRG_COMPONENT (first)), FALSE);
		go_on (f->world, 0.1);
		g_assert_true (lrg_life_component_find (f->world) == second);
		g_assert_cmpuint (lrg_life_count (lrg_life_component_get_life (first), NULL), ==, 0);
		g_assert_cmpuint (lrg_life_count (lrg_life_component_get_life (second), "deer"), ==, 2);
	}
}

/* Files are looked for beside the level, wherever the game runs. */
static void
test_beside (Fixture       *f,
             gconstpointer  data)
{
	static const gchar text[] =
		"type: level\n"
		"name: beside\n"
		"nodes:\n"
		"  - name: Life\n"
		"    components:\n"
		"      - {type: life3d, props: {species: ' deer.creature.yaml; ;wolf.creature.yaml', bodies: 'deer=deer.rprefab; wolf'}}\n"
		"  - name: Own\n"
		"    components:\n"
		"      - {type: creature3d, props: {species-path: wolf.creature.yaml, routine-path: rounds.routine.yaml}}\n";
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
	g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, text, -1, NULL);
	g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
	g_autofree gchar             *rounds = g_build_filename (f->dir, "rounds.routine.yaml", NULL);
	g_autofree gchar             *prefab = g_build_filename (f->dir, "deer.rprefab", NULL);
	g_autofree gchar             *found = NULL;
	LrgLifeComponent             *life;

	(void) data;
	g_assert_nonnull (level);
	g_assert_true (g_file_set_contents (rounds, "type: routine\nname: rounds\nplans:\n  - {hours: [{at: \"00:00\", do: patrol}]}\n", -1, NULL));
	g_assert_true (g_file_set_contents (prefab, "type: prefab\nname: deer\nnodes:\n  - {name: Deer}\n", -1, NULL));
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, f->dir, NULL));
	go_on (world, 0.1);
	life = lrg_life_component_find (world);
	g_assert_nonnull (lrg_life_get_species (lrg_life_component_get_life (life), "deer"));
	g_assert_cmpstr (look_at (world, 0).species, ==, "wolf");
	g_assert_cmpstr (look_at (world, 0).routine, ==, "rounds");
	g_object_get (life, "bodies", &found, NULL);
	g_assert_true (g_str_has_prefix (found, "deer="));
	{
		g_autofree gchar *path = g_strndup (found + strlen ("deer="), strcspn (found + strlen ("deer="), ";"));

		/* "/tmp/..." here, "C:\\..." elsewhere */
		g_assert_true (g_path_is_absolute (path));
		g_assert_true (g_file_test (path, G_FILE_TEST_IS_REGULAR));
	}
	g_assert_true (g_str_has_suffix (found, "deer.rprefab; wolf"));
	(void) g_unlink (rounds);
	(void) g_unlink (prefab);
}

/* The lamp at the gate shows the wolf below it, until the current goes, or a roof is in
 * between. */
static void
test_lamp (Fixture       *f,
           gconstpointer  data)
{
	g_autofree gchar     *text = g_strdup_printf (
		"type: level\n"
		"name: gate\n"
		"nodes:\n"
		"  - name: Life\n"
		"    components:\n"
		"      - {type: life3d, props: {date: '2026-01-10', hour: 0, species: '%s;%s', seed: 7, wind: '0 0'}}\n"
		"  - name: Ground\n"
		"    transform: {location: [0, -0.5, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: static}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 300, half-extent-y: 0.5, half-extent-z: 300}}\n"
		"  - name: Lamp\n"
		"    transform: {location: [100, 4, 0]}\n"
		"    visual: {kind: light, params: {light_type: point, intensity: 2, range: 12}}\n",
		f->deer, f->wolf);
	g_autofree gchar     *roofed = g_strconcat (text,
		"  - name: Roof\n"
		"    transform: {location: [100, 2.5, 0]}\n"
		"    components:\n"
		"      - {type: rigid-body3d, props: {body-kind: static}}\n"
		"      - {type: collider3d, props: {kind: box, half-extent-x: 3, half-extent-y: 0.1, half-extent-z: 3}}\n", NULL);
	guint                 i;

	(void) data;
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgWorld3D) world = load_level (i == 2 ? roofed : text);
		LrgLife              *life = lrg_life_component_get_life (lrg_life_component_find (world));
		LrgComponent         *lamp = lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Lamp"), LRG_TYPE_LIGHT_COMPONENT);
		LrgLifePercept        seen[4];

		g_assert_nonnull (lamp);
		lrg_component_set_enabled (lamp, FALSE);
		(void) add_creature (world, "Doe", "deer", 0.0f, 0.0f);
		(void) add_creature (world, "Wolf", "wolf", 100.0f, 0.0f);
		g_object_set (find_creature (world, 0), "guided", TRUE, NULL);
		g_object_set (find_creature (world, 1), "guided", TRUE, NULL);
		go_on (world, 0.05);
		g_assert_true (lrg_species_set_number (lrg_life_get_species (life, "deer"), "field", 360.0, NULL));
		g_assert_true (lrg_species_set_number (lrg_life_get_species (life, "deer"), "nose", 1000.0, NULL));
		/* by now the roof is there */
		lrg_component_set_enabled (lamp, i != 1);
		go_on (world, 2.0);
		g_test_message ("%u", i);
		g_assert_cmpint (lrg_life_get_percepts (life, lrg_life_find (life, "Doe"), seen, 4) > 0, ==, i == 0);
	}
}

/* The hills of a landscape are no bodies: a deer stands on them all the same, wherever its
 * level puts it, a wolf behind one is not seen, and a cellar stays a cellar. */
static void
test_land (Fixture       *f,
           gconstpointer  data)
{
	static const gchar land_text[] =
		"type: landscape\nseed: 5\ncells: 256\ncell-size: 4\nhills: 40\nhill-size: 160\nrim: 0\ncalm: 0\ncalm-border: 1\nclearing: 0\nwoods: 0\nfield-size: 0\ngrass: 0\n";
	g_autofree gchar      *file = g_build_filename (f->dir, "hills.landscape.yaml", NULL);
	g_autofree gchar      *text = g_strdup_printf (
		"type: level\n"
		"name: hills\n"
		"nodes:\n"
		"  - name: Life\n"
		"    components:\n"
		"      - {type: life3d, props: {hour: 12, species: '%s;%s', seed: 7, wind: '0 0'}}\n"
		"  - name: Land\n"
		"    components:\n"
		"      - {type: landscape3d, props: {landscape-path: '%s'}}\n"
		"  - name: Doe\n"
		"    transform: {location: [0, 500, 0]}\n"
		"    components:\n"
		"      - {type: creature3d, props: {species: deer}}\n",
		f->deer, f->wolf, file);
	g_autoptr(LrgWorld3D)  world = NULL;
	g_autoptr(LrgWorld3D)  second = NULL;
	LrgLandscapeComponent *land;
	LrgLife               *life;
	LrgLifePercept         seen[8];
	gdouble                hidden[2][3] = { { 0.0 } };
	gdouble                open[2][3] = { { 0.0 } };
	gboolean               has_hidden = FALSE;
	gboolean               has_open = FALSE;
	gfloat                 lowest = G_MAXFLOAT;
	gfloat                 highest = -G_MAXFLOAT;
	guint                  i;

	(void) data;
	g_assert_true (g_file_set_contents (file, land_text, -1, NULL));
	world = load_level (text);
	land = LRG_LANDSCAPE_COMPONENT (lrg_entity3d_get_component (lrg_world3d_find_by_name (world, "Land"), LRG_TYPE_LANDSCAPE_COMPONENT));
	life = lrg_life_component_get_life (lrg_life_component_find (world));

	/* it was half a kilometre up; then it walks over the hills */
	go_on (world, 0.1);
	{
		static const gdouble far_off[3] = { 180.0, 0.0, 60.0 };

		g_assert_true (lrg_life_send (life, lrg_life_find (life, "Doe"), far_off, 6.0));
	}
	for (i = 0; i < 60 * 20; i++)
	{
		const LrgLifeReading doe = look_at (world, 0);
		gfloat               y = -1000.0f;

		g_assert_true (lrg_landscape_component_height_at (land, (gfloat) doe.position[0], (gfloat) doe.position[2], &y));
		g_assert_cmpfloat_with_epsilon (doe.position[1], (gdouble) y, 1e-3);
		lowest = MIN (lowest, y);
		highest = MAX (highest, y);
		lrg_world3d_step (world, STEP);
	}
	g_test_message ("from %.1f m to %.1f m", (gdouble) lowest, (gdouble) highest);
	g_assert_cmpfloat (highest - lowest, >, 3.0f);

	/* two places with a hill between them, and two without one */
	for (i = 0; i < 4000 && !(has_hidden && has_open); i++)
	{
		const gfloat x = (gfloat) (i % 63) * 6.0f - 190.0f;
		const gfloat z = (gfloat) (i / 63) * 6.0f - 190.0f;
		gfloat       a;
		gfloat       b;
		gfloat       between = -G_MAXFLOAT;
		gfloat       under = -G_MAXFLOAT;
		guint        k;

		g_assert_true (lrg_landscape_component_height_at (land, x, z, &a));
		g_assert_true (lrg_landscape_component_height_at (land, x + 80.0f, z, &b));
		for (k = 1; k < 20; k++)
		{
			gfloat y;

			g_assert_true (lrg_landscape_component_height_at (land, x + 4.0f * (gfloat) k, z, &y));
			between = MAX (between, y - MAX (a, b));
			under = MAX (under, y - (a + (b - a) * (gfloat) k / 20.0f));
		}
		if (!has_hidden && between > 5.0f)
		{
			has_hidden = TRUE;
			hidden[0][0] = (gdouble) x;
			hidden[1][0] = (gdouble) x + 80.0;
			hidden[0][2] = hidden[1][2] = (gdouble) z;
			hidden[0][1] = (gdouble) a;
			hidden[1][1] = (gdouble) b;
		}
		if (!has_open && under < 0.2f)
		{
			has_open = TRUE;
			open[0][0] = (gdouble) x;
			open[1][0] = (gdouble) x + 80.0;
			open[0][2] = open[1][2] = (gdouble) z;
			open[0][1] = (gdouble) a;
			open[1][1] = (gdouble) b;
		}
	}
	g_assert_true (has_hidden && has_open);
	g_assert_true (lrg_species_set_number (lrg_life_get_species (life, "deer"), "field", 360.0, NULL));
	(void) add_creature (world, "Wolf", "wolf", 0.0f, 0.0f);
	g_object_set (find_creature (world, 0), "guided", TRUE, NULL);
	g_object_set (find_creature (world, 1), "guided", TRUE, NULL);
	go_on (world, 0.1);
	{
		const guint doe = lrg_life_find (life, "Doe");
		const guint wolf = lrg_life_find (life, "Wolf");

		for (i = 0; i < 2; i++)
		{
			gdouble (*at)[3] = i == 0 ? hidden : open;
			gfloat   place[2][3];
			guint    k;

			for (k = 0; k < 6; k++)
				place[k / 3][k % 3] = (gfloat) at[k / 3][k % 3];
			lrg_entity3d_set_world_position (lrg_life_component_find_creature (lrg_life_component_find (world), doe), place[0]);
			lrg_entity3d_set_world_position (lrg_life_component_find_creature (lrg_life_component_find (world), wolf), place[1]);
			go_on (world, 40.0);
			g_test_message ("%u: %u noticed", i, lrg_life_get_percepts (life, doe, seen, 8));
			g_assert_cmpuint (lrg_life_get_percepts (life, doe, seen, 8) > 0 && seen[0].age < 1.0, ==, i);
		}
	}

	/* a floor under the land is stood on by whoever is at it */
	{
		g_auto(GStrv)     parts = g_strsplit (text, "[0, 500, 0]", 2);
		g_autofree gchar *under = g_strconcat (parts[0], "[0, -99.5, 0]", parts[1],
			"  - name: Cellar\n"
			"    transform: {location: [0, -100, 0]}\n"
			"    components:\n"
			"      - {type: rigid-body3d, props: {body-kind: static}}\n"
			"      - {type: collider3d, props: {kind: box, half-extent-x: 5, half-extent-y: 0.5, half-extent-z: 5}}\n", NULL);

		second = load_level (under);
	}
	go_on (second, 0.5);
	g_assert_cmpfloat_with_epsilon (look_at (second, 0).position[1], -99.5, 1e-3);
	(void) g_unlink (file);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
#define ADD(name, func) g_test_add ("/life-level/" name, Fixture, NULL, set_up, func, tear_down)
	ADD ("level", test_level);
	ADD ("wall", test_wall);
	ADD ("gone", test_gone);
	ADD ("rollback", test_rollback);
	ADD ("saved", test_saved);
	ADD ("herd", test_herd);
	ADD ("herd-saved", test_herd_saved);
	ADD ("two", test_two);
	ADD ("inactive", test_inactive);
	ADD ("wrong", test_wrong);
	ADD ("beside", test_beside);
	ADD ("lamp", test_lamp);
	ADD ("land", test_land);
#undef ADD
	return g_test_run ();
}
