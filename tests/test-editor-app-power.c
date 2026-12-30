/* test-editor-app-power.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Electricity and machines in lrgeditor, frame by frame without a window: the power.*
 * methods, what is found wrong in a level, cables that are drawn, and the Power panel.
 */

#include "editor-app-fixture.h"
#include <raylib.h>
#include <math.h>

#define NODE(name, x, y, z, more) \
	"  - {name: " name ", transform: {location: [" #x ", " #y ", " #z "]}, components: [" more "]}\n"

/* A house that works. */
#define HOUSE \
	"type: level\nname: house\ndefault_view: 3d\nnodes:\n" \
	NODE ("Electric", 0, 0, 0, "{type: electric3d}") \
	NODE ("Mains", 0, 1.5, 0, "{type: power-source3d, props: {volts: 230, ohms: 0.25}}") \
	NODE ("Main", 0.3, 1.5, 0, "{type: breaker3d, props: {from: Mains, kind: residual}}") \
	NODE ("Lights", 0.6, 1.5, 0, "{type: breaker3d, props: {from: Main, amps: 10}}") \
	NODE ("Line", 0, 0, 0, "{type: wire3d, props: {from: Lights, to: Box, area: 1.5}}") \
	NODE ("Box", 6, 1.5, 0, "{type: socket3d}") \
	NODE ("Button", 6, 1.1, 0, "{type: control3d, props: {value: 1}}") \
	NODE ("Lamp", 6, 2.4, 0, "{type: appliance3d, props: {kind: lamp, watts: 60, from: Box, control: Button}}, {type: light}, {type: lamp3d}")

static void
open_level (EditorAppFixture *f,
            const gchar      *text)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;

	if (lrg_editor_app_get_project_dir (f->app) == NULL)
	{
		g_assert_true (lrg_editor_app_new_project (f->app, f->project, "House", &error));
		g_assert_no_error (error);
	}
	path = g_build_filename (f->project, "levels", "house.rlevel", NULL);
	g_assert_true (g_file_set_contents (path, text, -1, &error));
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/house.rlevel','force':true}}");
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

/* The one of @list that is called @name. */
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

/* How often a kind of fault was found, and whether its text has @word. */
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
	g_autofree gchar   *bad = NULL;
	JsonObject         *o;
	JsonObject         *part;

	open_level (f, HOUSE);
	before = lrg_editor_serialize (f->editor);
	o = ask (f, "{'id':2,'method':'power.info','params':{'seconds':2}}", &keep);
	g_assert_cmpuint (faults (o, NULL, NULL), ==, 0);
	g_assert_true (json_object_get_boolean_member (o, "has_electric"));
	g_assert_false (json_object_get_boolean_member (o, "has_machine"));
	part = one (o, "parts", "Lamp");
	g_assert_cmpstr (json_object_get_string_member (part, "kind"), ==, "lamp");
	g_assert_cmpstr (json_object_get_string_member (part, "from"), ==, "Box");
	g_assert_cmpstr (json_object_get_string_member (part, "control"), ==, "Button");
	g_assert_cmpstr (json_object_get_string_member (part, "node"), ==, lrg_node_get_guid (node (f, "Lamp")));
	g_assert_cmpfloat (fabs (json_object_get_double_member (part, "watts") - 60.0), <, 1.0);
	g_assert_cmpfloat (fabs (json_object_get_double_member (o, "taken_watts") - json_object_get_double_member (part, "watts")), <, 0.1);
	g_assert_cmpfloat (json_object_get_double_member (o, "lost_watts"), >, 0.0);
	part = one (o, "parts", "Line");
	g_assert_cmpfloat (json_object_get_double_member (part, "bears_amps"), >, 15.0);
	g_assert_cmpfloat (json_object_get_double_member (part, "bears_amps"), <, 25.0);
	part = one (o, "logic", "Button");
	g_assert_true (json_object_get_boolean_member (part, "on"));
	/* asking changes nothing */
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	bad = efx_ipc (f, "{'id':3,'method':'power.info','params':{'seconds':61}}");
	g_assert_nonnull (strstr (bad, "seconds"));
}

