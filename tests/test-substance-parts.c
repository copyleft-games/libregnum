/* test-substance-parts.c
 *
 * Copyright 2026 Ben Doty
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstanceParts: everything is off until a project, a level or a thing switches
 * it on, from files, code and components; who is asked first; what is written is
 * read again; nonsense is refused with a word on how to put it right.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define STATE(thing, part) lrg_substance_part_get_state (G_OBJECT (thing), part)
#define IS_ON(thing, part) lrg_substance_part_is_on (thing, part)

static void
say (LrgSubstanceParts *parts,
     const gchar       *text)
{
	g_autoptr(GError) error = NULL;

	lrg_substance_parts_set_text (parts, text, &error);
	g_assert_no_error (error);
}

/* A game that says nothing. */
static void
test_silence (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D) entity = lrg_entity3d_new_with_name ("thing");
	g_auto(GStrv)          parts = lrg_substance_part_list ();
	guint                  i;

	lrg_entity3d_set_parent (entity, lrg_world3d_get_root (world), FALSE);
	g_assert_cmpuint (g_strv_length (parts), >=, 9);
	for (i = 0; parts[i] != NULL; i++)
	{
		g_autofree gchar *meaning = lrg_substance_part_describe (parts[i], NULL);

		g_assert_nonnull (meaning);
		g_assert_false (IS_ON (NULL, parts[i]));
		g_assert_false (IS_ON (G_OBJECT (entity), parts[i]));
		g_assert_cmpint (STATE (entity, parts[i]), ==, LRG_SUBSTANCE_SWITCH_UNSAID);
		g_assert_cmpfloat (lrg_substance_part_get_factor (G_OBJECT (entity), parts[i]), ==, 1.0);
	}
	/* also those of vehicles, before there is one: a level names them first */
	g_assert_true (g_strv_contains ((const gchar * const *) parts, "fuel"));
	g_assert_true (g_strv_contains ((const gchar * const *) parts, "brake-fluid"));
	g_assert_true (g_strv_contains ((const gchar * const *) parts, "crumple"));
	g_assert_true (g_strv_contains ((const gchar * const *) parts, "ground"));
	g_assert_null (lrg_substance_parts_peek (G_OBJECT (entity)));
	g_assert_null (lrg_substance_part_describe ("no-such-part", NULL));
	g_assert_true (isnan (lrg_substance_part_get_setting (NULL, "decay", "no-such-setting")));
}

