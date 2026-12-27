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
	g_autofree gchar            *folder = NULL;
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
	folder = g_dir_make_tmp ("lrg-bench-XXXXXX", &error);
	g_assert_no_error (error);
	path = g_build_filename (folder, "strike.wav", NULL);
	g_assert_true (lrg_substance_test_save_sound (bell, path, 0.7, &error));
	g_assert_no_error (error);
	g_assert_cmpint (g_stat (path, &info), ==, 0);
	g_assert_cmpint (info.st_size, >, 20000);
	g_unlink (path);
	g_assert_false (lrg_substance_test_save_sound (thin, path, 0.7, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND);
	g_assert_cmpint (g_rmdir (folder), ==, 0);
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

static LrgLayers *
all_of (LrgSubstance *s)
{
	LrgLayers *layers = lrg_layers_new ();

	lrg_layers_add_asking (layers, lrg_substance_get_name (s), 0.0, 1.0, lrg_substance_ask, s, NULL);
	return layers;
}

/* Ten materials nobody had tried: each test beside a direct call of the module that does
 * the same in a level, set up here a second time, so that no formula of the bench's own
 * can hide in between. */
static void
test_ten (void)
{
	static const gchar *const ten[] = { "bread", "gold", "leather", "ice", "packed-snow", "bone", "soft-foam", "cardboard", "lead", "tempered-glass" };
	guint i;

	for (i = 0; i < G_N_ELEMENTS (ten); i++)
	{
		g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
		LrgSubstance                *s = get (ten[i]);
		const gboolean               cold = i == 3 || i == 4;
		const gdouble                warm = cold ? 268.15 : 293.15;      /* ice is no ice in a room */
		g_autoptr(LrgStuff)          stuff = lrg_stuff_new_asking (lrg_substance_ask, s, NULL);
		g_autoptr(LrgLayers)         ours = all_of (s);
		g_autoptr(LrgLayers)         steel = all_of (get ("hard-steel"));
		g_autoptr(LrgLayers)         ground = all_of (get ("concrete"));
		LrgTouchSide                 a;
		LrgTouchSide                 b;
		LrgTouch                     touch;
		const gdouble                density = lrg_substance_ask (s, "density", NAN, NAN, NAN);

		lrg_stuff_set_state (stuff, warm, 0.0, 0.0);
		{
			/* as strong and as steep as its file says, and no longer than that */
			g_autoptr(LrgSubstanceTest) pull = run (bench, "pull", s);
			g_autoptr(LrgSubstanceTest) press = run (bench, "press", s);
			g_autoptr(LrgSection)       strip = lrg_section_new ();
			const gdouble               stiff = lrg_stuff_ask (stuff, "stiffness");
			const gdouble               breaks = lrg_stuff_ask (stuff, "strain-at-break");
			gdouble                     broken = 0.0;

			lrg_section_set_laws (strip, LRG_SECTION_LAWS_REAL);
			lrg_section_add_layer (strip, stuff, 0.01, 0.02, 0.0);
			near (lrg_substance_test_get_number (pull, "stiffness"), stiff, 1e-6);
			(void) lrg_section_stretch (strip, 0.999 * lrg_substance_test_get_number (pull, "breaks-at") / 100.0, &broken);
			g_assert_cmpfloat (broken, ==, 0.0);
			(void) lrg_section_stretch (strip, 1.002 * lrg_substance_test_get_number (pull, "breaks-at") / 100.0, &broken);
			g_assert_cmpfloat (broken, >, 0.5);
			if (breaks >= 0.1)
				near (lrg_substance_test_get_number (pull, "breaks-at"), 100.0 * breaks, 0.01);
			/* nothing is pressed to less than nothing */
			{
				guint                    n;
				const LrgSubstancePoint *p = lrg_substance_test_get_curve (press, 0, &n);

				g_assert_cmpfloat (p[n - 1].x, <=, 60.1);
			}
		}
		{
			/* F L3 / (48 E I) for a load a tenth of what it bears */
			g_autoptr(LrgSubstanceTest) usual = run (bench, "bend", s);
			g_autoptr(LrgSubstanceTest) light = NULL;
			const gdouble               load = 0.1 * lrg_substance_test_get_number (usual, "springs-until");
			g_autofree gchar           *text = g_strdup_printf ("%.9f kg", MAX (load, 0.0011));

			set (bench, "load", text);
			light = run (bench, "bend", s);
			if (load > 0.0011 && isfinite (lrg_substance_test_get_number (light, "sag")))
				near (lrg_substance_test_get_number (light, "sag"), load * G * 0.125 / (48.0 * lrg_stuff_ask (stuff, "stiffness") * 0.1 * 1e-6 / 12.0), 0.03);
			set (bench, "load", NULL);
		}
		(void) lrg_touch_side_init (&a, ours, warm, 0.0, 0.0);
		(void) lrg_touch_side_init (&b, ground, 293.15, 0.0, 0.0);
		lrg_touch_init (&touch, &a, &b);
		{
			/* the ball comes back as the law of touching has it, but for the pull of the
			 * earth in the step in which it touches */
			g_autoptr(LrgSubstanceTest) drop = run (bench, "drop", s);
			const gdouble               back = lrg_touch_get_restitution (&touch, sqrt (2.0 * G), density * 4.0 / 3.0 * G_PI * pow (0.025, 3.0), 0.025);

			g_test_message ("%s: comes back with %.3f of its speed, by the law %.3f", ten[i], lrg_substance_test_get_number (drop, "bounce"), back);
			g_assert_cmpfloat_with_epsilon (lrg_substance_test_get_number (drop, "bounce"), back, 0.03);
			near (lrg_substance_test_get_number (drop, "bounces"), pow (lrg_substance_test_get_number (drop, "bounce"), 2.0), 1e-6);
			near (lrg_substance_test_get_number (drop, "mass"), density * 0.0009, 1e-6);
			{
				g_autoptr(LrgFailurePanel) panel = lrg_failure_panel_new (0.3, 0.3, FALSE);
				g_autoptr(GArray)          marks = NULL;
				LrgLoad                    load;
				const gdouble              dent = lrg_substance_test_get_number (drop, "dent");

				(void) lrg_failure_panel_add_layer (panel, lrg_substance_ask, s, 0.01, 0.0);
				lrg_failure_panel_set_state (panel, 0, 0.01, warm, 0.0);
				lrg_load_init (&load, LRG_LOAD_BLOW);
				load.mass = density * 0.0009;
				load.diameter = 0.02;
				load.speed = sqrt (2.0 * G);
				load.seed = 7;
				marks = lrg_failure_panel_strike (panel, &load);
				if (isfinite (dent))
					near (g_array_index (marks, LrgFailureMark, 0).dent_depth, dent, 1e-6);
				if (lrg_substance_test_get_held (drop))
					g_assert_cmpfloat (g_array_index (marks, LrgFailureMark, 0).dent_depth, <, 5e-5);
			}
		}
		{
			g_autoptr(LrgSubstanceTest) shot = run (bench, "shoot", s);
			g_autoptr(LrgFailurePanel)  panel = lrg_failure_panel_new (1.0, 1.0, TRUE);
			g_autoptr(GArray)           marks = NULL;
			LrgLoad                     load;

			(void) lrg_failure_panel_add_layer (panel, lrg_substance_ask, s, 0.01, 0.0);
			lrg_failure_panel_set_state (panel, 0, 0.01, warm, 0.0);
			lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.008, 0.009, 360.0, 1e8);
			load.seed = 7;
			marks = lrg_failure_panel_strike (panel, &load);
			g_assert_cmpfloat_with_epsilon (g_array_index (marks, LrgFailureMark, 0).through ? g_array_index (marks, LrgFailureMark, 0).speed_out : 0.0,
			                                lrg_substance_test_get_number (shot, "speed-behind"), 1e-3);
		}
		{
			/* its lowest note is that of a plate, and it cannot be heard longer than it swings */
			g_autoptr(LrgSubstanceTest) blow = run (bench, "strike", s);
			LrgSoundingPlate            plate;

			lrg_sounding_plate_init (&plate, stuff, 0.4, 0.28, 0.01);
			near (lrg_substance_test_get_number (blow, "note"), lrg_sounding_plate_get_note (&plate, 1, 1), 1e-6);
			g_assert_cmpfloat (lrg_substance_test_get_number (blow, "rings"), <, 3.0);
		}
		if (!cold)
		{
			/* S t^1/2, and no more than there is room for */
			g_autoptr(LrgSubstanceTest) soak = run (bench, "soak", s);
			const gdouble               drinks = lrg_substance_ask (s, "water-uptake", NAN, NAN, NAN);
			const gdouble               room = lrg_substance_ask (s, "water-capacity", NAN, NAN, NAN) * density * 0.01;

			g_test_message ("%s: takes up %.4g kg/m2, S t^1/2 %.4g, room for %.4g", ten[i], lrg_substance_test_get_number (soak, "takes-up"), 60.0 * drinks, room);
			g_assert_cmpfloat_with_epsilon (lrg_substance_test_get_number (soak, "takes-up"), MIN (60.0 * drinks, room), 0.02 * MIN (60.0 * drinks, room) + 1e-3);
		}
		else
		{
			g_autoptr(GError)           error = NULL;
			g_autoptr(LrgSubstanceTest) none = lrg_substance_bench_run (bench, "soak", s, &error);

			g_assert_null (none);
			g_assert_nonnull (strstr (error->message, "melts at 0 C"));
		}
		{
			g_autoptr(LrgSubstanceTest)  scratch = run (bench, "scratch", s);
			g_autoptr(LrgSubstancePair)  pair = lrg_substance_library_get_pair (lrg_substance_library_get_default (), s, get ("hard-steel"));
			LrgTouchSide                 point;
			LrgTouch                     cut;

			(void) lrg_touch_side_init (&point, steel, 293.15, 0.0, 0.0);
			lrg_touch_init (&cut, &a, &point);
			near (lrg_substance_test_get_number (scratch, "friction"), lrg_substance_pair_get_friction (pair, 0.0, warm), 1e-6);
			near (lrg_substance_test_get_number (scratch, "worn"), lrg_substance_pair_get_wear (pair, FALSE) * 10.0 * 1000.0 / 1e-4, 1e-6);
			g_assert_cmpfloat (lrg_substance_test_get_number (scratch, "scratched"), <=, lrg_touch_get_depth (&cut, 10.0, 1e-4) * (1.0 + 1e-6));
			/* a loaf is no hundred metres thick */
			g_assert_null (strstr (lrg_substance_test_get_sentence (scratch), "loses 100 m"));
		}
	}
}

