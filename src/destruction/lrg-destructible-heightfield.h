/* lrg-destructible-heightfield.h - Craters in a terrain asset
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDestructibleHeightfield digs craters into an LrgTerrainAsset (the
 * editor's .rterrain heightfield that the terrain3d component draws):
 * the same bowl-and-rim craters as LrgDestructibleTerrain, placed in
 * the world by the entity's matrix. Changing the asset's heights makes
 * a terrain3d component re-mesh the chunks and rebuild its collision.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../graphics/lrg-terrain-asset.h"
#include "lrg-destruction-material.h"

G_BEGIN_DECLS

#define LRG_TYPE_DESTRUCTIBLE_HEIGHTFIELD (lrg_destructible_heightfield_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructibleHeightfield, lrg_destructible_heightfield, LRG, DESTRUCTIBLE_HEIGHTFIELD,
                      GObject)

/**
 * lrg_destructible_heightfield_new:
 * @id: the destructible's id (unique in its world)
 * @asset: the terrain asset to dig into (referenced, changed in place)
 * @material: (nullable): the ground's material (%NULL: the dirt preset)
 *
 * Creates a destructible over @asset, placed at the origin until
 * lrg_destructible_heightfield_set_transform().
 *
 * Returns: (transfer full): a new #LrgDestructibleHeightfield
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleHeightfield * lrg_destructible_heightfield_new (const gchar            *id,
                                                               LrgTerrainAsset        *asset,
                                                               LrgDestructionMaterial *material);

/**
 * lrg_destructible_heightfield_get_asset:
 * @self: an #LrgDestructibleHeightfield
 *
 * Returns: (transfer none): the terrain asset
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgTerrainAsset * lrg_destructible_heightfield_get_asset (LrgDestructibleHeightfield *self);

/**
 * lrg_destructible_heightfield_set_transform:
 * @self: an #LrgDestructibleHeightfield
 * @matrix: (array fixed-size=16): the asset's local-to-world matrix
 *   (column major, as an entity's world matrix; translation, rotation
 *   about Y and scale)
 *
 * Places the asset in the world. Events arrive in world space; craters
 * are measured in world metres.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_heightfield_set_transform (LrgDestructibleHeightfield *self,
                                                 const gfloat               *matrix);

/**
 * lrg_destructible_heightfield_crater:
 * @self: an #LrgDestructibleHeightfield
 * @x: world X of the centre
 * @z: world Z of the centre
 * @radius: the bowl's radius in metres (the rim reaches twice as far)
 * @depth: the bowl's depth in metres (at most #LrgDestructibleHeightfield:max-depth)
 *
 * Digs a crater with the profile of
 * lrg_destructible_terrain_crater_profile(), scorching the cells inside
 * 0.9 x @radius when #LrgDestructibleHeightfield:scorch-material is set.
 *
 * Returns: the number of samples and cells changed (0: nothing to dig,
 *   outside the asset or a bad size)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_heightfield_crater (LrgDestructibleHeightfield *self,
                                           gdouble                     x,
                                           gdouble                     z,
                                           gdouble                     radius,
                                           gdouble                     depth);

/**
 * lrg_destructible_heightfield_get_crater_count:
 * @self: an #LrgDestructibleHeightfield
 *
 * Returns: the craters dug since creation or the last restore
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_heightfield_get_crater_count (LrgDestructibleHeightfield *self);

G_END_DECLS
