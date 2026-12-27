/* test-substance.c
 *
 * Copyright 2026 Ben Doty
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSubstance: units, rules, files good and bad, where values come from,
 * curves, pairs, laws, reading again while others read.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#define CLOSE(a, b, share) g_assert_cmpfloat_with_epsilon ((a), (b), fabs ((gdouble) (b)) * (share) + 1e-300)

typedef struct
{
	gchar               *folder;
	LrgSubstanceLibrary *library;
	guint                changed;
	guint                problems;
	gchar               *last;
} Fixture;

static void
write_file (const gchar *folder,
            const gchar *name,
            const gchar *text)
{
	g_autofree gchar  *path = g_build_filename (folder, name, NULL);
	g_autoptr(GError)  error = NULL;

	g_file_set_contents (path, text, -1, &error);
	g_assert_no_error (error);
}

static void
remove_tree (const gchar *folder)
{
	g_autoptr(GDir) dir = g_dir_open (folder, 0, NULL);
	const gchar    *name;

	while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *path = g_build_filename (folder, name, NULL);

		if (g_file_test (path, G_FILE_TEST_IS_DIR) && !g_file_test (path, G_FILE_TEST_IS_SYMLINK))
			remove_tree (path);
		else
			g_unlink (path);
	}
	g_rmdir (folder);
}

static void
on_changed (LrgSubstanceLibrary *library,
            LrgSubstance        *substance,
            Fixture             *f)
{
	f->changed++;
}

static void
on_problem (LrgSubstanceLibrary *library,
            const gchar         *message,
            Fixture             *f)
{
	f->problems++;
	g_free (f->last);
	f->last = g_strdup (message);
}

static void
set_up (Fixture       *f,
        gconstpointer  data)
{
	g_autoptr(GError) error = NULL;

	f->folder = g_dir_make_tmp ("lrg-substance-XXXXXX", &error);
	g_assert_no_error (error);
	write_file (f->folder, "metal.material-class.yaml",
	            "type: material-class\ndensity: 7800\nstiffness: 120 GPa\npoisson-ratio: 0.33\n"
	            "yield-strength: { value: 200 MPa, rule: 0.65 * tensile-strength }\n"
	            "tensile-strength: { value: 350 MPa, rule: hardness / 2.9 }\nhardness: = 2.9 * tensile-strength\n");
	write_file (f->folder, "steel.material.yaml",
	            "type: material\nclass: metal\ndensity: 7.85 g/cm3\n"
	            "stiffness: { value: 210 GPa, temperature: { 20 C: 1, 400 C: 0.7, 600 C: 0.31 } }\n"
	            "yield-strength: 235 MPa\ntensile-strength: 360 MPa\n"
	            "sources:\n  EN 10025-2: yield-strength, tensile-strength\n  guess: density\n");
	f->library = lrg_substance_library_new ();
	g_signal_connect (f->library, "changed", G_CALLBACK (on_changed), f);
	g_signal_connect (f->library, "problem", G_CALLBACK (on_problem), f);
	lrg_substance_library_add_folder (f->library, f->folder, LRG_SUBSTANCE_PLACE_ENGINE);
}

static void
tear_down (Fixture       *f,
           gconstpointer  data)
{
	g_clear_object (&f->library);
	remove_tree (f->folder);
	g_free (f->folder);
	g_free (f->last);
}

static guint
handle (const gchar *name)
{
	return lrg_substance_property_find (name);
}

static gdouble
ask (LrgSubstance *s,
     const gchar  *name)
{
	return lrg_substance_get (s, handle (name));
}

static LrgSubstance *
get (Fixture     *f,
     const gchar *name)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstance      *s = lrg_substance_library_get (f->library, name, &error);

	g_assert_no_error (error);
	g_assert_nonnull (s);
	return s;
}

static LrgSubstance *
made_of (Fixture     *f,
         const gchar *text)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstance      *s = lrg_substance_new_from_data (f->library, "test", text, -1, &error);

	g_assert_no_error (error);
	g_assert_nonnull (s);
	return s;
}

/* @text is refused, and the message has @word in it */
static void
refused (Fixture     *f,
         const gchar *text,
         gint         code,
         const gchar *word)
{
	g_autoptr(GError)       error = NULL;
	g_autoptr(LrgSubstance) s = lrg_substance_new_from_data (f->library, "bad", text, -1, &error);

	if (s != NULL)
		g_error ("accepted: %s", text);
	g_assert_error (error, LRG_SUBSTANCE_ERROR, code);
	if (strstr (error->message, word) == NULL)
		g_error ("no \"%s\" in: %s", word, error->message);
}

/* ---- units ---- */

static void
test_units (void)
{
	static const struct
	{
		const gchar *text;
		const gchar *unit;
		gdouble      is;
	} good[] = {
		{ "7850", "kg/m3", 7850.0 },
		{ "7.85 g/cm3", "kg/m3", 7850.0 },
		{ "7.85 g/cm\302\263", "kg/m3", 7850.0 },
		{ "210 GPa", "Pa", 210e9 },
		{ "30000 ksi", "Pa", 206.84e9 },
		{ "120 HB", "Pa", 1.1768e9 },
		{ "20 C", "K", 293.15 },
		{ "68 F", "K", 293.15 },
		{ "20 \302\260C", "K", 293.15 },
		{ "12e-6 1/K", "1/K", 12e-6 },
		{ "12e-6 1/C", "1/K", 12e-6 },
		{ "4 MPa m^1/2", "Pa m^1/2", 4e6 },
		{ "4 MPa m^0.5", "Pa m^1/2", 4e6 },
		{ "0.6 W/(m K)", "W/(m K)", 0.6 },
		{ "0.6 W/m/K", "W/(m K)", 0.6 },
		{ "0.6 W m^-1 K^-1", "W/(m K)", 0.6 },
		{ "2 mm/min^1/2", "m/s^1/2", 2e-3 / 7.745967 },
		{ "25 um/year", "m/s", 25e-6 / 31557600.0 },
		{ "26 %", "1", 0.26 },
		{ "1.43e-7 ohm m", "ohm m", 1.43e-7 },
		{ "-0.65 V", "V", -0.65 },
		{ "18 MJ/kg", "J/kg", 18e6 },
		{ "1.5707963 rad", "degrees", 90.0 },
		{ ".5", "1", 0.5 },
		{ "  5 mm", "m", 0.005 }
	};
	static const struct
	{
		const gchar *text;
		const gchar *unit;
		gint         code;
	} bad[] = {
		{ "heavy", "kg/m3", LRG_SUBSTANCE_ERROR_PARSE },
		{ "nan", "kg/m3", LRG_SUBSTANCE_ERROR_PARSE },
		{ "inf", "kg/m3", LRG_SUBSTANCE_ERROR_PARSE },
		{ "0x10", "kg/m3", LRG_SUBSTANCE_ERROR_PARSE },
		{ "1e999", "kg/m3", LRG_SUBSTANCE_ERROR_PARSE },
		{ "7,850", "kg/m3", LRG_SUBSTANCE_ERROR_PARSE },
		{ "", "kg/m3", LRG_SUBSTANCE_ERROR_PARSE },
		{ "210 GPa", "kg/m3", LRG_SUBSTANCE_ERROR_UNIT },
		{ "210 GPq", "Pa", LRG_SUBSTANCE_ERROR_UNIT },
		{ "5 m^", "m", LRG_SUBSTANCE_ERROR_UNIT },
		{ "5 m^99", "m", LRG_SUBSTANCE_ERROR_UNIT },
		{ "5 (m", "m", LRG_SUBSTANCE_ERROR_UNIT },
		{ "5 m)", "m", LRG_SUBSTANCE_ERROR_UNIT },
		{ "5 ((((((m))))))", "m", LRG_SUBSTANCE_ERROR_UNIT },
		{ "5 kg", "1", LRG_SUBSTANCE_ERROR_UNIT }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (good); i++)
	{
		g_autoptr(GError) error = NULL;
		gdouble           v;

		lrg_substance_parse_number (good[i].text, good[i].unit, &v, &error);
		g_assert_no_error (error);
		CLOSE (v, good[i].is, 1e-4);
	}
	for (i = 0; i < G_N_ELEMENTS (bad); i++)
	{
		g_autoptr(GError) error = NULL;
		gdouble           v;

		if (lrg_substance_parse_number (bad[i].text, bad[i].unit, &v, &error))
			g_error ("\"%s\" was read as %g %s", bad[i].text, v, bad[i].unit);
		g_assert_error (error, LRG_SUBSTANCE_ERROR, bad[i].code);
		g_assert_true (isnan (v));
	}
	/* what is written is read again */
	for (i = 1; i <= lrg_substance_property_get_count (); i++)
	{
		const LrgSubstanceProperty *p = lrg_substance_property_get (i);
		static const gdouble        tries[] = { 1.2345e-9, 3.3, 293.15, 7850.0, 2.1e11 };
		guint                       k;

		for (k = 0; k < G_N_ELEMENTS (tries) && p->kind == LRG_SUBSTANCE_KIND_NUMBER; k++)
		{
			g_autofree gchar  *text = lrg_substance_format_number (tries[k], p->unit);
			g_autoptr(GError)  error = NULL;
			gdouble            v;

			lrg_substance_parse_number (text, p->unit, &v, &error);
			g_assert_no_error (error);
			/* a temperature near absolute zero loses digits in Celsius */
			g_assert_cmpfloat_with_epsilon (v, tries[k], tries[k] * 1e-5 + (strcmp (p->unit, "K") == 0 ? 1e-4 : 0.0));
		}
	}
}

/* ---- the registry ---- */

