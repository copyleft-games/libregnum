/* test-editor-app-voxel.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Voxel editing in lrgeditor (0.15.0 M7): Create > Voxel World
 * (voxel.create writes voxels/blocks.yaml and NAME.rvworld with a floor),
 * the shared store and the scene renderer's stand-in component, the
 * voxel.* IPC methods (box, line, sphere, carve, set, fill, extrude, get,
 * pick, raycast, brush with mirroring) with one undo step each, saving to
 * the world's region files and loading them back, import and export of
 * models, the Voxels panel (empty state, tool chips, block chips) and the
 * viewport (a drag with Add is one stroke, Ctrl+click picks, other
 * buttons cancel). Every test project is built in the test.
 */

#include "editor-app-fixture.h"
#include <math.h>

/* ==========================================================================
 * Helpers
 * ========================================================================== */

/* The panel, docked next to the inspector when the shell does not dock it. */
static LrgEditorVoxelPanel *
vox_panel (EditorAppFixture *f)
{
	LrgEditorVoxelPanel *panel = lrg_editor_voxel_panel_find (f->app);

	if (panel == NULL)
	{
		LrgDockPanel *dock = lrg_dock_panel_new (LRG_EDITOR_VOXEL_PANEL_ID, "Voxels");

		panel = lrg_editor_voxel_panel_new (f->app);
		lrg_dock_panel_set_child (dock, LRG_WIDGET (panel));
		g_object_unref (panel);
		lrg_editor_app_add_panel (f->app, dock, "tab:inspector");
	}
	efx_frames (f, 2);
	return panel;
}

/* Clicks a widget of the panel, scrolled into view first. */
static void
click_named (EditorAppFixture *f,
             const gchar      *name)
{
	LrgWidget *w = efx_find (f, name);

	g_assert_nonnull (w);
	lrg_scroll_box_scroll_to_widget (LRG_SCROLL_BOX (efx_find (f, "voxel-scroll")), w);
	efx_frames (f, 30);   /* the scroll animates */
	efx_click_widget (f, w);
}

static void
present (EditorAppFixture *f)
{
	LrgDockArea  *dock = lrg_editor_app_get_dock (f->app);
	LrgDockPanel *p = lrg_dock_area_get_panel (dock, LRG_EDITOR_VOXEL_PANEL_ID);

	if (p != NULL)
		lrg_dock_area_present_panel (dock, p);
	efx_frames (f, 3);
}

/* A project, a level and a voxel-world node made by voxel.create,
 * selected. */
static LrgNode *
voxel_level (EditorAppFixture *f)
{
	g_autoptr(GError)   error = NULL;
	g_autoptr(JsonNode) r = NULL;
	LrgNode            *node;

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Voxels", &error));
	g_assert_no_error (error);
	lrg_editor_new_level (f->editor, "blocks");
	vox_panel (f);
	r = efx_ipc_result (f, "{'id':1,'method':'voxel.create','params':{'name':'Island'}}");
	node = lrg_editor_find_node (f->editor, json_object_get_string_member (json_node_get_object (r), "guid"));
	g_assert_nonnull (node);
	lrg_editor_select (f->editor, node, FALSE);
	efx_frames (f, 2);
	return node;
}

static LrgVoxelWorld *
world_of (EditorAppFixture *f,
          LrgNode          *node)
{
	LrgVoxelWorldComponent *comp = lrg_editor_voxel_node_world (f->editor, node);

	g_assert_nonnull (comp);
	return lrg_voxel_world_component_get_world (comp);
}

/* The number of solid voxels in [lo, hi] (inclusive). */
static guint
count_box (LrgVoxelWorld *world,
           gint x0, gint y0, gint z0,
           gint x1, gint y1, gint z1)
{
	guint n = 0;
	gint  x, y, z;

	for (z = z0; z <= z1; z++)
		for (y = y0; y <= y1; y++)
			for (x = x0; x <= x1; x++)
				if (lrg_voxel_world_get_voxel (world, x, y, z) != LRG_VOXEL_AIR)
					n++;
	return n;
}

static gint64
changed_of (JsonNode *r)
{
	return json_object_get_int_member (json_node_get_object (r), "changed");
}

/* A request on the node, with %s for its guid. */
static JsonNode *
ipc_node (EditorAppFixture *f,
          LrgNode          *node,
          const gchar      *format)
{
	GString          *req = g_string_new (format);
	g_autofree gchar *text = NULL;

	/* the one %s is the node's guid */
	g_string_replace (req, "%s", lrg_node_get_guid (node), 1);
	text = g_string_free (req, FALSE);
	return efx_ipc_result (f, text);
}

