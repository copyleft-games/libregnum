/* lrg-editor-server-life.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The life.* IPC methods: what lives in the open level, what it does and why, what is
 * wrong, and adding creatures and places.  The Life panel uses the same functions;
 * life.show, life.read, life.time, life.send and life.need are its own, for they ask the
 * level that plays.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-life-private.h"
#include "lrg-editor-server-life-private.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"

static gdouble
rounded (gdouble v)
{
	/* three digits after the point are plenty for metres, shares and degrees */
	return isfinite (v) ? floor (v * 1000.0 + 0.5) / 1000.0 : 0.0;
}

static void
add_point (JsonObject    *o,
           const gchar   *key,
           const gdouble *at)
{
	JsonArray *a = json_array_new ();
	guint      k;

	for (k = 0; k < 3; k++)
		json_array_add_double_element (a, rounded (at[k]));
	json_object_set_array_member (o, key, a);
}

static void
add_text (JsonObject  *o,
          const gchar *key,
          const gchar *text)
{
	if (text != NULL && *text != '\0')
		json_object_set_string_member (o, key, text);
}

JsonObject *
editor_life_creature_to_json (const EditorLifeCreature *c,
                              gboolean                  whole)
{
	JsonObject *o = json_object_new ();
	JsonObject *needs = json_object_new ();
	JsonArray  *a;
	guint       i;

	json_object_set_int_member (o, "id", c->id);
	json_object_set_string_member (o, "name", c->name);
	json_object_set_string_member (o, "species", c->now.species);
	add_text (o, "node", c->guid);
	add_point (o, "location", c->now.position);
	json_object_set_string_member (o, "action", sp_nick (LRG_TYPE_LIFE_ACTION, (gint) c->now.action));
	json_object_set_string_member (o, "need", sp_nick (LRG_TYPE_LIFE_NEED, (gint) c->now.need));
	json_object_set_string_member (o, "why", c->why);
	json_object_set_boolean_member (o, "busy", c->now.busy);
	json_object_set_boolean_member (o, "alive", c->now.alive);
	json_object_set_double_member (o, "health", rounded (c->now.health));
	add_text (o, "place", c->place);
	add_text (o, "follows", c->leader);
	add_text (o, "routine", c->now.routine);
	add_text (o, "task", c->now.task);
	for (i = 0; i < LRG_LIFE_N_NEEDS; i++)
		json_object_set_double_member (needs, sp_nick (LRG_TYPE_LIFE_NEED, (gint) i), rounded (c->now.needs[i]));
	json_object_set_object_member (o, "needs", needs);
	if (!whole)
		return o;
	add_point (o, "goal", c->now.goal);
	add_point (o, "home", c->home);
	json_object_set_double_member (o, "speed", rounded (hypot (c->now.velocity[0], c->now.velocity[2])));
	json_object_set_double_member (o, "breath", rounded (c->now.breath));
	json_object_set_double_member (o, "unfed_hours", rounded (c->now.unfed));
	json_object_set_double_member (o, "undrunk_hours", rounded (c->now.undrunk));
	json_object_set_double_member (o, "air_celsius", rounded (c->now.there.temperature - 273.15));
	a = json_array_new ();
	for (i = 0; i < c->n_percepts; i++)
	{
		const LrgLifePercept *is = &c->percepts[i].is;
		JsonObject           *r = json_object_new ();
		JsonArray            *how = json_array_new ();
		guint                 bit;

		static const gchar *const senses[] = { "sight", "hearing", "smell", "touch", "word" };

		json_object_set_string_member (r, "what", c->percepts[i].name);
		json_object_set_string_member (r, "kind", is->kind);
		for (bit = 0; bit < G_N_ELEMENTS (senses); bit++)
			if (((guint) is->how & (1u << bit)) != 0)
				json_array_add_string_element (how, senses[bit]);
		json_object_set_array_member (r, "by", how);
		add_point (r, "location", is->position);
		json_object_set_double_member (r, "certainty", rounded (is->certainty));
		json_object_set_double_member (r, "fear", rounded (is->fear));
		json_object_set_double_member (r, "age", rounded (is->age));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "senses", a);
	a = json_array_new ();
	for (i = 0; i < c->n_memories; i++)
	{
		const LrgLifeMemory *is = &c->memories[i].is;
		JsonObject          *r = json_object_new ();

		json_object_set_string_member (r, "kind", is->kind);
		add_text (r, "who", c->memories[i].name);
		add_text (r, "place", c->memories[i].place);
		add_point (r, "location", is->position);
		json_object_set_double_member (r, "strength", rounded (is->strength));
		json_object_set_double_member (r, "age_hours", rounded (is->age));
		json_object_set_boolean_member (r, "told", is->told);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "memories", a);
	a = json_array_new ();
	for (i = 0; i < c->n_ties; i++)
	{
		JsonObject *r = json_object_new ();

		json_object_set_string_member (r, "who", c->ties[i].name);
		json_object_set_double_member (r, "opinion", rounded (c->ties[i].opinion));
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "ties", a);
	return o;
}

