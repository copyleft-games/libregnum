/* lrg-surf.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSurf: water over a ground that rises: waves that come in from an #LrgSea
 * grow steep, break, run up the beach and back.  A square of cells that goes
 * along with the player.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-sea.h"

G_BEGIN_DECLS

/**
 * LrgSurfGround:
 * @x: world x
 * @z: world z
 * @user_data: what was given with it
 *
 * Returns: world y of the ground
 *
 * Since: 0.36
 */
typedef gfloat (*LrgSurfGround) (gfloat   x,
                                 gfloat   z,
                                 gpointer user_data);

#define LRG_TYPE_SURF (lrg_surf_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSurf, lrg_surf, LRG, SURF, GObject)

/**
 * lrg_surf_new:
 * @n_cells: cells a side, 32 to 512, in steps of 8
 * @cell: metres a cell
 *
 * Nothing yet: it needs a ground.
 *
 * Returns: (transfer full): a new #LrgSurf
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSurf * lrg_surf_new (guint  n_cells,
                        gfloat cell);

/**
 * lrg_surf_get_n_cells:
 * @self: an #LrgSurf
 *
 * Returns: cells a side
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_surf_get_n_cells (LrgSurf *self);

/**
 * lrg_surf_get_cell_size:
 * @self: an #LrgSurf
 *
 * Returns: metres
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_surf_get_cell_size (LrgSurf *self);

/**
 * lrg_surf_set_ground:
 * @self: an #LrgSurf
 * @func: (nullable): the height of the ground
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Starts again with still water.  Call it once more when the ground has changed.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_surf_set_ground (LrgSurf        *self,
                          LrgSurfGround   func,
                          gpointer        user_data,
                          GDestroyNotify  destroy);

/**
 * lrg_surf_set_sea:
 * @self: an #LrgSurf
 * @sea: (nullable): whose waves come in, %NULL for none: then the sides are walls
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_surf_set_sea (LrgSurf *self,
                       LrgSea  *sea);

/**
 * lrg_surf_set_roughness:
 * @self: an #LrgSurf
 * @manning: Manning's n of the ground: 0.02 sand, 0.035 shingle
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_surf_set_roughness (LrgSurf *self,
                             gfloat   manning);

/**
 * lrg_surf_set_level:
 * @self: an #LrgSurf
 * @level: world y of still water
 *
 * Without a sea.  With one it is the sea's.  Water that is there stays; it
 * follows at the sides.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_surf_set_level (LrgSurf *self,
                         gfloat   level);

/**
 * lrg_surf_move_to:
 * @self: an #LrgSurf
 * @x: world x
 * @z: world z
 *
 * Puts the middle of the square there, give or take eight cells.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_surf_move_to (LrgSurf *self,
                       gdouble  x,
                       gdouble  z);

/**
 * lrg_surf_get_corner:
 * @self: an #LrgSurf
 * @out_x: (out) (optional): world x of the middle of the first cell
 * @out_z: (out) (optional): world z of it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_surf_get_corner (LrgSurf *self,
                          gdouble *out_x,
                          gdouble *out_z);

/**
 * lrg_surf_is_near:
 * @self: an #LrgSurf
 *
 * Returns: %TRUE when there is water in the square shallow enough for waves to
 *   feel the ground; otherwise it does nothing and costs nothing
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_surf_is_near (LrgSurf *self);

/**
 * lrg_surf_advance:
 * @self: an #LrgSurf
 * @dt: seconds, no more than a quarter of one counts
 *
 * Returns: how many steps it took
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_surf_advance (LrgSurf *self,
                        gdouble  dt);

/**
 * lrg_surf_set_depth:
 * @self: an #LrgSurf
 * @x: world x
 * @z: world z
 * @depth: metres of water in that cell
 * @velocity_x: m/s
 * @velocity_z: m/s
 *
 * Puts water there: a wave of your own.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_surf_set_depth (LrgSurf *self,
                         gdouble  x,
                         gdouble  z,
                         gfloat   depth,
                         gfloat   velocity_x,
                         gfloat   velocity_z);

/**
 * lrg_surf_sample:
 * @self: an #LrgSurf
 * @x: world x
 * @z: world z
 * @out_surface: (out) (optional): world y of the water, or of the ground where
 *   there is none
 * @out_depth: (out) (optional): metres of water
 * @out_velocity: (out caller-allocates) (array fixed-size=2) (optional): m/s,
 *   x and z, the mean over the depth
 *
 * Returns: how much this water counts there against the sea's: 1 in the shallows,
 *   0 at the sides, where it is deep, and outside
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_surf_sample (LrgSurf *self,
                        gdouble  x,
                        gdouble  z,
                        gfloat  *out_surface,
                        gfloat  *out_depth,
                        gfloat  *out_velocity);

/**
 * lrg_surf_get_volume:
 * @self: an #LrgSurf
 *
 * Returns: m3 of water in the square
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_surf_get_volume (LrgSurf *self);

/**
 * lrg_surf_get_breaking:
 * @self: an #LrgSurf
 *
 * Returns: watts that breaking waves turn into foam, heat and sound in the whole
 *   square
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_surf_get_breaking (LrgSurf *self);

G_END_DECLS
