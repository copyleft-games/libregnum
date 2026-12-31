/* test-editor-app-foot.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * People on foot in lrgeditor, frame by frame without a window: the foot.* methods, the
 * panel On Foot, what is found wrong, and what it says while the level plays.
 */

#include "editor-app-fixture.h"
#include <math.h>

#define LEVEL \
	"type: level\nname: walk\ndefault_view: 3d\nnodes:\n" \
	"  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: static}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: 40, half-extent-y: 0.5, half-extent-z: 40}}\n" \
	"  - name: Ann\n    components:\n      - {type: walker3d, props: {footwear: boot, mass: 80}}\n" \
	"  - name: Bob\n"

static void
open_level (EditorAppFixture *f)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *folder = NULL;
	g_autofree gchar *shoe = NULL;

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Walk", &error));
	g_assert_no_error (error);
	folder = g_build_filename (f->project, "footwear", NULL);
	g_assert_cmpint (g_mkdir_with_parents (folder, 0755), ==, 0);
	shoe = g_build_filename (folder, "clogs.footwear.yaml", NULL);
	g_assert_true (g_file_set_contents (shoe, "like: dress\nhardness: 95\nmass: 0.6\n", -1, NULL));
	path = g_build_filename (f->project, "levels", "walk.rlevel", NULL);
	g_assert_true (g_file_set_contents (path, LEVEL, -1, &error));
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/walk.rlevel','force':true}}");
	efx_frames (f, 2);
}

static LrgNode *
node (EditorAppFixture *f,
      const gchar      *name)
{
	LrgNode *n = lrg_editor_find_node (f->editor, name);

	g_assert_nonnull (n);
	return n;
}

static const gchar *
wears (EditorAppFixture *f,
       const gchar      *name)
{
	LrgComponentDesc *desc = lrg_node_find_component (node (f, name), "walker3d");

	return desc != NULL && lrg_component_desc_get_value (desc, "footwear") != NULL ? g_value_get_string (lrg_component_desc_get_value (desc, "footwear")) : NULL;
}

static gdouble
of_ground (JsonObject  *o,
           const gchar *ground,
           const gchar *key)
{
	JsonArray *a = json_object_get_array_member (o, "grounds");
	guint      i;

	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonObject *r = json_array_get_object_element (a, i);

		if (g_str_equal (json_object_get_string_member (r, "ground"), ground))
			return json_object_has_member (r, key) ? json_object_get_double_member (r, key) : NAN;
	}
	g_assert_not_reached ();
}

static void
refused (EditorAppFixture *f,
         const gchar      *request,
         const gchar      *says)
{
	g_autofree gchar *reply = efx_ipc (f, request);

	if (strstr (reply, "\"error\"") == NULL || strstr (reply, says) == NULL)
		g_error ("%s -> %s", request, reply);
}

static void
test_methods (EditorAppFixture *f,
              gconstpointer     data)
{
	g_autoptr(JsonNode) list = NULL, boot = NULL, shoe = NULL, wrong = NULL;
	JsonObject         *o;

	(void) data;
	open_level (f);
	list = efx_ipc_result (f, "{'id':2,'method':'foot.list'}");
	o = json_node_get_object (list);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "in_level")), ==, 1);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "footwear")), ==, 7);
	/* the only one is meant */
	boot = efx_ipc_result (f, "{'id':3,'method':'foot.info'}");
	o = json_node_get_object (boot);
	g_assert_cmpstr (json_object_get_string_member (o, "footwear"), ==, "boot");
	g_assert_cmpfloat (json_object_get_double_member (o, "mass"), ==, 80.0);
	g_assert_true (isnan (of_ground (o, "Asphalt", "sinks_mm")));
	g_assert_cmpfloat (of_ground (o, "Mud", "holds"), <, of_ground (o, "Loam", "holds"));
	g_assert_cmpfloat (of_ground (o, "Snow", "sneak_db"), <, of_ground (o, "Snow", "walk_db"));
	g_assert_cmpfloat (of_ground (o, "Sand", "walk_watts"), >, 1.3 * of_ground (o, "Asphalt", "walk_watts"));
	shoe = efx_ipc_result (f, "{'id':4,'method':'foot.info','params':{'footwear':'snowshoe'}}");
	g_assert_cmpfloat (of_ground (json_node_get_object (shoe), "Snow", "sinks_mm"), <, 0.6 * of_ground (o, "Snow", "sinks_mm"));

	/* put on, by a kind and by a file of the project, and undone */
	efx_ipc_ok (f, "{'id':5,'method':'foot.wear','params':{'node':'Bob','footwear':'tennis'}}");
	g_assert_cmpstr (wears (f, "Bob"), ==, "tennis");
	efx_ipc_ok (f, "{'id':6,'method':'foot.wear','params':{'node':'Bob','footwear':'clogs'}}");
	g_assert_cmpstr (wears (f, "Bob"), ==, "clogs");
	lrg_editor_undo (f->editor);
	g_assert_cmpstr (wears (f, "Bob"), ==, "tennis");
	lrg_editor_undo (f->editor);
	g_assert_null (wears (f, "Bob"));
	refused (f, "{'id':7,'method':'foot.wear','params':{'node':'Bob','footwear':'slippers'}}", "slippers");
	refused (f, "{'id':8,'method':'foot.wear','params':{'node':'Nobody','footwear':'boot'}}", "Nobody");
	refused (f, "{'id':9,'method':'foot.wear','params':{'node':'Bob'}}", "footwear");
	refused (f, "{'id':10,'method':'foot.info','params':{'node':'Bob'}}", "walker3d");
	refused (f, "{'id':11,'method':'foot.problems','params':{'node':'Bob'}}", "walker3d");

	/* what will not work */
	{
		LrgComponentDesc *desc = lrg_node_find_component (node (f, "Ann"), "walker3d");
		g_autofree gchar *text = NULL;

		lrg_component_desc_set_double (desc, "load", 90.0);
		lrg_component_desc_set_string (desc, "footwear", "no/such.footwear.yaml");
		wrong = efx_ipc_result (f, "{'id':12,'method':'foot.problems'}");
		text = json_to_string (wrong, FALSE);
		g_assert_nonnull (strstr (text, "\"footwear\""));
		g_assert_nonnull (strstr (text, "\"load\""));
		g_assert_nonnull (strstr (text, "\"nobody\""));
		/* the worst comes first */
		g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (json_object_get_array_member (json_node_get_object (wrong), "findings"), 0), "severity"), ==, "error");
	}
}