/* Each fault in a level that has it, and in no level that has not. */
static void
test_findings (EditorAppFixture *f,
               gconstpointer     data)
{
#define HEAD "type: level\nname: house\ndefault_view: 3d\nnodes:\n"
#define ELECTRIC NODE ("Electric", 0, 0, 0, "{type: electric3d}")
#define MAINS NODE ("Mains", 0, 1.5, 0, "{type: power-source3d}")
	static const struct { const gchar *kind; const gchar *word; const gchar *level; } cases[] = {
		{ "no-electric", "2 things", HEAD MAINS NODE ("Button", 0, 0, 0, "{type: control3d}") },
		{ "no-source", "no mains", HEAD ELECTRIC NODE ("Box", 0, 0, 0, "{type: socket3d}") },
		{ "loose", "Lamp: Nowhere", HEAD ELECTRIC MAINS NODE ("Lamp", 0, 0, 0, "{type: appliance3d, props: {from: Nowhere}}") },
		{ "loose", "Run: Nobody", HEAD ELECTRIC MAINS NODE ("Run", 0, 0, 0, "{type: control3d, props: {kind: or, inputs: Nobody}}") },
		{ "no-inputs", "Run", HEAD ELECTRIC MAINS NODE ("Run", 0, 0, 0, "{type: control3d, props: {kind: latch, inputs: ' '}}") },
		{ "unfed", "Lamp", HEAD ELECTRIC MAINS NODE ("Lamp", 0, 0, 0, "{type: appliance3d}") },
		{ "unguarded", "Line", HEAD ELECTRIC MAINS NODE ("Line", 0, 0, 0, "{type: wire3d, props: {from: Mains, to: Box}}") NODE ("Box", 5, 0, 0, "{type: socket3d}") },
		{ "guard-too-large", "63 A", HEAD ELECTRIC MAINS NODE ("Fuse", 0, 0, 0, "{type: breaker3d, props: {kind: fuse, amps: 63, from: Mains}}")
		  NODE ("Line", 0, 0, 0, "{type: wire3d, props: {from: Fuse, to: Box}}") NODE ("Box", 5, 0, 0, "{type: socket3d}") },
		{ "too-thin", "bear", HEAD ELECTRIC MAINS NODE ("Line", 0, 0, 0, "{type: wire3d, props: {from: Mains, to: Oven, area: 0.75}}")
		  NODE ("Oven", 5, 0, 0, "{type: appliance3d, props: {kind: heater, watts: 7000}}") },
		{ "opened", "a short", HEAD ELECTRIC MAINS NODE ("Fuse", 0, 0, 0, "{type: breaker3d, props: {kind: breaker, amps: 6, from: Mains}}")
		  NODE ("Oven", 5, 0, 0, "{type: appliance3d, props: {kind: heater, watts: 20000, from: Fuse}}") },
		{ "few-volts", "230 V", HEAD ELECTRIC MAINS NODE ("Line", 0, 0, 0, "{type: wire3d, props: {from: Mains, to: Oven, area: 1.5, length: 200}}")
		  NODE ("Oven", 5, 0, 0, "{type: appliance3d, props: {kind: heater, watts: 2000}}") },
		{ "many-volts", "12 V", HEAD ELECTRIC MAINS NODE ("Oven", 5, 0, 0, "{type: appliance3d, props: {kind: heater, volts: 12, watts: 10, from: Mains}}") },
		{ "always-on", "Eye", HEAD ELECTRIC MAINS NODE ("Eye", 5, 0, 0, "{type: sensor3d}") },
		{ "no-machine", "1 motors", HEAD ELECTRIC MAINS NODE ("Saw", 5, 0, 0, "{type: motor3d, props: {from: Mains}}") }
	};
	g_autoptr(JsonNode) keep = NULL;
	guint               i;

	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		JsonObject *o;

		open_level (f, cases[i].level);
		o = ask (f, "{'id':2,'method':'power.info'}", &keep);
		g_test_message ("for %s:", cases[i].kind);
		(void) faults (o, NULL, NULL);
		g_assert_cmpuint (faults (o, cases[i].kind, cases[i].word), ==, 1);
	}
}

