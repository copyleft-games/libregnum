/* lrg-physical-camera.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPhysicalCamera: the settings, the lens and exposure arithmetic, and
 * driving the sibling camera component's field of view.
 */

#include "config.h"

#include <math.h>

#include "lrg-physical-camera.h"
#include "../world3d/lrg-entity3d.h"
#include "../world3d/components/lrg-camera-component.h"

/* log2 (2.8^2 * 48): the EV100 of the default settings */
#define DEFAULT_REFERENCE_EV (8.5558f)

/* the shutter angle exposure uses when the shutter is "closed" */
#define MIN_EXPOSURE_ANGLE (1.0f)

enum
{
	PROP_0,
	/* the float settings, in the order of float_defs */
	PROP_SENSOR_WIDTH,
	PROP_SENSOR_HEIGHT,
	PROP_FOCAL_LENGTH,
	PROP_F_NUMBER,
	PROP_FOCUS_DISTANCE,
	PROP_SHUTTER_ANGLE,
	PROP_ISO,
	PROP_EXPOSURE_COMPENSATION,
	PROP_REFERENCE_EV,
	PROP_SQUEEZE,
	PROP_FRAME_RATE,
	PROP_METERS_PER_UNIT,
	PROP_ASPECT,
	/* the others */
	PROP_SENSOR_FIT,
	PROP_PHYSICAL_EXPOSURE,
	N_PROPS
};

#define N_FLOATS (PROP_ASPECT)
#define VALUE(self, prop) ((self)->values[(prop) - 1])

struct _LrgPhysicalCamera
{
	LrgComponent parent_instance;

	gfloat       values[N_FLOATS];
	LrgSensorFit sensor_fit;
	gboolean     physical_exposure;
};

G_DEFINE_FINAL_TYPE (LrgPhysicalCamera, lrg_physical_camera, LRG_TYPE_COMPONENT)

static GParamSpec *properties[N_PROPS];

typedef struct
{
	const gchar *name;
	const gchar *blurb;
	gfloat       min;
	gfloat       max;
	gfloat       def;
} FloatDef;

static const FloatDef float_defs[N_FLOATS] = {
	{ "sensor-width", "Sensor width in millimetres", 1.0f, 500.0f, 36.0f },
	{ "sensor-height", "Sensor height in millimetres", 1.0f, 500.0f, 24.0f },
	{ "focal-length", "Focal length in millimetres", 1.0f, 5000.0f, 50.0f },
	{ "f-number", "Aperture as an f-number", 0.5f, 128.0f, 2.8f },
	{ "focus-distance", "Distance in focus, world units", 0.01f, 1000000.0f, 10.0f },
	{ "shutter-angle", "Shutter angle in degrees", 0.0f, 360.0f, 180.0f },
	{ "iso", "Sensor sensitivity", 1.0f, 819200.0f, 100.0f },
	{ "exposure-compensation", "Stops added to the exposure", -20.0f, 20.0f, 0.0f },
	{ "reference-ev", "EV100 the scene's lights were made for", -20.0f, 30.0f, DEFAULT_REFERENCE_EV },
	{ "squeeze", "Anamorphic squeeze (1 spherical, 2 classic)", 1.0f, 3.0f, 1.0f },
	{ "frame-rate", "Frames per second when nothing else says", 1.0f, 1000.0f, 24.0f },
	{ "meters-per-unit", "Metres in one world unit", 0.0001f, 10000.0f, 1.0f },
	{ "aspect", "Picture aspect, 0 for the sensor's", 0.0f, 16.0f, 0.0f }
};

GType
lrg_sensor_fit_get_type (void)
{
	static gsize type_id = 0;

	if (g_once_init_enter (&type_id))
	{
		static const GEnumValue values[] = {
			{ LRG_SENSOR_FIT_FILL, "LRG_SENSOR_FIT_FILL", "fill" },
			{ LRG_SENSOR_FIT_HORIZONTAL, "LRG_SENSOR_FIT_HORIZONTAL", "horizontal" },
			{ LRG_SENSOR_FIT_VERTICAL, "LRG_SENSOR_FIT_VERTICAL", "vertical" },
			{ LRG_SENSOR_FIT_OVERSCAN, "LRG_SENSOR_FIT_OVERSCAN", "overscan" },
			{ 0, NULL, NULL }
		};
		GType t = g_enum_register_static ("LrgSensorFit", values);

		g_once_init_leave (&type_id, t);
	}
	return (GType) type_id;
}

