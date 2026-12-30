/* test-soft-bench.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The tests of the bench that are of soft things: every preset, against formulas and what was
 * measured, on another thread, stopped half way; and the presets themselves.
 */

#include <math.h>
#include <string.h>
#include <libregnum.h>

static LrgSubstance *
get (const gchar *name)
{
	LrgSubstance *s = lrg_substance_library_get (lrg_substance_library_get_default (), name, NULL);

	g_assert_nonnull (s);
	return s;
}

static LrgSubstanceTest *
run (const gchar *kind,
     const gchar *preset,
     const gchar *const *more)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(GError)            error = NULL;
	LrgSubstance                *s = lrg_substance_bench_use_preset (bench, kind, preset, &error);
	LrgSubstanceTest            *test;
	guint                        i;

	g_assert_no_error (error);
	for (i = 0; more != NULL && more[i] != NULL; i += 2)
	{
		g_autofree gchar *option = g_strdup_printf ("%s.%s", kind, more[i]);

		g_assert_true (lrg_substance_bench_set (bench, option, more[i + 1], &error));
	}
	test = lrg_substance_bench_run (bench, kind, s, &error);
	g_assert_no_error (error);
	g_assert_nonnull (test);
	return test;
}

static gdouble
number (LrgSubstanceTest *test,
        const gchar      *name)
{
	return lrg_substance_test_get_number (test, name);
}

