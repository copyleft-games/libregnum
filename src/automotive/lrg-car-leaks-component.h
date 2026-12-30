/* lrg-car-leaks-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarLeaksComponent: what runs out of a vehicle makes puddles below it.
 *
 * docs/modules/automotive/brakes.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_CAR_LEAKS_COMPONENT (lrg_car_leaks_component_get_type ())

/**
 * LrgCarLeaksComponent:
 *
 * `car-leaks3d` in levels, on the entity of a #LrgMotorVehicleComponent or on one below
 * it. It gives the vehicle a #LrgCarLeaks, in which its systems report what runs out, and
 * lets that fall in drops onto what is below. Drops that land in a puddle of the same
 * liquid make it larger; a vehicle that drives leaves a trail of small ones.
 *
 * They are only looks: they never change what the vehicle does, and no save has them.
 * With #LrgCarLeaksComponent:burns, fuel and oil among them can also burn.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCarLeaksComponent, lrg_car_leaks_component, LRG, CAR_LEAKS_COMPONENT, LrgComponent)

/**
 * lrg_car_leaks_component_new:
 *
 * Returns: (transfer full): a new #LrgCarLeaksComponent
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarLeaksComponent * lrg_car_leaks_component_new (void);

/**
 * lrg_car_leaks_component_get_n_puddles:
 * @self: an #LrgCarLeaksComponent
 *
 * Returns: how many puddles there are, at most #LrgCarLeaksComponent:max-puddles
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
guint lrg_car_leaks_component_get_n_puddles (LrgCarLeaksComponent *self);

/**
 * lrg_car_leaks_component_get_puddle:
 * @self: an #LrgCarLeaksComponent
 * @index: which, the oldest first
 * @out_liquid: (out) (optional) (transfer none): the preset of #LrgLiquid
 * @out_position: (out caller-allocates) (optional) (array fixed-size=3): its middle in the
 *   world, in m
 * @out_radius: (out) (optional): m
 * @out_litres: (out) (optional): what is in it
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_leaks_component_get_puddle (LrgCarLeaksComponent  *self,
                                             guint                  index,
                                             const gchar          **out_liquid,
                                             gfloat                *out_position,
                                             gfloat                *out_radius,
                                             gdouble               *out_litres);

/**
 * lrg_car_leaks_component_light:
 * @self: an #LrgCarLeaksComponent
 * @position: (array fixed-size=3): where a spark or a match is, in the world, in m
 * @radius: m around it, not less than 0
 *
 * Sets light to the puddles of fuel and oil that reach there.  They burn while the level has
 * an #LrgFireSystem.  A fire of the level lights them by itself.  Does nothing without
 * #LrgCarLeaksComponent:burns.  Call it on the fixed step.
 *
 * Returns: how many puddles it lit
 *
 * Since: 0.50.1
 */
LRG_AVAILABLE_IN_ALL
guint lrg_car_leaks_component_light (LrgCarLeaksComponent *self,
                                     const gfloat         *position,
                                     gfloat                radius);

/**
 * lrg_car_leaks_component_get_n_burning:
 * @self: an #LrgCarLeaksComponent
 *
 * Returns: how many of its puddles burn
 *
 * Since: 0.50.1
 */
LRG_AVAILABLE_IN_ALL
guint lrg_car_leaks_component_get_n_burning (LrgCarLeaksComponent *self);

/**
 * lrg_car_leaks_component_clear:
 * @self: an #LrgCarLeaksComponent
 *
 * Takes all puddles away.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_leaks_component_clear (LrgCarLeaksComponent *self);

G_END_DECLS
