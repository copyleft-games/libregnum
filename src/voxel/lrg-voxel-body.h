/* lrg-voxel-body.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Destruction for voxel worlds. lrg_voxel_world_carve_sphere() blasts a
 * hole; lrg_voxel_world_detach_islands() finds the pieces left floating
 * (connected solid voxels that no longer reach the surrounding world),
 * takes them out of the world and returns each as an LrgVoxelBody: a
 * voxel volume that is also a rigid body (a compound of boxes) in an
 * LrgDynamicsWorld, which falls, tumbles, lands on the voxel collider
 * and can be written back into the world where it comes to rest.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../physics/lrg-dynamics.h"
#include "lrg-voxel-world.h"
#include "lrg-voxel-volume.h"
#include "lrg-voxel-edit-batch.h"
#include "lrg-voxel-mesher.h"
#include "lrg-voxel-mesh-data.h"

G_BEGIN_DECLS

/**
 * lrg_voxel_world_carve_sphere:
 * @world: an #LrgVoxelWorld
 * @x: centre X, voxel space
 * @y: centre Y
 * @z: centre Z
 * @radius: radius in voxels (0..64)
 * @out_undo: (out) (optional) (transfer full): the batch that puts the
 *   voxels back
 *
 * Clears every cell whose centre lies within @radius of the centre, in
 * one world batch.
 *
 * Returns: the number of solid voxels removed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_world_carve_sphere (LrgVoxelWorld      *world,
                              gdouble             x,
                              gdouble             y,
                              gdouble             z,
                              gdouble             radius,
                              LrgVoxelEditBatch **out_undo);

#define LRG_TYPE_VOXEL_BODY (lrg_voxel_body_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelBody, lrg_voxel_body, LRG, VOXEL_BODY, GObject)

/**
 * lrg_voxel_world_detach_islands:
 * @world: an #LrgVoxelWorld
 * @min: (array fixed-size=3): first cell of the search box
 * @max: (array fixed-size=3): last cell of the search box (inclusive;
 *   at most 256 cells on an edge)
 * @max_voxels: the largest island to detach (bigger ones stay put, as
 *   if anchored), 0 for no limit
 * @error: return location for a #GError
 *
 * Finds the groups of face-connected non-air voxels inside the box that
 * touch neither the box's faces nor anything outside it: after carving
 * a hole, search a box a little larger than the hole and every piece it
 * cut loose is found. Each is cleared from the world (one batch) and
 * returned as a body whose volume holds its voxels, in the order of
 * their first cell (z, then y, then x).
 *
 * Returns: (transfer full) (element-type LrgVoxelBody) (nullable): the
 *   detached bodies (possibly none), or %NULL with
 *   %LRG_VOXEL_ERROR_INVALID_ARGUMENT for an empty or oversized box
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GPtrArray *
lrg_voxel_world_detach_islands (LrgVoxelWorld  *world,
                                const gint     *min,
                                const gint     *max,
                                guint           max_voxels,
                                GError        **error);

/**
 * lrg_voxel_body_new:
 * @volume: the body's voxels (copied)
 * @origin: (array fixed-size=3): the world cell of the volume's cell
 *   (0, 0, 0)
 * @voxel_size: world units per voxel (> 0)
 *
 * Creates a body at rest where its voxels are.
 *
 * Returns: (transfer full) (nullable): a new #LrgVoxelBody, or %NULL
 *   when the volume is empty
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelBody *
lrg_voxel_body_new (LrgVoxelVolume *volume,
                    const gint     *origin,
                    gfloat          voxel_size);

/**
 * lrg_voxel_body_get_volume:
 * @self: an #LrgVoxelBody
 *
 * Returns: (transfer none): the voxels
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelVolume *
lrg_voxel_body_get_volume (LrgVoxelBody *self);

/**
 * lrg_voxel_body_get_voxel_count:
 * @self: an #LrgVoxelBody
 *
 * Returns: the number of solid voxels
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_body_get_voxel_count (LrgVoxelBody *self);

/**
 * lrg_voxel_body_get_box_count:
 * @self: an #LrgVoxelBody
 *
 * Returns: the boxes of the body's collision compound (voxels merged
 *   greedily along X, then Y, then Z)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_body_get_box_count (LrgVoxelBody *self);

/**
 * lrg_voxel_body_get_center:
 * @self: an #LrgVoxelBody
 * @out_center: (out caller-allocates) (array fixed-size=3): the volume
 *   centre in voxel units relative to the volume's cell (0, 0, 0)
 *
 * The point body space is centred on: local positions (meshes, the
 * compound) are relative to it.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_body_get_center (LrgVoxelBody *self,
                           gfloat       *out_center);

/**
 * lrg_voxel_body_add_to_dynamics:
 * @self: an #LrgVoxelBody
 * @dynamics: the world it falls in (referenced)
 * @mass_per_voxel: kilograms per voxel (> 0)
 * @error: return location for a #GError
 *
 * Adds the body as a dynamic compound of boxes at its current pose.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_body_add_to_dynamics (LrgVoxelBody      *self,
                                LrgDynamicsWorld  *dynamics,
                                gfloat             mass_per_voxel,
                                GError           **error);

/**
 * lrg_voxel_body_remove_from_dynamics:
 * @self: an #LrgVoxelBody
 *
 * Takes the body out of its dynamics world, keeping its last pose.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_body_remove_from_dynamics (LrgVoxelBody *self);

/**
 * lrg_voxel_body_get_body_id:
 * @self: an #LrgVoxelBody
 *
 * Returns: the dynamics body id, or %G_MAXUINT outside a world
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_body_get_body_id (LrgVoxelBody *self);

/**
 * lrg_voxel_body_sync:
 * @self: an #LrgVoxelBody
 *
 * Reads the pose from the dynamics world (call after each step).
 *
 * Returns: whether the body is asleep (at rest)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_body_sync (LrgVoxelBody *self);

/**
 * lrg_voxel_body_get_pose:
 * @self: an #LrgVoxelBody
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional):
 *   the centre's world position
 * @out_rotation: (out caller-allocates) (array fixed-size=4) (optional):
 *   xyzw quaternion
 *
 * Gets the pose.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_body_get_pose (LrgVoxelBody *self,
                         gfloat       *out_position,
                         gfloat       *out_rotation);

/**
 * lrg_voxel_body_get_transform:
 * @self: an #LrgVoxelBody
 * @out_matrix: (out caller-allocates) (array fixed-size=16): column-major
 *   matrix from body space (world units, centred) to the world
 *
 * The model matrix to draw lrg_voxel_body_mesh() output with.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_body_get_transform (LrgVoxelBody *self,
                              gfloat       *out_matrix);

/**
 * lrg_voxel_body_mesh:
 * @self: an #LrgVoxelBody
 * @mesher: a mesher over the world's registry
 * @opaque: receives opaque faces (appended), body space
 * @transparent: (nullable): receives transparent faces
 *
 * Meshes the body's voxels in body space (world units, centred).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_body_mesh (LrgVoxelBody     *self,
                     LrgVoxelMesher   *mesher,
                     LrgVoxelMeshData *opaque,
                     LrgVoxelMeshData *transparent);

/**
 * lrg_voxel_body_settle_into_world:
 * @self: an #LrgVoxelBody
 * @world: the world to write into
 *
 * Writes the body's voxels back into the world at its current pose:
 * each voxel's centre is transformed and rounded to a cell, written only
 * where the world holds air (so rubble piles up and never replaces
 * terrain). Typically called once the body sleeps, then the body is
 * dropped.
 *
 * Returns: the number of voxels written
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_body_settle_into_world (LrgVoxelBody  *self,
                                  LrgVoxelWorld *world);

G_END_DECLS