/* The shell's viewport split (or one the test installs, as headless
 * shells have none). */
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

/* A perspective camera above and in front of the origin. */
static void
camera_above (EditorAppFixture *f,
              gfloat            height)
{
	LrgEditorViewState  *vs = lrg_editor_app_get_view_state (f->app);
	LrgEditorViewCamera *cam = lrg_editor_view_state_get_camera (vs, 0);

	cam->view.orthographic = FALSE;
	cam->view_2d = FALSE;
	cam->view.position[0] = 0.0f;
	cam->view.position[1] = height;
	cam->view.position[2] = height * 0.6f;
	cam->view.target[0] = 0.0f;
	cam->view.target[1] = 0.0f;
	cam->view.target[2] = 0.0f;
	cam->view.up[0] = 0.0f;
	cam->view.up[1] = 1.0f;
	cam->view.up[2] = 0.0f;
	lrg_editor_view_state_camera_changed (vs, 0);
	efx_frames (f, 2);
}

/* Canvas point of a world point in viewport 0. */
static void
world_to_canvas (EditorAppFixture *f,
                 const gfloat     *world,
                 gfloat           *x,
                 gfloat           *y)
{
	LrgEditorView view;
	gfloat        u, v, rx, ry, rw, rh;

	efx_viewport_rect (f, &rx, &ry, &rw, &rh);
	lrg_editor_view_state_get_view (lrg_editor_app_get_view_state (f->app), 0, &view);
	g_assert_true (lrg_editor_view_project (&view, world, &u, &v, NULL));
	*x = rx + u * rw / view.width;
	*y = ry + v * rh / view.height;
}

/* ==========================================================================
 * Create, store, renderer
 * ========================================================================== */

/* voxel.create writes the registry and a .rvworld with a 64 x 64 floor
 * (stone under grass), points a new node at it and the store and the
 * scene renderer share the world. */
static void
test_create (EditorAppFixture *f,
	gconstpointer     data)
{
	LrgNode                *node = voxel_level (f);
	LrgVoxelWorld          *world = world_of (f, node);
	LrgVoxelBlockRegistry  *reg = lrg_voxel_world_get_registry (world);
	g_autofree gchar       *path = NULL;
	g_autofree gchar       *blocks = NULL;
	g_autofree gchar       *text = NULL;
	g_autoptr(JsonNode)     r = NULL;
	g_autoptr(JsonNode)     again = NULL;
	LrgComponent           *comp;

	g_assert_cmpstr (lrg_node_visual_get_asset (lrg_node_get_visual (node)), ==, "voxels/island.rvworld");
	path = lrg_editor_voxel_node_path (f->editor, node);
	g_assert_true (g_file_test (path, G_FILE_TEST_IS_REGULAR));
	g_assert_true (g_file_get_contents (path, &text, NULL, NULL));
	g_assert_nonnull (strstr (text, "regions: island.regions"));
	blocks = g_build_filename (f->project, "voxels", "blocks.yaml", NULL);
	g_assert_true (g_file_test (blocks, G_FILE_TEST_IS_REGULAR));
	g_assert_cmpuint (lrg_voxel_block_registry_get_count (reg), >=, 15);

	/* the floor */
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 0, -1, 0), ==,
	                  lrg_voxel_block_registry_lookup (reg, "grass"));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 5, -2, -7), ==,
	                  lrg_voxel_block_registry_lookup (reg, "stone"));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 0, 0, 0), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (count_box (world, -32, -1, -32, 31, -1, 31), ==, 64 * 64);
	g_assert_false (lrg_editor_voxel_store_is_dirty (f->editor, NULL));

	/* one world for everyone: the store, the node and the renderer */
	g_assert_true (lrg_editor_voxel_store_get_world (f->editor, path, NULL) ==
	               lrg_editor_voxel_node_world (f->editor, node));
	comp = lrg_editor_voxel_node_component (f->editor, node);
	g_assert_nonnull (comp);
	g_assert_true (LRG_IS_VOXEL_WORLD_COMPONENT (comp));

	/* a second world gets its own file */
	again = efx_ipc_result (f, "{'id':2,'method':'voxel.create','params':{'name':'Island'}}");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (again), "asset"), ==,
	                 "voxels/island-2.rvworld");

	/* voxel.info describes the world, its blocks and the brush */
	r = ipc_node (f, node, "{'id':3,'method':'voxel.info','params':{'node':'%s'}}");
	g_assert_cmpfloat (json_object_get_double_member (json_node_get_object (r), "voxel_size"), ==, 1.0);
	g_assert_cmpint (json_object_get_int_member (json_node_get_object (r), "chunks"), >=, 4);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (json_node_get_object (r), "blocks")), >=,
	                  15);
	g_assert_false (json_object_get_boolean_member (json_node_get_object (r), "streamed"));
}