/* The nearest that says anything wins, for each thing it can say apart. */
static void
test_nearest (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D) shed = lrg_entity3d_new_with_name ("shed");
	g_autoptr(LrgEntity3D) nail = lrg_entity3d_new_with_name ("nail");
	LrgSubstanceParts     *game = lrg_substance_parts_get_default ();
	GObject               *thing = G_OBJECT (nail);
	const guint            before = lrg_substance_parts_get_generation ();

	lrg_substance_part_register_setting ("decay", "test-sea", "1", 1.0, "how much faster by the sea");
	lrg_entity3d_set_parent (shed, lrg_world3d_get_root (world), FALSE);
	lrg_entity3d_set_parent (nail, shed, FALSE);
	/* the game gives the numbers and switches nothing on */
	say (game, "decay: { on: unsaid, factor: 10, test-sea: 3 }");
	g_assert_cmpuint (lrg_substance_parts_get_generation (), !=, before);
	g_assert_false (IS_ON (thing, "decay"));
	/* the level does, the shed knows better, the nail best */
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "decay", LRG_SUBSTANCE_SWITCH_ON);
	g_assert_true (IS_ON (thing, "decay"));
	g_assert_false (IS_ON (NULL, "decay"));
	g_assert_false (IS_ON (thing, "weight"));
	g_assert_cmpfloat (lrg_substance_part_get_factor (thing, "decay"), ==, 10.0);
	g_assert_cmpfloat (lrg_substance_part_get_setting (thing, "decay", "test-sea"), ==, 3.0);
	say (lrg_substance_parts_ensure (G_OBJECT (shed)), "decay: off, heat: 2");
	g_assert_false (IS_ON (thing, "decay"));
	g_assert_cmpfloat (lrg_substance_part_get_factor (thing, "decay"), ==, 10.0);
	g_assert_cmpfloat (lrg_substance_part_get_factor (thing, "heat"), ==, 2.0);
	say (lrg_substance_parts_ensure (thing), "decay: 0.5");
	g_assert_true (IS_ON (thing, "decay"));
	g_assert_false (IS_ON (G_OBJECT (shed), "decay"));
	g_assert_cmpfloat (lrg_substance_part_get_factor (thing, "decay"), ==, 0.5);
	/* from code, with a component made by hand */
	{
		g_autoptr(LrgSubstancePartsComponent) component = lrg_substance_parts_component_new ("heat: { factor: 7 }");
		g_autoptr(LrgEntity3D)                pot = lrg_entity3d_new_with_name ("pot");
		LrgSubstanceParts                    *own = lrg_substance_parts_ensure (G_OBJECT (pot));

		lrg_entity3d_add_component (pot, LRG_COMPONENT (component));
		g_assert_true (IS_ON (G_OBJECT (pot), "heat"));
		g_assert_cmpfloat (lrg_substance_part_get_factor (G_OBJECT (pot), "heat"), ==, 7.0);
		lrg_substance_parts_set_factor (own, "heat", 3.0);
		g_assert_cmpfloat (lrg_substance_part_get_factor (G_OBJECT (pot), "heat"), ==, 3.0);
		g_assert_cmpint (lrg_substance_parts_get (own, "heat"), ==, LRG_SUBSTANCE_SWITCH_UNSAID);
		g_assert_true (IS_ON (G_OBJECT (pot), "heat"));
		lrg_substance_parts_set_factor (own, "heat", NAN);
		g_assert_cmpfloat (lrg_substance_part_get_factor (G_OBJECT (pot), "heat"), ==, 7.0);
	}
	/* "all" stands for what is not named beside it, and not for those nearer */
	say (lrg_substance_parts_ensure (G_OBJECT (world)), "on");
	g_assert_true (IS_ON (thing, "weight"));
	g_assert_false (IS_ON (G_OBJECT (shed), "decay"));
	say (lrg_substance_parts_ensure (G_OBJECT (world)), "all: on, weight: off");
	g_assert_false (IS_ON (thing, "weight"));
	g_assert_true (IS_ON (thing, "joints"));
	/* and back to silence */
	say (lrg_substance_parts_ensure (thing), NULL);
	say (lrg_substance_parts_ensure (G_OBJECT (shed)), "");
	say (lrg_substance_parts_ensure (G_OBJECT (world)), "  ");
	say (game, NULL);
	g_assert_cmpint (STATE (nail, "decay"), ==, LRG_SUBSTANCE_SWITCH_UNSAID);
	g_assert_cmpfloat (lrg_substance_part_get_setting (thing, "decay", "test-sea"), ==, 1.0);
}