/* they are apart from the tests of a piece of material, and all of them do something */
static void
test_presets (void)
{
	g_auto(GStrv)                kinds = lrg_substance_test_list_group ("soft");
	g_auto(GStrv)                pieces = lrg_substance_test_list_kinds ();
	g_auto(GStrv)                all = lrg_substance_test_list_group (NULL);
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(GError)            error = NULL;
	const gchar                 *material;
	guint                        i, k;

	g_assert_cmpuint (g_strv_length (kinds), ==, 6);
	g_assert_cmpuint (g_strv_length (all), ==, g_strv_length (kinds) + g_strv_length (pieces));
	g_assert_false (g_strv_contains ((const gchar *const *) pieces, "cushion"));
	g_assert_cmpstr (lrg_substance_test_get_group ("bend"), ==, "material");
	g_assert_cmpstr (lrg_substance_test_get_group ("shove"), ==, "soft");
	g_assert_null (lrg_substance_test_get_group ("no-such-test"));
	for (i = 0; kinds[i] != NULL; i++)
	{
		g_auto(GStrv) presets = lrg_substance_test_list_presets (kinds[i]);

		g_assert_cmpuint (g_strv_length (presets), >=, 4);
		for (k = 0; presets[k] != NULL; k++)
		{
			const gint64                begun = g_get_monotonic_time ();
			g_autoptr(LrgSubstanceTest) test = run (kinds[i], presets[k], NULL);
			g_autofree gchar           *json = lrg_substance_test_to_json (test, 20);
			LrgSubstancePoint           low, high;

			g_test_message ("%s, %s (%.0f ms): %s", kinds[i], presets[k], (g_get_monotonic_time () - begun) / 1000.0, lrg_substance_test_get_sentence (test));
			g_assert_cmpstr (lrg_substance_test_get_group (kinds[i]), ==, "soft");
			g_assert_true (lrg_substance_test_get_bounds (test, &low, &high));
			g_assert_true (isfinite (high.x - low.x) && high.x > low.x && high.y > low.y);
			g_assert_cmpuint (lrg_substance_test_get_n_frames (test), >, 8);
			g_assert_cmpuint (lrg_substance_test_get_n_curves (test), >, 0);
			g_assert_null (strstr (lrg_substance_test_get_sentence (test), "nan"));
			g_assert_null (strstr (lrg_substance_test_get_sentence (test), "not known"));
			g_assert_null (strstr (json, "nan"));
			g_assert_null (strstr (json, ": inf"));
		}
	}
	/* of what cannot be done it is said why */
	g_assert_null (lrg_substance_bench_run (bench, "cushion", get ("oak"), &error));
	g_assert_nonnull (strstr (error->message, "down"));
	g_clear_error (&error);
	g_assert_null (lrg_substance_bench_run (bench, "wet", get ("mild-steel"), &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND);
	g_clear_error (&error);
	g_assert_null (lrg_substance_bench_use_preset (bench, "cushion", "A bag of nails", &error));
	g_assert_nonnull (strstr (error->message, "Pillow of down, 600 g"));
	/* one of a game; and a preset sets back what it does not name */
	lrg_substance_test_register_preset ("cushion", "Bean bag", "polyester-filling", "mass=2 kg; size-x=80 cm");
	g_assert_cmpstr (lrg_substance_test_describe_preset ("cushion", "bean bag", &material), ==, "mass=2 kg; size-x=80 cm");
	g_assert_cmpstr (material, ==, "polyester-filling");
	g_assert_null (lrg_substance_test_describe_preset ("cushion", "none", NULL));
	g_assert_true (lrg_substance_bench_set (bench, "cushion.push", "7 N", NULL));
	g_assert_true (lrg_substance_bench_use_preset (bench, "cushion", "Bean bag", NULL) == get ("polyester-filling"));
	g_assert_cmpfloat_with_epsilon (lrg_substance_bench_get_number (bench, "cushion", "mass"), 2.0, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_substance_bench_get_number (bench, "cushion", "push"), 100.0, 1e-9);
	lrg_substance_test_set_group ("cushion", "soft");
}

/* a slat that hardly bends sags as the textbook has it */
static void
test_formula (void)
{
	static const gchar *const   little[] = { "load", "500 g", NULL };
	g_autoptr(LrgSubstanceTest) slat = run ("hang", "Slat of a bed", little), wire = run ("hang", "Wire of 2 mm that stays bent", NULL);

	g_test_message ("a slat sags by %.3f mm, %.3f by the formula, and swings %.1f times a second", 1e3 * number (slat, "sags"), 1e3 * number (slat, "textbook"), number (slat, "swings"));
	g_assert_cmpfloat_with_epsilon (number (slat, "sags"), number (slat, "textbook"), 0.02 * number (slat, "textbook"));
	g_assert_cmpfloat (number (slat, "stays"), <, 0.01 * number (slat, "sags"));
	g_assert_true (lrg_substance_test_get_held (slat));
	g_assert_cmpfloat (number (wire, "stays"), >, 0.05);
	g_assert_false (lrg_substance_test_get_held (wire));
}

/* What was measured is laid beside it: of down and of seat foam it is near, of polyester it
 * is not (docs/modules/soft/fillings.org). */
static void
test_measured (void)
{
	static const struct { const gchar *preset; gdouble most; } rows[] = { { "Pillow of down, 600 g", 0.15 }, { "Seat of foam, somebody sits", 0.12 } };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
		g_autoptr(LrgSubstanceTest)  test = run ("cushion", rows[i].preset, NULL);
		g_autoptr(GPtrArray)         curves = lrg_substance_bench_find_curves (bench, "cushion", lrg_substance_test_get_substance (test));
		gdouble                      off;

		g_assert_cmpuint (curves->len, ==, 1);
		off = lrg_substance_bench_compare (bench, test, g_ptr_array_index (curves, 0));
		g_test_message ("%s: %.0f %% off what was measured", rows[i].preset, 100.0 * off);
		g_assert_cmpfloat (off, <, rows[i].most);
	}
}

