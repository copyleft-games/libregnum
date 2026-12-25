/* test-substance-use.c
 *
 * Copyright 2026 Ben Doty
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Materials beside the rest of the engine: handed to the older descriptions,
 * found beside a level, in its project and in a mod, and seen in the editor.
 */

#include <math.h>
#include <string.h>
#include <glib/gstdio.h>
#include <libregnum.h>

#include "editor-app-fixture.h"

static LrgSubstance *
get (const gchar *name)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstance      *s = lrg_substance_library_get (lrg_substance_library_get_default (), name, &error);

	g_assert_no_error (error);
	return s;
}

static gdouble
ask (LrgSubstance *s,
     const gchar  *name)
{
	return lrg_substance_get (s, lrg_substance_property_find (name));
}

static void
within (gdouble a,
        gdouble b,
        gdouble factor)
{
	g_assert_cmpfloat (a, >=, b / factor);
	g_assert_cmpfloat (a, <=, b * factor);
}

static void
test_destruction (void)
{
	g_autoptr(LrgDestructionMaterial) concrete = lrg_substance_make_destruction_material (get ("concrete"));
	g_autoptr(LrgDestructionMaterial) preset = lrg_destruction_material_new_preset ("concrete", NULL);
	g_autoptr(LrgDestructionMaterial) steel = lrg_substance_make_destruction_material (get ("mild-steel"));
	g_autoptr(LrgDestructionMaterial) glass = lrg_substance_make_destruction_material (get ("window-glass"));
	g_autofree gchar                 *text = lrg_destruction_material_to_data (concrete);
	g_autoptr(LrgDestructionMaterial) again = lrg_destruction_material_new_from_data (text, -1, NULL);

	within (lrg_destruction_material_get_density (concrete), lrg_destruction_material_get_density (preset), 1.05);
	within (lrg_destruction_material_get_tensile_strength (concrete), lrg_destruction_material_get_tensile_strength (preset), 1.5);
	within (lrg_destruction_material_get_compressive_strength (concrete), lrg_destruction_material_get_compressive_strength (preset), 1.5);
	g_assert_false (lrg_destruction_material_get_deformable (concrete));
	g_assert_true (lrg_destruction_material_get_deformable (steel));
	g_assert_cmpint (lrg_destruction_material_get_pattern (glass), ==, LRG_FRACTURE_PATTERN_RADIAL);
	g_assert_cmpfloat (lrg_destruction_material_get_toughness (glass), <, lrg_destruction_material_get_toughness (steel));
	g_assert_cmpfloat (lrg_destruction_material_get_hardness (glass), <, lrg_destruction_material_get_hardness (concrete));
	/* it can be written and read as an .rdmat */
	g_assert_nonnull (again);
	g_assert_true (lrg_destruction_material_equal (concrete, again));
}

static void
test_fire (void)
{
	g_autoptr(LrgFireProfile) oak = lrg_substance_make_fire_profile (get ("oak"));
	g_autoptr(LrgFireProfile) steel = lrg_substance_make_fire_profile (get ("mild-steel"));
	g_autoptr(LrgFireProfile) preset = lrg_fire_profile_new_preset ("wood");
	g_autoptr(GError)         error = NULL;

	g_assert_true (lrg_fire_profile_burns (oak));
	g_assert_false (lrg_fire_profile_burns (steel));
	g_assert_true (lrg_fire_profile_validate (oak, &error) && lrg_fire_profile_validate (steel, &error));
	within (oak->fuel_density, preset->fuel_density, 2.5);
	within (oak->burn_rate, preset->burn_rate, 2.0);
	g_assert_cmpfloat (steel->conductivity, >, 5.0 * 0.15);
}

static void
test_air (void)
{
	g_autoptr(LrgAirMaterial) brick = lrg_substance_make_air_material (get ("brick"), 0.125);
	g_autoptr(LrgAirMaterial) preset = lrg_air_material_new_preset ("brick");
	guint                     i;

	within (lrg_air_material_get_wall_mass (brick), lrg_air_material_get_wall_mass (preset), 1.1);
	for (i = 1; i < 7; i++)
	{
		within (lrg_air_material_get_absorption (brick, i), lrg_air_material_get_absorption (preset, i), 1.35);
		within (lrg_air_material_get_transmission (brick, i), lrg_air_material_get_transmission (preset, i), 1.2);
	}
}

static void
test_impact (void)
{
	g_assert_cmpint (lrg_substance_get_impact_material (get ("mild-steel")), ==, LRG_IMPACT_MATERIAL_METAL);
	g_assert_cmpint (lrg_substance_get_impact_material (get ("window-glass")), ==, LRG_IMPACT_MATERIAL_GLASS);
	g_assert_cmpint (lrg_substance_get_impact_material (get ("pine")), ==, LRG_IMPACT_MATERIAL_WOOD);
	g_assert_cmpint (lrg_substance_get_impact_material (get ("concrete")), ==, LRG_IMPACT_MATERIAL_CONCRETE);
}

