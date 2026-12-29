/* lrg-editor-server-power.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The power.* IPC methods: what the electricity of the open level does, what is wrong
 * with it, adding its parts and joining them with cables.  The Power panel uses the
 * same functions; power.show, power.read and power.switch are its own, for they ask
 * the level that plays.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-power-private.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-power-private.h"
#include "lrg-editor-server-private.h"

static gdouble
rounded (gdouble v)
{
	/* four digits are plenty, less than a millionth is what is left of the reckoning,
	 * and JSON has no other numbers */
	gdouble scale;

	if (!isfinite (v) || fabs (v) < 1e-6)
		return 0.0;
	scale = pow (10.0, 3.0 - floor (log10 (fabs (v))));
	return floor (v * scale + 0.5) / scale;
}

JsonObject *
editor_power_part_to_json (const EditorPowerPart *part)
{
	JsonObject *o = json_object_new ();

	json_object_set_string_member (o, "name", part->name);
	json_object_set_string_member (o, "kind", sp_nick (LRG_TYPE_WIRING_KIND, (gint) part->is.kind));
	if (*part->guid != '\0')
		json_object_set_string_member (o, "node", part->guid);
	if (part->from != NULL && *part->from != '\0')
		json_object_set_string_member (o, "from", part->from);
	if (part->to != NULL && *part->to != '\0')
		json_object_set_string_member (o, "to", part->to);
	if (part->control != NULL && *part->control != '\0')
		json_object_set_string_member (o, "control", part->control);
	json_object_set_double_member (o, "volts", rounded (part->now.volts));
	json_object_set_double_member (o, "amps", rounded (part->now.amps));
	json_object_set_double_member (o, "watts", rounded (part->now.watts));
	json_object_set_boolean_member (o, "closed", part->now.closed);
	if (part->most > 0.0)
		json_object_set_double_member (o, "bears_amps", rounded (part->most));
	if (part->now.kelvin > 0.0)
		json_object_set_double_member (o, "kelvin", rounded (part->now.kelvin));
	if (part->now.astray > 0.0)
		json_object_set_double_member (o, "astray", rounded (part->now.astray));
	if (part->is.kind == LRG_WIRING_KIND_BATTERY)
		json_object_set_double_member (o, "level", rounded (part->now.level));
	if (part->now.broken)
		json_object_set_boolean_member (o, "broken", TRUE);
	if (part->now.harm != 0)
		json_object_set_string_member (o, "harm", part->now.harm & LRG_WIRING_HARM_BURNT ? "burnt" :
		                                          part->now.harm & LRG_WIRING_HARM_SHORT ? "short" : "cut");
	return o;
}

/* power.info {seconds?} */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	static const gchar *const   weights[] = { "info", "warning", "error" };
	g_autoptr(EditorPowerLook)  look = NULL;
	g_autoptr(GError)           local = NULL;
	gdouble                     seconds = 1.0;
	JsonObject                 *o;
	JsonArray                  *a;
	guint                       i;

	if (!sp_num (params, "seconds", 0.0, 60.0, &seconds, error))
		return NULL;
	look = editor_power_look (lrg_editor_server_get_editor (server), lrg_editor_server_get_project_dir (server), seconds, &local);
	if (look == NULL)
		return sp_fail (error, local);
	o = json_object_new ();
	json_object_set_boolean_member (o, "has_electric", look->has_electric);
	json_object_set_boolean_member (o, "has_machine", look->has_machine);
	json_object_set_double_member (o, "seconds", look->seconds);
	json_object_set_double_member (o, "taken_watts", rounded (look->taken));
	json_object_set_double_member (o, "lost_watts", rounded (look->lost));
	a = json_array_new ();
	for (i = 0; i < look->parts->len; i++)
		json_array_add_object_element (a, editor_power_part_to_json (&g_array_index (look->parts, EditorPowerPart, i)));
	json_object_set_array_member (o, "parts", a);
	a = json_array_new ();
	for (i = 0; i < look->blocks->len; i++)
	{
		const EditorPowerBlock *block = &g_array_index (look->blocks, EditorPowerBlock, i);
		JsonObject             *r = json_object_new ();

		json_object_set_string_member (r, "name", block->name);
		json_object_set_string_member (r, "kind", block->kind);
		if (*block->guid != '\0')
			json_object_set_string_member (r, "node", block->guid);
		json_object_set_double_member (r, "value", rounded (block->value));
		json_object_set_boolean_member (r, "on", block->value >= 0.5);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "logic", a);
	a = json_array_new ();
	for (i = 0; i < look->shafts->len; i++)
	{
		const EditorPowerShaft *shaft = &g_array_index (look->shafts, EditorPowerShaft, i);
		JsonObject             *r = json_object_new ();

		json_object_set_string_member (r, "name", shaft->name);
		json_object_set_string_member (r, "kind", shaft->kind);
		json_object_set_string_member (r, "node", shaft->guid);
		json_object_set_double_member (r, "rpm", rounded (shaft->now.speed * 30.0 / G_PI));
		json_object_set_double_member (r, "torque", rounded (shaft->now.torque));
		json_object_set_double_member (r, "watts", rounded (shaft->now.watts));
		json_object_set_boolean_member (r, "slips", shaft->now.slips);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "machines", a);
	a = json_array_new ();
	for (i = 0; i < look->findings->len; i++)
	{
		const EditorPowerFinding *finding = &g_array_index (look->findings, EditorPowerFinding, i);
		JsonObject               *r = json_object_new ();

		json_object_set_string_member (r, "severity", weights[finding->weight]);
		json_object_set_string_member (r, "kind", finding->kind);
		json_object_set_string_member (r, "text", finding->text);
		if (*finding->guid != '\0')
			json_object_set_string_member (r, "node", finding->guid);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "findings", a);
	return sp_node (o);
}

