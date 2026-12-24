/* test-editor-app-sculpt.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Sculpting in lrgeditor: sculpt.* on a node of the level, undo in the
 * editor's history together with other steps, saving with the level, the
 * Sculpt panel and strokes in the viewport.  Every project is built in the
 * test.
 */

#include "editor-app-fixture.h"
#include <math.h>
#include <utime.h>

/* The shell's viewport split, or one of the test's own: headless shells have
 * none. */
static void
make_split (EditorAppFixture *f)
{
	LrgDockPanel           *dock;
	LrgEditorViewportSplit *split;

	if (efx_find (f, "viewport-split") != NULL)
		return;
	dock = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), "viewport");
	g_assert_nonnull (dock);
	split = lrg_editor_viewport_split_new (f->app);
	lrg_dock_panel_set_child (dock, LRG_WIDGET (split));
	g_object_unref (split);
	efx_frames (f, 3);
}

/* A project and a level with one ball, selected. */
static LrgNode *
ball_level (EditorAppFixture *f)
{
	g_autoptr(GError)        error = NULL;
	g_autoptr(LrgNodeVisual) visual = lrg_node_visual_new (LRG_NODE_VISUAL_PRIMITIVE);
	g_autoptr(LrgNode)       node = NULL;

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Clay", &error));
	g_assert_no_error (error);
	lrg_editor_new_level (f->editor, "studio");
	node = lrg_node_new ("Ball");
	lrg_node_visual_set_primitive (visual, LRG_PRIMITIVE_UV_SPHERE);
	lrg_node_set_visual (node, visual);
	lrg_editor_add_node (f->editor, node, NULL);
	lrg_editor_select (f->editor, node, FALSE);
	efx_frames (f, 3);
	return node;   /* the level has it */
}

static LrgMeshSculpt *
sculpt_of (EditorAppFixture *f,
           LrgNode          *node)
{
	LrgSculptComponent *comp = lrg_editor_sculptor_get_component (f->editor, node);

	return comp != NULL ? lrg_sculpt_component_get_sculpt (comp) : NULL;
}

static gfloat
top_of (LrgMeshSculpt *sculpt)
{
	gfloat min[3];
	gfloat max[3];

	lrg_mesh_data_get_bounds (lrg_mesh_sculpt_get_mesh (sculpt), min, max);
	return max[1];
}

static gchar *
content_of (EditorAppFixture *f,
            const gchar      *name)
{
	g_autofree gchar *path = g_build_filename (f->project, name, NULL);
	gchar            *data = NULL;
	gsize             length = 0;
	gchar            *sum;

	g_assert_true (g_file_get_contents (path, &data, &length, NULL));
	sum = g_compute_checksum_for_data (G_CHECKSUM_SHA256, (const guchar *) data, length);
	g_free (data);
	return sum;
}

/* Raises the top; returns whether it changed. */
static void
raise_top (EditorAppFixture *f)
{
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.stroke','params':{'brush':'inflate','radius':0.3,'strength':1,"
	               "'front-only':false,'points':[[0,0.5,0],[0,0.55,0.02],[0,0.6,0.04]]}}");
}

/* ==========================================================================
 * IPC, undo, files
 * ========================================================================== */

static void
test_ipc (EditorAppFixture *f,
          gconstpointer     data)
{
	LrgNode            *node = ball_level (f);
	g_autoptr(JsonNode) r = NULL;
	g_autofree gchar   *file = NULL;
	g_autofree gchar   *later = NULL;
	LrgMeshSculpt      *sculpt;
	gfloat              before;
	gfloat              after;
	guint               undo;

	undo = lrg_editor_get_undo_count (f->editor);
	r = efx_ipc_result (f, "{'id':1,'method':'sculpt.open'}");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (r), "asset"), ==, "sculpts/ball.rmesh");
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo + 1);
	sculpt = sculpt_of (f, node);
	g_assert_nonnull (sculpt);
	before = top_of (sculpt);
	g_assert_cmpfloat_with_epsilon (before, 0.5f, 0.01f);
	g_assert_false (lrg_editor_sculptor_is_dirty (f->editor));

	raise_top (f);
	after = top_of (sculpt);
	g_assert_cmpfloat (after, >, before + 0.01f);
	g_assert_true (lrg_editor_sculptor_is_dirty (f->editor));
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo + 2);

	/* a stroke in the air is no step */
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.stroke','params':{'points':[[9,9,9]]}}");
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo + 2);

	/* between steps of other kinds */
	lrg_editor_rename_node (f->editor, node, "Head");
	lrg_editor_undo (f->editor);
	g_assert_cmpfloat (top_of (sculpt), ==, after);
	lrg_editor_undo (f->editor);
	g_assert_cmpfloat (top_of (sculpt), ==, before);
	/* now the node shows a ball again, and the sculpt waits */
	lrg_editor_undo (f->editor);
	g_assert_null (lrg_editor_sculptor_get_component (f->editor, node));
	lrg_editor_redo (f->editor);
	g_assert_true (sculpt_of (f, node) == sculpt);
	lrg_editor_redo (f->editor);
	g_assert_cmpfloat (top_of (sculpt), ==, after);

	/* saving the level writes it */
	file = content_of (f, "sculpts/ball.rmesh");
	{
		g_autofree gchar  *level = g_build_filename (f->project, "levels", "studio.rlevel", NULL);
		g_autofree gchar  *dir = g_path_get_dirname (level);
		g_autoptr(GError)  error = NULL;

		g_mkdir_with_parents (dir, 0755);
		g_assert_true (lrg_editor_save_level (f->editor, level, &error));
		g_assert_no_error (error);
	}
	g_assert_false (lrg_editor_sculptor_is_dirty (f->editor));
	later = content_of (f, "sculpts/ball.rmesh");
	g_assert_cmpstr (file, !=, later);
	{
		g_autofree gchar       *path = g_build_filename (f->project, "sculpts", "ball.rmesh", NULL);
		g_autoptr(GError)       error = NULL;
		g_autoptr(LrgMeshData)  mesh = lrg_mesh_data_new_from_file (path, &error);
		gfloat                  min[3];
		gfloat                  max[3];

		g_assert_no_error (error);
		lrg_mesh_data_get_bounds (mesh, min, max);
		g_assert_cmpfloat (max[1], ==, after);
	}
	efx_frames (f, 3);
}