/* Create > Voxel World in the menu goes through the same init, and a
 * voxel-model node on a model file loads through the store. */
static void
test_create_menu (EditorAppFixture *f,
	gconstpointer     data)
{
	g_autoptr(GError)   error = NULL;
	g_autoptr(JsonNode) r = NULL;
	g_autofree gchar   *vox = NULL;
	g_autofree gchar   *req = NULL;
	LrgNode            *node;

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Voxels", &error));
	lrg_editor_new_level (f->editor, "blocks");
	efx_frames (f, 2);
	g_action_group_activate_action (
		lrg_widget_get_action_group (LRG_WIDGET (lrg_editor_hierarchy_panel_find (f->app)), "hierarchy"), "create",
		g_variant_new_string ("voxel-world"));
	efx_frames (f, 2);
	node = lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor));
	g_assert_nonnull (node);
	g_assert_cmpint (lrg_node_visual_get_kind (lrg_node_get_visual (node)), ==, LRG_NODE_VISUAL_VOXEL_WORLD);
	g_assert_cmpstr (lrg_node_visual_get_asset (lrg_node_get_visual (node)), ==, "voxels/voxel-world.rvworld");
	g_assert_nonnull (lrg_editor_voxel_node_world (f->editor, node));

	/* a model: write a .vox and create a node on it */
	vox = g_build_filename (f->project, "voxels", "crate.vox", NULL);
	{
		g_autoptr(LrgVoxelModel)  model = lrg_voxel_model_new ();
		g_autoptr(LrgVoxelVolume) vol = lrg_voxel_volume_new (3, 3, 3);
		g_autoptr(LrgVoxelPalette) pal = lrg_voxel_palette_new ();
		gint                       x, y, z;

		lrg_voxel_palette_set_color (pal, 1, 140, 90, 50, 255);
		for (z = 0; z < 3; z++)
			for (y = 0; y < 3; y++)
				for (x = 0; x < 3; x++)
					lrg_voxel_volume_set (vol, x, y, z, 1);
		lrg_voxel_model_set_palette (model, pal);
		lrg_voxel_model_add_part (model, "crate", vol, 0, 0, 0);
		g_assert_true (lrg_voxel_model_save_to_file (model, vox, &error));
		g_assert_no_error (error);
	}
	r = efx_ipc_result (f, "{'id':1,'method':'voxel.create','params':{'name':'Crate','model':'voxels/crate.vox'}}");
	node = lrg_editor_find_node (f->editor, json_object_get_string_member (json_node_get_object (r), "guid"));
	g_assert_nonnull (node);
	g_assert_cmpint (lrg_node_visual_get_kind (lrg_node_get_visual (node)), ==, LRG_NODE_VISUAL_VOXEL_MODEL);
	g_assert_nonnull (lrg_editor_voxel_node_component (f->editor, node));
	g_assert_true (LRG_IS_VOXEL_MODEL_COMPONENT (lrg_editor_voxel_node_component (f->editor, node)));

	/* an unknown model: no component, no crash */
	req = g_strdup ("{'id':2,'method':'voxel.create','params':{'name':'Gone','model':'voxels/missing.vox'}}");
	g_clear_pointer (&r, json_node_unref);
	r = efx_ipc_result (f, req);
	node = lrg_editor_find_node (f->editor, json_object_get_string_member (json_node_get_object (r), "guid"));
	g_assert_null (lrg_editor_voxel_node_component (f->editor, node));
	efx_frames (f, 2);
}

/* ==========================================================================
 * IPC edits
 * ========================================================================== */

