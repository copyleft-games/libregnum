/* lrg-voxel-mesher.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelMesher - turns voxels into triangles: a greedy face mesher for
 * blocks (hidden-face culling across chunk borders, per-vertex ambient
 * occlusion with the anisotropy fix, baked flood-fill light, atlas
 * tiles) and a surface-nets mesher for smooth blocks (seamless across
 * chunks). Pure CPU and deterministic: the same input always gives the
 * same bytes, so it runs on worker threads.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-source.h"
#include "lrg-voxel-block-registry.h"
#include "lrg-voxel-world.h"
#include "lrg-voxel-volume.h"
#include "lrg-voxel-mesh-data.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_MESHER (lrg_voxel_mesher_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelMesher, lrg_voxel_mesher, LRG, VOXEL_MESHER, GObject)

/**
 * lrg_voxel_mesher_new:
 * @registry: the block registry ids are read through (referenced; give
 *   worker threads a copy, lrg_voxel_block_registry_copy())
 *
 * Creates a mesher with greedy merging, ambient occlusion (strength 1)
 * and smooth lighting on, face shading off.
 *
 * Returns: (transfer full): a new #LrgVoxelMesher
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelMesher *
lrg_voxel_mesher_new (LrgVoxelBlockRegistry *registry);

/**
 * lrg_voxel_mesher_get_registry:
 * @self: an #LrgVoxelMesher
 *
 * Returns: (transfer none): the block registry
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelBlockRegistry *
lrg_voxel_mesher_get_registry (LrgVoxelMesher *self);

/**
 * lrg_voxel_mesher_set_registry:
 * @self: an #LrgVoxelMesher
 * @registry: an #LrgVoxelBlockRegistry
 *
 * Replaces the registry.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesher_set_registry (LrgVoxelMesher        *self,
                               LrgVoxelBlockRegistry *registry);

/**
 * lrg_voxel_mesher_set_greedy:
 * @self: an #LrgVoxelMesher
 * @greedy: whether coplanar faces with identical shading merge into
 *   larger quads
 *
 * Greedy merging never changes the picture: faces only merge when their
 * block, ambient occlusion and light match at every corner. Faces with
 * an atlas tile merge only in texture-array mode
 * (lrg_voxel_mesher_set_texture_array()): an atlas tile cannot repeat
 * across a quad, a texture-array layer can.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesher_set_greedy (LrgVoxelMesher *self,
                             gboolean        greedy);

/**
 * lrg_voxel_mesher_set_texture_array:
 * @self: an #LrgVoxelMesher
 * @texture_array: whether textured faces sample a texture array
 *
 * In texture-array mode a face with an atlas tile gets texture
 * coordinates in tile units (0..width of the merged quad, repeating) and
 * the tile index as its layer (lrg_voxel_mesh_data_add_vertex_layered());
 * untextured faces get the white layer, one past the last tile
 * (tiles-x x tiles-y). Textured faces then greedy-merge like untextured
 * ones, which cuts textured meshes several times over. Draw such meshes
 * with a `sampler2DArray` (#LrgVoxelRenderer does in texture-array mode).
 * Off by default; it has no effect while the registry has no atlas.
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesher_set_texture_array (LrgVoxelMesher *self,
                                    gboolean        texture_array);

/**
 * lrg_voxel_mesher_get_texture_array:
 * @self: an #LrgVoxelMesher
 *
 * Returns: whether texture-array mode is on
 *
 * Since: 0.20
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesher_get_texture_array (LrgVoxelMesher *self);

/**
 * lrg_voxel_mesher_get_greedy:
 * @self: an #LrgVoxelMesher
 *
 * Returns: whether greedy merging is on
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesher_get_greedy (LrgVoxelMesher *self);

/**
 * lrg_voxel_mesher_set_ambient_occlusion:
 * @self: an #LrgVoxelMesher
 * @enabled: whether vertex colours darken in corners
 *
 * Per-vertex ambient occlusion from the three cells around each corner.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesher_set_ambient_occlusion (LrgVoxelMesher *self,
                                        gboolean        enabled);

/**
 * lrg_voxel_mesher_get_ambient_occlusion:
 * @self: an #LrgVoxelMesher
 *
 * Returns: whether ambient occlusion is on
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesher_get_ambient_occlusion (LrgVoxelMesher *self);

/**
 * lrg_voxel_mesher_set_ao_strength:
 * @self: an #LrgVoxelMesher
 * @strength: 0 (none) .. 1 (full)
 *
 * Scales how dark occluded corners get.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesher_set_ao_strength (LrgVoxelMesher *self,
                                  gfloat          strength);

/**
 * lrg_voxel_mesher_get_ao_strength:
 * @self: an #LrgVoxelMesher
 *
 * Returns: the ambient occlusion strength
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_mesher_get_ao_strength (LrgVoxelMesher *self);

/**
 * lrg_voxel_mesher_set_smooth_lighting:
 * @self: an #LrgVoxelMesher
 * @smooth: %TRUE to average the light of the cells around each corner,
 *   %FALSE to light a face flat by the cell in front of it
 *
 * How baked flood-fill light reaches vertex colours (only when light is
 * supplied).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesher_set_smooth_lighting (LrgVoxelMesher *self,
                                      gboolean        smooth);

/**
 * lrg_voxel_mesher_get_smooth_lighting:
 * @self: an #LrgVoxelMesher
 *
 * Returns: whether lighting is smooth
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesher_get_smooth_lighting (LrgVoxelMesher *self);

/**
 * lrg_voxel_mesher_set_face_shading:
 * @self: an #LrgVoxelMesher
 * @enabled: whether faces are tinted by direction (top 1.0, sides 0.8 and
 *   0.9, bottom 0.6)
 *
 * Fixed directional shading for unlit rendering (no light set).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesher_set_face_shading (LrgVoxelMesher *self,
                                   gboolean        enabled);

/**
 * lrg_voxel_mesher_get_face_shading:
 * @self: an #LrgVoxelMesher
 *
 * Returns: whether face shading is on
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesher_get_face_shading (LrgVoxelMesher *self);

/**
 * LRG_VOXEL_GLOW_LAYER:
 *
 * What lrg_voxel_mesher_set_glow() adds to the texture array layer of a
 * vertex, once to three times.  Above every layer there can be.
 *
 * Since: 0.36
 */