static void
test_registry (void)
{
	/* the names all parts of the epic agreed on */
	static const gchar *const common[][2] = {
		{ "class", "" }, { "density", "kg/m3" }, { "stiffness", "Pa" }, { "poisson-ratio", "1" }, { "yield-strength", "Pa" },
		{ "tensile-strength", "Pa" }, { "compressive-strength", "Pa" }, { "shear-strength", "Pa" }, { "strain-at-break", "1" },
		{ "toughness", "Pa m^1/2" }, { "hardness", "Pa" }, { "damping", "1" }, { "grain-ratio", "1" }, { "conductivity", "W/(m K)" },
		{ "heat-capacity", "J/(kg K)" }, { "expansion", "1/K" }, { "softening-point", "K" }, { "melting-point", "K" },
		{ "melting-heat", "J/kg" }, { "melts-into", "" }, { "ignition-point", "K" }, { "burning-heat", "J/kg" }, { "char-share", "1" },
		{ "ash-share", "1" }, { "water-capacity", "1" }, { "water-uptake", "kg/(m2 s^1/2)" }, { "water-angle", "degrees" },
		{ "water-angle-spread", "degrees" }, { "swelling", "1" }, { "corrosion-rate", "m/s" }, { "rot-rate", "1/s" }, { "roughness-depth", "m" }
	};
	g_autoptr(LrgSubstanceProperty) p = lrg_substance_property_new ("test-magic", "J/kg", "how magic it is");
	g_autoptr(LrgSubstanceProperty) q = lrg_substance_property_new ("test-magic", "Pa", NULL);
	g_autoptr(GError)               error = NULL;
	LrgSubstanceProperty           *copy;
	guint                           made;
	guint                           i;

	for (i = 0; i < G_N_ELEMENTS (common); i++)
	{
		const LrgSubstanceProperty *there = lrg_substance_property_get (handle (common[i][0]));

		g_assert_nonnull (there);
		g_assert_true (there->declared);
		g_assert_cmpstr (there->unit, ==, common[i][1]);
	}
	g_assert_cmpuint (handle ("test-magic"), ==, 0);
	made = lrg_substance_property_register (p, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (made, !=, 0);
	g_assert_cmpuint (lrg_substance_property_register (p, &error), ==, made);
	g_assert_no_error (error);
	/* the same name for something else */
	g_assert_cmpuint (lrg_substance_property_register (q, &error), ==, 0);
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_EXISTS);
	g_clear_error (&error);
	copy = lrg_substance_property_copy (p);
	g_assert_cmpstr (copy->meaning, ==, p->meaning);
	lrg_substance_property_free (copy);
	g_set_str (&q->unit, "furlong");
	g_set_str (&q->name, "test-other");
	g_assert_cmpuint (lrg_substance_property_register (q, &error), ==, 0);
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_UNIT);
	g_clear_error (&error);
	g_set_str (&q->unit, NULL);
	q->rule = g_strdup ("stiffness /");
	g_assert_cmpuint (lrg_substance_property_register (q, &error), ==, 0);
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE);

	g_assert_cmpstr (lrg_substance_property_suggest ("stifness"), ==, "stiffness");
	g_assert_cmpstr (lrg_substance_property_suggest ("youngs-modulus"), ==, "stiffness");
	g_assert_cmpstr (lrg_substance_property_suggest ("Specific Heat"), ==, "heat-capacity");
	g_assert_null (lrg_substance_property_suggest ("glows-when-struck"));
	g_assert_null (lrg_substance_property_suggest ("taste"));
}

/* ---- where values come from ---- */

static void
test_three_lines (Fixture       *f,
                  gconstpointer  data)
{
	g_autoptr(LrgSubstance)  s = made_of (f, "type: material\nbased-on: steel\ndensity: 3200\n");
	const gchar * const     *lineage = lrg_substance_get_lineage (s);
	const guint              tensile = handle ("tensile-strength");
	g_autofree gchar        *text = NULL;

	g_assert_cmpfloat (ask (s, "density"), ==, 3200.0);
	g_assert_cmpint (lrg_substance_get_origin (s, handle ("density")), ==, LRG_SUBSTANCE_ORIGIN_GIVEN);
	CLOSE (lrg_substance_get (s, tensile), 360e6, 1e-9);
	g_assert_cmpint (lrg_substance_get_origin (s, tensile), ==, LRG_SUBSTANCE_ORIGIN_TAKEN_OVER);
	g_assert_cmpstr (lrg_substance_get_giver (s, tensile), ==, "steel");
	g_assert_cmpstr (lrg_substance_get_source (s, tensile), ==, "EN 10025-2");
	g_assert_false (lrg_substance_is_guess (s, tensile));
	/* by the rule of its class, though the class has a number too */
	CLOSE (ask (s, "hardness"), 2.9 * 360e6, 1e-9);
	g_assert_cmpint (lrg_substance_get_origin (s, handle ("hardness")), ==, LRG_SUBSTANCE_ORIGIN_WORKED_OUT);
	g_assert_true (lrg_substance_is_guess (s, handle ("hardness")));
	/* the class */
	CLOSE (ask (s, "poisson-ratio"), 0.33, 1e-9);
	g_assert_cmpint (lrg_substance_get_origin (s, handle ("poisson-ratio")), ==, LRG_SUBSTANCE_ORIGIN_GUESSED);
	/* a law, on numbers of its own */
	CLOSE (ask (s, "sound-speed"), sqrt (210e9 / 3200.0), 1e-9);
	CLOSE (ask (s, "shear-stiffness"), 210e9 / 2.66, 1e-9);
	g_assert_cmpstr (lrg_substance_get_class_name (s), ==, "metal");
	g_assert_cmpstr (lrg_substance_get_text (s, handle ("class")), ==, "metal");
	g_assert_cmpuint (g_strv_length ((gchar **) lineage), ==, 3);
	g_assert_cmpstr (lineage[0], ==, "test");
	g_assert_cmpstr (lineage[1], ==, "steel");
	g_assert_cmpstr (lineage[2], ==, "metal");
	text = lrg_substance_describe (s, tensile);
	g_assert_cmpstr (text, ==, "360 MPa, taken over from steel (EN 10025-2)");
	/* nobody knows */
	g_assert_true (isnan (ask (s, "ignition-point")));
	g_assert_cmpint (lrg_substance_get_origin (s, handle ("ignition-point")), ==, LRG_SUBSTANCE_ORIGIN_UNKNOWN);
}

static void
test_rules (Fixture       *f,
            gconstpointer  data)
{
	g_autoptr(LrgSubstance) hard = made_of (f, "type: material\nclass: metal\nhardness: 500 HB\n");
	g_autoptr(LrgSubstance) own = made_of (f, "type: material\nclass: metal\nstiffness: = 2 * density * 1e6 ^ 1\ntest-shine: = stiffness ^ 0.5 + min(1, 2) - -3\n");
	g_autoptr(LrgSubstance) soft = made_of (f, "type: material\nbased-on: steel\nyield-strength: 900 MPa\n");
	g_autoptr(LrgSubstance) circle = made_of (f, "type: material\nclass: metal\ntest-a: = test-b\ntest-b: = test-a\ntest-c: = test-c + 1\n");

	/* strength from hardness, yield from strength */
	CLOSE (ask (hard, "tensile-strength"), 500 * 9.80665e6 / 2.9, 1e-9);
	CLOSE (ask (hard, "yield-strength"), 0.65 * 500 * 9.80665e6 / 2.9, 1e-9);
	CLOSE (ask (own, "stiffness"), 2 * 7800e6, 1e-9);
	CLOSE (ask (own, "test-shine"), sqrt (15.6e9) + 4.0, 1e-9);
	g_assert_true (lrg_substance_is_guess (own, handle ("stiffness")));
	/* nothing breaks before it bends: what was taken over gives way */
	CLOSE (ask (soft, "tensile-strength"), 900e6, 1e-9);
	CLOSE (ask (soft, "shear-strength"), 540e6, 1e-9);
	g_assert_true (lrg_substance_is_guess (soft, handle ("tensile-strength")));
	g_assert_true (isnan (ask (circle, "test-a")));
	g_assert_true (isnan (ask (circle, "test-c")));

	refused (f, "type: material\nclass: metal\nsound-speed: 5000\n", LRG_SUBSTANCE_ERROR_PARSE, "follows from sqrt(stiffness / density)");
	refused (f, "type: material\nclass: metal\nstiffness: = 2 *\n", LRG_SUBSTANCE_ERROR_PARSE, "ends too early");
	refused (f, "type: material\nclass: metal\nstiffness: = cos(3)\n", LRG_SUBSTANCE_ERROR_PARSE, "only knows");
	refused (f, "type: material\nclass: metal\nstiffness: = ((((((((((((((((((((1))))))))))))))))))))\n", LRG_SUBSTANCE_ERROR_PARSE, "deeply");
	refused (f, "type: material\nclass: metal\nyield-strength: 500 MPa\ntensile-strength: 400 MPa\n", LRG_SUBSTANCE_ERROR_RANGE, "break before");
}

/* A rule that asks two others, which ask two others, ...: 2^40 steps for one
 * number, unless somebody counts. */
static void
test_endless_rule (Fixture       *f,
                   gconstpointer  data)
{
	g_autoptr(GString)      text = g_string_new ("type: material\nclass: metal\ntest-r0: 1\n");
	g_autoptr(LrgSubstance) s = NULL;
	guint                   i;

	for (i = 1; i <= 40; i++)
		g_string_append_printf (text, "test-r%u: = test-r%u + test-r%u\n", i, i - 1, i - 1);
	s = made_of (f, text->str);
	g_assert_cmpfloat (ask (s, "test-r5"), ==, 32.0);
	g_assert_true (isnan (ask (s, "test-r40")));
}

