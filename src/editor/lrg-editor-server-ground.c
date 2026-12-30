/* lrg-editor-server-ground.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The ground.* IPC methods: what the ground of the level is, what lies at a place, strokes
 * of the brush and dry runs.  The Ground panel uses the same functions; ground.show is its
 * own.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-ground-private.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "lrg-editor-server-vehicle-private.h"

#define MOST_POINTS 4096u

static void
set_number (JsonObject  *o,
            const gchar *key,
            gdouble      v)
{
	json_object_set_double_member (o, key, editor_vehicle_rounded (v));
}

/* kg of each soil that there is any of */
static JsonObject *
masses_to_json (const gdouble *kg)
{
	JsonObject *o = json_object_new ();
	guint       i;

	for (i = 0; i <= LRG_GROUND_SOIL_SNOW; i++)
		if (fabs (kg[i]) >= 1e-3)
			set_number (o, editor_ground_soil_name (i), kg[i]);
	return o;
}

static JsonArray *
findings_to_json (LrgEditorServer *server)
{
	static const gchar *const weights[] = { "info", "warning", "error" };
	g_autoptr(GArray)         findings = editor_ground_check (lrg_editor_server_get_editor (server), lrg_editor_server_get_project_dir (server));
	JsonArray                *a = json_array_new ();
	guint                     i;

	for (i = 0; i < findings->len; i++)
	{
		const EditorGroundFinding *finding = &g_array_index (findings, EditorGroundFinding, i);
		JsonObject                *r = json_object_new ();

		json_object_set_string_member (r, "severity", weights[finding->weight]);
		json_object_set_string_member (r, "kind", finding->kind);
		json_object_set_string_member (r, "text", finding->text);
		if (*finding->guid != '\0')
			json_object_set_string_member (r, "node", finding->guid);
		json_array_add_object_element (a, r);
	}
	return a;
}

/* What a dry run did, or nothing */
static void
set_trial (JsonObject *o,
           LrgEditor  *editor)
{
	EditorGroundTrial trial;
	JsonObject       *r;

	if (!editor_ground_is_tried (editor))
		return;
	editor_ground_measure (editor, &trial);
	r = json_object_new ();
	set_number (r, "deepest", trial.deepest);
	set_number (r, "highest", trial.highest);
	set_number (r, "size_x", trial.width);
	set_number (r, "size_z", trial.length);
	set_number (r, "volume_down", trial.gone);
	set_number (r, "volume_up", trial.risen);
	json_object_set_boolean_member (r, "rests", trial.rests);
	json_object_set_object_member (o, "trial", r);
}

static LrgNode *
need_ground (LrgEditor  *editor,
             GError    **error)
{
	LrgNode *node = editor_ground_node (editor);

	if (node == NULL)
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "There is no ground3d in this level (ground.create)");
	return node;
}

/* ground.items */
static JsonNode *
m_items (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	guint                   n;
	const EditorGroundItem *items = editor_ground_items (&n);
	JsonObject             *o = json_object_new ();
	JsonArray              *a = json_array_new ();
	guint                   i;

	for (i = 0; i < n; i++)
	{
		JsonObject *r;

		if (items[i].id == NULL)
			continue;
		r = json_object_new ();
		json_object_set_string_member (r, "kind", items[i].id);
		json_object_set_string_member (r, "label", items[i].label);
		json_object_set_string_member (r, "what", items[i].what);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "items", a);
	return sp_node (o);
}

/* ground.create {kind, location?, parent?} */
static JsonNode *
m_create (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditor   *editor = lrg_editor_server_get_editor (server);
	const gchar *kind;
	const gchar *ref;
	LrgNode     *parent = NULL;
	LrgNode     *node;
	JsonObject  *o;
	gfloat       at[3] = { 0.0f, 0.0f, 0.0f };

	if (!sp_str (params, "kind", TRUE, &kind, error) || !sp_vec (params, "location", 3, at, NULL, error) || !sp_str (params, "parent", FALSE, &ref, error))
		return NULL;
	if (ref != NULL && (parent = lrg_editor_find_node (editor, ref)) == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
		return NULL;
	}
	if (!editor_ground_has_item (kind))
	{
		sp_bad (error, "kind", "one of the items of ground.items");
		return NULL;
	}
	node = editor_ground_create (editor, kind, at, parent);
	if (node == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "There is no level");
		return NULL;
	}
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	return sp_node (o);
}

