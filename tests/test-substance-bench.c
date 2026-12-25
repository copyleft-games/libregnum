/* test-substance-bench.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The test bench without the editor: what tests say against what a formula says, tests of
 * a game's own, guesses, measured curves, the report, and changing a line of a file.
 */

#include <libregnum.h>

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>

#define G (9.80665)

static LrgSubstance *
get (const gchar *name)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstance      *substance = lrg_substance_library_get (lrg_substance_library_get_default (), name, &error);

	g_assert_no_error (error);
	return substance;
}

static LrgSubstanceTest *
run (LrgSubstanceBench *bench,
     const gchar       *kind,
     LrgSubstance      *substance)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstanceTest  *test = lrg_substance_bench_run (bench, kind, substance, &error);

	g_assert_no_error (error);
	g_assert_nonnull (test);
	g_assert_cmpstr (lrg_substance_test_get_kind (test), ==, kind);
	g_assert_true (lrg_substance_test_get_substance (test) == substance);
	g_assert_cmpint (strlen (lrg_substance_test_get_sentence (test)), >, 10);
	return test;
}

static void
set (LrgSubstanceBench *bench,
     const gchar       *option,
     const gchar       *value)
{
	g_autoptr(GError) error = NULL;

	g_assert_true (lrg_substance_bench_set (bench, option, value, &error));
	g_assert_no_error (error);
}

static void
near (gdouble a,
      gdouble b,
      gdouble share)
{
	g_assert_cmpfloat_with_epsilon (a, b, share * fabs (b));
}

static void
test_machine (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(LrgSubstanceTest)  steel = run (bench, "pull", get ("mild-steel"));
	g_autoptr(LrgSubstanceTest)  glass = run (bench, "pull", get ("window-glass"));
	g_autoptr(LrgSubstanceTest)  concrete = run (bench, "press", get ("concrete"));
	const gchar                 *unit;
	g_autofree gchar            *text = NULL;
	guint                        n;

	near (lrg_substance_test_get_number (steel, "gives-at"), 235e6, 0.02);
	near (lrg_substance_test_get_number (steel, "strength"), 360e6, 0.02);
	near (lrg_substance_test_get_number (steel, "force"), 360e6 * 0.02 * 0.01, 0.02);
	/* Hooke, a tenth of the way up */
	near (lrg_substance_test_read_curve (steel, 0, 0.01), 210e9 * 1e-4, 1e-3);
	g_assert_true (isnan (lrg_substance_test_read_curve (steel, 0, 1e6)));
	near (lrg_substance_test_get_number (glass, "strength"), 45e6, 0.02);
	g_assert_true (isnan (lrg_substance_test_get_number (glass, "gives-at")));
	near (lrg_substance_test_get_number (concrete, "strength"), lrg_substance_get (get ("concrete"), lrg_substance_property_find ("compressive-strength")), 0.01);
	text = lrg_substance_test_describe_number (steel, "gives-at", &unit, NULL);
	g_assert_cmpstr (text, ==, "235 MPa");
	g_assert_cmpstr (unit, ==, "Pa");
	g_assert_null (lrg_substance_test_describe_number (steel, "luck", NULL, NULL));
	/* pictures and marks */
	g_assert_cmpuint (lrg_substance_test_get_n_frames (steel), >, 10);
	g_assert_cmpuint (lrg_substance_test_get_n_marks (steel), >=, 2);
	(void) lrg_substance_test_get_curve (steel, 0, &n);
	g_assert_cmpuint (n, >, 50);
	(void) lrg_substance_test_get_curve (steel, 99, &n);
	g_assert_cmpuint (n, ==, 0);
}