/* life.info {hour?, seconds?} */
static JsonNode *
m_info (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	static const gchar *const  weights[] = { "info", "warning", "error" };
	g_autoptr(EditorLifeLook)  look = NULL;
	g_autoptr(GError)          local = NULL;
	gdouble                    hour = -1.0;
	gdouble                    seconds = 2.0;
	JsonObject                *o;
	JsonObject                *w;
	JsonArray                 *a;
	guint                      i;
	guint                      k;

	if (!sp_num (params, "hour", 0.0, 24.0, &hour, error) || !sp_num (params, "seconds", 0.0, 60.0, &seconds, error))
		return NULL;
	look = editor_life_look (lrg_editor_server_get_editor (server), lrg_editor_server_get_project_dir (server), hour, seconds, &local);
	if (look == NULL)
		return sp_fail (error, local);
	o = json_object_new ();
	json_object_set_boolean_member (o, "has_life", look->has_life);
	json_object_set_double_member (o, "seconds", look->seconds);
	if (look->has_life)
	{
		g_autofree gchar *date = g_strdup_printf ("%04u-%02u-%02u", look->year, look->month, look->day);

		json_object_set_string_member (o, "date", date);
		json_object_set_double_member (o, "hour", rounded (look->hours));
		json_object_set_double_member (o, "day_length", rounded (look->day_length));
		w = json_object_new ();
		json_object_set_double_member (w, "celsius", rounded (look->weather.temperature - 273.15));
		json_object_set_double_member (w, "humidity", rounded (look->weather.humidity));
		add_point (w, "wind", look->weather.wind);
		json_object_set_double_member (w, "rain_mm_an_hour", rounded (look->weather.rain * 3.6e6));
		json_object_set_double_member (w, "sun", rounded (look->weather.sun));
		json_object_set_object_member (o, "weather", w);
	}
	a = json_array_new ();
	for (i = 0; i < look->creatures->len; i++)
		json_array_add_object_element (a, editor_life_creature_to_json (&g_array_index (look->creatures, EditorLifeCreature, i), FALSE));
	json_object_set_array_member (o, "creatures", a);
	a = json_array_new ();
	for (i = 0; i < look->places->len; i++)
	{
		const EditorLifePlace *place = &g_array_index (look->places, EditorLifePlace, i);
		JsonObject            *r = json_object_new ();

		json_object_set_string_member (r, "name", place->name);
		json_object_set_string_member (r, "kind", place->is.kind);
		add_text (r, "node", place->guid);
		add_point (r, "location", place->is.position);
		json_object_set_double_member (r, "radius", rounded (place->is.radius));
		json_object_set_int_member (r, "seats", place->is.seats);
		json_object_set_int_member (r, "users", place->users);
		if (place->is.amount >= 0.0)
			json_object_set_double_member (r, "amount", rounded (place->is.amount));
		add_text (r, "owner", place->is.owner);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "places", a);
	a = json_array_new ();
	for (i = 0; i < look->regions->len; i++)
	{
		const EditorLifeRegion *region = &g_array_index (look->regions, EditorLifeRegion, i);
		JsonObject             *r = json_object_new ();
		JsonArray              *herds = json_array_new ();

		json_object_set_string_member (r, "name", region->is.name);
		add_text (r, "node", region->guid);
		add_point (r, "location", region->is.position);
		json_object_set_double_member (r, "radius", rounded (region->is.radius));
		json_object_set_string_member (r, "food", region->is.food);
		json_object_set_double_member (r, "amount", rounded (region->is.amount));
		json_object_set_double_member (r, "most", rounded (region->is.most));
		json_object_set_boolean_member (r, "near", region->near_by);
		for (k = 0; k < region->n_herds; k++)
		{
			JsonObject *herd = json_object_new ();

			json_object_set_string_member (herd, "species", region->herds[k].species);
			json_object_set_int_member (herd, "count", region->herds[k].n);
			json_object_set_double_member (herd, "fed", rounded (region->herds[k].fed));
			json_array_add_object_element (herds, herd);
		}
		json_object_set_array_member (r, "animals", herds);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "regions", a);
	a = json_array_new ();
	for (i = 0; i < look->findings->len; i++)
	{
		const EditorLifeFinding *finding = &g_array_index (look->findings, EditorLifeFinding, i);
		JsonObject              *r = json_object_new ();

		json_object_set_string_member (r, "severity", weights[finding->weight]);
		json_object_set_string_member (r, "kind", finding->kind);
		json_object_set_string_member (r, "text", finding->text);
		add_text (r, "node", finding->guid);
		json_array_add_object_element (a, r);
	}
	json_object_set_array_member (o, "findings", a);
	return sp_node (o);
}