static void
test_ipc_shapes (EditorAppFixture *f,
	gconstpointer     data)
{
	LrgNode               *node = voxel_level (f);
	LrgVoxelWorld         *world = world_of (f, node);
	guint16                brick = lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "brick");
	guint                  undo = lrg_editor_get_undo_count (f->editor);
	g_autoptr(JsonNode)    r = NULL;

	/* box: 4 x 3 x 2 bricks, one undo step */
	r = ipc_node (f, node, "{'id':1,'method':'voxel.box','params':{'node':'%s','from':[0,0,0],'to':[3,2,1],"
	                       "'block':'brick'}}");
	g_assert_cmpint (changed_of (r), ==, 24);
	g_assert_cmpuint (count_box (world, 0, 0, 0, 3, 2, 1), ==, 24);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 3, 2, 1), ==, brick);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo + 1);
	g_assert_true (lrg_editor_voxel_store_is_dirty (f->editor, NULL));
	lrg_editor_undo (f->editor);
	g_assert_cmpuint (count_box (world, 0, 0, 0, 3, 2, 1), ==, 0);
	lrg_editor_redo (f->editor);
	g_assert_cmpuint (count_box (world, 0, 0, 0, 3, 2, 1), ==, 24);
	g_clear_pointer (&r, json_node_unref);

	/* box with air clears */
	r = ipc_node (f, node, "{'id':2,'method':'voxel.box','params':{'node':'%s','from':[0,0,0],'to':[3,2,1],"
	                       "'block':'air'}}");
	g_assert_cmpint (changed_of (r), ==, 24);
	g_clear_pointer (&r, json_node_unref);

	/* line: 10 cells along X */
	r = ipc_node (f, node, "{'id':3,'method':'voxel.line','params':{'node':'%s','from':[-5,4,0],'to':[4,4,0],"
	                       "'block':'gold'}}");
	g_assert_cmpint (changed_of (r), ==, 10);
	g_assert_cmpuint (count_box (world, -5, 4, 0, 4, 4, 0), ==, 10);
	g_clear_pointer (&r, json_node_unref);

	/* sphere then carve */
	r = ipc_node (f, node, "{'id':4,'method':'voxel.sphere','params':{'node':'%s','center':[10,6,10],'radius':2,"
	                       "'block':'stone'}}");
	g_assert_cmpint (changed_of (r), >, 20);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 10, 6, 10), !=, LRG_VOXEL_AIR);
	g_clear_pointer (&r, json_node_unref);
	r = ipc_node (f, node, "{'id':5,'method':'voxel.carve','params':{'node':'%s','center':[10,6,10],'radius':1}}");
	g_assert_cmpint (changed_of (r), >, 0);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 10, 6, 10), ==, LRG_VOXEL_AIR);
	g_clear_pointer (&r, json_node_unref);

	/* set: a list of cells, one step */
	undo = lrg_editor_get_undo_count (f->editor);
	r = ipc_node (f, node, "{'id':6,'method':'voxel.set','params':{'node':'%s','cells':[[20,0,0],[21,0,0],"
	                       "[22,0,0]],'block':'planks'}}");
	g_assert_cmpint (changed_of (r), ==, 3);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo + 1);
	g_clear_pointer (&r, json_node_unref);

	/* get and pick */
	r = ipc_node (f, node, "{'id':7,'method':'voxel.get','params':{'node':'%s','cell':[21,0,0]}}");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (r), "name"), ==, "planks");
	g_clear_pointer (&r, json_node_unref);
	r = ipc_node (f, node, "{'id':8,'method':'voxel.pick','params':{'node':'%s','cell':[0,4,0]}}");
	g_assert_cmpuint (lrg_editor_voxel_brush_get_block (lrg_editor_voxel_store_get_brush (f->editor)), ==,
	                  lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "gold"));
	g_clear_pointer (&r, json_node_unref);

	/* raycast straight down onto the floor */
	r = ipc_node (f, node, "{'id':9,'method':'voxel.raycast','params':{'node':'%s','origin':[-20.5,30,-20.5],"
	                       "'direction':[0,-1,0]}}");
	g_assert_true (json_object_get_boolean_member (json_node_get_object (r), "hit"));
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (r), "face"), ==, "pos-y");
	g_assert_cmpint (json_array_get_int_element (json_object_get_array_member (json_node_get_object (r), "cell"), 1),
	                 ==, -1);
	g_assert_cmpint (json_array_get_int_element (json_object_get_array_member (json_node_get_object (r), "previous"),
	                                             1),
	                 ==, 0);
	g_clear_pointer (&r, json_node_unref);

	/* bad parameters are errors, not crashes */
	{
		g_autofree gchar *req = g_strdup_printf ("{'id':10,'method':'voxel.box','params':{'node':'%s','from':[0,0],"
		                                         "'to':[1,1,1]}}",
		                                         lrg_node_get_guid (node));
		g_autofree gchar *reply = efx_ipc (f, req);
		g_autofree gchar *reply2 = efx_ipc (f, "{'id':11,'method':'voxel.info','params':{'node':'nope'}}");
		g_autofree gchar *req3 = g_strdup_printf ("{'id':12,'method':'voxel.set','params':{'node':'%s','cells':"
		                                          "[[0,0,0]],'block':'unobtainium'}}",
		                                          lrg_node_get_guid (node));
		g_autofree gchar *reply3 = efx_ipc (f, req3);

		g_assert_nonnull (strstr (reply, "\"error\""));
		g_assert_nonnull (strstr (reply2, "\"error\""));
		g_assert_nonnull (strstr (reply3, "\"error\""));
	}
}

