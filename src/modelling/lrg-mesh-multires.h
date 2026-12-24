/* lrg-mesh-multires.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeshMultires - one shape at several levels of detail: change the pose
 * of a nose on a few hundred triangles and keep the pores that were
 * sculpted on a million, then bake the difference into textures for a game.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>

#include "../lrg-types.h"
#include "../lrg-version.h"
#include "../scene/lrg-mesh-baker.h"
#include "lrg-mesh-sculpt.h"

G_BEGIN_DECLS

#define LRG_TYPE_MESH_MULTIRES (lrg_mesh_multires_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMeshMultires, lrg_mesh_multires, LRG, MESH_MULTIRES, GObject)

/**
 * lrg_mesh_multires_new:
 * @mesh: the coarsest level; it is copied
 * @smooth: %TRUE to round the shape with each level, %FALSE to only cut the
 *   triangles
 * @error: (nullable): return location for a #GError
 *
 * Starts with one level, number 0.
 *
 * Returns: (transfer full) (nullable): a new #LrgMeshMultires, or %NULL when
 *   the mesh is empty or broken
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshMultires * lrg_mesh_multires_new (const LrgMeshData  *mesh,
                                         gboolean            smooth,
                                         GError            **error);

/**
 * lrg_mesh_multires_add_level:
 * @self: an #LrgMeshMultires
 * @error: (nullable): return location for a #GError
 *
 * Adds a level with four times the triangles of the finest one, and makes
 * it the one worked on.
 *
 * Returns: %FALSE when it would be too large
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_multires_add_level (LrgMeshMultires  *self,
                                      GError          **error);

/**
 * lrg_mesh_multires_get_n_levels:
 * @self: an #LrgMeshMultires
 *
 * Returns: the number of levels
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_multires_get_n_levels (LrgMeshMultires *self);

/**
 * lrg_mesh_multires_set_level:
 * @self: an #LrgMeshMultires
 * @level: the level to work on
 * @error: (nullable): return location for a #GError
 *
 * Goes to another level.  What was changed on finer levels stays, and moves
 * and turns with the surface under it when a coarser one is changed.  This
 * makes a new sculpt with the same brush: undo does not reach across.
 *
 * Returns: %FALSE when there is no such level, or the triangles of the
 *   present one were changed by a brush with detail; that sculpting is lost
 *   then
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_mesh_multires_set_level (LrgMeshMultires  *self,
                                      guint             level,
                                      GError          **error);

/**
 * lrg_mesh_multires_get_level:
 * @self: an #LrgMeshMultires
 *
 * Returns: the level worked on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_mesh_multires_get_level (LrgMeshMultires *self);

/**
 * lrg_mesh_multires_get_sculpt:
 * @self: an #LrgMeshMultires
 *
 * Gets the sculpt of the level worked on.  Ask again after changing the
 * level.  Colours and masks belong to a level and do not follow: paint on
 * the finest.  Do not use a brush with detail.
 *
 * Returns: (transfer none): the sculpt
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshSculpt * lrg_mesh_multires_get_sculpt (LrgMeshMultires *self);

/**
 * lrg_mesh_multires_get_mesh:
 * @self: an #LrgMeshMultires
 * @level: a level
 * @error: (nullable): return location for a #GError
 *
 * Gets the shape as it is at a level, with everything done on the others.
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL when there is no
 *   such level
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData * lrg_mesh_multires_get_mesh (LrgMeshMultires  *self,
                                          guint             level,
                                          GError          **error);

/**
 * lrg_mesh_multires_create_baker:
 * @self: an #LrgMeshMultires
 * @level: the level a game will draw; it needs uvs without overlaps
 * @error: (nullable): return location for a #GError
 *
 * Makes a baker from the finest level to @level.  Set its size, then bake
 * %LRG_MESH_BAKE_NORMAL and %LRG_MESH_BAKE_HEIGHT, the displacement, or any
 * other map.
 *
 * Returns: (transfer full) (nullable): the baker, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshBaker * lrg_mesh_multires_create_baker (LrgMeshMultires  *self,
                                               guint             level,
                                               GError          **error);

G_END_DECLS
