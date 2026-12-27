/* test-editor-app-life.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The living world in lrgeditor, frame by frame without a window: the life.* methods,
 * what is found wrong in a level, the time slider, and the Life panel.
 */

#include "editor-app-fixture.h"
#include <raylib.h>
#include <math.h>

#define NODE(name, x, y, z, more) \
	"  - {name: " name ", transform: {location: [" #x ", " #y ", " #z "]}, components: [" more "]}\n"
#define HEAD "type: level\nname: valley\ndefault_view: 3d\nnodes:\n"
#define LIFE NODE ("Life", 0, 0, 0, "{type: life3d, props: {hour: 9}}")
#define GRASS NODE ("Meadow", 0, 0, 12, "{type: place3d, props: {kind: grass, radius: 8, seats: 0}}")
#define WATER NODE ("Pond", 14, 0, 0, "{type: place3d, props: {kind: water, radius: 3, seats: 0}}")

/* A valley where nobody lacks anything. */
#define VALLEY \
	HEAD LIFE GRASS WATER \
	NODE ("Bella", 0, 0, 0, "{type: creature3d, props: {species: deer}}") \
	NODE ("Fern", 3, 0, 1, "{type: creature3d, props: {species: deer}}") \
	NODE ("Range", 0, 0, 0, "{type: region3d, props: {radius: 400, animals: 'deer: 20'}}")

static void
open_level (EditorAppFixture *f,
            const gchar      *text)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;

	if (lrg_editor_app_get_project_dir (f->app) == NULL)
	{
		g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Valley", &error));
		g_assert_no_error (error);
	}
	path = g_build_filename (f->project, "levels", "valley.rlevel", NULL);
	g_assert_true (g_file_set_contents (path, text, -1, &error));
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/valley.rlevel','force':true}}");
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

static void
refuse (EditorAppFixture *f,
        const gchar      *method,
        const gchar      *params,
        const gchar      *word)
{
	g_autofree gchar *request = g_strdup_printf ("{'id':90,'method':'%s','params':%s}", method, params);
	g_autofree gchar *reply = efx_ipc (f, request);

	g_test_message ("%s %s: %s", method, params, reply);
	g_assert_nonnull (strstr (reply, "\"error\""));
	g_assert_nonnull (strstr (reply, word));
}

static LrgNode *
node (EditorAppFixture *f,
      const gchar      *name)
{
	LrgNode *n = lrg_editor_find_node (f->editor, name);

	g_assert_nonnull (n);
	return n;
}

static JsonObject *
one (JsonObject  *info,
     const gchar *list,
     const gchar *name)
{
	JsonArray *a = json_object_get_array_member (info, list);
	guint      i;

	for (i = 0; i < json_array_get_length (a); i++)
		if (g_strcmp0 (json_object_get_string_member (json_array_get_object_element (a, i), "name"), name) == 0)
			return json_array_get_object_element (a, i);
	g_error ("no %s in %s", name, list);
	return NULL;
}

static guint
faults (JsonObject  *info,
        const gchar *kind,
        const gchar *word)
{
	JsonArray *a = json_object_get_array_member (info, "findings");
	guint      n = 0;
	guint      i;

	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonObject *o = json_array_get_object_element (a, i);

		if (kind != NULL && strcmp (json_object_get_string_member (o, "kind"), kind) != 0)
			continue;
		if (kind == NULL)
			g_test_message ("%s: %s", json_object_get_string_member (o, "kind"), json_object_get_string_member (o, "text"));
		if (word != NULL && strstr (json_object_get_string_member (o, "text"), word) == NULL)
			continue;
		n++;
	}
	return n;
}

/* ----- Asking ----- */

