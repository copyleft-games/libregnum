/* lrg-editor-server-hair.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The hair.* IPC methods: styles, their properties, and putting one on somebody.  They do
 * what the panel "Hair" does, without it.
 */

#include "config.h"

#include <math.h>
#include <string.h>

#include "lrg-editor-hair-private.h"
#include "lrg-editor-server-params-private.h"
#include "lrg-editor-server-private.h"
#include "../groom/lrg-hair-style-private.h"
#include "../level/lrg-node.h"

static gpointer
fail (GError       **error,
      const GError  *local)
{
	g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "%s", local->message);
	return NULL;
}

/* hair.list {} */
static JsonNode *
m_list (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	const gchar         *project = lrg_editor_server_get_project_dir (server);
	g_autofree gchar    *problem = NULL, *file = editor_hair_file (project);
	g_autoptr(GPtrArray) all = editor_hair_list (project, &problem);
	JsonObject          *o = json_object_new ();
	JsonArray           *a = json_array_new ();
	guint                i;

	for (i = 0; i < all->len; i++)
	{
		const EditorHairEntry *entry = g_ptr_array_index (all, i);
		JsonObject            *one = json_object_new ();

		json_object_set_string_member (one, "name", entry->name);
		json_object_set_string_member (one, "title", entry->title != NULL ? entry->title : "");
		json_object_set_string_member (one, "from", entry->own ? "project" : "engine");
		json_array_add_object_element (a, one);
	}
	json_object_set_array_member (o, "styles", a);
	json_object_set_string_member (o, "file", file != NULL ? file : "");
	if (*problem != '\0')
		json_object_set_string_member (o, "problem", problem);
	return sp_node (o);
}

/* what a table of properties says of @object */
static JsonObject *
describe (LrgHairStyle     *style,
          GObject          *object,
          const gchar      *before,
          const GroomField *of,
          guint             n,
          gboolean          at_length)
{
	JsonObject *o = json_object_new ();
	guint       i;

	for (i = 0; i < n; i++)
	{
		g_autofree gchar *key = g_strconcat (before, of[i].name, NULL), *text = editor_hair_get_text (style, key, NULL);
		JsonObject       *one;

		if (text == NULL)
			continue;
		if (!at_length)
		{
			json_object_set_string_member (o, of[i].name, text);
			continue;
		}
		one = json_object_new ();
		json_object_set_string_member (one, "value", text);
		json_object_set_string_member (one, "meaning", of[i].blurb);
		if (of[i].kind == GROOM_FIELD_FLOAT || of[i].kind == GROOM_FIELD_UINT)
		{
			json_object_set_double_member (one, "min", of[i].min);
			json_object_set_double_member (one, "max", of[i].max);
		}
		if (object == G_OBJECT (style))
			json_object_set_boolean_member (one, "own", _lrg_hair_style_says (style, of[i].name));
		json_object_set_object_member (o, of[i].name, one);
	}
	return o;
}

static JsonNode *
describe_style (LrgHairStyle *style,
                gboolean      own,
                gboolean      at_length)
{
	JsonObject       *o = json_object_new (), *regions = json_object_new ();
	JsonArray        *ties = json_array_new ();
	g_autofree gchar *from = NULL, *text = lrg_hair_style_save_to_data (style, NULL);
	GListModel       *list;
	const GroomField *of;
	guint             n, i;

	g_object_get (style, "from", &from, NULL);
	json_object_set_string_member (o, "where", own ? "project" : "engine");
	if (from != NULL)
		json_object_set_string_member (o, "from", from);
	of = _lrg_hair_style_fields (&n);
	json_object_set_object_member (o, "properties", describe (style, G_OBJECT (style), "", of, n, at_length));
	list = lrg_hair_style_get_regions (style);
	of = _lrg_hair_region_fields (&n);
	for (i = 0; i < g_list_model_get_n_items (list); i++)
	{
		g_autoptr(GObject) one = g_list_model_get_item (list, i);
		gint               place = 0;
		const gchar       *nick;
		g_autofree gchar  *before = NULL;

		g_object_get (one, "place", &place, NULL);
		nick = sp_nick (LRG_TYPE_HAIR_PLACE, place);
		before = g_strconcat (nick, ".", NULL);
		json_object_set_object_member (regions, nick, describe (style, one, before, of, n, FALSE));
	}
	json_object_set_object_member (o, "regions", regions);
	list = lrg_hair_style_get_ties (style);
	of = _lrg_hair_tie_fields (&n);
	for (i = 0; i < g_list_model_get_n_items (list); i++)
	{
		g_autoptr(GObject) one = g_list_model_get_item (list, i);
		g_autofree gchar  *before = g_strdup_printf ("tie.%u.", i + 1);

		json_array_add_object_element (ties, describe (style, one, before, of, n, FALSE));
	}
	json_object_set_array_member (o, "ties", ties);
	json_object_set_string_member (o, "yaml", text);
	return sp_node (o);
}

