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
#include "lrg-crumple.h"
#include "lrg-occupant.h"
#include "lrg-car-state.h"
#include "lrg-motor-vehicle.h"
#include "lrg-motor-vehicle-def.h"
#include "lrg-vehicle-systems.h"
#include "lrg-vehicle-setup.h"

G_BEGIN_DECLS

#define LRG_TYPE_SNOW_CHAINS (lrg_snow_chains_get_type ())

/**
 * LrgSnowChains:
 * @LRG_SNOW_CHAINS_NONE: on no wheel
 * @LRG_SNOW_CHAINS_DRIVEN: on those that the engine drives
 * @LRG_SNOW_CHAINS_ALL: on all
 *
 * On which wheels of a vehicle snow chains lie.
 *
 * Since: 0.50
 */
typedef enum
{
	LRG_SNOW_CHAINS_NONE,
	LRG_SNOW_CHAINS_DRIVEN,
	LRG_SNOW_CHAINS_ALL
} LrgSnowChains;

LRG_AVAILABLE_IN_ALL
GType lrg_snow_chains_get_type (void) G_GNUC_CONST;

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
 * Returns: (transfer none) (nullable): what its file says, with its setup if it has one
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgMotorVehicleDef * lrg_motor_vehicle_component_get_def (LrgMotorVehicleComponent *self);