/* ground.info */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor            *editor = lrg_editor_server_get_editor (server);
	LrgNode              *node = need_ground (editor, error);
	g_autoptr(GPtrArray)  beds = NULL;
	LrgGroundComponent   *component;
	EditorGroundCost      cost;
	const gchar          *name;
	gboolean              unsaved;
	gdouble               low[2];
	gdouble               high[2];
	JsonObject           *o;
	JsonObject           *r;
	JsonArray            *a;
	guint                 i;

	if (node == NULL)
		return NULL;
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	component = editor_ground_get_component (editor);
	if (component != NULL && lrg_ground_component_get_area (component, &low[0], &low[1], &high[0], &high[1]) && editor_ground_weigh (editor, &cost))
	{
		LrgGround *ground = editor_ground_get (editor);
		gfloat     depth;
		gint       soil;

		g_object_get (component, "soil", &soil, "depth", &depth, NULL);
		json_object_set_string_member (o, "soil", editor_ground_soil_name ((guint) soil));
		set_number (o, "depth", (gdouble) depth);
		set_number (o, "cell", lrg_ground_get_cell (ground));
		a = json_array_new ();
		for (i = 0; i < 4u; i++)
			json_array_add_double_element (a, editor_vehicle_rounded (i < 2u ? low[i] : high[i - 2u]));
		json_object_set_array_member (o, "area", a);
		r = json_object_new ();
		json_object_set_int_member (r, "columns", (gint64) cost.columns);
		json_object_set_int_member (r, "tiles", cost.tiles);
		json_object_set_int_member (r, "tile_bytes", (gint64) cost.tile_bytes);
		json_object_set_object_member (o, "cost", r);
		r = json_object_new ();
		json_object_set_object_member (r, "before", masses_to_json (cost.before));
		json_object_set_object_member (r, "now", masses_to_json (cost.now));
		json_object_set_boolean_member (r, "balances", cost.balances);
		json_object_set_object_member (o, "ledger", r);
		(void) editor_ground_get_shape (editor, &name, &unsaved, NULL);
		if (name != NULL)
		{
			r = json_object_new ();
			json_object_set_string_member (r, "file", name);
			json_object_set_int_member (r, "columns", cost.shaped);
			json_object_set_int_member (r, "bytes", (gint64) cost.file_bytes);
			json_object_set_boolean_member (r, "unsaved", unsaved);
			json_object_set_object_member (o, "shaped", r);
		}
	}
	beds = editor_ground_find_all (editor, EDITOR_GROUND_PATCH);
	a = json_array_new ();
	for (i = 0; i < beds->len; i++)
		json_array_add_string_element (a, lrg_node_get_name (g_ptr_array_index (beds, i)));
	json_object_set_array_member (o, "beds", a);
	set_trial (o, editor);
	json_object_set_array_member (o, "findings", findings_to_json (server));
	return sp_node (o);
}

/* ground.probe {at: [x, z]} */
static JsonNode *
m_probe (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditor         *editor = lrg_editor_server_get_editor (server);
	EditorGroundProbe  is;
	gfloat             at[2] = { 0.0f, 0.0f };
	gboolean           given;
	JsonObject        *o;
	JsonArray         *a;
	guint              i;

	if (need_ground (editor, error) == NULL || !sp_vec (params, "at", 2, at, &given, error))
		return NULL;
	if (!given)
	{
		sp_bad (error, "at", "[x, z] in metres");
		return NULL;
	}
	if (!editor_ground_probe (editor, (gdouble) at[0], (gdouble) at[1], &is))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "There is no ground at %g, %g", (gdouble) at[0], (gdouble) at[1]);
		return NULL;
	}
	o = json_object_new ();
	set_number (o, "height", is.height);
	set_number (o, "floor", is.floor);
	a = json_array_new ();
	/* from the top */
	for (i = is.n; i-- > 0;)
	{
		JsonObject *r = json_object_new ();

		json_object_set_string_member (r, "soil", editor_ground_soil_name (is.layers[i].soil));
		set_number (r, "thickness", is.layers[i].thickness);
		set_number (r, "density", is.layers[i].density);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "layers", a);
	json_object_set_boolean_member (o, "firm", is.n == 0 || !(is.bears > 0.0));
	if (is.bears > 0.0)
		set_number (o, "bears", is.bears);
	set_number (o, "foot_sinks", is.foot);
	set_number (o, "wheel_sinks", is.wheel);
	json_object_set_boolean_member (o, "shaped", is.shaped);
	return sp_node (o);
}

