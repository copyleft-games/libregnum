/* lrg-gyro-aim.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Gyro aiming: angular velocity to camera yaw and pitch.
 */

#include "config.h"

#include <math.h>

#include "lrg-gyro-aim.h"

/* defaults */
#define DEFAULT_SENSITIVITY  (1.0f)
#define DEFAULT_DEAD_BAND    (1.0f)

/* a gap longer than this between samples is a pause, not a rotation */
#define MAX_SAMPLE_GAP_US    (250000)

/* below this many g the accelerometer cannot say where "up" is */
#define MIN_GRAVITY_G        (0.25f)

struct _LrgGyroAim
{
	GObject parent_instance;

	gfloat          sensitivity;
	gfloat          dead_band;      /* degrees per second */
	LrgGyroAimSpace space;
	gboolean        invert_yaw;
	gboolean        invert_pitch;

	gboolean        have_last;
	gint64          last_timestamp_us;
};

G_DEFINE_FINAL_TYPE (LrgGyroAim, lrg_gyro_aim, G_TYPE_OBJECT)

enum {
	PROP_0,
	PROP_SENSITIVITY,
	PROP_DEAD_BAND,
	PROP_SPACE,
	PROP_INVERT_YAW,
	PROP_INVERT_PITCH,
	N_PROPS
};

static GParamSpec *properties[N_PROPS];

