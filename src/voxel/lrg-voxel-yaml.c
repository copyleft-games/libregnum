/* lrg-voxel-yaml.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Strict YAML value parsing for the voxel module's documents.
 */

#include "config.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>

#include "lrg-voxel-types.h"
#include "lrg-voxel-yaml-private.h"

/* parse_error:
 * Sets an LRG_VOXEL_ERROR_PARSE error naming the key. */
static gboolean
parse_error (GError      **error,
             const gchar  *what,
             const gchar  *problem)
{
	g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE, "%s: %s", what, problem);
	return FALSE;
}

const gchar *
lrg_voxel_yaml_scalar (YamlNode *node)
{
	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SCALAR)
		return NULL;
	return yaml_node_get_scalar (node);
}

YamlMapping *
lrg_voxel_yaml_mapping (YamlNode     *node,
                        const gchar  *what,
                        GError      **error)
{
	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		parse_error (error, what, "expected a mapping");
		return NULL;
	}
	return yaml_node_get_mapping (node);
}

YamlSequence *
lrg_voxel_yaml_sequence (YamlNode     *node,
                         const gchar  *what,
                         GError      **error)
{
	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE)
	{
		parse_error (error, what, "expected a sequence");
		return NULL;
	}
	return yaml_node_get_sequence (node);
}

gboolean
lrg_voxel_yaml_check_keys (YamlMapping        *mapping,
                           const gchar *const *allowed,
                           const gchar        *what,
                           GError            **error)
{
	g_autoptr(GList) keys = NULL;
	GList *l;

	keys = yaml_mapping_get_members (mapping);
	for (l = keys; l != NULL; l = l->next)
	{
		const gchar *key = l->data;

		if (!g_strv_contains (allowed, key))
		{
			g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
			             "%s: unknown key '%s'", what, key);
			return FALSE;
		}
	}
	return TRUE;
}

gboolean
lrg_voxel_yaml_uint (YamlNode     *node,
                     const gchar  *what,
                     guint64       max,
                     guint64      *out,
                     GError      **error)
{
	const gchar *text;
	guint64      v;

	text = lrg_voxel_yaml_scalar (node);
	if (text == NULL || !g_ascii_string_to_unsigned (text, 10, 0, max, &v, NULL))
		return parse_error (error, what, "expected a non-negative integer in range");
	*out = v;
	return TRUE;
}

gboolean
lrg_voxel_yaml_int (YamlNode     *node,
                    const gchar  *what,
                    gint64        min,
                    gint64        max,
                    gint64       *out,
                    GError      **error)
{
	const gchar *text;
	gint64       v;

	text = lrg_voxel_yaml_scalar (node);
	if (text == NULL || !g_ascii_string_to_signed (text, 10, min, max, &v, NULL))
		return parse_error (error, what, "expected an integer in range");
	*out = v;
	return TRUE;
}

gboolean
lrg_voxel_yaml_double (YamlNode     *node,
                       const gchar  *what,
                       gdouble       min,
                       gdouble       max,
                       gdouble      *out,
                       GError      **error)
{
	const gchar *text;
	gchar       *end;
	gdouble      v;

	text = lrg_voxel_yaml_scalar (node);
	if (text == NULL || *text == '\0')
		return parse_error (error, what, "expected a number");
	errno = 0;
	v = g_ascii_strtod (text, &end);
	if (errno != 0 || *end != '\0' || !isfinite (v))
		return parse_error (error, what, "expected a finite number");
	if (v < min || v > max)
		return parse_error (error, what, "number out of range");
	*out = v;
	return TRUE;
}

gboolean
lrg_voxel_yaml_bool (YamlNode     *node,
                     const gchar  *what,
                     gboolean     *out,
                     GError      **error)
{
	const gchar *text;

	text = lrg_voxel_yaml_scalar (node);
	if (text != NULL)
	{
		if (g_ascii_strcasecmp (text, "true") == 0 || g_ascii_strcasecmp (text, "yes") == 0 ||
		    g_ascii_strcasecmp (text, "on") == 0)
		{
			*out = TRUE;
			return TRUE;
		}
		if (g_ascii_strcasecmp (text, "false") == 0 || g_ascii_strcasecmp (text, "no") == 0 ||
		    g_ascii_strcasecmp (text, "off") == 0)
		{
			*out = FALSE;
			return TRUE;
		}
	}
	return parse_error (error, what, "expected true or false");
}

/* hex_nibble:
 * Value of a hex digit, or -1. */