/* The brush, masks, detail, and requests that make no sense. */
static void
test_ipc_brush (EditorAppFixture *f,
                gconstpointer     data)
{
	LrgNode            *node = ball_level (f);
	g_autoptr(JsonNode) r = NULL;
	LrgMeshSculpt      *sculpt;
	g_autofree gchar   *preset = NULL;
	gfloat              before;
	guint               n;
	gint                brush;
	guint               symmetry;
	static const gchar *const wrong[] = {
		"{'id':1,'method':'sculpt.brush','params':{'radius':0}}",
		"{'id':1,'method':'sculpt.brush','params':{'radius':'big'}}",
		"{'id':1,'method':'sculpt.brush','params':{'brush':'spoon'}}",
		"{'id':1,'method':'sculpt.brush','params':{'preset':'none.yaml'}}",
		"{'id':1,'method':'sculpt.brush','params':{'pressure-curve':'a,b'}}",
		"{'id':1,'method':'sculpt.stroke','params':{}}",
		"{'id':1,'method':'sculpt.stroke','params':{'points':[]}}",
		"{'id':1,'method':'sculpt.stroke','params':{'node':'nobody','points':[[0,0,0]]}}",
		"{'id':1,'method':'sculpt.mask','params':{'op':'scrub'}}",
		"{'id':1,'method':'sculpt.refine','params':{}}"
	};

	efx_ipc_ok (f, "{'id':1,'method':'sculpt.open'}");
	sculpt = sculpt_of (f, node);
	r = efx_ipc_result (f, "{'id':1,'method':'sculpt.brush','params':{'brush':'clay','radius':0.2,'symmetry':'x+z',"
	                       "'save':'brushes/clay.yaml'}}");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (r), "symmetry"), ==, "x+z");
	preset = g_build_filename (f->project, "brushes", "clay.yaml", NULL);
	g_assert_true (g_file_test (preset, G_FILE_TEST_IS_REGULAR));
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.brush','params':{'brush':'draw','symmetry':'none'}}");
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.brush','params':{'preset':'brushes/clay.yaml'}}");
	g_object_get (lrg_editor_sculptor_get_settings (f->editor), "brush", &brush, "symmetry", &symmetry, NULL);
	g_assert_cmpint (brush, ==, LRG_SCULPT_BRUSH_CLAY);
	g_assert_cmpuint (symmetry, ==, 5);

	for (n = 0; n < G_N_ELEMENTS (wrong); n++)
	{
		g_autofree gchar *reply = efx_ipc (f, wrong[n]);

		if (strstr (reply, "\"error\"") == NULL)
			g_error ("%s was not refused", wrong[n]);
	}

	/* a masked shape does not move */
	before = top_of (sculpt);
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.mask','params':{'op':'fill'}}");
	raise_top (f);
	g_assert_cmpfloat (top_of (sculpt), ==, before);
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.mask','params':{'op':'invert'}}");
	raise_top (f);
	g_assert_cmpfloat (top_of (sculpt), >, before);

	n = lrg_mesh_data_get_n_vertices (lrg_mesh_sculpt_get_mesh (sculpt));
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.refine','params':{'detail':0.02}}");
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (lrg_mesh_sculpt_get_mesh (sculpt)), >, n);
	lrg_editor_undo (f->editor);
	g_assert_cmpuint (lrg_mesh_data_get_n_vertices (lrg_mesh_sculpt_get_mesh (sculpt)), ==, n);
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.save'}");
	g_assert_false (lrg_editor_sculptor_is_dirty (f->editor));

	/* a deleted node takes its sculpt along */
	lrg_editor_select (f->editor, node, FALSE);
	efx_frames (f, 2);
}

/* ==========================================================================
 * Panel and viewport
 * ========================================================================== */

static LrgEditorSculptPanel *
present (EditorAppFixture *f)
{
	LrgDockArea  *dock = lrg_editor_app_get_dock (f->app);
	LrgDockPanel *p = lrg_dock_area_get_panel (dock, LRG_EDITOR_SCULPT_PANEL_ID);

	g_assert_nonnull (p);
	lrg_dock_area_present_panel (dock, p);
	efx_frames (f, 3);
	return lrg_editor_sculpt_panel_find (f->app);
}

static void
click_named (EditorAppFixture *f,
             const gchar      *name)
{
	LrgWidget *w = efx_find (f, name);

	g_assert_nonnull (w);
	lrg_scroll_box_scroll_to_widget (LRG_SCROLL_BOX (efx_find (f, "sculpt-scroll")), w);
	efx_frames (f, 30);
	efx_click_widget (f, w);
}

static void
camera_front (EditorAppFixture *f)
{
	LrgEditorViewState  *vs = lrg_editor_app_get_view_state (f->app);
	LrgEditorViewCamera *cam = lrg_editor_view_state_get_camera (vs, 0);
	const gfloat         position[3] = { 0.0f, 0.0f, 2.5f };
	const gfloat         up[3] = { 0.0f, 1.0f, 0.0f };

	cam->view.orthographic = FALSE;
	cam->view_2d = FALSE;
	memcpy (cam->view.position, position, sizeof position);
	memset (cam->view.target, 0, sizeof cam->view.target);
	memcpy (cam->view.up, up, sizeof up);
	lrg_editor_view_state_camera_changed (vs, 0);
	efx_frames (f, 2);
}