static void
lrg_gyro_aim_get_property (GObject    *object,
                           guint       prop_id,
                           GValue     *value,
                           GParamSpec *pspec)
{
	LrgGyroAim *self = LRG_GYRO_AIM (object);

	switch (prop_id)
	{
	case PROP_SENSITIVITY:
		g_value_set_float (value, self->sensitivity);
		break;
	case PROP_DEAD_BAND:
		g_value_set_float (value, self->dead_band);
		break;
	case PROP_SPACE:
		g_value_set_enum (value, self->space);
		break;
	case PROP_INVERT_YAW:
		g_value_set_boolean (value, self->invert_yaw);
		break;
	case PROP_INVERT_PITCH:
		g_value_set_boolean (value, self->invert_pitch);
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_gyro_aim_set_property (GObject      *object,
                           guint         prop_id,
                           const GValue *value,
                           GParamSpec   *pspec)
{
	LrgGyroAim *self = LRG_GYRO_AIM (object);

	switch (prop_id)
	{
	case PROP_SENSITIVITY:
		lrg_gyro_aim_set_sensitivity (self, g_value_get_float (value));
		break;
	case PROP_DEAD_BAND:
		lrg_gyro_aim_set_dead_band (self, g_value_get_float (value));
		break;
	case PROP_SPACE:
		lrg_gyro_aim_set_space (self, (LrgGyroAimSpace)g_value_get_enum (value));
		break;
	case PROP_INVERT_YAW:
		lrg_gyro_aim_set_invert (self, g_value_get_boolean (value), self->invert_pitch);
		break;
	case PROP_INVERT_PITCH:
		lrg_gyro_aim_set_invert (self, self->invert_yaw, g_value_get_boolean (value));
		break;
	default:
		G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
	}
}

static void
lrg_gyro_aim_class_init (LrgGyroAimClass *klass)
{
	GObjectClass *object_class = G_OBJECT_CLASS (klass);

	object_class->get_property = lrg_gyro_aim_get_property;
	object_class->set_property = lrg_gyro_aim_set_property;

	/**
	 * LrgGyroAim:sensitivity:
	 *
	 * Camera degrees per degree of pad rotation.
	 */
	properties[PROP_SENSITIVITY] =
		g_param_spec_float ("sensitivity", "Sensitivity", "Camera degrees per pad degree",
		                    0.0f, G_MAXFLOAT, DEFAULT_SENSITIVITY,
		                    G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgGyroAim:dead-band:
	 *
	 * Rotation rates below this many degrees per second give no aim.
	 */
	properties[PROP_DEAD_BAND] =
		g_param_spec_float ("dead-band", "Dead band", "Degrees per second ignored",
		                    0.0f, G_MAXFLOAT, DEFAULT_DEAD_BAND,
		                    G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgGyroAim:space:
	 *
	 * The yaw axis: the pad's own or gravity's.
	 */
	properties[PROP_SPACE] =
		g_param_spec_enum ("space", "Space", "Yaw space",
		                   LRG_TYPE_GYRO_AIM_SPACE, LRG_GYRO_AIM_SPACE_LOCAL,
		                   G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgGyroAim:invert-yaw:
	 *
	 * Whether turning the pad right turns the camera left.
	 */
	properties[PROP_INVERT_YAW] =
		g_param_spec_boolean ("invert-yaw", "Invert yaw", "Invert yaw",
		                      FALSE,
		                      G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	/**
	 * LrgGyroAim:invert-pitch:
	 *
	 * Whether tilting the pad up looks down.
	 */
	properties[PROP_INVERT_PITCH] =
		g_param_spec_boolean ("invert-pitch", "Invert pitch", "Invert pitch",
		                      FALSE,
		                      G_PARAM_READWRITE | G_PARAM_EXPLICIT_NOTIFY | G_PARAM_STATIC_STRINGS);

	g_object_class_install_properties (object_class, N_PROPS, properties);
}

static void
lrg_gyro_aim_init (LrgGyroAim *self)
{
	self->sensitivity = DEFAULT_SENSITIVITY;
	self->dead_band = DEFAULT_DEAD_BAND;
	self->space = LRG_GYRO_AIM_SPACE_LOCAL;
}

LrgGyroAim *
lrg_gyro_aim_new (void)
{
	return g_object_new (LRG_TYPE_GYRO_AIM, NULL);
}

/*
 * lrg_gyro_aim_apply:
 *
 * Chunks:
 *   1. the yaw and pitch rates (degrees per second).  Pitch is rotation
 *      around the pad's X axis (to the right): positive tilts the far edge
 *      up.  Yaw is rotation around Z (up) in local space, or around the
 *      accelerometer's "up" in player space; positive is counter-clockwise
 *      seen from above, that is turning left, so it is negated.
 *   2. the dead band on the rate vector, rescaled above it.
 *   3. rate times time, sensitivity, inversion.
 */
void
lrg_gyro_aim_apply (LrgGyroAim                *self,
                    const LrgControllerMotion *motion,
                    gboolean                   ratchet,
                    gfloat                     dt,
                    gfloat                    *yaw,
                    gfloat                    *pitch)
{
	gfloat yaw_rate;
	gfloat pitch_rate;
	gfloat magnitude;
	gfloat scale;
	gfloat out_yaw;
	gfloat out_pitch;

	if (yaw != NULL)
		*yaw = 0.0f;
	if (pitch != NULL)
		*pitch = 0.0f;

	g_return_if_fail (LRG_IS_GYRO_AIM (self));
	g_return_if_fail (motion != NULL);

	if (ratchet || dt <= 0.0f)
		return;

	/* chunk 1: rates in the chosen space */
	pitch_rate = motion->gyro_x;
	yaw_rate = -motion->gyro_z;

	if (self->space == LRG_GYRO_AIM_SPACE_PLAYER)
	{
		gfloat gravity;

		gravity = sqrtf (motion->accel_x * motion->accel_x +
		                 motion->accel_y * motion->accel_y +
		                 motion->accel_z * motion->accel_z);

		/* the rotation around "up": the gyro vector onto the unit up */
		if (gravity >= MIN_GRAVITY_G)
		{
			yaw_rate = -(motion->gyro_x * motion->accel_x +
			             motion->gyro_y * motion->accel_y +
			             motion->gyro_z * motion->accel_z) / gravity;
		}
	}

	/* chunk 2: the dead band, on the combined rate */
	magnitude = sqrtf (yaw_rate * yaw_rate + pitch_rate * pitch_rate);
	if (magnitude <= self->dead_band || magnitude <= 0.0f)
		return;

	scale = (magnitude - self->dead_band) / magnitude;

	/* chunk 3: how far, how sensitive, which way */
	out_yaw = yaw_rate * scale * dt * self->sensitivity;
	out_pitch = pitch_rate * scale * dt * self->sensitivity;
	if (self->invert_yaw)
		out_yaw = -out_yaw;
	if (self->invert_pitch)
		out_pitch = -out_pitch;

	if (yaw != NULL)
		*yaw = out_yaw;
	if (pitch != NULL)
		*pitch = out_pitch;
}

/*
 * lrg_gyro_aim_update:
 *
 * The time a sample's rate lasted is the gap to the previous sample's
 * timestamp; see the header for when that gives no movement.
 */
void
lrg_gyro_aim_update (LrgGyroAim                *self,
                     const LrgControllerMotion *motion,
                     gboolean                   ratchet,
                     gfloat                    *yaw,
                     gfloat                    *pitch)
{
	gint64 gap;
	gboolean had_last;

	if (yaw != NULL)
		*yaw = 0.0f;
	if (pitch != NULL)
		*pitch = 0.0f;

	g_return_if_fail (LRG_IS_GYRO_AIM (self));
	g_return_if_fail (motion != NULL);

	had_last = self->have_last;
	gap = motion->timestamp_us - self->last_timestamp_us;
	self->have_last = TRUE;
	self->last_timestamp_us = motion->timestamp_us;

	if (!had_last || gap <= 0 || gap > MAX_SAMPLE_GAP_US)
		return;

	lrg_gyro_aim_apply (self, motion, ratchet, (gfloat)gap / (gfloat)G_USEC_PER_SEC, yaw, pitch);
}

void
lrg_gyro_aim_reset (LrgGyroAim *self)
{
	g_return_if_fail (LRG_IS_GYRO_AIM (self));

	self->have_last = FALSE;
	self->last_timestamp_us = 0;
}

void
lrg_gyro_aim_set_sensitivity (LrgGyroAim *self,
                              gfloat      sensitivity)
{
	g_return_if_fail (LRG_IS_GYRO_AIM (self));

	sensitivity = MAX (sensitivity, 0.0f);
	if (self->sensitivity == sensitivity)
		return;

	self->sensitivity = sensitivity;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SENSITIVITY]);
}

gfloat
lrg_gyro_aim_get_sensitivity (LrgGyroAim *self)
{
	g_return_val_if_fail (LRG_IS_GYRO_AIM (self), DEFAULT_SENSITIVITY);

	return self->sensitivity;
}

void
lrg_gyro_aim_set_dead_band (LrgGyroAim *self,
                            gfloat      degrees_per_second)
{
	g_return_if_fail (LRG_IS_GYRO_AIM (self));

	degrees_per_second = MAX (degrees_per_second, 0.0f);
	if (self->dead_band == degrees_per_second)
		return;

	self->dead_band = degrees_per_second;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_DEAD_BAND]);
}

gfloat
lrg_gyro_aim_get_dead_band (LrgGyroAim *self)
{
	g_return_val_if_fail (LRG_IS_GYRO_AIM (self), DEFAULT_DEAD_BAND);

	return self->dead_band;
}

void
lrg_gyro_aim_set_space (LrgGyroAim      *self,
                        LrgGyroAimSpace  space)
{
	g_return_if_fail (LRG_IS_GYRO_AIM (self));
	g_return_if_fail (space == LRG_GYRO_AIM_SPACE_LOCAL || space == LRG_GYRO_AIM_SPACE_PLAYER);

	if (self->space == space)
		return;

	self->space = space;
	g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_SPACE]);
}

