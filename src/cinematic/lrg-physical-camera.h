/* lrg-physical-camera.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPhysicalCamera: a camera described the way a film crew does.
 *
 * Sensor size, focal length, f-number, shutter angle, ISO, focus distance
 * and anamorphic squeeze.  It is a component that sits beside an
 * #LrgCameraComponent on the same entity and drives its field of view, so
 * every setting can be keyed by an #LrgSequence property track (component
 * "LrgPhysicalCamera").  It also works on its own, without an entity, as
 * a calculator.  Registry name: "physical-camera".
 *
 * What the numbers become when a frame is drawn is in #LrgCameraShot.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

/**
 * LrgSensorFit:
 * @LRG_SENSOR_FIT_FILL: the picture is the largest rectangle of its shape
 *   inside the sensor (the sensor is cropped; what a camera records)
 * @LRG_SENSOR_FIT_HORIZONTAL: the picture is as wide as the sensor
 * @LRG_SENSOR_FIT_VERTICAL: the picture is as tall as the sensor
 * @LRG_SENSOR_FIT_OVERSCAN: the picture is the smallest rectangle of its
 *   shape around the whole sensor
 *
 * How a picture whose shape differs from the sensor's is laid over it,
 * which decides the field of view a focal length gives.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_SENSOR_FIT_FILL,
	LRG_SENSOR_FIT_HORIZONTAL,
	LRG_SENSOR_FIT_VERTICAL,
	LRG_SENSOR_FIT_OVERSCAN
} LrgSensorFit;

/**
 * lrg_sensor_fit_get_type:
 *
 * Returns: the #GType of #LrgSensorFit
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_sensor_fit_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SENSOR_FIT (lrg_sensor_fit_get_type ())

#define LRG_TYPE_PHYSICAL_CAMERA (lrg_physical_camera_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPhysicalCamera, lrg_physical_camera, LRG, PHYSICAL_CAMERA, LrgComponent)

/**
 * lrg_physical_camera_new:
 *
 * Creates a full-frame camera: a 36 x 24 mm sensor, a 50 mm lens at f/2.8
 * focused at 10 units, a 180 degree shutter at 24 frames per second, ISO
 * 100, no squeeze, one unit per metre, exposure untouched by the settings
 * (#LrgPhysicalCamera:physical-exposure off).
 *
 * Returns: (transfer full): a new #LrgPhysicalCamera
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPhysicalCamera * lrg_physical_camera_new (void);

/**
 * lrg_physical_camera_from_entity:
 * @entity: an #LrgEntity3D
 *
 * Returns: (transfer none) (nullable): the entity's physical camera
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPhysicalCamera * lrg_physical_camera_from_entity (LrgEntity3D *entity);

/**
 * lrg_physical_camera_get_focal_length:
 * @self: an #LrgPhysicalCamera
 *
 * Returns: the focal length in millimetres
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_physical_camera_get_focal_length (LrgPhysicalCamera *self);

/**
 * lrg_physical_camera_set_focal_length:
 * @self: an #LrgPhysicalCamera
 * @millimeters: the focal length, clamped to 1 .. 5000
 *
 * Sets the lens.  The entity's #LrgCameraComponent gets the field of view
 * at once.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_physical_camera_set_focal_length (LrgPhysicalCamera *self,
                                           gfloat             millimeters);

/**
 * lrg_physical_camera_get_f_number:
 * @self: an #LrgPhysicalCamera
 *
 * Returns: the f-number
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_physical_camera_get_f_number (LrgPhysicalCamera *self);

/**
 * lrg_physical_camera_set_f_number:
 * @self: an #LrgPhysicalCamera
 * @f_number: the f-number, clamped to 0.5 .. 128 (small blurs more)
 *
 * Sets the aperture.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_physical_camera_set_f_number (LrgPhysicalCamera *self,
                                       gfloat             f_number);

/**
 * lrg_physical_camera_get_focus_distance:
 * @self: an #LrgPhysicalCamera
 *
 * Returns: the distance to the plane in focus, in world units
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_physical_camera_get_focus_distance (LrgPhysicalCamera *self);

/**
 * lrg_physical_camera_set_focus_distance:
 * @self: an #LrgPhysicalCamera
 * @distance: world units along the view direction, clamped to 0.01 .. 1e6
 *
 * Sets the focus.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_physical_camera_set_focus_distance (LrgPhysicalCamera *self,
                                             gfloat             distance);

/**
 * lrg_physical_camera_get_shutter_angle:
 * @self: an #LrgPhysicalCamera
 *
 * Returns: the shutter angle in degrees
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_physical_camera_get_shutter_angle (LrgPhysicalCamera *self);

/**
 * lrg_physical_camera_set_shutter_angle:
 * @self: an #LrgPhysicalCamera
 * @degrees: the part of a frame's time the shutter is open, 0 (no motion
 *   blur) .. 360 (the whole frame)
 *
 * Sets the shutter.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_physical_camera_set_shutter_angle (LrgPhysicalCamera *self,
                                            gfloat             degrees);

/**
 * lrg_physical_camera_set_sensor_size:
 * @self: an #LrgPhysicalCamera
 * @width: the sensor's width in millimetres
 * @height: the sensor's height in millimetres
 *
 * Sets both sides, each clamped to 1 .. 500: 36 x 24 full frame, 24.89 x
 * 18.66 Super 35, 21.95 x 18.6 anamorphic 35 mm, 70.41 x 52.63 IMAX.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_physical_camera_set_sensor_size (LrgPhysicalCamera *self,
                                          gfloat             width,
                                          gfloat             height);

/**
 * lrg_physical_camera_get_sensor_size:
 * @self: an #LrgPhysicalCamera
 * @out_width: (out) (optional): the width in millimetres
 * @out_height: (out) (optional): the height in millimetres
 *
 * Gets the sensor's size.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_physical_camera_get_sensor_size (LrgPhysicalCamera *self,
                                          gfloat            *out_width,
                                          gfloat            *out_height);

/**
 * lrg_physical_camera_get_picture_height:
 * @self: an #LrgPhysicalCamera
 * @aspect: width over height of the picture, or 0 for
 *   #LrgPhysicalCamera:aspect, else the (unsqueezed) sensor's own
 *
 * The height in millimetres of the part of the sensor a picture covers,
 * from the sensor, the squeeze and #LrgPhysicalCamera:sensor-fit.
 *
 * Returns: millimetres
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_physical_camera_get_picture_height (LrgPhysicalCamera *self,
                                               gfloat             aspect);

/**
 * lrg_physical_camera_get_fov:
 * @self: an #LrgPhysicalCamera
 * @aspect: as in lrg_physical_camera_get_picture_height()
 *
 * Returns: the vertical field of view in degrees, 2 atan (picture height /
 *   (2 focal length))
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_physical_camera_get_fov (LrgPhysicalCamera *self,
                                    gfloat             aspect);

/**
 * lrg_physical_camera_set_fov:
 * @self: an #LrgPhysicalCamera
 * @fov: a vertical field of view in degrees (1 .. 179)
 * @aspect: as in lrg_physical_camera_get_picture_height()
 *
 * Sets the focal length that gives @fov.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_physical_camera_set_fov (LrgPhysicalCamera *self,
                                  gfloat             fov,
                                  gfloat             aspect);

/**
 * lrg_physical_camera_get_shutter_time:
 * @self: an #LrgPhysicalCamera
 * @fps: frames per second, or 0 for #LrgPhysicalCamera:frame-rate
 *
 * Returns: how long the shutter is open, in seconds (angle / 360 / fps)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_physical_camera_get_shutter_time (LrgPhysicalCamera *self,
                                             gfloat             fps);

/**
 * lrg_physical_camera_get_ev100:
 * @self: an #LrgPhysicalCamera
 * @fps: frames per second, or 0 for #LrgPhysicalCamera:frame-rate
 *
 * The exposure value of the settings at ISO 100: log2 (N^2 / t * 100 /
 * ISO).  A closed shutter (angle 0) counts as 1 degree.
 *
 * Returns: the exposure value in stops
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_physical_camera_get_ev100 (LrgPhysicalCamera *self,
                                      gfloat             fps);

/**
 * lrg_physical_camera_get_exposure:
 * @self: an #LrgPhysicalCamera
 * @fps: frames per second, or 0 for #LrgPhysicalCamera:frame-rate
 *
 * How many stops brighter (positive) or darker the picture is than the
 * scene's lighting was made for: #LrgPhysicalCamera:exposure-compensation,
 * plus #LrgPhysicalCamera:reference-ev minus the settings' EV100 while
 * #LrgPhysicalCamera:physical-exposure is on.  The engine's lights have no
 * physical unit, so the reference says which settings show the scene as
 * it was lit; its default is the EV100 of a new camera.
 *
 * Returns: stops; a renderer multiplies linear light by 2 to this power
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_physical_camera_get_exposure (LrgPhysicalCamera *self,
                                         gfloat             fps);

/**
 * lrg_physical_camera_get_focus_range:
 * @self: an #LrgPhysicalCamera
 * @out_near: (out) (optional): the nearest distance that looks sharp
 * @out_far: (out) (optional): the farthest one, %G_MAXFLOAT when it is
 *   infinity (focused at the hyperfocal distance or beyond)
 *
 * The depth of field in world units, for a circle of confusion of the
 * sensor's diagonal / 1500 (0.029 mm on full frame).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_physical_camera_get_focus_range (LrgPhysicalCamera *self,
                                          gfloat            *out_near,
                                          gfloat            *out_far);

/**
 * lrg_physical_camera_sync:
 * @self: an #LrgPhysicalCamera
 *
 * Gives the entity's #LrgCameraComponent (if any) the field of view.  This
 * happens by itself when a setting changes and in late update.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_physical_camera_sync (LrgPhysicalCamera *self);

G_END_DECLS
