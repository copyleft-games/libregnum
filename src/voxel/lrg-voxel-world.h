/* lrg-voxel-world.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelWorld - an unbounded voxel world: a hash of 32^3 chunks keyed
 * by chunk coordinate, with signals for chunks that change, load and
 * unload, dirty tracking for meshing and modified tracking for saving.
 * Implements #LrgVoxelSource. One thread owns a world.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-chunk.h"
#include "lrg-voxel-block-registry.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_WORLD (lrg_voxel_world_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelWorld, lrg_voxel_world, LRG, VOXEL_WORLD, GObject)

/**
 * lrg_voxel_world_new:
 *
 * Creates an empty world (no chunks: every voxel reads as air) with an
 * empty block registry and a voxel size of 1 world unit.
 *
 * Returns: (transfer full): a new #LrgVoxelWorld
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelWorld *
lrg_voxel_world_new (void);

/**
 * lrg_voxel_world_get_registry:
 * @self: an #LrgVoxelWorld
 *
 * Returns: (transfer none): the block registry that gives the world's
 *   ids meaning
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelBlockRegistry *
lrg_voxel_world_get_registry (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_set_registry:
 * @self: an #LrgVoxelWorld
 * @registry: an #LrgVoxelBlockRegistry
 *
 * Replaces the block registry (the #LrgVoxelWorld:registry property).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_set_registry (LrgVoxelWorld         *self,
                              LrgVoxelBlockRegistry *registry);

/**
 * lrg_voxel_world_get_voxel_size:
 * @self: an #LrgVoxelWorld
 *
 * Returns: the edge length of one voxel in world units
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_world_get_voxel_size (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_set_voxel_size:
 * @self: an #LrgVoxelWorld
 * @size: the edge length of one voxel in world units (> 0)
 *
 * Sets the voxel size renderers, physics and the world-space helpers
 * scale by. Voxel (x, y, z) covers [x, x+1) * size on each axis.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_set_voxel_size (LrgVoxelWorld *self,
                                gfloat         size);

/**
 * lrg_voxel_world_get_voxel:
 * @self: an #LrgVoxelWorld
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 *
 * Returns: the id at the cell (%LRG_VOXEL_AIR where no chunk is loaded)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_world_get_voxel (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z);

/**
 * lrg_voxel_world_set_voxel:
 * @self: an #LrgVoxelWorld
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @id: the new id
 *
 * Writes one voxel, creating its chunk when it is missing (unless @id is
 * air). #LrgVoxelWorld::voxel-changed fires (when anyone listens). The
 * chunk becomes dirty and modified, and #LrgVoxelWorld::chunk-changed
 * fires for it and for every loaded neighbour that shares the cell's
 * face (their meshes see it). Inside lrg_voxel_world_begin_batch() the
 * signals are coalesced until lrg_voxel_world_end_batch().
 *
 * This is lrg_voxel_world_set_voxel_full() with state 0: the voxel's
 * block state is reset to 0, also when @id is the id already there.
 *
 * Returns: the previous id
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_world_set_voxel (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z,
                           guint16        id);

/**
 * lrg_voxel_world_set_voxel_full:
 * @self: an #LrgVoxelWorld
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @id: the new id
 * @state: the new block state (stored as 0 for air)
 *
 * Writes one voxel's id and block state at once, with everything
 * lrg_voxel_world_set_voxel() does for the id. A changed state alone
 * marks the chunk modified and dirty (it re-meshes: the registry may
 * draw the state as another block, see
 * lrg_voxel_block_registry_set_variant()) and fires
 * #LrgVoxelWorld::voxel-state-changed; neighbours are not reported,
 * since a state changes no culling. Light changes only for a block whose
 * emission depends on its state
 * (lrg_voxel_block_registry_set_emission_state()): #LrgVoxelLighting
 * relights it from the signal. Nothing happens when the voxel already
 * holds both.
 *
 * Waterlogged cells (0.32): a fluid-passable box block
 * (lrg_voxel_block_registry_is_fluid_passable()) written into a cell
 * of fluid keeps the fluid (the cell is waterlogged), and one written
 * over another waterlogged box block keeps its fluid too; any other
 * block drops it. Air written over a waterlogged box block (breaking
 * it) leaves the fluid as an ordinary fluid block: the cell then holds
 * the fluid's id and state, and #LrgVoxelWorld::voxel-changed reports
 * that id. To empty such a cell, remove the fluid first
 * (lrg_voxel_world_set_fluid() with %LRG_VOXEL_AIR).
 *
 * Returns: the previous id
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_world_set_voxel_full (LrgVoxelWorld *self,
                                gint           x,
                                gint           y,
                                gint           z,
                                guint16        id,
                                guint16        state);

/**
 * lrg_voxel_world_get_state:
 * @self: an #LrgVoxelWorld
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 *
 * Returns: the block state at the cell (0 for air, a cell without a
 *   state or where no chunk is loaded)
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_world_get_state (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z);

/**
 * lrg_voxel_world_set_state:
 * @self: an #LrgVoxelWorld
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @state: the new block state
 *
 * Changes one voxel's block state and keeps its id, as
 * lrg_voxel_world_set_voxel_full() does. Air (and unloaded cells) are
 * ignored.
 *
 * Returns: the previous state (0 for an ignored cell)
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_world_set_state (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z,
                           guint16        state);

/**
 * lrg_voxel_world_get_fluid:
 * @self: an #LrgVoxelWorld
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @out_id: (out) (optional): the fluid block id, or %LRG_VOXEL_AIR
 * @out_state: (out) (optional): the fluid's cell state (amount and
 *   flow, see lrg_voxel_fluid_state_new()), or 0
 *
 * Reads the fluid in a cell, wherever it is kept: a fluid block (the
 * voxel itself) or the fluid a box block shares its cell with (a
 * waterlogged cell, 0.32). The simulation, the mesher, sampling and
 * the effects read fluid through this.
 *
 * Returns: %TRUE when the cell holds a fluid
 *
 * Since: 0.32
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_get_fluid (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z,
                           guint16       *out_id,
                           guint16       *out_state);

/**
 * lrg_voxel_world_set_fluid:
 * @self: an #LrgVoxelWorld
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @fluid: a fluid block id, or %LRG_VOXEL_AIR to remove the fluid
 * @state: the fluid's cell state (ignored for %LRG_VOXEL_AIR)
 *
 * Writes the fluid in a cell, wherever it is kept (0.32). In a cell
 * holding a fluid-passable box block the fluid goes to the chunk's side
 * store and the block stays; the chunk is marked modified and dirty
 * with its neighbours across the cell's faces (surfaces meet there) and
 * #LrgVoxelWorld::voxel-fluid-changed fires when the fluid's id
 * changed. In an open cell (air or a fluid block) it is the same as
 * lrg_voxel_world_set_voxel_full() with the fluid (air removes it).
 * Any other block is refused, as is an id that is not a fluid.
 *
 * Returns: %TRUE when the cell now holds what was asked
 *
 * Since: 0.32
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_set_fluid (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z,
                           guint16        fluid,
                           guint16        state);

/**
 * lrg_voxel_world_get_density:
 * @self: an #LrgVoxelWorld
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 *
 * Returns: the density of the cell (0 where no chunk is loaded)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint8
lrg_voxel_world_get_density (LrgVoxelWorld *self,
                             gint           x,
                             gint           y,
                             gint           z);

/**
 * lrg_voxel_world_set_density:
 * @self: an #LrgVoxelWorld
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @density: the density (0..255)
 *
 * Writes a cell's density (smooth surfaces), with the same chunk
 * creation and change notification as lrg_voxel_world_set_voxel().
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_set_density (LrgVoxelWorld *self,
                             gint           x,
                             gint           y,
                             gint           z,
                             guint8         density);

/**
 * lrg_voxel_world_get_light:
 * @self: an #LrgVoxelWorld
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 *
 * Returns: the packed light of the cell (sky << 4 | block); full sky
 *   light (0xf0) where no chunk is loaded or the chunk was never lit
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint8
lrg_voxel_world_get_light (LrgVoxelWorld *self,
                           gint           x,
                           gint           y,
                           gint           z);

/**
 * lrg_voxel_world_get_chunk:
 * @self: an #LrgVoxelWorld
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Returns: (transfer none) (nullable): the loaded chunk, or %NULL
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelChunk *
lrg_voxel_world_get_chunk (LrgVoxelWorld *self,
                           gint           cx,
                           gint           cy,
                           gint           cz);

/**
 * lrg_voxel_world_has_chunk:
 * @self: an #LrgVoxelWorld
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Returns: %TRUE when the chunk is loaded
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_has_chunk (LrgVoxelWorld *self,
                           gint           cx,
                           gint           cy,
                           gint           cz);

/**
 * lrg_voxel_world_ensure_chunk:
 * @self: an #LrgVoxelWorld
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Gets the chunk, inserting an empty one (and emitting
 * #LrgVoxelWorld::chunk-loaded) when it is missing.
 *
 * Returns: (transfer none) (nullable): the chunk, %NULL for a coordinate
 *   outside lrg_voxel_chunk_coord_is_valid()
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelChunk *
lrg_voxel_world_ensure_chunk (LrgVoxelWorld *self,
                              gint           cx,
                              gint           cy,
                              gint           cz);

/**
 * lrg_voxel_world_insert_chunk:
 * @self: an #LrgVoxelWorld
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @chunk: the chunk (the world takes a reference)
 *
 * Inserts (or replaces) a chunk, as streaming does after generating or
 * loading it. The chunk is dirty but not modified. Emits
 * #LrgVoxelWorld::chunk-loaded, then #LrgVoxelWorld::chunk-changed for
 * each loaded face neighbour (their border faces may change).
 *
 * Returns: %FALSE for a coordinate outside the valid range
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_insert_chunk (LrgVoxelWorld *self,
                              gint           cx,
                              gint           cy,
                              gint           cz,
                              LrgVoxelChunk *chunk);

/**
 * lrg_voxel_world_remove_chunk:
 * @self: an #LrgVoxelWorld
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Unloads a chunk and emits #LrgVoxelWorld::chunk-unloaded. Save a
 * modified chunk first (lrg_voxel_world_is_chunk_modified()).
 *
 * Returns: %TRUE when a chunk was removed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_remove_chunk (LrgVoxelWorld *self,
                              gint           cx,
                              gint           cy,
                              gint           cz);

/**
 * lrg_voxel_world_clear:
 * @self: an #LrgVoxelWorld
 *
 * Unloads every chunk (emitting #LrgVoxelWorld::chunk-unloaded for each).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_clear (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_get_chunk_count:
 * @self: an #LrgVoxelWorld
 *
 * Returns: the number of loaded chunks
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_world_get_chunk_count (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_get_chunk_coords:
 * @self: an #LrgVoxelWorld
 *
 * The loaded chunks' coordinates, three #gint per chunk, sorted by
 * (z, y, x) so iteration order never depends on hashing.
 *
 * Returns: (transfer full) (element-type gint): the coordinates
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GArray *
lrg_voxel_world_get_chunk_coords (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_mark_dirty:
 * @self: an #LrgVoxelWorld
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Marks a loaded chunk for re-meshing and emits
 * #LrgVoxelWorld::chunk-changed (e.g. after relighting it).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_mark_dirty (LrgVoxelWorld *self,
                            gint           cx,
                            gint           cy,
                            gint           cz);

/**
 * lrg_voxel_world_is_chunk_dirty:
 * @self: an #LrgVoxelWorld
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Returns: %TRUE when the chunk changed since it was last taken by
 *   lrg_voxel_world_take_dirty_chunks()
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_is_chunk_dirty (LrgVoxelWorld *self,
                                gint           cx,
                                gint           cy,
                                gint           cz);

/**
 * lrg_voxel_world_take_dirty_chunks:
 * @self: an #LrgVoxelWorld
 *
 * Returns the dirty chunks (sorted like lrg_voxel_world_get_chunk_coords())
 * and clears their dirty marks. Renderers call it once a frame.
 *
 * Returns: (transfer full) (element-type gint): three #gint per chunk
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GArray *
lrg_voxel_world_take_dirty_chunks (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_is_chunk_modified:
 * @self: an #LrgVoxelWorld
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Returns: %TRUE when the chunk was edited since it was inserted or
 *   last saved, so it differs from what generation would produce
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_world_is_chunk_modified (LrgVoxelWorld *self,
                                   gint           cx,
                                   gint           cy,
                                   gint           cz);

/**
 * lrg_voxel_world_set_chunk_modified:
 * @self: an #LrgVoxelWorld
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @modified: the new mark
 *
 * Sets the modified mark (savers clear it, loaders of saved chunks set
 * it so the chunk keeps being saved).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_set_chunk_modified (LrgVoxelWorld *self,
                                    gint           cx,
                                    gint           cy,
                                    gint           cz,
                                    gboolean       modified);

/**
 * lrg_voxel_world_get_modified_chunks:
 * @self: an #LrgVoxelWorld
 *
 * Returns: (transfer full) (element-type gint): the modified chunks'
 *   coordinates, three #gint each, sorted
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GArray *
lrg_voxel_world_get_modified_chunks (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_begin_batch:
 * @self: an #LrgVoxelWorld
 *
 * Starts coalescing #LrgVoxelWorld::chunk-changed: until the matching
 * lrg_voxel_world_end_batch() each chunk is reported once. Batches nest.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_begin_batch (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_end_batch:
 * @self: an #LrgVoxelWorld
 *
 * Ends a batch; the outermost end emits the coalesced signals in sorted
 * chunk order.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_end_batch (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_get_edit_count:
 * @self: an #LrgVoxelWorld
 *
 * Returns: how many voxel or density writes changed something since the
 *   world was created
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_world_get_edit_count (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_checksum:
 * @self: an #LrgVoxelWorld
 *
 * A hash of every loaded non-empty chunk's coordinate and
 * lrg_voxel_chunk_checksum(), in sorted order: two worlds with the same
 * content hash equally regardless of load order. Empty chunks are
 * skipped, so an unloaded chunk and a loaded all-air one agree.
 *
 * Returns: the checksum
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_world_checksum (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_world_to_voxel:
 * @self: an #LrgVoxelWorld
 * @wx: world X
 * @wy: world Y
 * @wz: world Z
 * @out_x: (out): the voxel X containing the point
 * @out_y: (out): voxel Y
 * @out_z: (out): voxel Z
 *
 * Converts a world-space point to the voxel cell containing it (floor
 * of the point divided by the voxel size).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_world_to_voxel (LrgVoxelWorld *self,
                                gdouble        wx,
                                gdouble        wy,
                                gdouble        wz,
                                gint          *out_x,
                                gint          *out_y,
                                gint          *out_z);

/**
 * lrg_voxel_world_set_save_id:
 * @self: an #LrgVoxelWorld
 * @save_id: (nullable): the id under which the world saves (#LrgSaveable)
 *   and keeps simulation state (#LrgSimStateful), %NULL for
 *   "voxel-world"
 *
 * Names the world for save games and replays; two worlds in one save or
 * simulation need different ids.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_set_save_id (LrgVoxelWorld *self,
                             const gchar   *save_id);

/**
 * lrg_voxel_world_get_save_id:
 * @self: an #LrgVoxelWorld
 *
 * Returns: (transfer none): the save and state id
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_voxel_world_get_save_id (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_get_history_count:
 * @self: an #LrgVoxelWorld
 *
 * The world keeps a copy of each chunk as it was before its first edit,
 * so lrg_sim_stateful_load_state() can roll back edits made after a
 * snapshot. This is how many such copies it holds.
 *
 * Returns: the number of kept copies
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_world_get_history_count (LrgVoxelWorld *self);

/**
 * lrg_voxel_world_forget_history:
 * @self: an #LrgVoxelWorld
 *
 * Drops the pre-edit copies (when no snapshot older than now will be
 * loaded again, e.g. after saving). Chunks edited before this cannot be
 * rolled back past it.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_world_forget_history (LrgVoxelWorld *self);

G_END_DECLS
