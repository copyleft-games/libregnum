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
	LrgDockPanel            *panel = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), LRG_EDITOR_MATERIALS_PANEL_ID);
	LrgEditorMaterialsPanel *materials;
	g_autoptr(LrgEditorMaterialsPanel) fresh = NULL;
	LrgTable                *values;
	g_autoptr(GError)        error = NULL;
	g_autofree gchar        *path = NULL;
	guint                    all;

	g_assert_nonnull (panel);
	g_assert_true (lrg_editor_actions_has (lrg_editor_app_get_actions (f->app), "materials.show-panel"));
	g_assert_true (lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), "materials.show-panel"));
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
	/* the file is a step like the others */
	lrg_editor_undo (lrg_editor_app_get_editor (f->app));
	g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));
	lrg_editor_redo (lrg_editor_app_get_editor (f->app));
	g_assert_true (g_file_test (path, G_FILE_TEST_EXISTS));
	efx_frames (f, 2);
	/* the parts that are on in the level, with undo */
	{
		LrgEditor         *editor = lrg_editor_app_get_editor (f->app);
		LrgSubstanceParts *parts = lrg_level_get_material_parts (lrg_editor_get_level (editor));
		LrgTextInput      *line = LRG_TEXT_INPUT (efx_find (f, "materials-parts"));

		g_assert_true (lrg_editor_materials_panel_set_level_parts (materials, "weight, decay: 10", &error));
		g_assert_no_error (error);
		g_assert_cmpint (lrg_substance_parts_get (parts, "weight"), ==, LRG_SUBSTANCE_SWITCH_ON);
		efx_frames (f, 2);
		g_assert_cmpstr (lrg_text_input_get_text (line), ==, "weight: on, decay: 10");
		/* what a load does, with settings of its own */
		g_assert_true (lrg_editor_materials_panel_set_level_parts (materials, "breaking: { factor: 2, dust: 0 }", &error));
		g_assert_no_error (error);
		g_assert_cmpint (lrg_substance_parts_get (parts, "breaking"), ==, LRG_SUBSTANCE_SWITCH_ON);
		lrg_editor_undo (editor);
		g_assert_false (lrg_editor_materials_panel_set_level_parts (materials, "weight: heavy", &error));
		g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE);
		lrg_editor_undo (editor);
		efx_frames (f, 2);
		g_assert_cmpint (lrg_substance_parts_get (parts, "weight"), ==, LRG_SUBSTANCE_SWITCH_UNSAID);
		g_assert_cmpstr (lrg_text_input_get_text (line), ==, "");
	}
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
put (const gchar *folder,
     const gchar *name,
     const gchar *text)
{
	g_autofree gchar  *path = g_build_filename (folder, name, NULL);
	g_autofree gchar  *parent = g_path_get_dirname (path);
	g_autoptr(GError)  error = NULL;

	g_mkdir_with_parents (parent, 0755);
	g_file_set_contents (path, text, -1, &error);
	g_assert_no_error (error);
}

static guint
files_of (const gchar        *project,
          LrgSubstanceSwitch  take,
          const gchar        *begin)
{
	g_autoptr(LrgPackWriter) writer = lrg_pack_writer_new ();
	g_autoptr(GError)        error = NULL;
	g_auto(GStrv)            files = NULL;
	guint                    n = 0;
	guint                    i;

	lrg_pack_writer_set_project (writer, project);
	lrg_pack_writer_set_materials (writer, take);
	lrg_pack_writer_scan (writer, &error);
	g_assert_no_error (error);
	files = lrg_pack_writer_get_files (writer);
	for (i = 0; files[i] != NULL; i++)
		n += g_str_has_prefix (files[i], begin) ? 1 : 0;
	return n;
}

/* A game that is handed out: its pack has its own materials and those of the engine,
 * and they are found in it when nothing else is there. */
