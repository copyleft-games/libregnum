/* test-species.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include <glib/gstdio.h>
#include <libregnum.h>
#include <math.h>
#include <string.h>

static const gchar wolf[] =
	"type: creature\n"
	"name: wolf\n"
	"mass: 40\n"
	"run: 16.5\n"
	"nose: 3e-6\n"
	"mind: minds/wolf.rbt\n"
	"food: [deer, carrion]\n"
	"fears:\n"
	"  fire: 0.8\n"
	"  human: 1\n";

static void
test_file (void)
{
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgSpecies) is = lrg_species_new_from_data (wolf, &error);
	g_autoptr(LrgSpecies) again = NULL;
	g_autoptr(LrgSpecies) read = NULL;
	g_autofree gchar     *text = NULL;
	g_autofree gchar     *second = NULL;
	g_autofree gchar     *path = NULL;
	g_auto(GStrv)         fears = NULL;

	g_assert_no_error (error);
	g_assert_cmpstr (lrg_species_get_name (is), ==, "wolf");
	g_assert_cmpfloat (lrg_species_get_number (is, "mass"), ==, 40.0);
	g_assert_cmpfloat (lrg_species_get_number (is, "nose"), ==, 3e-6);
	/* what is not said is as in a new one */
	g_assert_cmpfloat (lrg_species_get_number (is, "walk"), ==, 1.2);
	g_assert_true (isnan (lrg_species_get_number (is, "wings")));
	g_assert_true (lrg_species_eats (is, "deer"));
	g_assert_false (lrg_species_eats (is, "grass"));
	g_assert_cmpstr (lrg_species_get_food (is)[1], ==, "carrion");
	g_assert_cmpfloat (lrg_species_get_fear (is, "fire"), ==, 0.8);
	g_assert_cmpfloat (lrg_species_get_fear (is, "deer"), ==, -1.0);
	g_assert_cmpstr (lrg_species_get_text (is, "mind"), ==, "minds/wolf.rbt");
	g_assert_null (lrg_species_get_text (is, "call"));
	g_assert_null (lrg_species_get_text (is, "soul"));
	fears = lrg_species_list_fears (is);
	g_assert_cmpuint (g_strv_length (fears), ==, 2);
	g_assert_cmpstr (fears[0], ==, "fire");

	/* written and read it is the same */
	g_assert_true (lrg_species_set_text (is, "call", "a \"long\" howl\\\n", &error));
	text = lrg_species_to_data (is);
	again = lrg_species_new_from_data (text, &error);
	g_assert_no_error (error);
	second = lrg_species_to_data (again);
	g_assert_cmpstr (text, ==, second);
	g_assert_cmpstr (lrg_species_get_text (again, "call"), ==, "a \"long\" howl\\\n");
	path = g_build_filename (g_get_tmp_dir (), "lrg-test-wolf.creature.yaml", NULL);
	g_assert_true (g_file_set_contents (path, text, -1, &error));
	read = lrg_species_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (lrg_species_get_number (read, "run"), ==, 16.5);
	(void) g_unlink (path);
}

static void
test_numbers (void)
{
	g_autoptr(LrgSpecies)     is = lrg_species_new ("deer");
	const gchar *const       *names = lrg_species_list_numbers ();
	guint                     i;

	for (i = 0; names[i] != NULL; i++)
	{
		g_autoptr(GError) error = NULL;
		const gchar      *unit;
		const gchar      *words;
		gdouble           least;
		gdouble           most;
		const gdouble     usual = lrg_species_get_number (is, names[i]);

		g_assert_true (lrg_species_describe_number (names[i], &unit, &words, &least, &most));
		g_assert_nonnull (unit);
		g_assert_cmpstr (words, !=, "");
		g_assert_cmpfloat (usual, >=, least);
		g_assert_cmpfloat (usual, <=, most);
		g_assert_true (lrg_species_set_number (is, names[i], least, &error));
		g_assert_true (lrg_species_set_number (is, names[i], most, &error));
		g_assert_no_error (error);
		g_assert_false (lrg_species_set_number (is, names[i], most * 1.01 + 1.0, &error));
		g_assert_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_VALUE);
		g_clear_error (&error);
		g_assert_false (lrg_species_set_number (is, names[i], NAN, &error));
		g_assert_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_VALUE);
		g_assert_cmpfloat (lrg_species_get_number (is, names[i]), ==, most);
	}
	g_assert_false (lrg_species_describe_number ("wings", NULL, NULL, NULL, NULL));
}

