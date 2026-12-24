/* lrg-liquid-bubbles-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidBubblesComponent: air that comes out under a liquid, or a fire
 * below it: bubbles that rise, are seen and heard, and steam over it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"
#include "lrg-liquid-bubbles.h"

G_BEGIN_DECLS

#define LRG_TYPE_LIQUID_BUBBLES_COMPONENT (lrg_liquid_bubbles_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLiquidBubblesComponent, lrg_liquid_bubbles_component, LRG, LIQUID_BUBBLES_COMPONENT, LrgComponent)

/**
 * lrg_liquid_bubbles_component_new:
 * @rate: m3 of air a second at the entity, or 0
 * @power: watts that heat the liquid over the entity, or 0
 *
 * Bubbles in the liquids of the level that bodies float in: those of
 * #LrgLiquidComponent, #LrgLiquidParticlesComponent and #LrgWaterComponent.
 *
 * Returns: (transfer full): a new #LrgLiquidBubblesComponent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidBubblesComponent * lrg_liquid_bubbles_component_new (gfloat rate,
                                                              gfloat power);

/**
 * lrg_liquid_bubbles_component_get_bubbles:
 * @self: an #LrgLiquidBubblesComponent
 *
 * Returns: (transfer none) (nullable): the bubbles, %NULL before the first step
 *   in a level
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidBubbles * lrg_liquid_bubbles_component_get_bubbles (LrgLiquidBubblesComponent *self);

/**
 * lrg_liquid_bubbles_component_get_steam:
 * @self: an #LrgLiquidBubblesComponent
 *
 * Returns: kilograms of vapour that have come out so far
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_liquid_bubbles_component_get_steam (LrgLiquidBubblesComponent *self);

G_END_DECLS
