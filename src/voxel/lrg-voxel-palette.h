/* lrg-voxel-palette.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelPalette - the 256-entry colour and material palette of voxel
 * art (as in MagicaVoxel and Qubicle exports). Entry 0 is empty space;
 * a model's voxel ids are palette indices. lrg_voxel_palette_to_registry()
 * turns it into the block registry meshers read.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-block-registry.h"

G_BEGIN_DECLS

/**
 * LRG_VOXEL_PALETTE_SIZE:
 *
 * Entries in an #LrgVoxelPalette (256; entry 0 is empty).
 *
 * Since: 0.15
 */
#define LRG_VOXEL_PALETTE_SIZE (256)

#define LRG_TYPE_VOXEL_PALETTE (lrg_voxel_palette_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelPalette, lrg_voxel_palette, LRG, VOXEL_PALETTE, GObject)

/**
 * lrg_voxel_palette_new:
 *
 * Creates a palette holding libregnum's default colours: a 6x6x6 colour
 * cube (entries 1-216), 24 greys (217-240) and 15 earth, foliage and
 * skin tones (241-255). Every entry starts diffuse.
 *
 * Returns: (transfer full): a new #LrgVoxelPalette
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelPalette *
lrg_voxel_palette_new (void);

/**
 * lrg_voxel_palette_copy:
 * @self: an #LrgVoxelPalette
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelPalette *
lrg_voxel_palette_copy (LrgVoxelPalette *self);

/**
 * lrg_voxel_palette_set_color:
 * @self: an #LrgVoxelPalette
 * @index: the entry (1..255; 0 is ignored)
 * @r: red
 * @g: green
 * @b: blue
 * @a: alpha
 *
 * Sets an entry's colour.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_palette_set_color (LrgVoxelPalette *self,
                             guint            index,
                             guint8           r,
                             guint8           g,
                             guint8           b,
                             guint8           a);

/**
 * lrg_voxel_palette_get_color:
 * @self: an #LrgVoxelPalette
 * @index: the entry (0..255)
 * @out_rgba: (array fixed-size=4) (out caller-allocates): the colour
 *
 * Gets an entry's colour (entry 0 is transparent black).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_palette_get_color (LrgVoxelPalette *self,
                             guint            index,
                             guint8          *out_rgba);

/**
 * lrg_voxel_palette_set_material:
 * @self: an #LrgVoxelPalette
 * @index: the entry (1..255)
 * @kind: the #LrgVoxelMaterialKind
 * @roughness: roughness (0..1)
 * @metallic: metalness (0..1)
 * @emission: emission strength (0..1 maps to block light 0..15; more
 *   than 1 only brightens the glow)
 *
 * Sets an entry's material.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_palette_set_material (LrgVoxelPalette      *self,
                                guint                 index,
                                LrgVoxelMaterialKind  kind,
                                gfloat                roughness,
                                gfloat                metallic,
                                gfloat                emission);

/**
 * lrg_voxel_palette_get_material:
 * @self: an #LrgVoxelPalette
 * @index: the entry (0..255)
 * @out_kind: (out) (optional): the material kind
 * @out_roughness: (out) (optional): roughness
 * @out_metallic: (out) (optional): metalness
 * @out_emission: (out) (optional): emission strength
 *
 * Gets an entry's material.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_palette_get_material (LrgVoxelPalette      *self,
                                guint                 index,
                                LrgVoxelMaterialKind *out_kind,
                                gfloat               *out_roughness,
                                gfloat               *out_metallic,
                                gfloat               *out_emission);

/**
 * lrg_voxel_palette_find_nearest:
 * @self: an #LrgVoxelPalette
 * @r: red
 * @g: green
 * @b: blue
 * @a: alpha
 *
 * The entry (1..255) closest to a colour by weighted squared distance
 * (red 2, green 4, blue 3, alpha 2); the lower index wins ties. Used to
 * quantise textures in the voxelizer.
 *
 * Returns: the nearest entry
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint8
lrg_voxel_palette_find_nearest (LrgVoxelPalette *self,
                                guint8           r,
                                guint8           g,
                                guint8           b,
                                guint8           a);

/**
 * lrg_voxel_palette_to_registry:
 * @self: an #LrgVoxelPalette
 *
 * Builds a block registry whose id N is palette entry N (named
 * "color-N"): glass entries or entries with alpha below 255 become
 * transparent, emissive entries emit light, metal entries keep their
 * metalness.
 *
 * Returns: (transfer full): a new #LrgVoxelBlockRegistry with 256 ids
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelBlockRegistry *
lrg_voxel_palette_to_registry (LrgVoxelPalette *self);

/**
 * lrg_voxel_palette_checksum:
 * @self: an #LrgVoxelPalette
 *
 * Returns: a hash of every colour and material
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint64
lrg_voxel_palette_checksum (LrgVoxelPalette *self);

G_END_DECLS