static void
test_bend (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(LrgSubstanceTest)  light = run (bench, "bend", get ("mild-steel"));
	const gdouble                force = 20.0 * G;
	gdouble                      needs;

	/* F L^3 / (48 E I) */
	near (lrg_substance_test_get_number (light, "sag"), force * 0.125 / (48.0 * 210e9 * 0.1 * 1e-6 / 12.0), 0.01);
	near (lrg_substance_test_get_number (light, "springs-until"), 235e6 * 0.1 * 1e-4 / 6.0 * 4.0 / 0.5 / G, 0.01);
	g_assert_true (lrg_substance_test_get_held (light));
	g_assert_cmpfloat (lrg_substance_test_get_number (light, "stays-bent"), ==, 0.0);
	set (bench, "load", "400 kg");
	{
		g_autoptr(LrgSubstanceTest) heavy = run (bench, "bend", get ("mild-steel"));
		g_autofree gchar           *thick = NULL;

		g_assert_false (lrg_substance_test_get_held (heavy));
		g_assert_cmpfloat (lrg_substance_test_get_number (heavy, "stays-bent"), >, 1e-4);
		g_assert_nonnull (strstr (lrg_substance_test_get_sentence (heavy), "Bent for good"));
		/* what it says would hold does, and a tenth less does not */
		needs = lrg_substance_test_get_number (heavy, "needs");
		thick = g_strdup_printf ("%.6f m", needs * 1.001);
		set (bench, "thickness", thick);
	}
	{
		g_autoptr(LrgSubstanceTest) enough = run (bench, "bend", get ("mild-steel"));
		g_autoptr(LrgSubstanceTest) less = NULL;
		g_autofree gchar           *thick = g_strdup_printf ("%.6f m", needs * 0.9);

		g_assert_true (lrg_substance_test_get_held (enough));
		set (bench, "thickness", thick);
		less = run (bench, "bend", get ("mild-steel"));
		g_assert_false (lrg_substance_test_get_held (less));
	}
	/* a cloth does not lie on two supports, and no number is made up for how far it sags */
	{
		g_autoptr(LrgSubstanceBench) usual = lrg_substance_bench_new ();
		g_autoptr(LrgSubstanceTest)  rubber = run (usual, "bend", get ("rubber"));

		g_assert_false (lrg_substance_test_get_held (rubber));
		g_assert_true (isnan (lrg_substance_test_get_number (rubber, "sag")));
	}
}

