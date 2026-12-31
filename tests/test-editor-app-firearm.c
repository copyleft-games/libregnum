/* test-editor-app-firearm.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Firearms in lrgeditor, frame by frame without a window: the firearm.* methods, the panel
 * Firearms with its bench, what is found wrong, and what it says while the level plays.
 */

#include "editor-app-fixture.h"
#include <math.h>

#define LEVEL \
	"type: level\nname: range\ndefault_view: 3d\nnodes:\n" \
	"  - name: Floor\n    transform: {location: [0, -0.5, 0]}\n    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: static}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: 40, half-extent-y: 0.5, half-extent-z: 40}}\n" \
	"  - name: Gun\n    transform: {location: [0, 1.5, 0]}\n    components:\n      - {type: firearm3d, props: {firearm: pistol-1911}}\n    children:\n" \
	"      - name: Muzzle\n        transform: {location: [0, 0, -0.127]}\n        components:\n          - {type: air-gun3d}\n" \
	"  - name: Thing\n"

static void
open_level (EditorAppFixture *f)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *gun = NULL;

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Range", &error));
	g_assert_no_error (error);
	gun = g_build_filename (f->project, "short.firearm.yaml", NULL);
	g_assert_true (g_file_set_contents (gun, "name: Short\ncartridge: 9x19\naction: {kind: recoil}\nbarrel: {length: 0.08}\n", -1, NULL));
	path = g_build_filename (f->project, "levels", "range.rlevel", NULL);
	g_assert_true (g_file_set_contents (path, LEVEL, -1, &error));
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/range.rlevel','force':true}}");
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
is (EditorAppFixture *f,
    const gchar      *name)
{
	LrgComponentDesc *desc = lrg_node_find_component (node (f, name), "firearm3d");

	return desc != NULL && lrg_component_desc_get_value (desc, "firearm") != NULL ? g_value_get_string (lrg_component_desc_get_value (desc, "firearm")) : NULL;
}