/* The brush over IPC: apply is one stroke, mirroring doubles it, fill and
 * extrude work on faces. */
static void
test_ipc_brush (EditorAppFixture *f,
	gconstpointer     data)
{
	LrgNode             *node = voxel_level (f);
	LrgVoxelWorld       *world = world_of (f, node);
	g_autoptr(JsonNode)  r = NULL;
	guint                undo;

	/* add, size 0, mirrored in X about x = 0: a hit on the grass at
	 * (3, -1, 0) adds (3, 0, 0) and its mirror 2 * 0 - 3 = (-3, 0, 0) */
	r = ipc_node (f, node, "{'id':1,'method':'voxel.brush','params':{'node':'%s','tool':'add','size':0,"
	                       "'mirror':'x','origin':[0,0,0],'block':'brick'}}");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (r), "tool"), ==, "add");
	g_assert_cmpstr (json_object_get_string_member (json_node_get_object (r), "mirror"), ==, "x");
	g_clear_pointer (&r, json_node_unref);
	undo = lrg_editor_get_undo_count (f->editor);
	r = ipc_node (f, node, "{'id':2,'method':'voxel.apply','params':{'node':'%s','points':[[3,-1,0],[4,-1,0]],"
	                       "'face':'pos-y'}}");
	g_assert_cmpint (changed_of (r), ==, 4);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 3, 0, 0), !=, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, -3, 0, 0), !=, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, -4, 0, 0), !=, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo + 1);
	lrg_editor_undo (f->editor);
	g_assert_cmpuint (count_box (world, -8, 0, -1, 8, 0, 1), ==, 0);
	g_clear_pointer (&r, json_node_unref);
	r = ipc_node (f, node, "{'id':3,'method':'voxel.brush','params':{'node':'%s','mirror':''}}");
	g_clear_pointer (&r, json_node_unref);

	/* extrude: the top face of a 3 x 3 pad grows one layer */
	r = ipc_node (f, node, "{'id':4,'method':'voxel.box','params':{'node':'%s','from':[10,0,10],'to':[12,0,12],"
	                       "'block':'brick'}}");
	g_clear_pointer (&r, json_node_unref);
	r = ipc_node (f, node, "{'id':5,'method':'voxel.extrude','params':{'node':'%s','seed':[11,0,11],"
	                       "'face':'pos-y'}}");
	g_assert_cmpint (changed_of (r), ==, 9);
	g_assert_cmpuint (count_box (world, 10, 1, 10, 12, 1, 12), ==, 9);
	g_clear_pointer (&r, json_node_unref);

	/* fill: repaint the connected brick region with gold */
	r = ipc_node (f, node, "{'id':6,'method':'voxel.fill','params':{'node':'%s','seed':[11,1,11],'block':'gold',"
	                       "'max':1000}}");
	g_assert_cmpint (changed_of (r), ==, 18);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 10, 0, 10), ==,
	                  lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "gold"));
	/* the grass under the pad is another block: untouched */
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 10, -1, 10), ==,
	                  lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "grass"));
	g_clear_pointer (&r, json_node_unref);

	/* unknown tool */
	{
		g_autofree gchar *reply = efx_ipc (f, "{'id':7,'method':'voxel.brush','params':{'tool':'chisel'}}");

		g_assert_nonnull (strstr (reply, "\"error\""));
	}
}

/* ==========================================================================
 * Save, reload, import, export
 * ========================================================================== */

