/* lrg-motor-vehicle-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMotorVehicleComponent: a vehicle in a level.  LrgDriveSurfaceComponent: what it
 * drives on.
 *
 * docs/modules/automotive/component.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-motor-vehicle.h"
#include "lrg-motor-vehicle-def.h"
#include "lrg-vehicle-systems.h"

G_BEGIN_DECLS

#define LRG_TYPE_MOTOR_VEHICLE_COMPONENT (lrg_motor_vehicle_component_get_type ())

/**
 * LrgMotorVehicleComponent:
 *
 * `motor-vehicle3d` in levels, on an entity with a dynamic #LrgRigidBodyComponent and its
 * colliders. It gives the body the mass that is in the vehicle's file and puts it on
 * wheels. Entities below it that are named `hub-front-left`, `wheel-front-left` and so on
 * move as its wheels do.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMotorVehicleComponent, lrg_motor_vehicle_component, LRG, MOTOR_VEHICLE_COMPONENT, LrgComponent)

/**
 * lrg_motor_vehicle_component_new:
 *
 * Returns: (transfer full): a new #LrgMotorVehicleComponent
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgMotorVehicleComponent * lrg_motor_vehicle_component_new (void);

/**
 * lrg_motor_vehicle_component_get_vehicle:
 * @self: an #LrgMotorVehicleComponent
 *
 * The vehicle itself, for its wheels, engine, gearbox and readings. Drive it with the
 * properties of @self and not with lrg_motor_vehicle_set_controls(): @self sets those in
 * each step.
 *
 * Returns: (transfer none) (nullable): it, or %NULL without a file that can be read
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgMotorVehicle * lrg_motor_vehicle_component_get_vehicle (LrgMotorVehicleComponent *self);

/**
 * lrg_motor_vehicle_component_get_def:
 * @self: an #LrgMotorVehicleComponent
 *
 * Returns: (transfer none) (nullable): what its file says
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgMotorVehicleDef * lrg_motor_vehicle_component_get_def (LrgMotorVehicleComponent *self);

/**
 * lrg_motor_vehicle_component_set_def:
 * @self: an #LrgMotorVehicleComponent
 * @def: (nullable): a vehicle
 *
 * Makes it another vehicle, without a file. It begins anew.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_component_set_def (LrgMotorVehicleComponent *self,
                                          LrgMotorVehicleDef       *def);

#define LRG_TYPE_DRIVE_SURFACE_COMPONENT (lrg_drive_surface_component_get_type ())

/**
 * LrgDriveSurfaceComponent:
 *
 * `drive-surface3d` in levels: how the ground grips. On the entity of a body, or on one
 * above it, whose nearest counts. Ground without one is dry asphalt.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDriveSurfaceComponent, lrg_drive_surface_component, LRG, DRIVE_SURFACE_COMPONENT, LrgComponent)

/**
 * lrg_drive_surface_component_new:
 *
 * Returns: (transfer full): a new #LrgDriveSurfaceComponent
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgDriveSurfaceComponent * lrg_drive_surface_component_new (void);

G_END_DECLS