/* hair.get {style} */
static JsonNode *
m_get (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	const gchar            *name;
	gboolean                own;
	g_autoptr(GError)       local = NULL;
	g_autoptr(LrgHairStyle) style = NULL;

	if (!sp_str (params, "style", TRUE, &name, error))
		return NULL;
	style = editor_hair_get (lrg_editor_server_get_project_dir (server), name, &own, &local);
	return style != NULL ? describe_style (style, own, TRUE) : fail (error, local);
}

/* hair.make {title, from} */
static JsonNode *
m_make (LrgEditorServer  *server,
        JsonObject       *params,
        gpointer          user_data,
        GError          **error)
{
	const gchar            *title, *from, *project = lrg_editor_server_get_project_dir (server);
	g_autofree gchar       *name = NULL, *file = editor_hair_file (project);
	g_autoptr(GError)       local = NULL;
	g_autoptr(LrgHairStyle) style = NULL;
	JsonObject             *o;

	if (!sp_str (params, "title", TRUE, &title, error) || !sp_str (params, "from", TRUE, &from, error))
		return NULL;
	style = editor_hair_make (lrg_editor_server_get_editor (server), project, title, from, NULL, &name, &local);
	if (style == NULL)
		return fail (error, local);
	o = json_object_new ();
	json_object_set_string_member (o, "style", name);
	json_object_set_string_member (o, "file", file);
	return sp_node (o);
}

/* hair.set {style, property, value} */
static JsonNode *
m_set (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	const gchar            *name, *property, *project = lrg_editor_server_get_project_dir (server);
	g_autofree gchar       *value = NULL, *label = NULL;
	gboolean                own;
	JsonNode               *node;
	g_autoptr(GError)       local = NULL;
	g_autoptr(LrgHairStyle) style = NULL;

	if (!sp_str (params, "style", TRUE, &name, error) || !sp_str (params, "property", TRUE, &property, error))
		return NULL;
	node = json_object_has_member (params, "value") ? json_object_get_member (params, "value") : NULL;
	if (node != NULL && JSON_NODE_HOLDS_NULL (node))
		value = g_strdup ("none");
	else if (node != NULL && JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) == G_TYPE_STRING)
		value = json_node_dup_string (node);
	else if (node != NULL && JSON_NODE_HOLDS_VALUE (node) && json_node_get_value_type (node) != G_TYPE_BOOLEAN)
	{
		gchar buffer[G_ASCII_DTOSTR_BUF_SIZE];

		value = g_strdup (g_ascii_dtostr (buffer, sizeof buffer, json_node_get_double (node)));
	}
	else
	{
		sp_bad (error, "value", "a number, a word, a colour \"0.1 0.05 0.02\", or null to take a region or a tie away");
		return NULL;
	}
	style = editor_hair_get (project, name, &own, &local);
	if (style == NULL)
		return fail (error, local);
	if (!own)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_INVALID_PARAMS, "\"%s\" is a style of the engine and is not changed: hair.make one from it", name);
		return NULL;
	}
	label = g_strdup_printf ("%s of Hair %s", property, name);
	if (!editor_hair_set (style, property, value, &local) || !editor_hair_save (lrg_editor_server_get_editor (server), project, style, label, &local))
		return fail (error, local);
	return describe_style (style, TRUE, FALSE);
}

/* hair.use {style, node?} */
static JsonNode *
m_use (LrgEditorServer  *server,
       JsonObject       *params,
       gpointer          user_data,
       GError          **error)
{
	const gchar      *name, *ref = NULL;
	LrgNode          *node = NULL;
	g_autofree gchar *path = NULL;
	g_autoptr(GError) local = NULL;
	JsonObject       *o;

	if (!sp_str (params, "style", TRUE, &name, error) || !sp_str (params, "node", FALSE, &ref, error))
		return NULL;
	if (ref != NULL && (node = lrg_editor_find_node (lrg_editor_server_get_editor (server), ref)) == NULL)
	{
		g_set_error (error, LRG_EDITOR_SERVER_ERROR, LRG_EDITOR_SERVER_ERROR_NOT_FOUND, "No node '%s'", ref);
		return NULL;
	}
	if (!editor_hair_use (lrg_editor_server_get_editor (server), lrg_editor_server_get_project_dir (server), node, name, &path, &local))
		return fail (error, local);
	o = json_object_new ();
	json_object_set_string_member (o, "person", path);
	return sp_node (o);
}

void
editor_server_register_hair (LrgEditorServer *self)
{
	static const struct { const gchar *name; LrgEditorServerMethod func; } table[] = {
		{ "hair.list", m_list }, { "hair.get", m_get }, { "hair.make", m_make }, { "hair.set", m_set }, { "hair.use", m_use }
	};
	guint i;

	for (i = 0; i < G_N_ELEMENTS (table); i++)
		lrg_editor_server_register_method (self, table[i].name, table[i].func, NULL, NULL);
}