/* The usual sizes for the usual loads. */
static void
test_cable (EditorAppFixture *f,
            gconstpointer     data)
{
	static const struct { const gchar *params; gdouble area; } cases[] = {
		{ "{'amps':10,'length':10}", 1.5 },
		{ "{'amps':16,'length':15}", 1.5 },
		{ "{'amps':16,'length':50}", 4.0 },          /* by its length */
		{ "{'amps':16,'length':50,'loss':1}", 1.5 },
		{ "{'amps':60,'length':3,'volts':12}", 16.0 } /* a car */
	};
	static const gchar *const refused[] = { "{'length':10}", "{'amps':10}", "{'amps':-1,'length':10}", "{'amps':50000,'length':10}", "{'amps':'x','length':1}" };
	g_autoptr(JsonNode)       keep = NULL;
	guint                     i;

	open_level (f, HOUSE);
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *request = g_strdup_printf ("{'id':2,'method':'power.cable','params':%s}", cases[i].params);
		JsonObject       *o = ask (f, request, &keep);

		g_test_message ("%s: %g mm2 bears %g A, loses %g V", cases[i].params, json_object_get_double_member (o, "area"),
		                json_object_get_double_member (o, "bears_amps"), json_object_get_double_member (o, "loses_volts"));
		g_assert_cmpfloat (json_object_get_double_member (o, "area"), ==, cases[i].area);
	}
	for (i = 0; i < G_N_ELEMENTS (refused); i++)
	{
		g_autofree gchar *request = g_strdup_printf ("{'id':2,'method':'power.cable','params':%s}", refused[i]);
		g_autofree gchar *reply = efx_ipc (f, request);

		g_assert_nonnull (strstr (reply, "error"));
	}
}

/* ----- Adding ----- */

static void
test_create (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(JsonNode) keep = NULL;
	g_autoptr(JsonNode) list = NULL;
	g_autofree gchar   *bad = NULL;
	JsonArray          *items;
	guint               i;

	open_level (f, "type: level\nname: house\ndefault_view: 3d\nnodes:\n  - {name: Room}\n");
	items = json_object_get_array_member (ask (f, "{'id':2,'method':'power.items'}", &list), "items");
	g_assert_cmpuint (json_array_get_length (items), >=, 30);
	for (i = 0; i < json_array_get_length (items); i++)
	{
		const gchar      *kind = json_object_get_string_member (json_array_get_object_element (items, i), "kind");
		g_autofree gchar *request = g_strdup_printf ("{'id':3,'method':'power.create','params':{'kind':'%s','location':[2,1,2]}}", kind);
		g_autofree gchar *before = lrg_editor_serialize (f->editor);
		g_autofree gchar *after = NULL;
		LrgNode          *made = node (f, json_object_get_string_member (ask (f, request, &keep), "node"));

		g_assert_cmpfloat (fabsf (lrg_node_get_location (made)->x - 2.0f), <, 1e-4f);
		g_assert_cmpuint (lrg_node_get_components (made)->len, >=, 1);
		/* what it needs came with it, and goes with it */
		if (!g_str_has_prefix (kind, "machine"))
			(void) node (f, "Electricity");
		else
			(void) node (f, "Machines");
		efx_ipc_ok (f, "{'id':4,'method':'edit.undo'}");
		after = lrg_editor_serialize (f->editor);
		g_assert_cmpstr (before, ==, after);
		efx_ipc_ok (f, "{'id':5,'method':'edit.redo'}");
	}
	bad = efx_ipc (f, "{'id':6,'method':'power.create','params':{'kind':'power-magic'}}");
	g_assert_nonnull (strstr (bad, "power.items"));
	/* one of each kind of world, not one for each part */
	{
		JsonObject *o = ask (f, "{'id':7,'method':'power.info'}", &keep);

		g_assert_true (json_object_get_boolean_member (o, "has_electric"));
		g_assert_true (json_object_get_boolean_member (o, "has_machine"));
		g_assert_cmpuint (faults (o, "no-source", NULL) + faults (o, "loose", NULL), ==, 0);
	}
	efx_frames (f, 3);
}

/* Each preset on a part of its type; the editor warns of one that its type does not
 * know, and warnings end this test. */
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

	open_level (f, HOUSE);
	all = ask (f, "{'id':2,'method':'power.presets'}", &keep);
	types = json_object_get_members (all);
	for (t = types; t != NULL; t = t->next)
	{
		JsonArray                  *names = json_object_get_array_member (all, t->data);
		g_autoptr(LrgNode)          made = lrg_node_new ("Preset");
		g_autoptr(LrgComponentDesc) desc = lrg_component_desc_new (t->data);

		g_assert_cmpuint (json_array_get_length (names), >, 0);
		lrg_node_add_component (made, desc);
		lrg_editor_insert_node (f->editor, made, NULL, -1);
		for (i = 0; i < json_array_get_length (names); i++, n++)
		{
			g_autofree gchar *request = g_strdup_printf ("{\"id\":3,\"method\":\"air.preset\",\"params\":{\"node\":\"%s\",\"name\":\"%s\"}}",
			                                             lrg_node_get_guid (made), json_array_get_string_element (names, i));

			(void) ask (f, request, &reply);
			/* its watts are what it takes for itself, under a hundredth of what goes through */
			if (g_strcmp0 (t->data, "transformer3d") == 0)
			{
				/* an edit puts a new description in the place of the old one */
				LrgComponentDesc *now = g_ptr_array_index (lrg_node_get_components (made), 0);
				g_auto(GValue)    watts = G_VALUE_INIT;

				g_value_init (&watts, G_TYPE_DOUBLE);
				g_assert_true (g_value_transform (lrg_component_desc_get_value (now, "watts"), &watts));
				g_assert_cmpfloat (g_value_get_double (&watts), <=, 1000.0);
			}
		}
		lrg_editor_select (f->editor, made, FALSE);
		efx_frames (f, 2);
	}
	g_assert_cmpuint (n, >=, 50);
	g_assert_cmpuint (json_object_get_size (ask (f, "{'id':4,'method':'power.presets','params':{'type':'wire3d'}}", &reply)), ==, 1);
}

