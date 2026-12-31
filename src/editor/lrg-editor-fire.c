/* lrg-editor-fire.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-air-private.h"
#include "lrg-editor-bench-private.h"
#include "lrg-editor-fire-private.h"
#include "lrg-editor-selection.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "../level/lrg-level.h"
#include "../substance/lrg-substance-library.h"

#define FIRE_TYPE  "flame3d"
#define MOST_FUELS (6u)          /* boxes of burning gas that a level has at most */
#define LEAST_M2   (0.1e6)       /* W that a m2 of fire gives, from embers to a jet */
#define MOST_M2    (3.0e6)

const gdouble editor_fire_fluxes[EDITOR_FIRE_FLUXES] = { 10e3, 20e3, 35e3, 50e3, 75e3 };
const gdouble editor_fire_distances[EDITOR_FIRE_FLUXES] = { 0.5, 1.0, 2.0, 4.0, 8.0 };

/* Watts and sizes are those of docs/guides/fire-and-smoke.org; growth by NFPA 204; masses are
 * what such things weigh, without what does not burn (guesses, as are the materials). */
static const EditorFirePreset presets[] = {
	{ "candle", "Candle", "material=wax;watts=80;radius=0.005;length=0;lit=true;catches=false;growth=0;mass=0.05" },
	{ "torch", "Torch", "material=pine;watts=4000;radius=0.04;length=0;lit=true;catches=false;growth=0;mass=0.3" },
	{ "log", "Log", "material=oak;watts=15000;radius=0.06;length=0.4;lit=true;catches=true;growth=60;mass=3" },
	{ "dustbin", "Dustbin", "material=paper;watts=150000;radius=0.25;length=0;lit=false;catches=true;growth=75;mass=4" },
	{ "armchair", "Armchair", "material=soft-foam;watts=700000;radius=0.4;length=0;lit=false;catches=true;growth=80;mass=13" },
	{ "sofa", "Sofa", "material=soft-foam;watts=1700000;radius=0.6;length=0;lit=false;catches=true;growth=100;mass=26" },
	{ "car", "Car", "material=polypropylene;watts=5000000;radius=1.2;length=0;lit=false;catches=true;growth=300;mass=150" }
};

const EditorFirePreset *
editor_fire_presets (guint *out_n)
{
	*out_n = G_N_ELEMENTS (presets);
	return presets;
}

/* ==========================================================================
 * In the level
 * ========================================================================== */

typedef struct
{
	const gchar *type;
	GPtrArray   *all;
} Collect;

static gboolean
collect (LrgNode  *node,
         gpointer  user_data)
{
	Collect *what = user_data;

	if (lrg_node_find_component (node, what->type) != NULL)
		g_ptr_array_add (what->all, node);
	return TRUE;
}

GPtrArray *
editor_fire_in_level (LrgEditor   *editor,
                      const gchar *type)
{
	Collect   what = { type, g_ptr_array_new () };
	LrgLevel *level = lrg_editor_get_level (editor);

	if (level != NULL && lrg_level_get_root (level) != NULL)
		lrg_node_foreach (lrg_level_get_root (level), collect, &what);
	return what.all;
}

LrgComponentDesc *
editor_fire_desc (LrgNode *node)
{
	return node != NULL ? lrg_node_find_component (node, FIRE_TYPE) : NULL;
}

LrgNode *
editor_fire_of (LrgNode *node)
{
	g_autoptr(GPtrArray) below = g_ptr_array_new ();
	Collect              what = { FIRE_TYPE, below };

	/* all of the level is not a thing that burns */
	if (node == NULL || lrg_node_get_parent (node) == NULL)
		return NULL;
	lrg_node_foreach (node, collect, &what);
	if (below->len > 0)
		return g_ptr_array_index (below, 0);
	while (node != NULL && editor_fire_desc (node) == NULL)
		node = lrg_node_get_parent (node);
	return node;
}

gboolean
editor_fire_is_on (LrgComponentDesc *desc,
                   const gchar      *property)
{
	const GValue  *value = desc != NULL ? lrg_component_desc_get_value (desc, property) : NULL;
	g_auto(GValue) on = G_VALUE_INIT;

	g_value_init (&on, G_TYPE_BOOLEAN);
	if (value != NULL && G_VALUE_HOLDS_STRING (value))
		return g_strcmp0 (g_value_get_string (value), "true") == 0 || g_strcmp0 (g_value_get_string (value), "on") == 0;
	if (value != NULL && g_value_transform (value, &on))
		return g_value_get_boolean (&on);
	/* what burns does so unless it is told not to; all else is off */
	return strcmp (property, "lit") == 0;
}

