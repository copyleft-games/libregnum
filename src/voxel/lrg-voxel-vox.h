/* lrg-voxel-vox.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * MagicaVoxel .vox reading and writing for #LrgVoxelModel.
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
 * LRG_VOXEL_VOX_MAX_EDGE:
 *
 * The largest model edge a .vox file holds (256).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_VOX_MAX_EDGE (256)

/**
 * lrg_voxel_model_new_from_vox:
 * @bytes: the contents of a MagicaVoxel .vox file (version 150 or 200)
 * @error: return location for a #GError
 *
 * Reads a .vox file. Every shape node (nSHP) placed by the scene graph
 * becomes a part named after its transform node's "_name" (or
 * "shape-N"); a shape with several models becomes a part with that many
 * flipbook frames (ordered by their "_f"). Transforms (nTRN "_t" and
 * "_r", the first transform frame) are composed through groups and the
 * voxels are placed in model space, converting MagicaVoxel's Z-up to
 * libregnum's Y-up ((x, y, z) becomes (x, z, -y - 1)). A file without a
 * scene graph gives one part per model at the origin. Hidden nodes are
 * skipped. RGBA sets the palette (MagicaVoxel's colour i is index i + 1)
 * and MATL the materials (_diffuse, _metal, _glass, _emit with _rough,
 * _metal, _emit). The attributes "_lrg_bone", "_lrg_parent" and
 * "_lrg_pivot" that lrg_voxel_model_to_vox() writes restore bones, the
 * part hierarchy and pivots. Unknown chunks are skipped; every length
 * and index is checked, so bad input fails with %LRG_VOXEL_ERROR_CORRUPT
 * and never reads out of bounds.
 *
 * Returns: (transfer full) (nullable): the model, or %NULL on error
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelModel *
lrg_voxel_model_new_from_vox (GBytes  *bytes,
                              GError **error);

/**
 * lrg_voxel_model_to_vox:
 * @self: an #LrgVoxelModel
 * @error: return location for a #GError
 *
 * Writes a version 200 .vox file: one model per part frame, a scene
 * graph (a root transform, a group, then a named transform and a shape
 * per part, frames as "_f" models), RGBA and MATL for the palette.
 * Bones, parents and pivots are written as "_lrg_*" node attributes, so
 * lrg_voxel_model_new_from_vox() restores them; bone layers are not
 * kept. Fails with %LRG_VOXEL_ERROR_UNSUPPORTED when a part edge exceeds
 * %LRG_VOXEL_VOX_MAX_EDGE or a voxel id exceeds 255.
 *
 * Returns: (transfer full) (nullable): the file's bytes, or %NULL
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GBytes *
lrg_voxel_model_to_vox (LrgVoxelModel  *self,
                        GError        **error);

G_END_DECLS
