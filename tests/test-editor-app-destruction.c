/* test-editor-app-destruction.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The Destruction panel in lrgeditor (0.16 M7): it follows the selection,
 * Make Destructible and Preview through its actions, the Detonate tool
 * (the panel's own toggle and destruction.show), a press on the wall in
 * the viewport detonating it and playing it out (the panel's
 * viewport_press and a real click through the viewport), the sandbox's
 * revision moving so the viewport redraws, and the level untouched.
 */

#include "editor-app-fixture.h"
#include <math.h>

/* The panel, docked beside the inspector when the shell does not dock it. */
static LrgEditorDestructionPanel *
destruction_panel (EditorAppFixture *f)
{
	LrgEditorDestructionPanel *panel = lrg_editor_destruction_panel_find (f->app);

	if (panel == NULL)
	{
		LrgDockPanel *dock = lrg_dock_panel_new (LRG_EDITOR_DESTRUCTION_PANEL_ID, "Destruction");

		panel = lrg_editor_destruction_panel_new (f->app);
		lrg_dock_panel_set_child (dock, LRG_WIDGET (panel));
		g_object_unref (panel);
		lrg_editor_app_add_panel (f->app, dock, "tab:inspector");
	}
	efx_frames (f, 2);
	g_assert_true (lrg_editor_destruction_panel_find (f->app) == panel);
	return panel;
}

/* The shell's viewport split (or one the test installs: headless shells
 * have none). */
static void
fx_split (EditorAppFixture *f,
          LrgWidget       **old_panel)
{
	LrgDockPanel           *dock;
	LrgEditorViewportSplit *split;

	*old_panel = NULL;
	if (efx_find (f, "viewport-split") != NULL)
		return;
	dock = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), "viewport");
	g_assert_nonnull (dock);
	*old_panel = g_object_ref (lrg_dock_panel_get_child (dock));
	split = lrg_editor_viewport_split_new (f->app);
	lrg_dock_panel_set_child (dock, LRG_WIDGET (split));
	g_object_unref (split);
	efx_frames (f, 3);
}

/* A perspective camera 9 m in front of the wall, looking at its middle. */
static void
camera_front (EditorAppFixture *f)
{
	LrgEditorViewState  *vs = lrg_editor_app_get_view_state (f->app);
	LrgEditorViewCamera *cam = lrg_editor_view_state_get_camera (vs, 0);

	cam->view.orthographic = FALSE;
	cam->view_2d = FALSE;
	cam->view.position[0] = 0.0f;
	cam->view.position[1] = 1.5f;
	cam->view.position[2] = 9.0f;
	cam->view.target[0] = 0.0f;
	cam->view.target[1] = 1.5f;
	cam->view.target[2] = 0.0f;
	cam->view.up[0] = 0.0f;
	cam->view.up[1] = 1.0f;
	cam->view.up[2] = 0.0f;
	lrg_editor_view_state_camera_changed (vs, 0);
	efx_frames (f, 2);
}

/* A project, a level and a 2 x 3 x 0.4 m wall standing on y = 0,
 * selected. */
static LrgNode *
wall_level (EditorAppFixture *f)
{
	g_autoptr(GError)   error = NULL;
	g_autoptr(JsonNode) r = NULL;
	LrgNode            *node;

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Demolition", &error));
	g_assert_no_error (error);
	lrg_editor_new_level (f->editor, "site");
	r = efx_ipc_result (f, "{'id':1,'method':'node.create','params':{'name':'Wall','primitive':'cube',"
	                       "'location':[0,1.5,0]}}");
	node = lrg_editor_find_node (f->editor, "Wall");
	g_assert_nonnull (node);
	lrg_node_set_scale_xyz (node, 2.0f, 3.0f, 0.4f);
	lrg_editor_select (f->editor, node, FALSE);
	efx_frames (f, 2);
	return node;
}

static gboolean
run_action (EditorAppFixture *f,
            const gchar      *id)
{
	return lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), id);
}

/* The panel follows the selection: Make Destructible for a plain node,
 * the settings once it has the component; Preview starts the sandbox. */
static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	LrgNode                   *node = wall_level (f);
	LrgEditorDestructionPanel *panel = destruction_panel (f);
	LrgEditorDestruction      *d = lrg_editor_destruction_get (f->editor);
	g_autoptr(JsonNode)        r = NULL;

	g_assert_nonnull (efx_find (f, "destruction-panel"));
	g_assert_cmpint (lrg_editor_destruction_node_component (f->editor, node), ==, -1);
	g_assert_true (run_action (f, "destruction.make"));
	efx_frames (f, 2);
	g_assert_cmpint (lrg_editor_destruction_node_component (f->editor, node), >=, 0);

	g_assert_true (run_action (f, "destruction.preview"));
	efx_frames (f, 2);
	g_assert_true (lrg_editor_destruction_is_active (d));
	g_assert_cmpstr (lrg_editor_destruction_get_node_guid (d), ==, lrg_node_get_guid (node));

	/* the tool: the panel's toggle, the action and destruction.show */
	g_assert_false (lrg_editor_destruction_panel_get_detonate (panel));
	lrg_editor_destruction_panel_set_detonate (panel, TRUE);
	g_assert_true (lrg_editor_destruction_panel_get_detonate (panel));
	g_assert_true (run_action (f, "destruction.detonate-tool"));
	g_assert_false (lrg_editor_destruction_panel_get_detonate (panel));
	r = efx_ipc_result (f, "{'id':2,'method':'destruction.show','params':{'detonate':true}}");
	g_assert_true (json_object_get_boolean_member (json_node_get_object (r), "detonate"));
	g_assert_true (json_object_get_boolean_member (json_node_get_object (r), "previewing"));
	g_assert_true (lrg_editor_destruction_panel_get_detonate (panel));

	/* Bake: fractures/<safe name>-<guid8>.rfracture in the project */
	{
		g_autofree gchar *expect = g_strdup_printf ("fractures/Wall-%.8s.rfracture", lrg_node_get_guid (node));
		g_autofree gchar *full = g_build_filename (f->project, expect, NULL);
		gint              index = lrg_editor_destruction_node_component (f->editor, node);
		const GValue     *v;

		g_assert_true (run_action (f, "destruction.bake"));
		efx_frames (f, 2);
		g_assert_true (g_file_test (full, G_FILE_TEST_EXISTS));
		v = lrg_component_desc_get_value (g_ptr_array_index (lrg_node_get_components (node), (guint) index),
		                                  "fracture-path");
		g_assert_cmpstr (g_value_get_string (v), ==, expect);
		/* the preview reads it from the project, wherever the cwd is */
		g_assert_cmpstr (lrg_editor_destruction_get_project_dir (d), !=, NULL);
		g_assert_true (lrg_editor_destruction_is_active (d));
	}

	g_assert_true (run_action (f, "destruction.preview"));   /* toggles it off */
	efx_frames (f, 2);
	g_assert_false (lrg_editor_destruction_is_active (d));
}