/* [[x, z], ...] or [x, z, x, z, ...] */
static GArray *
read_points (JsonObject  *params,
             GError     **error)
{
	static const gchar want[] = "[[x, z], ...] or [x, z, x, z, ...]";
	g_autoptr(GArray)  out = g_array_new (FALSE, FALSE, sizeof (gdouble));
	JsonArray         *a;
	guint              i;
	guint              k;

	if (!sp_has (params, "points") || !JSON_NODE_HOLDS_ARRAY (json_object_get_member (params, "points")))
	{
		sp_bad (error, "points", want);
		return NULL;
	}
	a = json_object_get_array_member (params, "points");
	for (i = 0; i < json_array_get_length (a) && out->len <= 2u * MOST_POINTS; i++)
	{
		JsonNode  *e = json_array_get_element (a, i);
		JsonArray *pair = JSON_NODE_HOLDS_ARRAY (e) ? json_node_get_array (e) : NULL;

		for (k = 0; k < (pair != NULL ? 2u : 1u); k++)
		{
			JsonNode *v = pair == NULL ? e : json_array_get_length (pair) == 2u ? json_array_get_element (pair, k) : NULL;
			gdouble   number;

			if (v == NULL || !JSON_NODE_HOLDS_VALUE (v) || (json_node_get_value_type (v) != G_TYPE_INT64 && json_node_get_value_type (v) != G_TYPE_DOUBLE) ||
			    !(fabs (number = json_node_get_double (v)) <= 1e6))
			{
				sp_bad (error, "points", want);
				return NULL;
			}
			g_array_append_val (out, number);
		}
	}
	if (out->len == 0 || out->len % 2u != 0 || out->len > 2u * MOST_POINTS)
	{
		sp_bad (error, "points", out->len > 2u * MOST_POINTS ? "4096 points at most" : want);
		return NULL;
	}
	return (GArray *) g_steal_pointer (&out);
}

/* ground.stroke {mode, points, radius?, strength?, depth?, soil?, height?, settle?} */
static JsonNode *
m_stroke (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditor          *editor = lrg_editor_server_get_editor (server);
	g_autoptr(GArray)   points = NULL;
	g_autoptr(GError)   local = NULL;
	LrgGroundBrush      brush;
	EditorGroundStroke  did;
	const gchar        *name;
	JsonObject         *o;
	gint                mode = -1;
	gint                soil = LRG_GROUND_SOIL_LOAM;
	gboolean            settles = TRUE;
	guint               i;

	lrg_ground_brush_init (&brush);
	brush.height = NAN;
	if (need_ground (editor, error) == NULL || !sp_enum (params, "mode", LRG_TYPE_GROUND_BRUSH_MODE, &mode, error) ||
	    !sp_enum (params, "soil", LRG_TYPE_GROUND_SOIL_KIND, &soil, error) || !sp_num (params, "radius", 0.05, 50.0, &brush.radius, error) ||
	    !sp_num (params, "strength", 0.01, 1.0, &brush.strength, error) || !sp_num (params, "depth", 0.001, 10.0, &brush.depth, error) ||
	    !sp_num (params, "height", -1e5, 1e5, &brush.height, error) || !sp_bool (params, "settle", &settles, error))
		return NULL;
	if (mode < 0)
	{
		g_autofree gchar *want = sp_nicks (LRG_TYPE_GROUND_BRUSH_MODE);

		sp_bad (error, "mode", want);
		return NULL;
	}
	points = read_points (params, error);
	if (points == NULL)
		return NULL;
	brush.mode = (LrgGroundBrushMode) mode;
	brush.soil = (guint) soil;
	if (editor_ground_is_stroking (editor))
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Somebody is painting");
		return NULL;
	}
	if (!editor_ground_begin_stroke (editor, &brush, &local))
		return sp_fail (error, local);
	for (i = 0; i < points->len; i += 2u)
		(void) editor_ground_stroke_to (editor, g_array_index (points, gdouble, i), g_array_index (points, gdouble, i + 1u), i == 0);
	(void) editor_ground_end_stroke (editor, TRUE, settles, &did, &local);
	if (local != NULL)
		return sp_fail (error, local);
	o = json_object_new ();
	json_object_set_int_member (o, "columns", did.columns);
	json_object_set_int_member (o, "dabs", did.dabs);
	json_object_set_object_member (o, "added", masses_to_json (did.added));
	json_object_set_object_member (o, "taken", masses_to_json (did.taken));
	json_object_set_boolean_member (o, "rests", did.rests);
	(void) editor_ground_get_shape (editor, &name, NULL, NULL);
	if (name != NULL)
		json_object_set_string_member (o, "file", name);
	return sp_node (o);
}

/* ground.clear: nothing is shaped any more */
static JsonNode *
m_clear (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	LrgEditor  *editor = lrg_editor_server_get_editor (server);
	JsonObject *o;

	if (need_ground (editor, error) == NULL)
		return NULL;
	o = json_object_new ();
	json_object_set_boolean_member (o, "changed", editor_ground_clear_shape (editor));
	return sp_node (o);
}

