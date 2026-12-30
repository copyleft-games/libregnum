/* lrg-gauge-set.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "../graphics/lrg-terrain-asset-private.h"
#include "lrg-gauge-set.h"

#define MOST_GAUGES 64u

typedef struct
{
	gchar    *name;
	LrgGauge *gauge;
	gdouble   at[4];        /* x, y, width, height */
} Placed;

struct _LrgGaugeSet
{
	GObject    parent_instance;
	GPtrArray *gauges;      /* Placed */
	gdouble    size[2];
	GrlColor   back;        /* alpha 0: nothing behind them */
	gfloat     round;       /* the corners of that, in units */
};

G_DEFINE_FINAL_TYPE (LrgGaugeSet, lrg_gauge_set, G_TYPE_OBJECT)

static void
free_placed (gpointer data)
{
	Placed *is = data;

	g_free (is->name);
	g_object_unref (is->gauge);
	g_free (is);
}

/* The distance between numbers that gives a scale some seven of them. */
static gdouble
find_major (gdouble span)
{
	static const gdouble steps[] = { 1.0, 2.0, 5.0, 10.0 };
	const gdouble        wish = span / 8.0;
	const gdouble        ten = pow (10.0, floor (log10 (wish)));
	guint                i;

	for (i = 0; i < G_N_ELEMENTS (steps) - 1; i++)
		if (steps[i] * ten >= 0.999 * wish)
			break;
	return steps[i] * ten;
}

void
lrg_gauge_spec_fit (LrgGaugeSpec              *spec,
                    const LrgMotorVehicleSpec *vehicle)
{
	gdouble limit;

	g_return_if_fail (spec != NULL);
	g_return_if_fail (vehicle != NULL);

	if (spec->shows != LRG_GAUGE_SHOWS_RPM)
		return;
	limit = vehicle->power == LRG_MOTOR_POWER_ELECTRIC ? vehicle->motor.limit_rpm : vehicle->engine.limit_rpm;
	if (!(limit > 0.0))
		return;
	limit *= spec->scale;
	spec->least = 0.0;
	spec->major = find_major (limit);
	/* the needle comes to the end of the red, and not to the pin */
	spec->most = spec->major * ceil (1.04 * limit / spec->major - 1e-9);
	spec->red_above = limit;
	spec->red_below = -1e9;
	spec->minor = 5;
}

static void
lrg_gauge_set_finalize (GObject *object)
{
	g_ptr_array_unref (LRG_GAUGE_SET (object)->gauges);
	G_OBJECT_CLASS (lrg_gauge_set_parent_class)->finalize (object);
}

static void
lrg_gauge_set_class_init (LrgGaugeSetClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_gauge_set_finalize;
}

static void
lrg_gauge_set_init (LrgGaugeSet *self)
{
	self->gauges = g_ptr_array_new_with_free_func (free_placed);
	self->size[0] = self->size[1] = 1.0;
}

LrgGaugeSet *
lrg_gauge_set_new (gdouble width,
                   gdouble height)
{
	LrgGaugeSet *self;

	g_return_val_if_fail (isfinite (width) && width > 0.0, NULL);
	g_return_val_if_fail (isfinite (height) && height > 0.0, NULL);

	self = g_object_new (LRG_TYPE_GAUGE_SET, NULL);
	self->size[0] = width;
	self->size[1] = height;
	return self;
}

void
lrg_gauge_set_add (LrgGaugeSet *self,
                   const gchar *name,
                   LrgGauge    *gauge,
                   gdouble      x,
                   gdouble      y,
                   gdouble      width,
                   gdouble      height)
{
	Placed *is;

	g_return_if_fail (LRG_IS_GAUGE_SET (self));
	g_return_if_fail (LRG_IS_GAUGE (gauge));
	g_return_if_fail (isfinite (x) && isfinite (y));
	g_return_if_fail (isfinite (width) && width > 0.0 && isfinite (height) && height > 0.0);

	is = g_new0 (Placed, 1);
	is->name = g_strdup (name);
	is->gauge = g_object_ref (gauge);
	is->at[0] = x;
	is->at[1] = y;
	is->at[2] = width;
	is->at[3] = height;
	g_ptr_array_add (self->gauges, is);
}

