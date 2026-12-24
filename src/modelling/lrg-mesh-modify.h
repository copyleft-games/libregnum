/* lrg-mesh-modify.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Changes to the shape of an LrgMeshData: smoothing, subdivision,
 * displacement, remeshing and booleans.
 *
 * All of them find neighbours through positions, so uv seams and hard
 * edges, where vertices are doubled, stay closed.  Normals are computed
 * again with the hard edges the mesh had.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

/**
 * LrgMeshBoolean:
 * @LRG_MESH_BOOLEAN_UNION: what is in either mesh
 * @LRG_MESH_BOOLEAN_SUBTRACT: what is in the first but not the second
 * @LRG_MESH_BOOLEAN_INTERSECT: what is in both
 *
 * How lrg_mesh_data_boolean() combines two meshes.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_MESH_BOOLEAN_UNION,
	LRG_MESH_BOOLEAN_SUBTRACT,
	LRG_MESH_BOOLEAN_INTERSECT
} LrgMeshBoolean;

LRG_AVAILABLE_IN_ALL
GType lrg_mesh_boolean_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MESH_BOOLEAN (lrg_mesh_boolean_get_type ())

/**
 * LrgMeshDisplaceFunc:
 * @mesh: the mesh as it was before
 * @vertex: a vertex of it (one of those at @point)
 * @point: (array fixed-size=3): its position
 * @normal: (array fixed-size=3): the direction it will move in, unit length
 * @user_data: (closure): data of the function
 *
 * Tells lrg_mesh_data_displace() how far to move a point.  @vertex gives
 * access to its uv, colour and layers.
 *
 * Returns: the distance along @normal, negative for inward
 *
 * Since: 0.34
 */
typedef gfloat (*LrgMeshDisplaceFunc) (const LrgMeshData *mesh,
                                       guint              vertex,
                                       const gfloat      *point,
                                       const gfloat      *normal,
                                       gpointer           user_data);