/* more of what one turns does more */
static void
test_options (void)
{
	static const gchar *const   hard[] = { "push", "200 N", NULL };
	static const gchar *const   ice[] = { "friction", "0.05", NULL };
	static const gchar *const   bare[] = { "shakes", "no", NULL };
	static const gchar *const   blows[] = { "wind", "12 m/s", NULL };
	g_autoptr(LrgSubstanceTest) down = run ("cushion", "Pillow of down, 600 g", NULL), down_hard = run ("cushion", "Pillow of down, 600 g", hard);
	g_autoptr(LrgSubstanceTest) nudge = run ("shove", "A nudge", NULL), shove = run ("shove", "A rough shove from behind", NULL), over = run ("shove", "Knocked over", NULL);
	g_autoptr(LrgSubstanceTest) slides = run ("shove", "A rough shove from behind", ice);
	g_autoptr(LrgSubstanceTest) dog = run ("wet", "A dog and a bucket", NULL), still_dog = run ("wet", "A dog and a bucket", bare);
	g_autoptr(LrgSubstanceTest) duck = run ("wet", "A duck in the rain", NULL), washed = run ("wet", "The duck after soap", NULL);
	g_autoptr(LrgSubstanceTest) calm = run ("swing", "A quick look aside", NULL), windy = run ("swing", "A quick look aside", blows);

	g_assert_cmpfloat (number (down_hard, "left"), <, number (down, "left") - 0.005);
	g_assert_cmpfloat (number (nudge, "steps"), ==, 0.0);
	g_assert_cmpfloat (number (shove, "steps"), >=, 1.0);
	g_assert_cmpfloat (number (shove, "fell"), ==, 0.0);
	g_assert_cmpfloat (number (over, "fell"), ==, 1.0);
	g_assert_false (lrg_substance_test_get_held (over));
	g_assert_cmpfloat_with_epsilon (number (slides, "friction"), 0.05, 1e-6);
	g_assert_cmpfloat (number (dog, "shaken"), >, 0.1);
	g_assert_cmpfloat (number (still_dog, "shaken"), ==, 0.0);
	g_assert_cmpfloat (number (washed, "took"), >, 2.0 * number (duck, "took"));
	g_assert_cmpfloat (number (windy, "at-end"), >, 3.0 * number (calm, "at-end"));
}

static gpointer
run_there (gpointer data)
{
	g_auto(GStrv)               presets = lrg_substance_test_list_presets (data);
	g_autoptr(LrgSubstanceTest) test = run (data, presets[0], NULL);

	return lrg_substance_test_to_json (test, 400);
}

/* the editor runs them beside its window: several at once give the same to the last digit */
static void
test_threads (void)
{
	g_auto(GStrv) kinds = lrg_substance_test_list_group ("soft");
	GThread      *threads[6];
	guint         i;

	for (i = 0; i < 6; i++)
		threads[i] = g_thread_new (kinds[i], run_there, kinds[i]);
	for (i = 0; i < 6; i++)
	{
		g_autofree gchar *there = g_thread_join (threads[i]), *here = run_there (kinds[i]);

		g_assert_cmpstr (there, ==, here);
	}
}

static gpointer
cancel_soon (gpointer data)
{
	g_usleep (60000);
	g_cancellable_cancel (data);
	return NULL;
}

/* one that nobody waits for any more ends within a frame or two of its own */
static void
test_stopped (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(GCancellable)      stop = g_cancellable_new ();
	g_autoptr(GError)            error = NULL;
	GThread                     *thread;
	LrgSubstance                *s = lrg_substance_bench_use_preset (bench, "bed", "Springs and foam, somebody lets themselves fall", &error);
	gint64                       begun;

	g_assert_no_error (error);
	g_assert_true (lrg_substance_bench_set (bench, "bed.time", "20 s", &error));
	lrg_substance_bench_set_cancellable (bench, stop);
	begun = g_get_monotonic_time ();
	thread = g_thread_new ("stop", cancel_soon, stop);
	g_assert_null (lrg_substance_bench_run (bench, "bed", s, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_thread_join (thread);
	g_test_message ("stopped after %.0f ms", (g_get_monotonic_time () - begun) / 1000.0);
	/* a memory checker makes a frame some thirty times as long */
	g_assert_cmpfloat ((g_get_monotonic_time () - begun) / 1e6, <, g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 120.0 : 2.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/soft-bench/threads", test_threads);
	g_test_add_func ("/soft-bench/presets", test_presets);
	g_test_add_func ("/soft-bench/formula", test_formula);
	g_test_add_func ("/soft-bench/measured", test_measured);
	g_test_add_func ("/soft-bench/options", test_options);
	g_test_add_func ("/soft-bench/stopped", test_stopped);
	return g_test_run ();
}
