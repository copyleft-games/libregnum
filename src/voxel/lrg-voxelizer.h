/* lrg-voxelizer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelizer - turns triangle meshes (raw arrays or glTF files) into
 * an #LrgVoxelModel: triangle/box overlap marks the surface, a flood
 * from outside finds the interior, colours come from vertex colours,
 * base colours and textures and are quantised into the palette.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../graphics/lrg-gltf-geometry.h"
#include "lrg-voxel-model.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXELIZER (lrg_voxelizer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelizer, lrg_voxelizer, LRG, VOXELIZER, GObject)

/**
 * lrg_voxelizer_new:
 *
 * Creates a voxelizer: voxel size 1/16, interior filled, at most 256
 * voxels on an edge.
 *
 * Returns: (transfer full): a new #LrgVoxelizer
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelizer *
lrg_voxelizer_new (void);

/**
 * lrg_voxelizer_set_voxel_size:
 * @self: an #LrgVoxelizer
 * @size: edge length of a voxel in mesh units (> 0)
 *
 * Sets the resolution. The model gets this voxel size, so it draws at
 * the mesh's scale.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxelizer_set_voxel_size (LrgVoxelizer *self,
                              gfloat        size);

/**
 * lrg_voxelizer_get_voxel_size:
 * @self: an #LrgVoxelizer
 *
 * Returns: the voxel size
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxelizer_get_voxel_size (LrgVoxelizer *self);

/**
 * lrg_voxelizer_set_fill_interior:
 * @self: an #LrgVoxelizer
 * @fill: whether cells enclosed by the surface become solid
 *
 * With filling (the default) the inside of a closed mesh is solid and
 * takes the colour of the nearest surface voxel; without it the result
 * is a shell. An open mesh has no inside: the flood from outside reaches
 * everything the surface does not block.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxelizer_set_fill_interior (LrgVoxelizer *self,
                                 gboolean      fill);

/**
 * lrg_voxelizer_get_fill_interior:
 * @self: an #LrgVoxelizer
 *
 * Returns: whether the interior is filled
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxelizer_get_fill_interior (LrgVoxelizer *self);

/**
 * lrg_voxelizer_set_max_edge:
 * @self: an #LrgVoxelizer
 * @edge: the most voxels allowed on any edge (1..1024)
 *
 * Bounds the work: lrg_voxelizer_voxelize() fails when the meshes span
 * more voxels than this.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxelizer_set_max_edge (LrgVoxelizer *self,
                            guint         edge);

/**
 * lrg_voxelizer_add_triangles:
 * @self: an #LrgVoxelizer
 * @positions: (array) (element-type gfloat): 3 floats per vertex
 * @n_vertices: number of vertices
 * @indices: (array length=n_indices) (element-type guint32) (nullable):
 *   triangle list, or %NULL for consecutive triples
 * @n_indices: index count (a multiple of 3; with no @indices, @n_vertices
 *   is used)
 * @colors: (array) (element-type guint8) (nullable): RGBA8 per vertex
 * @texcoords: (array) (element-type gfloat) (nullable): 2 floats per
 *   vertex, sampling @texture (wrapping, nearest)
 * @texture: (nullable): base colour texture (converted to RGBA8 in
 *   place, referenced)
 * @base_rgba: (array fixed-size=4) (nullable): colour multiplied into
 *   every sample, %NULL for white
 * @error: return location for a #GError
 *
 * Queues a mesh (copied). Triangles should wind counter-clockwise seen
 * from outside: each is nudged a thousandth of a voxel against its
 * normal before rasterising, so faces lying exactly on voxel boundaries
 * fill the cells inside them only (a box of N voxels gives N^3, not
 * (N+2)^3).
 *
 * Returns: %FALSE (nothing queued) when an index is out of range or a
 *   position is not finite
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxelizer_add_triangles (LrgVoxelizer   *self,
                             const gfloat   *positions,
                             guint           n_vertices,
                             const guint32  *indices,
                             guint           n_indices,
                             const guint8   *colors,
                             const gfloat   *texcoords,
                             GrlImage       *texture,
                             const guint8   *base_rgba,
                             GError        **error);

/**
 * lrg_voxelizer_add_gltf:
 * @self: an #LrgVoxelizer
 * @geometry: a loaded glTF scene
 * @error: return location for a #GError
 *
 * Queues every triangle primitive of @geometry in scene space with its
 * vertex colours, base colour factor and base colour texture (decoded
 * on the CPU; no graphics context needed).
 *
 * Returns: %FALSE when an image fails to decode
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxelizer_add_gltf (LrgVoxelizer     *self,
                        LrgGltfGeometry  *geometry,
                        GError          **error);

/**
 * lrg_voxelizer_get_triangle_count:
 * @self: an #LrgVoxelizer
 *
 * Returns: the number of queued triangles
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxelizer_get_triangle_count (LrgVoxelizer *self);

/**
 * lrg_voxelizer_clear:
 * @self: an #LrgVoxelizer
 *
 * Drops the queued meshes.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxelizer_clear (LrgVoxelizer *self);

/**
 * lrg_voxelizer_voxelize:
 * @self: an #LrgVoxelizer
 * @error: return location for a #GError
 *
 * Builds a model with one part, "voxelized" (trimmed to its voxels),
 * positioned so that model space times the voxel size is mesh space. Each surface voxel's colour
 * is the average of the samples at the closest points of the triangles
 * touching it. Up to 255 distinct colours are kept exactly; more are
 * bucketed (5 bits per channel), the 255 most used buckets become the
 * palette and every voxel takes the nearest entry. Fully transparent
 * samples (alpha 0) leave no voxel. Deterministic: the same input gives
 * the same model.
 *
 * Returns: (transfer full) (nullable): the model, or %NULL with
 *   %LRG_VOXEL_ERROR_INVALID_ARGUMENT when nothing is queued or the
 *   meshes exceed the maximum edge
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelModel *
lrg_voxelizer_voxelize (LrgVoxelizer  *self,
                        GError       **error);

G_END_DECLS
