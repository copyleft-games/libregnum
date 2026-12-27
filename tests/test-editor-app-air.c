/* test-editor-app-air.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The air in lrgeditor, frame by frame without a window: the air.* methods, the
 * Air panel, presets and warnings in the inspector, handles in the viewport, a
 * bake, and a slice while the level plays.
 */

#include "editor-app-fixture.h"
#include <raylib.h>
#include <math.h>

/* Two rooms with a door, as somebody builds them who never heard of air: names of
 * things, no material for the air. */
static const gchar house[] =
	"type: level\nname: house\ndefault_view: 3d\nnodes:\n"
	"  - {name: Concrete floor, transform: {location: [4, -0.1, 2]}, visual: {kind: primitive, primitive: cube, params: {size_x: 8.4, size_y: 0.2, size_z: 4.4}}}\n"
	"  - {name: Plaster ceiling, transform: {location: [4, 2.6, 2]}, visual: {kind: primitive, primitive: cube, params: {size_x: 8.4, size_y: 0.2, size_z: 4.4}}}\n"
	"  - {name: Brick wall W, transform: {location: [-0.1, 1.25, 2]}, visual: {kind: primitive, primitive: cube, material: {color: [0.8, 0.1, 0.05, 1]}, params: {size_x: 0.2, size_y: 2.5, size_z: 4.4}}}\n"
	"  - {name: Brick wall E, transform: {location: [8.1, 1.25, 2]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.2, size_y: 2.5, size_z: 4.4}}}\n"
	"  - {name: Brick wall N, transform: {location: [4, 1.25, -0.1]}, visual: {kind: primitive, primitive: cube, params: {size_x: 8, size_y: 2.5, size_z: 0.2}}}\n"
	"  - {name: Brick wall S, transform: {location: [4, 1.25, 4.1]}, visual: {kind: primitive, primitive: cube, params: {size_x: 8, size_y: 2.5, size_z: 0.2}}}\n"
	"  - {name: Thing 1, transform: {location: [4, 1.25, 0.75]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.2, size_y: 2.5, size_z: 1.5}}}\n"
	"  - {name: Thing 2, transform: {location: [4, 1.25, 3.25]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.2, size_y: 2.5, size_z: 1.5}}}\n"
	"  - {name: Thing 3, transform: {location: [4, 2.25, 2]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.2, size_y: 0.5, size_z: 1}}}\n"
	"  - {name: Radio, transform: {location: [1, 1, 0.5]}, components: [{type: audio-source, props: {air-level: 70}}]}\n"
	"  - {name: Bell, transform: {location: [4.02, 1, 0.5]}, components: [{type: audio-source, props: {air-level: 70}}]}\n"
	"  - {name: Ear, transform: {location: [7, 1.6, 0.5]}, components: [{type: audio-listener}]}\n";

static void
open_house (EditorAppFixture *f)
{
	g_autoptr(GError) error = NULL;
	g_autofree gchar *path = NULL;

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "House", &error));
	g_assert_no_error (error);
	path = g_build_filename (f->project, "levels", "house.rlevel", NULL);
	g_assert_true (g_file_set_contents (path, house, -1, &error));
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

static gboolean
is_found (JsonObject  *info,
          const gchar *kind,
          const gchar *word)
{
	JsonArray *a = json_object_get_array_member (info, "findings");
	guint      i;

	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonObject *o = json_array_get_object_element (a, i);

		if (strcmp (json_object_get_string_member (o, "kind"), kind) == 0
		    && (word == NULL || strstr (json_object_get_string_member (o, "text"), word) != NULL))
			return TRUE;
	}
	return FALSE;
}

static LrgEditorJob *
wait_for (EditorAppFixture *f,
          gint              progress)
{
	LrgEditorJob *job = lrg_editor_job_find (f->editor, 0);
	guint         i;

	g_assert_nonnull (job);
	for (i = 0; i < 6000 && lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_RUNNING
	            && (progress < 0 || lrg_editor_job_get_progress (job) * 100.0 < progress); i++)
	{
		while (g_main_context_iteration (NULL, FALSE))
			;
		efx_frame (f);
		g_usleep (10000);
	}
	return job;
}

/* The air sees a mesh whose file lies beside the level, as the level does when it
 * is played, and one that is named from the project: it shuts the doorway. */
static void
test_files (EditorAppFixture *f,
            gconstpointer     data)
{
	static const gchar door[] =
		"v 3.9 -0.1 1.4\nv 4.1 -0.1 1.4\nv 4.1 2.1 1.4\nv 3.9 2.1 1.4\nv 3.9 -0.1 2.6\nv 4.1 -0.1 2.6\nv 4.1 2.1 2.6\nv 3.9 2.1 2.6\n"
		"f 1 4 3 2\nf 5 6 7 8\nf 1 2 6 5\nf 4 8 7 3\nf 1 5 8 4\nf 2 3 7 6\n";
	static const gchar *const names[3] = { NULL, "door.obj", "models/door.obj" };
	guint                     i;

	open_house (f);
	for (i = 0; i < 3; i++)
	{
		g_autoptr(JsonNode)  keep = NULL;
		g_autoptr(GError)    error = NULL;
		g_autofree gchar    *dir = g_build_filename (f->project, i == 1 ? "levels" : "models", NULL);
		g_autofree gchar    *mesh = g_build_filename (dir, "door.obj", NULL);
		g_autofree gchar    *path = g_strdup_printf ("%s/levels/shut%u.rlevel", f->project, i);
		g_autofree gchar    *open = g_strdup_printf ("{'id':1,'method':'level.open','params':{'path':'levels/shut%u.rlevel','force':true}}", i);
		g_autofree gchar    *text = i == 0 ? g_strdup (house) :
		                            g_strdup_printf ("%s  - {name: Wooden door, visual: {kind: mesh_asset, asset: %s}}\n", house, names[i]);
		JsonObject          *info;
		guint                n;

		g_assert_cmpint (g_mkdir_with_parents (dir, 0755), ==, 0);
		if (i > 0)
			g_assert_true (g_file_set_contents (mesh, door, -1, &error));
		g_assert_true (g_file_set_contents (path, text, -1, &error));
		efx_ipc_ok (f, open);
		efx_frames (f, 2);
		info = ask (f, "{'id':2,'method':'air.info'}", &keep);
		n = json_array_get_length (json_object_get_array_member (info, "openings"));
		g_test_message ("%s: %u openings", names[i] != NULL ? names[i] : "no door", n);
		g_assert_cmpuint (n, ==, i == 0 ? 1 : 0);
	}
}

/* What is there before and after the one click, and one undo takes it all back. */
static void
test_breathe (EditorAppFixture *f,
              gconstpointer     data)
{
	g_autoptr(JsonNode) keep = NULL;
	g_autofree gchar   *before = NULL;
	g_autofree gchar   *after = NULL;
	JsonObject         *o;
	JsonArray          *a;
	guint               undos;
	guint               inside = 0;
	guint               i;

	open_house (f);
	before = lrg_editor_serialize (f->editor);
	o = ask (f, "{'id':2,'method':'air.info'}", &keep);
	g_assert_false (json_object_get_boolean_member (o, "has_air"));
	a = json_object_get_array_member (o, "rooms");
	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonObject *room = json_array_get_object_element (a, i);

		if (json_object_get_boolean_member (room, "outside"))
			continue;
		inside++;
		/* 3.9 x 2.5 x 4 m each, and half a doorway */
		g_assert_cmpfloat (fabs (json_object_get_double_member (room, "volume") - 39.2), <, 0.5);
	}
	g_assert_cmpuint (inside, ==, 2);
	a = json_object_get_array_member (o, "openings");
	g_assert_cmpuint (json_array_get_length (a), ==, 1);
	g_assert_cmpfloat (fabs (json_object_get_double_member (json_array_get_object_element (a, 0), "area") - 2.0), <, 0.1);
	g_assert_true (is_found (o, "no-air", NULL));
	g_assert_true (is_found (o, "in-wall", "Bell"));
	g_assert_true (is_found (o, "unknown", "Thing 1"));

	undos = lrg_editor_get_undo_count (f->editor);
	g_assert_true (lrg_editor_app_activate_action (f->app, "air.breathe"));
	efx_frames (f, 2);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);
	g_assert_cmpint (lrg_editor_air_panel_get_page (lrg_editor_air_panel_find (f->app)), ==, LRG_EDITOR_AIR_PAGE_MATERIALS);
	{
		LrgComponentDesc *air = lrg_node_find_component (node (f, "Air"), "air3d");
		LrgComponentDesc *wall = lrg_node_find_component (node (f, "Brick wall W"), "air-surface3d");
		const GValue     *v;
		GrlVector3       *at = lrg_node_get_location (node (f, "Air"));

		g_assert_nonnull (air);
		v = lrg_component_desc_get_value (air, "size-x");
		/* 8.4 m of house and a metre at each side, in whole metres */
		g_assert_true (G_VALUE_HOLDS_FLOAT (v));
		g_assert_cmpfloat (g_value_get_float (v), ==, 11.0f);
		g_assert_cmpfloat (fabsf (at->x - 4.0f) + fabsf (at->y + 1.2f) + fabsf (at->z - 2.0f), <, 0.01f);
		g_assert_nonnull (wall);
		g_assert_cmpstr (g_value_get_string (lrg_component_desc_get_value (wall, "material")), ==, "brick");
		/* nobody knows what a thing is, and that is to be seen */
		g_assert_null (lrg_node_find_component (node (f, "Thing 1"), "air-surface3d"));
	}
	o = ask (f, "{'id':3,'method':'air.info'}", &keep);
	g_assert_true (json_object_get_boolean_member (o, "has_air"));
	g_assert_false (is_found (o, "no-air", NULL));
	/* a second time there is nothing to do */
	o = ask (f, "{'id':4,'method':'air.breathe'}", &keep);
	g_assert_false (json_object_get_boolean_member (o, "changed"));
	g_assert_cmpint (json_object_get_int_member (o, "unknown"), ==, 3);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);

	efx_ipc_ok (f, "{'id':5,'method':'edit.undo'}");
	after = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (before, ==, after);
}