static void
test_others (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(LrgSubstanceTest)  rubber = run (bench, "drop", get ("rubber"));
	g_autoptr(LrgSubstanceTest)  lead = run (bench, "drop", get ("lead"));
	g_autoptr(LrgSubstanceTest)  glass = run (bench, "drop", get ("window-glass"));
	g_autoptr(LrgSubstanceTest)  bell = run (bench, "strike", get ("mild-steel"));
	g_autoptr(LrgSubstanceTest)  board = run (bench, "strike", get ("pine"));
	g_autoptr(LrgSubstanceTest)  thin = run (bench, "shoot", get ("pine"));
	g_autoptr(LrgSubstanceTest)  steel = run (bench, "shoot", get ("mild-steel"));
	g_autoptr(LrgSubstanceTest)  oak = run (bench, "soak", get ("oak"));
	g_autoptr(LrgSubstanceTest)  dry = run (bench, "soak", get ("window-glass"));
	g_autoptr(LrgSubstanceTest)  soft = run (bench, "scratch", get ("lead"));
	g_autoptr(GError)            error = NULL;
	g_autofree gchar            *path = NULL;
	GStatBuf                     info;

	near (lrg_substance_test_get_number (rubber, "speed"), sqrt (2.0 * G), 1e-6);
	near (lrg_substance_test_get_number (rubber, "mass"), 0.09 * 0.01 * 1100.0, 1e-6);
	g_assert_cmpfloat (lrg_substance_test_get_number (rubber, "bounces"), >, 0.4);
	g_assert_cmpfloat (lrg_substance_test_get_number (lead, "bounces"), <, 0.05);
	g_assert_false (lrg_substance_test_get_held (glass));
	g_assert_cmpfloat (lrg_substance_test_get_number (glass, "whole-from"), <, 1.0);
	/* a plate of steel rings longer than a board, by a thousand times as much of itself */
	g_assert_cmpfloat (lrg_substance_test_get_number (bell, "rings"), >, 3.0 * lrg_substance_test_get_number (board, "rings"));
	near (lrg_substance_test_get_number (bell, "note"), lrg_substance_get_plate_note (get ("mild-steel"), 0.4, 0.28, 0.01), 0.03);
	g_assert_nonnull (lrg_substance_test_get_sound (bell));
	g_assert_null (lrg_substance_test_get_sound (thin));
	path = g_build_filename (g_get_tmp_dir (), "lrg-bench-strike.wav", NULL);
	g_assert_true (lrg_substance_test_save_sound (bell, path, 0.7, &error));
	g_assert_no_error (error);
	g_assert_cmpint (g_stat (path, &info), ==, 0);
	g_assert_cmpint (info.st_size, >, 20000);
	g_unlink (path);
	g_assert_false (lrg_substance_test_save_sound (thin, path, 0.7, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND);
	/* through a board, not through a plate; what it says would stop the bullet does */
	g_assert_cmpfloat (lrg_substance_test_get_number (thin, "speed-behind"), >, 200.0);
	g_assert_cmpfloat (lrg_substance_test_get_number (steel, "speed-behind"), ==, 0.0);
	{
		g_autoptr(LrgSubstanceBench) thicker = lrg_substance_bench_new ();
		g_autoptr(LrgSubstanceTest)  enough = NULL;
		g_autofree gchar            *thick = g_strdup_printf ("%.6f m", 1.01 * lrg_substance_test_get_number (thin, "stops"));

		set (thicker, "thickness", thick);
		enough = run (thicker, "shoot", get ("pine"));
		g_assert_cmpfloat (lrg_substance_test_get_number (enough, "speed-behind"), ==, 0.0);
	}
	/* sorptivity: S t^1/2 */
	near (lrg_substance_test_get_number (oak, "takes-up"), lrg_substance_get (get ("oak"), lrg_substance_property_find ("water-uptake")) * 60.0, 0.02);
	g_assert_cmpfloat (lrg_substance_test_get_number (oak, "dries"), >, 3600.0);
	g_assert_cmpfloat (lrg_substance_test_get_number (oak, "strength-wet"), <, 95.0);
	g_assert_cmpfloat (lrg_substance_test_get_number (dry, "takes-up"), <, 1e-3);
	g_assert_true (lrg_substance_test_get_held (dry));
	g_assert_cmpfloat (lrg_substance_test_get_number (soft, "scratched"), >, 1e-6);
	set (bench, "against", "lead");
	{
		g_autoptr(LrgSubstanceTest) hard = run (bench, "scratch", get ("mild-steel"));

		g_assert_cmpfloat (lrg_substance_test_get_number (hard, "scratched"), ==, 0.0);
		g_assert_cmpfloat (lrg_substance_test_get_number (hard, "scratches"), >, 1e-6);
	}
}

static void
test_options (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	static const struct { const gchar *option; const gchar *value; gint code; } wrong[] = {
		{ "thicknes", "4 mm", LRG_SUBSTANCE_ERROR_NOT_FOUND },
		{ "thickness", "4 s", LRG_SUBSTANCE_ERROR_UNIT },
		{ "thickness", "thin", LRG_SUBSTANCE_ERROR_UNIT },
		{ "thickness", "-1 mm", LRG_SUBSTANCE_ERROR_RANGE },
		{ "thickness", "nan", LRG_SUBSTANCE_ERROR_UNIT },
		{ "floor", "no-such-thing", LRG_SUBSTANCE_ERROR_NOT_FOUND },
		{ "bullet", "cannon", LRG_SUBSTANCE_ERROR_NOT_FOUND },
		{ "fly.height", "1 m", LRG_SUBSTANCE_ERROR_NOT_FOUND }
	};
	guint                        i;

	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError) error = NULL;

		g_assert_false (lrg_substance_bench_set (bench, wrong[i].option, wrong[i].value, &error));
		g_assert_nonnull (error);
		g_assert_true (error->domain == LRG_SUBSTANCE_ERROR);
		if (i != 4)
			g_assert_cmpint (error->code, ==, wrong[i].code);
	}
	near (lrg_substance_bench_get_number (bench, "bend", "thickness"), 0.01, 1e-9);
	set (bench, "thickness", "4 mm");
	set (bench, "drop.thickness", "20 mm");
	near (lrg_substance_bench_get_number (bench, "bend", "thickness"), 0.004, 1e-9);
	near (lrg_substance_bench_get_number (bench, "drop", "thickness"), 0.02, 1e-9);
	set (bench, "drop.thickness", NULL);
	near (lrg_substance_bench_get_number (bench, "drop", "thickness"), 0.004, 1e-9);
	g_assert_true (isnan (lrg_substance_bench_get_number (bench, "drop", "luck")));
	{
		g_autoptr(GError)           error = NULL;
		g_autoptr(LrgSubstanceTest) none = lrg_substance_bench_run (bench, "fly", get ("oak"), &error);

		g_assert_null (none);
		g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND);
	}
}

