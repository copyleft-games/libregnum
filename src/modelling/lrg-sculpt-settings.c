/* lrg-sculpt-settings.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSculptSettings and LrgSculptStroke.  YAML and the bytes of a stroke
 * are written from the list of properties, so a new property needs no code
 * for either.
 */

#include "config.h"

#include <math.h>
#include <string.h>
#include <yaml-glib.h>

#include "lrg-sculpt-settings.h"
#include "lrg-sculpt-settings-private.h"
#include "../core/lrg-data-loader.h"
#include "../graphics/lrg-terrain-asset-private.h"

#define MAX_ALPHA (4096)

/* limits of a stroke read from bytes */
#define MAX_SEGMENTS (4096)
#define STROKE_FORMAT (1)
#define DAB_FLOATS (11)

G_DEFINE_FINAL_TYPE (LrgSculptSettings, lrg_sculpt_settings, G_TYPE_OBJECT)
G_DEFINE_FINAL_TYPE (LrgSculptStroke, lrg_sculpt_stroke, G_TYPE_OBJECT)

enum
{
	PROP_0,
	PROP_NAME,
	PROP_BRUSH,
	PROP_RADIUS,
	PROP_STRENGTH,
	PROP_FALLOFF,
	PROP_SYMMETRY,
	PROP_RADIAL_COUNT,
	PROP_RADIAL_AXIS,
	PROP_FRONT_ONLY,
	PROP_ONE_SET,
	PROP_SPACING,
	PROP_STABILIZER,
	PROP_AUTO_SMOOTH,
	PROP_PLANE_OFFSET,
	PROP_HEIGHT,
	PROP_COLOR_R,
	PROP_COLOR_G,
	PROP_COLOR_B,
	PROP_COLOR_A,
	PROP_FACE_SET,
	PROP_ALPHA,
	PROP_ALPHA_SCALE,
	PROP_ALPHA_ANGLE,
	PROP_ALPHA_FOLLOW,
	PROP_SIZE_PRESSURE,
	PROP_STRENGTH_PRESSURE,
	PROP_PRESSURE_CURVE,
	PROP_DETAIL,
	PROP_DETAIL_MODE,
	PROP_MAX_VERTICES,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

G_STATIC_ASSERT (sizeof (LrgSculptDab) == (DAB_FLOATS + 1) * 4);

GType
lrg_sculpt_detail_mode_get_type (void)
{
	static gsize type_id = 0;
	static const GEnumValue values[] = {
		{ LRG_SCULPT_DETAIL_BOTH, "LRG_SCULPT_DETAIL_BOTH", "both" },
		{ LRG_SCULPT_DETAIL_REFINE, "LRG_SCULPT_DETAIL_REFINE", "refine" },
		{ LRG_SCULPT_DETAIL_COARSEN, "LRG_SCULPT_DETAIL_COARSEN", "coarsen" },
		{ 0, NULL, NULL }
	};

	if (g_once_init_enter (&type_id))
	{
		GType id = g_enum_register_static (g_intern_static_string ("LrgSculptDetailMode"), values);

		g_once_init_leave (&type_id, id);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * Properties
 * ========================================================================== */

/* The field of a property that is stored as it is. */
static gpointer
field_of (LrgSculptSettings *self,
          guint              id)
{
	switch (id)
	{
	case PROP_NAME:              return &self->name;
	case PROP_BRUSH:             return &self->brush;
	case PROP_RADIUS:            return &self->radius;
	case PROP_STRENGTH:          return &self->strength;
	case PROP_FALLOFF:           return &self->falloff;
	case PROP_SYMMETRY:          return &self->symmetry;
	case PROP_RADIAL_COUNT:      return &self->radial_count;
	case PROP_RADIAL_AXIS:       return &self->radial_axis;
	case PROP_FRONT_ONLY:        return &self->front_only;
	case PROP_ONE_SET:           return &self->one_set;
	case PROP_SPACING:           return &self->spacing;
	case PROP_STABILIZER:        return &self->stabilizer;
	case PROP_AUTO_SMOOTH:       return &self->auto_smooth;
	case PROP_PLANE_OFFSET:      return &self->plane_offset;
	case PROP_HEIGHT:            return &self->height;
	case PROP_COLOR_R:           return &self->color[0];
	case PROP_COLOR_G:           return &self->color[1];
	case PROP_COLOR_B:           return &self->color[2];
	case PROP_COLOR_A:           return &self->color[3];
	case PROP_FACE_SET:          return &self->face_set;
	case PROP_ALPHA:             return &self->alpha;
	case PROP_ALPHA_SCALE:       return &self->alpha_scale;
	case PROP_ALPHA_ANGLE:       return &self->alpha_angle;
	case PROP_ALPHA_FOLLOW:      return &self->alpha_follow;
	case PROP_SIZE_PRESSURE:     return &self->size_pressure;
	case PROP_STRENGTH_PRESSURE: return &self->strength_pressure;
	case PROP_PRESSURE_CURVE:    return &self->pressure_curve;
	case PROP_DETAIL:            return &self->detail;
	case PROP_DETAIL_MODE:       return &self->detail_mode;
	case PROP_MAX_VERTICES:      return &self->max_vertices;
	default:                     return NULL;
	}
}

/* Reads "0, 0.3, 1".  FALSE when it is not a list of 2 to 32 numbers from 0
 * to 1. */
static gboolean
parse_curve (const gchar *text,
             gfloat      *out,
             guint       *n)
{
	*n = 0;
	if (text == NULL || *text == '\0')
		return TRUE;
	for (;;)
	{
		gchar   *end = NULL;
		gdouble  value = g_ascii_strtod (text, &end);

		if (end == text || !(value >= 0.0 && value <= 1.0) || *n == LRG_SCULPT_MAX_CURVE)
			return FALSE;
		out[(*n)++] = (gfloat) value;
		while (*end == ' ')
			end++;
		if (*end == '\0')
			return *n >= 2;
		if (*end != ',')
			return FALSE;
		text = end + 1;
	}
}

static void
lrg_sculpt_settings_get_property (GObject    *object,
                                  guint       id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	gpointer field = field_of (LRG_SCULPT_SETTINGS (object), id);

	if (field == NULL)
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
	else if (G_IS_PARAM_SPEC_FLOAT (pspec))
		g_value_set_float (value, *(gfloat *) field);
	else if (G_IS_PARAM_SPEC_UINT (pspec))
		g_value_set_uint (value, *(guint *) field);
	else if (G_IS_PARAM_SPEC_BOOLEAN (pspec))
		g_value_set_boolean (value, *(gboolean *) field);
	else if (G_IS_PARAM_SPEC_ENUM (pspec))
		g_value_set_enum (value, *(gint *) field);
	else if (G_IS_PARAM_SPEC_FLAGS (pspec))
		g_value_set_flags (value, *(guint *) field);
	else
		g_value_set_string (value, *(gchar **) field);
}

static void
lrg_sculpt_settings_set_property (GObject      *object,
                                  guint         id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgSculptSettings *self = LRG_SCULPT_SETTINGS (object);
	gpointer           field = field_of (self, id);

	if (field == NULL)
	{
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, id, pspec);
		return;
	}
	if (G_IS_PARAM_SPEC_FLOAT (pspec))
	{
		gfloat number = g_value_get_float (value);

		g_return_if_fail (isfinite (number));
		if (*(gfloat *) field == number)
			return;
		*(gfloat *) field = number;
	}
	else if (G_IS_PARAM_SPEC_STRING (pspec))
	{
		const gchar *text = g_value_get_string (value);

		if (id == PROP_PRESSURE_CURVE)
		{
			gfloat curve[LRG_SCULPT_MAX_CURVE];
			guint  n;

			g_return_if_fail (parse_curve (text, curve, &n));
			memcpy (self->curve, curve, sizeof curve);
			self->n_curve = n;
		}
		if (!g_set_str ((gchar **) field, text))
			return;
	}
	else
	{
		/* all others are an int wide */
		gint number;

		if (G_IS_PARAM_SPEC_UINT (pspec))
			number = (gint) g_value_get_uint (value);
		else if (G_IS_PARAM_SPEC_BOOLEAN (pspec))
			number = !!g_value_get_boolean (value);
		else if (G_IS_PARAM_SPEC_ENUM (pspec))
			number = g_value_get_enum (value);
		else
			number = (gint) g_value_get_flags (value);
		if (*(gint *) field == number)
			return;
		*(gint *) field = number;
	}
	self->serial++;
	g_object_notify_by_pspec (object, pspec);
}

static void
lrg_sculpt_settings_finalize (GObject *object)
{
	LrgSculptSettings *self = LRG_SCULPT_SETTINGS (object);

	g_free (self->name);
	g_free (self->alpha);
	g_free (self->alpha_values);
	g_free (self->pressure_curve);

	G_OBJECT_CLASS (lrg_sculpt_settings_parent_class)->finalize (object);
}

static GParamSpec *
number (const gchar *name,
        const gchar *blurb,
        gfloat       min,
        gfloat       max,
        gfloat       standard)
{
	return g_param_spec_float (name, NULL, blurb, min, max, standard,
	                           G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
}

static GParamSpec *
toggle (const gchar *name,
        const gchar *blurb,
        gboolean     standard)
{
	return g_param_spec_boolean (name, NULL, blurb, standard,
	                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY);
}

static void
lrg_sculpt_settings_class_init (LrgSculptSettingsClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;

	object_class->finalize = lrg_sculpt_settings_finalize;
	object_class->get_property = lrg_sculpt_settings_get_property;
	object_class->set_property = lrg_sculpt_settings_set_property;

	/**
	 * LrgSculptSettings:name:
	 *
	 * What a preset is called.
	 *
	 * Since: 0.34
	 */
	properties[PROP_NAME] = g_param_spec_string ("name", NULL, "Name", NULL, rw);

	/**
	 * LrgSculptSettings:brush:
	 *
	 * What the brush does.
	 *
	 * Since: 0.34
	 */
	properties[PROP_BRUSH] =
		g_param_spec_enum ("brush", NULL, "Brush", LRG_TYPE_SCULPT_BRUSH, LRG_SCULPT_BRUSH_DRAW, rw);

	/**
	 * LrgSculptSettings:radius:
	 *
	 * The radius in units of the mesh.
	 *
	 * Since: 0.34
	 */
	properties[PROP_RADIUS] = number ("radius", "Radius", 1e-6f, 1e6f, 1.0f);

	/**
	 * LrgSculptSettings:strength:
	 *
	 * How much one dab does, see lrg_mesh_sculpt_set_strength().
	 *
	 * Since: 0.34
	 */
	properties[PROP_STRENGTH] = number ("strength", "Strength", -1.0f, 1.0f, 0.5f);

	/**
	 * LrgSculptSettings:falloff:
	 *
	 * How the effect fades to the edge.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FALLOFF] =
		g_param_spec_enum ("falloff", NULL, "Falloff", LRG_TYPE_SCULPT_FALLOFF, LRG_SCULPT_FALLOFF_SMOOTH, rw);

	/**
	 * LrgSculptSettings:symmetry:
	 *
	 * The planes the brush is mirrored in.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SYMMETRY] =
		g_param_spec_flags ("symmetry", NULL, "Mirror planes", LRG_TYPE_SCULPT_SYMMETRY, 0, rw);

	/**
	 * LrgSculptSettings:radial-count:
	 *
	 * How often the brush repeats around #LrgSculptSettings:radial-axis,
	 * a line through the origin.
	 *
	 * Since: 0.34
	 */
	properties[PROP_RADIAL_COUNT] =
		g_param_spec_uint ("radial-count", NULL, "Repeats around the axis", 1, LRG_SCULPT_MAX_RADIAL, 1, rw);

	/**
	 * LrgSculptSettings:radial-axis:
	 *
	 * 0 for X, 1 for Y, 2 for Z.
	 *
	 * Since: 0.34
	 */
	properties[PROP_RADIAL_AXIS] =
		g_param_spec_uint ("radial-axis", NULL, "Axis of the repeats", 0, 2, 1, rw);

	/**
	 * LrgSculptSettings:front-only:
	 *
	 * Leaves surfaces that face the other way alone.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FRONT_ONLY] = toggle ("front-only", "Leave the far side alone", FALSE);

	/**
	 * LrgSculptSettings:one-set:
	 *
	 * Only changes the face set the stroke began on.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ONE_SET] = toggle ("one-set", "Stay on one face set", FALSE);

	/**
	 * LrgSculptSettings:spacing:
	 *
	 * Distance between the dabs of a stroke, in radii.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SPACING] = number ("spacing", "Distance of dabs in radii", 0.01f, 10.0f, 0.25f);

	/**
	 * LrgSculptSettings:stabilizer:
	 *
	 * The brush is pulled behind the hand on a string of this many radii,
	 * which takes the shaking out of a line.  For
	 * lrg_mesh_sculpt_stroke_to().
	 *
	 * Since: 0.34
	 */
	properties[PROP_STABILIZER] = number ("stabilizer", "Length of the string in radii", 0.0f, 10.0f, 0.0f);

	/**
	 * LrgSculptSettings:auto-smooth:
	 *
	 * Smooths this much after every dab, for brushes that move the surface.
	 *
	 * Since: 0.34
	 */
	properties[PROP_AUTO_SMOOTH] = number ("auto-smooth", "Smoothing after a dab", 0.0f, 1.0f, 0.0f);

	/**
	 * LrgSculptSettings:plane-offset:
	 *
	 * Moves the plane of clay, clay strips, scrape, fill and flatten out
	 * along the normal, in radii.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PLANE_OFFSET] = number ("plane-offset", "Offset of the plane in radii", -1.0f, 1.0f, 0.0f);

	/**
	 * LrgSculptSettings:height:
	 *
	 * How high the layer brush builds, in units of the mesh.  0 is a tenth
	 * of the radius.
	 *
	 * Since: 0.34
	 */
	properties[PROP_HEIGHT] = number ("height", "Height of a layer", 0.0f, 1e6f, 0.0f);

	/**
	 * LrgSculptSettings:color-r:
	 *
	 * Red of the paint brush, linear.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COLOR_R] = number ("color-r", "Red", 0.0f, 1.0f, 1.0f);

	/**
	 * LrgSculptSettings:color-g:
	 *
	 * Green of the paint brush, linear.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COLOR_G] = number ("color-g", "Green", 0.0f, 1.0f, 1.0f);

	/**
	 * LrgSculptSettings:color-b:
	 *
	 * Blue of the paint brush, linear.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COLOR_B] = number ("color-b", "Blue", 0.0f, 1.0f, 1.0f);

	/**
	 * LrgSculptSettings:color-a:
	 *
	 * Alpha the paint brush leaves.
	 *
	 * Since: 0.34
	 */
	properties[PROP_COLOR_A] = number ("color-a", "Alpha", 0.0f, 1.0f, 1.0f);

	/**
	 * LrgSculptSettings:face-set:
	 *
	 * The number the face set brush gives triangles.
	 *
	 * Since: 0.34
	 */
	properties[PROP_FACE_SET] =
		g_param_spec_uint ("face-set", NULL, "Face set to paint", 0, G_MAXINT, 1, rw);

	/**
	 * LrgSculptSettings:alpha:
	 *
	 * File name of the picture of the brush, see
	 * lrg_sculpt_settings_load_alpha().
	 *
	 * Since: 0.34
	 */
	properties[PROP_ALPHA] = g_param_spec_string ("alpha", NULL, "Picture file", NULL, rw);

	/**
	 * LrgSculptSettings:alpha-scale:
	 *
	 * Size of the picture: at 1 it just covers the brush, smaller repeats.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ALPHA_SCALE] = number ("alpha-scale", "Size of the picture", 0.01f, 100.0f, 1.0f);

	/**
	 * LrgSculptSettings:alpha-angle:
	 *
	 * Turns the picture, in degrees.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ALPHA_ANGLE] = number ("alpha-angle", "Angle of the picture", -360.0f, 360.0f, 0.0f);

	/**
	 * LrgSculptSettings:alpha-follow:
	 *
	 * Turns the picture with the direction of the stroke.
	 *
	 * Since: 0.34
	 */
	properties[PROP_ALPHA_FOLLOW] = toggle ("alpha-follow", "Turn with the stroke", FALSE);

	/**
	 * LrgSculptSettings:size-pressure:
	 *
	 * How much a light touch of a pen makes the brush smaller, 0 not at all.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SIZE_PRESSURE] = number ("size-pressure", "Pressure on the radius", 0.0f, 1.0f, 0.0f);

	/**
	 * LrgSculptSettings:strength-pressure:
	 *
	 * How much a light touch of a pen makes the brush weaker.  A mouse
	 * always presses fully.
	 *
	 * Since: 0.34
	 */
	properties[PROP_STRENGTH_PRESSURE] =
		number ("strength-pressure", "Pressure on the strength", 0.0f, 1.0f, 1.0f);

	/**
	 * LrgSculptSettings:pressure-curve:
	 *
	 * What a pressure counts as: 2 to 32 numbers from 0 to 1 with commas,
	 * evenly spaced over the pressures 0 to 1.  Empty for a straight line.
	 *
	 * Since: 0.34
	 */
	properties[PROP_PRESSURE_CURVE] = g_param_spec_string ("pressure-curve", NULL, "Pressure curve", NULL, rw);

	/**
	 * LrgSculptSettings:detail:
	 *
	 * The length of the edges the brush leaves behind, in units of the
	 * mesh: longer ones are cut, much shorter ones joined.  0 changes no
	 * triangles.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DETAIL] = number ("detail", "Length of edges, 0 for off", 0.0f, 1e6f, 0.0f);

	/**
	 * LrgSculptSettings:detail-mode:
	 *
	 * Whether detail is added, taken away or both.
	 *
	 * Since: 0.34
	 */
	properties[PROP_DETAIL_MODE] =
		g_param_spec_enum ("detail-mode", NULL, "Add or take away", LRG_TYPE_SCULPT_DETAIL_MODE,
		                   LRG_SCULPT_DETAIL_BOTH, rw);

	/**
	 * LrgSculptSettings:max-vertices:
	 *
	 * Detail stops being added when the mesh has this many vertices.
	 *
	 * Since: 0.34
	 */
	properties[PROP_MAX_VERTICES] =
		g_param_spec_uint ("max-vertices", NULL, "Most vertices", 0, 100000000, 2000000, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_sculpt_settings_init (LrgSculptSettings *self)
{
	guint i;

	for (i = PROP_0 + 1; i < N_PROPS; i++)
	{
		const GValue *value = g_param_spec_get_default_value (properties[i]);
		gpointer      field = field_of (self, i);

		if (G_VALUE_HOLDS_FLOAT (value))
			*(gfloat *) field = g_value_get_float (value);
		else if (G_VALUE_HOLDS_UINT (value))
			*(guint *) field = g_value_get_uint (value);
		else if (G_VALUE_HOLDS_ENUM (value))
			*(gint *) field = g_value_get_enum (value);
	}
}

LrgSculptSettings *
lrg_sculpt_settings_new (void)
{
	return (LrgSculptSettings *) g_object_new (LRG_TYPE_SCULPT_SETTINGS, NULL);
}

LrgSculptSettings *
lrg_sculpt_settings_new_for_brush (LrgSculptBrush brush)
{
	LrgSculptSettings *self = lrg_sculpt_settings_new ();

	g_return_val_if_fail ((guint) brush < LRG_SCULPT_N_BRUSHES, self);

	self->brush = (gint) brush;
	switch (brush)
	{
	case LRG_SCULPT_BRUSH_CLAY_STRIPS:
		self->spacing = 0.12f;
		self->auto_smooth = 0.05f;
		break;
	case LRG_SCULPT_BRUSH_CLAY:
	case LRG_SCULPT_BRUSH_SCRAPE:
	case LRG_SCULPT_BRUSH_FILL:
	case LRG_SCULPT_BRUSH_FLATTEN:
		self->spacing = 0.12f;
		break;
	case LRG_SCULPT_BRUSH_LAYER:
	case LRG_SCULPT_BRUSH_FACE_SET:
		self->falloff = LRG_SCULPT_FALLOFF_CONSTANT;
		self->strength = 1.0f;
		break;
	case LRG_SCULPT_BRUSH_CREASE:
	case LRG_SCULPT_BRUSH_PINCH:
		self->spacing = 0.1f;
		self->falloff = LRG_SCULPT_FALLOFF_SHARP;
		break;
	case LRG_SCULPT_BRUSH_SNAKE_HOOK:
		self->spacing = 0.1f;
		self->strength = 1.0f;
		break;
	case LRG_SCULPT_BRUSH_GRAB:
	case LRG_SCULPT_BRUSH_ELASTIC_GRAB:
	case LRG_SCULPT_BRUSH_THUMB:
	case LRG_SCULPT_BRUSH_TWIST:
	case LRG_SCULPT_BRUSH_MASK:
	case LRG_SCULPT_BRUSH_PAINT:
		self->strength = 1.0f;
		break;
	case LRG_SCULPT_BRUSH_DRAW:
	case LRG_SCULPT_BRUSH_INFLATE:
	case LRG_SCULPT_BRUSH_BLOB:
	case LRG_SCULPT_BRUSH_SMOOTH:
	case LRG_SCULPT_BRUSH_SURFACE_SMOOTH:
	default:
		break;
	}
	return self;
}

LrgSculptSettings *
lrg_sculpt_settings_copy (LrgSculptSettings *self)
{
	LrgSculptSettings *copy = lrg_sculpt_settings_new ();
	guint              i;

	g_return_val_if_fail (LRG_IS_SCULPT_SETTINGS (self), copy);

	for (i = PROP_0 + 1; i < N_PROPS; i++)
	{
		if (G_IS_PARAM_SPEC_STRING (properties[i]))
			g_set_str ((gchar **) field_of (copy, i), *(gchar **) field_of (self, i));
		else
			memcpy (field_of (copy, i), field_of (self, i), sizeof (gint));
	}
	memcpy (copy->curve, self->curve, sizeof self->curve);
	copy->n_curve = self->n_curve;
	if (self->alpha_values != NULL)
		lrg_sculpt_settings_set_alpha (copy, self->alpha_values, (gsize) self->alpha_width * self->alpha_height,
		                               self->alpha_width);
	return copy;
}

gfloat
_lrg_sculpt_settings_pressure (LrgSculptSettings *self,
                               gfloat             pressure)
{
	gfloat at;
	guint  i;

	pressure = CLAMP (pressure, 0.0f, 1.0f);
	if (self->n_curve < 2)
		return pressure;
	at = pressure * (gfloat) (self->n_curve - 1);
	i = MIN ((guint) at, self->n_curve - 2);
	return self->curve[i] + (self->curve[i + 1] - self->curve[i]) * (at - (gfloat) i);
}

/* ==========================================================================
 * Alpha
 * ========================================================================== */

gboolean
lrg_sculpt_settings_set_alpha (LrgSculptSettings *self,
                               const guint8      *values,
                               gsize              n_values,
                               guint              width)
{
	guint8 *copy;

	g_return_val_if_fail (LRG_IS_SCULPT_SETTINGS (self), FALSE);

	if (values != NULL && (width == 0 || width > MAX_ALPHA || n_values == 0 || n_values % width != 0 ||
	                       n_values / width > MAX_ALPHA))
		return FALSE;
	copy = values != NULL ? (guint8 *) g_memdup2 (values, n_values) : NULL;
	g_free (self->alpha_values);
	self->alpha_values = copy;
	self->alpha_width = copy != NULL ? width : 0;
	self->alpha_height = copy != NULL ? (guint) (n_values / width) : 0;
	self->serial++;
	return TRUE;
}

const guint8 *
lrg_sculpt_settings_get_alpha (LrgSculptSettings *self,
                               gsize             *n_values,
                               guint             *width)
{
	if (n_values != NULL)
		*n_values = 0;
	if (width != NULL)
		*width = 0;
	g_return_val_if_fail (LRG_IS_SCULPT_SETTINGS (self), NULL);

	if (n_values != NULL)
		*n_values = (gsize) self->alpha_width * self->alpha_height;
	if (width != NULL)
		*width = self->alpha_width;
	return self->alpha_values;
}

gboolean
lrg_sculpt_settings_load_alpha (LrgSculptSettings  *self,
                                const gchar        *directory,
                                GError            **error)
{
	g_autofree gchar  *path = NULL;
	g_autofree guint8 *values = NULL;
	TerrainImage       image;
	gsize              n;
	gsize              i;

	g_return_val_if_fail (LRG_IS_SCULPT_SETTINGS (self), FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	if (self->alpha == NULL || *self->alpha == '\0')
		return TRUE;
	path = directory != NULL && !g_path_is_absolute (self->alpha) ? g_build_filename (directory, self->alpha, NULL)
	                                                              : g_strdup (self->alpha);
	memset (&image, 0, sizeof image);
	if (!_lrg_terrain_png_load (path, &image, error))
		return FALSE;
	n = (gsize) image.width * image.height;
	values = (guint8 *) g_malloc (MAX (n, 1));
	for (i = 0; i < n; i++)
	{
		guint   x = (guint) (i % image.width);
		guint   y = (guint) (i / image.width);
		guint32 sum = _lrg_terrain_image_get16 (&image, x, y, 0);

		if (image.channels >= 3)
			sum = (sum * 54 + _lrg_terrain_image_get16 (&image, x, y, 1) * 183u +
			       _lrg_terrain_image_get16 (&image, x, y, 2) * 19u) / 256;
		values[i] = (guint8) (sum >> 8);
	}
	i = image.width;
	_lrg_terrain_image_clear (&image);
	if (!lrg_sculpt_settings_set_alpha (self, values, n, (guint) i))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_LIMIT, "%s: larger than %d pixels", path,
		             MAX_ALPHA);
		return FALSE;
	}
	return TRUE;
}

/* ==========================================================================
 * YAML
 * ========================================================================== */

static gboolean
read_member (LrgSculptSettings *self,
             TerrainReader     *rd,
             YamlNode          *node,
             const gchar       *path,
             guint              id)
{
	GParamSpec *pspec = properties[id];

	if (G_IS_PARAM_SPEC_FLOAT (pspec))
	{
		gfloat value;

		if (!_lrg_terrain_rd_number (rd, node, path, G_PARAM_SPEC_FLOAT (pspec)->minimum,
		                             G_PARAM_SPEC_FLOAT (pspec)->maximum, &value))
			return FALSE;
		g_object_set (self, pspec->name, value, NULL);
	}
	else if (G_IS_PARAM_SPEC_UINT (pspec))
	{
		guint value;

		if (!_lrg_terrain_rd_uint (rd, node, path, G_PARAM_SPEC_UINT (pspec)->minimum,
		                           G_PARAM_SPEC_UINT (pspec)->maximum, &value))
			return FALSE;
		g_object_set (self, pspec->name, value, NULL);
	}
	else if (G_IS_PARAM_SPEC_BOOLEAN (pspec))
	{
		gboolean value;

		if (!_lrg_terrain_rd_boolean (rd, node, path, &value))
			return FALSE;
		g_object_set (self, pspec->name, value, NULL);
	}
	else if (G_IS_PARAM_SPEC_ENUM (pspec))
	{
		gint value;

		if (!_lrg_terrain_rd_enum (rd, node, path, pspec->value_type, &value))
			return FALSE;
		g_object_set (self, pspec->name, value, NULL);
	}
	else if (G_IS_PARAM_SPEC_FLAGS (pspec))
	{
		/* the mirror planes: "x", "xz", "none" */
		const gchar *text;
		guint        value = 0;

		if (!_lrg_terrain_rd_string (rd, node, path, &text))
			return FALSE;
		if (g_strcmp0 (text, "none") != 0)
			for (; *text != '\0'; text++)
			{
				if (*text < 'x' || *text > 'z')
					return _lrg_terrain_rd_fail (rd, path, "expected none, or letters of xyz");
				value |= 1u << (*text - 'x');
			}
		g_object_set (self, pspec->name, value, NULL);
	}
	else
	{
		const gchar *text;

		if (!_lrg_terrain_rd_string (rd, node, path, &text))
			return FALSE;
		if (id == PROP_PRESSURE_CURVE)
		{
			gfloat curve[LRG_SCULPT_MAX_CURVE];
			guint  n;

			if (!parse_curve (text, curve, &n))
				return _lrg_terrain_rd_fail (rd, path, "expected 2 to %d numbers from 0 to 1 with commas",
				                             LRG_SCULPT_MAX_CURVE);
		}
		g_object_set (self, pspec->name, text, NULL);
	}
	return TRUE;
}

static LrgSculptSettings *
load_text (const gchar  *data,
           gssize        length,
           const gchar  *source,
           GError      **error)
{
	g_autoptr(YamlParser)        parser = yaml_parser_new ();
	g_autoptr(LrgSculptSettings) self = lrg_sculpt_settings_new ();
	g_autoptr(GError)            local = NULL;
	TerrainReader                rd;
	YamlMapping                 *map;
	guint                        i;
	guint                        id;

	if (!yaml_parser_load_from_data (parser, data, length, &local))
	{
		g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "%s: %s", source, local->message);
		return NULL;
	}
	rd.source = source;
	rd.domain = LRG_MESH_DATA_ERROR;
	rd.code = LRG_MESH_DATA_ERROR_INVALID;
	rd.error = error;
	if (!_lrg_terrain_rd_mapping (&rd, yaml_parser_get_root (parser), "/", &map))
		return NULL;
	for (i = 0; i < yaml_mapping_get_size (map); i++)
	{
		const gchar      *key = yaml_mapping_get_key (map, i);
		g_autofree gchar *path = g_strdup_printf ("/%s", key);

		for (id = PROP_0 + 1; id < N_PROPS && g_strcmp0 (properties[id]->name, key) != 0; id++)
			;
		if (id == N_PROPS)
		{
			_lrg_terrain_rd_fail (&rd, path, "unknown key");
			return NULL;
		}
		if (!read_member (self, &rd, yaml_mapping_get_value (map, i), path, id))
			return NULL;
	}
	return (LrgSculptSettings *) g_steal_pointer (&self);
}

LrgSculptSettings *
lrg_sculpt_settings_new_from_data (const gchar  *data,
                                   gssize        length,
                                   GError      **error)
{
	g_return_val_if_fail (data != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	return load_text (data, length, "<data>", error);
}

LrgSculptSettings *
lrg_sculpt_settings_new_from_file (const gchar  *path,
                                   GError      **error)
{
	g_autoptr(LrgSculptSettings) self = NULL;
	g_autofree gchar            *contents = NULL;
	g_autofree gchar            *directory = NULL;
	gsize                        length = 0;

	g_return_val_if_fail (path != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (!g_file_get_contents (path, &contents, &length, error))
		return NULL;
	self = load_text (contents, (gssize) length, path, error);
	directory = g_path_get_dirname (path);
	if (self == NULL || !lrg_sculpt_settings_load_alpha (self, directory, error))
		return NULL;
	return (LrgSculptSettings *) g_steal_pointer (&self);
}

/* Whether a property has a value worth writing. */
static gboolean
is_changed (LrgSculptSettings *self,
            guint              id,
            GValue            *value)
{
	g_value_init (value, properties[id]->value_type);
	g_object_get_property (G_OBJECT (self), properties[id]->name, value);
	if (G_VALUE_HOLDS_STRING (value))
		return g_value_get_string (value) != NULL && *g_value_get_string (value) != '\0';
	return id == PROP_BRUSH || !g_param_value_defaults (properties[id], value);
}

static YamlNode *
write_yaml (LrgSculptSettings *self)
{
	YamlNode    *root = yaml_node_new_mapping (NULL);
	YamlMapping *map = yaml_node_get_mapping (root);
	guint        id;

	for (id = PROP_0 + 1; id < N_PROPS; id++)
	{
		GValue    value = G_VALUE_INIT;
		YamlNode *node;

		if (is_changed (self, id, &value))
		{
			if (G_VALUE_HOLDS_FLOAT (&value))
				node = lrg_data_yaml_float (g_value_get_float (&value));
			else if (G_VALUE_HOLDS_UINT (&value))
				node = lrg_data_yaml_int (g_value_get_uint (&value));
			else if (G_VALUE_HOLDS_BOOLEAN (&value))
				node = lrg_data_yaml_boolean (g_value_get_boolean (&value));
			else if (G_VALUE_HOLDS_ENUM (&value))
				node = lrg_data_yaml_string (_lrg_terrain_enum_nick (properties[id]->value_type,
				                                                     g_value_get_enum (&value)));
			else if (G_VALUE_HOLDS_FLAGS (&value))
			{
				gchar text[4];
				guint n = 0;
				guint k;

				for (k = 0; k < 3; k++)
					if (g_value_get_flags (&value) & (1u << k))
						text[n++] = (gchar) ('x' + k);
				text[n] = '\0';
				node = lrg_data_yaml_string (text);
			}
			else
				node = lrg_data_yaml_string (g_value_get_string (&value));
			_lrg_terrain_set_member (map, properties[id]->name, node);
		}
		g_value_unset (&value);
	}
	return root;
}

gchar *
lrg_sculpt_settings_save_to_data (LrgSculptSettings  *self,
                                  gsize              *length,
                                  GError            **error)
{
	g_autoptr(YamlNode) root = NULL;

	g_return_val_if_fail (LRG_IS_SCULPT_SETTINGS (self), NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	root = write_yaml (self);
	return lrg_data_yaml_to_data (root, length, error);
}

gboolean
lrg_sculpt_settings_save_to_file (LrgSculptSettings  *self,
                                  const gchar        *path,
                                  GError            **error)
{
	g_autoptr(YamlNode) root = NULL;

	g_return_val_if_fail (LRG_IS_SCULPT_SETTINGS (self), FALSE);
	g_return_val_if_fail (path != NULL, FALSE);
	g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

	root = write_yaml (self);
	return lrg_data_yaml_to_file (root, path, error);
}

/* ==========================================================================
 * Strokes
 * ========================================================================== */

static void
segment_free (gpointer data)
{
	LrgSculptSegment *segment = (LrgSculptSegment *) data;

	g_clear_object (&segment->settings);
	g_array_unref (segment->dabs);
	g_free (segment);
}

static void
lrg_sculpt_stroke_finalize (GObject *object)
{
	g_ptr_array_unref (LRG_SCULPT_STROKE (object)->segments);

	G_OBJECT_CLASS (lrg_sculpt_stroke_parent_class)->finalize (object);
}

static void
lrg_sculpt_stroke_class_init (LrgSculptStrokeClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_sculpt_stroke_finalize;
}

static void
lrg_sculpt_stroke_init (LrgSculptStroke *self)
{
	self->segments = g_ptr_array_new_with_free_func (segment_free);
}

static LrgSculptSegment *
add_segment (LrgSculptStroke   *self,
             LrgSculptSettings *settings)
{
	LrgSculptSegment *segment = g_new0 (LrgSculptSegment, 1);

	segment->settings = settings;
	segment->dabs = g_array_new (FALSE, FALSE, sizeof (LrgSculptDab));
	g_ptr_array_add (self->segments, segment);
	return segment;
}

void
_lrg_sculpt_stroke_add (LrgSculptStroke    *self,
                        LrgSculptSettings  *settings,
                        const LrgSculptDab *dab)
{
	LrgSculptSegment *segment = NULL;

	if (self->segments->len > 0)
		segment = (LrgSculptSegment *) g_ptr_array_index (self->segments, self->segments->len - 1);
	if (segment == NULL || segment->serial != settings->serial)
	{
		segment = add_segment (self, lrg_sculpt_settings_copy (settings));
		segment->serial = settings->serial;
	}
	g_array_append_val (segment->dabs, *dab);
}

guint
lrg_sculpt_stroke_get_n_dabs (LrgSculptStroke *self)
{
	guint n = 0;
	guint i;

	g_return_val_if_fail (LRG_IS_SCULPT_STROKE (self), 0);

	for (i = 0; i < self->segments->len; i++)
		n += ((const LrgSculptSegment *) g_ptr_array_index (self->segments, i))->dabs->len;
	return n;
}

gboolean
lrg_sculpt_stroke_get_bounds (LrgSculptStroke *self,
                              gfloat          *out_min,
                              gfloat          *out_max)
{
	gboolean found = FALSE;
	guint    i;
	guint    j;
	gint     k;

	g_return_val_if_fail (LRG_IS_SCULPT_STROKE (self), FALSE);
	g_return_val_if_fail (out_min != NULL && out_max != NULL, FALSE);

	for (k = 0; k < 3; k++)
		out_min[k] = out_max[k] = 0.0f;
	for (i = 0; i < self->segments->len; i++)
	{
		const LrgSculptSegment *segment = (const LrgSculptSegment *) g_ptr_array_index (self->segments, i);

		for (j = 0; j < segment->dabs->len; j++)
		{
			const LrgSculptDab *dab = &g_array_index (segment->dabs, LrgSculptDab, j);

			for (k = 0; k < 3; k++)
			{
				gfloat to = dab->center[k] + dab->direction[k];
				gfloat low = MIN (dab->center[k], to) - dab->radius;
				gfloat high = MAX (dab->center[k], to) + dab->radius;

				out_min[k] = found ? MIN (out_min[k], low) : low;
				out_max[k] = found ? MAX (out_max[k], high) : high;
			}
			found = TRUE;
		}
	}
	return found;
}

/* Bytes: a GVariant (format, segments (properties, alpha width, alpha, dabs)),
 * little endian; dabs are DAB_FLOATS floats each. */
#define STROKE_TYPE "(ua(a{sv}uayay))"

GBytes *
lrg_sculpt_stroke_to_bytes (LrgSculptStroke *self)
{
	GVariantBuilder     segments;
	g_autoptr(GVariant) all = NULL;
	guint               i;
	guint               j;
	guint               id;

	g_return_val_if_fail (LRG_IS_SCULPT_STROKE (self), NULL);

	g_variant_builder_init (&segments, G_VARIANT_TYPE ("a(a{sv}uayay)"));
	for (i = 0; i < self->segments->len; i++)
	{
		const LrgSculptSegment *segment = (const LrgSculptSegment *) g_ptr_array_index (self->segments, i);
		LrgSculptSettings      *settings = segment->settings;
		GVariantBuilder         values;
		g_autofree guint32     *dabs = g_new (guint32, (gsize) segment->dabs->len * (DAB_FLOATS + 1) + 1);
		gsize                   n = 0;

		g_variant_builder_init (&values, G_VARIANT_TYPE ("a{sv}"));
		for (id = PROP_0 + 1; id < N_PROPS; id++)
		{
			GValue    value = G_VALUE_INIT;
			GVariant *packed;

			/* names mean nothing to the brush */
			if (id != PROP_NAME && id != PROP_ALPHA && is_changed (settings, id, &value))
			{
				if (G_VALUE_HOLDS_FLOAT (&value))
					packed = g_variant_new_double (g_value_get_float (&value));
				else if (G_VALUE_HOLDS_STRING (&value))
					packed = g_variant_new_string (g_value_get_string (&value));
				else
					packed = g_variant_new_uint32 (*(guint32 *) field_of (settings, id));
				g_variant_builder_add (&values, "{sv}", properties[id]->name, packed);
			}
			if (G_IS_VALUE (&value))
				g_value_unset (&value);
		}
		for (j = 0; j < segment->dabs->len; j++)
		{
			const LrgSculptDab *dab = &g_array_index (segment->dabs, LrgSculptDab, j);
			guint32             words[DAB_FLOATS + 1];
			guint               k;

			memcpy (words, dab, sizeof words);
			for (k = 0; k < DAB_FLOATS + 1; k++)
				dabs[n++] = GUINT32_TO_LE (words[k]);
		}
		g_variant_builder_add (&segments, "(@a{sv}u@ay@ay)", g_variant_builder_end (&values),
		                       settings->alpha_width,
		                       g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, settings->alpha_values,
		                                                  (gsize) settings->alpha_width * settings->alpha_height, 1),
		                       g_variant_new_fixed_array (G_VARIANT_TYPE_BYTE, dabs, n * sizeof (guint32), 1));
	}
	all = g_variant_ref_sink (g_variant_new ("(u@a(a{sv}uayay))", STROKE_FORMAT, g_variant_builder_end (&segments)));
	if (G_BYTE_ORDER == G_BIG_ENDIAN)
	{
		GVariant *swapped = g_variant_byteswap (all);

		g_variant_unref (all);
		all = swapped;
	}
	return g_variant_get_data_as_bytes (all);
}

static gboolean
bad_stroke (GError      **error,
            const gchar  *what)
{
	g_set_error (error, LRG_MESH_DATA_ERROR, LRG_MESH_DATA_ERROR_INVALID, "not a sculpt stroke: %s", what);
	return FALSE;
}

/* Sets a property from bytes of unknown origin. */
static gboolean
unpack_property (LrgSculptSettings  *settings,
                 const gchar        *name,
                 GVariant           *packed,
                 GError            **error)
{
	GValue   value = G_VALUE_INIT;
	guint    id;
	gboolean ok = FALSE;

	for (id = PROP_0 + 1; id < N_PROPS && g_strcmp0 (properties[id]->name, name) != 0; id++)
		;
	if (id == N_PROPS || id == PROP_NAME || id == PROP_ALPHA)
		return bad_stroke (error, "an unknown setting");
	g_value_init (&value, properties[id]->value_type);
	if (G_VALUE_HOLDS_FLOAT (&value) && g_variant_is_of_type (packed, G_VARIANT_TYPE_DOUBLE))
	{
		g_value_set_float (&value, (gfloat) g_variant_get_double (packed));
		ok = isfinite (g_value_get_float (&value));
	}
	else if (G_VALUE_HOLDS_STRING (&value) && g_variant_is_of_type (packed, G_VARIANT_TYPE_STRING))
	{
		gfloat curve[LRG_SCULPT_MAX_CURVE];
		guint  n;

		g_value_set_string (&value, g_variant_get_string (packed, NULL));
		ok = parse_curve (g_value_get_string (&value), curve, &n);
	}
	else if (!G_VALUE_HOLDS_FLOAT (&value) && !G_VALUE_HOLDS_STRING (&value) &&
	         g_variant_is_of_type (packed, G_VARIANT_TYPE_UINT32))
	{
		guint32 number = g_variant_get_uint32 (packed);

		ok = TRUE;
		if (G_VALUE_HOLDS_UINT (&value))
			g_value_set_uint (&value, number);
		else if (G_VALUE_HOLDS_ENUM (&value))
			g_value_set_enum (&value, (gint) number);
		else if (G_VALUE_HOLDS_FLAGS (&value))
			g_value_set_flags (&value, number);
		else
			g_value_set_boolean (&value, number != 0);
	}
	/* validate() changes what is out of range */
	ok = ok && !g_param_value_validate (properties[id], &value);
	if (ok)
		g_object_set_property (G_OBJECT (settings), properties[id]->name, &value);
	g_value_unset (&value);
	return ok || bad_stroke (error, "a setting is out of range");
}

static gboolean
unpack_segment (LrgSculptStroke  *self,
                GVariant         *packed,
                GError          **error)
{
	g_autoptr(GVariant)     values = NULL;
	g_autoptr(GVariant)     alpha = NULL;
	g_autoptr(GVariant)     dabs = NULL;
	g_autoptr(GVariantIter) iter = NULL;
	LrgSculptSegment       *segment = add_segment (self, lrg_sculpt_settings_new ());
	const guint8           *bytes;
	const gchar            *name;
	GVariant               *member;
	guint32                 width;
	gsize                   n;
	gsize                   i;

	g_variant_get (packed, "(@a{sv}u@ay@ay)", &values, &width, &alpha, &dabs);
	iter = g_variant_iter_new (values);
	while (g_variant_iter_next (iter, "{&sv}", &name, &member))
	{
		gboolean ok = unpack_property (segment->settings, name, member, error);

		g_variant_unref (member);
		if (!ok)
			return FALSE;
	}
	bytes = (const guint8 *) g_variant_get_fixed_array (alpha, &n, 1);
	if (n > 0 && !lrg_sculpt_settings_set_alpha (segment->settings, bytes, n, width))
		return bad_stroke (error, "the size of the picture");
	bytes = (const guint8 *) g_variant_get_fixed_array (dabs, &n, 1);
	if (n % ((DAB_FLOATS + 1) * 4) != 0)
		return bad_stroke (error, "half a dab");
	for (i = 0; i < n; i += (DAB_FLOATS + 1) * 4)
	{
		LrgSculptDab dab;
		guint32      words[DAB_FLOATS + 1];
		gfloat       numbers[DAB_FLOATS];
		guint        k;

		memcpy (words, bytes + i, sizeof words);
		for (k = 0; k < DAB_FLOATS + 1; k++)
			words[k] = GUINT32_FROM_LE (words[k]);
		memcpy (&dab, words, sizeof dab);
		memcpy (numbers, words, sizeof numbers);
		for (k = 0; k < DAB_FLOATS; k++)
			if (!isfinite (numbers[k]))
				return bad_stroke (error, "a number that is not one");
		if (!(dab.radius >= 1e-7f && dab.radius <= 1e7f) || !(fabsf (dab.strength) <= 1.0f) || dab.anchored > 1)
			return bad_stroke (error, "a dab is out of range");
		g_array_append_val (segment->dabs, dab);
	}
	return TRUE;
}

LrgSculptStroke *
lrg_sculpt_stroke_new_from_bytes (GBytes  *bytes,
                                  GError **error)
{
	g_autoptr(LrgSculptStroke) self = NULL;
	g_autoptr(GVariant)        all = NULL;
	g_autoptr(GVariant)        segments = NULL;
	guint32                    format;
	gsize                      i;

	g_return_val_if_fail (bytes != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	all = g_variant_ref_sink (g_variant_new_from_bytes (G_VARIANT_TYPE (STROKE_TYPE), bytes, FALSE));
	if (!g_variant_is_normal_form (all))
	{
		bad_stroke (error, "broken data");
		return NULL;
	}
	if (G_BYTE_ORDER == G_BIG_ENDIAN)
	{
		GVariant *swapped = g_variant_byteswap (all);

		g_variant_unref (all);
		all = swapped;
	}
	g_variant_get (all, "(u@a(a{sv}uayay))", &format, &segments);
	if (format != STROKE_FORMAT || g_variant_n_children (segments) > MAX_SEGMENTS)
	{
		bad_stroke (error, "an unknown format");
		return NULL;
	}
	self = (LrgSculptStroke *) g_object_new (LRG_TYPE_SCULPT_STROKE, NULL);
	for (i = 0; i < g_variant_n_children (segments); i++)
	{
		g_autoptr(GVariant) packed = g_variant_get_child_value (segments, i);

		if (!unpack_segment (self, packed, error))
			return NULL;
	}
	return (LrgSculptStroke *) g_steal_pointer (&self);
}