/* Against what others have measured, with numbers no file here was made with. */
static void
test_published (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(LrgSubstanceTest)  ice = run (bench, "bend", get ("ice"));
	g_autoptr(LrgSubstanceTest)  tempered = run (bench, "bend", get ("tempered-glass"));
	g_autoptr(LrgSubstanceTest)  oak = run (bench, "bend", get ("oak"));
	g_autoptr(LrgSubstanceTest)  oak_pressed = run (bench, "press", get ("oak"));
	g_autoptr(LrgSubstanceTest)  board = NULL;
	const gdouble                by_kg = G * 0.5 / 4.0 * 6.0 / (0.1 * 1e-4);      /* Pa in the lowest fibre by kg */

	/* Timco and O'Brien 1994: ice of fresh water bends 1.76 MPa, less with brine */
	near (by_kg * lrg_substance_test_get_number (ice, "holds"), 1.76e6, 0.25);
	/* Pilkington ATS-129: tempered glass 165 MPa on the mean */
	near (by_kg * lrg_substance_test_get_number (tempered, "holds"), 165e6, 0.10);
	/* Wood Handbook table 5-3a, white oak: bent 105 MPa, pressed 51.3 MPa */
	near (by_kg * lrg_substance_test_get_number (oak, "holds"), 105e6, 0.02);
	near (lrg_substance_test_get_number (oak_pressed, "strength"), 51.3e6, 0.01);
	/* and 102 kJ/m3 until it breaks: 84 here */
	near (lrg_substance_test_get_number (oak, "work"), 102e3, 0.25);
	/* in a game that has these laws off it bends as plywood and planks do there */
	set (bench, "laws", "simple");
	board = run (bench, "bend", get ("oak"));
	g_assert_cmpfloat (by_kg * lrg_substance_test_get_number (board, "holds"), >, 1.1 * 105e6);
}

