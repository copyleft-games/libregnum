/* test-place-level.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Beds, workplaces and doors in a level: who opens them, who is sent away, the lamp over the
 * oven, and all of it saved.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STEP (1.0f / 60.0f)

static const gchar routine_text[] =
	"type: routine\n"
	"name: baker\n"
	"breaks: {food: 1, water: 1, warmth: 1}\n"
	"plans:\n"
	"- hours:\n"
	"  - {at: \"04:00\", do: bake, place: Oven}\n"
	"  - {at: \"12:00\", do: sleep}\n";

/* Tom at 0, an oven behind a door along z, a bed on the other side.  An hour takes 20 s. */
static const gchar level_text[] =
	"type: level\n"
	"name: place-test\n"
	"nodes:\n"
	"  - name: Life\n"
	"    components:\n"
	"      - {type: life3d, props: {hour: 5, day-length: 480, wind: '0 0'}}\n"
	"  - name: Tom\n"
	"    components:\n"
	"      - {type: creature3d, props: {species: person, routine-path: '%s'}}\n"
	"  - name: House\n"
	"    transform: {location: [0, 0, 6], rotation: [0, 3.14159265, 0]}\n"
	"    children:\n"
	"      - name: Door\n"
	"        transform: {location: [-0.45, 0, 0]}\n"
	"        components:\n"
	"          - {type: door3d}\n"
	"  - name: Oven\n"
	"    transform: {location: [0, 0, 12]}\n"
	"    components:\n"
	"      - {type: place3d, props: {kind: oven, turns-on: 'Nothing; Switch'}}\n"
	"  - name: Bed\n"
	"    transform: {location: [0, 0, -8]}\n"
	"    components:\n"
	"      - {type: place3d}\n"
	"  - name: Bed\n"
	"    transform: {location: [0, 0, -30]}\n"
	"    components:\n"
	"      - {type: place3d, props: {owner: Ann}}\n"
	"  - name: Grid\n"
	"    components:\n"
	"      - {type: electric3d}\n"
	"      - {type: power-source3d}\n"
	"  - name: Switch\n"
	"    components:\n"
	"      - {type: switch3d, props: {from: Grid, closed: false}}\n";

typedef struct
{
	gchar            *file;
	LrgWorld3D       *world;
	LrgLife          *life;
	LrgDoorComponent *door;
} Fixture;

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
	return world;
}

static gpointer
find (LrgWorld3D  *world,
      const gchar *name,
      GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);
	gpointer     component;

	g_assert_nonnull (entity);
	component = lrg_entity3d_get_component (entity, type);
	g_assert_nonnull (component);
	return component;
}

static void
set_up (Fixture       *f,
        gconstpointer  data)
{
	gint fd = g_file_open_tmp ("lrg-XXXXXX.routine.yaml", &f->file, NULL);

	(void) data;
	g_assert_cmpint (fd, >=, 0);
	(void) g_close (fd, NULL);
	g_assert_true (g_file_set_contents (f->file, routine_text, -1, NULL));
	f->world = make_world (f);
	f->life = lrg_life_component_get_life (lrg_life_component_find (f->world));
	f->door = find (f->world, "Door", LRG_TYPE_DOOR_COMPONENT);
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

static void
go_on (LrgWorld3D *world,
       gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds / (gdouble) STEP + 0.5); i++)
		lrg_world3d_step (world, STEP);
}

static LrgLifeReading
look_at_tom (LrgWorld3D *world)
{
	LrgLifeReading reading;

	g_assert_true (lrg_creature_component_read (find (world, "Tom", LRG_TYPE_CREATURE_COMPONENT), &reading));
	return reading;
}

static void
on_told (GObject  *from,
         gpointer  user_data)
{
	(void) from;
	(*(guint *) user_data)++;
}

static void
on_refused (LrgDoorComponent *door,
            guint             id,
            gpointer          user_data)
{
	(void) door;
	g_assert_cmpuint (id, !=, 0);
	(*(guint *) user_data)++;
}

