/* lrg-voxel-qb.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Qubicle Binary (.qb) reading and writing for #LrgVoxelModel.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-model.h"

G_BEGIN_DECLS

/**
 * lrg_voxel_model_new_from_qb:
 * @bytes: the contents of a Qubicle Binary file
 * @error: return location for a #GError
 *
 * Reads a .qb file: each matrix becomes a part named after it, placed at
 * the matrix position. RGBA and BGRA colour formats, RLE-compressed and
 * plain data, and visibility-mask alpha are understood. Left-handed
 * files (z-axis orientation 0) are mirrored on Z into libregnum's
 * right-handed space. Colours become palette entries: up to 255
 * distinct colours are kept exactly; beyond that the 255 most used are
 * kept and the rest map to the nearest of them. Sizes and counts are
 * checked, so bad input fails with %LRG_VOXEL_ERROR_CORRUPT.
 *
 * Returns: (transfer full) (nullable): the model, or %NULL on error
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelModel *
lrg_voxel_model_new_from_qb (GBytes  *bytes,
                             GError **error);

/**
 * lrg_voxel_model_to_qb:
 * @self: an #LrgVoxelModel
 * @error: return location for a #GError
 *
 * Writes a right-handed, RGBA, RLE-compressed .qb file with one matrix
 * per part (frame 0, the palette's colours). Frames, pivots, parents,
 * bones and materials are not kept. Fails with
 * %LRG_VOXEL_ERROR_UNSUPPORTED when a part name is longer than 255
 * bytes.
 *
 * Returns: (transfer full) (nullable): the file's bytes, or %NULL
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GBytes *
lrg_voxel_model_to_qb (LrgVoxelModel  *self,
                       GError        **error);

G_END_DECLS
