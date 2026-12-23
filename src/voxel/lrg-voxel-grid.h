/* lrg-voxel-grid.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Moving voxel grids (0.34). An LrgVoxelGrid is a small box of voxels
 * (a camper's interior, a ship's deck, a lift) with a pose: a position
 * and a turn about the vertical axis. Its blocks are an LrgVoxelWorld of
 * their own in grid space, so block states, box shapes, meshing, ray
 * casts and the AABB mover work in it as they do in the world; this type
 * adds the pose, the conversions between world and grid space, movement
 * of a box against the grid from world space, carrying a point along
 * when the grid moves, and (lrg_voxel_renderer_draw_grid()) drawing it
 * with the world's material and textures at its pose.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-world.h"
#include "lrg-voxel-block-registry.h"
#include "lrg-voxel-mesher.h"
#include "lrg-voxel-mesh-data.h"
#include "lrg-voxel-physics.h"
#include "lrg-voxel-raycast.h"

G_BEGIN_DECLS

/**
 * LRG_VOXEL_GRID_MAX_EDGE:
 *
 * The largest edge of a grid, in voxels.
 *
 * Since: 0.34
 */
#define LRG_VOXEL_GRID_MAX_EDGE (64)

#define LRG_TYPE_VOXEL_GRID (lrg_voxel_grid_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelGrid, lrg_voxel_grid, LRG, VOXEL_GRID, GObject)

