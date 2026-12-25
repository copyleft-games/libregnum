/* lrg-fire-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `fire3d`: something that burns in a level, and the LrgFireSystem of that level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"
#include "lrg-fire-system.h"

G_BEGIN_DECLS

#define LRG_TYPE_FIRE_COMPONENT (lrg_fire_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFireComponent, lrg_fire_component, LRG, FIRE_COMPONENT, LrgComponent)

/**
 * lrg_fire_component_new:
 *
 * `fire3d`: a place that is as hot as "temperature" within "radius" for as long as it is
 * "lit": a brazier, a burner, a pool of oil.  All of them in a level share one
 * #LrgFireSystem, which the first one makes for the destructibles of the level and which
 * steps with it; things that can burn catch fire from it by their #LrgFireProfile, and an
 * `ageing3d` is heated by it where the part "heat" says "fires: 1".  With "air-power" it
 * gives heat and smoke to the rooms of an `air-flow3d` and takes their oxygen.
 *
 * Returns: (transfer full): a new #LrgFireComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFireComponent * lrg_fire_component_new (void);

/**
 * lrg_fire_component_find:
 * @world: a level
 *
 * Returns: (transfer none) (nullable): the fire of a level: that of its `fire3d`, or the
 *   one it was given with lrg_fire_component_share(); %NULL when it has none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFireSystem * lrg_fire_component_find (LrgWorld3D *world);

/**
 * lrg_fire_component_share:
 * @world: a level
 * @fire: (nullable): a fire that the game made and steps itself; %NULL takes it away
 *
 * Tells things of a level of a fire that has no component.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_fire_component_share (LrgWorld3D    *world,
                               LrgFireSystem *fire);

G_END_DECLS
