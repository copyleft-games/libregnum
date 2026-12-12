/* lrg-voxel-noise-generator.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelNoiseGenerator - the stock world generator: fBm terrain with
 * mountains, temperature/moisture biomes (blocky or smooth), spaghetti
 * caves, seas, ore veins, trees and stamped props that cross chunk
 * borders deterministically. Configured in code or from a YAML recipe
 * (.rvgen).
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-generator.h"
#include "lrg-voxel-block-registry.h"
#include "lrg-voxel-volume.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_NOISE_GENERATOR (lrg_voxel_noise_generator_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVoxelNoiseGenerator, lrg_voxel_noise_generator, LRG, VOXEL_NOISE_GENERATOR,
                      LrgVoxelGenerator)

/**
 * lrg_voxel_noise_generator_new:
 * @registry: the block registry block names resolve through (referenced)
 * @seed: the world seed
 *
 * Creates a generator with default terrain (base 24, amplitude 10, scale
 * 0.012, 5 octaves), no mountains, no sea, no caves, no ores, and one
 * biome built from the registry's "grass", "dirt" and "stone" blocks
 * (missing names fall back to id 1).
 *
 * Returns: (transfer full): a new #LrgVoxelNoiseGenerator
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelNoiseGenerator *
lrg_voxel_noise_generator_new (LrgVoxelBlockRegistry *registry,
                               guint32                seed);

/**
 * lrg_voxel_noise_generator_new_from_file:
 * @registry: the block registry
 * @path: a recipe (.rvgen YAML; format in docs/modules/voxel/generator.org)
 * @error: return location for a #GError
 *
 * Returns: (transfer full) (nullable): the generator, or %NULL
 *   (%LRG_VOXEL_ERROR_PARSE, %LRG_VOXEL_ERROR_IO)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelNoiseGenerator *
lrg_voxel_noise_generator_new_from_file (LrgVoxelBlockRegistry  *registry,
                                         const gchar            *path,
                                         GError                **error);

/**
 * lrg_voxel_noise_generator_load_from_data:
 * @self: an #LrgVoxelNoiseGenerator
 * @data: a recipe document
 * @length: its length, or -1 when NUL-terminated
 * @error: return location for a #GError
 *
 * Replaces the settings with a recipe's. Every key is validated and
 * every block name must exist in the registry; on failure
 * (%LRG_VOXEL_ERROR_PARSE) nothing changes.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_noise_generator_load_from_data (LrgVoxelNoiseGenerator  *self,
                                          const gchar             *data,
                                          gssize                   length,
                                          GError                 **error);

/**
 * lrg_voxel_noise_generator_set_terrain:
 * @self: an #LrgVoxelNoiseGenerator
 * @base: mean surface height (voxels)
 * @amplitude: hill height (voxels)
 * @scale: noise frequency (per voxel)
 * @octaves: fBm octaves (1..12)
 *
 * Sets the rolling terrain.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_noise_generator_set_terrain (LrgVoxelNoiseGenerator *self,
                                       gfloat                  base,
                                       gfloat                  amplitude,
                                       gfloat                  scale,
                                       guint                   octaves);

/**
 * lrg_voxel_noise_generator_set_mountains:
 * @self: an #LrgVoxelNoiseGenerator
 * @amplitude: the most extra height of mountain ranges (0 = none)
 * @scale: frequency of the mountain mask
 *
 * Adds mountain ranges where a low-frequency mask is positive; the mask
 * is eased with a smoothstep, so no mountain is taller than @amplitude
 * above the terrain (the bound worlds size their chunk rows by).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_noise_generator_set_mountains (LrgVoxelNoiseGenerator *self,
                                         gfloat                  amplitude,
                                         gfloat                  scale);

/**
 * lrg_voxel_noise_generator_set_sea:
 * @self: an #LrgVoxelNoiseGenerator
 * @level: the highest water voxel Y
 * @water: the water block id, or %LRG_VOXEL_AIR for no sea
 *
 * Fills every column below @level above its surface with water.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_noise_generator_set_sea (LrgVoxelNoiseGenerator *self,
                                   gint                    level,
                                   guint16                 water);

/**
 * lrg_voxel_noise_generator_set_caves:
 * @self: an #LrgVoxelNoiseGenerator
 * @enabled: whether caves are carved
 * @scale: tunnel noise frequency
 * @threshold: tunnel width in noise units (larger = wider)
 * @min_depth: voxels of rock kept above every tunnel
 *
 * Spaghetti caves: tunnels where two 3D noise fields are both near zero.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_noise_generator_set_caves (LrgVoxelNoiseGenerator *self,
                                     gboolean                enabled,
                                     gfloat                  scale,
                                     gfloat                  threshold,
                                     guint                   min_depth);

/**
 * lrg_voxel_noise_generator_set_biome_scale:
 * @self: an #LrgVoxelNoiseGenerator
 * @scale: temperature and moisture noise frequency
 *
 * Sets how large biomes are.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_noise_generator_set_biome_scale (LrgVoxelNoiseGenerator *self,
                                           gfloat                  scale);

/**
 * lrg_voxel_noise_generator_clear_biomes:
 * @self: an #LrgVoxelNoiseGenerator
 *
 * Removes every biome (generation then uses the default biome).
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_noise_generator_clear_biomes (LrgVoxelNoiseGenerator *self);

/**
 * lrg_voxel_noise_generator_add_biome:
 * @self: an #LrgVoxelNoiseGenerator
 * @name: a name
 * @temperature_min: lowest temperature (0..1)
 * @temperature_max: highest temperature
 * @moisture_min: lowest moisture (0..1)
 * @moisture_max: highest moisture
 * @surface: the top block
 * @filler: the blocks under it
 * @filler_depth: how many filler blocks
 * @stone: the block below the filler
 *
 * Adds a biome; the first whose ranges contain a column's temperature
 * and moisture wins (the first biome when none does). A biome whose
 * surface block is smooth (lrg_voxel_block_registry_set_smooth()) is
 * written with a density field, so its terrain meshes as rolling smooth
 * hills.
 *
 * Returns: the biome's index
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_noise_generator_add_biome (LrgVoxelNoiseGenerator *self,
                                     const gchar            *name,
                                     gfloat                  temperature_min,
                                     gfloat                  temperature_max,
                                     gfloat                  moisture_min,
                                     gfloat                  moisture_max,
                                     guint16                 surface,
                                     guint16                 filler,
                                     guint                   filler_depth,
                                     guint16                 stone);

/**
 * lrg_voxel_noise_generator_set_biome_trees:
 * @self: an #LrgVoxelNoiseGenerator
 * @biome: a biome index
 * @density: probability (0..1) of a tree in each 6 x 6 cell
 * @log: trunk block
 * @leaves: canopy block
 *
 * Grows trees in a biome.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_noise_generator_set_biome_trees (LrgVoxelNoiseGenerator *self,
                                           guint                   biome,
                                           gfloat                  density,
                                           guint16                 log,
                                           guint16                 leaves);

/**
 * lrg_voxel_noise_generator_get_biome_count:
 * @self: an #LrgVoxelNoiseGenerator
 *
 * Returns: the number of biomes
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_noise_generator_get_biome_count (LrgVoxelNoiseGenerator *self);

/**
 * lrg_voxel_noise_generator_get_biome_name:
 * @self: an #LrgVoxelNoiseGenerator
 * @biome: a biome index
 *
 * Returns: (nullable): the biome's name
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_voxel_noise_generator_get_biome_name (LrgVoxelNoiseGenerator *self,
                                          guint                   biome);

/**
 * lrg_voxel_noise_generator_add_ore:
 * @self: an #LrgVoxelNoiseGenerator
 * @block: the ore block
 * @chance: probability (0..1) that a stone voxel in range becomes ore
 * @min_y: lowest Y
 * @max_y: highest Y
 *
 * Scatters an ore through the stone.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_noise_generator_add_ore (LrgVoxelNoiseGenerator *self,
                                   guint16                 block,
                                   gfloat                  chance,
                                   gint                    min_y,
                                   gint                    max_y);

/**
 * lrg_voxel_noise_generator_add_stamp:
 * @self: an #LrgVoxelNoiseGenerator
 * @volume: the stamp (referenced; its air is transparent)
 * @chance: probability (0..1) per 16 x 16 cell
 * @anchor_x: the stamp X that sits over the chosen column
 * @anchor_z: the stamp Z that sits over the chosen column
 * @sink: how many voxels the stamp's bottom sinks into the ground
 *
 * Places a prop (rock, ruin, statue, any #LrgVoxelVolume) on the surface
 * above the sea. Stamps only fill air, so they never cut terrain.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_noise_generator_add_stamp (LrgVoxelNoiseGenerator *self,
                                     LrgVoxelVolume         *volume,
                                     gfloat                  chance,
                                     gint                    anchor_x,
                                     gint                    anchor_z,
                                     gint                    sink);

/**
 * lrg_voxel_noise_generator_height_at:
 * @self: an #LrgVoxelNoiseGenerator
 * @x: world X (voxels)
 * @z: world Z
 *
 * The continuous terrain height before caves (a voxel at y is ground
 * when y <= floor (height)).
 *
 * Returns: the height
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
gfloat
lrg_voxel_noise_generator_height_at (LrgVoxelNoiseGenerator *self,
                                     gfloat                  x,
                                     gfloat                  z);

/**
 * lrg_voxel_noise_generator_biome_at:
 * @self: an #LrgVoxelNoiseGenerator
 * @x: world X
 * @z: world Z
 *
 * Returns: the index of the column's biome
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_voxel_noise_generator_biome_at (LrgVoxelNoiseGenerator *self,
                                    gint                    x,
                                    gint                    z);

G_END_DECLS
