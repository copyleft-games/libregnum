/* lrg-editor-foot.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-air-private.h"
#include "lrg-editor-foot-private.h"
#include "lrg-editor-selection.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "../level/lrg-level.h"

#define WALKER_TYPE "walker3d"
#define G           (9.80665)

LrgComponentDesc *
editor_foot_desc (LrgNode *node,
                  guint   *out_index)
{
	LrgComponentDesc *desc = lrg_node_find_component (node, WALKER_TYPE);

	if (desc != NULL && out_index != NULL)
		(void) g_ptr_array_find (lrg_node_get_components (node), desc, out_index);
	return desc;
}

LrgNode *
editor_foot_of (LrgNode *node)
{
	while (node != NULL && editor_foot_desc (node, NULL) == NULL)
		node = lrg_node_get_parent (node);
	return node;
}

static gboolean
collect (LrgNode  *node,
         gpointer  user_data)
{
	if (editor_foot_desc (node, NULL) != NULL)
		g_ptr_array_add (user_data, node);
	return TRUE;
}

GPtrArray *
editor_foot_in_level (LrgEditor *editor)
{
	GPtrArray *all = g_ptr_array_new ();
	LrgLevel  *level = lrg_editor_get_level (editor);

	if (level != NULL && lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), collect, all);
	return all;
}

LrgFootwear *
editor_foot_load (const gchar  *project_dir,
                  const gchar  *text,
                  GError      **error)
{
	LrgFootwearSpec   spec;
	GEnumClass       *kinds = g_type_class_ref (LRG_TYPE_FOOTWEAR_KIND);
	const GEnumValue *kind = text != NULL && *text != '\0' ? g_enum_get_value_by_nick (kinds, text) : g_enum_get_value (kinds, LRG_FOOTWEAR_KIND_BARE);
	g_autofree gchar *path = NULL;

	g_type_class_unref (kinds);
	if (kind != NULL)
	{
		lrg_footwear_spec_init (&spec, (LrgFootwearKind) kind->value);
		return lrg_footwear_new (&spec, error);
	}
	/* a name lies in the folder footwear of the project */
	if (strpbrk (text, "./\\") == NULL)
	{
		g_autofree gchar *file = g_strconcat (text, ".footwear.yaml", NULL);

		path = g_build_filename (project_dir != NULL ? project_dir : ".", "footwear", file, NULL);
	}
	else
		path = g_path_is_absolute (text) || project_dir == NULL ? g_strdup (text) : g_build_filename (project_dir, text, NULL);
	return lrg_footwear_new_from_file (path, error);
}

gboolean
editor_foot_put_on (LrgEditor    *editor,
                    LrgNode      *node,
                    const gchar  *footwear,
                    GError      **error)
{
	guint index = 0;

	if (node == NULL || lrg_node_get_parent (node) == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Select somebody first: a node with a person3d, or any other that walks");
		return FALSE;
	}
	if (editor_foot_desc (node, &index) == NULL)
	{
		g_autoptr(LrgComponentDesc) desc = lrg_component_desc_new (WALKER_TYPE);

		lrg_component_desc_set_string (desc, "footwear", footwear);
		lrg_editor_add_component (editor, node, desc);
		return TRUE;
	}
	{
		g_auto(GValue) value = G_VALUE_INIT;

		g_value_init (&value, G_TYPE_STRING);
		g_value_set_string (&value, footwear);
		(void) lrg_editor_set_component_value (editor, node, index, "footwear", &value, FALSE);
	}
	return TRUE;
}

/* ==========================================================================
 * What a sole does
 * ========================================================================== */

