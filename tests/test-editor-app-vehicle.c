/* test-editor-app-vehicle.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Vehicles in lrgeditor, frame by frame without a window: the vehicle.* methods, what is
 * added, what is found wrong, the switches of the systems, and the Vehicle panel while a
 * car drives.
 */

#include "editor-app-fixture.h"
#include <raylib.h>
#include <math.h>

#define ROAD \
	"  - name: Road\n    transform: {location: [0, -0.5, 0]}\n    components:\n" \
	"      - {type: rigid-body3d, props: {body-kind: static}}\n" \
	"      - {type: collider3d, props: {kind: box, half-extent-x: 400, half-extent-y: 0.5, half-extent-z: 400}}\n" \
	"      - {type: drive-surface3d}\n"

#define HUBS \
	"      - name: hub-front-left\n        transform: {location: [1.3, 0.3, -0.75]}\n" \
	"        children: [{name: wheel-front-left}]\n" \
	"      - {name: hub-rear-right, transform: {location: [-1.3, 0.3, 0.75]}}\n"

#define CAR(name, body, collider, vehicle, children) \
	"  - name: " name "\n    components:\n" body collider \
	"      - {type: motor-vehicle3d, props: {" vehicle "}}\n    children:\n" children

#define MOVES "      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
#define BOX   "      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.35, half-extent-z: 0.8, offset-y: 0.75}}\n"

#define LEVEL "type: level\nname: road\ndefault_view: 3d\nnodes:\n"
#define DRIVE LEVEL ROAD CAR ("Car", MOVES, BOX, "vehicle-path: small", HUBS)

static const gchar small_file[] =
	"name: Small car\nmass: 1200\ncenter: [0.2, 0.5, 0]\ngearbox: {kind: automatic}\naxles:\n"
	"  - {along: 1.3, driven: true, steer: 0.6}\n  - {along: -1.3}\ntows: {hitch: [-2.1, 0.42, 0]}\n";

static const gchar trailer_file[] =
	"name: Trailer\nmass: 700\ncenter: [0.1, 0.6, 0]\ntowed: {hitch: [3.0, 0.42, 0], brake: overrun}\naxles:\n  - {along: 0}\n";

static const gchar small_prefab[] =
	"# its parts lie in vehicles/common/part.txt\ntype: prefab\nname: small\nnodes:\n  - name: small\n"
	"    components:\n"
	"      - {type: rigid-body3d, props: {body-kind: dynamic}}\n"
	"      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.35, half-extent-z: 0.8, offset-y: 0.75}}\n"
	"      - {type: motor-vehicle3d, props: {vehicle-path: small}}\n"
	"    children:\n"
	"      - {name: hub-front-left, transform: {location: [1.3, 0.3, -0.75]}}\n";

static void
put_file (const gchar *folder,
          const gchar *name,
          const gchar *text)
{
	g_autofree gchar *path = g_build_filename (folder, name, NULL);

	g_assert_cmpint (g_mkdir_with_parents (folder, 0755), ==, 0);
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
}

static void
open_level (EditorAppFixture *f,
            const gchar      *text)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;

	if (lrg_editor_app_get_project_dir (f->app) == NULL)
	{
		g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Road", &error));
		g_assert_no_error (error);
	}
	path = g_build_filename (f->project, "levels", "road.rlevel", NULL);
	g_assert_true (g_file_set_contents (path, text, -1, &error));
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/road.rlevel','force':true}}");
	efx_frames (f, 2);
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

static LrgNode *
node (EditorAppFixture *f,
      const gchar      *name)
{
	LrgNode *n = lrg_editor_find_node (f->editor, name);

	g_assert_nonnull (n);
	return n;
}

/* The one of @list whose @key is @name, or NULL. */
static JsonObject *
one (JsonObject  *o,
     const gchar *list,
     const gchar *key,
     const gchar *name)
{
	JsonArray *a = json_object_get_array_member (o, list);
	guint      i;

	for (i = 0; i < json_array_get_length (a); i++)
		if (g_strcmp0 (json_object_get_string_member (json_array_get_object_element (a, i), key), name) == 0)
			return json_array_get_object_element (a, i);
	return NULL;
}

static guint
problems (EditorAppFixture *f,
          const gchar      *kind)
{
	g_autoptr(JsonNode) keep = NULL;
	JsonArray          *a = json_object_get_array_member (ask (f, "{'id':90,'method':'vehicle.problems'}", &keep), "findings");
	guint               n = 0;
	guint               i;

	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonObject *o = json_array_get_object_element (a, i);

		if (kind == NULL)
			g_test_message ("%s: %s", json_object_get_string_member (o, "kind"), json_object_get_string_member (o, "text"));
		n += kind == NULL || strcmp (json_object_get_string_member (o, "kind"), kind) == 0 ? 1u : 0u;
	}
	return n;
}

static void
refuses (EditorAppFixture *f,
         const gchar      *method,
         const gchar      *params,
         const gchar      *word)
{
	g_autofree gchar *request = g_strdup_printf ("{'id':91,'method':'%s','params':%s}", method, params);
	g_autofree gchar *reply = efx_ipc (f, request);

	if (strstr (reply, "\"error\"") == NULL || strstr (reply, word) == NULL)
		g_error ("%s %s: %s", method, params, reply);
}

/* ----- Asking ----- */

static void
test_info (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *before = NULL;
	g_autofree gchar    *after = NULL;
	const gchar * const *systems = lrg_vehicle_system_list ();
	JsonObject          *o;
	JsonObject          *engine;
	JsonArray           *a;

	open_level (f, DRIVE);
	before = lrg_editor_serialize (f->editor);
	o = ask (f, "{'id':2,'method':'vehicle.list'}", &keep);
	g_assert_nonnull (one (o, "in_level", "name", "Car"));
	g_assert_nonnull (one (o, "items", "kind", "vehicle-small"));
	/* a real one, found in its folder */
	g_assert_nonnull (one (o, "items", "kind", "vehicle-hatchback"));
	g_assert_nonnull (one (o, "items", "kind", "surface-ice"));
	/* folders that are no vehicle are none */
	g_assert_null (one (o, "items", "kind", "vehicle-common"));

	/* none is selected, and there is only one; a part of it is as good */
	o = ask (f, "{'id':3,'method':'vehicle.info'}", &keep);
	g_assert_cmpstr (json_object_get_string_member (o, "name"), ==, "Car");
	o = ask (f, "{'id':4,'method':'vehicle.info','params':{'node':'Car/hub-front-left/wheel-front-left'}}", &keep);
	g_assert_cmpstr (json_object_get_string_member (o, "name"), ==, "Car");
	g_assert_cmpstr (json_object_get_string_member (o, "title"), ==, "Small car");
	g_assert_cmpfloat (json_object_get_double_member (o, "mass"), ==, 1200.0);
	g_assert_cmpstr (json_object_get_string_member (o, "drives"), ==, "the front wheels");
	a = json_object_get_array_member (o, "axles");
	g_assert_cmpuint (json_array_get_length (a), ==, 2);
	g_assert_cmpstr (json_object_get_string_member (json_array_get_object_element (a, 0), "name"), ==, "front");
	g_assert_cmpfloat (json_object_get_double_member (json_array_get_object_element (a, 0), "along"), ==, 1.3);
	engine = json_object_get_object_member (o, "engine");
	a = json_object_get_array_member (engine, "curve");
	g_assert_cmpuint (json_array_get_length (a), ==, 21);
	/* power is torque by turns */
	a = json_array_get_array_element (a, 10);
	g_assert_cmpfloat (fabs (json_array_get_double_element (a, 0) * json_array_get_double_element (a, 1) * G_PI / 30000.0 - json_array_get_double_element (a, 2)), <,
	                   0.01 * json_array_get_double_element (a, 2));
	g_assert_cmpfloat (json_array_get_double_element (a, 2), >, 5.0);
	/* every system there is, and no other */
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "systems")), ==, g_strv_length ((gchar **) systems));
	g_assert_nonnull (one (o, "systems", "system", systems[0]));
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "findings")), ==, 0);

	refuses (f, "vehicle.info", "{'node':'Road'}", "no motor-vehicle3d");
	refuses (f, "vehicle.info", "{'node':'Nobody'}", "Nobody");
	refuses (f, "vehicle.state", "{}", "play");
	refuses (f, "vehicle.drive", "{'throttle':1}", "play");
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
}

/* The real files can be read, and nothing is wrong with the real cars. */
static void
test_real (EditorAppFixture *f,
           gconstpointer     data)
{
	static const gchar *const names[] = { "hatchback", "coupe", "dragster" };
	guint                     i;

	for (i = 0; i < G_N_ELEMENTS (names); i++)
	{
		g_autoptr(JsonNode) keep = NULL;
		g_autofree gchar   *path = g_strdup_printf ("vehicle-path: %s", names[i]);
		g_autofree gchar   *text = g_strdup_printf (LEVEL ROAD CAR ("Car", MOVES, BOX, "%s", HUBS), path);
		JsonObject         *o;

		open_level (f, text);
		o = ask (f, "{'id':2,'method':'vehicle.info'}", &keep);
		g_assert_false (json_object_has_member (o, "error"));
		g_assert_cmpfloat (json_object_get_double_member (o, "mass"), >, 500.0);
		g_assert_cmpuint (problems (f, NULL), ==, 0);
	}
}

/* ----- What is wrong ----- */