/**
 * lrg_mesh_data_smooth_laplacian:
 * @self: an #LrgMeshData
 * @iterations: number of steps
 * @strength: how far a vertex moves to the middle of its neighbours in one
 *   step, 0 .. 1
 * @mask: (nullable): a layer of one component that scales @strength per
 *   vertex, or %NULL
 * @error: (nullable): return location for a #GError
 *
 * Smooths the shape.  It gets smaller with every step.  Open borders are
 * only smoothed along themselves.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_smooth_laplacian (LrgMeshData  *self,
                                         guint         iterations,
                                         gfloat        strength,
                                         const gchar  *mask,
                                         GError      **error);

/**
 * lrg_mesh_data_smooth_taubin:
 * @self: an #LrgMeshData
 * @iterations: number of double steps
 * @lambda: strength of the smoothing step, 0 .. 1 (0.5 is usual)
 * @mu: strength of the step back, a little larger than @lambda (0.53)
 * @mask: (nullable): a layer of one component that scales the effect per
 *   vertex, or %NULL
 * @error: (nullable): return location for a #GError
 *
 * Smooths bumps while keeping the size of the shape (Taubin, 1995).
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_smooth_taubin (LrgMeshData  *self,
                                      guint         iterations,
                                      gfloat        lambda,
                                      gfloat        mu,
                                      const gchar  *mask,
                                      GError      **error);

/**
 * lrg_mesh_data_subdivide:
 * @self: an #LrgMeshData
 * @levels: how often to divide, each making four triangles of one; at most 8,
 *   and no more than make 2^24 (16.8 million) triangles
 * @smooth: %TRUE to round the shape (Loop subdivision), %FALSE to only add
 *   vertices
 * @crease_angle: edges that turn by at least this many degrees stay sharp;
 *   180 for none
 * @error: (nullable): return location for a #GError
 *
 * Divides every triangle.  Uvs, colours, layers and skins are interpolated
 * and submeshes kept.  Tangents are dropped: compute them again.  Open
 * borders become smooth curves.  With @smooth, normals are smooth across every
 * edge that is rounded; hard edges only remain at creases.
 *
 * Returns: %TRUE on success, %FALSE when the mesh is broken or would get
 *   too large (%LRG_MESH_DATA_ERROR_LIMIT); it is then unchanged
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_subdivide (LrgMeshData  *self,
                                  guint         levels,
                                  gboolean      smooth,
                                  gfloat        crease_angle,
                                  GError      **error);

/**
 * lrg_mesh_data_displace:
 * @self: an #LrgMeshData
 * @func: (scope call) (closure user_data): how far each point moves
 * @user_data: data for @func
 * @mask: (nullable): a layer of one component that scales the distance, or
 *   %NULL
 * @error: (nullable): return location for a #GError
 *
 * Moves every point along its normal.  Vertices at the same place move
 * together, along the average of their normals.  Displacement shows no
 * more detail than the mesh has vertices: subdivide first.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_displace (LrgMeshData          *self,
                                 LrgMeshDisplaceFunc   func,
                                 gpointer              user_data,
                                 const gchar          *mask,
                                 GError              **error);

/**
 * lrg_mesh_data_displace_noise:
 * @self: an #LrgMeshData
 * @amplitude: largest distance
 * @frequency: bumps per unit of length
 * @octaves: layers of finer noise, 1 .. 16
 * @seed: another number gives another pattern
 * @mask: (nullable): a layer of one component that scales the distance, or
 *   %NULL
 * @error: (nullable): return location for a #GError
 *
 * lrg_mesh_data_displace() with fractal noise (lrg_noise_fbm3()).
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_displace_noise (LrgMeshData  *self,
                                       gfloat        amplitude,
                                       gfloat        frequency,
                                       gint          octaves,
                                       guint32       seed,
                                       const gchar  *mask,
                                       GError      **error);

/**
 * lrg_mesh_data_transfer_attributes:
 * @self: the mesh to paint
 * @source: a mesh of about the same shape
 * @error: (nullable): return location for a #GError
 *
 * Gives every vertex of @self the colour, layers and skin of the nearest
 * point of @source, and every triangle the submesh.  Existing ones are
 * replaced.  Uvs are not transferred, since a seam would smear across a
 * triangle; use lrg_mesh_data_unwrap().
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_data_transfer_attributes (LrgMeshData        *self,
                                            const LrgMeshData  *source,
                                            GError            **error);

/**
 * lrg_mesh_data_remesh:
 * @self: a mesh that encloses a volume
 * @cell_size: size of the new triangles, or 0 for 1/128 of the longest side
 * @sharp: %TRUE to keep hard edges
 * @error: (nullable): return location for a #GError
 *
 * Builds the shape anew from voxels: even triangles, one closed surface.
 * Overlapping parts are joined, inner surfaces and small holes disappear,
 * and so does everything thinner than a cell.  Colours, layers, skins and
 * submeshes are transferred; uvs are not.
 *
 * Returns: (transfer full) (nullable): a new mesh, or %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_remesh (const LrgMeshData  *self,
                                    gfloat              cell_size,
                                    gboolean            sharp,
                                    GError            **error);

/**
 * lrg_mesh_data_boolean:
 * @a: the first mesh, enclosing a volume
 * @b: the second mesh, in the same space
 * @operation: how to combine them
 * @cell_size: size of the new triangles, or 0 for 1/128 of the longest side
 * @smooth: blend distance where the two meet, 0 for a hard edge; the hard
 *   edges of @a and @b stay either way
 * @error: (nullable): return location for a #GError
 *
 * Combines two meshes through voxels, like lrg_mesh_data_remesh().  This
 * works for any input, also open, overlapping or badly made meshes, but it
 * makes all triangles new: details smaller than a cell are lost, and flat
 * areas get many triangles.  Colours, layers, skins and submeshes come from
 * the nearer mesh; material slots of the same name are joined, as in
 * lrg_mesh_data_append().
 *
 * Returns: (transfer full) (nullable): a new mesh, or %NULL on error; an
 *   empty result is %LRG_MESH_DATA_ERROR_EMPTY
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_boolean (const LrgMeshData  *a,
                                     const LrgMeshData  *b,
                                     LrgMeshBoolean      operation,
                                     gfloat              cell_size,
                                     gfloat              smooth,
                                     GError            **error);

/**
 * lrg_mesh_data_remesh_even:
 * @self: an #LrgMeshData
 * @edge_length: how long edges should be, or 0 for a 64th of the longest side
 * @crease_angle: bends of more than this many degrees are kept as edges, on
 *   top of the ones the normals show; 180 for no others
 * @iterations: how often, 1 .. 100; 10 is usual
 * @error: (nullable): return location for a #GError
 *
 * Replaces the triangles by ones of even size and shape that lie on the same
 * surface: long edges are cut, short ones joined, thin triangles turned, and
 * vertices slide until they are spread evenly.  Unlike lrg_mesh_data_remesh()
 * thin parts stay, and so do open borders, hard edges, seams of the uvs,
 * submeshes, and all attributes and layers.  Vertices on borders, seams and
 * hard edges stay on them, so triangles there are less even.
 *
 * Returns: (transfer full) (nullable): a new mesh, or %NULL on error;
 *   %LRG_MESH_DATA_ERROR_LIMIT when edges of @edge_length would need more
 *   than ten million vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_remesh_even (const LrgMeshData  *self,
                                         gfloat              edge_length,
                                         gfloat              crease_angle,
                                         guint               iterations,
                                         GError            **error);

/**
 * lrg_mesh_data_boolean_exact:
 * @a: the first mesh, closed
 * @b: the second mesh, closed, in the same space
 * @operation: how to combine them
 * @error: (nullable): return location for a #GError
 *
 * Combines two meshes and keeps their triangles: only those where the
 * surfaces meet are cut.  Parts of any thinness stay, and uvs, normals,
 * colours, layers, skins and submeshes are those of the mesh each triangle
 * comes from.  Material slots of the same name are joined.
 *
 * Both meshes must be closed: every edge has as many triangles one way round
 * as the other.  Then the result is closed too, however thin or badly placed
 * things are, so it can be combined again.  Faces that lie in the same plane
 * are handled.  A mesh that is open, for instance a sheet, gives
 * %LRG_MESH_DATA_ERROR_INVALID: use lrg_mesh_data_boolean(), which takes
 * anything and loses detail.
 *
 * Returns: (transfer full) (nullable): a new mesh, or %NULL on error; an
 *   empty result is %LRG_MESH_DATA_ERROR_EMPTY
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_data_boolean_exact (const LrgMeshData  *a,
                                           const LrgMeshData  *b,
                                           LrgMeshBoolean      operation,
                                           GError            **error);

G_END_DECLS