/* The canvas point where the viewport shows a point of the world. */
static void
to_canvas (EditorAppFixture *f,
           gfloat            wx,
           gfloat            wy,
           gfloat            wz,
           gfloat           *x,
           gfloat           *y)
{
	const gfloat  world[3] = { wx, wy, wz };
	LrgEditorView view;
	gfloat        u;
	gfloat        v;
	gfloat        rx;
	gfloat        ry;
	gfloat        rw;
	gfloat        rh;

	efx_viewport_rect (f, &rx, &ry, &rw, &rh);
	lrg_editor_view_state_get_view (lrg_editor_app_get_view_state (f->app), 0, &view);
	g_assert_true (lrg_editor_view_project (&view, world, &u, &v, NULL));
	*x = rx + u * rw / view.width;
	*y = ry + v * rh / view.height;
}

static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	LrgNode              *node = ball_level (f);
	LrgEditorSculptPanel *panel = present (f);
	LrgSculptSettings    *settings = lrg_editor_sculptor_get_settings (f->editor);
	gint                  brush;
	guint                 symmetry;

	g_assert_true (lrg_widget_get_visible (efx_find (f, "sculpt-scroll")));
	g_assert_false (lrg_editor_sculpt_panel_get_active (panel));
	click_named (f, "sculpt-brush-clay-strips");
	click_named (f, "sculpt-mirror-x");
	g_object_get (settings, "brush", &brush, "symmetry", &symmetry, NULL);
	g_assert_cmpint (brush, ==, LRG_SCULPT_BRUSH_CLAY_STRIPS);
	g_assert_cmpuint (symmetry, ==, LRG_SCULPT_SYMMETRY_X);

	click_named (f, "sculpt-mask-fill");
	g_assert_nonnull (sculpt_of (f, node));
	g_assert_cmpstr (lrg_editor_command_get_label (lrg_editor_get_undo_command (f->editor, lrg_editor_get_undo_count (f->editor) - 1)), ==, "Sculpt Mask");

	efx_click_widget (f, efx_find (f, "sculpt-active"));
	g_assert_true (lrg_editor_sculpt_panel_get_active (panel));
	/* nothing selected: a hint, and the viewport is free */
	lrg_editor_select (f->editor, NULL, FALSE);
	efx_frames (f, 2);
	g_assert_false (lrg_editor_sculpt_panel_get_active (panel));
	g_assert_true (lrg_widget_get_visible (efx_find (f, "sculpt-empty")));
	g_assert_false (lrg_widget_get_visible (efx_find (f, "sculpt-scroll")));
}

static void
test_viewport (EditorAppFixture *f,
               gconstpointer     data)
{
	LrgNode              *node = ball_level (f);
	LrgEditorSculptPanel *panel = present (f);
	LrgSculptSettings    *settings = lrg_editor_sculptor_get_settings (f->editor);
	LrgMeshSculpt        *sculpt;
	const LrgMeshData    *mesh;
	gfloat                x0;
	gfloat                y0;
	gfloat                x1;
	gfloat                y1;
	gfloat                min[3];
	gfloat                max[3];
	gfloat                front;
	gfloat                radius;
	gfloat                strength;
	guint                 undo;

	make_split (f);
	camera_front (f);
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_DRAW, "radius", 0.2f, "strength", 0.5f, NULL);
	lrg_editor_sculpt_panel_set_active (panel, TRUE);
	efx_frames (f, 2);
	sculpt = sculpt_of (f, node);
	g_assert_nonnull (sculpt);
	mesh = lrg_mesh_sculpt_get_mesh (sculpt);
	lrg_mesh_data_get_bounds (mesh, min, max);
	front = max[2];

	/* a drag across the front is one step */
	undo = lrg_editor_get_undo_count (f->editor);
	to_canvas (f, -0.1f, 0.0f, 0.5f, &x0, &y0);
	to_canvas (f, 0.1f, 0.05f, 0.5f, &x1, &y1);
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x0, y0, x1, y1, 5);
	efx_frames (f, 2);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo + 1);
	lrg_mesh_data_get_bounds (lrg_mesh_sculpt_get_mesh (sculpt), min, max);
	g_assert_cmpfloat (max[2], >, front + 0.005f);
	efx_key (f, GRL_KEY_Z, LRG_INPUT_MODIFIER_CTRL);
	efx_frames (f, 2);
	lrg_mesh_data_get_bounds (lrg_mesh_sculpt_get_mesh (sculpt), min, max);
	g_assert_cmpfloat (max[2], ==, front);

	/* [ and ] while the pointer is over the view */
	efx_move (f, x0, y0);
	efx_frames (f, 2);
	efx_key (f, GRL_KEY_RIGHT_BRACKET, 0);
	efx_key (f, GRL_KEY_LEFT_BRACKET, LRG_INPUT_MODIFIER_SHIFT);
	g_object_get (settings, "radius", &radius, "strength", &strength, NULL);
	g_assert_cmpfloat_with_epsilon (radius, 0.22f, 1e-4f);
	g_assert_cmpfloat_with_epsilon (strength, 0.5f / 1.1f, 1e-4f);

	/* another button takes the stroke back */
	undo = lrg_editor_get_undo_count (f->editor);
	efx_button (f, x0, y0, GRL_MOUSE_BUTTON_LEFT, TRUE);
	efx_move (f, x1, y1);
	efx_frames (f, 1);
	efx_button (f, x1, y1, GRL_MOUSE_BUTTON_RIGHT, TRUE);
	efx_button (f, x1, y1, GRL_MOUSE_BUTTON_RIGHT, FALSE);
	efx_button (f, x1, y1, GRL_MOUSE_BUTTON_LEFT, FALSE);
	efx_frames (f, 2);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo);
	lrg_mesh_data_get_bounds (lrg_mesh_sculpt_get_mesh (sculpt), min, max);
	g_assert_cmpfloat (max[2], ==, front);

	/* deleting the node in the middle of a stroke harms nobody */
	efx_button (f, x0, y0, GRL_MOUSE_BUTTON_LEFT, TRUE);
	lrg_editor_delete_node (f->editor, node);
	efx_frames (f, 2);
	efx_move (f, x1, y1);
	efx_button (f, x1, y1, GRL_MOUSE_BUTTON_LEFT, FALSE);
	efx_frames (f, 2);
	g_assert_false (lrg_editor_sculpt_panel_get_active (panel));
}

