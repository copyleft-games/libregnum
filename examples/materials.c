/* materials.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The materials the engine finds, on the command line:
 *
 *   materials list                    all, with a few numbers
 *   materials show oak                everything about one, and where it is from
 *   materials show oak 100 0.18       hot and wet: at 100 C, 0.18 kg of water by kg
 *   materials order stiffness         from the least to the most
 *   materials pair rubber ice         what the two are to each other
 *   materials compare                 the numbers of the older descriptions beside
 *                                     those of the library, as org tables
 *   materials properties              all that can be said, as an org table
 *   materials bench                   what asking costs
 *
 * LRG_MATERIAL_PATH names more folders to look into.
 */

#include <libregnum.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const gchar *license_text =
	"materials - the materials the engine finds\n"
	"Copyright (C) 2026  Ben Doty\n\n"
	"This program is free software: you can redistribute it and/or modify\n"
	"it under the terms of the GNU Affero General Public License as published by\n"
	"the Free Software Foundation, either version 3 of the License, or\n"
	"(at your option) any later version.\n\n"
	"This program is distributed in the hope that it will be useful,\n"
	"but WITHOUT ANY WARRANTY; without even the implied warranty of\n"
	"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the\n"
	"GNU Affero General Public License for more details.\n\n"
	"You should have received a copy of the GNU Affero General Public License\n"
	"along with this program.  If not, see <https://www.gnu.org/licenses/>.\n";

static LrgSubstance *
get (const gchar *name)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstance      *s = lrg_substance_library_get (lrg_substance_library_get_default (), name, &error);

	if (s == NULL)
	{
		g_printerr ("%s\n", error->message);
		exit (1);
	}
	return s;
}

static gdouble
ask (LrgSubstance *s,
     const gchar  *name)
{
	return lrg_substance_get (s, lrg_substance_property_find (name));
}

static void
list (void)
{
	g_auto(GStrv) names = lrg_substance_library_list (lrg_substance_library_get_default ());
	guint         i;

	g_print ("| Material | Class | kg/m3 | GPa | breaks at MPa | MPa m^1/2 | W/(m K) |\n|---\n");
	for (i = 0; names[i] != NULL; i++)
	{
		LrgSubstance *s = get (names[i]);

		g_print ("| =%s= | %s | %.4g | %.3g | %.3g | %.3g | %.3g |\n", names[i], lrg_substance_get_class_name (s), ask (s, "density"),
		         ask (s, "stiffness") / 1e9, ask (s, "tensile-strength") / 1e6, ask (s, "toughness") / 1e6, ask (s, "conductivity"));
	}
}

static void
show (const gchar *name,
      gdouble      celsius,
      gdouble      wetness)
{
	LrgSubstance     *s = get (name);
	g_autofree gchar *path = lrg_substance_get_path (s);
	guint             i;

	g_print ("%s (%s), %s\n\n", lrg_substance_get_title (s), lrg_substance_get_class_name (s), path);
	for (i = 1; i <= lrg_substance_property_get_count (); i++)
	{
		const LrgSubstanceProperty *p = lrg_substance_property_get (i);
		g_autofree gchar           *text = NULL;

		if (lrg_substance_get_origin (s, i) == LRG_SUBSTANCE_ORIGIN_UNKNOWN)
			continue;
		text = lrg_substance_describe (s, i);
		if (p->kind == LRG_SUBSTANCE_KIND_NUMBER && (!isnan (celsius) || !isnan (wetness)))
		{
			g_autofree gchar *then = lrg_substance_format_number (lrg_substance_get_at (s, i, celsius + 273.15, wetness, NAN), p->unit);

			g_print ("%-24s %-16s (usually %s)\n", p->name, then, text);
		}
		else
			g_print ("%-24s %s\n", p->name, text);
	}
}

typedef struct
{
	const gchar *name;
	gdouble      value;
	gboolean     guess;
} Ranked;

static gint
by_value (gconstpointer a,
          gconstpointer b)
{
	const Ranked *p = a;
	const Ranked *q = b;

	return p->value < q->value ? -1 : p->value > q->value;
}

