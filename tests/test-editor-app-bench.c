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
	a = json_object_get_array_member (ask (f, "{'id':1,'method':'substance.guesses','params':{'material':'sea-glass','test':'bend'}}", &keep), "guesses");
	g_assert_nonnull (a);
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
	ADD ("keyboard", test_keyboard);
	ADD ("switches", test_switches);
	ADD ("requests", test_requests);
	ADD ("trouble", test_trouble);
	return g_test_run ();
}
