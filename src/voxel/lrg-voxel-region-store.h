/* lrg-voxel-region-store.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelRegionStore - persistence for edited chunks of an
 * #LrgVoxelWorld. Chunks are grouped 16 x 16 x 16 into region files
 * (`r.X.Y.Z.rvreg`) of zlib-compressed chunk records; only chunks that
 * differ from what generation produces need to be stored. Thread safe:
 * streaming workers load while the main thread saves. With a block
 * registry set, region files carry the registry's block names and are
 * renumbered by name when the registry changed between save and load.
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
#include "lrg-voxel-world.h"
#include "lrg-voxel-block-registry.h"

G_BEGIN_DECLS

/**
 * LRG_VOXEL_REGION_SHIFT:
 *
 * log2 of the chunks per region edge (16).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_REGION_SHIFT (4)

/**
 * LRG_VOXEL_REGION_SIZE:
 *
 * Chunks per region edge (16; 4096 chunks per region file).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_REGION_SIZE (16)

#define LRG_TYPE_VOXEL_REGION_STORE (lrg_voxel_region_store_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelRegionStore, lrg_voxel_region_store, LRG, VOXEL_REGION_STORE, GObject)

/**
 * lrg_voxel_region_store_new:
 * @directory: the directory holding the region files (created on the
 *   first flush)
 *
 * Returns: (transfer full): a new #LrgVoxelRegionStore
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelRegionStore *
lrg_voxel_region_store_new (const gchar *directory);

/**
 * lrg_voxel_region_store_get_directory:
 * @self: an #LrgVoxelRegionStore
 *
 * Returns: the directory
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_voxel_region_store_get_directory (LrgVoxelRegionStore *self);

/**
 * lrg_voxel_region_store_save_chunk:
 * @self: an #LrgVoxelRegionStore
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @chunk: the chunk to store (copied now; light is not stored)
 * @error: return location for a #GError
 *
 * Stores a chunk in its region's in-memory table; the region is written
 * by lrg_voxel_region_store_flush(). Loading the region file first may
 * fail with %LRG_VOXEL_ERROR_CORRUPT or %LRG_VOXEL_ERROR_IO.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_region_store_save_chunk (LrgVoxelRegionStore  *self,
                                   gint                  cx,
                                   gint                  cy,
                                   gint                  cz,
                                   LrgVoxelChunk        *chunk,
                                   GError              **error);

/**
 * lrg_voxel_region_store_forget_chunk:
 * @self: an #LrgVoxelRegionStore
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @error: return location for a #GError
 *
 * Drops a stored chunk, so the next load regenerates it.
 *
 * Returns: %TRUE on success (also when nothing was stored)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_region_store_forget_chunk (LrgVoxelRegionStore  *self,
                                     gint                  cx,
                                     gint                  cy,
                                     gint                  cz,
                                     GError              **error);

/**
 * lrg_voxel_region_store_load_chunk:
 * @self: an #LrgVoxelRegionStore
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @out_chunk: (out) (transfer full) (nullable): the stored chunk, or
 *   %NULL when none is stored
 * @error: return location for a #GError
 *
 * Loads a stored chunk. A damaged region file or record fails with
 * %LRG_VOXEL_ERROR_CORRUPT (never crashes); a missing file just means
 * nothing is stored.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_region_store_load_chunk (LrgVoxelRegionStore  *self,
                                   gint                  cx,
                                   gint                  cy,
                                   gint                  cz,
                                   LrgVoxelChunk       **out_chunk,
                                   GError              **error);

/**
 * lrg_voxel_region_store_load_chunk_full:
 * @self: an #LrgVoxelRegionStore
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 * @out_chunk: (out) (transfer full) (nullable): the stored chunk, or
 *   %NULL when none is stored
 * @out_remapped: (out) (optional): whether the chunk's ids were
 *   renumbered from the region file's block table to the registry's
 * @error: return location for a #GError
 *
 * lrg_voxel_region_store_load_chunk() that also says whether the chunk
 * was remapped (see lrg_voxel_region_store_set_registry()). A remapped
 * chunk differs from its file: mark it modified in the world
 * (lrg_voxel_world_set_chunk_modified()) so the next save writes the
 * new ids; the store already replaced its record and marked the region
 * for the next flush.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_region_store_load_chunk_full (LrgVoxelRegionStore  *self,
                                        gint                  cx,
                                        gint                  cy,
                                        gint                  cz,
                                        LrgVoxelChunk       **out_chunk,
                                        gboolean             *out_remapped,
                                        GError              **error);

/**
 * lrg_voxel_region_store_set_registry:
 * @self: an #LrgVoxelRegionStore
 * @registry: (nullable): the block registry the world uses, or %NULL
 *
 * Makes region files carry block names. While a registry is set, every
 * region file written holds its id -> name table (format version 2).
 * A file read back whose table differs from the registry's is remapped
 * by name: each chunk's ids become the registry's ids of the same names
 * as it loads (lrg_voxel_region_store_load_chunk_full() reports it).
 * Names the registry lacks become the fallback block
 * (lrg_voxel_region_store_set_fallback_block(), air by default) with a
 * warning naming the block, or fail the read with
 * %LRG_VOXEL_ERROR_UNKNOWN_BLOCK in strict mode
 * (lrg_voxel_region_store_set_strict_names()). Version 1 files, which
 * have no table, load unchanged.
 *
 * The names are copied: set the registry again after adding blocks.
 * Regions already read and not modified since are read again under the
 * new table; set it before streaming starts.
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_region_store_set_registry (LrgVoxelRegionStore   *self,
                                     LrgVoxelBlockRegistry *registry);

/**
 * lrg_voxel_region_store_set_fallback_block:
 * @self: an #LrgVoxelRegionStore
 * @id: the block that stands in for names the registry lacks
 *
 * Sets the id a remapped chunk gets for blocks whose names the registry
 * does not have (default %LRG_VOXEL_AIR: they vanish). Takes effect for
 * regions read afterwards.
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_region_store_set_fallback_block (LrgVoxelRegionStore *self,
                                           guint16              id);

/**
 * lrg_voxel_region_store_get_fallback_block:
 * @self: an #LrgVoxelRegionStore
 *
 * Returns: the fallback block id
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_region_store_get_fallback_block (LrgVoxelRegionStore *self);

/**
 * lrg_voxel_region_store_set_strict_names:
 * @self: an #LrgVoxelRegionStore
 * @strict: %TRUE to refuse unknown block names
 *
 * In strict mode a region file naming a block the registry lacks fails
 * to load with %LRG_VOXEL_ERROR_UNKNOWN_BLOCK instead of mapping it to
 * the fallback block (a server that must not lose blocks silently).
 * Default %FALSE.
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_region_store_set_strict_names (LrgVoxelRegionStore *self,
                                         gboolean             strict);

/**
 * lrg_voxel_region_store_get_strict_names:
 * @self: an #LrgVoxelRegionStore
 *
 * Returns: whether unknown block names fail
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_region_store_get_strict_names (LrgVoxelRegionStore *self);

/**
 * lrg_voxel_region_store_has_chunk:
 * @self: an #LrgVoxelRegionStore
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Returns: %TRUE when a chunk is stored there (an unreadable region
 *   reads as %FALSE)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_region_store_has_chunk (LrgVoxelRegionStore *self,
                                  gint                 cx,
                                  gint                 cy,
                                  gint                 cz);

/**
 * lrg_voxel_region_store_flush:
 * @self: an #LrgVoxelRegionStore
 * @error: return location for a #GError
 *
 * Writes every changed region file atomically (a temporary file renamed
 * over the old one), creating the directory when needed.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_region_store_flush (LrgVoxelRegionStore  *self,
                              GError              **error);

/**
 * lrg_voxel_region_store_save_world:
 * @self: an #LrgVoxelRegionStore
 * @world: an #LrgVoxelWorld
 * @error: return location for a #GError
 *
 * Saves every modified chunk of @world, clears their modified marks and
 * flushes.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_region_store_save_world (LrgVoxelRegionStore  *self,
                                   LrgVoxelWorld        *world,
                                   GError              **error);

/**
 * lrg_voxel_region_store_get_stored_count:
 * @self: an #LrgVoxelRegionStore
 *
 * Returns: the chunks stored in the regions loaded so far
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_region_store_get_stored_count (LrgVoxelRegionStore *self);

/**
 * lrg_voxel_region_store_region_path:
 * @self: an #LrgVoxelRegionStore
 * @rx: region X
 * @ry: region Y
 * @rz: region Z
 *
 * Returns: (transfer full): the path of a region file
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_voxel_region_store_region_path (LrgVoxelRegionStore *self,
                                    gint                 rx,
                                    gint                 ry,
                                    gint                 rz);

/**
 * lrg_voxel_region_store_list_chunks:
 * @self: an #LrgVoxelRegionStore
 * @error: return location for a #GError
 *
 * Every stored chunk: the records of every region file in the directory
 * and of the regions held in memory (saved but not yet flushed), sorted
 * by (z, y, x). A fixed world loads its edits this way
 * (lrg_voxel_world_component_load_asset() and the editor do).
 *
 * Returns: (transfer full) (element-type gint) (nullable): three #gint
 *   per chunk, or %NULL with %LRG_VOXEL_ERROR set when a region file is
 *   corrupt
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GArray *
lrg_voxel_region_store_list_chunks (LrgVoxelRegionStore  *self,
                                    GError              **error);

G_END_DECLS