static void
order (const gchar *property)
{
	g_auto(GStrv)     names = lrg_substance_library_list (lrg_substance_library_get_default ());
	g_autoptr(GArray) all = g_array_new (FALSE, FALSE, sizeof (Ranked));
	const guint       handle = lrg_substance_property_find (property);
	guint             i;

	for (i = 0; names[i] != NULL; i++)
	{
		const Ranked one = { names[i], lrg_substance_get (get (names[i]), handle), lrg_substance_is_guess (get (names[i]), handle) };

		if (!isnan (one.value))
			g_array_append_val (all, one);
	}
	g_array_sort (all, by_value);
	for (i = 0; i < all->len; i++)
	{
		const Ranked     *one = &g_array_index (all, Ranked, i);
		g_autofree gchar *text = lrg_substance_format_number (one->value, lrg_substance_property_get (handle)->unit);

		g_print ("%-22s %s%s\n", one->name, text, one->guess ? "  (guess)" : "");
	}
}

static void
pair (const gchar *a,
      const gchar *b)
{
	g_autoptr(LrgSubstancePair) both = lrg_substance_library_get_pair (lrg_substance_library_get_default (), get (a), get (b));
	const gchar                *source = lrg_substance_pair_get_source (both);

	g_print ("friction            %.3g dry, %.3g wet (%s)\n", lrg_substance_pair_get_friction (both, 0, NAN),
	         lrg_substance_pair_get_friction (both, 1, NAN), source != NULL ? source : "worked out");
	g_print ("friction at rest    %.3g dry, %.3g wet\n", lrg_substance_pair_get_friction_at_rest (both, 0, NAN),
	         lrg_substance_pair_get_friction_at_rest (both, 1, NAN));
	g_print ("sticking            %.3g J/m2 where they touch\n", lrg_substance_pair_get_sticking (both));
	g_print ("wear                %.3g and %.3g mm3 by kN and km\n", lrg_substance_pair_get_wear (both, FALSE) * 1e15,
	         lrg_substance_pair_get_wear (both, TRUE) * 1e15);
	g_print ("in sea water        %.2f V%s\n", lrg_substance_pair_get_galvanic (both),
	         lrg_substance_pair_get_galvanic (both) > 0 ? ", the first is eaten" : lrg_substance_pair_get_galvanic (both) < 0 ? ", the second is eaten" : "");
}

static void
properties (void)
{
	const gchar *group = "";
	guint        i;

	for (i = 1; i <= lrg_substance_property_get_count (); i++)
	{
		const LrgSubstanceProperty *p = lrg_substance_property_get (i);
		g_autofree gchar           *least = lrg_substance_format_number (p->usual_minimum, p->unit);
		g_autofree gchar           *most = lrg_substance_format_number (p->usual_maximum, p->unit);

		if (!p->declared)
			continue;
		if (strcmp (group, p->group) != 0)
			g_print ("|---\n| /%s/ | | | | |\n", p->group);
		group = p->group;
		g_print ("| =%s= | %s | %s | %s | %s%s%s |\n", p->name,
		         p->kind == LRG_SUBSTANCE_KIND_TEXT ? "a word" : p->kind == LRG_SUBSTANCE_KIND_COLOR ? "a colour" : strcmp (p->unit, "1") == 0 ? "" : p->unit,
		         p->kind == LRG_SUBSTANCE_KIND_NUMBER ? least : "", p->kind == LRG_SUBSTANCE_KIND_NUMBER ? most : "", p->meaning,
		         p->rule != NULL ? p->worked_out ? "; always " : p->exact ? "; else by law " : "; else guessed as " : "", p->rule != NULL ? p->rule : "");
	}
}

/* ---- the older descriptions ---- */

static void
cell (gdouble was,
      gdouble is)
{
	if (was == is)
		g_print (" %.3g |", was);
	else if (was > 0.0 && is > 0.0)
		g_print (" %.3g -> %.3g (x %.2g) |", was, is, is / was);
	else
		g_print (" %.3g -> %.3g |", was, is);
}

