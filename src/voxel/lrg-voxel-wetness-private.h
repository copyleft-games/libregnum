/* lrg-voxel-wetness-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the voxel renderer reads from an #LrgVoxelWetness.  Internal; not
 * installed, not scanned.
 */

#pragma once

#include "lrg-voxel-wetness.h"

G_BEGIN_DECLS

typedef struct
{
	guint  texture;      /* lrgVoxMap */
	guint  on;           /* LRG_VOXEL_SURFACE_* bits */
	gfloat wetness;
	gfloat puddles;
	gfloat rain;
	gfloat side;         /* lrgVoxSize */
	gfloat reach;
	gfloat seconds;
	gfloat zenith[3];    /* linear */
	gfloat horizon[3];
} LrgVoxelWetnessView;

/* Brings the texture up to date and fills @out.  FALSE when the world is
 * dry.  Needs a window; the texture unit in use is 0 afterwards. */
G_GNUC_INTERNAL
gboolean
_lrg_voxel_wetness_get_view (LrgVoxelWetness     *self,
                             LrgVoxelWetnessView *out);

/* Drops the texture (it comes back with the next view). */
G_GNUC_INTERNAL
void
_lrg_voxel_wetness_release_gpu (LrgVoxelWetness *self);

G_END_DECLS