void
editor_fire_read (LrgComponentDesc *desc,
                  EditorFireThing  *out)
{
	GEnumClass *kinds = g_type_class_ref (LRG_TYPE_FLAME_KIND);
	GEnumValue *kind = g_enum_get_value_by_nick (kinds, editor_air_word (desc, "kind", "wood"));

	out->material = editor_air_word (desc, "material", "");
	out->kind = kind != NULL ? (LrgFlameKind) kind->value : LRG_FLAME_KIND_WOOD;
	g_type_class_unref (kinds);
	out->watts = editor_air_number (desc, "watts");
	out->moisture = editor_air_number (desc, "moisture");
	out->radius = editor_air_number (desc, "radius");
	out->length = editor_air_number (desc, "length");
	out->growth = editor_air_number (desc, "growth");
	out->mass = editor_air_number (desc, "mass");
}

gboolean
editor_fire_give (LrgEditor    *editor,
                  LrgNode      *node,
                  const gchar  *thing,
                  GError      **error)
{
	EditorAirPreset preset = { FIRE_TYPE, NULL, NULL };
	guint           i, index = 0;

	if (node == NULL || lrg_node_get_parent (node) == NULL)
	{
		g_set_error_literal (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "Select a node first: the one that shall burn");
		return FALSE;
	}
	for (i = 0; i < G_N_ELEMENTS (presets) && preset.name == NULL; i++)
		if (g_strcmp0 (presets[i].name, thing) == 0)
		{
			preset.name = presets[i].name;
			preset.values = presets[i].values;
		}
	if (preset.name == NULL)
	{
		GString *all = g_string_new (NULL);

		for (i = 0; i < G_N_ELEMENTS (presets); i++)
			g_string_append_printf (all, "%s%s", i == 0 ? "" : i + 1u == G_N_ELEMENTS (presets) ? " or " : ", ", presets[i].name);
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "'thing' must be %s, not '%s'", all->str, thing);
		g_string_free (all, TRUE);
		return FALSE;
	}
	lrg_editor_begin_group (editor, "Make It a Fire");
	if (editor_fire_desc (node) == NULL)
	{
		g_autoptr(LrgComponentDesc) desc = lrg_component_desc_new (FIRE_TYPE);

		lrg_editor_add_component (editor, node, desc);
	}
	(void) g_ptr_array_find (lrg_node_get_components (node), editor_fire_desc (node), &index);
	(void) editor_air_apply_preset (editor, node, index, &preset);
	lrg_editor_end_group (editor);
	return TRUE;
}

/* ==========================================================================
 * On paper
 * ========================================================================== */

/* The material, NULL with @error when there is none or it does not burn */
static LrgSubstance *
find_fuel (const gchar  *material,
           GError      **error)
{
	g_autoptr(GError) local = NULL;
	LrgSubstance     *substance = lrg_substance_library_get (lrg_substance_library_get_default (), material, &local);
	LrgBurnSpec       spec;

	if (substance == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "there is no material '%s': %s", material, local != NULL ? local->message : "not found");
		return NULL;
	}
	if (!lrg_burn_spec_init (&spec, substance, 1.0, 0.0))
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "%s does not burn: it has no burning-heat", material);
		return NULL;
	}
	return substance;
}

/* s until nothing is left of it in fresh air */
static gdouble
how_long (const LrgBurnSpec *spec)
{
	LrgBurnState  state;
	const gdouble quick = spec->mass * spec->heat / MAX (spec->watts, 1e-3);
	const gdouble dt = MAX ((quick + spec->growth) / 4000.0, 1e-3);
	guint         i;

	if (!(spec->mass > 0.0) || !(spec->watts > 0.0))
		return INFINITY;
	lrg_burn_state_init (&state, !(spec->growth > 0.0));
	(void) lrg_burn_light (&state);
	for (i = 0; i < 200000u && state.phase != LRG_BURN_PHASE_OUT; i++)
		(void) lrg_burn_step (&state, spec, 0.0, 1.0, dt);
	return state.phase == LRG_BURN_PHASE_OUT ? dt * i : INFINITY;
}

