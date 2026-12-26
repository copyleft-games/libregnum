/* lrgmaterial.c - tests and reports of materials
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 *   lrgmaterial report materials/sea-glass.material.yaml
 *   lrgmaterial test bend sea-glass window-glass thickness=4mm
 *   lrgmaterial new "Sea glass" window-glass materials
 *
 * The same as the test bench of the editor and lrgeditorctl substance, without either:
 * for a terminal, a makefile, a test.
 */

#include <libregnum.h>

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

static const gchar *license_text =
	"lrgmaterial is part of Libregnum.\n"
	"SPDX-License-Identifier: AGPL-3.0-or-later\n"
	"Copyright 2026 Ben Doty\n";

static void
print_help (void)
{
	g_print ("lrgmaterial - test materials and tell what there is to know of them\n"
	         "\n"
	         "Usage:\n"
	         "  lrgmaterial report MATERIAL [OPTION=VALUE ...]        all tests, guesses and numbers\n"
	         "  lrgmaterial test TEST MATERIAL ... [OPTION=VALUE ...] one test\n"
	         "  lrgmaterial guesses MATERIAL                          what matters most and is only guessed\n"
	         "  lrgmaterial new TITLE LIKE [FOLDER]                   a new file of three lines\n"
	         "  lrgmaterial set FILE PROPERTY VALUE [SOURCE]          change one line of it; null takes it out\n"
	         "  lrgmaterial list                                      all materials\n"
	         "  lrgmaterial tests                                     all tests and their options\n"
	         "  lrgmaterial --help | --license | --version\n"
	         "\n"
	         "MATERIAL is a name (\"oak\") or a file (\"materials/sea-glass.material.yaml\").\n"
	         "Files beside that file, and in materials/ of the folder this is run in, are found too.\n"
	         "\n"
	         "Options of test:\n"
	         "  --json          numbers and curves as JSON\n"
	         "  --wav=FILE      the sound of strike\n"
	         "  --held          end with 1 when a piece did not stay whole\n"
	         "  --preset=NAME   begin with one of those that \"lrgmaterial tests\" lists\n"
	         "\n"
	         "Examples:\n"
	         "  lrgmaterial new \"Sea glass\" window-glass materials\n"
	         "  lrgmaterial test bend sea-glass window-glass thickness=4mm load=\"5 kg\"\n"
	         "  lrgmaterial test drop oak floor=concrete height=\"2 m\" --held\n"
	         "  lrgmaterial test cushion --preset=\"Pillow of down, 600 g\" push=\"200 N\"\n"
	         "  lrgmaterial report materials/sea-glass.material.yaml > sea-glass.org\n");
}

/* whether the library looks into that folder already, by whatever path */
static gboolean
knows_folder (LrgSubstanceLibrary *library,
              const gchar         *folder)
{
	g_auto(GStrv) known = lrg_substance_library_get_folders (library);
	GStatBuf      there;
	GStatBuf      here;
	guint         i;

	if (g_stat (folder, &here) != 0)
		return FALSE;
	for (i = 0; known[i] != NULL; i++)
		if (g_stat (known[i], &there) == 0 && there.st_dev == here.st_dev && there.st_ino == here.st_ino)
			return TRUE;
	return FALSE;
}

/* a file is found like any other of its folder, and before all others */
static LrgSubstance *
find (const gchar *what)
{
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
	g_autoptr(GError)    error = NULL;
	LrgSubstance        *substance;

	if (g_str_has_suffix (what, ".yaml") || strchr (what, G_DIR_SEPARATOR) != NULL)
	{
		g_autofree gchar *folder = g_path_get_dirname (what);
		g_autofree gchar *name = g_path_get_basename (what);
		gchar            *end = strstr (name, ".material.yaml");

		if (end == NULL || end == name || !g_file_test (what, G_FILE_TEST_IS_REGULAR))
		{
			g_printerr (end == NULL ? "%s: a material is in a file that ends in .material.yaml\n" : "%s: there is no such file\n", what);
			return NULL;
		}
		*end = '\0';
		if (!knows_folder (library, folder))
			lrg_substance_library_add_folder (library, folder, LRG_SUBSTANCE_PLACE_LEVEL);
		substance = lrg_substance_library_get (library, name, &error);
	}
	else
		substance = lrg_substance_library_get (library, what, &error);
	if (substance == NULL)
		g_printerr ("%s\n", error->message);
	return substance;
}

