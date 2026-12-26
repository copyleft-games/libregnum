/* test-made-of-levels.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Hulls, pieces of buildings, sheets that dent and ground that is dug, each in a level
 * file that says what they are made of: of steel, and of bread, gold, ice, cardboard and
 * foam, and of layers.
 */

#include <glib/gstdio.h>
#include <libregnum.h>
#include <string.h>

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
	                        "    visual: {kind: primitive, primitive: cube, params: {size_x: %s, size_y: %s, size_z: %s}}\n    components:\n",
	                        name, n[0], n[1], n[2], n[3], n[4], n[5]);
	/* a sheet of paper is too thin for a collider */
	if (kind != NULL)
		g_string_append_printf (s, "      - {type: rigid-body3d, props: {body-kind: %s}}\n"
	                        "      - {type: collider3d, props: {kind: box, half-extent-x: %s, half-extent-y: %s, half-extent-z: %s}}\n",
	                        kind, n[6], n[7], n[8]);
	if (made_of != NULL)
		g_string_append_printf (s, "      - {type: weight3d, props: {made-of: \"%s\"}}\n", made_of);
	if (more != NULL)
		g_string_append_printf (s, "      - %s\n", more);
	return g_string_free (g_steal_pointer (&s), FALSE);
}

/* ==========================================================================
 * Hulls
 * ========================================================================== */