static void
test_problems (EditorAppFixture *f,
               gconstpointer     data)
{
	static const struct { const gchar *level; const gchar *kind; } cases[] = {
		{ LEVEL CAR ("Car", "", BOX, "vehicle-path: small", HUBS), "no-body" },
		{ LEVEL CAR ("Car", "      - {type: rigid-body3d, props: {body-kind: kinematic}}\n", BOX, "vehicle-path: small", HUBS), "not-dynamic" },
		{ LEVEL CAR ("Car", MOVES, "", "vehicle-path: small", HUBS), "no-collider" },
		{ LEVEL CAR ("Car", MOVES, "      - {type: collider3d, props: {kind: box, half-extent-x: 1.9, half-extent-y: 0.7, half-extent-z: 0.8, offset-y: 0.7}}\n",
		             "vehicle-path: small", HUBS), "low-collider" },
		{ LEVEL CAR ("Car", MOVES, BOX, "vehicle-path: small",
		             HUBS "      - name: Skirt\n        components:\n          - {type: collider3d, props: {kind: box, half-extent-x: 0.1, half-extent-y: 0.1, half-extent-z: 0.1}}\n"),
		  "loose-collider" },
		{ LEVEL CAR ("Car", MOVES, BOX, "mode: drive", HUBS), "no-file" },
		{ LEVEL CAR ("Car", MOVES, BOX, "vehicle-path: spaceship", HUBS), "missing-file" },
		{ LEVEL CAR ("Car", MOVES, BOX, "vehicle-path: cars/none.vehicle.yaml", HUBS), "missing-file" },
		{ LEVEL CAR ("Car", MOVES, BOX, "vehicle-path: broken", HUBS), "wrong-file" },
		{ LEVEL CAR ("Car", MOVES, BOX, "vehicle-path: small", HUBS "      - {name: hub-middle-left}\n"), "wrong-name" },
		{ LEVEL CAR ("Car", MOVES, BOX, "vehicle-path: small", HUBS "      - {name: Wheel_Front_Left}\n"), "wrong-name" },
		{ LEVEL CAR ("Car", MOVES, BOX, "vehicle-path: small", "      - {name: Seat}\n"), "no-wheels" },
		{ LEVEL CAR ("Car", MOVES, BOX, "vehicle-path: small, aids: 'anti-lock, magic'", HUBS), "wrong-aid" },
		{ LEVEL CAR ("Car", MOVES, BOX, "vehicle-path: small, mode: park", HUBS), "held" },
		{ "type: level\nname: road\ndefault_view: 2d\nnodes:\n" CAR ("Car", MOVES, BOX, "vehicle-path: small", HUBS), "plays-flat" }
	};
	/* names that only look like those of wheels, a mesh that is known in the game, and a
	 * body below that is another's */
	static const gchar right[] =
		LEVEL ROAD CAR ("Car", MOVES, BOX, "vehicle-path: small, aids: 'traction, stability'",
		                HUBS "      - {name: wheel-arch-front}\n      - {name: hub-2-left}\n      - {name: wheelhouse}\n"
		                "      - name: Flap\n        components:\n          - {type: rigid-body3d}\n          - {type: collider3d, props: {kind: box}}\n");
	guint i;

	open_level (f, right);
	g_assert_cmpuint (problems (f, NULL), ==, 0);
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		open_level (f, cases[i].level);
		if (problems (f, cases[i].kind) != 1u || problems (f, NULL) != 1u)
			g_error ("case %u should find %s alone", i, cases[i].kind);
	}
	/* two cars: each has its own, and one can be asked for */
	open_level (f, LEVEL CAR ("One", MOVES, "", "vehicle-path: small", HUBS) CAR ("Two", MOVES, BOX, "vehicle-path: small", HUBS));
	g_assert_cmpuint (problems (f, NULL), ==, 1);
	refuses (f, "vehicle.info", "{}", "Which one");
	{
		g_autoptr(JsonNode) keep = NULL;
		JsonObject         *o = ask (f, "{'id':3,'method':'vehicle.problems','params':{'node':'Two'}}", &keep);

		g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "findings")), ==, 0);
	}
}

/* A path is that of the level's folder, also when it plays, and not that of the program. */
static void
test_path (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autofree gchar   *folder = NULL;
	g_autoptr(JsonNode) keep = NULL;

	open_level (f, DRIVE);
	folder = g_build_filename (f->project, "levels", "cars", NULL);
	put_file (folder, "own.vehicle.yaml", small_file);
	open_level (f, LEVEL ROAD CAR ("Car", MOVES, BOX, "vehicle-path: cars/own.vehicle.yaml", HUBS));
	g_assert_cmpuint (problems (f, NULL), ==, 0);
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	efx_frames (f, 10);
	(void) ask (f, "{'id':3,'method':'vehicle.state'}", &keep);
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
	efx_frames (f, 2);
}

/* ----- Adding ----- */

static void
test_create (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *before = NULL;
	g_autofree gchar    *after = NULL;
	g_autofree gchar    *copied = NULL;
	g_autofree gchar    *common = NULL;
	g_autofree gchar    *stays = NULL;
	g_autofree gchar    *text = NULL;
	JsonObject          *o;
	JsonArray           *items;
	LrgNode             *made;
	guint                i;

	open_level (f, LEVEL ROAD);
	before = lrg_editor_serialize (f->editor);
	copied = g_build_filename (f->project, "vehicles", "small", "small.rprefab", NULL);
	common = g_build_filename (f->project, "vehicles", "common", "part.txt", NULL);
	stays = g_build_filename (f->project, "vehicles", "small", "small.vehicle.yaml", NULL);

	o = ask (f, "{'id':2,'method':'vehicle.create','params':{'kind':'vehicle-small','location':[5,0,-3]}}", &keep);
	made = node (f, json_object_get_string_member (o, "node"));
	g_assert_cmpfloat (lrg_node_get_location (made)->x, ==, 5.0f);
	g_assert_cmpfloat (lrg_node_get_location (made)->z, ==, -3.0f);
	g_assert_true (g_file_test (copied, G_FILE_TEST_EXISTS));
	g_assert_true (g_file_test (common, G_FILE_TEST_EXISTS));
	g_assert_false (g_file_test (stays, G_FILE_TEST_EXISTS));
	g_assert_cmpuint (problems (f, NULL), ==, 0);
	efx_ipc_ok (f, "{'id':3,'method':'edit.undo'}");
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);

	/* what somebody changed in the project stays */
	put_file (f->project, "vehicles/common/part.txt", "mine");
	efx_ipc_ok (f, "{'id':4,'method':'vehicle.create','params':{'kind':'vehicle-small'}}");
	g_assert_true (g_file_get_contents (common, &text, NULL, NULL));
	g_assert_cmpstr (text, ==, "mine");
	efx_ipc_ok (f, "{'id':5,'method':'edit.undo'}");

	/* the others, by the action that the menu and the palette run; each is one step */
	o = ask (f, "{'id':6,'method':'vehicle.list'}", &keep);
	items = json_object_get_array_member (o, "items");
	g_assert_cmpuint (json_array_get_length (items), >=, 7);
	for (i = 0; i < json_array_get_length (items); i++)
	{
		const gchar      *kind = json_object_get_string_member (json_array_get_object_element (items, i), "kind");
		g_autofree gchar *action = g_strconcat ("vehicle.create-", g_str_has_prefix (kind, "vehicle-") ? kind + 8 : kind, NULL);

		/* what goes on a vehicle has a test of its own, test_towing_create() */
		if (g_str_has_prefix (kind, "towing-"))
			continue;
		/* the meshes of the real ones are for a run with a window */
		if (g_str_has_prefix (kind, "vehicle-") && strcmp (kind, "vehicle-small") != 0 && strcmp (kind, "vehicle-chassis") != 0)
			continue;
		if (!lrg_editor_app_activate_action (f->app, action))
			g_error ("no action %s", action);
		made = lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor));
		g_assert_nonnull (made);
		if (g_str_has_prefix (kind, "surface-"))
			g_assert_nonnull (lrg_node_find_component (made, "drive-surface3d"));
		else
			g_assert_nonnull (lrg_node_find_component (made, "motor-vehicle3d"));
		if (problems (f, NULL) != 0)
			g_error ("%s is made wrong", kind);
		efx_ipc_ok (f, "{'id':7,'method':'edit.undo'}");
		g_clear_pointer (&after, g_free);
		after = lrg_editor_serialize (f->editor);
		g_assert_cmpstr (before, ==, after);
	}
	refuses (f, "vehicle.create", "{'kind':'vehicle-boat'}", "vehicle.list");
	refuses (f, "vehicle.create", "{'kind':'surface-ice','parent':'Nobody'}", "Nobody");
}

/* ----- Switches ----- */

static gboolean
is_on (EditorAppFixture *f,
       const gchar      *system,
       const gchar      *said_by)
{
	g_autoptr(JsonNode) keep = NULL;
	JsonObject         *o = one (ask (f, "{'id':80,'method':'vehicle.systems','params':{'node':'Car'}}", &keep), "systems", "system", system);

	g_assert_nonnull (o);
	g_assert_cmpstr (json_object_get_string_member (o, "said_by"), ==, said_by);
	return json_object_get_boolean_member (o, "on");
}

