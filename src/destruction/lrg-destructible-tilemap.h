/* lrg-destructible-tilemap.h - Destructible tilemap layer
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * One layer of an LrgTilemap made breakable: tiles have health, show
 * damage stages from tileset data, break into debris bodies, and a
 * stress graph over the tiles drops what loses its support or is
 * overloaded (a fortress whose foundation is shot away falls).
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-destruction-types.h"
#include "lrg-destruction-material.h"
#include "lrg-stress-solver.h"
#include "../tilemap/lrg-tilemap.h"
#include "../physics/lrg-physics-world.h"

G_BEGIN_DECLS

#define LRG_TYPE_DESTRUCTIBLE_TILEMAP (lrg_destructible_tilemap_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDestructibleTilemap, lrg_destructible_tilemap, LRG, DESTRUCTIBLE_TILEMAP, GObject)

/**
 * lrg_destructible_tilemap_new:
 * @id: a stable id, unique within the #LrgDestructionWorld
 * @tilemap: (transfer none): the map (orthogonal)
 * @layer: the index of the layer that breaks
 * @material: (nullable): the default material of its tiles (default
 *   "stone"); a tile's `material` data names a preset instead
 *
 * Takes the layer's current tiles as the intact picture. Tileset data
 * read per tile (tile ids are the 1-based ids layers store):
 *
 * - `health` (double): hit points (default: the material's health for
 *   one cell of #LrgDestructibleTilemap:depth);
 * - `material` (string): a material preset;
 * - `damaged_tile` (int): shown at or below half health;
 * - `destroyed_tile` (int): left behind when it breaks (default empty);
 * - `anchor` (bool): holds what rests on it (the bottom row always does);
 * - `indestructible` (bool): never takes damage.
 *
 * Returns: (transfer full) (nullable): the destructible, or %NULL when
 *   the layer does not exist or the map is not orthogonal
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgDestructibleTilemap * lrg_destructible_tilemap_new (const gchar            *id,
                                                       LrgTilemap             *tilemap,
                                                       guint                   layer,
                                                       LrgDestructionMaterial *material);

/**
 * lrg_destructible_tilemap_get_tilemap:
 * @self: an #LrgDestructibleTilemap
 *
 * Returns: (transfer none): the map
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgTilemap * lrg_destructible_tilemap_get_tilemap (LrgDestructibleTilemap *self);

/**
 * lrg_destructible_tilemap_rebuild:
 * @self: an #LrgDestructibleTilemap
 *
 * Takes the layer's tiles again as the intact picture (after editing the
 * layer yourself): full health, a new stress graph, debris cleared.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_tilemap_rebuild (LrgDestructibleTilemap *self);

/**
 * lrg_destructible_tilemap_get_health:
 * @self: an #LrgDestructibleTilemap
 * @x: column
 * @y: row
 *
 * Returns: the tile's hit points (0 for empty or broken cells)
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_destructible_tilemap_get_health (LrgDestructibleTilemap *self,
                                             gint                    x,
                                             gint                    y);

/**
 * lrg_destructible_tilemap_damage_tile:
 * @self: an #LrgDestructibleTilemap
 * @x: column
 * @y: row
 * @amount: hit points to take (> 0)
 *
 * Hurts one tile directly (a pickaxe); the stage tile swaps in at half
 * health; at zero it breaks into debris and the structure is checked at
 * the next step.
 *
 * Returns: %TRUE when the tile broke
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_tilemap_damage_tile (LrgDestructibleTilemap *self,
                                               gint                    x,
                                               gint                    y,
                                               gdouble                 amount);

/**
 * lrg_destructible_tilemap_get_broken_count:
 * @self: an #LrgDestructibleTilemap
 *
 * Returns: tiles broken or fallen since the intact picture
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_tilemap_get_broken_count (LrgDestructibleTilemap *self);

/**
 * lrg_destructible_tilemap_get_solver:
 * @self: an #LrgDestructibleTilemap
 *
 * The stress graph: one node per solid tile (positions in metres, y up),
 * bonds between edge neighbours. For overlays and tuning.
 *
 * Returns: (transfer none): the solver
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
LrgStressSolver * lrg_destructible_tilemap_get_solver (LrgDestructibleTilemap *self);

/**
 * lrg_destructible_tilemap_get_node_cell:
 * @self: an #LrgDestructibleTilemap
 * @node: a solver node
 * @x: (out): its column
 * @y: (out): its row
 *
 * Returns: %TRUE when @node is a tile's node
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_destructible_tilemap_get_node_cell (LrgDestructibleTilemap *self,
                                                 guint                   node,
                                                 gint                   *x,
                                                 gint                   *y);

/**
 * lrg_destructible_tilemap_set_physics:
 * @self: an #LrgDestructibleTilemap
 * @world: (nullable): the 2D physics world debris tiles fall in (in the
 *   map's world units)
 *
 * Standing tiles get a static box each there (see
 * #LrgDestructibleTilemap:collision). Without a world broken tiles simply
 * vanish.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_tilemap_set_physics (LrgDestructibleTilemap *self,
                                           LrgPhysicsWorld        *world);

/**
 * lrg_destructible_tilemap_get_debris_count:
 * @self: an #LrgDestructibleTilemap
 *
 * Returns: debris tiles that still have a body
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
guint lrg_destructible_tilemap_get_debris_count (LrgDestructibleTilemap *self);

/**
 * lrg_destructible_tilemap_draw_debris:
 * @self: an #LrgDestructibleTilemap
 *
 * Draws the falling tiles with the tileset's texture (inside the camera
 * the map is drawn with); the map draws the standing ones. Nothing
 * without a texture.
 *
 * Since: 0.16
 */
LRG_AVAILABLE_IN_ALL
void lrg_destructible_tilemap_draw_debris (LrgDestructibleTilemap *self);

G_END_DECLS
