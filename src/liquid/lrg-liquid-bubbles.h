/* lrg-liquid-bubbles.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidBubbles: gas that rises through liquid at the speed its size gives
 * it, grows on the way, and leaves at the top: a diver's breath, a leak, a
 * pot that boils.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-liquid.h"
#include "lrg-liquid-field.h"
#include "lrg-liquid-sound.h"

G_BEGIN_DECLS

#define LRG_TYPE_LIQUID_BUBBLES (lrg_liquid_bubbles_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLiquidBubbles, lrg_liquid_bubbles, LRG, LIQUID_BUBBLES, GObject)

/**
 * lrg_liquid_bubbles_new:
 * @liquid: (nullable): what they rise in, %NULL for water
 * @field: where it stands
 * @max_bubbles: the most there will be
 * @seed: the same seed gives the same bubbles
 *
 * Returns: (transfer full): a new #LrgLiquidBubbles
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidBubbles * lrg_liquid_bubbles_new (const LrgLiquid *liquid,
                                           LrgLiquidField  *field,
                                           guint            max_bubbles,
                                           guint32          seed);

/**
 * lrg_liquid_bubbles_add:
 * @self: an #LrgLiquidBubbles
 * @point: (array fixed-size=3): where
 * @spread: over how wide a circle, m
 * @volume: m3 of gas there
 * @diameter: of the bubbles it comes in, m
 *
 * Lets gas into the liquid.
 *
 * Returns: how many bubbles were made
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_bubbles_add (LrgLiquidBubbles *self,
                              const gfloat     *point,
                              gfloat            spread,
                              gfloat            volume,
                              gfloat            diameter);

/**
 * lrg_liquid_bubbles_set_boiling:
 * @self: an #LrgLiquidBubbles
 * @point: (array fixed-size=3): the middle of the hot bottom
 * @radius: how wide it is, m
 * @mass: kg of liquid that are heated
 * @temperature: of it now, K
 * @power: W, 0 to take the fire away
 *
 * Heats liquid from below.  At its boiling point, which depends on
 * @pressure of lrg_liquid_bubbles_advance(), what more heat comes in makes
 * vapour in bubbles as large as Fritz's law has them leave a surface.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_bubbles_set_boiling (LrgLiquidBubbles *self,
                                     const gfloat     *point,
                                     gfloat            radius,
                                     gfloat            mass,
                                     gfloat            temperature,
                                     gfloat            power);

/**
 * lrg_liquid_bubbles_get_temperature:
 * @self: an #LrgLiquidBubbles
 *
 * Returns: K, of the liquid that is heated
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_bubbles_get_temperature (LrgLiquidBubbles *self);

/**
 * lrg_liquid_bubbles_set_sound:
 * @self: an #LrgLiquidBubbles
 * @sound: (nullable): hears each bubble that leaves the liquid
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_bubbles_set_sound (LrgLiquidBubbles *self,
                                   LrgLiquidSound   *sound);

/**
 * lrg_liquid_bubbles_advance:
 * @self: an #LrgLiquidBubbles
 * @dt: seconds
 * @pressure: of the air above, Pa
 * @out_gas: (out) (optional): m3 of gas that came out at the top, at
 *   @pressure
 * @out_steam: (out) (optional): kg of vapour that came out
 *
 * Lets them rise.  What comes out is for whatever moves the air.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_bubbles_advance (LrgLiquidBubbles *self,
                                 gfloat            dt,
                                 gfloat            pressure,
                                 gdouble          *out_gas,
                                 gdouble          *out_steam);

/**
 * lrg_liquid_bubbles_get:
 * @self: an #LrgLiquidBubbles
 * @out_n: (out): floats
 *
 * The bubbles, to draw them: x, y, z and diameter each.
 *
 * Returns: (transfer none) (array length=out_n): valid until the next call
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_liquid_bubbles_get (LrgLiquidBubbles *self,
                                       guint            *out_n);

G_END_DECLS
