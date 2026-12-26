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

/* ==== what builders know ==== */

static LrgFastened *
nailed (const gchar *law,
        const gchar *wood,
        guint        columns,
        guint        rows,
        gdouble      spacing)
{
	g_autoptr(LrgFastening) fastening = lrg_fastening_new (law);
	g_autoptr(LrgStuff)     stuff = lrg_stuff_find (wood);
	LrgFastened            *joint = lrg_fastened_new (fastening, stuff, 0.028, stuff, 0.06);

	lrg_fastened_set_layout (joint, columns, rows, spacing * columns, spacing * rows);
	return joint;
}

static const gdouble none[3] = { 0.0, 0.0, 0.0 };

/* A row of nails along the grain, too near to each other or to the end: Eurocode 5. */
static void
test_row (void)
{
	g_autoptr(LrgFastening) nail = lrg_fastening_new ("nail");
	g_autoptr(LrgStuff)     pine = lrg_stuff_find ("pine");
	const gdouble           d = 0.0031;
	gdouble                 far;
	gdouble                 near;

	{
		g_autoptr(LrgFastened) wide = nailed ("nail", "pine", 5, 1, 14.0 * d);
		g_autoptr(LrgFastened) tight = nailed ("nail", "pine", 5, 1, 10.0 * d);

		far = lrg_fastened_get_strength (wide, FALSE);
		near = lrg_fastened_get_strength (tight, FALSE);
	}
	physics_check ("joints", "five nails in a row at 10 d by five at 14 d", "Eurocode 5, table 8.1: 5^0.85 / 5", "", pow (5.0, 0.85) / 5.0, near / far, 1e-6);
	{
		/* 5 mm from the edge it is pulled towards: 7 d are asked for; it splits */
		g_autoptr(LrgFastened) edge = NULL;
		const gdouble          across[3] = { 0.0, 0.5 * far, 0.0 };

		lrg_fastening_set_number (nail, "edge-distance", 0.005);
		lrg_fastening_set_number (nail, "depth", 0.1);
		edge = lrg_fastened_new (nail, pine, 0.028, pine, 0.06);
		lrg_fastened_set_layout (edge, 5, 1, 5.0 * 14.0 * d, 0.02);
		g_assert_cmpuint (lrg_fastened_load (edge, across, none, 0.1), ==, 5);
		g_assert_cmpstr (lrg_fastened_get_way (edge), ==, "splits along the grain");
	}
	{
		/* Eurocode 5, 8.4: a beam 45 mm thick and 200 deep, bolted 50 mm from its edge */
		g_autoptr(LrgFastening)     bolt = lrg_fastening_new ("bolt");
		g_autoptr(LrgFasteningHold) hold = NULL;
		LrgFasteningCase            what = { 0 };

		lrg_fastening_set_number (bolt, "diameter", 0.02);
		lrg_fastening_set_number (bolt, "edge-distance", 0.08);
		lrg_fastening_set_number (bolt, "depth", 0.2);
		what.near = what.far = pine;
		what.near_thickness = what.far_thickness = 0.045;
		what.near_angle = what.far_angle = what.line_angle = 0.5 * G_PI;
		what.columns = what.rows = 1;
		what.axis_angle = 0.5 * G_PI;
		hold = lrg_fastening_get_hold (bolt, &what);
		physics_check ("joints", "a beam of 45 x 200 mm splits at a bolt 80 mm from its edge", "Eurocode 5, 8.4: 14 b root (h' / (1 - h'/h))", "kN",
		               14.0 * 45.0 * sqrt (80.0 / (1.0 - 80.0 / 200.0)) / 1e3, hold->shear / 1e3, 1e-6);
		g_assert_cmpstr (hold->shear_way, ==, "splits along the grain");
	}
}

/* Wet, rotten, warm. */
static void
test_weather (void)
{
	g_autoptr(LrgFastened) glue = nailed ("glue", "oak", 2, 2, 0.05);
	g_autoptr(LrgFastened) nails = nailed ("nail", "pine", 2, 2, 0.05);
	g_autoptr(LrgFastened) screws = nailed ("screw", "pine", 2, 2, 0.05);
	g_autoptr(LrgFastened) seam = nailed ("seam", "canvas", 4, 1, 0.05);
	g_autoptr(LrgFastened) ice = nailed ("ice", "canvas", 4, 1, 0.05);
	const gdouble          dry = lrg_fastened_get_strength (glue, FALSE);
	const gdouble          pull = lrg_fastened_get_strength (nails, TRUE);
	const gdouble          shear = lrg_fastened_get_strength (nails, FALSE);
	const gdouble          screwed = lrg_fastened_get_strength (screws, TRUE);
	const gdouble          sewn = lrg_fastened_get_strength (seam, TRUE);

	/* white glue: 10 MPa dry, 2 after four days in water (EN 204, D3) */
	lrg_fastened_set_state (glue, 293.15, 0.0, 0.0, 0.0, 0.0);
	lrg_fastened_set_state (glue, 293.15, 0.16, 0.0, 0.0, 0.0);
	physics_check ("joints", "white glue in wet oak by that in dry", "EN 204, class D3: 2 by 10 MPa", "", 0.2, lrg_fastened_get_strength (glue, FALSE) / dry, 0.03);
	lrg_fastened_set_state (glue, 293.15, 0.0, 0.0, 0.0, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_fastened_get_strength (glue, FALSE), dry, 1e-6 * dry);
	/* nails in wood that is wet bear about a quarter less sideways, and are pulled out as
	 * hard; when it has dried they come out with a quarter of that */
	lrg_fastened_set_state (nails, 293.15, 0.0, 0.0, 0.0, 0.0);
	lrg_fastened_set_state (nails, 293.15, 0.16, 0.0, 0.0, 0.0);
	physics_check ("joints", "nails sideways in wet pine by those in dry", "Wood Handbook (2010), page 8-8: a quarter less; the law is set by it", "", 0.75, lrg_fastened_get_strength (nails, FALSE) / shear, 0.08);
	g_assert_cmpfloat_with_epsilon (lrg_fastened_get_strength (nails, TRUE), pull, 1e-6 * pull);
	lrg_fastened_set_state (nails, 293.15, 0.0, 0.0, 0.0, 0.0);
	physics_check ("joints", "nails pulled out of pine that was wet and has dried", "Wood Handbook (2010), page 8-3: as low as 25 %", "", 0.25, lrg_fastened_get_strength (nails, TRUE) / pull, 0.001);
	lrg_fastened_set_state (screws, 293.15, 0.16, 0.0, 0.0, 0.0);
	lrg_fastened_set_state (screws, 293.15, 0.0, 0.0, 0.0, 0.0);
	g_assert_cmpfloat_with_epsilon (lrg_fastened_get_strength (screws, TRUE), screwed, 1e-6 * screwed);
	/* rot */
	lrg_fastened_set_rot (screws, 0.0, 0.8);
	g_assert_cmpfloat (lrg_fastened_get_strength (screws, TRUE), <, 0.25 * screwed);
	lrg_fastened_set_rot (screws, 0.0, 1.0);
	g_assert_cmpfloat (lrg_fastened_get_strength (screws, TRUE), <=, 1e-6 * screwed);
	/* a seam does not mind the frost; one that only ice holds is gone with it */
	lrg_fastened_set_state (seam, 253.15, 0.3, 0.0, 0.0, 0.0);
	g_assert_cmpfloat (lrg_fastened_get_strength (seam, TRUE), >, 0.8 * sewn);
	lrg_fastened_set_state (ice, 253.15, 0.3, 0.0, 0.0, 0.0);
	g_assert_cmpfloat (lrg_fastened_get_strength (ice, TRUE), >, 0.0);
	lrg_fastened_set_state (ice, 274.15, 0.3, 0.0, 0.0, 0.0);
	g_assert_cmpfloat (lrg_fastened_get_strength (ice, TRUE), ==, 0.0);
}