static gboolean
is_option (const gchar *text)
{
	const gchar *equals = strchr (text, '=');
	const gchar *slash = strchr (text, G_DIR_SEPARATOR);

	return equals != NULL && equals > text && (slash == NULL || slash > equals);
}

/* @kind: (nullable): the test that is run: a preset speaks for one test alone, and what is
 * typed has to count more */
static gboolean
set_option (LrgSubstanceBench *bench,
            const gchar       *kind,
            const gchar       *text)
{
	const gchar       *equals = strchr (text, '=');
	g_autofree gchar  *typed = g_strndup (text, (gsize) (equals - text));
	const gboolean     own = kind != NULL && strchr (typed, '.') == NULL && lrg_substance_test_describe_option (kind, typed, NULL, NULL, NULL, NULL) != NULL;
	g_autofree gchar  *name = own ? g_strdup_printf ("%s.%s", kind, typed) : g_strdup (typed);
	g_autoptr(GError)  error = NULL;

	if (lrg_substance_bench_set (bench, name, equals + 1, &error))
		return TRUE;
	g_printerr ("%s\n", error->message);
	return FALSE;
}

/* Whether more was typed than is understood; that is said, for it was meant to do something. */
static gboolean
has_more (int    argc,
          char **argv,
          int    taken)
{
	if (argc <= taken)
		return FALSE;
	g_printerr ("lrgmaterial %s: \"%s\" is too much; see lrgmaterial --help\n", argv[1], argv[taken]);
	return TRUE;
}

static int
do_test (int    argc,
         char **argv)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	const gchar                 *wav = NULL;
	LrgSubstance                *of_preset = NULL;
	gboolean                     json = FALSE;
	gboolean                     must_hold = FALSE;
	guint                        done = 0;
	int                          result = 0;
	int                          i;

	if (argc < 4)
	{
		g_printerr ("Which test, and of what?  lrgmaterial test bend oak\n");
		return 2;
	}
	for (i = 3; i < argc; i++)
	{
		if (strcmp (argv[i], "--json") == 0)
			json = TRUE;
		else if (strcmp (argv[i], "--held") == 0)
			must_hold = TRUE;
		else if (g_str_has_prefix (argv[i], "--wav="))
			wav = argv[i] + 6;
		else if (g_str_has_prefix (argv[i], "--preset="))
		{
			g_autoptr(GError) error = NULL;

			/* what is said behind it counts more */
			of_preset = lrg_substance_bench_use_preset (bench, argv[2], argv[i] + 9, &error);
			if (of_preset == NULL)
			{
				g_printerr ("%s\n", error->message);
				return 2;
			}
		}
		else if (g_str_has_prefix (argv[i], "--"))
		{
			g_printerr ("lrgmaterial test: there is no option \"%s\"; see lrgmaterial --help\n", argv[i]);
			return 2;
		}
		else if (is_option (argv[i]) && !set_option (bench, argv[2], argv[i]))
			return 2;
	}
	/* once more for the material of the preset, when nobody names another */
	for (i = 3; i < argc + 1; i++)
	{
		g_autoptr(GError)           error = NULL;
		g_autoptr(LrgSubstanceTest) test = NULL;
		LrgSubstance               *substance;

		if (i == argc && (of_preset == NULL || done > 0))
			break;
		if (i < argc && (g_str_has_prefix (argv[i], "--") || is_option (argv[i])))
			continue;
		substance = i < argc ? find (argv[i]) : of_preset;
		if (substance == NULL)
			return 2;
		test = lrg_substance_bench_run (bench, argv[2], substance, &error);
		if (test == NULL)
		{
			g_printerr ("%s\n", error->message);
			return 2;
		}
		if (must_hold && !lrg_substance_test_get_held (test))
			result = 1;
		if (json)
		{
			g_autofree gchar *text = lrg_substance_test_to_json (test, 200);

			g_print ("%s\n", text);
		}
		else
		{
			g_auto(GStrv)        numbers = lrg_substance_test_list_numbers (test);
			g_autoptr(GPtrArray) curves = lrg_substance_bench_find_curves (bench, argv[2], substance);
			guint                k;

			g_print ("%s%s: %s\n", done > 0 ? "\n" : "", lrg_substance_get_title (substance), lrg_substance_test_get_sentence (test));
			for (k = 0; numbers[k] != NULL; k++)
			{
				const gchar      *meaning;
				g_autofree gchar *text = lrg_substance_test_describe_number (test, numbers[k], NULL, &meaning);

				g_print ("  %-16s %-14s %s\n", numbers[k], text, meaning);
			}
			for (k = 0; k < curves->len; k++)
			{
				LrgMeasuredCurve *curve = g_ptr_array_index (curves, k);
				const gdouble     apart = lrg_substance_bench_compare (bench, test, curve);

				if (isfinite (apart))
					g_print ("  %.0f %% off what was measured: %s (%s)\n", 100.0 * apart, lrg_measured_curve_get_title (curve), lrg_measured_curve_get_source (curve));
			}
		}
		if (wav != NULL && done == 0 && !lrg_substance_test_save_sound (test, wav, 0.7, &error))
		{
			g_printerr ("%s\n", error->message);
			return 2;
		}
		done++;
	}
	if (done == 0)
	{
		g_printerr ("Of what?  lrgmaterial test %s oak\n", argv[2]);
		return 2;
	}
	return result;
}