static void
test_systems (EditorAppFixture *f,
              gconstpointer     data)
{
	const gchar      *first = lrg_vehicle_system_list ()[0];
	g_autofree gchar *before = NULL;
	g_autofree gchar *after = NULL;
	g_autofree gchar *on = g_strdup_printf ("{'id':2,'method':'vehicle.systems','params':{'node':'Car','system':'%s','state':'on'}}", first);
	g_autofree gchar *off = g_strdup_printf ("{'id':2,'method':'vehicle.systems','params':{'node':'Car','system':'%s','state':'off'}}", first);
	g_autofree gchar *unsaid = g_strdup_printf ("{'id':2,'method':'vehicle.systems','params':{'node':'Car','system':'%s','state':'unsaid'}}", first);

	open_level (f, DRIVE);
	before = lrg_editor_serialize (f->editor);
	g_assert_false (is_on (f, first, "nobody"));
	efx_ipc_ok (f, "{'id':3,'method':'vehicle.systems','params':{'node':'Car','preset':'full'}}");
	g_assert_true (is_on (f, first, "its preset"));
	/* its own switch counts before the preset */
	efx_ipc_ok (f, off);
	g_assert_false (is_on (f, first, "the vehicle"));
	efx_ipc_ok (f, unsaid);
	g_assert_true (is_on (f, first, "its preset"));
	efx_ipc_ok (f, "{'id':4,'method':'edit.undo'}");
	efx_ipc_ok (f, "{'id':4,'method':'edit.undo'}");
	efx_ipc_ok (f, "{'id':4,'method':'edit.undo'}");
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);

	/* both at once are one step */
	{
		g_autofree gchar *both = g_strdup_printf ("{'id':5,'method':'vehicle.systems','params':{'node':'Car','system':'%s','state':'on','preset':'simple'}}", first);

		efx_ipc_ok (f, both);
	}
	g_assert_true (is_on (f, first, "the vehicle"));
	efx_ipc_ok (f, "{'id':6,'method':'edit.undo'}");
	g_clear_pointer (&after, g_free);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);

	refuses (f, "vehicle.systems", "{'node':'Car','system':'warp','state':'on'}", "warp");
	refuses (f, "vehicle.systems", "{'node':'Car','system':'warp'}", "state");
	refuses (f, "vehicle.systems", "{'node':'Car','preset':'most'}", "preset");
	g_clear_pointer (&after, g_free);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	efx_ipc_ok (f, on);
}

/* ----- The panel ----- */

static void
check_sizes (LrgEditorVehiclePanel *panel)
{
	g_autoptr(LrgPaintList) list = lrg_paint_list_new ();
	LrgEditorView           view;

	lrg_editor_view_init_default (&view, 1280.0f, 720.0f);
	g_assert_cmpuint (lrg_editor_vehicle_panel_paint (panel, list, lrg_theme_get_default (), &view, 0.0f, 0.0f, 1.0f), ==, 4);
	lrg_editor_vehicle_panel_set_lines (panel, FALSE);
	g_assert_false (lrg_editor_vehicle_panel_get_lines (panel));
	g_assert_cmpuint (lrg_editor_vehicle_panel_paint (panel, list, lrg_theme_get_default (), &view, 0.0f, 0.0f, 1.0f), ==, 0);
	lrg_editor_vehicle_panel_set_lines (panel, TRUE);
	g_assert_true (lrg_editor_vehicle_panel_get_lines (panel));
}

static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	static const gchar *const pages[] = { "file", "systems", "engine", "drive", "check", "faults" };
	const gchar              *first = lrg_vehicle_system_list ()[0];
	g_autofree gchar         *box = g_strconcat ("vehicle-system-", first, NULL);
	g_autofree gchar         *clear = g_strconcat ("vehicle-clear-", first, NULL);
	g_autoptr(LrgDebugDraw)   draw = lrg_debug_draw_new ();
	LrgEditorVehiclePanel    *panel;
	LrgWidget                *check;
	guint                     i;

	open_level (f, DRIVE);
	panel = lrg_editor_vehicle_panel_find (f->app);
	g_assert_nonnull (panel);
	g_assert_true (lrg_editor_app_activate_action (f->app, "vehicle.show"));
	efx_frames (f, 2);
	g_assert_nonnull (lrg_widget_get_parent (LRG_WIDGET (panel)));
	for (i = 0; i < G_N_ELEMENTS (pages); i++)
	{
		g_autofree gchar *name = g_strconcat ("vehicle-page-", pages[i], NULL);

		efx_click_widget (f, efx_find (f, name));
		efx_frames (f, 2);
		g_assert_cmpint (lrg_editor_vehicle_panel_get_page (panel), ==, (gint) i);
	}

	/* a box for every system; a click says it for this vehicle, the chip takes it back */
	efx_ipc_ok (f, "{'id':2,'method':'vehicle.show','params':{'page':'systems'}}");
	efx_frames (f, 3);
	for (i = 0; lrg_vehicle_system_list ()[i] != NULL; i++)
	{
		g_autofree gchar *name = g_strconcat ("vehicle-system-", lrg_vehicle_system_list ()[i], NULL);

		g_assert_nonnull (efx_find (f, name));
	}
	check = efx_find (f, box);
	g_assert_false (lrg_checkbox_get_checked (LRG_CHECKBOX (check)));
	efx_click_widget (f, check);
	efx_frames (f, 3);
	g_assert_true (is_on (f, first, "the vehicle"));
	g_assert_true (lrg_checkbox_get_checked (LRG_CHECKBOX (check)));
	efx_click_widget (f, efx_find (f, clear));
	efx_frames (f, 3);
	g_assert_false (is_on (f, first, "nobody"));
	g_assert_false (lrg_checkbox_get_checked (LRG_CHECKBOX (check)));
	/* the panel follows an undo as well */
	efx_ipc_ok (f, "{'id':3,'method':'edit.undo'}");
	efx_frames (f, 3);
	g_usleep (250000);
	efx_frames (f, 3);
	g_assert_true (lrg_checkbox_get_checked (LRG_CHECKBOX (check)));
	g_assert_true (lrg_editor_app_activate_action (f->app, "vehicle.systems-full"));
	efx_ipc_ok (f, "{'id':4,'method':'edit.undo'}");

	/* the lines are those of the selected one */
	lrg_editor_selection_clear (lrg_editor_get_selection (f->editor));
	efx_frames (f, 2);
	g_assert_cmpuint (lrg_editor_vehicle_panel_record_overlay (panel, draw), ==, 0);
	lrg_editor_select (f->editor, node (f, "Car/hub-rear-right"), FALSE);
	efx_frames (f, 2);
	/* two axles of 4 lines and 64 of circles, the wheelbase, and a ball on a line */
	g_assert_cmpuint (lrg_editor_vehicle_panel_record_overlay (panel, draw), ==, 2u * (1u + 1u + 2u + 64u) + 3u);
	g_assert_true (lrg_editor_app_activate_action (f->app, "vehicle.lines"));
	g_assert_false (lrg_editor_vehicle_panel_get_lines (panel));
	g_assert_cmpuint (lrg_editor_vehicle_panel_record_overlay (panel, draw), ==, 0);
	g_assert_true (lrg_editor_app_activate_action (f->app, "vehicle.lines"));

	g_assert_true (lrg_editor_app_activate_action (f->app, "vehicle.check"));
	g_assert_cmpint (lrg_editor_vehicle_panel_get_page (panel), ==, LRG_EDITOR_VEHICLE_PAGE_CHECK);

	/* the same by call, and the sizes beside the lines: two tracks, wheelbase and mass */
	lrg_editor_vehicle_panel_set_page (panel, LRG_EDITOR_VEHICLE_PAGE_FILE);
	g_assert_cmpint (lrg_editor_vehicle_panel_get_page (panel), ==, LRG_EDITOR_VEHICLE_PAGE_FILE);
	efx_frames (f, 2);
	check_sizes (panel);
	{
		g_autoptr(LrgEditorVehiclePanel) other = lrg_editor_vehicle_panel_new (f->app);

		/* one more, that is in no window, changes nothing */
		lrg_editor_vehicle_panel_set_page (other, LRG_EDITOR_VEHICLE_PAGE_ENGINE);
		g_assert_true (lrg_editor_vehicle_panel_find (f->app) == panel);
		g_assert_cmpint (lrg_editor_vehicle_panel_get_page (panel), ==, LRG_EDITOR_VEHICLE_PAGE_FILE);
	}

	/* another level, and one without a vehicle */
	open_level (f, LEVEL ROAD);
	efx_frames (f, 3);
	g_assert_cmpuint (lrg_editor_vehicle_panel_record_overlay (panel, draw), ==, 0);
}

static void
play_for (EditorAppFixture *f,
          guint             frames)
{
	while (frames-- > 0)
	{
		efx_frame (f);
		g_usleep (5000);
	}
}

static void
test_drive (EditorAppFixture *f,
            gconstpointer     data)
{
	g_autoptr(JsonNode)      keep = NULL;
	g_autoptr(LrgDebugDraw)  draw = lrg_debug_draw_new ();
	g_autofree gchar        *before = NULL;
	g_autofree gchar        *after = NULL;
	LrgEditorVehiclePanel   *panel = lrg_editor_vehicle_panel_find (f->app);
	JsonObject              *o;
	gdouble                  fast;
	guint                    n;

	open_level (f, DRIVE);
	before = lrg_editor_serialize (f->editor);
	lrg_editor_select (f->editor, node (f, "Car"), FALSE);
	efx_ipc_ok (f, "{'id':2,'method':'vehicle.show','params':{'page':'drive'}}");
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	play_for (f, 60);
	o = ask (f, "{'id':3,'method':'vehicle.drive','params':{'throttle':1,'mode':'drive'}}", &keep);
	g_assert_cmpfloat (json_object_get_double_member (json_object_get_object_member (o, "controls"), "throttle"), ==, 1.0);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "wheels")), ==, 4);
	play_for (f, 240);
	o = ask (f, "{'id':4,'method':'vehicle.state','params':{'node':'Car'}}", &keep);
	fast = json_object_get_double_member (o, "kmh");
	{
		g_autofree gchar *text = json_to_string (keep, FALSE);

		g_test_message ("%s", text);
	}
	g_assert_cmpfloat (fast, >, 10.0);
	g_assert_cmpfloat (json_object_get_double_member (o, "rpm"), >, 500.0);
	g_assert_cmpint (json_object_get_int_member (o, "gear"), >=, 1);
	/* the wheels bear the car between them */
	g_assert_cmpfloat (json_object_get_double_member (one (o, "wheels", "name", "front-left"), "load"), >, 500.0);
	n = lrg_editor_vehicle_panel_get_n_readings (panel);
	g_assert_cmpuint (n, >, 5);
	g_assert_cmpuint (lrg_editor_vehicle_panel_record_overlay (panel, draw), >, 0);

	/* what is not named stays, and what is wrong changes nothing */
	o = ask (f, "{'id':5,'method':'vehicle.drive','params':{'brake':1}}", &keep);
	g_assert_cmpfloat (json_object_get_double_member (json_object_get_object_member (o, "controls"), "throttle"), ==, 1.0);
	refuses (f, "vehicle.drive", "{'throttle':0.5,'brake':3}", "brake");
	refuses (f, "vehicle.drive", "{'throttle':0.5,'mode':'warp'}", "mode");
	o = ask (f, "{'id':6,'method':'vehicle.state'}", &keep);
	g_assert_cmpfloat (json_object_get_double_member (json_object_get_object_member (o, "controls"), "throttle"), ==, 1.0);
	efx_ipc_ok (f, "{'id':7,'method':'vehicle.drive','params':{'throttle':0,'brake':1}}");
	play_for (f, 300);
	o = ask (f, "{'id':8,'method':'vehicle.state'}", &keep);
	g_assert_cmpfloat (json_object_get_double_member (o, "kmh"), <, 0.5 * fast);

	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
	efx_frames (f, 3);
	/* the graphs stay to be read, the level is as it was */
	g_assert_cmpuint (lrg_editor_vehicle_panel_get_n_readings (panel), >=, n);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
}

