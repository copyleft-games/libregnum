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

/* ==========================================================================
 * Named generator factories
 * ========================================================================== */

/**
 * LrgVoxelGeneratorFactory:
 * @registry: the block registry of the world being loaded (its blocks are
 *   already loaded from the .rvworld's `blocks:`)
 * @recipe: (nullable) (type filename): the resolved path of the
 *   .rvworld's `recipe:`, or %NULL when it has none
 * @seed: the .rvworld's `seed:` (0 when it has none)
 * @base_dir: (type filename): the directory of the .rvworld (what its
 *   relative paths resolve against)
 * @user_data: (closure): the data given to
 *   lrg_voxel_generator_register_factory()
 * @error: return location for a #GError
 *
 * Builds a world generator for a .rvworld that names this factory with
 * `generator: NAME`. The factory applies @seed itself
 * (lrg_voxel_generator_set_seed() or its own seeding); the loader does
 * not touch the returned generator's seed. It may run on any thread, so
 * it must not use thread-bound state without its own locking.
 *
 * Returns: (transfer full) (nullable): a new generator, or %NULL with
 *   @error set
 *
 * Since: 0.24
 */
typedef LrgVoxelGenerator *(*LrgVoxelGeneratorFactory) (LrgVoxelBlockRegistry  *registry,
                                                        const gchar            *recipe,
                                                        guint32                 seed,
                                                        const gchar            *base_dir,
                                                        gpointer                user_data,
                                                        GError                **error);

/**
 * lrg_voxel_generator_register_factory:
 * @name: the factory's name, as written after `generator:` in a .rvworld
 * @factory: (scope notified) (closure user_data) (destroy destroy): the
 *   factory
 * @user_data: data passed to @factory
 * @destroy: (nullable): frees @user_data when the factory is replaced or
 *   unregistered and no call to it is running
 *
 * Registers a named generator factory in the process-wide registry, so
 * .rvworld files with `generator: NAME` can be loaded. Registering a name
 * again replaces the earlier factory. A game module calls this from its
 * init (and its editor hook for `lrgeditor --module`). Thread safe.
 *
 * Since: 0.24
 */
LRG_AVAILABLE_IN_ALL
void
lrg_voxel_generator_register_factory (const gchar              *name,
                                      LrgVoxelGeneratorFactory  factory,
                                      gpointer                  user_data,
                                      GDestroyNotify            destroy);

/**
 * lrg_voxel_generator_unregister_factory:
 * @name: a factory name
 *
 * Removes a named generator factory (a module being unloaded calls this).
 * Its destroy notify runs once no call to it is in progress. Thread safe.
 *
 * Returns: %TRUE when a factory of that name was registered
 *
 * Since: 0.24
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_voxel_generator_unregister_factory (const gchar *name);

/**
 * lrg_voxel_generator_new_from_factory:
 * @name: a registered factory name
 * @registry: the world's block registry
 * @recipe: (nullable) (type filename): a recipe path for the factory
 * @seed: the seed for the factory
 * @base_dir: (type filename): the directory relative paths resolve against
 * @error: return location for a #GError
 *
 * Builds a generator with the factory registered under @name. An unknown
 * name fails with %LRG_VOXEL_ERROR_UNSUPPORTED (the module defining it
 * may not be loaded); a factory that returns %NULL without an error fails
 * with %LRG_VOXEL_ERROR_FAILED. Thread safe.
 *
 * Returns: (transfer full) (nullable): the generator, or %NULL with
 *   @error set
 *
 * Since: 0.24
 */
LRG_AVAILABLE_IN_ALL
LrgVoxelGenerator *
lrg_voxel_generator_new_from_factory (const gchar            *name,
                                      LrgVoxelBlockRegistry  *registry,
                                      const gchar            *recipe,
                                      guint32                 seed,
                                      const gchar            *base_dir,
                                      GError                **error);

G_END_DECLS
