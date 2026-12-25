/* lrg-vehicle-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVehicleComponent ("vehicle3d"): an entity of a level that drives as an LrgVehicle.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-vehicle.h"

G_BEGIN_DECLS

#define LRG_TYPE_VEHICLE_COMPONENT (lrg_vehicle_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVehicleComponent, lrg_vehicle_component, LRG, VEHICLE_COMPONENT, LrgComponent)

/**
 * lrg_vehicle_component_new:
 *
 * Its entity drives along its own +Z, level, by the simple rules of #LrgVehicle.  Give
 * it a kinematic #LrgRigidBodyComponent, so that things can stand on it and be pushed.
 *
 * With an #LrgWeightComponent for which weight is on it weighs what it is made of, and
 * all that stands on it, lies below it in the tree of entities with a weight but no body
 * of its own, or is filled into it, is a load: it takes longer to get going and to stop.
 *
 * Returns: (transfer full): a new #LrgVehicleComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleComponent * lrg_vehicle_component_new (void);

/**
 * lrg_vehicle_component_get_vehicle:
 * @self: an #LrgVehicleComponent
 *
 * Returns: (transfer none): what drives, for everything the properties do not say
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgVehicle * lrg_vehicle_component_get_vehicle (LrgVehicleComponent *self);

/**
 * lrg_vehicle_component_get_load:
 * @self: an #LrgVehicleComponent
 *
 * Returns: what it carries, kg; 0 while weight is off for it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_vehicle_component_get_load (LrgVehicleComponent *self);

G_END_DECLS