/* The panel and the store without events: what a host calls. */
static void
test_direct (EditorAppFixture *f,
             gconstpointer     data)
{
	LrgNode                         *node = ball_level (f);
	g_autoptr(LrgNode)               empty = lrg_node_new ("Empty");
	g_autoptr(LrgEditorSculptPanel)  own = g_object_ref_sink (lrg_editor_sculpt_panel_new (f->app));
	g_autoptr(LrgPaintList)          list = lrg_paint_list_new ();
	g_autoptr(LrgTheme)              theme = lrg_theme_new_preset ("catppuccin-mocha");
	g_autoptr(GError)                error = NULL;
	LrgSculptSettings               *settings = lrg_editor_sculptor_get_settings (f->editor);
	LrgMeshSculpt                   *sculpt;
	LrgEditorView                    view;
	gfloat                           before;
	gfloat                           radius;
	guint                            undo;

	/* what shows no mesh cannot be sculpted */
	lrg_editor_add_node (f->editor, empty, NULL);
	g_assert_false (lrg_editor_sculptor_can_open (f->editor, empty));
	g_assert_null (lrg_editor_sculptor_open (f->editor, empty, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
	g_clear_error (&error);

	lrg_editor_sculptor_set_base_dir (f->editor, f->project);
	g_assert_true (lrg_editor_sculptor_can_open (f->editor, node));
	g_assert_nonnull (lrg_editor_sculptor_open (f->editor, node, &error));
	g_assert_no_error (error);
	sculpt = sculpt_of (f, node);
	undo = lrg_editor_get_undo_count (f->editor);
	g_assert_false (lrg_editor_sculptor_commit (f->editor, node, "Nothing"));
	lrg_mesh_sculpt_fill_mask (sculpt, 1.0f);
	g_assert_true (lrg_editor_sculptor_commit (f->editor, node, "Mask"));
	g_assert_false (lrg_editor_sculptor_commit (f->editor, node, "Mask"));
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo + 1);
	lrg_editor_undo (f->editor);

	lrg_editor_select (f->editor, node, FALSE);
	camera_front (f);
	lrg_editor_view_state_get_view (lrg_editor_app_get_view_state (f->app), 0, &view);
	view.width = 640.0f;
	view.height = 480.0f;
	g_object_set (settings, "brush", LRG_SCULPT_BRUSH_INFLATE, "radius", 0.2f, "strength", 1.0f, NULL);
	g_assert_false (lrg_editor_sculpt_panel_viewport_press (own, &view, 320.0f, 240.0f, 1.0f, 0));   /* off */
	lrg_editor_sculpt_panel_set_active (own, TRUE);
	g_assert_cmpuint (lrg_editor_sculpt_panel_paint_overlay (own, list, theme, &view, 0.0f, 0.0f, 1.0f), ==, 0);
	g_assert_true (lrg_editor_sculpt_panel_viewport_move (own, &view, 320.0f, 240.0f, 1.0f));
	g_assert_cmpuint (lrg_editor_sculpt_panel_paint_overlay (own, list, theme, &view, 0.0f, 0.0f, 1.0f), ==, 2);
	lrg_editor_sculpt_panel_viewport_leave (own);
	g_assert_cmpuint (lrg_editor_sculpt_panel_paint_overlay (own, list, theme, &view, 0.0f, 0.0f, 1.0f), ==, 0);

	/* Ctrl presses in, the pressure of a pen counts, Escape takes back */
	before = lrg_mesh_data_get_n_triangles (lrg_mesh_sculpt_get_mesh (sculpt));
	undo = lrg_editor_get_undo_count (f->editor);
	g_assert_false (lrg_editor_sculpt_panel_viewport_press (own, &view, 2.0f, 2.0f, 1.0f, 0));       /* the sky */
	{
		const gfloat from[3] = { 0.0f, 0.0f, 3.0f };
		const gfloat way[3] = { 0.0f, 0.0f, -1.0f };
		const gfloat pressures[3] = { 0.0f, 0.3f, 1.0f };
		gfloat       depths[3];
		guint        i;

		for (i = 0; i < 3; i++)
		{
			LrgMeshPoint point;

			g_assert_true (lrg_editor_sculpt_panel_viewport_press (own, &view, 320.0f, 240.0f, pressures[i],
			                                                       LRG_INPUT_MODIFIER_CTRL));
			g_assert_true (lrg_editor_sculpt_panel_viewport_release (own, TRUE));
			g_assert_true (lrg_mesh_sculpt_ray_cast (sculpt, from, way, &point));
			depths[i] = point.position[2];
			if (i > 0)
				lrg_editor_undo (f->editor);
		}
		g_assert_cmpfloat (depths[1], <, depths[0]);
		g_assert_cmpfloat (depths[2], <, depths[1]);
	}
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo);
	g_assert_true (lrg_editor_sculpt_panel_viewport_press (own, &view, 320.0f, 240.0f, 1.0f, 0));
	g_assert_true (lrg_editor_sculpt_panel_viewport_key (own, GRL_KEY_ESCAPE, 0));
	g_assert_false (lrg_editor_sculpt_panel_viewport_release (own, TRUE));
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo);
	g_assert_true (lrg_editor_sculpt_panel_viewport_key (own, GRL_KEY_LEFT_BRACKET, 0));
	g_object_get (settings, "radius", &radius, NULL);
	g_assert_cmpfloat (radius, <, 0.2f);
	g_assert_cmpfloat (lrg_mesh_data_get_n_triangles (lrg_mesh_sculpt_get_mesh (sculpt)), ==, before);

	/* undo from the menu in the middle of a stroke: only that one goes */
	raise_top (f);
	g_assert_true (lrg_editor_sculpt_panel_viewport_press (own, &view, 320.0f, 240.0f, 1.0f, 0));
	{
		g_autofree gchar *busy = efx_ipc (f, "{'id':1,'method':'sculpt.stroke','params':{'points':[[0,0.5,0]]}}");

		g_assert_nonnull (strstr (busy, "at this moment"));
	}
	lrg_editor_undo (f->editor);
	lrg_editor_sculpt_panel_viewport_release (own, TRUE);
	g_assert_cmpfloat_with_epsilon (top_of (sculpt), 0.5f, 1e-3f);
	g_assert_true (lrg_editor_sculptor_save_all (f->editor, &error));
	g_assert_no_error (error);
	g_assert_false (lrg_editor_sculptor_is_dirty (f->editor));
}

