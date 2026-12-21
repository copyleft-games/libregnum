/* lrg-voxel-physics.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Collision for voxel worlds. LrgVoxelCollider keeps a collision
 * triangle mesh per chunk of a world (greedy-merged faces of collidable
 * blocks), placed in one LrgCollisionMesh that character controllers
 * and sweeps use, and optionally as static bodies of an
 * LrgDynamicsWorld. lrg_voxel_world_move_aabb() is the block-game
 * mover: an axis-aligned box sliding over the voxel grid itself, with
 * step-up, no meshes needed.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../physics/lrg-collision-mesh.h"
#include "../physics/lrg-dynamics.h"
#include "lrg-voxel-world.h"

G_BEGIN_DECLS

/**
 * lrg_voxel_world_build_collision_triangles:
 * @world: an #LrgVoxelWorld
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @local: %TRUE for positions relative to the chunk's corner, %FALSE for
 *   world positions
 * @out_vertices: (element-type gfloat): receives nine floats per triangle
 *   (appended), in world units
 *
 * Builds a chunk's collision surface: every face between a collidable
 * block and a non-collidable cell (air, water, grass tufts, or an
 * unloaded neighbour chunk), merged greedily into rectangles, two
 * triangles each, wound counter-clockwise seen from outside the solid.
 * Faces with the same orientation merge whatever their blocks, so a flat
 * floor of mixed blocks is two triangles. A box block (0.31,
 * %LRG_VOXEL_SHAPE_BOXES) adds each of its collision boxes, turned by
 * its facing, as a closed box of twelve triangles instead.
 *
 * Returns: the number of triangles appended (0 for an absent chunk)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_world_build_collision_triangles (LrgVoxelWorld *world,
                                           gint           cx,
                                           gint           cy,
                                           gint           cz,
                                           gboolean       local,
                                           GArray        *out_vertices);

/**
 * LrgVoxelMove:
 * @position: (array fixed-size=3): where the box's feet (bottom centre)
 *   ended up, world units
 * @grounded: the box stands on a collidable block after the move
 * @hit_x: X motion was blocked
 * @hit_y: Y motion was blocked (a floor or a ceiling)
 * @hit_z: Z motion was blocked
 * @stepped: the box climbed a step to get here
 *
 * Result of lrg_voxel_world_move_aabb().
 *
 * Since: 0.15
 */
typedef struct
{
	gfloat   position[3];
	gboolean grounded;
	gboolean hit_x;
	gboolean hit_y;
	gboolean hit_z;
	gboolean stepped;
} LrgVoxelMove;

/**
 * lrg_voxel_world_move_aabb:
 * @world: an #LrgVoxelWorld
 * @feet: (array fixed-size=3): the box's bottom centre, world units
 * @half_width: half the box's width on X and Z, world units (> 0)
 * @height: the box's height, world units (> 0)
 * @motion: (array fixed-size=3): the wanted displacement, world units
 * @step_height: the highest ledge the box climbs on its own when it is
 *   on the ground (0 for none), world units
 * @out: (out caller-allocates): the result
 *
 * Moves a box through the voxel grid the way block games do: Y first,
 * then X, then Z, each axis stopping at the first collidable block (with
 * a 1e-4 voxel gap) and the others sliding on. A grounded box blocked
 * sideways tries again raised by @step_height and keeps the raised move
 * when it gets further, then settles down onto the step. Unloaded
 * chunks read as air. Motion longer than 64 voxels on an axis is cut to
 * 64. Deterministic: the same world and inputs give the same result.
 * A box block (0.31, %LRG_VOXEL_SHAPE_BOXES) stops the box only at its
 * collision boxes (lrg_voxel_block_registry_get_collision_boxes(),
 * turned by its facing), so it can pass beside a post or under a
 * tabletop.
 *
 * The positions are floats, which lose sub-voxel precision far from the
 * origin (a step of 0.0625 at one million); use
 * lrg_voxel_world_move_aabb_d() there. This function wraps it.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_move_aabb (LrgVoxelWorld *world,
                           const gfloat  *feet,
                           gfloat         half_width,
                           gfloat         height,
                           const gfloat  *motion,
                           gfloat         step_height,
                           LrgVoxelMove  *out);

/**
 * lrg_voxel_world_box_is_clear:
 * @world: an #LrgVoxelWorld
 * @feet: (array fixed-size=3): the box's bottom centre, world units
 * @half_width: half the box's width on X and Z, world units
 * @height: the box's height, world units
 *
 * Returns: whether the box overlaps no collidable block (touching
 *   faces do not count; a box block counts only where its collision
 *   boxes are, since 0.31)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_box_is_clear (LrgVoxelWorld *world,
                              const gfloat  *feet,
                              gfloat         half_width,
                              gfloat         height);

/**
 * LrgVoxelMoveD:
 * @position: (array fixed-size=3): where the box's feet (bottom centre)
 *   ended up, world units
 * @grounded: the box stands on a collidable block after the move
 * @hit_x: X motion was blocked
 * @hit_y: Y motion was blocked (a floor or a ceiling)
 * @hit_z: Z motion was blocked
 * @stepped: the box climbed a step to get here
 *
 * Result of lrg_voxel_world_move_aabb_d(): #LrgVoxelMove with a
 * double-precision position.
 *
 * Since: 0.19
 */