/**
 * lrg_voxel_grid_new:
 * @registry: the blocks the grid holds (usually the world's)
 * @size_x: cells along X (1..%LRG_VOXEL_GRID_MAX_EDGE)
 * @size_y: cells along Y
 * @size_z: cells along Z
 * @voxel_size: world units per voxel (> 0; usually the world's)
 *
 * Creates an empty grid at the origin, unturned, its pivot at the
 * centre of its floor: (@size_x / 2, 0, @size_z / 2) in grid space.
 *
 * Returns: (transfer full) (nullable): a new #LrgVoxelGrid, or %NULL
 *   for a size out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelGrid *
lrg_voxel_grid_new (LrgVoxelBlockRegistry *registry,
                    guint                  size_x,
                    guint                  size_y,
                    guint                  size_z,
                    gfloat                 voxel_size);

/**
 * lrg_voxel_grid_get_world:
 * @self: an #LrgVoxelGrid
 *
 * The grid's voxels, in grid space: cell (0, 0, 0) to (size - 1). Read
 * and write it with the world API (lrg_voxel_world_set_voxel_full() and
 * the rest); a cell outside the grid's size is never drawn, collided
 * with or hit (lrg_voxel_grid_set_voxel() refuses them).
 *
 * Returns: (transfer none): the grid's world
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_voxel_grid_get_world (LrgVoxelGrid *self);

/**
 * lrg_voxel_grid_get_size:
 * @self: an #LrgVoxelGrid
 * @out_x: (out) (optional): cells along X
 * @out_y: (out) (optional): cells along Y
 * @out_z: (out) (optional): cells along Z
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_grid_get_size (LrgVoxelGrid *self,
                         guint        *out_x,
                         guint        *out_y,
                         guint        *out_z);

/**
 * lrg_voxel_grid_get_voxel_size:
 * @self: an #LrgVoxelGrid
 *
 * Returns: world units per voxel
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_grid_get_voxel_size (LrgVoxelGrid *self);

/**
 * lrg_voxel_grid_contains:
 * @self: an #LrgVoxelGrid
 * @x: grid X
 * @y: grid Y
 * @z: grid Z
 *
 * Returns: %TRUE when the cell lies inside the grid
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_grid_contains (LrgVoxelGrid *self,
                         gint          x,
                         gint          y,
                         gint          z);

/**
 * lrg_voxel_grid_set_voxel:
 * @self: an #LrgVoxelGrid
 * @x: grid X
 * @y: grid Y
 * @z: grid Z
 * @id: a block id
 * @state: its block state
 *
 * Writes one cell, refusing a cell outside the grid.
 *
 * Returns: %TRUE when written
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_grid_set_voxel (LrgVoxelGrid *self,
                          gint          x,
                          gint          y,
                          gint          z,
                          guint16       id,
                          guint16       state);

/**
 * lrg_voxel_grid_get_voxel:
 * @self: an #LrgVoxelGrid
 * @x: grid X
 * @y: grid Y
 * @z: grid Z
 * @out_state: (out) (optional): the cell's block state
 *
 * Returns: the cell's block id (air outside the grid)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_grid_get_voxel (LrgVoxelGrid *self,
                          gint          x,
                          gint          y,
                          gint          z,
                          guint16      *out_state);

/**
 * lrg_voxel_grid_get_serial:
 * @self: an #LrgVoxelGrid
 *
 * A number that changes whenever any cell (id or state) changes: compare
 * it to know when to re-mesh or re-send the grid.
 *
 * Returns: the change serial
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_grid_get_serial (LrgVoxelGrid *self);

/**
 * lrg_voxel_grid_set_pivot:
 * @self: an #LrgVoxelGrid
 * @x: grid X of the pivot (voxels, may be fractional)
 * @y: grid Y
 * @z: grid Z
 *
 * The point of the grid its pose places and turns about.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_grid_set_pivot (LrgVoxelGrid *self,
                          gdouble       x,
                          gdouble       y,
                          gdouble       z);

/**
 * lrg_voxel_grid_get_pivot:
 * @self: an #LrgVoxelGrid
 * @out: (array fixed-size=3) (out caller-allocates): the pivot
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_grid_get_pivot (LrgVoxelGrid *self,
                          gdouble      *out);

/**
 * lrg_voxel_grid_set_pose:
 * @self: an #LrgVoxelGrid
 * @x: world X of the pivot
 * @y: world Y of the pivot
 * @z: world Z of the pivot
 * @yaw: the turn about +Y, radians: a grid point on its +X axis moves
 *   toward world -Z as @yaw grows (raylib's MatrixRotateY)
 *
 * Moves the grid. Use lrg_voxel_grid_carry() with the previous pose to
 * take what stands in it along.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_grid_set_pose (LrgVoxelGrid *self,
                         gdouble       x,
                         gdouble       y,
                         gdouble       z,
                         gdouble       yaw);

/**
 * lrg_voxel_grid_get_pose:
 * @self: an #LrgVoxelGrid
 * @out_position: (array fixed-size=3) (out caller-allocates) (optional):
 *   the pivot's world position
 * @out_yaw: (out) (optional): the turn, radians
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_grid_get_pose (LrgVoxelGrid *self,
                         gdouble      *out_position,
                         gdouble      *out_yaw);

/**
 * lrg_voxel_grid_to_local:
 * @self: an #LrgVoxelGrid
 * @world_point: (array fixed-size=3): a world point
 * @out_local: (array fixed-size=3) (out caller-allocates): the point in
 *   grid space (voxels; cell (x, y, z) spans [x, x + 1))
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_grid_to_local (LrgVoxelGrid  *self,
                         const gdouble *world_point,
                         gdouble       *out_local);

/**
 * lrg_voxel_grid_to_world:
 * @self: an #LrgVoxelGrid
 * @local_point: (array fixed-size=3): a point in grid space
 * @out_world: (array fixed-size=3) (out caller-allocates): the world
 *   point
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_grid_to_world (LrgVoxelGrid  *self,
                         const gdouble *local_point,
                         gdouble       *out_world);

/**
 * lrg_voxel_grid_contains_point:
 * @self: an #LrgVoxelGrid
 * @world_point: (array fixed-size=3): a world point
 * @margin: how far outside the grid's box still counts (voxels)
 *
 * Returns: %TRUE when the point lies in the grid's box (grown by
 *   @margin)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_grid_contains_point (LrgVoxelGrid  *self,
                               const gdouble *world_point,
                               gdouble        margin);

/**
 * lrg_voxel_grid_carry:
 * @self: an #LrgVoxelGrid
 * @previous_position: (array fixed-size=3): the pivot's world position
 *   before the grid moved
 * @previous_yaw: the turn before
 * @point: (array fixed-size=3) (inout): a world point fixed to the grid
 *   (a player's feet): moved to where the grid took it
 * @out_yaw_delta: (out) (optional): how far the grid turned (add it to
 *   a rider's view)
 *
 * Takes a point along with the grid from its previous pose to its
 * current one: a player standing in a moving camper keeps their place in
 * it.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_grid_carry (LrgVoxelGrid  *self,
                      const gdouble *previous_position,
                      gdouble        previous_yaw,
                      gdouble       *point,
                      gdouble       *out_yaw_delta);

/**
 * lrg_voxel_grid_move_aabb_d:
 * @self: an #LrgVoxelGrid
 * @feet: (array fixed-size=3): the box's bottom centre, world units
 * @half_width: half its width (world units)
 * @height: its height
 * @motion: (array fixed-size=3): the wanted move, world units
 * @step_height: how high it may step up (0 for none)
 * @out: (out caller-allocates): where it ended (world units) and what
 *   stopped it (the hit flags are along the grid's axes)
 *
 * lrg_voxel_world_move_aabb_d() against the grid's blocks. The box is
 * taken into grid space and stays axis-aligned there: for a box with a
 * square footprint (a player) turning it with the grid changes nothing
 * but its corners, which a mover never notices.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_grid_move_aabb_d (LrgVoxelGrid  *self,
                            const gdouble *feet,
                            gdouble        half_width,
                            gdouble        height,
                            const gdouble *motion,
                            gdouble        step_height,
                            LrgVoxelMoveD *out);

/**
 * lrg_voxel_grid_box_is_clear_d:
 * @self: an #LrgVoxelGrid
 * @feet: (array fixed-size=3): the box's bottom centre, world units
 * @half_width: half its width
 * @height: its height
 *
 * Returns: %TRUE when the box overlaps none of the grid's solid blocks
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_grid_box_is_clear_d (LrgVoxelGrid  *self,
                               const gdouble *feet,
                               gdouble        half_width,
                               gdouble        height);

/**
 * lrg_voxel_grid_raycast:
 * @self: an #LrgVoxelGrid
 * @filter: which voxels stop the ray
 * @origin: (array fixed-size=3): the ray's start, world units
 * @direction: (array fixed-size=3): its direction (world)
 * @max_distance: the longest distance, world units
 * @out_hit: (out caller-allocates): the hit: its cells in grid space,
 *   its distance in world units, its point in world space
 *
 * Casts a world ray at the grid's blocks (cells outside the grid's size
 * are never hit).
 *
 * Returns: %TRUE when a block of the grid was hit
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_grid_raycast (LrgVoxelGrid      *self,
                        LrgVoxelRayFilter  filter,
                        const gdouble     *origin,
                        const gdouble     *direction,
                        gdouble            max_distance,
                        LrgVoxelRayHit    *out_hit);

/**
 * lrg_voxel_grid_mesh:
 * @self: an #LrgVoxelGrid
 * @mesher: a mesher over the grid's registry
 * @opaque: (nullable): receives opaque faces (appended), grid space
 * @transparent: (nullable): receives transparent faces
 *
 * Meshes the grid in grid space (voxel units, cell (0, 0, 0) at the
 * origin). The grid is lit as if under open sky: give it block light
 * with an #LrgVoxelLighting over lrg_voxel_grid_get_world() if wanted.
 *
 * Returns: %FALSE when meshing failed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_grid_mesh (LrgVoxelGrid     *self,
                     LrgVoxelMesher   *mesher,
                     LrgVoxelMeshData *opaque,
                     LrgVoxelMeshData *transparent);

/**
 * lrg_voxel_grid_get_model_matrix:
 * @self: an #LrgVoxelGrid
 * @origin: (array fixed-size=3) (nullable): a render origin subtracted
 *   from the position (lrg_voxel_renderer_get_origin()), or %NULL
 * @out_matrix: (array fixed-size=16) (out caller-allocates): the model
 *   matrix from grid space (voxels) to render space, column-major as
 *   raylib's Matrix
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_grid_get_model_matrix (LrgVoxelGrid  *self,
                                 const gdouble *origin,
                                 gfloat        *out_matrix);

/**
 * lrg_voxel_grid_to_bytes:
 * @self: an #LrgVoxelGrid
 *
 * The grid's size and cells (ids and states; not its pose) as a compact
 * little-endian blob, for saving and sending.
 *
 * Returns: (transfer full): the bytes
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes *
lrg_voxel_grid_to_bytes (LrgVoxelGrid *self);

/**
 * lrg_voxel_grid_new_from_bytes:
 * @registry: the blocks the grid holds
 * @bytes: what lrg_voxel_grid_to_bytes() made
 * @voxel_size: world units per voxel
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the grid, or %NULL with
 *   %LRG_VOXEL_ERROR_INVALID_ARGUMENT for bytes that are no grid
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelGrid *
lrg_voxel_grid_new_from_bytes (LrgVoxelBlockRegistry  *registry,
                               GBytes                 *bytes,
                               gfloat                  voxel_size,
                               GError                **error);

G_END_DECLS
