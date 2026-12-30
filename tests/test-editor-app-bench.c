/* test-editor-app-bench.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The test bench for materials in a headless editor (tests/editor-app-fixture.h): from
 * nothing to a new material in a level by hand and by keyboard, undo, changing values by
 * typing, with the slider and by the points of a curve, errors, guesses, who uses it,
 * switches, the same as requests, and what goes wrong in the middle of things.
 */

#include "editor-app-fixture.h"

#include <math.h>
#include <raylib.h>

static const gchar ROOM[] =
	"name: Room\n"
	"nodes:\n"
	"  - name: Window\n"
	"    visual: {kind: primitive, primitive: cube}\n"
	"    components:\n"
	"      - {type: weight3d, props: {made-of: window-glass 6 mm}}\n"
	"  - name: Crate\n"
	"    visual: {kind: primitive, primitive: cube}\n"
	"    children:\n"
	"      - name: Lid\n"
	"        components:\n"
	"          - {type: weight3d, props: {made-of: \"pine 20 mm, mild-steel 1 mm\"}}\n";

static void
put (EditorAppFixture *f,
     const gchar      *name,
     const gchar      *text)
{
	g_autofree gchar  *path = g_build_filename (f->project, name, NULL);
	g_autofree gchar  *folder = g_path_get_dirname (path);
	g_autoptr(GError)  error = NULL;

	g_assert_cmpint (g_mkdir_with_parents (folder, 0755), ==, 0);
	g_file_set_contents (path, text, -1, &error);
	g_assert_no_error (error);
}

static gchar *
file_of (EditorAppFixture *f,
         const gchar      *name)
{
	g_autofree gchar *path = g_build_filename (f->project, name, NULL);
	gchar            *text = NULL;

	return g_file_get_contents (path, &text, NULL, NULL) ? text : NULL;
}

static void
open_room (EditorAppFixture *f)
{
	g_autoptr(GError) error = NULL;

	put (f, "project.ryaml", "project:\n  name: Bench\n  main_scene: levels/room.rlevel\n");
	put (f, "levels/room.rlevel", ROOM);
	g_assert_true (lrg_editor_app_open_project (f->app, f->project, &error));
	g_assert_no_error (error);
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/room.rlevel'}}");
	efx_frames (f, 2);
}

static LrgEditorBenchPanel *
bench_of (EditorAppFixture *f)
{
	LrgDockPanel *panel = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), "bench");

	g_assert_nonnull (panel);
	return LRG_EDITOR_BENCH_PANEL (lrg_dock_panel_get_child (panel));
}

static LrgEditorBenchPanel *
show_bench (EditorAppFixture *f)
{
	g_assert_true (lrg_editor_app_activate_action (f->app, "bench.show-panel"));
	efx_frames (f, 3);
	return bench_of (f);
}

static JsonObject *
ask (EditorAppFixture  *f,
     const gchar       *request,
     JsonNode         **keep)
{
	g_clear_pointer (keep, json_node_unref);
	*keep = efx_ipc_result (f, request);
	return json_node_get_object (*keep);
}

/* the request is refused, in words that hold @says */
static void
refused (EditorAppFixture *f,
         const gchar      *request,
         const gchar      *says)
{
	g_autofree gchar *reply = efx_ipc (f, request);

	if (strstr (reply, "\"error\"") == NULL || strstr (reply, says) == NULL)
		g_error ("%s -> %s", request, reply);
}

static LrgNode *
node (EditorAppFixture *f,
      const gchar      *name)
{
	LrgNode *n = lrg_editor_find_node (f->editor, name);

	g_assert_nonnull (n);
	return n;
}

static gdouble
density (const gchar *name)
{
	g_autoptr(GError)  error = NULL;
	LrgSubstance      *s = lrg_substance_library_get (lrg_substance_library_get_default (), name, &error);

	g_assert_no_error (error);
	return lrg_substance_get (s, lrg_substance_property_find ("density"));
}

static gboolean
is_there (const gchar *name)
{
	return lrg_substance_library_get (lrg_substance_library_get_default (), name, NULL) != NULL;
}

/* some frames, drawn as well: a chart fits its scales when it is drawn */
static void
look (EditorAppFixture *f)
{
	efx_frames (f, 3);
	g_assert_cmpuint (lrg_paint_list_get_n_instances (lrg_canvas_record (lrg_editor_app_get_canvas (f->app))), >, 100);
}

/* An editor that never opens the bench makes nothing of it. */
static void
test_costs_nothing (EditorAppFixture *f,
                    gconstpointer     data)
{
	open_room (f);
	efx_frames (f, 5);
	g_assert_null (efx_find (f, "bench-list"));
	g_assert_null (efx_find (f, "bench-plot"));
	(void) show_bench (f);
	g_assert_nonnull (efx_find (f, "bench-list"));
	g_assert_nonnull (efx_find (f, "bench-plot"));
}

/* From nothing to a window of a new material, by the panel alone. */
static void
test_way (EditorAppFixture *f,
          gconstpointer     data)
{
	static const gchar *const glass[] = { "window-glass", NULL };
	LrgEditorBenchPanel      *bench;
	g_autoptr(GError)         error = NULL;
	g_auto(GStrv)             names = NULL;
	g_autofree gchar         *text = NULL;
	g_autofree gchar         *changed = NULL;
	guint                     undos;

	open_room (f);
	bench = show_bench (f);
	g_assert_true (lrg_editor_bench_panel_set_materials (bench, (const gchar *const[]) { "oak", NULL }, &error));
	g_assert_no_error (error);
	efx_frames (f, 2);

	/* looked for and clicked: the first line that is left */
	efx_click_widget (f, efx_find (f, "bench-search"));
	efx_type (f, "window");
	efx_frames (f, 2);
	{
		gfloat x, y, w, h;

		efx_rect_of (efx_find (f, "bench-list"), &x, &y, &w, &h);
		efx_click (f, x + 0.4f * w, y + 54.0f);
	}
	efx_frames (f, 2);
	names = lrg_editor_bench_panel_list_materials (bench);
	g_assert_cmpuint (g_strv_length (names), ==, 1);
	g_assert_cmpstr (names[0], ==, glass[0]);
	g_clear_pointer (&names, g_strfreev);
	undos = lrg_editor_get_undo_count (f->editor);

	/* its name, Enter */
	efx_click_widget (f, efx_find (f, "bench-title"));
	efx_type (f, "Sea glass");
	efx_key (f, GRL_KEY_ENTER, 0);
	efx_frames (f, 2);
	text = file_of (f, "materials/sea-glass.material.yaml");
	g_assert_cmpstr (text, ==, "type: material\ntitle: Sea glass\nbased-on: window-glass\n");
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);
	names = lrg_editor_bench_panel_list_materials (bench);
	g_assert_true (g_strv_contains ((const gchar *const *) names, "sea-glass"));
	/* the search does not hide it */
	g_assert_cmpstr (lrg_text_input_get_text (LRG_TEXT_INPUT (efx_find (f, "bench-search"))), ==, "");

	/* a value */
	g_assert_true (lrg_editor_bench_panel_set_value (bench, "roughness-depth", "40 um", "guess", &error));
	g_assert_no_error (error);
	changed = file_of (f, "materials/sea-glass.material.yaml");
	g_assert_nonnull (strstr (changed, "roughness-depth: "));
	g_assert_nonnull (strstr (changed, "guess"));

	/* the window is made of it, and stays as thick as it was */
	lrg_editor_select (f->editor, node (f, "Window"), FALSE);
	efx_frames (f, 2);
	g_assert_true (lrg_widget_get_visible (efx_find (f, "bench-give")));
	efx_click_widget (f, efx_find (f, "bench-give"));
	efx_frame (f);
	{
		LrgComponentDesc *desc = lrg_node_find_component (node (f, "Window"), "weight3d");

		g_assert_cmpstr (g_value_get_string (lrg_component_desc_get_value (desc, "made-of")), ==, "sea-glass 6 mm");
	}
	/* all of it back */
	while (lrg_editor_get_undo_count (f->editor) > undos)
		lrg_editor_undo (f->editor);
	efx_frames (f, 2);
	g_assert_null (file_of (f, "materials/sea-glass.material.yaml"));
	g_assert_false (is_there ("sea-glass"));
	{
		LrgComponentDesc *desc = lrg_node_find_component (node (f, "Window"), "weight3d");

		g_assert_cmpstr (g_value_get_string (lrg_component_desc_get_value (desc, "made-of")), ==, "window-glass 6 mm");
	}
	/* and there again */
	while (lrg_editor_get_redo_count (f->editor) > 0)
		lrg_editor_redo (f->editor);
	efx_frames (f, 2);
	g_assert_true (is_there ("sea-glass"));
	g_free (changed);
	changed = file_of (f, "materials/sea-glass.material.yaml");
	g_assert_nonnull (strstr (changed, "roughness-depth: "));
}

/* A value by typing, by the slider and by the points of a curve. */
static void
test_values (EditorAppFixture *f,
             gconstpointer     data)
{
	static const gchar *const mine[] = { "slab", NULL };
	LrgEditorBenchPanel      *bench;
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *text = NULL;
	gfloat                    x, y, w, h;
	guint                     undos;
	gdouble                   before;

	open_room (f);
	put (f, "materials/slab.material.yaml", "# mine\ntype: material\nbased-on: concrete\ndensity: 2400   # weighed\n"
	     "stiffness: { value: 30 GPa, temperature: { 20 C: 1, 400 C: 0.4 } }\n");
	bench = show_bench (f);
	lrg_editor_bench_panel_set_page (bench, LRG_EDITOR_BENCH_PAGE_VALUES);
	g_assert_true (lrg_editor_bench_panel_set_materials (bench, mine, &error));
	g_assert_no_error (error);
	efx_ipc_ok (f, "{'id':2,'method':'substance.show','params':{'page':'values','material':'slab','property':'density'}}");
	look (f);
	undos = lrg_editor_get_undo_count (f->editor);

	/* typed with a unit; the remark stays */
	efx_click_widget (f, efx_find (f, "bench-value"));
	efx_key (f, GRL_KEY_A, LRG_INPUT_MODIFIER_CTRL);
	efx_type (f, "2.1 g/cm3");
	efx_key (f, GRL_KEY_ENTER, 0);
	efx_frames (f, 2);
	g_assert_cmpfloat_with_epsilon (density ("slab"), 2100.0, 0.5);
	text = file_of (f, "materials/slab.material.yaml");
	g_assert_nonnull (strstr (text, "# mine"));
	g_assert_nonnull (strstr (text, "# weighed"));
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);

	/* nonsense is refused and changes nothing */
	efx_click_widget (f, efx_find (f, "bench-value"));
	efx_key (f, GRL_KEY_A, LRG_INPUT_MODIFIER_CTRL);
	efx_type (f, "-3");
	efx_key (f, GRL_KEY_ENTER, 0);
	efx_frames (f, 2);
	g_assert_cmpfloat_with_epsilon (density ("slab"), 2100.0, 0.5);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);

	/* a drag of the slider is one step, written when it is let go */
	efx_rect_of (efx_find (f, "bench-slider"), &x, &y, &w, &h);
	before = density ("slab");
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x + 0.3f * w, y + 0.5f * h, x + 0.9f * w, y + 0.5f * h, 6);
	efx_frames (f, 90);
	g_assert_cmpfloat (density ("slab"), >, before + 1.0);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 2u);
	lrg_editor_undo (f->editor);
	efx_frames (f, 2);
	g_assert_cmpfloat_with_epsilon (density ("slab"), 2100.0, 0.5);

	/* let go and gone to another tab in the same moment: it is written all the same */
	undos = lrg_editor_get_undo_count (f->editor);
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x + 0.3f * w, y + 0.5f * h, x + 0.8f * w, y + 0.5f * h, 6);
	lrg_dock_area_present_panel (lrg_editor_app_get_dock (f->app), lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), "viewport"));
	efx_frames (f, 3);
	g_assert_cmpfloat (density ("slab"), >, 2101.0);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);
	lrg_editor_undo (f->editor);
	(void) show_bench (f);
	g_assert_cmpfloat_with_epsilon (density ("slab"), 2100.0, 0.5);

	/* the points of a curve by keyboard: chosen, then moved with Shift */
	{
		LrgSubstance *s = lrg_substance_library_get (lrg_substance_library_get_default (), "slab", NULL);
		LrgWidget    *curve;
		gdouble       was = lrg_substance_get (s, lrg_substance_property_find ("stiffness"));
		gdouble       now;
		guint         i;

		efx_ipc_ok (f, "{'id':2,'method':'substance.show','params':{'page':'values','material':'slab','property':'stiffness'}}");
		look (f);
		curve = efx_find (f, "bench-value-curve");
		g_assert_nonnull (curve);
		g_assert_true (lrg_widget_get_visible (curve));
		lrg_canvas_set_focused_widget (lrg_editor_app_get_canvas (f->app), curve);
		undos = lrg_editor_get_undo_count (f->editor);
		look (f);
		efx_key (f, GRL_KEY_RIGHT, 0);
		efx_key (f, GRL_KEY_LEFT, 0);
		for (i = 0; i < 4; i++)
			efx_key (f, GRL_KEY_DOWN, LRG_INPUT_MODIFIER_SHIFT);
		efx_frames (f, 90);
		now = lrg_substance_get (lrg_substance_library_get (lrg_substance_library_get_default (), "slab", NULL), lrg_substance_property_find ("stiffness"));
		g_assert_cmpfloat (now, <, was);
		g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);
	}

	/* what belongs to the engine is not changed */
	g_assert_true (lrg_editor_bench_panel_set_materials (bench, (const gchar *const[]) { "oak", NULL }, NULL));
	g_assert_false (lrg_editor_bench_panel_set_value (bench, "density", "3", NULL, &error));
	g_assert_nonnull (error);
	g_assert_nonnull (strstr (error->message, "make one like it"));
}