static void
test_info (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode) keep = NULL;
	g_autofree gchar   *before = NULL;
	g_autofree gchar   *after = NULL;
	JsonObject         *o;
	JsonObject         *part;

	open_level (f, VALLEY);
	before = lrg_editor_serialize (f->editor);
	o = ask (f, "{'id':2,'method':'life.info'}", &keep);
	g_assert_cmpuint (faults (o, NULL, NULL), ==, 0);
	g_assert_true (json_object_get_boolean_member (o, "has_life"));
	g_assert_cmpfloat (fabs (json_object_get_double_member (o, "hour") - 9.0), <, 0.2);
	part = json_object_get_object_member (o, "weather");
	g_assert_cmpfloat (json_object_get_double_member (part, "celsius"), >, -20.0);
	g_assert_cmpfloat (json_object_get_double_member (part, "celsius"), <, 45.0);
	part = one (o, "creatures", "Bella");
	g_assert_cmpstr (json_object_get_string_member (part, "species"), ==, "deer");
	g_assert_cmpstr (json_object_get_string_member (part, "node"), ==, lrg_node_get_guid (node (f, "Bella")));
	g_assert_true (json_object_get_boolean_member (part, "alive"));
	g_assert_cmpstr (json_object_get_string_member (part, "why"), !=, "");
	g_assert_cmpuint (json_object_get_size (json_object_get_object_member (part, "needs")), ==, 7);
	/* in short: what it knows is for life.read */
	g_assert_false (json_object_has_member (part, "memories"));
	part = one (o, "places", "Pond");
	g_assert_cmpstr (json_object_get_string_member (part, "kind"), ==, "water");
	g_assert_cmpstr (json_object_get_string_member (part, "node"), ==, lrg_node_get_guid (node (f, "Pond")));
	part = one (o, "regions", "Range");
	g_assert_cmpstr (json_object_get_string_member (part, "food"), ==, "grass");
	part = json_array_get_object_element (json_object_get_array_member (part, "animals"), 0);
	g_assert_cmpstr (json_object_get_string_member (part, "species"), ==, "deer");
	g_assert_cmpint (json_object_get_int_member (part, "count"), ==, 20);

	/* at another hour, which the level does not keep */
	o = ask (f, "{'id':3,'method':'life.info','params':{'hour':23,'seconds':1}}", &keep);
	g_assert_cmpfloat (fabs (json_object_get_double_member (o, "hour") - 23.0), <, 0.2);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	refuse (f, "life.info", "{'seconds':61}", "seconds");
	refuse (f, "life.info", "{'hour':-1}", "hour");
	/* a level without any life is no fault */
	open_level (f, HEAD "  - {name: Room}\n");
	o = ask (f, "{'id':4,'method':'life.info'}", &keep);
	g_assert_false (json_object_get_boolean_member (o, "has_life"));
	g_assert_cmpuint (faults (o, NULL, NULL), ==, 0);
}

/* Each fault in a level that has it.  A warning of the engine ends the test: what is
 * told here is not to be warned of besides. */
