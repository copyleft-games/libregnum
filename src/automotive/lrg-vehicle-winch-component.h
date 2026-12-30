/* lrg-vehicle-winch-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVehicleWinchComponent: `vehicle-winch3d` in levels.
 * docs/modules/automotive/towing.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-winch.h"

G_BEGIN_DECLS

#define LRG_TYPE_VEHICLE_WINCH_COMPONENT (lrg_vehicle_winch_component_get_type ())

/**
 * LrgVehicleWinchComponent:
 *
 * `vehicle-winch3d` in levels: a winch on a vehicle, or on anything that has a body. Its rope
 * leads from its entity to another one or to a place in the level. Where the vehicle has the
 * system `car-electric`, it takes its current from there.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVehicleWinchComponent, lrg_vehicle_winch_component, LRG, VEHICLE_WINCH_COMPONENT, LrgComponent)

/**
 * lrg_vehicle_winch_component_new:
 *
 * Returns: (transfer full): a new #LrgVehicleWinchComponent
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleWinchComponent * lrg_vehicle_winch_component_new (void);

/**
 * lrg_vehicle_winch_component_get_winch:
 * @self: an #LrgVehicleWinchComponent
 *
 * Returns: (transfer none) (nullable): the winch, or %NULL before the first step and for
 *   properties that cannot be
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgWinch * lrg_vehicle_winch_component_get_winch (LrgVehicleWinchComponent *self);

G_END_DECLS
