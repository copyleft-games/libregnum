/* lrg-condition-surface.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgConditionSurface: the spots of a shape: where they are, how big, and which
 * lie beside each other.  Things of one shape share it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_CONDITION_MAX_CELLS:
 *
 * Most spots of one surface.
 *
 * Since: 0.36
 */
#define LRG_CONDITION_MAX_CELLS (65536)

#define LRG_TYPE_CONDITION_SURFACE (lrg_condition_surface_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgConditionSurface, lrg_condition_surface, LRG, CONDITION_SURFACE, GObject)

/**
 * lrg_condition_surface_new_grid:
 * @columns: spots along u, at least 2
 * @rows: spots along v, at least 2
 * @width: m, along +x
 * @height: m, along -y: the first row is on top, as with #LrgCloth
 *
 * A flat piece, hanging.
 *
 * Returns: (transfer full) (nullable): a new surface, %NULL for sizes that make none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgConditionSurface * lrg_condition_surface_new_grid (guint   columns,
                                                      guint   rows,
                                                      gdouble width,
                                                      gdouble height);

/**
 * lrg_condition_surface_new_mesh:
 * @positions: (array length=n_floats): x, y and z of each corner, in its rest pose
 * @n_floats: three times the number of corners
 * @texcoords: (nullable) (array): u and v of each corner, 0 .. 1 and used once;
 *   %NULL to go by position
 * @indices: (array length=n_indices): three for each triangle
 * @n_indices: three times the number of triangles
 * @cells: how many spots, about
 * @error: return location for a #GError
 *
 * Cuts a mesh in spots.  Without texture coordinates of its own (or when they
 * repeat or overlap) the spots are cubes in space that the mesh goes through: that
 * always works, also for voxels and pieces of broken things.  In either case spots
 * at a seam are neighbours when they touch in space.
 *
 * Returns: (transfer full) (nullable): a new surface, %NULL with @error set
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgConditionSurface * lrg_condition_surface_new_mesh (const gfloat   *positions,
                                                      gsize           n_floats,
                                                      const gfloat   *texcoords,
                                                      const guint32  *indices,
                                                      gsize           n_indices,
                                                      guint           cells,
                                                      GError        **error);

/**
 * lrg_condition_surface_has_texcoords:
 * @self: an #LrgConditionSurface
 *
 * Returns: whether its spots lie in the texture coordinates of the mesh
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_condition_surface_has_texcoords (LrgConditionSurface *self);

/**
 * lrg_condition_surface_get_n_cells:
 * @self: an #LrgConditionSurface
 *
 * Returns: how many spots there are
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_condition_surface_get_n_cells (LrgConditionSurface *self);

/**
 * lrg_condition_surface_get_area:
 * @self: an #LrgConditionSurface
 *
 * Returns: m2
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_surface_get_area (LrgConditionSurface *self);

/**
 * lrg_condition_surface_get_cell:
 * @self: an #LrgConditionSurface
 * @cell: a spot
 * @position: (out caller-allocates) (array fixed-size=3) (nullable): its middle, m
 * @area: (out) (optional): m2
 *
 * Returns: %FALSE past the last one
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_condition_surface_get_cell (LrgConditionSurface *self,
                                         guint                cell,
                                         gfloat              *position,
                                         gdouble             *area);

/**
 * lrg_condition_surface_find_cell:
 * @self: an #LrgConditionSurface
 * @position: (array fixed-size=3): a place, in the rest pose
 *
 * Returns: the spot next to it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_condition_surface_find_cell (LrgConditionSurface *self,
                                       const gfloat        *position);

/**
 * lrg_condition_surface_set_parts:
 * @self: an #LrgConditionSurface
 * @positions: (array length=n_floats): corners of the mesh as it was made
 * @n_floats: how many numbers, three to a corner
 * @parts: (array): for each corner the bone it moves with most
 *
 * Says which part of a body each spot moves with, for lrg_condition_set_pose().  Each
 * spot takes that of the nearest corner.  Do it once, before anything uses the shape.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_condition_surface_set_parts (LrgConditionSurface *self,
                                      const gfloat        *positions,
                                      gsize                n_floats,
                                      const guint8        *parts);

/**
 * lrg_condition_surface_get_memory:
 * @self: an #LrgConditionSurface
 *
 * Returns: bytes, once for all things of this shape
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gsize lrg_condition_surface_get_memory (LrgConditionSurface *self);

G_END_DECLS