/* Every entry of the menu makes something that a level can hold and load. */
static void
test_create (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(JsonNode)  keep = NULL;
	g_autoptr(JsonNode)  list = NULL;
	g_autoptr(GPtrArray) names = g_ptr_array_new_with_free_func (g_free);
	JsonArray           *items;
	guint                i;

	open_house (f);
	items = json_object_get_array_member (ask (f, "{'id':2,'method':'air.items'}", &list), "items");
	g_assert_cmpuint (json_array_get_length (items), >=, 16);
	for (i = 0; i < json_array_get_length (items); i++)
	{
		const gchar      *kind = json_object_get_string_member (json_array_get_object_element (items, i), "kind");
		g_autofree gchar *request = g_strdup_printf ("{'id':3,'method':'air.create','params':{'kind':'%s','location':[2,1,2]}}", kind);
		g_autofree gchar *before = lrg_editor_serialize (f->editor);
		g_autofree gchar *after = NULL;
		JsonObject       *o = ask (f, request, &keep);
		LrgNode          *made = node (f, json_object_get_string_member (o, "node"));
		GrlVector3       *at = lrg_node_get_location (made);

		if (strcmp (kind, "air") != 0)
			g_assert_cmpfloat (fabsf (at->x - 2.0f) + fabsf (at->y - 1.0f), <, 1e-4f);
		g_assert_cmpuint (lrg_node_get_components (made)->len, >=, 1);
		g_ptr_array_add (names, g_strdup (lrg_node_get_name (made)));
		efx_ipc_ok (f, "{'id':4,'method':'edit.undo'}");
		after = lrg_editor_serialize (f->editor);
		g_assert_cmpstr (before, ==, after);
		efx_ipc_ok (f, "{'id':5,'method':'edit.redo'}");
	}
	{
		g_autofree gchar *bad = efx_ipc (f, "{'id':6,'method':'air.create','params':{'kind':'air-balloon'}}");

		g_assert_nonnull (strstr (bad, "air.items"));
	}
	/* the game reads what the editor wrote */
	efx_ipc_ok (f, "{'id':7,'method':'level.save'}");
	{
		g_autofree gchar     *path = g_build_filename (f->project, "levels", "house.rlevel", NULL);
		g_autoptr(LrgWorld3D) world = lrg_world3d_new ();
		g_autoptr(GError)     error = NULL;
		g_autoptr(LrgLevel)   level = lrg_level_load_world3d (path, world, &error);
		gfloat                number;
		LrgEntity3D          *e;

		g_assert_no_error (error);
		for (i = 0; i < names->len; i++)
			g_assert_nonnull (lrg_world3d_find_by_name (world, g_ptr_array_index (names, i)));
		e = lrg_world3d_find_by_name (world, "Exhaust Vent");
		g_object_get (lrg_entity3d_get_component (e, LRG_TYPE_AIR_VENT_COMPONENT), "flow", &number, NULL);
		g_assert_cmpfloat (fabsf (number - 0.03f), <, 1e-6f);
		e = lrg_world3d_find_by_name (world, "Tap");
		g_object_get (lrg_entity3d_get_component (e, LRG_TYPE_LIQUID_SOURCE_COMPONENT), "rate", &number, NULL);
		g_assert_cmpfloat (fabsf (number - 0.0002f), <, 1e-8f);
	}
}

/* What grows old and what burns have rows of their own, with names of the library to choose
 * from, and presets that fill them. */
static void
test_ageing_rows (EditorAppFixture *f,
                  gconstpointer     data)
{
	static const gchar * const kinds[] = { "ageing3d", "fire3d" };
	guint                      k, i;

	open_house (f);
	g_assert_true (lrg_engine_startup (lrg_engine_get_default (), NULL));
	for (k = 0; k < 2; k++)
	{
		g_autoptr(LrgComponentDesc)    desc = lrg_component_desc_new (kinds[k]);
		g_autoptr(LrgEditorNodeSource) source = NULL;
		g_autoptr(GObject)             part = NULL;
		g_autofree GParamSpec        **specs = NULL;
		g_autofree gchar              *name = g_strconcat ("inspector-preset-", kinds[k], NULL);
		LrgWidget                     *preset;
		guint                          n = 0;

		lrg_editor_add_component (f->editor, node (f, "Thing 1"), desc);
		lrg_editor_select (f->editor, node (f, "Thing 1"), FALSE);
		efx_frames (f, 3);
		source = lrg_editor_node_source_new (f->editor, node (f, "Thing 1"), LRG_EDITOR_NODE_SECTION_COMPONENT, kinds[k]);
		part = g_object_new (k == 0 ? LRG_TYPE_AGEING_COMPONENT : LRG_TYPE_FIRE_COMPONENT, NULL);
		specs = g_object_class_list_properties (G_OBJECT_GET_CLASS (part), &n);
		for (i = 0; i < n; i++)
		{
			g_autoptr(LrgPropertyInfo) row = NULL;

			if (specs[i]->owner_type != G_OBJECT_TYPE (part))
				continue;
			row = lrg_property_source_find_property (LRG_PROPERTY_SOURCE (source), specs[i]->name);
			if (row == NULL)
				g_error ("%s has no row for %s", kinds[k], specs[i]->name);
			g_assert_nonnull (row);
			/* no bare name of a property */
			g_assert_true (g_ascii_isupper (lrg_property_info_get_label (row)[0]));
			g_test_message ("%s: %s", kinds[k], lrg_property_info_get_label (row));
		}
		preset = efx_find (f, name);
		g_assert_nonnull (preset);
		g_assert_cmpuint (lrg_combo_box_get_n_items (LRG_COMBO_BOX (preset)), >=, 3);
		if (k == 1)
			continue;
		{
			g_autoptr(LrgPropertyInfo) made = lrg_property_source_find_property (LRG_PROPERTY_SOURCE (source), "material");
			g_autoptr(LrgPropertyInfo) where = lrg_property_source_find_property (LRG_PROPERTY_SOURCE (source), "climate");
			g_autoptr(LrgPropertyInfo) thick = lrg_property_source_find_property (LRG_PROPERTY_SOURCE (source), "thickness");

			g_assert_cmpstr (lrg_property_info_get_label (thick), ==, "Thickness when new (m)");
			g_assert_nonnull (strstr (lrg_property_info_get_hint (made), "stainless-steel"));
			g_assert_nonnull (strstr (lrg_property_info_get_hint (where), "under-sea"));
		}
		for (i = 0; i < lrg_combo_box_get_n_items (LRG_COMBO_BOX (preset)); i++)
			if (strcmp (lrg_combo_box_get_item_text (LRG_COMBO_BOX (preset), i), "Copper roof") == 0)
			{
				lrg_combo_box_set_selected (LRG_COMBO_BOX (preset), (gint) i);
				break;
			}
		g_assert_cmpstr (g_value_get_string (lrg_component_desc_get_value (lrg_node_find_component (node (f, "Thing 1"), "ageing3d"), "material")), ==, "copper");
	}
}

/* Labels with units and lists of what there is; presets; warnings. */
static void
test_inspector (EditorAppFixture *f,
                gconstpointer     data)
{
	g_autoptr(LrgEditorNodeSource) source = NULL;
	g_autoptr(LrgPropertyInfo)     flow = NULL;
	g_autoptr(LrgPropertyInfo)     material = NULL;
	g_autoptr(LrgEditorNodeSource) surface = NULL;
	g_autoptr(JsonNode)            keep = NULL;
	LrgWidget                     *preset;
	LrgComponentDesc              *vent;
	guint                          undos;
	gint                           i;

	open_house (f);
	efx_ipc_ok (f, "{'id':2,'method':'air.create','params':{'kind':'air-supply'}}");
	vent = lrg_node_find_component (node (f, "Supply Vent"), "air-vent3d");
	source = lrg_editor_node_source_new (f->editor, node (f, "Supply Vent"), LRG_EDITOR_NODE_SECTION_COMPONENT, "air-vent3d");
	flow = lrg_property_source_find_property (LRG_PROPERTY_SOURCE (source), "flow");
	g_assert_nonnull (flow);
	g_assert_cmpstr (lrg_property_info_get_label (flow), ==, "Flow (m\302\263/s)");
	g_assert_true (lrg_property_hint_parse_range (lrg_property_info_get_hint (flow), NULL, NULL, NULL));
	efx_ipc_ok (f, "{'id':3,'method':'air.material','params':{'node':'Thing 1','material':'wood'}}");
	surface = lrg_editor_node_source_new (f->editor, node (f, "Thing 1"), LRG_EDITOR_NODE_SECTION_COMPONENT, "air-surface3d");
	material = lrg_property_source_find_property (LRG_PROPERTY_SOURCE (surface), "material");
	g_assert_nonnull (strstr (lrg_property_info_get_hint (material), "mineral-wool"));

	/* a preset from the inspector: one step, and the box is empty again */
	lrg_editor_select (f->editor, node (f, "Supply Vent"), FALSE);
	efx_frames (f, 3);
	preset = efx_find (f, "inspector-preset-air-vent3d");
	g_assert_nonnull (preset);
	undos = lrg_editor_get_undo_count (f->editor);
	for (i = 0; i < (gint) lrg_combo_box_get_n_items (LRG_COMBO_BOX (preset)); i++)
		if (strcmp (lrg_combo_box_get_item_text (LRG_COMBO_BOX (preset), (guint) i), "Kitchen hood") == 0)
		{
			lrg_combo_box_set_selected (LRG_COMBO_BOX (preset), i);
			break;
		}
	/* a step replaces what the node has */
	vent = lrg_node_find_component (node (f, "Supply Vent"), "air-vent3d");
	g_assert_cmpfloat (fabsf (g_value_get_float (lrg_component_desc_get_value (vent, "flow")) - 0.15f), <, 1e-6f);
	g_assert_cmpint (g_value_get_enum (lrg_component_desc_get_value (vent, "kind")), ==, LRG_AIR_VENT_EXHAUST);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);
	g_assert_cmpint (lrg_combo_box_get_selected (LRG_COMBO_BOX (preset)), ==, -1);
	efx_ipc_ok (f, "{'id':4,'method':'edit.undo'}");
	vent = lrg_node_find_component (node (f, "Supply Vent"), "air-vent3d");
	g_assert_cmpint (g_value_get_enum (lrg_component_desc_get_value (vent, "kind")), ==, LRG_AIR_VENT_SUPPLY);
	efx_ipc_ok (f, "{'id':5,'method':'air.preset','params':{'node':'Supply Vent','name':'office supply'}}");

	/* the bell is in the wall: it says so by itself after a moment */
	lrg_editor_select (f->editor, node (f, "Bell"), FALSE);
	efx_frames (f, 2);
	{
		LrgWidget *warning = efx_find (f, "inspector-air-warning-audio-source");
		guint      k;

		g_assert_nonnull (warning);
		(void) ask (f, "{'id':6,'method':'air.show','params':{'page':'check'}}", &keep);
		for (k = 0; k < 100 && lrg_widget_get_height (warning) < 5.0f; k++)
		{
			efx_frame (f);
			g_usleep (20000);
		}
		g_assert_cmpfloat (lrg_widget_get_height (warning), >, 10.0f);
		/* one with nothing wrong takes no place */
		lrg_editor_select (f->editor, node (f, "Radio"), FALSE);
		efx_frames (f, 4);
		g_assert_cmpfloat (lrg_widget_get_height (efx_find (f, "inspector-air-warning-audio-source")), <, 1.0f);
	}
}