/* ground.try {at, charge, buried?} or {at, to, load, width?, pressure?, passes?} */
static JsonNode *
m_try (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	LrgEditor         *editor = lrg_editor_server_get_editor (server);
	g_autoptr(GError)  local = NULL;
	gfloat             at[2] = { 0.0f, 0.0f };
	gfloat             to[2] = { 0.0f, 0.0f };
	gboolean           given;
	gboolean           rolls;
	gdouble            charge = 0.0;
	gdouble            buried = 0.0;
	gdouble            load = 0.0;
	gdouble            width = 0.2;
	gdouble            pressure = 2.0;
	gint               passes = 1;
	JsonObject        *o;

	if (need_ground (editor, error) == NULL || !sp_vec (params, "at", 2, at, &given, error) || !sp_vec (params, "to", 2, to, &rolls, error) ||
	    !sp_num (params, "charge", 0.001, 10000.0, &charge, error) || !sp_num (params, "buried", -100.0, 100.0, &buried, error) ||
	    !sp_num (params, "load", 1.0, 1e6, &load, error) || !sp_num (params, "width", 0.02, 5.0, &width, error) ||
	    !sp_num (params, "pressure", 0.05, 50.0, &pressure, error) || !sp_int (params, "passes", 1, 100, &passes, error))
		return NULL;
	if (!given)
	{
		sp_bad (error, "at", "[x, z] in metres");
		return NULL;
	}
	if ((charge > 0.0) == (load > 0.0))
	{
		sp_bad (error, "charge", "given in kg, or load instead of it");
		return NULL;
	}
	if (charge > 0.0)
		(void) editor_ground_try_charge (editor, (gdouble) at[0], (gdouble) at[1], charge, buried, TRUE, &local);
	else
	{
		const gdouble a[2] = { (gdouble) at[0], (gdouble) at[1] };
		const gdouble b[2] = { rolls ? (gdouble) to[0] : a[0], rolls ? (gdouble) to[1] : a[1] };

		(void) editor_ground_try_wheel (editor, a, b, load * 9.81, width, pressure * 1e5, (guint) passes, TRUE, &local);
	}
	if (local != NULL)
		return sp_fail (error, local);
	o = json_object_new ();
	set_trial (o, editor);
	return sp_node (o);
}

/* ground.drop: what a dry run left is gone */
static JsonNode *
m_drop (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor  *editor = lrg_editor_server_get_editor (server);
	JsonObject *o = json_object_new ();

	json_object_set_boolean_member (o, "changed", editor_ground_is_tried (editor));
	editor_ground_drop (editor);
	return sp_node (o);
}

/* ground.problems */
static JsonNode *
m_problems (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	JsonObject *o = json_object_new ();

	json_object_set_array_member (o, "findings", findings_to_json (server));
	return sp_node (o);
}

/* ground.presets {type?}: names for air.preset, which applies one to any component */
static JsonNode *
m_presets (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	static const gchar *const types[] = { EDITOR_GROUND_TYPE, EDITOR_GROUND_PATCH };
	const gchar              *only;
	JsonObject               *o;
	guint                     t;
	guint                     i;

	if (!sp_str (params, "type", FALSE, &only, error))
		return NULL;
	o = json_object_new ();
	for (t = 0; t < G_N_ELEMENTS (types); t++)
	{
		guint                  n;
		const EditorAirPreset *presets = editor_ground_presets (types[t], &n);
		JsonArray             *a;

		if (only != NULL && strcmp (only, types[t]) != 0)
			continue;
		a = json_array_new ();
		for (i = 0; i < n; i++)
			json_array_add_string_element (a, presets[i].name);
		json_object_set_array_member (o, types[t], a);
	}
	return sp_node (o);
}

void
editor_server_register_ground (LrgEditorServer *self)
{
	lrg_editor_server_register_method (self, "ground.items", m_items, NULL, NULL);
	lrg_editor_server_register_method (self, "ground.create", m_create, NULL, NULL);
	lrg_editor_server_register_method (self, "ground.info", m_info, NULL, NULL);
	lrg_editor_server_register_method (self, "ground.probe", m_probe, NULL, NULL);
	lrg_editor_server_register_method (self, "ground.stroke", m_stroke, NULL, NULL);
	lrg_editor_server_register_method (self, "ground.clear", m_clear, NULL, NULL);
	lrg_editor_server_register_method (self, "ground.try", m_try, NULL, NULL);
	lrg_editor_server_register_method (self, "ground.drop", m_drop, NULL, NULL);
	lrg_editor_server_register_method (self, "ground.problems", m_problems, NULL, NULL);
	lrg_editor_server_register_method (self, "ground.presets", m_presets, NULL, NULL);
}
