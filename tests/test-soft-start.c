/* test-soft-start.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * examples/data/soft: the level that docs/modules/soft/start.org has word for word, played,
 * and the one with a blanket on somebody.
 */

#include <libregnum.h>
#include <math.h>
#include <string.h>

#define STEP (1.0f / 60.0f)

static gpointer
part_of (LrgWorld3D  *world,
         const gchar *name,
         GType        type)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return lrg_entity3d_get_component (entity, type);
}

static LrgWorld3D *
open_level (const gchar *path)
{
	LrgWorld3D           *world = lrg_world3d_new ();
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgLevel)   level = lrg_level_load_world3d (path, world, &error);
	g_autoptr(GPtrArray)  people = NULL;
	guint                 i;

	g_assert_no_error (error);
	g_assert_nonnull (level);
	lrg_world3d_ensure_physics (world);
	people = lrg_world3d_get_components_of_type (world, LRG_TYPE_PERSON_COMPONENT);
	g_assert_cmpuint (people->len, ==, 1);
	for (i = 0; i < people->len; i++)
		g_object_set (g_ptr_array_index (people, i), "wait", TRUE, NULL);
	return world;
}

/* the page shows the file that is in the repository, and no other */
static void
test_page (void)
{
	g_autofree gchar *file = NULL, *page = NULL;
	g_autoptr(GError) error = NULL;
	const gchar      *text;

	g_assert_true (g_file_get_contents ("../examples/data/soft/first.rlevel", &file, NULL, &error));
	g_assert_true (g_file_get_contents ("../docs/modules/soft/start.org", &page, NULL, &error));
	text = strstr (file, "type: level");
	g_assert_nonnull (text);
	g_assert_nonnull (strstr (page, text));
}

/* Somebody with long hair is hit by a sack that hangs from the level, steps back and lies on
 * the bed in the end, on the mattress and not in it. */
static void
test_first (void)
{
	g_autoptr(LrgWorld3D) world = open_level ("../examples/data/soft/first.rlevel");
	LrgPersonComponent   *person = part_of (world, "Robin", LRG_TYPE_PERSON_COMPONENT);
	LrgLivingComponent   *living = part_of (world, "Robin", LRG_TYPE_LIVING_COMPONENT);
	LrgCushionComponent  *mattress = part_of (world, "Mattress", LRG_TYPE_CUSHION_COMPONENT);
	gfloat                head[3], load = 0.0f, most = 0.0f, mean = 0.0f;
	gboolean              stepped = FALSE;
	guint                 i;

	g_assert_nonnull (person);
	g_assert_nonnull (living);
	g_assert_nonnull (mattress);
	for (i = 0; i < 60 * 6; i++)
	{
		LrgLivingBody *body;

		lrg_world3d_step (world, STEP);
		body = lrg_living_component_get_body (living);
		stepped = stepped || (body != NULL && lrg_living_body_get_state (body) == LRG_LIVING_STEPS);
		g_object_get (mattress, "load", &load, NULL);
		most = MAX (most, load);
		if (i >= 60 * 5)
			mean += load / 60.0f;
		g_assert_true (lrg_person_component_get_bone_position (person, "head", head));
		g_assert_true (isfinite (head[0]) && isfinite (head[1]) && isfinite (head[2]));
	}
	g_test_message ("the head at %.2f %.2f %.2f; %.0f N on the mattress in the last second, at most %.0f", head[0], head[1], head[2], mean, most);
	g_assert_true (stepped);
	g_assert_cmpint (lrg_living_body_get_state (lrg_living_component_get_body (living)), ==, LRG_LIVING_LIES);
	/* over the bed, whose top is at 0.48 */
	g_assert_cmpfloat (head[0], <, -0.5f);
	g_assert_cmpfloat (head[0], >, -1.7f);
	g_assert_cmpfloat (head[1], >, 0.45f);
	g_assert_cmpfloat (head[1], <, 0.80f);
	/* 68 kg are 667 N, the legs hang down; what it presses against its bedstead counts as well */
	g_assert_cmpfloat (mean, >, 350.0f);
}

/* without the line "materials:" nobody falls */
static void
test_off (void)
{
	g_autoptr(LrgWorld3D) world = open_level ("../examples/data/soft/first.rlevel");
	gfloat                head[3];
	guint                 i;

	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), LRG_SUBSTANCE_PARTS_ALL, LRG_SUBSTANCE_SWITCH_OFF);
	for (i = 0; i < 60 * 3; i++)
		lrg_world3d_step (world, STEP);
	g_assert_null (lrg_living_component_get_body (part_of (world, "Robin", LRG_TYPE_LIVING_COMPONENT)));
	g_assert_true (lrg_person_component_get_bone_position (part_of (world, "Robin", LRG_TYPE_PERSON_COMPONENT), "head", head));
	g_assert_cmpfloat (head[1], >, 1.3f);
}