static void
test_curves (Fixture       *f,
             gconstpointer  data)
{
	g_autoptr(LrgSubstance) s = made_of (f,
	                                     "type: material\nclass: metal\n"
	                                     "stiffness: { temperature: { 600 C: 50 GPa, 0 C: 200 GPa, 300 C: 150 GPa } }\n"
	                                     "yield-strength:\n  value: 100 MPa\n"
	                                     "  temperature: { 20 C: 1, 120 C: 0.5 }\n"
	                                     "  rate: { 0.001 1/s: 1, 10 1/s: 2 }\n"
	                                     "  wetness: { 0: 1, 0.5: 0.8 }\n"
	                                     "sound-absorption: { frequency: { 125 Hz: 0.1, 500 Hz: 0.3 } }\n");
	g_autoptr(LrgSubstance) child = made_of (f, "type: material\nbased-on: steel\nstiffness: 100 GPa\n");
	const guint             e = handle ("stiffness");
	const guint             y = handle ("yield-strength");
	const guint             a = handle ("sound-absorption");
	const guint             v = handle ("sound-speed");

	CLOSE (lrg_substance_get (s, e), 200e9 - 20.0 / 300.0 * 50e9, 1e-9);
	CLOSE (lrg_substance_get_at (s, e, 273.15 + 450, NAN, NAN), 100e9, 1e-9);
	/* outside the last value holds, also for nonsense */
	CLOSE (lrg_substance_get_at (s, e, 5000, NAN, NAN), 50e9, 1e-9);
	CLOSE (lrg_substance_get_at (s, e, -1, NAN, NAN), 200e9, 1e-9);
	CLOSE (lrg_substance_get_at (s, e, INFINITY, INFINITY, -INFINITY), 50e9, 1e-9);
	CLOSE (lrg_substance_get_at (s, y, 273.15 + 70, 0.25, NAN), 100e6 * 0.75 * 0.9, 1e-9);
	g_assert_cmpfloat (lrg_substance_get_at (s, y, NAN, NAN, 0), ==, lrg_substance_get (s, y));
	/* by its logarithm */
	CLOSE (lrg_substance_get_at (s, y, NAN, NAN, 0.1), 150e6, 1e-9);
	CLOSE (lrg_substance_get_along (s, a, LRG_SUBSTANCE_AXIS_FREQUENCY, 250), 0.2, 1e-6);
	CLOSE (lrg_substance_get (s, a), 0.3, 1e-6);
	/* what follows from it changes with it */
	CLOSE (lrg_substance_get_at (s, v, 273.15 + 450, NAN, NAN), sqrt (100e9 / 7800.0), 1e-9);
	g_assert_true (lrg_substance_has_curve (s, v, LRG_SUBSTANCE_AXIS_TEMPERATURE));
	g_assert_false (lrg_substance_has_curve (s, v, LRG_SUBSTANCE_AXIS_RATE));
	/* only a number written: it softens like what it is based on */
	CLOSE (lrg_substance_get (child, e), 100e9, 1e-9);
	CLOSE (lrg_substance_get_at (child, e, 673.15, NAN, NAN), 70e9, 1e-9);
	g_assert_cmpfloat (lrg_substance_ask (child, "stiffness", 673.15, NAN, NAN), ==, lrg_substance_get_at (child, e, 673.15, NAN, NAN));
	g_assert_true (isnan (lrg_substance_ask (child, "nobody-knows", NAN, NAN, NAN)));

	refused (f, "type: material\nclass: metal\nstiffness: { temperature: { 20 C: 1 GPa } }\n", LRG_SUBSTANCE_ERROR_PARSE, "2 to 64");
	refused (f, "type: material\nclass: metal\nstiffness: { temperature: { 20 C: 1 GPa, 293.15: 2 GPa } }\n", LRG_SUBSTANCE_ERROR_PARSE, "two values");
	refused (f, "type: material\nclass: metal\nstiffness: { temperature: { 20 C: 1 GPa, 30 C: 2 kg } }\n", LRG_SUBSTANCE_ERROR_UNIT, "does not measure");
	refused (f, "type: material\nclass: metal\nstiffness: { temperature: { 20 C: 1 GPa, 30 C: 2 GPa }, wetness: { 0: 1, 1: 2 } }\n", LRG_SUBSTANCE_ERROR_PARSE, "value");
	refused (f, "type: material\nclass: metal\nstiffness: { rate: { 0: 1 GPa, 1: 2 GPa } }\n", LRG_SUBSTANCE_ERROR_RANGE, "no point");
	refused (f, "type: material\nclass: metal\nstiffness: { value: 1 GPa, temperature: { 20 C: 1, 30 C: -2 } }\n", LRG_SUBSTANCE_ERROR_RANGE, "nothing has");
	refused (f, "type: material\nclass: metal\nstiffness: { value: 1 GPa, weather: { 20 C: 1, 30 C: 2 } }\n", LRG_SUBSTANCE_ERROR_PARSE, "weather");
}

static void
test_own (Fixture       *f,
          gconstpointer  data)
{
	g_autoptr(LrgSubstance)         s = made_of (f, "type: material\nbased-on: steel\ntest-taste: 0.8\ntest-power: 3 kW\n"
	                                                "test-tint: \"#ff8000\"\ntest-song: la la\ntest-late: 2 km\n");
	g_autoptr(LrgSubstanceProperty) late = lrg_substance_property_new ("test-late", "m", "declared after it was read");
	g_autoptr(LrgSubstanceProperty) all = lrg_substance_property_new ("test-usual", "K", "everything has it");
	g_autoptr(GError)               error = NULL;
	g_autofree gchar               *text = NULL;
	g_autoptr(LrgSubstance)         again = NULL;
	gfloat                          color[4];

	g_assert_cmpfloat (ask (s, "test-taste"), ==, 0.8);
	g_assert_cmpfloat (ask (s, "test-power"), ==, 3000.0);
	g_assert_cmpstr (lrg_substance_get_text (s, handle ("test-song")), ==, "la la");
	g_assert_true (lrg_substance_get_color (s, handle ("test-tint"), color));
	g_assert_cmpfloat (color[0], ==, 1.0f);
	g_assert_cmpfloat_with_epsilon (color[1], 128.0f / 255.0f, 1e-6f);
	g_assert_cmpfloat (color[3], ==, 1.0f);
	g_assert_false (lrg_substance_get_color (s, handle ("test-song"), color));
	/* told what it is only now */
	lrg_substance_property_register (late, &error);
	g_assert_no_error (error);
	all->fallback = 77.0;
	lrg_substance_property_register (all, &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (ask (s, "test-late"), ==, 2000.0);
	g_assert_cmpfloat (ask (s, "test-usual"), ==, 77.0);
	g_assert_true (lrg_substance_is_guess (s, handle ("test-usual")));
	g_assert_cmpfloat (ask (get (f, "steel"), "test-usual"), ==, 77.0);
	/* saved and read again */
	text = lrg_substance_to_data (s);
	again = made_of (f, text);
	g_assert_cmpfloat (ask (again, "test-taste"), ==, 0.8);
	g_assert_cmpfloat (ask (again, "test-power"), ==, 3000.0);
	g_assert_cmpstr (lrg_substance_get_text (again, handle ("test-song")), ==, "la la");
	g_assert_true (lrg_substance_get_color (again, handle ("test-tint"), color));
}

/* ---- bad files ---- */

/* Thousands of files, a tenth of them nonsense, in chains and circles. */
static void
test_thousands (Fixture       *f,
                gconstpointer  data)
{
	const guint   n = 3000;
	const gint64  start = g_get_monotonic_time ();
	gint64        read;
	g_auto(GStrv) names = NULL;
	guint         good = 0;
	guint         i;

	for (i = 0; i < n; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("m%u.material.yaml", i);
		g_autofree gchar *text = NULL;

		if (i % 10 == 9)
			/* these end in a circle */
			text = g_strdup_printf ("type: material\nbased-on: m%u\n", i % 100 == 99 ? i - 10 : i + 10);
		else if (i % 10 == 0)
			text = g_strdup_printf ("type: material\nbased-on: steel\ndensity: %u\n", 1000 + i);
		else
			text = g_strdup_printf ("type: material\nbased-on: m%u\nhardness: %u MPa\n", i - 1, 100 + i);
		write_file (f->folder, name, text);
	}
	read = g_get_monotonic_time ();
	names = lrg_substance_library_list (f->library);
	g_assert_cmpuint (g_strv_length (names), ==, n + 1);
	for (i = 0; names[i] != NULL; i++)
		good += lrg_substance_library_get (f->library, names[i], NULL) != NULL ? 1 : 0;
	g_assert_cmpuint (good, ==, n - n / 10 + 1);
	g_test_message ("%u files written in %.2f s, read in %.2f s", n, 1e-6 * (gdouble) (read - start), 1e-6 * (gdouble) (g_get_monotonic_time () - read));
	read = g_get_monotonic_time ();
	g_assert_cmpuint (lrg_substance_library_refresh (f->library), ==, 0);
	g_test_message ("looked at again in %.2f s", 1e-6 * (gdouble) (g_get_monotonic_time () - read));
}

/* Properties of a game from a file: unit, range, rule, and what others have. */
static void
test_own_file (Fixture       *f,
               gconstpointer  data)
{
	g_autoptr(GError)           error = NULL;
	g_autoptr(LrgSubstance)     wand = NULL;
	const LrgSubstanceProperty *p;
	guint                       magic;

	write_file (f->folder, "game.material-properties.yaml",
	            "type: material-properties\nabout: What this game adds.\n"
	            "file-magic: { unit: J/kg, from: 0, to: 1 MJ/kg, usual-to: 10 kJ/kg, otherwise: 5, meaning: how much magic is in it, also: sorcery mana }\n"
	            "file-luck: { from: 0, to: 1, rule: = 1 / (1 + file-magic), always: true }\n"
	            "file-aura: { kind: color }\nfile-depth: mm\n");
	/* the unit counts for materials read before and after */
	g_assert_cmpfloat (ask (get (f, "steel"), "file-magic"), ==, 5.0);
	g_assert_cmpfloat_with_epsilon (ask (get (f, "steel"), "file-luck"), 1.0 / 6.0, 1e-9);
	magic = handle ("file-magic");
	p = lrg_substance_property_get (magic);
	g_assert_true (p->declared && p->maximum == 1e6 && p->usual_maximum == 1e4);
	g_assert_cmpstr (p->meaning, ==, "how much magic is in it");
	g_assert_cmpstr (lrg_substance_property_suggest ("mana"), ==, "file-magic");
	wand = made_of (f, "type: material\nbased-on: steel\nfile-magic: 3 kJ/kg\nfile-aura: \"#ff00ff\"\nfile-depth: 2 cm\n");
	g_assert_cmpfloat (lrg_substance_get (wand, magic), ==, 3000.0);
	g_assert_cmpfloat (ask (wand, "file-depth"), ==, 20.0);
	refused (f, "type: material\nbased-on: steel\nfile-magic: -1\n", LRG_SUBSTANCE_ERROR_RANGE, "how much magic");
	refused (f, "type: material\nbased-on: steel\nfile-magic: 3 kg\n", LRG_SUBSTANCE_ERROR_UNIT, "J/kg");
	refused (f, "type: material\nbased-on: steel\nfile-luck: 1\n", LRG_SUBSTANCE_ERROR_PARSE, "never written");
	/* another range while the game runs */
	write_file (f->folder, "game.material-properties.yaml",
	            "type: material-properties\nfile-magic: { unit: J/kg, from: 0, to: 2 MJ/kg, otherwise: 7, meaning: more of it }\n");
	lrg_substance_library_refresh (f->library);
	g_assert_cmpfloat (ask (get (f, "steel"), "file-magic"), ==, 7.0);
	g_assert_cmpfloat (lrg_substance_property_get (magic)->maximum, ==, 2e6);
	g_assert_cmpuint (f->problems, ==, 0);
	/* the engine's stay as they are, and nonsense says where it is */
	write_file (f->folder, "game.material-properties.yaml", "type: material-properties\ndensity: { unit: J/kg }\n");
	lrg_substance_library_refresh (f->library);
	g_assert_cmpuint (f->problems, ==, 1);
	g_assert_nonnull (strstr (f->last, "game.material-properties.yaml:2: there is a property density already"));
	g_assert_cmpstr (lrg_substance_property_get (handle ("density"))->unit, ==, "kg/m3");
	write_file (f->folder, "game.material-properties.yaml", "type: material-properties\nfile-magic: { unit: J/kg, form: 0 }\n");
	lrg_substance_library_refresh (f->library);
	g_assert_nonnull (strstr (f->last, "game.material-properties.yaml:2: file-magic: \"form\" is not understood here; there are unit"));
	write_file (f->folder, "game.material-properties.yaml", "type: material-properties\nfile-magic: { unit: J/kg, from: 1 kg }\n");
	lrg_substance_library_refresh (f->library);
	g_assert_nonnull (strstr (f->last, ":2: file-magic: from: "));
	/* code that knows it already agrees, or is told */
	{
		g_autoptr(LrgSubstanceProperty) other = lrg_substance_property_new ("file-magic", "kg", NULL);

		g_assert_cmpuint (lrg_substance_property_register (other, &error), ==, 0);
		g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_EXISTS);
	}
}