/* Pulled apart in a hundredth of a second and in an hour; pushed to and fro all day. */
static void
test_pace (void)
{
	g_autoptr(LrgFastened) fast = nailed ("nail", "pine", 2, 2, 0.05);
	g_autoptr(LrgFastened) slow = nailed ("nail", "pine", 2, 2, 0.05);
	g_autoptr(LrgFastened) nails = nailed ("nail", "pine", 2, 2, 0.05);
	g_autoptr(LrgFastened) screws = nailed ("screw", "pine", 2, 2, 0.05);
	const gdouble          holds = lrg_fastened_get_strength (fast, FALSE);
	gdouble                force[3] = { 0.0, 0.0, 0.0 };
	gdouble                broke[2] = { 0.0, 0.0 };
	guint                  i;

	for (i = 0; i < 400 && broke[0] == 0.0; i++)
	{
		force[0] = 0.005 * i * holds;
		if (lrg_fastened_load (fast, force, none, 0.01 / 200.0) > 0)
			broke[0] = force[0];
	}
	for (i = 0; i < 400 && broke[1] == 0.0; i++)
	{
		force[0] = 0.005 * i * holds;
		if (lrg_fastened_load (slow, force, none, 3600.0 / 200.0) > 0)
			broke[1] = force[0];
	}
	g_test_message ("in 0.01 s at %.2f, in an hour at %.2f of what it is said to hold", broke[0] / holds, broke[1] / holds);
	/* 6.3 % for each ten times: 10 ms by an hour are 5.6 tens */
	physics_check ("joints", "nails pulled apart in 10 ms by in an hour", "Gerhards (1977): 1 + 0.063 log10 (time)", "", 1.28 / 0.99, broke[0] / broke[1], 0.05);
	/* three hours, once a second, at half of what they bear */
	for (i = 0; i < 3u * 3600u * 2u; i++)
	{
		force[0] = (i % 2u == 0 ? 0.5 : -0.5) * holds;
		lrg_fastened_load (nails, force, none, 0.5);
		lrg_fastened_load (screws, force, none, 0.5);
	}
	g_assert_cmpuint (lrg_fastened_get_left (nails), ==, 4);
	g_assert_cmpfloat (lrg_fastened_get_looseness (nails), >, 0.99);        /* the wood round them is worn */
	g_assert_cmpfloat (lrg_fastened_get_looseness (screws), <, lrg_fastened_get_looseness (nails) + 1e-9);
	force[0] = 0.0;
	force[2] = 50.0;
	g_assert_cmpuint (lrg_fastened_load (nails, force, none, 0.5), ==, 4);  /* they fall out */
}

/* ==== levels ==== */

static void
give (LrgEntity3D *entity,
      gpointer     component)
{
	g_assert_true (lrg_entity3d_add_component (entity, LRG_COMPONENT (component)));
	g_object_unref (component);
}

static LrgEntity3D *
add_shape (LrgWorld3D             *world,
           const gchar            *name,
           LrgColliderComponent3D *collider,
           gfloat                  mass,
           const gchar            *made_of,
           gfloat                  x,
           gfloat                  y,
           gfloat                  z)
{
	LrgEntity3D *entity = lrg_entity3d_new_with_name (name);
	const gfloat at[3] = { x, y, z };

	lrg_entity3d_set_position (entity, at);
	give (entity, collider);
	if (mass > 0.0f)
	{
		LrgRigidBodyComponent *body = lrg_rigid_body_component_new (LRG_DYNAMICS_BODY_DYNAMIC);

		g_object_set (body, "mass", mass, NULL);
		give (entity, body);
	}
	if (made_of != NULL)
		give (entity, lrg_weight_component_new (made_of));
	lrg_world3d_ensure_physics (world);
	lrg_world3d_add_entity (world, entity);
	g_object_unref (entity);
	return entity;
}

static LrgEntity3D *
add_box (LrgWorld3D  *world,
         const gchar *name,
         gfloat       mass,
         const gchar *made_of,
         gfloat       hx,
         gfloat       hy,
         gfloat       hz,
         gfloat       x,
         gfloat       y,
         gfloat       z)
{
	return add_shape (world, name, lrg_collider_component3d_new_box (hx, hy, hz), mass, made_of, x, y, z);
}

static void
no_gravity (LrgWorld3D *world)
{
	const gfloat zero[3] = { 0.0f, 0.0f, 0.0f };

	lrg_dynamics_world_set_gravity (lrg_world3d_ensure_physics (world), zero, NULL);
}

static guint
body_of (LrgEntity3D *entity)
{
	return lrg_rigid_body_component_get_body_id (LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_RIGID_BODY_COMPONENT)));
}

/* A block of 40 kg that is nailed to a wall is struck sideways.  The nails bend, and stop
 * it when they have taken its energy. */
