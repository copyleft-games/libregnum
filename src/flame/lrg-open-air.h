/* lrg-open-air.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/**
 * LRG_FLAME_SYSTEM_AIR_OUTDOORS:
 *
 * The switch for oxygen in the open.  Off: outside of rooms there is always enough, as before
 * 0.54.  Rooms have theirs without it.
 *
 * Since: 0.54
 */
#define LRG_FLAME_SYSTEM_AIR_OUTDOORS "air-outdoors"

/**
 * LRG_OPEN_AIR_MOST:
 *
 * How many pockets there are at most; more are joined to those beside them.
 *
 * Since: 0.54
 */
#define LRG_OPEN_AIR_MOST 64

#define LRG_TYPE_OPEN_AIR (lrg_open_air_get_type ())

/**
 * LrgOpenAir:
 *
 * Air in the open that has lost its oxygen: behind a fire, where a charge went off, where carbon
 * dioxide was blown.  Each such pocket is a round cloud that is thickest in its middle; it drifts
 * with the wind, rises while it is hot, and mixes with what is round it until nothing is left.
 * An #LrgSimStateful.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgOpenAir, lrg_open_air, LRG, OPEN_AIR, GObject)

/**
 * lrg_open_air_new:
 *
 * Returns: (transfer full): air that has all of its oxygen
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
LrgOpenAir * lrg_open_air_new (void);

/**
 * lrg_open_air_of:
 * @world: a level
 *
 * That of a level, which fires and charges of it use while `air-outdoors` is on.  It steps by
 * itself when it is asked.
 *
 * Returns: (transfer none): the air
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
LrgOpenAir * lrg_open_air_of (LrgWorld3D *world);

/**
 * lrg_open_air_take:
 * @self: an #LrgOpenAir
 * @point: (array fixed-size=3): m
 * @radius: m, how large the cloud is at first
 * @volume: m3 of air that has no oxygen any more, or gas that came in its place
 * @rise: m/s with which it goes up at first
 *
 * Takes the oxygen out of air.  A kg of oxygen is in 3.6 m3 of air; the gas of a kg of TNT and
 * the oxygen that this takes are about 3 m3.  Where more is asked for than there is, the cloud
 * is made larger.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_open_air_take (LrgOpenAir   *self,
                        const gfloat *point,
                        gdouble       radius,
                        gdouble       volume,
                        gdouble       rise);

/**
 * lrg_open_air_get_share:
 * @self: an #LrgOpenAir
 * @point: (array fixed-size=3): m
 *
 * Returns: the oxygen there, 1 for as much as air has
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_open_air_get_share (LrgOpenAir   *self,
                                const gfloat *point);

/**
 * lrg_open_air_get_missing:
 * @self: an #LrgOpenAir
 *
 * Returns: m3 of air without oxygen that there still are; it stays the same until a cloud is
 *   thinner than a two-hundredth and is forgotten
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_open_air_get_missing (LrgOpenAir *self);

/**
 * lrg_open_air_get_count:
 * @self: an #LrgOpenAir
 *
 * Returns: how many clouds there are
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
guint lrg_open_air_get_count (LrgOpenAir *self);

/**
 * lrg_open_air_step:
 * @self: an #LrgOpenAir
 * @wind: (array fixed-size=3): m/s
 * @dt: s
 *
 * Moves and thins the clouds.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_open_air_step (LrgOpenAir   *self,
                        const gfloat *wind,
                        gdouble       dt);

G_END_DECLS