static void
test_refused (Fixture       *f,
              gconstpointer  data)
{
	g_autoptr(LrgSubstance) light = NULL;
	g_autoptr(LrgSubstance) bare = NULL;
	g_autofree gchar       *text = NULL;

	refused (f, "", LRG_SUBSTANCE_ERROR_PARSE, "bad");
	refused (f, "{", LRG_SUBSTANCE_ERROR_PARSE, "bad");
	refused (f, "- a\n- b\n", LRG_SUBSTANCE_ERROR_PARSE, "lines like");
	refused (f, "density: 3\n", LRG_SUBSTANCE_ERROR_PARSE, "type: material");
	refused (f, "type: sprite\n", LRG_SUBSTANCE_ERROR_PARSE, "type: material");
	refused (f, "type: material\ndensity: 3\n", LRG_SUBSTANCE_ERROR_PARSE, "based-on");
	refused (f, "type: material\nbased-on: stel\n", LRG_SUBSTANCE_ERROR_NOT_FOUND, "did you mean \"steel\"");
	refused (f, "type: material\nbased-on: ../../etc/passwd\n", LRG_SUBSTANCE_ERROR_PARSE, "no name");
	refused (f, "type: material\nclass: mettal\n", LRG_SUBSTANCE_ERROR_NOT_FOUND, "there are metal");
	refused (f, "type: material\nbased-on: bad\n", LRG_SUBSTANCE_ERROR_CIRCLE, "itself");
	refused (f, "type: material\nclass: metal\n\ndensity: -3\n", LRG_SUBSTANCE_ERROR_RANGE, "bad:4: density: nothing has -3 kg/m3");
	refused (f, "type: material\nclass: metal\ndensity: 210 GPa\n", LRG_SUBSTANCE_ERROR_UNIT, "the unit is kg/m3");
	refused (f, "type: material\nclass: metal\ndensity: .nan\n", LRG_SUBSTANCE_ERROR_PARSE, "no number");
	refused (f, "type: material\nclass: metal\ndensity:\n", LRG_SUBSTANCE_ERROR_PARSE, "no value");
	refused (f, "type: material\nclass: metal\ndensity: [1, 2]\n", LRG_SUBSTANCE_ERROR_PARSE, "no value");
	refused (f, "type: material\nclass: metal\npoisson-ratio: 0.7\n", LRG_SUBSTANCE_ERROR_RANGE, "0.5");
	refused (f, "type: material\nclass: metal\ncolor: brown\n", LRG_SUBSTANCE_ERROR_PARSE, "no colour");
	refused (f, "type: material\nclass: metal\n\"a b\": 3\n", LRG_SUBSTANCE_ERROR_PARSE, "no name of a property");
	refused (f, "type: material\nclass: metal\ndensity: 3\nsources:\n  a book: stiffness\n", LRG_SUBSTANCE_ERROR_PARSE, "not in this file");
	refused (f, "type: material\nclass: metal\ntitle: \"\xff\"\n", LRG_SUBSTANCE_ERROR_PARSE, "UTF-8");
	/* "none" stands against class and rule, and against what it is based on */
	bare = made_of (f, "type: material\nbased-on: steel\nstiffness: none\ntensile-strength: none\n");
	g_assert_true (isnan (ask (bare, "stiffness")));
	g_assert_true (isnan (lrg_substance_get_at (bare, handle ("stiffness"), 500, NAN, NAN)));
	g_assert_true (isnan (ask (bare, "sound-speed")));
	g_assert_cmpint (lrg_substance_get_origin (bare, handle ("stiffness")), ==, LRG_SUBSTANCE_ORIGIN_GIVEN);
	text = lrg_substance_describe (bare, handle ("stiffness"));
	g_assert_cmpstr (text, ==, "none");
	CLOSE (ask (bare, "yield-strength"), 235e6, 1e-9);
	/* unusual is allowed: lighter than air */
	light = made_of (f, "type: material\nclass: metal\ndensity: 0.2\n");
	g_assert_cmpfloat (ask (light, "density"), ==, 0.2);
	/* what people write by mistake is told how it is written */
	refused (f, "type: material\nbased-on: steel\ndensity: 3,2 g/cm3\n", LRG_SUBSTANCE_ERROR_PARSE, "3.2");
	refused (f, "type: material\nbased-on: steel\nstiffness: 11 gpa\n", LRG_SUBSTANCE_ERROR_UNIT, "did you mean \"GPa\"");
	refused (f, "type: material\nbased-on: steel\ndensity 3\n", LRG_SUBSTANCE_ERROR_PARSE, "name: value");
	refused (f, "based-on: steel\n", LRG_SUBSTANCE_ERROR_PARSE, "missing");
	refused (f, "type: material\nbased-on: steel\nstiffness: { 20: 5 GPa, 60: 1 GPa }\n", LRG_SUBSTANCE_ERROR_PARSE, "temperature: {");
	refused (f, "type: material\nclass: plasma\n", LRG_SUBSTANCE_ERROR_NOT_FOUND, "plasma.material-class.yaml");
	/* a curve may leave out what it goes by when its units say it */
	{
		g_autoptr(LrgSubstance) hot = made_of (f, "type: material\nbased-on: steel\nstiffness: { 20 C: 200 GPa, 120 C: 100 GPa }\n"
		                                          "yield-strength: { 0.001 1/s: 100 MPa, 10 1/s: 200 MPa }\nsound-absorption: { 125 Hz: 0.1, 2 kHz: 0.3 }\n");

		CLOSE (lrg_substance_get_at (hot, handle ("stiffness"), 343.15, NAN, NAN), 150e9, 1e-9);
		CLOSE (lrg_substance_get_at (hot, handle ("yield-strength"), NAN, NAN, 0.1), 150e6, 1e-9);
		CLOSE (lrg_substance_get_along (hot, handle ("sound-absorption"), LRG_SUBSTANCE_AXIS_FREQUENCY, 500.0), 0.2, 1e-9);
	}
}

