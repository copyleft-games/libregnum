/* lrg-melt-pool.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMeltPool: what has melted off a thing and lies below it: it spreads, burns on or
 * sets.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-heating.h"
#include "lrg-substance.h"

G_BEGIN_DECLS

#define LRG_TYPE_MELT_POOL (lrg_melt_pool_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMeltPool, lrg_melt_pool, LRG, MELT_POOL, GObject)

/**
 * lrg_melt_pool_new:
 * @substance: (transfer none): what has melted
 * @most_area: m2 that there is room for: a tray; 0 for a floor without rims
 *
 * An empty pool.  What is in it is an #LrgHeating of a plate, which dries, burns, chars and
 * sets by its own numbers and settings; the pool adds how wide it is.  Liquid runs apart
 * under its weight as fast as its viscosity (Huppert 1982) and its mass let it, until it is
 * as thin as its surface tension leaves it, some 9 mm for aluminium and 3 for plastic, or
 * has set.
 *
 * Returns: (transfer full): a new #LrgMeltPool
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgMeltPool * lrg_melt_pool_new (LrgSubstance *substance,
                                 gdouble       most_area);

/**
 * lrg_melt_pool_set_settings:
 * @self: an #LrgMeltPool
 * @settings: (nullable): as for lrg_heating_set_settings()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_melt_pool_set_settings (LrgMeltPool       *self,
                                 LrgAgeingSettings *settings);

/**
 * lrg_melt_pool_add:
 * @self: an #LrgMeltPool
 * @mass: kg, as lrg_heating_take_melt() gives it, times the area of the thing
 * @temperature: of that, in kelvin
 * @burning: whether it comes down in flames, or something near burns, that lights it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_melt_pool_add (LrgMeltPool *self,
                        gdouble      mass,
                        gdouble      temperature,
                        gboolean     burning);

/**
 * lrg_melt_pool_set_around:
 * @self: an #LrgMeltPool
 * @above: what is over it
 * @floor: K, of the floor under it
 * @conducts: W/(m2 K) into the floor: 50 for stone after a while, 10 for wood, 1000 for a
 *   sheet of steel that hangs in the air
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_melt_pool_set_around (LrgMeltPool       *self,
                               const LrgHeatFace *above,
                               gdouble            floor,
                               gdouble            conducts);

/**
 * lrg_melt_pool_advance:
 * @self: an #LrgMeltPool
 * @dt: seconds; any
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_melt_pool_advance (LrgMeltPool *self,
                            gdouble      dt);

/**
 * lrg_melt_pool_get_heating:
 * @self: an #LrgMeltPool
 *
 * For a square metre of it: how warm it is, whether it burns, its books.  With
 * lrg_melt_pool_get_area() it can be joined to a room (lrg_heating_join_air()).
 *
 * Returns: (transfer none) (nullable): what is in it; %NULL while nothing ever was
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgHeating * lrg_melt_pool_get_heating (LrgMeltPool *self);

/**
 * lrg_melt_pool_get_area:
 * @self: an #LrgMeltPool
 *
 * Returns: m2 that it covers
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_melt_pool_get_area (LrgMeltPool *self);

/**
 * lrg_melt_pool_get_depth:
 * @self: an #LrgMeltPool
 *
 * Returns: m that it is deep
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_melt_pool_get_depth (LrgMeltPool *self);

/**
 * lrg_melt_pool_get_mass:
 * @self: an #LrgMeltPool
 * @out_poured: (out) (optional): kg that ever came into it
 *
 * Returns: kg that are there, with char and ash
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_melt_pool_get_mass (LrgMeltPool *self,
                                gdouble     *out_poured);

/**
 * lrg_melt_pool_save:
 * @self: an #LrgMeltPool
 *
 * Returns: (transfer full): its state as a text for lrg_melt_pool_load()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_melt_pool_save (LrgMeltPool *self);

/**
 * lrg_melt_pool_load:
 * @self: an #LrgMeltPool of the same material
 * @text: what lrg_melt_pool_save() gave
 *
 * Returns: %FALSE, and nothing is changed, when @text is no such text
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_melt_pool_load (LrgMeltPool *self,
                             const gchar *text);

G_END_DECLS
