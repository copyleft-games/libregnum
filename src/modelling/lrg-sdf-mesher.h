/* lrg-sdf-mesher.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSdfMesher - turns a signed distance field into a triangle mesh.
 *
 * The method is a manifold form of surface nets (dual marching cubes):
 * every grid cell the surface passes through gets one vertex per sheet of
 * surface in it, moved onto the surface with a few Newton steps.  All
 * triangles face outward and the normals are the gradient of the field.
 * With sharp features on, vertices are placed on the edges and corners of
 * the shape instead (dual contouring).
 *
 * The grid is worked off in slabs, so memory follows the area of the
 * grid, not its volume.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "../scene/lrg-mesh-data.h"
#include "../shading/lrg-sdf.h"

G_BEGIN_DECLS

/**
 * LRG_SDF_MESHER_MAX_RESOLUTION:
 *
 * Most cells along one axis.
 *
 * Since: 0.34
 */
#define LRG_SDF_MESHER_MAX_RESOLUTION (8192)

/**
 * LrgSdfMaterialFunc:
 * @point: (array fixed-size=3): a point on the surface
 * @normal: (array fixed-size=3): the unit normal there
 * @color: (inout) (array fixed-size=4): the linear RGBA colour of the
 *   point, white on entry
 * @user_data: (closure): data of the function
 *
 * Colours a point of a distance field.  It is called once per vertex, from
 * several threads when the mesher uses several.
 *
 * Returns: the material slot at @point (0 for a mesh of one material)
 *
 * Since: 0.34
 */
typedef guint (*LrgSdfMaterialFunc) (const gfloat *point,
                                     const gfloat *normal,
                                     gfloat       *color,
                                     gpointer      user_data);

#define LRG_TYPE_SDF_MESHER (lrg_sdf_mesher_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSdfMesher, lrg_sdf_mesher, LRG, SDF_MESHER, GObject)