/* life.items */
static JsonNode *
m_items (LrgEditorServer  *server,
         JsonObject       *params,
         gpointer          user_data,
         GError          **error)
{
	JsonObject           *o = json_object_new ();
	JsonArray            *a = json_array_new ();
	guint                 n;
	guint                 i;
	const EditorLifeItem *items = editor_life_items (&n);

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

/* life.create {kind, location?, parent?} */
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
	gboolean     placed = FALSE;
	gfloat       at[3] = { 0.0f, 0.0f, 0.0f };
	JsonObject  *o;

	if (!sp_str (params, "kind", TRUE, &kind, error) || !sp_vec (params, "location", 3, at, &placed, error) || !sp_str (params, "parent", FALSE, &ref, error))
		return NULL;
	if (ref != NULL)
	{
		parent = lrg_editor_find_node (editor, ref);
		if (parent == NULL)
		{
			g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
			return NULL;
		}
	}
	lrg_editor_begin_group (editor, "Add to the Living World");
	node = editor_life_create (editor, kind, at, parent);
	/* a place that was named is meant exactly */
	if (node != NULL && placed)
		lrg_node_set_location_xyz (node, at[0], at[1], at[2]);
	lrg_editor_end_group (editor);
	if (node == NULL)
	{
		sp_bad (error, "kind", "one of life.items");
		return NULL;
	}
	lrg_editor_select (editor, node, FALSE);
	o = json_object_new ();
	json_object_set_string_member (o, "node", lrg_node_get_guid (node));
	json_object_set_string_member (o, "name", lrg_node_get_name (node));
	return sp_node (o);
}

/* life.presets {type?}; air.preset gives one to a node, whatever it belongs to */
static JsonNode *
m_presets (LrgEditorServer  *server,
           JsonObject       *params,
           gpointer          user_data,
           GError          **error)
{
	static const gchar *const types[] = { "life3d", "creature3d", "place3d", "region3d", "door3d" };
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
		const EditorAirPreset *presets = editor_life_presets (types[t], &n);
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
editor_server_register_life (LrgEditorServer *self)
{
	static const struct { const gchar *name; LrgEditorServerMethod func; } table[] = {
		{ "life.info", m_info }, { "life.items", m_items }, { "life.create", m_create }, { "life.presets", m_presets }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		lrg_editor_server_register_method (self, table[i].name, table[i].func, NULL, NULL);
}