static void
test_hull (void)
{
	LrgHullMaterial steel;
	LrgHullMaterial preset;
	LrgHullMaterial glass;

	g_assert_true (lrg_substance_fill_hull_material (get ("mild-steel"), &steel));
	g_assert_true (lrg_hull_material_init_preset (&preset, "mild-steel"));
	within (steel.modulus, preset.modulus, 1.05);
	within (steel.yield, preset.yield, 1.15);
	within (steel.ultimate, preset.ultimate, 1.2);
	within (steel.stretch, preset.stretch, 1.3);
	within (steel.toughness, preset.toughness, 1.2);
	within (steel.crack_speed, preset.crack_speed, 1.3);
	g_assert_true (lrg_substance_fill_hull_material (get ("window-glass"), &glass));
	g_assert_cmpfloat (glass.stretch, ==, 0.0);
	within (glass.crack_speed, 1500, 1.3);
	/* acrylic stretches a little and shatters all the same */
	g_assert_true (lrg_substance_fill_hull_material (get ("acrylic"), &glass));
	g_assert_cmpfloat (glass.stretch, ==, 0.0);
	within (glass.crack_speed, 500, 1.3);
	g_assert_true (lrg_substance_fill_hull_material (get ("aluminium"), &glass));
	g_assert_cmpfloat (glass.stretch, >, 0.01);
}