static void
test_text (void)
{
	static const struct
	{
		const gchar *in;
		const gchar *out;
	} good[] = {
		{ "", "" },
		{ "weight", "weight: on" },
		{ "weight, decay: 10, heat: off", "weight: on, decay: 10, heat: off" },
		{ "{ weight: true, heat: no }", "weight: on, heat: off" },
		{ "off", "all: off" },
		{ "decay: { factor: 2 }", "decay: 2" },
		{ "decay: { on: off, factor: 2 }", "decay: { on: off, factor: 2 }" },
		{ "decay: { on: unsaid, factor: 2 }", "decay: { on: unsaid, factor: 2 }" },
		{ "test-part: { test-cold: -5 C, test-fast: 3 1/s }", "test-part: { on: on, test-cold: \"-5 C\", test-fast: 3 1/s }" }
	};
	static const struct
	{
		const gchar *in;
		const gchar *word;
	} bad[] = {
		{ "weight: heavy", "on, off" },
		{ "weight: -2", "factor" },
		{ "weight: nan", "factor" },
		{ "weight: { factor: }", "factor" },
		{ "weight: { on: maybe }", "on or off" },
		{ "weight: [ 1, 2 ]", "weight" },
		{ "weight: { factor: 2", "cannot be read" },
		{ "[ weight ]", "materials" },
		{ "we ight: on", "we ight" },
		{ "test-part: { test-depth: 3 kg }", "test-depth" },
		/* nobody registered these: a number, of some unit, and nothing else */
		{ "test-part: { test-unknown: \"1, all: off\" }", "no number" },
		{ "test-part: { test-unknown: \"1 }, decay: on\" }", "no number" },
		{ "test-part: { test-unknown: 1 potato }", "no number" }
	};
	g_autoptr(LrgSubstanceParts) parts = lrg_substance_parts_new ();
	g_autofree gchar            *told = NULL;
	g_auto(GStrv)                settings = NULL;
	g_autoptr(GError)            wrong = NULL;
	guint                        i;

	lrg_substance_part_register ("test-part", "a part of a game");
	lrg_substance_part_register_setting ("test-part", "test-depth", "m", 0.002, "how deep it goes");
	told = lrg_substance_part_describe ("test-part", "test-depth");
	g_assert_cmpstr (told, ==, "how deep it goes (2 mm)");
	settings = lrg_substance_part_list_settings ("test-part");
	g_assert_cmpuint (g_strv_length (settings), ==, 1);
	g_assert_cmpstr (settings[0], ==, "test-depth");
	for (i = 0; i < G_N_ELEMENTS (good); i++)
	{
		g_autofree gchar *text = NULL;
		g_autofree gchar *again = NULL;

		say (parts, good[i].in);
		text = lrg_substance_parts_get_text (parts);
		g_assert_cmpstr (text, ==, good[i].out);
		say (parts, text);
		again = lrg_substance_parts_get_text (parts);
		g_assert_cmpstr (again, ==, text);
	}
	say (parts, "weight");
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *text = NULL;

		if (lrg_substance_parts_set_text (parts, bad[i].in, &error))
			g_error ("taken: %s", bad[i].in);
		if (error->domain != LRG_SUBSTANCE_ERROR || strstr (error->message, bad[i].word) == NULL)
			g_error ("%s: no \"%s\" in: %s", bad[i].in, bad[i].word, error->message);
		/* it says what it said */
		text = lrg_substance_parts_get_text (parts);
		g_assert_cmpstr (text, ==, "weight: on");
	}
	/* units, and a setting that is known only later */
	say (parts, "test-part: { test-depth: 5 mm, test-late: 3 cm }");
	lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "test-part: { test-depth: 5 mm, test-late: 3 cm }", &wrong);
	g_assert_no_error (wrong);
	g_assert_cmpfloat_with_epsilon (lrg_substance_part_get_setting (NULL, "test-part", "test-depth"), 0.005, 1e-9);
	lrg_substance_part_register_setting ("test-part", "test-late", "m", 1.0, "how late");
	g_assert_cmpfloat_with_epsilon (lrg_substance_part_get_setting (NULL, "test-part", "test-late"), 0.03, 1e-9);
	g_assert_false (lrg_substance_parts_set_setting (parts, "test-part", "test-depth", "3 kg", &wrong));
	g_assert_error (wrong, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_UNIT);
	g_assert_true (lrg_substance_parts_set_setting (parts, "test-part", "test-depth", NULL, NULL));
	say (lrg_substance_parts_get_default (), NULL);
}

static const gchar *const plain_level =
	"name: L\nversion: 1\nnodes:\n"
	"  - name: Nail\n    components:\n    - {type: material-parts3d, props: {parts: \"decay: 5, weight: off\"}}\n"
	"  - name: Plank\n";

static LrgLevel *
load (const gchar *path,
      LrgWorld3D  *world)
{
	g_autoptr(GError)  error = NULL;
	LrgLevel          *level = lrg_level_load_world3d (path, world, &error);

	g_assert_no_error (error);
	return level;
}