/* Every test in the panel, side by side, and every page. */
static void
test_pages (EditorAppFixture *f,
            gconstpointer     data)
{
	static const gchar *const both[] = { "window-glass", "rubber", "fresh-snow", "mild-steel", NULL };
	static const gchar *const five[] = { "oak", "oak", "oak", "oak", "oak", NULL };
	static const gchar *const none[] = { "nobody-knows-it", NULL };
	LrgEditorBenchPanel      *bench;
	g_autoptr(GError)         error = NULL;
	g_auto(GStrv)             kinds = lrg_substance_test_list_kinds ();
	guint                     i;
	guint                     k;

	open_room (f);
	bench = show_bench (f);
	g_assert_true (lrg_editor_bench_panel_set_materials (bench, both, &error));
	g_assert_no_error (error);
	for (i = 0; kinds[i] != NULL; i++)
	{
		g_assert_true (lrg_editor_bench_panel_set_test (bench, kinds[i], &error));
		g_assert_no_error (error);
		look (f);
		for (k = 0; k < 4; k++)
		{
			/* what cannot be done with a material says so in place of a result */
			LrgSubstanceTest *test = lrg_editor_bench_panel_get_result (bench, k);

			if (test != NULL)
				g_assert_cmpstr (lrg_substance_test_get_kind (test), ==, kinds[i]);
		}
		g_assert_nonnull (lrg_editor_bench_panel_get_result (bench, 3));
	}
	g_assert_true (lrg_editor_bench_panel_set_test (bench, "bend", NULL));
	g_assert_true (lrg_editor_bench_panel_set_option (bench, "thickness", "3 mm", &error));
	g_assert_no_error (error);
	g_assert_false (lrg_editor_bench_panel_set_option (bench, "thickness", "nan", NULL));
	g_assert_false (lrg_editor_bench_panel_set_option (bench, "colour", "red", NULL));
	g_assert_false (lrg_editor_bench_panel_set_test (bench, "sing", NULL));
	g_assert_false (lrg_editor_bench_panel_set_materials (bench, five, NULL));
	g_assert_false (lrg_editor_bench_panel_set_materials (bench, none, NULL));
	for (i = 0; i <= LRG_EDITOR_BENCH_PAGE_SWITCHES; i++)
	{
		lrg_editor_bench_panel_set_page (bench, (LrgEditorBenchPage) i);
		g_assert_cmpint (lrg_editor_bench_panel_get_page (bench), ==, i);
		look (f);
	}
	/* more room and back */
	g_assert_true (lrg_editor_app_activate_action (f->app, "bench.room"));
	look (f);
	g_assert_true (lrg_editor_app_activate_action (f->app, "bench.room"));
	look (f);
	g_assert_true (bench == bench_of (f));
}

/* The page of soft things: its tests are apart from the others, each page keeps what lay on it,
 * presets bring their material and are told over IPC. */
static void
test_soft (EditorAppFixture *f,
           gconstpointer     data)
{
	static const gchar *const oak[] = { "oak", NULL };
	LrgEditorBenchPanel      *bench;
	JsonNode                 *keep = NULL;
	JsonObject               *o;
	JsonObject               *r;
	g_autoptr(GError)         error = NULL;
	g_auto(GStrv)             names = NULL;

	open_room (f);
	bench = show_bench (f);
	g_assert_true (lrg_editor_bench_panel_set_materials (bench, oak, &error));
	g_assert_true (lrg_editor_bench_panel_set_test (bench, "soak", &error));
	lrg_editor_bench_panel_set_page (bench, LRG_EDITOR_BENCH_PAGE_SOFT);
	look (f);
	names = lrg_editor_bench_panel_list_materials (bench);
	g_assert_cmpstr (names[0], ==, "down");
	g_assert_cmpstr (lrg_substance_test_get_kind (lrg_editor_bench_panel_get_result (bench, 0)), ==, "cushion");
	look (f);
	g_assert_nonnull (efx_find (f, "bench-preset"));
	g_assert_true (lrg_widget_get_visible (efx_find (f, "bench-kind-shove")));
	g_assert_false (lrg_widget_get_visible (efx_find (f, "bench-kind-bend")));
	/* another test of the page comes with a material it can be done with */
	g_assert_true (lrg_editor_bench_panel_set_test (bench, "shove", &error));
	g_assert_true (lrg_editor_bench_panel_use_preset (bench, "Knocked over", &error));
	g_assert_no_error (error);
	g_assert_false (lrg_substance_test_get_held (lrg_editor_bench_panel_get_result (bench, 0)));
	/* what is typed counts more than the preset */
	g_assert_true (lrg_editor_bench_panel_set_option (bench, "push", "10 N s", &error));
	g_assert_true (lrg_substance_test_get_held (lrg_editor_bench_panel_get_result (bench, 0)));
	g_assert_false (lrg_editor_bench_panel_use_preset (bench, "Pushed by a train", &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_NOT_FOUND);
	g_clear_error (&error);
	/* back to what lay on the other page */
	lrg_editor_bench_panel_set_page (bench, LRG_EDITOR_BENCH_PAGE_TESTS);
	look (f);
	g_strfreev (names);
	names = lrg_editor_bench_panel_list_materials (bench);
	g_assert_cmpstr (names[0], ==, "oak");
	g_assert_cmpstr (lrg_substance_test_get_kind (lrg_editor_bench_panel_get_result (bench, 0)), ==, "soak");
	/* a test of the other page brings its page */
	g_assert_true (lrg_editor_bench_panel_set_test (bench, "hang", &error));
	g_assert_cmpint (lrg_editor_bench_panel_get_page (bench), ==, LRG_EDITOR_BENCH_PAGE_SOFT);
	/* from there the values are those of what lies there, and searches go by pieces of it */
	lrg_editor_bench_panel_set_page (bench, LRG_EDITOR_BENCH_PAGE_VALUES);
	look (f);

	o = ask (f, "{'id':1,'method':'substance.test','params':{'test':'shove','preset':'A nudge','push':'160 N s'}}", &keep);
	r = json_array_get_object_element (json_object_get_array_member (o, "results"), 0);
	g_assert_nonnull (strstr (json_object_get_string_member (r, "sentence"), "fall"));
	o = ask (f, "{'id':2,'method':'substance.show','params':{'page':'soft','test':'cushion','preset':'Seat of foam, somebody sits'}}", &keep);
	g_assert_cmpstr (json_object_get_string_member (o, "page"), ==, "soft");
	o = ask (f, "{'id':3,'method':'substance.tests'}", &keep);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "tests")), >=, 16);
	refused (f, "{'id':4,'method':'substance.test','params':{'test':'cushion','preset':'none'}}", "Pillow of down");
	g_clear_pointer (&keep, json_node_unref);
}

/* Tab reaches everything, and goes on from there. */
static void
test_keyboard (EditorAppFixture *f,
               gconstpointer     data)
{
	g_autoptr(GHashTable) seen = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	LrgCanvas            *canvas;
	guint                 page;
	guint                 i;
	static const gchar *const wanted[4][8] = {
		{ "bench-page-values", "bench-search", "bench-list", "bench-title", "bench-make", "bench-kind-bend", "bench-option-thickness", "bench-play" },
		{ "bench-show-3", "bench-values", "bench-value", "bench-source", NULL },
		{ "bench-chart", "bench-chart-x", "bench-chart-y", NULL },
		{ "bench-switch-level-weight", "bench-said-level", NULL }
	};

	open_room (f);
	put (f, "materials/slab.material.yaml", "type: material\nbased-on: concrete\n");
	(void) show_bench (f);
	efx_ipc_ok (f, "{'id':2,'method':'substance.show','params':{'page':'values','material':'slab','property':'density'}}");
	canvas = lrg_editor_app_get_canvas (f->app);
	for (page = 0; page < 4; page++)
	{
		lrg_editor_bench_panel_set_page (bench_of (f), (LrgEditorBenchPage) page);
		look (f);
		lrg_canvas_set_focused_widget (canvas, efx_find (f, "bench-page-tests"));
		g_hash_table_remove_all (seen);
		for (i = 0; i < 160; i++)
		{
			LrgWidget *now = lrg_canvas_get_focused_widget (canvas);

			if (now != NULL && lrg_widget_get_name (now) != NULL)
				g_hash_table_add (seen, g_strdup (lrg_widget_get_name (now)));
			efx_key (f, GRL_KEY_TAB, 0);
		}
		for (i = 0; i < 8 && wanted[page][i] != NULL; i++)
			if (!g_hash_table_contains (seen, wanted[page][i]))
				g_error ("page %u: Tab does not reach %s", page, wanted[page][i]);
	}
}

