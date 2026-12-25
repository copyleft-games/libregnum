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

	g_assert_cmpuint (g_strv_length (names), >=, 12);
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
		const gdouble tensile = ask (names[i], "tensile-strength");
		const gdouble stretch = ask (names[i], "strain-at-break");
		const gdouble by_volume = density * ask (names[i], "heat-capacity");
		const gdouble melting = lrg_substance_get (get (names[i]), handle ("melting-point"));
		const gdouble softening = lrg_substance_get (get (names[i]), handle ("softening-point"));
		const gdouble speed = ask (names[i], "sound-speed");

#define SENSE(what) G_STMT_START { if (!(what)) g_error ("%s: not true: %s", names[i], #what); } G_STMT_END
		SENSE (ask (names[i], "yield-strength") <= tensile * 1.001);
		/* it cannot break before it is stretched as far as its stiffness allows */
		SENSE (tensile / stiffness <= stretch * 1.6 + 1e-9);
		/* no thing is stronger than a tenth of its stiffness, but rubber */
		SENSE (tensile <= 0.3 * stiffness || stretch > 0.3);
		/* solid things take 1 to 4.5 MJ to warm a cubic metre by a degree, those
		 * full of air as much less */
		SENSE (by_volume > 1.0e6 * MIN (1.0, density / 1500.0) && by_volume < 4.6e6);
		SENSE (isnan (melting) || isnan (softening) || softening <= melting);
		SENSE (speed > 3.0 && speed < 13000.0);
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
	static const gchar *const density[] = { "wool", "pine", "oak", "ice", "rubber", "brick", "concrete", "window-glass", "aluminium", "mild-steel", NULL };
	static const gchar *const stiffness[] = { "rubber", "pine", "oak", "concrete", "aluminium", "window-glass", "mild-steel", NULL };
	static const gchar *const tensile[] = { "ice", "concrete", "window-glass", "pine", "aluminium", "mild-steel", "armour-steel", NULL };
	static const gchar *const toughness[] = { "ice", "window-glass", "pine", "aluminium", "mild-steel", NULL };
	static const gchar *const hardness[] = { "rubber", "pine", "oak", "aluminium", "mild-steel", "armour-steel", "window-glass", NULL };
	static const gchar *const conductivity[] = { "wool", "pine", "brick", "concrete", "ice", "mild-steel", "aluminium", NULL };
	static const gchar *const expansion[] = { "pine", "window-glass", "mild-steel", "aluminium", "ice", "rubber", NULL };

	order ("density", density);
	order ("stiffness", stiffness);
	order ("tensile-strength", tensile);
	order ("toughness", toughness);
	order ("hardness", hardness);
	order ("conductivity", conductivity);
	order ("expansion", expansion);
}

static gdouble
rub (const gchar *a,
     const gchar *b,
     gdouble      wet)
{
	g_autoptr(LrgSubstancePair) pair = lrg_substance_library_get_pair (library, get (a), get (b));

	return lrg_substance_pair_get_friction (pair, wet, NAN);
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
	/* one is what the other is to it */
	g_assert_cmpfloat (rub ("oak", "ice", 0), ==, rub ("ice", "oak", 0));
}

int
main (int   argc,
      char *argv[])
{
	gint result;

	g_test_init (&argc, &argv, NULL);
	library = lrg_substance_library_get_default ();
	names = lrg_substance_library_list (library);

	g_test_add_func ("/substance-library/read", test_read);
	g_test_add_func ("/substance-library/complete", test_complete);
	g_test_add_func ("/substance-library/sense", test_sense);
	g_test_add_func ("/substance-library/order", test_order);
	g_test_add_func ("/substance-library/friction", test_friction);
	result = g_test_run ();
	g_strfreev (names);
	return result;
}
