/* test-substance-library.c
 *
 * Copyright 2026 Ben Doty
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The materials that come with the engine: every file is read, every number has
 * a source or says that it is a guess, and the materials are held against each
 * other: lead is heavier than steel, steel stiffer than oak, copper conducts
 * better than glass.
 */

#include <glib/gstdio.h>
#include <math.h>
#include <string.h>
#include <libregnum.h>

static LrgSubstanceLibrary *library;
static gchar              **names;

static guint
handle (const gchar *name)
{
	const guint property = lrg_substance_property_find (name);

	g_assert_cmpuint (property, !=, 0);
	return property;
}

static LrgSubstance *
get (const gchar *name)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstance      *s = lrg_substance_library_get (library, name, &error);

	g_assert_no_error (error);
	return s;
}

static gdouble
ask (const gchar *name,
     const gchar *property)
{
	const gdouble v = lrg_substance_get (get (name), handle (property));

	if (isnan (v))
		g_error ("%s has no %s", name, property);
	return v;
}

static void
test_read (void)
{
	g_auto(GStrv) problems = NULL;
	guint         given = 0;
	guint         sourced = 0;
	guint         i;
	guint         p;

	g_assert_cmpuint (g_strv_length (names), >=, 120);
	for (i = 0; names[i] != NULL; i++)
	{
		LrgSubstance *s = get (names[i]);

		for (p = 1; p <= lrg_substance_property_get_count (); p++)
		{
			const LrgSubstanceProperty *property = lrg_substance_property_get (p);
			const gchar                *source = lrg_substance_get_source (s, p);

			if (lrg_substance_get_origin (s, p) != LRG_SUBSTANCE_ORIGIN_GIVEN || strcmp (property->name, "class") == 0)
				continue;
			if (!property->declared)
				g_error ("%s: nobody knows \"%s\"", names[i], property->name);
			if (source == NULL)
				g_error ("%s: %s has no source; write \"guess\" when there is none", names[i], property->name);
			if (property->kind != LRG_SUBSTANCE_KIND_NUMBER)
				continue;
			given++;
			sourced += lrg_substance_is_guess (s, p) ? 0 : 1;
			if (lrg_substance_get (s, p) < property->usual_minimum || lrg_substance_get (s, p) > property->usual_maximum)
				g_error ("%s: %s is unusual: %g", names[i], property->name, lrg_substance_get (s, p));
		}
	}
	problems = lrg_substance_library_get_problems (library);
	g_assert_cmpuint (g_strv_length (problems), ==, 0);
	g_test_message ("%u materials, %u numbers given, %u with a source, %u guesses", g_strv_length (names), given, sourced, given - sourced);
}

/* What every module may count on. */
static void
test_complete (void)
{
	static const gchar *const needed[] = {
		"density", "stiffness", "poisson-ratio", "tensile-strength", "yield-strength", "compressive-strength", "shear-strength",
		"strain-at-break", "toughness", "hardness", "damping", "bounce", "friction", "friction-wet", "conductivity", "heat-capacity",
		"expansion", "emissivity", "water-angle", "sound-speed", "sound-impedance", "sound-absorption", "resistivity", "roughness-depth"
	};
	guint i;
	guint k;

	for (i = 0; names[i] != NULL; i++)
		for (k = 0; k < G_N_ELEMENTS (needed); k++)
			ask (names[i], needed[k]);
}