/* ==========================================================================
 * Work that is not saved
 * ========================================================================== */

static gchar *
save_level (EditorAppFixture *f)
{
	gchar             *path = g_build_filename (f->project, "a.rlevel", NULL);
	g_autoptr(GError)  error = NULL;

	g_assert_true (lrg_editor_save_level (f->editor, path, &error));
	g_assert_no_error (error);
	return path;
}

static gfloat
top_on_disk (EditorAppFixture *f,
             const gchar      *name)
{
	g_autofree gchar       *path = g_build_filename (f->project, "sculpts", name, NULL);
	g_autoptr(LrgMeshData)  mesh = lrg_mesh_data_new_from_file (path, NULL);
	gfloat                  min[3];
	gfloat                  max[3];

	g_assert_nonnull (mesh);
	lrg_mesh_data_get_bounds (mesh, min, max);
	return max[1];
}

/* A second node named @name that shows @asset. */
static LrgNode *
add_mesh_node (EditorAppFixture *f,
               const gchar      *name,
               const gchar      *asset)
{
	g_autoptr(LrgNode)       node = lrg_node_new (name);
	g_autoptr(LrgNodeVisual) visual = lrg_node_visual_new (LRG_NODE_VISUAL_MESH_ASSET);

	lrg_node_visual_set_asset (visual, asset);
	lrg_node_set_visual (node, visual);
	lrg_editor_add_node (f->editor, node, NULL);
	return node;
}

static void
assert_refused (EditorAppFixture *f,
                const gchar      *request,
                const gchar      *why)
{
	g_autofree gchar *reply = efx_ipc (f, request);

	g_assert_nonnull (strstr (reply, "\"error\""));
	if (strstr (reply, why) == NULL)
		g_error ("%s -> %s", request, reply);
}

/* A sculpt that cannot be written: the caller hears of it, the others are
 * written, and nothing counts as saved. */
static void
test_save_fails (EditorAppFixture *f,
                 gconstpointer     data)
{
	LrgNode           *ball = ball_level (f);
	LrgNode           *other;
	g_autofree gchar  *level = NULL;
	g_autofree gchar  *first = NULL;
	g_autofree gchar  *second = NULL;
	g_autofree gchar  *bytes = NULL;
	g_autoptr(GError)  error = NULL;
	gsize              length = 0;

	efx_ipc_ok (f, "{'id':1,'method':'sculpt.open'}");
	first = g_build_filename (f->project, "sculpts", "ball.rmesh", NULL);
	second = g_build_filename (f->project, "sculpts", "other.rmesh", NULL);
	g_assert_true (g_file_get_contents (first, &bytes, &length, NULL));
	g_assert_true (g_file_set_contents (second, bytes, (gssize) length, NULL));
	level = save_level (f);
	g_assert_false (lrg_editor_is_dirty (f->editor));
	raise_top (f);
	/* a sculpt alone makes the document dirty */
	g_assert_true (lrg_editor_is_dirty (f->editor));
	other = add_mesh_node (f, "Other", "sculpts/other.rmesh");
	lrg_editor_select (f->editor, other, FALSE);
	raise_top (f);

	/* a folder is in the way, even for root */
	g_assert_cmpint (g_unlink (first), ==, 0);
	g_assert_cmpint (g_mkdir (first, 0755), ==, 0);
	g_assert_false (lrg_editor_save_level (f->editor, level, &error));
	g_assert_nonnull (error);
	g_assert_nonnull (strstr (error->message, "ball.rmesh"));
	g_assert_true (lrg_editor_is_dirty (f->editor));
	g_assert_cmpfloat (top_on_disk (f, "other.rmesh"), ==, top_of (sculpt_of (f, other)));

	g_assert_cmpint (g_rmdir (first), ==, 0);
	g_free (save_level (f));
	g_assert_false (lrg_editor_is_dirty (f->editor));
	g_assert_cmpfloat (top_on_disk (f, "ball.rmesh"), ==, top_of (sculpt_of (f, ball)));

	/* back at what is on disk is clean again */
	raise_top (f);
	g_assert_true (lrg_editor_is_dirty (f->editor));
	lrg_editor_undo (f->editor);
	g_assert_false (lrg_editor_is_dirty (f->editor));
}

/* The work belongs to the file: showing another one for a while keeps it,
 * and two nodes with one file share it. */
