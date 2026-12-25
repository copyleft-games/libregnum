/* test-made-of.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A thing says once what it is made of, and every module that touches it goes by that
 * while its part is on; what a module was told by hand counts first; and with all parts
 * off nothing is another than if nobody had said it.
 */

#include <glib/gstdio.h>
#include <libregnum.h>
#include <graylib.h>
#include <raylib.h>
#include <string.h>

#include "lrg-physics-check.h"

#define STEP (1.0f / 60.0f)

#define near(a, b, room) g_assert_cmpfloat (fabs ((gdouble) (a) - (gdouble) (b)), <=, (room))

/* ==========================================================================
 * Levels
 * ========================================================================== */

static LrgWorld3D *
open_level (const gchar *head,
            const gchar *nodes)
{
	g_autofree gchar    *dir = g_dir_make_tmp ("made-of-XXXXXX", NULL);
	g_autofree gchar    *path = g_build_filename (dir, "place.rlevel", NULL);
	g_autofree gchar    *text = g_strconcat ("type: level\nname: place\n", head, "\nnodes:\n", nodes, NULL);
	g_autoptr(GError)    error = NULL;
	g_autoptr(LrgLevel)  level = NULL;
	LrgWorld3D          *world = lrg_world3d_new ();

	g_assert_true (g_file_set_contents (path, text, -1, &error));
	level = lrg_level_load_world3d (path, world, &error);
	g_assert_no_error (error);
	lrg_world3d_ensure_physics (world);
	g_unlink (path);
	g_rmdir (dir);
	return world;
}

static void
run (LrgWorld3D *world,
     gdouble     seconds)
{
	guint i;

	for (i = 0; i < (guint) (seconds * 60.0 + 0.5); i++)
		lrg_world3d_step (world, STEP);
}

static LrgEntity3D *
thing_of (LrgWorld3D  *world,
          const gchar *name)
{
	LrgEntity3D *entity = lrg_world3d_find_by_name (world, name);

	g_assert_nonnull (entity);
	return entity;
}

/* a box of the level: what is drawn, what is touched, and more components */
static gchar *
box (const gchar *name,
     gdouble      x,
     gdouble      y,
     gdouble      z,
     gdouble      w,
     gdouble      h,
     gdouble      d,
     const gchar *kind,
     const gchar *made_of,
     const gchar *more)
{
	g_autoptr(GString) s = g_string_new (NULL);
	gchar              n[9][G_ASCII_DTOSTR_BUF_SIZE];
	const gdouble      v[9] = { x, y, z, w, h, d, 0.5 * w, 0.5 * h, 0.5 * d };
	guint              i;

	for (i = 0; i < 9; i++)
		g_ascii_formatd (n[i], sizeof n[i], "%.6g", v[i]);
	g_string_append_printf (s, "  - name: %s\n    transform: {location: [%s, %s, %s]}\n"
	                        "    visual: {kind: primitive, primitive: cube, params: {size_x: %s, size_y: %s, size_z: %s}}\n    components:\n"
	                        "      - {type: rigid-body3d, props: {body-kind: %s}}\n"
	                        "      - {type: collider3d, props: {kind: box, half-extent-x: %s, half-extent-y: %s, half-extent-z: %s}}\n",
	                        name, n[0], n[1], n[2], n[3], n[4], n[5], kind, n[6], n[7], n[8]);
	if (made_of != NULL)
		g_string_append_printf (s, "      - {type: weight3d, props: {made-of: \"%s\"}}\n", made_of);
	if (more != NULL)
		g_string_append_printf (s, "      - %s\n", more);
	return g_string_free (g_steal_pointer (&s), FALSE);
}

/* ==========================================================================
 * What it is
 * ========================================================================== */

static void
test_text (void)
{
	g_autoptr(GError)     error = NULL;
	g_autoptr(LrgMadeOf)  wall = lrg_made_of_new ("plaster 12 mm, brick", 0.24, &error);
	g_autoptr(LrgMadeOf)  crate = lrg_made_of_new ("pine 20 mm", 0.8, NULL);
	g_autoptr(LrgMadeOf)  hull = lrg_made_of_new ("mild-steel 8 mm; oak", 0.0, NULL);
	g_autoptr(LrgMadeOf)  stuff = lrg_made_of_new ("oak", 0.0, NULL);
	gdouble               thick, gap;
	static const gchar *const odd[] = { "", ",", "pine -3 mm", "pine nan", "no-such-stuff 3 mm", ";;;", "pine 1e300 m, oak 1e300 m" };
	guint                 i;

	g_assert_no_error (error);
	/* from the outside in, and out again */
	g_assert_cmpuint (lrg_made_of_get_n_layers (wall), ==, 3);
	g_assert_cmpstr (lrg_substance_get_name (lrg_made_of_get_outside (wall)), ==, "plaster");
	g_assert_cmpstr (lrg_substance_get_name (lrg_made_of_get_main (wall)), ==, "brick");
	g_assert_cmpstr (lrg_substance_get_name (lrg_made_of_get_layer (wall, 1, &thick, &gap)), ==, "brick");
	near (thick, 0.216, 1e-9);
	near (gap, 0.0, 0.0);
	near (lrg_made_of_get_area_mass (wall), 1200.0 * 0.024 + 1900.0 * 0.216, 1e-6);
	/* a box of boards with air in it */
	g_assert_cmpuint (lrg_made_of_get_n_layers (crate), ==, 2);
	lrg_made_of_get_layer (crate, 1, &thick, &gap);
	near (thick, 0.02, 1e-9);
	near (gap, 0.76, 1e-9);
	near (lrg_made_of_get_thickness (crate), 0.04, 1e-9);
	g_assert_null (lrg_made_of_get_layer (crate, 2, NULL, NULL));
	/* one list for each collider: the first is the thing */
	g_assert_cmpstr (lrg_substance_get_name (lrg_made_of_get_main (hull)), ==, "mild-steel");
	near (lrg_made_of_get_thickness (hull), 0.008, 1e-9);
	g_assert_cmpfloat (lrg_made_of_get_thickness (stuff), >, 0.0);
	/* rust takes the outside first */
	lrg_made_of_set_state (wall, NAN, NAN, 0.02);
	near (lrg_made_of_get_thickness (wall), 0.2, 1e-9);
	g_assert_cmpstr (lrg_substance_get_name (lrg_made_of_get_outside (wall)), ==, "brick");
	lrg_made_of_set_state (wall, -5.0, INFINITY, 1e30);
	g_assert_cmpfloat (lrg_made_of_get_thickness (wall), ==, 0.0);
	near (lrg_made_of_get_sound_loss (wall, 500.0), 0.0, 0.0);
	for (i = 0; i < G_N_ELEMENTS (odd); i++)
	{
		g_autoptr(GError)    wrong = NULL;
		g_autoptr(LrgMadeOf) it = lrg_made_of_new (odd[i], NAN, &wrong);

		if (it == NULL)
		{
			g_assert_nonnull (wrong);
			continue;
		}
		g_assert_true (isfinite (lrg_made_of_get_thickness (it)));
		g_assert_true (isfinite (lrg_made_of_get_sound_loss (it, 1e300)));
	}
}