/* ==========================================================================
 * Settings
 * ========================================================================== */

static void
set_value (LrgPhysicalCamera *self,
           guint              prop,
           gfloat             value)
{
	const FloatDef *def = &float_defs[prop - 1];

	if (!isfinite (value))
		return;
	value = CLAMP (value, def->min, def->max);
	if (VALUE (self, prop) == value)
		return;
	VALUE (self, prop) = value;
	lrg_physical_camera_sync (self);
	g_object_notify_by_pspec (G_OBJECT (self), properties[prop]);
}

static void
lrg_physical_camera_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
	LrgPhysicalCamera *self = LRG_PHYSICAL_CAMERA (object);

	if (prop_id > PROP_0 && prop_id <= N_FLOATS)
		g_value_set_float (value, VALUE (self, prop_id));
	else if (prop_id == PROP_SENSOR_FIT)
		g_value_set_enum (value, (gint) self->sensor_fit);
	else if (prop_id == PROP_PHYSICAL_EXPOSURE)
		g_value_set_boolean (value, self->physical_exposure);
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_physical_camera_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
	LrgPhysicalCamera *self = LRG_PHYSICAL_CAMERA (object);

	if (prop_id > PROP_0 && prop_id <= N_FLOATS)
		set_value (self, prop_id, g_value_get_float (value));
	else if (prop_id == PROP_SENSOR_FIT)
	{
		if (self->sensor_fit == (LrgSensorFit) g_value_get_enum (value))
			return;
		self->sensor_fit = (LrgSensorFit) g_value_get_enum (value);
		lrg_physical_camera_sync (self);
		g_object_notify_by_pspec (object, pspec);
	}
	else if (prop_id == PROP_PHYSICAL_EXPOSURE)
	{
		if (self->physical_exposure == g_value_get_boolean (value))
			return;
		self->physical_exposure = g_value_get_boolean (value);
		g_object_notify_by_pspec (object, pspec);
	}
	else
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
}

static void
lrg_physical_camera_attached_entity (LrgComponent *component,
                                     LrgEntity3D  *entity)
{
	(void) entity;
	lrg_physical_camera_sync (LRG_PHYSICAL_CAMERA (component));
}

/* The camera component may have been added after us. */
static void
lrg_physical_camera_late_update (LrgComponent *component,
                                 gfloat        delta)
{
	(void) delta;
	lrg_physical_camera_sync (LRG_PHYSICAL_CAMERA (component));
}