static gdouble
strike (const gchar *law,
        gfloat       speed,
        gfloat       step,
        gdouble     *out_left,       /* m/s */
        gdouble     *out_work,
        guint       *out_nails)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	LrgEntity3D           *block = add_box (world, "block", 40.0f, NULL, 0.2f, 0.1f, 0.014f, 0.0f, 0.0f, 0.0f);
	LrgFasteningComponent *joint = lrg_fastening_component_new (law);
	const gfloat           still[3] = { 0.0f, 0.0f, 0.0f };
	const gfloat           hit[3] = { 40.0f * speed, 0.0f, 0.0f };
	gfloat                 at[3];
	gfloat                 v[3];
	LrgFastened           *fastened;
	gdouble                time;

	(void) still;
	no_gravity (world);
	lrg_world3d_set_fixed_step (world, step);
	g_object_set (joint, "axis-x", 0.0f, "axis-y", 0.0f, "axis-z", 1.0f, "near-thickness", 0.028f, "far-thickness", 0.06f, "near-material", "pine", "far-material", "pine",
	              "width", 0.3f, "height", 0.15f, "sounds", FALSE, NULL);
	give (block, joint);
	lrg_world3d_step (world, step);
	lrg_world3d_step (world, step);
	lrg_dynamics_world_apply_impulse (lrg_world3d_ensure_physics (world), body_of (block), hit, NULL, NULL);
	fastened = lrg_fastening_component_get_fastened (joint);
	/* until it rests, or flies: the air slows it after that */
	for (time = 0.0; time < 1.0 && lrg_fastened_get_left (fastened) > 0; time += step)
		lrg_world3d_step (world, step);
	lrg_entity3d_get_world_position (block, at);
	lrg_dynamics_world_get_linear_velocity (lrg_world3d_ensure_physics (world), body_of (block), v, NULL);
	*out_left = v[0];
	*out_work = lrg_fastened_get_work (fastened);
	*out_nails = lrg_fastened_get_left (fastened);
	return at[0];
}

static void
test_blow (void)
{
	g_autoptr(LrgFastened) four = nailed ("nail", "pine", 2, 2, 0.1);
	const gdouble          x[3] = { 1.0, 0.0, 0.0 };
	const gfloat           steps[] = { 0.001f, 1.0f / 240.0f, 1.0f / 60.0f };
	gdouble                shear;
	gdouble                springs;
	gdouble                left;
	gdouble                work;
	gdouble                goes;
	guint                  nails;
	guint                  i;

	lrg_fastened_get_limits (four, x, NULL, &shear, NULL, NULL);
	/* 1.5 m/s: 45 J, of which the nails give a part back like springs (Eurocode 5, table
	 * 7.1: rho^1.5 d^0.8 / 30 N/mm for each) */
	springs = 0.5 * shear * shear / (4.0 * 1e3 * pow (448.0, 1.5) * pow (3.1, 0.8) / 30.0);
	goes = strike ("nail", 1.5f, STEP, &left, &work, &nails);
	physics_check ("joints", "a block of 40 kg at 1.5 m/s bends the four nails that hold it by", "(m v2 / 2 - F2 / 2 k) / F", "mm", 1e3 * (45.0 - springs) / shear, 1e3 * goes, 0.2);
	physics_check ("joints", "and they have taken", "its energy less what they give back", "J", 45.0 - springs, work, 0.5);
	g_assert_cmpfloat (fabs (left), <, 0.01);
	g_assert_cmpuint (nails, ==, 4);
	/* twice as fast it is too much for them: they go, and it flies on with what is left */
	for (i = 0; i < G_N_ELEMENTS (steps); i++)
	{
		const gdouble all = 0.5 * 40.0 * 16.0;

		strike ("nail", 4.0f, steps[i], &left, &work, &nails);
		g_test_message ("steps of %.4f s: %.3f m/s left, %.1f J in the nails", steps[i], left, work);
		g_assert_cmpuint (nails, ==, 0);
		if (i == 2)
			physics_check ("joints", "at 4 m/s it tears them off and flies on with", "what they did not take", "m/s", sqrt (2.0 * (all - work) / 40.0), left, 0.06);
		else
			g_assert_cmpfloat_with_epsilon (left, sqrt (2.0 * (all - work) / 40.0), 0.06);
		g_assert_cmpfloat (work, >, 60.0);
		g_assert_cmpfloat (work, <, shear * 0.0155 * 1.02);
	}
	/* glue does not bend: it takes next to nothing and lets go */
	strike ("mortar", 4.0f, STEP, &left, &work, &nails);
	g_assert_cmpuint (nails, ==, 0);
	g_assert_cmpfloat (left, >, 3.9);
}

/* Saved in the middle of its life, a joint goes on where it was. */
static void
test_saved (void)
{
	g_autoptr(LrgSaveContext) out = lrg_save_context_new_for_save ();
	g_autoptr(LrgSaveContext) in = NULL;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	LrgWorld3D               *worlds[2];
	LrgEntity3D              *shelves[2];
	LrgFasteningComponent    *joints[2];
	gfloat                    at[2][3];
	guint                     i;
	guint                     k;

	for (i = 0; i < 2; i++)
	{
		const gfloat hit[3] = { 0.0f, -40.0f, 0.0f };

		worlds[i] = lrg_world3d_new ();
		shelves[i] = add_box (worlds[i], "shelf", 20.0f, NULL, 0.4f, 0.1f, 0.014f, 0.0f, 0.0f, 0.0f);
		joints[i] = lrg_fastening_component_new ("nail");
		g_object_set (joints[i], "axis-y", 0.0f, "axis-z", 1.0f, "near-material", "pine", "far-material", "pine", "near-thickness", 0.028f, "far-thickness", 0.06f, "width", 0.3f,
		              "sounds", FALSE, NULL);
		give (shelves[i], joints[i]);
		if (i == 0)
		{
			lrg_world3d_step (worlds[0], STEP);
			lrg_world3d_step (worlds[0], STEP);
			for (k = 0; k < 120; k++)
			{
				if (k == 10)
					lrg_dynamics_world_apply_impulse (lrg_world3d_ensure_physics (worlds[0]), body_of (shelves[0]), hit, NULL, NULL);
				lrg_world3d_step (worlds[0], STEP);
			}
			g_assert_true (lrg_saveable_save (LRG_SAVEABLE (joints[0]), out, &error));
			g_assert_no_error (error);
		}
	}
	text = lrg_save_context_to_string (out, &error);
	g_assert_no_error (error);
	in = lrg_save_context_new_for_load (text, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_saveable_load (LRG_SAVEABLE (joints[1]), in, &error));
	g_assert_cmpfloat (lrg_fastened_get_work (lrg_fastening_component_get_fastened (joints[0])), >, 5.0);
	for (k = 0; k < 120; k++)
		lrg_world3d_step (worlds[1], STEP);
	for (i = 0; i < 2; i++)
	{
		LrgFastened *fastened = lrg_fastening_component_get_fastened (joints[i]);

		lrg_entity3d_get_world_position (shelves[i], at[i]);
		g_test_message ("%u: %.2f J, gave %.3f mm, hangs %.3f mm lower", i, lrg_fastened_get_work (fastened), 1e3 * lrg_fastened_get_slip (fastened), -1e3 * at[i][1]);
	}
	g_assert_cmpfloat (lrg_fastened_get_work (lrg_fastening_component_get_fastened (joints[1])), ==, lrg_fastened_get_work (lrg_fastening_component_get_fastened (joints[0])));
	g_assert_cmpfloat (at[0][1], <, -0.002);
	g_object_unref (worlds[0]);
	g_object_unref (worlds[1]);
}