/* To work, the door opens and closes behind it, the lamp goes on; at noon to bed. */
static void
test_day (Fixture       *f,
          gconstpointer  data)
{
	LrgPlaceComponent        *oven = find (f->world, "Oven", LRG_TYPE_PLACE_COMPONENT);
	LrgPlaceComponent        *bed = find (f->world, "Bed", LRG_TYPE_PLACE_COMPONENT);
	LrgElectricPartComponent *lamp = find (f->world, "Switch", LRG_TYPE_ELECTRIC_PART_COMPONENT);
	LrgEntity3D              *entity = lrg_component_get_entity (LRG_COMPONENT (f->door));
	guint                     opened = 0;
	guint                     closed = 0;
	guint                     came = 0;
	guint                     went = 0;
	gfloat                    closed_at[4];
	gfloat                    turned[4];
	guint                     i;

	(void) data;
	lrg_entity3d_get_rotation (entity, closed_at);
	g_signal_connect (f->door, "opened", G_CALLBACK (on_told), &opened);
	g_signal_connect (f->door, "closed", G_CALLBACK (on_told), &closed);
	g_signal_connect (oven, "occupied", G_CALLBACK (on_told), &came);
	g_signal_connect (oven, "vacated", G_CALLBACK (on_told), &went);
	g_assert_cmpuint (lrg_place_component_get_id (oven), ==, 0);
	for (i = 0; i < 1200 && opened == 0; i++)
	{
		const LrgLifeReading tom = i > 0 ? look_at_tom (f->world) : (LrgLifeReading) { 0 };

		/* never through a closed door */
		if (i > 0 && lrg_door_component_get_openness (f->door) < 0.8)
			g_assert_cmpfloat (tom.position[2], <, 6.0);
		go_on (f->world, (gdouble) STEP);
	}
	g_assert_cmpuint (opened, ==, 1);
	lrg_entity3d_get_rotation (entity, turned);
	/* a quarter turn */
	g_assert_cmpfloat_with_epsilon (fabs ((gdouble) (closed_at[0] * turned[0] + closed_at[1] * turned[1] + closed_at[2] * turned[2] + closed_at[3] * turned[3])), G_SQRT2 / 2.0, 1e-4);
	g_assert_false (lrg_electric_part_component_get_closed (lamp));
	go_on (f->world, 15.0);
	g_assert_cmpuint (closed, ==, 1);
	g_assert_cmpfloat (lrg_door_component_get_openness (f->door), ==, 0.0);
	lrg_entity3d_get_rotation (entity, turned);
	for (i = 0; i < 4; i++)
		g_assert_cmpfloat_with_epsilon (turned[i], closed_at[i], 1e-6);
	g_assert_cmpstr (look_at_tom (f->world).task, ==, "bake");
	g_assert_cmpuint (came, ==, 1);
	g_assert_cmpuint (lrg_place_component_get_n_users (oven), ==, 1);
	g_assert_true (lrg_electric_part_component_get_closed (lamp));
	g_assert_true (lrg_world_clock_set_date (lrg_life_component_get_clock (lrg_life_component_find (f->world)), 2026, 6, 15, 13.0));
	go_on (f->world, 30.0);
	g_assert_cmpuint (went, ==, 1);
	g_assert_false (lrg_electric_part_component_get_closed (lamp));
	g_assert_cmpuint (opened, ==, 2);
	/* its own bed is none of Ann's */
	g_assert_cmpuint (look_at_tom (f->world).place, ==, lrg_place_component_get_id (bed));
	g_assert_cmpuint (lrg_place_component_get_n_users (bed), ==, 1);
}

/* Locked: it comes, turns away, and comes again after an hour of the game. */
static void
test_locked (Fixture       *f,
             gconstpointer  data)
{
	LrgPlaceComponent *oven = find (f->world, "Oven", LRG_TYPE_PLACE_COMPONENT);
	guint              refused = 0;
	guint              had;
	guint              i;

	(void) data;
	g_object_set (f->door, "locked", TRUE, NULL);
	g_assert_false (lrg_door_component_open (f->door));
	g_signal_connect (f->door, "refused", G_CALLBACK (on_refused), &refused);
	for (i = 0; i < 1200 && refused == 0; i++)
		go_on (f->world, (gdouble) STEP);
	g_assert_cmpuint (refused, >, 0);
	go_on (f->world, 2.0);
	g_assert_null (look_at_tom (f->world).task);
	g_assert_cmpfloat (lrg_door_component_get_openness (f->door), ==, 0.0);
	g_assert_cmpfloat (look_at_tom (f->world).position[2], <, 6.0);
	g_object_set (f->door, "locked", FALSE, NULL);
	go_on (f->world, 45.0);
	g_assert_cmpuint (look_at_tom (f->world).place, ==, lrg_place_component_get_id (oven));
	g_assert_cmpuint (lrg_place_component_get_n_users (oven), ==, 1);
	/* one that is not for it is as good as locked */
	had = refused;
	g_assert_true (lrg_world_clock_set_date (lrg_life_component_get_clock (lrg_life_component_find (f->world)), 2026, 6, 15, 13.0));
	g_object_set (f->door, "opens-for", "dog; Ann", NULL);
	go_on (f->world, 10.0);
	g_assert_cmpuint (refused, >, had);
	g_assert_cmpfloat (look_at_tom (f->world).position[2], >, 6.0);
	g_object_set (f->door, "opens-for", "dog; Tom", NULL);
	go_on (f->world, 45.0);
	g_assert_cmpfloat (look_at_tom (f->world).position[2], <, 6.0);
}