gboolean
editor_fire_work_out (const EditorFireThing  *thing,
                      EditorFireFacts        *out,
                      GError                **error)
{
	LrgSubstance *substance = NULL;
	guint         i;

	memset (out, 0, sizeof *out);
	if (thing->material != NULL && *thing->material != '\0')
	{
		substance = find_fuel (thing->material, error);
		if (substance == NULL)
			return FALSE;
		(void) lrg_flame_fuel_init_from_substance (&out->fuel, substance, thing->moisture, NULL);
	}
	else
		lrg_flame_fuel_init (&out->fuel, thing->kind);
	/* as a flame3d does it: a kind catches fire like wood, and has its own heat */
	(void) lrg_burn_spec_init (&out->spec, substance, thing->watts, substance != NULL ? thing->moisture : 0.0);
	out->spec.heat = out->fuel.heat;
	out->spec.growth = thing->growth;
	out->spec.mass = thing->mass;
	out->area = G_PI * thing->radius * thing->radius + 2.0 * thing->radius * thing->length;
	out->height = MAX (0.235 * pow (1e-3 * MAX (thing->watts, 0.0), 0.4) - 1.02 * 2.0 * thing->radius, 0.0);
	for (i = 0; i < EDITOR_FIRE_FLUXES; i++)
	{
		out->ignition[i] = lrg_burn_spec_get_ignition_time (&out->spec, editor_fire_fluxes[i]);
		out->flux[i] = lrg_burn_get_flux (thing->watts, editor_fire_distances[i]);
	}
	out->lasts = how_long (&out->spec);
	return TRUE;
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

static const gchar *
name_of (LrgNode *node)
{
	return lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "It";
}

/* what is wrong with one fire by itself */
static void
check_one (GArray  *out,
           LrgNode *node)
{
	LrgComponentDesc *desc = editor_fire_desc (node);
	const gchar      *name = name_of (node);
	EditorFireThing   thing;
	gdouble           area, by_area;

	editor_fire_read (desc, &thing);
	if (*thing.material != '\0')
	{
		g_autoptr(GError) error = NULL;

		if (find_fuel (thing.material, &error) == NULL)
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "material", node, "%s burns as wood: %s", name, error->message);
	}
	if (!(thing.watts > 0.0))
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_ERROR, "watts", node, "%s gives no heat: say its watts", name);
	area = G_PI * thing.radius * thing.radius + 2.0 * thing.radius * thing.length;
	by_area = thing.watts / MAX (area, 1e-9);
	if (thing.watts > 0.0 && (by_area < LEAST_M2 || by_area > MOST_M2))
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "radius", node,
		                           "%s gives %.3g MW from each square metre: fires give 0.1 to 3. A radius of %.2g m would fit its watts%s", name, 1e-6 * by_area,
		                           /* as furniture burns; for a long one by its two sides */
		                           thing.length > 0.0 ? thing.watts / 1e6 / (2.0 * thing.length) : sqrt (thing.watts / 1e6 / G_PI), by_area > MOST_M2 ? "" : ", or more watts its size");
	if (editor_fire_is_on (desc, "catches"))
	{
		if (!(thing.mass > 0.0))
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "mass", node, "%s has no mass: once it burns it never ends", name);
		if (!(thing.growth > 0.0))
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "growth", node, "%s has a growth of 0: all of it burns at once when it catches fire", name);
	}
}

