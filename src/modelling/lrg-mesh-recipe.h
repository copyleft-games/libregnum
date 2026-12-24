/* lrg-mesh-recipe.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshRecipe - a file that says how a mesh is made: from a shape graph, a
 * mesh or a sculpt, coloured by a procedural texture.  A level names the
 * file where it would name a model, and the game needs no code for it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

#define LRG_TYPE_MESH_RECIPE (lrg_mesh_recipe_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMeshRecipe, lrg_mesh_recipe, LRG, MESH_RECIPE, GObject)

/**
 * lrg_mesh_recipe_new:
 *
 * Creates a recipe with nothing in it.  Everything is a property.
 *
 * Returns: (transfer full): a new #LrgMeshRecipe
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshRecipe * lrg_mesh_recipe_new (void);

/**
 * lrg_mesh_recipe_new_from_data:
 * @data: YAML text: property names and values
 * @length: its length, or -1 when it ends with a 0
 * @directory: (nullable): what file names in it are relative to
 * @error: (nullable): return location for a #GError
 *
 * Reads a recipe.
 *
 * Returns: (transfer full) (nullable): the recipe, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshRecipe * lrg_mesh_recipe_new_from_data (const gchar  *data,
                                               gssize        length,
                                               const gchar  *directory,
                                               GError      **error);

/**
 * lrg_mesh_recipe_new_from_file:
 * @path: a `.mesh.yaml` file
 * @error: (nullable): return location for a #GError
 *
 * Reads a recipe.  File names in it are relative to it.
 *
 * Returns: (transfer full) (nullable): the recipe, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshRecipe * lrg_mesh_recipe_new_from_file (const gchar  *path,
                                               GError      **error);

/**
 * lrg_mesh_recipe_save_to_file:
 * @self: an #LrgMeshRecipe
 * @path: the file to write
 * @error: (nullable): return location for a #GError
 *
 * Writes the recipe.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_recipe_save_to_file (LrgMeshRecipe  *self,
                                       const gchar    *path,
                                       GError        **error);

/**
 * lrg_mesh_recipe_build:
 * @self: an #LrgMeshRecipe
 * @error: (nullable): return location for a #GError
 *
 * Makes the mesh.  Needs no window; a shape with small cells takes seconds.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_recipe_build (LrgMeshRecipe  *self,
                                     GError        **error);

/**
 * lrg_mesh_recipe_is_mesh_file:
 * @path: a file name
 *
 * Returns: %TRUE for the endings lrg_mesh_recipe_load_mesh() reads:
 *   `.mesh.yaml`, `.shape.yaml` and `.rmesh`
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_recipe_is_mesh_file (const gchar *path);

/**
 * lrg_mesh_recipe_load_mesh:
 * @path: a recipe, a shape graph, a `.rmesh` file or a saved sculpt
 * @error: (nullable): return location for a #GError
 *
 * Makes or reads the mesh of a file.  A shape graph alone gets cells of a
 * 96th of its size.
 *
 * What was made is remembered (at most 64 MiB for all files), so loading the
 * same file again is quick, until one of the files it is made from changes.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_recipe_load_mesh (const gchar  *path,
                                         GError      **error);

/**
 * lrg_mesh_recipe_forget_meshes:
 *
 * Frees the meshes lrg_mesh_recipe_load_mesh() remembers, for instance when
 * a level has been loaded and nothing will be spawned from recipes.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_recipe_forget_meshes (void);

/**
 * lrg_mesh_recipe_set_quality:
 * @quality: 0.05 .. 20; 1 for what the files say
 *
 * Makes the triangles of all shapes built from now on this much finer or
 * coarser, for the quality settings of a game or a quick look.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_mesh_recipe_set_quality (gfloat quality);

/**
 * lrg_mesh_recipe_get_quality:
 *
 * Returns: the quality set with lrg_mesh_recipe_set_quality()
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_mesh_recipe_get_quality (void);

G_END_DECLS