/**
 * lrg_sdf_mesher_new:
 *
 * Creates a mesher for the box from -1 to 1 with 64 cells along each
 * axis, one thread, and closed ends.
 *
 * Returns: (transfer full): a new #LrgSdfMesher
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgSdfMesher * lrg_sdf_mesher_new (void);

/**
 * lrg_sdf_mesher_set_bounds:
 * @self: an #LrgSdfMesher
 * @min: (array fixed-size=3): the lowest corner
 * @max: (array fixed-size=3): the highest corner
 *
 * Sets the box that is searched for a surface.
 *
 * Returns: %FALSE (nothing changed) when the box is empty or not finite
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sdf_mesher_set_bounds (LrgSdfMesher *self,
                                    const gfloat *min,
                                    const gfloat *max);

/**
 * lrg_sdf_mesher_get_bounds:
 * @self: an #LrgSdfMesher
 * @out_min: (out caller-allocates) (array fixed-size=3): the lowest corner
 * @out_max: (out caller-allocates) (array fixed-size=3): the highest corner
 *
 * Gets the box that is searched for a surface.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_mesher_get_bounds (LrgSdfMesher *self,
                                gfloat       *out_min,
                                gfloat       *out_max);

/**
 * lrg_sdf_mesher_set_resolution:
 * @self: an #LrgSdfMesher
 * @resolution: cells along the longest side of the bounds, at least 1
 *
 * Sets the size of a cell from the bounds.  Used while the cell size is 0.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_mesher_set_resolution (LrgSdfMesher *self,
                                    guint         resolution);

/**
 * lrg_sdf_mesher_get_resolution:
 * @self: an #LrgSdfMesher
 *
 * Returns: cells along the longest side of the bounds
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sdf_mesher_get_resolution (LrgSdfMesher *self);

/**
 * lrg_sdf_mesher_set_cell_size:
 * @self: an #LrgSdfMesher
 * @cell_size: the edge length of a cell, or 0 to follow the resolution
 *
 * Sets the size of a cell in units of the field.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_mesher_set_cell_size (LrgSdfMesher *self,
                                   gfloat        cell_size);

/**
 * lrg_sdf_mesher_get_cell_size:
 * @self: an #LrgSdfMesher
 *
 * Returns: the edge length of a cell, 0 when it follows the resolution
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sdf_mesher_get_cell_size (LrgSdfMesher *self);

/**
 * lrg_sdf_mesher_set_threads:
 * @self: an #LrgSdfMesher
 * @threads: number of threads, or 0 for one per processor
 *
 * Sets how many threads call the field and the material function.  With
 * more than one, both must be safe to call from several threads at once
 * (pure functions are).  The default is 1.  The result does not depend on
 * it.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_mesher_set_threads (LrgSdfMesher *self,
                                 guint         threads);

/**
 * lrg_sdf_mesher_get_threads:
 * @self: an #LrgSdfMesher
 *
 * Returns: the number of threads, 0 for one per processor
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_sdf_mesher_get_threads (LrgSdfMesher *self);

/**
 * lrg_sdf_mesher_set_lipschitz:
 * @self: an #LrgSdfMesher
 * @lipschitz: how many times too large the field may report a distance (1
 *   for a true distance), or 0 when that is not known
 *
 * Lets the mesher skip space.  With a value the surface is never closer
 * than the reported distance divided by @lipschitz, so blocks far from it
 * need one evaluation instead of hundreds.  With capped bounds, which are a
 * true distance, a value under 1 counts as 1.  A value that is too small
 * makes holes.  0, the default, evaluates every grid point.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_mesher_set_lipschitz (LrgSdfMesher *self,
                                   gfloat        lipschitz);

/**
 * lrg_sdf_mesher_get_lipschitz:
 * @self: an #LrgSdfMesher
 *
 * Returns: the value of lrg_sdf_mesher_set_lipschitz()
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sdf_mesher_get_lipschitz (LrgSdfMesher *self);

/**
 * lrg_sdf_mesher_set_capped:
 * @self: an #LrgSdfMesher
 * @capped: %TRUE to close the mesh where the shape leaves the bounds
 *
 * With %TRUE, the default, the result is the part of the shape inside the
 * bounds, a closed solid.  With %FALSE the surface ends in open borders.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_mesher_set_capped (LrgSdfMesher *self,
                                gboolean      capped);

/**
 * lrg_sdf_mesher_get_capped:
 * @self: an #LrgSdfMesher
 *
 * Returns: %TRUE when the mesh is closed at the bounds
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sdf_mesher_get_capped (LrgSdfMesher *self);

/**
 * lrg_sdf_mesher_set_sharp:
 * @self: an #LrgSdfMesher
 * @sharp: %TRUE to reproduce hard edges and corners
 *
 * Without this, edges are shaded round over about one cell, and features
 * finer than that are softened.  With it, vertices are put on every edge and
 * corner, and the normals are split where the surface turns by the crease
 * angle.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_mesher_set_sharp (LrgSdfMesher *self,
                               gboolean      sharp);

/**
 * lrg_sdf_mesher_get_sharp:
 * @self: an #LrgSdfMesher
 *
 * Returns: %TRUE when hard edges are reproduced
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sdf_mesher_get_sharp (LrgSdfMesher *self);

/**
 * lrg_sdf_mesher_set_crease_angle:
 * @self: an #LrgSdfMesher
 * @degrees: the angle from which an edge is shaded hard, 0 .. 180
 *
 * Used with sharp features.  The default is 30.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_mesher_set_crease_angle (LrgSdfMesher *self,
                                      gfloat        degrees);

/**
 * lrg_sdf_mesher_get_crease_angle:
 * @self: an #LrgSdfMesher
 *
 * Returns: the angle from which an edge is shaded hard
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_sdf_mesher_get_crease_angle (LrgSdfMesher *self);

/**
 * lrg_sdf_mesher_set_max_memory:
 * @self: an #LrgSdfMesher
 * @bytes: most bytes for the grid, at least 65536
 *
 * Limits the working memory.  The mesher makes its slabs thinner to stay
 * under it, which costs some speed with several threads, and fails when
 * even one layer of cells does not fit.  The mesh itself is not counted.
 * The default is 256 MiB.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_mesher_set_max_memory (LrgSdfMesher *self,
                                    guint64       bytes);

/**
 * lrg_sdf_mesher_get_max_memory:
 * @self: an #LrgSdfMesher
 *
 * Returns: most bytes for the grid
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_sdf_mesher_get_max_memory (LrgSdfMesher *self);

/**
 * lrg_sdf_mesher_set_material_func:
 * @self: an #LrgSdfMesher
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   colours a point, or %NULL
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Sets a function that gives every vertex a colour and a material slot.
 * With it the mesh gets vertex colours, and one submesh per slot when
 * there is more than one (or one that is not 0).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_sdf_mesher_set_material_func (LrgSdfMesher       *self,
                                       LrgSdfMaterialFunc  func,
                                       gpointer            user_data,
                                       GDestroyNotify      destroy);

/**
 * lrg_sdf_mesher_build:
 * @self: an #LrgSdfMesher
 * @func: (scope call) (closure user_data): the distance field, negative
 *   inside
 * @user_data: data for @func
 * @error: (nullable): return location for a #GError
 *
 * Meshes the surface where @func is 0.  The mesh has positions and
 * normals, and no uvs (see lrg_mesh_data_unwrap()).  A field without a
 * surface in the bounds is an error (%LRG_MESH_DATA_ERROR_EMPTY).
 *
 * @func does not have to be an exact distance, only continuous, but its
 * slope near the surface should not be far from 1.
 *
 * Returns: (transfer full) (nullable): a new mesh, or %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_sdf_mesher_build (LrgSdfMesher  *self,
                                    LrgSdf3Func    func,
                                    gpointer       user_data,
                                    GError       **error);

/**
 * lrg_sdf_mesher_build_shape:
 * @self: an #LrgSdfMesher
 * @shape: the shape to mesh
 * @error: (nullable): return location for a #GError
 *
 * Meshes a shape graph with the resolution, cell size, sharpness, crease
 * angle, capping, memory limit and threads of @self.  The bounds and the
 * space skipping come from @shape; the bounds of @self are only used for a
 * shape without its own (a plane).  Colours and material slots come from
 * the shape unless a material function is set.
 *
 * The resolution counts along the shape.  Only where a strong bend or twist
 * leaves its size uncertain (see lrg_sdf_shape_get_bounds()) it counts along
 * a larger box: set a cell size there.
 *
 * Shapes made from a C function are always evaluated on one thread.
 *
 * Returns: (transfer full) (nullable): a new mesh, or %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_sdf_mesher_build_shape (LrgSdfMesher  *self,
                                          LrgSdfShape   *shape,
                                          GError       **error);

G_END_DECLS