guint
lrg_gauge_set_get_n_gauges (LrgGaugeSet *self)
{
	g_return_val_if_fail (LRG_IS_GAUGE_SET (self), 0);

	return self->gauges->len;
}

LrgGauge *
lrg_gauge_set_get_gauge (LrgGaugeSet *self,
                         guint        index)
{
	g_return_val_if_fail (LRG_IS_GAUGE_SET (self), NULL);

	return index < self->gauges->len ? ((Placed *) g_ptr_array_index (self->gauges, index))->gauge : NULL;
}

LrgGauge *
lrg_gauge_set_find (LrgGaugeSet *self,
                    const gchar *name)
{
	guint i;

	g_return_val_if_fail (LRG_IS_GAUGE_SET (self), NULL);
	g_return_val_if_fail (name != NULL, NULL);

	for (i = 0; i < self->gauges->len; i++)
	{
		const Placed *is = g_ptr_array_index (self->gauges, i);

		if (g_strcmp0 (is->name, name) == 0)
			return is->gauge;
	}
	return NULL;
}

void
lrg_gauge_set_get_size (LrgGaugeSet *self,
                        gdouble     *width,
                        gdouble     *height)
{
	g_return_if_fail (LRG_IS_GAUGE_SET (self));

	if (width != NULL)
		*width = self->size[0];
	if (height != NULL)
		*height = self->size[1];
}

void
lrg_gauge_set_set_reading (LrgGaugeSet         *self,
                           const LrgCarReading *reading)
{
	guint i;

	g_return_if_fail (LRG_IS_GAUGE_SET (self));
	g_return_if_fail (reading != NULL);

	for (i = 0; i < self->gauges->len; i++)
	{
		const Placed *is = g_ptr_array_index (self->gauges, i);
		LrgGaugeSpec  spec;

		lrg_gauge_get_spec (is->gauge, &spec);
		if (spec.shows != LRG_GAUGE_SHOWS_VALUE)
			lrg_gauge_set_value (is->gauge, lrg_gauge_find_value (spec.shows, reading));
	}
}

void
lrg_gauge_set_set_light (LrgGaugeSet *self,
                         gdouble      light)
{
	guint i;

	g_return_if_fail (LRG_IS_GAUGE_SET (self));

	for (i = 0; i < self->gauges->len; i++)
		lrg_gauge_set_light (((Placed *) g_ptr_array_index (self->gauges, i))->gauge, light);
}

gboolean
lrg_gauge_set_step (LrgGaugeSet *self,
                    gdouble      seconds)
{
	gboolean moved = FALSE;
	guint    i;

	g_return_val_if_fail (LRG_IS_GAUGE_SET (self), FALSE);

	for (i = 0; i < self->gauges->len; i++)
		if (lrg_gauge_step (((Placed *) g_ptr_array_index (self->gauges, i))->gauge, seconds))
			moved = TRUE;
	return moved;
}

void
lrg_gauge_set_jump (LrgGaugeSet *self)
{
	guint i;

	g_return_if_fail (LRG_IS_GAUGE_SET (self));

	for (i = 0; i < self->gauges->len; i++)
		lrg_gauge_jump (((Placed *) g_ptr_array_index (self->gauges, i))->gauge);
}