typedef struct
{
	gdouble  position[3];
	gboolean grounded;
	gboolean hit_x;
	gboolean hit_y;
	gboolean hit_z;
	gboolean stepped;
} LrgVoxelMoveD;

/**
 * lrg_voxel_world_move_aabb_d:
 * @world: an #LrgVoxelWorld
 * @feet: (array fixed-size=3): the box's bottom centre, world units
 * @half_width: half the box's width on X and Z, world units (> 0)
 * @height: the box's height, world units (> 0)
 * @motion: (array fixed-size=3): the wanted displacement, world units
 * @step_height: the highest ledge the box climbs on its own when it is
 *   on the ground (0 for none), world units
 * @out: (out caller-allocates): the result
 *
 * lrg_voxel_world_move_aabb() with double-precision positions and
 * motion. The sweep runs in double throughout, so it is exact to well
 * under the 1e-4 voxel gap anywhere a 32-bit block coordinate reaches:
 * a single-precision float has a step of 0.0625 at one million, which
 * makes a float mover jitter and sink into floors far from the origin.
 * Keep player positions in doubles and call this one; the float
 * function converts and calls it.
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_move_aabb_d (LrgVoxelWorld *world,
                             const gdouble *feet,
                             gdouble        half_width,
                             gdouble        height,
                             const gdouble *motion,
                             gdouble        step_height,
                             LrgVoxelMoveD *out);

/**
 * lrg_voxel_world_box_is_clear_d:
 * @world: an #LrgVoxelWorld
 * @feet: (array fixed-size=3): the box's bottom centre, world units
 * @half_width: half the box's width on X and Z, world units
 * @height: the box's height, world units
 *
 * lrg_voxel_world_box_is_clear() with a double-precision position.
 *
 * Returns: whether the box overlaps no collidable block (touching
 *   faces do not count; a box block counts only where its collision
 *   boxes are, since 0.31)
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_box_is_clear_d (LrgVoxelWorld *world,
                                const gdouble *feet,
                                gdouble        half_width,
                                gdouble        height);

#define LRG_TYPE_VOXEL_COLLIDER (lrg_voxel_collider_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelCollider, lrg_voxel_collider, LRG, VOXEL_COLLIDER, GObject)

/**
 * lrg_voxel_collider_new:
 * @world: the world (referenced)
 *
 * Creates a collider over every loaded chunk. It follows the world's
 * chunk signals: changed, loaded and unloaded chunks (and their six
 * neighbours, whose border faces depend on them) are rebuilt by
 * lrg_voxel_collider_update().
 *
 * Returns: (transfer full): a new #LrgVoxelCollider
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelCollider *
lrg_voxel_collider_new (LrgVoxelWorld *world);

/**
 * lrg_voxel_collider_get_world:
 * @self: an #LrgVoxelCollider
 *
 * Returns: (transfer none): the world
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_voxel_collider_get_world (LrgVoxelCollider *self);

/**
 * lrg_voxel_collider_get_mesh:
 * @self: an #LrgVoxelCollider
 *
 * The scene: one instance per chunk with geometry, its instance id the
 * packed chunk key (lrg_voxel_chunk_key()). Give it to
 * lrg_character_controller_set_world() or query it directly.
 *
 * Returns: (transfer none): the collision mesh
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgCollisionMesh *
lrg_voxel_collider_get_mesh (LrgVoxelCollider *self);

/**
 * lrg_voxel_collider_set_dynamics:
 * @self: an #LrgVoxelCollider
 * @dynamics: (nullable): a dynamics world, or %NULL to stop
 *
 * Also keeps one static triangle-mesh body per chunk with geometry in
 * @dynamics (referenced), so rigid bodies (falling islands, debris,
 * crates, ragdolls) land on the voxels. Setting it queues every chunk.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_collider_set_dynamics (LrgVoxelCollider *self,
                                 LrgDynamicsWorld *dynamics);

/**
 * lrg_voxel_collider_get_dynamics:
 * @self: an #LrgVoxelCollider
 *
 * Returns: (transfer none) (nullable): the dynamics world
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgDynamicsWorld *
lrg_voxel_collider_get_dynamics (LrgVoxelCollider *self);

/**
 * lrg_voxel_collider_set_immediate:
 * @self: an #LrgVoxelCollider
 * @immediate: %TRUE to rebuild at once
 *
 * In immediate mode a changed, loaded or unloaded chunk and its six
 * neighbours are rebuilt inside the world's notification
 * (#LrgVoxelWorld::chunk-changed and friends), with no budget, so the
 * collider is idle whenever control is back with the caller of the
 * edit: lrg_voxel_collider_update() has nothing left to do. Turning it
 * on rebuilds what is pending.
 *
 * A chunk's collision instance and static body are then replaced
 * exactly when its triangles changed. A notification that changes
 * nothing for the collider (new light, an edit in the middle of a
 * neighbour) leaves the body, the contacts on it and the bodies asleep
 * on it alone. What lies on the voxels therefore depends on the voxels
 * only, not on when a chunk was reported: this is what lets a
 * replication snapshot of an #LrgVoxelDestructible with pieces on the
 * ground be continued to the bit by its receiver (set it on both ends,
 * or, since 0.25.1, on neither with
 * #LrgVoxelDestructible:exact-snapshots on the sending side, see
 * lrg_voxel_collider_update()).
 *
 * The price is the work at the edit: one triangle build per reported
 * chunk and neighbour whose content changed since it was last built,
 * and the triangles kept a second time (36 bytes each) to compare with.
 * A streamed world that loads many chunks a frame pays for each as it
 * is inserted; such worlds usually want the default (%FALSE) and
 * lrg_voxel_collider_update() with a budget.
 *
 * The world is only read. Notifications come on the thread that edits
 * the world; edit it (and so rebuild) outside the dynamics world's
 * substeps, as lrg_voxel_collider_update() must be called outside them.
 *
 * Since: 0.24
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_collider_set_immediate (LrgVoxelCollider *self,
                                  gboolean          immediate);

/**
 * lrg_voxel_collider_get_immediate:
 * @self: an #LrgVoxelCollider
 *
 * Returns: whether changes are rebuilt at once
 *
 * Since: 0.24
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_collider_get_immediate (LrgVoxelCollider *self);

/**
 * lrg_voxel_collider_update:
 * @self: an #LrgVoxelCollider
 * @max_chunks: the most chunks to rebuild (0 for all pending)
 *
 * Rebuilds pending chunks, in chunk key order. Every rebuilt chunk gets
 * a new collision instance and static body, whatever it holds.
 *
 * A collider that keeps bodies in a dynamics world whose
 * #LrgVoxelDestructible (over the same voxel world) has saved a
 * replication snapshot with #LrgVoxelDestructible:exact-snapshots on,
 * or loaded one saved so by a side in this mode (a version 4 block), is
 * different from then on (0.25.1): the snapshot rebuilt what was
 * pending, and after it a pending chunk whose triangles did not change
 * keeps its body, with the contacts and the sleepers on it, as in
 * immediate mode. Chunks are still rebuilt here only, in key order and
 * within @max_chunks. A collider no such snapshot ever touched behaves
 * as it always did.
 *
 * Returns: the number of chunks rebuilt (looked at, since 0.25.1, for a
 *   collider that keeps unchanged bodies)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_collider_update (LrgVoxelCollider *self,
                           guint             max_chunks);

/**
 * lrg_voxel_collider_rebuild_all:
 * @self: an #LrgVoxelCollider
 *
 * Queues every loaded chunk and rebuilds them all.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_collider_rebuild_all (LrgVoxelCollider *self);

/**
 * lrg_voxel_collider_is_idle:
 * @self: an #LrgVoxelCollider
 *
 * Returns: whether no chunk waits to be rebuilt
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_collider_is_idle (LrgVoxelCollider *self);

/**
 * lrg_voxel_collider_get_chunk_count:
 * @self: an #LrgVoxelCollider
 *
 * Returns: the number of chunks with collision geometry
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_collider_get_chunk_count (LrgVoxelCollider *self);

/**
 * lrg_voxel_collider_get_triangle_count:
 * @self: an #LrgVoxelCollider
 *
 * Returns: the triangles in every chunk
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_collider_get_triangle_count (LrgVoxelCollider *self);

G_END_DECLS