static void
test_findings (EditorAppFixture *f,
               gconstpointer     data)
{
#define DEER NODE ("Bella", 0, 0, 0, "{type: creature3d, props: {species: deer}}")
#define PERSON(name, more) NODE (name, 0, 0, 0, "{type: creature3d, props: {species: person" more "}}")
#define TABLE NODE ("Table", 2, 0, 0, "{type: place3d, props: {kind: food}}")
	static const struct { const gchar *kind; const gchar *word; const gchar *level; } cases[] = {
		{ "no-life", "1 creatures", HEAD DEER },
		{ "no-species", "unicorn", HEAD LIFE NODE ("Bella", 0, 0, 0, "{type: creature3d, props: {species: unicorn}}") },
		{ "no-species", "does not say", HEAD LIFE NODE ("Bella", 0, 0, 0, "{type: creature3d, props: {species: ''}}") },
		{ "no-species", "nothing.creature.yaml", HEAD LIFE NODE ("Bella", 0, 0, 0, "{type: creature3d, props: {species-path: nothing.creature.yaml}}") },
		{ "no-species", "own.creature.yaml", HEAD NODE ("Life", 0, 0, 0, "{type: life3d, props: {species: own.creature.yaml}}") },
		{ "no-species", "unicorn", HEAD LIFE NODE ("Range", 0, 0, 0, "{type: region3d, props: {animals: 'unicorn: 3'}}") },
		{ "no-list", "as \\\"deer: 40\\\"", HEAD LIFE NODE ("Range", 0, 0, 0, "{type: region3d, props: {animals: 'many deer'}}") },
		{ "no-routine", "juggler", HEAD LIFE WATER TABLE PERSON ("Tom", ", routine: juggler") },
		{ "no-routine", "day.routine.yaml", HEAD LIFE WATER TABLE PERSON ("Tom", ", routine-path: day.routine.yaml") },
		{ "no-place", "work", HEAD LIFE WATER TABLE NODE ("Bed", 5, 0, 0, "{type: place3d, props: {kind: bed}}") PERSON ("Tom", ", routine: worker") },
		{ "no-date", "2026-06-15", HEAD NODE ("Life", 0, 0, 0, "{type: life3d, props: {date: midsummer}}") },
		{ "no-wind", "strong", HEAD NODE ("Life", 0, 0, 0, "{type: life3d, props: {wind: '1000 strong'}}") },
		{ "no-climate", "moon", HEAD NODE ("Life", 0, 0, 0, "{type: life3d, props: {climate: moon}}") },
		{ "no-food", "grass", HEAD LIFE WATER DEER },
		{ "no-water", "Bella", HEAD LIFE GRASS DEER },
		{ "no-owner", "Nobody", HEAD LIFE NODE ("Bed", 5, 0, 0, "{type: place3d, props: {kind: bed, owner: Nobody}}") },
		{ "no-switch", "Lamp", HEAD LIFE NODE ("Desk", 5, 0, 0, "{type: place3d, props: {kind: work, turns-on: Lamp}}") },
		{ "few-beds", "2 people have 1 beds", HEAD LIFE WATER TABLE NODE ("Bed", 5, 0, 0, "{type: place3d, props: {kind: bed}}") PERSON ("Tom", "") PERSON ("Ann", "") },
		{ "hungry-region", "Range", HEAD LIFE NODE ("Range", 0, 0, 0, "{type: region3d, props: {radius: 50, animals: 'deer: 500', most: 100, grows: 10}}") }
	};
	g_autoptr(JsonNode) keep = NULL;
	guint               i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *word = g_strcompress (cases[i].word);
		JsonObject       *o;

		open_level (f, cases[i].level);
		o = ask (f, "{'id':2,'method':'life.info'}", &keep);
		g_test_message ("for %s:", cases[i].kind);
		(void) faults (o, NULL, NULL);
		g_assert_cmpuint (faults (o, cases[i].kind, word), ==, 1);
	}
	/* those that are nearly wrong, and are not */
	open_level (f, HEAD LIFE WATER TABLE NODE ("Bed", 5, 0, 0, "{type: place3d, props: {kind: bed, owner: person}}")
	                 NODE ("Desk", 8, 0, 0, "{type: place3d, props: {kind: work, turns-on: Lamp}}")
	                 NODE ("Lamp", 8, 1, 0, "{type: appliance3d, props: {kind: lamp}}") PERSON ("Tom", ", routine: worker"));
	g_assert_cmpuint (faults (ask (f, "{'id':3,'method':'life.info'}", &keep), NULL, NULL), ==, 0);
}

/* ----- Adding ----- */

static void
test_create (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(JsonNode) keep = NULL;
	g_autoptr(JsonNode) list = NULL;
	JsonArray          *items;
	JsonObject         *o;
	guint               i;

	open_level (f, HEAD "  - {name: Room}\n");
	items = json_object_get_array_member (ask (f, "{'id':2,'method':'life.items'}", &list), "items");
	g_assert_cmpuint (json_array_get_length (items), >=, 13);
	for (i = 0; i < json_array_get_length (items); i++)
	{
		const gchar      *kind = json_object_get_string_member (json_array_get_object_element (items, i), "kind");
		g_autofree gchar *request = g_strdup_printf ("{'id':3,'method':'life.create','params':{'kind':'%s','location':[%u,1,2]}}", kind, 3 * i);
		g_autofree gchar *before = lrg_editor_serialize (f->editor);
		g_autofree gchar *after = NULL;
		LrgNode          *made = node (f, json_object_get_string_member (ask (f, request, &keep), "node"));

		g_assert_cmpfloat (fabsf (lrg_node_get_location (made)->x - 3.0f * (gfloat) i), <, 1e-4f);
		g_assert_cmpuint (lrg_node_get_components (made)->len, >=, 1);
		(void) node (f, "Life");
		efx_ipc_ok (f, "{'id':4,'method':'edit.undo'}");
		after = lrg_editor_serialize (f->editor);
		g_assert_cmpstr (before, ==, after);
		efx_ipc_ok (f, "{'id':5,'method':'edit.redo'}");
	}
	refuse (f, "life.create", "{'kind':'life-unicorn'}", "life.items");
	refuse (f, "life.create", "{'kind':'life-deer','parent':'Nobody'}", "Nobody");
	/* all of them together lack nothing but a home for those who sleep outside */
	o = ask (f, "{'id':7,'method':'life.info'}", &keep);
	g_assert_true (json_object_get_boolean_member (o, "has_life"));
	g_assert_cmpuint (json_array_get_length (json_object_get_array_member (o, "creatures")), >=, 4);
	g_assert_cmpuint (faults (o, "no-water", NULL) + faults (o, "no-species", NULL) + faults (o, "no-life", NULL), ==, 0);
	efx_frames (f, 3);
}