/* The page of faults: what is off cannot break, a click breaks, and the level stays. */
static void
test_faults (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *before = NULL;
	g_autofree gchar    *after = NULL;
	JsonObject          *o;
	LrgWidget           *rows;
	LrgWidget           *mend;
	JsonArray           *names;
	g_autofree gchar    *first = NULL;
	gfloat               x, y, w, h;
	guint                all, i, n_rows;

	open_level (f, DRIVE);
	lrg_editor_select (f->editor, node (f, "Car"), FALSE);
	refuses (f, "vehicle.fault", "{'name':'cooling/hose'}", "play");
	/* nothing is on */
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	play_for (f, 5);
	o = ask (f, "{'id':2,'method':'vehicle.fault'}", &keep);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "can_break")), ==, 0);
	refuses (f, "vehicle.fault", "{'name':'cooling/hose'}", "is off");
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
	efx_frames (f, 3);

	efx_ipc_ok (f, "{'id':3,'method':'vehicle.systems','params':{'preset':'full'}}");
	before = lrg_editor_serialize (f->editor);
	efx_ipc_ok (f, "{'id':4,'method':'vehicle.show','params':{'page':'faults'}}");
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	play_for (f, 5);
	o = ask (f, "{'id':5,'method':'vehicle.fault'}", &keep);
	all = json_array_get_length (json_object_get_array_member (o, "can_break"));
	g_assert_cmpuint (all, >, 40);
	g_assert_cmpuint (json_object_get_size (json_object_get_object_member (o, "broken")), ==, 0);
	rows = efx_find (f, "vehicle-faults");
	/* a click on the second row: the first is the heading of the first system */
	efx_rect_of (rows, &x, &y, &w, &h);
	names = json_object_get_array_member (o, "can_break");
	n_rows = all;
	for (i = 0; i < all; i++)
	{
		const gchar *name = json_array_get_string_element (names, i);
		const gchar *last = i > 0 ? json_array_get_string_element (names, i - 1) : "";
		const gsize  size = (gsize) (strchr (name, '/') - name) + 1;

		n_rows += strncmp (last, name, size) != 0 ? 1 : 0;
	}
	first = g_strdup (json_array_get_string_element (names, 0));
	efx_click (f, x + 0.3f * w, y + 0.5f * h / (gfloat) n_rows);
	o = ask (f, "{'id':20,'method':'vehicle.fault'}", &keep);
	g_assert_cmpuint (json_object_get_size (json_object_get_object_member (o, "broken")), ==, 0);
	efx_click (f, x + 0.3f * w, y + 1.5f * h / (gfloat) n_rows);
	o = ask (f, "{'id':21,'method':'vehicle.fault'}", &keep);
	g_assert_cmpuint (json_object_get_size (json_object_get_object_member (o, "broken")), ==, 1);
	g_assert_true (json_object_has_member (json_object_get_object_member (o, "broken"), first));
	efx_click_widget (f, efx_find (f, "vehicle-mend"));
	o = ask (f, "{'id':22,'method':'vehicle.fault'}", &keep);
	g_assert_cmpuint (json_object_get_size (json_object_get_object_member (o, "broken")), ==, 0);

	o = ask (f, "{'id':6,'method':'vehicle.fault','params':{'name':'cooling/hose','amount':0.4}}", &keep);
	g_assert_cmpfloat_with_epsilon (json_object_get_double_member (json_object_get_object_member (o, "broken"), "cooling/hose"), 0.4, 1e-3);
	refuses (f, "vehicle.fault", "{'name':'cooling/hosepipe'}", "hosepipe");
	refuses (f, "vehicle.fault", "{'name':'cooling/hosepipe','repair':true}", "hosepipe");
	refuses (f, "vehicle.fault", "{'name':'cooling/hose','amount':2}", "amount");
	refuses (f, "vehicle.fault", "{'amount':1}", "name");
	o = ask (f, "{'id':7,'method':'vehicle.fault'}", &keep);
	g_assert_cmpuint (json_object_get_size (json_object_get_object_member (o, "broken")), ==, 1);
	mend = efx_find (f, "vehicle-mend");
	g_assert_true (lrg_widget_get_enabled (mend));
	o = ask (f, "{'id':8,'method':'vehicle.fault','params':{'repair':true}}", &keep);
	g_assert_cmpuint (json_object_get_size (json_object_get_object_member (o, "broken")), ==, 0);

	/* what the driver switches, and what the gauges show */
	o = ask (f, "{'id':9,'method':'vehicle.drive','params':{'lights':'high','wipers':2,'horn':true,'blower':0.5}}", &keep);
	g_assert_cmpstr (json_object_get_string_member (json_object_get_object_member (o, "controls"), "lights"), ==, "high");
	g_assert_cmpint (json_object_get_int_member (json_object_get_object_member (o, "controls"), "wipers"), ==, 2);
	g_assert_true (json_object_get_boolean_member (json_object_get_object_member (o, "controls"), "horn"));
	g_assert_cmpfloat (json_object_get_double_member (json_object_get_object_member (o, "gauges"), "volts"), >, 9.0);
	refuses (f, "vehicle.drive", "{'wipers':1.5}", "wipers");
	refuses (f, "vehicle.drive", "{'lights':'disco'}", "lights");
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
	efx_frames (f, 3);
	g_assert_false (lrg_widget_get_enabled (mend));
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
}

/* A crash in the hall: by the button, and over the socket; the level stays as it was. */
static void
test_crash (EditorAppFixture *f,
            gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *before = NULL;
	g_autofree gchar    *after = NULL;
	JsonObject          *o;
	LrgWidget           *plot;
	gdouble              hardest;

	open_level (f, DRIVE);
	lrg_editor_select (f->editor, node (f, "Car"), FALSE);
	before = lrg_editor_serialize (f->editor);
	efx_ipc_ok (f, "{'id':2,'method':'vehicle.show','params':{'page':'crash'}}");
	efx_frames (f, 3);
	plot = efx_find (f, "vehicle-crash");
	g_assert_false (lrg_widget_get_visible (plot));
	g_assert_false (lrg_widget_get_enabled (efx_find (f, "vehicle-crash-from")));
	efx_click_widget (f, efx_find (f, "vehicle-crash-go"));
	efx_frames (f, 2);
	g_assert_true (lrg_widget_get_visible (plot));

	o = ask (f, "{'id':3,'method':'vehicle.crash'}", &keep);
	hardest = json_object_get_double_member (o, "hardest_g");
	g_assert_cmpfloat (hardest, >, 15.0);
	g_assert_cmpfloat (json_object_get_double_member (json_object_get_object_member (o, "shorter"), "front"), >, 0.3);
	g_assert_cmpfloat (json_object_get_double_member (json_object_get_object_member (o, "driver"), "hic15"), >, 0.0);
	g_assert_cmpuint (json_object_get_size (json_object_get_object_member (o, "broken")), >, 0);
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "curve")), >, 20);
	o = ask (f, "{'id':4,'method':'vehicle.crash','params':{'speed':30,'overlap':0.4,'from':'right','into':'block','mass':900,'belted':false,'yields':true,'seconds':0.5}}", &keep);
	g_assert_cmpfloat (json_object_get_double_member (o, "hardest_g"), <, hardest);
	efx_frames (f, 3);
	/* the page shows what was asked */
	g_assert_cmpfloat_with_epsilon (lrg_spin_box_get_value (LRG_SPIN_BOX (efx_find (f, "vehicle-crash-speed"))), 30.0, 1e-6);
	g_assert_cmpint (lrg_combo_box_get_selected (LRG_COMBO_BOX (efx_find (f, "vehicle-crash-into"))), ==, LRG_CRASH_OBSTACLE_BLOCK);
	g_assert_cmpint (lrg_combo_box_get_selected (LRG_COMBO_BOX (efx_find (f, "vehicle-crash-from"))), ==, 1);
	g_assert_true (lrg_widget_get_enabled (efx_find (f, "vehicle-crash-from")));
	g_assert_false (lrg_checkbox_get_checked (LRG_CHECKBOX (efx_find (f, "vehicle-crash-belted"))));

	refuses (f, "vehicle.crash", "{'speed':5}", "speed");
	refuses (f, "vehicle.crash", "{'side':'roof'}", "side");
	refuses (f, "vehicle.crash", "{'overlap':0}", "overlap");
	refuses (f, "vehicle.crash", "{'from':'above'}", "from");
	refuses (f, "vehicle.crash", "{'into':'tree'}", "into");
	refuses (f, "vehicle.crash", "{'belted':1}", "belted");
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
}