/* what is wrong with the air and the glass round them */
static void
check_level (GArray      *out,
             LrgEditor   *editor,
             const gchar *project_dir,
             GPtrArray   *fires)
{
	g_autoptr(GPtrArray)  air = editor_fire_in_level (editor, "air-flow3d");
	g_autoptr(GPtrArray)  whole = editor_fire_in_level (editor, "air3d");
	g_autoptr(GPtrArray)  panes = editor_fire_in_level (editor, "air-pane3d");
	g_autoptr(GHashTable) fuels = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
	LrgNode              *catches = NULL;
	gboolean              flows = air->len > 0;
	guint                 i;

	for (i = 0; i < fires->len; i++)
	{
		LrgNode          *node = g_ptr_array_index (fires, i);
		LrgComponentDesc *desc = editor_fire_desc (node);
		const gchar      *material = editor_air_word (desc, "material", "");

		if (catches == NULL && editor_fire_is_on (desc, "catches"))
			catches = node;
		g_hash_table_add (fuels, g_strdup_printf ("%s:%g:%s", *material != '\0' ? material : editor_air_word (desc, "kind", "wood"),
		                                          *material != '\0' ? editor_air_number (desc, "moisture") : 0.0, editor_air_word (desc, "salt", "")));
	}
	/* an air3d brings an air-flow3d of its own */
	for (i = 0; i < whole->len; i++)
		flows = flows || g_strcmp0 (editor_air_word (lrg_node_find_component (g_ptr_array_index (whole, i), "air3d"), "quality", "off"), "off") != 0;
	if (fires->len > 0 && !flows)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "no-air", NULL, "There is no air-flow3d: no wind bends the flames, and there are no rooms that fill with smoke or run out of air");
	if (catches != NULL && air->len > 0 && !editor_fire_is_on (lrg_node_find_component (g_ptr_array_index (air, 0), "air-flow3d"), "layers"))
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "layers", g_ptr_array_index (air, 0),
		                           "%s has layers off: smoke does not gather under a ceiling, and no room flashes over properly", name_of (g_ptr_array_index (air, 0)));
	if (catches != NULL)
	{
		const gchar *who = NULL;

		if (editor_bench_decide (editor, project_dir, air->len > 0 ? g_ptr_array_index (air, 0) : catches, LRG_FLAME_SYSTEM_FLAMES, &who) != LRG_SUBSTANCE_SWITCH_ON)
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "flames", NULL,
			                           "Things here catch fire, but the switch flames is off: write materials: {flames: on} into the level, or panes do not mind heat and no fire3d is lit");
	}
	if (g_hash_table_size (fuels) > MOST_FUELS)
		editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "fuels", NULL, "%u kinds of fuel: flames of six at most are seen at a time. Give things that burn alike the same material",
		                           g_hash_table_size (fuels));
	for (i = 0; i < panes->len; i++)
	{
		LrgNode *pane = g_ptr_array_index (panes, i);

		/* its body can be written in two ways */
		if (lrg_node_find_component (pane, "collider3d") == NULL && lrg_node_get_physics (pane) == NULL)
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_WARNING, "pane", pane, "The pane %s has no collider3d: flames and the heat of a fire go through it", name_of (pane));
	}
	for (i = 0; i < air->len; i++)
		if (g_strcmp0 (lrg_node_get_name (g_ptr_array_index (air, i)), "Air") == 0)
			editor_vehicle_find_fault (out, EDITOR_VEHICLE_INFO, "name", g_ptr_array_index (air, i),
			                           "The air-flow3d stands on a node called Air, which is taken away where a level is run without sound: call it Wind");
}

GArray *
editor_fire_check (LrgEditor   *editor,
                   const gchar *project_dir,
                   LrgNode     *node)
{
	GArray *out = g_array_new (FALSE, TRUE, sizeof (EditorVehicleFinding));

	g_array_set_clear_func (out, clear_finding);
	if (node != NULL)
		check_one (out, node);
	else
	{
		g_autoptr(GPtrArray) all = editor_fire_in_level (editor, FIRE_TYPE);
		guint                i;

		for (i = 0; i < all->len; i++)
			check_one (out, g_ptr_array_index (all, i));
		check_level (out, editor, project_dir, all);
	}
	g_array_sort (out, worst_first);
	return out;
}

/* ==========================================================================
 * fire.*
 * ========================================================================== */

/* the node that a method means: the one it names, the selected one, or the only fire */
static LrgNode *
named (LrgEditor   *editor,
       JsonObject  *params,
       const gchar *key,
       GError     **error)
{
	g_autoptr(GPtrArray) all = NULL;
	const gchar         *ref;
	LrgNode             *node;

	if (!sp_str (params, key, FALSE, &ref, error))
		return NULL;
	if (ref != NULL)
	{
		node = lrg_editor_find_node (editor, ref);
		if (node == NULL)
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
		return node;
	}
	node = lrg_editor_selection_get_primary (lrg_editor_get_selection (editor));
	if (node != NULL && lrg_node_get_parent (node) != NULL)
		return node;
	all = editor_fire_in_level (editor, FIRE_TYPE);
	if (all->len == 1)
		return g_ptr_array_index (all, 0);
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED,
	             all->len == 0 ? "Nothing in this level has a flame3d" : "Which? Name the node: there are %u fires", all->len);
	return NULL;
}