static void
test_find (void)
{
	g_autofree gchar     *a = box ("Wall", 0, 1, 0, 3, 2, 0.24, "static", "plaster 12 mm, brick", NULL);
	g_autoptr(LrgWorld3D) world = NULL;
	g_autofree gchar     *nodes = g_strconcat (a, "  - name: House\n    components:\n      - {type: weight3d, props: {made-of: oak}}\n    children:\n"
	                                           "      - name: Beam\n        transform: {scale: [2, 1, 1]}\n        visual: {kind: primitive, primitive: cube, params: {size_x: 2, size_y: 0.1, size_z: 0.2}}\n"
	                                           "  - name: Nothing\n", NULL);
	g_autoptr(LrgMadeOf)  wall = NULL, beam = NULL;

	world = open_level ("", nodes);
	wall = lrg_made_of_find (thing_of (world, "Wall"));
	beam = lrg_made_of_find (thing_of (world, "Beam"));
	g_assert_cmpuint (lrg_made_of_get_n_layers (wall), ==, 3);
	near (lrg_made_of_get_thickness (wall), 0.24, 1e-6);
	/* what stands above it says it */
	g_assert_cmpstr (lrg_substance_get_name (lrg_made_of_get_main (beam)), ==, "oak");
	near (lrg_made_of_get_thickness (beam), 0.1, 1e-6);
	g_assert_null (lrg_made_of_find (thing_of (world, "Nothing")));
	/* nobody switched anything on */
	g_assert_null (lrg_made_of_find_for (thing_of (world, "Wall"), "breaking"));
	g_assert_null (lrg_made_of_find_for (NULL, "breaking"));
	lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (thing_of (world, "Wall"))), "sound", NULL);
	{
		g_autoptr(LrgMadeOf) now = lrg_made_of_find_for (thing_of (world, "Wall"), "sound");

		g_assert_nonnull (now);
		g_assert_null (lrg_made_of_find_for (thing_of (world, "Wall"), "breaking"));
		g_assert_null (lrg_made_of_find_for (thing_of (world, "Beam"), "sound"));
	}
	/* the state is that of the weight3d */
	g_object_set (lrg_entity3d_get_component (thing_of (world, "Wall"), LRG_TYPE_WEIGHT_COMPONENT), "wetness", 0.1, "temperature", 400.0, "lost", 0.001, NULL);
	{
		g_autoptr(LrgMadeOf) now = lrg_made_of_find (thing_of (world, "Wall"));
		gdouble              t, w, l;

		lrg_made_of_get_state (now, &t, &w, &l);
		near (t, 400.0, 1e-9);
		near (w, 0.1, 1e-9);
		near (l, 0.001, 1e-9);
	}
}

/* ==========================================================================
 * Sound and warmth
 * ========================================================================== */

static void
test_sound_loss (void)
{
	static const struct
	{
		const gchar *made_of;
		const gchar *what;
		gdouble      thick;
		gdouble      measured[6];
	} panels[] = {
		{ "plywood", "Plywood of 19 mm", 0.0165, { 19, 23, 27, 25, 22, 30 } },
		{ "mild-steel", "Steel of 1.5 mm", 0.00148, { 18, 22, 28, 31, 35, 41 } },
		{ "gypsum-board", "Gypsum board of 13 mm", 0.0135, { 18, 22, 26, 29, 27, 26 } },
		{ "window-glass", "Glass of 6 mm", 0.0054, { 20, 25, 26, 30, 23, 30 } },
		{ "acrylic", "Acrylic of 6 mm", 0.0060, { 16, 19, 26, 27, 30, 29 } },
		{ "brick", "Brick of 95 mm", 0.0995, { 32, 34, 40, 47, 55, 61 } }
	};
	guint i;
	guint k;

	/* sheets of the weight that was measured, 125 Hz to 4 kHz: each octave, and their mean */
	for (i = 0; i < G_N_ELEMENTS (panels); i++)
	{
		g_autoptr(LrgMadeOf) it = lrg_made_of_new (panels[i].made_of, panels[i].thick, NULL);
		gdouble              sum[2] = { 0.0, 0.0 };

		for (k = 0; k < 6; k++)
		{
			const gdouble loss = lrg_made_of_get_sound_loss (it, 125.0 * (1u << k));

			sum[0] += panels[i].measured[k] / 6.0;
			sum[1] += loss / 6.0;
			g_assert_cmpfloat (fabs (loss - panels[i].measured[k]), <, 12.0);
		}
		physics_check ("materials", physics_words ("%s, sound lost, mean of 125 Hz to 4 kHz", panels[i].what), i == 5 ? "measured, Brick Industry Association, Technical Note 5A, table 1, TL67-70" : "measured, CertainTeed, Acoustical Problem Solving, table III", "dB", sum[0], sum[1], 5.0);
	}
	{
		/* a stud wall of two boards and wool; its studs are not known here */
		g_autoptr(LrgMadeOf) one = lrg_made_of_new ("gypsum-board 12.7 mm", 0.0127, NULL);
		g_autoptr(LrgMadeOf) two = lrg_made_of_new ("gypsum-board 12.7 mm, mineral-wool", 0.1144, NULL);
		g_autoptr(LrgMadeOf) brick = lrg_made_of_new ("brick", 0.11, NULL);

		g_assert_cmpuint (lrg_made_of_get_n_layers (two), ==, 3);
		g_assert_cmpfloat (lrg_made_of_get_sound_loss (two, 1000.0), >, lrg_made_of_get_sound_loss (one, 1000.0) + 15.0);
		physics_check ("materials", "Brick of 110 mm, sound lost at 125 Hz", "Norton, plateau of brick, problem 3.11", "dB", 37.0, lrg_made_of_get_sound_loss (brick, 125.0), 3.0);
	}
}

static LrgAirMaterial *
air_of (LrgWorld3D  *world,
        const gchar *name)
{
	g_autoptr(LrgAirReport) report = lrg_air_report_new (world, NULL);
	const gfloat            lo[3] = { -6, -2, -6 };
	const gfloat            size[3] = { 12, 6, 12 };
	g_autoptr(LrgAirGrid)   grid = lrg_air_grid_new (lo, size, 0.25f);
	g_autoptr(LrgAirSnapshot) snap = NULL;
	gfloat                  at[3];
	const gfloat            way[3] = { 0, 0, -1 };
	LrgAirHit               hit;

	(void) report;
	lrg_air_grid_sync_world (grid, world);
	(void) lrg_air_grid_update (grid);
	snap = lrg_air_grid_ref_snapshot (grid);
	lrg_entity3d_get_world_position (thing_of (world, name), at);
	at[2] += 2.0f;
	g_assert_true (lrg_air_snapshot_trace (snap, at, way, 4.0f, &hit));
	return g_object_ref (lrg_air_snapshot_get_material (snap, hit.material));
}

static void
test_air (void)
{
	g_autofree gchar *said = box ("Brick wall", 0, 1, 0, 3, 2, 0.24, "static", "plaster 12 mm, brick", NULL);
	g_autofree gchar *unsaid = box ("Brick wall", 0, 1, 0, 3, 2, 0.24, "static", NULL, NULL);
	g_autofree gchar *by_hand = box ("Brick wall", 0, 1, 0, 3, 2, 0.24, "static", "plaster 12 mm, brick", "{type: air-surface3d, props: {material: curtain}}");
	static const gchar *const heads[] = { "materials: {sound: on}", "materials: {heat: on}", "", "materials: {sound: on}" };
	const gchar      *nodes[4] = { said, said, said, by_hand };
	g_autoptr(LrgWorld3D)     plain = open_level ("", unsaid);
	g_autoptr(LrgAirMaterial) before = air_of (plain, "Brick wall");
	g_autoptr(LrgMadeOf)      made = lrg_made_of_new ("plaster 12 mm, brick", 0.24, NULL);
	guint                     i;

	for (i = 0; i < 4; i++)
	{
		g_autoptr(LrgWorld3D)     world = open_level (heads[i], nodes[i]);
		g_autoptr(LrgAirMaterial) now = air_of (world, "Brick wall");
		gfloat                    heat[3], was[3];

		lrg_air_material_get_thermal (now, &heat[0], &heat[1], &heat[2]);
		lrg_air_material_get_thermal (before, &was[0], &was[1], &was[2]);
		if (i == 0)
		{
			near (lrg_air_material_get_wall_mass (now), lrg_made_of_get_area_mass (made), 0.01);
			near (-10.0 * log10 (lrg_air_material_get_transmission (now, 3)), lrg_made_of_get_sound_loss (made, 500.0), 0.01);
			near (heat[0], was[0], 0.0);
		}
		else if (i == 1)
		{
			/* two coats of plaster and the brick, one after the other */
			near (heat[0], 0.24 / (0.024 / 0.45 + 0.216 / 0.77), 1e-3);
			near (lrg_air_material_get_transmission (now, 3), lrg_air_material_get_transmission (before, 3), 0.0);
		}
		else if (i == 2)
			g_assert_true (lrg_air_material_equal (now, before));
		else
			g_assert_cmpstr (lrg_air_material_get_name (now), ==, "curtain");
	}
	{
		/* switched while the level runs */
		g_autoptr(LrgWorld3D)     world = open_level ("", said);
		g_autoptr(LrgAirMaterial) off = air_of (world, "Brick wall");
		g_autoptr(LrgAirMaterial) on = NULL;

		lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (world)), "sound", NULL);
		on = air_of (world, "Brick wall");
		g_assert_true (lrg_air_material_equal (off, before));
		g_assert_false (lrg_air_material_equal (on, before));
	}
}