/* Whatever its numbers are, they must fit each other. */
static void
test_sense (void)
{
	guint i;

	for (i = 0; names[i] != NULL; i++)
	{
		const gdouble density = ask (names[i], "density");
		const gdouble stiffness = ask (names[i], "stiffness");
		const gdouble stretched = ask (names[i], "stretched-stiffness");
		const gdouble tensile = ask (names[i], "tensile-strength");
		const gdouble stretch = ask (names[i], "strain-at-break");
		const gdouble by_volume = density * ask (names[i], "heat-capacity");
		const gdouble melting = lrg_substance_get (get (names[i]), handle ("melting-point"));
		const gdouble softening = lrg_substance_get (get (names[i]), handle ("softening-point"));
		const gdouble speed = ask (names[i], "sound-speed");

#define SENSE(what) G_STMT_START { if (!(what)) g_error ("%s: not true: %s", names[i], #what); } G_STMT_END
		SENSE (ask (names[i], "yield-strength") <= tensile * 1.001);
		/* it cannot break before it is stretched as far as its stiffness allows, or that
		 * which it has when its fibres are straight */
		SENSE (stretched >= stiffness * 0.999);
		SENSE (tensile / stretched <= stretch * 1.6 + 1e-9);
		/* no thing is stronger than a tenth of its stiffness, but rubber */
		SENSE (tensile <= 0.3 * stiffness || stretch > 0.3);
		/* solid things take 1 to 4.5 MJ to warm a cubic metre by a degree, those
		 * full of air as much less */
		SENSE (by_volume > 1.0e6 * MIN (1.0, density / 1500.0) && by_volume < 4.6e6);
		SENSE (isnan (melting) || isnan (softening) || softening <= melting);
		SENSE (speed > 1.0 && speed < 20000.0);
		SENSE (ask (names[i], "friction-wet") <= ask (names[i], "friction") * 2.0);
#undef SENSE
	}
}

/* From the least to the most, as in Ashby's charts. */
static void
order (const gchar        *property,
       const gchar *const *list)
{
	guint i;

	for (i = 1; list[i] != NULL; i++)
	{
		gdouble low;
		gdouble high;

		/* the library may grow and shrink */
		if (!g_strv_contains ((const gchar * const *) names, list[i - 1]) || !g_strv_contains ((const gchar * const *) names, list[i]))
			g_error ("there is no %s or %s", list[i - 1], list[i]);
		low = ask (list[i - 1], property);
		high = ask (list[i], property);
		if (!(low < high))
			g_error ("%s: %s has %g, %s has %g", property, list[i - 1], low, list[i], high);
	}
}

static void
test_order (void)
{
	static const gchar *const density[] = {
		"down", "polystyrene-foam", "balsa", "pine", "oak", "ice", "polyethylene", "nylon", "bone", "concrete", "granite", "alumina",
		"titanium", "tin", "mild-steel", "copper", "silver", "lead", "tungsten", "gold", NULL
	};
	static const gchar *const stiffness[] = {
		"fat", "soft-rubber", "cork", "ld-polyethylene", "polyethylene", "nylon", "pine", "oak", "bone", "concrete", "magnesium", "aluminium",
		"titanium", "copper", "mild-steel", "tungsten", "boron-carbide", NULL
	};
	static const gchar *const tensile[] = {
		"fresh-snow", "liver", "polystyrene-foam", "ice", "concrete", "granite", "lead", "polyethylene", "nylon", "pine", "oak", "bone",
		"brass", "titanium", "armour-steel", "hard-steel", NULL
	};
	static const gchar *const toughness[] = {
		"fresh-snow", "polystyrene-foam", "ice", "window-glass", "acrylic", "granite", "alumina", "bone", "cast-iron", "aluminium", "titanium",
		"mild-steel", NULL
	};
	static const gchar *const hardness[] = {
		"fat", "rubber", "balsa", "pine", "oak", "bone", "mild-steel", "armour-steel", "window-glass", NULL
	};
	static const gchar *const conductivity[] = {
		"polyurethane-foam", "wool", "pine", "nylon", "skin", "brick", "window-glass", "ice", "titanium", "stainless-steel", "lead", "mild-steel",
		"zinc", "aluminium", "copper", "silver", NULL
	};
	static const gchar *const expansion[] = {
		"quartz-glass", "tungsten", "titanium", "window-glass", "mild-steel", "copper", "aluminium", "lead", "ice", "acrylic", "polyethylene", NULL
	};
	static const gchar *const melting[] = {
		"ice", "chocolate-bar", "wax", "polyethylene", "tin", "lead", "zinc", "aluminium", "silver", "gold", "copper", "mild-steel", "titanium",
		"tungsten", NULL
	};
	/* the baser is eaten first */
	static const gchar *const potential[] = {
		"magnesium", "zinc", "aluminium", "mild-steel", "copper", "lead", "silver", "titanium", "gold", NULL
	};
	/* what drinks and what does not */
	static const gchar *const holding[] = { "window-glass", "granite", "concrete", "brick", "oak", "pine", "wool", "balsa", "down", NULL };
	static const gchar *const heat[] = { "pvc", "straw", "cotton", "polyethylene", "wax", NULL };
	static const gchar *const resistivity[] = {
		"silver", "copper", "aluminium", "mild-steel", "lead", "stainless-steel", "carbon-fibre", "muscle", "ice", "window-glass", NULL
	};

	order ("density", density);
	order ("stiffness", stiffness);
	order ("tensile-strength", tensile);
	order ("toughness", toughness);
	order ("hardness", hardness);
	order ("conductivity", conductivity);
	order ("expansion", expansion);
	order ("melting-point", melting);
	order ("electrode-potential", potential);
	order ("water-capacity", holding);
	order ("burning-heat", heat);
	order ("resistivity", resistivity);
}