static void
test_exported (void)
{
	g_autoptr(GError)               error = NULL;
	g_autofree gchar               *folder = g_dir_make_tmp ("lrg-exported-XXXXXX", &error);
	g_autofree gchar               *project = g_build_filename (folder, "game", NULL);
	g_autofree gchar               *plain = g_build_filename (folder, "plain", NULL);
	g_autofree gchar               *file = g_build_filename (folder, "pack.rres", NULL);
	g_autoptr(LrgPackWriter)        writer = lrg_pack_writer_new ();
	g_autoptr(LrgSubstanceLibrary)  library = lrg_substance_library_new ();
	LrgSubstance                   *crystal;
	LrgSubstance                   *oak;
	g_autofree gchar               *from = NULL;

	g_assert_no_error (error);
	put (plain, "project.ryaml", "project: {name: P}\n");
	put (plain, "levels/a.rlevel", "name: a\nnodes: []\n");
	/* a game without materials is packed as ever */
	g_assert_cmpuint (files_of (plain, LRG_SUBSTANCE_SWITCH_UNSAID, ""), ==, 2);
	g_assert_cmpuint (files_of (plain, LRG_SUBSTANCE_SWITCH_ON, "libregnum/materials/"), >, 120);
	/* a key of that name in a file of the game's own means something else */
	put (plain, "looks.ryaml", "looks: 3\nmaterials: [red, blue]\n");
	g_assert_cmpuint (files_of (plain, LRG_SUBSTANCE_SWITCH_UNSAID, "libregnum/materials/"), ==, 0);
	/* it may be the very first line */
	put (plain, "project.ryaml", "materials: { weight: on }\nproject: {name: P}\n");
	g_assert_cmpuint (files_of (plain, LRG_SUBSTANCE_SWITCH_UNSAID, "libregnum/materials/"), >, 120);
	put (plain, "project.ryaml", "project: {name: P}\n");
	g_assert_cmpuint (files_of (plain, LRG_SUBSTANCE_SWITCH_UNSAID, "libregnum/materials/"), ==, 0);
	put (plain, "levels/a.rlevel", "name: a\nnodes: []\nmaterials: { weight: on }\n");
	g_assert_cmpuint (files_of (plain, LRG_SUBSTANCE_SWITCH_UNSAID, "libregnum/materials/"), >, 120);
	g_assert_cmpuint (files_of (plain, LRG_SUBSTANCE_SWITCH_OFF, "libregnum/materials/"), ==, 0);

	put (project, "project.ryaml", "project: {name: P}\nmaterials: { joints: 3 }\n");
	put (project, "materials/pack-crystal.material.yaml", "type: material\nbased-on: window-glass\ndensity: 3200\npack-glow: 40 lm\n");
	put (project, "materials/pack-glass.material.yaml", "type: material\nbased-on: window-glass\npack-hum: 3 kHz\n");
	put (project, "assets/materials/deep/oak.material.yaml", "type: material\nbased-on: oak\ndensity: 900\n");
	put (project, "materials/game.material-properties.yaml", "type: material-properties\npack-hum: { unit: Hz, otherwise: 50 }\n");
	put (project, "materials/game.material-pairs.yaml", "type: material-pairs\npack-crystal on oak: { friction: 0.77 }\n");
	put (project, "notes/spruce.material.yaml", "this is no material\n");
	put (project, "materials/crystal.measured.yaml", "type: measured-curve\nsource: me\ntest: pull\nmaterial: pack-crystal\nx: \"strain, %\"\ny: \"stress, MPa\"\npoints: [ [0, 0], [0.01, 7] ]\n");
	put (project, "materials/broken.measured.yaml", "type: measured-curve\npoints: [\n");
	lrg_pack_writer_set_project (writer, project);
	lrg_pack_writer_scan (writer, &error);
	g_assert_no_error (error);
	g_assert_nonnull (strstr (lrg_pack_writer_get_log (writer), "of the engine taken along"));
	lrg_pack_writer_write_rres (writer, file, &error);
	g_assert_no_error (error);
	{
		g_autoptr(LrgAssetPack) pack = lrg_asset_pack_new (file, &error);

		g_assert_no_error (error);
		g_assert_cmpuint (lrg_substance_library_add_pack (library, pack, LRG_SUBSTANCE_PLACE_PROJECT), >, 120);
	}
	/* the pack is closed; nothing of this library is on the disk */
	crystal = lrg_substance_library_get (library, "pack-crystal", &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (ask (crystal, "density"), ==, 3200.0);
	g_assert_cmpfloat (ask (crystal, "stiffness"), ==, 70e9);
	g_assert_cmpfloat (ask (crystal, "pack-hum"), ==, 50.0);
	{
		/* curves somebody measured are for whoever makes a material: those of the engine
		 * stay at home, one's own do no harm, and the bench tests what is in the pack */
		g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
		g_autoptr(LrgSubstanceTest)  pull = lrg_substance_bench_run (bench, "pull", crystal, &error);
		g_autoptr(GPtrArray)         curves = lrg_substance_bench_find_curves (bench, "pull", crystal);
		g_auto(GStrv)                problems = lrg_substance_library_get_problems (library);
		guint                        i;

		g_assert_no_error (error);
		g_assert_cmpfloat (lrg_substance_test_get_number (pull, "stiffness"), ==, 70e9);
		g_assert_nonnull (curves);
		for (i = 0; problems[i] != NULL; i++)
			g_assert_null (strstr (problems[i], "measured"));
		g_assert_null (lrg_substance_library_get (library, "crystal", NULL));
	}
	oak = lrg_substance_library_get (library, "oak", &error);
	g_assert_no_error (error);
	g_assert_cmpfloat (ask (oak, "density"), ==, 900.0);
	g_assert_cmpfloat (ask (oak, "conductivity"), ==, 0.19);
	from = lrg_substance_get_path (oak);
	g_assert_true (g_str_has_suffix (from, "pack.rres!/assets/materials/deep/oak.material.yaml"));
	{
		g_autoptr(LrgSubstancePair) pair = lrg_substance_library_get_pair (library, crystal, oak);

		g_assert_cmpfloat (lrg_substance_pair_get_friction (pair, 0.0, NAN), ==, 0.77);
	}
	g_assert_cmpuint (lrg_substance_library_refresh (library), ==, 0);
	/* the default library has it because the game opened the pack */
	g_assert_cmpfloat (ask (get ("pack-crystal"), "density"), ==, 3200.0);
	g_assert_cmpfloat (ask (get ("oak"), "density"), ==, 900.0);
	/* and a level without a folder is of the project in the pack */
	{
		g_autoptr(LrgLevelSerializer) serializer = lrg_level_serializer_new ();
		g_autoptr(LrgLevel)           level = lrg_level_serializer_load_from_data (serializer, "name: a\nnodes: []\n", -1, &error);
		g_autoptr(LrgWorld3D)         world = lrg_world3d_new ();

		g_assert_no_error (error);
		g_assert_true (lrg_level_instantiate_3d (level, world, NULL, NULL));
		g_assert_true (lrg_substance_part_is_on (G_OBJECT (world), "joints"));
		g_assert_cmpfloat (lrg_substance_part_get_factor (NULL, "joints"), ==, 3.0);
	}
	lrg_substance_library_remove_pack (library, file);
	lrg_substance_library_remove_pack (lrg_substance_library_get_default (), file);
	g_assert_null (lrg_substance_library_get (library, "pack-crystal", NULL));
	g_assert_cmpfloat (ask (get ("oak"), "density"), ==, 762.0);
	remove_tree (folder);
}

/* ---- what does it weigh, in the editor ---- */

static void
test_weight_panel (EditorAppFixture *f,
                   gconstpointer     data)
{
	LrgDockPanel         *panel = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), LRG_EDITOR_WEIGHT_PANEL_ID);
	LrgEditorWeightPanel *weight;
	LrgEditor            *editor;
	LrgNode              *drum;
	LrgComponentDesc     *desc;
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *manifest = NULL;
	g_autofree gchar     *text = NULL;
	gsize                 i;
	guint                 warnings = 0;

	(void) data;
	g_assert_nonnull (panel);
	g_assert_true (lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), "weight.show-panel"));
	efx_frames (f, 3);
	weight = LRG_EDITOR_WEIGHT_PANEL (lrg_dock_panel_get_child (panel));
	/* no project is open */
	g_assert_false (lrg_editor_weight_panel_set_switch (weight, "weight", TRUE, LRG_SUBSTANCE_SWITCH_ON, &error));
	g_clear_error (&error);
	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Demo", &error));
	efx_frames (f, 2);
	editor = lrg_editor_app_get_editor (f->app);
	drum = lrg_node_new ("Drum");
	{
		static const gchar *const values[][3] = { { "collider3d", "kind", "cylinder" }, { "weight3d", "made-of", "mild-steel 1 mm" }, { "rigid-body3d", "body-kind", "dynamic" } };

		for (i = 0; i < G_N_ELEMENTS (values); i++)
		{
			desc = lrg_component_desc_new (values[i][0]);
			lrg_component_desc_set_string (desc, values[i][1], values[i][2]);
			if (i == 0)
			{
				lrg_component_desc_set_double (desc, "radius", 0.3);
				lrg_component_desc_set_double (desc, "half-height", 0.45);
			}
			lrg_node_add_component (drum, desc);
		}
	}
	lrg_node_add_child (lrg_level_get_root (lrg_editor_get_level (editor)), drum);
	g_assert_cmpfloat (lrg_editor_weight_panel_get_mass (weight), ==, 0.0);
	lrg_editor_select (editor, drum, FALSE);
	/* 2 pi r h + 2 pi r2 of steel, a millimetre thick */
	g_assert_cmpfloat (fabs (lrg_editor_weight_panel_get_mass (weight) - 7.85 * (2.0 * G_PI * 0.3 * 0.9 + 2.0 * G_PI * 0.09)), <, 0.1);
	g_assert_cmpuint (lrg_editor_weight_panel_get_lines (weight)->len, ==, 2);
	g_assert_nonnull (strstr (lrg_editor_weight_panel_get_advice (weight), "Weight is off for it"));
	efx_frames (f, 2);
	g_assert_cmpuint (g_list_model_get_n_items (lrg_table_get_model (LRG_TABLE (efx_find (f, "weight-lines")))), ==, 2);
	/* the level, with undo */
	g_assert_true (lrg_editor_weight_panel_set_switch (weight, "weight", FALSE, LRG_SUBSTANCE_SWITCH_ON, &error));
	efx_frames (f, 2);
	g_assert_null (strstr (lrg_editor_weight_panel_get_advice (weight), "Weight is off for it"));
	lrg_editor_undo (editor);
	efx_frames (f, 2);
	g_assert_cmpint (lrg_editor_weight_panel_get_switch (weight, "weight", FALSE), ==, LRG_SUBSTANCE_SWITCH_UNSAID);
	g_assert_nonnull (strstr (lrg_editor_weight_panel_get_advice (weight), "Weight is off for it"));
	/* the project, in its file, beside what else is there */
	g_assert_true (lrg_editor_weight_panel_set_switch (weight, "weight", TRUE, LRG_SUBSTANCE_SWITCH_ON, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_editor_weight_panel_set_switch (weight, "friction", TRUE, LRG_SUBSTANCE_SWITCH_OFF, &error));
	efx_frames (f, 2);
	manifest = g_build_filename (f->project, "project.ryaml", NULL);
	g_assert_true (g_file_get_contents (manifest, &text, NULL, NULL));
	g_assert_nonnull (strstr (text, "materials:"));
	g_assert_nonnull (strstr (text, "Demo"));
	g_assert_cmpint (lrg_editor_weight_panel_get_switch (weight, "friction", TRUE), ==, LRG_SUBSTANCE_SWITCH_OFF);
	/* a step for each, of the project's file too */
	lrg_editor_undo (editor);
	g_assert_cmpint (lrg_editor_weight_panel_get_switch (weight, "friction", TRUE), ==, LRG_SUBSTANCE_SWITCH_UNSAID);
	g_assert_cmpint (lrg_editor_weight_panel_get_switch (weight, "weight", TRUE), ==, LRG_SUBSTANCE_SWITCH_ON);
	lrg_editor_redo (editor);
	g_assert_cmpint (lrg_editor_weight_panel_get_switch (weight, "friction", TRUE), ==, LRG_SUBSTANCE_SWITCH_OFF);
	g_assert_null (strstr (lrg_editor_weight_panel_get_advice (weight), "Weight is off for it"));
	/* one that nobody knows is warned of */
	lrg_component_desc_set_string (g_ptr_array_index (lrg_node_get_components (drum), 1), "made-of", "unobtainium 1 mm");
	lrg_editor_select (editor, NULL, FALSE);
	efx_frames (f, 2);
	lrg_editor_select (editor, drum, FALSE);
	for (i = 0; i < lrg_editor_weight_panel_get_lines (weight)->len; i++)
		if (((LrgWeightLine *) g_ptr_array_index (lrg_editor_weight_panel_get_lines (weight), i))->kind == LRG_WEIGHT_LINE_WARNING)
			warnings++;
	g_assert_cmpuint (warnings, >, 0);
	/* the same from code, and a panel of one's own knows it at once */
	{
		g_autoptr(LrgProject) project = lrg_project_open (f->project, &error);
		g_autoptr(LrgProject) same = lrg_project_new (f->project, "Demo");
		LrgEditorWeightPanel *other = g_object_ref_sink (lrg_editor_weight_panel_new (f->app));
		g_autofree gchar     *says = lrg_project_get_material_parts (project, NULL);
		g_autofree gchar     *nothing = lrg_project_get_material_parts (same, NULL);
		g_autofree gchar     *now = NULL;

		g_assert_cmpstr (says, ==, "weight: on, friction: off");
		g_assert_cmpstr (nothing, ==, "");
		g_assert_true (lrg_project_set_material_parts (same, "decay: 10", &error));
		g_assert_no_error (error);
		now = lrg_project_get_material_parts (same, NULL);
		g_assert_cmpstr (now, ==, "decay: 10");
		g_assert_false (lrg_project_set_material_parts (same, "{ weight: ", &error));
		g_assert_nonnull (error);
		g_clear_error (&error);
		g_assert_cmpint (lrg_editor_weight_panel_get_switch (other, "friction", TRUE), ==, LRG_SUBSTANCE_SWITCH_OFF);
		g_object_unref (other);
	}
	for (i = 0; i < 2; i++)
		g_assert_true (lrg_editor_weight_panel_set_switch (weight, i == 0 ? "weight" : "friction", TRUE, LRG_SUBSTANCE_SWITCH_UNSAID, &error));
	g_clear_pointer (&text, g_free);
	g_assert_true (g_file_get_contents (manifest, &text, NULL, NULL));
	g_assert_null (strstr (text, "materials:"));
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
	g_test_add ("/substance-use/weight-panel", EditorAppFixture, NULL, efx_setup, test_weight_panel, efx_teardown);
	g_test_add ("/substance-use/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	g_test_add_func ("/substance-use/exported", test_exported);
	return g_test_run ();
}
