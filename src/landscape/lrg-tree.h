/* lrg-tree.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTree - grows trees, bushes and hedges: trunk, limbs, boughs and twigs
 * with leaves, several individuals of a species, in three levels of detail
 * that share one picture.  The far form is an impostor, which the landscape
 * component draws from these.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

/**
 * LrgTreeSpecies:
 * @LRG_TREE_SPECIES_OAK: broad crown on strong, crooked limbs, lobed leaves
 * @LRG_TREE_SPECIES_BIRCH: slender, white bark, hanging twigs, small leaves
 * @LRG_TREE_SPECIES_SPRUCE: a cone of whorls with needles
 * @LRG_TREE_SPECIES_POPLAR: a narrow column of steep limbs
 * @LRG_TREE_SPECIES_HAWTHORN: a bush of many stems
 * @LRG_TREE_SPECIES_HEDGE: a clipped piece of hedge, 3 m long, for rows
 *
 * What an #LrgTree looks like when nothing else is said.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_TREE_SPECIES_OAK,
	LRG_TREE_SPECIES_BIRCH,
	LRG_TREE_SPECIES_SPRUCE,
	LRG_TREE_SPECIES_POPLAR,
	LRG_TREE_SPECIES_HAWTHORN,
	LRG_TREE_SPECIES_HEDGE
} LrgTreeSpecies;

LRG_AVAILABLE_IN_ALL
GType lrg_tree_species_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TREE_SPECIES (lrg_tree_species_get_type ())

#define LRG_TYPE_TREE (lrg_tree_get_type ())

/**
 * LRG_TREE_N_DETAILS:
 *
 * The levels of detail lrg_tree_build() makes: 0 for a tree one stands
 * under, 1 from some 25 m on, 2 from some 60 m on and for shadows.
 *
 * Since: 0.34
 */
#define LRG_TREE_N_DETAILS (3)

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTree, lrg_tree, LRG, TREE, GObject)

/**
 * lrg_tree_new:
 * @species: the species
 *
 * Everything else is a property; 0 or an empty colour stands for what is
 * usual for the species.
 *
 * Returns: (transfer full): a new #LrgTree
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgTree * lrg_tree_new (LrgTreeSpecies species);

/**
 * lrg_tree_new_from_file:
 * @path: a `.tree.yaml` file
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the tree, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgTree * lrg_tree_new_from_file (const gchar  *path,
                                  GError      **error);

/**
 * lrg_tree_new_from_data:
 * @data: YAML text: property names and values
 * @length: its length, or -1 when it ends with a 0
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the tree, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgTree * lrg_tree_new_from_data (const gchar  *data,
                                  gssize        length,
                                  GError      **error);

/**
 * lrg_tree_save_to_file:
 * @self: an #LrgTree
 * @path: the file to write
 * @error: (nullable): return location for a #GError
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_tree_save_to_file (LrgTree      *self,
                                const gchar  *path,
                                GError      **error);

/**
 * lrg_tree_get_n_variants:
 * @self: an #LrgTree
 *
 * Returns: how many individuals there are
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_tree_get_n_variants (LrgTree *self);

/**
 * lrg_tree_build:
 * @self: an #LrgTree
 * @variant: which individual
 * @detail: 0 .. %LRG_TREE_N_DETAILS - 1, the finest first
 *
 * Grows an individual, standing on the origin.  Submesh 0 is `bark`, submesh
 * 1 `leaves`: flat twigs with the pictures of lrg_tree_bake_texture(), lit
 * by the normals of the crown.  The colours are the tone of each twig, darker
 * inside the crown; in the second texture coordinates are how far wind moves
 * a vertex, in units, and its phase; the tangents of leaves are the root of
 * their twig and its number, 0 .. 1, below which a coarser detail keeps it.
 * The same settings give the same tree.
 *
 * Returns: (transfer full): the mesh
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_tree_build (LrgTree *self,
                              guint    variant,
                              guint    detail);

/**
 * lrg_tree_bake_texture:
 * @self: an #LrgTree
 * @size: edge length in pixels, 128 .. 4096
 * @out_normal: (out) (optional) (transfer full): the normals (x and y in red
 *   and green), and the roughness in blue
 *
 * Draws the picture all meshes of the tree share: a strip of bark on the left,
 * that repeats upward, and twigs with leaves cut out by their alpha.
 *
 * Returns: (transfer full): the colours
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage * lrg_tree_bake_texture (LrgTree   *self,
                                  guint      size,
                                  GrlImage **out_normal);

G_END_DECLS
