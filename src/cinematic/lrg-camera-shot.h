/* lrg-camera-shot.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCameraShot: everything a frame renderer needs to know about the
 * camera at one moment.
 *
 * An #LrgWorld3DView (pose, field of view, clip planes, size) plus the
 * lens and film: focal length, aperture, focus, squeeze, shutter and
 * exposure.  It is plain data: taken from an entity or a camera, blended
 * with another, and handed to an #LrgFrameRenderer.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../world3d/lrg-world3d-renderer.h"
#include "../photomode/lrg-photo-dof.h"

G_BEGIN_DECLS

typedef struct _LrgCameraShot LrgCameraShot;

/**
 * LrgCameraShot:
 * @view: pose, projection, clip planes, cull mask and picture size
 * @focal_length: focal length in millimetres
 * @picture_height: height in millimetres of the sensor area the picture
 *   covers; with @focal_length it gives @view's fovy
 * @f_number: the aperture, or 0 for a pinhole (everything sharp)
 * @focus_distance: distance along the view direction that is sharp, world
 *   units
 * @squeeze: anamorphic squeeze; out-of-focus highlights are this many
 *   times taller than wide
 * @meters_per_unit: metres in one world unit
 * @shutter_angle: degrees of the frame the shutter is open (0 .. 360)
 * @exposure: stops the renderer brightens the picture by (a gain of 2 to
 *   this power on linear light)
 *
 * A camera at one moment.
 *
 * Since: 0.34
 */
struct _LrgCameraShot
{
	LrgWorld3DView view;
	gfloat         focal_length;
	gfloat         picture_height;
	gfloat         f_number;
	gfloat         focus_distance;
	gfloat         squeeze;
	gfloat         meters_per_unit;
	gfloat         shutter_angle;
	gfloat         exposure;

	/*< private >*/
	gpointer       _reserved[4];
};