/* Each preset on a part of its type: the engine warns of a value that it does not know,
 * and warnings end this test. */
static void
test_presets (EditorAppFixture *f,
              gconstpointer     data)
{
	g_autoptr(JsonNode) keep = NULL;
	g_autoptr(JsonNode) reply = NULL;
	g_autoptr(GList)    types = NULL;
	JsonObject         *all;
	GList              *t;
	guint               n = 0;
	guint               i;

	open_level (f, HEAD "  - {name: Room}\n");
	all = ask (f, "{'id':2,'method':'life.presets'}", &keep);
	types = json_object_get_members (all);
	for (t = types; t != NULL; t = t->next)
	{
		JsonArray                  *names = json_object_get_array_member (all, t->data);
		g_autoptr(LrgNode)          made = lrg_node_new ("Preset");
		g_autoptr(LrgComponentDesc) desc = lrg_component_desc_new (t->data);

		g_assert_cmpuint (json_array_get_length (names), >, 0);
		lrg_node_add_component (made, desc);
		lrg_editor_insert_node (f->editor, made, NULL, -1);
		lrg_editor_select (f->editor, made, FALSE);
		for (i = 0; i < json_array_get_length (names); i++, n++)
		{
			g_autofree gchar *request = g_strdup_printf ("{\"id\":3,\"method\":\"air.preset\",\"params\":{\"node\":\"%s\",\"name\":\"%s\"}}",
			                                             lrg_node_get_guid (made), json_array_get_string_element (names, i));
			JsonObject       *o;

			(void) ask (f, request, &reply);
			o = ask (f, "{'id':4,'method':'life.info','params':{'seconds':0}}", &reply);
			g_assert_cmpuint (faults (o, "no-species", NULL) + faults (o, "no-routine", NULL) + faults (o, "no-date", NULL) + faults (o, "no-wind", NULL)
			                  + faults (o, "no-climate", NULL) + faults (o, "no-list", NULL), ==, 0);
		}
		efx_frames (f, 2);
	}
	g_assert_cmpuint (n, >=, 25);
	g_assert_cmpuint (json_object_get_size (ask (f, "{'id':5,'method':'life.presets','params':{'type':'place3d'}}", &reply)), ==, 1);
}

/* ----- The panel ----- */