static gdouble
rub (const gchar *a,
     const gchar *b,
     gdouble      wet)
{
	g_autoptr(LrgSubstancePair) pair = lrg_substance_library_get_pair (library, get (a), get (b));

	return lrg_substance_pair_get_friction (pair, wet, NAN);
}

static gdouble
volts (const gchar *a,
       const gchar *b)
{
	g_autoptr(LrgSubstancePair) pair = lrg_substance_library_get_pair (library, get (a), get (b));

	return lrg_substance_pair_get_galvanic (pair);
}

/* What is worked out, beside what was measured by itself: a bar of it and a block. */
static void
test_worked_out (void)
{
	/* engineeringtoolbox.com/sound-speed-solids-d_713.html, extensional and
	 * longitudinal waves, m/s; 0 for none given.  Its brick (4200) is a denser one. */
	static const struct
	{
		const gchar *name;
		gdouble      bar;
		gdouble      block;
	} sound[] = {
		{ "aluminium", 5000, 6420 }, { "brass", 3480, 4700 }, { "copper", 3750, 5010 }, { "gold", 2030, 3240 }, { "lead", 1210, 1960 },
		{ "tin", 2730, 3320 }, { "titanium", 5090, 6070 }, { "tungsten", 4620, 5220 }, { "zinc", 3850, 4210 }, { "silver", 2680, 3650 },
		{ "mild-steel", 5180, 5940 }, { "stainless-steel", 5000, 5790 }, { "nickel", 4900, 6040 }, { "quartz-glass", 5760, 5968 },
		{ "acrylic", 1840, 2680 }, { "polyethylene", 920, 1950 }, { "polystyrene", 1840, 2350 }, { "nylon", 1800, 2620 },
		{ "marble", 3810, 0 }, { "slate", 4510, 0 }, { "concrete", 0, 3700 }, { "granite", 0, 5950 },
		{ "oak", 3960, 0 }, { "pine", 4150, 0 }, { "ice", 0, 3840 }
	};
	/* en.wikipedia.org/wiki/Thermal_diffusivity, mm2/s */
	static const struct
	{
		const gchar *name;
		gdouble      is;
	} heat[] = {
		{ "silver", 166 }, { "gold", 127 }, { "copper", 111 }, { "aluminium", 64 }, { "tin", 40 }, { "mild-steel", 18.8 }, { "hard-steel", 11.7 },
		{ "stainless-steel", 4.2 }, { "alumina", 12 }, { "sandstone", 1.13 }, { "ice", 1.02 }, { "window-glass", 0.34 }, { "brick", 0.52 },
		{ "pvc", 0.08 }, { "nylon", 0.09 }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (sound); i++)
	{
		const gdouble bar = lrg_substance_get_sound_speed (get (sound[i].name), FALSE);
		const gdouble block = lrg_substance_get_sound_speed (get (sound[i].name), TRUE);

		if (sound[i].bar > 0.0 && fabs (log (bar / sound[i].bar)) > log (1.3))
			g_error ("%s: a bar carries sound at %g m/s, measured %g", sound[i].name, bar, sound[i].bar);
		if (sound[i].block > 0.0 && fabs (log (block / sound[i].block)) > log (1.45))
			g_error ("%s: a block carries sound at %g m/s, measured %g", sound[i].name, block, sound[i].block);
	}
	for (i = 0; i < G_N_ELEMENTS (heat); i++)
	{
		const gdouble v = 1e6 * ask (heat[i].name, "heat-diffusivity");

		if (fabs (log (v / heat[i].is)) > log (2.0))
			g_error ("%s: warmth spreads by %g mm2/s, measured %g", heat[i].name, v, heat[i].is);
	}
}

