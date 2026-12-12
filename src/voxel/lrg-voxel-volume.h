/* lrg-voxel-volume.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelVolume - a finite, dense box of voxel ids (model parts,
 * debris, clipboard selections, generator stamps) with an optional
 * density channel. Implements #LrgVoxelSource.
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

/**
 * LRG_VOXEL_VOLUME_MAX_EDGE:
 *
 * The largest edge length of an #LrgVoxelVolume in voxels.
 *
 * Since: 0.15
 */
#define LRG_VOXEL_VOLUME_MAX_EDGE (2048)

/**
 * LRG_VOXEL_VOLUME_MAX_CELLS:
 *
 * The largest number of cells of an #LrgVoxelVolume (2^27).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_VOLUME_MAX_CELLS (134217728)

#define LRG_TYPE_VOXEL_VOLUME (lrg_voxel_volume_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelVolume, lrg_voxel_volume, LRG, VOXEL_VOLUME, GObject)

/**
 * lrg_voxel_volume_new:
 * @size_x: edge length along X (1..%LRG_VOXEL_VOLUME_MAX_EDGE)
 * @size_y: edge length along Y
 * @size_z: edge length along Z
 *
 * Creates a volume full of %LRG_VOXEL_AIR. Its cells span
 * [0, size) on every axis.
 *
 * Returns: (transfer full) (nullable): a new #LrgVoxelVolume, or %NULL
 *   when a size is 0, too large, or the cell count exceeds
 *   %LRG_VOXEL_VOLUME_MAX_CELLS
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelVolume *
lrg_voxel_volume_new (guint size_x,
                      guint size_y,
                      guint size_z);

/**
 * lrg_voxel_volume_copy:
 * @self: an #LrgVoxelVolume
 *
 * Returns: (transfer full): a deep copy (ids, density, name)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelVolume *
lrg_voxel_volume_copy (LrgVoxelVolume *self);

/**
 * lrg_voxel_volume_get_size:
 * @self: an #LrgVoxelVolume
 * @out_x: (out) (optional): size along X
 * @out_y: (out) (optional): size along Y
 * @out_z: (out) (optional): size along Z
 *
 * Gets the dimensions.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_volume_get_size (LrgVoxelVolume *self,
                           guint          *out_x,
                           guint          *out_y,
                           guint          *out_z);

/**
 * lrg_voxel_volume_get_name:
 * @self: an #LrgVoxelVolume
 *
 * Returns: (nullable): the volume's name (model part names, .vox shape
 *   names)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_voxel_volume_get_name (LrgVoxelVolume *self);

/**
 * lrg_voxel_volume_set_name:
 * @self: an #LrgVoxelVolume
 * @name: (nullable): the new name
 *
 * Sets the name.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_volume_set_name (LrgVoxelVolume *self,
                           const gchar    *name);

/**
 * lrg_voxel_volume_contains:
 * @self: an #LrgVoxelVolume
 * @x: X
 * @y: Y
 * @z: Z
 *
 * Returns: %TRUE when the cell lies inside the volume
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_volume_contains (LrgVoxelVolume *self,
                           gint            x,
                           gint            y,
                           gint            z);

/**
 * lrg_voxel_volume_get:
 * @self: an #LrgVoxelVolume
 * @x: X
 * @y: Y
 * @z: Z
 *
 * Returns: the id at the cell, %LRG_VOXEL_AIR outside the volume
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_volume_get (LrgVoxelVolume *self,
                      gint            x,
                      gint            y,
                      gint            z);

/**
 * lrg_voxel_volume_set:
 * @self: an #LrgVoxelVolume
 * @x: X
 * @y: Y
 * @z: Z
 * @id: the new id
 *
 * Writes a voxel; cells outside the volume are ignored.
 *
 * Returns: the previous id (%LRG_VOXEL_AIR outside)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16
lrg_voxel_volume_set (LrgVoxelVolume *self,
                      gint            x,
                      gint            y,
                      gint            z,
                      guint16         id);

/**
 * lrg_voxel_volume_fill:
 * @self: an #LrgVoxelVolume
 * @id: the id
 *
 * Sets every cell to @id.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_volume_fill (LrgVoxelVolume *self,
                       guint16         id);

/**
 * lrg_voxel_volume_fill_box:
 * @self: an #LrgVoxelVolume
 * @x0: minimum X (inclusive)
 * @y0: minimum Y
 * @z0: minimum Z
 * @x1: maximum X (inclusive)
 * @y1: maximum Y
 * @z1: maximum Z
 * @id: the id
 *
 * Fills a box (corners in any order), clipped to the volume.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_volume_fill_box (LrgVoxelVolume *self,
                           gint            x0,
                           gint            y0,
                           gint            z0,
                           gint            x1,
                           gint            y1,
                           gint            z1,
                           guint16         id);

/**
 * lrg_voxel_volume_get_data:
 * @self: an #LrgVoxelVolume
 * @out_len: (out) (optional): the number of cells
 *
 * The dense ids, x fastest, then y, then z. Writers may change them in
 * place.
 *
 * Returns: (array length=out_len) (transfer none): the ids
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint16 *
lrg_voxel_volume_get_data (LrgVoxelVolume *self,
                           gsize          *out_len);

/**
 * lrg_voxel_volume_count_non_air:
 * @self: an #LrgVoxelVolume
 *
 * Returns: how many cells are not %LRG_VOXEL_AIR
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gsize
lrg_voxel_volume_count_non_air (LrgVoxelVolume *self);

/**
 * lrg_voxel_volume_get_content_bounds:
 * @self: an #LrgVoxelVolume
 * @out_min: (array fixed-size=3) (out caller-allocates): inclusive minimum
 * @out_max: (array fixed-size=3) (out caller-allocates): exclusive maximum
 *
 * The tight box around the non-air cells.
 *
 * Returns: %FALSE when the volume is empty
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_volume_get_content_bounds (LrgVoxelVolume *self,
                                     gint           *out_min,
                                     gint           *out_max);

/**
 * lrg_voxel_volume_crop:
 * @self: an #LrgVoxelVolume
 * @x0: minimum X (inclusive)
 * @y0: minimum Y
 * @z0: minimum Z
 * @size_x: size along X
 * @size_y: size along Y
 * @size_z: size along Z
 *
 * Copies a box into a new volume; cells outside @self read as air.
 *
 * Returns: (transfer full) (nullable): the new volume, %NULL when the
 *   size is invalid
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelVolume *
lrg_voxel_volume_crop (LrgVoxelVolume *self,
                       gint            x0,
                       gint            y0,
                       gint            z0,
                       guint           size_x,
                       guint           size_y,
                       guint           size_z);

/**
 * lrg_voxel_volume_trim:
 * @self: an #LrgVoxelVolume
 * @out_offset: (array fixed-size=3) (out caller-allocates) (optional):
 *   where the trimmed volume's origin was in @self
 *
 * Crops to the content bounds.
 *
 * Returns: (transfer full) (nullable): the trimmed volume, %NULL when
 *   @self is empty
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelVolume *
lrg_voxel_volume_trim (LrgVoxelVolume *self,
                       gint           *out_offset);

/**
 * lrg_voxel_volume_rotate:
 * @self: an #LrgVoxelVolume
 * @axis: 0 (X), 1 (Y) or 2 (Z)
 * @quarter_turns: how many +90 degree turns (right-handed; any integer)
 *
 * Rotates the volume about an axis by quarter turns. The result fills
 * [0, size) again: a +90 degree turn about Y sends +X to -Z.
 *
 * Returns: (transfer full) (nullable): the rotated volume, %NULL for an
 *   invalid axis
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelVolume *
lrg_voxel_volume_rotate (LrgVoxelVolume *self,
                         guint           axis,
                         gint            quarter_turns);

/**
 * lrg_voxel_volume_mirror:
 * @self: an #LrgVoxelVolume
 * @axis: 0 (X), 1 (Y) or 2 (Z)
 *
 * Mirrors the volume in place along an axis.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_volume_mirror (LrgVoxelVolume *self,
                         guint           axis);

/**
 * lrg_voxel_volume_paste:
 * @self: the destination #LrgVoxelVolume
 * @src: the source #LrgVoxelVolume
 * @dx: where @src's origin lands along X
 * @dy: along Y
 * @dz: along Z
 * @skip_air: when %TRUE, air in @src leaves @self unchanged
 *
 * Copies @src into @self at an offset, clipped to @self.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_volume_paste (LrgVoxelVolume *self,
                        LrgVoxelVolume *src,
                        gint            dx,
                        gint            dy,
                        gint            dz,
                        gboolean        skip_air);

/**
 * lrg_voxel_volume_has_density:
 * @self: an #LrgVoxelVolume
 *
 * Returns: %TRUE when the volume stores a density channel
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_volume_has_density (LrgVoxelVolume *self);

/**
 * lrg_voxel_volume_get_density:
 * @self: an #LrgVoxelVolume
 * @x: X
 * @y: Y
 * @z: Z
 *
 * Returns: the density (from the channel, else 255 for non-air and 0 for
 *   air; 0 outside)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint8
lrg_voxel_volume_get_density (LrgVoxelVolume *self,
                              gint            x,
                              gint            y,
                              gint            z);

/**
 * lrg_voxel_volume_set_density:
 * @self: an #LrgVoxelVolume
 * @x: X
 * @y: Y
 * @z: Z
 * @density: the density
 *
 * Writes a density, allocating the channel from the ids on first use.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_volume_set_density (LrgVoxelVolume *self,
                              gint            x,
                              gint            y,
                              gint            z,
                              guint8          density);

/**
 * lrg_voxel_volume_checksum:
 * @self: an #LrgVoxelVolume
 *
 * Returns: a 64-bit FNV-1a hash of the size, ids and density
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_volume_checksum (LrgVoxelVolume *self);

/**
 * lrg_voxel_volume_equal:
 * @a: an #LrgVoxelVolume
 * @b: an #LrgVoxelVolume
 *
 * Returns: %TRUE when size, ids and density match (names are ignored)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_volume_equal (LrgVoxelVolume *a,
                        LrgVoxelVolume *b);

/**
 * lrg_voxel_volume_to_bytes:
 * @self: an #LrgVoxelVolume
 *
 * Serializes the volume run-length encoded (format in
 * docs/modules/voxel/models.org): magic `LVVL`, version, size, name,
 * runs of (id, length), then the density channel when present.
 *
 * Returns: (transfer full): the bytes
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
GBytes *
lrg_voxel_volume_to_bytes (LrgVoxelVolume *self);

/**
 * lrg_voxel_volume_new_from_bytes:
 * @bytes: bytes from lrg_voxel_volume_to_bytes()
 * @error: return location for a #GError
 *
 * Restores a volume; every length and run is validated
 * (%LRG_VOXEL_ERROR_CORRUPT, %LRG_VOXEL_ERROR_VERSION).
 *
 * Returns: (transfer full) (nullable): the volume, or %NULL
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelVolume *
lrg_voxel_volume_new_from_bytes (GBytes  *bytes,
                                 GError **error);

/**
 * lrg_voxel_volume_new_from_bytes_partial:
 * @data: (array length=size): serialized volume bytes
 * @size: bytes available
 * @out_used: (out): bytes the volume used
 * @error: return location for a #GError
 *
 * Like lrg_voxel_volume_new_from_bytes() for a volume that is followed
 * by other data (model files store several in a row).
 *
 * Returns: (transfer full) (nullable): the volume, or %NULL
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelVolume *
lrg_voxel_volume_new_from_bytes_partial (const guint8  *data,
                                         gsize          size,
                                         gsize         *out_used,
                                         GError       **error);

G_END_DECLS