void
lrg_gauge_set_paint (LrgGaugeSet  *self,
                     LrgPaintList *list,
                     gfloat        x,
                     gfloat        y,
                     gfloat        width,
                     gfloat        height)
{
	const gfloat scale = MIN (width / (gfloat) self->size[0], height / (gfloat) self->size[1]);
	guint        i;

	g_return_if_fail (LRG_IS_GAUGE_SET (self));
	g_return_if_fail (list != NULL);

	if (!(scale > 0.0f))
		return;
	x += 0.5f * (width - scale * (gfloat) self->size[0]);
	y += 0.5f * (height - scale * (gfloat) self->size[1]);
	if (self->back.a > 0)
		lrg_paint_list_rect (list, x, y, scale * (gfloat) self->size[0], scale * (gfloat) self->size[1], scale * self->round, &self->back);
	for (i = 0; i < self->gauges->len; i++)
	{
		const Placed *is = g_ptr_array_index (self->gauges, i);

		lrg_gauge_paint (is->gauge, list, x + scale * (gfloat) is->at[0], y + scale * (gfloat) is->at[1], scale * (gfloat) is->at[2], scale * (gfloat) is->at[3]);
	}
}

/* ==========================================================================
 * Files
 * ========================================================================== */

static YamlNode *
find (YamlMapping *map,
      const gchar *key)
{
	return yaml_mapping_has_member (map, key) ? yaml_mapping_get_member (map, key) : NULL;
}

static gboolean
check_keys (TerrainReader      *rd,
            YamlMapping        *map,
            const gchar        *path,
            const gchar *const *known)
{
	guint i;

	for (i = 0; i < yaml_mapping_get_size (map); i++)
		if (!g_strv_contains (known, yaml_mapping_get_key (map, i)))
			return _lrg_terrain_rd_fail (rd, path, "there is no \"%s\" here", yaml_mapping_get_key (map, i));
	return TRUE;
}

static gboolean
read_word (TerrainReader *rd,
           YamlNode      *node,
           const gchar   *path,
           gchar         *out,
           gsize          size)
{
	const gchar *text;

	if (!_lrg_terrain_rd_string (rd, node, path, &text))
		return FALSE;
	if (strlen (text) >= size)
		return _lrg_terrain_rd_fail (rd, path, "at most %u bytes fit", (guint) size - 1);
	g_strlcpy (out, text, size);
	return TRUE;
}

