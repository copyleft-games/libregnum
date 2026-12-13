/* lrg-voxel-source.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The LrgVoxelSource interface and its default implementations.
 */

#include "config.h"

#include "lrg-voxel-source.h"

G_DEFINE_INTERFACE (LrgVoxelSource, lrg_voxel_source, G_TYPE_OBJECT)

static void
lrg_voxel_source_default_init (LrgVoxelSourceInterface *iface)
{
}

guint16
lrg_voxel_source_get_voxel (LrgVoxelSource *self,
                            gint            x,
                            gint            y,
                            gint            z)
{
	LrgVoxelSourceInterface *iface;

	g_return_val_if_fail (LRG_IS_VOXEL_SOURCE (self), LRG_VOXEL_AIR);

	iface = LRG_VOXEL_SOURCE_GET_IFACE (self);
	g_return_val_if_fail (iface->get_voxel != NULL, LRG_VOXEL_AIR);
	return iface->get_voxel (self, x, y, z);
}

gboolean
lrg_voxel_source_get_bounds (LrgVoxelSource *self,
                             gint           *out_min,
                             gint           *out_max)
{
	LrgVoxelSourceInterface *iface;

	g_return_val_if_fail (LRG_IS_VOXEL_SOURCE (self), FALSE);
	g_return_val_if_fail (out_min != NULL && out_max != NULL, FALSE);

	iface = LRG_VOXEL_SOURCE_GET_IFACE (self);
	if (iface->get_bounds == NULL)
		return FALSE;
	return iface->get_bounds (self, out_min, out_max);
}

guint8
lrg_voxel_source_get_density (LrgVoxelSource *self,
                              gint            x,
                              gint            y,
                              gint            z)
{
	LrgVoxelSourceInterface *iface;

	g_return_val_if_fail (LRG_IS_VOXEL_SOURCE (self), 0);

	iface = LRG_VOXEL_SOURCE_GET_IFACE (self);
	if (iface->get_density != NULL)
		return iface->get_density (self, x, y, z);
	return (lrg_voxel_source_get_voxel (self, x, y, z) != LRG_VOXEL_AIR) ? 255 : 0;
}

void
lrg_voxel_source_copy_region (LrgVoxelSource *self,
                              gint            x0,
                              gint            y0,
                              gint            z0,
                              guint           size_x,
                              guint           size_y,
                              guint           size_z,
                              guint16        *out_ids)
{
	LrgVoxelSourceInterface *iface;
	guint x;
	guint y;
	guint z;
	gsize i;

	g_return_if_fail (LRG_IS_VOXEL_SOURCE (self));
	g_return_if_fail (out_ids != NULL || size_x * size_y * size_z == 0);

	iface = LRG_VOXEL_SOURCE_GET_IFACE (self);
	if (iface->copy_region != NULL)
	{
		iface->copy_region (self, x0, y0, z0, size_x, size_y, size_z, out_ids);
		return;
	}
	i = 0;
	for (z = 0; z < size_z; z++)
		for (y = 0; y < size_y; y++)
			for (x = 0; x < size_x; x++)
				out_ids[i++] = iface->get_voxel (self, x0 + (gint) x, y0 + (gint) y,
				                                 z0 + (gint) z);
}