/* A side of the box is pulled in the viewport: it follows, one undo takes it back,
 * and another button while pulling, too. */
static void
test_handles (EditorAppFixture *f,
              gconstpointer     data)
{
	LrgEditorAirPanel *panel;
	LrgEditorView      view;
	gfloat             side[3];
	gfloat             target[3];
	gfloat             x[2];
	gfloat             y[2];
	gfloat             before;
	guint              undos;
	gboolean           repaint;

	open_house (f);
	panel = lrg_editor_air_panel_find (f->app);
	efx_ipc_ok (f, "{'id':2,'method':'air.breathe'}");
	lrg_editor_select (f->editor, node (f, "Air"), FALSE);
	lrg_editor_view_init_default (&view, 1280.0f, 720.0f);
#define SIZE() g_value_get_float (lrg_component_desc_get_value (lrg_node_find_component (node (f, "Air"), "air3d"), "size-x"))
	before = SIZE ();
	/* the middle of its side at +x, and 1.5 m further */
	side[0] = 4.0f + 0.5f * before;
	side[1] = -1.2f + 0.5f * g_value_get_float (lrg_component_desc_get_value (lrg_node_find_component (node (f, "Air"), "air3d"), "size-y"));
	side[2] = 2.0f;
	memcpy (target, side, sizeof target);
	target[0] += 1.5f;
	g_assert_true (lrg_editor_view_project (&view, side, &x[0], &y[0], NULL));
	g_assert_true (lrg_editor_view_project (&view, target, &x[1], &y[1], NULL));
	undos = lrg_editor_get_undo_count (f->editor);
	g_assert_false (lrg_editor_air_panel_handle_press (panel, &view, GRL_MOUSE_BUTTON_LEFT, x[0] + 60.0f, y[0] + 60.0f));
	g_assert_false (lrg_editor_air_panel_handle_motion (panel, &view, x[0], y[0], FALSE, &repaint));
	g_assert_true (repaint);
	g_assert_true (lrg_editor_air_panel_handle_press (panel, &view, GRL_MOUSE_BUTTON_LEFT, x[0], y[0]));
	g_assert_true (lrg_editor_air_panel_handle_motion (panel, &view, 0.5f * (x[0] + x[1]), 0.5f * (y[0] + y[1]), FALSE, NULL));
	g_assert_true (lrg_editor_air_panel_handle_motion (panel, &view, x[1], y[1], FALSE, NULL));
	g_assert_cmpfloat (fabsf (SIZE () - before - 3.0f), <, 0.02f);
	g_assert_true (lrg_editor_air_panel_handle_release (panel));
	g_assert_false (lrg_editor_air_panel_handle_release (panel));
	g_assert_cmpfloat (fabsf (SIZE () - before - 3.0f), <, 0.02f);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);
	efx_ipc_ok (f, "{'id':3,'method':'edit.undo'}");
	g_assert_cmpfloat (SIZE (), ==, before);
	/* taken back while pulling */
	g_assert_true (lrg_editor_air_panel_handle_press (panel, &view, GRL_MOUSE_BUTTON_LEFT, x[0], y[0]));
	g_assert_true (lrg_editor_air_panel_handle_motion (panel, &view, x[1], y[1], TRUE, NULL));
	g_assert_cmpfloat (SIZE (), >, before + 1.0f);
	g_assert_true (lrg_editor_air_panel_handle_press (panel, &view, GRL_MOUSE_BUTTON_RIGHT, x[1], y[1]));
	g_assert_cmpfloat (SIZE (), ==, before);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos);
	/* an undo while pulling ends the pull: letting go makes no step, which would
	 * take away what can be redone */
	{
		guint redos;

		efx_ipc_ok (f, "{'id':6,'method':'node.rename','params':{'node':'Radio','name':'Wireless'}}");
		redos = lrg_editor_get_redo_count (f->editor);
		g_assert_true (lrg_editor_air_panel_handle_press (panel, &view, GRL_MOUSE_BUTTON_LEFT, x[0], y[0]));
		g_assert_true (lrg_editor_air_panel_handle_motion (panel, &view, x[1], y[1], FALSE, NULL));
		g_assert_cmpfloat (SIZE (), >, before + 1.0f);
		efx_ipc_ok (f, "{'id':7,'method':'edit.undo'}");
		g_assert_true (lrg_editor_air_panel_handle_motion (panel, &view, x[1], y[1], FALSE, NULL));
		(void) lrg_editor_air_panel_handle_release (panel);
		/* the undo was about another thing: this one is as before the pull */
		g_assert_cmpfloat (SIZE (), ==, before);
		g_assert_cmpuint (lrg_editor_get_redo_count (f->editor), ==, redos + 1u);
	}
#undef SIZE
}

/* Handles that are not painted take no clicks. */
static void
test_gizmos_off (EditorAppFixture *f,
                 gconstpointer     data)
{
	LrgEditorView view;
	gfloat        side[3];
	gfloat        rect[4];
	gfloat        x;
	gfloat        y;
	gdouble       size[3];
	guint         i;

	open_house (f);
	efx_ipc_ok (f, "{'id':2,'method':'air.breathe'}");
	efx_ipc_ok (f, "{'id':3,'method':'view.set','params':{'position':[4,1,25],'target':[4,1,2]}}");
	for (i = 0; i < 2; i++)
	{
#define SIZE() g_value_get_float (lrg_component_desc_get_value (lrg_node_find_component (node (f, "Air"), "air3d"), "size-x"))
		lrg_editor_select (f->editor, node (f, "Air"), FALSE);
		efx_frames (f, 3);
		size[0] = SIZE ();
		efx_viewport_rect (f, &rect[0], &rect[1], &rect[2], &rect[3]);
		lrg_editor_view_state_get_view (lrg_editor_app_get_view_state (f->app), -1, &view);
		side[0] = 4.0f + 0.5f * (gfloat) size[0];
		side[1] = -1.2f + 0.5f * g_value_get_float (lrg_component_desc_get_value (lrg_node_find_component (node (f, "Air"), "air3d"), "size-y"));
		side[2] = 2.0f;
		g_assert_true (lrg_editor_view_project (&view, side, &x, &y, NULL));
		x = rect[0] + x * rect[2] / view.width;
		y = rect[1] + y * rect[3] / view.height;
		efx_drag (f, GRL_MOUSE_BUTTON_LEFT, x, y, x + 60.0f, y, 4);
		size[1] = SIZE ();
		g_test_message ("gizmos %s: %.2f to %.2f m", i == 0 ? "on" : "off", size[0], size[1]);
		if (i == 0)
			g_assert_cmpfloat (size[1], >, size[0] + 0.5);
		else
			g_assert_cmpfloat (size[1], ==, size[0]);
		lrg_editor_view_state_toggle_overlay (lrg_editor_app_get_view_state (f->app), -1, LRG_EDITOR_VIEW_OVERLAY_GIZMOS);
#undef SIZE
	}
}