static gboolean
read_gauge (LrgGaugeSet   *self,
            TerrainReader *rd,
            YamlNode      *node,
            guint          index,
            LrgGaugeStyle  style)
{
	static const gchar *const known[] = { "name", "shows", "style", "shape", "at", "scale", "offset", "least", "most", "red_below", "red_above", "major", "minor",
		"start", "sweep", "digits", "lag", "unit", "ends", NULL };
	static const struct
	{
		const gchar *key;
		gsize        at;
	} numbers[] = {
		{ "scale", G_STRUCT_OFFSET (LrgGaugeSpec, scale) }, { "offset", G_STRUCT_OFFSET (LrgGaugeSpec, offset) },
		{ "least", G_STRUCT_OFFSET (LrgGaugeSpec, least) }, { "most", G_STRUCT_OFFSET (LrgGaugeSpec, most) },
		{ "red_below", G_STRUCT_OFFSET (LrgGaugeSpec, red_below) }, { "red_above", G_STRUCT_OFFSET (LrgGaugeSpec, red_above) },
		{ "major", G_STRUCT_OFFSET (LrgGaugeSpec, major) }, { "start", G_STRUCT_OFFSET (LrgGaugeSpec, start) },
		{ "sweep", G_STRUCT_OFFSET (LrgGaugeSpec, sweep) }, { "lag", G_STRUCT_OFFSET (LrgGaugeSpec, lag) }
	};
	g_autofree gchar    *path = g_strdup_printf ("/gauges[%u]", index);
	g_autoptr(LrgGauge)  gauge = NULL;
	g_autoptr(GError)    wrong = NULL;
	YamlMapping         *map;
	LrgGaugeSpec         spec;
	gint                 shows, shape, own_style = (gint) style;
	gfloat               at[4], number;
	guint                i;
	const gchar         *name = NULL;

	if (!_lrg_terrain_rd_mapping (rd, node, path, &map) || !check_keys (rd, map, path, known))
		return FALSE;
	if (find (map, "shows") == NULL)
		return _lrg_terrain_rd_fail (rd, path, "a gauge says what it \"shows\"");
	if (find (map, "at") == NULL)
		return _lrg_terrain_rd_fail (rd, path, "a gauge says where it is: \"at\": [x, y, width, height]");
	if (!_lrg_terrain_rd_enum (rd, find (map, "shows"), path, LRG_TYPE_GAUGE_SHOWS, &shows) ||
	    (find (map, "style") != NULL && !_lrg_terrain_rd_enum (rd, find (map, "style"), path, LRG_TYPE_GAUGE_STYLE, &own_style)) ||
	    !_lrg_terrain_rd_numbers (rd, find (map, "at"), path, 4, 4, at, NULL) ||
	    (find (map, "name") != NULL && !_lrg_terrain_rd_string (rd, find (map, "name"), path, &name)))
		return FALSE;
	if (!(at[2] > 0.0f) || !(at[3] > 0.0f))
		return _lrg_terrain_rd_fail (rd, path, "its width and height are more than 0");
	lrg_gauge_spec_init (&spec, (LrgGaugeShows) shows, (LrgGaugeStyle) own_style);
	shape = (gint) spec.shape;
	if (find (map, "shape") != NULL && !_lrg_terrain_rd_enum (rd, find (map, "shape"), path, LRG_TYPE_GAUGE_SHAPE, &shape))
		return FALSE;
	spec.shape = (LrgGaugeShape) shape;
	for (i = 0; i < G_N_ELEMENTS (numbers); i++)
	{
		YamlNode *is = find (map, numbers[i].key);

		if (is == NULL)
			continue;
		if (!_lrg_terrain_rd_number (rd, is, path, -1e9, 1e9, &number))
			return FALSE;
		G_STRUCT_MEMBER (gdouble, &spec, numbers[i].at) = g_ascii_strtod (yaml_node_get_scalar (is), NULL);
	}
	if ((find (map, "minor") != NULL && !_lrg_terrain_rd_uint (rd, find (map, "minor"), path, 1, 20, &spec.minor)) ||
	    (find (map, "digits") != NULL && !_lrg_terrain_rd_uint (rd, find (map, "digits"), path, 0, 3, &spec.digits)) ||
	    (find (map, "unit") != NULL && !read_word (rd, find (map, "unit"), path, spec.unit, sizeof spec.unit)))
		return FALSE;
	/* another range has other numbers on it */
	if ((find (map, "least") != NULL || find (map, "most") != NULL) && find (map, "major") == NULL && spec.most > spec.least)
		spec.major = find_major (spec.most - spec.least);
	if (find (map, "ends") != NULL)
	{
		YamlSequence *list;

		if (!_lrg_terrain_rd_sequence (rd, find (map, "ends"), path, &list))
			return FALSE;
		if (yaml_sequence_get_length (list) != 2)
			return _lrg_terrain_rd_fail (rd, path, "\"ends\" are two words");
		for (i = 0; i < 2; i++)
			if (!read_word (rd, yaml_sequence_get_element (list, i), path, spec.ends[i], sizeof spec.ends[i]))
				return FALSE;
	}
	gauge = lrg_gauge_new (&spec, &wrong);
	if (gauge == NULL)
		return _lrg_terrain_rd_fail (rd, path, "%s", wrong->message);
	lrg_gauge_set_add (self, name, gauge, (gdouble) at[0], (gdouble) at[1], (gdouble) at[2], (gdouble) at[3]);
	return TRUE;
}

