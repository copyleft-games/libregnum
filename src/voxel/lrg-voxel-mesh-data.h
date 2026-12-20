/* lrg-voxel-mesh-data.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelMeshData - the CPU output of the voxel meshers: positions,
 * normals, texture coordinates, RGBA colours and a 32-bit triangle list.
 * Headless and inspectable; split into GPU meshes of at most 65535
 * vertices, merged into static batches, or skinned.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-fluid-types.h"

G_BEGIN_DECLS

/**
 * LRG_VOXEL_MESH_MAX_PART_VERTICES:
 *
 * The most vertices one GPU mesh part may have (16-bit indices).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_MESH_MAX_PART_VERTICES (65535)

#define LRG_TYPE_VOXEL_MESH_DATA (lrg_voxel_mesh_data_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelMeshData, lrg_voxel_mesh_data, LRG, VOXEL_MESH_DATA, GObject)

/**
 * lrg_voxel_mesh_data_new:
 *
 * Returns: (transfer full): an empty mesh
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelMeshData *
lrg_voxel_mesh_data_new (void);

/**
 * lrg_voxel_mesh_data_clear:
 * @self: an #LrgVoxelMeshData
 *
 * Removes every vertex and index.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesh_data_clear (LrgVoxelMeshData *self);

/**
 * lrg_voxel_mesh_data_is_empty:
 * @self: an #LrgVoxelMeshData
 *
 * Returns: %TRUE when there are no triangles
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesh_data_is_empty (LrgVoxelMeshData *self);

/**
 * lrg_voxel_mesh_data_get_vertex_count:
 * @self: an #LrgVoxelMeshData
 *
 * Returns: the number of vertices
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_mesh_data_get_vertex_count (LrgVoxelMeshData *self);

/**
 * lrg_voxel_mesh_data_get_index_count:
 * @self: an #LrgVoxelMeshData
 *
 * Returns: the number of indices (three per triangle)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_mesh_data_get_index_count (LrgVoxelMeshData *self);

/**
 * lrg_voxel_mesh_data_get_positions:
 * @self: an #LrgVoxelMeshData
 * @out_n_floats: (out) (optional): 3 x the vertex count
 *
 * Returns: (array length=out_n_floats) (transfer none) (nullable): the
 *   positions
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gfloat *
lrg_voxel_mesh_data_get_positions (LrgVoxelMeshData *self,
                                   guint            *out_n_floats);

/**
 * lrg_voxel_mesh_data_get_normals:
 * @self: an #LrgVoxelMeshData
 * @out_n_floats: (out) (optional): 3 x the vertex count
 *
 * Returns: (array length=out_n_floats) (transfer none) (nullable): unit
 *   normals
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gfloat *
lrg_voxel_mesh_data_get_normals (LrgVoxelMeshData *self,
                                 guint            *out_n_floats);

/**
 * lrg_voxel_mesh_data_get_texcoords:
 * @self: an #LrgVoxelMeshData
 * @out_n_floats: (out) (optional): 2 x the vertex count
 *
 * Returns: (array length=out_n_floats) (transfer none) (nullable): texture
 *   coordinates
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gfloat *
lrg_voxel_mesh_data_get_texcoords (LrgVoxelMeshData *self,
                                   guint            *out_n_floats);

/**
 * lrg_voxel_mesh_data_get_colors:
 * @self: an #LrgVoxelMeshData
 * @out_n_bytes: (out) (optional): 4 x the vertex count
 *
 * Returns: (array length=out_n_bytes) (transfer none) (nullable): RGBA
 *   colours (block colour x ambient occlusion x baked light)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const guint8 *
lrg_voxel_mesh_data_get_colors (LrgVoxelMeshData *self,
                                guint            *out_n_bytes);

/**
 * lrg_voxel_mesh_data_get_indices:
 * @self: an #LrgVoxelMeshData
 * @out_n_indices: (out) (optional): the index count
 *
 * Returns: (array length=out_n_indices) (transfer none) (nullable): the
 *   triangle list (counter-clockwise front faces)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const guint32 *
lrg_voxel_mesh_data_get_indices (LrgVoxelMeshData *self,
                                 guint            *out_n_indices);

/**
 * lrg_voxel_mesh_data_get_layers:
 * @self: an #LrgVoxelMeshData
 * @out_n_floats: (out) (optional): the vertex count, or 0 when the mesh
 *   has no layers
 *
 * The texture-array layer of every vertex (see
 * lrg_voxel_mesh_data_add_vertex_layered()). A mesh built only with
 * lrg_voxel_mesh_data_add_vertex() has none and returns %NULL. GPU meshes
 * carry the layer in the second texture coordinate's X
 * (`vertexTexCoord2.x`), so a shader that samples a `sampler2DArray`
 * reads `texture (tiles, vec3 (uv, layer))`.
 *
 * Returns: (array length=out_n_floats) (transfer none) (nullable): one
 *   layer per vertex, or %NULL
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
const gfloat *
lrg_voxel_mesh_data_get_layers (LrgVoxelMeshData *self,
                                guint            *out_n_floats);

/**
 * lrg_voxel_mesh_data_has_layers:
 * @self: an #LrgVoxelMeshData
 *
 * Returns: %TRUE once any vertex was added with a texture-array layer
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesh_data_has_layers (LrgVoxelMeshData *self);

/**
 * lrg_voxel_mesh_data_add_vertex_scrolled:
 * @self: an #LrgVoxelMeshData
 * @x: position X
 * @y: position Y
 * @z: position Z
 * @nx: normal X
 * @ny: normal Y
 * @nz: normal Z
 * @u: texture U
 * @v: texture V
 * @layer: texture-array layer (see lrg_voxel_mesh_data_add_vertex_layered())
 * @scroll: how fast the texture moves under this vertex, in tiles per
 *   second added to V (0: still)
 * @r: red
 * @g: green
 * @b: blue
 * @a: alpha
 *
 * Adds a layered vertex whose texture scrolls: the GPU mesh carries
 * @scroll in `vertexTexCoord2.y`, and a shader adds `scroll * time` to V
 * (#LrgVoxelRenderer and the light set's lit shader do, with
 * lrg_voxel_renderer_set_animation_time()'s clock). Flowing fluid
 * surfaces use it. Vertices added otherwise do not scroll.
 *
 * Returns: the vertex index
 *
 * Since: 0.27
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_mesh_data_add_vertex_scrolled (LrgVoxelMeshData *self,
                                         gfloat            x,
                                         gfloat            y,
                                         gfloat            z,
                                         gfloat            nx,
                                         gfloat            ny,
                                         gfloat            nz,
                                         gfloat            u,
                                         gfloat            v,
                                         gfloat            layer,
                                         gfloat            scroll,
                                         guint8            r,
                                         guint8            g,
                                         guint8            b,
                                         guint8            a);

/**
 * lrg_voxel_mesh_data_get_scrolls:
 * @self: an #LrgVoxelMeshData
 * @out_n_floats: (out) (optional): the vertex count, or 0
 *
 * Returns: (array length=out_n_floats) (transfer none) (nullable): one
 *   scroll per vertex, or %NULL when no vertex scrolls
 *
 * Since: 0.27
 */