/* A bolt of 10 mm in a hole of 16: it goes to and fro by 6 mm, and no farther. */
static void
test_hole (void)
{
	g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
	LrgEntity3D           *plate = add_box (world, "plate", 5.0f, NULL, 0.1f, 0.1f, 0.005f, 0.0f, 0.0f, 0.0f);
	LrgFasteningComponent *bolt = lrg_fastening_component_new ("bolt");
	guint                  body;
	gfloat                 at[3];
	guint                  way;
	guint                  i;

	no_gravity (world);
	g_object_set (bolt, "axis-x", 0.0f, "axis-y", 0.0f, "axis-z", 1.0f, "near-thickness", 0.01f, "far-thickness", 0.01f, "near-material", "mild-steel",
	              "far-material", "mild-steel", "diameter", 0.01f, "hole", 0.016f, "columns", 1u, "rows", 1u, NULL);
	give (plate, bolt);
	lrg_world3d_step (world, STEP);
	body = body_of (plate);
	for (way = 0; way < 4; way++)
	{
		const gfloat force[3] = { way % 2 == 0 ? 50.0f : -50.0f, 0.0f, 0.0f };

		for (i = 0; i < 60; i++)
		{
			lrg_dynamics_world_apply_force (lrg_world3d_ensure_physics (world), body, force, NULL);
			lrg_world3d_step (world, STEP);
		}
		lrg_entity3d_get_world_position (plate, at);
		g_assert_cmpfloat_with_epsilon (at[0], way % 2 == 0 ? 0.003 : -0.003, 0.0003);
	}
	g_assert_cmpfloat (lrg_fastened_get_slip (lrg_fastening_component_get_fastened (bolt)), <, 1e-4);
	g_assert_cmpfloat_with_epsilon (lrg_fastened_get_play (lrg_fastening_component_get_fastened (bolt)), 0.006, 1e-6);
	g_assert_cmpuint (lrg_fastened_get_left (lrg_fastening_component_get_fastened (bolt)), ==, 1);
}

/* ==== straps over things ==== */

static void
test_round (void)
{
	/* a drum of 0.3 m across the way of a rope that is fastened 0.5 m to each side, at
	 * the height of its middle: two tangents of 0.4 m, and an arc between */
	const gdouble from[3] = { -0.5, 0.0, 0.0 };
	const gdouble to[3] = { 0.5, 0.0, 0.0 };
	const gdouble up[3] = { 0.0, 1.0, 0.0 };
	const gdouble arc = G_PI - 2.0 * acos (0.3 / 0.5);
	gdouble       corners[3 * 128];
	gdouble       bends[3 * LRG_STRAP_MOST_BENDS];
	gdouble       all = 0.0;
	gdouble       last[2] = { -0.5, 0.0 };
	guint         n;
	guint         i;

	for (i = 0; i < 128; i++)
	{
		corners[3 * i] = 0.3 * cos (2.0 * G_PI * (i / 2) / 64.0);
		corners[3 * i + 1] = 0.3 * sin (2.0 * G_PI * (i / 2) / 64.0);
		corners[3 * i + 2] = i % 2 == 0 ? -0.4 : 0.4;
	}
	n = lrg_strap_find_way (from, to, corners, 128, up, bends, LRG_STRAP_MOST_BENDS);
	g_assert_cmpuint (n, >=, 5);
	for (i = 0; i <= n; i++)
	{
		const gdouble x = i < n ? bends[3 * i] : 0.5;
		const gdouble y = i < n ? bends[3 * i + 1] : 0.0;

		all += hypot (x - last[0], y - last[1]);
		last[0] = x;
		last[1] = y;
		if (i < n)
			g_assert_cmpfloat_with_epsilon (hypot (x, y), 0.3, 1e-9);
	}
	physics_check ("straps", "way of a rope over a drum of 0.3 m", "two tangents and an arc", "m", 0.8 + 0.3 * arc, all, 0.006);
	/* nothing in its way, or nonsense */
	{
		const gdouble high[3] = { -0.5, 0.4, 0.0 };
		const gdouble low[3] = { 0.5, 0.4, 0.0 };

		g_assert_cmpuint (lrg_strap_find_way (high, low, corners, 128, up, bends, LRG_STRAP_MOST_BENDS), ==, 0);
		g_assert_cmpuint (lrg_strap_find_way (from, from, corners, 128, up, bends, LRG_STRAP_MOST_BENDS), ==, 0);
		g_assert_cmpuint (lrg_strap_find_way (from, to, NULL, 0, up, bends, LRG_STRAP_MOST_BENDS), ==, 0);
		corners[5] = NAN;
		lrg_strap_find_way (from, to, corners, 128, up, bends, LRG_STRAP_MOST_BENDS);
	}
}

static gdouble
lash (LrgColliderComponent3D *collider,
      gfloat                  high,
      gfloat                  preload,       /* 0: no strap */
      gfloat                  push,          /* N */
      gdouble                *out_tension)
{
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	LrgEntity3D          *deck = add_box (world, "deck", 0.0f, NULL, 3.0f, 0.1f, 3.0f, 0.0f, -0.1f, 0.0f);
	LrgEntity3D          *load = add_shape (world, "load", collider, 200.0f, "oak", 0.0f, high, 0.0f);
	LrgEntity3D          *line = lrg_entity3d_new_with_name ("strap");
	LrgStrapComponent    *strap = lrg_strap_component_new ();
	const gfloat          force[3] = { 0.0f, 0.0f, push };
	gfloat                at[3];
	guint                 i;

	g_object_set (strap, "target-guid", lrg_entity3d_ensure_guid (deck), "over-guid", lrg_entity3d_ensure_guid (load), "from-x", -1.0f, "from-y", 0.1f, "to-x", 1.0f, "to-y", 0.1f,
	              "preload", preload, "segments", 20u, "sounds", FALSE, NULL);
	if (preload > 0.0f)
	{
		give (line, strap);
		lrg_entity3d_add_child (deck, line);
	}
	else
		g_object_unref (strap);
	g_object_unref (line);
	for (i = 0; i < 240; i++)
	{
		if (i >= 60)
			lrg_dynamics_world_apply_force (lrg_world3d_ensure_physics (world), body_of (load), force, NULL);
		lrg_world3d_step (world, STEP);
	}
	lrg_entity3d_get_world_position (load, at);
	if (preload > 0.0f)
	{
		LrgStrap *it = lrg_strap_component_get_strap (strap);

		g_assert_nonnull (it);
		*out_tension = lrg_strap_get_tension (it);
		g_test_message ("pulls with %.0f N of %.0f, along %.3f m, %.3f long", *out_tension, lrg_strap_get_strength (it), lrg_strap_get_way (it), lrg_strap_get_length (it));
		g_assert_false (lrg_strap_get_snapped (it, NULL));
	}
	return at[2];
}