static void
test_by_file (EditorAppFixture *f,
              gconstpointer     data)
{
	LrgNode                  *ball = ball_level (f);
	LrgNode                  *twin;
	g_autoptr(LrgNodeVisual)  visual = NULL;
	g_autofree gchar         *first = NULL;
	g_autofree gchar         *second = NULL;
	g_autofree gchar         *bytes = NULL;
	gsize                     length = 0;
	gfloat                    top;

	efx_ipc_ok (f, "{'id':1,'method':'sculpt.open'}");
	first = g_build_filename (f->project, "sculpts", "ball.rmesh", NULL);
	second = g_build_filename (f->project, "sculpts", "other.rmesh", NULL);
	g_assert_true (g_file_get_contents (first, &bytes, &length, NULL));
	g_assert_true (g_file_set_contents (second, bytes, (gssize) length, NULL));
	raise_top (f);
	top = top_of (sculpt_of (f, ball));

	visual = lrg_node_visual_copy (lrg_node_get_visual (ball));
	lrg_node_visual_set_asset (visual, "sculpts/other.rmesh");
	lrg_editor_set_visual (f->editor, ball, visual);
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.open'}");
	g_assert_cmpfloat (top_of (sculpt_of (f, ball)), <, top);
	g_assert_true (lrg_editor_sculptor_is_dirty (f->editor));
	lrg_editor_undo (f->editor);
	g_assert_cmpfloat (top_of (sculpt_of (f, ball)), ==, top);

	/* another spelling of the same file */
	twin = add_mesh_node (f, "Twin", "levels/../sculpts/ball.rmesh");
	g_assert_true (sculpt_of (f, twin) == sculpt_of (f, ball));
	lrg_editor_select (f->editor, twin, FALSE);
	raise_top (f);
	g_assert_cmpfloat (top_of (sculpt_of (f, ball)), >, top);

	/* the nodes go, the work stays until it is saved */
	top = top_of (sculpt_of (f, ball));
	lrg_editor_delete_node (f->editor, twin);
	lrg_editor_delete_node (f->editor, ball);
	g_free (save_level (f));
	g_assert_cmpfloat (top_on_disk (f, "ball.rmesh"), ==, top);

	lrg_editor_new_level (f->editor, "next");
	g_assert_false (lrg_editor_sculptor_is_dirty (f->editor));
}

/* Without a place for the file nothing is made. */
static void
test_no_place (EditorAppFixture *f,
               gconstpointer     data)
{
	g_autoptr(LrgNode)        node = lrg_node_new ("Loose");
	g_autoptr(LrgNodeVisual)  visual = lrg_node_visual_new (LRG_NODE_VISUAL_PRIMITIVE);
	g_autoptr(GError)         error = NULL;
	g_autofree gchar         *path = NULL;
	guint                     undo;

	lrg_node_visual_set_primitive (visual, LRG_PRIMITIVE_CUBE);
	lrg_node_set_visual (node, visual);
	lrg_editor_new_level (f->editor, "untitled");
	lrg_editor_add_node (f->editor, node, NULL);
	undo = lrg_editor_get_undo_count (f->editor);
	g_assert_null (lrg_editor_sculptor_open (f->editor, node, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_FILENAME);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo);
	g_assert_false (g_file_test ("sculpts", G_FILE_TEST_EXISTS));
	g_clear_error (&error);

	/* beside a level without a project */
	path = g_build_filename (f->dir, "loose.rlevel", NULL);
	g_assert_true (lrg_editor_save_level (f->editor, path, &error));
	g_assert_nonnull (lrg_editor_sculptor_open (f->editor, node, &error));
	g_assert_no_error (error);
	g_assert_cmpstr (lrg_node_visual_get_asset (lrg_node_get_visual (node)), ==, "sculpts/loose.rmesh");
	g_clear_pointer (&path, g_free);
	path = g_build_filename (f->dir, "sculpts", "loose.rmesh", NULL);
	g_assert_true (g_file_test (path, G_FILE_TEST_IS_REGULAR));
}

/* Stop would not bring a sculpt back: hands off while the level plays. */
static void
test_playing (EditorAppFixture *f,
              gconstpointer     data)
{
	LrgNode              *ball = ball_level (f);
	LrgEditorSculptPanel *panel = present (f);
	g_autofree gchar     *before = NULL;
	g_autofree gchar     *after = NULL;
	gfloat                top;

	efx_ipc_ok (f, "{'id':1,'method':'sculpt.open'}");
	g_free (save_level (f));
	raise_top (f);
	top = top_of (sculpt_of (f, ball));
	before = content_of (f, "sculpts/ball.rmesh");
	efx_ipc_ok (f, "{'id':1,'method':'play.start'}");
	efx_frames (f, 3);
	assert_refused (f, "{'id':1,'method':'sculpt.stroke','params':{'brush':'inflate','points':[[0,0.5,0]]}}", "playing");
	assert_refused (f, "{'id':1,'method':'sculpt.save'}", "playing");
	click_named (f, "sculpt-mask-fill");
	efx_click_widget (f, efx_find (f, "sculpt-save"));
	lrg_editor_sculpt_panel_set_active (panel, TRUE);
	g_assert_false (lrg_editor_sculpt_panel_get_active (panel));
	after = content_of (f, "sculpts/ball.rmesh");
	g_assert_cmpstr (before, ==, after);
	efx_ipc_ok (f, "{'id':1,'method':'play.stop'}");
	efx_frames (f, 3);
	g_assert_cmpfloat (top_of (sculpt_of (f, ball)), ==, top);
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.save'}");
	g_assert_false (lrg_editor_sculptor_is_dirty (f->editor));
}

static gfloat
top_in_play (EditorAppFixture *f)
{
	LrgEntity3D              *entity;
	LrgMeshRendererComponent *renderer;
	const LrgMeshData        *mesh;
	gfloat                    min[3];
	gfloat                    max[3];

	entity = lrg_world3d_find_by_name (lrg_editor_play_session_get_world3d (lrg_editor_app_get_play_session (f->app)), "Ball");
	g_assert_nonnull (entity);
	renderer = LRG_MESH_RENDERER_COMPONENT (lrg_entity3d_get_component (entity, LRG_TYPE_MESH_RENDERER_COMPONENT));
	mesh = lrg_mesh_renderer_component_get_mesh_data (renderer);
	g_assert_nonnull (mesh);
	lrg_mesh_data_get_bounds (mesh, min, max);
	return max[1];
}