/* Something hidden hides itself and what is below it, and nothing else. */
static void
test_hidden (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	LrgEditorAirPanel      *panel;
	guint                   none;
	guint                   one;

	open_house (f);
	panel = lrg_editor_air_panel_find (f->app);
	lrg_editor_air_panel_set_overlay (panel, LRG_EDITOR_AIR_OVERLAY_PARTS);
	efx_ipc_ok (f, "{'id':2,'method':'node.delete','params':{'node':'Radio'}}");
	efx_ipc_ok (f, "{'id':3,'method':'node.delete','params':{'node':'Bell'}}");
	none = lrg_editor_air_panel_record_overlay (panel, draw);
	efx_ipc_ok (f, "{'id':4,'method':'air.create','params':{'kind':'air-gun'}}");
	/* a part that is selected has more lines */
	lrg_editor_selection_clear (lrg_editor_get_selection (f->editor));
	one = lrg_editor_air_panel_record_overlay (panel, draw);
	g_assert_cmpuint (one, >, none);
	efx_ipc_ok (f, "{'id':5,'method':'air.create','params':{'kind':'air-gun','parent':'Thing 2'}}");
	lrg_editor_selection_clear (lrg_editor_get_selection (f->editor));
	g_assert_cmpuint (lrg_editor_air_panel_record_overlay (panel, draw), >, one);
	/* it stands before the first gun, and the second is below it */
	efx_ipc_ok (f, "{'id':6,'method':'node.set','params':{'node':'Thing 2','visible':false}}");
	g_assert_cmpuint (lrg_editor_air_panel_record_overlay (panel, draw), ==, one);
}

/* The threads of this process whose name begins with "air ". */
static guint
count_air_threads (void)
{
	g_autoptr(GDir) dir = g_dir_open ("/proc/self/task", 0, NULL);
	const gchar    *name;
	guint           n = 0;

	while (dir != NULL && (name = g_dir_read_name (dir)) != NULL)
	{
		g_autofree gchar *path = g_build_filename ("/proc/self/task", name, "comm", NULL);
		g_autofree gchar *comm = NULL;

		if (g_file_get_contents (path, &comm, NULL, NULL) && g_str_has_prefix (comm, "air "))
			n++;
	}
	return n;
}

/* Whether they all end.  On a slow machine the panel may have begun to look at the level
 * once more, as it does when that was still for a moment: that is let go on until it is
 * done.  What was forgotten would stay. */
static gboolean
air_threads_end (EditorAppFixture *f)
{
	guint i;

	for (i = 0; i < 12000 && count_air_threads () > 0; i++)
	{
		efx_frame (f);
		g_usleep (10000);
	}
	return count_air_threads () == 0;
}

/* The panel looks at the level beside the editor and says so meanwhile, finds what
 * the methods that wait find, and keeps no air of its own running. */
static void
test_look (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode) beside = NULL;
	g_autoptr(JsonNode) waited = NULL;
	LrgWidget          *working;
	LrgEditorJob       *job;
	JsonObject         *o[2];
	guint               i;

	open_house (f);
	efx_ipc_ok (f, "{'id':2,'method':'air.breathe','params':{'quality':'high'}}");
	efx_ipc_ok (f, "{'id':3,'method':'air.show','params':{'page':'level'}}");
	efx_frames (f, 3);
	working = efx_find (f, "air-working");
	g_assert_nonnull (working);
	g_assert_true (lrg_editor_app_activate_action (f->app, "air.check"));
	for (i = 0; i < 100 && lrg_widget_get_height (working) < 5.0f; i++)
		efx_frame (f);
	g_assert_cmpfloat (lrg_widget_get_height (working), >, 5.0f);
	for (i = 0; i < 3000 && lrg_widget_get_height (working) > 1.0f; i++)
	{
		efx_frame (f);
		g_usleep (10000);
	}
	g_assert_cmpfloat (lrg_widget_get_height (working), <, 1.0f);
	o[0] = ask (f, "{'id':4,'method':'air.info'}", &beside);
	g_assert_true (json_object_get_boolean_member (o[0], "has_air"));
	g_assert_true (is_found (o[0], "in-wall", "Bell"));
	/* a change that changes nothing: now it waits */
	efx_ipc_ok (f, "{'id':5,'method':'node.rename','params':{'node':'Radio','name':'Wireless'}}");
	o[1] = ask (f, "{'id':6,'method':'air.info'}", &waited);
	json_object_remove_member (o[0], "seconds");
	json_object_remove_member (o[1], "seconds");
	{
		g_autofree gchar *a = json_to_string (beside, FALSE);
		g_autofree gchar *b = json_to_string (waited, FALSE);

		g_assert_cmpstr (a, ==, b);
	}
	g_assert_true (air_threads_end (f));

	/* a bake of a level that has changed looks first */
	efx_ipc_ok (f, "{'id':7,'method':'node.rename','params':{'node':'Wireless','name':'Radio'}}");
	g_assert_true (lrg_editor_app_activate_action (f->app, "air.bake"));
	for (i = 0; i < 3000 && lrg_editor_job_find_running (f->editor, "air.bake") == NULL; i++)
	{
		efx_frame (f);
		g_usleep (10000);
	}
	job = lrg_editor_job_find_running (f->editor, "air.bake");
	g_assert_nonnull (job);
	lrg_editor_job_cancel (job);
	(void) wait_for (f, -1);
	g_assert_cmpint (lrg_editor_job_get_state (job), !=, LRG_EDITOR_JOB_RUNNING);
}

/* An answer that comes later. */
typedef struct
{
	gchar  *line;
	GError *error;
	guint   n;
} Late;

static void
on_late (GObject      *source,
         GAsyncResult *result,
         gpointer      user_data)
{
	Late *late = user_data;

	g_assert_cmpuint (late->n++, ==, 0);
	late->line = lrg_editor_server_dispatch_finish (LRG_EDITOR_SERVER (source), result, &late->error);
}

static void
late_clear (Late *late)
{
	g_clear_pointer (&late->line, g_free);
	g_clear_error (&late->error);
	late->n = 0;
}

static void
ask_late (EditorAppFixture *f,
          const gchar      *request,
          Late             *late)
{
	g_autofree gchar *line = g_strdelimit (g_strdup (request), "'", '"');

	lrg_editor_server_dispatch_async (lrg_editor_app_get_server (f->app), line, NULL, on_late, late);
}

/* How many frames go by until the answer is there. */
static guint
frames_until (EditorAppFixture *f,
              Late             *late)
{
	guint n;

	for (n = 0; late->n == 0; n++)
	{
		g_assert_cmpuint (n, <, 60000);
		efx_frame (f);
		g_usleep (2000);
	}
	g_assert_no_error (late->error);
	return n;
}

/* What an answer says, without what is another number each time. */
static gchar *
said (const gchar *line)
{
	g_autoptr(JsonParser) parser = json_parser_new ();
	JsonObject           *o;

	g_assert_true (json_parser_load_from_data (parser, line, -1, NULL));
	o = json_node_get_object (json_parser_get_root (parser));
	g_assert_true (json_object_has_member (o, "result"));
	o = json_object_get_object_member (o, "result");
	json_object_remove_member (o, "seconds");
	json_object_remove_member (o, "elapsed");
	json_object_remove_member (o, "job");
	return json_to_string (json_parser_get_root (parser), FALSE);
}

/* The house with a thing of a file in a wide field: work for many frames. */
static void
open_field (EditorAppFixture *f)
{
	static const gchar stone[] = "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nf 1 3 2\nf 1 2 4\nf 1 4 3\nf 2 3 4\n";
	g_autofree gchar  *path = NULL;
	g_autofree gchar  *mesh = NULL;
	g_autofree gchar  *text = NULL;

	open_house (f);
	path = g_build_filename (f->project, "levels", "field.rlevel", NULL);
	mesh = g_build_filename (f->project, "levels", "stone.obj", NULL);
	text = g_strconcat (house,
	                    "  - {name: Grass field, transform: {location: [0, -0.8, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 700, size_y: 1, size_z: 700}}}\n"
	                    "  - {name: Brick wall far W, transform: {location: [-340, 1, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.2, size_y: 2, size_z: 4}}}\n"
	                    "  - {name: Brick wall far E, transform: {location: [340, 1, 0]}, visual: {kind: primitive, primitive: cube, params: {size_x: 0.2, size_y: 2, size_z: 4}}}\n"
	                    "  - {name: Stone, transform: {location: [20, 0, 20]}, visual: {kind: mesh_asset, asset: stone.obj}}\n", NULL);
	g_assert_true (g_file_set_contents (mesh, stone, -1, NULL));
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/field.rlevel','force':true}}");
	efx_frames (f, 2);
}

/* A change that changes nothing, so that the level has to be looked at again. */
static void
touch (EditorAppFixture *f)
{
	efx_ipc_ok (f, "{'id':90,'method':'node.rename','params':{'node':'Stone','name':'Rock'}}");
	efx_ipc_ok (f, "{'id':91,'method':'node.rename','params':{'node':'Rock','name':'Stone'}}");
}

static void
stop_bake (EditorAppFixture *f)
{
	LrgEditorJob *job = lrg_editor_job_find_running (f->editor, "air.bake");

	g_assert_nonnull (job);
	lrg_editor_job_cancel (job);
	(void) wait_for (f, -1);
}

/* A host that draws on demand draws after this. */
static void
on_air_handled (LrgEditorServer *server,
                const gchar     *method,
                guint           *n)
{
	if (g_str_has_prefix (method, "air."))
		(*n)++;
}

/* The editor draws and answers while each of the four works, and what they say then
 * is what they say to one who waits. */