static int
do_report (int    argc,
           char **argv)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	LrgSubstance                *substance;
	g_autofree gchar            *text = NULL;
	int                          i;

	if (argc < 3)
	{
		g_printerr ("Of what?  lrgmaterial report oak\n");
		return 2;
	}
	for (i = 3; i < argc; i++)
	{
		if (!is_option (argv[i]))
		{
			g_printerr ("lrgmaterial report: \"%s\" is no option of a test, such as thickness=4mm\n", argv[i]);
			return 2;
		}
		if (!set_option (bench, NULL, argv[i]))
			return 2;
	}
	substance = find (argv[2]);
	if (substance == NULL)
		return 2;
	text = lrg_substance_bench_report (bench, substance);
	g_print ("%s", text);
	return 0;
}

static int
do_guesses (int    argc,
            char **argv)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(GPtrArray)         doubts = NULL;
	LrgSubstance                *substance;
	guint                        i;

	if (argc < 3)
	{
		g_printerr ("Of what?  lrgmaterial guesses oak\n");
		return 2;
	}
	if (has_more (argc, argv, 3))
		return 2;
	substance = find (argv[2]);
	if (substance == NULL)
		return 2;
	doubts = lrg_substance_bench_find_doubts (bench, substance, NULL);
	for (i = 0; i < doubts->len; i++)
	{
		const LrgSubstanceDoubt *doubt = g_ptr_array_index (doubts, i);
		g_autofree gchar        *about = lrg_substance_describe (substance, lrg_substance_property_find (doubt->property));

		g_print ("%-22s a fifth more or less changes %s of %s by %.0f %%\n%-22s %s\n", doubt->property, doubt->number, doubt->kind, 100.0 * doubt->effect, "", about);
	}
	if (doubts->len == 0)
		g_print ("No test hangs on a guess.\n");
	return 0;
}

static int
do_new (int    argc,
        char **argv)
{
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *path = NULL;

	if (argc < 4)
	{
		g_printerr ("What is it called, and what is it like?  lrgmaterial new \"Sea glass\" window-glass\n");
		return 2;
	}
	if (has_more (argc, argv, 5))
		return 2;
	path = lrg_substance_library_make_new (lrg_substance_library_get_default (), argv[2], argv[3], argc > 4 ? argv[4] : "materials", &error);
	if (path == NULL)
	{
		g_printerr ("%s\n", error->message);
		return 2;
	}
	g_print ("%s\n", path);
	return 0;
}