/* A setup: over the socket, on the page Tune, on the bench, and on a vehicle that plays.
 * Without one the level does not change. */
static void
test_tune (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *before = NULL;
	g_autofree gchar    *after = NULL;
	g_autofree gchar    *file = NULL;
	g_autofree gchar    *text = NULL;
	JsonObject          *o, *was, *is;
	LrgWidget           *slider;
	LrgWidget           *save;
	guint                i;

	open_level (f, DRIVE);
	lrg_editor_select (f->editor, node (f, "Car"), FALSE);
	before = lrg_editor_serialize (f->editor);
	file = g_build_filename (f->project, "setups", "car.setup.yaml", NULL);

	/* asking and testing write nothing */
	o = ask (f, "{'id':2,'method':'vehicle.setup'}", &keep);
	g_assert_cmpint (json_object_get_int_member (o, "n_set"), ==, 0);
	g_assert_cmpstr (json_object_get_string_member (o, "file"), ==, "");
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "items")), >, 20);
	o = ask (f, "{'id':3,'method':'vehicle.bench','params':{'tests':['brakes','skid-pad'],'friction':0.6}}", &keep);
	g_assert_false (json_object_has_member (o, "setup"));
	was = json_object_get_object_member (o, "file");
	g_assert_true (json_object_has_member (was, "brakes"));
	g_assert_false (json_object_has_member (was, "sprint"));
	o = ask (f, "{'id':4,'method':'vehicle.bench','params':{'tests':'brakes, sprint','curves':true,'set':{'brakes/force':60}}}", &keep);
	was = json_object_get_object_member (o, "file");
	is = json_object_get_object_member (o, "setup");
	g_assert_cmpfloat (json_object_get_double_member (is, "brakes"), >, json_object_get_double_member (was, "brakes"));
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (is, "gears")), >, 0);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	g_assert_false (g_file_test (file, G_FILE_TEST_EXISTS));

	refuses (f, "vehicle.setup", "{'set':{'axle:0/spring':1e9}}", "axle:0/spring");
	refuses (f, "vehicle.setup", "{'set':{'axle:0/spring':30,'wings':1}}", "wings");
	refuses (f, "vehicle.setup", "{'set':{'axle:0/spring':[1]}}", "axle:0/spring");
	refuses (f, "vehicle.setup", "{'set':3}", "set");
	refuses (f, "vehicle.setup", "{'reset':'wings'}", "reset");
	refuses (f, "vehicle.setup", "{'reset':1}", "reset");
	refuses (f, "vehicle.setup", "{'reset':[]}", "reset");
	refuses (f, "vehicle.setup", "{'file':'a.yaml'}", "file");
	refuses (f, "vehicle.bench", "{'tests':'flying'}", "tests");
	refuses (f, "vehicle.bench", "{'tests':[]}", "tests");
	refuses (f, "vehicle.bench", "{'tests':[3]}", "tests");
	refuses (f, "vehicle.bench", "{'speed':5}", "speed");
	refuses (f, "vehicle.bench", "{'friction':0}", "friction");
	refuses (f, "vehicle.bench", "{'curves':1}", "curves");
	g_assert_false (g_file_test (file, G_FILE_TEST_EXISTS));

	/* a value that is set makes the file, and one undo step in the level */
	o = ask (f, "{'id':5,'method':'vehicle.setup','params':{'set':{'axle:0/spring':30}}}", &keep);
	g_assert_cmpint (json_object_get_int_member (o, "n_set"), ==, 1);
	g_assert_cmpstr (json_object_get_string_member (o, "file"), ==, "setups/car.setup.yaml");
	g_assert_false (json_object_get_boolean_member (o, "playing"));
	g_assert_true (g_file_get_contents (file, &text, NULL, NULL));
	g_assert_nonnull (strstr (text, "axle:0/spring"));
	lrg_editor_undo (f->editor);
	g_free (after);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	lrg_editor_redo (f->editor);

	/* the page: a slider, the bench, and Save */
	efx_ipc_ok (f, "{'id':6,'method':'vehicle.show','params':{'page':'tune'}}");
	efx_frames (f, 3);
	lrg_combo_box_set_selected (LRG_COMBO_BOX (efx_find (f, "vehicle-tune-group")), 0);
	efx_frames (f, 2);
	for (i = 0; i < 20 && efx_find (f, "vehicle-tune-axle:0/spring") == NULL; i++)
	{
		lrg_combo_box_set_selected (LRG_COMBO_BOX (efx_find (f, "vehicle-tune-group")), (gint) i);
		efx_frames (f, 1);
	}
	slider = efx_find (f, "vehicle-tune-axle:0/spring");
	save = efx_find (f, "vehicle-tune-save");
	g_assert_cmpfloat_with_epsilon (lrg_slider_get_value (LRG_SLIDER (slider)), 30.0, 1e-9);
	g_assert_false (lrg_widget_get_enabled (save));
	lrg_slider_set_value (LRG_SLIDER (slider), 40.0);
	efx_frames (f, 2);
	g_assert_true (lrg_widget_get_enabled (save));
	/* looking at the level again keeps what is not saved */
	lrg_editor_select (f->editor, NULL, FALSE);
	lrg_editor_select (f->editor, node (f, "Car"), FALSE);
	efx_frames (f, 3);
	g_assert_cmpfloat_with_epsilon (lrg_slider_get_value (LRG_SLIDER (efx_find (f, "vehicle-tune-axle:0/spring"))), 40.0, 1e-9);
	g_assert_false (lrg_widget_get_visible (efx_find (f, "vehicle-tune-plot")));
	efx_click_widget (f, efx_find (f, "vehicle-tune-compare"));
	for (i = 0; i < 2000 && !lrg_widget_get_visible (efx_find (f, "vehicle-tune-plot")); i++)
		efx_frames (f, 1);
	g_assert_true (lrg_widget_get_visible (efx_find (f, "vehicle-tune-plot")));
	efx_click_widget (f, efx_find (f, "vehicle-tune-save"));
	efx_frames (f, 2);
	g_assert_false (lrg_widget_get_enabled (efx_find (f, "vehicle-tune-save")));
	g_clear_pointer (&text, g_free);
	g_assert_true (g_file_get_contents (file, &text, NULL, NULL));
	g_assert_nonnull (strstr (text, "axle:0/spring: 40"));

	/* a vehicle that plays has it at once */
	g_assert_false (lrg_widget_get_enabled (efx_find (f, "vehicle-tune-drive")));
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	efx_frames (f, 5);
	g_assert_true (lrg_widget_get_enabled (efx_find (f, "vehicle-tune-drive")));
	efx_click_widget (f, efx_find (f, "vehicle-tune-drive"));
	o = ask (f, "{'id':7,'method':'vehicle.setup','params':{'reset':'axle:0/spring','set':{'brakes/force':90}}}", &keep);
	g_assert_true (json_object_get_boolean_member (o, "playing"));
	g_assert_cmpint (json_object_get_int_member (o, "n_set"), ==, 1);
	efx_frames (f, 5);
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
	efx_frames (f, 3);

	/* a damaged file: the check says so, and so do the methods; resetting begins anew */
	g_assert_true (g_file_set_contents (file, "version: 1\nvalues: {wings: 3}\n", -1, NULL));
	o = ask (f, "{'id':8,'method':'vehicle.problems'}", &keep);
	{
		g_autofree gchar *found = json_to_string (keep, FALSE);

		g_assert_nonnull (strstr (found, "wrong-setup"));
	}
	refuses (f, "vehicle.setup", "{}", "wings");
	refuses (f, "vehicle.bench", "{}", "wings");
	o = ask (f, "{'id':9,'method':'vehicle.setup','params':{'reset':true}}", &keep);
	g_assert_cmpint (json_object_get_int_member (o, "n_set"), ==, 0);
}

/* An electric car: charge and battery, no fuel, and the curve of its motor. A hybrid has
 * both, and an engine with one gear is refused in words. */