static void
test_hostile (Fixture       *f,
              gconstpointer  data)
{
	static const gchar seed[] = "type: material\nclass: metal\nstiffness: { value: 210 GPa, temperature: { 20 C: 1, 400 C: 0.7 } }\n"
	                            "hardness: = 2.9 * (tensile-strength + 1)\nsources:\n  a: hardness\n";
	g_autoptr(GString) big = g_string_new ("type: material\nclass: metal\n");
	g_autoptr(GString) deep = g_string_new ("type: material\nclass: metal\ndensity: ");
	g_autoptr(GError)  error = NULL;
	guint32            random = 12345;
	guint              i;
	guint              k;

	while (big->len < 300000)
		g_string_append_printf (big, "about-%" G_GSIZE_FORMAT ": 1\n", big->len);
	refused (f, big->str, LRG_SUBSTANCE_ERROR_PARSE, "too many");
	g_string_assign (big, "type: material\nclass: metal\n");
	for (i = 0; i < 600; i++)
		g_string_append_printf (big, "a%u: 1\n", i);
	refused (f, big->str, LRG_SUBSTANCE_ERROR_PARSE, "too many");
	for (i = 0; i < 20000; i++)
		g_string_append_c (deep, '[');
	refused (f, deep->str, LRG_SUBSTANCE_ERROR_PARSE, "bad");
	/* aliases of aliases */
	refused (f, "a: &a [x,x,x,x,x,x,x,x,x]\nb: &b [*a,*a,*a,*a,*a,*a,*a,*a,*a]\nc: &c [*b,*b,*b,*b,*b,*b,*b,*b,*b]\n"
	            "d: &d [*c,*c,*c,*c,*c,*c,*c,*c,*c]\ne: &e [*d,*d,*d,*d,*d,*d,*d,*d,*d]\nf: &f [*e,*e,*e,*e,*e,*e,*e,*e,*e]\n"
	            "g: &g [*f,*f,*f,*f,*f,*f,*f,*f,*f]\ndensity: *g\n", LRG_SUBSTANCE_ERROR_PARSE, "");
	/* a circle over three files, and a chain without end */
	write_file (f->folder, "a.material.yaml", "type: material\nbased-on: b\n");
	write_file (f->folder, "b.material.yaml", "type: material\nbased-on: c\n");
	write_file (f->folder, "c.material.yaml", "type: material\nbased-on: a\n");
	for (i = 0; i < 60; i++)
	{
		g_autofree gchar *name = g_strdup_printf ("link%u.material.yaml", i);
		g_autofree gchar *text = i < 59 ? g_strdup_printf ("type: material\nbased-on: link%u\n", i + 1) : g_strdup ("type: material\nbased-on: steel\n");

		write_file (f->folder, name, text);
	}
	lrg_substance_library_refresh (f->library);
	g_assert_null (lrg_substance_library_get (f->library, "a", &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_CIRCLE);
	g_assert_nonnull (strstr (error->message, "a, b, c, a"));
	g_clear_error (&error);
	g_assert_null (lrg_substance_library_get (f->library, "link0", &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_CIRCLE);
	g_clear_error (&error);
	g_assert_nonnull (get (f, "link40"));
	/* letters thrown about: anything may come out, but nothing breaks */
	for (i = 0; i < 4000; i++)
	{
		g_autofree gchar       *text = g_strdup (seed);
		g_autoptr(LrgSubstance) s = NULL;

		for (k = 0; k < 1 + i % 4; k++)
		{
			random = random * 1664525u + 1013904223u;
			text[(random >> 8) % (sizeof seed - 1)] = (gchar) (32 + (random >> 24) % 95);
		}
		s = lrg_substance_new_from_data (f->library, "noise", text, -1, NULL);
		if (s != NULL)
			lrg_substance_get_at (s, handle ("hardness"), 500, 0.1, 1);
	}
}

/* ---- folders that come and go ---- */

static void
test_places (Fixture       *f,
             gconstpointer  data)
{
	g_autofree gchar  *mod = g_dir_make_tmp ("lrg-substance-mod-XXXXXX", NULL);
	g_autofree gchar  *level = g_dir_make_tmp ("lrg-substance-level-XXXXXX", NULL);
	g_autofree gchar  *deep = g_build_filename (mod, "metals", NULL);
	g_autofree gchar  *path = NULL;
	g_autoptr(GError)  error = NULL;
	g_auto(GStrv)      names = NULL;
	g_auto(GStrv)      classes = NULL;
	g_auto(GStrv)      folders = NULL;
	LrgSubstance      *steel = get (f, "steel");

	g_mkdir (deep, 0755);
	/* the steel of a mod, based on the steel below */
	write_file (deep, "steel.material.yaml", "type: material\nbased-on: steel\ndensity: 8000\n");
	write_file (level, "steel.material.yaml", "type: material\nbased-on: steel\nhardness: 300 HB\n");
	lrg_substance_library_add_folder (f->library, mod, LRG_SUBSTANCE_PLACE_MOD);
	g_assert_cmpuint (f->changed, ==, 1);
	g_assert_true (steel == get (f, "steel"));
	g_assert_cmpfloat (ask (steel, "density"), ==, 8000.0);
	/* three on top of each other */
	lrg_substance_library_add_folder (f->library, level, LRG_SUBSTANCE_PLACE_LEVEL);
	g_assert_cmpfloat (ask (steel, "density"), ==, 8000.0);
	CLOSE (ask (steel, "hardness"), 300 * 9.80665e6, 1e-9);
	CLOSE (ask (steel, "yield-strength"), 235e6, 1e-9);
	path = lrg_substance_get_path (steel);
	g_assert_true (g_str_has_prefix (path, level));
	/* the mod goes, then the level */
	lrg_substance_library_remove_folder (f->library, mod);
	CLOSE (ask (steel, "density"), 7850.0, 1e-9);
	CLOSE (ask (steel, "hardness"), 300 * 9.80665e6, 1e-9);
	lrg_substance_library_remove_folder (f->library, level);
	CLOSE (ask (steel, "hardness"), 2.9 * 360e6, 1e-9);
	/* everything goes: who holds it keeps the last values, nobody new gets it */
	lrg_substance_library_remove_folder (f->library, f->folder);
	CLOSE (ask (steel, "density"), 7850.0, 1e-9);
	g_assert_null (lrg_substance_library_get (f->library, "steel", &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND);
	lrg_substance_library_add_folder (f->library, f->folder, LRG_SUBSTANCE_PLACE_PROJECT);
	g_assert_true (steel == get (f, "steel"));
	names = lrg_substance_library_list (f->library);
	g_assert_cmpuint (g_strv_length (names), ==, 1);
	classes = lrg_substance_library_list_classes (f->library);
	g_assert_cmpstr (classes[0], ==, "metal");
	folders = lrg_substance_library_get_folders (f->library);
	g_assert_cmpstr (folders[0], ==, f->folder);
	g_assert_null (folders[1]);
	g_assert_cmpstr (lrg_substance_get_title (steel), ==, "steel");
	remove_tree (mod);
	remove_tree (level);
}

static void
test_reload (Fixture       *f,
             gconstpointer  data)
{
	LrgSubstance      *steel = get (f, "steel");
	LrgSubstance      *blade;
	g_autoptr(GError)  error = NULL;
	g_auto(GStrv)      problems = NULL;
	g_auto(GStrv)      none = NULL;
	const gchar       *source;
	guint              before;

	write_file (f->folder, "blade.material.yaml", "type: material\nbased-on: steel\nhardness: 550 HB\n");
	lrg_substance_library_refresh (f->library);
	blade = get (f, "blade");
	source = lrg_substance_get_source (steel, handle ("yield-strength"));
	g_assert_cmpuint (lrg_substance_library_refresh (f->library), ==, 0);
	/* what is based on it changes along */
	write_file (f->folder, "steel.material.yaml", "type: material\nclass: metal\ndensity: 7900\n");
	g_assert_cmpuint (lrg_substance_library_refresh (f->library), ==, 2);
	g_assert_cmpuint (f->changed, ==, 2);
	g_assert_cmpfloat (ask (steel, "density"), ==, 7900.0);
	g_assert_cmpfloat (ask (blade, "density"), ==, 7900.0);
	/* a text somebody still holds */
	g_assert_cmpstr (source, ==, "EN 10025-2");
	/* broken: the old values stay, and somebody says so, once */
	write_file (f->folder, "steel.material.yaml", "type: material\nclass: metal\ndensity: heavy\n");
	g_assert_cmpuint (lrg_substance_library_refresh (f->library), ==, 0);
	g_assert_cmpuint (f->problems, >=, 1);
	g_assert_nonnull (strstr (f->last, "steel.material.yaml:3: density: \"heavy\" is no number"));
	before = f->problems;
	lrg_substance_library_refresh (f->library);
	g_assert_cmpuint (f->problems, ==, before);
	g_assert_cmpfloat (ask (steel, "density"), ==, 7900.0);
	problems = lrg_substance_library_get_problems (f->library);
	g_assert_cmpuint (g_strv_length (problems), >=, 1);
	/* healed */
	write_file (f->folder, "steel.material.yaml", "type: material\nclass: metal\ndensity: 7000\n");
	g_assert_cmpuint (lrg_substance_library_refresh (f->library), ==, 2);
	none = lrg_substance_library_get_problems (f->library);
	g_assert_cmpuint (g_strv_length (none), ==, 0);
	/* changed in the game: stays until the file says something new */
	g_assert_true (lrg_substance_set (steel, "density", "7.1 g/cm3", "guess", &error));
	g_assert_no_error (error);
	CLOSE (ask (steel, "density"), 7100.0, 1e-9);
	lrg_substance_library_refresh (f->library);
	CLOSE (ask (steel, "density"), 7100.0, 1e-9);
	g_assert_false (lrg_substance_set (steel, "density", "-1", NULL, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_RANGE);
	CLOSE (ask (steel, "density"), 7100.0, 1e-9);
	g_clear_error (&error);
	/* with a curve, as a file has it */
	g_assert_true (lrg_substance_set (steel, "stiffness", "{ value: 200 GPa, temperature: { 20 C: 1, 500 C: 0.5 } }", NULL, &error));
	g_assert_no_error (error);
	CLOSE (ask (steel, "stiffness"), 200e9, 1e-9);
	g_assert_false (lrg_substance_set (steel, "stiffness", "{ value: 200 GPa, temperature: [ }", NULL, &error));
	g_assert_nonnull (error);
	g_clear_error (&error);
	CLOSE (ask (steel, "stiffness"), 200e9, 1e-9);
	g_assert_true (lrg_substance_set (steel, "stiffness", NULL, NULL, NULL));
	g_assert_true (lrg_substance_set (steel, "density", NULL, NULL, NULL));
	CLOSE (ask (steel, "density"), 7800.0, 1e-9);
}

static gboolean
on_too_late (gpointer data)
{
	g_error ("the file was not read again");
	return G_SOURCE_REMOVE;
}

typedef struct
{
	const gchar *folder;
	const gchar *text;      /* NULL: it is saved */
} Save;

static void
save_steel (Save *save)
{
	if (save->text != NULL)
		write_file (save->folder, "steel.material.yaml", save->text);
	save->text = NULL;
}

static void
test_watching (Fixture       *f,
               gconstpointer  data)
{
	LrgSubstance *steel = get (f, "steel");
	const guint   guard = g_timeout_add_seconds (15, on_too_late, NULL);
	Save          save;
	guint         i;

	lrg_substance_library_set_watching (f->library, TRUE);
	g_assert_true (lrg_substance_library_get_watching (f->library));
	write_file (f->folder, "steel.material.yaml", "type: material\nclass: metal\ndensity: 7777\n");
	while (ask (steel, "density") != 7777.0)
		g_main_context_iteration (NULL, TRUE);
	/* and once more, for the watching goes on */
	write_file (f->folder, "steel.material.yaml", "type: material\nclass: metal\ndensity: 7778\n");
	while (ask (steel, "density") != 7778.0)
		g_main_context_iteration (NULL, TRUE);
	/* and while it tells of a change, as somebody does who saves again and again */
	for (i = 0; i < 6; i++)
	{
		g_autofree gchar *text = g_strdup_printf ("type: material\nclass: metal\ndensity: %u\n", 7100 + i);
		const gulong      id = g_signal_connect_swapped (steel, "changed", G_CALLBACK (save_steel), &save);

		save.folder = f->folder;
		save.text = text;
		write_file (f->folder, "steel.material.yaml", i % 2 == 0 ? "type: material\nclass: metal\ndensity: 7001\n"
		                                                        : "type: material\nclass: metal\ndensity: 7002\n");
		while (ask (steel, "density") != 7100.0 + i)
			g_main_context_iteration (NULL, TRUE);
		g_signal_handler_disconnect (steel, id);
	}
	lrg_substance_library_set_watching (f->library, FALSE);
	g_source_remove (guard);
}

/* ---- threads ---- */

typedef struct
{
	LrgSubstance *substance;
	gint          stop;
	gint          asked;
} Shared;

static gpointer
read_on (gpointer data)
{
	Shared      *shared = data;
	const guint  density = handle ("density");
	const guint  yield = handle ("yield-strength");
	const guint  class_name = handle ("class");
	const guint  speed = handle ("sound-speed");

	while (!g_atomic_int_get (&shared->stop))
	{
		const gdouble v = lrg_substance_get (shared->substance, density);
		const gchar  *source;

		g_assert_true (v == 7000.0 || v == 7001.0 || fabs (v - 7850.0) < 1e-6);
		g_assert_cmpstr (lrg_substance_get_text (shared->substance, class_name), ==, "metal");
		g_assert_true (lrg_substance_get_at (shared->substance, speed, 700, 0, 1) > 1000.0);
		source = lrg_substance_get_source (shared->substance, yield);
		g_assert_true (source == NULL || strlen (source) > 3);
		g_atomic_int_inc (&shared->asked);
	}
	return NULL;
}

static void
test_threads (Fixture       *f,
              gconstpointer  data)
{
	Shared   shared = { get (f, "steel"), 0, 0 };
	GThread *threads[4];
	guint    i;

	for (i = 0; i < 4; i++)
		threads[i] = g_thread_new ("reader", read_on, &shared);
	for (i = 0; i < 200; i++)
	{
		write_file (f->folder, "steel.material.yaml",
		            i % 2 ? "type: material\nclass: metal\ndensity: 7000\nyield-strength: 100 MPa\nsources: { \"a book\": yield-strength }\n"
		                  : "type: material\nclass: metal\ndensity: 7001\nstiffness: 200 GPa\n");
		lrg_substance_library_refresh (f->library);
		if (i % 40 == 0)
		{
			g_autofree gchar               *name = g_strdup_printf ("test-thread-%u", i);
			g_autoptr(LrgSubstanceProperty) p = lrg_substance_property_new (name, NULL, NULL);

			p->fallback = 1.0;
			lrg_substance_property_register (p, NULL);
		}
	}
	while (g_atomic_int_get (&shared.asked) < 100)
		g_thread_yield ();
	g_atomic_int_set (&shared.stop, 1);
	for (i = 0; i < 4; i++)
		g_thread_join (threads[i]);
}

/* ---- pairs ---- */

static gpointer
read_words (gpointer data)
{
	LrgSubstance *s = data;
	const gint   *stop = g_object_get_data (G_OBJECT (s), "stop");
	const guint   density = handle ("density");
	const guint   speed = handle ("sound-speed");

	while (!g_atomic_int_get (stop))
	{
		g_autofree gchar *told = lrg_substance_describe (s, density);
		const gdouble     v = lrg_substance_get_at (s, speed, 500.0, NAN, NAN);

		g_assert_true (v > 1000.0 && v < 10000.0);
		g_assert_nonnull (strstr (told, "kg/m3"));
		g_assert_cmpstr (lrg_substance_get_class_name (s), ==, "metal");
		g_assert_nonnull (lrg_substance_get_title (s));
		g_assert_true (lrg_substance_has_curve (s, speed, LRG_SUBSTANCE_AXIS_TEMPERATURE));
	}
	return NULL;
}

/* Megabytes this process has. */
static gdouble
memory (void)
{
	g_autofree gchar *text = NULL;
	gulong            all = 0;
	gulong            here = 0;

	if (!g_file_get_contents ("/proc/self/statm", &text, NULL, NULL) || sscanf (text, "%lu %lu", &all, &here) != 2)
		return NAN;
	return (gdouble) here * 4096.0 / 1e6;
}

/* A game that changes a material thousands of times while others read it: what is
 * replaced is freed, and the words handed out stay. */
static void
test_many_changes (Fixture       *f,
                   gconstpointer  data)
{
	const guint          n = 6000;
	LrgSubstance        *steel = get (f, "steel");
	const gchar * const *lineage = lrg_substance_get_lineage (steel);
	const gchar         *source = lrg_substance_get_source (steel, handle ("yield-strength"));
	GThread             *threads[3];
	gdouble              before = NAN;
	gint                 stop = FALSE;
	guint                i;

	g_object_set_data (G_OBJECT (steel), "stop", &stop);
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
		threads[i] = g_thread_new ("reader", read_words, steel);
	for (i = 0; i < n; i++)
	{
		g_autofree gchar *value = g_strdup_printf ("%u kg/m3", 7000 + i % 1000);

		g_assert_true (lrg_substance_set (steel, "density", value, "weighed", NULL));
		/* what is there once has been made by then */
		if (i == n / 6)
			before = memory ();
	}
	g_atomic_int_set (&stop, TRUE);
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
		g_thread_join (threads[i]);
	/* 5000 tables of 20 KB would be 100 MB */
	if (!isnan (before) && g_getenv ("LRG_TEST_MEMCHECK") == NULL)
		g_assert_cmpfloat (memory () - before, <, 30.0);
	g_assert_cmpstr (lineage[0], ==, "steel");
	g_assert_cmpstr (source, ==, "EN 10025-2");
	CLOSE (ask (steel, "density"), 7000.0 + (n - 1) % 1000, 1e-9);
}

static void
test_pairs (Fixture       *f,
            gconstpointer  data)
{
	g_autoptr(LrgSubstancePair) known = NULL;
	g_autoptr(LrgSubstancePair) other = NULL;
	g_autoptr(LrgSubstancePair) family = NULL;
	g_autoptr(LrgSubstance)     brass = made_of (f, "type: material\nbased-on: steel\nfriction: 0.3\nhardness: 100 HB\nwear: 1e-4\n"
	                                                "electrode-potential: -0.3 V\nresistivity: 6e-8\nwater-angle: 60\nsurface-energy-apolar: 0.035\n");
	g_autoptr(LrgSubstance)     iron = made_of (f, "type: material\nclass: metal\nfriction: 0.5\nfriction-wet: 0.1\nhardness: 200 HB\nwear: 1e-4\n"
	                                               "electrode-potential: -0.65 V\nresistivity: 1e-7\nwater-angle: 60\nsurface-energy-apolar: 0.035\n");

	other = lrg_substance_library_get_pair (f->library, brass, iron);
	/* worked out: the lower one, in the wet as well */
	CLOSE (lrg_substance_pair_get_friction (other, 0, NAN), 0.3, 1e-6);
	CLOSE (lrg_substance_pair_get_friction (other, 1, NAN), 0.1, 1e-6);
	CLOSE (lrg_substance_pair_get_friction (other, 0.5, NAN), 0.2, 1e-6);
	CLOSE (lrg_substance_pair_get_friction_at_rest (other, 0, NAN), 0.36, 1e-6);
	g_assert_null (lrg_substance_pair_get_source (other));
	/* the soft one loses twice as much by its hardness, and the hard one is
	 * spared twice more */
	CLOSE (lrg_substance_pair_get_wear (other, FALSE), 1e-4 / (100 * 9.80665e6), 1e-6);
	CLOSE (lrg_substance_pair_get_wear (other, TRUE), 1e-4 / (200 * 9.80665e6) / 2, 1e-6);
	/* iron is eaten beside brass */
	CLOSE (lrg_substance_pair_get_galvanic (other), -0.35, 1e-6);
	CLOSE (lrg_substance_pair_get_sticking (other), 2 * (0.035 + pow ((0.0364 * 1.5 - sqrt (0.035 * 0.0218)) / sqrt (0.051), 2)), 1e-6);

	write_file (f->folder, "a.material-pairs.yaml",
	            "type: material-pairs\nsteel on metal: { friction: 0.7, friction-wet: 0.2, source: a book }\n"
	            "metal on metal: { friction: 0.6, test-squeal: 440 Hz }\n");
	lrg_substance_library_refresh (f->library);
	known = lrg_substance_library_get_pair (f->library, iron, brass);
	CLOSE (lrg_substance_pair_get_friction (known, 0, NAN), 0.7, 1e-6);
	CLOSE (lrg_substance_pair_get_friction (known, 1, NAN), 0.2, 1e-6);
	g_assert_cmpstr (lrg_substance_pair_get_source (known), ==, "a book");
	/* its own property, from further up the families */
	g_assert_cmpfloat (lrg_substance_pair_get (known, handle ("test-squeal")), ==, 440.0);
	g_assert_true (isnan (lrg_substance_pair_get (known, handle ("density"))));
	family = lrg_substance_library_get_pair (f->library, iron, iron);
	CLOSE (lrg_substance_pair_get_friction (family, 0, NAN), 0.6, 1e-6);
	/* the old pair goes on with what it was made of */
	CLOSE (lrg_substance_pair_get_friction (other, 0, NAN), 0.3, 1e-6);

	/* a line that makes no sense is left out, the others count */
	write_file (f->folder, "a.material-pairs.yaml", "type: material-pairs\nsteel on metal: { friction: -1 }\nmetal on metal: { friction: 0.65 }\n");
	lrg_substance_library_refresh (f->library);
	g_clear_pointer (&known, lrg_substance_pair_unref);
	known = lrg_substance_library_get_pair (f->library, iron, brass);
	CLOSE (lrg_substance_pair_get_friction (known, 0, NAN), 0.65, 1e-6);
	g_assert_nonnull (strstr (f->last, "friction: nothing has -1"));
}

/* ---- laws ---- */

static void
test_laws (Fixture       *f,
           gconstpointer  data)
{
	g_autoptr(LrgSubstance) bar = made_of (f, "type: material\nclass: metal\ndensity: 7850\nstiffness: 210 GPa\npoisson-ratio: 0.3\n"
	                                          "conductivity: 50\nheat-capacity: 460\n");
	g_autoptr(LrgSubstance) trunk = made_of (f, "type: material\nclass: metal\ndensity: 600\nwater-capacity: 1\nswelling: 0.1\n");
	g_autoptr(LrgSubstance) ptfe = made_of (f, "type: material\nclass: metal\nwater-angle: 108\nsurface-energy-apolar: 0.0186\n");
	g_autoptr(LrgLiquid)    mercury = lrg_liquid_new_preset ("mercury");
	g_autoptr(LrgLiquid)    oil = lrg_liquid_new_preset ("oil");

	/* 5170 m/s along a bar, 5940 m/s in a block (CRC Handbook) */
	CLOSE (lrg_substance_get_sound_speed (bar, FALSE), 5172, 0.002);
	CLOSE (lrg_substance_get_sound_speed (bar, TRUE), 5960, 0.01);
	CLOSE (ask (bar, "heat-diffusivity"), 50.0 / 7850 / 460, 1e-9);
	/* a free bar of 0.3 m, 10 mm thick: 1.028 h c / l2 */
	CLOSE (lrg_substance_get_bar_note (bar, 0.3, 0.01), 590.7, 0.002);
	/* 1 m2, 5 mm of steel resting on its edges: 19.74 sqrt (D / m) / 2 pi */
	CLOSE (lrg_substance_get_plate_note (bar, 1, 1, 0.005), 24.58, 0.005);
	/* 10 kg/m2 at 1 kHz: 33 dB */
	CLOSE (lrg_substance_get_sound_loss (bar, 10.0 / 7850, 1000), 33.0, 0.001);
	g_assert_cmpfloat (lrg_substance_get_sound_loss (bar, 1e-6, 100), ==, 0.0);
	CLOSE (lrg_substance_get_wall_mass (trunk, 0.1, 0.5), 90, 1e-9);
	CLOSE (lrg_substance_get_water_mark (trunk, NULL, 0), 600 / 998.2, 1e-6);
	CLOSE (lrg_substance_get_lift (trunk, NULL, 0), 398.2, 1e-6);
	/* full of water it sinks */
	CLOSE (lrg_substance_get_wet_density (trunk, 1), 1200 / 1.1, 1e-6);
	g_assert_cmpfloat (lrg_substance_get_water_mark (trunk, NULL, 1), ==, 1.0);
	/* steel swims on mercury */
	CLOSE (lrg_substance_get_water_mark (bar, mercury, 0), 7850.0 / 13546, 1e-5);
	g_assert_cmpfloat (lrg_substance_get_liquid_angle (ptfe, NULL), ==, 108.0);
	/* oil on PTFE lies, but does not spread; mercury is a ball */
	g_assert_cmpfloat (lrg_substance_get_liquid_angle (ptfe, oil), >, 30.0);
	g_assert_cmpfloat (lrg_substance_get_liquid_angle (ptfe, oil), <, 75.0);
	g_assert_cmpfloat (lrg_substance_get_liquid_angle (ptfe, mercury), >, 110.0);
	g_assert_true (isnan (lrg_substance_get_bar_note (bar, 0, 1)));
	g_assert_true (isnan (lrg_substance_get_bar_note (bar, NAN, 1)));
}

static void
test_make_like (Fixture       *f,
                gconstpointer  data)
{
	g_autoptr(GError)  error = NULL;
	g_autofree gchar  *folder = g_build_filename (f->folder, "new", NULL);
	g_autofree gchar  *path = lrg_substance_library_make_like (f->library, "my-steel", "steel", folder, &error);
	LrgSubstance      *mine;

	g_assert_no_error (error);
	g_assert_nonnull (path);
	mine = get (f, "my-steel");
	CLOSE (ask (mine, "density"), 7850.0, 1e-9);
	g_assert_null (lrg_substance_library_make_like (f->library, "my-steel", "steel", folder, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_EXISTS);
	g_clear_error (&error);
	g_assert_null (lrg_substance_library_make_like (f->library, "../x", "steel", folder, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE);
	g_clear_error (&error);
	/* saved to a file and read from it */
	g_assert_true (lrg_substance_set (mine, "stiffness", "190 GPa", "a: \"book\" # 3", &error));
	g_assert_no_error (error);
	g_assert_true (lrg_substance_save (mine, path, &error));
	g_assert_no_error (error);
	lrg_substance_library_refresh (f->library);
	CLOSE (ask (mine, "stiffness"), 190e9, 1e-9);
	g_assert_cmpstr (lrg_substance_get_source (mine, handle ("stiffness")), ==, "a: \"book\" # 3");
}

/* ---- put together from others ---- */

/* It has what anything has, as nobody can tell what it is made of. */
static void
nothing_of_parts (LrgSubstance *s)
{
	g_assert_true (isnan (ask (s, "stiffness")));
	g_assert_cmpfloat (ask (s, "density"), ==, 1000.0);
	g_assert_cmpint (lrg_substance_get_origin (s, handle ("density")), ==, LRG_SUBSTANCE_ORIGIN_GUESSED);
}

/* A file of a project cannot send whoever asks round in a circle, nor through 2^12 laws:
 * those of what is put together are run when it is asked. */
static void
test_laws_of_parts (Fixture       *f,
                    gconstpointer  data)
{
	g_autoptr(GString)      laws = g_string_new ("type: material-properties\ntest-ring-a: { unit: \"1\", rule: test-ring-b + 1 }\n"
	                                             "test-ring-b: { unit: \"1\", rule: test-ring-a + 1 }\ntest-tower-0: \"1\"\n");
	g_autoptr(LrgSubstance) board = NULL;
	guint                   i;

	for (i = 1; i <= 12; i++)
		g_string_append_printf (laws, "test-tower-%u: { unit: \"1\", rule: test-tower-%u + test-tower-%u }\n", i, i - 1, i - 1);
	write_file (f->folder, "laws.material-properties.yaml", laws->str);
	lrg_substance_library_refresh (f->library);
	get (f, "steel");
	board = made_of (f, "type: material\ntest-tower-0: 1\nlayers:\n  - { of: steel, thickness: 0.001 }\n  - { of: steel, thickness: 0.002 }\n");
	g_assert_true (isnan (ask (board, "test-ring-a")));
	g_assert_true (isnan (lrg_substance_get_at (board, handle ("test-ring-b"), 400.0, NAN, NAN)));
	g_assert_cmpfloat (ask (board, "test-tower-5"), ==, 32.0);
	g_assert_true (isnan (ask (board, "test-tower-12")));
	/* one that was too much does not spoil the next */
	g_assert_cmpfloat (ask (board, "test-tower-5"), ==, 32.0);
	CLOSE (ask (board, "density"), 7850.0, 1e-9);
}

/* What it is put together from comes from its own library, and may come, change and be
 * another one later. */
static void
test_parts_come (Fixture       *f,
                 gconstpointer  data)
{
	LrgSubstance *board;

	write_file (f->folder, "board.material.yaml", "type: material\nlayers:\n  - { of: steel, thickness: 0.001 }\n  - { of: latecomer, thickness: 0.001 }\n");
	lrg_substance_library_refresh (f->library);
	board = get (f, "board");
	g_test_expect_message ("Libregnum-Core", G_LOG_LEVEL_WARNING, "*board*nobody knows the material \"latecomer\"*");
	nothing_of_parts (board);
	g_test_assert_expected_messages ();
	/* told once, however often others change */
	write_file (f->folder, "other.material.yaml", "type: material\nbased-on: steel\n");
	lrg_substance_library_refresh (f->library);
	nothing_of_parts (board);

	write_file (f->folder, "latecomer.material.yaml", "type: material\nclass: metal\ndensity: 1000\n");
	lrg_substance_library_refresh (f->library);
	CLOSE (ask (board, "density"), 0.5 * (7850.0 + 1000.0), 1e-9);
	/* one that was there from the beginning is edited, in its file and by the game */
	write_file (f->folder, "latecomer.material.yaml", "type: material\nclass: metal\ndensity: 2000\n");
	lrg_substance_library_refresh (f->library);
	CLOSE (ask (board, "density"), 0.5 * (7850.0 + 2000.0), 1e-9);
	g_assert_true (lrg_substance_set (get (f, "latecomer"), "density", "3000", NULL, NULL));
	CLOSE (ask (board, "density"), 0.5 * (7850.0 + 3000.0), 1e-9);
	/* and becomes one that is put together itself */
	write_file (f->folder, "latecomer.material.yaml", "type: material\nlayers: other 1 mm, steel 1 mm\n");
	write_file (f->folder, "other.material.yaml", "type: material\nbased-on: steel\ndensity: 5000\n");
	lrg_substance_library_refresh (f->library);
	CLOSE (ask (board, "density"), 0.5 * (7850.0 + 0.5 * (7850.0 + 5000.0)), 1e-9);
}

static gpointer
ask_long (gpointer data)
{
	guint i;

	for (i = 0; i < 200; i++)
		lrg_substance_ask (data, i % 2 ? "bending-stiffness" : "density", 300.0 + i, NAN, NAN);
	return NULL;
}

/* A door of gates and a gate of doors: neither can be, whoever is asked first. */
static void
test_parts_in_circles (Fixture       *f,
                       gconstpointer  data)
{
	static const gchar *const ways[] = { "layers:\n  - { of: door, thickness: 0.001 }\n", "layers: steel 1 mm, door 1 mm\n",
	                                     "layers:\n  - { of: \"steel 1 mm, door 1 mm\", thickness: 0.001 }\n",
	                                     "fibres: { of: door, in: steel, share: 0.3 }\n" };
	LrgSubstance *door;
	LrgSubstance *gate;
	LrgSubstance *self;
	GThread      *threads[2];
	guint         i;

	write_file (f->folder, "door.material.yaml", "type: material\nlayers:\n  - { of: steel, thickness: 0.001 }\n  - { of: gate, thickness: 0.001 }\n");
	write_file (f->folder, "gate.material.yaml", "type: material\nclass: metal\ndensity: 4000\n");
	write_file (f->folder, "self.material.yaml", "type: material\nlayers: self 1 mm\n");
	lrg_substance_library_refresh (f->library);
	door = get (f, "door");
	gate = get (f, "gate");
	self = get (f, "self");
	g_test_expect_message ("Libregnum-Core", G_LOG_LEVEL_MESSAGE, "*self*made of it in turn*");
	nothing_of_parts (self);
	g_test_assert_expected_messages ();
	for (i = 0; i < G_N_ELEMENTS (ways); i++)
	{
		g_autofree gchar *text = g_strconcat ("type: material\n", ways[i], NULL);

		CLOSE (ask (door, "density"), 0.5 * (7850.0 + 4000.0), 1e-9);
		write_file (f->folder, "gate.material.yaml", text);
		lrg_substance_library_refresh (f->library);
		/* the one within is told of first */
		g_test_expect_message ("Libregnum-Core", G_LOG_LEVEL_MESSAGE, i % 2 ? "*door: *" : "*gate: *");
		g_test_expect_message ("Libregnum-Core", G_LOG_LEVEL_MESSAGE, i % 2 ? "*gate: *" : "*door: *");
		nothing_of_parts (i % 2 ? gate : door);
		g_test_assert_expected_messages ();
		nothing_of_parts (door);
		nothing_of_parts (gate);
		write_file (f->folder, "gate.material.yaml", "type: material\nclass: metal\ndensity: 4000\n");
		lrg_substance_library_refresh (f->library);
	}
	/* two that share a part, asked from both ends at once, do not wait for each other */
	write_file (f->folder, "gate.material.yaml", "type: material\nlayers: steel 1 mm, inner 1 mm\n");
	write_file (f->folder, "inner.material.yaml", "type: material\nlayers: steel 1 mm, steel 2 mm\n");
	lrg_substance_library_refresh (f->library);
	threads[0] = g_thread_new ("door", ask_long, door);
	threads[1] = g_thread_new ("inner", ask_long, get (f, "inner"));
	g_thread_join (threads[0]);
	g_thread_join (threads[1]);
	CLOSE (ask (door, "density"), 7850.0, 1e-9);
}

/* A name only parts know is looked up in a table that may be replaced meanwhile. */
static gpointer
ask_names (gpointer data)
{
	Shared *shared = data;

	while (!g_atomic_int_get (&shared->stop))
	{
		const gdouble v = lrg_substance_ask (shared->substance, "bending-stiffness", 300.0, NAN, NAN);

		g_assert_true (v > 1e11 && v < 3e11);
		g_atomic_int_inc (&shared->asked);
	}
	return NULL;
}

static void
test_threads_of_parts (Fixture       *f,
                       gconstpointer  data)
{
	g_autoptr(LrgSubstance) board = made_of (f, "type: material\nlayers:\n  - { of: steel, thickness: 0.001 }\n  - { of: steel, thickness: 0.002 }\n");
	Shared                  shared = { board, 0, 0 };
	GThread                *threads[3];
	guint                   i;

	for (i = 0; i < G_N_ELEMENTS (threads); i++)
		threads[i] = g_thread_new ("reader", ask_names, &shared);
	for (i = 0; i < 2000 || g_atomic_int_get (&shared.asked) < 100; i++)
		g_assert_true (lrg_substance_set (board, "price", i % 2 ? "3" : "4", NULL, NULL));
	g_atomic_int_set (&shared.stop, 1);
	for (i = 0; i < G_N_ELEMENTS (threads); i++)
		g_thread_join (threads[i]);
}

/* A text ends where it is said to, not where there is a zero: those in a pack have none. */
static void
test_no_end (Fixture       *f,
             gconstpointer  data)
{
	static const gchar      text[] = "type: material\nlayers:\n  - { of: steel, thickness: 0.001 }\n";
	g_autofree gchar       *longer = g_strconcat (text, "  - { of: steel, nonsense: 1 }\n", NULL);
	g_autoptr(GError)       error = NULL;
	g_autoptr(LrgSubstance) board = lrg_substance_new_from_data (f->library, "board", longer, (gssize) strlen (text), &error);

	g_assert_no_error (error);
	CLOSE (ask (board, "density"), 7850.0, 1e-9);
}

/* What is molten where people live has a strength of nothing there, which has no share the
 * other could be scaled by. */
static void
test_no_strength (Fixture       *f,
                  gconstpointer  data)
{
	g_autoptr(LrgSubstance) s = NULL;

	write_file (f->folder, "slush.material.yaml", "type: material\nclass: metal\n"
	            "yield-strength: { value: 1 MPa, temperature: { -100 C: 1, 0 C: 0, 50 C: 0 } }\n"
	            "tensile-strength: { value: 2 MPa, temperature: { -100 C: 1, 0 C: 0, 50 C: 0 } }\n");
	lrg_substance_library_refresh (f->library);
	s = made_of (f, "type: material\nbased-on: slush\nyield-strength: 2 MPa\n");
	g_assert_cmpfloat (ask (s, "tensile-strength"), ==, 2e6);
	g_assert_cmpfloat (lrg_substance_get_at (s, handle ("tensile-strength"), 500.0, NAN, NAN), ==, 2e6);
}

/* Names stay for ever, and there is room for some thousands: no file takes all of it. */
static void
test_many_names (Fixture       *f,
                 gconstpointer  data)
{
	g_autoptr(GString)      few = g_string_new ("type: material\nclass: metal\n");
	g_autoptr(GString)      many = g_string_new (few->str);
	g_autoptr(GString)      rules = g_string_new (few->str);
	g_autoptr(LrgSubstance) s = NULL;
	guint                   i;

	for (i = 0; i < 256; i++)
		g_string_append_printf (few, "test-few-%u: 1\n", i);
	for (i = 0; i < 257; i++)
		g_string_append_printf (many, "test-many-%u: 1\n", i);
	for (i = 0; i < 10; i++)
	{
		guint k;

		g_string_append_printf (rules, "test-sum-%u: = 1e3", i);
		for (k = 0; k < 28; k++)
			g_string_append_printf (rules, " + t%u-%u", i, k);
		g_string_append_c (rules, '\n');
	}
	refused (f, many->str, LRG_SUBSTANCE_ERROR_PARSE, "too many");
	refused (f, rules->str, LRG_SUBSTANCE_ERROR_PARSE, "too many");
	/* and nothing of them was kept */
	g_assert_cmpuint (handle ("test-many-0"), ==, 0);
	g_assert_cmpuint (handle ("test-sum-0"), ==, 0);
	g_assert_cmpuint (handle ("t0-0"), ==, 0);
	s = made_of (f, few->str);
	g_assert_cmpfloat (ask (s, "test-few-255"), ==, 1.0);
	g_clear_object (&s);
	/* known by now, they count no more */
	g_string_append (few, "test-one-more: 1\n");
	s = made_of (f, few->str);
	g_assert_cmpfloat (ask (s, "test-one-more"), ==, 1.0);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/substance/units", test_units);
	g_test_add_func ("/substance/registry", test_registry);
#define ADD(path, function) g_test_add ("/substance/" path, Fixture, NULL, set_up, function, tear_down)
	ADD ("three-lines", test_three_lines);
	ADD ("rules", test_rules);
	ADD ("endless-rule", test_endless_rule);
	ADD ("curves", test_curves);
	ADD ("own", test_own);
	ADD ("thousands", test_thousands);
	ADD ("own-file", test_own_file);
	ADD ("refused", test_refused);
	ADD ("hostile", test_hostile);
	ADD ("places", test_places);
	ADD ("reload", test_reload);
	ADD ("watching", test_watching);
	ADD ("threads", test_threads);
	ADD ("many-changes", test_many_changes);
	ADD ("pairs", test_pairs);
	ADD ("laws", test_laws);
	ADD ("make-like", test_make_like);
	ADD ("laws-of-parts", test_laws_of_parts);
	ADD ("parts-come", test_parts_come);
	ADD ("parts-in-circles", test_parts_in_circles);
	ADD ("threads-of-parts", test_threads_of_parts);
	ADD ("no-end", test_no_end);
	ADD ("no-strength", test_no_strength);
	ADD ("many-names", test_many_names);
	return g_test_run ();
}
