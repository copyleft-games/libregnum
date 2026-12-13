/* lrg-voxel-source.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelSource - read access to voxels by integer coordinate. Worlds
 * (unbounded) and volumes (bounded models) implement it, so meshers,
 * ray casts, the voxelizer and physics work on either.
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

#define LRG_TYPE_VOXEL_SOURCE (lrg_voxel_source_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_INTERFACE (LrgVoxelSource, lrg_voxel_source, LRG, VOXEL_SOURCE, GObject)

/**
 * LrgVoxelSourceInterface:
 * @parent_iface: the parent interface
 * @get_voxel: returns the id at a cell (%LRG_VOXEL_AIR outside the data);
 *   required
 * @get_bounds: fills the half-open box [min, max) that holds every
 *   non-air voxel and returns %TRUE, or returns %FALSE for an unbounded
 *   source; optional (default: unbounded)
 * @get_density: the 0..255 density of a cell; optional (default: 255 for
 *   non-air, 0 for air)
 * @copy_region: fills a dense array (x fastest, then y, then z) with a
 *   box of ids; optional fast path (default: one @get_voxel per cell)
 *
 * The virtual methods of #LrgVoxelSource.
 *
 * Since: 0.15
 */
struct _LrgVoxelSourceInterface
{
	GTypeInterface parent_iface;

	guint16  (*get_voxel)   (LrgVoxelSource *self,
	                         gint            x,
	                         gint            y,
	                         gint            z);
	gboolean (*get_bounds)  (LrgVoxelSource *self,
	                         gint           *out_min,
	                         gint           *out_max);
	guint8   (*get_density) (LrgVoxelSource *self,
	                         gint            x,
	                         gint            y,
	                         gint            z);
	void     (*copy_region) (LrgVoxelSource *self,
	                         gint            x0,
	                         gint            y0,
	                         gint            z0,
	                         guint           size_x,
	                         guint           size_y,
	                         guint           size_z,
	                         guint16        *out_ids);

	/*< private >*/
	gpointer _reserved[8];
};

/**
 * lrg_voxel_source_get_voxel:
 * @self: an #LrgVoxelSource
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 *
 * Returns: the voxel id at the cell
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_source_get_voxel (LrgVoxelSource *self,
                            gint            x,
                            gint            y,
                            gint            z);

/**
 * lrg_voxel_source_get_bounds:
 * @self: an #LrgVoxelSource
 * @out_min: (array fixed-size=3) (out caller-allocates): inclusive minimum
 * @out_max: (array fixed-size=3) (out caller-allocates): exclusive maximum
 *
 * Returns: %TRUE when the source is bounded (and the box was written)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_source_get_bounds (LrgVoxelSource *self,
                             gint           *out_min,
                             gint           *out_max);

/**
 * lrg_voxel_source_get_density:
 * @self: an #LrgVoxelSource
 * @x: voxel X
 * @y: voxel Y
 * @z: voxel Z
 *
 * Returns: the density of the cell (0..255; %LRG_VOXEL_DENSITY_ISO and up
 *   is inside the smooth surface)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint8
lrg_voxel_source_get_density (LrgVoxelSource *self,
                              gint            x,
                              gint            y,
                              gint            z);

/**
 * lrg_voxel_source_copy_region:
 * @self: an #LrgVoxelSource
 * @x0: minimum X of the box
 * @y0: minimum Y
 * @z0: minimum Z
 * @size_x: box size along X
 * @size_y: box size along Y
 * @size_z: box size along Z
 * @out_ids: (array) (out caller-allocates): @size_x * @size_y * @size_z ids,
 *   x fastest, then y, then z
 *
 * Copies a box of voxel ids.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_source_copy_region (LrgVoxelSource *self,
                              gint            x0,
                              gint            y0,
                              gint            z0,
                              guint           size_x,
                              guint           size_y,
                              guint           size_z,
                              guint16        *out_ids);

G_END_DECLS
