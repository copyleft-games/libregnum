/* lrg-voxel-chunk.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelChunk - a 32x32x32 block of voxel ids stored palette
 * compressed (a local palette plus bit-packed indices of 1, 2, 4, 8 or
 * 16 bits; a chunk of one id stores no indices at all), with optional
 * per-voxel density (smooth surfaces) and light channels.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_CHUNK (lrg_voxel_chunk_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelChunk, lrg_voxel_chunk, LRG, VOXEL_CHUNK, GObject)

/**
 * lrg_voxel_chunk_index:
 * @x: local X (0..31)
 * @y: local Y (0..31)
 * @z: local Z (0..31)
 *
 * The position of a voxel in the dense arrays of
 * lrg_voxel_chunk_copy_ids() and lrg_voxel_chunk_set_ids():
 * x + 32 * (y + 32 * z).
 *
 * Returns: the dense index
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_chunk_index (guint x,
                       guint y,
                       guint z);

/**
 * lrg_voxel_chunk_new:
 *
 * Creates a chunk full of %LRG_VOXEL_AIR.
 *
 * Returns: (transfer full): a new #LrgVoxelChunk
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelChunk *
lrg_voxel_chunk_new (void);

/**
 * lrg_voxel_chunk_new_uniform:
 * @id: the voxel id every cell holds
 *
 * Creates a chunk whose every voxel is @id. It stores no indices until a
 * different id is written.
 *
 * Returns: (transfer full): a new #LrgVoxelChunk
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelChunk *
lrg_voxel_chunk_new_uniform (guint16 id);

/**
 * lrg_voxel_chunk_copy:
 * @self: an #LrgVoxelChunk
 *
 * Deep copy: ids, block states, density and light. The copy's revision
 * is 0.
 *
 * Returns: (transfer full): a new #LrgVoxelChunk
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelChunk *
lrg_voxel_chunk_copy (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_get:
 * @self: an #LrgVoxelChunk
 * @x: local X (0..31)
 * @y: local Y (0..31)
 * @z: local Z (0..31)
 *
 * Returns: the voxel id at the cell, or %LRG_VOXEL_AIR outside 0..31
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_chunk_get (LrgVoxelChunk *self,
                     guint          x,
                     guint          y,
                     guint          z);

/**
 * lrg_voxel_chunk_set:
 * @self: an #LrgVoxelChunk
 * @x: local X (0..31)
 * @y: local Y (0..31)
 * @z: local Z (0..31)
 * @id: the new voxel id
 *
 * Writes one voxel. The palette and the index width grow as needed;
 * writing the id already there changes nothing (the revision stays).
 * Coordinates outside 0..31 are ignored.
 *
 * This is lrg_voxel_chunk_set_full() with state 0: the voxel's block
 * state is reset to 0 as well, also when @id is the id already there
 * (a voxel with id and state already (@id, 0) is left alone).
 *
 * Returns: the id that was there before
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_chunk_set (LrgVoxelChunk *self,
                     guint          x,
                     guint          y,
                     guint          z,
                     guint16        id);

/**
 * lrg_voxel_chunk_set_full:
 * @self: an #LrgVoxelChunk
 * @x: local X (0..31)
 * @y: local Y (0..31)
 * @z: local Z (0..31)
 * @id: the new voxel id
 * @state: the new block state (ignored, and stored as 0, for air)
 *
 * Writes one voxel's id and block state at once. A block state is a
 * free 16-bit value per voxel that the game gives meaning to (lit,
 * facing, open); the registry can map (id, state) to another block's
 * visuals, see lrg_voxel_block_registry_set_variant(). Air never has a
 * state. Nothing changes, and the revision stays, when the voxel
 * already holds both. Coordinates outside 0..31 are ignored.
 *
 * Returns: the id that was there before
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_chunk_set_full (LrgVoxelChunk *self,
                          guint          x,
                          guint          y,
                          guint          z,
                          guint16        id,
                          guint16        state);

/**
 * lrg_voxel_chunk_get_state:
 * @self: an #LrgVoxelChunk
 * @x: local X (0..31)
 * @y: local Y (0..31)
 * @z: local Z (0..31)
 *
 * Returns: the voxel's block state, 0 when it has none or outside
 *   0..31
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_chunk_get_state (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z);

/**
 * lrg_voxel_chunk_set_state:
 * @self: an #LrgVoxelChunk
 * @x: local X (0..31)
 * @y: local Y (0..31)
 * @z: local Z (0..31)
 * @state: the new block state
 *
 * Changes one voxel's block state and keeps its id. The state layer is
 * allocated on the first non-zero state and freed again when the last
 * one returns to 0. A state change bumps the revision like an id change.
 * Air voxels, and coordinates outside 0..31, are ignored.
 *
 * Returns: the state that was there before (0 for air)
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_chunk_set_state (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z,
                           guint16        state);

/**
 * lrg_voxel_chunk_has_state:
 * @self: an #LrgVoxelChunk
 *
 * Returns: %TRUE when at least one voxel has a block state other than
 *   0 (only then does the chunk store a state layer)
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_chunk_has_state (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_copy_states:
 * @self: an #LrgVoxelChunk
 * @out_states: (array fixed-size=32768) (out caller-allocates): the
 *   dense block states, laid out by lrg_voxel_chunk_index()
 *
 * Unpacks every voxel's block state at once (all 0 without a state
 * layer).
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_copy_states (LrgVoxelChunk *self,
                             guint16       *out_states);

/**
 * lrg_voxel_chunk_set_states:
 * @self: an #LrgVoxelChunk
 * @states: (array fixed-size=32768) (nullable): dense block states laid
 *   out by lrg_voxel_chunk_index(), or %NULL for all 0
 *
 * Replaces every voxel's block state and keeps the ids. States given
 * for air voxels are stored as 0. The revision bumps when a state
 * changed.
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_set_states (LrgVoxelChunk *self,
                            const guint16 *states);

/**
 * lrg_voxel_chunk_get_fluid:
 * @self: an #LrgVoxelChunk
 * @x: local x (0..31)
 * @y: local y (0..31)
 * @z: local z (0..31)
 * @out_id: (out) (optional): the fluid block id, or %LRG_VOXEL_AIR
 * @out_state: (out) (optional): the fluid's cell state (amount, flow)
 *
 * Reads the fluid a voxel shares its cell with: the side store of
 * waterlogged cells (a box block holding water). A cell whose voxel is
 * itself a fluid block has nothing here; lrg_voxel_world_get_fluid()
 * reads both kinds.
 *
 * Returns: %TRUE when the cell holds a fluid besides its voxel
 *
 * Since: 0.32
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_chunk_get_fluid (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z,
                           guint16       *out_id,
                           guint16       *out_state);

/**
 * lrg_voxel_chunk_set_fluid:
 * @self: an #LrgVoxelChunk
 * @x: local x (0..31)
 * @y: local y (0..31)
 * @z: local z (0..31)
 * @id: the fluid block id, or %LRG_VOXEL_AIR to remove the fluid
 * @state: the fluid's cell state
 *
 * Stores the fluid a voxel shares its cell with, in the chunk's sparse
 * side store. The chunk does not know which blocks may hold fluid:
 * lrg_voxel_world_set_fluid() checks that, this call only refuses air
 * voxels (an air cell holds fluid as a fluid block). Changing a voxel's
 * id (lrg_voxel_chunk_set_full(), set_ids(), fill()) drops its fluid.
 * The revision bumps when something changed.
 *
 * Since: 0.32
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_set_fluid (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z,
                           guint16        id,
                           guint16        state);

/**
 * lrg_voxel_chunk_get_fluid_count:
 * @self: an #LrgVoxelChunk
 *
 * Returns: how many cells hold a fluid besides their voxel (waterlogged
 *   cells); 0 costs the chunk nothing
 *
 * Since: 0.32
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_chunk_get_fluid_count (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_remap_ids:
 * @self: an #LrgVoxelChunk
 * @map: (array length=n_map) (nullable): the new id of each old id
 * @n_map: entries in @map
 *
 * Renumbers the blocks of a chunk: every voxel holding id `i` below
 * @n_map gets `map[i]`; ids from @n_map up are kept. Block states stay
 * with their voxels, except on voxels that became air. Density and
 * light are kept. Used when a save's block table differs from the
 * running registry (see lrg_voxel_region_store_set_registry()).
 *
 * Returns: %TRUE when an id changed (the revision then bumps)
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_chunk_remap_ids (LrgVoxelChunk *self,
                           const guint16 *map,
                           guint          n_map);

/**
 * lrg_voxel_chunk_fill:
 * @self: an #LrgVoxelChunk
 * @id: the voxel id
 *
 * Sets every voxel to @id and returns the chunk to the uniform (index
 * free) form. Density and light channels are kept; every block state
 * becomes 0.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_fill (LrgVoxelChunk *self,
                      guint16        id);

/**
 * lrg_voxel_chunk_copy_ids:
 * @self: an #LrgVoxelChunk
 * @out_ids: (array fixed-size=32768) (out caller-allocates): the dense
 *   ids, laid out by lrg_voxel_chunk_index()
 *
 * Unpacks every voxel at once, much faster than 32768 lrg_voxel_chunk_get()
 * calls.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_copy_ids (LrgVoxelChunk *self,
                          guint16       *out_ids);

/**
 * lrg_voxel_chunk_set_ids:
 * @self: an #LrgVoxelChunk
 * @ids: (array fixed-size=32768): dense ids laid out by
 *   lrg_voxel_chunk_index()
 *
 * Replaces every voxel and rebuilds the smallest palette for them (in
 * first-occurrence order). This is how generators fill a chunk. Every
 * block state becomes 0 (the old states belonged to other blocks); call
 * lrg_voxel_chunk_set_states() afterwards to give states.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_set_ids (LrgVoxelChunk *self,
                         const guint16 *ids);

/**
 * lrg_voxel_chunk_compact:
 * @self: an #LrgVoxelChunk
 *
 * Drops palette entries no voxel uses any more and narrows the indices
 * to the smallest width that fits (or none when one id is left), and
 * does the same for the block-state layer. The content does not change.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_compact (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_is_uniform:
 * @self: an #LrgVoxelChunk
 * @out_id: (out) (optional): the single id when uniform
 *
 * Whether the chunk is stored in uniform form. A chunk compacted after
 * its other ids were overwritten is uniform again.
 *
 * Returns: %TRUE when no indices are stored
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_chunk_is_uniform (LrgVoxelChunk *self,
                            guint16       *out_id);

/**
 * lrg_voxel_chunk_is_empty:
 * @self: an #LrgVoxelChunk
 *
 * Returns: %TRUE when every voxel is %LRG_VOXEL_AIR
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_chunk_is_empty (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_count_non_air:
 * @self: an #LrgVoxelChunk
 *
 * Returns: the number of voxels that are not %LRG_VOXEL_AIR
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_chunk_count_non_air (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_count_id:
 * @self: an #LrgVoxelChunk
 * @id: a voxel id
 *
 * Returns: how many voxels hold @id
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_chunk_count_id (LrgVoxelChunk *self,
                          guint16        id);

/**
 * lrg_voxel_chunk_get_bits_per_voxel:
 * @self: an #LrgVoxelChunk
 *
 * Returns: the stored index width: 0 (uniform), 1, 2, 4, 8 or 16
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_chunk_get_bits_per_voxel (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_get_palette_size:
 * @self: an #LrgVoxelChunk
 *
 * Returns: the number of distinct ids present
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_chunk_get_palette_size (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_get_memory_size:
 * @self: an #LrgVoxelChunk
 *
 * Returns: the bytes the chunk's storage uses (indices, palette and
 *   channels), for memory statistics
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gsize
lrg_voxel_chunk_get_memory_size (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_get_revision:
 * @self: an #LrgVoxelChunk
 *
 * The revision counts content changes (ids, density, light) since the
 * chunk was created; it is not serialized.
 *
 * Returns: the revision
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_chunk_get_revision (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_has_density:
 * @self: an #LrgVoxelChunk
 *
 * Returns: %TRUE when the chunk stores a density channel
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_chunk_has_density (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_get_density:
 * @self: an #LrgVoxelChunk
 * @x: local X (0..31)
 * @y: local Y (0..31)
 * @z: local Z (0..31)
 *
 * The density of a cell for smooth meshing. Without a density channel
 * it is 255 for a non-air voxel and 0 for air.
 *
 * Returns: the density (0..255)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint8
lrg_voxel_chunk_get_density (LrgVoxelChunk *self,
                             guint          x,
                             guint          y,
                             guint          z);

/**
 * lrg_voxel_chunk_set_density:
 * @self: an #LrgVoxelChunk
 * @x: local X (0..31)
 * @y: local Y (0..31)
 * @z: local Z (0..31)
 * @density: the density (0..255)
 *
 * Writes a density, allocating the channel on first use (initialised
 * from the ids as lrg_voxel_chunk_get_density() describes).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_set_density (LrgVoxelChunk *self,
                             guint          x,
                             guint          y,
                             guint          z,
                             guint8         density);

/**
 * lrg_voxel_chunk_drop_density:
 * @self: an #LrgVoxelChunk
 *
 * Frees the density channel.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_drop_density (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_has_light:
 * @self: an #LrgVoxelChunk
 *
 * Returns: %TRUE when the chunk stores a light channel
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_chunk_has_light (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_get_light:
 * @self: an #LrgVoxelChunk
 * @x: local X (0..31)
 * @y: local Y (0..31)
 * @z: local Z (0..31)
 *
 * The packed light of a cell: sky light in the high 4 bits, block light
 * in the low 4 bits. 0 without a light channel.
 *
 * Returns: the packed light byte
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint8
lrg_voxel_chunk_get_light (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z);

/**
 * lrg_voxel_chunk_set_light:
 * @self: an #LrgVoxelChunk
 * @x: local X (0..31)
 * @y: local Y (0..31)
 * @z: local Z (0..31)
 * @light: the packed light byte (sky << 4 | block)
 *
 * Writes a cell's light, allocating the channel (all 0) on first use.
 * Light changes do not bump the revision: lighting is derived data.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_set_light (LrgVoxelChunk *self,
                           guint          x,
                           guint          y,
                           guint          z,
                           guint8         light);

/**
 * lrg_voxel_chunk_get_light_data:
 * @self: an #LrgVoxelChunk
 *
 * The light channel as a dense array laid out by lrg_voxel_chunk_index(),
 * allocating it (all 0) when missing. Lighting code writes it in bulk.
 *
 * Returns: (array fixed-size=32768) (transfer none): the light bytes
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint8 *
lrg_voxel_chunk_get_light_data (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_drop_light:
 * @self: an #LrgVoxelChunk
 *
 * Frees the light channel.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_chunk_drop_light (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_checksum:
 * @self: an #LrgVoxelChunk
 *
 * A 64-bit FNV-1a hash of the content (ids, then the density channel when
 * present, then the block states when any is not 0; a chunk without
 * states hashes as it did before 0.19; then, since 0.32, the fluids of
 * waterlogged cells when there are any). It does not depend on how the
 * palette is laid out, so a
 * compacted or reloaded chunk hashes the same. Light is excluded
 * (derived data).
 *
 * Returns: the checksum
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_chunk_checksum (LrgVoxelChunk *self);

/**
 * lrg_voxel_chunk_equal:
 * @a: an #LrgVoxelChunk
 * @b: an #LrgVoxelChunk
 *
 * Returns: %TRUE when both chunks hold the same ids, block states,
 *   density and (0.32) waterlogged fluids (light is ignored)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_chunk_equal (LrgVoxelChunk *a,
                       LrgVoxelChunk *b);

/**
 * lrg_voxel_chunk_to_bytes:
 * @self: an #LrgVoxelChunk
 * @include_light: whether to store the light channel too
 *
 * Serializes the chunk in its compact form (format in
 * docs/modules/voxel/chunk.org): magic, version, flags, palette, packed
 * indices, then the density and light channels, then (version 2 only)
 * the block states in the same palette form, then (version 3, 0.32) the
 * fluids of waterlogged cells. A chunk without states is written as
 * version 1, byte for byte as before 0.19, and a chunk without
 * waterlogged cells as version 1 or 2, byte for byte as before 0.32.
 * Little-endian on every platform.
 *
 * Returns: (transfer full): the bytes
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GBytes *
lrg_voxel_chunk_to_bytes (LrgVoxelChunk *self,
                          gboolean       include_light);

/**
 * lrg_voxel_chunk_new_from_bytes:
 * @bytes: bytes from lrg_voxel_chunk_to_bytes()
 * @error: return location for a #GError
 *
 * Restores a chunk, validating every field: the magic and version, the
 * exact length, the index width against the palette, unique palette ids
 * and every index. Fails with %LRG_VOXEL_ERROR_CORRUPT or
 * %LRG_VOXEL_ERROR_VERSION. Versions 1 (no states: every state is 0)
 * and 2 load.
 *
 * Returns: (transfer full) (nullable): a new #LrgVoxelChunk, or %NULL
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelChunk *
lrg_voxel_chunk_new_from_bytes (GBytes  *bytes,
                                GError **error);

G_END_DECLS