static void
compare (void)
{
	static const gchar *const destruction[][2] = {
		{ "concrete", "concrete" }, { "brick", "brick" }, { "stone", "granite" }, { "wood", "pine" }, { "glass", "window-glass" },
		{ "metal", "mild-steel" }, { "ice", "ice" }, { "dirt", "soil" }, { "plaster", "plaster" }
	};
	static const gchar *const air[][2] = {
		{ "plaster", "plaster" }, { "tile", "tile" }, { "concrete", "concrete" }, { "concrete-block", "concrete-block" }, { "brick", "brick" },
		{ "gypsum-board", "gypsum-board" }, { "wood", "plywood" }, { "carpet", "carpet" }, { "glass", "window-glass" },
		{ "mineral-wool", "mineral-wool" }, { "metal", "mild-steel" }, { "soil", "soil" }
	};
	/* the table in src/air/lrg-impact.c: Pa, kg/m3, Pa */
	static const struct
	{
		const gchar *name;
		const gchar *now;
		gdouble      stiffness;
		gdouble      density;
		gdouble      hardness;
	} impact[] = {
		{ "plaster", "plaster", 5e9, 1300, 1.0e7 }, { "tile", "tile", 6e10, 2300, 6.0e9 }, { "concrete", "concrete", 3e10, 2400, 4.0e8 },
		{ "brick", "brick", 1.5e10, 1800, 1.0e8 }, { "gypsum", "gypsum-board", 2.5e9, 800, 1.0e7 }, { "wood", "pine", 1.0e10, 600, 3.0e7 },
		{ "metal", "mild-steel", 2.0e11, 7850, 1.5e9 }, { "glass", "window-glass", 7.0e10, 2500, 5.5e9 }, { "soil", "soil", 5e7, 1600, 2.0e6 },
		{ "carpet", "carpet", 1e7, 200, 3.0e5 }, { "brass", "brass", 1.0e11, 8500, 1.2e9 }, { "lead", "lead", 1.6e10, 11300, 5.0e7 }
	};
	static const gchar *const hull[][2] = {
		{ "mild-steel", "mild-steel" }, { "high-tensile-steel", "high-tensile-steel" }, { "hy-80", "hy-80" }, { "hy-100", "hy-100" },
		{ "titanium", "titanium" }, { "aluminium", "aluminium" }, { "acrylic", "acrylic" }, { "glass", "window-glass" }, { "grp", "glass-fibre" },
		{ "oak", "oak" }, { "carbon-fibre", "carbon-fibre" }
	};
	GEnumClass *sounds = g_type_class_ref (LRG_TYPE_IMPACT_MATERIAL);
	guint       i;

	g_print ("** Breaking (=LrgDestructionMaterial=)\n| Preset | Material | density kg/m3 | tension MPa | pressure MPa | shear MPa | toughness kJ/m3 | hardness J | friction | bounce |\n|---\n");
	for (i = 0; i < G_N_ELEMENTS (destruction); i++)
	{
		g_autoptr(LrgDestructionMaterial) a = lrg_destruction_material_new_preset (destruction[i][0], NULL);
		g_autoptr(LrgDestructionMaterial) b = lrg_substance_make_destruction_material (get (destruction[i][1]));

		g_print ("| =%s= | =%s= |", destruction[i][0], destruction[i][1]);
		cell (lrg_destruction_material_get_density (a), lrg_destruction_material_get_density (b));
		cell (lrg_destruction_material_get_tensile_strength (a) / 1e6, lrg_destruction_material_get_tensile_strength (b) / 1e6);
		cell (lrg_destruction_material_get_compressive_strength (a) / 1e6, lrg_destruction_material_get_compressive_strength (b) / 1e6);
		cell (lrg_destruction_material_get_shear_strength (a) / 1e6, lrg_destruction_material_get_shear_strength (b) / 1e6);
		cell (lrg_destruction_material_get_toughness (a) / 1e3, lrg_destruction_material_get_toughness (b) / 1e3);
		cell (lrg_destruction_material_get_hardness (a), lrg_destruction_material_get_hardness (b));
		cell (lrg_destruction_material_get_friction (a), lrg_destruction_material_get_friction (b));
		cell (lrg_destruction_material_get_restitution (a), lrg_destruction_material_get_restitution (b));
		g_print ("\n");
	}
	g_print ("\n** Burning (=LrgFireProfile=)\n| Preset | Material | burns | catches fire at K | heat MJ/m3 | rate 1/s | spreads 1/s |\n|---\n");
	for (i = 0; i < G_N_ELEMENTS (destruction); i++)
	{
		g_autoptr(LrgFireProfile) a = lrg_fire_profile_new_preset (destruction[i][0]);
		g_autoptr(LrgFireProfile) b = lrg_substance_make_fire_profile (get (destruction[i][1]));

		g_print ("| =%s= | =%s= |", destruction[i][0], destruction[i][1]);
		cell (a->flammability, b->flammability);
		cell (a->ignition_temperature, b->ignition_temperature);
		cell (a->fuel_density / 1e6, b->fuel_density / 1e6);
		cell (a->burn_rate, b->burn_rate);
		cell (a->conductivity, b->conductivity);
		g_print ("\n");
	}
	g_print ("\n** Sound and warmth (=LrgAirMaterial=)\nWalls of the material as heavy as the preset says.\n"
	         "| Preset | Material | thickness mm | swallows at 125 Hz | 1 kHz | 4 kHz | W/(m K) | kg/m3 | J/(kg K) |\n|---\n");
	for (i = 0; i < G_N_ELEMENTS (air); i++)
	{
		g_autoptr(LrgAirMaterial) a = lrg_air_material_new_preset (air[i][0]);
		const gdouble             thickness = lrg_air_material_get_wall_mass (a) / ask (get (air[i][1]), "density");
		g_autoptr(LrgAirMaterial) b = lrg_substance_make_air_material (get (air[i][1]), thickness);
		gfloat                    was[3];
		gfloat                    is[3];
		guint                     k;

		g_print ("| =%s= | =%s= | %.3g |", air[i][0], air[i][1], thickness * 1000.0);
		for (k = 0; k < 3; k++)
			cell (lrg_air_material_get_absorption (a, k == 0 ? 1 : k == 1 ? 4 : 6), lrg_air_material_get_absorption (b, k == 0 ? 1 : k == 1 ? 4 : 6));
		lrg_air_material_get_thermal (a, &was[0], &was[1], &was[2]);
		lrg_air_material_get_thermal (b, &is[0], &is[1], &is[2]);
		for (k = 0; k < 3; k++)
			cell (was[k], is[k]);
		g_print ("\n");
	}
	g_print ("\n** Blows (=LrgImpactMaterial=)\n| Value | Material | GPa | kg/m3 | hardness MPa | the nearest one is |\n|---\n");
	for (i = 0; i < G_N_ELEMENTS (impact); i++)
	{
		LrgSubstance *s = get (impact[i].now);

		g_print ("| =%s= | =%s= |", impact[i].name, impact[i].now);
		cell (impact[i].stiffness / 1e9, ask (s, "stiffness") / 1e9);
		cell (impact[i].density, ask (s, "density"));
		cell (impact[i].hardness / 1e6, ask (s, "hardness") / 1e6);
		g_print (" =%s= |\n", g_enum_get_value (sounds, lrg_substance_get_impact_material (s))->value_nick);
	}
	g_print ("\n** Hulls (=LrgHullMaterial=)\n| Preset | Material | kg/m3 | GPa | bends at MPa | tears at MPa | stretches | MPa m^1/2 | damping | crack m/s |\n|---\n");
	for (i = 0; i < G_N_ELEMENTS (hull); i++)
	{
		LrgHullMaterial a;
		LrgHullMaterial b;

		lrg_hull_material_init_preset (&a, hull[i][0]);
		lrg_substance_fill_hull_material (get (hull[i][1]), &b);
		g_print ("| =%s= | =%s= |", hull[i][0], hull[i][1]);
		cell (a.density, b.density);
		cell (a.modulus / 1e9, b.modulus / 1e9);
		cell (a.yield / 1e6, b.yield / 1e6);
		cell (a.ultimate / 1e6, b.ultimate / 1e6);
		cell (a.stretch, b.stretch);
		cell (a.toughness / 1e6, b.toughness / 1e6);
		cell (a.damping, b.damping);
		cell (a.crack_speed, b.crack_speed);
		g_print ("\n");
	}
	g_type_class_unref (sounds);
}