GArray *
editor_foot_table (LrgFootwear *shoe,
                   gdouble      mass)
{
	/* soft ones by their soil, hard ones by the friction of rubber, wet or not */
	static const struct { const gchar *name; gint soil; gdouble friction; gdouble water; gboolean ice; LrgFootstepGround sounds; } rows[] = {
		{ "Asphalt", -1, 0.90, 0.0, FALSE, LRG_FOOTSTEP_GROUND_STONE },
		{ "Wet asphalt", -1, 0.90, 1e-3, FALSE, LRG_FOOTSTEP_GROUND_STONE },
		{ "Ice", -1, 0.08, 0.0, TRUE, LRG_FOOTSTEP_GROUND_ICE },
		{ "Gravel", LRG_GROUND_SOIL_GRAVEL, 0.0, 0.0, FALSE, LRG_FOOTSTEP_GROUND_GRAVEL },
		{ "Sand", LRG_GROUND_SOIL_SAND, 0.0, 0.0, FALSE, LRG_FOOTSTEP_GROUND_SAND },
		{ "Loam", LRG_GROUND_SOIL_LOAM, 0.0, 0.0, FALSE, LRG_FOOTSTEP_GROUND_SOIL },
		{ "Mud", LRG_GROUND_SOIL_MUD, 0.0, 0.0, FALSE, LRG_FOOTSTEP_GROUND_MUD },
		{ "Snow", LRG_GROUND_SOIL_SNOW, 0.0, 0.0, FALSE, LRG_FOOTSTEP_GROUND_SNOW }
	};
	GArray         *out = g_array_new (FALSE, TRUE, sizeof (EditorFootLine));
	const gdouble   weight = mass * G;
	LrgFootwearSpec spec;
	guint           i, k;

	lrg_footwear_get_spec (shoe, &spec);
	for (i = 0; i < G_N_ELEMENTS (rows); i++)
	{
		EditorFootLine line = { rows[i].name, NAN, 0.0, 0.0, 0.0, 0.0 };
		LrgFootstep    step;

		if (rows[i].soil >= 0)
		{
			LrgGroundSoil soil;

			lrg_ground_soil_init (&soil, (LrgGroundSoilKind) rows[i].soil);
			line.sinks = lrg_footwear_sink (shoe, NULL, &soil, weight);
			line.holds = lrg_footwear_get_hold (shoe, NULL, &soil, weight, 0.05) / weight;
		}
		else
			line.holds = lrg_footwear_get_friction (shoe, rows[i].friction * (1.0 - 0.4 * lrg_footwear_get_film (shoe, NULL, rows[i].water)), rows[i].ice);
		for (k = 0; k < 2u; k++)
		{
			g_autofree gfloat *samples = NULL;
			guint              n;

			lrg_footstep_init (&step, rows[i].sounds);
			step.weight = weight;
			step.hardness = spec.hardness;
			step.shoe = spec.mass;
			step.water = rows[i].water;
			step.sunk = isfinite (line.sinks) ? line.sinks : 0.0;
			step.care = k;
			step.speed = k == 0 ? 1.3 : 0.5;
			step.seconds = k == 0 ? 0.61 : 0.9;
			/* half the rate is enough to weigh it */
			samples = lrg_footstep_synthesize (&step, 24000, &n);
			if (k == 0)
				line.walk = lrg_footstep_get_level (samples, n, 24000);
			else
				line.sneak = lrg_footstep_get_level (samples, n, 24000);
		}
		line.power = lrg_effort_get_power (mass, 0.0, 2.0 * spec.mass, 1.3, 0.0, lrg_effort_get_terrain (rows[i].sounds, step.sunk));
		g_array_append_val (out, line);
	}
	return out;
}

/* ==========================================================================
 * What will not work
 * ========================================================================== */

static void
clear_finding (gpointer data)
{
	g_free (((EditorVehicleFinding *) data)->text);
}

static gint
worst_first (gconstpointer a,
             gconstpointer b)
{
	return (gint) ((const EditorVehicleFinding *) b)->weight - (gint) ((const EditorVehicleFinding *) a)->weight;
}

static void
check_one (GArray      *out,
           const gchar *project_dir,
           LrgNode     *node)
{
	LrgComponentDesc      *desc = editor_foot_desc (node, NULL);
	const gchar           *name = lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "It";
	g_autoptr(GError)      error = NULL;
	g_autoptr(LrgFootwear) shoe = editor_foot_load (project_dir, editor_air_word (desc, "footwear", ""), &error);
	const gdouble          mass = editor_air_number (desc, "mass");
	const gdouble          load = editor_air_number (desc, "load");

	if (shoe == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "footwear", node, "The footwear of %s cannot be read, so it goes barefoot: %s", name, error->message);
	if (load >= mass)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "load", node, "%s carries %.0f kg and weighs %.0f with them: nothing is left for the body", name, load, mass);
	else if (load > 0.8 * (mass - load))
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "load", node, "%s carries %.0f kg and weighs %.0f without: that is hardly possible", name, load, mass - load);
	if (lrg_node_find_component (node, "person3d") == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_INFO, "nobody", node, "%s has no person3d: feet are worked out, heard and leave prints, and no legs are seen", name);
	else if (lrg_node_find_component (node, "living3d") == NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_INFO, "no-fall", node, "%s has no living3d: who slips too far only sends \"fell\"", name);
	if (lrg_node_find_component (node, "gait3d") != NULL)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "four-legs", node, "%s has a gait3d, which walks on four legs: take one of them away", name);
}

