/* lrg-groom-shape.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroomShape - a simple solid in the space of a body, used by scatters
 * and groom layers to keep an area free, to cut strands, or to draw them
 * somewhere.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"

G_BEGIN_DECLS

/**
 * LrgGroomShapeKind:
 * @LRG_GROOM_SHAPE_SPHERE: a ball of the radius around `start`
 * @LRG_GROOM_SHAPE_CAPSULE: a rod of the radius from `start` to `end`
 * @LRG_GROOM_SHAPE_BOX: a box of `size` (full extents) centred on `start`,
 *   its edges rounded by the radius, or by half its thinnest side when that
 *   is less
 * @LRG_GROOM_SHAPE_PLANE: everything on the side of the plane through
 *   `start` that `end` (a direction, the plane's normal) points to
 *
 * The form of an #LrgGroomShape.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_GROOM_SHAPE_SPHERE,
	LRG_GROOM_SHAPE_CAPSULE,
	LRG_GROOM_SHAPE_BOX,
	LRG_GROOM_SHAPE_PLANE
} LrgGroomShapeKind;

LRG_AVAILABLE_IN_ALL
GType lrg_groom_shape_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_GROOM_SHAPE_KIND (lrg_groom_shape_kind_get_type ())

#define LRG_TYPE_GROOM_SHAPE (lrg_groom_shape_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroomShape, lrg_groom_shape, LRG, GROOM_SHAPE, GObject)

/**
 * lrg_groom_shape_new_sphere:
 * @x: centre X
 * @y: centre Y
 * @z: centre Z
 * @radius: the radius
 *
 * Returns: (transfer full): a ball
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomShape * lrg_groom_shape_new_sphere (gfloat x,
                                            gfloat y,
                                            gfloat z,
                                            gfloat radius);

/**
 * lrg_groom_shape_new_capsule:
 * @start: (array fixed-size=3): one end of the core
 * @end: (array fixed-size=3): the other end
 * @radius: the radius
 *
 * Returns: (transfer full): a rod with round ends
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomShape * lrg_groom_shape_new_capsule (const gfloat *start,
                                             const gfloat *end,
                                             gfloat        radius);

/**
 * lrg_groom_shape_new_box:
 * @center: (array fixed-size=3): the centre
 * @size: (array fixed-size=3): the full extents
 *
 * Returns: (transfer full): an axis-aligned box
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomShape * lrg_groom_shape_new_box (const gfloat *center,
                                         const gfloat *size);

/**
 * lrg_groom_shape_new_plane:
 * @point: (array fixed-size=3): a point of the plane
 * @normal: (array fixed-size=3): the direction of the half space that
 *   counts as inside
 *
 * Returns: (transfer full): a half space
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomShape * lrg_groom_shape_new_plane (const gfloat *point,
                                           const gfloat *normal);

/**
 * lrg_groom_shape_set_vector:
 * @self: an #LrgGroomShape
 * @name: a three-number property: "start", "end" or "size"
 * @x: first number
 * @y: second number
 * @z: third number
 *
 * Sets a three-number property, whose GObject value is the text "x y z".
 *
 * Returns: %FALSE when there is no such property
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_groom_shape_set_vector (LrgGroomShape *self,
                                     const gchar   *name,
                                     gfloat         x,
                                     gfloat         y,
                                     gfloat         z);

/**
 * lrg_groom_shape_get_vector:
 * @self: an #LrgGroomShape
 * @name: a three-number property
 * @out: (out caller-allocates) (array fixed-size=3): its value
 *
 * Returns: %FALSE when there is no such property
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_groom_shape_get_vector (LrgGroomShape *self,
                                     const gchar   *name,
                                     gfloat        *out);

/**
 * lrg_groom_shape_get_distance:
 * @self: an #LrgGroomShape
 * @point: (array fixed-size=3): a position
 *
 * Returns: the distance from @point to the shape's surface, negative inside
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_groom_shape_get_distance (LrgGroomShape *self,
                                     const gfloat  *point);

G_END_DECLS