static void
test_save_reload (EditorAppFixture *f,
	gconstpointer     data)
{
	LrgNode                         *node = voxel_level (f);
	LrgVoxelWorld                   *world = world_of (f, node);
	g_autofree gchar                *path = lrg_editor_voxel_node_path (f->editor, node);
	g_autofree gchar                *regions = NULL;
	g_autoptr(JsonNode)              r = NULL;
	g_autoptr(GError)                error = NULL;
	g_autoptr(LrgVoxelWorldComponent) fresh = NULL;
	LrgVoxelWorld                   *w2;
	guint16                          gold = lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world),
	                                                                         "gold");

	r = ipc_node (f, node, "{'id':1,'method':'voxel.box','params':{'node':'%s','from':[40,0,40],'to':[41,5,41],"
	                       "'block':'gold'}}");
	g_assert_cmpint (changed_of (r), ==, 24);
	g_clear_pointer (&r, json_node_unref);
	g_assert_true (lrg_editor_voxel_store_is_dirty (f->editor, NULL));
	r = efx_ipc_result (f, "{'id':2,'method':'voxel.save'}");
	g_assert_true (json_object_get_boolean_member (json_node_get_object (r), "saved"));
	g_assert_false (lrg_editor_voxel_store_is_dirty (f->editor, NULL));
	g_clear_pointer (&r, json_node_unref);
	regions = g_build_filename (f->project, "voxels", "island.regions", NULL);
	g_assert_true (g_file_test (regions, G_FILE_TEST_IS_DIR));

	/* a runtime component loads the saved world: floor and tower */
	fresh = lrg_voxel_world_component_new ();
	g_assert_true (lrg_voxel_world_component_load_asset (fresh, path, &error));
	g_assert_no_error (error);
	w2 = lrg_voxel_world_component_get_world (fresh);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (w2, 41, 5, 41), ==, gold);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (w2, 0, -1, 0), !=, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (w2, 0, 0, 0), ==, LRG_VOXEL_AIR);

	/* the store forgets and reloads from disk the same way */
	lrg_editor_voxel_store_forget (f->editor, NULL);
	world = world_of (f, node);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 40, 0, 40), ==, gold);

	/* saving the level saves the worlds too */
	r = ipc_node (f, node, "{'id':3,'method':'voxel.set','params':{'node':'%s','cells':[[0,0,0]],'block':'lamp'}}");
	g_clear_pointer (&r, json_node_unref);
	{
		g_autofree gchar *level = g_build_filename (f->project, "levels", "blocks.rlevel", NULL);

		g_assert_true (lrg_editor_save_level (f->editor, level, &error));
		g_assert_no_error (error);
	}
	g_assert_false (lrg_editor_voxel_store_is_dirty (f->editor, NULL));
}

static void
test_import_export (EditorAppFixture *f,
	gconstpointer     data)
{
	LrgNode             *node = voxel_level (f);
	LrgVoxelWorld       *world = world_of (f, node);
	g_autofree gchar    *out = g_build_filename (f->dir, "tower.vox", NULL);
	g_autofree gchar    *req = NULL;
	g_autoptr(JsonNode)  r = NULL;
	g_autoptr(GError)    error = NULL;
	guint                undo;

	r = ipc_node (f, node, "{'id':1,'method':'voxel.box','params':{'node':'%s','from':[0,0,0],'to':[2,3,2],"
	                       "'block':'brick'}}");
	g_clear_pointer (&r, json_node_unref);
	r = ipc_node (f, node, "{'id':2,'method':'voxel.box','params':{'node':'%s','from':[1,4,1],'to':[1,4,1],"
	                       "'block':'gold'}}");
	g_clear_pointer (&r, json_node_unref);

	/* export: 37 voxels, two colours */
	req = g_strdup_printf ("{'id':3,'method':'voxel.export','params':{'node':'%s','from':[0,0,0],'to':[2,4,2],"
	                       "'path':'%s'}}",
	                       lrg_node_get_guid (node), out);
	r = efx_ipc_result (f, req);
	g_assert_cmpint (json_object_get_int_member (json_node_get_object (r), "voxels"), ==, 37);
	g_assert_cmpint (json_object_get_int_member (json_node_get_object (r), "colors"), ==, 2);
	g_assert_true (g_file_test (out, G_FILE_TEST_IS_REGULAR));
	g_clear_pointer (&r, json_node_unref);
	{
		g_autoptr(LrgVoxelModel) m = lrg_voxel_model_new_from_file (out, &error);

		g_assert_no_error (error);
		g_assert_cmpuint (lrg_voxel_model_count_voxels (m, 0), ==, 37);
	}

	/* import it back elsewhere: same shape, nearest blocks, one step */
	undo = lrg_editor_get_undo_count (f->editor);
	g_free (req);
	req = g_strdup_printf ("{'id':4,'method':'voxel.import','params':{'node':'%s','at':[20,0,20],'path':'%s'}}",
	                       lrg_node_get_guid (node), out);
	r = efx_ipc_result (f, req);
	g_assert_cmpint (changed_of (r), ==, 37);
	g_assert_cmpuint (count_box (world, 20, 0, 20, 22, 4, 22), ==, 37);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 21, 4, 21), ==,
	                  lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "gold"));
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 20, 0, 20), ==,
	                  lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "brick"));
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo + 1);
	lrg_editor_undo (f->editor);
	g_assert_cmpuint (count_box (world, 20, 0, 20, 22, 4, 22), ==, 0);
}

/* ==========================================================================
 * Panel and viewport
 * ========================================================================== */

