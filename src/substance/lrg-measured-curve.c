/* lrg-measured-curve.c
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeasuredCurve.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-substance-bench-private.h"
#include "lrg-substance-private.h"
#include "../voxel/lrg-voxel-yaml-private.h"

#define MOST_POINTS (4096u)

struct _LrgMeasuredCurve
{
	GObject  parent_instance;
	gchar   *title;
	gchar   *source;
	gchar   *note;
	gchar   *kind;
	gchar   *material;
	gchar   *x;
	gchar   *x_unit;
	gchar   *y;
	gchar   *y_unit;
	GArray  *points;
};

G_DEFINE_FINAL_TYPE (LrgMeasuredCurve, lrg_measured_curve, G_TYPE_OBJECT)

static void
lrg_measured_curve_finalize (GObject *object)
{
	LrgMeasuredCurve *self = LRG_MEASURED_CURVE (object);

	g_free (self->title);
	g_free (self->source);
	g_free (self->note);
	g_free (self->kind);
	g_free (self->material);
	g_free (self->x);
	g_free (self->x_unit);
	g_free (self->y);
	g_free (self->y_unit);
	g_array_unref (self->points);
	G_OBJECT_CLASS (lrg_measured_curve_parent_class)->finalize (object);
}

static void
lrg_measured_curve_class_init (LrgMeasuredCurveClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_measured_curve_finalize;
}

static void
lrg_measured_curve_init (LrgMeasuredCurve *self)
{
	self->points = g_array_new (FALSE, FALSE, sizeof (LrgSubstancePoint));
}

static gboolean
refuse (GError      **error,
        const gchar  *format,
        ...) G_GNUC_PRINTF (2, 3);

static gboolean
refuse (GError      **error,
        const gchar  *format,
        ...)
{
	va_list           args;
	g_autofree gchar *text = NULL;

	va_start (args, format);
	text = g_strdup_vprintf (format, args);
	va_end (args);
	g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s", text);
	return FALSE;
}

/* "stress, MPa": what it is and its unit; without a comma it has none */
static gboolean
read_axis (YamlMapping  *root,
           const gchar  *key,
           gchar       **out_name,
           gchar       **out_unit,
           GError      **error)
{
	const gchar  *text = lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, key));
	const gchar  *comma;
	SubstanceUnit unit;

	if (text == NULL || *text == '\0')
		return refuse (error, "%s: is missing: what goes %s, and its unit: \"%s\"", key, *key == 'x' ? "along" : "up", *key == 'x' ? "strain, %" : "stress, MPa");
	comma = strrchr (text, ',');
	*out_name = comma != NULL ? g_strndup (text, (gsize) (comma - text)) : g_strdup (text);
	g_strstrip (*out_name);
	*out_unit = g_strdup (comma != NULL ? comma + 1 : "1");
	g_strstrip (*out_unit);
	if (**out_name == '\0')
		return refuse (error, "%s: \"%s\" does not say what it is", key, text);
	if (!_lrg_substance_unit_parse (*out_unit, &unit, NULL))
		return refuse (error, "%s: \"%s\" is no unit", key, *out_unit);
	return TRUE;
}

static gboolean
read_points (LrgMeasuredCurve  *self,
             YamlNode          *node,
             GError           **error)
{
	YamlSequence *list;
	guint         i;

	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_SEQUENCE)
		return refuse (error, "points: is missing: \"[ [0, 0], [0.1, 210], ... ]\"");
	list = yaml_node_get_sequence (node);
	if (yaml_sequence_get_length (list) < 2 || yaml_sequence_get_length (list) > MOST_POINTS)
		return refuse (error, "points: there have to be 2 to %u of them", MOST_POINTS);
	for (i = 0; i < yaml_sequence_get_length (list); i++)
	{
		YamlNode         *each = yaml_sequence_get_element (list, i);
		YamlSequence     *pair = each != NULL && yaml_node_get_node_type (each) == YAML_NODE_SEQUENCE ? yaml_node_get_sequence (each) : NULL;
		const gchar      *x = pair != NULL && yaml_sequence_get_length (pair) == 2 ? lrg_voxel_yaml_scalar (yaml_sequence_get_element (pair, 0)) : NULL;
		const gchar      *y = x != NULL ? lrg_voxel_yaml_scalar (yaml_sequence_get_element (pair, 1)) : NULL;
		LrgSubstancePoint point;

		/* one of the two may be a list itself */
		if (y == NULL || !lrg_substance_parse_number (x, self->x_unit, &point.x, NULL) || !lrg_substance_parse_number (y, self->y_unit, &point.y, NULL) ||
		    !isfinite (point.x) || !isfinite (point.y))
			return refuse (error, "points: the %u. is no pair of numbers", i + 1);
		if (self->points->len > 0 && point.x < g_array_index (self->points, LrgSubstancePoint, self->points->len - 1).x)
			return refuse (error, "points: the %u. goes back; they have to go from left to right", i + 1);
		g_array_append_val (self->points, point);
	}
	return TRUE;
}