/* A press on the wall with the tool on detonates there and plays it out;
 * the revision moves every step; the level's node is untouched. */
static void
test_viewport (EditorAppFixture *f,
               gconstpointer     data)
{
	LrgNode                   *node = wall_level (f);
	LrgEditorDestructionPanel *panel = destruction_panel (f);
	LrgEditorDestruction      *d = lrg_editor_destruction_get (f->editor);
	LrgDestructibleMesh       *mesh;
	g_autoptr(LrgWidget)       old = NULL;
	LrgEditorView              view;
	const gfloat               middle[3] = { 0.0f, 0.8f, 0.2f };
	gfloat                     u;
	gfloat                     v;
	gfloat                     rx, ry, rw, rh;
	guint                      total;
	guint64                    rev;
	guint                      undo;

	fx_split (f, &old);
	camera_front (f);
	g_assert_true (run_action (f, "destruction.make"));
	g_assert_true (run_action (f, "destruction.preview"));
	efx_frames (f, 2);
	mesh = lrg_editor_destruction_get_mesh (d);
	g_assert_nonnull (mesh);
	total = lrg_destructible_mesh_get_chunk_count (mesh);
	undo = lrg_editor_get_undo_count (f->editor);

	lrg_editor_view_state_get_view (lrg_editor_app_get_view_state (f->app), 0, &view);
	g_assert_true (lrg_editor_view_project (&view, middle, &u, &v, NULL));

	/* the tool off: a press is not the panel's */
	g_assert_false (lrg_editor_destruction_panel_viewport_press (panel, &view, u, v));

	/* on: a big blast at the wall's middle */
	lrg_editor_destruction_panel_set_detonate (panel, TRUE);
	g_assert_true (efx_find (f, "destruction-size-up") != NULL);
	rev = lrg_editor_destruction_get_revision (d);
	g_assert_true (lrg_editor_destruction_panel_viewport_press (panel, &view, u, v));
	g_assert_true (lrg_editor_destruction_get_playing (d));
	efx_frames (f, 30);
	g_assert_cmpuint (lrg_editor_destruction_get_revision (d), >, rev + 20);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (lrg_editor_destruction_get_mesh (d),
	                                                      LRG_DESTRUCTION_CHUNK_ATTACHED), <, total);

	/* a miss (the sky) still belongs to the tool and changes nothing */
	lrg_editor_destruction_set_playing (d, FALSE);
	{
		guint64 before = lrg_editor_destruction_get_revision (d);
		guint   attached = lrg_destructible_mesh_count_chunks (lrg_editor_destruction_get_mesh (d),
		                                                       LRG_DESTRUCTION_CHUNK_ATTACHED);

		g_assert_true (lrg_editor_destruction_panel_viewport_press (panel, &view, 1.0f, 1.0f));
		g_assert_cmpuint (lrg_destructible_mesh_count_chunks (lrg_editor_destruction_get_mesh (d),
		                                                      LRG_DESTRUCTION_CHUNK_ATTACHED), ==, attached);
		/* only the panel's playing toggle moved the revision */
		g_assert_cmpuint (lrg_editor_destruction_get_revision (d), <=, before + 1);
	}

	/* restore, then a real click through the viewport does the same */
	g_assert_true (run_action (f, "destruction.restore"));
	lrg_editor_destruction_set_playing (d, FALSE);
	efx_frames (f, 2);
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (lrg_editor_destruction_get_mesh (d),
	                                                      LRG_DESTRUCTION_CHUNK_ATTACHED), ==, total);
	efx_viewport_rect (f, &rx, &ry, &rw, &rh);
	efx_click (f, rx + u * rw / view.width, ry + v * rh / view.height);
	efx_frames (f, 30);
	g_assert_true (lrg_editor_destruction_get_playing (d));
	g_assert_cmpuint (lrg_destructible_mesh_count_chunks (lrg_editor_destruction_get_mesh (d),
	                                                      LRG_DESTRUCTION_CHUNK_ATTACHED), <, total);

	/* the level never changed: no undo steps, the node stands as it was,
	 * and the selection stayed */
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo);
	g_assert_true (lrg_editor_find_node (f->editor, "Wall") == node);
	g_assert_true (lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor)) == node);
	lrg_editor_destruction_stop (d);
	efx_frames (f, 1);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add ("/editor-app/destruction/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	g_test_add ("/editor-app/destruction/viewport", EditorAppFixture, NULL, efx_setup, test_viewport,
	            efx_teardown);
	return g_test_run ();
}