static void
test_beside (EditorAppFixture *f,
             gconstpointer     data)
{
	static const gchar *const requests[] = {
		"{'id':2,'method':'air.info'}",
		"{'id':2,'method':'air.sounds'}",
		"{'id':2,'method':'air.show','params':{'page':'sounds','overlay':['rooms','ways']}}",
		"{'id':2,'method':'air.bake','params':{'level':2,'seconds':0.4}}"
	};
	guint  handled = 0;
	gulong id;
	guint  i;

	open_field (f);
	id = g_signal_connect (lrg_editor_app_get_server (f->app), "handled", G_CALLBACK (on_air_handled), &handled);
	for (i = 0; i < G_N_ELEMENTS (requests); i++)
	{
		g_autofree gchar *now = NULL;
		g_autofree gchar *a = NULL;
		g_autofree gchar *b = NULL;
		Late              late = { 0 };
		Late              other = { 0 };
		guint             n;

		touch (f);
		handled = 0;
		ask_late (f, requests[i], &late);
		ask_late (f, "{'id':3,'method':'ui.state'}", &other);
		(void) frames_until (f, &other);
		g_assert_cmpuint (late.n, ==, 0);
		g_assert_cmpuint (handled, ==, 0);
		n = frames_until (f, &late);
		g_assert_cmpuint (handled, ==, 1);
		g_test_message ("%s: %u frames", requests[i], n);
		g_assert_cmpuint (n, >, 0);
		if (i == 3)
			stop_bake (f);

		touch (f);
		now = efx_ipc (f, requests[i]);
		if (i == 3)
			stop_bake (f);
		a = said (late.line);
		b = said (now);
		g_assert_cmpstr (a, ==, b);
		late_clear (&late);
		late_clear (&other);
	}
	g_signal_handler_disconnect (lrg_editor_app_get_server (f->app), id);
	g_assert_true (air_threads_end (f));
}

/* The answer is about the level as it was when it was asked for, whatever is done
 * to it meanwhile; several at once are all answered; and one bake is one. */
static void
test_meanwhile (EditorAppFixture *f,
                gconstpointer     data)
{
	Late  late[4] = { { 0 } };
	Late  after = { 0 };
	guint n_running = 0;
	guint i;

	/* changed */
	open_field (f);
	ask_late (f, "{'id':2,'method':'air.info'}", &late[0]);
	efx_frame (f);
	efx_ipc_ok (f, "{'id':3,'method':'air.breathe'}");
	ask_late (f, "{'id':4,'method':'air.info'}", &after);
	(void) frames_until (f, &late[0]);
	(void) frames_until (f, &after);
	g_assert_nonnull (strstr (late[0].line, "\"has_air\":false"));
	g_assert_nonnull (strstr (after.line, "\"has_air\":true"));
	late_clear (&late[0]);
	late_clear (&after);

	/* closed; the same frame, and after some */
	for (i = 0; i < 2; i++)
	{
		open_field (f);
		ask_late (f, "{'id':5,'method':'air.sounds'}", &late[0]);
		efx_frames (f, (gint) i * 3);
		efx_ipc_ok (f, "{'id':6,'method':'level.new','params':{'force':true}}");
		(void) frames_until (f, &late[0]);
		g_assert_nonnull (strstr (late[0].line, "Radio"));
		late_clear (&late[0]);
	}

	/* at once */
	open_field (f);
	ask_late (f, "{'id':7,'method':'air.info'}", &late[0]);
	ask_late (f, "{'id':8,'method':'air.sounds'}", &late[1]);
	ask_late (f, "{'id':9,'method':'air.bake','params':{'level':2,'seconds':0.4}}", &late[2]);
	ask_late (f, "{'id':10,'method':'air.bake','params':{'level':2,'seconds':0.4}}", &late[3]);
	for (i = 0; i < 4; i++)
		(void) frames_until (f, &late[i]);
	g_assert_nonnull (strstr (late[0].line, "\"rooms\""));
	g_assert_nonnull (strstr (late[1].line, "Radio"));
	for (i = 2; i < 4; i++)
		n_running += strstr (late[i].line, "\"running\"") != NULL;
	g_assert_cmpuint (n_running, ==, 1);
	g_assert_true (strstr (late[2].line, "already") != NULL || strstr (late[3].line, "already") != NULL);
	stop_bake (f);
	for (i = 0; i < 4; i++)
		late_clear (&late[i]);

	/* the editor quits: whoever waits hears of it, and nothing is left */
	touch (f);
	ask_late (f, "{'id':11,'method':'air.info'}", &late[0]);
	ask_late (f, "{'id':12,'method':'air.show','params':{'page':'rooms'}}", &late[1]);
	efx_frame (f);
	g_assert_cmpuint (late[0].n + late[1].n, ==, 0);
	lrg_editor_server_stop (lrg_editor_app_get_server (f->app));
	while (late[0].n == 0 || late[1].n == 0)
		g_main_context_iteration (NULL, TRUE);
	for (i = 0; i < 2; i++)
	{
		g_assert_error (late[i].error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED);
		g_assert_null (late[i].line);
		late_clear (&late[i]);
	}
}

/* The house with a thing whose mesh takes a while to make, each time another one:
 * what was made once is kept in the asset cache. */
static void
open_workshop (EditorAppFixture *f)
{
	static guint      n = 0;
	g_autofree gchar *levels = NULL;
	g_autofree gchar *path = NULL;
	g_autofree gchar *mesh = NULL;
	g_autofree gchar *shape = NULL;
	g_autofree gchar *text = NULL;
	g_autofree gchar *ball = g_strdup_printf ("version: 1\nshape: {type: sphere, radius: 0.9%02u}\n", ++n);

	open_house (f);
	levels = g_build_filename (f->project, "levels", NULL);
	path = g_build_filename (levels, "workshop.rlevel", NULL);
	mesh = g_build_filename (levels, "ball.mesh.yaml", NULL);
	shape = g_build_filename (levels, "ball.shape.yaml", NULL);
	text = g_strconcat (house, "  - {name: Stone ball, transform: {location: [6, 1.2, 2]}, visual: {kind: mesh_asset, asset: ball.mesh.yaml}}\n", NULL);
	g_assert_true (g_file_set_contents (shape, ball, -1, NULL));
	g_assert_true (g_file_set_contents (mesh, "shape: ball.shape.yaml\ncell-size: 0.008\n", -1, NULL));
	g_assert_true (g_file_set_contents (path, text, -1, NULL));
	efx_ipc_ok (f, "{'id':1,'method':'level.open','params':{'path':'levels/workshop.rlevel','force':true}}");
	efx_frames (f, 2);
}

static const gchar *
material_of (EditorAppFixture *f,
             const gchar      *name)
{
	LrgComponentDesc *desc = lrg_node_find_component (node (f, name), "air-surface3d");

	return desc != NULL ? g_value_get_string (lrg_component_desc_get_value (desc, "material")) : NULL;
}

/* air.materials and air.breathe need no rooms, but the meshes of the level, and the
 * editor goes on while those are made. */
static void
test_things (EditorAppFixture *f,
             gconstpointer     data)
{
	static const gchar *const requests[] = {
		"{'id':2,'method':'air.materials'}",
		"{'id':2,'method':'air.breathe','params':{'quality':'low'}}"
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (requests); i++)
	{
		g_autofree gchar *now = NULL;
		g_autofree gchar *a = NULL;
		g_autofree gchar *b = NULL;
		Late              late = { 0 };
		Late              other = { 0 };
		guint             undos;
		guint             n;

		open_workshop (f);
		undos = lrg_editor_get_undo_count (f->editor);
		ask_late (f, requests[i], &late);
		ask_late (f, "{'id':3,'method':'ui.state'}", &other);
		(void) frames_until (f, &other);
		g_assert_cmpuint (late.n, ==, 0);
		n = frames_until (f, &late);
		g_test_message ("%s: %u frames", requests[i], n);
		g_assert_cmpuint (n, >, 0);
		g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + i);
		if (i == 1)
		{
			g_assert_cmpstr (material_of (f, "Brick wall W"), ==, "brick");
			lrg_editor_undo (f->editor);
			g_assert_null (lrg_editor_find_node (f->editor, "Air"));
			g_assert_null (material_of (f, "Brick wall W"));
		}
		now = efx_ipc (f, requests[i]);
		a = said (late.line);
		b = said (now);
		g_assert_cmpstr (a, ==, b);
		late_clear (&late);
		late_clear (&other);
	}
}

/* What is done to the level while air.breathe or the button waits for it: what
 * somebody chose stays, what is gone is left out, and another level gets nothing. */