/* ==========================================================================
 * Breaking
 * ========================================================================== */

static LrgDestructionMaterial *
broken_as (LrgWorld3D *world)
{
	LrgDestructibleMesh *mesh;

	run (world, 0.1);
	mesh = lrg_destructible_mesh_component_get_destructible (LRG_DESTRUCTIBLE_MESH_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Post"), LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT)));
	g_assert_nonnull (mesh);
	return lrg_destructible_mesh_get_part_material (mesh, 0);
}

static void
test_breaking (void)
{
	const gchar *plain = "{type: destructible-mesh3d, props: {chunk-count: 8, structure: frame}}";
	const gchar *wood = "{type: destructible-mesh3d, props: {chunk-count: 8, material: wood}}";
	g_autofree gchar *oak = box ("Post", 0, 1, 0, 0.3, 2, 0.3, "static", "oak", plain);
	g_autofree gchar *hollow = box ("Post", 0, 1, 0, 0.3, 2, 0.3, "static", "oak 30 mm", "{type: destructible-mesh3d, props: {chunk-count: 8}}");
	g_autofree gchar *by_hand = box ("Post", 0, 1, 0, 0.3, 2, 0.3, "static", "oak", wood);

	{
		g_autoptr(LrgWorld3D)   world = open_level ("materials: {breaking: on, weight: on}", oak);
		LrgDestructionMaterial *it = broken_as (world);

		/* a member of a structure, in a level without a line of code: strength and weight */
		g_assert_cmpstr (lrg_destruction_material_get_name (it), ==, "oak");
		near (lrg_destruction_material_get_tensile_strength (it), 105e6, 1.0);
		near (lrg_destruction_material_get_density (it), 762.0, 1e-6);
	}
	{
		g_autoptr(LrgWorld3D)   world = open_level ("materials: {breaking: on}", hollow);
		LrgDestructionMaterial *it = broken_as (world);

		LrgWeightComponent *weight = LRG_WEIGHT_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Post"), LRG_TYPE_WEIGHT_COMPONENT));

		/* a box of boards has six walls: its weight by its volume, as weight3d has it; and
		 * what bears is its section, a frame of 30 mm in a square of 300 */
		near (lrg_destruction_material_get_density (it), lrg_weight_component_get_mass (weight) / (0.3 * 2.0 * 0.3), 0.01);
		near (lrg_destruction_material_get_tensile_strength (it), 105e6 * (1.0 - 0.8 * 0.8), 1e3);
	}
	{
		g_autoptr(LrgWorld3D) world = open_level ("materials: {breaking: on}", by_hand);

		g_assert_cmpstr (lrg_destruction_material_get_name (broken_as (world)), ==, "wood");
	}
	{
		g_autoptr(LrgWorld3D) world = open_level ("", hollow);

		g_assert_cmpstr (lrg_destruction_material_get_name (broken_as (world)), ==, "concrete");
		/* switched while it stands */
		lrg_substance_parts_set_text (lrg_substance_parts_ensure (G_OBJECT (world)), "breaking", NULL);
		g_assert_cmpstr (lrg_destruction_material_get_name (broken_as (world)), ==, "oak");
	}
	{
		/* wet wood is weaker */
		g_autoptr(LrgWorld3D) world = open_level ("materials: {breaking: on}", oak);

		g_object_set (lrg_entity3d_get_component (thing_of (world, "Post"), LRG_TYPE_WEIGHT_COMPONENT), "wetness", 0.16, NULL);
		near (lrg_destruction_material_get_tensile_strength (broken_as (world)), 105e6 * 0.54, 1e3);
	}
}

static void
test_threshold (void)
{
	static const gchar *const made[] = { "window-glass", "mild-steel" };
	gboolean                  broke[4];
	guint                     i;

	for (i = 0; i < 4; i++)
	{
		g_autofree gchar *node = box ("Block", 0, 1, 0, 0.3, 0.3, 0.3, "static", made[i % 2u],
		                              i < 2 ? "{type: destructible3d, props: {chunk-count: 4}}" : "{type: destructible3d, props: {chunk-count: 4, impulse-threshold: 10}}");
		g_autoptr(LrgWorld3D) world = open_level ("materials: {breaking: {everything: 0}}", node);
		LrgDestructibleComponent *it = LRG_DESTRUCTIBLE_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Block"), LRG_TYPE_DESTRUCTIBLE_COMPONENT));
		const gfloat              at[3] = { 0, 1, 0.15f }, push[3] = { 0, 0, -400 };

		(void) lrg_destructible_component_report_impact (it, at, push);
		run (world, 0.1);
		broke[i] = lrg_destructible_component_is_broken (it);
	}
	/* 400 N s break a block of glass, not one of steel; ten that somebody said break both */
	g_assert_true (broke[0]);
	g_assert_false (broke[1]);
	g_assert_true (broke[2]);
	g_assert_true (broke[3]);
}

/* a shut room of 3 x 2.5 x 3 m, without the wall at -z when @open */
static gchar *
room (gboolean open)
{
	static const gdouble walls[6][6] = { { 0, -0.1, 0, 3.4, 0.2, 3.4 }, { 0, 2.6, 0, 3.4, 0.2, 3.4 }, { -1.6, 1.25, 0, 0.2, 2.5, 3.4 },
		                                 { 1.6, 1.25, 0, 0.2, 2.5, 3.4 }, { 0, 1.25, 1.6, 3.4, 2.5, 0.2 }, { 0, 1.25, -1.6, 3.4, 2.5, 0.2 } };
	g_autoptr(GString)   all = g_string_new (NULL);
	guint                i;

	for (i = 0; i < (open ? 5u : 6u); i++)
	{
		g_autofree gchar *name = g_strdup_printf ("Wall %u", i);
		g_autofree gchar *wall = box (name, walls[i][0], walls[i][1], walls[i][2], walls[i][3], walls[i][4], walls[i][5], "static", NULL, NULL);

		g_string_append (all, wall);
	}
	return g_string_free (g_steal_pointer (&all), FALSE);
}

static void
test_pane (void)
{
	const gchar      *pane = "{type: air-pane3d, props: {size-x: 3, size-y: 2.5, size-z: 0.01}}";
	const gchar      *hand = "{type: air-pane3d, props: {size-x: 3, size-y: 2.5, size-z: 0.01, thickness: 0.004, strength: 45}}";
	const gchar      *air = "  - name: Air\n    transform: {location: [0, -1, 0]}\n    components:\n      - {type: air-flow3d, props: {size-x: 12, size-y: 6, size-z: 12, cell: 0.125}}\n";
	g_autofree gchar *walls = room (TRUE);
	gdouble           load[4];
	guint             i;

	for (i = 0; i < 4; i++)
	{
		g_autofree gchar     *glass = box ("Pane", 0, 1.25, -1.6, 3, 2.5, 0.01, "static", i == 1 ? "tempered-glass 10 mm" : "window-glass 10 mm", i == 2 ? hand : pane);
		g_autofree gchar     *nodes = g_strconcat (air, walls, glass, NULL);
		g_autoptr(LrgWorld3D) world = open_level (i == 3 ? "" : "materials: {breaking: {everything: 0}}", nodes);

		run (world, 0.05);
		{
			/* 100 Pa more in the room than outside */
			LrgAirFlow  *flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world));
			const gfloat inside[3] = { 0.0f, 1.0f, 0.0f };
			LrgAirSample here, more;

			g_assert_true (lrg_air_flow_sample (flow, inside, &here));
			g_assert_false (here.outside);
			lrg_air_sample_init_standard (&more, 101325.0 + 100.0, 293.15, 0.5);
			g_assert_true (lrg_air_gas_fill (lrg_air_flow_get_gas (flow), here.room, &more));
			lrg_air_flow_step (flow, 0.0);
			lrg_world3d_fixed_update (world, STEP);
		}
		load[i] = lrg_air_pane_component_get_load (LRG_AIR_PANE_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Pane"), LRG_TYPE_AIR_PANE_COMPONENT)));
	}
	/* 10 mm hold (10 / 4)^2 times as much as the 4 mm that a pane is when nobody says, and
	 * tempered glass 165 / 45 times that; what is said by hand counts, and so does off */
	g_assert_cmpfloat (load[3], >, 0.0);
	near (load[3] / load[0], 6.25, 0.05);
	near (load[0] / load[1], 165.0 / 45.0, 0.02);
	near (load[2] / load[3], 1.0, 1e-3);
}

