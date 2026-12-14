/* lrg-destructible-terrain-component.h - Craters in a terrain3d entity
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * destructible-terrain3d: put beside a terrain3d component, it adds an
 * LrgDestructibleHeightfield over the terrain's asset to the world's
 * destruction world, so explosions dig craters the terrain draws and
 * collides with.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../../lrg-version.h"
#include "../../ecs/lrg-component.h"
#include "../../destruction/lrg-destructible-heightfield.h"

G_BEGIN_DECLS

#define LRG_TYPE_DESTRUCTIBLE_TERRAIN_COMPONENT (lrg_destructible_terrain_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructibleTerrainComponent, lrg_destructible_terrain_component, LRG,
                      DESTRUCTIBLE_TERRAIN_COMPONENT, LrgComponent)

/**
 * lrg_destructible_terrain_component_new:
 *
 * Returns: (transfer full): a new destructible-terrain3d component
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleTerrainComponent * lrg_destructible_terrain_component_new (void);

/**
 * lrg_destructible_terrain_component_join:
 * @self: an #LrgDestructibleTerrainComponent on an entity in a world
 * @error: (nullable): return location for an error
 *
 * Builds the heightfield destructible over the entity's terrain3d asset
 * and adds it to the world's destruction world (the first fixed update
 * does this by itself). Joining twice does nothing.
 *
 * Returns: %TRUE on success; %FALSE without a world, a terrain3d
 *   component with an asset, or a material
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_terrain_component_join (LrgDestructibleTerrainComponent  *self,
                                                  GError                          **error);

/**
 * lrg_destructible_terrain_component_get_heightfield:
 * @self: an #LrgDestructibleTerrainComponent
 *
 * Returns: (transfer none) (nullable): the destructible, once joined
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleHeightfield * lrg_destructible_terrain_component_get_heightfield (LrgDestructibleTerrainComponent *self);

G_END_DECLS