static void
test_things_meanwhile (EditorAppFixture *f,
                       gconstpointer     data)
{
	g_autofree gchar *empty = NULL;
	g_autofree gchar *now = NULL;
	Late              breathe = { 0 };
	Late              things = { 0 };
	guint             undos;
	guint             i;

	/* changed */
	open_workshop (f);
	ask_late (f, "{'id':2,'method':'air.breathe'}", &breathe);
	ask_late (f, "{'id':3,'method':'air.materials'}", &things);
	efx_frame (f);
	efx_ipc_ok (f, "{'id':4,'method':'air.material','params':{'node':'Brick wall W','material':'carpet'}}");
	efx_ipc_ok (f, "{'id':5,'method':'node.delete','params':{'node':'Brick wall E'}}");
	g_assert_cmpuint (breathe.n + things.n, ==, 0);
	undos = lrg_editor_get_undo_count (f->editor);
	(void) frames_until (f, &breathe);
	(void) frames_until (f, &things);
	g_assert_nonnull (strstr (breathe.line, "\"changed\":true"));
	g_assert_nonnull (strstr (things.line, "Brick wall E"));
	g_assert_null (strstr (things.line, "carpet\",\"said_by"));
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);
	g_assert_cmpstr (material_of (f, "Brick wall W"), ==, "carpet");
	g_assert_cmpstr (material_of (f, "Brick wall N"), ==, "brick");
	g_assert_nonnull (lrg_editor_find_node (f->editor, "Air"));
	lrg_editor_undo (f->editor);
	g_assert_null (lrg_editor_find_node (f->editor, "Air"));
	g_assert_null (material_of (f, "Brick wall N"));
	g_assert_cmpstr (material_of (f, "Brick wall W"), ==, "carpet");
	late_clear (&breathe);
	late_clear (&things);

	/* closed */
	open_workshop (f);
	ask_late (f, "{'id':6,'method':'air.breathe'}", &breathe);
	ask_late (f, "{'id':7,'method':'air.materials'}", &things);
	efx_frame (f);
	efx_ipc_ok (f, "{'id':8,'method':'level.new','params':{'force':true}}");
	empty = lrg_editor_serialize (f->editor);
	g_assert_cmpuint (breathe.n + things.n, ==, 0);
	(void) frames_until (f, &breathe);
	(void) frames_until (f, &things);
	g_assert_nonnull (strstr (breathe.line, "\"error\""));
	g_assert_nonnull (strstr (breathe.line, "closed"));
	g_assert_nonnull (strstr (things.line, "Brick wall E"));
	now = lrg_editor_serialize (f->editor);
	g_assert_cmpstr (now, ==, empty);
	late_clear (&breathe);
	late_clear (&things);

	/* the button, twice: once is enough */
	open_workshop (f);
	undos = lrg_editor_get_undo_count (f->editor);
	g_assert_true (lrg_editor_app_activate_action (f->app, "air.breathe"));
	g_assert_null (lrg_editor_find_node (f->editor, "Air"));
	efx_frame (f);
	g_assert_true (lrg_editor_app_activate_action (f->app, "air.breathe"));
	for (i = 0; i < 60000 && lrg_editor_find_node (f->editor, "Air") == NULL; i++)
	{
		efx_frame (f);
		g_usleep (2000);
	}
	g_test_message ("the button: %u frames", i);
	/* it was not done at once; a frame can take long under Wine */
	g_assert_cmpuint (i, >, 0);
	efx_frames (f, 20);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);

	/* the bake button of a level that was never looked at */
	open_workshop (f);
	g_assert_true (lrg_editor_app_activate_action (f->app, "air.bake"));
	g_assert_null (lrg_editor_job_find_running (f->editor, "air.bake"));
	for (i = 0; i < 60000 && lrg_editor_job_find_running (f->editor, "air.bake") == NULL; i++)
	{
		efx_frame (f);
		g_usleep (2000);
	}
	g_test_message ("the bake button: %u frames", i);
	g_assert_cmpuint (i, >, 3);
	stop_bake (f);

	/* the editor quits: nothing is changed any more; the button is left to itself */
	open_workshop (f);
	undos = lrg_editor_get_undo_count (f->editor);
	g_assert_true (lrg_editor_app_activate_action (f->app, "air.breathe"));
	ask_late (f, "{'id':9,'method':'air.breathe'}", &breathe);
	lrg_editor_server_stop (lrg_editor_app_get_server (f->app));
	while (breathe.n == 0)
		g_main_context_iteration (NULL, TRUE);
	g_assert_error (breathe.error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos);
	late_clear (&breathe);
}

/* Answers that say what to do. */
static void
test_refused (EditorAppFixture *f,
              gconstpointer     data)
{
	static const struct { const gchar *request; const gchar *word; } cases[] = {
		{ "{'id':2,'method':'air.sounds'}", "nothing solid" },
		{ "{'id':3,'method':'air.bake'}", "nothing solid" },
		{ "{'id':4,'method':'air.breathe','params':{'quality':'off'}}", "low, medium" }
	};
	g_autoptr(GError) error = NULL;
	guint             undos;
	guint             i;

	g_assert_true (lrg_editor_app_new_project (f->app, f->project, "Empty", &error));
	g_assert_no_error (error);
	efx_ipc_ok (f, "{'id':1,'method':'level.new','params':{'force':true}}");
	undos = lrg_editor_get_undo_count (f->editor);
	for (i = 0; i < G_N_ELEMENTS (cases); i++)
	{
		g_autofree gchar *reply = efx_ipc (f, cases[i].request);

		g_test_message ("%s", reply);
		g_assert_nonnull (strstr (reply, "\"error\""));
		g_assert_nonnull (strstr (reply, cases[i].word));
		{
			Late late = { 0 };

			ask_late (f, cases[i].request, &late);
			(void) frames_until (f, &late);
			g_assert_cmpstr (late.line, ==, reply);
			late_clear (&late);
		}
	}
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos);
}

/* A bake that is stopped keeps what it has, and the next one ends it. */
static void
test_bake (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode)        keep = NULL;
	g_autoptr(JsonNode)        result = NULL;
	g_autoptr(LrgAirResponses) kept = NULL;
	g_autoptr(GError)          error = NULL;
	g_autofree gchar          *path = NULL;
	LrgEditorJob              *job;

	open_house (f);
	path = g_build_filename (f->project, "levels", "house.rair", NULL);
	(void) ask (f, "{'id':2,'method':'air.show','params':{'page':'bake'}}", &keep);
	efx_frames (f, 2);
	efx_ipc_ok (f, "{'id':3,'method':'air.bake','params':{'level':2,'seconds':0.4}}");
	{
		g_autofree gchar *twice = efx_ipc (f, "{'id':4,'method':'air.bake'}");

		g_assert_nonnull (strstr (twice, "already"));
	}
	job = wait_for (f, 5);
	efx_frames (f, 2);
	efx_click_widget (f, efx_find (f, "air-bake"));
	(void) wait_for (f, -1);
	g_assert_cmpint (lrg_editor_job_get_state (job), ==, LRG_EDITOR_JOB_CANCELLED);
	kept = lrg_air_responses_load (path, &error);
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_air_responses_get_n_pairs (kept), >, 0);

	efx_ipc_ok (f, "{'id':5,'method':'air.bake','params':{'level':2,'seconds':0.4}}");
	job = wait_for (f, -1);
	g_assert_cmpstr (lrg_editor_job_get_error (job), ==, NULL);
	g_assert_cmpint (lrg_editor_job_get_state (job), ==, LRG_EDITOR_JOB_DONE);
	result = lrg_editor_job_dup_result (job);
	g_assert_cmpint (json_object_get_int_member (json_node_get_object (result), "pairs"), >=, lrg_air_responses_get_n_pairs (kept));
	{
		g_autofree gchar *wrong = efx_ipc (f, "{'id':6,'method':'air.bake','params':{'output':'a.wav'}}");

		g_assert_nonnull (strstr (wrong, ".rair"));
	}
	/* a file of somebody else's stays */
	{
		g_autofree gchar *mine = g_build_filename (f->project, "mine.rair", NULL);
		g_autofree gchar *now = NULL;
		g_autofree gchar *refused = NULL;

		g_assert_true (g_file_set_contents (mine, "notes about the air", -1, NULL));
		refused = efx_ipc (f, "{'id':7,'method':'air.bake','params':{'output':'mine.rair'}}");
		g_assert_nonnull (strstr (refused, "not overwritten"));
		g_assert_true (g_file_get_contents (mine, &now, NULL, NULL));
		g_assert_cmpstr (now, ==, "notes about the air");
	}
	efx_frames (f, 2);
}

/* The way of a sound round the corner, as a list and as lines. */
static void
test_sounds (EditorAppFixture *f,
             gconstpointer     data)
{
	g_autoptr(JsonNode)     keep = NULL;
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	LrgEditorAirPanel      *panel;
	JsonArray              *a;
	JsonObject             *radio = NULL;
	guint                   i;
	guint                   lines = 0;

	open_house (f);
	panel = lrg_editor_air_panel_find (f->app);
	a = json_object_get_array_member (ask (f, "{'id':2,'method':'air.sounds'}", &keep), "sounds");
	for (i = 0; i < json_array_get_length (a); i++)
		if (strcmp (json_object_get_string_member (json_array_get_object_element (a, i), "name"), "Radio") == 0)
			radio = json_array_get_object_element (a, i);
	g_assert_nonnull (radio);
	g_assert_true (json_object_get_boolean_member (radio, "reaches"));
	g_assert_false (json_object_get_boolean_member (radio, "in_sight"));
	/* round the edge of the door at x = 3.9 and 4.1, z = 1.5: 3.07, 0.2 and 3.07 m, and 0.6 up */
	g_test_message ("way of %.2f m, %d bends", json_object_get_double_member (radio, "way"), (gint) json_object_get_int_member (radio, "bends"));
	g_assert_cmpfloat (fabs (json_object_get_double_member (radio, "way") - 6.37), <, 0.15);
	/* corners take more of the high notes */
	g_assert_cmpfloat (json_object_get_double_member (radio, "loss_4000"), >, json_object_get_double_member (radio, "loss_250") + 3.0);

	(void) ask (f, "{'id':3,'method':'air.show','params':{'page':'sounds','overlay':['ways','rooms','openings']}}", &keep);
	efx_frames (f, 2);
	g_assert_cmpuint (lrg_editor_air_panel_record_overlay (panel, draw), >, 6);
	for (i = 0; i < lrg_debug_draw_get_count (draw); i++)
		if (lrg_debug_draw_get_shape (draw, i) == LRG_DEBUG_SHAPE_LINE)
			lines++;
	/* the bell in the wall has no way, or one that begins beside it */
	g_assert_cmpuint (lines, >=, 2);
	{
		g_autofree gchar *wrong = efx_ipc (f, "{'id':4,'method':'air.show','params':{'overlay':['fog']}}");

		g_assert_nonnull (strstr (wrong, "overlay"));
	}
}

static JsonObject *
sound_named (JsonObject  *o,
             const gchar *name)
{
	JsonArray *a = json_object_get_array_member (o, "sounds");
	guint      i;

	for (i = 0; i < json_array_get_length (a); i++)
		if (strcmp (json_object_get_string_member (json_array_get_object_element (a, i), "name"), name) == 0)
			return json_array_get_object_element (a, i);
	g_assert_not_reached ();
	return NULL;
}

/* Where a sound comes from for the head: the listener stands at x = 7 and looks to -z;
 * the way of the radio comes through the door, to its left and behind. */