static void
test_connect (EditorAppFixture *f,
              gconstpointer     data)
{
	static const gchar *const refused[] = {
		"{'from':'Main'}", "{'from':'Main','to':'Nobody'}", "{'from':'Main','to':'Main'}", "{'from':'Main','to':'Button'}",
		"{'from':'Main','to':'Oven','cores':4}", "{'from':'Main','to':'Oven','via':[[1,2]]}", "{'from':'Main','to':'Oven','via':3}",
		"{'from':'Main','to':'Oven','via':[[1,2,'x']]}"
	};
	g_autoptr(JsonNode) keep = NULL;
	g_autofree gchar   *before = NULL;
	g_autofree gchar   *after = NULL;
	LrgNode            *cable;
	JsonObject         *part;
	guint               i;

	/* two ovens, and a name with a dot in it */
	open_level (f, HOUSE NODE ("Oven", 5, 1, 3, "{type: appliance3d, props: {kind: heater, watts: 2000}}")
	                 NODE ("Oven", 5, 1, 4, "{type: appliance3d, props: {kind: heater, watts: 1000}}")
	                 NODE ("No. 5", 5, 1, 5, "{type: appliance3d, props: {kind: heater, watts: 500}}"));
	before = lrg_editor_serialize (f->editor);
	for (i = 0; i < G_N_ELEMENTS (refused); i++)
	{
		g_autofree gchar *request = g_strdup_printf ("{'id':2,'method':'power.connect','params':%s}", refused[i]);
		g_autofree gchar *reply = efx_ipc (f, request);

		g_assert_nonnull (strstr (reply, "error"));
	}
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);

	/* along the ceiling: 1 up, 5.1 across, 3 along, 1.5 down or so */
	cable = node (f, json_object_get_string_member (ask (f, "{'id':3,'method':'power.connect','params':{'from':'Lights','to':'Oven','area':4,"
	                                                        "'via':[[0.6,3,0],[5,3,0],[5,3,3]],'name':'Oven Line'}}", &keep), "node"));
	g_assert_cmpstr (lrg_node_get_name (cable), ==, "Oven Line");
	g_assert_cmpuint (lrg_node_get_children (cable)->len, ==, 3);
	(void) ask (f, "{'id':4,'method':'power.connect','params':{'from':'Lights','to':'No. 5'}}", &keep);
	part = one (ask (f, "{'id':5,'method':'power.info'}", &keep), "parts", "Oven Line");
	g_assert_cmpfloat (json_object_get_double_member (part, "amps"), >, 8.0);
	g_assert_cmpuint (faults (json_node_get_object (keep), "loose", NULL), ==, 0);
	/* one of them has it, though both are called so */
	{
		const gdouble first = json_object_get_double_member (one (json_node_get_object (keep), "parts", "Oven"), "watts");

		g_assert_cmpfloat (first, >, 1800.0);
		g_assert_cmpfloat (json_object_get_double_member (one (json_node_get_object (keep), "parts", "Oven#2"), "watts"), ==, 0.0);
		g_assert_cmpfloat (json_object_get_double_member (one (json_node_get_object (keep), "parts", "No. 5"), "watts"), >, 450.0);
	}
	/* one step each */
	efx_ipc_ok (f, "{'id':6,'method':'edit.undo'}");
	efx_ipc_ok (f, "{'id':7,'method':'edit.undo'}");
	g_clear_pointer (&after, g_free);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
}

/* ----- The panel ----- */

/* An editor without a window has no viewport of its own. */
static void
show_viewport (EditorAppFixture *f)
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