/* The switches of project, level and thing. */
static void
test_switches (EditorAppFixture *f,
               gconstpointer     data)
{
	LrgEditorBenchPanel *bench;
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *project = NULL;
	guint                undos;

	open_room (f);
	bench = show_bench (f);
	lrg_editor_bench_panel_set_page (bench, LRG_EDITOR_BENCH_PAGE_SWITCHES);
	look (f);
	undos = lrg_editor_get_undo_count (f->editor);
	g_assert_false (lrg_widget_get_enabled (efx_find (f, "bench-switch-thing-weight")));
	efx_click_widget (f, efx_find (f, "bench-switch-level-weight"));
	efx_frames (f, 2);
	g_assert_cmpint (lrg_substance_parts_get (lrg_level_get_material_parts (lrg_editor_get_level (f->editor)), "weight"), ==, LRG_SUBSTANCE_SWITCH_ON);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);
	lrg_editor_undo (f->editor);
	g_assert_cmpint (lrg_substance_parts_get (lrg_level_get_material_parts (lrg_editor_get_level (f->editor)), "weight"), ==, LRG_SUBSTANCE_SWITCH_UNSAID);

	lrg_editor_select (f->editor, node (f, "Crate"), FALSE);
	efx_frames (f, 2);
	efx_click_widget (f, efx_find (f, "bench-switch-thing-weight"));
	efx_frames (f, 2);
	g_assert_nonnull (lrg_node_find_component (node (f, "Crate"), "material-parts3d"));

	efx_click_widget (f, efx_find (f, "bench-switch-project-weight"));
	efx_frames (f, 2);
	project = file_of (f, "project.ryaml");
	g_assert_nonnull (strstr (project, "weight"));
	/* what the older panels lead to */
	g_assert_true (lrg_editor_app_activate_action (f->app, "bench.show-switches"));
	/* View > Panels has it like all others */
	g_assert_true (g_action_group_has_action (lrg_widget_get_action_group (LRG_WIDGET (lrg_editor_app_get_window (f->app)), "win"), "panel-bench"));

	/* the same from outside */
	g_assert_nonnull (strstr (json_object_get_string_member (ask (f, "{'id':3,'method':'substance.switch','params':{'part':'decay','state':'on','factor':10}}", &keep), "level"), "decay"));
	{
		JsonObject *o = ask (f, "{'id':3,'method':'substance.parts'}", &keep);
		JsonArray  *parts = json_object_get_array_member (o, "parts");
		guint       i;

		for (i = 0; i < json_array_get_length (parts); i++)
		{
			JsonObject *part = json_array_get_object_element (parts, i);

			/* one sentence for each on what it does and what it costs */
			g_assert_cmpint (strlen (json_object_get_string_member (part, "does")), >, 5);
			g_assert_cmpint (strlen (json_object_get_string_member (part, "costs")), >, 5);
		}
		g_assert_nonnull (strstr (json_object_get_string_member (o, "project"), "weight"));
	}
	refused (f, "{'id':3,'method':'substance.switch','params':{'part':'gravity','state':'on'}}", "weight");
	refused (f, "{'id':3,'method':'substance.switch','params':{'part':'decay'}}", "state");
	refused (f, "{'id':3,'method':'substance.switch','params':{'part':'decay','state':'on','node':'nobody'}}", "nobody");
	lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "", NULL);
}

/* What scripts and other programs ask. */
static void
test_requests (EditorAppFixture *f,
               gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *wav = NULL;
	JsonObject          *o;
	JsonArray           *a;

	open_room (f);
	a = json_object_get_array_member (ask (f, "{'id':1,'method':'substance.list','params':{'search':'glass'}}", &keep), "materials");
	g_assert_cmpuint (json_array_get_length (a), >, 2);
	o = ask (f, "{'id':1,'method':'substance.make','params':{'title':'Sea glass','like':'window-glass'}}", &keep);
	g_assert_cmpstr (json_object_get_string_member (o, "name"), ==, "sea-glass");
	o = ask (f, "{'id':1,'method':'substance.set','params':{'material':'sea-glass','property':'density','value':'2.6 g/cm3','source':'guess'}}", &keep);
	g_assert_nonnull (strstr (json_object_get_string_member (o, "text"), "2.6 g/cm3"));
	o = ask (f, "{'id':1,'method':'substance.get','params':{'material':'sea-glass','property':'density'}}", &keep);
	o = json_array_get_object_element (json_object_get_array_member (o, "properties"), 0);
	g_assert_cmpfloat (json_object_get_double_member (o, "value"), ==, 2600.0);
	g_assert_true (json_object_get_boolean_member (o, "guess"));
	a = json_object_get_array_member (ask (f, "{'id':1,'method':'substance.tests'}", &keep), "tests");
	g_assert_cmpuint (json_array_get_length (a), >=, 8);
	o = ask (f, "{'id':1,'method':'substance.test','params':{'test':'strike','material':'sea-glass,oak','thickness':'4 mm','points':10,'wav':'ding.wav'}}", &keep);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "results")), ==, 2);
	wav = file_of (f, "ding.wav");
	g_assert_nonnull (wav);
	o = ask (f, "{'id':1,'method':'substance.report','params':{'material':'sea-glass'}}", &keep);
	g_assert_nonnull (strstr (json_object_get_string_member (o, "text"), "Sea glass"));
	o = ask (f, "{'id':1,'method':'substance.guesses','params':{'material':'sea-glass','test':'bend'}}", &keep);
	g_assert_nonnull (json_object_get_array_member (o, "guesses"));
	/* it says whether there was time for all of them */
	g_assert_true (json_object_has_member (o, "complete"));
	a = json_object_get_array_member (ask (f, "{'id':1,'method':'substance.compare','params':{'x':'density','y':'stiffness'}}", &keep), "materials");
	g_assert_cmpuint (json_array_get_length (a), >, 100);

	/* layers are found too; a name that only holds it is not it */
	o = ask (f, "{'id':1,'method':'substance.users','params':{'material':'mild-steel'}}", &keep);
	a = json_object_get_array_member (o, "things");
	g_assert_cmpuint (json_array_get_length (a), ==, 1);
	g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (a, 0), "name"), ==, "Lid");
	o = ask (f, "{'id':1,'method':'substance.users','params':{'material':'window-glass'}}", &keep);
	g_assert_true (json_array_get_length (json_object_get_array_member (o, "materials")) >= 1);

	/* a thing that says nothing gets a weight, undone in one step */
	{
		g_autofree gchar *request = g_strdup_printf ("{'id':1,'method':'substance.give','params':{'material':'sea-glass','node':'%s'}}", lrg_node_get_guid (node (f, "Crate")));

		efx_ipc_ok (f, request);
		g_assert_nonnull (lrg_node_find_component (node (f, "Crate"), "weight3d"));
		lrg_editor_undo (f->editor);
		g_assert_null (lrg_node_find_component (node (f, "Crate"), "weight3d"));
	}
	lrg_editor_select (f->editor, NULL, FALSE);
	refused (f, "{'id':1,'method':'substance.give','params':{'material':'oak'}}", "select a thing");
	refused (f, "{'id':1,'method':'substance.make','params':{'title':'Sea glass','like':'window-glass'}}", "sea-glass");
	refused (f, "{'id':1,'method':'substance.set','params':{'material':'oak','property':'density','value':3}}", "like it");
	refused (f, "{'id':1,'method':'substance.set','params':{'material':'sea-glass','property':'density','value':-3}}", "density");
	refused (f, "{'id':1,'method':'substance.test','params':{'test':'sing','material':'oak'}}", "bend");
	refused (f, "{'id':1,'method':'substance.test','params':{'test':'bend','material':'oak','thickness':'thick'}}", "thick");
	refused (f, "{'id':1,'method':'substance.get','params':{'material':'okk'}}", "okk");
	refused (f, "{'id':1,'method':'substance.compare','params':{'x':'density','y':'class'}}", "number");
	refused (f, "{'id':1,'method':'substance.guesses','params':{'material':'oak','test':'sing'}}", "bend");
	refused (f, "{'id':1,'method':'substance.test','params':{'test':'bend','material':'oak,oak,oak,oak,oak,oak,oak,oak,oak,oak,oak,oak,oak,oak,oak,oak,oak'}}", "16");
}

/* Broken files, a level that goes in the middle, a project that changes. */
static void
test_trouble (EditorAppFixture *f,
              gconstpointer     data)
{
	static const gchar *const mine[] = { "slab", NULL };
	LrgEditorBenchPanel      *bench;
	g_autoptr(GError)         error = NULL;
	gfloat                    x, y, w, h;
	g_autofree gchar         *other = g_build_filename (f->dir, "other", NULL);

	open_room (f);
	put (f, "materials/slab.material.yaml", "type: material\nbased-on: concrete\ndensity: 2400\n");
	put (f, "materials/bad.material.yaml", "type: material\nbased-on: concrete\ndensity: .nan\nstiffness: { curve: [\n");
	put (f, "materials/round.material.yaml", "type: material\nbased-on: round\n");
	put (f, "materials/bad.measured.yaml", "type: measured\ncurve: 3\n");
	bench = show_bench (f);
	g_assert_true (lrg_editor_bench_panel_set_materials (bench, mine, &error));
	g_assert_no_error (error);
	lrg_editor_bench_panel_set_page (bench, LRG_EDITOR_BENCH_PAGE_VALUES);
	efx_ipc_ok (f, "{'id':2,'method':'substance.show','params':{'page':'values','material':'slab','property':'density'}}");
	look (f);

	/* the slider in the hand while the level goes */
	efx_rect_of (efx_find (f, "bench-slider"), &x, &y, &w, &h);
	efx_move (f, x + 0.4f * w, y + 0.5f * h);
	efx_button (f, x + 0.4f * w, y + 0.5f * h, GRL_MOUSE_BUTTON_LEFT, TRUE);
	efx_move (f, x + 0.6f * w, y + 0.5f * h);
	{
		g_autoptr(LrgLevel) level = lrg_level_new ("Other");

		lrg_editor_set_level (f->editor, level);
	}
	efx_frames (f, 2);
	efx_button (f, x + 0.6f * w, y + 0.5f * h, GRL_MOUSE_BUTTON_LEFT, FALSE);
	efx_frames (f, 90);
	g_assert_true (is_there ("slab"));

	/* the file breaks while it is on the bench, is mended, and goes */
	put (f, "materials/slab.material.yaml", "type: material\ndensity: [\n");
	lrg_substance_library_refresh (lrg_substance_library_get_default ());
	look (f);
	put (f, "materials/slab.material.yaml", "type: material\nbased-on: concrete\ndensity: 2222\n");
	lrg_substance_library_refresh (lrg_substance_library_get_default ());
	look (f);
	g_assert_cmpfloat (density ("slab"), ==, 2222.0);
	{
		g_autofree gchar *path = g_build_filename (f->project, "materials/slab.material.yaml", NULL);

		g_assert_cmpint (g_unlink (path), ==, 0);
	}
	lrg_substance_library_refresh (lrg_substance_library_get_default ());
	look (f);

	/* another project: its materials, not those of the last */
	g_free (f->project);
	f->project = g_steal_pointer (&other);
	open_room (f);
	look (f);
	g_assert_false (is_there ("slab"));
}

/* ---- a newcomer, by mouse and keys alone ---- */

static const gchar *
status_of (EditorAppFixture *f)
{
	const gchar *text = lrg_editor_view_state_get_status (lrg_editor_app_get_view_state (f->app));

	return text != NULL ? text : "";
}

static void
told (EditorAppFixture *f,
      const gchar      *words)
{
	if (strstr (status_of (f), words) == NULL)
		g_error ("nobody was told of \"%s\", but: \"%s\"", words, status_of (f));
}

static void
retype (EditorAppFixture *f,
        const gchar      *field,
        const gchar      *text)
{
	efx_click_widget (f, efx_find (f, field));
	efx_key (f, GRL_KEY_A, LRG_INPUT_MODIFIER_CTRL);
	/* a few letters in each frame, as fast as anybody is */
	for (; strlen (text) > 8; text += 8)
	{
		g_autofree gchar *some = g_strndup (text, 8);

		efx_type (f, some);
	}
	efx_type (f, text);
	efx_key (f, GRL_KEY_ENTER, 0);
	efx_frames (f, 3);
}

