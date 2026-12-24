/* lrg-mesh-surface.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshSurface - spatial queries on the surface of an #LrgMeshData:
 * random points (evenly by area, or by a density layer), the closest
 * point, and ray casts.
 *
 * A surface is a snapshot: it copies the mesh when it is made and never
 * changes, so any number of threads may query it at once and later edits
 * of the mesh do not reach it.  Make a new one after editing.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-mesh-data.h"

G_BEGIN_DECLS

/* ==========================================================================
 * LrgMeshPoint
 * ========================================================================== */

typedef struct _LrgMeshPoint LrgMeshPoint;

/**
 * LrgMeshPoint:
 * @triangle: the triangle the point is on
 * @u: weight of the triangle's second vertex
 * @v: weight of the triangle's third vertex (the first weighs 1 - u - v)
 * @position: the point
 * @normal: the interpolated vertex normal, unit length; the face normal
 *   for a mesh without normals
 * @face_normal: the normal of the flat triangle (counter-clockwise side)
 * @distance: distance from the query point or along the ray (in units of
 *   the direction's length); 0 for a sampled point
 * @backface: whether the query point or the ray's origin is behind the
 *   triangle
 *
 * A point on a mesh surface.  Pass @triangle, @u and @v to
 * lrg_mesh_data_interpolate() and its siblings for uvs, colours, layers
 * and skins at the point.
 *
 * Since: 0.34
 */
struct _LrgMeshPoint
{
	guint    triangle;
	gfloat   u;
	gfloat   v;
	gfloat   position[3];
	gfloat   normal[3];
	gfloat   face_normal[3];
	gfloat   distance;
	gboolean backface;
};

LRG_AVAILABLE_IN_ALL
GType lrg_mesh_point_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MESH_POINT (lrg_mesh_point_get_type ())

/**
 * lrg_mesh_point_copy:
 * @point: an #LrgMeshPoint
 *
 * Returns: (transfer full): a heap copy of @point
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshPoint * lrg_mesh_point_copy (const LrgMeshPoint *point);

/**
 * lrg_mesh_point_free:
 * @point: (nullable): a heap #LrgMeshPoint
 *
 * Frees a point made by lrg_mesh_point_copy().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_point_free (LrgMeshPoint *point);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgMeshPoint, lrg_mesh_point_free)

/* ==========================================================================
 * LrgMeshSurface
 * ========================================================================== */

#define LRG_TYPE_MESH_SURFACE (lrg_mesh_surface_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMeshSurface, lrg_mesh_surface, LRG, MESH_SURFACE, GObject)

/**
 * lrg_mesh_surface_new:
 * @mesh: the mesh (copied)
 * @density_layer: (nullable): name of a 1-component layer that weights
 *   random points (values below 0 count as 0), %NULL for an even spread
 * @error: (nullable): return location for a #GError
 *
 * Builds the queries for @mesh.  An empty mesh works: every query then
 * finds nothing.
 *
 * Returns: (transfer full) (nullable): the surface, or %NULL when an
 *   index is out of range or there is no such 1-component layer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshSurface * lrg_mesh_surface_new (const LrgMeshData  *mesh,
                                       const gchar        *density_layer,
                                       GError            **error);

/**
 * lrg_mesh_surface_get_mesh:
 * @self: an #LrgMeshSurface
 *
 * Returns: (transfer none): the mesh as it was when the surface was made;
 *   do not modify it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const LrgMeshData * lrg_mesh_surface_get_mesh (LrgMeshSurface *self);

/**
 * lrg_mesh_surface_get_bvh:
 * @self: an #LrgMeshSurface
 *
 * Returns: (transfer none): the hierarchy over the triangles, for bulk
 *   ray work
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgBakeBvh * lrg_mesh_surface_get_bvh (LrgMeshSurface *self);

/**
 * lrg_mesh_surface_get_area:
 * @self: an #LrgMeshSurface
 *
 * Returns: the surface area
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_mesh_surface_get_area (LrgMeshSurface *self);

/**
 * lrg_mesh_surface_get_weight:
 * @self: an #LrgMeshSurface
 *
 * Gets the integral of the density over the surface (the area without a
 * density layer).  Points per unit of area at density 1, times this, is
 * how many points to sample.
 *
 * Returns: the integral
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_mesh_surface_get_weight (LrgMeshSurface *self);

/**
 * lrg_mesh_surface_get_point:
 * @self: an #LrgMeshSurface
 * @triangle: a triangle index
 * @u: weight of the second vertex
 * @v: weight of the third vertex
 * @out_point: (out caller-allocates): the point
 *
 * Evaluates the surface at known coordinates.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_surface_get_point (LrgMeshSurface *self,
                                 guint           triangle,
                                 gfloat          u,
                                 gfloat          v,
                                 LrgMeshPoint   *out_point);

/**
 * lrg_mesh_surface_sample:
 * @self: an #LrgMeshSurface
 * @r1: a random number, 0 .. 1 (picks the triangle)
 * @r2: a random number, 0 .. 1
 * @r3: a random number, 0 .. 1
 * @out_point: (out caller-allocates): the point
 *
 * Maps three uniform numbers to a point whose density is even over the
 * area, or follows the density layer exactly (also inside a triangle).
 *
 * Returns: %FALSE when there is no surface to sample (no area, or zero
 *   density everywhere)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_surface_sample (LrgMeshSurface *self,
                                  gdouble         r1,
                                  gdouble         r2,
                                  gdouble         r3,
                                  LrgMeshPoint   *out_point);

/**
 * lrg_mesh_surface_sample_points: (skip)
 * @self: an #LrgMeshSurface
 * @n_points: how many points to make
 * @seed: random seed; the same seed gives the same points
 * @out_n_points: (out): @n_points, or 0 when there is no surface to sample
 *
 * Makes many independent random points.  Language bindings call
 * lrg_mesh_surface_sample() instead (they cannot own a block of structs).
 *
 * Returns: (transfer full) (array length=out_n_points) (nullable): the
 *   points in one block, free with g_free()
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshPoint * lrg_mesh_surface_sample_points (LrgMeshSurface *self,
                                               guint           n_points,
                                               guint32         seed,
                                               guint          *out_n_points);

/**
 * lrg_mesh_surface_closest_point:
 * @self: an #LrgMeshSurface
 * @point: (array fixed-size=3): the query point
 * @max_distance: farthest accepted distance (%G_MAXFLOAT for any)
 * @out_point: (out caller-allocates) (optional): the closest surface point
 *
 * Returns: %TRUE when there is surface within @max_distance
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_surface_closest_point (LrgMeshSurface *self,
                                         const gfloat   *point,
                                         gfloat          max_distance,
                                         LrgMeshPoint   *out_point);

/**
 * lrg_mesh_surface_ray_cast:
 * @self: an #LrgMeshSurface
 * @origin: (array fixed-size=3): ray origin
 * @direction: (array fixed-size=3): ray direction (need not be unit length)
 * @max_distance: farthest accepted distance in units of the direction's
 *   length (%G_MAXFLOAT for any)
 * @out_point: (out caller-allocates) (optional): the first hit
 *
 * Finds the first triangle the ray hits, from either side.
 *
 * Returns: %TRUE on a hit
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_surface_ray_cast (LrgMeshSurface *self,
                                    const gfloat   *origin,
                                    const gfloat   *direction,
                                    gfloat          max_distance,
                                    LrgMeshPoint   *out_point);

G_END_DECLS