static int
do_set (int    argc,
        char **argv)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstance      *substance;

	if (argc < 5)
	{
		g_printerr ("What of which file?  lrgmaterial set materials/sea-glass.material.yaml density \"2.4 g/cm3\"\n");
		return 2;
	}
	if (has_more (argc, argv, 6))
		return 2;
	substance = find (argv[2]);
	if (substance == NULL)
		return 2;
	if (!lrg_substance_library_change (lrg_substance_library_get_default (), substance, argv[3], *argv[4] != '\0' && strcmp (argv[4], "null") != 0 ? argv[4] : NULL, argc > 5 ? argv[5] : NULL, &error))
	{
		g_printerr ("%s\n", error->message);
		return 2;
	}
	/* what a file says of itself, which is no property */
	if (strcmp (argv[3], "title") == 0 || strcmp (argv[3], "about") == 0 || strcmp (argv[3], "based-on") == 0)
		return 0;
	/* a game may have properties of its own; a slip of the finger looks just like one */
	if (lrg_substance_property_find (argv[3]) == 0 || !lrg_substance_property_get (lrg_substance_property_find (argv[3]))->declared)
	{
		const gchar *meant = lrg_substance_property_suggest (argv[3]);
		guint        i;

		for (i = 1; meant == NULL && i <= lrg_substance_property_get_count (); i++)
			if (lrg_substance_property_get (i)->declared && g_str_has_prefix (lrg_substance_property_get (i)->name, argv[3]))
				meant = lrg_substance_property_get (i)->name;
		g_printerr ("It is written, but the engine has no property \"%s\"%s%s%s; it is there for your game to ask for.\n", argv[3], meant != NULL ? " (did you mean \"" : "",
		            meant != NULL ? meant : "", meant != NULL ? "\"?)" : "");
	}
	return 0;
}

static int
do_list (void)
{
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
	g_auto(GStrv)        names = lrg_substance_library_list (library);
	guint                i;

	for (i = 0; names[i] != NULL; i++)
	{
		LrgSubstance *substance = lrg_substance_library_get (library, names[i], NULL);

		if (substance != NULL)
			g_print ("%-24s %-10s %s\n", names[i], lrg_substance_get_class_name (substance), lrg_substance_get_title (substance));
	}
	return 0;
}

static int
do_tests (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_auto(GStrv)                kinds = lrg_substance_test_list_group (NULL);
	guint                        i;
	guint                        k;

	for (i = 0; kinds[i] != NULL; i++)
	{
		const gchar   *meaning;
		const gchar   *title = lrg_substance_test_describe_kind (kinds[i], &meaning);
		g_auto(GStrv)  options = lrg_substance_test_list_options (kinds[i]);

		g_print ("%s%s (%s): %s\n", i > 0 ? "\n" : "", kinds[i], title, meaning);
		for (k = 0; options[k] != NULL; k++)
		{
			const gchar      *choices;
			const gchar      *about = lrg_substance_test_describe_option (kinds[i], options[k], NULL, NULL, NULL, &choices);
			g_autofree gchar *value = lrg_substance_bench_get_word (bench, kinds[i], options[k]);

			g_print ("  %-14s %-12s %s%s%s\n", options[k], value, about, choices != NULL ? ": " : "", choices != NULL ? choices : "");
		}
		{
			g_auto(GStrv) presets = lrg_substance_test_list_presets (kinds[i]);

			for (k = 0; presets[k] != NULL; k++)
			{
				const gchar *material;
				const gchar *settings = lrg_substance_test_describe_preset (kinds[i], presets[k], &material);

				g_print ("  --preset=\"%s\": %s; %s\n", presets[k], material, settings);
			}
		}
	}
	return 0;
}

int
main (int    argc,
      char **argv)
{
	const gchar *what = argc > 1 ? argv[1] : "--help";

	if (strcmp (what, "--help") == 0 || strcmp (what, "-h") == 0 || strcmp (what, "help") == 0)
	{
		print_help ();
		return argc > 1 ? 0 : 2;
	}
	if (strcmp (what, "--license") == 0)
	{
		g_print ("%s", license_text);
		return 0;
	}
	if (strcmp (what, "--version") == 0)
	{
		g_print ("lrgmaterial %s\n", LRG_VERSION_STRING);
		return 0;
	}
	if (g_file_test ("materials", G_FILE_TEST_IS_DIR))
		lrg_substance_library_add_folder (lrg_substance_library_get_default (), "materials", LRG_SUBSTANCE_PLACE_PROJECT);
	if (strcmp (what, "test") == 0)
		return do_test (argc, argv);
	if (strcmp (what, "report") == 0)
		return do_report (argc, argv);
	if (strcmp (what, "guesses") == 0)
		return do_guesses (argc, argv);
	if (strcmp (what, "new") == 0)
		return do_new (argc, argv);
	if (strcmp (what, "set") == 0)
		return do_set (argc, argv);
	if (strcmp (what, "list") == 0)
		return has_more (argc, argv, 2) ? 2 : do_list ();
	if (strcmp (what, "tests") == 0)
		return has_more (argc, argv, 2) ? 2 : do_tests ();
	g_printerr ("lrgmaterial: there is no \"%s\"; see lrgmaterial --help\n", what);
	return 2;
}