static void
test_electric (EditorAppFixture *f,
               gconstpointer     data)
{
	static const gchar electric[] =
		"name: Electric car\nmass: 1780\ncenter: [-0.08, 0.46, 0]\n"
		"motor: {peak_torque: 310, peak_power: 150, limit_rpm: 16000, battery: 60}\naxles:\n"
		"  - {along: 1.3, steer: 0.6}\n  - {along: -1.3, driven: true, ratio: 9.2}\n";
	static const gchar hybrid[] =
		"name: Hybrid\nmass: 1400\ncenter: [0.2, 0.54, 0]\nengine: {displacement: 1.5, peak_torque: [250, 1800], peak_power: [110, 5500]}\n"
		"motor: {peak_torque: 160, peak_power: 40, limit_rpm: 9000, battery: 1.5}\ngearbox: {kind: automatic}\naxles:\n"
		"  - {along: 1.3, driven: true, steer: 0.6}\n  - {along: -1.3}\n";
	static const gchar single[] =
		"name: Wrong\nmass: 1200\ncenter: [0.2, 0.5, 0]\ngearbox: {kind: single}\naxles:\n"
		"  - {along: 1.3, driven: true, steer: 0.6}\n  - {along: -1.3}\n";
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *folder = g_build_filename (f->project, "levels", NULL);
	JsonObject          *o;
	JsonObject          *motor;
	JsonArray           *a;

	open_level (f, LEVEL ROAD);
	put_file (folder, "electric.vehicle.yaml", electric);
	put_file (folder, "hybrid.vehicle.yaml", hybrid);
	put_file (folder, "single.vehicle.yaml", single);

	open_level (f, LEVEL ROAD CAR ("Car", MOVES, BOX, "vehicle-path: ./hybrid.vehicle.yaml", HUBS));
	o = ask (f, "{'id':2,'method':'vehicle.info'}", &keep);
	g_assert_cmpstr (json_object_get_string_member (o, "power"), ==, "hybrid");
	g_assert_true (json_object_has_member (o, "engine"));
	g_assert_true (json_object_has_member (o, "motor"));
	g_assert_true (json_object_has_member (o, "tank"));

	open_level (f, LEVEL ROAD CAR ("Car", MOVES, BOX, "vehicle-path: ./single.vehicle.yaml", HUBS));
	g_assert_cmpuint (problems (f, "wrong-file"), ==, 1);

	open_level (f, LEVEL ROAD CAR ("Car", MOVES, BOX, "vehicle-path: ./electric.vehicle.yaml", HUBS));
	g_assert_cmpuint (problems (f, NULL), ==, 0);
	o = ask (f, "{'id':3,'method':'vehicle.info'}", &keep);
	g_assert_cmpstr (json_object_get_string_member (o, "power"), ==, "electric");
	g_assert_false (json_object_has_member (o, "engine"));
	g_assert_false (json_object_has_member (o, "tank"));
	motor = json_object_get_object_member (o, "motor");
	g_assert_cmpfloat (json_object_get_double_member (motor, "battery"), ==, 60.0);
	g_assert_cmpfloat (json_object_get_double_member (motor, "peak_power"), ==, 150.0);
	/* all its torque from standing on, none where it is cut */
	a = json_object_get_array_member (motor, "curve");
	g_assert_cmpfloat (json_array_get_double_element (json_array_get_array_element (a, 0), 0), ==, 0.0);
	g_assert_cmpfloat (json_array_get_double_element (json_array_get_array_element (a, 0), 1), ==, 310.0);
	g_assert_cmpfloat (json_array_get_double_element (json_array_get_array_element (a, 20), 1), <, 1.0);

	/* the Engine and the Drive page draw it as well */
	efx_ipc_ok (f, "{'id':4,'method':'vehicle.show','params':{'page':'engine'}}");
	efx_frames (f, 2);
	efx_ipc_ok (f, "{'id':5,'method':'vehicle.show','params':{'page':'drive'}}");
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	play_for (f, 30);
	efx_ipc_ok (f, "{'id':6,'method':'vehicle.drive','params':{'throttle':1,'mode':'drive'}}");
	play_for (f, 180);
	o = ask (f, "{'id':7,'method':'vehicle.state'}", &keep);
	g_assert_cmpfloat (json_object_get_double_member (o, "kmh"), >, 5.0);
	g_assert_cmpfloat (json_object_get_double_member (o, "rpm"), >, 100.0);
	g_assert_cmpfloat (json_object_get_double_member (o, "motor_torque"), >, 50.0);
	g_assert_cmpfloat (json_object_get_double_member (o, "battery_power"), >, 1000.0);
	g_assert_cmpfloat (json_object_get_double_member (o, "charge"), >, 0.9);
	g_assert_false (json_object_has_member (o, "fuel"));
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
}

/* ----- The Inspector ----- */

static const gchar *
said (EditorAppFixture *f,
      const gchar      *key)
{
	const GValue *v = lrg_component_desc_get_value (lrg_node_find_component (node (f, "Car"), "motor-vehicle3d"), key);

	return v != NULL && G_VALUE_HOLDS_STRING (v) ? g_value_get_string (v) : NULL;
}

/* Every property has a label, lists where there are lists, and presets. */
static void
test_inspector (EditorAppFixture *f,
                gconstpointer     data)
{
	static const gchar *const parts[] = { "motor-vehicle3d", "drive-surface3d" };
	LrgEditorInspectorPanel  *inspector;
	LrgPropertyGrid          *grid;
	LrgWidget                *box;
	guint                     k;
	guint                     i;

	open_level (f, DRIVE);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	for (k = 0; k < G_N_ELEMENTS (parts); k++)
	{
		LrgNode                       *n = node (f, k == 0 ? "Car" : "Road");
		g_autoptr(LrgEditorNodeSource) source = lrg_editor_node_source_new (f->editor, n, LRG_EDITOR_NODE_SECTION_COMPONENT, parts[k]);
		g_autoptr(GObject)             part = g_object_new (k == 0 ? LRG_TYPE_MOTOR_VEHICLE_COMPONENT : LRG_TYPE_DRIVE_SURFACE_COMPONENT, NULL);
		g_autofree GParamSpec        **specs = NULL;
		g_autofree gchar              *name = g_strconcat ("inspector-preset-", parts[k], NULL);
		LrgWidget                     *preset;
		guint                          n_specs = 0;

		specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (part), &n_specs);
		for (i = 0; i < n_specs; i++)
		{
			g_autoptr(LrgPropertyInfo) row = NULL;

			if (specs[i]->owner_type != G_OBJECT_TYPE (part) || (specs[i]->flags & G_PARAM_WRITABLE) == 0)
				continue;
			row = lrg_property_source_find_property (LRG_PROPERTY_SOURCE (source), specs[i]->name);
			if (row == NULL)
				g_error ("%s has no row for %s", parts[k], specs[i]->name);
			g_test_message ("%s: %s", specs[i]->name, lrg_property_info_get_label (row));
			g_assert_true (g_ascii_isupper (lrg_property_info_get_label (row)[0]));
		}
		lrg_editor_select (f->editor, n, FALSE);
		efx_frames (f, 3);
		preset = efx_find (f, name);
		g_assert_nonnull (preset);
		g_assert_cmpuint (lrg_combo_box_get_n_items (LRG_COMBO_BOX (preset)), >=, 5);
		/* each of them can be set */
		for (i = 0; i < lrg_combo_box_get_n_items (LRG_COMBO_BOX (preset)); i++)
			lrg_combo_box_set_selected (LRG_COMBO_BOX (preset), (gint) i);
	}

	/* the aids are boxes: grey while the file decides */
	open_level (f, DRIVE);
	lrg_editor_select (f->editor, node (f, "Car"), FALSE);
	efx_frames (f, 3);
	inspector = LRG_EDITOR_INSPECTOR_PANEL (lrg_dock_panel_get_child (lrg_dock_area_get_panel (lrg_editor_window_get_dock (lrg_editor_app_get_window (f->app)), "inspector")));
	grid = lrg_editor_inspector_panel_get_grid (inspector, LRG_EDITOR_NODE_SECTION_COMPONENT, "motor-vehicle3d");
	g_assert_nonnull (grid);
	box = lrg_property_row_get_editor (lrg_property_grid_get_row (grid, "aids"));
	g_assert_true (LRG_IS_VBOX (box));
	g_assert_cmpuint (g_list_length (lrg_container_get_children (LRG_CONTAINER (box))), ==, 5);
	g_assert_true (lrg_checkbox_get_inconsistent (LRG_CHECKBOX (lrg_container_get_child (LRG_CONTAINER (box), 0))));
	for (i = 0; i < 5; i++)
	{
		lrg_checkbox_set_checked (LRG_CHECKBOX (lrg_container_get_child (LRG_CONTAINER (box), i)), TRUE);
		efx_frames (f, 2);
		if (i == 0)
			g_assert_cmpstr (said (f, "aids"), ==, "anti-lock");
		if (i == 1)
			g_assert_cmpstr (said (f, "aids"), ==, "anti-lock, traction");
	}
	g_assert_cmpstr (said (f, "aids"), ==, "all");
	g_assert_false (lrg_checkbox_get_inconsistent (LRG_CHECKBOX (lrg_container_get_child (LRG_CONTAINER (box), 0))));
	for (i = 0; i < 5; i++)
	{
		lrg_checkbox_set_checked (LRG_CHECKBOX (lrg_container_get_child (LRG_CONTAINER (box), i)), FALSE);
		efx_frames (f, 2);
	}
	g_assert_cmpstr (said (f, "aids"), ==, "none");
	efx_ipc_ok (f, "{'id':2,'method':'edit.undo'}");
	g_assert_cmpstr (said (f, "aids"), ==, "steer-help");
}

/* ----- What hangs on a vehicle ----- */

#define CAR_ID     "c1000000-0000-4000-8000-000000000001"
#define TRAILER_ID "c1000000-0000-4000-8000-000000000002"

/* a car with @part, and a trailer whose hitch is at that of the car when it is at -5.1 */
static gchar *
rig (const gchar *part,
     const gchar *at,
     const gchar *more)
{
	return g_strdup_printf (LEVEL ROAD
	                        "  - name: Car\n    guid: " CAR_ID "\n    components:\n" MOVES BOX
	                        "      - {type: motor-vehicle3d, props: {vehicle-path: small}}\n%s    children:\n" HUBS
	                        "  - name: Trailer\n    guid: " TRAILER_ID "\n    transform: {location: [%s, 0, 0]}\n    components:\n" MOVES
	                        "      - {type: collider3d, props: {kind: box, half-extent-x: 1.2, half-extent-y: 0.3, half-extent-z: 0.8, offset-y: 0.75}}\n"
	                        "      - {type: motor-vehicle3d, props: {vehicle-path: trailer}}\n    children:\n"
	                        "      - {name: hub-1-left}\n%s", part, at, more);
}

#define PART(type, props) "      - {type: " type ", props: {" props "}}\n"

#define NODE(name, part) "  - name: " name "\n    components:\n" part
#define ROUTE NODE ("Route", PART ("drive-line3d", "points: \"0 0 0; 20 0 0; 40 0 10\""))