/* The blanket of skin.rlevel stays on somebody who lies there, as large as it was made. */
static void
test_skin (void)
{
	g_autoptr(LrgWorld3D) world = open_level ("../examples/data/soft/skin.rlevel");
	LrgCloth             *cloth;
	gfloat                low[3], high[3];
	guint                 i;

	for (i = 0; i < 60 * 6; i++)
		lrg_world3d_step (world, STEP);
	cloth = lrg_cloth_component_get_cloth (part_of (world, "Blanket", LRG_TYPE_CLOTH_COMPONENT));
	g_assert_nonnull (cloth);
	g_assert_true (lrg_cloth_get_bounds (cloth, low, high));
	g_test_message ("1.5 by 1.5 m of blanket cover %.2f by %.2f, from %.2f to %.2f m", high[0] - low[0], high[2] - low[2], low[1], high[1]);
	g_assert_cmpfloat (high[0] - low[0], >, 1.25f);
	g_assert_cmpfloat (high[0] - low[0], <, 1.65f);
	/* over the bench, whose top is at 0.48 */
	g_assert_cmpfloat (high[1], >, 0.65f);
	g_assert_cmpfloat (high[1], <, 0.95f);
}

typedef struct
{
	guint sounds, knocks;
} Heard;

static void
on_sound (LrgAirSoundBus *bus,
          gpointer        sound,
          Heard          *heard)
{
	(void) bus;
	(void) sound;
	heard->sounds++;
}

static void
on_contact (LrgDynamicsWorld         *physics,
            const LrgDynamicsContact *contact,
            Heard                    *heard)
{
	(void) physics;
	heard->knocks += contact->relative_speed > 0.6f;
}

/* Somebody limp falls through empty space, and with a floor below: their limbs strike each
 * other in silence, the floor is heard. */
static void
test_own_limbs (void)
{
	guint floor;

	for (floor = 0; floor < 2; floor++)
	{
		g_autofree gchar *text = g_strdup_printf (
			"type: level\nname: limp\ndefault_view: 3d\nmaterials: {living: on, weight: on, impacts: on}\nnodes:\n"
			"  - name: Contacts\n    components: [{type: air-contacts3d}]\n"
			"%s"
			"  - name: Sam\n    transform: {location: [0, 1.0, 0]}\n    components:\n"
			"      - {type: person3d, props: {person-path: ../wound/shirt.person.yaml}}\n"
			"      - {type: living3d, props: {strength: 0}}\n",
			floor ? "  - name: Floor\n    transform: {location: [0, -0.1, 0]}\n    physics: {body: static, shapes: [{kind: box, half_extents: [4, 0.1, 4]}]}\n    components: [{type: weight3d, props: {made-of: oak}}]\n" : "");
		g_autoptr(LrgLevelSerializer) reader = lrg_level_serializer_new ();
		g_autoptr(GError)             error = NULL;
		g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (reader, text, -1, &error);
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();
		const gfloat                  aside[3] = { 60.0f, 0.0f, 40.0f }, back[3] = { -60.0f, 0.0f, -40.0f };
		Heard                         heard = { 0, 0 };
		guint                         i;

		g_assert_no_error (error);
		g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, "../examples/data/soft", &error));
		g_assert_no_error (error);
		g_signal_connect (lrg_world3d_ensure_physics (world), "contact-added", G_CALLBACK (on_contact), &heard);
		g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_sound), &heard);
		g_object_set (part_of (world, "Sam", LRG_TYPE_PERSON_COMPONENT), "wait", TRUE, NULL);
		for (i = 0; i < 150; i++)
		{
			if (i == 5)
			{
				(void) lrg_living_component_push (part_of (world, "Sam", LRG_TYPE_LIVING_COMPONENT), "chest", aside, NULL);
				(void) lrg_living_component_push (part_of (world, "Sam", LRG_TYPE_LIVING_COMPONENT), "head", back, NULL);
			}
			lrg_world3d_step (world, STEP);
		}
		g_test_message ("%s: %u knocks, %u sounds", floor ? "a floor" : "no floor", heard.knocks, heard.sounds);
		g_assert_cmpuint (heard.knocks, >, 0);
		if (floor)
			g_assert_cmpuint (heard.sounds, >, 0);
		else
			g_assert_cmpuint (heard.sounds, ==, 0);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_autoptr(GError) error = NULL;

	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), &error));
	g_assert_no_error (error);
	g_test_add_func ("/soft-start/page", test_page);
	g_test_add_func ("/soft-start/first", test_first);
	g_test_add_func ("/soft-start/off", test_off);
	g_test_add_func ("/soft-start/skin", test_skin);
	g_test_add_func ("/soft-start/own-limbs", test_own_limbs);
	return g_test_run ();
}