static gboolean
read_set (LrgGaugeSet   *self,
          TerrainReader *rd,
          YamlNode      *root)
{
	static const gchar *const known[] = { "size", "style", "back", "corner", "gauges", NULL };
	YamlMapping              *map;
	YamlSequence             *list;
	gfloat                    size[2], back[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
	gint                      style = LRG_GAUGE_STYLE_CLASSIC;
	guint                     i, n;

	if (!_lrg_terrain_rd_mapping (rd, root, "/", &map) || !check_keys (rd, map, "/", known))
		return FALSE;
	if (find (map, "size") == NULL || find (map, "gauges") == NULL)
		return _lrg_terrain_rd_fail (rd, "/", "a set has a \"size\" and \"gauges\"");
	if (!_lrg_terrain_rd_numbers (rd, find (map, "size"), "/size", 2, 2, size, NULL))
		return FALSE;
	if (!(size[0] > 0.0f) || !(size[1] > 0.0f))
		return _lrg_terrain_rd_fail (rd, "/size", "both are more than 0");
	self->size[0] = (gdouble) size[0];
	self->size[1] = (gdouble) size[1];
	if (find (map, "style") != NULL && !_lrg_terrain_rd_enum (rd, find (map, "style"), "/style", LRG_TYPE_GAUGE_STYLE, &style))
		return FALSE;
	if (find (map, "back") != NULL)
	{
		if (!_lrg_terrain_rd_numbers (rd, find (map, "back"), "/back", 3, 4, back, NULL))
			return FALSE;
		for (i = 0; i < 4; i++)
			if (!(back[i] >= 0.0f && back[i] <= 1.0f))
				return _lrg_terrain_rd_fail (rd, "/back", "colours go from 0 to 1");
		self->back.r = (guint8) (255.0f * back[0] + 0.5f);
		self->back.g = (guint8) (255.0f * back[1] + 0.5f);
		self->back.b = (guint8) (255.0f * back[2] + 0.5f);
		self->back.a = (guint8) (255.0f * back[3] + 0.5f);
	}
	if (find (map, "corner") != NULL && !_lrg_terrain_rd_number (rd, find (map, "corner"), "/corner", 0.0, 1e6, &self->round))
		return FALSE;
	if (!_lrg_terrain_rd_sequence (rd, find (map, "gauges"), "/gauges", &list))
		return FALSE;
	n = yaml_sequence_get_length (list);
	if (n < 1 || n > MOST_GAUGES)
		return _lrg_terrain_rd_fail (rd, "/gauges", "a set has 1 to %u gauges", MOST_GAUGES);
	for (i = 0; i < n; i++)
		if (!read_gauge (self, rd, yaml_sequence_get_element (list, i), i, (LrgGaugeStyle) style))
			return FALSE;
	return TRUE;
}

LrgGaugeSet *
lrg_gauge_set_new_from_data (const gchar  *data,
                             gssize        length,
                             const gchar  *source,
                             GError      **error)
{
	g_autoptr(LrgGaugeSet) self = NULL;
	g_autoptr(YamlParser)  parser = yaml_parser_new ();
	g_autoptr(GError)      local = NULL;
	TerrainReader          rd;

	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	rd.source = source != NULL ? source : "<data>";
	rd.domain = LRG_GAUGE_ERROR;
	rd.code = LRG_GAUGE_ERROR_FILE;
	rd.error = error;
	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_GAUGE_ERROR, LRG_GAUGE_ERROR_FILE, "%s: %s", rd.source, local->message);
		return NULL;
	}
	self = g_object_new (LRG_TYPE_GAUGE_SET, NULL);
	if (!read_set (self, &rd, yaml_parser_get_root (parser)))
		return NULL;
	return g_steal_pointer (&self);
}

LrgGaugeSet *
lrg_gauge_set_new_from_file (const gchar  *path,
                             GError      **error)
{
	g_autofree gchar *data = NULL;
	gsize             length;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &data, &length, error))
		return NULL;
	return lrg_gauge_set_new_from_data (data, (gssize) length, path, error);
}

/* ==========================================================================
 * The widget
 * ========================================================================== */

struct _LrgGaugePanel
{
	LrgWidget    parent_instance;
	LrgGaugeSet *set;
};

G_DEFINE_FINAL_TYPE (LrgGaugePanel, lrg_gauge_panel, LRG_TYPE_WIDGET)