/* By hand, without anybody near: open, wide until it is closed, sliding. */
static void
test_by_hand (Fixture       *f,
              gconstpointer  data)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (f->door));
	gfloat       at[3];
	gfloat       to[3];

	(void) data;
	lrg_component_set_enabled (find (f->world, "Tom", LRG_TYPE_CREATURE_COMPONENT), FALSE);
	g_assert_true (lrg_door_component_open (f->door));
	go_on (f->world, 1.0);
	g_assert_cmpfloat (lrg_door_component_get_openness (f->door), ==, 1.0);
	go_on (f->world, 3.0);
	g_assert_cmpfloat (lrg_door_component_get_openness (f->door), ==, 0.0);
	lrg_entity3d_get_position (entity, at);
	g_object_set (f->door, "stays", 0.0, "turn", 0.0, "slide-x", 2.0, "slide-y", 1.0, "seconds", 0.0, NULL);
	g_assert_true (lrg_door_component_open (f->door));
	go_on (f->world, 60.0);
	g_assert_cmpfloat (lrg_door_component_get_openness (f->door), ==, 1.0);
	lrg_entity3d_get_position (entity, to);
	g_assert_cmpfloat_with_epsilon (to[0] - at[0], 2.0f, 1e-5);
	g_assert_cmpfloat_with_epsilon (to[1] - at[1], 1.0f, 1e-5);
	lrg_door_component_close (f->door);
	go_on (f->world, 0.1);
	g_assert_cmpfloat (lrg_door_component_get_openness (f->door), ==, 0.0);
	/* locked while it is open it closes */
	g_assert_true (lrg_door_component_open (f->door));
	go_on (f->world, 0.1);
	g_object_set (f->door, "locked", TRUE, NULL);
	go_on (f->world, 0.1);
	g_assert_cmpfloat (lrg_door_component_get_openness (f->door), ==, 0.0);
}

/* A place moves with its entity, changes, is taken away and used up. */
static void
test_places (Fixture       *f,
             gconstpointer  data)
{
	LrgPlaceComponent           *oven = find (f->world, "Oven", LRG_TYPE_PLACE_COMPONENT);
	LrgEntity3D                 *entity = lrg_component_get_entity (LRG_COMPONENT (oven));
	g_autoptr(LrgPlaceComponent) made = lrg_place_component_new ("grass");
	LrgLifePlace                 is;
	guint                        id;

	(void) data;
	go_on (f->world, 0.1);
	id = lrg_place_component_get_id (oven);
	g_assert_true (lrg_life_get_place (f->life, id, &is));
	g_assert_cmpstr (is.kind, ==, "oven");
	g_assert_cmpstr (is.name, ==, "Oven");
	g_assert_cmpuint (lrg_life_find_place (f->life, "Oven"), ==, id);
	g_assert_cmpuint (lrg_life_find_place (f->life, "Bed#2"), !=, 0);
	g_assert_cmpuint (lrg_life_find_place (f->life, "Kiln"), ==, 0);
	lrg_entity3d_set_position_xyz (entity, 3.0f, 0.0f, 4.0f);
	go_on (f->world, 0.1);
	g_assert_true (lrg_life_get_place (f->life, id, &is));
	g_assert_cmpfloat (is.position[0], ==, 3.0);
	g_assert_false (lrg_life_move_place (f->life, id, (const gdouble[3]) { NAN, 0.0, 0.0 }));
	g_assert_false (lrg_life_move_place (f->life, 9999, is.position));
	/* another kind is another place of the same name */
	g_object_set (oven, "kind", "kiln", NULL);
	g_assert_cmpuint (lrg_life_find_place (f->life, "Oven"), ==, 0);
	go_on (f->world, 0.1);
	g_assert_true (lrg_life_get_place (f->life, lrg_place_component_get_id (oven), &is));
	g_assert_cmpstr (is.kind, ==, "kiln");
	lrg_component_set_enabled (LRG_COMPONENT (oven), FALSE);
	g_assert_cmpuint (lrg_life_find_place (f->life, "Oven"), ==, 0);
	g_assert_cmpuint (lrg_place_component_get_id (oven), ==, 0);
	lrg_component_set_enabled (LRG_COMPONENT (oven), TRUE);
	go_on (f->world, 0.1);
	g_assert_cmpuint (lrg_life_find_place (f->life, "Oven"), !=, 0);
	/* somebody else takes it out of the life: it is not put in again */
	g_assert_true (lrg_life_remove_place (f->life, lrg_place_component_get_id (oven)));
	go_on (f->world, 0.1);
	g_assert_cmpuint (lrg_place_component_get_id (oven), ==, 0);
	g_assert_cmpuint (lrg_life_find_place (f->life, "Oven"), ==, 0);
	/* a routine by name, none, and one that is not there */
	{
		LrgCreatureComponent *tom = find (f->world, "Tom", LRG_TYPE_CREATURE_COMPONENT);

		g_object_set (tom, "routine-path", NULL, "routine", "worker", NULL);
		g_assert_cmpstr (look_at_tom (f->world).routine, ==, "worker");
		g_object_set (tom, "routine", NULL, NULL);
		g_assert_null (look_at_tom (f->world).routine);
		g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*no routine called*");
		g_object_set (tom, "routine", "nobody", NULL);
		g_test_assert_expected_messages ();
	}
	/* one that cannot be is said once */
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*there can be no such place*");
	g_object_set (oven, "kind", "", NULL);
	go_on (f->world, 0.1);
	g_test_assert_expected_messages ();
	{
		g_autofree gchar *kind = NULL;

		g_object_get (made, "kind", &kind, NULL);
		g_assert_cmpstr (kind, ==, "grass");
	}
}