/* lines to drive, and who drives */
static void
test_drivers (EditorAppFixture *f,
              gconstpointer     data)
{
	static const struct { const gchar *part; const gchar *more; const gchar *kind; } cases[] = {
		{ PART ("motor-driver3d", "line: Route"), ROUTE, NULL },
		{ PART ("motor-driver3d", "line: Nowhere"), ROUTE, "driver-no-line" },
		{ PART ("motor-driver3d", "line: Trailer"), "", "driver-no-line" },
		{ PART ("motor-driver3d", "most: 3"), "", "driver-no-line" },
		{ PART ("motor-driver3d", "job: rest"), "", NULL },
		{ "", NODE ("Loose", PART ("motor-driver3d", "job: rest")), "driver-no-car" },
		{ "", NODE ("Route", PART ("drive-line3d", "points: \"0 0 0; 20 0\"")), "line-points" },
		{ "", NODE ("Route", PART ("drive-line3d", "points: \"0 0 0\"")), "line-short" },
		{ "", NODE ("Route", PART ("drive-line3d", "width: 3")), "line-short" },
		{ "", NODE ("Route", PART ("drive-line3d", "closed: true, points: \"0 0 0; 9 0 0\"")), "line-short" },
		{ "", NODE ("Route", PART ("drive-line3d", "width: 3") "    children:\n      - {name: a}\n      - {name: b, transform: {location: [9, 0, 0]}}\n"), NULL },
		{ "", NODE ("Dozer", PART ("machine-operator3d", "job: rest")), "operator-no-machine" },
		{ "", NODE ("Dozer", PART ("track-drive3d", "") PART ("machine-operator3d", "job: push, from: Car, to: Trailer")), NULL },
		{ "", NODE ("Dozer", PART ("track-drive3d", "") PART ("machine-operator3d", "job: push, from: Car, to: Car")), "operator-near" },
		{ "", NODE ("Dozer", PART ("track-drive3d", "") PART ("machine-operator3d", "job: dig, from: Car")), "operator-no-place" },
		{ "", NODE ("Dozer", PART ("track-drive3d", "") PART ("machine-operator3d", "job: dig, from: Car, to: Nowhere")), "operator-no-place" }
	};
	static const struct { const gchar *type; GType (*get) (void); } parts[] = {
		{ "drive-line3d", lrg_drive_line_component_get_type }, { "motor-driver3d", lrg_motor_driver_component_get_type },
		{ "machine-operator3d", lrg_machine_operator_component_get_type }
	};
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	g_autoptr(JsonNode)     keep = NULL;
	g_autofree gchar       *plain = rig ("", "-5.1", "");
	g_autofree gchar       *all = rig (PART ("motor-driver3d", "line: Route"), "-5.1",
	                                   ROUTE NODE ("Dozer", PART ("track-drive3d", "") PART ("machine-operator3d", "job: push, from: Car, to: Trailer")));
	LrgEditorVehiclePanel  *panel;
	LrgNode                *made;
	JsonObject             *o;
	guint                   none, i, k;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *text = rig (cases[i].part, "-5.1", cases[i].more);

		open_level (f, text);
		if (problems (f, NULL) != (cases[i].kind != NULL ? 1u : 0u) || (cases[i].kind != NULL && problems (f, cases[i].kind) != 1u))
			g_error ("case %u should find %s alone", i, cases[i].kind != NULL ? cases[i].kind : "nothing");
	}

	/* the curve, both of its edges, and where the machine works */
	open_level (f, plain);
	panel = lrg_editor_vehicle_panel_find (f->app);
	lrg_editor_vehicle_panel_set_lines (panel, TRUE);
	none = lrg_editor_vehicle_panel_record_overlay (panel, draw);
	open_level (f, all);
	g_assert_cmpuint (lrg_editor_vehicle_panel_record_overlay (panel, draw), >=, none + 3u * 20u);

	o = ask (f, "{'id':4,'method':'vehicle.presets'}", &keep);
	for (k = 0; k < G_N_ELEMENTS (parts); k++)
	{
		const gchar                   *name = k == 0 ? "Route" : k == 1 ? "Car" : "Dozer";
		g_autoptr(LrgEditorNodeSource) source = lrg_editor_node_source_new (f->editor, node (f, name), LRG_EDITOR_NODE_SECTION_COMPONENT, parts[k].type);
		g_autoptr(GTypeClass)          klass = g_type_class_ref (parts[k].get ());
		g_autofree GParamSpec        **specs = NULL;
		JsonArray                     *names;
		guint                          n_specs = 0;

		specs = g_object_class_list_properties (G_OBJECT_CLASS (klass), &n_specs);
		for (i = 0; i < n_specs; i++)
		{
			g_autoptr(LrgPropertyInfo) row = NULL;

			if (specs[i]->owner_type != parts[k].get () || (specs[i]->flags & G_PARAM_WRITABLE) == 0)
				continue;
			row = lrg_property_source_find_property (LRG_PROPERTY_SOURCE (source), specs[i]->name);
			if (row == NULL || !g_ascii_isupper (lrg_property_info_get_label (row)[0]) || g_ascii_strcasecmp (lrg_property_info_get_label (row), specs[i]->name) == 0)
				g_error ("%s has no row for %s", parts[k].type, specs[i]->name);
		}
		names = json_object_get_array_member (o, parts[k].type);
		g_assert_cmpuint (json_array_get_length (names), >=, 2);
		for (i = 0; i < json_array_get_length (names); i++)
		{
			g_autofree gchar *line = g_strdup_printf ("{'id':5,'method':'air.preset','params':{'node':'%s','name':'%s','type':'%s'}}", name, json_array_get_string_element (names, i), parts[k].type);

			efx_ipc_ok (f, line);
		}
	}

	/* one from the menu is good at once */
	open_level (f, plain);
	efx_ipc_ok (f, "{'id':6,'method':'vehicle.create','params':{'kind':'vehicle-line'}}");
	made = node (f, "Line");
	g_assert_cmpuint (lrg_node_get_children (made)->len, ==, 4);
	g_assert_cmpuint (problems (f, NULL), ==, 0);
	efx_ipc_ok (f, "{'id':7,'method':'edit.undo'}");
	g_assert_cmpuint (problems (f, NULL), ==, 0);
}

static void
test_towing (EditorAppFixture *f,
             gconstpointer     data)
{
	static const struct { const gchar *part; const gchar *at; const gchar *more; const gchar *kind; } cases[] = {
		{ PART ("coupling3d", "target-guid: " TRAILER_ID), "-5.1", "", NULL },
		{ PART ("coupling3d", "target-guid: " TRAILER_ID), "-7", "", "hitch-apart" },
		{ PART ("coupling3d", "target-guid: " TRAILER_ID ", locked: false"), "-7", "", NULL },
		{ PART ("coupling3d", "strength: 0"), "-5.1", "", "tow-no-target" },
		{ PART ("coupling3d", "target-guid: c1000000-0000-4000-8000-00000000dead"), "-5.1", "", "tow-no-target" },
		{ PART ("tow-line3d", "target-guid: " CAR_ID), "-5.1", "", "tow-same" },
		{ PART ("tow-line3d", "target-guid: " TRAILER_ID ", length: 6"), "-5.1", "", NULL },
		{ PART ("tow-line3d", "target-guid: " TRAILER_ID ", length: 3"), "-5.1", "", "rope-short" },
		{ PART ("tow-line3d", "target-guid: " TRAILER_ID ", length: 6, falls: 2"), "-5.1", "", "rope-short" },
		{ PART ("vehicle-winch3d", "hooked: true, to-x: 20"), "-5.1", "", NULL },
		{ PART ("vehicle-winch3d", "hooked: true, to-x: 60"), "-5.1", "", "rope-short" },
		{ PART ("vehicle-winch3d", "to-x: 60"), "-5.1", "", NULL },
		{ "", "-5.1", "  - name: Tree\n    components:\n      - {type: tow-anchor3d}\n", NULL },
		{ "", "-5.1", "  - name: Tree\n    components:\n      - {type: rigid-body3d, props: {body-kind: static}}\n      - {type: tow-anchor3d}\n", "anchor-body" },
		{ "", "-5.1", "  - name: Loose\n    components:\n      - {type: tow-line3d}\n", "tow-no-body" }
	};
	static const struct { const gchar *type; GType (*get) (void); } parts[] = {
		{ "tow-anchor3d", lrg_tow_anchor_component_get_type }, { "tow-line3d", lrg_tow_line_component_get_type },
		{ "vehicle-winch3d", lrg_vehicle_winch_component_get_type }, { "coupling3d", lrg_coupling_component_get_type }
	};
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	g_autoptr(JsonNode)     keep = NULL;
	LrgEditorVehiclePanel  *panel;
	JsonObject             *o;
	guint                   none;
	guint                   i;
	guint                   k;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *text = rig (cases[i].part, cases[i].at, cases[i].more);

		open_level (f, text);
		if (problems (f, NULL) != (cases[i].kind != NULL ? 1u : 0u) || (cases[i].kind != NULL && problems (f, cases[i].kind) != 1u))
			g_error ("case %u should find %s alone", i, cases[i].kind != NULL ? cases[i].kind : "nothing");
	}

	/* lines show where they lead, also with nothing selected; not when lines are off */
	{
		g_autofree gchar *plain = rig ("", "-5.1", "");
		g_autofree gchar *text = rig (PART ("tow-line3d", "target-guid: " TRAILER_ID ", length: 6"), "-5.1",
		                              "  - name: Tree\n    components:\n      - {type: tow-anchor3d}\n");

		open_level (f, plain);
		panel = lrg_editor_vehicle_panel_find (f->app);
		lrg_editor_vehicle_panel_set_lines (panel, TRUE);
		none = lrg_editor_vehicle_panel_record_overlay (panel, draw);
		open_level (f, text);
		g_assert_cmpuint (lrg_editor_vehicle_panel_record_overlay (panel, draw), >=, none + 5u);
		lrg_editor_vehicle_panel_set_lines (panel, FALSE);
		g_assert_cmpuint (lrg_editor_vehicle_panel_record_overlay (panel, draw), ==, 0);
		lrg_editor_vehicle_panel_set_lines (panel, TRUE);
	}

	/* each can be edited, with a name that says what it is, and each preset can be taken */
	{
		g_autofree gchar *text = rig (PART ("coupling3d", "target-guid: " TRAILER_ID) PART ("tow-line3d", "length: 1") PART ("vehicle-winch3d", "falls: 1")
		                              PART ("tow-anchor3d", "kind: tree"), "-5.1", "");
		LrgNode          *n;

		open_level (f, text);
		n = node (f, "Car");
		o = ask (f, "{'id':4,'method':'vehicle.presets'}", &keep);
		for (k = 0; k < G_N_ELEMENTS (parts); k++)
		{
			g_autoptr(LrgEditorNodeSource) source = lrg_editor_node_source_new (f->editor, n, LRG_EDITOR_NODE_SECTION_COMPONENT, parts[k].type);
			g_autoptr(GTypeClass)          klass = g_type_class_ref (parts[k].get ());
			g_autofree GParamSpec        **specs = NULL;
			JsonArray                     *names;
			guint                          n_specs = 0;

			specs = g_object_class_list_properties (G_OBJECT_CLASS (klass), &n_specs);
			for (i = 0; i < n_specs; i++)
			{
				g_autoptr(LrgPropertyInfo) row = NULL;

				if (specs[i]->owner_type != parts[k].get () || (specs[i]->flags & G_PARAM_WRITABLE) == 0)
					continue;
				row = lrg_property_source_find_property (LRG_PROPERTY_SOURCE (source), specs[i]->name);
				if (row == NULL || !g_ascii_isupper (lrg_property_info_get_label (row)[0]))
					g_error ("%s has no row for %s", parts[k].type, specs[i]->name);
				if (g_ascii_strcasecmp (lrg_property_info_get_label (row), specs[i]->name) == 0)
					g_assert_cmpstr (specs[i]->name, ==, "kind");
			}
			names = json_object_get_array_member (o, parts[k].type);
			g_assert_cmpuint (json_array_get_length (names), >=, k == 3 ? 0 : 4);
			for (i = 0; i < json_array_get_length (names); i++)
			{
				g_autofree gchar *line = g_strdup_printf ("{'id':5,'method':'air.preset','params':{'node':'Car','name':'%s'}}",
				                                          json_array_get_string_element (names, i));

				efx_ipc_ok (f, line);
			}
		}
	}

	/* and the rig drives as the editor says it does */
	{
		g_autofree gchar *text = rig (cases[0].part, "-5.1", "");
		GObject          *coupling;
		LrgWorld3D       *world;
		gboolean          holds;

		open_level (f, text);
		g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
		efx_frames (f, 10);
		world = lrg_editor_play_session_get_world3d (lrg_editor_app_get_play_session (f->app));
		{
			g_autoptr(GPtrArray) all = lrg_world3d_get_components_of_type (world, LRG_TYPE_COUPLING_COMPONENT);

			g_assert_cmpuint (all->len, ==, 1);
			coupling = g_ptr_array_index (all, 0);
			g_object_get (coupling, "holds", &holds, NULL);
			g_assert_true (holds);
		}
		g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
		efx_frames (f, 2);
	}
}