static void
lrg_physical_camera_class_init (LrgPhysicalCameraClass *klass)
{
	GObjectClass      *object_class = G_OBJECT_CLASS (klass);
	LrgComponentClass *component_class = LRG_COMPONENT_CLASS (klass);
	const GParamFlags  rw = G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS | G_PARAM_EXPLICIT_NOTIFY;
	guint              i;

	object_class->get_property = lrg_physical_camera_get_property;
	object_class->set_property = lrg_physical_camera_set_property;
	component_class->attached_entity = lrg_physical_camera_attached_entity;
	component_class->late_update = lrg_physical_camera_late_update;

	for (i = 0; i < N_FLOATS; i++)
		properties[i + 1] = g_param_spec_float (float_defs[i].name, NULL, float_defs[i].blurb,
		                                        float_defs[i].min, float_defs[i].max, float_defs[i].def, rw);

	/**
	 * LrgPhysicalCamera:sensor-fit:
	 *
	 * How a picture of another shape is laid over the sensor.
	 *
	 * Since: 0.34
	 */
	properties[PROP_SENSOR_FIT] =
		g_param_spec_enum ("sensor-fit", NULL, "Picture on the sensor", LRG_TYPE_SENSOR_FIT,
		                   LRG_SENSOR_FIT_FILL, rw);

	/**
	 * LrgPhysicalCamera:physical-exposure:
	 *
	 * Whether aperture, shutter and ISO change the brightness (see
	 * lrg_physical_camera_get_exposure()).
	 *
	 * Since: 0.34
	 */
	properties[PROP_PHYSICAL_EXPOSURE] =
		g_param_spec_boolean ("physical-exposure", NULL, "Settings change the brightness", FALSE, rw);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_physical_camera_init (LrgPhysicalCamera *self)
{
	guint i;

	for (i = 0; i < N_FLOATS; i++)
		self->values[i] = float_defs[i].def;
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

LrgPhysicalCamera *
lrg_physical_camera_new (void)
{
	return (LrgPhysicalCamera *) g_object_new (LRG_TYPE_PHYSICAL_CAMERA, NULL);
}

LrgPhysicalCamera *
lrg_physical_camera_from_entity (LrgEntity3D *entity)
{
	g_return_val_if_fail (LRG_IS_ENTITY3D (entity), NULL);

	return (LrgPhysicalCamera *) lrg_entity3d_get_component (entity, LRG_TYPE_PHYSICAL_CAMERA);
}

#define FLOAT_ACCESSORS(name, prop) \
gfloat \
lrg_physical_camera_get_##name (LrgPhysicalCamera *self) \
{ \
	g_return_val_if_fail (LRG_IS_PHYSICAL_CAMERA (self), 0.0f); \
	return VALUE (self, prop); \
} \
\
void \
lrg_physical_camera_set_##name (LrgPhysicalCamera *self, \
                                gfloat             value) \
{ \
	g_return_if_fail (LRG_IS_PHYSICAL_CAMERA (self)); \
	set_value (self, prop, value); \
}

FLOAT_ACCESSORS (focal_length, PROP_FOCAL_LENGTH)
FLOAT_ACCESSORS (f_number, PROP_F_NUMBER)
FLOAT_ACCESSORS (focus_distance, PROP_FOCUS_DISTANCE)
FLOAT_ACCESSORS (shutter_angle, PROP_SHUTTER_ANGLE)

void
lrg_physical_camera_set_sensor_size (LrgPhysicalCamera *self,
                                     gfloat             width,
                                     gfloat             height)
{
	g_return_if_fail (LRG_IS_PHYSICAL_CAMERA (self));

	g_object_freeze_notify (G_OBJECT (self));
	set_value (self, PROP_SENSOR_WIDTH, width);
	set_value (self, PROP_SENSOR_HEIGHT, height);
	g_object_thaw_notify (G_OBJECT (self));
}

void
lrg_physical_camera_get_sensor_size (LrgPhysicalCamera *self,
                                     gfloat            *out_width,
                                     gfloat            *out_height)
{
	g_return_if_fail (LRG_IS_PHYSICAL_CAMERA (self));

	if (out_width != NULL)
		*out_width = VALUE (self, PROP_SENSOR_WIDTH);
	if (out_height != NULL)
		*out_height = VALUE (self, PROP_SENSOR_HEIGHT);
}

gfloat
lrg_physical_camera_get_picture_height (LrgPhysicalCamera *self,
                                        gfloat             aspect)
{
	gfloat wide, tall;

	g_return_val_if_fail (LRG_IS_PHYSICAL_CAMERA (self), 24.0f);

	/* The squeeze makes the sensor see a wider picture */
	wide = VALUE (self, PROP_SENSOR_WIDTH) * VALUE (self, PROP_SQUEEZE);
	tall = VALUE (self, PROP_SENSOR_HEIGHT);
	if (!(aspect > 0.0f))
		aspect = VALUE (self, PROP_ASPECT);
	if (!(aspect > 0.0f))
		return tall;

	switch (self->sensor_fit)
	{
	case LRG_SENSOR_FIT_HORIZONTAL:
		return wide / aspect;
	case LRG_SENSOR_FIT_VERTICAL:
		return tall;
	case LRG_SENSOR_FIT_OVERSCAN:
		return MAX (tall, wide / aspect);
	case LRG_SENSOR_FIT_FILL:
	default:
		return MIN (tall, wide / aspect);
	}
}

gfloat
lrg_physical_camera_get_fov (LrgPhysicalCamera *self,
                             gfloat             aspect)
{
	gfloat h;

	g_return_val_if_fail (LRG_IS_PHYSICAL_CAMERA (self), 60.0f);

	h = lrg_physical_camera_get_picture_height (self, aspect);
	return 2.0f * atanf (h / (2.0f * VALUE (self, PROP_FOCAL_LENGTH))) * 180.0f / (gfloat) G_PI;
}

void
lrg_physical_camera_set_fov (LrgPhysicalCamera *self,
                             gfloat             fov,
                             gfloat             aspect)
{
	gfloat h;

	g_return_if_fail (LRG_IS_PHYSICAL_CAMERA (self));
	g_return_if_fail (isfinite (fov));

	fov = CLAMP (fov, 1.0f, 179.0f) * (gfloat) G_PI / 180.0f;
	h = lrg_physical_camera_get_picture_height (self, aspect);
	set_value (self, PROP_FOCAL_LENGTH, h / (2.0f * tanf (fov * 0.5f)));
}

gfloat
lrg_physical_camera_get_shutter_time (LrgPhysicalCamera *self,
                                      gfloat             fps)
{
	g_return_val_if_fail (LRG_IS_PHYSICAL_CAMERA (self), 0.0f);

	if (!(fps > 0.0f))
		fps = VALUE (self, PROP_FRAME_RATE);
	return VALUE (self, PROP_SHUTTER_ANGLE) / 360.0f / fps;
}

gfloat
lrg_physical_camera_get_ev100 (LrgPhysicalCamera *self,
                               gfloat             fps)
{
	gfloat n, t;

	g_return_val_if_fail (LRG_IS_PHYSICAL_CAMERA (self), 0.0f);

	if (!(fps > 0.0f))
		fps = VALUE (self, PROP_FRAME_RATE);
	n = VALUE (self, PROP_F_NUMBER);
	t = MAX (VALUE (self, PROP_SHUTTER_ANGLE), MIN_EXPOSURE_ANGLE) / 360.0f / fps;
	return log2f (n * n / t * 100.0f / VALUE (self, PROP_ISO));
}

gfloat
lrg_physical_camera_get_exposure (LrgPhysicalCamera *self,
                                  gfloat             fps)
{
	gfloat stops;

	g_return_val_if_fail (LRG_IS_PHYSICAL_CAMERA (self), 0.0f);

	stops = VALUE (self, PROP_EXPOSURE_COMPENSATION);
	if (self->physical_exposure)
		stops += VALUE (self, PROP_REFERENCE_EV) - lrg_physical_camera_get_ev100 (self, fps);
	return stops;
}

void
lrg_physical_camera_get_focus_range (LrgPhysicalCamera *self,
                                     gfloat            *out_near,
                                     gfloat            *out_far)
{
	gfloat f, w, h, c, hyper, s, scale;

	g_return_if_fail (LRG_IS_PHYSICAL_CAMERA (self));

	/* All in millimetres */
	f = VALUE (self, PROP_FOCAL_LENGTH);
	w = VALUE (self, PROP_SENSOR_WIDTH);
	h = VALUE (self, PROP_SENSOR_HEIGHT);
	c = sqrtf (w * w + h * h) / 1500.0f;
	hyper = f * f / (VALUE (self, PROP_F_NUMBER) * c) + f;
	scale = VALUE (self, PROP_METERS_PER_UNIT) * 1000.0f;
	s = MAX (VALUE (self, PROP_FOCUS_DISTANCE) * scale, f * 1.001f);

	if (out_near != NULL)
		*out_near = s * (hyper - f) / (hyper + s - 2.0f * f) / scale;
	if (out_far != NULL)
		*out_far = (s >= hyper) ? G_MAXFLOAT : s * (hyper - f) / (hyper - s) / scale;
}

void
lrg_physical_camera_sync (LrgPhysicalCamera *self)
{
	LrgEntity3D        *entity;
	LrgCameraComponent *camera;

	g_return_if_fail (LRG_IS_PHYSICAL_CAMERA (self));

	entity = lrg_component_get_entity (LRG_COMPONENT (self));
	if (entity == NULL)
		return;
	camera = (LrgCameraComponent *) lrg_entity3d_get_component (entity, LRG_TYPE_CAMERA_COMPONENT);
	if (camera != NULL)
		lrg_camera_component_set_fov (camera, lrg_physical_camera_get_fov (self, 0.0f));
}
