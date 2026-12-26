/* lrg-failure-voxels-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-failure-voxels.h"

G_BEGIN_DECLS

/* the blocks that joined @world, when one of them is at @point; (transfer none) (nullable) */
G_GNUC_INTERNAL
LrgFailureVoxels * _lrg_failure_voxels_at (LrgWorld3D   *world,
                                           const gfloat *point,
                                           const gfloat *direction);
/* what the block there is made of; (transfer full) (nullable) */
G_GNUC_INTERNAL
LrgSubstance     * _lrg_failure_voxels_find_made (LrgFailureVoxels *self,
                                                  const gfloat     *point,
                                                  const gfloat     *direction);

G_END_DECLS
