/* lrg-instance-set.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgInstanceSet - many placed copies of a few meshes: what LrgScatter makes
 * and the compact form of a feather coat.  Each instance is a matrix, a
 * colour that multiplies the mesh's, and which mesh it is; renderers that
 * draw instances read the arrays, everything else gets one merged mesh.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

#define LRG_TYPE_INSTANCE_SET (lrg_instance_set_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgInstanceSet, lrg_instance_set, LRG, INSTANCE_SET, GObject)

/**
 * lrg_instance_set_new:
 *
 * Returns: (transfer full): an empty set
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgInstanceSet * lrg_instance_set_new (void);

/**
 * lrg_instance_set_add_prototype:
 * @self: an #LrgInstanceSet
 * @mesh: a mesh the instances show (copied)
 *
 * Returns: the prototype's index
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_instance_set_add_prototype (LrgInstanceSet    *self,
                                      const LrgMeshData *mesh);

/**
 * lrg_instance_set_get_n_prototypes:
 * @self: an #LrgInstanceSet
 *
 * Returns: how many meshes the set has
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_instance_set_get_n_prototypes (LrgInstanceSet *self);

/**
 * lrg_instance_set_get_prototype:
 * @self: an #LrgInstanceSet
 * @index: a prototype
 *
 * Returns: (transfer none) (nullable): its mesh
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const LrgMeshData * lrg_instance_set_get_prototype (LrgInstanceSet *self,
                                                    guint           index);

/**
 * lrg_instance_set_add:
 * @self: an #LrgInstanceSet
 * @matrix: (array fixed-size=16): column-major placement
 * @color: (array fixed-size=4) (nullable): linear RGBA that multiplies the
 *   prototype's colour, %NULL for white
 * @prototype: which mesh; it may be added later
 *
 * Returns: the instance's index
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_instance_set_add (LrgInstanceSet *self,
                            const gfloat   *matrix,
                            const gfloat   *color,
                            guint           prototype);

/**
 * lrg_instance_set_get_count:
 * @self: an #LrgInstanceSet
 *
 * Returns: the number of instances
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_instance_set_get_count (LrgInstanceSet *self);

/**
 * lrg_instance_set_get_matrices:
 * @self: an #LrgInstanceSet
 * @n_floats: (out) (optional): 16 per instance
 *
 * Returns: (array length=n_floats) (transfer none) (nullable): every
 *   placement, column-major, ready for an instance buffer; valid until an
 *   instance is added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_instance_set_get_matrices (LrgInstanceSet *self,
                                              gsize          *n_floats);

/**
 * lrg_instance_set_get_colors:
 * @self: an #LrgInstanceSet
 * @n_floats: (out) (optional): 4 per instance
 *
 * Returns: (array length=n_floats) (transfer none) (nullable): every
 *   colour, linear RGBA; valid until an instance is added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_instance_set_get_colors (LrgInstanceSet *self,
                                            gsize          *n_floats);

/**
 * lrg_instance_set_get_prototype_index:
 * @self: an #LrgInstanceSet
 * @index: an instance
 *
 * Returns: the prototype the instance shows
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_instance_set_get_prototype_index (LrgInstanceSet *self,
                                            guint           index);

/**
 * lrg_instance_set_to_mesh:
 * @self: an #LrgInstanceSet
 *
 * Merges every instance into one mesh.  Prototypes keep their submeshes'
 * order and material slots; the triangles of one prototype's instances
 * are together.
 *
 * Returns: (transfer full): the mesh, empty for an empty set and, with a
 *   warning, for one of more than 134 million vertices
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_instance_set_to_mesh (LrgInstanceSet *self);

G_END_DECLS