static void
test_directions (EditorAppFixture *f,
                 gconstpointer     data)
{
	static const struct
	{
		const gchar *forward;
		gdouble      right;
	} turns[] = {
		/* the edge of the door at (4.1, 1.5) from (7, 0.5) is atan (1.0 / 2.9) = 19 degrees past the left */
		{ "", -109.0 },
		{ ",'forward':[0,0,-2]", -109.0 },
		{ ",'forward':[0,0,1]", 71.0 },
		{ ",'forward':[-1,0,0]", -19.0 },
		{ ",'forward':[1,0,0]", 161.0 },
		/* straight down, north at the top: 2.9 m to the left */
		{ ",'forward':[0,-1,0]", -90.0 }
	};
	g_autoptr(JsonNode) keep = NULL;
	guint               i;

	open_house (f);
	for (i = 0; i < G_N_ELEMENTS (turns); i++)
	{
		g_autofree gchar *request = g_strdup_printf ("{'id':2,'method':'air.sounds','params':{'listener':[7,1.6,0.5]%s}}", turns[i].forward);
		JsonObject       *radio = sound_named (ask (f, request, &keep), "Radio");
		const gdouble     right = json_object_get_double_member (radio, "right");
		const gdouble     above = json_object_get_double_member (radio, "above");

		g_test_message ("%s: %.1f right, %.1f above", turns[i].forward, right, above);
		/* cells of 12 cm at 3 m, and a little height */
		g_assert_cmpfloat (fabs (right - turns[i].right), <, 6.0);
		if (i + 1u < G_N_ELEMENTS (turns))
			g_assert_cmpfloat (fabs (above), <, 12.0);
	}
	/* turning the listener is the same as asking for it */
	efx_ipc_ok (f, "{'id':3,'method':'node.set','params':{'node':'Ear','rotation_degrees':[0,90,0]}}");
	efx_frames (f, 2);
	g_assert_cmpfloat (fabs (json_object_get_double_member (sound_named (ask (f, "{'id':4,'method':'air.sounds'}", &keep), "Radio"), "right") + 19.0), <, 6.0);
	{
		g_autofree gchar *wrong = efx_ipc (f, "{'id':5,'method':'air.sounds','params':{'forward':[0,0,0]}}");

		g_assert_nonnull (strstr (wrong, "forward"));
	}
}

/* The heads that are there, and the choice of one: by the inspector's field, undone
 * with one step. */
static void
test_heads (EditorAppFixture *f,
            gconstpointer     data)
{
	g_autoptr(JsonNode)     keep = NULL;
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	g_autofree gchar       *second = NULL;
	LrgEditorAirPanel      *panel;
	JsonObject             *o;
	JsonArray              *a;
	guint                   with;
	guint                   i;

	open_house (f);
	o = ask (f, "{'id':2,'method':'air.heads'}", &keep);
	a = json_object_get_array_member (o, "heads");
	g_assert_cmpuint (json_array_get_length (a), >=, 6);
	for (i = 0; i < json_array_get_length (a); i++)
	{
		JsonObject *head = json_array_get_object_element (a, i);

		g_assert_false (json_object_has_member (head, "error"));
		g_assert_cmpint (json_object_get_int_member (head, "rate"), ==, 48000);
		g_assert_cmpint (json_object_get_int_member (head, "directions"), >, 100);
		/* 500 to 900 us for grown people */
		g_assert_cmpfloat (json_object_get_double_member (head, "ear_to_ear_us"), >, 500.0);
		g_assert_cmpfloat (json_object_get_double_member (head, "ear_to_ear_us"), <, 900.0);
	}
	g_assert_cmpstr (json_object_get_string_member (o, "listening"), ==, "game");
	g_assert_false (json_object_get_boolean_member (o, "mono"));
	second = g_strdup (json_object_get_string_member (json_array_get_object_element (a, 1), "head"));

	/* a level without air has no parts to draw, but its ways end at a head */
	panel = lrg_editor_air_panel_find (f->app);
	(void) ask (f, "{'id':8,'method':'air.show','params':{'overlay':['parts']}}", &keep);
	g_assert_cmpuint (lrg_editor_air_panel_record_overlay (panel, draw), ==, 0);
	(void) ask (f, "{'id':9,'method':'air.show','params':{'overlay':['ways']}}", &keep);
	with = lrg_editor_air_panel_record_overlay (panel, draw);
	lrg_node_set_visible (node (f, "Ear"), FALSE);
	g_assert_cmpuint (lrg_editor_air_panel_record_overlay (panel, draw), <=, with - 4);
	lrg_node_set_visible (node (f, "Ear"), TRUE);

	efx_ipc_ok (f, "{'id':3,'method':'air.breathe'}");
	/* the choice, as the inspector makes it, and one step back */
	{
		LrgNode     *air = NULL;
		GPtrArray   *all = lrg_node_get_children (lrg_level_get_root (lrg_editor_get_level (f->editor)));
		const gchar *name;

		for (i = 0; i < all->len; i++)
			if (lrg_node_find_component (g_ptr_array_index (all, i), "air3d") != NULL)
				air = g_ptr_array_index (all, i);
		g_assert_nonnull (air);
		name = lrg_node_get_name (air);
		{
			g_autofree gchar *ears = g_strdup_printf ("{'id':6,'method':'component.set','params':{'node':'%s','key':'ears','value':'binaural'}}", name);
			g_autofree gchar *head = g_strdup_printf ("{'id':7,'method':'component.set','params':{'node':'%s','key':'head','value':'%s'}}", name, second);

			efx_ipc_ok (f, ears);
			efx_ipc_ok (f, head);
		}
		g_assert_nonnull (lrg_component_desc_get_value (lrg_node_find_component (air, "air3d"), "head"));
		lrg_editor_undo (f->editor);
		g_assert_null (lrg_component_desc_get_value (lrg_node_find_component (air, "air3d"), "head"));
		g_assert_nonnull (lrg_component_desc_get_value (lrg_node_find_component (air, "air3d"), "ears"));
	}

	/* a head is drawn where the level is heard from, larger when it is selected */
	(void) ask (f, "{'id':4,'method':'air.show','params':{'overlay':['parts']}}", &keep);
	lrg_editor_select (f->editor, node (f, "Radio"), FALSE);
	with = lrg_editor_air_panel_record_overlay (panel, draw);
	lrg_editor_select (f->editor, node (f, "Ear"), FALSE);
	g_assert_cmpuint (lrg_editor_air_panel_record_overlay (panel, draw), >=, with + 1);
	lrg_node_set_visible (node (f, "Ear"), FALSE);
	g_assert_cmpuint (lrg_editor_air_panel_record_overlay (panel, draw), <=, with - 4);
}

/* While the level plays: rooms with pressures, costs, a slice.  Its sound is off:
 * a test is not heard. */
static void
test_play (EditorAppFixture *f,
           gconstpointer     data)
{
	g_autoptr(JsonNode)     keep = NULL;
	g_autoptr(LrgDebugDraw) draw = lrg_debug_draw_new ();
	LrgEditorAirPanel      *panel;
	JsonObject             *o;
	guint                   parts;
	guint                   i;

	open_house (f);
	panel = lrg_editor_air_panel_find (f->app);
	efx_ipc_ok (f, "{'id':2,'method':'air.breathe'}");
	efx_ipc_ok (f, "{'id':3,'method':'component.set','params':{'node':'Air','index':0,'key':'sound','value':false}}");
	efx_ipc_ok (f, "{'id':4,'method':'component.set','params':{'node':'Air','index':0,'key':'smoke','value':false}}");
	efx_ipc_ok (f, "{'id':5,'method':'node.delete','params':{'node':'Radio'}}");
	efx_ipc_ok (f, "{'id':6,'method':'node.delete','params':{'node':'Bell'}}");
	efx_ipc_ok (f, "{'id':7,'method':'air.create','params':{'kind':'air-supply','location':[1,1.2,1]}}");
	parts = lrg_editor_air_panel_record_overlay (panel, draw);
	g_assert_cmpuint (parts, >, 3);
	o = ask (f, "{'id':8,'method':'air.slice','params':{'quantity':'pressure','axis':'y','at':1.2}}", &keep);
	g_assert_false (json_object_get_boolean_member (o, "playing"));

	g_assert_true (lrg_editor_app_activate_action (f->app, "play.start"));
	for (i = 0; i < 90; i++)
	{
		efx_frame (f);
		g_usleep (8000);
	}
	o = ask (f, "{'id':9,'method':'air.slice','params':{'quantity':'pressure','axis':'y','at':1.2}}", &keep);
	g_assert_true (json_object_get_boolean_member (o, "playing"));
	g_assert_cmpstr (json_object_get_string_member (o, "unit"), ==, "Pa");
	/* the vent presses the tight house up */
	g_test_message ("up to %.1f Pa", json_object_get_double_member (o, "high"));
	g_assert_cmpfloat (json_object_get_double_member (o, "high"), >, 5.0);
	g_assert_cmpuint (lrg_editor_air_panel_record_overlay (panel, draw), >, 20);
	efx_ipc_ok (f, "{'id':10,'method':'air.show','params':{'page':'rooms'}}");
	efx_frames (f, 3);
	efx_ipc_ok (f, "{'id':11,'method':'air.show','params':{'page':'level'}}");
	efx_frames (f, 3);
	g_assert_true (lrg_editor_app_activate_action (f->app, "play.stop"));
	efx_frames (f, 3);
	{
		g_autofree gchar *wrong = efx_ipc (f, "{'id':12,'method':'air.slice','params':{'low':3,'high':1}}");

		g_assert_nonnull (strstr (wrong, "high"));
	}
}