LRG_AVAILABLE_IN_ALL
const gfloat *
lrg_voxel_mesh_data_get_scrolls (LrgVoxelMeshData *self,
                                 guint            *out_n_floats);

/**
 * lrg_voxel_mesh_data_has_scrolls:
 * @self: an #LrgVoxelMeshData
 *
 * Returns: %TRUE once any vertex was added with a non-zero scroll
 *
 * Since: 0.27
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesh_data_has_scrolls (LrgVoxelMeshData *self);

/**
 * lrg_voxel_mesh_data_add_fluid_emitter:
 * @self: an #LrgVoxelMeshData
 * @emitter: (not nullable): the emitter, in the mesh's own coordinates
 *
 * Records a place where moving fluid shows (a waterfall's foot, a running
 * surface). The mesher adds them with a chunk's fluid surfaces; they do
 * not take part in drawing and do not make the mesh non-empty.
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesh_data_add_fluid_emitter (LrgVoxelMeshData           *self,
                                       const LrgVoxelFluidEmitter *emitter);

/**
 * lrg_voxel_mesh_data_get_fluid_emitters:
 * @self: an #LrgVoxelMeshData
 * @out_n: (out) (optional): the number of emitters
 *
 * Returns: (array length=out_n) (transfer none) (nullable): the emitters
 *   in the order they were added, or %NULL when there are none
 *
 * Since: 0.28
 */
LRG_AVAILABLE_IN_ALL
const LrgVoxelFluidEmitter *
lrg_voxel_mesh_data_get_fluid_emitters (LrgVoxelMeshData *self,
                                        guint            *out_n);