static void
test_body (void)
{
	g_autoptr(LrgDynamicsWorld)  world = lrg_dynamics_world_new ();
	g_autoptr(LrgSubstancePair)  pair = NULL;
	g_autoptr(LrgSubstancePair)  same = NULL;
	g_autoptr(GError)            error = NULL;
	const gfloat                 at[3] = { 0.0f, 1.0f, 0.0f };
	guint                        body = 0;
	gfloat                       friction = 0.0f;
	gfloat                       bounce = 0.0f;

	lrg_dynamics_world_add_sphere (world, LRG_DYNAMICS_BODY_DYNAMIC, 1.0f, 0.5f, at, NULL, &body, &error);
	g_assert_no_error (error);
	g_assert_true (lrg_substance_apply_to_body (get ("rubber"), world, body, 0.0, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_dynamics_world_get_body_material (world, body, &friction, &bounce, &error));
	g_assert_cmpfloat_with_epsilon (friction, ask (get ("rubber"), "friction"), 1e-6);
	g_assert_cmpfloat_with_epsilon (bounce, ask (get ("rubber"), "bounce"), 1e-6);
	pair = lrg_substance_library_get_pair (lrg_substance_library_get_default (), get ("rubber"), get ("ice"));
	same = lrg_substance_pair_ref (pair);
	g_assert_true (same == pair);
}

static void
test_liquids (void)
{
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
	LrgSubstance        *glass = get ("window-glass");
	const gdouble        water = lrg_substance_library_get_liquid_angle (library, glass, "water", NULL);

	g_assert_cmpfloat (water, ==, ask (glass, "water-angle"));
	/* oil spreads on glass, mercury does not */
	g_assert_cmpfloat (lrg_substance_library_get_liquid_angle (library, glass, "oil", NULL), <, 25.0);
	g_assert_cmpfloat (lrg_substance_library_get_liquid_angle (library, glass, "mercury", NULL), >, 90.0);
	g_assert_true (isnan (lrg_substance_library_get_liquid_angle (library, glass, "no such liquid", NULL)));
}

/* ---- where they are found ---- */

static void
write_file (const gchar *path,
            const gchar *text)
{
	g_autofree gchar *folder = g_path_get_dirname (path);

	g_mkdir_with_parents (folder, 0755);
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
}

static void
start_level (const gchar *folder)
{
	g_autoptr(LrgLevel)   level = lrg_level_new ("test");
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autoptr(GError)     error = NULL;

	lrg_level_instantiate_3d_with_base_dir (level, world, NULL, folder, &error);
	g_assert_no_error (error);
}

static void
test_found (void)
{
	LrgSubstanceLibrary      *library = lrg_substance_library_get_default ();
	g_autofree gchar         *top = g_dir_make_tmp ("lrg-substance-use-XXXXXX", NULL);
	g_autofree gchar         *manifest = g_build_filename (top, "game", "project.ryaml", NULL);
	g_autofree gchar         *of_project = g_build_filename (top, "game", "materials", "metals", "unobtainium.material.yaml", NULL);
	g_autofree gchar         *of_level = g_build_filename (top, "game", "levels", "slime.material.yaml", NULL);
	g_autofree gchar         *levels = g_build_filename (top, "game", "levels", NULL);
	g_autofree gchar         *elsewhere = g_build_filename (top, "elsewhere", NULL);
	g_autofree gchar         *mod_path = g_build_filename (top, "mod", NULL);
	g_autofree gchar         *of_mod = g_build_filename (mod_path, "data", "oak.material.yaml", NULL);
	g_autoptr(LrgModManifest) mod_manifest = lrg_mod_manifest_new ("materials-mod");
	g_autoptr(LrgMod)         mod = NULL;
	g_autoptr(GError)         error = NULL;
	LrgSubstance             *oak = get ("oak");
	const gdouble             before = ask (oak, "density");

	write_file (manifest, "name: Test\n");
	write_file (of_project, "type: material\nbased-on: mild-steel\ndensity: 50\n");
	write_file (of_level, "type: material\nclass: rubber\n");
	write_file (of_mod, "type: material\nbased-on: oak\ndensity: 1000\n");
	g_mkdir_with_parents (elsewhere, 0755);
	g_assert_null (lrg_substance_library_get (library, "slime", NULL));
	/* beside the level, and in the project it is in */
	start_level (levels);
	g_assert_nonnull (get ("slime"));
	g_assert_cmpfloat (ask (get ("unobtainium"), "density"), ==, 50.0);
	/* a mod changes what the engine brought, and goes again */
	mod = lrg_mod_new (mod_manifest, mod_path);
	g_assert_true (lrg_mod_load (mod, &error));
	g_assert_no_error (error);
	g_assert_cmpfloat (ask (oak, "density"), ==, 1000.0);
	lrg_mod_unload (mod);
	g_assert_cmpfloat (ask (oak, "density"), ==, before);
	/* the next level knows nothing of them */
	start_level (elsewhere);
	g_assert_null (lrg_substance_library_get (library, "slime", NULL));
	g_assert_null (lrg_substance_library_get (library, "unobtainium", NULL));
	efx_rm_rf (top);
}

/* ---- the editor ---- */

static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	LrgDockArea             *dock = lrg_editor_app_get_dock (f->app);
	LrgDockPanel            *panel = lrg_dock_area_get_panel (dock, LRG_EDITOR_MATERIALS_PANEL_ID);
	LrgEditorMaterialsPanel *materials;
	g_autoptr(LrgEditorMaterialsPanel) fresh = NULL;
	LrgTable                *values;
	g_autoptr(GError)        error = NULL;
	g_autofree gchar        *path = NULL;
	guint                    all;

	g_assert_nonnull (panel);
	lrg_dock_area_present_panel (dock, panel);
	efx_frames (f, 3);
	/* another one beside it, which has read nothing yet */
	fresh = lrg_editor_materials_panel_new (f->app);
	g_assert_null (lrg_editor_materials_panel_get_selected (fresh));
	materials = LRG_EDITOR_MATERIALS_PANEL (lrg_dock_panel_get_child (panel));
	values = LRG_TABLE (efx_find (f, "materials-values"));
	all = lrg_editor_materials_panel_set_search (materials, NULL);
	g_assert_cmpuint (all, >=, 12);
	g_assert_cmpuint (lrg_editor_materials_panel_set_search (materials, "steel METAL"), <, all);
	g_assert_cmpuint (lrg_editor_materials_panel_set_search (materials, "steel METAL"), >=, 2);
	g_assert_cmpuint (lrg_editor_materials_panel_set_search (materials, "no such thing"), ==, 0);
	g_assert_false (lrg_editor_materials_panel_select (materials, "no-such-thing"));
	lrg_editor_materials_panel_set_search (materials, "");
	g_assert_true (lrg_editor_materials_panel_select (materials, "oak"));
	g_assert_cmpstr (lrg_substance_get_name (lrg_editor_materials_panel_get_selected (materials)), ==, "oak");
	g_assert_cmpuint (g_list_model_get_n_items (lrg_table_get_model (values)), >, 30);
	efx_frames (f, 2);
	/* no project is open */
	g_assert_null (lrg_editor_materials_panel_make_like (materials, "my-oak", &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND);
	g_clear_error (&error);
	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Demo", &error));
	efx_frames (f, 2);
	path = lrg_editor_materials_panel_make_like (materials, "my-oak", &error);
	g_assert_no_error (error);
	g_assert_true (g_file_test (path, G_FILE_TEST_EXISTS));
	g_assert_cmpstr (lrg_substance_get_name (lrg_editor_materials_panel_get_selected (materials)), ==, "my-oak");
	efx_frames (f, 2);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add_func ("/substance-use/destruction", test_destruction);
	g_test_add_func ("/substance-use/fire", test_fire);
	g_test_add_func ("/substance-use/air", test_air);
	g_test_add_func ("/substance-use/impact", test_impact);
	g_test_add_func ("/substance-use/hull", test_hull);
	g_test_add_func ("/substance-use/body", test_body);
	g_test_add_func ("/substance-use/liquids", test_liquids);
	g_test_add_func ("/substance-use/found", test_found);
	g_test_add ("/substance-use/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	return g_test_run ();
}