/* a test of a game: does it float */
static gboolean
float_it (LrgSubstanceBench  *bench,
          LrgSubstance       *substance,
          LrgSubstanceTest   *result,
          gpointer            user_data,
          GError            **error)
{
	const gdouble mark = lrg_substance_get_water_mark (substance, NULL, 0.0);

	(*(guint *) user_data)++;
	if (lrg_substance_bench_get_number (bench, "float", "salt") > 0.5)
	{
		g_set_error_literal (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE, "that is no water any more");
		return FALSE;
	}
	lrg_substance_test_add_number (result, "under", 100.0 * mark, "%", "share of it that is under water");
	lrg_substance_test_set_sentence (result, mark < 1.0 ? "It floats on water." : "It goes to the ground.", mark < 1.0);
	return TRUE;
}

static void
test_own (void)
{
	static guint                 asked = 0;
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_auto(GStrv)                before = lrg_substance_test_list_kinds ();
	g_auto(GStrv)                kinds = NULL;
	const gchar                 *meaning;
	gdouble                      to;

	lrg_substance_test_register ("float", "Float", "A piece is laid on water.", float_it, &asked, NULL);
	lrg_substance_test_register_option ("float", "salt", NULL, 0.0, 0.0, 1.0, "of the water");
	kinds = lrg_substance_test_list_kinds ();
	g_assert_cmpuint (g_strv_length (kinds), ==, g_strv_length (before) + 1);
	g_assert_cmpstr (lrg_substance_test_describe_kind ("float", &meaning), ==, "Float");
	g_assert_cmpstr (meaning, ==, "A piece is laid on water.");
	g_assert_cmpstr (lrg_substance_test_describe_option ("float", "salt", NULL, NULL, &to, NULL), ==, "of the water");
	g_assert_cmpfloat (to, ==, 1.0);
	{
		g_autoptr(LrgSubstanceTest) oak = run (bench, "float", get ("oak"));
		g_autoptr(LrgSubstanceTest) steel = run (bench, "float", get ("mild-steel"));
		g_autofree gchar           *report = lrg_substance_bench_report (bench, get ("pine"));

		g_assert_true (lrg_substance_test_get_held (oak));
		g_assert_false (lrg_substance_test_get_held (steel));
		/* and it is in the report like any other */
		g_assert_nonnull (strstr (report, "It floats on water."));
	}
	g_assert_cmpuint (asked, >, 2);
	set (bench, "salt", "0.9");
	{
		g_autoptr(GError)           error = NULL;
		g_autoptr(LrgSubstanceTest) none = lrg_substance_bench_run (bench, "float", get ("oak"), &error);

		g_assert_null (none);
		g_assert_cmpstr (error->message, ==, "that is no water any more");
	}
	g_assert_true (lrg_substance_test_unregister ("float"));
	g_assert_false (lrg_substance_test_unregister ("float"));
}

static void
test_doubts (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(GPtrArray)         doubts = lrg_substance_bench_find_doubts (bench, get ("oak"), NULL);
	g_autoptr(GPtrArray)         of_soak = lrg_substance_bench_find_doubts (bench, get ("oak"), "soak");
	guint                        i;

	g_assert_cmpuint (doubts->len, >, 1);
	g_assert_cmpuint (of_soak->len, <=, doubts->len);
	for (i = 0; i < doubts->len; i++)
	{
		const LrgSubstanceDoubt *doubt = g_ptr_array_index (doubts, i);

		g_assert_true (lrg_substance_is_guess (get ("oak"), lrg_substance_property_find (doubt->property)));
		g_assert_cmpfloat (doubt->effect, >, 0.0);
		g_assert_cmpfloat (doubt->effect, <=, 1.0);
		if (i > 0)
			g_assert_cmpfloat (doubt->effect, <=, ((LrgSubstanceDoubt *) g_ptr_array_index (doubts, i - 1))->effect);
	}
}