/* A strap over a crate presses it down, and it stays where a push would move it. */
static void
test_lashed (void)
{
	gdouble tension = 0.0;

	/* 200 kg rub with 0.5 or so of 1961 N */
	g_assert_cmpfloat (fabs (lash (lrg_collider_component3d_new_box (0.4f, 0.4f, 0.4f), 0.4f, 0.0f, 1500.0f, &tension)), >, 0.5);
	g_assert_cmpfloat (fabs (lash (lrg_collider_component3d_new_box (0.4f, 0.4f, 0.4f), 0.4f, 4000.0f, 1500.0f, &tension)), <, 0.01);
	g_assert_cmpfloat (tension, >, 3000.0);
	g_assert_cmpfloat (tension, <, 4800.0);
	/* a drum that stands */
	g_assert_cmpfloat (fabs (lash (g_object_new (LRG_TYPE_COLLIDER_COMPONENT3D, "kind", LRG_COLLIDER3D_CYLINDER, "radius", 0.35f, "half-height", 0.45f, NULL), 0.45f, 4000.0f, 1500.0f, &tension)), <, 0.03);
	g_assert_cmpfloat (tension, >, 2000.0);
}

/* A sharp edge of steel saws through what a round one does not. */
static gdouble
saw_at (gdouble radius,
        gdouble hardness)
{
	g_autoptr(LrgStuff) yarn = lrg_stuff_find ("polyester-yarn");
	g_autoptr(LrgStrap) strap = lrg_strap_new (yarn, 2.0, 0.05, 0.0025);
	const gdouble       a[3] = { -1.0, 0.0, 0.0 };
	const gdouble       bend[3] = { 0.0, 0.4, 0.0 };
	guint               i;

	lrg_strap_set_make (strap, 0.4, 0.4, 0.7);
	lrg_strap_set_lively (strap, FALSE);
	lrg_strap_set_edge (strap, radius, hardness);
	lrg_strap_set_length (strap, 2.10);
	for (i = 0; i < 3600; i++)
	{
		/* a truck: it is pulled a little more and a little less, twice a second */
		const gdouble b[3] = { 1.0 + 0.01 * sin (0.2 * i), 0.0, 0.0 };

		lrg_strap_set_bends (strap, bend, 1);
		lrg_strap_set_ends (strap, a, b);
		lrg_strap_step (strap, 1.0 / 30.0);
	}
	return lrg_strap_get_whole (strap);
}

static void
test_edge (void)
{
	const gdouble sharp = saw_at (0.0003, 1.5e9);
	const gdouble worn = saw_at (0.002, 1.5e9);
	const gdouble padded = saw_at (0.02, 1.5e9);

	g_test_message ("left after two minutes: %.2f at a sharp edge, %.2f at a worn one, %.2f at a round one", sharp, worn, padded);
	g_assert_cmpfloat (sharp, <, worn);
	g_assert_cmpfloat (sharp, <, 0.6);
	g_assert_cmpfloat (padded, >, 0.95);
	g_assert_cmpfloat (saw_at (0.0003, 0.0), ==, 1.0);
}

/* ==== a building ==== */

static LrgFracture *
make_piece (gfloat hx,
            gfloat hy,
            gfloat hz)
{
	LrgFracture *f = lrg_fracture_new ();
	const gfloat half[3] = { hx, hy, hz };

	g_assert_true (lrg_fracture_set_box (f, half, NULL));
	g_object_set (f, "chunk-count", 1u, "seed", 1u, NULL);
	g_assert_true (lrg_fracture_build (f, NULL));
	return f;
}

/* Three shelves that are nailed to a wall, with something on the second. */
static guint
stand (const gchar *law,
       gdouble      heavier,
       guint       *out_left)
{
	g_autoptr(LrgDestructionWorld)    world = lrg_destruction_world_new ();
	g_autoptr(LrgDynamicsWorld)       physics = lrg_dynamics_world_new ();
	g_autoptr(LrgDestructibleMesh)    frame = lrg_destructible_mesh_new ("frame");
	g_autoptr(LrgDestructionMaterial) wood = lrg_destruction_material_new_preset ("wood", NULL);
	g_autoptr(LrgFracture)            wall = make_piece (0.5f, 1.5f, 0.05f);
	g_autoptr(LrgFracture)            shelf = make_piece (0.5f, 0.02f, 0.15f);
	g_autoptr(LrgFastening)           fastening = lrg_fastening_new (law);
	g_autoptr(LrgStuff)               pine = lrg_stuff_find ("pine");
	g_autoptr(LrgJoinery)             joinery = NULL;
	guint                             part;
	guint                             fallen = 0;
	guint                             i;

	lrg_destruction_world_set_dynamics (world, physics);
	for (i = 0; i < 4; i++)
	{
		gfloat m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

		/* a wall, and three shelves nailed to its face one above the other */
		m[13] = i == 0 ? 1.5f : 0.5f + 0.6f * i;
		m[14] = i == 0 ? 0.0f : 0.2f;
		g_assert_cmpuint (lrg_destructible_mesh_add_part (frame, i == 0 ? wall : shelf, wood, m, NULL), ==, i);
	}
	g_assert_null (lrg_joinery_new_for_mesh (frame));
	g_assert_true (lrg_destruction_world_add (world, LRG_DESTRUCTIBLE (frame), NULL));
	joinery = lrg_joinery_new_for_mesh (frame);
	g_assert_nonnull (joinery);
	for (part = 1; part < 4; part++)
		g_assert_cmpuint (lrg_joinery_join_parts (joinery, part, 0, fastening, pine, 0.03, pine, 0.1, 0.1), >, 0);
	/* books on the second shelf */
	lrg_stress_solver_set_node_mass (lrg_destructible_mesh_get_stress_solver (frame), 2, heavier);
	for (i = 0; i < 120; i++)
	{
		lrg_joinery_step (joinery, STEP);
		lrg_destruction_world_step (world, STEP);
		lrg_dynamics_world_step (physics, STEP, NULL, NULL);
	}
	*out_left = lrg_joinery_get_left (joinery);
	for (i = 0; i < 4; i++)
		fallen += lrg_destructible_mesh_get_chunk_state (frame, i) != LRG_DESTRUCTION_CHUNK_ATTACHED;
	return fallen;
}

static void
drop_it (LrgJoinery  *joinery,
         guint        bond,
         guint        gone,
         LrgJoinery **held)
{
	(void) joinery;
	(void) bond;
	(void) gone;
	g_clear_object (held);
}