enum
{
	PROP_0,
	PROP_SET,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
lrg_gauge_panel_paint (LrgWidget    *widget,
                       LrgPaintList *list)
{
	LrgGaugePanel *self = LRG_GAUGE_PANEL (widget);

	if (self->set != NULL)
		lrg_gauge_set_paint (self->set, list, lrg_widget_get_world_x (widget), lrg_widget_get_world_y (widget), lrg_widget_get_width (widget),
		                     lrg_widget_get_height (widget));
}

static gboolean
lrg_gauge_panel_step (LrgWidget *widget,
                      gfloat     seconds)
{
	LrgGaugePanel *self = LRG_GAUGE_PANEL (widget);

	return self->set != NULL && lrg_gauge_set_step (self->set, (gdouble) seconds);
}

static void
lrg_gauge_panel_measure (LrgWidget *widget,
                         gfloat    *width,
                         gfloat    *height)
{
	LrgGaugePanel *self = LRG_GAUGE_PANEL (widget);
	gfloat         wide = 480.0f, high = 160.0f;

	/* 160 high unless somebody says otherwise */
	if (self->set != NULL)
		wide = high * (gfloat) (self->set->size[0] / self->set->size[1]);
	if (width != NULL)
		*width = wide;
	if (height != NULL)
		*height = high;
}

static void
lrg_gauge_panel_get_property (GObject    *object,
                              guint       id,
                              GValue     *value,
                              GParamSpec *pspec)
{
	if (id == PROP_SET)
		g_value_set_object (value, LRG_GAUGE_PANEL (object)->set);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
}

static void
lrg_gauge_panel_set_property (GObject      *object,
                              guint         id,
                              const GValue *value,
                              GParamSpec   *pspec)
{
	if (id == PROP_SET)
		lrg_gauge_panel_set_set (LRG_GAUGE_PANEL (object), g_value_get_object (value));
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
}

static void
lrg_gauge_panel_dispose (GObject *object)
{
	g_clear_object (&LRG_GAUGE_PANEL (object)->set);
	G_OBJECT_CLASS (lrg_gauge_panel_parent_class)->dispose (object);
}

static void
lrg_gauge_panel_class_init (LrgGaugePanelClass *klass)
{
	GObjectClass   *object_class = G_OBJECT_CLASS (klass);
	LrgWidgetClass *widget_class = LRG_WIDGET_CLASS (klass);

	object_class->get_property = lrg_gauge_panel_get_property;
	object_class->set_property = lrg_gauge_panel_set_property;
	object_class->dispose = lrg_gauge_panel_dispose;
	widget_class->paint = lrg_gauge_panel_paint;
	widget_class->step = lrg_gauge_panel_step;
	widget_class->measure = lrg_gauge_panel_measure;
	/**
	 * LrgGaugePanel:set:
	 *
	 * The gauges.
	 *
	 * Since: 0.48
	 */
	properties[PROP_SET] = g_param_spec_object ("set", NULL, "Gauges", LRG_TYPE_GAUGE_SET, G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_gauge_panel_init (LrgGaugePanel *self)
{
	(void) self;
}

LrgGaugePanel *
lrg_gauge_panel_new (LrgGaugeSet *set)
{
	g_return_val_if_fail (set == NULL || LRG_IS_GAUGE_SET (set), NULL);

	return g_object_new (LRG_TYPE_GAUGE_PANEL, "set", set, NULL);
}

LrgGaugeSet *
lrg_gauge_panel_get_set (LrgGaugePanel *self)
{
	g_return_val_if_fail (LRG_IS_GAUGE_PANEL (self), NULL);

	return self->set;
}

void
lrg_gauge_panel_set_set (LrgGaugePanel *self,
                         LrgGaugeSet   *set)
{
	g_return_if_fail (LRG_IS_GAUGE_PANEL (self));
	g_return_if_fail (set == NULL || LRG_IS_GAUGE_SET (set));

	if (g_set_object (&self->set, set))
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SET]);
}