static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	g_autoptr(LrgPaintList) list = lrg_paint_list_new ();
	g_autoptr(JsonNode)     keep = NULL;
	LrgEditorLifePanel     *panel;
	LrgEditorView           view;
	JsonObject             *o;
	guint                   bodies;
	guint                   i;

	open_level (f, VALLEY);
	panel = lrg_editor_life_panel_find (f->app);
	g_assert_nonnull (panel);
	lrg_editor_view_init_default (&view, 1280.0f, 720.0f);
	/* nothing is drawn before somebody asks */
	g_assert_cmpint (lrg_editor_life_panel_get_overlay (panel), ==, LRG_EDITOR_LIFE_OVERLAY_NONE);
	g_assert_cmpuint (lrg_editor_life_panel_record_overlay (panel, draw), ==, 0);
	g_assert_cmpuint (lrg_editor_life_panel_paint (panel, list, lrg_theme_get_default (), &view, 0.0f, 0.0f, 1.0f), ==, 0);
	for (i = LRG_EDITOR_LIFE_PAGE_LEVEL; i <= LRG_EDITOR_LIFE_PAGE_CHECK; i++)
	{
		lrg_editor_life_panel_set_page (panel, (LrgEditorLifePage) i);
		g_assert_cmpint (lrg_editor_life_panel_get_page (panel), ==, (gint) i);
		efx_frames (f, 2);
	}
	o = ask (f, "{'id':2,'method':'life.show','params':{'page':'creatures','overlay':'wants','creature':'Bella'}}", &keep);
	g_assert_cmpstr (json_object_get_string_member (o, "page"), ==, "creatures");
	g_assert_cmpstr (json_object_get_string_member (o, "overlay"), ==, "wants");
	g_assert_cmpint (json_object_get_int_member (o, "creature"), >, 0);
	efx_frames (f, 3);
	/* a box and a line for each, at least */
	bodies = lrg_editor_life_panel_record_overlay (panel, draw);
	g_assert_cmpuint (bodies, >=, 4);
	g_assert_cmpuint (lrg_editor_life_panel_paint (panel, list, lrg_theme_get_default (), &view, 0.0f, 0.0f, 1.0f), >, 0);
	/* the actions turn it on and off, and each shows more than the bodies */
	g_assert_true (lrg_editor_app_activate_action (f->app, "life.overlay-land"));
	g_assert_cmpint (lrg_editor_life_panel_get_overlay (panel), ==, LRG_EDITOR_LIFE_OVERLAY_LAND);
	efx_frames (f, 2);
	g_assert_cmpuint (lrg_editor_life_panel_record_overlay (panel, draw), >=, 7);
	g_assert_true (lrg_editor_app_activate_action (f->app, "life.overlay-senses"));
	efx_frames (f, 2);
	g_assert_cmpuint (lrg_editor_life_panel_record_overlay (panel, draw), >=, 5);
	g_assert_true (lrg_editor_app_activate_action (f->app, "life.overlay-scent"));
	efx_frames (f, 2);
	g_assert_cmpuint (lrg_editor_life_panel_record_overlay (panel, draw), >=, 5);
	g_assert_true (lrg_editor_app_activate_action (f->app, "life.overlay-scent"));
	g_assert_cmpint (lrg_editor_life_panel_get_overlay (panel), ==, LRG_EDITOR_LIFE_OVERLAY_NONE);
	g_assert_true (lrg_editor_app_activate_action (f->app, "life.check"));
	g_assert_cmpint (lrg_editor_life_panel_get_page (panel), ==, LRG_EDITOR_LIFE_PAGE_CHECK);
	g_assert_true (lrg_editor_app_activate_action (f->app, "life.show"));
	efx_frames (f, 3);
	refuse (f, "life.show", "{'page':'kitchen'}", "creatures");
	refuse (f, "life.show", "{'overlay':7}", "overlay");
	refuse (f, "life.show", "{'creature':'Nobody'}", "Nobody");
	/* a level with nothing of it, and none at all */
	open_level (f, HEAD "  - {name: Room}\n");
	lrg_editor_life_panel_set_overlay (panel, LRG_EDITOR_LIFE_OVERLAY_LAND);
	g_assert_true (lrg_editor_app_activate_action (f->app, "life.check"));
	efx_frames (f, 3);
	g_assert_cmpuint (lrg_editor_life_panel_record_overlay (panel, draw), ==, 0);
	{
		/* a second one of its own, which goes alone */
		g_autoptr(LrgEditorLifePanel) other = lrg_editor_life_panel_new (f->app);

		g_assert_true (other != panel);
	}
}

/* A click on a creature in the list selects its node, and what it is about is shown. */
static void
test_list (EditorAppFixture *f,
           gconstpointer     data)
{
	LrgWidget *rows;
	gfloat     x;
	gfloat     y;
	gfloat     w;
	gfloat     h;

	open_level (f, VALLEY);
	efx_ipc_ok (f, "{'id':2,'method':'life.show','params':{'page':'creatures'}}");
	efx_frames (f, 4);
	g_assert_false (lrg_widget_get_visible (efx_find (f, "life-needs")));
	rows = efx_find (f, "life-creatures");
	g_assert_nonnull (rows);
	efx_rect_of (rows, &x, &y, &w, &h);
	/* two rows: the second is Fern */
	efx_click (f, x + 40.0f, y + 0.75f * h);
	efx_frames (f, 3);
	g_assert_true (lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor)) == node (f, "Fern"));
	g_assert_true (lrg_widget_get_visible (efx_find (f, "life-needs")));
	lrg_editor_select (f->editor, node (f, "Pond"), FALSE);
	efx_frames (f, 3);
	g_assert_false (lrg_widget_get_visible (efx_find (f, "life-needs")));
}

/* ----- Time ----- */

static gdouble
hour_of (EditorAppFixture *f)
{
	LrgComponentDesc *desc = lrg_node_find_component (node (f, "Life"), "life3d");
	const GValue     *value = lrg_component_desc_get_value (desc, "hour");
	g_auto(GValue)    number = G_VALUE_INIT;

	g_value_init (&number, G_TYPE_DOUBLE);
	g_assert_true (g_value_transform (value, &number));
	return g_value_get_double (&number);
}