static GBytes *
save (LrgWorld3D *world)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();

	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (lrg_life_component_find (world)), buffer);
	return lrg_state_buffer_to_bytes (buffer);
}

static gboolean
load (LrgWorld3D  *world,
      GBytes      *bytes,
      GError     **error)
{
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new_from_bytes (bytes);

	return lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (lrg_life_component_find (world)), buffer, error);
}

/* Loaded into another level of the same file at any time it goes on the same. */
static void
test_saved (Fixture       *f,
            gconstpointer  data)
{
	g_autoptr(LrgWorld3D) other = make_world (f);
	g_autoptr(GError)     error = NULL;
	guint                 i;

	(void) data;
	go_on (other, 0.1);
	for (i = 0; i < 40; i++)
	{
		g_autoptr(GBytes) state = NULL;
		g_autoptr(GBytes) one = NULL;
		g_autoptr(GBytes) two = NULL;

		if (i == 25)
			g_assert_true (lrg_life_remove_place (f->life, lrg_life_find_place (f->life, "Bed#2")));
		go_on (f->world, 0.4);
		state = save (f->world);
		g_assert_true (load (other, state, &error));
		g_assert_no_error (error);
		go_on (f->world, 0.3);
		go_on (other, 0.3);
		one = save (f->world);
		two = save (other);
		g_assert_true (g_bytes_equal (one, two));
	}
	/* another number of doors is another level */
	{
		g_autoptr(GBytes)           state = save (f->world);
		g_autoptr(LrgDoorComponent) more = lrg_door_component_new ();

		lrg_entity3d_add_component (lrg_world3d_find_by_name (other, "Oven"), LRG_COMPONENT (more));
		g_assert_false (load (other, state, &error));
		g_assert_error (error, LRG_LIFE_ERROR, LRG_LIFE_ERROR_STATE);
		g_clear_error (&error);
	}
	/* a saved game goes into it all the same */
	{
		g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
		g_autoptr(LrgSaveContext) in = NULL;
		g_autofree gchar         *text = NULL;

		g_assert_true (lrg_saveable_save (LRG_SAVEABLE (lrg_life_component_find (f->world)), out, NULL));
		text = lrg_save_context_to_string (out, NULL);
		in = lrg_save_context_new_for_load (text, &error);
		g_assert_no_error (error);
		g_assert_true (lrg_saveable_load (LRG_SAVEABLE (lrg_life_component_find (other)), in, &error));
		go_on (other, 0.05);
		g_assert_cmpuint (lrg_life_find_place (lrg_life_component_get_life (lrg_life_component_find (other)), "Oven"), !=, 0);
		g_assert_cmpstr (look_at_tom (other).task, ==, look_at_tom (f->world).task);
	}
}

static void
on_occupied (LrgPlaceComponent *place,
             gpointer           user_data)
{
	LrgEntity3D *entity = lrg_component_get_entity (LRG_COMPONENT (place));

	lrg_world3d_remove_entity (user_data, entity);
}