/* Names of materials in the file of pairs that are none would never be found. */
static void
test_pairs_known (void)
{
	g_auto(GStrv)     classes = lrg_substance_library_list_classes (library);
	g_auto(GStrv)     folders = lrg_substance_library_get_folders (library);
	g_autofree gchar *text = NULL;
	g_auto(GStrv)     lines = NULL;
	guint             known = 0;
	guint             i;

	for (i = 0; folders[i] != NULL && text == NULL; i++)
	{
		g_autofree gchar *path = g_build_filename (folders[i], "common.material-pairs.yaml", NULL);

		g_file_get_contents (path, &text, NULL, NULL);
	}
	g_assert_nonnull (text);
	lines = g_strsplit (text, "\n", -1);
	for (i = 0; lines[i] != NULL; i++)
	{
		gchar            *end = strstr (lines[i], ": {");
		g_auto(GStrv)     two = NULL;
		g_autofree gchar *pair = end != NULL ? g_strndup (lines[i], (gsize) (end - lines[i])) : NULL;
		guint             k;

		if (pair == NULL)
			continue;
		two = g_strsplit (pair, " on ", 2);
		for (k = 0; k < 2; k++)
			if (!g_strv_contains ((const gchar * const *) names, two[k]) && !g_strv_contains ((const gchar * const *) classes, two[k]))
				g_error ("%s: there is no %s", pair, two[k]);
		known++;
	}
	g_assert_cmpuint (known, >, 30);
}

static void
test_friction (void)
{
	g_assert_cmpfloat (rub ("rubber", "concrete", 0), >, 0.6);
	g_assert_cmpfloat (rub ("rubber", "concrete", 0), <, 0.9);
	g_assert_cmpfloat (rub ("rubber", "concrete", 1), <, rub ("rubber", "concrete", 0));
	g_assert_cmpfloat (rub ("mild-steel", "ice", 0), <, 0.05);
	g_assert_cmpfloat (rub ("aluminium", "ice", 0), <, 0.05);
	g_assert_cmpfloat (rub ("oak", "pine", 0), >, 0.25);
	g_assert_cmpfloat (rub ("oak", "pine", 0), <, 0.5);
	g_assert_cmpfloat (rub ("oak", "pine", 1), <, rub ("oak", "pine", 0));
	g_assert_cmpfloat (rub ("rubber", "asphalt", 0), >, rub ("rubber", "asphalt", 1));
	g_assert_cmpfloat (rub ("rubber", "asphalt", 1), >, 2 * rub ("rubber", "ice", 0));
	g_assert_cmpfloat (rub ("ptfe", "stainless-steel", 0), <, 0.1);
	/* iron is eaten beside copper, zinc beside iron */
	g_assert_cmpfloat (volts ("mild-steel", "copper"), >, 0.2);
	g_assert_cmpfloat (volts ("zinc", "mild-steel"), >, 0.2);
	g_assert_cmpfloat (volts ("mild-steel", "oak"), ==, 0.0);
	/* one is what the other is to it */
	g_assert_cmpfloat (rub ("oak", "ice", 0), ==, rub ("ice", "oak", 0));
}

#define BESIDE "LRG_TEST_BESIDE"

/* A program may have a folder materials/ of its own beside it, with none of the engine's
 * in it: that is not where the engine's are.  A copy of this one is run beside such a
 * folder; it answers with 0 when it knows oak. */