static void
test_blocks (void)
{
	g_autoptr(LrgVoxelBlockRegistry) registry = lrg_voxel_block_registry_new ();
	g_autoptr(LrgVoxelWorld)         blocks = NULL;
	g_autoptr(LrgVoxelDestructible)  it = NULL;
	g_autofree gchar                *text = NULL;
	g_autoptr(GError)                error = NULL;
	guint64                          sum;
	guint16                          oak, plain;

	g_assert_true (lrg_voxel_block_registry_load_from_data (registry, "blocks:\n  - name: plank\n    made-of: oak\n  - name: thing\n", -1, NULL, &error));
	g_assert_no_error (error);
	oak = (guint16) lrg_voxel_block_registry_lookup (registry, "plank");
	plain = (guint16) lrg_voxel_block_registry_lookup (registry, "thing");
	g_assert_cmpstr (lrg_voxel_block_registry_get_made_of (registry, oak), ==, "oak");
	g_assert_null (lrg_voxel_block_registry_get_made_of (registry, plain));
	g_assert_null (lrg_voxel_block_registry_get_made_of (registry, 60000));
	/* it is written and read again, and only where it is said does it count for the sum */
	text = lrg_voxel_block_registry_to_data (registry);
	{
		g_autoptr(LrgVoxelBlockRegistry) again = lrg_voxel_block_registry_new ();

		g_assert_true (lrg_voxel_block_registry_load_from_data (again, text, -1, NULL, &error));
		g_assert_cmpstr (lrg_voxel_block_registry_get_made_of (again, oak), ==, "oak");
		sum = lrg_voxel_block_registry_checksum (again);
		g_assert_cmpuint (sum, ==, lrg_voxel_block_registry_checksum (registry));
		lrg_voxel_block_registry_set_made_of (again, oak, NULL);
		g_assert_cmpuint (sum, !=, lrg_voxel_block_registry_checksum (again));
	}
	blocks = lrg_voxel_world_new ();
	lrg_voxel_world_set_registry (blocks, registry);
	it = lrg_voxel_destructible_new ("blocks", blocks, NULL);
	g_assert_cmpstr (lrg_destruction_material_get_name (lrg_voxel_destructible_get_block_material (it, oak)), ==, "stone");
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "breaking", LRG_SUBSTANCE_SWITCH_ON);
	g_assert_cmpstr (lrg_destruction_material_get_name (lrg_voxel_destructible_get_block_material (it, oak)), ==, "oak");
	g_assert_cmpstr (lrg_destruction_material_get_name (lrg_voxel_destructible_get_block_material (it, plain)), ==, "stone");
	{
		g_autoptr(LrgDestructionMaterial) ice = lrg_destruction_material_new_preset ("ice", NULL);

		lrg_voxel_destructible_set_block_material (it, oak, ice);
		g_assert_cmpstr (lrg_destruction_material_get_name (lrg_voxel_destructible_get_block_material (it, oak)), ==, "ice");
		lrg_voxel_destructible_set_block_material (it, oak, NULL);
	}
	lrg_substance_parts_set (lrg_substance_parts_get_default (), "breaking", LRG_SUBSTANCE_SWITCH_UNSAID);
	g_assert_cmpstr (lrg_destruction_material_get_name (lrg_voxel_destructible_get_block_material (it, oak)), ==, "stone");
}

/* ==========================================================================
 * Fire
 * ========================================================================== */

/* burns a post for @seconds; the most cells that burnt at once */
static guint
burn (LrgWorld3D *world,
      gdouble     seconds,
      gdouble    *out_hot)
{
	g_autoptr(LrgFireSystem) fire = NULL;
	const gdouble            at[3] = { 0.0, 0.2, 0.0 };
	guint                    most = 0;
	guint                    i;

	run (world, 0.1);
	fire = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	lrg_fire_system_ignite (fire, at, 0.3, 900.0);
	*out_hot = 0.0;
	for (i = 0; i < (guint) (seconds * 20.0); i++)
	{
		lrg_fire_system_step (fire, 0.05);
		lrg_destruction_world_step (lrg_world3d_get_destruction (world), 0.05f);
		run (world, STEP);
		most = MAX (most, lrg_fire_system_get_burning_count (fire));
		*out_hot = MAX (*out_hot, lrg_fire_system_sample_temperature (fire, at));
	}
	return most;
}

static void
test_fire (void)
{
	static const struct
	{
		const gchar *head;
		const gchar *made_of;
		const gchar *more;
		gdouble      wetness;
		gboolean     burns;
	} posts[] = {
		{ "materials: {heat: on}", "pine", NULL, 0.0, TRUE },                       /* no destructible at all */
		{ "materials: {heat: on}", "pine", "{type: destructible-mesh3d, props: {chunk-count: 8}}", 0.0, TRUE },
		{ "materials: {heat: on}", "pine", NULL, 0.25, FALSE },                     /* soaked */
		{ "materials: {heat: on}", "brick", NULL, 0.0, FALSE },
		{ "materials: {heat: on}", "gypsum-board 12 mm, pine", NULL, 0.0, FALSE },      /* covered */
		{ "materials: {heat: on}", "mild-steel 1 mm, pine", NULL, 0.0, TRUE },
		{ "materials: {heat: on}", "pine 18 mm", NULL, 0.0, TRUE },           /* a box of boards */
		{ "", "pine", "{type: destructible-mesh3d, props: {chunk-count: 8}}", 0.0, FALSE },     /* concrete, as ever */
		{ "", "pine", NULL, 0.0, FALSE }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (posts); i++)
	{
		g_autofree gchar     *node = box ("Post", 0, 1, 0, 0.5, 2, 0.5, "static", posts[i].made_of, posts[i].more);
		g_autoptr(LrgWorld3D) world = open_level (posts[i].head, node);
		gdouble               hot;
		guint                 most;

		if (posts[i].wetness > 0.0)
			g_object_set (lrg_entity3d_get_component (thing_of (world, "Post"), LRG_TYPE_WEIGHT_COMPONENT), "wetness", posts[i].wetness, NULL);
		most = burn (world, 20.0, &hot);
		g_test_message ("%u: %s, %s: %u cells burnt, %.0f K", i, posts[i].head, posts[i].made_of, most, hot);
		if (posts[i].burns)
			g_assert_cmpuint (most, >, 2);
		else
			g_assert_cmpuint (most, ==, 0);
	}
}

static void
test_damp (void)
{
	static const gdouble water[] = { 0.03, 0.08, 0.13 };
	g_autoptr(LrgMadeOf)      pine = lrg_made_of_new ("pine", 0.1, NULL);
	g_autoptr(LrgFireProfile) dry = lrg_made_of_make_fire_profile (pine);
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (water); i++)
	{
		g_autoptr(LrgFireProfile) wet = NULL;
		/* the 12 % that are in dry wood come on top; what puts it out is 30 % */
		const gdouble r = (0.12 + water[i]) / 0.3, d = 0.12 / 0.3;

		lrg_made_of_set_state (pine, NAN, water[i], NAN);
		wet = lrg_made_of_make_fire_profile (pine);
		physics_check ("materials", physics_words ("Pine with %.0f %% more water burns as fast, by dry", 100.0 * water[i]), "1 - 2.59 r + 5.11 r2 - 3.52 r3 (Rothermel 1972)", "",
		               (1.0 - 2.59 * r + 5.11 * r * r - 3.52 * r * r * r) / (1.0 - 2.59 * d + 5.11 * d * d - 3.52 * d * d * d), wet->burn_rate / dry->burn_rate, 1e-6);
		g_assert_cmpfloat (wet->conductivity, <, dry->conductivity);
		g_assert_cmpfloat (wet->fuel_density, <, dry->fuel_density);
	}
	lrg_made_of_set_state (pine, NAN, 0.19, NAN);
	{
		g_autoptr(LrgFireProfile) soaked = lrg_made_of_make_fire_profile (pine);

		g_assert_false (lrg_fire_profile_burns (soaked));
	}
}