/* power.items */
static JsonNode *
m_items (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	JsonObject            *o = json_object_new ();
	JsonArray             *a = json_array_new ();
	guint                  n;
	guint                  i;
	const EditorPowerItem *items = editor_power_items (&n);

	for (i = 0; i < n; i++)
	{
		JsonObject *r;

		if (items[i].id == NULL)
			continue;
		r = json_object_new ();
		json_object_set_string_member (r, "kind", items[i].id);
		json_object_set_string_member (r, "label", items[i].label);
		json_object_set_string_member (r, "what", items[i].tooltip);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "items", a);
	return sp_node (o);
}

static LrgNode *
named_node (LrgEditorServer  *server,
            JsonObject       *params,
            const gchar      *key,
            gboolean          required,
            GError          **error)
{
	const gchar *ref;
	LrgNode     *node;

	if (!sp_str (params, key, required, &ref, error) || ref == NULL)
		return NULL;
	node = lrg_editor_find_node (lrg_editor_server_get_editor (server), ref);
	if (node == NULL)
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
	return node;
}

static JsonNode *
say_node (LrgEditorServer *server,
          LrgNode         *node)
{
	JsonObject *o = json_object_new ();

	lrg_editor_select (lrg_editor_server_get_editor (server), node, FALSE);
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	return sp_node (o);
}

/* power.create {kind, location?, parent?} */
static JsonNode *
m_create (LrgEditorServer  *server,
          JsonObject       *params,
          gpointer          user_data,
          GError          **error)
{
	LrgEditor   *editor = lrg_editor_server_get_editor (server);
	const gchar *kind;
	LrgNode     *parent;
	LrgNode     *node;
	gboolean     placed = FALSE;
	gfloat       at[3] = { 0.0f, 0.0f, 0.0f };

	if (!sp_str (params, "kind", TRUE, &kind, error) || !sp_vec (params, "location", 3, at, &placed, error))
		return NULL;
	parent = named_node (server, params, "parent", FALSE, error);
	if (parent == NULL && sp_has (params, "parent"))
		return NULL;
	lrg_editor_begin_group (editor, "Add to the Electricity");
	node = editor_power_create (editor, kind, at, parent);
	/* a place that was named is meant exactly */
	if (node != NULL && placed)
		lrg_node_set_location_xyz (node, at[0], at[1], at[2]);
	lrg_editor_end_group (editor);
	if (node == NULL)
	{
		sp_bad (error, "kind", "one of power.items");
		return NULL;
	}
	return say_node (server, node);
}