/* a ball of 2 m under water, with a room in it */
static gdouble
ball_holds (const gchar *head,
            const gchar *hull,
            const gchar *made_of,
            const gchar *part,
            const gchar *part_made_of)
{
	g_autoptr(GString)          s = g_string_new (NULL);
	g_autoptr(LrgWorld3D)       world = NULL;
	LrgHullPartState            state;

	g_string_append_printf (s, "  - name: Bell\n    transform: {location: [0, 0, 0]}\n    components:\n      - {type: hull3d, props: {%s}}\n", hull);
	if (made_of != NULL)
		g_string_append_printf (s, "      - {type: weight3d, props: {made-of: \"%s\"}}\n", made_of);
	g_string_append (s, "    children:\n      - name: Room\n        transform: {location: [0, 0, 0]}\n        components:\n          - {type: hull-room3d, props: {shape: sphere, size-x: 2}}\n");
	g_string_append_printf (s, "      - name: Shell\n        transform: {location: [0, 0, 0]}\n        components:\n          - {type: hull-part3d, props: {shape: sphere, size-x: 2, to: Room%s}}\n", part);
	if (part_made_of != NULL)
		g_string_append_printf (s, "          - {type: weight3d, props: {made-of: \"%s\"}}\n", part_made_of);
	world = open_level (head, s->str);
	lrg_world3d_step (world, STEP);
	g_assert_true (lrg_hull_component_prepare (LRG_HULL_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Bell"), LRG_TYPE_HULL_COMPONENT))));
	g_assert_true (lrg_hull_part_component_get_state (LRG_HULL_PART_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Shell"), LRG_TYPE_HULL_PART_COMPONENT)), &state));
	/* it goes on without a word, whatever it is */
	run (world, 0.2);
	/* what holds less than the air of its room pushes has gone at once */
	g_assert_true (isfinite (state.holds) && (state.holds > 0.0 || state.broken));
	return state.holds;
}

static void
test_hull (void)
{
	const gchar *on = "materials: {breaking: on}";
	static const struct
	{
		const gchar *made_of;
		gdouble      thick;
		const gchar *of;
	} balls[] = {
		{ "mild-steel 20 mm", 0.020, "mild-steel" }, { "gold 20 mm", 0.020, "gold" }, { "ice 60 mm", 0.060, "ice" }, { "bread 20 mm", 0.020, "bread" },
		{ "cardboard 4 mm", 0.004, "cardboard" }, { "soft-foam 50 mm", 0.050, "soft-foam" }, { "window-glass 20 mm", 0.020, "window-glass" }, { "rubber 20 mm", 0.020, "rubber" }
	};
	gdouble      holds[G_N_ELEMENTS (balls)];
	guint        i;

	for (i = 0; i < G_N_ELEMENTS (balls); i++)
	{
		LrgSubstance *of = lrg_substance_library_get (lrg_substance_library_get_default (), balls[i].of, NULL);
		const gdouble stiff = lrg_substance_get (of, lrg_substance_property_find ("stiffness")), nu = lrg_substance_get (of, lrg_substance_property_find ("poisson-ratio"));
		const gdouble pulls = MAX (lrg_substance_get (of, lrg_substance_property_find ("tensile-strength")), lrg_substance_get (of, lrg_substance_property_find ("yield-strength")));
		/* from outside no ball holds more than Zoelly's, which is perfect, 2 E (t / r)^2 / sqrt
		 * (3 (1 - nu^2)), and from inside no more than its skin, 2 s t / r */
		const gdouble most = MAX (2.0 * stiff * pow (balls[i].thick / 1.0, 2.0) / sqrt (3.0 * (1.0 - nu * nu)), 2.0 * pulls * balls[i].thick / 1.0);

		holds[i] = ball_holds (on, "", balls[i].made_of, "", NULL);
		g_test_message ("%-20s holds %.4g kPa, at most %.4g", balls[i].made_of, 1e-3 * holds[i], 1e-3 * most);
		g_assert_cmpfloat (holds[i], <, 1.05 * most);
	}
	/* steel, glass and gold as thick; ice of 6 cm; bread, foam and card are no hull */
	g_assert_cmpfloat (holds[0], >, 1.5 * holds[1]);
	g_assert_cmpfloat (holds[1], >, 50.0 * holds[3]);
	g_assert_cmpfloat (holds[2], >, 50.0 * holds[3]);
	g_assert_cmpfloat (holds[5], <, 1e4);
	/* layers: the one that bears counts, with the thickness of the wall */
	{
		const gdouble bare = ball_holds (on, "", "mild-steel 20 mm", "", NULL);
		const gdouble lined = ball_holds (on, "", "mild-steel 20 mm, soft-foam 50 mm", "", NULL);

		g_test_message ("steel %.4g kPa, lined with 50 mm of foam %.4g", 1e-3 * bare, 1e-3 * lined);
		near (lined / bare, 1.0, 0.02);
	}
	{
		/* nobody said it: steel of the hull's own thickness; said by hand: that; off: as ever */
		const gdouble plain = ball_holds ("", "", NULL, "", NULL);

		near (ball_holds ("", "", "bread 20 mm", "", NULL), plain, 0.0);
		near (ball_holds (on, "", NULL, "", NULL), plain, 0.0);
		near (ball_holds (on, "material: mild-steel, thickness: 0.02", "bread 5 mm", "", NULL), ball_holds ("", "material: mild-steel, thickness: 0.02", NULL, "", NULL), 0.0);
		near (ball_holds (on, "", "bread 5 mm", ", material: mild-steel, thickness: 0.02", NULL), ball_holds ("", "", NULL, ", material: mild-steel, thickness: 0.02", NULL), 0.0);
		/* a part says it itself, and is asked first */
		near (ball_holds (on, "", "bread 5 mm", "", "mild-steel 20 mm"), holds[0], 1e-6 * holds[0]);
		/* a word nobody knows is no hull of nothing */
		near (ball_holds (on, "", "unobtainium 20 mm", "", NULL), plain, 0.0);
	}
}

/* ==========================================================================
 * Sheets that dent
 * ========================================================================== */

/* how deep a blow of @energy goes into a panel of 1 x 1 m, m */
static gdouble
dent (const gchar *head,
      const gchar *made_of,
      gdouble      thick,
      const gchar *more,
      gdouble      energy,
      const gchar *called)
{
	g_autofree gchar         *props = g_strdup_printf ("{type: deformable3d, props: {subdivisions: 12%s}}", more);
	g_autofree gchar         *panel = box ("Panel", 0, 1, 0, 1, 1, thick, "static", made_of, props);
	g_autoptr(LrgWorld3D)     world = open_level (head, panel);
	const gdouble             at[3] = { 0.0, 1.0, 0.5 * thick }, way[3] = { 0.0, 0.0, -1.0 };
	g_autoptr(LrgDamageEvent) ram = lrg_damage_event_new_impact (at, way, energy, 10.0, 0.2);
	LrgDeformableMesh        *mesh;

	run (world, 0.05);
	mesh = lrg_deformable_component_get_deformable (LRG_DEFORMABLE_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Panel"), LRG_TYPE_DEFORMABLE_COMPONENT)));
	g_assert_nonnull (mesh);
	g_assert_cmpstr (lrg_destruction_material_get_name (lrg_destructible_get_material (LRG_DESTRUCTIBLE (mesh))), ==, called);
	lrg_destruction_world_apply_damage (lrg_world3d_get_destruction (world), ram, NULL);
	run (world, 0.05);
	g_assert_true (isfinite (lrg_deformable_mesh_get_max_displacement (mesh)));
	return lrg_deformable_mesh_get_max_displacement (mesh);
}

static void
test_dent (void)
{
	const gchar  *on = "materials: {breaking: {on: on, everything: 0}}";
	const gdouble steel = dent (on, "mild-steel", 0.01, "", 2000.0, "mild-steel");
	const gdouble gold = dent (on, "gold", 0.01, "", 2000.0, "gold");
	const gdouble hard = dent (on, "hard-steel", 0.01, "", 2000.0, "hard-steel");
	const gdouble bread = dent (on, "bread", 0.01, "", 2000.0, "bread");
	const gdouble foam = dent (on, "soft-foam", 0.05, "", 2000.0, "soft-foam");
	const gdouble card = dent (on, "cardboard 2 mm", 0.05, "", 2000.0, "cardboard");
	const gdouble ice = dent (on, "ice", 0.05, "", 2000.0, "ice");
	const gdouble faced = dent (on, "mild-steel 1 mm, soft-foam", 0.05, "", 2000.0, "mild-steel");

	g_test_message ("2 kJ dent: hard steel %.4f m, steel %.4f, gold %.4f, bread %.4f, foam %.4f, card %.4f, ice %.4f, steel on foam %.4f", hard, steel, gold, bread, foam, card, ice, faced);
	/* what yields sooner dents deeper */
	g_assert_cmpfloat (hard, <=, steel);
	g_assert_cmpfloat (steel, <, gold);
	/* no dent is deeper than the panel is half wide */
	g_assert_cmpfloat (MAX (foam, bread), <, 0.5);
	/* a millimetre of steel on foam is no plate of 5 cm */
	g_assert_cmpfloat (faced, >, dent (on, "mild-steel", 0.05, "", 2000.0, "mild-steel"));
	/* by hand, and off */
	near (dent (on, "gold", 0.01, ", material: metal", 2000.0, "metal"), dent ("", NULL, 0.01, ", material: metal", 2000.0, "metal"), 0.0);
	near (dent ("", "gold", 0.01, "", 2000.0, "metal"), dent ("", NULL, 0.01, "", 2000.0, "metal"), 0.0);
}

/* ==========================================================================
 * Ground
 * ========================================================================== */

/* how deep three hundred kilojoules dig, m */
static gdouble
crater (const gchar *head,
        const gchar *made_of,
        const gchar *more,
        const gchar *called)
{
	g_autofree gchar          *dir = g_dir_make_tmp ("ground-XXXXXX", NULL);
	g_autofree gchar          *file = g_build_filename (dir, "flat.rterrain", NULL);
	g_autoptr(LrgTerrainAsset) flat = lrg_terrain_asset_new (16, 16.0f, 2, 2);
	g_autoptr(GString)         s = g_string_new (NULL);
	g_autoptr(LrgWorld3D)      world = NULL;
	g_autoptr(GError)          error = NULL;
	const gdouble              at[3] = { 0.0, 0.5, 0.0 };
	g_autoptr(LrgDamageEvent)  blast = lrg_damage_event_new_explosion (at, 3.0, 3.0e5);
	LrgDestructibleHeightfield *ground;
	gdouble                    deep = 0.0;
	gint                       x, z;

	(void) lrg_terrain_asset_save_to_file (flat, file, &error);
	g_assert_no_error (error);
	g_string_append_printf (s, "  - name: Ground\n    transform: {location: [-16, 0, -16]}\n    components:\n      - {type: terrain3d, props: {asset-path: \"%s\"}}\n"
	                        "      - {type: destructible-terrain3d, props: {crater-scale: 1.0, max-depth: 8.0%s}}\n", file, more);
	if (made_of != NULL)
		g_string_append_printf (s, "      - {type: weight3d, props: {made-of: \"%s\"}}\n", made_of);
	world = open_level (head, s->str);
	run (world, 0.05);
	g_unlink (file);
	g_rmdir (dir);
	ground = lrg_destructible_terrain_component_get_heightfield (LRG_DESTRUCTIBLE_TERRAIN_COMPONENT (lrg_entity3d_get_component (thing_of (world, "Ground"), LRG_TYPE_DESTRUCTIBLE_TERRAIN_COMPONENT)));
	g_assert_nonnull (ground);
	g_assert_cmpstr (lrg_destruction_material_get_name (lrg_destructible_get_material (LRG_DESTRUCTIBLE (ground))), ==, called);
	lrg_destruction_world_apply_damage (lrg_world3d_get_destruction (world), blast, NULL);
	run (world, 0.05);
	for (z = 0; z <= 32; z++)
		for (x = 0; x <= 32; x++)
			deep = MAX (deep, -lrg_terrain_asset_get_height (lrg_destructible_heightfield_get_asset (ground), x, z));
	g_assert_true (isfinite (deep));
	return deep;
}

static void
test_ground (void)
{
	const gchar  *on = "materials: {breaking: {on: on, everything: 0}}";
	const gdouble soil = crater (on, "soil", "", "soil");
	const gdouble granite = crater (on, "granite", "", "granite");
	const gdouble ice = crater (on, "ice", "", "ice");
	const gdouble gold = crater (on, "gold", "", "gold");
	const gdouble bread = crater (on, "bread", "", "bread");
	const gdouble foam = crater (on, "soft-foam", "", "soft-foam");
	const gdouble road = crater (on, "asphalt 100 mm, gravel", "", "asphalt");

	g_test_message ("300 kJ dig: soil %.3f m, granite %.3f, ice %.3f, gold %.3f, bread %.3f, foam %.3f, asphalt on gravel %.3f", soil, granite, ice, gold, bread, foam, road);
	g_assert_cmpfloat (soil, >, granite);
	g_assert_cmpfloat (ice, >, granite);
	g_assert_cmpfloat (bread, >, granite);
	g_assert_cmpfloat (soil, >, gold);
	/* what is loose has to be thrown out: some of a metre, as of the preset, not a mine */
	{
		const gdouble dirt = crater ("", NULL, "", "dirt");

		g_test_message ("the preset dirt %.3f m", dirt);
		g_assert_cmpfloat (soil, <, 3.0 * dirt);
		g_assert_cmpfloat (soil, >, 0.5 * dirt);
	}
	near (crater (on, "granite", ", material: dirt", "dirt"), crater ("", NULL, "", "dirt"), 0.0);
	near (crater ("", "granite", "", "dirt"), crater ("", NULL, "", "dirt"), 0.0);
}

/* ==========================================================================
 * Buildings
 * ========================================================================== */

/* a floor with a wall of @made_of on it, in a level; what the wall broke as */
static gchar *
build (const gchar  *head,
       const gchar  *made_of,
       gdouble       thick,
       gdouble      *out_density,
       gdouble      *out_bears,
       GError      **error)
{
	g_autofree gchar                 *ground = box ("Ground", 0, -0.5, 0, 40, 1, 40, "static", NULL, NULL);
	g_autoptr(LrgWorld3D)             world = open_level (head, ground);
	LrgDestructionWorld              *things = lrg_world3d_get_destruction (world);
	g_autoptr(LrgBuildingDestruction) base = lrg_building_destruction_new (things, "base");
	g_autoptr(LrgBuildGrid)           grid = lrg_build_grid_new (8, 8, 32.0);
	g_autoptr(LrgBuildingDef)         def = lrg_building_def_new ("wall");
	g_autoptr(LrgBuildingPiece)       piece = lrg_building_piece_new (LRG_BUILDING_PIECE_WALL);
	g_autoptr(LrgBuildingInstance)    wall = NULL;
	LrgDestructibleStructure         *structure;
	LrgDestructibleMesh              *mesh;
	LrgDestructionMaterial           *material;
	guint                             part, i;

	piece->height = 2.4;
	piece->thickness = thick;
	piece->chunks = 4;
	lrg_building_piece_set_material (piece, made_of);
	lrg_building_def_set_size (def, 3, 1);
	if (!lrg_building_destruction_set_piece (base, "wall", piece, error))
		return NULL;
	g_assert_true (lrg_building_destruction_add_grid (base, grid, 0, NULL));
	lrg_building_destruction_add_def (base, def);
	wall = lrg_building_instance_new (def, 0, 0);
	g_assert_true (lrg_build_grid_place_building (grid, wall));
	for (i = 0; i < 10; i++)
	{
		lrg_world3d_step (world, STEP);
		lrg_building_destruction_step (base);
	}
	structure = lrg_building_destruction_get_structure (base);
	mesh = lrg_destructible_structure_get_mesh (structure);
	part = lrg_destructible_structure_get_member_part (structure, lrg_building_destruction_get_member_name (base, wall));
	material = lrg_destructible_mesh_get_part_material (mesh, part);
	g_assert_nonnull (material);
	*out_density = lrg_destruction_material_get_density (material);
	*out_bears = lrg_destruction_material_get_compressive_strength (material);
	return g_strdup (lrg_destruction_material_get_name (material));
}

static void
test_building (void)
{
	const gchar *on = "materials: {breaking: on}";
	static const struct
	{
		const gchar *made_of;
		gdouble      thick;
		const gchar *called;
	} walls[] = {
		{ "oak", 0.1, "oak" }, { "gold", 0.1, "gold" }, { "ice", 0.3, "ice" }, { "bread", 0.2, "bread" }, { "soft-foam", 0.2, "soft-foam" },
		{ "cardboard 4 mm", 0.1, "cardboard" }, { "plaster 12 mm, brick", 0.24, "brick" }, { "gypsum-board 12 mm, mineral-wool", 0.1, "gypsum-board" }
	};
	gdouble      density[G_N_ELEMENTS (walls)], bears[G_N_ELEMENTS (walls)], d, b;
	guint        i;

	for (i = 0; i < G_N_ELEMENTS (walls); i++)
	{
		g_autoptr(GError)    error = NULL;
		g_autofree gchar    *called = build (on, walls[i].made_of, walls[i].thick, &density[i], &bears[i], &error);
		g_autoptr(LrgLayers) layers = lrg_layers_new_from_text (walls[i].made_of, NULL);

		g_assert_no_error (error);
		g_test_message ("%-34s %7.0f kg/m3, bears %.3g MPa", walls[i].made_of, density[i], 1e-6 * bears[i]);
		g_assert_cmpstr (called, ==, walls[i].called);
	}
	/* solid ones weigh what they are */
	near (density[0], 762.0, 1.0);
	near (density[1], 19300.0, 100.0);
	/* two sheets of 4 mm in 100 mm; its brick between two coats of plaster */
	near (density[5], 161.0 * 0.08, 1.0);
	near (density[6], (0.024 * 1200.0 + 0.216 * 1900.0) / 0.24, 1.0);
	g_assert_cmpfloat (bears[3], <, 0.01 * bears[0]);
	g_assert_cmpfloat (bears[4], <, 0.01 * bears[0]);
	{
		/* off: an unknown preset, as ever; and a preset is a preset, on or off */
		g_autoptr(GError) error = NULL;
		g_autofree gchar *off = build ("", "oak", 0.1, &d, &b, &error);
		g_autofree gchar *wood = NULL;

		g_assert_null (off);
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
		wood = build (on, "wood", 0.1, &d, &b, NULL);
		g_assert_cmpstr (wood, ==, "wood");
		near (d, 600.0, 1e-9);
	}
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *none = build (on, "unobtainium 3 mm", 0.1, &d, &b, &error);

		g_assert_null (none);
		g_assert_error (error, LRG_DESTRUCTION_ERROR, LRG_DESTRUCTION_ERROR_NOT_FOUND);
	}
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	g_test_add_func ("/made-of-levels/hull", test_hull);
	g_test_add_func ("/made-of-levels/dent", test_dent);
	g_test_add_func ("/made-of-levels/ground", test_ground);
	g_test_add_func ("/made-of-levels/building", test_building);
	return g_test_run ();
}