/* saved in the middle of a fire, and read by a level that knows nothing of it yet */
static void
test_fire_saved (void)
{
	g_autofree gchar         *node = box ("Post", 0, 1, 0, 0.5, 2, 0.5, "static", "pine", NULL);
	g_autoptr(LrgWorld3D)     world = open_level ("materials: {heat: on}", node);
	g_autoptr(LrgFireSystem)  fire = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	g_autoptr(LrgFireSystem)  other = NULL;
	g_autoptr(LrgStateBuffer) buffer = lrg_state_buffer_new ();
	g_autoptr(LrgStateBuffer) read = NULL;
	g_autoptr(GBytes)         bytes = NULL;
	g_autoptr(GError)         error = NULL;
	const gdouble             at[3] = { 0.0, 0.2, 0.0 };
	guint                     i;

	lrg_fire_system_ignite (fire, at, 0.3, 900.0);
	for (i = 0; i < 100; i++)
		lrg_fire_system_step (fire, 0.05);
	g_assert_cmpuint (lrg_fire_system_get_burning_count (fire), >, 0);
	lrg_sim_stateful_save_state (LRG_SIM_STATEFUL (fire), buffer);
	bytes = lrg_state_buffer_to_bytes (buffer);
	read = lrg_state_buffer_new_from_bytes (bytes);
	other = lrg_fire_system_new (lrg_world3d_get_destruction (world));
	g_assert_true (lrg_sim_stateful_load_state (LRG_SIM_STATEFUL (other), read, &error));
	g_assert_no_error (error);
	for (i = 0; i < 100; i++)
	{
		lrg_fire_system_step (fire, 0.05);
		lrg_fire_system_step (other, 0.05);
	}
	g_assert_cmpuint (lrg_fire_system_get_burning_count (fire), ==, lrg_fire_system_get_burning_count (other));
	near (lrg_fire_system_sample_temperature (fire, at), lrg_fire_system_sample_temperature (other, at), 0.0);
}

/* ==========================================================================
 * Blows
 * ========================================================================== */

typedef struct
{
	gdouble peak;                /* Pa at 1 m */
	gdouble energy;              /* J */
	guint   n;
} Heard;

static void
on_sound (LrgAirSoundBus *bus,
          LrgAirPulse    *pulse,
          Heard          *heard)
{
	guint         n;
	const gfloat *samples = lrg_air_pulse_get_samples (pulse, &n);
	guint         i;

	(void) bus;
	for (i = 0; i < n; i++)
	{
		g_assert_true (isfinite (samples[i]));
		heard->peak = MAX (heard->peak, fabs (samples[i]));
		heard->energy += 4.0 * G_PI / 413.0 * samples[i] * samples[i] / LRG_AIR_PULSE_RATE;
	}
	heard->n++;
}

static gboolean bare_floor;     /* nobody says what the floor is */

static Heard
drop (const gchar *head,
      const gchar *made_of,
      gdouble      w,
      gdouble      h,
      gdouble      d,
      gdouble      from,
      const gchar *more)
{
	g_autofree gchar     *floor = box ("Floor", 0, -0.1, 0, 8, 0.2, 8, "static", bare_floor ? NULL : "concrete", "{type: air-contacts3d}");
	g_autofree gchar     *thing = box ("Thing", 0, from + 0.5 * h, 0, w, h, d, "dynamic", made_of, more);
	g_autofree gchar     *nodes = g_strconcat (floor, thing, NULL);
	g_autoptr(LrgWorld3D) world = open_level (head, nodes);
	Heard                 heard = { 0.0, 0.0, 0 };

	g_signal_connect (lrg_air_sound_bus_get (world), "sound", G_CALLBACK (on_sound), &heard);
	run (world, 1.5);
	return heard;
}

static void
test_blows (void)
{
	const gchar *on = "materials: {weight: on, impacts: on}";
	const Heard  wardrobe = drop (on, "pine 18 mm", 1.0, 1.8, 0.5, 0.3, NULL);
	const Heard  loud = drop ("materials: {weight: on, impacts: {on: on, into-boards: 0.016}}", "pine 18 mm", 1.0, 1.8, 0.5, 0.3, NULL);
	const Heard  locker = drop (on, "mild-steel 1 mm", 1.0, 1.8, 0.5, 0.3, NULL);
	const Heard  pillow = drop (on, "cotton 1 mm, wool", 0.5, 0.2, 0.5, 0.3, NULL);
	const Heard  odd[3] = { drop (on, "pine 1 mm", 0.01, 0.01, 0.01, 0.3, NULL), drop (on, "lead", 4.0, 4.0, 4.0, 0.3, NULL), drop (on, "down", 0.4, 0.4, 0.4, 0.3, NULL) };
	const gdouble mass = 448.0 * 0.018 * 2.0 * (1.8 + 0.9 + 0.5);
	const gdouble energy = mass * 9.81 * 0.3;
	guint         i;

	/* it is heard as the box of boards it is, not as a lump, and gives no more than there is */
	g_test_message ("wardrobe %.1f Pa, %.3g of %.0f J; locker %.1f Pa, %.3g J; pillow %.2f Pa", wardrobe.peak, wardrobe.energy, energy, locker.peak, locker.energy, pillow.peak);
	g_assert_cmpfloat (20.0 * log10 (wardrobe.peak / 2e-5), >, 105.0);
	g_assert_cmpfloat (20.0 * log10 (wardrobe.peak / 2e-5), <, 130.0);
	g_assert_cmpfloat (wardrobe.energy, <, 0.01 * energy);
	/* four times as much into its boards is no less than twice as much heard */
	g_assert_cmpfloat (loud.energy, >, 2.0 * wardrobe.energy);
	g_assert_cmpfloat (loud.energy, <, 5.0 * wardrobe.energy);
	g_assert_cmpfloat (20.0 * log10 (locker.peak / 2e-5), >, 100.0);
	g_assert_cmpfloat (pillow.peak, <, 0.1 * wardrobe.peak);
	for (i = 0; i < 3; i++)
		g_assert_true (isfinite (odd[i].energy));
	{
		/* said by hand, the surface of the air is what is heard */
		Heard hand, off;

		bare_floor = TRUE;
		hand = drop (on, "pine 18 mm", 0.5, 0.5, 0.5, 0.3, "{type: air-surface3d, props: {material: glass}}");
		off = drop ("materials: {weight: on}", "pine 18 mm", 0.5, 0.5, 0.5, 0.3, "{type: air-surface3d, props: {material: glass}}");

		bare_floor = FALSE;
		near (hand.peak, off.peak, 1e-9);
	}
}

/* ==========================================================================
 * Water
 * ========================================================================== */

static void
test_dries (void)
{
	const gchar *air = "  - name: Air\n    transform: {location: [0, -0.5, 0]}\n    components:\n      - {type: air-flow3d, props: {size-x: 6, size-y: 4, size-z: 6, cell: 0.25, humidity: 0.4}}\n";
	g_autoptr(GString)    nodes = g_string_new (air);
	g_autoptr(LrgWorld3D) world = NULL;
	LrgConditionComponent *towel;
	LrgAirFlow            *flow;
	LrgAirSample           sample;
	const gfloat           in[3] = { 0.5f, 1.0f, 0.5f };
	g_autofree gchar      *walls = room (FALSE);
	gdouble                before, after, was, now;

	g_string_append (nodes, walls);
	{
		g_autofree gchar *it = box ("Towel", 0, 1.2, 0, 1.0, 1.2, 0.002, "static", "cotton", NULL);

		g_string_append (nodes, it);
	}
	world = open_level ("materials: {soaking: on}", nodes->str);
	run (world, 1.0);
	/* no condition3d in the file: it has one because it says what it is made of */
	towel = LRG_CONDITION_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Towel"), LRG_TYPE_CONDITION_COMPONENT));
	g_assert_nonnull (towel);
	flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world));
	g_assert_true (lrg_air_flow_sample (flow, in, &sample));
	before = sample.content[LRG_AIR_WATER_VAPOUR] * 3.0 * 2.5 * 3.0;
	was = lrg_condition_component_happen (towel, "water", NULL, 0.0, 0.3);
	g_assert_cmpfloat (was, >, 0.2);
	run (world, 240.0);
	now = lrg_condition_get_added_mass (lrg_condition_component_get_condition (towel), 0.0);
	g_assert_true (lrg_air_flow_sample (flow, in, &sample));
	after = sample.content[LRG_AIR_WATER_VAPOUR] * 3.0 * 2.5 * 3.0;
	g_test_message ("%.1f g were in it, %.1f g are, the air has %.1f g more", 1000.0 * was, 1000.0 * now, 1000.0 * (after - before));
	g_assert_cmpfloat (was - now, >, 0.002);
	physics_check ("materials", "Water that a towel lost to a shut room in 4 minutes", "what is not in it is in the air", "g", 1000.0 * (was - now), 1000.0 * (after - before), 100.0 * (was - now));
}

