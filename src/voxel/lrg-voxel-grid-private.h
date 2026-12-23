/* lrg-voxel-grid-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the renderer keeps on a grid: its GPU meshes and the serial they
 * were made from (lrg_voxel_renderer_draw_grid()).
 */

#pragma once

#include "lrg-voxel-grid.h"

G_BEGIN_DECLS

typedef struct
{
	gboolean   valid;        /* the meshes below match @serial */
	guint      serial;       /* lrg_voxel_grid_get_serial() when meshed */
	GPtrArray *opaque;       /* (element-type GrlMesh) (owned) (nullable) */
	GPtrArray *transparent;  /* (element-type GrlMesh) (owned) (nullable) */
} LrgVoxelGridGpu;

/* lrg_voxel_grid_peek_gpu:
 * The grid's GPU cache, owned by the grid (freed with it); main thread. */
LrgVoxelGridGpu *
lrg_voxel_grid_peek_gpu (LrgVoxelGrid *self);

G_END_DECLS