static gint
hex_nibble (gchar c)
{
	return g_ascii_xdigit_value (c);
}

gboolean
lrg_voxel_yaml_color (YamlNode     *node,
                      const gchar  *what,
                      guint8       *out_rgba,
                      GError      **error)
{
	const gchar *text;

	text = lrg_voxel_yaml_scalar (node);
	if (text != NULL)
	{
		gsize len;
		gsize i;
		gint  v[8];

		/* #rgb, #rrggbb, #rrggbbaa */
		if (text[0] != '#')
			return parse_error (error, what, "expected a colour like \"#rrggbb\"");
		len = strlen (text + 1);
		if (len != 3 && len != 6 && len != 8)
			return parse_error (error, what, "a colour needs 3, 6 or 8 hex digits");
		for (i = 0; i < len; i++)
		{
			v[i] = hex_nibble (text[1 + i]);
			if (v[i] < 0)
				return parse_error (error, what, "bad hex digit in colour");
		}
		if (len == 3)
		{
			out_rgba[0] = (guint8) (v[0] * 17);
			out_rgba[1] = (guint8) (v[1] * 17);
			out_rgba[2] = (guint8) (v[2] * 17);
			out_rgba[3] = 255;
		}
		else
		{
			out_rgba[0] = (guint8) (v[0] * 16 + v[1]);
			out_rgba[1] = (guint8) (v[2] * 16 + v[3]);
			out_rgba[2] = (guint8) (v[4] * 16 + v[5]);
			out_rgba[3] = (len == 8) ? (guint8) (v[6] * 16 + v[7]) : 255;
		}
		return TRUE;
	}
	if (node != NULL && yaml_node_get_node_type (node) == YAML_NODE_SEQUENCE)
	{
		YamlSequence *seq = yaml_node_get_sequence (node);
		guint         n = yaml_sequence_get_length (seq);
		guint         i;

		if (n != 3 && n != 4)
			return parse_error (error, what, "a colour sequence needs 3 or 4 values");
		out_rgba[3] = 255;
		for (i = 0; i < n; i++)
		{
			guint64 c;

			if (!lrg_voxel_yaml_uint (yaml_sequence_get_element (seq, i), what, 255, &c, error))
				return FALSE;
			out_rgba[i] = (guint8) c;
		}
		return TRUE;
	}
	return parse_error (error, what, "expected a colour");
}

gboolean
lrg_voxel_yaml_enum (YamlNode     *node,
                     GType         enum_type,
                     const gchar  *what,
                     gint         *out,
                     GError      **error)
{
	g_autoptr(GEnumClass) klass = NULL;
	const gchar *text;
	GEnumValue  *value;

	text = lrg_voxel_yaml_scalar (node);
	klass = g_type_class_ref (enum_type);
	value = (text != NULL) ? g_enum_get_value_by_nick (klass, text) : NULL;
	if (value == NULL)
	{
		g_autoptr(GString) names = g_string_new (NULL);
		guint i;

		for (i = 0; i < klass->n_values; i++)
		{
			if (i > 0)
				g_string_append (names, ", ");
			g_string_append (names, klass->values[i].value_nick);
		}
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		             "%s: expected one of %s", what, names->str);
		return FALSE;
	}
	*out = value->value;
	return TRUE;
}

gboolean
lrg_voxel_yaml_vector (YamlNode     *node,
                       const gchar  *what,
                       guint         n,
                       gdouble      *out,
                       GError      **error)
{
	YamlSequence *seq;
	guint         i;

	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE)
		return parse_error (error, what, "expected a sequence of numbers");
	seq = yaml_node_get_sequence (node);
	if (yaml_sequence_get_length (seq) != n)
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		             "%s: expected %u numbers", what, n);
		return FALSE;
	}
	for (i = 0; i < n; i++)
	{
		if (!lrg_voxel_yaml_double (yaml_sequence_get_element (seq, i), what,
		                            -G_MAXDOUBLE, G_MAXDOUBLE, &out[i], error))
			return FALSE;
	}
	return TRUE;
}

YamlMapping *
lrg_voxel_yaml_load_root (YamlParser   *parser,
                          const gchar  *data,
                          gssize        length,
                          const gchar  *what,
                          GError      **error)
{
	g_autoptr(GError) local = NULL;

	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_VOXEL_ERROR, LRG_VOXEL_ERROR_PARSE,
		             "%s: %s", what, local->message);
		return NULL;
	}
	return lrg_voxel_yaml_mapping (yaml_parser_get_root (parser), what, error);
}