static gdouble
number (JsonNode    *result,
        const gchar *key)
{
	return json_object_get_double_member (json_node_get_object (result), key);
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
	g_autoptr(JsonNode) list = NULL, pistol = NULL, rifle = NULL, few = NULL, many = NULL, wrong = NULL;
	JsonArray          *flight;
	JsonObject         *o;
	gint64              began;

	(void) data;
	open_level (f);
	list = efx_ipc_result (f, "{'id':2,'method':'firearm.list'}");
	o = json_node_get_object (list);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "in_level")), ==, 1);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "firearms")), >=, 7);
	/* the only one is meant */
	pistol = efx_ipc_result (f, "{'id':3,'method':'firearm.info'}");
	o = json_node_get_object (pistol);
	g_assert_cmpstr (json_object_get_string_member (o, "firearm"), ==, "pistol-1911");
	g_assert_cmpstr (json_object_get_string_member (o, "action"), ==, "recoil");
	g_assert_cmpfloat (number (pistol, "speed"), >, 235.0);
	g_assert_cmpfloat (number (pistol, "speed"), <, 275.0);
	flight = json_object_get_array_member (o, "flight");
	g_assert_cmpuint (json_array_get_length (flight), ==, 7);
	/* the sight is above the barrel, and it hits where it looks at 25 m */
	g_assert_cmpfloat (json_object_get_double_member (json_array_get_object_element (flight, 0), "high_cm"), <, -1.0);
	g_assert_cmpfloat_with_epsilon (json_object_get_double_member (json_array_get_object_element (flight, 2), "high_cm"), 0.0, 0.2);
	g_assert_cmpfloat (json_object_get_double_member (json_array_get_object_element (flight, 5), "high_cm"), <, -20.0);
	g_assert_cmpfloat (json_object_get_double_member (json_array_get_object_element (flight, 5), "wind_cm"), >, 1.0);
	rifle = efx_ipc_result (f, "{'id':4,'method':'firearm.info','params':{'firearm':'rifle-308'}}");
	g_assert_cmpfloat (number (rifle, "speed"), >, 750.0);

	/* a slow series, and one that heats it; the level is as it was */
	few = efx_ipc_result (f, "{'id':5,'method':'firearm.fire','params':{'firearm':'rifle-556','shots':10,'distance':100}}");
	g_assert_cmpint (json_object_get_int_member (json_node_get_object (few), "shots"), ==, 10);
	g_assert_cmpint (json_object_get_int_member (json_node_get_object (few), "jams"), ==, 0);
	/* one that fires from an open bolt: one for each pull there too */
	{
		g_autoptr(JsonNode) belt = efx_ipc_result (f, "{'id':39,'method':'firearm.fire','params':{'firearm':'machine-gun-762','shots':10,'distance':100}}");

		g_assert_cmpint (json_object_get_int_member (json_node_get_object (belt), "shots"), ==, 10);
		g_assert_cmpint (json_object_get_int_member (json_node_get_object (belt), "jams"), ==, 0);
		g_assert_cmpfloat (number (belt, "seconds"), >, 8.0);
	}
	began = g_get_monotonic_time ();
	many = efx_ipc_result (f, "{'id':6,'method':'firearm.fire','params':{'firearm':'rifle-556','shots':300,'rate':400,'distance':100}}");
	g_test_message ("300 shots took %.0f ms; %.1f cm and %.0f C, against %.1f cm of ten; %.0f jams", 1e-3 * (gdouble) (g_get_monotonic_time () - began), number (many, "group_cm"),
	                number (many, "barrel_celsius"), number (few, "group_cm"), (gdouble) json_object_get_int_member (json_node_get_object (many), "jams"));
	g_assert_cmpfloat (number (many, "barrel_celsius"), >, number (few, "barrel_celsius") + 150.0);
	g_assert_cmpfloat (number (many, "group_cm"), >, number (few, "group_cm"));
	/* no two cartridges are the same */
	g_assert_cmpfloat (number (few, "speed_deviation"), >, 1.0);
	g_assert_cmpfloat (number (few, "speed_deviation"), <, 12.0);

	/* given, by a name and by a file of the project, and undone */
	efx_ipc_ok (f, "{'id':7,'method':'firearm.give','params':{'node':'Thing','firearm':'revolver-357'}}");
	g_assert_cmpstr (is (f, "Thing"), ==, "revolver-357");
	efx_ipc_ok (f, "{'id':8,'method':'firearm.give','params':{'node':'Thing','firearm':'short.firearm.yaml'}}");
	g_assert_cmpstr (is (f, "Thing"), ==, "short.firearm.yaml");
	lrg_editor_undo (f->editor);
	g_assert_cmpstr (is (f, "Thing"), ==, "revolver-357");
	lrg_editor_undo (f->editor);
	g_assert_null (is (f, "Thing"));
	refused (f, "{'id':9,'method':'firearm.give','params':{'node':'Thing','firearm':'slingshot'}}", "slingshot");
	refused (f, "{'id':10,'method':'firearm.give','params':{'node':'Nothing','firearm':'pistol-1911'}}", "Nothing");
	refused (f, "{'id':11,'method':'firearm.give','params':{'node':'Thing'}}", "firearm");
	refused (f, "{'id':12,'method':'firearm.info','params':{'node':'Thing'}}", "firearm3d");
	refused (f, "{'id':13,'method':'firearm.problems','params':{'node':'Thing'}}", "firearm3d");
	refused (f, "{'id':14,'method':'firearm.fire','params':{'shots':301}}", "shots");
	refused (f, "{'id':15,'method':'firearm.fire','params':{'rate':0}}", "rate");
	refused (f, "{'id':16,'method':'firearm.fire','params':{'distance':-1}}", "distance");

	/* what it goes through: the vest stops the pistol and not a rifle, and a hard core more than ball */
	{
		g_autoptr(JsonNode) soft = efx_ipc_result (f, "{'id':30,'method':'firearm.strike'}");
		g_autoptr(JsonNode) ball = efx_ipc_result (f, "{'id':31,'method':'firearm.strike','params':{'firearm':'rifle-308','cartridge':'7-62x51-fmj','target':'mild-steel 15 mm'}}");
		g_autoptr(JsonNode) hard = efx_ipc_result (f, "{'id':32,'method':'firearm.strike','params':{'firearm':'rifle-308','cartridge':'7-62x51-ap','target':'mild-steel 15 mm','distance':100}}");
		JsonArray          *all = json_object_get_array_member (json_node_get_object (soft), "targets");
		JsonObject         *vest = json_array_get_object_element (all, 0);
		JsonObject         *held = json_array_get_object_element (json_object_get_array_member (json_node_get_object (ball), "targets"), 0);
		JsonObject         *gone = json_array_get_object_element (json_object_get_array_member (json_node_get_object (hard), "targets"), 0);

		g_assert_cmpuint (json_array_get_length (all), ==, 12);
		g_assert_false (json_object_get_boolean_member (vest, "through"));
		g_assert_cmpfloat (json_object_get_double_member (vest, "clay_mm"), >, 15.0);
		g_assert_cmpfloat (json_object_get_double_member (vest, "clay_mm"), <, 44.0);
		g_assert_false (json_object_get_boolean_member (held, "through"));
		g_assert_true (json_object_get_boolean_member (gone, "through"));
		g_assert_true (json_object_get_boolean_member (gone, "only_core"));
		g_assert_cmpfloat (number (hard, "speed"), <, 800.0);
	}
	/* the same cartridge with a heavier bullet, and with a faster one */
	{
		g_autoptr(JsonNode) heavy = efx_ipc_result (f, "{'id':36,'method':'firearm.info','params':{'firearm':'pistol-9mm','cartridge':'9x19-fmj','grains':147}}");
		g_autoptr(JsonNode) fast = efx_ipc_result (f, "{'id':37,'method':'firearm.info','params':{'firearm':'pistol-9mm','cartridge':'9x19-fmj','grains':115,'speed':420}}");

		g_assert_cmpfloat_with_epsilon (number (heavy, "grains"), 147.0, 0.01);
		g_assert_cmpfloat (number (heavy, "speed"), <, number (fast, "speed") - 60.0);
	}
	refused (f, "{'id':38,'method':'firearm.info','params':{'firearm':'pistol-9mm','grains':-3}}", "grains");
	refused (f, "{'id':33,'method':'firearm.strike','params':{'target':'moonstone 5 mm'}}", "moonstone");
	refused (f, "{'id':34,'method':'firearm.strike','params':{'firearm':'rifle-308','cartridge':'45-acp-fmj'}}", "error");
	refused (f, "{'id':35,'method':'firearm.strike','params':{'distance':-1}}", "distance");

	/* what will not work */
	{
		g_autofree gchar *text = NULL, *worse = NULL;
		g_autoptr(JsonNode) none = NULL;

		efx_ipc_ok (f, "{'id':19,'method':'firearm.give','params':{'node':'Thing','firearm':'pistol-1911'}}");
		wrong = efx_ipc_result (f, "{'id':17,'method':'firearm.problems'}");
		text = json_to_string (wrong, FALSE);
		g_assert_nonnull (strstr (text, "\"no-muzzle\""));
		g_assert_nonnull (strstr (text, "\"parts\""));
		g_assert_nonnull (strstr (text, "\"grips\""));
		/* the worst comes first */
		g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (json_object_get_array_member (json_node_get_object (wrong), "findings"), 0), "severity"), ==, "error");
		lrg_component_desc_set_string (lrg_node_find_component (node (f, "Gun"), "firearm3d"), "firearm", "no/such.firearm.yaml");
		none = efx_ipc_result (f, "{'id':18,'method':'firearm.problems'}");
		worse = json_to_string (none, FALSE);
		g_assert_nonnull (strstr (worse, "\"firearm\""));
	}
}