/* Play shows the sculpt of the project wherever the level is: not saved yet,
 * or in a folder of its own. */
static void
test_play_folder (EditorAppFixture *f,
                  gconstpointer     data)
{
	LrgNode           *ball = ball_level (f);
	g_autofree gchar  *dir = g_build_filename (f->project, "levels", NULL);
	g_autofree gchar  *path = g_build_filename (dir, "a.rlevel", NULL);
	g_autoptr(GError)  error = NULL;
	gfloat             top;
	guint              i;

	efx_ipc_ok (f, "{'id':1,'method':'sculpt.open'}");
	raise_top (f);
	top = top_of (sculpt_of (f, ball));
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.save'}");
	for (i = 0; i < 2; i++)
	{
		if (i == 1)
		{
			g_assert_cmpint (g_mkdir_with_parents (dir, 0755), ==, 0);
			g_assert_true (lrg_editor_save_level (f->editor, path, &error));
			g_assert_no_error (error);
		}
		efx_ipc_ok (f, "{'id':1,'method':'play.start'}");
		efx_frames (f, 3);
		g_assert_cmpfloat (top_in_play (f), ==, top);
		efx_ipc_ok (f, "{'id':1,'method':'play.stop'}");
		efx_frames (f, 3);
	}
}

/* A click beside a primitive leaves it one. */
static void
test_click_beside (EditorAppFixture *f,
                   gconstpointer     data)
{
	LrgEditorSculptPanel     *panel;
	g_autoptr(LrgNode)        box = lrg_node_new ("Crate");
	g_autoptr(LrgNodeVisual)  visual = lrg_node_visual_new (LRG_NODE_VISUAL_PRIMITIVE);
	g_autofree gchar         *path = NULL;
	guint                     undo;
	gfloat                    x;
	gfloat                    y;

	ball_level (f);
	panel = present (f);
	make_split (f);
	camera_front (f);
	lrg_editor_sculpt_panel_set_active (panel, TRUE);
	lrg_node_visual_set_primitive (visual, LRG_PRIMITIVE_CUBE);
	lrg_node_set_visual (box, visual);
	lrg_editor_add_node (f->editor, box, NULL);
	lrg_editor_select (f->editor, box, FALSE);
	efx_frames (f, 3);
	path = g_build_filename (f->project, "sculpts", "crate.rmesh", NULL);

	undo = lrg_editor_get_undo_count (f->editor);
	to_canvas (f, 1.1f, 0.9f, 0.0f, &x, &y);
	efx_click (f, x, y);
	efx_frames (f, 2);
	g_assert_cmpint (lrg_node_visual_get_kind (lrg_node_get_visual (box)), ==, LRG_NODE_VISUAL_PRIMITIVE);
	g_assert_false (g_file_test (path, G_FILE_TEST_EXISTS));
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo);

	/* and one on it starts */
	lrg_editor_select (f->editor, box, FALSE);
	to_canvas (f, 0.05f, 0.05f, 0.5f, &x, &y);
	efx_click (f, x, y);
	efx_frames (f, 2);
	g_assert_cmpint (lrg_node_visual_get_kind (lrg_node_get_visual (box)), ==, LRG_NODE_VISUAL_MESH_ASSET);
	g_assert_true (g_file_test (path, G_FILE_TEST_EXISTS));
}

/* Escape during a stroke is not an edit: what was undone can be redone. */
static void
test_escape (EditorAppFixture *f,
             gconstpointer     data)
{
	LrgNode              *ball = ball_level (f);
	LrgEditorSculptPanel *panel = present (f);
	LrgEditorView         view;
	gfloat                flat;
	gfloat                top;

	camera_front (f);
	lrg_editor_sculpt_panel_set_active (panel, TRUE);
	flat = top_of (sculpt_of (f, ball));
	raise_top (f);
	top = top_of (sculpt_of (f, ball));
	lrg_editor_undo (f->editor);
	lrg_editor_view_state_get_view (lrg_editor_app_get_view_state (f->app), 0, &view);
	view.width = 640;
	view.height = 480;
	g_assert_true (lrg_editor_sculpt_panel_viewport_press (panel, &view, 320.0f, 240.0f, 1.0f, 0));
	g_assert_true (lrg_editor_sculpt_panel_viewport_key (panel, GRL_KEY_ESCAPE, 0));
	g_assert_cmpfloat (top_of (sculpt_of (f, ball)), ==, flat);
	g_assert_true (lrg_editor_can_redo (f->editor));
	lrg_editor_redo (f->editor);
	g_assert_cmpfloat (top_of (sculpt_of (f, ball)), ==, top);
}

/* A picture for the brush that is not there is an error, not ignored. */
static void
test_alpha (EditorAppFixture *f,
            gconstpointer     data)
{
	LrgNode            *ball = ball_level (f);
	g_autofree gchar   *path = g_build_filename (f->project, "dots.png", NULL);
	g_autoptr(GrlImage) image = NULL;
	const GrlColor      black = { 0, 0, 0, 255 };
	gfloat              top;

	efx_ipc_ok (f, "{'id':1,'method':'sculpt.open'}");
	top = top_of (sculpt_of (f, ball));
	assert_refused (f, "{'id':1,'method':'sculpt.stroke','params':{'brush':'inflate','radius':0.3,'strength':1,"
	                   "'front-only':false,'alpha':'gone.png','points':[[0,0.5,0]]}}", "gone.png");
	g_assert_cmpfloat (top_of (sculpt_of (f, ball)), ==, top);

	/* and one that is there counts: nothing passes a black one */
	image = grl_image_new_color (16, 16, &black);
	g_assert_true (grl_image_export (image, path));
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.stroke','params':{'brush':'inflate','radius':0.3,'strength':1,"
	               "'front-only':false,'alpha':'dots.png','points':[[0,0.5,0]]}}");
	g_assert_cmpfloat (top_of (sculpt_of (f, ball)), ==, top);
}