static void
test_measured (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	static const struct { const gchar *material; const gchar *kind; gdouble most; } there[] = {
		{ "mild-steel", "pull", 0.1 }, { "concrete", "press", 0.25 }, { "spruce", "bend", 0.35 }, { "window-glass", "pull", 0.12 }, { "rubber", "pull", 2.0 }
	};
	static const gchar *const    wrong[] = {
		"",
		"type: material\nbased-on: oak\n",
		"type: measured-curve\ntest: pull\nmaterial: oak\nx: \"strain, %\"\ny: \"stress, MPa\"\npoints: [ [0, 0], [1, 2] ]\n",       /* no source */
		"type: measured-curve\nsource: me\ntest: pull\nmaterial: oak\nx: \"strain, %\"\ny: \"stress, furlong\"\npoints: [ [0, 0], [1, 2] ]\n",
		"type: measured-curve\nsource: me\ntest: pull\nmaterial: oak\nx: \"strain, %\"\ny: \"stress, MPa\"\npoints: [ [0, 0], [1] ]\n",
		"type: measured-curve\nsource: me\ntest: pull\nmaterial: oak\nx: \"strain, %\"\ny: \"stress, MPa\"\npoints: [ [2, 0], [1, 3] ]\n",
		"type: measured-curve\nsource: me\ntest: pull\nmaterial: oak\nx: \"strain, %\"\ny: \"stress, MPa\"\npoints: [ [0, 0], [nan, 3] ]\n",
		"type: measured-curve\nsource: me\ncolour: red\n"
	};
	guint                        i;

	for (i = 0; i < G_N_ELEMENTS (there); i++)
	{
		g_autoptr(GPtrArray)        curves = lrg_substance_bench_find_curves (bench, there[i].kind, get (there[i].material));
		g_autoptr(LrgSubstanceTest) test = run (bench, there[i].kind, get (there[i].material));
		gdouble                     apart;

		g_assert_cmpuint (curves->len, >=, 1);
		g_assert_cmpstr (lrg_measured_curve_get_material (g_ptr_array_index (curves, 0)), ==, there[i].material);
		g_assert_nonnull (lrg_measured_curve_get_source (g_ptr_array_index (curves, 0)));
		apart = lrg_substance_bench_compare (bench, test, g_ptr_array_index (curves, 0));
		g_test_message ("%s: %.0f %% off", there[i].material, 100.0 * apart);
		g_assert_cmpfloat (apart, <, there[i].most);
	}
	for (i = 0; i < G_N_ELEMENTS (wrong); i++)
	{
		g_autoptr(GError)           error = NULL;
		g_autoptr(LrgMeasuredCurve) curve = lrg_measured_curve_new_from_data (wrong[i], -1, &error);

		g_assert_null (curve);
		g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE);
	}
}

/* ---- changing files ---- */

static void
expect_edit (const gchar *text,
             const gchar *property,
             const gchar *value,
             const gchar *source,
             const gchar *wanted)
{
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *got = lrg_substance_edit_text (text, property, value, source, &error);

	g_assert_no_error (error);
	g_assert_cmpstr (got, ==, wanted);
}