/* Clicks in the viewport on a place of the level. */
static void
click_at (EditorAppFixture *f,
          gfloat            x,
          gfloat            y,
          gfloat            z)
{
	const LrgEditorView *view = &lrg_editor_view_state_get_camera (lrg_editor_app_get_view_state (f->app), 0)->view;
	const gfloat         at[3] = { x, y, z };
	gfloat               rx;
	gfloat               ry;
	gfloat               rw;
	gfloat               rh;
	gfloat               u;
	gfloat               v;

	efx_viewport_rect (f, &rx, &ry, &rw, &rh);
	g_assert_true (lrg_editor_view_project (view, at, &u, &v, NULL));
	g_assert_cmpfloat (u, >, 0.0f);
	g_assert_cmpfloat (u, <, view->width);
	g_assert_cmpfloat (v, >, 0.0f);
	g_assert_cmpfloat (v, <, view->height);
	efx_click (f, rx + u * rw / view->width, ry + v * rw / view->width);
	efx_frame (f);
}

static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	g_autoptr(LrgPaintList) list = lrg_paint_list_new ();
	g_autoptr(JsonNode)     keep = NULL;
	LrgEditorPowerPanel    *panel;
	LrgEditorView           view;
	JsonObject             *o;
	guint                   i;

	open_level (f, HOUSE);
	panel = lrg_editor_power_panel_find (f->app);
	g_assert_nonnull (panel);
	lrg_editor_view_init_default (&view, 1280.0f, 720.0f);
	/* nothing is drawn before somebody asks */
	g_assert_cmpint (lrg_editor_power_panel_get_overlay (panel), ==, LRG_EDITOR_POWER_OVERLAY_NONE);
	g_assert_cmpuint (lrg_editor_power_panel_record_overlay (panel, draw), ==, 0);
	g_assert_cmpuint (lrg_editor_power_panel_paint (panel, list, lrg_theme_get_default (), &view, 0.0f, 0.0f, 1.0f), ==, 0);
	for (i = LRG_EDITOR_POWER_PAGE_LEVEL; i <= LRG_EDITOR_POWER_PAGE_CHECK; i++)
	{
		lrg_editor_power_panel_set_page (panel, (LrgEditorPowerPage) i);
		g_assert_cmpint (lrg_editor_power_panel_get_page (panel), ==, (gint) i);
		efx_frames (f, 2);
	}
	o = ask (f, "{'id':2,'method':'power.show','params':{'page':'circuit','overlay':'amps'}}", &keep);
	g_assert_cmpstr (json_object_get_string_member (o, "page"), ==, "circuit");
	g_assert_cmpstr (json_object_get_string_member (o, "overlay"), ==, "amps");
	efx_frames (f, 3);
	/* six parts, one of them a cable of one line, and the control block is none */
	g_assert_cmpuint (lrg_editor_power_panel_record_overlay (panel, draw), >=, 6);
	g_assert_cmpuint (lrg_editor_power_panel_paint (panel, list, lrg_theme_get_default (), &view, 0.0f, 0.0f, 1.0f), >, 0);
	/* the actions turn it on and off */
	g_assert_true (lrg_editor_app_activate_action (f->app, "power.overlay-volts"));
	g_assert_cmpint (lrg_editor_power_panel_get_overlay (panel), ==, LRG_EDITOR_POWER_OVERLAY_VOLTS);
	efx_frames (f, 2);
	g_assert_true (lrg_editor_app_activate_action (f->app, "power.overlay-heat"));
	efx_frames (f, 2);
	g_assert_true (lrg_editor_app_activate_action (f->app, "power.overlay-heat"));
	g_assert_cmpint (lrg_editor_power_panel_get_overlay (panel), ==, LRG_EDITOR_POWER_OVERLAY_NONE);
	g_assert_true (lrg_editor_app_activate_action (f->app, "power.check"));
	g_assert_cmpint (lrg_editor_power_panel_get_page (panel), ==, LRG_EDITOR_POWER_PAGE_CHECK);
	g_assert_true (lrg_editor_app_activate_action (f->app, "power.show"));
	efx_frames (f, 3);
	{
		g_autofree gchar *bad = efx_ipc (f, "{'id':3,'method':'power.show','params':{'page':'kitchen'}}");
		g_autofree gchar *worse = efx_ipc (f, "{'id':4,'method':'power.show','params':{'overlay':7}}");

		g_assert_nonnull (strstr (bad, "circuit"));
		g_assert_nonnull (strstr (worse, "overlay"));
	}
	/* a level with nothing of it, and none at all */
	open_level (f, "type: level\nname: house\ndefault_view: 3d\nnodes:\n  - {name: Room}\n");
	lrg_editor_power_panel_set_overlay (panel, LRG_EDITOR_POWER_OVERLAY_VOLTS);
	g_assert_true (lrg_editor_app_activate_action (f->app, "power.check"));
	efx_frames (f, 3);
	g_assert_cmpuint (lrg_editor_power_panel_record_overlay (panel, draw), ==, 0);
	{
		/* a second one of its own, which goes alone */
		g_autoptr(LrgEditorPowerPanel) other = lrg_editor_power_panel_new (f->app);

		g_assert_true (other != panel);
	}
}