static void
test_panel (EditorAppFixture *f,
	gconstpointer     data)
{
	LrgEditorVoxelPanel *panel;
	LrgEditorVoxelBrush *brush;
	LrgNode             *node;
	LrgWidget           *chip;

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Voxels", NULL));
	lrg_editor_new_level (f->editor, "blocks");
	panel = vox_panel (f);
	present (f);

	/* nothing selected: the empty state */
	g_assert_null (lrg_editor_voxel_panel_get_node (panel));
	g_assert_true (lrg_widget_get_visible (efx_find (f, "voxel-empty")));
	g_assert_false (lrg_widget_get_visible (efx_find (f, "voxel-scroll")));

	/* a voxel world selected: tools, blocks, stats */
	node = voxel_level (f);
	present (f);
	g_assert_true (lrg_editor_voxel_panel_get_node (panel) == node);
	g_assert_true (lrg_widget_get_visible (efx_find (f, "voxel-scroll")));
	g_assert_nonnull (efx_find (f, "voxel-block-1"));
	g_assert_nonnull (efx_find (f, "voxel-block-15"));
	g_assert_nonnull (strstr (lrg_label_get_text (LRG_LABEL (efx_find (f, "voxel-stats"))), "chunks"));
	g_assert_false (lrg_editor_voxel_panel_get_active (panel));

	/* the Paint chip turns viewport editing on; Select turns it off */
	brush = lrg_editor_voxel_store_get_brush (f->editor);
	click_named (f, "voxel-tool-paint");
	g_assert_true (lrg_editor_voxel_panel_get_active (panel));
	g_assert_cmpint (lrg_editor_voxel_brush_get_tool (brush), ==, LRG_EDITOR_VOXEL_TOOL_PAINT);
	click_named (f, "voxel-tool-select");
	g_assert_false (lrg_editor_voxel_panel_get_active (panel));

	/* a block chip picks the block; size and mirror chips */
	chip = efx_find (f, "voxel-block-7");
	g_assert_nonnull (chip);
	click_named (f, "voxel-block-7");
	g_assert_cmpuint (lrg_editor_voxel_brush_get_block (brush), ==, 7);
	click_named (f, "voxel-size-up");
	click_named (f, "voxel-size-up");
	g_assert_cmpuint (lrg_editor_voxel_brush_get_size (brush), ==, 2);
	click_named (f, "voxel-size-down");
	g_assert_cmpuint (lrg_editor_voxel_brush_get_size (brush), ==, 1);
	click_named (f, "voxel-mirror-z");
	g_assert_cmpuint (lrg_editor_voxel_brush_get_mirror (brush), ==, LRG_EDITOR_VOXEL_MIRROR_Z);
	click_named (f, "voxel-mirror-z");
	g_assert_cmpuint (lrg_editor_voxel_brush_get_mirror (brush), ==, LRG_EDITOR_VOXEL_MIRROR_NONE);

	/* the tool actions */
	g_assert_true (lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), "voxel.tool-box"));
	g_assert_true (lrg_editor_voxel_panel_get_active (panel));
	g_assert_cmpint (lrg_editor_voxel_brush_get_tool (brush), ==, LRG_EDITOR_VOXEL_TOOL_BOX);
	g_assert_true (lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), "voxel.tool-select"));
	g_assert_false (lrg_editor_voxel_panel_get_active (panel));

	/* voxel.show over IPC picks a tool too */
	{
		g_autoptr(JsonNode) r = efx_ipc_result (f, "{'id':1,'method':'voxel.show','params':{'tool':'remove'}}");

		g_assert_true (json_object_get_boolean_member (json_node_get_object (r), "active"));
		g_assert_cmpint (lrg_editor_voxel_brush_get_tool (brush), ==, LRG_EDITOR_VOXEL_TOOL_REMOVE);
	}
	lrg_editor_voxel_panel_set_active (panel, FALSE);

	/* deselected: the panel goes back to its hint */
	lrg_editor_selection_clear (lrg_editor_get_selection (f->editor));
	efx_frames (f, 2);
	g_assert_null (lrg_editor_voxel_panel_get_node (panel));
	g_assert_false (lrg_editor_voxel_panel_get_active (panel));
}