static void
test_edit (void)
{
	static const gchar *const text = "# mine\ntype: material\nbased-on: oak   # near enough\n\ndensity: 700    # weighed twice\n"
	                                 "stiffness: { value: 10 GPa, temperature: { 20 C: 1, 100 C: 0.5 } }\nsources:\n  a book: density, stiffness\n";

	/* the comment beside it stays, the source of the old value goes */
	expect_edit (text, "density", "0.8 g/cm3", NULL,
	             "# mine\ntype: material\nbased-on: oak   # near enough\n\ndensity: 0.8 g/cm3    # weighed twice\n"
	             "stiffness: { value: 10 GPa, temperature: { 20 C: 1, 100 C: 0.5 } }\nsources:\n  a book: stiffness\n");
	/* a new one goes before the sources */
	expect_edit (text, "toughness", "3 MPa m^1/2", "guess",
	             "# mine\ntype: material\nbased-on: oak   # near enough\n\ndensity: 700    # weighed twice\n"
	             "stiffness: { value: 10 GPa, temperature: { 20 C: 1, 100 C: 0.5 } }\ntoughness: { value: 3 MPa m^1/2, source: guess }\nsources:\n  a book: density, stiffness\n");
	expect_edit ("type: material\nbased-on: oak", "density", "800", NULL, "type: material\nbased-on: oak\ndensity: 800\n");
	/* the last source takes its heading along */
	expect_edit ("type: material\nbased-on: oak\ndensity: 700\nsources:\n  me: density\n", "density", NULL, NULL, "type: material\nbased-on: oak\n");
	expect_edit ("type: material\nbased-on: oak\n", "color", "#112233", NULL, "type: material\nbased-on: oak\ncolor: \"#112233\"\n");
	expect_edit ("type: material\nbased-on: oak\n", "title", "Old oak", NULL, "type: material\ntitle: Old oak\nbased-on: oak\n");
	{
		/* a number alone keeps the curve beside it */
		g_autofree gchar       *got = lrg_substance_edit_text (text, "stiffness", "20 GPa", NULL, NULL);
		g_autoptr(LrgSubstance) made = lrg_substance_new_from_data (NULL, "made", got, -1, NULL);

		g_assert_nonnull (made);
		near (lrg_substance_ask (made, "stiffness", 373.15, NAN, NAN), 10e9, 1e-6);
	}
	{
		static const struct { const gchar *text; const gchar *property; const gchar *value; } wrong[] = {
			{ "density: 3\n", "density", "4" },
			{ "type: material\nbased-on: oak\n", "Density!", "4" },
			{ "type: material\nbased-on: oak\n", "density", "4\nstiffness: 3" },
			{ "type: material\nbased-on: oak\n", "density", "" },
			{ "type: material\nbased-on: oak\n", "density", "{ value: " },
			{ "type: material\nbased-on: oak\n", "class", "wood" }
		};
		guint i;

		for (i = 0; i < G_N_ELEMENTS (wrong); i++)
		{
			g_autoptr(GError) error = NULL;

			g_assert_null (lrg_substance_edit_text (wrong[i].text, wrong[i].property, wrong[i].value, NULL, &error));
			g_assert_nonnull (error);
		}
	}
}