LrgGyroAimSpace
lrg_gyro_aim_get_space (LrgGyroAim *self)
{
	g_return_val_if_fail (LRG_IS_GYRO_AIM (self), LRG_GYRO_AIM_SPACE_LOCAL);

	return self->space;
}

void
lrg_gyro_aim_set_invert (LrgGyroAim *self,
                         gboolean    invert_yaw,
                         gboolean    invert_pitch)
{
	g_return_if_fail (LRG_IS_GYRO_AIM (self));

	invert_yaw = !!invert_yaw;
	invert_pitch = !!invert_pitch;

	if (self->invert_yaw != invert_yaw)
	{
		self->invert_yaw = invert_yaw;
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_INVERT_YAW]);
	}
	if (self->invert_pitch != invert_pitch)
	{
		self->invert_pitch = invert_pitch;
		g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_INVERT_PITCH]);
	}
}

void
lrg_gyro_aim_get_invert (LrgGyroAim *self,
                         gboolean   *invert_yaw,
                         gboolean   *invert_pitch)
{
	g_return_if_fail (LRG_IS_GYRO_AIM (self));

	if (invert_yaw != NULL)
		*invert_yaw = self->invert_yaw;
	if (invert_pitch != NULL)
		*invert_pitch = self->invert_pitch;
}