/* power.connect {from, to, area?, cores?, via?: [[x, y, z], ...], name?} */
static JsonNode *
m_connect (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	EditorPowerCable   cable = { 2.5, 3, NULL, NULL, 0 };
	g_autoptr(GArray)  via = g_array_new (FALSE, FALSE, sizeof (gfloat));
	g_autoptr(GError)  local = NULL;
	LrgNode           *from = named_node (server, params, "from", TRUE, error);
	LrgNode           *to = from != NULL ? named_node (server, params, "to", TRUE, error) : NULL;
	LrgNode           *node;
	guint              i;
	guint              k;

	if (to == NULL || !sp_num (params, "area", 0.01, 10000.0, &cable.area, error) || !sp_int (params, "cores", 1, 3, &cable.cores, error)
	    || !sp_str (params, "name", FALSE, &cable.name, error))
		return NULL;
	if (sp_has (params, "via"))
	{
		JsonNode  *list = json_object_get_member (params, "via");
		JsonArray *a = JSON_NODE_HOLDS_ARRAY (list) ? json_node_get_array (list) : NULL;

		for (i = 0; a != NULL && i < json_array_get_length (a); i++)
		{
			JsonNode *e = json_array_get_element (a, i);

			if (!JSON_NODE_HOLDS_ARRAY (e) || json_array_get_length (json_node_get_array (e)) != 3)
				a = NULL;
			for (k = 0; a != NULL && k < 3; k++)
			{
				JsonNode *v = json_array_get_element (json_node_get_array (e), k);
				gfloat    f;

				if (!JSON_NODE_HOLDS_VALUE (v) || (json_node_get_value_type (v) != G_TYPE_INT64 && json_node_get_value_type (v) != G_TYPE_DOUBLE)
				    || !(fabs (json_node_get_double (v)) < 1e9))
				{
					a = NULL;
					break;
				}
				f = (gfloat) json_node_get_double (v);
				g_array_append_val (via, f);
			}
		}
		if (a == NULL || json_array_get_length (a) > 256)
		{
			sp_bad (error, "via", "up to 256 points, each [x, y, z]");
			return NULL;
		}
	}
	cable.via = (const gfloat *) via->data;
	cable.n_via = via->len / 3u;
	node = editor_power_connect (lrg_editor_server_get_editor (server), from, to, &cable, &local);
	return node != NULL ? say_node (server, node) : sp_fail (error, local);
}

/* power.cable {amps, length, volts?, loss?, cooling?}: the usual size for a load */
static JsonNode *
m_cable (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	gdouble     amps = 0.0;
	gdouble     length = 0.0;
	gdouble     volts = 230.0;
	gdouble     loss = 0.05;
	gdouble     cooling = 1.0;
	gdouble     bears;
	gdouble     loses;
	gdouble     area;
	JsonObject *o;

	if (!sp_has (params, "amps") || !sp_has (params, "length"))
	{
		sp_bad (error, sp_has (params, "amps") ? "length" : "amps", "given");
		return NULL;
	}
	if (!sp_num (params, "amps", 0.001, 100000.0, &amps, error) || !sp_num (params, "length", 0.0, 100000.0, &length, error)
	    || !sp_num (params, "volts", 0.1, 1e6, &volts, error) || !sp_num (params, "loss", 0.001, 1.0, &loss, error)
	    || !sp_num (params, "cooling", 0.01, 100.0, &cooling, error))
		return NULL;
	area = editor_power_choose_cable (amps, volts, length, loss, cooling, &bears, &loses);
	if (area == 0.0)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
		                     "No usual cable up to 300 mm² does: take more volts, or several");
		return NULL;
	}
	o = json_object_new ();
	json_object_set_double_member (o, "area", area);
	json_object_set_double_member (o, "bears_amps", rounded (bears));
	json_object_set_double_member (o, "loses_volts", rounded (loses));
	return sp_node (o);
}

/* power.presets {type?}; air.preset gives one to a node, whatever it belongs to */
static JsonNode *
m_presets (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	static const gchar *const types[] = { "power-source3d", "battery3d", "breaker3d", "transformer3d", "appliance3d", "wire3d", "sensor3d",
		                                  "control3d", "motor3d", "generator3d", "shaft3d", "gearbox3d", "shock3d" };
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
		const EditorAirPreset *presets = editor_power_presets (types[t], &n);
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
editor_server_register_power (LrgEditorServer *self)
{
	static const struct { const gchar *name; LrgEditorServerMethod func; } table[] = {
		{ "power.info", m_info }, { "power.items", m_items }, { "power.create", m_create }, { "power.connect", m_connect },
		{ "power.cable", m_cable }, { "power.presets", m_presets }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		lrg_editor_server_register_method (self, table[i].name, table[i].func, NULL, NULL);
}
