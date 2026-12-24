/* lrg-object-yaml.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <string.h>

#include "lrg-object-yaml-private.h"
#include "lrg-data-loader.h"
#include "../graphics/lrg-terrain-asset-private.h"

static gboolean
is_supported (GParamSpec *pspec)
{
	const GParamFlags needed = G_PARAM_READWRITE;

	return (pspec->flags & needed) == needed && !(pspec->flags & G_PARAM_CONSTRUCT_ONLY) &&
	       (G_IS_PARAM_SPEC_FLOAT (pspec) || G_IS_PARAM_SPEC_UINT (pspec) || G_IS_PARAM_SPEC_BOOLEAN (pspec) ||
	        G_IS_PARAM_SPEC_ENUM (pspec) || G_IS_PARAM_SPEC_FLAGS (pspec) || G_IS_PARAM_SPEC_STRING (pspec));
}

static gboolean
read_flags (TerrainReader *rd,
            const gchar   *text,
            const gchar   *path,
            GType          type,
            guint         *out)
{
	g_autoptr(GTypeClass) klass = (GTypeClass *) g_type_class_ref (type);
	g_auto(GStrv)         nicks = g_strsplit (text, "+", -1);
	guint                 i;

	*out = 0;
	for (i = 0; nicks[i] != NULL; i++)
	{
		const GFlagsValue *value = g_flags_get_value_by_nick (G_FLAGS_CLASS (klass), g_strstrip (nicks[i]));

		if (value == NULL)
			return _lrg_terrain_rd_fail (rd, path, "unknown name \"%s\"", nicks[i]);
		*out |= value->value;
	}
	return TRUE;
}

static gboolean
read_value (TerrainReader *rd,
            YamlNode      *node,
            const gchar   *path,
            GParamSpec    *pspec,
            GValue        *value)
{
	if (G_IS_PARAM_SPEC_FLOAT (pspec))
	{
		gfloat number;

		if (!_lrg_terrain_rd_number (rd, node, path, G_PARAM_SPEC_FLOAT (pspec)->minimum,
		                             G_PARAM_SPEC_FLOAT (pspec)->maximum, &number))
			return FALSE;
		g_value_set_float (value, number);
	}
	else if (G_IS_PARAM_SPEC_UINT (pspec))
	{
		guint number;

		if (!_lrg_terrain_rd_uint (rd, node, path, G_PARAM_SPEC_UINT (pspec)->minimum,
		                           G_PARAM_SPEC_UINT (pspec)->maximum, &number))
			return FALSE;
		g_value_set_uint (value, number);
	}
	else if (G_IS_PARAM_SPEC_BOOLEAN (pspec))
	{
		gboolean on;

		if (!_lrg_terrain_rd_boolean (rd, node, path, &on))
			return FALSE;
		g_value_set_boolean (value, on);
	}
	else if (G_IS_PARAM_SPEC_ENUM (pspec))
	{
		gint number;

		if (!_lrg_terrain_rd_enum (rd, node, path, pspec->value_type, &number))
			return FALSE;
		g_value_set_enum (value, number);
	}
	else
	{
		const gchar *text;
		guint        flags;

		if (!_lrg_terrain_rd_string (rd, node, path, &text))
			return FALSE;
		if (G_IS_PARAM_SPEC_STRING (pspec))
		{
			g_value_set_string (value, text);
			return TRUE;
		}
		if (!read_flags (rd, text, path, pspec->value_type, &flags))
			return FALSE;
		g_value_set_flags (value, flags);
	}
	return TRUE;
}

gboolean
_lrg_object_yaml_read (GObject             *object,
                       const gchar         *data,
                       gssize               length,
                       const gchar         *source,
                       LrgObjectYamlCheck   check,
                       GQuark               domain,
                       gint                 code,
                       GError             **error)
{
	g_autoptr(YamlParser) parser = yaml_parser_new ();
	g_autoptr(GError)     local = NULL;
	TerrainReader         rd;
	YamlMapping          *map;
	guint                 i;

	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, domain, code, "%s: %s", source, local->message);
		return FALSE;
	}
	rd.source = source;
	rd.domain = domain;
	rd.code = code;
	rd.error = error;
	if (!_lrg_terrain_rd_mapping (&rd, yaml_parser_get_root (parser), "/", &map))
		return FALSE;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		g_autofree gchar *path = g_strdup_printf ("/%s", key);
		GParamSpec       *pspec = g_object_class_find_property (G_OBJECT_GET_CLASS (object), key);
		const gchar      *reason = NULL;
		GValue            value = G_VALUE_INIT;
		gboolean          ok;

		if (pspec == NULL || !is_supported (pspec))
			return _lrg_terrain_rd_fail (&rd, path, "unknown key");
		g_value_init (&value, pspec->value_type);
		ok = read_value (&rd, yaml_mapping_get_value (map, i), path, pspec, &value);
		if (ok && check != NULL && !check (object, pspec->name, &value, &reason))
			ok = _lrg_terrain_rd_fail (&rd, path, "%s", reason);
		if (ok)
			g_object_set_property (object, pspec->name, &value);
		g_value_unset (&value);
		if (!ok)
			return FALSE;
	}
	return TRUE;
}

static YamlNode *
write_value (GParamSpec   *pspec,
             const GValue *value)
{
	if (G_VALUE_HOLDS_FLOAT (value))
		return lrg_data_yaml_float (g_value_get_float (value));
	if (G_VALUE_HOLDS_UINT (value))
		return lrg_data_yaml_int (g_value_get_uint (value));
	if (G_VALUE_HOLDS_BOOLEAN (value))
		return lrg_data_yaml_boolean (g_value_get_boolean (value));
	if (G_VALUE_HOLDS_ENUM (value))
		return lrg_data_yaml_string (_lrg_terrain_enum_nick (pspec->value_type, g_value_get_enum (value)));
	if (G_VALUE_HOLDS_FLAGS (value))
	{
		g_autoptr(GTypeClass) klass = (GTypeClass *) g_type_class_ref (pspec->value_type);
		g_autoptr(GString)    text = g_string_new (NULL);
		guint                 left = g_value_get_flags (value);

		while (left != 0)
		{
			const GFlagsValue *first = g_flags_get_first_value (G_FLAGS_CLASS (klass), left);

			if (first == NULL || first->value == 0)
				break;
			g_string_append_printf (text, "%s%s", text->len > 0 ? "+" : "", first->value_nick);
			left &= ~first->value;
		}
		return lrg_data_yaml_string (text->str);
	}
	return lrg_data_yaml_string (g_value_get_string (value));
}

YamlNode *
_lrg_object_yaml_write (GObject     *object,
                        const gchar *always)
{
	YamlNode               *root = yaml_node_new_mapping (NULL);
	YamlMapping            *map = yaml_node_get_mapping (root);
	guint                   n = 0;
	g_autofree GParamSpec **all = g_object_class_list_properties (G_OBJECT_GET_CLASS (object), &n);
	guint                   i;

	for (i = 0; i < n; i++)
	{
		GValue   value = G_VALUE_INIT;
		gboolean wanted;

		if (!is_supported (all[i]))
			continue;
		g_value_init (&value, all[i]->value_type);
		g_object_get_property (object, all[i]->name, &value);
		if (G_VALUE_HOLDS_STRING (&value))
			wanted = g_value_get_string (&value) != NULL && *g_value_get_string (&value) != '\0';
		else
			wanted = g_strcmp0 (all[i]->name, always) == 0 || !g_param_value_defaults (all[i], &value);
		if (wanted)
			_lrg_terrain_set_member (map, all[i]->name, write_value (all[i], &value));
		g_value_unset (&value);
	}
	return root;
}
