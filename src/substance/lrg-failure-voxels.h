/* lrg-failure-voxels.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFailureVoxels: what bullets do to worlds of blocks, by what the blocks are made of.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-failure.h"
#include "../destruction/lrg-voxel-destructible.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

#define LRG_TYPE_FAILURE_VOXELS (lrg_failure_voxels_get_type ())

/**
 * LrgFailureVoxels:
 *
 * Hits on blocks.  Blocks of one kind behind each other are one layer; what a hit breaks
 * out of a layer is damage to the blocks it was in, by the share of each that is gone.
 * Blocks of a few centimetres get a crater, one of a metre bears hundreds of bullets, and
 * nothing of it is lost between them.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFailureVoxels, lrg_failure_voxels, LRG, FAILURE_VOXELS, GObject)

/**
 * lrg_failure_voxels_new:
 * @blocks: the blocks that can be destroyed
 *
 * Returns: (transfer full): hits on them; no block is made of anything yet
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgFailureVoxels * lrg_failure_voxels_new (LrgVoxelDestructible *blocks);

/**
 * lrg_failure_voxels_set_block:
 * @self: an #LrgFailureVoxels
 * @block: a block id, not 0
 * @made_of: (nullable): the name of a material of the library; %NULL for none
 * @error: (nullable): return location for a #GError
 *
 * What a kind of block is made of.  One of nothing stops everything and is not harmed.
 *
 * Returns: %FALSE when there is no such material
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_voxels_set_block (LrgFailureVoxels  *self,
                                       guint16            block,
                                       const gchar       *made_of,
                                       GError           **error);

/**
 * lrg_failure_voxels_join:
 * @self: an #LrgFailureVoxels
 * @world: (nullable): the level whose bullets (`air-gun3d`) shall ask it; %NULL for none
 *
 * What is switched on in the level counts: #LrgFailureSettings.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_failure_voxels_join (LrgFailureVoxels *self,
                              LrgWorld3D       *world);

/**
 * lrg_failure_voxels_strike:
 * @self: an #LrgFailureVoxels
 * @load: a projectile or a blow
 * @settings: (nullable): factors and constants; with %LRG_FAILURE_PART_SCARS off nothing
 *   is broken.  %NULL breaks things by the real constants
 * @point: (array fixed-size=3): where it is, in the world, before or on the first block
 * @direction: (array fixed-size=3): where it goes
 * @mark: (out caller-allocates) (optional): what became of it: energies of all layers
 *   together, what is left of the projectile
 * @way_out: (out caller-allocates) (optional) (array fixed-size=3): where it came out
 *
 * Goes through all that is in the way within 10 m of @point, until it is stopped.
 *
 * Returns: whether it met anything
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_failure_voxels_strike (LrgFailureVoxels   *self,
                                    const LrgLoad      *load,
                                    LrgFailureSettings *settings,
                                    const gdouble      *point,
                                    const gdouble      *direction,
                                    LrgFailureMark     *mark,
                                    gdouble            *way_out);

G_END_DECLS