/* what runs out of a towel lies on the floor and is not in the air */
static void
test_drips (void)
{
	const gchar *air = "  - name: Air\n    transform: {location: [0, -0.5, 0]}\n    components:\n      - {type: air-flow3d, props: {size-x: 6, size-y: 4, size-z: 6, cell: 0.25, humidity: 0.4}}\n"
	                   "  - name: Towel\n    transform: {location: [0, 1.9, 0]}\n    components:\n      - {type: cloth3d, props: {width: 0.6, height: 1.0, pin-edges: top}}\n"
	                   "      - {type: weight3d, props: {made-of: cotton 0.9 mm}}\n";
	g_autofree gchar      *walls = room (FALSE);
	g_autofree gchar      *nodes = g_strconcat (air, walls, NULL);
	g_autoptr(LrgWorld3D)  world = open_level ("materials: {soaking: on}", nodes);
	const gfloat           in[3] = { 0.5f, 1.0f, 0.5f }, at[3] = { 0.3f, 1.5f, 0.0f };
	LrgConditionComponent *towel;
	LrgAirFlow            *flow;
	LrgAirSample           sample;
	gdouble                before, was, now;

	run (world, 1.0);
	towel = LRG_CONDITION_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Towel"), LRG_TYPE_CONDITION_COMPONENT));
	flow = lrg_air_flow_component_get_flow (lrg_air_flow_component_find (world));
	g_assert_true (lrg_air_flow_sample (flow, in, &sample));
	before = sample.content[LRG_AIR_WATER_VAPOUR] * 3.0 * 2.5 * 3.0;
	was = lrg_condition_component_happen (towel, "water", at, 0.24, 0.5);
	run (world, 20.0);
	now = lrg_condition_get_added_mass (lrg_condition_component_get_condition (towel), 0.0);
	g_assert_true (lrg_air_flow_sample (flow, in, &sample));
	g_test_message ("%.0f g came, %.0f g are in it, %.2f g in the air", 1000.0 * was, 1000.0 * now, 1000.0 * (sample.content[LRG_AIR_WATER_VAPOUR] * 3.0 * 2.5 * 3.0 - before));
	g_assert_cmpfloat (was - now, >, 0.05);
	/* a square metre of wet cloth loses 1.6 g a minute (Rossi and others 2025); this has 0.6, and two faces */
	g_assert_cmpfloat (sample.content[LRG_AIR_WATER_VAPOUR] * 3.0 * 2.5 * 3.0 - before, <, 0.003);
}

/* ==========================================================================
 * Coming back up
 * ========================================================================== */

static void
test_bounce (void)
{
	static const struct
	{
		const gchar *ball;
		const gchar *on;
		gdouble      radius;
		gdouble      speed;
		gdouble      measured;
		gdouble      room;
		const gchar *who;
	} balls[] = {
		/* the law has no number from those without a word on it.  0.06: on brass and granite a
		 * ball that is ground rough comes back 0.05 to 0.08 less than a smooth one (Materials
		 * 13, 814, table 2), and nobody says how smooth these were */
		{ "mild-steel", "concrete", 0.0127, 4.248, 0.597, 0.06, "Bennett and Meepagala 2006, The Physics Factbook" },
		{ "window-glass", "concrete", 0.008, 4.248, 0.658, 0.10, "Bennett and Meepagala 2006, The Physics Factbook" },
		{ "hard-steel", "stainless-steel", 0.001, 1.74, 0.69, 0.06, "Sandeep and others 2019, table 2" },
		{ "hard-steel", "stainless-steel", 0.001, 2.43, 0.63, 0.06, "Sandeep and others 2019, table 2" },
		{ "hard-steel", "brass", 0.001, 1.74, 0.54, 0.12, "Sandeep and others 2019, table 2" },
		{ "window-glass", "stainless-steel", 0.001, 2.17, 0.83, 0.06, "Sandeep and others 2019, table 2" },
		{ "window-glass", "brass", 0.001, 1.74, 0.80, 0.06, "Sandeep and others 2020, Materials 13, 814, table 2" },
		{ "window-glass", "brass", 0.001, 2.43, 0.76, 0.06, "Sandeep and others 2020, Materials 13, 814, table 2" },
		{ "window-glass", "brass", 0.002, 2.43, 0.75, 0.06, "Sandeep and others 2020, Materials 13, 814, table 2" },
		{ "window-glass", "granite", 0.001, 1.93, 0.95, 0.01, "Sandeep and others 2019, the bounce of glass is from there" },
		{ "oak", "concrete", 0.0127, 4.248, 0.603, 0.01, "The Physics Factbook, the bounce of wood is from there" },
		{ "rubber", "concrete", 0.0127, 4.248, 0.828, 0.01, "The Physics Factbook, the bounce of rubber is from there" }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (balls); i++)
	{
		g_autoptr(LrgLayers) a = lrg_layers_new_from_text (balls[i].ball, NULL);
		g_autoptr(LrgLayers) b = lrg_layers_new_from_text (balls[i].on, NULL);
		LrgTouchSide         sides[2];
		LrgTouch             touch;
		gdouble              e;

		lrg_touch_side_init (&sides[0], a, 293.15, 0.0, 0.0);
		lrg_touch_side_init (&sides[1], b, 293.15, 0.0, 0.0);
		lrg_touch_init (&touch, &sides[0], &sides[1]);
		e = lrg_touch_get_restitution (&touch, balls[i].speed, sides[0].density * 4.0 / 3.0 * G_PI * pow (balls[i].radius, 3.0), balls[i].radius);
		physics_check ("materials", physics_words ("A ball of %s, %.0f mm, at %.2f m/s on %s comes back", balls[i].ball, 2000.0 * balls[i].radius, balls[i].speed, balls[i].on), balls[i].who, "",
		               balls[i].measured, e, balls[i].room);
	}
}