static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	LrgDockPanel          *dock = lrg_dock_area_get_panel (lrg_editor_app_get_dock (f->app), LRG_EDITOR_FIREARM_PANEL_ID);
	LrgEditorFirearmPanel *panel;
	GListModel            *rows;
	g_autoptr(GError)      error = NULL;
	guint                  i;

	(void) data;
	g_assert_nonnull (dock);
	open_level (f);
	g_assert_true (lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), "firearm.show-panel"));
	efx_frames (f, 3);
	panel = LRG_EDITOR_FIREARM_PANEL (lrg_dock_panel_get_child (dock));
	rows = lrg_table_get_model (LRG_TABLE (efx_find (f, "firearm-flight")));
	g_assert_nonnull (strstr (lrg_editor_firearm_panel_get_advice (panel), "Select a gun"));
	g_assert_false (lrg_editor_firearm_panel_fire (panel, 10));
	g_assert_false (lrg_editor_firearm_panel_give (panel, "pistol-9mm", &error));
	g_assert_nonnull (error);
	g_clear_error (&error);

	lrg_editor_select (f->editor, node (f, "Thing"), FALSE);
	efx_frames (f, 2);
	g_assert_nonnull (strstr (lrg_editor_firearm_panel_get_advice (panel), "No firearm3d yet"));
	g_assert_cmpuint (g_list_model_get_n_items (rows), ==, 0);
	g_assert_true (lrg_editor_firearm_panel_give (panel, "pistol-9mm", &error));
	g_assert_no_error (error);
	efx_frames (f, 2);
	g_assert_cmpstr (is (f, "Thing"), ==, "pistol-9mm");
	g_assert_cmpuint (g_list_model_get_n_items (rows), ==, 7);
	g_assert_nonnull (strstr (lrg_editor_firearm_panel_get_advice (panel), "air-gun3d"));
	g_assert_false (lrg_editor_firearm_panel_give (panel, "slingshot", &error));
	g_clear_error (&error);

	/* a series on paper */
	g_assert_true (lrg_editor_firearm_panel_fire (panel, 10));
	efx_frames (f, 2);
	g_test_message ("%s", lrg_editor_firearm_panel_get_advice (panel));
	g_assert_nonnull (strstr (lrg_editor_firearm_panel_get_advice (panel), "10 shots at 25 m"));

	/* and what it goes through, which takes the place of its flight */
	{
		GListModel *targets = lrg_table_get_model (LRG_TABLE (efx_find (f, "firearm-targets")));

		g_assert_cmpuint (g_list_model_get_n_items (targets), ==, 0);
		g_assert_true (lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), "firearm.targets"));
		efx_frames (f, 2);
		g_assert_cmpuint (g_list_model_get_n_items (targets), ==, 12);
		g_assert_true (lrg_widget_get_visible (efx_find (f, "firearm-targets")));
		g_assert_false (lrg_widget_get_visible (efx_find (f, "firearm-flight")));
		g_assert_true (lrg_editor_actions_activate (lrg_editor_app_get_actions (f->app), "firearm.targets"));
		efx_frames (f, 2);
		g_assert_cmpuint (g_list_model_get_n_items (targets), ==, 0);
		g_assert_true (lrg_widget_get_visible (efx_find (f, "firearm-flight")));
	}

	/* one of one's own, that has not fired */
	{
		LrgEditorFirearmPanel *other = g_object_ref_sink (lrg_editor_firearm_panel_new (f->app));

		g_assert_nonnull (strstr (lrg_editor_firearm_panel_get_advice (other), "air-gun3d"));
		g_object_unref (other);
	}

	/* while it plays the gun is told of; the other one has no muzzle and would complain */
	lrg_editor_undo (f->editor);
	g_assert_null (is (f, "Thing"));
	lrg_editor_select (f->editor, node (f, "Gun"), FALSE);
	efx_ipc_ok (f, "{'id':20,'method':'play.start'}");
	for (i = 0; i < 60; i++)
		efx_frames (f, 1);
	g_test_message ("%s", lrg_editor_firearm_panel_get_advice (panel));
	g_assert_nonnull (strstr (lrg_editor_firearm_panel_get_advice (panel), "in the magazine"));
	efx_ipc_ok (f, "{'id':21,'method':'play.stop'}");
	efx_frames (f, 30);
	g_assert_null (strstr (lrg_editor_firearm_panel_get_advice (panel), "in the magazine"));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);
	g_test_add ("/editor-app-firearm/methods", EditorAppFixture, NULL, efx_setup, test_methods, efx_teardown);
	g_test_add ("/editor-app-firearm/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	return g_test_run ();
}
