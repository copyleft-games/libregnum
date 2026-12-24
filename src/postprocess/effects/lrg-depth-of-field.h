/* lrg-depth-of-field.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDepthOfField - a camera lens' depth of field as a post effect: blur
 * by the thin lens equation in front of and behind the focus, with round
 * or bladed highlights, on the HDR picture before the tonemap.
 *
 * It needs the depth of the picture it blurs.  LrgWorld3DRenderer hands
 * it over by itself (its post stack and post processor; the water is in
 * it); another renderer calls lrg_post_processor_set_scene_depth().
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-post-effect.h"

G_BEGIN_DECLS

#define LRG_TYPE_DEPTH_OF_FIELD (lrg_depth_of_field_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDepthOfField, lrg_depth_of_field, LRG, DEPTH_OF_FIELD, LrgPostEffect)

/**
 * LRG_DEPTH_OF_FIELD_PRIORITY:
 *
 * The priority a new #LrgDepthOfField starts with, below the 0 of the
 * other effects: a lens blurs light, so it comes before bloom and
 * tonemap.
 *
 * Since: 0.34
 */
#define LRG_DEPTH_OF_FIELD_PRIORITY (-100)

/**
 * lrg_depth_of_field_new:
 *
 * Creates an effect focused at 10 units, f/2.8 on a 24 mm tall sensor,
 * one unit a metre, a round opening and at most 32 pixels of blur in a
 * 1080 pixel tall picture. Its registered name in a post stack is
 * `depth-of-field`.
 *
 * Returns: (transfer full): a new #LrgDepthOfField
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgDepthOfField *
lrg_depth_of_field_new (void);

/**
 * lrg_depth_of_field_get_focus_distance:
 * @self: an #LrgDepthOfField
 *
 * Returns: the sharp distance along the view axis, in world units
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_depth_of_field_get_focus_distance (LrgDepthOfField *self);

/**
 * lrg_depth_of_field_set_focus_distance:
 * @self: an #LrgDepthOfField
 * @distance: world units in front of the camera, along its view axis
 *   (0.001 .. 1000000)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_depth_of_field_set_focus_distance (LrgDepthOfField *self,
                                       gfloat           distance);

/**
 * lrg_depth_of_field_get_focus_range:
 * @self: an #LrgDepthOfField
 *
 * Returns: the extra depth that stays sharp, in world units
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_depth_of_field_get_focus_range (LrgDepthOfField *self);

/**
 * lrg_depth_of_field_set_focus_range:
 * @self: an #LrgDepthOfField
 * @range: 0 for a real lens (default), else how far in front of and
 *   behind the focus distance everything is kept perfectly sharp; the
 *   blur starts from there
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_depth_of_field_set_focus_range (LrgDepthOfField *self,
                                    gfloat           range);

/**
 * lrg_depth_of_field_get_aperture:
 * @self: an #LrgDepthOfField
 *
 * Returns: the f-number
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_depth_of_field_get_aperture (LrgDepthOfField *self);

/**
 * lrg_depth_of_field_set_aperture:
 * @self: an #LrgDepthOfField
 * @aperture: the f-number, 0.5 .. 64; small is a wide opening and a
 *   strong blur
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_depth_of_field_set_aperture (LrgDepthOfField *self,
                                 gfloat           aperture);

/**
 * lrg_depth_of_field_get_sensor_height:
 * @self: an #LrgDepthOfField
 *
 * Returns: the sensor's height in millimetres
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_depth_of_field_get_sensor_height (LrgDepthOfField *self);

/**
 * lrg_depth_of_field_set_sensor_height:
 * @self: an #LrgDepthOfField
 * @millimetres: 1 .. 200; 24 is a full frame camera
 *
 * The focal length follows from it and the camera's field of view, so a
 * smaller sensor sees the same picture with less blur.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_depth_of_field_set_sensor_height (LrgDepthOfField *self,
                                      gfloat           millimetres);

/**
 * lrg_depth_of_field_get_meters_per_unit:
 * @self: an #LrgDepthOfField
 *
 * Returns: metres per world unit
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_depth_of_field_get_meters_per_unit (LrgDepthOfField *self);

/**
 * lrg_depth_of_field_set_meters_per_unit:
 * @self: an #LrgDepthOfField
 * @meters: 0.0001 .. 10000: the scale of the world. Miniature scenes blur
 *   strongly, landscapes hardly at all
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_depth_of_field_set_meters_per_unit (LrgDepthOfField *self,
                                        gfloat           meters);

/**
 * lrg_depth_of_field_get_strength:
 * @self: an #LrgDepthOfField
 *
 * Returns: the factor on the physical blur
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_depth_of_field_get_strength (LrgDepthOfField *self);

/**
 * lrg_depth_of_field_set_strength:
 * @self: an #LrgDepthOfField
 * @strength: 0 .. 100, 1 (default) for the lens as it is
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_depth_of_field_set_strength (LrgDepthOfField *self,
                                 gfloat           strength);

/**
 * lrg_depth_of_field_get_max_blur:
 * @self: an #LrgDepthOfField
 *
 * Returns: the largest blur radius in pixels of a 1080 pixel tall picture
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_depth_of_field_get_max_blur (LrgDepthOfField *self);

/**
 * lrg_depth_of_field_set_max_blur:
 * @self: an #LrgDepthOfField
 * @pixels: 1 .. 128, in pixels of a 1080 pixel tall picture; it scales
 *   with the picture's height
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_depth_of_field_set_max_blur (LrgDepthOfField *self,
                                 gfloat           pixels);

/**
 * lrg_depth_of_field_get_blades:
 * @self: an #LrgDepthOfField
 * @blades: (out) (optional): the number of aperture blades, 0 for round
 * @rotation: (out) (optional): the turn of the opening in degrees
 * @curvature: (out) (optional): how round the blades are
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_depth_of_field_get_blades (LrgDepthOfField *self,
                               guint           *blades,
                               gfloat          *rotation,
                               gfloat          *curvature);

/**
 * lrg_depth_of_field_set_blades:
 * @self: an #LrgDepthOfField
 * @blades: the aperture blades, 3 .. 16, or 0 (default) for a round
 *   opening (1 and 2 count as 0)
 * @rotation: turns the opening, in degrees
 * @curvature: 0 for straight blades (a polygon) .. 1 for a circle
 *
 * The shape of the opening, which is the shape of every highlight out of
 * focus: 5 to 9 straight blades are the polygons of older lenses.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_depth_of_field_set_blades (LrgDepthOfField *self,
                               guint            blades,
                               gfloat           rotation,
                               gfloat           curvature);

/**
 * lrg_depth_of_field_get_coc:
 * @self: an #LrgDepthOfField
 * @distance: world units in front of the camera, along its view axis
 * @fov: the camera's vertical field of view in degrees
 * @image_height: the picture's height in pixels
 *
 * The radius of the blur (circle of confusion) of a point, as the shader
 * computes it: for the focal length f that sees @fov on the sensor, the
 * opening f / aperture times the relative defocus |d - focus| / d times
 * f / (focus - f), scaled from the sensor to the picture.
 *
 * Returns: the radius in pixels, negative in front of the focus, limited
 *   to the largest blur
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_depth_of_field_get_coc (LrgDepthOfField *self,
                            gfloat           distance,
                            gfloat           fov,
                            gint             image_height);

G_END_DECLS