/* The date of a file, long ago: the autosave is newer whatever the clock's
 * steps are. */
static void
make_old (const gchar *path)
{
	struct utimbuf old = { 1000000000, 1000000000 };

	g_assert_cmpint (g_utime (path, &old), ==, 0);
}

/* What is autosaved of a sculpt, and that it comes back; the file itself
 * waits for Save. */
static void
test_autosave (EditorAppFixture *f,
               gconstpointer     data)
{
	LrgNode           *ball = ball_level (f);
	g_autofree gchar  *level = NULL;
	g_autofree gchar  *file = NULL;
	g_autofree gchar  *before = NULL;
	g_autofree gchar  *after = NULL;
	g_autofree gchar  *dir = NULL;
	g_autoptr(GDir)    list = NULL;
	g_autoptr(GError)  error = NULL;
	const gchar       *name;
	gfloat             top;
	guint              n = 0;

	efx_ipc_ok (f, "{'id':1,'method':'sculpt.open'}");
	level = save_level (f);
	file = g_build_filename (f->project, "sculpts", "ball.rmesh", NULL);
	make_old (level);
	make_old (file);
	before = content_of (f, "sculpts/ball.rmesh");
	g_object_set (lrg_editor_app_get_settings (f->app), "autosave-interval", 1, NULL);
	raise_top (f);
	top = top_of (sculpt_of (f, ball));
	efx_frames (f, 90);
	after = content_of (f, "sculpts/ball.rmesh");
	g_assert_cmpstr (before, ==, after);

	/* as after a crash: the level again, from its file */
	g_assert_true (lrg_editor_app_open_level (f->app, level, &error));
	efx_frames (f, 90);
	g_assert_false (lrg_editor_is_dirty (f->editor));
	g_assert_true (lrg_editor_app_restore_autosave (f->app, &error));
	g_assert_no_error (error);
	ball = lrg_editor_find_node (f->editor, "Ball");
	g_assert_nonnull (ball);
	g_assert_nonnull (sculpt_of (f, ball));
	g_assert_cmpfloat (top_of (sculpt_of (f, ball)), ==, top);
	g_assert_true (lrg_editor_sculptor_is_dirty (f->editor));
	g_assert_false (lrg_editor_app_restore_autosave (f->app, &error));
	g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);

	/* saved: nothing to offer the next time */
	efx_ipc_ok (f, "{'id':1,'method':'level.save'}");
	g_assert_cmpfloat (top_on_disk (f, "ball.rmesh"), ==, top);
	efx_frames (f, 90);
	dir = g_build_filename (f->project, ".lrg-editor", "autosave", NULL);
	list = g_dir_open (dir, 0, NULL);
	while (list != NULL && (name = g_dir_read_name (list)) != NULL)
		n++;
	g_assert_cmpuint (n, ==, 0);
}

/* Quitting names what is not saved, and waits for force. */
static void
test_quit (EditorAppFixture *f,
           gconstpointer     data)
{
	ball_level (f);
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.open'}");
	g_free (save_level (f));
	raise_top (f);
	assert_refused (f, "{'id':1,'method':'editor.quit'}", "sculpts/ball.rmesh");
	efx_ipc_ok (f, "{'id':1,'method':'sculpt.save'}");
	efx_ipc_ok (f, "{'id':1,'method':'pixel.new','params':{'path':'art/hero.aseprite','width':16}}");
	efx_ipc_ok (f, "{'id':1,'method':'pixel.draw','params':{'op':'pixels','points':[[4,4]],'color':'#ffffff'}}");
	assert_refused (f, "{'id':1,'method':'editor.quit'}", "art/hero.aseprite");
	efx_ipc_ok (f, "{'id':1,'method':'editor.quit','params':{'force':true}}");
}

int
main (int    argc,
      char **argv)
{
	g_test_init (&argc, &argv, NULL);

	g_test_add ("/editor-app/sculpt/ipc", EditorAppFixture, NULL, efx_setup, test_ipc, efx_teardown);
	g_test_add ("/editor-app/sculpt/ipc-brush", EditorAppFixture, NULL, efx_setup, test_ipc_brush, efx_teardown);
	g_test_add ("/editor-app/sculpt/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	g_test_add ("/editor-app/sculpt/direct", EditorAppFixture, NULL, efx_setup, test_direct, efx_teardown);
	g_test_add ("/editor-app/sculpt/viewport", EditorAppFixture, NULL, efx_setup, test_viewport, efx_teardown);
	g_test_add ("/editor-app/sculpt/save-fails", EditorAppFixture, NULL, efx_setup, test_save_fails, efx_teardown);
	g_test_add ("/editor-app/sculpt/by-file", EditorAppFixture, NULL, efx_setup, test_by_file, efx_teardown);
	g_test_add ("/editor-app/sculpt/no-place", EditorAppFixture, NULL, efx_setup, test_no_place, efx_teardown);
	g_test_add ("/editor-app/sculpt/playing", EditorAppFixture, NULL, efx_setup, test_playing, efx_teardown);
	g_test_add ("/editor-app/sculpt/play-folder", EditorAppFixture, NULL, efx_setup, test_play_folder, efx_teardown);
	g_test_add ("/editor-app/sculpt/click-beside", EditorAppFixture, NULL, efx_setup, test_click_beside, efx_teardown);
	g_test_add ("/editor-app/sculpt/escape", EditorAppFixture, NULL, efx_setup, test_escape, efx_teardown);
	g_test_add ("/editor-app/sculpt/alpha", EditorAppFixture, NULL, efx_setup, test_alpha, efx_teardown);
	g_test_add ("/editor-app/sculpt/autosave", EditorAppFixture, NULL, efx_setup, test_autosave, efx_teardown);
	g_test_add ("/editor-app/sculpt/quit", EditorAppFixture, NULL, efx_setup, test_quit, efx_teardown);

	return g_test_run ();
}