GArray *
editor_foot_check (LrgEditor   *editor,
                   const gchar *project_dir,
                   LrgNode     *node)
{
	GArray *out = g_array_new (FALSE, TRUE, sizeof (EditorVehicleFinding));

	g_array_set_clear_func (out, clear_finding);
	if (node != NULL)
		check_one (out, project_dir, node);
	else
	{
		g_autoptr(GPtrArray) all = editor_foot_in_level (editor);
		guint                i;

		for (i = 0; i < all->len; i++)
			check_one (out, project_dir, g_ptr_array_index (all, i));
	}
	g_array_sort (out, worst_first);
	return out;
}

/* ==========================================================================
 * foot.*
 * ========================================================================== */

LrgNode *
editor_foot_named (LrgEditor   *editor,
                   JsonObject  *params,
                   GError     **error)
{
	g_autoptr(GPtrArray) all = NULL;
	const gchar         *ref;
	LrgNode             *node;

	if (!sp_str (params, "node", FALSE, &ref, error))
		return NULL;
	if (ref != NULL)
	{
		node = lrg_editor_find_node (editor, ref);
		if (node == NULL)
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
		return node;
	}
	node = editor_foot_of (lrg_editor_selection_get_primary (lrg_editor_get_selection (editor)));
	if (node != NULL)
		return node;
	all = editor_foot_in_level (editor);
	if (all->len == 1)
		return g_ptr_array_index (all, 0);
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	             all->len == 0 ? "Nobody in this level has a walker3d" : "Who? Name the node: there are %u who walk", all->len);
	return NULL;
}

static void
set_number (JsonObject  *o,
            const gchar *key,
            gdouble      v)
{
	/* a tenth of a thousandth is plenty, and JSON has no numbers that are none */
	if (isfinite (v))
		json_object_set_double_member (o, key, round (v * 1e4) / 1e4);
}

/* foot.list: who walks, and the footwear that the engine knows */
static JsonNode *
m_list (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	g_autoptr(GPtrArray) all = editor_foot_in_level (lrg_editor_server_get_editor (server));
	GEnumClass          *kinds = g_type_class_ref (LRG_TYPE_FOOTWEAR_KIND);
	JsonObject          *o = json_object_new ();
	JsonArray           *a = json_array_new ();
	guint                i;

	(void) params;
	(void) user_data;
	(void) error;
	for (i = 0; i < all->len; i++)
	{
		LrgNode    *node = g_ptr_array_index (all, i);
		JsonObject *r = json_object_new ();

		json_object_set_string_member (r, "node", lrg_node_get_guid (node));
		json_object_set_string_member (r, "name", lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "");
		json_object_set_string_member (r, "footwear", editor_air_word (editor_foot_desc (node, NULL), "footwear", "bare"));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "in_level", a);
	a = json_array_new ();
	for (i = 0; i < kinds->n_values; i++)
		json_array_add_string_element (a, kinds->values[i].value_nick);
	json_object_set_array_member (o, "footwear", a);
	g_type_class_unref (kinds);
	return sp_node (o);
}