/**
 * lrg_motor_vehicle_component_get_setup:
 * @self: an #LrgMotorVehicleComponent
 *
 * Returns: (transfer none) (nullable): what is set otherwise on it than its file says, to be
 *   copied before it is changed, or %NULL
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleSetup * lrg_motor_vehicle_component_get_setup (LrgMotorVehicleComponent *self);

/**
 * lrg_motor_vehicle_component_set_setup:
 * @self: an #LrgMotorVehicleComponent
 * @setup: (nullable): a setup, which is copied, or %NULL for the vehicle as its file has it
 * @error: (nullable): return location for a #GError
 *
 * Sets it up, also while it drives: speed, revs, fuel, wear and damage stay. Tires are filled
 * anew when their pressure is another. States and saves of it hold the setup.
 *
 * Returns: %FALSE with an error of %LRG_VEHICLE_SETUP_ERROR, and then nothing is changed
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_component_set_setup (LrgMotorVehicleComponent  *self,
                                                LrgVehicleSetup           *setup,
                                                GError                   **error);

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

/**
 * lrg_motor_vehicle_component_get_system:
 * @self: an #LrgMotorVehicleComponent
 * @name: a system, as %LRG_VEHICLE_SYSTEM_BRAKE_FLUID
 *
 * The object that works out a system of this car. Two systems may be one object.
 *
 * Returns: (transfer none) (nullable): it, or %NULL while the system is off and for those
 *   that have no object of their own
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
GObject * lrg_motor_vehicle_component_get_system (LrgMotorVehicleComponent *self,
                                                  const gchar              *name);

/**
 * lrg_motor_vehicle_component_get_switches:
 * @self: an #LrgMotorVehicleComponent
 * @out: (out caller-allocates): where to put them
 *
 * What the driver has switched on.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_component_get_switches (LrgMotorVehicleComponent *self,
                                               LrgCarSwitches           *out);

/**
 * lrg_motor_vehicle_component_set_switches:
 * @self: an #LrgMotorVehicleComponent
 * @switches: what the driver switches on; numbers out of range are taken as the nearest
 *
 * The same as the properties, all at once.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_component_set_switches (LrgMotorVehicleComponent *self,
                                               const LrgCarSwitches     *switches);

/**
 * lrg_motor_vehicle_component_read_car:
 * @self: an #LrgMotorVehicleComponent
 * @out: (out caller-allocates): where to put it
 *
 * All that gauges show, also of systems that are off.
 *
 * Returns: %FALSE without a vehicle, and then all of @out is 0
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_component_read_car (LrgMotorVehicleComponent *self,
                                               LrgCarReading            *out);

/**
 * lrg_motor_vehicle_component_list_faults:
 * @self: an #LrgMotorVehicleComponent
 *
 * What can break in this vehicle: `cooling/hose`, `brakes/front-left`, `tires/rear-right`,
 * `electric/fuse:horn`. Only systems that are on have any.
 *
 * Returns: (transfer full) (array zero-terminated=1): the names
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_motor_vehicle_component_list_faults (LrgMotorVehicleComponent *self);

/**
 * lrg_motor_vehicle_component_get_fault:
 * @self: an #LrgMotorVehicleComponent
 * @name: one of lrg_motor_vehicle_component_list_faults()
 *
 * Returns: 0 as new to 1 as bad as it gets, whoever or whatever did it; 0 for what this
 *   vehicle does not have
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_motor_vehicle_component_get_fault (LrgMotorVehicleComponent *self,
                                               const gchar              *name);

/**
 * lrg_motor_vehicle_component_set_fault:
 * @self: an #LrgMotorVehicleComponent
 * @name: one of lrg_motor_vehicle_component_list_faults()
 * @amount: 0 puts in a new one, 1 is as bad as it gets: a line that is cut, a tire that
 *   bursts, a bearing that is gone
 * @error: (nullable): return location for a #GError
 *
 * What runs out meanwhile is not filled in again by an @amount of 0, but for brake lines
 * and tires, which come full. Electric things are whole below 0.5 and broken from there on.
 *
 * Returns: %FALSE with %LRG_MOTOR_VEHICLE_ERROR_VALUE when there is no such thing, its
 *   system is off, or @amount is out of range
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_component_set_fault (LrgMotorVehicleComponent  *self,
                                                const gchar               *name,
                                                gdouble                    amount,
                                                GError                   **error);

/**
 * lrg_motor_vehicle_component_repair:
 * @self: an #LrgMotorVehicleComponent
 *
 * Mends all of these, makes a frame straight that crumpled, and fills up coolant, oil, brake
 * fluid and tires. Fuel stays as it is.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_vehicle_component_repair (LrgMotorVehicleComponent *self);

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

/**
 * lrg_motor_vehicle_component_get_crumple:
 * @self: an #LrgMotorVehicleComponent
 *
 * The frame that yields in a crash, to see how it is bent.  Do not step it: its crash does.
 *
 * Returns: (transfer none) (nullable): it, or %NULL while its system is off
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgCrumple * lrg_motor_vehicle_component_get_crumple (LrgMotorVehicleComponent *self);

/**
 * lrg_motor_vehicle_component_open_door:
 * @self: an #LrgMotorVehicleComponent
 * @name: `door-left`, `door-right`, `door-rear-left`, `door-rear-right`, `bonnet` or `boot`,
 *   which is also the name of its entity
 * @how_far: 0 shut to 1 open
 *
 * It takes a second. Air blows in where a door is open. A model without that entity has the
 * same door, only unseen.
 *
 * Returns: %FALSE when it is jammed, there is no such door, or @how_far is out of range
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_component_open_door (LrgMotorVehicleComponent *self,
                                                const gchar              *name,
                                                gdouble                   how_far);

/**
 * lrg_motor_vehicle_component_get_door:
 * @self: an #LrgMotorVehicleComponent
 * @name: as for lrg_motor_vehicle_component_open_door()
 *
 * Returns: how far it is open now, 0 to 1
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_motor_vehicle_component_get_door (LrgMotorVehicleComponent *self,
                                              const gchar              *name);

/**
 * lrg_motor_vehicle_component_is_jammed:
 * @self: an #LrgMotorVehicleComponent
 * @name: as for lrg_motor_vehicle_component_open_door()
 *
 * Whether a crash has jammed it: its fault `body/NAME` is at one half or more. It stays as
 * it is then, shut or open.
 *
 * Returns: %FALSE also while the system `crumple` is off
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_component_is_jammed (LrgMotorVehicleComponent *self,
                                                const gchar              *name);

/**
 * lrg_motor_vehicle_component_is_crashing:
 * @self: an #LrgMotorVehicleComponent
 *
 * Returns: whether its frame is bending now
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_vehicle_component_is_crashing (LrgMotorVehicleComponent *self);

/**
 * lrg_motor_vehicle_component_get_occupant:
 * @self: an #LrgMotorVehicleComponent
 * @seat: which seat
 *
 * Who sits there, to see where they are thrown and what they suffer. Do not step it: the car
 * does.
 *
 * Returns: (transfer none) (nullable): it, or %NULL while nobody is there or the system is off
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgOccupant * lrg_motor_vehicle_component_get_occupant (LrgMotorVehicleComponent *self,
                                                       LrgOccupantSeat           seat);

G_END_DECLS