/* the same, and it has to burn */
static LrgNode *
named_fire (LrgEditor   *editor,
            JsonObject  *params,
            GError     **error)
{
	LrgNode *node = named (editor, params, "node", error);
	LrgNode *fire = editor_fire_of (node);

	if (node != NULL && fire == NULL)
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_FAILED, "'%s' has no flame3d: fire.give gives it one", name_of (node));
	return fire;
}

static void
set_number (JsonObject  *o,
            const gchar *key,
            gdouble      v)
{
	/* a millionth is plenty, and JSON has no numbers that are none */
	if (isfinite (v))
		json_object_set_double_member (o, key, round (v * 1e6) / 1e6);
}

/* fire.list: what burns or shimmers in the level, and what fire.give can make */
static JsonNode *
m_list (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	static const gchar *const types[] = { FIRE_TYPE, "fire3d", "shimmer3d" };
	JsonObject               *o = json_object_new ();
	JsonArray                *a = json_array_new ();
	guint                     i, k;

	(void) params;
	(void) user_data;
	(void) error;
	for (k = 0; k < G_N_ELEMENTS (types); k++)
	{
		g_autoptr(GPtrArray) all = editor_fire_in_level (lrg_editor_server_get_editor (server), types[k]);

		for (i = 0; i < all->len; i++)
		{
			LrgNode          *node = g_ptr_array_index (all, i);
			LrgComponentDesc *desc = lrg_node_find_component (node, types[k]);
			JsonObject       *r = json_object_new ();

			json_object_set_string_member (r, "node", lrg_node_get_guid (node));
			json_object_set_string_member (r, "name", lrg_node_get_name (node) != NULL ? lrg_node_get_name (node) : "");
			json_object_set_string_member (r, "type", types[k]);
			if (k == 0)
			{
				const gchar *material = editor_air_word (desc, "material", "");

				if (*material != '\0')
					json_object_set_string_member (r, "material", material);
				else
					json_object_set_string_member (r, "kind", editor_air_word (desc, "kind", "wood"));
				set_number (r, "watts", editor_air_number (desc, "watts"));
				json_object_set_boolean_member (r, "catches", editor_fire_is_on (desc, "catches"));
			}
			else if (k == 1)
				json_object_set_string_member (r, "kind", editor_air_word (desc, "flame-kind", "wood"));
			if (k < 2)
				json_object_set_boolean_member (r, "lit", editor_fire_is_on (desc, "lit"));
			json_array_add_object_element (a, r);
		}
	}
	json_object_set_array_member (o, "in_level", a);
	a = json_array_new ();
	for (i = 0; i < G_N_ELEMENTS (presets); i++)
		json_array_add_string_element (a, presets[i].name);
	json_object_set_array_member (o, "things", a);
	return sp_node (o);
}