static void
test_bad (void)
{
	static const struct { const gchar *data; gint code; } bad[] = {
		{ "", LRG_SPECIES_ERROR_FILE },
		{ "[1, 2", LRG_SPECIES_ERROR_FILE },
		{ "name: deer\n", LRG_SPECIES_ERROR_FILE },
		{ "type: circuit\nname: deer\n", LRG_SPECIES_ERROR_FILE },
		{ "type: creature\n", LRG_SPECIES_ERROR_FILE },
		{ "type: creature\nname: [a]\n", LRG_SPECIES_ERROR_FILE },
		{ "type: creature\nname: deer\nwings: 2\n", LRG_SPECIES_ERROR_NAME },
		{ "type: creature\nname: deer\nmass: heavy\n", LRG_SPECIES_ERROR_VALUE },
		{ "type: creature\nname: deer\nmass: -1\n", LRG_SPECIES_ERROR_VALUE },
		{ "type: creature\nname: deer\nmass: nan\n", LRG_SPECIES_ERROR_VALUE },
		{ "type: creature\nname: deer\nfood: grass\n", LRG_SPECIES_ERROR_VALUE },
		{ "type: creature\nname: deer\nfood: [[grass]]\n", LRG_SPECIES_ERROR_VALUE },
		{ "type: creature\nname: deer\nfears: wolf\n", LRG_SPECIES_ERROR_VALUE },
		{ "type: creature\nname: deer\nfears: {wolf: 2}\n", LRG_SPECIES_ERROR_VALUE },
		{ "type: creature\nname: deer\nmind: [a]\n", LRG_SPECIES_ERROR_VALUE },
	};
	g_autoptr(LrgSpecies) is = lrg_species_new ("deer");
	g_autoptr(GError)     error = NULL;
	guint                 i;

	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(LrgSpecies) none = lrg_species_new_from_data (bad[i].data, &error);

		if (none != NULL || !g_error_matches (error, LRG_SPECIES_ERROR, bad[i].code))
			g_error ("case %u: %s", i, error != NULL ? error->message : "taken");
		g_clear_error (&error);
	}
	g_assert_null (lrg_species_new_from_file ("/nowhere/deer.creature.yaml", &error));
	g_assert_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_FILE);
	g_clear_error (&error);
	g_assert_false (lrg_species_set_number (is, "wings", 2.0, &error));
	g_assert_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_NAME);
	g_clear_error (&error);
	g_assert_false (lrg_species_set_text (is, "soul", "deep", &error));
	g_assert_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_NAME);
	/* food can be taken away again */
	lrg_species_set_food (is, NULL);
	g_assert_null (lrg_species_get_food (is)[0]);
}

/* Cut off or changed anywhere, a file is taken or refused, no more. */
static void
test_damaged (void)
{
	g_autoptr(GRand) rand = g_rand_new_with_seed (43);
	guint            i;

	for (i = 0; i < 10000; i++)
	{
		g_autofree gchar     *data = g_strdup (wolf);
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgSpecies) is = NULL;
		const gsize           at = (gsize) g_rand_int_range (rand, 0, (gint32) strlen (wolf));

		if (i % 2 == 0)
			data[at] = '\0';
		else
			data[at] = (gchar) g_rand_int_range (rand, 1, 256);
		is = lrg_species_new_from_data (data, &error);
		g_assert_true ((is == NULL) == (error != NULL));
	}
}

/* Those that come with the library are found by name, and nothing outside of the folder. */
static void
test_named (void)
{
	static const gchar *const names[] = { "deer", "wolf", "dog", "cow", "person" };
	static const gchar *const bad[] = { "", ".", "../creatures/deer", "unicorn" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgSpecies) species = lrg_species_new_named (names[i], &error);

		g_assert_no_error (error);
		g_assert_cmpstr (lrg_species_get_name (species), ==, names[i]);
	}
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_null (lrg_species_new_named (bad[i], &error));
		g_assert_error (error, LRG_SPECIES_ERROR, LRG_SPECIES_ERROR_FILE);
	}
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/species/file", test_file);
	g_test_add_func ("/species/numbers", test_numbers);
	g_test_add_func ("/species/bad", test_bad);
	g_test_add_func ("/species/damaged", test_damaged);
	g_test_add_func ("/species/named", test_named);
	return g_test_run ();
}
