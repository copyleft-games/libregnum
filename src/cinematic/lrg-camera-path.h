/* lrg-camera-path.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCameraPath: a smooth curve through points, travelled at an even
 * speed: the rails an #LrgDollyRig rides on.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"

G_BEGIN_DECLS

#define LRG_TYPE_CAMERA_PATH (lrg_camera_path_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCameraPath, lrg_camera_path, LRG, CAMERA_PATH, GObject)

/**
 * lrg_camera_path_new:
 *
 * Creates an open path without points.
 *
 * Returns: (transfer full): a new #LrgCameraPath
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgCameraPath * lrg_camera_path_new (void);

/**
 * lrg_camera_path_add_point:
 * @self: an #LrgCameraPath
 * @x: X
 * @y: Y
 * @z: Z
 *
 * Adds a point at the end.  The curve (a centripetal Catmull-Rom spline)
 * passes through every point, without loops or cusps between close ones.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_path_add_point (LrgCameraPath *self,
                                gfloat         x,
                                gfloat         y,
                                gfloat         z);

/**
 * lrg_camera_path_set_points:
 * @self: an #LrgCameraPath
 * @xyz: (array) (nullable): @n_points x 3 floats
 * @n_points: the number of points
 *
 * Replaces every point.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_path_set_points (LrgCameraPath *self,
                                 const gfloat  *xyz,
                                 guint          n_points);

/**
 * lrg_camera_path_get_n_points:
 * @self: an #LrgCameraPath
 *
 * Returns: the number of points
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_camera_path_get_n_points (LrgCameraPath *self);

/**
 * lrg_camera_path_get_closed:
 * @self: an #LrgCameraPath
 *
 * Returns: whether the last point leads back to the first
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_camera_path_get_closed (LrgCameraPath *self);

/**
 * lrg_camera_path_set_closed:
 * @self: an #LrgCameraPath
 * @closed: whether the path is a loop (needs three points)
 *
 * Opens or closes the path.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_camera_path_set_closed (LrgCameraPath *self,
                                 gboolean       closed);

/**
 * lrg_camera_path_get_length:
 * @self: an #LrgCameraPath
 *
 * Returns: the length of the curve, 0 with fewer than two points
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_camera_path_get_length (LrgCameraPath *self);

/**
 * lrg_camera_path_evaluate:
 * @self: an #LrgCameraPath
 * @distance: how far along the curve, from its start; clamped to the ends
 *   of an open path, wrapped on a closed one
 * @out_position: (out caller-allocates) (array fixed-size=3): the point
 * @out_tangent: (out caller-allocates) (array fixed-size=3) (nullable):
 *   the unit direction of travel
 *
 * The point a given distance along the path: equal steps in @distance are
 * equal steps in space.
 *
 * Returns: %FALSE for a path without points (nothing is written)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_camera_path_evaluate (LrgCameraPath *self,
                                   gfloat         distance,
                                   gfloat        *out_position,
                                   gfloat        *out_tangent);

G_END_DECLS