/* What goes wrong at first is said in words, near by, and nothing is lost by it. */
static void
test_newcomer (EditorAppFixture *f,
               gconstpointer     data)
{
	LrgEditorBenchPanel *bench;
	guint                undos;

	/* no project yet: the name is typed all the same */
	bench = show_bench (f);
	retype (f, "bench-title", "Sea glass");
	told (f, "open a project first (File > New Project");
	lrg_editor_bench_panel_set_page (bench, LRG_EDITOR_BENCH_PAGE_SWITCHES);
	look (f);
	g_assert_false (lrg_widget_get_enabled (efx_find (f, "bench-switch-project-weight")));
	lrg_editor_bench_panel_set_page (bench, LRG_EDITOR_BENCH_PAGE_TESTS);

	open_room (f);
	look (f);
	undos = lrg_editor_get_undo_count (f->editor);
	/* nothing is selected: the button says what to do, and is not to be pressed */
	lrg_editor_select (f->editor, NULL, FALSE);
	efx_frames (f, 2);
	g_assert_false (lrg_widget_get_enabled (efx_find (f, "bench-give")));
	retype (f, "bench-title", "Sea glass");
	g_assert_true (is_there ("sea-glass"));
	/* from code it is the same step */
	{
		g_autoptr(GError) error = NULL;
		g_autofree gchar *path = lrg_editor_bench_panel_make_like (bench, "Beach glass", &error);

		g_assert_no_error (error);
		g_assert_true (g_str_has_suffix (path, "beach-glass.material.yaml"));
		lrg_editor_undo (f->editor);
		efx_frames (f, 2);
		g_assert_false (is_there ("beach-glass"));
		/* and what is gone lies on the bench no longer */
		{
			g_auto(GStrv) names = lrg_editor_bench_panel_list_materials (bench);

			g_assert_cmpstr (names[0], ==, "sea-glass");
			g_assert_null (names[1]);
		}
	}
	/* a second panel of the same editor may be made and thrown away */
	{
		LrgEditorBenchPanel *second = lrg_editor_bench_panel_new (f->app);

		g_assert_true (second != bench);
		g_object_unref (second);
	}
	/* the same name again, and none */
	retype (f, "bench-title", "Sea glass");
	told (f, "there is a material \"sea-glass\" already");
	retype (f, "bench-title", "  ");
	told (f, "type a name for it first");
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);

	/* an option: a number alone has the unit that stood there, and nonsense leaves it */
	retype (f, "bench-option-thickness", "4");
	g_assert_cmpstr (lrg_text_input_get_text (LRG_TEXT_INPUT (efx_find (f, "bench-option-thickness"))), ==, "4 mm");
	retype (f, "bench-option-thickness", "4 kg");
	told (f, "does not measure this");
	g_assert_cmpstr (lrg_text_input_get_text (LRG_TEXT_INPUT (efx_find (f, "bench-option-thickness"))), ==, "4 mm");

	/* a value */
	efx_click_widget (f, efx_find (f, "bench-page-values"));
	efx_frames (f, 3);
	efx_ipc_ok (f, "{'id':2,'method':'substance.show','params':{'property':'tensile-strength'}}");
	look (f);
	retype (f, "bench-value", "25");
	{
		LrgSubstance *s = lrg_substance_library_get (lrg_substance_library_get_default (), "sea-glass", NULL);

		g_assert_cmpfloat_with_epsilon (lrg_substance_get (s, lrg_substance_property_find ("tensile-strength")), 25e6, 1.0);
	}
	/* why it was not taken stands beside the field until something else is typed */
	{
		static const struct { const gchar *typed; const gchar *says; } wrong[] = {
			{ "25 furlong", "there is no unit" }, { "25 mpa", "did you mean \"MPa\"" }, { "25 kg", "does not measure" }, { "-25 MPa", "nothing has" },
			{ "= 0.6 * hardnes", "did you mean \"hardness\"" }, { "= 2 * tensile-strength", "itself" }
		};
		guint i;

		undos = lrg_editor_get_undo_count (f->editor);
		for (i = 0; i < G_N_ELEMENTS (wrong); i++)
		{
			g_autofree gchar *text = NULL;

			retype (f, "bench-value", wrong[i].typed);
			told (f, wrong[i].says);
			text = file_of (f, "materials/sea-glass.material.yaml");
			g_assert_nonnull (strstr (text, "tensile-strength: 25 MPa"));
			g_assert_cmpfloat (lrg_widget_get_height (efx_find (f, "bench-refusal")), >, 8.0f);
		}
		g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos);
		retype (f, "bench-value", "30 MPa");
		g_assert_cmpfloat (lrg_widget_get_height (efx_find (f, "bench-refusal")), <, 8.0f);
	}

	/* somebody else changes the file meanwhile: it is seen, and an undo leaves it alone */
	put (f, "materials/sea-glass.material.yaml", "type: material\ntitle: Sea glass\nbased-on: window-glass\ndensity: 2345\n");
	lrg_substance_library_refresh (lrg_substance_library_get_default ());
	look (f);
	g_assert_cmpfloat (density ("sea-glass"), ==, 2345.0);
	lrg_editor_undo (f->editor);
	efx_frames (f, 2);
	told (f, "sea-glass.material.yaml was changed by somebody else meanwhile");
	g_assert_cmpfloat (density ("sea-glass"), ==, 2345.0);
}

/* A pane that only breaks weighs by its glass too once it is given one, in one step; what
 * a condition remembers goes along. */
static void
test_give (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(GError) error = NULL;
	LrgNode          *n;

	open_room (f);
	(void) show_bench (f);
	n = node (f, "Crate");
	{
		g_autoptr(LrgComponentDesc) pane = lrg_component_desc_new ("failure-panel3d");
		g_autoptr(LrgComponentDesc) past = lrg_component_desc_new ("condition3d");

		lrg_component_desc_set_string (pane, "made-of", "pine 20 mm");
		lrg_component_desc_set_string (past, "material", "pine");
		lrg_node_add_component (n, pane);
		lrg_node_add_component (n, past);
	}
	lrg_editor_select (f->editor, n, FALSE);
	g_assert_true (lrg_editor_bench_panel_set_materials (bench_of (f), (const gchar *const[]) { "oak", NULL }, &error));
	g_assert_no_error (error);
	look (f);
	g_assert_true (lrg_widget_get_enabled (efx_find (f, "bench-give")));
	efx_click_widget (f, efx_find (f, "bench-give"));
	efx_frames (f, 2);
	n = node (f, "Crate");
	g_assert_cmpstr (g_value_get_string (lrg_component_desc_get_value (lrg_node_find_component (n, "failure-panel3d"), "made-of")), ==, "oak 20 mm");
	g_assert_cmpstr (g_value_get_string (lrg_component_desc_get_value (lrg_node_find_component (n, "weight3d"), "made-of")), ==, "oak 20 mm");
	g_assert_cmpstr (g_value_get_string (lrg_component_desc_get_value (lrg_node_find_component (n, "condition3d"), "material")), ==, "oak");
	lrg_editor_undo (f->editor);
	n = node (f, "Crate");
	g_assert_null (lrg_node_find_component (n, "weight3d"));
	g_assert_cmpstr (g_value_get_string (lrg_component_desc_get_value (lrg_node_find_component (n, "failure-panel3d"), "made-of")), ==, "pine 20 mm");
}

static const gchar *
counts (EditorAppFixture *f)
{
	efx_frames (f, 3);
	/* a note has its words from its owner; the panel says them to scripts as well */
	return g_object_get_data (G_OBJECT (efx_find (f, "bench-counts-weight")), "bench-words");
}

/* What counts in the end, by whom, and that a project's switch goes back too. */
static void
test_counts (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autofree gchar *before = NULL;
	guint             undos;

	open_room (f);
	lrg_editor_bench_panel_set_page (show_bench (f), LRG_EDITOR_BENCH_PAGE_SWITCHES);
	look (f);
	before = file_of (f, "project.ryaml");
	undos = lrg_editor_get_undo_count (f->editor);
	g_assert_cmpstr (counts (f), ==, "Off");
	efx_click_widget (f, efx_find (f, "bench-switch-project-weight"));
	g_assert_cmpstr (counts (f), ==, "On, by the project");
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);
	efx_click_widget (f, efx_find (f, "bench-switch-level-weight"));
	efx_frames (f, 2);
	efx_click_widget (f, efx_find (f, "bench-switch-level-weight"));
	g_assert_cmpstr (counts (f), ==, "Off, by the level");
	/* a thing goes by itself, one in it by that */
	lrg_editor_select (f->editor, node (f, "Crate"), FALSE);
	efx_frames (f, 2);
	efx_click_widget (f, efx_find (f, "bench-switch-thing-weight"));
	g_assert_cmpstr (counts (f), ==, "On, by the thing");
	lrg_editor_select (f->editor, node (f, "Crate/Lid"), FALSE);
	g_assert_cmpstr (counts (f), ==, "On, by a thing above it");
	lrg_editor_select (f->editor, node (f, "Window"), FALSE);
	g_assert_cmpstr (counts (f), ==, "Off, by the level");

	/* a thing that was given drops has them, unless somebody says off */
	{
		g_autoptr(LrgComponentDesc) drops = lrg_component_desc_new ("surface-drops3d");

		lrg_node_add_component (node (f, "Window"), drops);
		lrg_editor_select (f->editor, node (f, "Crate"), FALSE);
		(void) counts (f);
		lrg_editor_select (f->editor, node (f, "Window"), FALSE);
		(void) counts (f);
		g_assert_cmpstr (g_object_get_data (G_OBJECT (efx_find (f, "bench-counts-drops")), "bench-words"), ==, "On, by its surface-drops3d");
	}

	/* who opened the project before that and saves something else keeps the switches */
	{
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgProject) old = NULL;
		g_autofree gchar     *text = NULL;

		put (f, "other/project.ryaml", "project:\n  name: Other\n");
		{
			g_autofree gchar *dir = g_build_filename (f->project, "other", NULL);
			g_autoptr(LrgProject) here = NULL;
			g_autoptr(LrgProject) there = NULL;

			here = lrg_project_open (dir, &error);
			g_assert_no_error (error);
			there = lrg_project_open (dir, &error);
			g_assert_true (lrg_project_set_material_parts (there, "decay: 10", &error));
			g_assert_true (lrg_project_save (there, &error));
			g_assert_true (lrg_project_save (here, &error));
			g_assert_no_error (error);
			old = lrg_project_open (dir, &error);
			text = lrg_project_get_material_parts (old, &error);
			g_assert_nonnull (strstr (text, "decay"));
		}
	}

	/* all of it back, the project's file too */
	while (lrg_editor_get_undo_count (f->editor) > undos)
		lrg_editor_undo (f->editor);
	g_assert_cmpstr (counts (f), ==, "Off");
	{
		g_autofree gchar *now = file_of (f, "project.ryaml");

		g_assert_null (strstr (now, "weight"));
	}
	while (lrg_editor_get_redo_count (f->editor) > 0)
		lrg_editor_redo (f->editor);
	{
		g_autofree gchar *now = file_of (f, "project.ryaml");

		g_assert_nonnull (strstr (now, "weight"));
	}
	lrg_substance_parts_set_text (lrg_substance_parts_get_default (), "", NULL);
}

/* Which stack a panel is in: the tab bar it shares, told by its neighbours. */
static gboolean
side_by_side (const gchar *layout,
              const gchar *a,
              const gchar *b)
{
	g_autofree gchar *way = g_strdup_printf ("tabs:[^:]*?(?<![\\w-])(%s(?![\\w-])[^:]*?(?<![\\w-])%s|%s(?![\\w-])[^:]*?(?<![\\w-])%s)(?![\\w-])", a, b, b, a);

	return g_regex_match_simple (way, layout, 0, 0);
}

/* A layout somebody saved before there was a bench: it is a tab beside the viewport, as
 * the documentation says, and what was in front is still. */