/* A wall of 4.4 m is hit at its end, not only in the metre round its middle. */
/* The panel as a program works it. */
static void
test_panel (EditorAppFixture *f,
            gconstpointer     data)
{
	g_autoptr(LrgPaintList)      list = lrg_paint_list_new ();
	g_autoptr(LrgEditorAirPanel) other = NULL;
	g_autoptr(LrgEditorJob)      job = NULL;
	g_autoptr(GError)            error = NULL;
	g_autoptr(JsonNode)          keep = NULL;
	LrgEditorAirPanel           *panel;
	LrgEditorView                view;
	guint                        undos;

	open_house (f);
	panel = lrg_editor_air_panel_find (f->app);
	undos = lrg_editor_get_undo_count (f->editor);
	g_assert_true (lrg_editor_air_panel_breathe (panel, &error));
	g_assert_no_error (error);
	g_assert_cmpuint (lrg_editor_get_undo_count (f->editor), ==, undos + 1u);
	g_assert_nonnull (node (f, "Air"));
	/* a bell in a wall at least */
	g_assert_cmpuint (lrg_editor_air_panel_check (panel), >, 0);
	lrg_editor_air_panel_set_page (panel, LRG_EDITOR_AIR_PAGE_BAKE);
	g_assert_cmpint (lrg_editor_air_panel_get_page (panel), ==, LRG_EDITOR_AIR_PAGE_BAKE);
	lrg_editor_air_panel_set_overlay (panel, LRG_EDITOR_AIR_OVERLAY_ROOMS | LRG_EDITOR_AIR_OVERLAY_WALLS);
	g_assert_cmpint (lrg_editor_air_panel_get_overlay (panel), ==, LRG_EDITOR_AIR_OVERLAY_ROOMS | LRG_EDITOR_AIR_OVERLAY_WALLS);
	lrg_editor_air_panel_set_slice (panel, LRG_AIR_QUANTITY_GAS, LRG_AIR_METHANE, 2, 1.5f);
	g_assert_cmpstr (json_object_get_string_member (ask (f, "{'id':3,'method':'air.slice'}", &keep), "quantity"), ==, "gas");
	efx_frames (f, 3);

	/* what is drawn has handles; not when it is not drawn */
	lrg_editor_air_panel_set_overlay (panel, LRG_EDITOR_AIR_OVERLAY_PARTS);
	lrg_editor_select (f->editor, node (f, "Air"), FALSE);
	lrg_editor_view_init_default (&view, 1280.0f, 720.0f);
	g_assert_cmpuint (lrg_editor_air_panel_paint_handles (panel, list, lrg_theme_get_default (), &view, 0.0f, 0.0f, 1.0f), >, 0);
	lrg_editor_select (f->editor, NULL, FALSE);
	g_assert_cmpuint (lrg_editor_air_panel_paint_handles (panel, list, lrg_theme_get_default (), &view, 0.0f, 0.0f, 1.0f), ==, 0);

	job = lrg_editor_air_panel_bake (panel, &error);
	g_assert_no_error (error);
	g_assert_nonnull (job);
	g_object_ref (job);
	g_assert_true (lrg_editor_app_activate_action (f->app, "air.cancel-bake"));
	{
		guint i;

		for (i = 0; i < 6000 && lrg_editor_job_get_state (job) == LRG_EDITOR_JOB_RUNNING; i++)
		{
			efx_frame (f);
			g_usleep (10000);
		}
	}
	g_assert_cmpint (lrg_editor_job_get_state (job), !=, LRG_EDITOR_JOB_RUNNING);

	/* a second one of its own */
	other = g_object_ref_sink (lrg_editor_air_panel_new (f->app));
	g_assert_true (other != panel);
}

static void
test_pick (EditorAppFixture *f,
           gconstpointer     data)
{
	const gfloat origin[3] = { -5.0f, 1.0f, 3.9f };
	const gfloat way[3] = { 1.0f, 0.0f, 0.0f };
	gfloat       far = 0.0f;
	gfloat       lo[3];
	gfloat       hi[3];

	open_house (f);
	g_assert_true (lrg_editor_ray_node (node (f, "Brick wall W"), origin, way, &far));
	g_assert_cmpfloat (fabsf (far - 4.8f), <, 0.01f);
	g_assert_true (lrg_editor_node_get_local_bounds (node (f, "Brick wall W"), lo, hi));
	g_assert_cmpfloat (fabsf (hi[2] - 2.2f) + fabsf (lo[1] + 1.25f), <, 1e-4f);
}

/* A hidden window on the test display, which only a picture needs. */
static gboolean
gpu_init (void)
{
	const gchar *display = g_getenv ("DISPLAY");

	if (display == NULL || *display == '\0' || g_getenv ("WAYLAND_DISPLAY") != NULL)
		return FALSE;
	SetTraceLogLevel (LOG_WARNING);
	SetConfigFlags (FLAG_WINDOW_HIDDEN);
	InitWindow (64, 64, "test-editor-app-air");
	return IsWindowReady ();
}

/* The viewport draws a primitive as large as its params say.  It drew every one
 * as large as 1 m: this wall of 4.4 x 2.5 m filled a tenth of the picture that it
 * fills in the game. */
static void
test_drawn (EditorAppFixture *f,
            gconstpointer     data)
{
	g_autofree gchar *shot = g_build_filename (f->dir, "wall.png", NULL);
	g_autofree gchar *request = g_strdup_printf ("{'id':3,'method':'view.screenshot','params':{'path':'%s'}}", shot);
	g_autofree gchar *reply = NULL;
	Image             picture;
	guint             red = 0;
	gint              x;
	gint              y;

	if (!IsWindowReady ())
	{
		g_test_skip ("needs the isolated X display (xrun.sh)");
		return;
	}
	open_house (f);
	/* from 6 m outside, square on the wall, 50 degrees high */
	efx_ipc_ok (f, "{'id':2,'method':'view.set','params':{'position':[-6.2,1.25,2],'target':[0,1.25,2]}}");
	efx_frames (f, 4);
	reply = efx_ipc (f, request);
	if (strstr (reply, "\"error\"") != NULL)
	{
		g_test_skip ("no picture of a viewport here");
		return;
	}
	picture = LoadImage (shot);
	g_assert_cmpint (picture.width, >, 100);
	for (y = 0; y < picture.height; y++)
		for (x = 0; x < picture.width; x++)
		{
			const Color c = GetImageColor (picture, x, y);

			red += c.r > c.g + 25 && c.r > c.b + 25;
		}
	/* its height is 2.5 of 2 x 6 x tan 25 = 5.6 m, its width 4.4 / 2.5 of that */
	{
		const gdouble tall = 2.5 / (2.0 * 6.0 * tan (25.0 * G_PI / 180.0)) * picture.height;
		const gdouble want = tall * MIN (tall * 4.4 / 2.5, picture.width);

		g_test_message ("%u pixels of brick in %d x %d, by hand %.0f", red, picture.width, picture.height, want);
		g_assert_cmpfloat (fabs (red / want - 1.0), <, 0.15);
	}
	UnloadImage (picture);
}

int
main (int   argc,
      char *argv[])
{
	gboolean window;
	gint     result;

	g_test_init (&argc, &argv, NULL);
	window = gpu_init ();

	g_test_add ("/editor-app-air/breathe", EditorAppFixture, NULL, efx_setup, test_breathe, efx_teardown);
	g_test_add ("/editor-app-air/create", EditorAppFixture, NULL, efx_setup, test_create, efx_teardown);
	g_test_add ("/editor-app-air/inspector", EditorAppFixture, NULL, efx_setup, test_inspector, efx_teardown);
	g_test_add ("/editor-app-air/ageing-rows", EditorAppFixture, NULL, efx_setup, test_ageing_rows, efx_teardown);
	g_test_add ("/editor-app-air/handles", EditorAppFixture, NULL, efx_setup, test_handles, efx_teardown);
	g_test_add ("/editor-app-air/gizmos-off", EditorAppFixture, NULL, efx_setup, test_gizmos_off, efx_teardown);
	g_test_add ("/editor-app-air/hidden", EditorAppFixture, NULL, efx_setup, test_hidden, efx_teardown);
	g_test_add ("/editor-app-air/look", EditorAppFixture, NULL, efx_setup, test_look, efx_teardown);
	g_test_add ("/editor-app-air/beside", EditorAppFixture, NULL, efx_setup, test_beside, efx_teardown);
	g_test_add ("/editor-app-air/meanwhile", EditorAppFixture, NULL, efx_setup, test_meanwhile, efx_teardown);
	g_test_add ("/editor-app-air/things", EditorAppFixture, NULL, efx_setup, test_things, efx_teardown);
	g_test_add ("/editor-app-air/things-meanwhile", EditorAppFixture, NULL, efx_setup, test_things_meanwhile, efx_teardown);
	g_test_add ("/editor-app-air/refused", EditorAppFixture, NULL, efx_setup, test_refused, efx_teardown);
	g_test_add ("/editor-app-air/files", EditorAppFixture, NULL, efx_setup, test_files, efx_teardown);
	g_test_add ("/editor-app-air/bake", EditorAppFixture, NULL, efx_setup, test_bake, efx_teardown);
	g_test_add ("/editor-app-air/sounds", EditorAppFixture, NULL, efx_setup, test_sounds, efx_teardown);
	g_test_add ("/editor-app-air/directions", EditorAppFixture, NULL, efx_setup, test_directions, efx_teardown);
	g_test_add ("/editor-app-air/heads", EditorAppFixture, NULL, efx_setup, test_heads, efx_teardown);
	g_test_add ("/editor-app-air/play", EditorAppFixture, NULL, efx_setup, test_play, efx_teardown);
	g_test_add ("/editor-app-air/panel", EditorAppFixture, NULL, efx_setup, test_panel, efx_teardown);
	g_test_add ("/editor-app-air/pick", EditorAppFixture, NULL, efx_setup, test_pick, efx_teardown);
	g_test_add ("/editor-app-air/drawn", EditorAppFixture, NULL, efx_setup, test_drawn, efx_teardown);

	result = g_test_run ();
	if (window)
		CloseWindow ();
	return result;
}