static void
bench (void)
{
	const guint         n = 5000000;
	gint64              t = g_get_monotonic_time ();
	g_auto(GStrv)       names = lrg_substance_library_list (lrg_substance_library_get_default ());
	const guint         stiffness = lrg_substance_property_find ("stiffness");
	const guint         speed = lrg_substance_property_find ("sound-speed");
	volatile gdouble    sum = 0.0;
	LrgSubstance       *steel;
	guint               i;

	for (i = 0; names[i] != NULL; i++)
		get (names[i]);
	g_print ("reading %u materials   %6.1f ms\n", i, (g_get_monotonic_time () - t) / 1000.0);
	steel = get ("mild-steel");
#define TIME(what, times, code) G_STMT_START { t = g_get_monotonic_time (); for (i = 0; i < (times); i++) sum += (code); \
	g_print ("%-20s %6.1f ns\n", what, (g_get_monotonic_time () - t) * 1000.0 / (times)); } G_STMT_END
	TIME ("a number", n, lrg_substance_get (steel, stiffness));
	TIME ("hot", n, lrg_substance_get_at (steel, stiffness, 300.0 + i % 1000, NAN, NAN));
	TIME ("worked out, hot", n, lrg_substance_get_at (steel, speed, 300.0 + i % 1000, NAN, NAN));
	TIME ("by name", n, lrg_substance_ask (steel, "stiffness", 300.0 + i % 1000, NAN, NAN));
	{
		g_autoptr(LrgSubstancePair) both = lrg_substance_library_get_pair (lrg_substance_library_get_default (), steel, get ("ice"));

		TIME ("friction of a pair", n, lrg_substance_pair_get_friction (both, 0.5, 260.0));
	}
	t = g_get_monotonic_time ();
	lrg_substance_library_refresh (lrg_substance_library_get_default ());
	g_print ("nothing has changed  %6.1f ms\n", (g_get_monotonic_time () - t) / 1000.0);
	if (sum == 0.0)
		g_print ("nothing was asked\n");
