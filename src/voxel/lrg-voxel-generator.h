/* lrg-voxel-generator.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVoxelGenerator - the base class of world generators: fill one chunk
 * from its coordinate and a seed. Generators are pure functions of
 * (seed, chunk coordinate) and safe to call from several threads at
 * once, so streaming can generate on workers in any order and always get
 * the same world.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-voxel-types.h"
#include "lrg-voxel-chunk.h"

G_BEGIN_DECLS

#define LRG_TYPE_VOXEL_GENERATOR (lrg_voxel_generator_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_DERIVABLE_TYPE (LrgVoxelGenerator, lrg_voxel_generator, LRG, VOXEL_GENERATOR, GObject)

/**
 * LrgVoxelGeneratorClass:
 * @parent_class: the parent class
 * @generate_chunk: fill @chunk (all air on entry) for chunk (@cx, @cy, @cz);
 *   must depend only on the generator's settings, its seed and the
 *   coordinate, and must be thread safe
 *
 * The class structure of #LrgVoxelGenerator.
 *
 * Since: 0.15
 */
struct _LrgVoxelGeneratorClass
{
	GObjectClass parent_class;

	void (*generate_chunk) (LrgVoxelGenerator *self,
	                        gint               cx,
	                        gint               cy,
	                        gint               cz,
	                        LrgVoxelChunk     *chunk);

	/*< private >*/
	gpointer _reserved[8];
};

/**
 * lrg_voxel_generator_get_seed:
 * @self: an #LrgVoxelGenerator
 *
 * Returns: the seed (the #LrgVoxelGenerator:seed property)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint32
lrg_voxel_generator_get_seed (LrgVoxelGenerator *self);

/**
 * lrg_voxel_generator_set_seed:
 * @self: an #LrgVoxelGenerator
 * @seed: the seed
 *
 * Sets the seed. Change it only while nothing generates.
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_generator_set_seed (LrgVoxelGenerator *self,
                              guint32            seed);

/**
 * lrg_voxel_generator_generate:
 * @self: an #LrgVoxelGenerator
 * @cx: chunk X
 * @cy: chunk Y
 * @cz: chunk Z
 *
 * Generates one chunk. Thread safe; the same coordinate always gives the
 * same content (lrg_voxel_chunk_checksum()).
 *
 * Returns: (transfer full): the new chunk (all air when the class has no
 *   generate_chunk)
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelChunk *
lrg_voxel_generator_generate (LrgVoxelGenerator *self,
                              gint               cx,
                              gint               cy,
                              gint               cz);

/**
 * lrg_voxel_hash3:
 * @x: X
 * @y: Y
 * @z: Z
 * @seed: a seed
 *
 * A well-mixed 32-bit hash of an integer cell and a seed, the source of
 * every per-cell random decision generators make (ores, decoration
 * placement). Identical on every platform.
 *
 * Returns: the hash
 *
 * Since: 0.15
 */
LRG_AVAILABLE_IN_ALL
guint32
lrg_voxel_hash3 (gint    x,
                 gint    y,
                 gint    z,
                 guint32 seed);

G_END_DECLS
