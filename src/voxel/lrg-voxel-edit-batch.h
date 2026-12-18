/* lrg-voxel-edit-batch.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelEditBatch - an ordered list of voxel and density writes
 * (single cells, boxes, spheres, lines, replacements) applied to a world
 * at once. Applying returns the batch that undoes it; batches serialize
 * for networked edits and carry the chunk revisions they were made
 * against.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-world.h"

G_BEGIN_DECLS

/**
 * LRG_VOXEL_EDIT_BATCH_MAX_OPS:
 *
 * The most operations one batch holds (16M); shape helpers that would
 * exceed it add nothing and return %FALSE.
 *
 * Since: 0.15
 */
#define LRG_VOXEL_EDIT_BATCH_MAX_OPS (16777216)

/**
 * LRG_VOXEL_EDIT_ANY:
 *
 * The match value of an operation that writes whatever is there.
 *
 * Since: 0.15
 */
#define LRG_VOXEL_EDIT_ANY (G_MAXUINT32)

#define LRG_TYPE_VOXEL_EDIT_BATCH (lrg_voxel_edit_batch_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelEditBatch, lrg_voxel_edit_batch, LRG, VOXEL_EDIT_BATCH, GObject)

/**
 * lrg_voxel_edit_batch_new:
 *
 * Returns: (transfer full): an empty batch
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelEditBatch *
lrg_voxel_edit_batch_new (void);

/**
 * lrg_voxel_edit_batch_get_count:
 * @self: an #LrgVoxelEditBatch
 *
 * Returns: the number of operations
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_edit_batch_get_count (LrgVoxelEditBatch *self);

/**
 * lrg_voxel_edit_batch_clear:
 * @self: an #LrgVoxelEditBatch
 *
 * Removes every operation and recorded revision.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_edit_batch_clear (LrgVoxelEditBatch *self);

/**
 * lrg_voxel_edit_batch_set:
 * @self: an #LrgVoxelEditBatch
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @id: the id to write
 *
 * Adds one voxel write. Like lrg_voxel_world_set_voxel(), it resets the
 * voxel's block state to 0; the undo batch restores the old state.
 *
 * Returns: %FALSE when the batch is full
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_edit_batch_set (LrgVoxelEditBatch *self,
                          gint               x,
                          gint               y,
                          gint               z,
                          guint16            id);

/**
 * lrg_voxel_edit_batch_set_full:
 * @self: an #LrgVoxelEditBatch
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @id: the id to write
 * @state: the block state to write (0 for air)
 *
 * Adds one write of a voxel's id and block state
 * (lrg_voxel_world_set_voxel_full()). A batch holding one serializes as
 * format version 2.
 *
 * Returns: %FALSE when the batch is full
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_edit_batch_set_full (LrgVoxelEditBatch *self,
                               gint               x,
                               gint               y,
                               gint               z,
                               guint16            id,
                               guint16            state);

/**
 * lrg_voxel_edit_batch_set_state:
 * @self: an #LrgVoxelEditBatch
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @state: the block state to write
 *
 * Adds one block-state write that keeps whatever id is there when the
 * batch is applied (lrg_voxel_world_set_state(); air is skipped). A
 * batch holding one serializes as format version 2.
 *
 * Returns: %FALSE when the batch is full
 *
 * Since: 0.19
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_edit_batch_set_state (LrgVoxelEditBatch *self,
                                gint               x,
                                gint               y,
                                gint               z,
                                guint16            state);

/**
 * lrg_voxel_edit_batch_set_density:
 * @self: an #LrgVoxelEditBatch
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 * @density: the density to write
 *
 * Adds one density write (smooth sculpting).
 *
 * Returns: %FALSE when the batch is full
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_edit_batch_set_density (LrgVoxelEditBatch *self,
                                  gint               x,
                                  gint               y,
                                  gint               z,
                                  guint8             density);

/**
 * lrg_voxel_edit_batch_fill_box:
 * @self: an #LrgVoxelEditBatch
 * @x0: a corner X (inclusive)
 * @y0: corner Y
 * @z0: corner Z
 * @x1: the opposite corner X (inclusive)
 * @y1: corner Y
 * @z1: corner Z
 * @id: the id to write
 *
 * Adds a write for every cell of a box (corners in any order), z, then
 * y, then x innermost.
 *
 * Returns: %FALSE (adding nothing) when the box would overflow the batch
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_edit_batch_fill_box (LrgVoxelEditBatch *self,
                               gint               x0,
                               gint               y0,
                               gint               z0,
                               gint               x1,
                               gint               y1,
                               gint               z1,
                               guint16            id);

/**
 * lrg_voxel_edit_batch_fill_sphere:
 * @self: an #LrgVoxelEditBatch
 * @cx: centre X (voxel space; cell centres are at +0.5)
 * @cy: centre Y
 * @cz: centre Z
 * @radius: the radius in voxels (>= 0)
 * @id: the id to write
 *
 * Adds a write for every cell whose centre lies within @radius of the
 * centre.
 *
 * Returns: %FALSE (adding nothing) when the sphere would overflow the
 *   batch or the radius is not finite
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_edit_batch_fill_sphere (LrgVoxelEditBatch *self,
                                  gdouble            cx,
                                  gdouble            cy,
                                  gdouble            cz,
                                  gdouble            radius,
                                  guint16            id);

/**
 * lrg_voxel_edit_batch_line:
 * @self: an #LrgVoxelEditBatch
 * @x0: start X
 * @y0: start Y
 * @z0: start Z
 * @x1: end X
 * @y1: end Y
 * @z1: end Z
 * @id: the id to write
 *
 * Adds a 3D Bresenham line of writes, both ends included, every step
 * face- edge- or corner-adjacent to the previous one.
 *
 * Returns: %FALSE when the line would overflow the batch
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_edit_batch_line (LrgVoxelEditBatch *self,
                           gint               x0,
                           gint               y0,
                           gint               z0,
                           gint               x1,
                           gint               y1,
                           gint               z1,
                           guint16            id);

/**
 * lrg_voxel_edit_batch_replace_box:
 * @self: an #LrgVoxelEditBatch
 * @x0: a corner X (inclusive)
 * @y0: corner Y
 * @z0: corner Z
 * @x1: the opposite corner X (inclusive)
 * @y1: corner Y
 * @z1: corner Z
 * @from_id: the id to replace
 * @to_id: the id to write
 *
 * Like lrg_voxel_edit_batch_fill_box(), but each write only happens
 * where the cell holds @from_id when the batch is applied.
 *
 * Returns: %FALSE when the box would overflow the batch
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_edit_batch_replace_box (LrgVoxelEditBatch *self,
                                  gint               x0,
                                  gint               y0,
                                  gint               z0,
                                  gint               x1,
                                  gint               y1,
                                  gint               z1,
                                  guint16            from_id,
                                  guint16            to_id);

/**
 * lrg_voxel_edit_batch_apply:
 * @self: an #LrgVoxelEditBatch
 * @world: the #LrgVoxelWorld to edit
 *
 * Applies every operation in order (later writes win) inside one world
 * batch, so each touched chunk is reported once. Operations that change
 * nothing are not recorded. The undo batch restores ids and block
 * states.
 *
 * Returns: (transfer full): the batch that restores what this one
 *   changed (apply it to undo); empty when nothing changed
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelEditBatch *
lrg_voxel_edit_batch_apply (LrgVoxelEditBatch *self,
                            LrgVoxelWorld     *world);

/**
 * lrg_voxel_edit_batch_record_revisions:
 * @self: an #LrgVoxelEditBatch
 * @world: the world the batch is about to be sent for
 *
 * Remembers the current revision of every loaded chunk the batch
 * touches, for lrg_voxel_edit_batch_apply_checked() on a peer whose
 * world evolved in lockstep.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_edit_batch_record_revisions (LrgVoxelEditBatch *self,
                                       LrgVoxelWorld     *world);

/**
 * lrg_voxel_edit_batch_apply_checked:
 * @self: an #LrgVoxelEditBatch
 * @world: the #LrgVoxelWorld to edit
 * @error: return location for a #GError
 *
 * Applies the batch only when every recorded chunk revision matches the
 * world's (%LRG_VOXEL_ERROR_STALE otherwise; nothing is written).
 *
 * Returns: (transfer full) (nullable): the undo batch, or %NULL on error
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelEditBatch *
lrg_voxel_edit_batch_apply_checked (LrgVoxelEditBatch  *self,
                                    LrgVoxelWorld      *world,
                                    GError            **error);

/**
 * lrg_voxel_edit_batch_get_bounds:
 * @self: an #LrgVoxelEditBatch
 * @out_min: (array fixed-size=3) (out caller-allocates): inclusive minimum
 * @out_max: (array fixed-size=3) (out caller-allocates): inclusive maximum
 *
 * Returns: %FALSE for an empty batch
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_edit_batch_get_bounds (LrgVoxelEditBatch *self,
                                 gint              *out_min,
                                 gint              *out_max);

/**
 * lrg_voxel_edit_batch_to_bytes:
 * @self: an #LrgVoxelEditBatch
 *
 * Serializes the operations and recorded revisions (format in
 * docs/modules/voxel/save-replay-net.org), little-endian. A batch with
 * block-state operations is written as version 2, any other as
 * version 1 (the 0.15 bytes).
 *
 * Returns: (transfer full): the bytes
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GBytes *
lrg_voxel_edit_batch_to_bytes (LrgVoxelEditBatch *self);

/**
 * lrg_voxel_edit_batch_new_from_bytes:
 * @bytes: bytes from lrg_voxel_edit_batch_to_bytes()
 * @error: return location for a #GError
 *
 * Restores a batch, validating the header and every count. Versions 1
 * and 2 load.
 *
 * Returns: (transfer full) (nullable): the batch, or %NULL
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelEditBatch *
lrg_voxel_edit_batch_new_from_bytes (GBytes  *bytes,
                                     GError **error);

G_END_DECLS
