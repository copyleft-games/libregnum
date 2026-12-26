/* lrg-coat-water-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCoatWaterComponent: the coat of a thing in a level gets wet and dry, where the part
 * "coats" is on.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../substance/lrg-coat-water.h"

G_BEGIN_DECLS

#define LRG_TYPE_COAT_WATER_COMPONENT (lrg_coat_water_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCoatWaterComponent, lrg_coat_water_component, LRG, COAT_WATER_COMPONENT, LrgComponent)

/**
 * lrg_coat_water_component_new:
 * @material: (nullable): what the coat is made of, such as `dog-coat`
 *
 * Beside the mesh of a body and a `groom3d` with its coat.  It hangs into any
 * `liquid3d`, dries in the air of an `air-flow3d` or in the weather of a
 * `condition-world3d`, gives its water to the beads of a `surface-drops3d` and its
 * weight to a `weight3d` that are there.  Nothing happens until the part `coats` is on.
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgCoatWaterComponent * lrg_coat_water_component_new (const gchar *material);

/**
 * lrg_coat_water_component_get_water:
 * @self: an #LrgCoatWaterComponent
 *
 * Returns: (transfer none) (nullable): what is known of the coat; %NULL before the first
 *   update, and while the part `coats` is off
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgCoatWater * lrg_coat_water_component_get_water (LrgCoatWaterComponent *self);

/**
 * lrg_coat_water_component_splash:
 * @self: an #LrgCoatWaterComponent
 * @position: (array fixed-size=3): where, in the world
 * @radius: of the patch, m
 * @amount: kg of water
 * @speed: m/s it comes with
 *
 * lrg_coat_water_splash() at a place in the world.
 *
 * Returns: kg that went in
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_water_component_splash (LrgCoatWaterComponent *self,
                                         const gfloat          *position,
                                         gdouble                radius,
                                         gdouble                amount,
                                         gdouble                speed);

/**
 * lrg_coat_water_component_shake:
 * @self: an #LrgCoatWaterComponent
 *
 * The animal shakes itself, as fast as one of its #LrgCoatWaterComponent:body-mass
 * does.
 *
 * Returns: kg that flew off
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coat_water_component_shake (LrgCoatWaterComponent *self);

G_END_DECLS
