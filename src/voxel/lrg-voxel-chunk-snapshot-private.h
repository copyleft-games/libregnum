/* lrg-voxel-chunk-snapshot-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One chunk's content (ids, block states and density, no light) as a
 * compact block of
 * bytes for snapshots that travel (LrgVoxelDestructible's snapshot), and
 * the way such content is put into a live world: voxel by voxel, as an
 * edit, so that lighting, meshing and the world's own rollback history
 * see it exactly like any other edit. Not installed.
 *
 * lrg_voxel_chunk_to_bytes() is the chunk's storage form (bit-packed
 * indices, raw density: 4 KiB a chunk at best, 36 KiB or more once a
 * chunk has a density channel). The form here is made for size: runs
 * where the content has runs, bit-packing where it does not, and a
 * density channel that merely repeats the ids costs nothing.
 */

#pragma once

#include <glib-object.h>
#include "lrg-voxel-types.h"
#include "lrg-voxel-chunk.h"
#include "lrg-voxel-world.h"

G_BEGIN_DECLS

/* LrgVoxelChunkContent:
 * A chunk unpacked: every id, block state and density in
 * lrg_voxel_chunk_index() order. @density is always filled (the
 * channel, or what lrg_voxel_chunk_get_density() derives from the ids
 * without one); @has_density says whether the chunk has the channel.
 * @states is always filled (all 0 for a chunk without states). About
 * 160 KiB: keep it on the heap. */
typedef struct
{
	guint16  ids[LRG_VOXEL_CHUNK_VOLUME];
	guint16  states[LRG_VOXEL_CHUNK_VOLUME];
	guint8   density[LRG_VOXEL_CHUNK_VOLUME];
	gboolean has_density;
} LrgVoxelChunkContent;

/* The largest block lrg_voxel_chunk_content_encode() can give: header,
 * a palette of every id, 16-bit packed indices, raw density, then a
 * palette of every state with its 16-bit packed indices. */
#define LRG_VOXEL_CHUNK_CONTENT_MAX_BYTES (4 + 2 * LRG_VOXEL_CHUNK_VOLUME + 2 * LRG_VOXEL_CHUNK_VOLUME + \
                                           LRG_VOXEL_CHUNK_VOLUME + \
                                           2 + 2 * LRG_VOXEL_CHUNK_VOLUME + 2 * LRG_VOXEL_CHUNK_VOLUME)

/* Unpacks @chunk; %NULL (no chunk there) reads as all air, no channel,
 * no states. */
G_GNUC_INTERNAL
void
lrg_voxel_chunk_content_read (LrgVoxelChunk        *chunk,
                              LrgVoxelChunkContent *out);

/* The content as bytes. Equal contents give equal bytes (the encoding
 * has no freedom), so two blocks can be compared instead of two
 * chunks. */
G_GNUC_INTERNAL
GBytes *
lrg_voxel_chunk_content_encode (const LrgVoxelChunkContent *content);

/* Reads a block as untrusted input: every length is bounded, every id is
 * below @block_count (the world's registry), runs cover the chunk
 * exactly and the block is used up to its last byte. %FALSE (and @out
 * undefined) otherwise. */
G_GNUC_INTERNAL
gboolean
lrg_voxel_chunk_content_decode (const guint8         *data,
                                gsize                 size,
                                guint                 block_count,
                                LrgVoxelChunkContent *out);

/* Makes chunk (@cx, @cy, @cz) of @world hold @want by editing the cells
 * that differ (lrg_voxel_world_set_voxel_full() / set_state() /
 * set_density()), so the
 * caller's batch reports each touched chunk once, voxel-changed reaches
 * the lighting and the world keeps its first-edit copy. The density
 * channel is created or dropped to match. Returns the cells changed
 * (0: the chunk already held it and nothing was notified). */
G_GNUC_INTERNAL
guint
lrg_voxel_chunk_content_apply (LrgVoxelWorld              *world,
                               gint                        cx,
                               gint                        cy,
                               gint                        cz,
                               const LrgVoxelChunkContent *want);

G_END_DECLS