/**
 * lrg_voxel_mesh_data_add_vertex:
 * @self: an #LrgVoxelMeshData
 * @x: position X
 * @y: position Y
 * @z: position Z
 * @nx: normal X
 * @ny: normal Y
 * @nz: normal Z
 * @u: texture U
 * @v: texture V
 * @r: red
 * @g: green
 * @b: blue
 * @a: alpha
 *
 * Appends a vertex.
 *
 * Returns: its index
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_mesh_data_add_vertex (LrgVoxelMeshData *self,
                                gfloat            x,
                                gfloat            y,
                                gfloat            z,
                                gfloat            nx,
                                gfloat            ny,
                                gfloat            nz,
                                gfloat            u,
                                gfloat            v,
                                guint8            r,
                                guint8            g,
                                guint8            b,
                                guint8            a);

/**
 * lrg_voxel_mesh_data_add_vertex_layered:
 * @self: an #LrgVoxelMeshData
 * @x: position X
 * @y: position Y
 * @z: position Z
 * @nx: normal X
 * @ny: normal Y
 * @nz: normal Z
 * @u: texture U, in tile units (repeats past 1 for merged faces)
 * @v: texture V, in tile units
 * @layer: the texture-array layer (the block registry's tile index)
 * @r: red
 * @g: green
 * @b: blue
 * @a: alpha
 *
 * Appends a vertex that samples layer @layer of a texture array. The
 * first layered vertex gives the mesh layers; vertices added before it,
 * or later with lrg_voxel_mesh_data_add_vertex(), get layer 0.
 *
 * Returns: its index
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_mesh_data_add_vertex_layered (LrgVoxelMeshData *self,
                                        gfloat            x,
                                        gfloat            y,
                                        gfloat            z,
                                        gfloat            nx,
                                        gfloat            ny,
                                        gfloat            nz,
                                        gfloat            u,
                                        gfloat            v,
                                        gfloat            layer,
                                        guint8            r,
                                        guint8            g,
                                        guint8            b,
                                        guint8            a);

/**
 * lrg_voxel_mesh_data_add_triangle:
 * @self: an #LrgVoxelMeshData
 * @a: first vertex index
 * @b: second vertex index
 * @c: third vertex index
 *
 * Appends a triangle (counter-clockwise when seen from the front).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesh_data_add_triangle (LrgVoxelMeshData *self,
                                  guint             a,
                                  guint             b,
                                  guint             c);

/**
 * lrg_voxel_mesh_data_append:
 * @self: the destination #LrgVoxelMeshData
 * @other: the mesh to append
 * @dx: offset added to @other's positions along X
 * @dy: along Y
 * @dz: along Z
 *
 * Appends another mesh, translated.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesh_data_append (LrgVoxelMeshData *self,
                            LrgVoxelMeshData *other,
                            gfloat            dx,
                            gfloat            dy,
                            gfloat            dz);

/**
 * lrg_voxel_mesh_data_transform:
 * @self: an #LrgVoxelMeshData
 * @scale: uniform scale (> 0)
 * @dx: translation X (after scaling)
 * @dy: translation Y
 * @dz: translation Z
 *
 * Scales and then translates every position (normals are unchanged).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesh_data_transform (LrgVoxelMeshData *self,
                               gfloat            scale,
                               gfloat            dx,
                               gfloat            dy,
                               gfloat            dz);

/**
 * lrg_voxel_mesh_data_get_bounds:
 * @self: an #LrgVoxelMeshData
 * @out_min: (array fixed-size=3) (out caller-allocates): minimum corner
 * @out_max: (array fixed-size=3) (out caller-allocates): maximum corner
 *
 * Returns: %FALSE for an empty mesh
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesh_data_get_bounds (LrgVoxelMeshData *self,
                                gfloat           *out_min,
                                gfloat           *out_max);

/**
 * lrg_voxel_mesh_data_checksum:
 * @self: an #LrgVoxelMeshData
 *
 * Returns: a hash of every attribute and index, for determinism checks
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_mesh_data_checksum (LrgVoxelMeshData *self);

/**
 * lrg_voxel_mesh_data_split:
 * @self: an #LrgVoxelMeshData
 * @max_vertices: the most vertices per part (3..65535)
 *
 * Splits the mesh into parts of at most @max_vertices vertices at
 * triangle granularity, duplicating vertices that triangles in two parts
 * share. Triangle order is kept.
 *
 * Returns: (transfer full) (element-type LrgVoxelMeshData): the parts
 *   (one copy of @self when it already fits; empty for an empty mesh)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GPtrArray *
lrg_voxel_mesh_data_split (LrgVoxelMeshData *self,
                           guint             max_vertices);

/**
 * lrg_voxel_mesh_data_create_grl_mesh:
 * @self: an #LrgVoxelMeshData with at most 65535 vertices
 *
 * Creates and uploads a GPU mesh with every attribute (positions,
 * normals, texture coordinates and colours). Needs a graphics context.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL without a
 *   window, for an empty mesh or more than 65535 vertices
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GrlMesh *
lrg_voxel_mesh_data_create_grl_mesh (LrgVoxelMeshData *self);

/**
 * lrg_voxel_mesh_data_add_to_static_batch:
 * @self: an #LrgVoxelMeshData
 * @batch: an #LrgStaticBatch
 * @transform: (nullable): world transform; %NULL is identity
 * @material: the batch material id
 * @layer: the render layer (0..31)
 * @error: return location for a #GError
 *
 * Merges the mesh into a static batch (voxel props placed in a level).
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesh_data_add_to_static_batch (LrgVoxelMeshData  *self,
                                         LrgStaticBatch    *batch,
                                         const GrlMatrix   *transform,
                                         guint              material,
                                         guint              layer,
                                         GError           **error);

G_END_DECLS