/* foot.info {node? | footwear?}: a sole, and what it does on each ground */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor             *editor = lrg_editor_server_get_editor (server);
	g_autoptr(LrgFootwear) shoe = NULL;
	g_autoptr(GArray)      lines = NULL;
	const gchar           *text;
	gdouble                mass = 80.0;
	LrgFootwearSpec        spec;
	JsonObject            *o;
	JsonArray             *a;
	guint                  i;

	(void) user_data;
	if (!sp_str (params, "footwear", FALSE, &text, error))
		return NULL;
	if (text == NULL)
	{
		LrgNode *node = editor_foot_named (editor, params, error);

		if (node == NULL)
			return NULL;
		if (editor_foot_desc (node, NULL) == NULL)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "'%s' has no walker3d: foot.wear gives it one", lrg_node_get_name (node));
			return NULL;
		}
		text = editor_air_word (editor_foot_desc (node, NULL), "footwear", "");
		mass = editor_air_number (editor_foot_desc (node, NULL), "mass");
	}
	shoe = editor_foot_load (lrg_editor_server_get_project_dir (server), text, error);
	if (shoe == NULL)
		return NULL;
	lrg_footwear_get_spec (shoe, &spec);
	o = json_object_new ();
	json_object_set_string_member (o, "footwear", *text != '\0' ? text : "bare");
	set_number (o, "mass", mass);
	set_number (o, "length", spec.length);
	set_number (o, "width", spec.width);
	set_number (o, "tread_depth", spec.depth);
	set_number (o, "hardness", spec.hardness);
	set_number (o, "shoe_mass", spec.mass);
	set_number (o, "touches_cm2", 1e4 * lrg_footwear_get_area (shoe, NULL, 0.0));
	lines = editor_foot_table (shoe, mass);
	a = json_array_new ();
	for (i = 0; i < lines->len; i++)
	{
		const EditorFootLine *line = &g_array_index (lines, EditorFootLine, i);
		JsonObject           *r = json_object_new ();

		json_object_set_string_member (r, "ground", line->ground);
		set_number (r, "sinks_mm", 1e3 * line->sinks);
		set_number (r, "holds", line->holds);
		set_number (r, "walk_db", line->walk);
		set_number (r, "sneak_db", line->sneak);
		set_number (r, "walk_watts", line->power);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "grounds", a);
	return sp_node (o);
}

/* foot.wear {node?, footwear}: gives feet to who has none */
static JsonNode *
m_wear (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor             *editor = lrg_editor_server_get_editor (server);
	g_autoptr(LrgFootwear) shoe = NULL;
	LrgNode               *node;
	const gchar           *text;
	JsonObject            *o;

	(void) user_data;
	if (!sp_str (params, "footwear", TRUE, &text, error))
		return NULL;
	node = editor_foot_named (editor, params, error);
	if (node == NULL)
		return NULL;
	/* nothing is written that could not be worn */
	shoe = editor_foot_load (lrg_editor_server_get_project_dir (server), text, error);
	if (shoe == NULL || !editor_foot_put_on (editor, node, text, error))
		return NULL;
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "footwear", text);
	return sp_node (o);
}

/* foot.problems {node?} */
static JsonNode *
m_problems (LrgEditorServer  *server,
            JsonObject       *params,
            gpointer          user_data,
            GError          **error)
{
	static const gchar *const weights[] = { "info", "warning", "error" };
	LrgEditor         *editor = lrg_editor_server_get_editor (server);
	LrgNode           *node = NULL;
	g_autoptr(GArray)  findings = NULL;
	JsonObject        *o;
	JsonArray         *a;
	guint              i;

	(void) user_data;
	if (sp_has (params, "node"))
	{
		node = editor_foot_of (editor_foot_named (editor, params, error));
		if (node == NULL)
		{
			if (error != NULL && *error == NULL)
				g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "It has no walker3d: foot.wear gives it one");
			return NULL;
		}
	}
	findings = editor_foot_check (editor, lrg_editor_server_get_project_dir (server), node);
	a = json_array_new ();
	for (i = 0; i < findings->len; i++)
	{
		const EditorVehicleFinding *finding = &g_array_index (findings, EditorVehicleFinding, i);
		JsonObject                 *r = json_object_new ();

		json_object_set_string_member (r, "severity", weights[finding->weight]);
		json_object_set_string_member (r, "kind", finding->kind);
		json_object_set_string_member (r, "text", finding->text);
		json_object_set_string_member (r, "node", finding->guid);
		json_array_add_object_element (a, r);
	}
	o = json_object_new ();
	json_object_set_array_member (o, "findings", a);
	return sp_node (o);
}

void
editor_server_register_foot (LrgEditorServer *self)
{
	lrg_editor_server_register_method (self, "foot.list", m_list, NULL, NULL);
	lrg_editor_server_register_method (self, "foot.info", m_info, NULL, NULL);
	lrg_editor_server_register_method (self, "foot.wear", m_wear, NULL, NULL);
	lrg_editor_server_register_method (self, "foot.problems", m_problems, NULL, NULL);
}