static void
test_files (void)
{
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *folder = g_dir_make_tmp ("lrg-bench-XXXXXX", &error);
	g_autofree gchar    *path = NULL;
	g_autofree gchar    *text = NULL;
	LrgSubstance        *glass;

	g_assert_no_error (error);
	lrg_substance_library_add_folder (library, folder, LRG_SUBSTANCE_PLACE_PROJECT);
	path = lrg_substance_library_make_new (library, "  Sea glass ", "window-glass", folder, &error);
	g_assert_no_error (error);
	g_assert_true (g_str_has_suffix (path, "/sea-glass.material.yaml"));
	g_assert_true (g_file_get_contents (path, &text, NULL, NULL));
	g_assert_cmpstr (text, ==, "type: material\ntitle: Sea glass\nbased-on: window-glass\n");
	glass = get ("sea-glass");
	g_assert_cmpstr (lrg_substance_get_title (glass), ==, "Sea glass");
	/* what is the same as below is not written */
	g_assert_true (lrg_substance_library_change (library, glass, "density", "2.5 g/cm3", NULL, &error));
	g_clear_pointer (&text, g_free);
	g_assert_true (g_file_get_contents (path, &text, NULL, NULL));
	g_assert_null (strstr (text, "density"));
	g_assert_true (lrg_substance_library_change (library, glass, "roughness-depth", "0.2 mm", NULL, &error));
	g_assert_no_error (error);
	g_clear_pointer (&text, g_free);
	g_assert_true (g_file_get_contents (path, &text, NULL, NULL));
	g_assert_cmpstr (text, ==, "type: material\ntitle: Sea glass\nbased-on: window-glass\nroughness-depth: 0.2 mm\n");
	/* and at once it is weaker, for a scratch is where glass begins to break */
	{
		g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
		g_autoptr(LrgSubstanceTest)  rough = run (bench, "bend", get ("sea-glass"));
		g_autoptr(LrgSubstanceTest)  smooth = run (bench, "bend", get ("window-glass"));

		g_assert_cmpfloat (lrg_substance_test_get_number (rough, "holds"), <, 0.8 * lrg_substance_test_get_number (smooth, "holds"));
	}
	/* back to what it is based on takes the line out */
	{
		gchar            number[G_ASCII_DTOSTR_BUF_SIZE];
		const gdouble    was = lrg_substance_get (get ("window-glass"), lrg_substance_property_find ("roughness-depth"));

		g_ascii_dtostr (number, sizeof number, was);
		g_assert_true (lrg_substance_library_change (library, glass, "roughness-depth", isfinite (was) ? number : NULL, NULL, &error));
	}
	g_clear_pointer (&text, g_free);
	g_assert_true (g_file_get_contents (path, &text, NULL, NULL));
	g_assert_cmpstr (text, ==, "type: material\ntitle: Sea glass\nbased-on: window-glass\n");
	/* nonsense is refused, and the file stays */
	g_assert_false (lrg_substance_library_change (library, glass, "density", "-3", NULL, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE);
	g_clear_error (&error);
	g_assert_false (lrg_substance_library_change (library, get ("oak"), "density", "800", NULL, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_EXISTS);
	g_clear_error (&error);
	g_assert_null (lrg_substance_library_make_new (library, "Sea glass", "oak", folder, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_EXISTS);
	g_clear_error (&error);
	g_assert_null (lrg_substance_library_make_new (library, " ", "oak", folder, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE);
	g_clear_error (&error);
	lrg_substance_library_remove_folder (library, folder);
	g_unlink (path);
	g_rmdir (folder);
}

/* Every material through every test, thin and thick, cold and hot: each says something,
 * or says why not; no number is endless where a picture is drawn from it. */
static void
test_all (gconstpointer data)
{
	g_auto(GStrv)       names = lrg_substance_library_list (lrg_substance_library_get_default ());
	g_auto(GStrv)       kinds = lrg_substance_test_list_kinds ();
	const gchar *const *with = data;
	const guint         step = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 25 : 1;
	guint               i;
	guint               k;
	guint               refused = 0;
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();

	set (bench, "thickness", with[1]);
	set (bench, "temperature", with[2]);
	for (i = 0; names[i] != NULL; i += MIN (step, g_strv_length (names) - i))
		for (k = 0; kinds[k] != NULL; k++)
		{
			g_autoptr(GError)           error = NULL;
			g_autoptr(LrgSubstanceTest) test = NULL;
			LrgSubstancePoint           low;
			LrgSubstancePoint           high;
			g_autofree gchar           *json = NULL;

			/* years and fire take longest, most of all in what is thin */
			if (*with[0] != 'u' && i % 5 != 0 && (strcmp (kinds[k], "age") == 0 || strcmp (kinds[k], "heat") == 0))
				continue;
			test = lrg_substance_bench_run (bench, kinds[k], get (names[i]), &error);
			if (test == NULL)
			{
				g_assert_nonnull (error);
				g_assert_nonnull (strstr (error->message, " "));
				if (*with[0] == 'u')
				{
					g_test_message ("%s of %s: %s", kinds[k], names[i], error->message);
					refused++;
				}
				continue;
			}
			g_assert_true (lrg_substance_test_get_bounds (test, &low, &high));
			if (strstr (lrg_substance_test_get_sentence (test), "not known") != NULL)
				g_error ("%s of %s: %s", kinds[k], names[i], lrg_substance_test_get_sentence (test));
			g_assert_true (isfinite (high.x - low.x) && high.x > low.x && high.y > low.y);
			g_assert_null (strstr (lrg_substance_test_get_sentence (test), "nan"));
			g_assert_null (strstr (lrg_substance_test_get_sentence (test), "(null)"));
			json = lrg_substance_test_to_json (test, 20);
			g_assert_null (strstr (json, "nan"));
			g_assert_null (strstr (json, ": inf"));
		}
	/* as they are usually tested hardly anything is refused */
	g_test_message ("%u refused", refused);
	g_assert_cmpuint (refused, <, 30);
}

int
main (int    argc,
      char **argv)
{
	static const gchar *const cases[][3] = { { "usual", "10 mm", "20 C" }, { "thin", "0.1 mm", "-200 C" }, { "thick", "1 m", "1500 C" } };
	guint                     i;

	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/substance-bench/machine", test_machine);
	g_test_add_func ("/substance-bench/bend", test_bend);
	g_test_add_func ("/substance-bench/others", test_others);
	g_test_add_func ("/substance-bench/options", test_options);
	g_test_add_func ("/substance-bench/own", test_own);
	g_test_add_func ("/substance-bench/doubts", test_doubts);
	g_test_add_func ("/substance-bench/measured", test_measured);
	g_test_add_func ("/substance-bench/edit", test_edit);
	g_test_add_func ("/substance-bench/files", test_files);
	/* every material in every test */
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *path = g_strconcat ("/substance-bench/all/", cases[i][0], NULL);

		g_test_add_data_func (path, cases[i], test_all);
	}
	return g_test_run ();
}