/* A cable by clicks: a breaker, two points, a socket. */
static void
test_draw_cable (EditorAppFixture *f,
                 gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autofree gchar    *before = NULL;
	g_autofree gchar    *after = NULL;
	LrgEditorPowerPanel *panel;
	LrgNode             *cable;
	JsonObject          *part;

	open_level (f, HOUSE NODE ("Oven", 3, 0.5, 2, "{type: appliance3d, props: {kind: heater, watts: 6000}}"));
	panel = lrg_editor_power_panel_find (f->app);
	show_viewport (f);
	{
		LrgEditorViewState  *vs = lrg_editor_app_get_view_state (f->app);
		LrgEditorViewCamera *cam = lrg_editor_view_state_get_camera (vs, 0);

		cam->view.orthographic = FALSE;
		cam->view_2d = FALSE;
		cam->view.position[0] = 2.5f;
		cam->view.position[1] = 7.0f;
		cam->view.position[2] = 11.0f;
		cam->view.target[0] = 2.5f;
		cam->view.target[1] = 0.5f;
		cam->view.target[2] = 1.0f;
		lrg_editor_view_state_camera_changed (vs, 0);
	}
	efx_frames (f, 4);
	lrg_editor_select (f->editor, NULL, FALSE);
	before = lrg_editor_serialize (f->editor);

	/* without the tool a click selects, as always */
	g_assert_false (lrg_editor_power_panel_get_drawing (panel));
	g_assert_true (lrg_editor_app_activate_action (f->app, "power.draw-cable"));
	g_assert_true (lrg_editor_power_panel_get_drawing (panel));
	efx_frames (f, 2);
	/* on nothing: no cable begins */
	click_at (f, 1.0f, 0.0f, 3.0f);
	click_at (f, 0.3f, 1.5f, 0.0f);      /* Main */
	click_at (f, 1.0f, 0.0f, 1.0f);
	click_at (f, 2.0f, 0.0f, 3.0f);
	/* one too many, taken back */
	click_at (f, 4.0f, 0.0f, 3.0f);
	efx_key (f, GRL_KEY_BACKSPACE, LRG_INPUT_MODIFIER_NONE);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	click_at (f, 3.0f, 0.5f, 2.0f);      /* Oven */
	cable = node (f, "Cable");
	g_assert_cmpuint (lrg_node_get_children (cable)->len, ==, 2);
	g_assert_true (lrg_editor_selection_get_primary (lrg_editor_get_selection (f->editor)) == cable);
	{
		GrlVector3 *at = lrg_node_get_location (g_ptr_array_index (lrg_node_get_children (cable), 1));

		/* where it was clicked, from where the cable begins */
		g_assert_cmpfloat (fabsf (0.3f + at->x - 2.0f), <, 0.05f);
		g_assert_cmpfloat (fabsf (1.5f + at->y), <, 0.05f);
		g_assert_cmpfloat (fabsf (at->z - 3.0f), <, 0.05f);
	}
	/* 26 A: 2.5 mm2 bear 29, 1.5 do not */
	part = one (ask (f, "{'id':3,'method':'power.info'}", &keep), "parts", "Cable");
	g_assert_cmpstr (json_object_get_string_member (part, "from"), ==, "Main");
	g_assert_cmpstr (json_object_get_string_member (part, "to"), ==, "Oven");
	g_assert_cmpfloat (json_object_get_double_member (part, "amps"), >, 24.0);
	g_assert_cmpfloat (json_object_get_double_member (part, "bears_amps"), >, json_object_get_double_member (part, "amps"));
	g_assert_cmpuint (faults (json_node_get_object (keep), "too-thin", NULL), ==, 0);
	/* one step */
	efx_ipc_ok (f, "{'id':4,'method':'edit.undo'}");
	g_clear_pointer (&after, g_free);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);

	/* Escape: first the cable, then the tool */
	click_at (f, 0.3f, 1.5f, 0.0f);
	efx_key (f, GRL_KEY_ESCAPE, LRG_INPUT_MODIFIER_NONE);
	g_assert_true (lrg_editor_power_panel_get_drawing (panel));
	efx_key (f, GRL_KEY_ESCAPE, LRG_INPUT_MODIFIER_NONE);
	g_assert_false (lrg_editor_power_panel_get_drawing (panel));
	click_at (f, 3.0f, 0.5f, 2.0f);
	g_clear_pointer (&after, g_free);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);

	/* what it began at goes away meanwhile */
	efx_ipc_ok (f, "{'id':5,'method':'power.show','params':{'draw_cable':true}}");
	click_at (f, 0.3f, 1.5f, 0.0f);
	efx_ipc_ok (f, "{'id':6,'method':'node.delete','params':{'node':'Main'}}");
	click_at (f, 3.0f, 0.5f, 2.0f);
	g_assert_null (lrg_editor_find_node (f->editor, "Cable"));

	/* what a viewport of one's own asks: without the tool nothing is for the panel, and
	 * with it only the left button */
	{
		const LrgEditorView *view = &lrg_editor_view_state_get_camera (lrg_editor_app_get_view_state (f->app), 0)->view;

		lrg_editor_power_panel_set_drawing (panel, TRUE);
		g_assert_false (lrg_editor_power_panel_handle_motion (panel, view, 10.0f, 10.0f));
		g_assert_false (lrg_editor_power_panel_handle_press (panel, view, GRL_MOUSE_BUTTON_RIGHT, 10.0f, 10.0f));
		g_assert_true (lrg_editor_power_panel_handle_press (panel, view, GRL_MOUSE_BUTTON_LEFT, 10.0f, 10.0f));
		g_assert_false (lrg_editor_power_panel_handle_key (panel, GRL_KEY_A));
		g_assert_true (lrg_editor_power_panel_handle_key (panel, GRL_KEY_ESCAPE));
		g_assert_false (lrg_editor_power_panel_get_drawing (panel));
		g_assert_false (lrg_editor_power_panel_handle_press (panel, view, GRL_MOUSE_BUTTON_LEFT, 10.0f, 10.0f));
		g_assert_false (lrg_editor_power_panel_handle_key (panel, GRL_KEY_ESCAPE));
	}
	lrg_editor_power_panel_set_drawing (panel, FALSE);
	efx_frames (f, 2);
}