static void
on_opened (LrgDoorComponent *door,
           gpointer          user_data)
{
	lrg_world3d_remove_entity (user_data, lrg_component_get_entity (LRG_COMPONENT (door)));
}

/* Doors and places that go in their own signals. */
static void
test_gone (Fixture       *f,
           gconstpointer  data)
{
	(void) data;
	g_signal_connect (f->door, "opened", G_CALLBACK (on_opened), f->world);
	g_signal_connect (find (f->world, "Oven", LRG_TYPE_PLACE_COMPONENT), "occupied", G_CALLBACK (on_occupied), f->world);
	go_on (f->world, 25.0);
	g_assert_null (lrg_world3d_find_by_name (f->world, "Door"));
	g_assert_null (lrg_world3d_find_by_name (f->world, "Oven"));
	g_assert_null (look_at_tom (f->world).task);
}

/* An oven that is switched off while somebody bakes: the lamp over it goes out. */
static void
test_switched_off (Fixture       *f,
                   gconstpointer  data)
{
	LrgPlaceComponent        *oven = find (f->world, "Oven", LRG_TYPE_PLACE_COMPONENT);
	LrgElectricPartComponent *lamp = find (f->world, "Switch", LRG_TYPE_ELECTRIC_PART_COMPONENT);
	guint                     came = 0;
	guint                     went = 0;

	(void) data;
	g_signal_connect (oven, "occupied", G_CALLBACK (on_told), &came);
	g_signal_connect (oven, "vacated", G_CALLBACK (on_told), &went);
	go_on (f->world, 25.0);
	g_assert_cmpuint (came, ==, 1);
	g_assert_true (lrg_electric_part_component_get_closed (lamp));
	lrg_component_set_enabled (LRG_COMPONENT (oven), FALSE);
	g_assert_cmpuint (went, ==, 1);
	g_assert_false (lrg_electric_part_component_get_closed (lamp));
	go_on (f->world, 0.5);
	g_assert_cmpuint (went, ==, 1);
}

/* One that is sent through a locked door knocks once, not in every step. */
static void
test_knocks (Fixture       *f,
             gconstpointer  data)
{
	const gdouble behind[3] = { 0.0, 0.0, 11.0 };
	guint         tom;
	guint         refused = 0;
	guint         i;

	(void) data;
	go_on (f->world, 0.1);
	tom = lrg_life_find (f->life, "Tom");
	g_object_set (f->door, "locked", TRUE, NULL);
	g_signal_connect (f->door, "refused", G_CALLBACK (on_refused), &refused);
	g_assert_true (lrg_life_send (f->life, tom, behind, 1.4));
	for (i = 0; i < 1200 && refused == 0; i++)
		go_on (f->world, (gdouble) STEP);
	g_assert_cmpuint (refused, ==, 1);
	go_on (f->world, 5.0);
	g_assert_cmpfloat (look_at_tom (f->world).position[2], <, 6.0);
	g_assert_cmpuint (refused, <, 5);
}

/* A door that is taken down in one place and hung in another opens there. */
static void
test_hung_elsewhere (Fixture       *f,
                     gconstpointer  data)
{
	LrgEntity3D  *entity = lrg_component_get_entity (LRG_COMPONENT (f->door));
	const gfloat  there[3] = { 3.0f, 0.0f, 0.0f };
	gfloat        is[3];
	guint         i;

	(void) data;
	go_on (f->world, 0.1);
	lrg_entity3d_set_position (entity, there);
	g_object_set (f->door, "opens-for", "", NULL);
	g_assert_true (lrg_door_component_open (f->door));
	go_on (f->world, 0.3);
	g_assert_cmpfloat (lrg_door_component_get_openness (f->door), >, 0.0);
	lrg_entity3d_get_position (entity, is);
	for (i = 0; i < 3; i++)
		g_assert_cmpfloat_with_epsilon (is[i], there[i], 1e-5f);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
#define ADD(name, func) g_test_add ("/place-level/" name, Fixture, NULL, set_up, func, tear_down)
	ADD ("day", test_day);
	ADD ("locked", test_locked);
	ADD ("by-hand", test_by_hand);
	ADD ("places", test_places);
	ADD ("saved", test_saved);
	ADD ("gone", test_gone);
	ADD ("switched-off", test_switched_off);
	ADD ("knocks", test_knocks);
	ADD ("hung-elsewhere", test_hung_elsewhere);
#undef ADD
	return g_test_run ();
}
