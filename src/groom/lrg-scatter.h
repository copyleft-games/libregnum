/* lrg-scatter.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgScatter - places copies of meshes over the surface of any LrgMeshData:
 * evenly (blue noise), as densely as a layer says, aligned to the surface
 * and to a flow field, with varied size and colour.  The same settings and
 * seed always give the same result.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../scene/lrg-mesh-data.h"
#include "../scene/lrg-mesh-surface.h"
#include "lrg-groom-shape.h"
#include "lrg-instance-set.h"

G_BEGIN_DECLS

/**
 * LrgGroomFieldFunc:
 * @position: (array fixed-size=3): a point of the surface
 * @normal: (array fixed-size=3): the surface normal there
 * @x: (inout): X of the direction so far, to be changed or replaced; the
 *   direction's length does not matter
 * @y: (inout): its Y
 * @z: (inout): its Z
 * @user_data: the data given with the function
 *
 * Gives the direction things lie in at a point of a body.  It is called
 * on the thread that generates or grows, many times for each strand, and
 * must depend on its arguments only.  Growing a groom layer with such a
 * function uses one thread; a painted layer uses all of them.
 *
 * Since: 0.34
 */
typedef void (*LrgGroomFieldFunc) (const gfloat *position,
                                   const gfloat *normal,
                                   gfloat       *x,
                                   gfloat       *y,
                                   gfloat       *z,
                                   gpointer      user_data);

#define LRG_TYPE_SCATTER (lrg_scatter_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgScatter, lrg_scatter, LRG, SCATTER, GObject)

/**
 * lrg_scatter_new:
 *
 * Creates a scatter of density 10 per square unit, standing on the
 * surface normal.  Set its properties, add prototypes, then call
 * lrg_scatter_generate().
 *
 * Returns: (transfer full): a new #LrgScatter
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgScatter * lrg_scatter_new (void);

/**
 * lrg_scatter_set_vector:
 * @self: an #LrgScatter
 * @name: a three-number property: "direction", "up" or "color"
 * @x: first number
 * @y: second number
 * @z: third number
 *
 * Returns: %FALSE when there is no such property
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_scatter_set_vector (LrgScatter  *self,
                                 const gchar *name,
                                 gfloat       x,
                                 gfloat       y,
                                 gfloat       z);

/**
 * lrg_scatter_get_vector:
 * @self: an #LrgScatter
 * @name: a three-number property
 * @out: (out caller-allocates) (array fixed-size=3): its value
 *
 * Returns: %FALSE when there is no such property
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_scatter_get_vector (LrgScatter  *self,
                                 const gchar *name,
                                 gfloat      *out);

/**
 * lrg_scatter_add_prototype:
 * @self: an #LrgScatter
 * @mesh: what to place (copied); it stands on its origin with +Y up, and
 *   its +Z turns to the direction field
 * @weight: how often it is chosen beside the others (> 0)
 *
 * Adds one of the meshes to place.
 *
 * Returns: its prototype index
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_scatter_add_prototype (LrgScatter        *self,
                                 const LrgMeshData *mesh,
                                 gfloat             weight);

/**
 * lrg_scatter_add_exclusion:
 * @self: an #LrgScatter
 * @shape: an area to keep free; its falloff thins out towards it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_scatter_add_exclusion (LrgScatter    *self,
                                LrgGroomShape *shape);

/**
 * lrg_scatter_add_attractor:
 * @self: an #LrgScatter
 * @shape: something the direction field turns to within its falloff
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_scatter_add_attractor (LrgScatter    *self,
                                LrgGroomShape *shape);

/**
 * lrg_scatter_set_field_func:
 * @self: an #LrgScatter
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   gives directions after the direction property, layer and attractors
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_scatter_set_field_func (LrgScatter        *self,
                                 LrgGroomFieldFunc  func,
                                 gpointer           user_data,
                                 GDestroyNotify     destroy);

/**
 * lrg_scatter_generate:
 * @self: an #LrgScatter
 * @surface: what to place things on
 * @error: (nullable): return location for a #GError
 *
 * Places the instances.  They come in an order in which the first n are
 * evenly spread for every n: a lower detail is the start of the list.
 * Without prototypes the instances are placements only.
 *
 * Returns: (transfer full) (nullable): the placed set, or %NULL when a
 *   named layer or submesh does not exist
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgInstanceSet * lrg_scatter_generate (LrgScatter      *self,
                                       LrgMeshSurface  *surface,
                                       GError         **error);

G_END_DECLS