static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	LrgDockPanel       *dock = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), LRG_EDITOR_FOOT_PANEL_ID);
	LrgEditorFootPanel *panel;
	GListModel         *rows;
	g_autoptr(GError)   error = NULL;
	guint               i;

	(void) data;
	g_assert_nonnull (dock);
	open_level (f);
	g_assert_true (lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), "foot.show-panel"));
	efx_frames (f, 3);
	panel = LRG_EDITOR_FOOT_PANEL (lrg_dock_panel_get_child (dock));
	rows = lrg_table_get_model (LRG_TABLE (efx_find (f, "foot-grounds")));
	g_assert_nonnull (strstr (lrg_editor_foot_panel_get_advice (panel), "Select somebody"));
	g_assert_false (lrg_editor_foot_panel_wear (panel, "boot", &error));
	g_assert_nonnull (error);
	g_clear_error (&error);

	lrg_editor_select (f->editor, node (f, "Bob"), FALSE);
	efx_frames (f, 2);
	g_assert_nonnull (strstr (lrg_editor_foot_panel_get_advice (panel), "No walker3d yet"));
	g_assert_cmpuint (g_list_model_get_n_items (rows), ==, 0);
	g_assert_true (lrg_editor_foot_panel_wear (panel, "crampon", &error));
	g_assert_no_error (error);
	efx_frames (f, 2);
	g_assert_cmpstr (wears (f, "Bob"), ==, "crampon");
	g_assert_cmpuint (g_list_model_get_n_items (rows), ==, 8);
	g_assert_nonnull (strstr (lrg_editor_foot_panel_get_advice (panel), "person3d"));
	g_assert_false (lrg_editor_foot_panel_wear (panel, "socks", &error));
	g_clear_error (&error);

	/* one of one's own shows the same */
	{
		LrgEditorFootPanel *other = g_object_ref_sink (lrg_editor_foot_panel_new (f->app));

		g_assert_cmpstr (lrg_editor_foot_panel_get_advice (other), ==, lrg_editor_foot_panel_get_advice (panel));
		g_object_unref (other);
	}

	/* while it plays the feet are told of */
	lrg_editor_select (f->editor, node (f, "Ann"), FALSE);
	efx_ipc_ok (f, "{'id':20,'method':'play.start'}");
	for (i = 0; i < 60; i++)
		efx_frames (f, 1);
	g_test_message ("%s", lrg_editor_foot_panel_get_advice (panel));
	g_assert_nonnull (strstr (lrg_editor_foot_panel_get_advice (panel), "Left: "));
	efx_ipc_ok (f, "{'id':21,'method':'play.stop'}");
	efx_frames (f, 30);
	g_assert_null (strstr (lrg_editor_foot_panel_get_advice (panel), "Left: "));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add ("/editor-app-foot/methods", EditorAppFixture, NULL, efx_setup, test_methods, efx_teardown);
	g_test_add ("/editor-app-foot/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	return g_test_run ();
}