#define LRG_VOXEL_GLOW_LAYER (65536.0f)

/**
 * lrg_voxel_mesher_set_glow:
 * @self: an #LrgVoxelMesher
 * @glow: whether blocks that emit light are marked for the shader
 *
 * In texture-array mode, marks the vertices of blocks that emit light in
 * their state: %LRG_VOXEL_GLOW_LAYER is added to their layer once
 * (emission 1 to 5), twice (6 to 10) or three times (11 to 15).  The lit
 * and the array shader take it off again; lrg_voxel_renderer_set_glow()
 * says what they do with it.  Off by default: the meshes are then the same
 * as ever.  Chunks meshed before keep what they have.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesher_set_glow (LrgVoxelMesher *self,
                           gboolean        glow);

/**
 * lrg_voxel_mesher_get_glow:
 * @self: an #LrgVoxelMesher
 *
 * Returns: whether blocks that emit light are marked
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesher_get_glow (LrgVoxelMesher *self);

/**
 * lrg_voxel_mesher_set_min_light:
 * @self: an #LrgVoxelMesher
 * @level: brightness of a completely unlit face (0..1, default 0.08)
 *
 * The floor of baked light, so caves are dark but not black.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_mesher_set_min_light (LrgVoxelMesher *self,
                                gfloat          level);

/**
 * lrg_voxel_mesher_get_min_light:
 * @self: an #LrgVoxelMesher
 *
 * Returns: the light floor
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_mesher_get_min_light (LrgVoxelMesher *self);

/**
 * lrg_voxel_mesher_mesh_padded:
 * @self: an #LrgVoxelMesher
 * @ids: (array): (@size_x + 2) * (@size_y + 2) * (@size_z + 2) ids: the
 *   region plus one cell of neighbours on every side, x fastest
 * @light: (array) (nullable): packed light for the same cells, or %NULL
 *   for full light
 * @density: (array) (nullable): density for the same cells, or %NULL to
 *   derive it (255 for smooth blocks, 0 otherwise)
 * @size_x: region size along X (1..256)
 * @size_y: region size along Y
 * @size_z: region size along Z
 * @opaque: (nullable): receives opaque and cutout faces and the smooth
 *   surface
 * @transparent: (nullable): receives transparent and liquid faces
 *
 * The core mesher. Positions are relative to the region's origin (cell
 * (0, 0, 0) spans [0, 1)), in voxel units. Faces are only generated for
 * region cells; the border cells decide visibility, ambient occlusion,
 * light and the smooth surface's shape, which makes neighbouring regions
 * meet without gaps or doubled faces. Thread safe given a registry no
 * other thread changes.
 *
 * Returns: %FALSE for an invalid size
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesher_mesh_padded (LrgVoxelMesher   *self,
                              const guint16    *ids,
                              const guint8     *light,
                              const guint8     *density,
                              guint             size_x,
                              guint             size_y,
                              guint             size_z,
                              LrgVoxelMeshData *opaque,
                              LrgVoxelMeshData *transparent);

/**
 * lrg_voxel_mesher_mesh_region:
 * @self: an #LrgVoxelMesher
 * @source: an #LrgVoxelSource
 * @x0: region minimum X
 * @y0: region minimum Y
 * @z0: region minimum Z
 * @size_x: region size along X (1..256)
 * @size_y: region size along Y
 * @size_z: region size along Z
 * @opaque: (nullable): opaque output
 * @transparent: (nullable): transparent output
 *
 * Copies the padded neighbourhood from @source (ids, density, and the
 * light of an #LrgVoxelWorld) and meshes it.
 *
 * Returns: %FALSE for an invalid size
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesher_mesh_region (LrgVoxelMesher   *self,
                              LrgVoxelSource   *source,
                              gint              x0,
                              gint              y0,
                              gint              z0,
                              guint             size_x,
                              guint             size_y,
                              guint             size_z,
                              LrgVoxelMeshData *opaque,
                              LrgVoxelMeshData *transparent);

/**
 * lrg_voxel_mesher_mesh_chunk:
 * @self: an #LrgVoxelMesher
 * @world: an #LrgVoxelWorld
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @opaque: (nullable): opaque output
 * @transparent: (nullable): transparent output
 *
 * Meshes one 32^3 chunk with its neighbours' borders; positions are
 * relative to the chunk's first voxel.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesher_mesh_chunk (LrgVoxelMesher   *self,
                             LrgVoxelWorld    *world,
                             gint              cx,
                             gint              cy,
                             gint              cz,
                             LrgVoxelMeshData *opaque,
                             LrgVoxelMeshData *transparent);

/**
 * lrg_voxel_mesher_mesh_volume:
 * @self: an #LrgVoxelMesher
 * @volume: an #LrgVoxelVolume (each edge at most 256)
 * @opaque: (nullable): opaque output
 * @transparent: (nullable): transparent output
 *
 * Meshes a whole volume (a model part); outside reads as air.
 *
 * Returns: %FALSE when the volume is too large
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_mesher_mesh_volume (LrgVoxelMesher   *self,
                              LrgVoxelVolume   *volume,
                              LrgVoxelMeshData *opaque,
                              LrgVoxelMeshData *transparent);

G_END_DECLS