/* Whoever hears that something gave may have been the last who had it. */
static void
test_dropped (void)
{
	g_autoptr(LrgStressSolver) solver = lrg_stress_solver_new ();
	g_autoptr(LrgFastened)     joint = nailed ("screw", "pine", 2, 2, 0.05);
	LrgJoinery                *joinery = lrg_joinery_new (solver);
	LrgJoinery                *held = joinery;
	const gdouble              top[3] = { 0.0, 1.0, 0.0 };
	const gdouble              middle[3] = { 0.0, 0.5, 0.0 };
	const gdouble              low[3] = { 0.0, 0.0, 0.0 };
	const gdouble              up[3] = { 0.0, 1.0, 0.0 };
	const gdouble              gravity[3] = { 0.0, -9.81, 0.0 };
	guint                      nodes[2];
	guint                      bond;

	lrg_stress_solver_set_gravity (solver, gravity);
	nodes[0] = lrg_stress_solver_add_node (solver, top, 1.0, 1.0, TRUE);
	nodes[1] = lrg_stress_solver_add_node (solver, low, 10.0 * lrg_fastened_get_strength (joint, TRUE) / 9.81, 10.0, FALSE);
	bond = lrg_stress_solver_add_bond (solver, nodes[0], nodes[1], middle, up, 0.01, 1.0, 1.0, 1.0);
	lrg_joinery_set_joint (joinery, bond, joint);
	g_signal_connect (joinery, "gave", G_CALLBACK (drop_it), &held);
	g_object_add_weak_pointer (G_OBJECT (joinery), (gpointer *) &joinery);
	g_assert_cmpuint (lrg_joinery_step (joinery, STEP), >, 0);
	g_assert_null (held);
	g_assert_null (joinery);
}

static void
test_building (void)
{
	guint light;
	guint heavy;

	/* 10 kg hang on nails, 400 do not, and only that shelf comes down */
	g_assert_cmpuint (stand ("nail", 10.0, &light), ==, 0);
	g_assert_cmpuint (stand ("nail", 4000.0, &heavy), ==, 1);
	g_assert_cmpuint (heavy, <, light);
	g_test_message ("%u nails hold, %u after it fell", light, heavy);
}

/* A row of hangers: when the rusty one goes its neighbours bear its share. */
static void
test_handed_on (void)
{
	g_autoptr(LrgStressSolver) solver = lrg_stress_solver_new ();
	g_autoptr(LrgJoinery)      joinery = lrg_joinery_new (solver);
	const gdouble              up[3] = { 0.0, 1.0, 0.0 };
	const gdouble              along[3] = { 1.0, 0.0, 0.0 };
	const gdouble              gravity[3] = { 0.0, -9.81, 0.0 };
	const gdouble              top[3] = { 0.0, 1.0, 0.0 };
	LrgFastened               *joints[5];
	guint                      nodes[5];
	guint                      bonds[5];
	gdouble                    before;
	guint                      ceiling;
	guint                      i;

	lrg_stress_solver_set_gravity (solver, gravity);
	ceiling = lrg_stress_solver_add_node (solver, top, 1.0, 1.0, TRUE);
	for (i = 0; i < 5; i++)
	{
		const gdouble at[3] = { 0.05 * i - 0.1, 0.0, 0.0 };
		const gdouble middle[3] = { 0.05 * i - 0.1, 0.5, 0.0 };
		const gdouble beside[3] = { 0.05 * i - 0.125, 0.0, 0.0 };

		joints[i] = nailed ("screw", "pine", 2, 2, 0.05);
		nodes[i] = lrg_stress_solver_add_node (solver, at, 0.35 * lrg_fastened_get_strength (joints[i], TRUE) / 9.81, 10.0, FALSE);
		/* a hundredth of what a bond of this area would need: screws hold it, not that */
		bonds[i] = lrg_stress_solver_add_bond (solver, ceiling, nodes[i], middle, up, 0.01, 1.0, 1.0, 1.0);
		if (i > 0)
			lrg_stress_solver_add_bond (solver, nodes[i - 1], nodes[i], beside, along, 0.01, 1e12, 1e12, 1e12);
		lrg_joinery_set_joint (joinery, bonds[i], joints[i]);
		g_assert_true (lrg_joinery_get_joint (joinery, bonds[i]) == joints[i]);
	}
	g_assert_cmpuint (lrg_joinery_step (joinery, STEP), ==, 0);
	g_assert_cmpuint (lrg_stress_solver_break_overloaded (solver, NULL), ==, 0);
	before = lrg_joinery_get_load (joinery);
	physics_check ("joints", "five hangers of four screws use", "m g / strength", "", 0.35, before, 0.03);
	lrg_fastened_set_state (joints[2], NAN, NAN, NAN, NAN, 0.0025);             /* rusted through */
	lrg_joinery_step (joinery, STEP);
	g_assert_true (lrg_stress_solver_is_bond_broken (solver, bonds[2]));
	g_assert_cmpuint (lrg_joinery_get_left (joinery), ==, 16);
	g_assert_cmpfloat (lrg_joinery_get_load (joinery), >, 1.15 * before);
	g_assert_cmpfloat (lrg_joinery_get_load (joinery), <, 0.7);
	lrg_joinery_set_joint (joinery, bonds[0], NULL);
	g_assert_null (lrg_joinery_get_joint (joinery, bonds[0]));
	g_assert_cmpuint (lrg_stress_solver_break_overloaded (solver, NULL), ==, 1);
	for (i = 0; i < 5; i++)
		g_object_unref (joints[i]);
}

/* ==== switches ==== */

static void
test_switches (void)
{
	static const struct { const gchar *game; const gchar *level; const gchar *thing; gboolean holds; } cases[] = {
		{ "", "", "", FALSE }, { "", "joints", "", TRUE }, { "joints", "", "", TRUE }, { "joints", "joints: off", "", FALSE }, { "", "", "joints", TRUE },
		{ "joints", "", "joints: off", FALSE }, { "change", "", "", FALSE }
	};
	guint i;
	guint k;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
		LrgEntity3D           *shelf = add_box (world, "shelf", 2.0f, NULL, 0.4f, 0.01f, 0.1f, 0.0f, 0.0f, 0.0f);
		LrgFasteningComponent *screws = lrg_fastening_component_new ("screw");
		gfloat                 at[3];

		lrg_substance_parts_set_text (lrg_substance_parts_get_default (), cases[i].game, NULL);
		lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (world)), cases[i].level, NULL);
		lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (shelf)), cases[i].thing, NULL);
		give (shelf, screws);
		for (k = 0; k < 60; k++)
			lrg_world3d_step (world, STEP);
		lrg_entity3d_get_world_position (shelf, at);
		if (cases[i].holds)
			g_assert_cmpfloat (fabsf (at[1]), <, 0.001);
		else
		{
			g_assert_cmpfloat (at[1], <, -4.0);
			g_assert_null (lrg_fastening_component_get_fastened (screws));
			g_assert_cmpfloat (lrg_world3d_get_fixed_time (world), >, 0.9);
		}
	}
	/* a factor and a constant, turned while it hangs there */
	{
		g_autoptr(LrgWorld3D)  world = lrg_world3d_new ();
		LrgEntity3D           *shelf = add_box (world, "shelf", 2.0f, NULL, 0.4f, 0.01f, 0.1f, 0.0f, 0.0f, 0.0f);
		LrgFasteningComponent *screws = lrg_fastening_component_new ("screw");
		gdouble                before;

		lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "joints", NULL);
		give (shelf, screws);
		lrg_world3d_step (world, STEP);
		lrg_world3d_step (world, STEP);
		before = lrg_fastened_get_strength (lrg_fastening_component_get_fastened (screws), FALSE);
		lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "joints: { factor: 0.5, gives: 0 }", NULL);
		lrg_world3d_step (world, STEP);
		g_assert_cmpfloat_with_epsilon (lrg_fastened_get_strength (lrg_fastening_component_get_fastened (screws), FALSE), 0.5 * before, 1e-6 * before);
		lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "joints: { bearing: 0.041 }", NULL);
		lrg_world3d_step (world, STEP);
		g_assert_cmpfloat (lrg_fastened_get_strength (lrg_fastening_component_get_fastened (screws), FALSE), <, 0.95 * before);
		lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "joints: off", NULL);
		for (k = 0; k < 60; k++)
			lrg_world3d_step (world, STEP);
		{
			gfloat at[3];

			lrg_entity3d_get_world_position (shelf, at);
			g_assert_cmpfloat (at[1], <, -4.0);
		}
	}
	lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "joints, change", NULL);
}