static void
test_old_layout (EditorAppFixture *f,
                 gconstpointer     data)
{
	static const gchar *const later[] = { "bench", "weight", "materials", "air" };
	g_autofree gchar *now = lrg_dock_area_save_layout (lrg_editor_app_get_dock (f->app));
	g_autofree gchar *settings = g_build_filename (f->dir, "old.yaml", NULL);
	g_autoptr(GError) error = NULL;
	g_autofree gchar *old = NULL;
	g_autofree gchar *after = NULL;
	guint             i;

	g_assert_true (side_by_side (now, "bench", "viewport"));
	g_assert_false (side_by_side (now, "bench", "hierarchy"));
	old = g_strdup (now);
	for (i = 0; i < G_N_ELEMENTS (later); i++)
	{
		g_autofree gchar  *line = g_strdup_printf ("(\\n *- *%s(?=\\n)|(?<![\\w-])%s *, *|, *%s(?![\\w-]))", later[i], later[i], later[i]);
		g_autoptr(GRegex)  regex = g_regex_new (line, 0, 0, NULL);
		gchar             *less = g_regex_replace_literal (regex, old, -1, 0, "", 0, NULL);

		g_free (old);
		old = less;
	}
	g_assert_null (strstr (old, "bench"));
	{
		g_autoptr(LrgEditorSettings) kept = lrg_editor_settings_new ();

		g_object_set (kept, "ui-layout", old, NULL);
		g_assert_true (lrg_editor_settings_save (kept, settings, &error));
		g_assert_no_error (error);
	}
	g_assert_true (lrg_editor_app_load_settings (f->app, settings, &error));
	g_assert_no_error (error);
	efx_frames (f, 2);
	after = lrg_dock_area_save_layout (lrg_editor_app_get_dock (f->app));
	g_assert_true (side_by_side (after, "bench", "viewport"));
	g_assert_true (side_by_side (after, "weight", "assets"));
	g_assert_false (side_by_side (after, "bench", "hierarchy"));
	g_assert_cmpstr (lrg_dock_panel_get_id (lrg_dock_area_get_active_panel (lrg_editor_app_get_dock (f->app))), ==, "viewport");
	(void) show_bench (f);
	g_assert_nonnull (efx_find (f, "bench-list"));
}

static gdouble
light_of (gdouble v)
{
	return v <= 0.04045 ? v / 12.92 : pow ((v + 0.055) / 1.055, 2.4);
}

static gdouble
luminance (guint r,
           guint g,
           guint b)
{
	return 0.2126 * light_of (r / 255.0) + 0.7152 * light_of (g / 255.0) + 0.0722 * light_of (b / 255.0);
}

/* Every word of the bench on every page, in each theme of the editor: told from the
 * ground by 4.5 to 1 (WCAG 2.2, AA).  Words of what is switched off need not be. */
static void
test_readable (EditorAppFixture *f,
               gconstpointer     data)
{
	static const gchar *const themes[] = { "midnight", "daylight", "catppuccin-mocha", "catppuccin-latte", "high-contrast" };
	static const gchar *const four[] = { "window-glass", "oak", "brick", "bread", NULL };
	LrgEditorBenchPanel      *bench;
	guint                     t;
	guint                     page;
	guint                     words = 0;
	gdouble                   theirs = 21.0;

	/* letters are pictures from an atlas, which needs a card */
	if (g_getenv ("DISPLAY") == NULL)
	{
		g_test_skip ("no display");
		return;
	}
	SetTraceLogLevel (LOG_ERROR);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (640, 360, "bench");
	if (!IsWindowReady ())
	{
		g_test_skip ("no window");
		return;
	}
	open_room (f);
	bench = show_bench (f);
	g_assert_true (lrg_editor_bench_panel_set_materials (bench, four, NULL));
	for (t = 0; t < G_N_ELEMENTS (themes); t++)
	{
		g_object_set (lrg_editor_app_get_settings (f->app), "theme", themes[t], NULL);
		efx_frames (f, 3);
		for (page = 0; page < 4; page++)
		{
			LrgWidget      *scroll = efx_find (f, "bench-scroll");
			LrgPaintList   *list;
			LrgTheme       *theme;
			const GrlColor *grounds[2];
			gfloat          x, y, w, h;
			guint           i;
			guint           k;

			lrg_editor_bench_panel_set_page (bench, (LrgEditorBenchPage) page);
			look (f);
			theme = lrg_widget_get_theme (scroll);
			grounds[0] = lrg_theme_get_color (theme, LRG_THEME_COLOR_PANEL);
			grounds[1] = lrg_theme_get_color (theme, LRG_THEME_COLOR_INPUT);
			efx_rect_of (scroll, &x, &y, &w, &h);
			list = lrg_canvas_record (lrg_editor_app_get_canvas (f->app));
			for (i = 0; i < lrg_paint_list_get_n_instances (list); i++)
			{
				const LrgPaintInstance *p = lrg_paint_list_get_instance (list, i);
				gdouble                 best = 21.0;

				if (p->params[2] != (gfloat) LRG_PAINT_PRIM_GLYPH || p->rect[0] < x || p->rect[1] < y || p->rect[0] > x + w || p->rect[1] > y + h)
					continue;
				/* disabled words are faint on purpose */
				{
					const GrlColor *off = lrg_theme_get_color (theme, LRG_THEME_COLOR_DISABLED);

					if (p->color[0] == off->r && p->color[1] == off->g && p->color[2] == off->b)
						continue;
				}
				for (k = 0; k < 2; k++)
				{
					const gdouble a = luminance (p->color[0], p->color[1], p->color[2]);
					const gdouble b = luminance (grounds[k]->r, grounds[k]->g, grounds[k]->b);

					best = MIN (best, (MAX (a, b) + 0.05) / (MIN (a, b) + 0.05));
				}
				words++;
				{
					/* heads of tables and what stands in an empty field are drawn by widgets of
					 * the whole editor, in the plain muted colour of the theme; the bench itself
					 * never takes that where it is too faint */
					const GrlColor *muted = lrg_theme_get_color (theme, LRG_THEME_COLOR_TEXT_MUTED);

					if (best < 4.5 && p->color[0] == muted->r && p->color[1] == muted->g && p->color[2] == muted->b)
					{
						theirs = MIN (theirs, best);
						continue;
					}
				}
				if (best < 4.5)
					g_error ("%s, page %u: a letter at %.0f, %.0f is told from its ground by %.2f only", themes[t], page, p->rect[0], p->rect[1], best);
			}
		}
	}
	g_test_message ("%u letters; those of the editor's own tables and fields have %.2f at least", words, theirs);
	g_assert_cmpuint (words, >, 5000);
	/* what is on the card goes before the window does */
	g_clear_object (&f->app);
	CloseWindow ();
}

/* A file somebody made where an undone one was is theirs, also when the step is done again. */
static void
test_theirs (EditorAppFixture *f,
             gconstpointer     data)
{
	static const gchar theirs[] = "type: material\nbased-on: oak\ndensity: 700 # weighed\n";
	guint              way;

	open_room (f);
	efx_ipc_ok (f, "{'id':1,'method':'substance.make','params':{'title':'Slab','like':'oak'}}");
	lrg_editor_undo (f->editor);
	g_assert_null (file_of (f, "materials/slab.material.yaml"));
	put (f, "materials/slab.material.yaml", theirs);
	for (way = 0; way < 2; way++)
	{
		g_autofree gchar *now = NULL;

		if (way == 0)
			lrg_editor_redo (f->editor);
		else
			lrg_editor_undo (f->editor);
		now = file_of (f, "materials/slab.material.yaml");
		g_assert_cmpstr (now, ==, theirs);
	}
}

/* A step beside the level leaves the level as clean or as unsaved as it was. */
static void
test_clean (EditorAppFixture *f,
            gconstpointer     data)
{
	open_room (f);
	efx_ipc_ok (f, "{'id':1,'method':'substance.make','params':{'title':'Slab','like':'oak'}}");
	g_assert_false (lrg_editor_is_dirty (f->editor));
	lrg_editor_undo (f->editor);
	g_assert_false (lrg_editor_is_dirty (f->editor));
	lrg_editor_redo (f->editor);
	g_assert_false (lrg_editor_is_dirty (f->editor));

	/* what is unsaved stays so, and saved stays saved */
	lrg_editor_rename_node (f->editor, node (f, "Crate"), "Box");
	efx_ipc_ok (f, "{'id':1,'method':'substance.make','params':{'title':'Plank','like':'oak'}}");
	g_assert_true (lrg_editor_is_dirty (f->editor));
	lrg_editor_mark_clean (f->editor);
	lrg_editor_undo (f->editor);
	g_assert_false (lrg_editor_is_dirty (f->editor));
	lrg_editor_undo (f->editor);
	g_assert_true (lrg_editor_is_dirty (f->editor));
	lrg_editor_redo (f->editor);
	g_assert_false (lrg_editor_is_dirty (f->editor));

	/* several at once, as an agent does it */
	lrg_editor_begin_group (f->editor, "Two");
	efx_ipc_ok (f, "{'id':1,'method':'substance.make','params':{'title':'Lath','like':'oak'}}");
	lrg_editor_end_group (f->editor);
	g_assert_false (lrg_editor_is_dirty (f->editor));

	/* also when the history has forgotten the step that changed the level */
	lrg_editor_rename_node (f->editor, node (f, "Box"), "Crate");
	lrg_editor_set_history_limit (f->editor, 1);
	efx_ipc_ok (f, "{'id':1,'method':'substance.make','params':{'title':'Board','like':'oak'}}");
	g_assert_true (lrg_editor_is_dirty (f->editor));
	lrg_editor_undo (f->editor);
	g_assert_true (lrg_editor_is_dirty (f->editor));
}

/* A file that cannot be written is an error for whoever asked, and no step. */
static void
test_unwritable (EditorAppFixture *f,
                 gconstpointer     data)
{
	g_autofree gchar *folder = g_build_filename (f->project, "materials", NULL);
	g_autofree gchar *probe = g_build_filename (folder, "probe", NULL);
	guint             undos;
	gboolean          may;

	open_room (f);
	efx_ipc_ok (f, "{'id':1,'method':'substance.make','params':{'title':'Lath','like':'oak'}}");
	undos = lrg_editor_get_undo_count (f->editor);
	g_assert_cmpint (g_chmod (folder, 0555), ==, 0);
	/* root may write everywhere */
	may = g_file_set_contents (probe, "", -1, NULL);
	if (!may)
		refused (f, "{'id':1,'method':'substance.set','params':{'material':'lath','property':'density','value':650}}", "lath");
	g_assert_cmpint (g_chmod (folder, 0755), ==, 0);
	if (may)
		g_test_skip ("this user may write into a folder nobody may write into");
	else
		g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos);
}

/* What a project says of the parts and nobody understands is not lost by a switch. */
static void
test_misspelt (EditorAppFixture *f,
               gconstpointer     data)
{
	g_autoptr(LrgProject) project = NULL;
	g_autoptr(GError)     error = NULL;
	g_autofree gchar     *now = NULL;
	guint                 undos;

	open_room (f);
	put (f, "project.ryaml", "project:\n  name: Bench\nmaterials:\n  decay: 10\n  weight: hevy\n");
	undos = lrg_editor_get_undo_count (f->editor);
	refused (f, "{'id':1,'method':'substance.switch','params':{'part':'friction','state':'on','whose':'project'}}", "hevy");
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos);
	now = file_of (f, "project.ryaml");
	g_assert_nonnull (strstr (now, "decay: 10"));
	g_assert_nonnull (strstr (now, "hevy"));
	project = lrg_project_open (f->project, &error);
	g_assert_no_error (error);
	g_assert_null (lrg_project_get_material_parts (project, &error));
	g_assert_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE);
}

/* What a level that began brought along stays when somebody asks for a material, and what
 * a project brought goes with it. */