/**
 * lrg_camera_shot_get_type:
 *
 * Returns: the boxed #GType of #LrgCameraShot
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GType lrg_camera_shot_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_CAMERA_SHOT (lrg_camera_shot_get_type ())

/**
 * lrg_camera_shot_init:
 * @shot: (out caller-allocates): the shot to fill
 * @width: picture width in pixels
 * @height: picture height in pixels
 *
 * lrg_world3d_view_init()'s view through a pinhole on a 24 mm tall
 * picture, a closed shutter and no exposure change.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_shot_init (LrgCameraShot *shot,
                           gint           width,
                           gint           height);

/**
 * lrg_camera_shot_init_from_entity:
 * @shot: (out caller-allocates): the shot to fill
 * @entity: an entity, looking down its local -Z
 * @width: picture width in pixels
 * @height: picture height in pixels
 * @fps: frames per second the exposure is computed for, or 0 for the
 *   physical camera's own
 *
 * The shot of @entity's camera now: its world pose; projection, clip
 * planes and cull mask of its #LrgCameraComponent; lens, shutter and
 * exposure of its #LrgPhysicalCamera (whose field of view, computed for
 * this picture's shape, then replaces the component's).  Without a
 * physical camera the shot is a pinhole with a closed shutter.
 *
 * Returns: whether the entity has either component (the shot is filled
 *   either way)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_camera_shot_init_from_entity (LrgCameraShot *shot,
                                           LrgEntity3D   *entity,
                                           gint           width,
                                           gint           height,
                                           gfloat         fps);

/**
 * lrg_camera_shot_init_from_camera:
 * @shot: (out caller-allocates): the shot to fill
 * @camera: a 3D camera
 * @width: picture width in pixels
 * @height: picture height in pixels
 * @fps: as in lrg_camera_shot_init_from_entity()
 *
 * The shot of @camera.  A camera that belongs to an #LrgCameraComponent is
 * read from its entity; any other one is lrg_world3d_view_init_from_camera()
 * through a pinhole.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_shot_init_from_camera (LrgCameraShot *shot,
                                       LrgCamera3D   *camera,
                                       gint           width,
                                       gint           height,
                                       gfloat         fps);

/**
 * lrg_camera_shot_copy:
 * @shot: a shot
 *
 * Returns: (transfer full): a heap copy
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCameraShot * lrg_camera_shot_copy (const LrgCameraShot *shot);

/**
 * lrg_camera_shot_free:
 * @shot: (nullable): a shot from lrg_camera_shot_copy()
 *
 * Frees a heap copy.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_shot_free (LrgCameraShot *shot);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgCameraShot, lrg_camera_shot_free)

/**
 * lrg_camera_shot_blend:
 * @a: the shot at @t = 0
 * @b: the shot at @t = 1
 * @t: the blend, 0 .. 1
 * @out: (out caller-allocates): the blended shot (may be @a or @b)
 *
 * A camera between two others: the position moves in a straight line, the
 * orientation turns the short way, the focal length zooms by equal ratios,
 * the focus moves evenly in dioptres, aperture and exposure change by
 * equal stops.  Size and projection kind come from @a below 0.5 and from
 * @b from there on.  Blending with a pinhole keeps the other's aperture.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_shot_blend (const LrgCameraShot *a,
                            const LrgCameraShot *b,
                            gfloat               t,
                            LrgCameraShot       *out);

/**
 * lrg_camera_shot_get_rotation:
 * @shot: a shot
 * @out: (out caller-allocates) (array fixed-size=4): the camera's rotation
 *   (x, y, z, w); it looks down its -Z
 *
 * Gets the orientation of the shot's view.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_shot_get_rotation (const LrgCameraShot *shot,
                                   gfloat              *out);

/**
 * lrg_camera_shot_apply:
 * @shot: a shot
 * @camera: the camera to move
 *
 * Gives @camera the shot's pose, projection and field of view, for a game
 * that shows a blended shot with its own renderer.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_shot_apply (const LrgCameraShot *shot,
                            LrgCamera3D         *camera);

/**
 * lrg_camera_shot_get_lens_radius:
 * @shot: a shot
 *
 * The radius of the lens opening, focal length / (2 f-number), in world
 * units: what a path tracer or an accumulating renderer samples.
 *
 * Returns: the radius, 0 for a pinhole or an orthographic view
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_camera_shot_get_lens_radius (const LrgCameraShot *shot);

/**
 * lrg_camera_shot_get_blur:
 * @shot: a shot
 * @distance: a distance along the view direction, world units
 *
 * The radius of the circle a point at @distance becomes, from the thin
 * lens equation.
 *
 * Returns: the radius in pixels of the shot's picture, 0 when in focus
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_camera_shot_get_blur (const LrgCameraShot *shot,
                                 gfloat               distance);

/**
 * lrg_camera_shot_jitter:
 * @shot: a shot
 * @lens_x: a point on the unit disc of the lens, to the right
 * @lens_y: the same, upward
 * @pixel_x: a shift of the picture in pixels, to the right
 * @pixel_y: the same, downward
 * @out: (out caller-allocates): the view of that sample (may not alias)
 *
 * One of the many views whose average is the picture through a lens: the
 * eye moves to a point of the opening and keeps looking at the centre of
 * the plane in focus.  The pixel shift gives each view its own place in
 * the pixel, which antialiases the average.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_shot_jitter (const LrgCameraShot *shot,
                             gfloat               lens_x,
                             gfloat               lens_y,
                             gfloat               pixel_x,
                             gfloat               pixel_y,
                             LrgWorld3DView      *out);

/**
 * lrg_camera_shot_configure_dof:
 * @shot: a shot
 * @dof: the effect to configure
 *
 * Sets up an #LrgPhotoDof to blur as this lens does.  The effect assumes a
 * 24 mm tall sensor; the f-number is converted so other sensors blur the
 * right amount, and what does not fit its f/1 .. f/32 range goes into its
 * strength.  A pinhole turns the effect off.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_shot_configure_dof (const LrgCameraShot *shot,
                                    LrgPhotoDof         *dof);

G_END_DECLS