/* Ice and snow are tested frozen; said otherwise they are gone. */
static void
test_melted (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(LrgSubstanceTest)  usual = run (bench, "bend", get ("ice"));
	g_autoptr(LrgSubstanceTest)  just = NULL;
	g_autoptr(GError)            error = NULL;

	g_assert_nonnull (strstr (lrg_substance_test_get_sentence (usual), "At -5 C, for it melts at 0 C"));
	set (bench, "temperature", "0 C");
	just = run (bench, "bend", get ("ice"));
	g_assert_null (strstr (lrg_substance_test_get_sentence (just), "melts"));
	set (bench, "temperature", "1 C");
	g_assert_null (lrg_substance_bench_run (bench, "bend", get ("ice"), &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE);
	g_assert_nonnull (strstr (error->message, "melts at 0 C"));
	/* nor does it stand outside for fifty years; steel does */
	{
		g_autoptr(GError)           other = NULL;
		g_autoptr(LrgSubstanceTest) steel = run (bench, "age", get ("mild-steel"));

		g_assert_null (lrg_substance_bench_run (bench, "age", get ("ice"), &other));
		g_assert_nonnull (strstr (other->message, "does not stand for long"));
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

/* all that a test of a game can give: two curves, a mark, a moving picture, a sound, words */
static gboolean
show_all (LrgSubstanceBench  *bench,
          LrgSubstance       *substance,
          LrgSubstanceTest   *result,
          gpointer            user_data,
          GError            **error)
{
	static const LrgSubstancePoint corners[4] = { { 0, 0 }, { 2, 0 }, { 2, 1 }, { 0, 1 } };
	const gfloat                   click[4] = { 0.0f, 1.0f, -1.0f, 0.0f };
	const gfloat                   nowhere[3] = { 0.0f, 0.0f, 0.0f };
	g_autofree gchar              *way = lrg_substance_bench_get_word (bench, "all-of-it", "way");
	g_autoptr(LrgAirPulse)         sound = lrg_air_pulse_new (LRG_AIR_PULSE_OTHER, click, G_N_ELEMENTS (click), nowhere, 0.0);
	const guint                    first = lrg_substance_test_add_curve (result, "up", "time", "s", "height", "m");
	const guint                    second = lrg_substance_test_add_curve (result, "down", "time", "s", "height", "m");
	guint                          i;

	for (i = 0; i <= 4; i++)
	{
		lrg_substance_test_add_point (result, first, i, 2.0 * i);
		lrg_substance_test_add_point (result, second, i, 8.0 - 2.0 * i);
	}
	lrg_substance_test_add_mark (result, second, 4.0, 0.0, "lands");
	for (i = 0; i < 3; i++)
	{
		lrg_substance_test_begin_frame (result, i);
		lrg_substance_test_add_shape (result, LRG_SUBSTANCE_ROLE_PIECE, LRG_SUBSTANCE_FORM_AREA, corners, 4, 0.0, 0.5);
	}
	lrg_substance_test_set_note (result, "larger than in life");
	lrg_substance_test_set_sound (result, sound);
	lrg_substance_test_add_number (result, "height", 8.0, "m", "how high it gets");
	lrg_substance_test_set_sentence (result, way, TRUE);
	return TRUE;
}

static void
test_results (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(LrgSubstanceTest)  empty = lrg_substance_test_new ("bend", get ("oak"));
	g_autoptr(LrgSubstanceTest)  all = NULL;
	const LrgSubstancePoint     *p;
	const gchar                 *x;
	const gchar                 *x_unit;
	const gchar                 *y;
	const gchar                 *y_unit;
	LrgSubstanceRole             role;
	LrgSubstanceForm             form;
	gdouble                      a;
	gdouble                      b;
	guint                        n;

	g_assert_cmpuint (lrg_substance_test_get_n_curves (empty), ==, 0);
	g_assert_null (lrg_substance_test_get_note (empty));

	lrg_substance_test_register ("all-of-it", "All of it", "Everything a test can give.", show_all, NULL, NULL);
	lrg_substance_test_register_word ("all-of-it", "way", "slowly", "slowly fast", "how it goes");
	{
		g_auto(GStrv) options = lrg_substance_test_list_options ("all-of-it");
		const gchar  *choices = NULL;

		g_assert_cmpstr (options[0], ==, "way");
		g_assert_cmpstr (lrg_substance_test_describe_option ("all-of-it", "way", NULL, NULL, NULL, &choices), ==, "how it goes");
		g_assert_cmpstr (choices, ==, "slowly fast");
	}
	/* "way" alone is that of scratching too, which is a number of metres */
	set (bench, "all-of-it.way", "fast");
	all = lrg_substance_bench_run (bench, "all-of-it", get ("oak"), NULL);
	g_assert_cmpstr (lrg_substance_test_get_sentence (all), ==, "fast");
	{
		g_auto(GStrv) numbers = lrg_substance_test_list_numbers (all);

		g_assert_cmpuint (g_strv_length (numbers), ==, 1);
		g_assert_cmpstr (numbers[0], ==, "height");
	}
	g_assert_cmpuint (lrg_substance_test_get_n_curves (all), ==, 2);
	g_assert_cmpstr (lrg_substance_test_describe_curve (all, 1, &x, &x_unit, &y, &y_unit), ==, "down");
	g_assert_cmpstr (x, ==, "time");
	g_assert_cmpstr (x_unit, ==, "s");
	g_assert_cmpstr (y, ==, "height");
	g_assert_cmpstr (y_unit, ==, "m");
	near (lrg_substance_test_read_curve (all, 1, 1.5), 5.0, 1e-9);
	g_assert_cmpuint (lrg_substance_test_get_n_marks (all), ==, 1);
	g_assert_cmpstr (lrg_substance_test_get_mark (all, 0, &n, &a, &b), ==, "lands");
	g_assert_cmpuint (n, ==, 1);
	g_assert_cmpfloat (a, ==, 4.0);
	g_assert_cmpfloat (b, ==, 0.0);
	g_assert_cmpstr (lrg_substance_test_get_note (all), ==, "larger than in life");
	g_assert_cmpuint (lrg_substance_test_get_n_frames (all), ==, 3);
	g_assert_cmpuint (lrg_substance_test_get_frame (all, 2, &a), ==, 1);
	g_assert_cmpfloat (a, ==, 2.0);
	p = lrg_substance_test_get_shape (all, 2, 0, &role, &form, &a, &b, &n);
	g_assert_cmpuint (n, ==, 4);
	g_assert_cmpint (role, ==, LRG_SUBSTANCE_ROLE_PIECE);
	g_assert_cmpint (form, ==, LRG_SUBSTANCE_FORM_AREA);
	g_assert_cmpfloat (b, ==, 0.5);
	g_assert_cmpfloat (p[2].x, ==, 2.0);
	g_assert_nonnull (lrg_substance_test_get_sound (all));
	g_assert_true (lrg_substance_test_unregister ("all-of-it"));

	/* what a part costs: said by the engine, by a game, and by nobody */
	{
		g_autofree gchar *weight = lrg_substance_part_describe_cost ("weight");
		g_autofree gchar *drops = lrg_substance_part_describe_cost ("drops");
		g_autofree gchar *mine = NULL;

		g_assert_nonnull (strstr (weight, "us"));
		g_assert_null (lrg_substance_part_describe_cost ("nobody-has-this"));
		g_assert_nonnull (strstr (drops, " ms "));
		lrg_substance_part_register ("bench-magic", "things float");
		lrg_substance_part_set_cost ("bench-magic", "a wish");
		mine = lrg_substance_part_describe_cost ("bench-magic");
		g_assert_cmpstr (mine, ==, "a wish");
	}
	{
		/* a small hammer is off again sooner than a slow one: Hertz, t ~ v^-1/5 */
		g_autoptr(LrgLayers) steel = all_of (get ("hard-steel"));
		LrgTouchSide         side;
		LrgTouch             touch;

		(void) lrg_touch_side_init (&side, steel, 293.15, 0.0, 0.0);
		lrg_touch_init (&touch, &side, &side);
		near (lrg_touch_get_time (&touch, 0.032, 0.05, 0.01) / lrg_touch_get_time (&touch, 0.001, 0.05, 0.01), pow (32.0, -0.2), 0.02);
	}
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
		{
			LrgSubstanceDoubt *copy = lrg_substance_doubt_copy (doubt);

			g_assert_cmpstr (copy->property, ==, doubt->property);
			g_assert_cmpstr (copy->number, ==, doubt->number);
			lrg_substance_doubt_free (copy);
		}
		if (i > 0)
			g_assert_cmpfloat (doubt->effect, <=, ((LrgSubstanceDoubt *) g_ptr_array_index (doubts, i - 1))->effect);
	}
}

/* Who has no patience gets what was found by then, and is told that it is not all. */
static void
test_patience (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(GPtrArray)         doubts = NULL;
	g_autofree gchar            *text = NULL;

	lrg_substance_bench_set_patience (bench, 0.0);
	doubts = lrg_substance_bench_find_doubts (bench, get ("oak"), "bend");
	g_assert_cmpuint (doubts->len, ==, 0);
	g_assert_false (lrg_substance_bench_get_complete (bench));
	text = lrg_substance_bench_report (bench, get ("oak"));
	g_assert_nonnull (strstr (text, "The search was stopped"));
	g_assert_null (strstr (text, "Nothing: no test"));
	g_clear_pointer (&doubts, g_ptr_array_unref);

	lrg_substance_bench_set_patience (bench, INFINITY);
	doubts = lrg_substance_bench_find_doubts (bench, get ("oak"), "bend");
	g_assert_cmpuint (doubts->len, >, 0);
	g_assert_true (lrg_substance_bench_get_complete (bench));
}

/* Cancelled before, on the way and from another thread: no result, and what a search has
 * found by then. */
static gpointer
cancel_soon (gpointer data)
{
	g_usleep (30000);
	g_cancellable_cancel (data);
	return NULL;
}

static void
test_cancel (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(GCancellable)      cancellable = g_cancellable_new ();
	g_autoptr(GPtrArray)         doubts = NULL;
	g_autoptr(GError)            error = NULL;
	g_autofree gchar            *report = NULL;
	GThread                     *other;

	g_assert_false (lrg_substance_bench_is_cancelled (bench));
	lrg_substance_bench_set_cancellable (bench, cancellable);
	g_assert_false (lrg_substance_bench_is_cancelled (bench));
	/* the longest there is: a thick piece in a fire for a day */
	set (bench, "thickness", "1 m");
	set (bench, "heat.time", "86400 s");
	other = g_thread_new ("cancel", cancel_soon, cancellable);
	doubts = lrg_substance_bench_find_doubts (bench, get ("mild-steel"), "heat");
	g_thread_join (other);
	g_assert_false (lrg_substance_bench_get_complete (bench));
	g_assert_true (lrg_substance_bench_is_cancelled (bench));

	g_assert_null (lrg_substance_bench_run (bench, "heat", get ("mild-steel"), &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	g_clear_error (&error);
	g_assert_null (lrg_substance_bench_run (bench, "bend", get ("oak"), &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_CANCELLED);
	report = lrg_substance_bench_report (bench, get ("oak"));
	g_assert_nonnull (strstr (report, "The search was stopped"));

	/* and as if nothing had been */
	lrg_substance_bench_set_cancellable (bench, NULL);
	g_assert_false (lrg_substance_bench_is_cancelled (bench));
	{
		g_autoptr(LrgSubstanceTest) test = run (bench, "bend", get ("oak"));

		g_assert_nonnull (test);
	}
}

typedef struct
{
	GPtrArray *results;           /* LrgSubstanceTest */
	GPtrArray *doubts;
} Beside;

static gpointer
do_all (gpointer data)
{
	static const gchar *const    names[] = { "oak", "mild-steel", "window-glass" };
	Beside                      *self = data;
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_auto(GStrv)                kinds = lrg_substance_test_list_kinds ();
	guint                        i;
	guint                        m;

	self->results = g_ptr_array_new_with_free_func (g_object_unref);
	for (i = 0; kinds[i] != NULL; i++)
		for (m = 0; m < G_N_ELEMENTS (names); m++)
			g_ptr_array_add (self->results, run (bench, kinds[i], get (names[m])));
	self->doubts = lrg_substance_bench_find_doubts (bench, get ("window-glass"), NULL);
	return NULL;
}

/* Several workers at a time give the numbers that the main thread gives, to the last bit,
 * while parts that have nothing to do with it are switched there. */
static void
test_threads (void)
{
	GThread *threads[4];
	Beside   all[G_N_ELEMENTS (threads)];
	Beside   here;
	guint    i;
	guint    k;
	guint    m;

	(void) do_all (&here);
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
		threads[i] = g_thread_new ("bench", do_all, &all[i]);
	for (i = 0; i < 400; i++)
	{
		LrgSubstanceParts *parts = lrg_substance_parts_get_default ();
		g_autofree gchar  *part = g_strdup_printf ("bench-switch-%u", i % 40);

		lrg_substance_parts_set (parts, part, i % 2 == 0 ? LRG_SUBSTANCE_SWITCH_ON : LRG_SUBSTANCE_SWITCH_OFF);
		lrg_substance_parts_set_factor (parts, part, 1.0 + i);
		if (i % 40 == 39)
			g_assert_true (lrg_substance_parts_set_text (parts, "", NULL));
		g_usleep (1000);
	}
	g_assert_cmpuint (here.doubts->len, >, 0);
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
	{
		g_thread_join (threads[i]);
		g_assert_cmpuint (all[i].results->len, ==, here.results->len);
		for (k = 0; k < here.results->len; k++)
		{
			LrgSubstanceTest *a = g_ptr_array_index (here.results, k);
			LrgSubstanceTest *b = g_ptr_array_index (all[i].results, k);
			g_auto(GStrv)     numbers = lrg_substance_test_list_numbers (a);

			g_assert_cmpstr (lrg_substance_test_get_sentence (a), ==, lrg_substance_test_get_sentence (b));
			for (m = 0; numbers[m] != NULL; m++)
			{
				const gdouble x = lrg_substance_test_get_number (a, numbers[m]);
				const gdouble y = lrg_substance_test_get_number (b, numbers[m]);

				g_assert_true (x == y || (isnan (x) && isnan (y)));
			}
		}
		g_assert_cmpuint (all[i].doubts->len, ==, here.doubts->len);
		for (k = 0; k < here.doubts->len; k++)
		{
			const LrgSubstanceDoubt *a = g_ptr_array_index (here.doubts, k);
			const LrgSubstanceDoubt *b = g_ptr_array_index (all[i].doubts, k);

			g_assert_cmpstr (a->property, ==, b->property);
			g_assert_cmpstr (a->kind, ==, b->kind);
			g_assert_cmpstr (a->number, ==, b->number);
			g_assert_true (a->effect == b->effect);
		}
		g_ptr_array_unref (all[i].results);
		g_ptr_array_unref (all[i].doubts);
	}
	g_ptr_array_unref (here.results);
	g_ptr_array_unref (here.doubts);
}

/* Measured curves are looked for where materials are: beside a level, not below it. */
static void
test_curve_places (void)
{
	static const gchar   curve[] = "type: measured-curve\nsource: me\ntest: pull\nmaterial: beech\nx: \"strain, %\"\ny: \"stress, MPa\"\npoints: [ [0, 0], [1, 2] ]\n";
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
	g_autoptr(GError)    error = NULL;
	g_autofree gchar    *folder = g_dir_make_tmp ("lrg-curves-XXXXXX", &error);
	g_autofree gchar    *below = g_build_filename (folder, "below", NULL);
	g_autofree gchar    *path = g_build_filename (below, "mine.measured.yaml", NULL);
	guint                before;
	guint                way;

	g_assert_no_error (error);
	g_assert_cmpint (g_mkdir (below, 0755), ==, 0);
	g_assert_true (g_file_set_contents (path, curve, -1, &error));
	{
		g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
		g_autoptr(GPtrArray)         curves = lrg_substance_bench_find_curves (bench, "pull", get ("beech"));

		before = curves->len;
	}
	for (way = 0; way < 2; way++)
	{
		g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
		g_autoptr(GPtrArray)         curves = NULL;

		lrg_substance_library_add_folder (library, folder, way == 0 ? LRG_SUBSTANCE_PLACE_LEVEL : LRG_SUBSTANCE_PLACE_PROJECT);
		curves = lrg_substance_bench_find_curves (bench, "pull", get ("beech"));
		g_assert_cmpuint (curves->len, ==, before + way);
	}
	lrg_substance_library_remove_folder (library, folder);
	g_unlink (path);
	g_rmdir (below);
	g_rmdir (folder);
}

/* one curve from a file, with all it says */
static void
test_measured_file (void)
{
	g_autoptr(GError)           error = NULL;
	g_autofree gchar           *folder = g_dir_make_tmp ("lrg-measured-XXXXXX", &error);
	g_autofree gchar           *path = g_build_filename (folder, "mine.measured.yaml", NULL);
	g_autoptr(LrgMeasuredCurve) curve = NULL;
	const LrgSubstancePoint    *p;
	const gchar                *x;
	const gchar                *x_unit;
	guint                       n;

	g_assert_no_error (error);
	g_assert_null (lrg_measured_curve_new_from_file (path, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	g_assert_true (g_file_set_contents (path, "type: measured-curve\ntitle: Mine\nsource: me\nnote: by hand\ntest: pull\nmaterial: oak\nx: \"strain, %\"\ny: \"stress, MPa\"\npoints: [ [0, 0], [1, 2] ]\n", -1, NULL));
	curve = lrg_measured_curve_new_from_file (path, &error);
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_measured_curve_get_title (curve), ==, "Mine");
	g_assert_cmpstr (lrg_measured_curve_get_note (curve), ==, "by hand");
	g_assert_cmpstr (lrg_measured_curve_get_kind (curve), ==, "pull");
	p = lrg_measured_curve_get_points (curve, &n, &x, &x_unit, NULL, NULL);
	g_assert_cmpuint (n, ==, 2);
	g_assert_cmpstr (x, ==, "strain");
	g_assert_cmpstr (x_unit, ==, "%");
	g_assert_cmpfloat (p[1].x, ==, 1.0);
	{
		/* a list where a number goes, and a file as long as no curve is */
		static const gchar *const lists[] = { "[ [0, 0], [[1, 2], 2] ]\n", "[ [0, 0], [1, { a: 2 }] ]\n", "[ [0, 0], [~, 2] ]\n" };
		static const gchar        head[] = "type: measured-curve\nsource: me\ntest: pull\nmaterial: oak\nx: \"strain, %\"\ny: \"stress, MPa\"\npoints: ";
		g_autoptr(GString)        text = g_string_new (head);
		guint                     i;

		for (i = 0; i < G_N_ELEMENTS (lists); i++)
		{
			g_autofree gchar *wrong = g_strconcat (head, lists[i], NULL);

			g_assert_null (lrg_measured_curve_new_from_data (wrong, -1, &error));
			g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE);
			g_clear_error (&error);
		}
		g_string_append (text, "[ [0, 0], [1, 2] ]\n");
		for (i = 0; i < 3000; i++)
			g_string_append_printf (text, "#%99s\n", "");
		g_assert_true (g_file_set_contents (path, text->str, -1, NULL));
		g_assert_null (lrg_measured_curve_new_from_file (path, &error));
		g_assert_nonnull (strstr (error->message, "too many"));
		g_clear_error (&error);
	}
	g_unlink (path);
	g_rmdir (folder);
}

static void
test_measured (void)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	static const struct { const gchar *material; const gchar *kind; gdouble most; } there[] = {
		{ "mild-steel", "pull", 0.1 }, { "concrete", "press", 0.25 }, { "spruce", "bend", 0.35 }, { "window-glass", "pull", 0.12 }, { "gum-rubber", "pull", 0.05 }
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
	g_assert_true (g_str_has_suffix (path, G_DIR_SEPARATOR_S "sea-glass.material.yaml"));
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
	static const gchar *const cases[][3] = { { "usual", "10 mm", NULL }, { "thin", "0.1 mm", "-200 C" }, { "thick", "1 m", "1500 C" } };
	guint                     i;

	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/substance-bench/machine", test_machine);
	g_test_add_func ("/substance-bench/bend", test_bend);
	g_test_add_func ("/substance-bench/others", test_others);
	g_test_add_func ("/substance-bench/ten", test_ten);
	g_test_add_func ("/substance-bench/published", test_published);
	g_test_add_func ("/substance-bench/melted", test_melted);
	g_test_add_func ("/substance-bench/options", test_options);
	g_test_add_func ("/substance-bench/own", test_own);
	g_test_add_func ("/substance-bench/results", test_results);
	g_test_add_func ("/substance-bench/doubts", test_doubts);
	g_test_add_func ("/substance-bench/patience", test_patience);
	g_test_add_func ("/substance-bench/cancel", test_cancel);
	g_test_add_func ("/substance-bench/threads", test_threads);
	g_test_add_func ("/substance-bench/curve-places", test_curve_places);
	g_test_add_func ("/substance-bench/measured-file", test_measured_file);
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