LrgMeasuredCurve *
lrg_measured_curve_new_from_data (const gchar  *data,
                                  gssize        length,
                                  GError      **error)
{
	g_autoptr(LrgMeasuredCurve) self = NULL;
	g_autoptr(YamlParser)       parser = NULL;
	g_autoptr(GError)           local = NULL;
	YamlNode                   *node;
	YamlMapping                *root;
	const gchar                *text;
	guint                       i;
	static const gchar *const   known[] = { "type", "title", "source", "note", "test", "material", "x", "y", "points", NULL };

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	if (length < 0)
		length = (gssize) strlen (data);
	if ((gsize) length > SUBSTANCE_MAX_BYTES || !g_utf8_validate_len (data, (gsize) length, NULL))
	{
		refuse (error, "that is no text of a measured curve");
		return NULL;
	}
	parser = yaml_parser_new ();
	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		refuse (error, "%s", local->message);
		return NULL;
	}
	node = yaml_parser_get_root (parser);
	if (node == NULL || yaml_node_get_node_type (node) != YAML_NODE_MAPPING)
	{
		refuse (error, "a measured curve begins with \"type: measured-curve\"");
		return NULL;
	}
	root = yaml_node_get_mapping (node);
	if (g_strcmp0 (lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "type")), "measured-curve") != 0)
	{
		refuse (error, "a measured curve begins with \"type: measured-curve\"");
		return NULL;
	}
	for (i = 0; i < yaml_mapping_get_size (root); i++)
		if (!g_strv_contains (known, yaml_mapping_get_key (root, i)))
		{
			refuse (error, "%s: a measured curve has no such line", yaml_mapping_get_key (root, i));
			return NULL;
		}
	self = g_object_new (LRG_TYPE_MEASURED_CURVE, NULL);
	text = lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "source"));
	if (text == NULL || *text == '\0')
	{
		/* without one it is a guess, and those belong into the material */
		refuse (error, "source: is missing: who measured it, and where is that written?");
		return NULL;
	}
	self->source = g_strdup (text);
	self->note = g_strdup (lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "note")));
	self->kind = g_strdup (lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "test")));
	self->material = g_strdup (lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "material")));
	if (self->kind == NULL || self->material == NULL)
	{
		refuse (error, "%s: is missing: %s", self->kind == NULL ? "test" : "material", self->kind == NULL ? "which test it belongs to: \"pull\"" : "what was measured: \"oak\"");
		return NULL;
	}
	text = lrg_voxel_yaml_scalar (yaml_mapping_get_member (root, "title"));
	self->title = g_strdup (text != NULL && *text != '\0' ? text : self->material);
	if (!read_axis (root, "x", &self->x, &self->x_unit, error) || !read_axis (root, "y", &self->y, &self->y_unit, error) ||
	    !read_points (self, yaml_mapping_get_member (root, "points"), error))
		return NULL;
	return g_steal_pointer (&self);
}

LrgMeasuredCurve *
lrg_measured_curve_new_from_file (const gchar  *path,
                                  GError      **error)
{
	g_autofree gchar  *data = NULL;
	g_autoptr(GError)  local = NULL;
	LrgMeasuredCurve  *self;
	gsize              length = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);
	data = _lrg_substance_read_file (path, &length, error);
	if (data == NULL)
		return NULL;
	self = lrg_measured_curve_new_from_data (data, (gssize) length, &local);
	if (self == NULL)
		g_set_error (error, LRG_SUBSTANCE_ERROR, LRG_SUBSTANCE_ERROR_PARSE, "%s: %s", path, local->message);
	return self;
}

const gchar *
lrg_measured_curve_get_title (LrgMeasuredCurve *self)
{
	g_return_val_if_fail (LRG_IS_MEASURED_CURVE (self), NULL);
	return self->title;
}

const gchar *
lrg_measured_curve_get_source (LrgMeasuredCurve *self)
{
	g_return_val_if_fail (LRG_IS_MEASURED_CURVE (self), NULL);
	return self->source;
}

const gchar *
lrg_measured_curve_get_note (LrgMeasuredCurve *self)
{
	g_return_val_if_fail (LRG_IS_MEASURED_CURVE (self), NULL);
	return self->note;
}

const gchar *
lrg_measured_curve_get_kind (LrgMeasuredCurve *self)
{
	g_return_val_if_fail (LRG_IS_MEASURED_CURVE (self), NULL);
	return self->kind;
}

const gchar *
lrg_measured_curve_get_material (LrgMeasuredCurve *self)
{
	g_return_val_if_fail (LRG_IS_MEASURED_CURVE (self), NULL);
	return self->material;
}

const LrgSubstancePoint *
lrg_measured_curve_get_points (LrgMeasuredCurve  *self,
                               guint             *out_n_points,
                               const gchar      **out_x,
                               const gchar      **out_x_unit,
                               const gchar      **out_y,
                               const gchar      **out_y_unit)
{
	g_return_val_if_fail (out_n_points != NULL, NULL);
	*out_n_points = 0;
	g_return_val_if_fail (LRG_IS_MEASURED_CURVE (self), NULL);
	*out_n_points = self->points->len;
	if (out_x != NULL)
		*out_x = self->x;
	if (out_x_unit != NULL)
		*out_x_unit = self->x_unit;
	if (out_y != NULL)
		*out_y = self->y;
	if (out_y_unit != NULL)
		*out_y_unit = self->y_unit;
	return (const LrgSubstancePoint *) (gpointer) self->points->data;
}