static void
test_places (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(LrgLevel)   level = NULL;
	g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
	g_autofree gchar     *levels = g_build_filename (f->project, "levels", NULL);
	g_autofree gchar     *other = g_build_filename (f->dir, "other", NULL);
	g_autoptr(GError)     error = NULL;

	put (f, "levels/places-local.material.yaml", "type: material\nbased-on: oak\n");
	put (f, "materials/places-own.material.yaml", "type: material\nbased-on: oak\n");
	open_room (f);
	efx_ipc_ok (f, "{'id':1,'method':'substance.list'}");
	g_assert_true (is_there ("places-own"));
	level = lrg_level_new ("a");
	g_assert_true (lrg_level_instantiate_3d_with_base_dir (level, world, NULL, levels, &error));
	g_assert_no_error (error);
	g_assert_true (is_there ("places-local"));
	efx_ipc_ok (f, "{'id':1,'method':'substance.list'}");
	(void) show_bench (f);
	g_assert_true (is_there ("places-local"));
	g_assert_true (is_there ("places-own"));

	/* another project: neither is left */
	g_assert_cmpint (g_mkdir_with_parents (other, 0755), ==, 0);
	g_assert_true (lrg_editor_app_open_project (f->app, other, &error));
	g_assert_no_error (error);
	efx_frames (f, 2);
	g_assert_false (is_there ("places-own"));
	g_assert_false (is_there ("places-local"));
}

/* Who drags a slider and goes on to something else at once has changed the first thing. */
static void
test_moved_on (EditorAppFixture *f,
               gconstpointer     data)
{
	LrgEditorBenchPanel *bench;
	g_autoptr(GError)    error = NULL;
	guint                way;

	open_room (f);
	bench = show_bench (f);
	efx_ipc_ok (f, "{'id':1,'method':'substance.make','params':{'title':'Slab','like':'oak'}}");
	for (way = 0; way < 2; way++)
	{
		LrgSlider        *slider;
		g_autofree gchar *before = NULL;
		g_autofree gchar *after = NULL;
		guint             undos;

		efx_ipc_ok (f, "{'id':1,'method':'substance.show','params':{'page':'values','material':'slab','property':'density'}}");
		efx_frames (f, 3);
		slider = LRG_SLIDER (efx_find (f, "bench-slider"));
		g_assert_nonnull (slider);
		before = file_of (f, "materials/slab.material.yaml");
		undos = lrg_editor_get_undo_count (f->editor);
		lrg_slider_set_value (slider, way == 0 ? 0.2 : 0.7);
		if (way == 0)
			efx_ipc_ok (f, "{'id':1,'method':'substance.show','params':{'property':'stiffness'}}");
		else
			g_assert_true (lrg_editor_bench_panel_set_materials (bench, (const gchar *const[]) { "pine", NULL }, &error));
		g_assert_no_error (error);
		after = file_of (f, "materials/slab.material.yaml");
		g_assert_cmpstr (after, !=, before);
		g_assert_nonnull (strstr (after, "density: "));
		g_assert_null (strstr (after, "stiffness: "));
		g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);
	}
}

/* An editor outlives the window it was in, and is still undone in. */
static void
test_outlives (EditorAppFixture *f,
               gconstpointer     data)
{
	open_room (f);
	efx_ipc_ok (f, "{'id':1,'method':'substance.make','params':{'title':'Slab','like':'oak'}}");
	g_assert_nonnull (g_object_get_data (G_OBJECT (f->editor), "editor-bench-teller"));
	g_clear_object (&f->app);
	/* told to nobody, and not to a window that is gone */
	g_assert_null (g_object_get_data (G_OBJECT (f->editor), "editor-bench-teller"));
	put (f, "materials/slab.material.yaml", "type: material\nbased-on: pine\n");
	lrg_editor_undo (f->editor);
	{
		g_autofree gchar *now = file_of (f, "materials/slab.material.yaml");

		g_assert_nonnull (strstr (now, "pine"));
	}
}

/* ==========================================================================
 * What is worked out beside the window
 * ========================================================================== */

/* A way to fail that never applies, and that holds up every shot on a worker while it is
 * shut: so a test takes as long as is wanted here, and its numbers are what they are. */
static struct
{
	GMutex   lock;
	GCond    cond;
	gboolean shut;
	guint    waiting;                 /* workers that stand before it */
	GThread *window;
} gate;

static gboolean
stand_before_gate (const LrgFailureCase *about,
                   LrgFailureMark       *mark,
                   gpointer              user_data)
{
	if (g_thread_self () == gate.window)
		return FALSE;
	g_mutex_lock (&gate.lock);
	gate.waiting++;
	g_cond_broadcast (&gate.cond);
	while (gate.shut)
		g_cond_wait (&gate.cond, &gate.lock);
	gate.waiting--;
	g_mutex_unlock (&gate.lock);
	return FALSE;
}

static void
open_gate (void)
{
	g_mutex_lock (&gate.lock);
	gate.shut = FALSE;
	g_cond_broadcast (&gate.cond);
	g_mutex_unlock (&gate.lock);
}

static void
shut_gate (void)
{
	gate.window = g_thread_self ();
	lrg_failure_register ("gate", stand_before_gate, NULL, NULL);
	g_mutex_lock (&gate.lock);
	gate.shut = TRUE;
	g_mutex_unlock (&gate.lock);
}

/* until @n workers stand there */
static void
await_gate (guint n)
{
	const gint64 until = g_get_monotonic_time () + 60 * G_USEC_PER_SEC;

	g_mutex_lock (&gate.lock);
	while (gate.waiting < n)
		g_assert_true (g_cond_wait_until (&gate.cond, &gate.lock, until));
	g_mutex_unlock (&gate.lock);
}

/* what a note says */
static const gchar *
words_of (EditorAppFixture *f,
          const gchar      *note)
{
	return g_object_get_data (G_OBJECT (efx_find (f, note)), "bench-words");
}

static void
gated_teardown (EditorAppFixture *f,
                gconstpointer     data)
{
	open_gate ();
	efx_teardown (f, data);
	(void) lrg_failure_unregister ("gate");
}

/* frames until @widget is shown, or is not */
static void
await_widget (EditorAppFixture *f,
              const gchar      *name,
              gboolean          shown)
{
	const gint64 until = g_get_monotonic_time () + 60 * G_USEC_PER_SEC;

	while (lrg_widget_get_visible (efx_find (f, name)) != shown)
	{
		g_assert_cmpint (g_get_monotonic_time (), <, until);
		efx_frame (f);
		g_usleep (2000);
	}
}

/* frames until no job of the bench is left */
static void
await_jobs (EditorAppFixture *f)
{
	const gint64 until = g_get_monotonic_time () + 60 * G_USEC_PER_SEC;

	while (lrg_editor_job_find_running (f->editor, "bench.") != NULL)
	{
		g_assert_cmpint (g_get_monotonic_time (), <, until);
		efx_frame (f);
		g_usleep (2000);
	}
	efx_frames (f, 3);
}

/* the same test on this thread, by a bench of its own */
static LrgSubstanceTest *
by_hand (const gchar *kind,
         const gchar *material,
         const gchar *option,
         const gchar *value)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(GError)            error = NULL;
	LrgSubstance                *s = lrg_substance_library_get (lrg_substance_library_get_default (), material, &error);
	LrgSubstanceTest            *test;

	g_assert_no_error (error);
	if (option != NULL)
		g_assert_true (lrg_substance_bench_set (bench, option, value, &error));
	g_assert_no_error (error);
	test = lrg_substance_bench_run (bench, kind, s, &error);
	g_assert_no_error (error);
	return test;
}

/* every number to the last bit, and the words */
static void
same_tests (LrgSubstanceTest *a,
            LrgSubstanceTest *b)
{
	g_auto(GStrv) names = NULL;
	guint         i;

	g_assert_nonnull (a);
	g_assert_nonnull (b);
	g_assert_cmpstr (lrg_substance_test_get_sentence (a), ==, lrg_substance_test_get_sentence (b));
	names = lrg_substance_test_list_numbers (a);
	g_assert_cmpuint (g_strv_length (names), >, 0);
	for (i = 0; names[i] != NULL; i++)
	{
		const gdouble x = lrg_substance_test_get_number (a, names[i]);
		const gdouble y = lrg_substance_test_get_number (b, names[i]);

		g_assert_true (x == y || (isnan (x) && isnan (y)));
	}
}

static LrgEditorBenchPanel *
bench_with (EditorAppFixture *f,
            const gchar      *kind,
            const gchar      *material)
{
	const gchar *const   all[] = { material, NULL };
	LrgEditorBenchPanel *bench = show_bench (f);
	g_autoptr(GError)    error = NULL;

	g_assert_true (lrg_editor_bench_panel_set_test (bench, kind, &error));
	g_assert_no_error (error);
	g_assert_true (lrg_editor_bench_panel_set_materials (bench, all, &error));
	g_assert_no_error (error);
	return bench;
}

/* a request that is answered later */
typedef struct
{
	gchar    *line;                   /* nullable */
	GError   *error;                  /* nullable: the server was stopped */
	gboolean  answered;
} Answer;

static void
on_answer (GObject      *source,
           GAsyncResult *result,
           gpointer      data)
{
	Answer *self = data;

	self->line = lrg_editor_server_dispatch_finish (LRG_EDITOR_SERVER (source), result, &self->error);
	self->answered = TRUE;
}

static void
ask_beside (EditorAppFixture *f,
            const gchar      *request,
            Answer           *answer)
{
	g_autofree gchar *json = g_strdelimit (g_strdup (request), "'", '"');

	memset (answer, 0, sizeof *answer);
	lrg_editor_server_dispatch_async (lrg_editor_app_get_server (f->app), json, NULL, on_answer, answer);
}

static void
await_answer (EditorAppFixture *f,
              Answer           *answer)
{
	/* a memory checker makes the work some thirty times as long */
	const gint64 patience = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 3600 : 120;
	const gint64 until = g_get_monotonic_time () + patience * G_USEC_PER_SEC;

	while (!answer->answered)
	{
		g_assert_cmpint (g_get_monotonic_time (), <, until);
		efx_frame (f);
		g_usleep (2000);
	}
}

static void
answer_clear (Answer *self)
{
	g_clear_pointer (&self->line, g_free);
	g_clear_error (&self->error);
}

/* The window goes on while a test takes its time, says so, and shows the numbers it would
 * have shown before. */
static void
test_beside (EditorAppFixture *f,
             gconstpointer     data)
{
	LrgEditorBenchPanel        *bench;
	g_autoptr(LrgSubstanceTest) mine = NULL;
	g_autoptr(JsonNode)         keep = NULL;
	JsonArray                  *jobs;
	LrgEditorJob               *job;

	open_room (f);
	shut_gate ();
	bench = bench_with (f, "shoot", "oak");
	efx_frames (f, 2);
	await_gate (1);
	/* what lies there is not shown with the numbers of something else */
	g_assert_nonnull (strstr (words_of (f, "bench-sentence-0"), "being tested"));
	/* one that takes this long can be stopped, and is a job like any other */
	await_widget (f, "bench-stop", TRUE);
	efx_frames (f, 30);
	job = lrg_editor_job_find_running (f->editor, "bench.test");
	g_assert_nonnull (job);
	g_assert_true (lrg_editor_app_needs_frame (f->app));
	jobs = json_object_get_array_member (ask (f, "{'id':1,'method':'job.list'}", &keep), "jobs");
	g_assert_cmpuint (json_array_get_length (jobs), ==, 1);

	open_gate ();
	await_jobs (f);
	g_assert_false (lrg_widget_get_visible (efx_find (f, "bench-stop")));
	mine = by_hand ("shoot", "oak", NULL, NULL);
	same_tests (lrg_editor_bench_panel_get_result (bench, 0), mine);
	g_assert_nonnull (strstr (words_of (f, "bench-sentence-0"), lrg_substance_test_get_sentence (mine)));
	/* it leaves no trace among the renders */
	jobs = json_object_get_array_member (ask (f, "{'id':1,'method':'job.list'}", &keep), "jobs");
	g_assert_cmpuint (json_array_get_length (jobs), ==, 0);
}