static void
test_viewport (EditorAppFixture *f,
	gconstpointer     data)
{
	LrgNode             *node = voxel_level (f);
	LrgVoxelWorld       *world = world_of (f, node);
	LrgEditorVoxelPanel *panel = lrg_editor_voxel_panel_find (f->app);
	LrgEditorVoxelBrush *brush = lrg_editor_voxel_store_get_brush (f->editor);
	gfloat               at[3] = { 0.5f, -0.02f, 0.5f };
	gfloat               x, y;
	gint                 hover[3];
	guint                undo, before;
	guint16              grass = lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "grass");
	guint16              lamp = lrg_voxel_block_registry_lookup (lrg_voxel_world_get_registry (world), "lamp");
	g_autoptr(LrgWidget) old = NULL;

	fx_split (f, &old);
	camera_above (f, 24.0f);
	world_to_canvas (f, at, &x, &y);

	/* Select: the viewport is the usual one; no voxel cursor */
	efx_move (f, x, y);
	g_assert_false (lrg_editor_voxel_brush_get_hover (brush, NULL, NULL));

	/* Add, size 0: hovering puts the cursor on the cell above the grass */
	lrg_editor_voxel_brush_set_block (brush, lamp);
	lrg_editor_voxel_brush_set_size (brush, 0);
	g_assert_true (lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), "voxel.tool-add"));
	efx_move (f, x + 1.0f, y);
	efx_move (f, x, y);
	g_assert_true (lrg_editor_voxel_brush_get_hover (brush, hover, NULL));
	g_assert_cmpint (hover[0], ==, 0);
	g_assert_cmpint (hover[1], ==, 0);
	g_assert_cmpint (hover[2], ==, 0);
	efx_frames (f, 1);

	/* a drag is one stroke: voxels added, one undo step */
	undo = lrg_editor_get_undo_count (f->editor);
	before = count_box (world, -8, 0, -8, 8, 4, 8);
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x, y, x + 40.0f, y, 6);
	g_assert_cmpuint (count_box (world, -8, 0, -8, 8, 4, 8), >, before);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 0, 0, 0), ==, lamp);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo + 1);
	lrg_editor_undo (f->editor);
	g_assert_cmpuint (count_box (world, -8, 0, -8, 8, 4, 8), ==, before);

	/* the selection did not change under the tool */
	g_assert_true (lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor)) == node);

	/* Ctrl+click picks the grass */
	f->mods = LRG_INPUT_MODIFIER_CTRL;
	efx_click (f, x, y);
	f->mods = 0;
	g_assert_cmpuint (lrg_editor_voxel_brush_get_block (brush), ==, grass);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo);

	/* a right click during a stroke cancels it */
	efx_move (f, x, y);
	efx_button (f, x, y, GRL_MOUSE_BUTTON_LEFT, TRUE);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 0, 0, 0), ==, grass);
	efx_button (f, x, y, GRL_MOUSE_BUTTON_RIGHT, TRUE);
	efx_button (f, x, y, GRL_MOUSE_BUTTON_RIGHT, FALSE);
	efx_button (f, x, y, GRL_MOUSE_BUTTON_LEFT, FALSE);
	g_assert_cmpuint (lrg_voxel_world_get_voxel (world, 0, 0, 0), ==, LRG_VOXEL_AIR);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undo);

	/* back to Select: clicks select again, no edits */
	lrg_editor_voxel_panel_set_active (panel, FALSE);
	before = count_box (world, -8, 0, -8, 8, 4, 8);
	efx_click (f, x, y);
	g_assert_cmpuint (count_box (world, -8, 0, -8, 8, 4, 8), ==, before);
}

/* The scene renderer draws the selected world (and does not crash
 * on the cursor) headless. */
static void
test_render_headless (EditorAppFixture *f,
	gconstpointer     data)
{
	LrgNode             *node = voxel_level (f);
	g_autoptr(LrgWidget) old = NULL;

	fx_split (f, &old);
	g_assert_true (lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), "voxel.tool-add"));
	camera_above (f, 30.0f);
	efx_frames (f, 3);
	g_assert_nonnull (lrg_editor_voxel_node_component (f->editor, node));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add ("/editor-app/voxel/create", EditorAppFixture, NULL, efx_setup, test_create, efx_teardown);
	g_test_add ("/editor-app/voxel/create-menu", EditorAppFixture, NULL, efx_setup, test_create_menu,
	            efx_teardown);
	g_test_add ("/editor-app/voxel/ipc-shapes", EditorAppFixture, NULL, efx_setup, test_ipc_shapes,
	            efx_teardown);
	g_test_add ("/editor-app/voxel/ipc-brush", EditorAppFixture, NULL, efx_setup, test_ipc_brush,
	            efx_teardown);
	g_test_add ("/editor-app/voxel/save-reload", EditorAppFixture, NULL, efx_setup, test_save_reload,
	            efx_teardown);
	g_test_add ("/editor-app/voxel/import-export", EditorAppFixture, NULL, efx_setup, test_import_export,
	            efx_teardown);
	g_test_add ("/editor-app/voxel/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	g_test_add ("/editor-app/voxel/viewport", EditorAppFixture, NULL, efx_setup, test_viewport,
	            efx_teardown);
	g_test_add ("/editor-app/voxel/render-headless", EditorAppFixture, NULL, efx_setup,
	            test_render_headless, efx_teardown);
	return g_test_run ();
}