static void
test_beside (void)
{
	g_autoptr(GError)          error = NULL;
	g_autofree gchar          *folder = NULL;
	g_autofree gchar          *oak = lrg_substance_get_path (get ("oak"));
	g_autofree gchar          *engine = g_path_get_dirname (oak);
	g_autofree gchar          *self = g_file_read_link ("/proc/self/exe", NULL);
	g_autofree gchar          *maps = NULL;
	g_autofree gchar          *path = NULL;
	g_auto(GStrv)              lines = NULL;
	static const gchar *const  parts[] = { "bin", "bin/materials", "data", "data/materials", "bin/program" };
	gchar                     *made[G_N_ELEMENTS (parts)];
	g_autoptr(GFile)           from = NULL;
	g_autoptr(GFile)           to = NULL;
	g_autoptr(GSubprocessLauncher) launcher = NULL;
	g_autoptr(GSubprocess)     run = NULL;
	guint                      i;

	if (self == NULL || !g_file_get_contents ("/proc/self/maps", &maps, NULL, NULL))
	{
		g_test_skip ("no /proc here");
		return;
	}
	folder = g_dir_make_tmp ("lrg-beside-XXXXXX", &error);
	g_assert_no_error (error);
	for (i = 0; i < G_N_ELEMENTS (parts); i++)
		made[i] = g_build_filename (folder, parts[i], NULL);
	for (i = 0; i < 3; i++)
		g_assert_cmpint (g_mkdir (made[i], 0755), ==, 0);
	from = g_file_new_for_path (engine);
	to = g_file_new_for_path (made[3]);
	g_assert_true (g_file_make_symbolic_link (to, engine, NULL, &error));
	g_assert_no_error (error);
	g_clear_object (&from);
	g_clear_object (&to);
	from = g_file_new_for_path (self);
	to = g_file_new_for_path (made[4]);
	g_assert_true (g_file_copy (from, to, G_FILE_COPY_NONE, NULL, NULL, NULL, &error));
	g_assert_no_error (error);

	/* the copy finds the library where this one has it */
	launcher = g_subprocess_launcher_new (G_SUBPROCESS_FLAGS_STDERR_SILENCE);
	lines = g_strsplit (maps, "\n", -1);
	for (i = 0; lines[i] != NULL && path == NULL; i++)
	{
		const gchar *file = strchr (lines[i], '/');

		if (file != NULL && strstr (file, "/liblibregnum.so") != NULL)
			path = g_path_get_dirname (file);
	}
	if (path != NULL)
	{
		const gchar      *was = g_getenv ("LD_LIBRARY_PATH");
		g_autofree gchar *all = was != NULL && *was != '\0' ? g_strconcat (path, ":", was, NULL) : g_strdup (path);

		g_subprocess_launcher_setenv (launcher, "LD_LIBRARY_PATH", all, TRUE);
	}
	g_subprocess_launcher_setenv (launcher, BESIDE, "1", TRUE);
	g_subprocess_launcher_unsetenv (launcher, "LRG_MATERIAL_PATH");
	run = g_subprocess_launcher_spawn (launcher, &error, made[4], NULL);
	g_assert_no_error (error);
	g_assert_true (g_subprocess_wait (run, NULL, &error));
	g_assert_no_error (error);
	g_assert_true (g_subprocess_get_if_exited (run));
	g_assert_cmpint (g_subprocess_get_exit_status (run), ==, 0);
	for (i = G_N_ELEMENTS (parts); i > 0; i--)
	{
		g_assert_cmpint (g_remove (made[i - 1]), ==, 0);
		g_free (made[i - 1]);
	}
	g_rmdir (folder);
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	/* the copy that test_beside() runs */
	if (g_getenv (BESIDE) != NULL)
		return lrg_substance_library_get (lrg_substance_library_get_default (), "oak", NULL) != NULL ? 0 : 3;
	g_test_init (&argc, &argv, NULL);
	library = lrg_substance_library_get_default ();
	names = lrg_substance_library_list (library);

	g_test_add_func ("/substance-library/read", test_read);
	g_test_add_func ("/substance-library/complete", test_complete);
	g_test_add_func ("/substance-library/sense", test_sense);
	g_test_add_func ("/substance-library/order", test_order);
	g_test_add_func ("/substance-library/beside", test_beside);
	g_test_add_func ("/substance-library/worked-out", test_worked_out);
	g_test_add_func ("/substance-library/pairs", test_pairs_known);
	g_test_add_func ("/substance-library/friction", test_friction);
	result = g_test_run ();
	g_strfreev (names);
	return result;
}