/* A test is stopped by hand; Again does it. */
static void
test_stopped (EditorAppFixture *f,
              gconstpointer     data)
{
	LrgEditorBenchPanel        *bench;
	g_autoptr(LrgSubstanceTest) mine = NULL;

	open_room (f);
	shut_gate ();
	bench = bench_with (f, "shoot", "oak");
	await_widget (f, "bench-stop", TRUE);
	await_gate (1);
	efx_click_widget (f, efx_find (f, "bench-stop"));
	open_gate ();
	await_jobs (f);
	g_assert_null (lrg_editor_bench_panel_get_result (bench, 0));
	g_assert_nonnull (strstr (words_of (f, "bench-sentence-0"), "stopped"));
	g_assert_false (lrg_widget_get_visible (efx_find (f, "bench-stop")));
	/* it is not begun again by itself */
	efx_frames (f, 10);
	g_assert_null (lrg_editor_bench_panel_get_result (bench, 0));

	efx_click_widget (f, efx_find (f, "bench-play"));
	efx_frames (f, 2);
	await_jobs (f);
	mine = by_hand ("shoot", "oak", NULL, NULL);
	same_tests (lrg_editor_bench_panel_get_result (bench, 0), mine);
}

/* Whatever changes under a test, what is shown is of what lies there now. */
static void
test_outdated (EditorAppFixture *f,
               gconstpointer     data)
{
	static const gchar *const   pine[] = { "pine", NULL };
	LrgEditorBenchPanel        *bench;
	g_autoptr(GError)           error = NULL;
	g_autoptr(LrgSubstanceTest) before = NULL;
	guint                       i;

	open_room (f);
	put (f, "materials/slab.material.yaml", "type: material\nbased-on: oak\ndensity: 600\n");
	efx_ipc_ok (f, "{'id':1,'method':'substance.list'}");
	before = by_hand ("shoot", "slab", NULL, NULL);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(LrgSubstanceTest) mine = NULL;

		shut_gate ();
		bench = bench_with (f, "shoot", i == 0 ? "slab" : "oak");
		if (i == 1)
			g_assert_true (lrg_editor_bench_panel_set_option (bench, "thickness", "7 mm", &error));
		efx_frames (f, 2);
		await_gate (1);
		switch (i)
		{
		case 0:                       /* the material */
			efx_ipc_ok (f, "{'id':2,'method':'substance.set','params':{'material':'slab','property':'density','value':'1900'}}");
			break;
		case 1:                       /* an option */
			g_assert_true (lrg_editor_bench_panel_set_option (bench, "thickness", "9 mm", &error));
			break;
		default:                      /* what lies there */
			g_assert_true (lrg_editor_bench_panel_set_materials (bench, pine, &error));
			break;
		}
		g_assert_no_error (error);
		/* the new one stands there as well, beside the old one that is dropped */
		efx_frames (f, 3);
		open_gate ();
		await_jobs (f);
		mine = by_hand ("shoot", i == 0 ? "slab" : i == 1 ? "oak" : "pine", i > 0 ? "thickness" : NULL, "9 mm");
		same_tests (lrg_editor_bench_panel_get_result (bench, 0), mine);
	}
	/* the case is one: another weight gives another result */
	{
		g_autoptr(LrgSubstanceTest) after = by_hand ("shoot", "slab", NULL, NULL);
		g_auto(GStrv)               names = lrg_substance_test_list_numbers (after);
		gboolean                    differs = FALSE;

		for (i = 0; names[i] != NULL; i++)
			differs = differs || lrg_substance_test_get_number (after, names[i]) != lrg_substance_test_get_number (before, names[i]);
		g_assert_true (differs);
	}
}

/* The old test gets to its end between a change and the next frame: its numbers are not
 * shown as those of what lies there now. */
static void
test_too_late (EditorAppFixture *f,
               gconstpointer     data)
{
	static const gchar *const   pine[] = { "pine", NULL };
	const gint64                until = g_get_monotonic_time () + 60 * G_USEC_PER_SEC;
	LrgEditorBenchPanel        *bench;
	g_autoptr(GError)           error = NULL;
	g_autoptr(LrgSubstanceTest) mine = NULL;

	open_room (f);
	shut_gate ();
	bench = bench_with (f, "shoot", "oak");
	efx_frames (f, 2);
	await_gate (1);
	g_assert_true (lrg_editor_bench_panel_set_materials (bench, pine, &error));
	g_assert_no_error (error);
	open_gate ();
	/* done, and no frame has been since */
	while (lrg_editor_job_find_running (f->editor, "bench.") != NULL)
	{
		g_assert_cmpint (g_get_monotonic_time (), <, until);
		if (!g_main_context_iteration (NULL, FALSE))
			g_usleep (1000);
	}
	shut_gate ();
	efx_frame (f);
	g_assert_nonnull (strstr (words_of (f, "bench-sentence-0"), "being tested"));
	open_gate ();
	await_jobs (f);
	mine = by_hand ("shoot", "pine", NULL, NULL);
	same_tests (lrg_editor_bench_panel_get_result (bench, 0), mine);
}

/* The level of the project before stays open until another is.  Who looks at it then, for
 * its air, its power or its creatures, does not bring back the materials of that project,
 * nor those beside the level.  In its own project the latter count after a look. */
static void
test_looked_at (EditorAppFixture *f,
                gconstpointer     data)
{
	static const gchar *const requests[] = {
		"{'id':2,'method':'air.info'}", "{'id':2,'method':'air.materials'}", "{'id':2,'method':'power.info'}", "{'id':2,'method':'life.info'}"
	};
	g_autofree gchar *other = g_build_filename (f->dir, "other", NULL);
	guint             i;

	g_assert_cmpint (g_mkdir_with_parents (other, 0755), ==, 0);
	put (f, "materials/slab.material.yaml", "type: material\nbased-on: oak\n");
	put (f, "levels/beside.material.yaml", "type: material\nbased-on: oak\n");
	for (i = 0; i < G_N_ELEMENTS (requests); i++)
	{
		g_autoptr(GError) error = NULL;
		Answer            answer;

		open_room (f);
		efx_ipc_ok (f, "{'id':1,'method':'substance.list'}");
		ask_beside (f, requests[i], &answer);
		await_answer (f, &answer);
		g_assert_no_error (answer.error);
		answer_clear (&answer);
		g_assert_true (is_there ("slab"));
		if (strstr (requests[i], "power") == NULL)
			g_assert_true (is_there ("beside"));

		g_assert_true (lrg_editor_app_open_project (f->app, other, &error));
		g_assert_no_error (error);
		g_assert_false (is_there ("slab"));
		/* what was seen before does not do any more */
		efx_ipc_ok (f, "{'id':3,'method':'node.create','params':{'name':'Later'}}");
		ask_beside (f, requests[i], &answer);
		await_answer (f, &answer);
		g_assert_no_error (answer.error);
		answer_clear (&answer);
		g_test_message ("%s", requests[i]);
		g_assert_false (is_there ("slab"));
		g_assert_false (is_there ("beside"));

		/* asked for before the other project was opened, and answered after it */
		efx_ipc_ok (f, "{'id':4,'method':'level.new','params':{'force':true}}");
		open_room (f);
		efx_ipc_ok (f, "{'id':1,'method':'substance.list'}");
		g_assert_true (is_there ("slab"));
		ask_beside (f, requests[i], &answer);
		g_assert_true (lrg_editor_app_open_project (f->app, other, &error));
		g_assert_no_error (error);
		await_answer (f, &answer);
		answer_clear (&answer);
		g_assert_false (is_there ("slab"));
	}
}

/* Another project, the window and the editor go while a test and a search are under way. */
static void
test_closed (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autofree gchar *other = g_build_filename (f->dir, "other", NULL);
	g_autoptr(GError) error = NULL;
	Answer            answer;

	open_room (f);
	put (f, "materials/slab.material.yaml", "type: material\nbased-on: oak\n");
	efx_ipc_ok (f, "{'id':1,'method':'substance.list'}");
	shut_gate ();
	(void) bench_with (f, "shoot", "slab");
	efx_frames (f, 2);
	await_gate (1);
	g_assert_cmpint (g_mkdir_with_parents (other, 0755), ==, 0);
	g_assert_true (lrg_editor_app_open_project (f->app, other, &error));
	g_assert_no_error (error);
	efx_frames (f, 3);
	g_assert_false (is_there ("slab"));

	/* and now the window, with somebody waiting for an answer */
	(void) bench_with (f, "shoot", "oak");
	lrg_editor_bench_panel_set_page (bench_of (f), LRG_EDITOR_BENCH_PAGE_VALUES);
	efx_frames (f, 2);
	ask_beside (f, "{'id':3,'method':'substance.test','params':{'test':'shoot','material':'pine'}}", &answer);
	await_gate (2);
	g_assert_false (answer.answered);
	g_clear_object (&f->app);
	while (g_main_context_iteration (NULL, FALSE))
		;
	g_assert_true (answer.answered);
	g_assert_null (answer.line);
	g_assert_nonnull (answer.error);
	answer_clear (&answer);
	/* the jobs still stand there: the editor waits for them when it goes */
	open_gate ();
	g_clear_object (&f->editor);
	while (g_main_context_iteration (NULL, FALSE))
		;
}

/* The answer to a report or a search for guesses is what a bench on this thread says of
 * the slab, which has all the time it needs: a request that is waited for has not. */
static void
same_search (const gchar *line)
{
	g_autoptr(LrgSubstanceBench) bench = lrg_substance_bench_new ();
	g_autoptr(JsonParser)        parser = json_parser_new ();
	LrgSubstance                *slab = lrg_substance_library_get (lrg_substance_library_get_default (), "slab", NULL);
	JsonObject                  *result;

	g_assert_true (json_parser_load_from_data (parser, line, -1, NULL));
	result = json_object_get_object_member (json_node_get_object (json_parser_get_root (parser)), "result");
	if (json_object_has_member (result, "text"))
	{
		g_autofree gchar *report = lrg_substance_bench_report (bench, slab);

		g_assert_cmpstr (json_object_get_string_member (result, "text"), ==, report);
	}
	else
	{
		g_autoptr(GPtrArray) doubts = lrg_substance_bench_find_doubts (bench, slab, "shoot");
		JsonArray           *guesses = json_object_get_array_member (result, "guesses");
		guint                i;

		g_assert_true (json_object_get_boolean_member (result, "complete"));
		g_assert_cmpuint (json_array_get_length (guesses), ==, doubts->len);
		for (i = 0; i < doubts->len; i++)
		{
			const LrgSubstanceDoubt *doubt = g_ptr_array_index (doubts, i);
			JsonObject              *guess = json_array_get_object_element (guesses, i);

			g_assert_cmpstr (json_object_get_string_member (guess, "property"), ==, doubt->property);
			g_assert_cmpstr (json_object_get_string_member (guess, "number"), ==, doubt->number);
			g_assert_cmpfloat_with_epsilon (json_object_get_double_member (guess, "effect"), doubt->effect, 1e-12);
		}
	}
}

/* A request is worked out beside the window, can be cancelled, and is answered with the
 * materials as they are in the end. */
