/* lrg-destructible-terrain.h - Craters in heightfield terrain
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An LrgDestructibleTerrain makes an LrgTerrain an LrgDestructible:
 * blasts and heavy impacts dig craters (a bowl with a raised rim whose
 * volume follows the energy and the ground material), scorch the cells
 * they hit, and keep one static heightfield body per chunk in step with
 * the heights. Overhangs and tunnels are the voxel module's territory.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "lrg-destruction-material.h"
#include "../graphics/lrg-terrain.h"

G_BEGIN_DECLS

#define LRG_TYPE_DESTRUCTIBLE_TERRAIN (lrg_destructible_terrain_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructibleTerrain, lrg_destructible_terrain, LRG, DESTRUCTIBLE_TERRAIN, GObject)

/**
 * lrg_destructible_terrain_new:
 * @id: a stable id, unique within the #LrgDestructionWorld
 * @terrain: the #LrgTerrain to dig into (a reference is taken)
 * @material: (nullable): the ground's material (default: the "dirt"
 *   preset)
 *
 * Returns: (transfer full): a new #LrgDestructibleTerrain
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleTerrain * lrg_destructible_terrain_new (const gchar            *id,
                                                       LrgTerrain             *terrain,
                                                       LrgDestructionMaterial *material);

/**
 * lrg_destructible_terrain_get_terrain:
 * @self: an #LrgDestructibleTerrain
 *
 * Returns: (transfer none): the terrain
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgTerrain * lrg_destructible_terrain_get_terrain (LrgDestructibleTerrain *self);

/**
 * lrg_destructible_terrain_crater_profile:
 * @r: horizontal distance from the crater's centre
 * @radius: the crater radius R (> 0)
 * @depth: the bowl depth D at the centre (>= 0)
 * @rim: the rim height as a fraction of @depth
 *
 * The height change of the crater formula at distance @r:
 *
 *     bowl(r) = -D (1 - (r / R)²)          for r < R, 0 beyond
 *     rim(r)  = rim D exp (-((r - R) / (0.35 R))²)
 *
 * and the change is bowl(r) + rim(r). Beyond 2 R it is treated as 0.
 *
 * Returns: the height change at @r
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_destructible_terrain_crater_profile (gdouble r,
                                                 gdouble radius,
                                                 gdouble depth,
                                                 gdouble rim);

/**
 * lrg_destructible_terrain_crater:
 * @self: an #LrgDestructibleTerrain
 * @x: the centre's world x
 * @z: the centre's world z
 * @radius: crater radius R in metres (> 0)
 * @depth: bowl depth D in metres (>= 0, capped by
 *   #LrgDestructibleTerrain:max-depth)
 *
 * Digs a crater with lrg_destructible_terrain_crater_profile() into
 * every loaded chunk it reaches (never below
 * #LrgDestructibleTerrain:min-height), scorches the cells within 0.9 R
 * when #LrgDestructibleTerrain:scorch-material is set, and updates the
 * heightfield bodies. apply_damage digs through this; call it directly
 * for scripted craters.
 *
 * Returns: the number of chunks changed
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_terrain_crater (LrgDestructibleTerrain *self,
                                       gdouble                 x,
                                       gdouble                 z,
                                       gdouble                 radius,
                                       gdouble                 depth);

/**
 * lrg_destructible_terrain_get_crater_count:
 * @self: an #LrgDestructibleTerrain
 *
 * Returns: craters dug since the last restore
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_terrain_get_crater_count (LrgDestructibleTerrain *self);

/**
 * lrg_destructible_terrain_get_chunk_body:
 * @self: an #LrgDestructibleTerrain
 * @cx: chunk x
 * @cz: chunk z
 * @body: (out) (optional): the chunk's heightfield body
 *
 * Returns: %TRUE when the chunk has a body (the destruction world has a
 *   dynamics world and #LrgDestructibleTerrain:collision is on)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_terrain_get_chunk_body (LrgDestructibleTerrain *self,
                                                  gint                    cx,
                                                  gint                    cz,
                                                  guint                  *body);

/**
 * lrg_destructible_terrain_sync_bodies:
 * @self: an #LrgDestructibleTerrain
 *
 * Makes the heightfield bodies match the loaded chunks (after chunks
 * were added to or removed from the terrain by the game). Steps call it.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_terrain_sync_bodies (LrgDestructibleTerrain *self);

G_END_DECLS