/* a friction or a bounce that somebody typed goes before the material's */
static void
test_typed_touch (void)
{
	g_autofree gchar     *floor = box ("Floor", 0, -0.1, 0, 20, 0.2, 20, "static", "oak", NULL);
	g_autofree gchar     *one = box ("Typed", -2, 0.1, 0, 0.4, 0.2, 0.4, "dynamic", "pine", NULL);
	g_autofree gchar     *two = box ("Plain", 0, 0.1, 0, 0.4, 0.2, 0.4, "dynamic", "pine", NULL);
	g_autofree gchar     *three = box ("Collider", 2, 0.1, 0, 0.4, 0.2, 0.4, "dynamic", "pine", NULL);
	g_autofree gchar     *four = box ("Dead", 4, 1.1, 0, 0.2, 0.2, 0.2, "dynamic", "rubber", NULL);
	g_autofree gchar     *five = box ("Lively", 6, 1.1, 0, 0.2, 0.2, 0.2, "dynamic", "rubber", NULL);
	g_autofree gchar     *nodes = g_strconcat (floor, one, two, three, four, five, NULL);
	g_autoptr(LrgWorld3D) world = open_level ("materials: {weight: on, friction: on}", nodes);
	static const gchar *const names[] = { "Typed", "Plain", "Collider", "Dead", "Lively" };
	LrgRigidBodyComponent *body[5];
	const gfloat          push[3] = { 0.0f, 0.0f, 3.0f };
	gfloat                v[3];
	gfloat                high[2] = { 0.0f, 0.0f };
	guint                 i, k;

	for (i = 0; i < 5; i++)
		body[i] = LRG_RIGID_BODY_COMPONENT (lrg_entity3d_get_component (thing_of (world, names[i]), LRG_TYPE_RIGID_BODY_COMPONENT));
	for (i = 0; i < 5; i++)
		g_object_set (body[i], "linear-damping", 0.0f, NULL);
	g_object_set (body[0], "friction", 0.05f, NULL);
	g_object_set (lrg_entity3d_get_component (thing_of (world, "Collider"), LRG_TYPE_COLLIDER_COMPONENT3D), "friction", 0.05f, NULL);
	g_object_set (body[3], "restitution", 0.0f, NULL);
	run (world, 0.1);
	for (i = 0; i < 3; i++)
		lrg_rigid_body_component_set_linear_velocity (body[i], push);
	run (world, 0.5);
	for (i = 0; i < 3; i++)
	{
		lrg_rigid_body_component_get_linear_velocity (body[i], v);
		g_test_message ("%s: %.3f m/s", names[i], v[2]);
		if (i != 1)
			near (v[2], 3.0 - 0.05 * 9.81 * 0.5, 0.03);
		else
			g_assert_cmpfloat (v[2], <, 1.7f);
	}
	/* typed while it slides */
	g_object_set (body[0], "friction", 0.0f, NULL);
	run (world, 0.05);
	lrg_rigid_body_component_get_linear_velocity (body[0], v);
	high[0] = v[2];
	run (world, 0.5);
	lrg_rigid_body_component_get_linear_velocity (body[0], v);
	near (v[2], high[0], 1e-3);
	high[0] = 0.0f;
	for (i = 0; i < 2; i++)
	{
		gfloat at[3] = { 4.0f + 2.0f * i, 1.1f, 0.0f };
		const gfloat still[3] = { 0.0f, 0.0f, 0.0f };

		lrg_entity3d_set_position (thing_of (world, names[3 + i]), at);
		lrg_rigid_body_component_set_linear_velocity (body[3 + i], still);
	}
	run (world, 0.5);
	for (i = 0; i < 40; i++)
	{
		run (world, STEP);
		for (k = 0; k < 2; k++)
		{
			gfloat at[3];

			lrg_entity3d_get_world_position (thing_of (world, names[3 + k]), at);
			high[k] = MAX (high[k], at[1]);
		}
	}
	g_test_message ("they come back to %.2f and %.2f m", high[0], high[1]);
	g_assert_cmpfloat (high[0], <, 0.13f);
	g_assert_cmpfloat (high[1], >, 0.3f);
}

/* the older descriptions by hand, in any state, also in one that is nonsense */
static void
test_fill (void)
{
	static const gdouble odd[] = { NAN, INFINITY, -INFINITY, -1.0, 0.0, 1e-300, 1e30, 293.15 };
	static const gchar *const words[] = { "pine", "mild-steel 1 mm", "plaster 12 mm, brick", "cotton", "gypsum-board 12 mm, mineral-wool 50 mm, gypsum-board 12 mm" };
	guint i, k, m, b;

	for (i = 0; i < G_N_ELEMENTS (words); i++)
		for (k = 0; k < G_N_ELEMENTS (odd); k++)
			for (m = 0; m < G_N_ELEMENTS (odd); m++)
			{
				g_autoptr(LrgMadeOf)              made = lrg_made_of_new (words[i], odd[k], NULL);
				g_autoptr(LrgMadeOf)              same = NULL;
				g_autoptr(LrgAirMaterial)         air = NULL;
				g_autoptr(LrgDestructionMaterial) solid = NULL;
				g_autoptr(LrgFireProfile)         fire = NULL;
				LrgHullMaterial                   hull;

				g_assert_nonnull (made);
				same = lrg_made_of_ref (made);
				g_assert_true (same == made);
				lrg_made_of_unref (g_steal_pointer (&same));
				lrg_made_of_set_state (made, odd[m], odd[k], odd[m]);
				air = lrg_made_of_make_air_material (made, NULL, TRUE, TRUE);
				for (b = 0; b < LRG_AIR_N_BANDS; b++)
				{
					const gfloat through = lrg_air_material_get_transmission (air, b);

					g_assert_true (through >= 0.0f && through <= 1.0f);
				}
				solid = lrg_made_of_make_destruction_material (made);
				g_assert_true (isfinite (lrg_destruction_material_get_density (solid)) && lrg_destruction_material_get_density (solid) >= 0.0);
				fire = lrg_made_of_make_fire_profile (made);
				g_assert_nonnull (fire);
				(void) lrg_made_of_fill_hull_material (made, &hull);
				g_assert_true (isfinite (lrg_made_of_get_area_mass (made)) && lrg_made_of_get_sound_loss (made, odd[m]) >= 0.0);
			}
	{
		g_autoptr(LrgMadeOf)      steel = lrg_made_of_new ("mild-steel", 0.02, NULL);
		g_autoptr(LrgAirMaterial) wall = lrg_air_material_new ("wall");
		const gfloat              bands[8] = { 0.5f, 0.25f, 0.1f, 0.0f, 2.0f, -1.0f, NAN, 1.0f };
		LrgHullMaterial           hull;
		gfloat                    law;

		g_assert_true (lrg_made_of_fill_hull_material (steel, &hull));
		g_assert_cmpfloat (hull.density, ==, 7850.0);
		law = lrg_air_material_get_transmission (wall, 1);
		lrg_air_material_set_transmission (wall, bands);
		near (lrg_air_material_get_transmission (wall, 1), 0.25, 1e-6);
		for (b = 0; b < LRG_AIR_N_BANDS; b++)
			g_assert_true (lrg_air_material_get_transmission (wall, b) >= 0.0f && lrg_air_material_get_transmission (wall, b) <= 1.0f);
		lrg_air_material_set_transmission (wall, NULL);
		g_assert_true (lrg_air_material_get_transmission (wall, 1) == law);
	}
}

/* ==========================================================================
 * Looks and steps
 * ========================================================================== */

static void
test_look (void)
{
	static const struct
	{
		const gchar *made_of;
		gdouble      wetness;
		LrgFoleyKind step;
	} floors[] = {
		{ "oak", 0.0, LRG_FOLEY_FOOTSTEP_WOOD }, { "concrete", 0.0, LRG_FOLEY_FOOTSTEP_STONE }, { "gravel", 0.0, LRG_FOLEY_FOOTSTEP_GRAVEL }, { "soil", 0.0, LRG_FOLEY_FOOTSTEP_DIRT },
		{ "soil", 5.0, LRG_FOLEY_FOOTSTEP_MUD }, { "fresh-snow", 0.0, LRG_FOLEY_FOOTSTEP_SNOW }, { "carpet", 0.0, LRG_FOLEY_FOOTSTEP_DIRT }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (floors); i++)
	{
		g_autoptr(LrgMadeOf)   it = lrg_made_of_new (floors[i].made_of, 0.1, NULL);
		g_autoptr(LrgMaterial) look = NULL;

		lrg_made_of_set_state (it, NAN, floors[i].wetness, NAN);
		g_assert_cmpint (lrg_made_of_get_footstep (it), ==, floors[i].step);
		look = lrg_made_of_make_look (it);
		g_assert_cmpfloat (lrg_material_get_metallic (look), ==, 0.0f);
	}
	{
		g_autoptr(LrgMadeOf)   steel = lrg_made_of_new ("mild-steel 1 mm", 0.4, NULL);
		g_autoptr(LrgMadeOf)   glass = lrg_made_of_new ("window-glass", 0.004, NULL);
		g_autoptr(LrgMaterial) metal = lrg_made_of_make_look (steel);
		g_autoptr(LrgMaterial) clear = lrg_made_of_make_look (glass);

		g_assert_cmpfloat (lrg_material_get_metallic (metal), ==, 1.0f);
		g_assert_cmpfloat (lrg_material_get_transmission (clear), >, 0.5f);
	}
}

/* ==========================================================================
 * A model with its pictures inside
 * ========================================================================== */