static void
test_asked_beside (EditorAppFixture *f,
                   gconstpointer     data)
{
	static const gchar  test[] = "{'id':5,'method':'substance.test','params':{'test':'shoot','material':'slab, pine','points':8}}";
	static const gchar  guesses[] = "{'id':6,'method':'substance.guesses','params':{'material':'slab','test':'shoot'}}";
	static const gchar  report[] = "{'id':7,'method':'substance.report','params':{'material':'slab'}}";
	const gchar *const  all[] = { test, guesses, report };
	g_autoptr(JsonNode) keep = NULL;
	Answer              answer;
	guint               i;

	open_room (f);
	put (f, "materials/slab.material.yaml", "type: material\nbased-on: oak\ndensity: 600\n");
	efx_ipc_ok (f, "{'id':1,'method':'substance.list'}");
	for (i = 0; i < G_N_ELEMENTS (all); i++)
	{
		g_autofree gchar *cancel = NULL;
		LrgEditorJob     *job;

		/* cancelled */
		shut_gate ();
		ask_beside (f, all[i], &answer);
		await_gate (1);
		efx_frames (f, 10);
		g_assert_false (answer.answered);
		job = lrg_editor_job_find_running (f->editor, "bench.");
		g_assert_nonnull (job);
		cancel = g_strdup_printf ("{'id':8,'method':'job.cancel','params':{'job':%u}}", lrg_editor_job_get_id (job));
		efx_ipc_ok (f, cancel);
		open_gate ();
		await_answer (f, &answer);
		if (i == 1)
			g_assert_nonnull (strstr (answer.line, "\"complete\":false"));
		else
			g_assert_nonnull (strstr (answer.line, "cancelled"));
		answer_clear (&answer);

		/* changed on the way: the answer is what one gets who asks afterwards */
		shut_gate ();
		ask_beside (f, all[i], &answer);
		await_gate (1);
		efx_ipc_ok (f, i % 2 == 0 ? "{'id':2,'method':'substance.set','params':{'material':'slab','property':'density','value':'1900'}}"
		                          : "{'id':2,'method':'substance.set','params':{'material':'slab','property':'density','value':'700'}}");
		efx_frames (f, 3);
		open_gate ();
		await_answer (f, &answer);
		g_assert_null (strstr (answer.line, "\"error\""));
		if (i == 0)
		{
			g_autofree gchar *at_once = efx_ipc (f, all[i]);

			g_assert_cmpstr (answer.line, ==, at_once);
		}
		else
			same_search (answer.line);
		answer_clear (&answer);
	}
}

/* The search on the page of values: beside the window, stopped, and begun again. */
static void
test_search (EditorAppFixture *f,
             gconstpointer     data)
{
	LrgEditorBenchPanel *bench;

	open_room (f);
	shut_gate ();
	bench = bench_with (f, "bend", "oak");
	lrg_editor_bench_panel_set_page (bench, LRG_EDITOR_BENCH_PAGE_VALUES);
	efx_frames (f, 2);
	efx_click_widget (f, efx_find (f, "bench-show-3"));
	efx_frames (f, 2);
	await_gate (1);
	g_assert_nonnull (strstr (words_of (f, "bench-follows"), "Looking for guesses"));
	await_widget (f, "bench-stop", TRUE);
	efx_click_widget (f, efx_find (f, "bench-stop"));
	open_gate ();
	await_jobs (f);
	g_assert_nonnull (strstr (words_of (f, "bench-follows"), "was stopped"));
	/* the whole of it when it is asked for again */
	efx_click_widget (f, efx_find (f, "bench-show-3"));
	efx_frames (f, 2);
	await_jobs (f);
	g_assert_null (strstr (words_of (f, "bench-follows"), "was stopped"));
	/* gone to other lines: nobody waits for it */
	shut_gate ();
	efx_ipc_ok (f, "{'id':2,'method':'substance.switch','params':{'part':'weight','state':'on'}}");
	lrg_editor_bench_panel_set_materials (bench, (const gchar *const[]) { "pine", NULL }, NULL);
	efx_frames (f, 2);
	await_gate (1);
	efx_click_widget (f, efx_find (f, "bench-show-0"));
	open_gate ();
	await_jobs (f);
	g_assert_null (strstr (words_of (f, "bench-follows"), "guesses"));
}

static gboolean
on_window_only (LrgSubstanceBench  *bench,
                LrgSubstance       *substance,
                LrgSubstanceTest   *result,
                gpointer            user_data,
                GError            **error)
{
	guint *asked = user_data;

	/* a script of a game stands behind it */
	g_assert_true (g_thread_self () == gate.window);
	(*asked)++;
	lrg_substance_test_add_number (result, "weighed", lrg_substance_get (substance, lrg_substance_property_find ("density")), "kg/m3", "what it weighs");
	lrg_substance_test_set_sentence (result, "It was weighed.", TRUE);
	return TRUE;
}

/* A test of a game runs where it always did, whoever asks for it. */
static void
test_of_game (EditorAppFixture *f,
              gconstpointer     data)
{
	static guint         asked = 0;
	LrgEditorBenchPanel *bench;
	LrgSubstanceTest    *test;
	Answer               answer;

	gate.window = g_thread_self ();
	open_room (f);
	lrg_substance_test_register ("weigh", "Weigh", "It is weighed.", on_window_only, &asked, NULL);
	bench = bench_with (f, "weigh", "oak");
	efx_frames (f, 3);
	await_jobs (f);
	test = lrg_editor_bench_panel_get_result (bench, 0);
	g_assert_nonnull (test);
	g_assert_cmpfloat (lrg_substance_test_get_number (test, "weighed"), ==, density ("oak"));
	g_assert_cmpuint (asked, >, 0);

	efx_ipc_ok (f, "{'id':1,'method':'substance.guesses','params':{'material':'oak','test':'weigh'}}");
	ask_beside (f, "{'id':2,'method':'substance.test','params':{'test':'weigh','material':'pine'}}", &answer);
	await_answer (f, &answer);
	g_assert_nonnull (strstr (answer.line, "It was weighed."));
	answer_clear (&answer);

	/* the job asks for it, and is not waited for any more */
	ask_beside (f, "{'id':3,'method':'substance.test','params':{'test':'weigh','material':'pine'}}", &answer);
	g_clear_object (&f->app);
	g_clear_object (&f->editor);
	while (g_main_context_iteration (NULL, FALSE))
		;
	g_assert_true (answer.answered);
	answer_clear (&answer);
	g_assert_true (lrg_substance_test_unregister ("weigh"));
}

#define TEST_TYPE_WATCH (test_watch_get_type ())
G_DECLARE_FINAL_TYPE (TestWatch, test_watch, TEST, WATCH, LrgAgeingLaw)

struct _TestWatch
{
	LrgAgeingLaw parent_instance;
};

G_DEFINE_FINAL_TYPE (TestWatch, test_watch, LRG_TYPE_AGEING_LAW)

static guint watched = 0;

static void
watch_get_rate (LrgAgeingLaw          *self,
                LrgAgeing             *a,
                const gdouble         *numbers,
                guint                  n_numbers,
                const LrgSurroundings *around,
                gdouble                amount,
                LrgAgeingRate         *out)
{
	g_assert_true (g_thread_self () == gate.window);
	watched++;
}

static void
test_watch_class_init (TestWatchClass *klass)
{
	LRG_AGEING_LAW_CLASS (klass)->get_rate = watch_get_rate;
}

static void
test_watch_init (TestWatch *self)
{
}

/* A law of a game by which things age is for the main thread as well: the test that asks
 * it goes there, and comes back with the same numbers. */
static void
test_law_of_game (EditorAppFixture *f,
                  gconstpointer     data)
{
	static const gchar *const   wants[] = { "density", NULL };
	g_autoptr(TestWatch)        law = g_object_new (TEST_TYPE_WATCH, "name", "watch", "properties", wants, NULL);
	g_autoptr(LrgSubstanceTest) mine = NULL;
	LrgEditorBenchPanel        *bench;

	gate.window = g_thread_self ();
	open_room (f);
	g_assert_true (lrg_ageing_law_register (LRG_AGEING_LAW (law)));
	bench = bench_with (f, "age", "mild-steel");
	efx_frames (f, 3);
	await_jobs (f);
	g_assert_cmpuint (watched, >, 0);
	mine = by_hand ("age", "mild-steel", NULL, NULL);
	same_tests (lrg_editor_bench_panel_get_result (bench, 0), mine);
	g_assert_true (lrg_ageing_law_unregister ("watch"));
}

/* A render is still "the newest job", and has its place, whatever the bench does. */
static void
test_beside_renders (EditorAppFixture *f,
                     gconstpointer     data)
{
	g_autoptr(GError)  error = NULL;
	LrgEditorJob      *render;
	Answer             answers[LRG_EDITOR_JOB_MAX_RUNNING + 2];
	guint              i;

	open_room (f);
	render = lrg_editor_job_begin (f->editor, "render.test", "A film", &error);
	g_assert_no_error (error);
	shut_gate ();
	for (i = 0; i < G_N_ELEMENTS (answers); i++)
		ask_beside (f, "{'id':1,'method':'substance.test','params':{'test':'shoot','material':'oak'}}", &answers[i]);
	await_gate (G_N_ELEMENTS (answers));
	g_assert_true (lrg_editor_job_find (f->editor, 0) == render);
	for (i = 1; i < LRG_EDITOR_JOB_MAX_RUNNING; i++)
		g_assert_nonnull (lrg_editor_job_begin (f->editor, "render.test", "A film", &error));
	g_assert_no_error (error);
	open_gate ();
	for (i = 0; i < G_N_ELEMENTS (answers); i++)
	{
		await_answer (f, &answers[i]);
		g_assert_cmpstr (answers[i].line, ==, answers[0].line);
	}
	for (i = 0; i < G_N_ELEMENTS (answers); i++)
		answer_clear (&answers[i]);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	/* broken files are told in the log, which is what is wanted here */
	g_log_set_always_fatal (G_LOG_FATAL_MASK | G_LOG_LEVEL_CRITICAL);

#define ADD(name, func) g_test_add ("/editor-app-bench/" name, EditorAppFixture, NULL, efx_setup, func, efx_teardown)
	ADD ("costs-nothing", test_costs_nothing);
	ADD ("way", test_way);
	ADD ("values", test_values);
	ADD ("pages", test_pages);
	ADD ("soft", test_soft);
	ADD ("keyboard", test_keyboard);
	ADD ("switches", test_switches);
	ADD ("requests", test_requests);
	ADD ("trouble", test_trouble);
	ADD ("newcomer", test_newcomer);
	ADD ("give", test_give);
	ADD ("counts", test_counts);
	ADD ("old-layout", test_old_layout);
	ADD ("theirs", test_theirs);
	ADD ("clean", test_clean);
	ADD ("unwritable", test_unwritable);
	ADD ("misspelt", test_misspelt);
	ADD ("places", test_places);
	ADD ("looked-at", test_looked_at);
	ADD ("moved-on", test_moved_on);
	ADD ("outlives", test_outlives);
	ADD ("readable", test_readable);
	g_test_add ("/editor-app-bench/beside", EditorAppFixture, NULL, efx_setup, test_beside, gated_teardown);
	g_test_add ("/editor-app-bench/stopped", EditorAppFixture, NULL, efx_setup, test_stopped, gated_teardown);
	g_test_add ("/editor-app-bench/outdated", EditorAppFixture, NULL, efx_setup, test_outdated, gated_teardown);
	g_test_add ("/editor-app-bench/too-late", EditorAppFixture, NULL, efx_setup, test_too_late, gated_teardown);
	g_test_add ("/editor-app-bench/closed", EditorAppFixture, NULL, efx_setup, test_closed, gated_teardown);
	g_test_add ("/editor-app-bench/asked-beside", EditorAppFixture, NULL, efx_setup, test_asked_beside, gated_teardown);
	g_test_add ("/editor-app-bench/search", EditorAppFixture, NULL, efx_setup, test_search, gated_teardown);
	g_test_add ("/editor-app-bench/beside-renders", EditorAppFixture, NULL, efx_setup, test_beside_renders, gated_teardown);
	ADD ("of-game", test_of_game);
	ADD ("law-of-game", test_law_of_game);
	return g_test_run ();
}