/* A project, a level and a thing in files. */
static void
test_files (void)
{
	g_autoptr(GError)             error = NULL;
	g_autofree gchar             *folder = g_dir_make_tmp ("lrg-parts-XXXXXX", &error);
	g_autofree gchar             *manifest = g_build_filename (folder, "project.ryaml", NULL);
	g_autofree gchar             *silent = g_build_filename (folder, "silent.rlevel", NULL);
	g_autofree gchar             *loud = g_build_filename (folder, "loud.rlevel", NULL);
	g_autofree gchar             *broken = g_build_filename (folder, "broken.rlevel", NULL);
	g_autofree gchar             *text = NULL;
	g_autofree gchar             *written = NULL;
	g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();

	g_assert_no_error (error);
	g_file_set_contents (silent, plain_level, -1, NULL);
	text = g_strconcat (plain_level, "materials: { weight: on, joints: { factor: 2 } }\n", NULL);
	g_file_set_contents (loud, text, -1, NULL);
	g_clear_pointer (&text, g_free);
	text = g_strconcat (plain_level, "materials: [ oak ]\n", NULL);
	g_file_set_contents (broken, text, -1, NULL);
	g_file_set_contents (manifest, "project: {name: P}\n", -1, NULL);
	{
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(LrgLevel)   level = load (silent, world);
		LrgEntity3D          *nail = lrg_world3d_find_by_name (world, "Nail");
		LrgEntity3D          *plank = lrg_world3d_find_by_name (world, "Plank");
		LrgComponent         *component = lrg_entity3d_get_component (nail, LRG_TYPE_SUBSTANCE_PARTS_COMPONENT);

		g_assert_true (IS_ON (G_OBJECT (nail), "decay"));
		g_assert_cmpfloat (lrg_substance_part_get_factor (G_OBJECT (nail), "decay"), ==, 5.0);
		g_assert_cmpint (STATE (plank, "decay"), ==, LRG_SUBSTANCE_SWITCH_UNSAID);
		/* switched off it says nothing, taken away neither */
		lrg_component_set_enabled (component, FALSE);
		g_assert_false (IS_ON (G_OBJECT (nail), "decay"));
		lrg_component_set_enabled (component, TRUE);
		g_assert_true (IS_ON (G_OBJECT (nail), "decay"));
		lrg_entity3d_remove_component (nail, component);
		g_assert_false (IS_ON (G_OBJECT (nail), "decay"));
		/* a level that says nothing is written as before */
		written = lrg_level_serializer_save_to_data (serializer, level, NULL);
		g_assert_no_error (error);
		g_assert_null (strstr (written, "\nmaterials:"));
	}
	g_file_set_contents (manifest, "project: {name: P}\nmaterials: { all: on, heat: off }\n", -1, NULL);
	{
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(LrgLevel)   level = load (loud, world);
		g_autoptr(LrgLevel)   again = NULL;
		g_autofree gchar     *says = NULL;
		GObject              *nail = G_OBJECT (lrg_world3d_find_by_name (world, "Nail"));
		GObject              *plank = G_OBJECT (lrg_world3d_find_by_name (world, "Plank"));

		g_assert_true (IS_ON (plank, "weight"));
		g_assert_false (IS_ON (nail, "weight"));
		g_assert_true (IS_ON (plank, "soaking"));
		g_assert_false (IS_ON (plank, "heat"));
		g_assert_cmpfloat (lrg_substance_part_get_factor (plank, "joints"), ==, 2.0);
		/* code has the last word on the level */
		lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "weight", LRG_SUBSTANCE_SWITCH_OFF);
		g_assert_false (IS_ON (plank, "weight"));
		g_clear_pointer (&written, g_free);
		written = lrg_level_serializer_save_to_data (serializer, level, NULL);
		g_assert_no_error (error);
		again = lrg_level_serializer_load_from_data (serializer, written, -1, &error);
		g_assert_no_error (error);
		says = lrg_substance_parts_get_text (lrg_level_get_material_parts (again));
		g_assert_cmpstr (says, ==, "weight: on, joints: 2");
	}
	/* another project: what the first one said is forgotten */
	g_file_set_contents (manifest, "project: {name: P}\n", -1, NULL);
	{
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(LrgLevel)   level = load (silent, world);

		g_assert_false (IS_ON (G_OBJECT (lrg_world3d_find_by_name (world, "Plank")), "soaking"));
	}
	g_test_expect_message (NULL, G_LOG_LEVEL_WARNING, "*materials: this is a list*");
	{
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(LrgLevel)   level = load (broken, world);

		g_assert_nonnull (lrg_world3d_find_by_name (world, "Plank"));
	}
	g_test_assert_expected_messages ();
	g_unlink (manifest);
	g_unlink (silent);
	g_unlink (loud);
	g_unlink (broken);
	g_rmdir (folder);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	lrg_engine_startup (lrg_engine_get_default (), NULL);
	lrg_registry_register_builtin (lrg_engine_get_registry (lrg_engine_get_default ()));
	g_test_add_func ("/substance-parts/silence", test_silence);
	g_test_add_func ("/substance-parts/nearest", test_nearest);
	g_test_add_func ("/substance-parts/text", test_text);
	g_test_add_func ("/substance-parts/files", test_files);
	return g_test_run ();
}