/* a box of 0.4 m in two halves, one white with a picture, one green, as a glTF file */
static gchar *
write_model (const gchar *dir)
{
	/* a PNG of one red point */
	static const gchar picture[] = "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC";
	static const guint sides[6][4] = { { 0, 1, 3, 2 }, { 5, 4, 6, 7 }, { 4, 0, 2, 6 }, { 1, 5, 7, 3 }, { 2, 3, 7, 6 }, { 4, 5, 1, 0 } };
	g_autoptr(GArray)  points = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)  uvs = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GArray)  numbers = g_array_new (FALSE, FALSE, sizeof (guint32));
	g_autoptr(GByteArray) all = g_byte_array_new ();
	g_autofree gchar  *text = NULL;
	g_autofree gchar  *data = NULL;
	gchar             *path = g_build_filename (dir, "jar.gltf", NULL);
	guint              i, k;

	for (i = 0; i < 6; i++)
	{
		const guint32 first = 4u * i, order[6] = { first, first + 1u, first + 2u, first, first + 2u, first + 3u };

		for (k = 0; k < 4; k++)
		{
			const guint  c = sides[i][k];
			const gfloat p[3] = { (c & 1u) ? 0.2f : -0.2f, (c & 2u) ? 0.2f : -0.2f, (c & 4u) ? -0.2f : 0.2f };
			const gfloat uv[2] = { k == 1 || k == 2 ? 1.0f : 0.0f, k >= 2 ? 1.0f : 0.0f };

			g_array_append_vals (points, p, 3);
			g_array_append_vals (uvs, uv, 2);
		}
		g_array_append_vals (numbers, order, 6);
	}
	g_byte_array_append (all, (const guint8 *) points->data, points->len * 4u);
	g_byte_array_append (all, (const guint8 *) uvs->data, uvs->len * 4u);
	g_byte_array_append (all, (const guint8 *) numbers->data, numbers->len * 4u);
	data = g_base64_encode (all->data, all->len);
	text = g_strdup_printf ("{\"asset\":{\"version\":\"2.0\"},\"scene\":0,\"scenes\":[{\"nodes\":[0]}],\"nodes\":[{\"name\":\"Jar\",\"mesh\":0}],"
	                        "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":1},\"indices\":2,\"material\":0},"
	                        "{\"attributes\":{\"POSITION\":0,\"TEXCOORD_0\":1},\"indices\":3,\"material\":1}]}],"
	                        "\"materials\":[{\"name\":\"Painted\",\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0},\"metallicFactor\":0.0,\"roughnessFactor\":0.25}},"
	                        "{\"name\":\"Green\",\"pbrMetallicRoughness\":{\"baseColorFactor\":[0.1,0.8,0.1,1],\"metallicFactor\":0.0,\"roughnessFactor\":0.75}}],"
	                        "\"textures\":[{\"source\":0}],\"images\":[{\"uri\":\"data:image/png;base64,%s\"}],"
	                        "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":24,\"type\":\"VEC3\",\"min\":[-0.2,-0.2,-0.2],\"max\":[0.2,0.2,0.2]},"
	                        "{\"bufferView\":1,\"componentType\":5126,\"count\":24,\"type\":\"VEC2\"},"
	                        "{\"bufferView\":2,\"componentType\":5125,\"count\":18,\"type\":\"SCALAR\"},{\"bufferView\":2,\"byteOffset\":72,\"componentType\":5125,\"count\":18,\"type\":\"SCALAR\"}],"
	                        "\"bufferViews\":[{\"buffer\":0,\"byteOffset\":0,\"byteLength\":288},{\"buffer\":0,\"byteOffset\":288,\"byteLength\":192},{\"buffer\":0,\"byteOffset\":480,\"byteLength\":144}],"
	                        "\"buffers\":[{\"byteLength\":%u,\"uri\":\"data:application/octet-stream;base64,%s\"}]}", picture, all->len, data);
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	return path;
}

static void
test_model (void)
{
	g_autofree gchar                   *dir = g_dir_make_tmp ("made-of-XXXXXX", NULL);
	g_autofree gchar                   *path = write_model (dir);
	const gboolean                      drawn = g_getenv ("DISPLAY") != NULL;
	g_autoptr(GrlWindow)                window = NULL;
	g_autoptr(LrgWorld3D)               world = lrg_world3d_new ();
	g_autoptr(LrgEntity3D)              jar = lrg_entity3d_new_with_name ("Jar");
	g_autoptr(LrgMeshRendererComponent) looks = NULL;
	g_autoptr(LrgWeightComponent)       weight = lrg_weight_component_new ("porcelain 8 mm");
	g_autoptr(LrgFailureComponent)      panel = lrg_failure_component_new (NULL);
	LrgFailureMark                      mark;
	LrgLoad                             load;
	const gfloat                        at[3] = { 0.02f, 0.01f, 0.2f }, way[3] = { 0, 0, -1 };

	if (drawn)
	{
		SetTraceLogLevel (LOG_ERROR);
		SetConfigFlags (FLAG_WINDOW_HIDDEN);
		window = grl_window_new (64, 64, "made-of");
	}
	looks = lrg_mesh_renderer_component_new_primitive (LRG_PRIMITIVE_CUBE);
	lrg_mesh_renderer_component_set_mesh_asset (looks, path);
	g_object_set (panel, "waits", TRUE, NULL);
	lrg_entity3d_add_component (jar, LRG_COMPONENT (looks));
	lrg_entity3d_add_component (jar, LRG_COMPONENT (weight));
	lrg_entity3d_add_component (jar, LRG_COMPONENT (panel));
	lrg_world3d_add_entity (world, jar);
	lrg_substance_parts_set (lrg_substance_parts_ensure (G_OBJECT (world)), "breaking", LRG_SUBSTANCE_SWITCH_ON);
	run (world, 0.1);
	g_assert_null (lrg_mesh_renderer_component_get_slot_material (looks, 0));
	lrg_load_init_projectile (&load, LRG_LOAD_NOSE_ROUND, 0.0005, 0.0045, 60.0, 1e9);
	g_assert_true (lrg_failure_component_strike (panel, &load, at, way, &mark));
	run (world, 0.5);
	{
		LrgMaterial       *painted = lrg_mesh_renderer_component_get_slot_material (looks, 0);
		LrgMaterial       *green = lrg_mesh_renderer_component_get_slot_material (looks, 1);
		const LrgMeshData *mesh = lrg_mesh_renderer_component_get_mesh_data (looks);
		gfloat             c[4];

		/* what the file said, with the picture and where it goes */
		g_assert_nonnull (mesh);
		g_assert_nonnull (painted);
		g_assert_nonnull (green);
		g_assert_cmpstr (lrg_material_get_name (painted), ==, "Painted");
		near (lrg_material_get_roughness (painted), 0.25, 1e-6);
		lrg_material_get_base_color (green, c);
		near (c[1], 0.8, 0.01);
		g_assert_nonnull (lrg_mesh_data_get_uvs (mesh, NULL));
		g_assert_cmpuint (lrg_mesh_data_get_n_material_slots (mesh), >=, 4);
		if (window != NULL && IsWindowReady ())
			g_assert_nonnull (lrg_material_get_texture (painted, LRG_MATERIAL_SLOT_ALBEDO));
	}
	g_clear_object (&world);
	g_unlink (path);
	g_rmdir (dir);
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/made-of/text", test_text);
	g_test_add_func ("/made-of/find", test_find);
	g_test_add_func ("/made-of/sound-loss", test_sound_loss);
	g_test_add_func ("/made-of/air", test_air);
	g_test_add_func ("/made-of/breaking", test_breaking);
	g_test_add_func ("/made-of/threshold", test_threshold);
	g_test_add_func ("/made-of/pane", test_pane);
	g_test_add_func ("/made-of/blocks", test_blocks);
	g_test_add_func ("/made-of/fire", test_fire);
	g_test_add_func ("/made-of/damp", test_damp);
	g_test_add_func ("/made-of/fire-saved", test_fire_saved);
	g_test_add_func ("/made-of/blows", test_blows);
	g_test_add_func ("/made-of/dries", test_dries);
	g_test_add_func ("/made-of/drips", test_drips);
	g_test_add_func ("/made-of/bounce", test_bounce);
	g_test_add_func ("/made-of/typed-touch", test_typed_touch);
	g_test_add_func ("/made-of/fill", test_fill);
	g_test_add_func ("/made-of/look", test_look);
	g_test_add_func ("/made-of/model", test_model);
	return g_test_run ();
}