/* What a game hands over may be anything; what comes back is a number. */
static void
test_odd (void)
{
	static const gdouble values[] = { 0.0, -1.0, 1e-300, 1e-6, 1.0, 1e6, 1e300, HUGE_VAL, -HUGE_VAL, NAN };
	static const gdouble ends[2][3] = { { 0.0, 0.0, 0.0 }, { 2.0, 0.0, 0.0 } };
	g_autoptr(GRand)     rand = g_rand_new_with_seed (21);
	g_autoptr(LrgStuff)  oak = lrg_stuff_find ("oak");
	g_autoptr(LrgStuff)  yarn = lrg_stuff_find ("polyester-yarn");
	guint                i;
	guint                k;

#define PICK values[g_rand_int_range (rand, 0, G_N_ELEMENTS (values))]
	for (i = 0; i < 300; i++)
	{
		g_autoptr(LrgFastening) nail = lrg_fastening_new (i % 2 == 0 ? "nail" : "bolt");
		g_autoptr(LrgFastened)  joint = lrg_fastened_new (nail, oak, 0.02, oak, 0.05);
		g_autoptr(LrgStrap)     strap = lrg_strap_new (yarn, 2.0, 0.05, 0.0025);
		gdouble                 a[3];
		gdouble                 b[3];
		gdouble                 bends[12];
		gdouble                 got[4];
		gdouble                 held = 0.0;

		for (k = 0; k < 3; k++)
		{
			a[k] = PICK;
			b[k] = PICK;
		}
		lrg_fastened_set_rot (joint, PICK, PICK);
		g_assert_cmpuint (lrg_fastened_slide (joint, a, b, &held), <=, 1);
		g_assert_true (held >= 0.0 && held <= 1.0);
		lrg_fastened_get_limits (joint, b, &got[0], &got[1], &got[2], &got[3]);
		for (k = 0; k < 4; k++)
			g_assert_true (isfinite (got[k]) && got[k] >= 0.0);
		g_assert_true (isfinite (lrg_fastened_get_work (joint)) && lrg_fastened_get_work (joint) >= 0.0);
		g_assert_true (isfinite (lrg_fastened_get_play (joint)) && lrg_fastened_get_play (joint) >= 0.0);

		for (k = 0; k < 12; k++)
			bends[k] = PICK;
		lrg_strap_set_pace (strap, PICK, PICK, PICK);
		lrg_strap_set_edge (strap, PICK, PICK);
		lrg_strap_set_creaks (strap, PICK);
		lrg_strap_set_ends (strap, ends[0], ends[1]);
		lrg_strap_set_bends (strap, bends, i % 5);
		lrg_strap_step (strap, i % 3 == 0 ? PICK : 0.004);
		g_assert_true (isfinite (lrg_strap_get_tension (strap)));
		g_assert_true (isfinite (lrg_strap_get_way (strap)));
	}
#undef PICK
}

/* A strap over an edge, saved when it is half sawn through: the same goes on. */
static void
test_half_sawn (void)
{
	static const gdouble edge[3] = { 1.0, 0.3, 0.0 };
	g_autoptr(LrgStuff)       yarn = lrg_stuff_find ("polyester-yarn");
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(GError)         error = NULL;
	g_autoptr(LrgStrap)       a = lrg_strap_new (yarn, 2.06, 0.05, 0.0025);
	g_autoptr(LrgStrap)       b = lrg_strap_new (yarn, 2.06, 0.05, 0.0025);
	LrgStrap                 *straps[2] = { a, b };
	guint                     i;
	guint                     k;

	for (k = 0; k < 2; k++)
	{
		lrg_strap_set_make (straps[k], 0.4, 0.4, 0.7);
		lrg_strap_set_edge (straps[k], 0.0005, 3e9);
		lrg_strap_set_pace (straps[k], 1.0, 1.0, 2.0);
	}
	for (i = 0; i < 600; i++)
	{
		for (k = 0; k < 2; k++)
		{
			const gdouble from[3] = { 0.0, 0.0, 0.0 };
			const gdouble to[3] = { 2.0 + 0.01 * sin (0.2 * i), 0.0, 0.0 };

			if (k == 1 && i < 300)
				continue;
			lrg_strap_set_bends (straps[k], edge, 1);
			lrg_strap_set_ends (straps[k], from, to);
			lrg_strap_step (straps[k], STEP);
		}
		if (i == 299)
		{
			/* one that swings by itself is sawn as well as one that only pulls */
			g_assert_cmpfloat (lrg_strap_get_whole (a), <, 0.97);
			g_assert_cmpfloat (lrg_strap_get_whole (a), >, 0.3);
			lrg_strap_save_state (a, buffer);
			lrg_state_buffer_rewind (buffer);
			g_assert_true (lrg_strap_load_state (b, buffer, &error));
			g_assert_no_error (error);
			g_assert_cmpfloat (lrg_strap_get_whole (b), ==, lrg_strap_get_whole (a));
		}
	}
	g_test_message ("%.3f of its threads are left, and %.3f after a save", lrg_strap_get_whole (a), lrg_strap_get_whole (b));
	g_assert_cmpfloat_with_epsilon (lrg_strap_get_whole (a), lrg_strap_get_whole (b), 1e-6);
	g_assert_cmpfloat_with_epsilon (lrg_strap_get_tension (a), lrg_strap_get_tension (b), 1e-3 * lrg_strap_get_tension (a) + 1.0);
}