/* the towing parts of the Create menu: on what is selected, to what is selected with it */
static void
test_towing_create (EditorAppFixture *f,
                    gconstpointer     data)
{
	static const gchar *const anchors[] = { "towing-tree", "towing-rock", "towing-pickets", "towing-log" };
	static const struct { const gchar *kind; const gchar *type; const gchar *name; } ropes[] = {
		{ "towing-strap", "tow-line3d", "Strap" }, { "towing-rope", "tow-line3d", "Rope" }, { "towing-winch", "vehicle-winch3d", "Winch" }
	};
	g_autofree gchar *text = rig ("", "-7", "");
	LrgNode          *car, *made;
	LrgComponentDesc *desc;
	const GValue     *value;
	guint             i;

	(void) data;
	open_level (f, text);
	for (i = 0; i < G_N_ELEMENTS (anchors); i++)
	{
		g_autofree gchar *line = g_strdup_printf ("{'id':1,'method':'vehicle.create','params':{'kind':'%s','location':[%u,0,9]}}", anchors[i], i);

		efx_ipc_ok (f, line);
		made = lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor));
		g_assert_nonnull (lrg_node_find_component (made, "tow-anchor3d"));
	}
	g_assert_cmpuint (problems (f, NULL), ==, 0);

	/* a rope needs somebody to pull, a coupling both */
	lrg_editor_selection_clear (lrg_editor_get_selection (f->editor));
	refuses (f, "vehicle.create", "{'kind':'towing-winch'}", "Select the vehicle");
	car = node (f, "Car");
	lrg_editor_select (f->editor, car, FALSE);
	refuses (f, "vehicle.create", "{'kind':'towing-coupling'}", "Select the trailer");

	for (i = 0; i < 2u * G_N_ELEMENTS (ropes); i++)
	{
		const guint       k = i / 2u;
		g_autofree gchar *line = g_strdup_printf ("{'id':4,'method':'vehicle.create','params':{'kind':'%s','parent':'Car'}}", ropes[k].kind);

		/* alone first, then with a tree selected as well */
		lrg_editor_select (f->editor, i % 2u == 0 ? car : node (f, "Tree"), FALSE);
		efx_ipc_ok (f, line);
		made = lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor));
		g_assert_true (lrg_node_get_parent (made) == car);
		g_assert_true (g_str_has_prefix (lrg_node_get_name (made), ropes[k].name));
		desc = lrg_node_find_component (made, ropes[k].type);
		g_assert_nonnull (desc);
		value = lrg_component_desc_get_value (desc, "target-guid");
		if (i % 2u == 0)
			g_assert_null (value);
		else
			g_assert_cmpstr (g_value_get_string (value), ==, lrg_node_get_guid (node (f, "Tree")));
		g_assert_cmpuint (problems (f, NULL), ==, 0);
	}

	/* the trailer stands 1.9 m too far back: it is brought to the hitch, and one undo takes both back */
	lrg_editor_select (f->editor, node (f, "Trailer"), FALSE);
	efx_ipc_ok (f, "{'id':5,'method':'vehicle.create','params':{'kind':'towing-coupling','parent':'Car'}}");
	g_assert_nonnull (lrg_node_find_component (car, "coupling3d"));
	g_assert_cmpuint (problems (f, NULL), ==, 0);
	efx_ipc_ok (f, "{'id':6,'method':'edit.undo'}");
	g_assert_null (lrg_node_find_component (node (f, "Car"), "coupling3d"));
	g_assert_cmpuint (problems (f, NULL), ==, 0);
}

int
main (int   argc,
      char *argv[])
{
	g_autofree gchar *here = NULL;
	g_autofree gchar *common = NULL;
	g_autofree gchar *own = NULL;
	g_autofree gchar *broken = NULL;
	g_autofree gchar *path = NULL;
	gint              status;

	g_test_init (&argc, &argv, NULL);
	/* a vehicle without meshes, before those that are real */
	here = g_dir_make_tmp ("lrg-vehicles-XXXXXX", NULL);
	g_assert_nonnull (here);
	common = g_build_filename (here, "common", NULL);
	own = g_build_filename (here, "small", NULL);
	broken = g_build_filename (here, "broken", NULL);
	put_file (common, "part.txt", "common\n");
	put_file (own, "small.vehicle.yaml", small_file);
	put_file (own, "small.rprefab", small_prefab);
	{
		g_autofree gchar *trailer = g_build_filename (here, "trailer", NULL);

		put_file (trailer, "trailer.vehicle.yaml", trailer_file);
	}
	put_file (broken, "broken.vehicle.yaml", "name: Broken\naxles: 7\n");
	path = g_strconcat (here, G_SEARCHPATH_SEPARATOR_S, g_test_get_dir (G_TEST_DIST), "/../data/vehicles", NULL);
	g_setenv ("LRG_VEHICLE_PATH", path, TRUE);

	g_test_add ("/editor-app-vehicle/info", EditorAppFixture, NULL, efx_setup, test_info, efx_teardown);
	g_test_add ("/editor-app-vehicle/real", EditorAppFixture, NULL, efx_setup, test_real, efx_teardown);
	g_test_add ("/editor-app-vehicle/problems", EditorAppFixture, NULL, efx_setup, test_problems, efx_teardown);
	g_test_add ("/editor-app-vehicle/path", EditorAppFixture, NULL, efx_setup, test_path, efx_teardown);
	g_test_add ("/editor-app-vehicle/create", EditorAppFixture, NULL, efx_setup, test_create, efx_teardown);
	g_test_add ("/editor-app-vehicle/systems", EditorAppFixture, NULL, efx_setup, test_systems, efx_teardown);
	g_test_add ("/editor-app-vehicle/inspector", EditorAppFixture, NULL, efx_setup, test_inspector, efx_teardown);
	g_test_add ("/editor-app-vehicle/drivers", EditorAppFixture, NULL, efx_setup, test_drivers, efx_teardown);
	g_test_add ("/editor-app-vehicle/towing", EditorAppFixture, NULL, efx_setup, test_towing, efx_teardown);
	g_test_add ("/editor-app-vehicle/towing-create", EditorAppFixture, NULL, efx_setup, test_towing_create, efx_teardown);
	g_test_add ("/editor-app-vehicle/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	g_test_add ("/editor-app-vehicle/drive", EditorAppFixture, NULL, efx_setup, test_drive, efx_teardown);
	g_test_add ("/editor-app-vehicle/faults", EditorAppFixture, NULL, efx_setup, test_faults, efx_teardown);
	g_test_add ("/editor-app-vehicle/crash", EditorAppFixture, NULL, efx_setup, test_crash, efx_teardown);
	g_test_add ("/editor-app-vehicle/tune", EditorAppFixture, NULL, efx_setup, test_tune, efx_teardown);
	g_test_add ("/editor-app-vehicle/electric", EditorAppFixture, NULL, efx_setup, test_electric, efx_teardown);
	status = g_test_run ();
	efx_rm_rf (here);
	return status;
}
