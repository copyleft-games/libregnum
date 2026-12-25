/* test-substance-join.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Joints, layers and changes with the library of materials, with conditions and with
 * weight: one description for all of them; and the switches.
 */

#include <libregnum.h>
#include <math.h>
#include <stdio.h>

#include "lrg-physics-check.h"

#include <glib/gstdio.h>

#define STEP (1.0f / 60.0f)

static gdouble
ask_laminate (gpointer     substance,
              const gchar *property,
              gdouble      temperature,
              gdouble      wetness,
              gdouble      rate)
{
	return lrg_laminate_ask (substance, property, temperature, wetness, rate);
}

/* A door written once has its weight, its stiffness and its strength from one list. */
static void
test_door (void)
{
	static const gchar *const text = "oak 4 mm, mineral-wool 32 mm, oak 4 mm";
	g_autoptr(GError)       error = NULL;
	g_autoptr(LrgLayers)    layers = lrg_layers_new_from_text (text, &error);
	g_autoptr(LrgLaminate)  laminate = NULL;
	g_autoptr(LrgLaminate)  solid = NULL;
	g_autoptr(LrgLayers)    short_list = lrg_layers_new_from_text ("oak 4 mm, mineral-wool", NULL);
	g_autoptr(LrgLayers)    back = NULL;
	g_autoptr(LrgStuff)     stuff = lrg_stuff_find (text);
	g_autoptr(LrgStuff)     oak = lrg_stuff_find ("oak");
	g_autoptr(LrgStuff)     wool = lrg_stuff_find ("mineral-wool");
	g_autoptr(LrgPhysicsShape) leaf = lrg_physics_shape_new_box (0.4f, 1.0f, 0.02f);
	g_autoptr(LrgWeight)    weight = NULL;
	LrgMass                 mass;
	const gdouble           skin = lrg_stuff_ask (oak, "density") * 0.004 * 2.0 + lrg_stuff_ask (wool, "density") * 0.032;
	const gdouble           e = lrg_stuff_ask (oak, "stiffness");
	gdouble                 bends;

	g_assert_no_error (error);
	g_assert_nonnull (stuff);
	laminate = lrg_laminate_new_from_layers (layers, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_laminate_get_thickness (laminate), 0.04, 1e-12);
	/* weight: LrgLayers by the square metre, LrgLaminate by the cubic metre */
	physics_check ("grain", "a square metre of a door of oak and wool", "sum of its layers", "kg", skin, lrg_layers_get_area_mass (layers), 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_laminate_ask (laminate, "density", 293.15, 0.0, 0.0) * 0.04, skin, 1e-9);
	g_assert_cmpfloat_with_epsilon (lrg_stuff_ask (stuff, "density") * 0.04, skin, 1e-9);
	/* stiffness: two skins 36 mm apart */
	bends = lrg_laminate_ask (laminate, "bending-stiffness", 293.15, 0.0, 0.0) * pow (0.04, 3.0) / 12.0;
	physics_check ("grain", "and how stiff a metre of it is", "E (h3 - c3) / 12, the wool counts nothing", "kN m2", e * (pow (0.04, 3.0) - pow (0.032, 3.0)) / 12.0 / 1e3, bends / 1e3, 0.03 * bends / 1e3);
	g_assert_cmpfloat (lrg_stuff_ask (stuff, "tensile-strength"), <, 0.3 * lrg_stuff_ask (oak, "tensile-strength"));
	g_assert_cmpfloat (lrg_stuff_ask (stuff, "tensile-strength"), >, 0.1 * lrg_stuff_ask (oak, "tensile-strength"));
	/* a solid thing says its outer layers once */
	solid = lrg_laminate_new_from_layers (short_list, 0.04);
	g_assert_cmpuint (lrg_laminate_get_n_layers (solid), ==, 3);
	g_assert_cmpfloat_with_epsilon (lrg_laminate_ask (solid, "density", 293.15, 0.0, 0.0) * 0.04, skin, 1e-9);
	/* and the other way round */
	back = lrg_laminate_get_layers (laminate);
	g_assert_cmpuint (lrg_layers_get_n (back), ==, 3);
	g_assert_cmpfloat_with_epsilon (lrg_layers_get_area_mass (back), skin, 1e-9);
	/* the leaf itself, as the weight of a level has it: the same list as one material */
	weight = lrg_weight_new ();
	{
		g_autoptr(LrgLayers) one = lrg_layers_new ();
		gint                 part;

		lrg_layers_add_asking (one, "door", LRG_LAYERS_REST, 1.0, ask_laminate, g_object_ref (laminate), g_object_unref);
		part = lrg_weight_add_part (weight, "leaf", leaf, one, NULL, NULL);
		g_assert_cmpint (part, >=, 0);
	}
	g_assert_true (lrg_weight_get_mass (weight, &mass));
	physics_check ("grain", "a leaf of 0.8 x 2 m weighs", "its square metres", "kg", skin * 1.6, mass.mass, 0.01);
}

