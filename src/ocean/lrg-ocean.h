/* lrg-ocean.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgOcean: open water as one thing: the waves of an #LrgSea, those an
 * #LrgSeaPatch makes around the player, #LrgSurf on beaches, tide, currents and
 * foam that lasts.  It is an #LrgLiquidField, so bodies float in it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../liquid/lrg-liquid.h"
#include "../liquid/lrg-liquid-field.h"
#include "../graphics/lrg-water-surface.h"
#include "lrg-sea.h"
#include "lrg-sea-patch.h"
#include "lrg-surf.h"

G_BEGIN_DECLS

/**
 * LrgOceanDryFunc:
 * @point: (array fixed-size=3): a point in the world
 * @user_data: what was given with it
 *
 * Returns: %TRUE when the sea is kept out there: inside a hull, in a cellar
 *
 * Since: 0.36
 */
typedef gboolean (*LrgOceanDryFunc) (const gfloat *point,
                                     gpointer      user_data);

#define LRG_TYPE_OCEAN (lrg_ocean_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgOcean, lrg_ocean, LRG, OCEAN, GObject)

/**
 * lrg_ocean_new:
 * @liquid: (nullable): what it is made of, %NULL for sea water
 *
 * Calm water at y = 0, without a shore.
 *
 * Returns: (transfer full): a new #LrgOcean
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgOcean * lrg_ocean_new (const LrgLiquid *liquid);

/**
 * lrg_ocean_get_sea:
 * @self: an #LrgOcean
 *
 * Its waves; set wind, swell and depth there.  The ocean moves them.
 *
 * Returns: (transfer none): the #LrgSea
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSea * lrg_ocean_get_sea (LrgOcean *self);

/**
 * lrg_ocean_get_patch:
 * @self: an #LrgOcean
 *
 * The water around the player.  Its places are those where the water was at rest:
 * the ocean's waves and currents carry it about, and what drifts along stays
 * where it is in it.
 *
 * Returns: (transfer none) (nullable): the #LrgSeaPatch
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSeaPatch * lrg_ocean_get_patch (LrgOcean *self);

/**
 * lrg_ocean_get_surf:
 * @self: an #LrgOcean
 *
 * Returns: (transfer none) (nullable): the water at the beach, when there is a
 *   ground and lrg_ocean_set_surf() asked for it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSurf * lrg_ocean_get_surf (LrgOcean *self);

/**
 * lrg_ocean_get_liquid:
 * @self: an #LrgOcean
 *
 * Returns: (transfer none): what it is made of
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgLiquid * lrg_ocean_get_liquid (LrgOcean *self);

/**
 * lrg_ocean_set_patch:
 * @self: an #LrgOcean
 * @n_cells: cells a side of the near water, 0 for none (lrg_sea_patch_new())
 * @cell: metres
 *
 * 128 cells of 0.5 m by default.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_set_patch (LrgOcean *self,
                          guint     n_cells,
                          gfloat    cell);

/**
 * lrg_ocean_set_surf:
 * @self: an #LrgOcean
 * @n_cells: cells a side of the water that breaks on beaches, 0 for none
 * @cell: metres
 *
 * It works where the ground (lrg_ocean_set_ground()) is near; none by default.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_set_surf (LrgOcean *self,
                         guint     n_cells,
                         gfloat    cell);

/**
 * lrg_ocean_set_ground:
 * @self: an #LrgOcean
 * @func: (nullable): the height of the ground, or %NULL for one everywhere at the
 *   depth of the sea
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_set_ground (LrgOcean       *self,
                           LrgSurfGround   func,
                           gpointer        user_data,
                           GDestroyNotify  destroy);

/**
 * lrg_ocean_set_dry_func:
 * @self: an #LrgOcean
 * @func: (nullable): where the sea is kept out
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_set_dry_func (LrgOcean        *self,
                             LrgOceanDryFunc  func,
                             gpointer         user_data,
                             GDestroyNotify   destroy);

/**
 * lrg_ocean_set_level:
 * @self: an #LrgOcean
 * @level: world y of the still water at mean tide
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_set_level (LrgOcean *self,
                          gfloat    level);

/**
 * lrg_ocean_get_level:
 * @self: an #LrgOcean
 *
 * Returns: world y of the still water with the tide there is now
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_ocean_get_level (LrgOcean *self);

/**
 * lrg_ocean_set_tide:
 * @self: an #LrgOcean
 * @range: metres from low to high water, 0 for none
 * @period: seconds from one high water to the next; the moon's takes 44714
 * @phase: where it is now, in parts of the period: 0 high water, 0.5 low
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_set_tide (LrgOcean *self,
                         gfloat    range,
                         gfloat    period,
                         gfloat    phase);

/**
 * lrg_ocean_set_current:
 * @self: an #LrgOcean
 * @x: m/s, the mean from the surface to the ground
 * @z: m/s
 * @tide_x: m/s more when the tide comes in fastest, as much less when it goes
 * @tide_z: m/s
 *
 * What carries everything along; slower near the ground (a power of 1/7).
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_set_current (LrgOcean *self,
                            gfloat    x,
                            gfloat    z,
                            gfloat    tide_x,
                            gfloat    tide_z);

/**
 * lrg_ocean_get_current:
 * @self: an #LrgOcean
 * @out: (out caller-allocates) (array fixed-size=2): m/s now, x and z
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_get_current (LrgOcean *self,
                            gfloat   *out);

/**
 * lrg_ocean_move_to:
 * @self: an #LrgOcean
 * @x: world x
 * @z: world z
 *
 * Where the player or the boat is: the near water and the foam go there.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_move_to (LrgOcean *self,
                        gdouble   x,
                        gdouble   z);

/**
 * lrg_ocean_advance:
 * @self: an #LrgOcean
 * @dt: seconds
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_advance (LrgOcean *self,
                        gdouble   dt);

/**
 * lrg_ocean_get_time:
 * @self: an #LrgOcean
 *
 * Returns: seconds it has been moved on
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ocean_get_time (LrgOcean *self);

/**
 * lrg_ocean_get_height:
 * @self: an #LrgOcean
 * @x: world x
 * @z: world z
 *
 * Returns: world y of the surface as it is seen; under what floats it is pressed
 *   down
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_ocean_get_height (LrgOcean *self,
                             gfloat    x,
                             gfloat    z);

/**
 * lrg_ocean_get_ground:
 * @self: an #LrgOcean
 * @x: world x
 * @z: world z
 *
 * Returns: world y of the ground
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_ocean_get_ground (LrgOcean *self,
                             gfloat    x,
                             gfloat    z);

/**
 * lrg_ocean_get_foam:
 * @self: an #LrgOcean
 * @x: world x
 * @z: world z
 *
 * Returns: how white the surface is there, 0 to 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_ocean_get_foam (LrgOcean *self,
                           gfloat    x,
                           gfloat    z);

/**
 * lrg_ocean_add_foam:
 * @self: an #LrgOcean
 * @x: world x
 * @z: world z
 * @radius: metres
 * @amount: 0 to 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_add_foam (LrgOcean *self,
                         gfloat    x,
                         gfloat    z,
                         gfloat    radius,
                         gfloat    amount);

/**
 * lrg_ocean_set_murk:
 * @self: an #LrgOcean
 * @algae: chlorophyll, mg/m3: 0.05 in the clear blue of the tropics, 1 off a
 *   coast, 10 and more in a green bay
 * @sediment: g/m3 of sand and mud: 0 far out, 1 at a coast, 50 in a river's mouth
 *
 * What is in the water and makes it dim: it takes light and throws it about.
 * 0.1 and 0 by default.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_set_murk (LrgOcean *self,
                         gfloat    algae,
                         gfloat    sediment);

/**
 * lrg_ocean_get_optics:
 * @self: an #LrgOcean
 * @out_absorb: (out caller-allocates) (array fixed-size=3) (optional): what is
 *   taken of red, green and blue light (650, 550 and 450 nm), 1/m
 * @out_scatter: (out caller-allocates) (array fixed-size=3) (optional): what is
 *   thrown about, 1/m
 * @out_fade: (out caller-allocates) (array fixed-size=3) (optional): how daylight
 *   fades with depth, 1/m
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_get_optics (LrgOcean *self,
                           gfloat   *out_absorb,
                           gfloat   *out_scatter,
                           gfloat   *out_fade);

/**
 * lrg_ocean_get_sight:
 * @self: an #LrgOcean
 *
 * Returns: metres one can see sideways under water: where a black thing has 2 % of
 *   its contrast left (Zaneveld and Pegau 2003)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_ocean_get_sight (LrgOcean *self);

/**
 * lrg_ocean_update_surface:
 * @self: an #LrgOcean
 * @surface: what is drawn
 * @eye: (array fixed-size=3): the camera
 * @quality: 0 to 1: how fine the net of the surface is
 *
 * Gives @surface the water as it is now, out to the horizon and in the same
 * waves that bodies ride on.  Then draw it like any other.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_update_surface (LrgOcean        *self,
                               LrgWaterSurface *surface,
                               const gfloat    *eye,
                               gfloat           quality);

G_END_DECLS
