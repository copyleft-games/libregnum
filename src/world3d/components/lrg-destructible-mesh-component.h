/* lrg-destructible-mesh-component.h - A 3D entity that is a destructible
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructibleMeshComponent ("destructible-mesh3d") turns its entity
 * into a part of an LrgDestructibleMesh in the world's destruction world
 * (lrg_world3d_get_destruction()): pre-fractured with a pattern from a
 * destruction material, carried by the stress solver, drawn chunk by
 * chunk. Entities naming the same #LrgDestructibleMeshComponent:structure
 * become parts of one structure (a building of several entities). The
 * older "destructible3d" component (break all at once on a hard hit)
 * is unchanged.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../ecs/lrg-component.h"
#include "../../physics/lrg-fracture.h"
#include "../../destruction/lrg-destructible-mesh.h"
#include "../../destruction/lrg-destructible-structure.h"

G_BEGIN_DECLS

#define LRG_TYPE_DESTRUCTIBLE_MESH_COMPONENT (lrg_destructible_mesh_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructibleMeshComponent, lrg_destructible_mesh_component,
                      LRG, DESTRUCTIBLE_MESH_COMPONENT, LrgComponent)

/**
 * lrg_destructible_mesh_component_new:
 *
 * Creates the component: material "concrete", Voronoi pattern, 16
 * chunks, no child level, no structure.
 *
 * Returns: (transfer full): a new #LrgDestructibleMeshComponent
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleMeshComponent * lrg_destructible_mesh_component_new (void);

/**
 * lrg_destructible_mesh_component_set_fracture:
 * @self: an #LrgDestructibleMeshComponent
 * @fracture: (nullable): a fracture of the entity's shape (any closed
 *   mesh, in the entity's unscaled frame); %NULL derives one from a cube
 *   #LrgMeshRendererComponent or loads #LrgDestructibleMeshComponent:fracture-path
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_mesh_component_set_fracture (LrgDestructibleMeshComponent *self,
                                                   LrgFracture                  *fracture);

/**
 * lrg_destructible_mesh_component_get_destructible:
 * @self: an #LrgDestructibleMeshComponent
 *
 * Returns: (transfer none) (nullable): the destructible this entity is a
 *   part of, once the component has joined the world (its first fixed
 *   update)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleMesh * lrg_destructible_mesh_component_get_destructible (LrgDestructibleMeshComponent *self);

/**
 * lrg_destructible_mesh_component_get_part:
 * @self: an #LrgDestructibleMeshComponent
 *
 * Returns: this entity's part index in the destructible, or
 *   %LRG_STRESS_SOLVER_NONE before it joined
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_mesh_component_get_part (LrgDestructibleMeshComponent *self);

/**
 * lrg_destructible_mesh_component_get_destructible_structure:
 * @self: an #LrgDestructibleMeshComponent
 *
 * The structure this entity is a member of, when the component has a
 * #LrgDestructibleMeshComponent:structure and has joined: ask it which
 * member a chunk belongs to, how much of each member stands, or watch
 * members join and leave.
 *
 * Returns: (transfer none) (nullable): the world's
 *   #LrgDestructibleStructure of that name, or %NULL
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleStructure * lrg_destructible_mesh_component_get_destructible_structure (LrgDestructibleMeshComponent *self);

/**
 * lrg_destructible_mesh_component_get_member_name:
 * @self: an #LrgDestructibleMeshComponent
 *
 * Returns: (transfer none) (nullable): this entity's member name in its
 *   structure (its GUID; without one its name when that is free, else
 *   "member-" and its part index), or %NULL when it is not a member
 *
 * Since: 0.16.4
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_destructible_mesh_component_get_member_name (LrgDestructibleMeshComponent *self);

/**
 * lrg_destructible_mesh_component_join:
 * @self: an #LrgDestructibleMeshComponent on an entity in a world
 * @error: (nullable): return location for an error
 *
 * Fractures the entity (when needed) and makes it a part of its
 * destructible. The first fixed update does this; call it earlier to
 * catch errors.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_mesh_component_join (LrgDestructibleMeshComponent  *self,
                                               GError                       **error);

G_END_DECLS