/* fire.info {node? | material? or kind?, watts?, moisture?, radius?}: heat, flames, and what they do round them */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	EditorFireThing  thing = { "", LRG_FLAME_KIND_WOOD, 20000.0, 0.0, 0.1, 0.0, 0.0, 0.0 };
	EditorFireFacts  facts;
	const gchar     *material;
	gint             kind;
	LrgNode         *node = NULL;
	JsonObject      *o;
	JsonArray       *a;
	guint            i;

	(void) user_data;
	if (!sp_str (params, "material", FALSE, &material, error))
		return NULL;
	if (sp_has (params, "node") || (material == NULL && !sp_has (params, "kind")))
	{
		node = named_fire (lrg_editor_server_get_editor (server), params, error);
		if (node == NULL)
			return NULL;
		editor_fire_read (editor_fire_desc (node), &thing);
	}
	kind = (gint) thing.kind;
	if (!sp_enum (params, "kind", LRG_TYPE_FLAME_KIND, &kind, error) || !sp_num (params, "watts", 0.0, 1e10, &thing.watts, error) ||
	    !sp_num (params, "moisture", 0.0, 3.0, &thing.moisture, error) || !sp_num (params, "radius", 0.003, 50.0, &thing.radius, error) ||
	    !sp_num (params, "mass", 0.0, 1e9, &thing.mass, error))
		return NULL;
	thing.kind = (LrgFlameKind) kind;
	if (material != NULL || sp_has (params, "kind"))
		thing.material = material != NULL ? material : "";
	if (!editor_fire_work_out (&thing, &facts, error))
		return NULL;
	o = json_object_new ();
	if (node != NULL)
	{
		json_object_set_string_member (o, "node", lrg_node_get_guid (node));
		json_object_set_string_member (o, "name", name_of (node));
	}
	if (*thing.material != '\0')
		json_object_set_string_member (o, "material", thing.material);
	else
		json_object_set_string_member (o, "kind", sp_nick (LRG_TYPE_FLAME_KIND, kind));
	set_number (o, "watts", thing.watts);
	set_number (o, "radius", thing.radius);
	set_number (o, "moisture", thing.moisture);
	set_number (o, "heat_mj_kg", 1e-6 * facts.fuel.heat);
	set_number (o, "soot_share", facts.fuel.smoke);
	set_number (o, "burns_kg_min", 60.0 * thing.watts / facts.fuel.heat);
	set_number (o, "mw_m2", 1e-6 * thing.watts / MAX (facts.area, 1e-9));
	set_number (o, "flame_height", facts.height);
	set_number (o, "critical_kw_m2", 1e-3 * facts.spec.critical);
	a = json_array_new ();
	for (i = 0; i < EDITOR_FIRE_FLUXES; i++)
	{
		JsonObject *r = json_object_new ();

		set_number (r, "kw_m2", 1e-3 * editor_fire_fluxes[i]);
		set_number (r, "seconds", facts.ignition[i]);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "ignition", a);
	a = json_array_new ();
	for (i = 0; i < EDITOR_FIRE_FLUXES; i++)
	{
		JsonObject *r = json_object_new ();

		set_number (r, "distance", editor_fire_distances[i]);
		set_number (r, "kw_m2", 1e-3 * facts.flux[i]);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "shines", a);
	set_number (o, "mass", thing.mass);
	set_number (o, "lasts", facts.lasts);
	return sp_node (o);
}

/* fire.give {node?, thing} */
static JsonNode *
m_give (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	LrgEditor   *editor = lrg_editor_server_get_editor (server);
	LrgNode     *node;
	const gchar *thing;
	JsonObject  *o;

	(void) user_data;
	if (!sp_str (params, "thing", TRUE, &thing, error))
		return NULL;
	node = named (editor, params, "node", error);
	if (node == NULL || !editor_fire_give (editor, node, thing, error))
		return NULL;
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "thing", thing);
	return sp_node (o);
}

/* fire.run {light?, seconds?, every?}: a job */
static JsonNode *
m_run (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	LrgEditor        *editor = lrg_editor_server_get_editor (server);
	g_autoptr(GError) local = NULL;
	LrgEditorJob     *job;
	LrgNode          *light = NULL;
	gdouble           seconds = EDITOR_FIRE_SECONDS, every = EDITOR_FIRE_EVERY;

	(void) user_data;
	if (!sp_num (params, "seconds", 1.0, EDITOR_FIRE_MOST_SECONDS, &seconds, error) || !sp_num (params, "every", 1.0, 60.0, &every, error))
		return NULL;
	if (sp_has (params, "light"))
	{
		light = named (editor, params, "light", error);
		if (light == NULL)
			return NULL;
	}
	job = editor_fire_run (editor, lrg_editor_server_get_project_dir (server), light, seconds, every, &local);
	return editor_job_reply (job, local, error);
}

/* fire.problems {node?} */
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
		node = named_fire (editor, params, error);
		if (node == NULL)
			return NULL;
	}
	findings = editor_fire_check (editor, lrg_editor_server_get_project_dir (server), node);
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
editor_server_register_fire (LrgEditorServer *self)
{
	lrg_editor_server_register_method (self, "fire.list", m_list, NULL, NULL);
	lrg_editor_server_register_method (self, "fire.info", m_info, NULL, NULL);
	lrg_editor_server_register_method (self, "fire.give", m_give, NULL, NULL);
	lrg_editor_server_register_method (self, "fire.run", m_run, NULL, NULL);
	lrg_editor_server_register_method (self, "fire.problems", m_problems, NULL, NULL);
}