static void
drag_time (EditorAppFixture *f,
           gdouble           to)
{
	LrgWidget *slider = efx_find (f, "life-time");
	gfloat     x;
	gfloat     y;
	gfloat     w;
	gfloat     h;

	g_assert_nonnull (slider);
	efx_rect_of (slider, &x, &y, &w, &h);
	efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x + 0.5f * w, y + 0.5f * h, x + (gfloat) (to / 24.0) * w, y + 0.5f * h, 4);
	/* it counts when it has rested */
	g_usleep (350000);
	efx_frames (f, 3);
}

static void
test_time (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode) keep = NULL;
	g_autofree gchar   *before = NULL;
	g_autofree gchar   *after = NULL;
	JsonObject         *o;

	open_level (f, VALLEY);
	before = lrg_editor_serialize (f->editor);
	efx_ipc_ok (f, "{'id':2,'method':'life.show','params':{'page':'level'}}");
	efx_frames (f, 4);
	/* another hour is only looked at, until it is made that of the level */
	drag_time (f, 18.0);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	g_assert_true (lrg_widget_get_visible (efx_find (f, "life-begin")));
	efx_click_widget (f, efx_find (f, "life-begin"));
	efx_frames (f, 3);
	g_test_message ("begins at %.2f", hour_of (f));
	g_assert_cmpfloat (fabs (hour_of (f) - 18.0), <, 1.0);
	g_assert_false (lrg_widget_get_visible (efx_find (f, "life-begin")));
	efx_ipc_ok (f, "{'id':3,'method':'edit.undo'}");
	g_clear_pointer (&after, g_free);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);

	/* by a method, one step for both */
	o = ask (f, "{'id':4,'method':'life.time','params':{'hour':6.5,'day_length':600}}", &keep);
	g_assert_cmpfloat (json_object_get_double_member (o, "hour"), ==, 6.5);
	g_assert_cmpfloat (json_object_get_double_member (o, "day_length"), ==, 600.0);
	g_assert_false (json_object_get_boolean_member (o, "playing"));
	g_assert_cmpfloat (hour_of (f), ==, 6.5);
	efx_ipc_ok (f, "{'id':5,'method':'edit.undo'}");
	g_clear_pointer (&after, g_free);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	refuse (f, "life.time", "{'hour':25}", "hour");
	refuse (f, "life.time", "{'skip':1}", "does not play");
	refuse (f, "life.time", "{'paused':true}", "does not play");
	refuse (f, "life.send", "{'creature':'Bella','location':[1,0,1]}", "does not play");
	refuse (f, "life.need", "{'creature':'Bella','need':'food','hours':50}", "does not play");
	open_level (f, HEAD "  - {name: Room}\n");
	refuse (f, "life.time", "{'hour':5}", "life3d");
}

static void
play_for (EditorAppFixture *f,
          guint             frames)
{
	guint i;

	for (i = 0; i < frames; i++)
	{
		efx_frame (f);
		g_usleep (5000);
	}
}