/* Rot takes strength and no weight; the way of the grain counts for one and not the
 * other. */
static void
test_rotten (void)
{
	g_autoptr(LrgStuff)          oak = lrg_stuff_find ("oak");
	const gdouble                strong = lrg_stuff_ask (oak, "tensile-strength");
	const gdouble                heavy = lrg_stuff_ask (oak, "density");
	g_autoptr(LrgLayers)         ply = lrg_layers_new_from_text ("spruce 3 mm, spruce 3 mm, spruce 3 mm", NULL);
	g_autoptr(LrgLaminate)       along = lrg_laminate_new_from_layers (ply, 0.0);
	g_autoptr(LrgLaminate)       crossed = NULL;
	const gdouble                mass = lrg_layers_get_area_mass (ply);

	lrg_stuff_set_rot (oak, 0.4);
	g_assert_cmpfloat (lrg_stuff_get_rot (oak), ==, 0.4);
	g_assert_cmpfloat_with_epsilon (lrg_stuff_ask (oak, "tensile-strength"), 0.6 * strong, 1e-6 * strong);
	g_assert_cmpfloat (lrg_stuff_ask (oak, "density"), ==, heavy);
	lrg_stuff_set_rot (oak, NAN);
	g_assert_true (isfinite (lrg_stuff_ask (oak, "tensile-strength")));

	/* and as a condition says it: a board of 2 cm, half a square metre, in the rain */
	{
		g_autoptr(LrgStuff)          board = lrg_stuff_find ("oak");
		g_autoptr(LrgConditionKinds) kinds = lrg_condition_kinds_new ();
		const gint                   water = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_WATER);
		const gint                   rot = lrg_condition_kinds_find_channel (kinds, LRG_CONDITION_ROT);
		g_autoptr(LrgCondition)      worn = NULL;
		gdouble                      drank;
		gdouble                      wetness;
		gdouble                      gone;

		g_assert_cmpint (water, >=, 0);
		g_assert_cmpint (rot, >=, 0);
		worn = lrg_condition_new (kinds, 0.5, 0.0);
		drank = lrg_condition_add (worn, (guint) water, NULL, 0.0, 0.2);
		g_assert_cmpfloat (drank, >, 0.05);
		lrg_condition_set (worn, (guint) rot, 0.25);
		lrg_stuff_set_condition (board, kinds, worn, 0.02);
		lrg_stuff_get_state (board, NULL, &wetness, &gone);
		g_assert_cmpfloat_with_epsilon (wetness, drank / 0.5 / (0.02 * heavy), 1e-4);
		g_assert_cmpfloat_with_epsilon (gone, 0.0, 1e-6);
		g_assert_cmpfloat_with_epsilon (lrg_stuff_get_rot (board), 0.25, 1e-3);
		g_assert_cmpfloat (lrg_stuff_ask (board, "tensile-strength"), <, 0.76 * strong);
	}

	lrg_layers_set_angle (ply, 0, 0.5 * G_PI);
	lrg_layers_set_angle (ply, 2, 0.5 * G_PI);
	g_assert_cmpfloat_with_epsilon (lrg_layers_get_angle (ply, 0), 0.5 * G_PI, 1e-6);
	g_assert_cmpfloat (lrg_layers_get_angle (ply, 1), ==, 0.0);
	g_assert_cmpfloat (lrg_layers_get_area_mass (ply), ==, mass);
	crossed = lrg_laminate_new_from_layers (ply, 0.0);
	g_assert_cmpfloat (lrg_laminate_ask (crossed, "bending-stiffness", NAN, NAN, NAN), <, 0.2 * lrg_laminate_ask (along, "bending-stiffness", NAN, NAN, NAN));
}

/* A shelf that remembers what it has been through, screwed to a wall: its rot weakens
 * the screws, once decay is on. */
static void
test_remembered (void)
{
	gdouble strength[3];
	guint   i;

	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgWorld3D)            world = lrg_world3d_new ();
		LrgEntity3D                     *shelf = add_box (world, "shelf", 2.0f, NULL, 0.4f, 0.01f, 0.1f, 0.0f, 0.0f, 0.0f);
		LrgFasteningComponent           *screws = lrg_fastening_component_new ("screw");
		g_autoptr(LrgConditionComponent) past = lrg_condition_component_new ("oak", 0.02);
		guint                            k;

		lrg_substance_parts_set_text (lrg_substance_parts_get_default (), i == 1 ? "joints" : "joints, decay, soaking", NULL);
		lrg_entity3d_add_component (shelf, LRG_COMPONENT (past));
		give (shelf, screws);
		for (k = 0; k < 10; k++)
			lrg_world3d_step (world, STEP);
		if (i > 0)
			(void) lrg_condition_component_happen (past, "rot", NULL, 0.0, 0.6);
		for (k = 0; k < 120; k++)
		{
			lrg_world3d_step (world, STEP);
			lrg_world3d_update (world, STEP);
		}
		strength[i] = lrg_fastened_get_strength (lrg_fastening_component_get_fastened (screws), FALSE);
	}
	g_test_message ("screws in oak hold %.0f N, rotten without decay %.0f N, with it %.0f N", strength[0], strength[1], strength[2]);
	g_assert_cmpfloat_with_epsilon (strength[1], strength[0], 0.02 * strength[0]);
	g_assert_cmpfloat (strength[2], <, 0.85 * strength[0]);
	g_assert_cmpfloat (strength[2], >, 0.2 * strength[0]);
	lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "joints, change", NULL);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "joints, change", NULL));
	g_test_add_func ("/substance/join/door", test_door);
	g_test_add_func ("/substance/join/remembered", test_remembered);
	g_test_add_func ("/substance/join/odd", test_odd);
	g_test_add_func ("/substance/join/half-sawn", test_half_sawn);
	g_test_add_func ("/substance/join/rotten", test_rotten);
	g_test_add_func ("/substance/join/file", test_file);
	g_test_add_func ("/substance/join/row", test_row);
	g_test_add_func ("/substance/join/weather", test_weather);
	g_test_add_func ("/substance/join/pace", test_pace);
	g_test_add_func ("/substance/join/blow", test_blow);
	g_test_add_func ("/substance/join/saved", test_saved);
	g_test_add_func ("/substance/join/hole", test_hole);
	g_test_add_func ("/substance/join/round", test_round);
	g_test_add_func ("/substance/join/lashed", test_lashed);
	g_test_add_func ("/substance/join/edge", test_edge);
	g_test_add_func ("/substance/join/building", test_building);
	g_test_add_func ("/substance/join/dropped", test_dropped);
	g_test_add_func ("/substance/join/handed-on", test_handed_on);
	g_test_add_func ("/substance/join/switches", test_switches);
	return g_test_run ();
}