#undef TIME
}

/* how it is called, and what else is asked of every program here; TRUE: that was all */
static gboolean
say_usage (const gchar *what)
{
	if (g_str_equal (what, "--license") || g_str_equal (what, "-l"))
		g_print ("%s", license_text);
	else if (g_str_equal (what, "--help") || g_str_equal (what, "-h"))
		g_print ("Usage: materials list | show NAME [CELSIUS [WETNESS]] | order PROPERTY | pair A B | compare | properties | bench\n\n"
		         "  -h, --help      Show this\n"
		         "  -l, --license   Show the license\n\n"
		         "Examples:\n"
		         "  materials show oak 100 0.18       hot and wet: at 100 C, 0.18 kg of water by kg\n"
		         "  materials order stiffness         from the least to the most\n"
		         "  materials pair rubber ice         what the two are to each other\n");
	else
		return FALSE;
	return TRUE;
}

int
main (int   argc,
      char *argv[])
{
	const gchar *what = argc > 1 ? argv[1] : "list";

	if (say_usage (what))
		return 0;
	if (strcmp (what, "list") == 0)
		list ();
	else if (strcmp (what, "show") == 0 && argc > 2)
		show (argv[2], argc > 3 ? g_ascii_strtod (argv[3], NULL) : NAN, argc > 4 ? g_ascii_strtod (argv[4], NULL) : NAN);
	else if (strcmp (what, "order") == 0 && argc > 2 && lrg_substance_property_find (argv[2]) != 0)
		order (argv[2]);
	else if (strcmp (what, "pair") == 0 && argc > 3)
		pair (argv[2], argv[3]);
	else if (strcmp (what, "compare") == 0)
		compare ();
	else if (strcmp (what, "properties") == 0)
		properties ();
	else if (strcmp (what, "bench") == 0)
		bench ();
	else
	{
		g_printerr ("materials list | show NAME [CELSIUS [WETNESS]] | order PROPERTY | pair A B | compare | properties | bench\n");
		return 1;
	}
	return 0;
}