/* While it plays: who is there, what they think, and what one can do to them. */
static void
test_play (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode) keep = NULL;
	g_autofree gchar   *before = NULL;
	g_autofree gchar   *after = NULL;
	g_autofree gchar   *id = NULL;
	JsonObject         *o;
	gdouble             x;

	open_level (f, VALLEY);
	before = lrg_editor_serialize (f->editor);
	o = ask (f, "{'id':2,'method':'life.read','params':{'creature':'Bella'}}", &keep);
	g_assert_false (json_object_get_boolean_member (o, "playing"));
	g_assert_true (json_object_has_member (o, "memories"));
	efx_ipc_ok (f, "{'id':3,'method':'life.show','params':{'page':'level','overlay':'wants'}}");
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	play_for (f, 60);
	o = ask (f, "{'id':4,'method':'life.read','params':{'creature':'Bella'}}", &keep);
	g_assert_true (json_object_get_boolean_member (o, "playing"));
	/* its fellow is seen, and by name */
	g_assert_nonnull (strstr (json_array_get_length (json_object_get_array_member (o, "senses")) > 0
	                          ? json_object_get_string_member (json_array_get_object_element (json_object_get_array_member (o, "senses"), 0), "what") : "nobody", "e"));
	id = g_strdup_printf ("{'id':5,'method':'life.read','params':{'creature':'#%d'}}", (gint) json_object_get_int_member (o, "id"));
	g_assert_cmpstr (json_object_get_string_member (ask (f, id, &keep), "name"), ==, "Bella");

	/* hungry for two days, it eats; sent away, it goes */
	efx_ipc_ok (f, "{'id':6,'method':'life.need','params':{'creature':'Bella','need':'food','hours':48}}");
	play_for (f, 90);
	o = ask (f, "{'id':7,'method':'life.read','params':{'creature':'Bella'}}", &keep);
	g_assert_cmpstr (json_object_get_string_member (o, "action"), ==, "eat");
	x = json_array_get_double_element (json_object_get_array_member (o, "location"), 0);
	o = ask (f, "{'id':8,'method':'life.send','params':{'creature':'Bella','location':[-40,0,0],'pace':6}}", &keep);
	g_assert_true (json_object_get_boolean_member (o, "sent"));
	play_for (f, 90);
	o = ask (f, "{'id':9,'method':'life.read','params':{'creature':'Bella'}}", &keep);
	g_assert_cmpfloat (json_array_get_double_element (json_object_get_array_member (o, "location"), 0), <, x - 1.0);
	g_assert_false (json_object_get_boolean_member (ask (f, "{'id':10,'method':'life.send','params':{'creature':'Bella'}}", &keep), "sent"));
	refuse (f, "life.need", "{'creature':'Bella','need':'food'}", "hours");
	refuse (f, "life.need", "{'creature':'Bella','need':'fame','hours':1}", "need");
	refuse (f, "life.need", "{'creature':'Nobody','need':'food','hours':1}", "Nobody");
	refuse (f, "life.need", "{'creature':'Bella','need':'safety','hours':1}", "safety");
	refuse (f, "life.send", "{'creature':'Bella','location':[1,2]}", "location");
	refuse (f, "life.show", "{'hour':5}", "life.time");

	/* the time runs forward: to six tomorrow, then an hour more, then it stands */
	o = ask (f, "{'id':11,'method':'life.time','params':{'hour':6}}", &keep);
	g_assert_cmpfloat (fabs (json_object_get_double_member (o, "hour") - 6.0), <, 0.01);
	o = ask (f, "{'id':12,'method':'life.time','params':{'skip':1,'paused':true}}", &keep);
	g_assert_cmpfloat (fabs (json_object_get_double_member (o, "hour") - 7.0), <, 0.01);
	play_for (f, 20);
	o = ask (f, "{'id':13,'method':'life.time','params':{'paused':false,'day_length':60}}", &keep);
	g_assert_cmpfloat (fabs (json_object_get_double_member (o, "hour") - 7.0), <, 0.01);
	play_for (f, 60);
	g_assert_cmpfloat (json_object_get_double_member (ask (f, "{'id':14,'method':'life.time'}", &keep), "hour"), >, 7.02);
	/* the slider does the same */
	efx_ipc_ok (f, "{'id':15,'method':'life.time','params':{'paused':true}}");
	play_for (f, 60);
	drag_time (f, 12.0);
	x = json_object_get_double_member (ask (f, "{'id':16,'method':'life.time'}", &keep), "hour");
	g_test_message ("slider: %.2f", x);
	g_assert_cmpfloat (fabs (x - 12.0), <, 1.0);
	efx_click_widget (f, efx_find (f, "life-pause"));
	g_assert_false (json_object_get_boolean_member (ask (f, "{'id':17,'method':'life.time'}", &keep), "paused"));

	/* nothing of all that is left in the level */
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
	efx_frames (f, 4);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add ("/editor-app-life/info", EditorAppFixture, NULL, efx_setup, test_info, efx_teardown);
	g_test_add ("/editor-app-life/findings", EditorAppFixture, NULL, efx_setup, test_findings, efx_teardown);
	g_test_add ("/editor-app-life/create", EditorAppFixture, NULL, efx_setup, test_create, efx_teardown);
	g_test_add ("/editor-app-life/presets", EditorAppFixture, NULL, efx_setup, test_presets, efx_teardown);
	g_test_add ("/editor-app-life/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	g_test_add ("/editor-app-life/list", EditorAppFixture, NULL, efx_setup, test_list, efx_teardown);
	g_test_add ("/editor-app-life/time", EditorAppFixture, NULL, efx_setup, test_time, efx_teardown);
	g_test_add ("/editor-app-life/play", EditorAppFixture, NULL, efx_setup, test_play, efx_teardown);
	return g_test_run ();
}