static gdouble
watts_of (EditorAppFixture *f,
          const gchar      *name,
          gboolean          playing)
{
	g_autoptr(JsonNode) keep = NULL;
	g_autofree gchar   *request = g_strdup_printf ("{'id':20,'method':'power.read','params':{'node':'%s'}}", name);
	JsonObject         *o = ask (f, request, &keep);

	g_assert_cmpint (json_object_get_boolean_member (o, "playing"), ==, playing);
	return json_object_get_double_member (o, "watts");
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

/* Switching: in the level it is an edit, while it plays it is not. */
static void
test_switch (EditorAppFixture *f,
             gconstpointer     data)
{
	static const gchar *const refused[] = {
		"{'node':'Box','closed':true}", "{'node':'Nobody','closed':true}", "{'node':'Button'}", "{'closed':true}", "{'node':'Button','closed':'maybe'}"
	};
	g_autofree gchar *before = NULL;
	g_autofree gchar *after = NULL;
	guint             i;

	open_level (f, HOUSE);
	before = lrg_editor_serialize (f->editor);
	for (i = 0; i < G_N_ELEMENTS (refused); i++)
	{
		g_autofree gchar *request = g_strdup_printf ("{'id':2,'method':'power.switch','params':%s}", refused[i]);
		g_autofree gchar *reply = efx_ipc (f, request);

		g_assert_nonnull (strstr (reply, "error"));
	}
	g_assert_cmpfloat (watts_of (f, "Lamp", FALSE), >, 55.0);
	efx_ipc_ok (f, "{'id':3,'method':'power.switch','params':{'node':'Button','closed':false}}");
	g_assert_cmpfloat (watts_of (f, "Lamp", FALSE), <, 0.01);
	efx_ipc_ok (f, "{'id':4,'method':'edit.undo'}");
	efx_ipc_ok (f, "{'id':5,'method':'power.switch','params':{'node':'Main','closed':false}}");
	g_assert_cmpfloat (watts_of (f, "Lamp", FALSE), <, 0.01);
	efx_ipc_ok (f, "{'id':6,'method':'edit.undo'}");
	g_assert_cmpfloat (watts_of (f, "Lamp", FALSE), >, 55.0);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	{
		g_autofree gchar *reply = efx_ipc (f, "{'id':7,'method':'power.read','params':{'node':'Electric'}}");

		g_assert_nonnull (strstr (reply, "no part"));
	}

	/* while it plays the panel follows, and the level stays as it is */
	efx_ipc_ok (f, "{'id':8,'method':'power.show','params':{'page':'circuit','overlay':'volts'}}");
	lrg_editor_select (f->editor, node (f, "Lamp"), FALSE);
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	play_for (f, 90);
	g_assert_cmpfloat (watts_of (f, "Lamp", TRUE), >, 50.0);
	efx_ipc_ok (f, "{'id':9,'method':'power.switch','params':{'node':'Button','closed':false}}");
	play_for (f, 20);
	g_assert_cmpfloat (watts_of (f, "Lamp", TRUE), <, 0.01);
	efx_ipc_ok (f, "{'id':10,'method':'power.switch','params':{'node':'Button','closed':true}}");
	efx_ipc_ok (f, "{'id':11,'method':'power.switch','params':{'node':'Main','closed':false}}");
	play_for (f, 20);
	g_assert_cmpfloat (watts_of (f, "Lamp", TRUE), <, 0.01);
	efx_ipc_ok (f, "{'id':12,'method':'power.switch','params':{'node':'Main','closed':true}}");
	play_for (f, 60);
	g_assert_cmpfloat (watts_of (f, "Lamp", TRUE), >, 50.0);
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
	efx_frames (f, 4);
	g_clear_pointer (&after, g_free);
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
	g_assert_cmpfloat (watts_of (f, "Lamp", FALSE), >, 55.0);
}

/* Another project is opened beside a level that stays: a look at the current of that level
 * does not bring back the materials of the old project. */
static void
test_materials (EditorAppFixture *f,
                gconstpointer     data)
{
	LrgSubstanceLibrary *library = lrg_substance_library_get_default ();
	g_autofree gchar    *other = g_build_filename (f->dir, "other", NULL);
	g_autofree gchar    *folder = NULL;
	g_autofree gchar    *path = NULL;
	g_autoptr(JsonNode)  keep = NULL;
	g_autoptr(GError)    error = NULL;

	(void) data;
	open_level (f, HOUSE);
	folder = g_build_filename (f->project, "materials", NULL);
	path = g_build_filename (folder, "power-own.material.yaml", NULL);
	g_assert_cmpint (g_mkdir_with_parents (folder, 0755), ==, 0);
	g_assert_true (g_file_set_contents (path, "type: material\nbased-on: copper\n", -1, NULL));
	(void) lrg_substance_library_refresh (library);
	g_assert_nonnull (lrg_substance_library_get (library, "power-own", NULL));
	(void) ask (f, "{'id':2,'method':'power.info'}", &keep);
	g_assert_nonnull (lrg_substance_library_get (library, "power-own", NULL));
	g_assert_cmpint (g_mkdir_with_parents (other, 0755), ==, 0);
	g_assert_true (lrg_editor_app_open_project (f->app, other, &error));
	g_assert_no_error (error);
	g_assert_null (lrg_substance_library_get (library, "power-own", NULL));
	(void) ask (f, "{'id':3,'method':'power.info'}", &keep);
	g_assert_null (lrg_substance_library_get (library, "power-own", NULL));
}

int
main (int   argc,
      char *argv[])
{
	g_test_init (&argc, &argv, NULL);

	g_test_add ("/editor-app-power/info", EditorAppFixture, NULL, efx_setup, test_info, efx_teardown);
	g_test_add ("/editor-app-power/findings", EditorAppFixture, NULL, efx_setup, test_findings, efx_teardown);
	g_test_add ("/editor-app-power/cable", EditorAppFixture, NULL, efx_setup, test_cable, efx_teardown);
	g_test_add ("/editor-app-power/create", EditorAppFixture, NULL, efx_setup, test_create, efx_teardown);
	g_test_add ("/editor-app-power/presets", EditorAppFixture, NULL, efx_setup, test_presets, efx_teardown);
	g_test_add ("/editor-app-power/connect", EditorAppFixture, NULL, efx_setup, test_connect, efx_teardown);
	g_test_add ("/editor-app-power/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	g_test_add ("/editor-app-power/draw-cable", EditorAppFixture, NULL, efx_setup, test_draw_cable, efx_teardown);
	g_test_add ("/editor-app-power/materials", EditorAppFixture, NULL, efx_setup, test_materials, efx_teardown);
	g_test_add ("/editor-app-power/switch", EditorAppFixture, NULL, efx_setup, test_switch, efx_teardown);
	return g_test_run ();
}
