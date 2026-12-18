/* lrg-voxel-destructible.h - Destruction for voxel worlds
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Makes an LrgVoxelWorld an LrgDestructible: blocks have materials and
 * health, damage accumulates (with crack stages to draw), explosions
 * travel along rays that walls absorb (a thick wall shields what is
 * behind it), and a stress graph over bricks of voxels near each edit
 * drops overhangs, bridges and towers that lose their support as
 * LrgVoxelBody debris that settles back into the world.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "lrg-destruction-material.h"
#include "../voxel/lrg-voxel-world.h"
#include "../voxel/lrg-voxel-body.h"
#include "../voxel/lrg-voxel-mesher.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_DESTRUCTIBLE (lrg_voxel_destructible_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelDestructible, lrg_voxel_destructible, LRG, VOXEL_DESTRUCTIBLE, GObject)

/**
 * lrg_voxel_destructible_new:
 * @id: a stable id, unique within the #LrgDestructionWorld
 * @world: (transfer none): the voxel world
 * @material: (nullable): the material of blocks without their own
 *   (default "stone")
 *
 * Voxel coordinates are world units divided by the world's voxel size,
 * y up, within +-1048576 on each axis (the damage map packs 21 bits a
 * coordinate); events are in world units (metres when the voxel size is in
 * metres). Debris goes into the #LrgDestructionWorld's dynamics world.
 *
 * Returns: (transfer full): the destructible
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelDestructible * lrg_voxel_destructible_new (const gchar            *id,
                                                   LrgVoxelWorld          *world,
                                                   LrgDestructionMaterial *material);

/**
 * lrg_voxel_destructible_get_world:
 * @self: an #LrgVoxelDestructible
 *
 * Returns: (transfer none): the voxel world
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld * lrg_voxel_destructible_get_world (LrgVoxelDestructible *self);

/**
 * lrg_voxel_destructible_set_block_material:
 * @self: an #LrgVoxelDestructible
 * @block: a block id (not 0)
 * @material: (nullable): its material (%NULL: the default)
 *
 * Health (toughness x voxel volume), hardness, damage multipliers, blast
 * resistance, density and bond limits of every voxel of that block.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_voxel_destructible_set_block_material (LrgVoxelDestructible   *self,
                                                guint16                 block,
                                                LrgDestructionMaterial *material);

/**
 * lrg_voxel_destructible_get_block_material:
 * @self: an #LrgVoxelDestructible
 * @block: a block id
 *
 * Returns: (transfer none): the block's material (the default when it
 *   has none)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructionMaterial * lrg_voxel_destructible_get_block_material (LrgVoxelDestructible *self,
                                                                    guint16               block);

/**
 * lrg_voxel_destructible_set_block_indestructible:
 * @self: an #LrgVoxelDestructible
 * @block: a block id
 * @indestructible: %TRUE for bedrock: never damaged, stops blast rays,
 *   and holds what rests on it
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_voxel_destructible_set_block_indestructible (LrgVoxelDestructible *self,
                                                      guint16               block,
                                                      gboolean              indestructible);

/**
 * lrg_voxel_destructible_get_health:
 * @self: an #LrgVoxelDestructible
 * @x: voxel x
 * @y: voxel y
 * @z: voxel z
 *
 * Returns: the voxel's full health (0 for air and bedrock)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_voxel_destructible_get_health (LrgVoxelDestructible *self,
                                           gint                  x,
                                           gint                  y,
                                           gint                  z);

/**
 * lrg_voxel_destructible_get_damage:
 * @self: an #LrgVoxelDestructible
 * @x: voxel x
 * @y: voxel y
 * @z: voxel z
 *
 * Returns: the damage the voxel has taken (below its health)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_voxel_destructible_get_damage (LrgVoxelDestructible *self,
                                           gint                  x,
                                           gint                  y,
                                           gint                  z);

/**
 * lrg_voxel_destructible_get_crack_stage:
 * @self: an #LrgVoxelDestructible
 * @x: voxel x
 * @y: voxel y
 * @z: voxel z
 *
 * Returns: 0 (sound) to 3 (about to go): the damage in quarters of the
 *   health
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_voxel_destructible_get_crack_stage (LrgVoxelDestructible *self,
                                              gint                  x,
                                              gint                  y,
                                              gint                  z);

/**
 * lrg_voxel_destructible_get_damaged_count:
 * @self: an #LrgVoxelDestructible
 *
 * Returns: voxels carrying damage
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_voxel_destructible_get_damaged_count (LrgVoxelDestructible *self);

/**
 * lrg_voxel_destructible_damage_voxel:
 * @self: an #LrgVoxelDestructible
 * @x: voxel x
 * @y: voxel y
 * @z: voxel z
 * @amount: damage (> 0), as effective energy in joules
 *
 * Hurts one voxel directly (a pickaxe); at its health it is removed and
 * the structure round it is checked at the next step.
 *
 * Returns: %TRUE when the voxel was removed
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_voxel_destructible_damage_voxel (LrgVoxelDestructible *self,
                                              gint                  x,
                                              gint                  y,
                                              gint                  z,
                                              gdouble               amount);

/**
 * lrg_voxel_destructible_check_structure:
 * @self: an #LrgVoxelDestructible
 * @min: (array fixed-size=3): first voxel of the box
 * @max: (array fixed-size=3): last voxel of the box (inclusive)
 *
 * Queues a structural check of a box at the next step (after edits made
 * outside this object, such as a player removing blocks by hand).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_voxel_destructible_check_structure (LrgVoxelDestructible *self,
                                             const gint           *min,
                                             const gint           *max);

/**
 * lrg_voxel_destructible_get_body_count:
 * @self: an #LrgVoxelDestructible
 *
 * Returns: debris pieces in flight
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_voxel_destructible_get_body_count (LrgVoxelDestructible *self);

/**
 * lrg_voxel_destructible_get_body:
 * @self: an #LrgVoxelDestructible
 * @index: below lrg_voxel_destructible_get_body_count()
 *
 * Returns: (transfer none) (nullable): the piece
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelBody * lrg_voxel_destructible_get_body (LrgVoxelDestructible *self,
                                                guint                 index);

/**
 * lrg_voxel_destructible_get_fallen_count:
 * @self: an #LrgVoxelDestructible
 *
 * Returns: voxels that came loose (as debris or dust) since the last
 *   restore
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_voxel_destructible_get_fallen_count (LrgVoxelDestructible *self);

/**
 * lrg_voxel_destructible_set_debris_shader:
 * @self: an #LrgVoxelDestructible
 * @shader: (nullable) (transfer none): the shader debris models draw
 *   with (an #LrgLightSet's, to light them like the world)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_voxel_destructible_set_debris_shader (LrgVoxelDestructible *self,
                                               GrlShader            *shader);

/**
 * lrg_voxel_destructible_draw_debris:
 * @self: an #LrgVoxelDestructible
 * @mesher: the mesher that meshes the world (same colours)
 *
 * Draws the flying pieces at their poses (inside 3D mode); their models
 * are built on first use. Nothing without a graphics context.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_voxel_destructible_draw_debris (LrgVoxelDestructible *self,
                                         LrgVoxelMesher       *mesher);

/**
 * lrg_voxel_destructible_draw_cracks:
 * @self: an #LrgVoxelDestructible
 *
 * Draws the damaged voxels' open faces darkened by their crack stage,
 * with crack lines from stage 2 (inside 3D mode, after the world).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_voxel_destructible_draw_cracks (LrgVoxelDestructible *self);

/**
 * lrg_voxel_destructible_release_gpu:
 * @self: an #LrgVoxelDestructible
 *
 * Frees the debris models (before the window closes).
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_voxel_destructible_release_gpu (LrgVoxelDestructible *self);

/**
 * lrg_voxel_destructible_get_edited_chunk_count:
 * @self: an #LrgVoxelDestructible
 *
 * The chunks of the voxel world this destructible has changed itself
 * (voxels it removed, pieces that settled back as voxels) since it was
 * created, plus those a loaded snapshot named. These, and no other
 * chunk of the world, are what lrg_destructible_save_snapshot() carries.
 * A chunk stays in the set once edited, also when it is whole again.
 *
 * Returns: the number of edited chunks
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
guint lrg_voxel_destructible_get_edited_chunk_count (LrgVoxelDestructible *self);

/**
 * lrg_voxel_destructible_get_edited_chunks:
 * @self: an #LrgVoxelDestructible
 *
 * The chunk coordinates of lrg_voxel_destructible_get_edited_chunk_count(),
 * as x, y, z triples sorted by (z, y, x) like
 * lrg_voxel_world_get_modified_chunks().
 *
 * Returns: (transfer full) (element-type gint): the coordinates
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
GArray * lrg_voxel_destructible_get_edited_chunks (LrgVoxelDestructible *self);

/**
 * lrg_voxel_destructible_restore_voxels:
 * @self: an #LrgVoxelDestructible
 *
 * Puts every chunk this destructible has edited back to what it held
 * just before the destructible's first edit of it, as one batch of
 * voxel edits (chunks are re-lit and re-meshed like after any edit).
 * lrg_destructible_restore() drops the damage, the queued checks and the
 * pieces in flight but leaves the voxels alone, because they are the
 * voxel world's; call both to make a level whole again:
 * lrg_destructible_restore() first, so that no piece settles afterwards.
 *
 * The chunks stay in the edited set, so the next snapshot tells a
 * client that had the holes to close them. Edits other code made to
 * these chunks after the destructible's first edit are undone with
 * them. On a replicating server follow it with
 * lrg_mmo_destruction_replicator_mark_changed(). Chunks adopted after a
 * state load have no baseline and are left as they are.
 *
 * Returns: the number of chunks that changed
 *
 * Since: 0.18
 */
LRG_AVAILABLE_IN_ALL
guint lrg_voxel_destructible_restore_voxels (LrgVoxelDestructible *self);

G_END_DECLS