/* A file of the library that is put together from others. */
static void
test_file (void)
{
	static const gchar *const text =
		"type: material\n"
		"title: Plywood of nine sheets\n"
		"layers:\n"
		"  - { of: birch, thickness: 0.003 }\n"
		"  - { of: birch, thickness: 0.003, angle: 90 }\n"
		"  - { of: birch, thickness: 0.003 }\n"
		"density: 680 kg/m3\n"
		"sources:\n"
		"  weighed: density\n";
	g_autoptr(GError)       error = NULL;
	g_autofree gchar       *folder = g_dir_make_tmp ("lrg-join-XXXXXX", &error);
	g_autofree gchar       *path = g_build_filename (folder, "my-ply.material.yaml", NULL);
	g_autofree gchar       *path2 = g_build_filename (folder, "my-door.material.yaml", NULL);
	LrgSubstanceLibrary    *library = lrg_substance_library_get_default ();
	g_autoptr(LrgStuff)     birch = lrg_stuff_find ("birch");
	g_autoptr(LrgStuff)     ply = NULL;
	g_autoptr(LrgStuff)     door = NULL;
	g_autoptr(LrgLayers)    layers = NULL;
	g_autofree gchar       *written = NULL;
	LrgSubstance           *substance;

	g_assert_no_error (error);
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	/* as LrgLayers writes it, and made of the other one */
	g_assert_true (g_file_set_contents (path2, "type: material\nclass: wood\nlayers: my-ply 9 mm, cork 20 mm 50 %, my-ply 9 mm\n", -1, NULL));
	lrg_substance_library_add_folder (library, folder, LRG_SUBSTANCE_PLACE_PROJECT);
	substance = lrg_substance_library_get (library, "my-ply", &error);
	g_assert_no_error (error);
	g_assert_nonnull (substance);
	/* what is said wins, what follows is worked out */
	g_assert_cmpfloat (lrg_substance_get (substance, lrg_substance_property_find ("density")), ==, 680.0);
	g_assert_cmpint (lrg_substance_get_origin (substance, lrg_substance_property_find ("stiffness")), ==, LRG_SUBSTANCE_ORIGIN_WORKED_OUT);
	ply = lrg_stuff_find ("my-ply");
	g_assert_cmpfloat (lrg_stuff_ask (ply, "stiffness"), <, 0.75 * lrg_stuff_ask (birch, "stiffness"));
	g_assert_cmpfloat (lrg_stuff_ask (ply, "stiffness"), >, 0.6 * lrg_stuff_ask (birch, "stiffness"));
	g_assert_cmpfloat (lrg_stuff_ask (ply, "bending-stiffness"), >, 0.9 * lrg_stuff_ask (birch, "stiffness"));
	g_assert_true (isfinite (lrg_stuff_ask (ply, "first-crack")));
	/* a law of the library goes with them: E / 2 (1 + v) would be nonsense for it */
	g_assert_cmpfloat_with_epsilon (lrg_stuff_ask (ply, "heat-diffusivity"),
	                                lrg_stuff_ask (ply, "conductivity") / (680.0 * lrg_stuff_ask (ply, "heat-capacity")), 1e-12);
	door = lrg_stuff_find ("my-door");
	g_assert_nonnull (door);
	{
		g_autoptr(LrgStuff) cork = lrg_stuff_find ("cork");

		g_assert_cmpfloat_with_epsilon (lrg_stuff_ask (door, "density") * 0.038, 680.0 * 0.018 + 0.5 * lrg_stuff_ask (cork, "density") * 0.02, 1e-6);
	}
	/* and weighs so where LrgLayers names it */
	layers = lrg_layers_new_from_text ("my-door 38 mm", NULL);
	g_assert_cmpfloat_with_epsilon (lrg_layers_get_area_mass (layers), lrg_stuff_ask (door, "density") * 0.038, 1e-9);
	written = lrg_substance_to_data (substance);
	g_assert_nonnull (strstr (written, "{ of: birch, thickness: 0.003, angle: 90 }"));
	{
		g_autoptr(LrgSubstance) again = lrg_substance_new_from_data (library, "again", written, -1, &error);

		g_assert_no_error (error);
		g_assert_cmpfloat (lrg_substance_get (again, lrg_substance_property_find ("stiffness")), ==, lrg_substance_get (substance, lrg_substance_property_find ("stiffness")));
	}
	/* a file that is another now is heard of by what is made of it */
	g_assert_true (lrg_substance_set (substance, "density", "900", NULL, &error));
	{
		g_autoptr(LrgStuff) cork = lrg_stuff_find ("cork");

		g_assert_cmpfloat_with_epsilon (lrg_stuff_ask (door, "density") * 0.038, 900.0 * 0.018 + 0.5 * lrg_stuff_ask (cork, "density") * 0.02, 1e-6);
	}
	/* one that is made of itself ends */
	g_assert_true (g_file_set_contents (path2, "type: material\nclass: wood\nlayers: my-door 9 mm, my-ply 9 mm\n", -1, NULL));
	lrg_substance_library_refresh (library);
	g_test_message ("made of itself: %g", lrg_stuff_ask (door, "tensile-strength"));
	lrg_substance_library_remove_folder (library, folder);
	g_unlink (path);
	g_unlink (path2);
	g_rmdir (folder);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add_func ("/substance/join/door", test_door);
	g_test_add_func ("/substance/join/file", test_file);
	return g_test_run ();
}
