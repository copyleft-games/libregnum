/* lrg-vehicle-systems.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Which systems of a vehicle are simulated.
 *
 * docs/modules/automotive/systems.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../substance/lrg-substance-parts.h"

G_BEGIN_DECLS

/**
 * LRG_VEHICLE_SYSTEM_FUEL:
 *
 * The tank gets empty. Off: the engine never lacks fuel.
 *
 * Since: 0.46
 */
#define LRG_VEHICLE_SYSTEM_FUEL "fuel"

/**
 * LRG_VEHICLE_SYSTEM_TIRE_WEAR:
 *
 * Tires lose their tread. Off: they stay as they are.
 *
 * Since: 0.46
 */
#define LRG_VEHICLE_SYSTEM_TIRE_WEAR "tire-wear"

/**
 * LRG_VEHICLE_SYSTEM_TIRE_HEAT:
 *
 * Tires get warm, and grip by it. Off: they are always as warm as they like best.
 *
 * Since: 0.46
 */
#define LRG_VEHICLE_SYSTEM_TIRE_HEAT "tire-heat"

/**
 * LRG_VEHICLE_SYSTEM_GROUND:
 *
 * Wheels sink into an #LrgGroundComponent. Off: it is hard for them. Such ground is only
 * there when a level has it, so this is on until somebody says no.
 *
 * Since: 0.47
 */
#define LRG_VEHICLE_SYSTEM_GROUND "ground"

/**
 * LRG_VEHICLE_SYSTEM_ELECTRIC:
 *
 * Battery, alternator, wires and fuses. Off: lamps, horn and starter just work.
 *
 * Since: 0.48
 */
#define LRG_VEHICLE_SYSTEM_ELECTRIC "car-electric"

/**
 * LRG_VEHICLE_SYSTEM_BRAKE_FLUID:
 *
 * Pedal, circuits and lines with fluid that can leak. Off: the pedal brakes directly.
 *
 * Since: 0.48
 */
#define LRG_VEHICLE_SYSTEM_BRAKE_FLUID "brake-fluid"

/**
 * LRG_VEHICLE_SYSTEM_BRAKE_HEAT:
 *
 * Brakes get hot and fade. Off: never.
 *
 * Since: 0.48
 */
#define LRG_VEHICLE_SYSTEM_BRAKE_HEAT "brake-heat"

/**
 * LRG_VEHICLE_SYSTEM_TIRE_AIR:
 *
 * Tires lose air, burst and are pumped up. Off: they keep the pressure of the file.
 *
 * Since: 0.48
 */
#define LRG_VEHICLE_SYSTEM_TIRE_AIR "tire-air"

/**
 * LRG_VEHICLE_SYSTEM_COOLING:
 *
 * Coolant, radiator, thermostat and fan. Off: the engine is always warm and never too hot.
 *
 * Since: 0.48
 */
#define LRG_VEHICLE_SYSTEM_COOLING "cooling"

/**
 * LRG_VEHICLE_SYSTEM_OIL:
 *
 * Oil that has pressure, gets hot and can be lost. Off: there is always enough.
 *
 * Since: 0.48
 */
#define LRG_VEHICLE_SYSTEM_OIL "oil"

/**
 * LRG_VEHICLE_SYSTEM_WEAR:
 *
 * Clutch, brake pads, belts and the engine wear. Off: they last for ever.
 *
 * Since: 0.48
 */
#define LRG_VEHICLE_SYSTEM_WEAR "mechanical-wear"

/**
 * LRG_VEHICLE_SYSTEM_CABIN:
 *
 * Warmth and moisture inside, heater and air conditioning. Off: there is no climate.
 *
 * Since: 0.48
 */
#define LRG_VEHICLE_SYSTEM_CABIN "cabin"

/**
 * LRG_VEHICLE_SYSTEM_GLASS:
 *
 * Fog, frost, rain and wipers on the panes. Off: they are clear.
 *
 * Since: 0.48
 */
#define LRG_VEHICLE_SYSTEM_GLASS "glass"

/**
 * LRG_VEHICLE_SYSTEM_CRUMPLE:
 *
 * A frame that yields in a crash and takes up its energy. Off: a car is stiff.
 *
 * Since: 0.49
 */
#define LRG_VEHICLE_SYSTEM_CRUMPLE "crumple"

/**
 * LRG_VEHICLE_SYSTEM_OCCUPANTS:
 *
 * People on the front seats are thrown forward in a crash, held by belt and airbag, and what
 * they suffer is measured. Off: the driver is only seen.
 *
 * Since: 0.49
 */
#define LRG_VEHICLE_SYSTEM_OCCUPANTS "occupants"

/**
 * LrgVehiclePreset:
 * @LRG_VEHICLE_PRESET_UNSAID: as the level, the game or the project say; off without them
 * @LRG_VEHICLE_PRESET_SIMPLE: none of the systems
 * @LRG_VEHICLE_PRESET_STANDARD: fuel and tire wear
 * @LRG_VEHICLE_PRESET_FULL: all of them
 *
 * A list of systems with a name.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_VEHICLE_PRESET_UNSAID,
	LRG_VEHICLE_PRESET_SIMPLE,
	LRG_VEHICLE_PRESET_STANDARD,
	LRG_VEHICLE_PRESET_FULL
} LrgVehiclePreset;

#define LRG_TYPE_VEHICLE_PRESET (lrg_vehicle_preset_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_vehicle_preset_get_type (void) G_GNUC_CONST;

/**
 * lrg_vehicle_system_list:
 *
 * Makes the systems known to #LrgSubstanceParts too, so that project files, levels and
 * the editor can name them.
 *
 * Returns: (transfer none) (array zero-terminated=1): the names of all of them
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
const gchar * const * lrg_vehicle_system_list (void);

/**
 * lrg_vehicle_preset_has:
 * @preset: a preset
 * @system: a system
 *
 * Returns: what @preset says about @system
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgSubstanceSwitch lrg_vehicle_preset_has (LrgVehiclePreset  preset,
                                           const gchar      *system);

/**
 * lrg_vehicle_preset_apply:
 * @preset: a preset
 * @parts: where to say it: of the game, a level or a thing
 *
 * Says for each system what @preset has. %LRG_VEHICLE_PRESET_UNSAID takes back what was
 * said there.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_vehicle_preset_apply (LrgVehiclePreset   preset,
                               LrgSubstanceParts *parts);

/**
 * lrg_vehicle_system_is_on:
 * @thing: (nullable): the entity of the vehicle
 * @preset: its preset
 * @system: a system
 *
 * Who is nearest decides: the switches of @thing itself, then @preset, then the entities
 * above, the level, the game, the project file. When nobody says anything it is off, but
 * %LRG_VEHICLE_SYSTEM_GROUND is on: such ground is only where somebody put it.
 *
 * Returns: whether @system is on for @thing
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_system_is_on (GObject          *thing,
                                   LrgVehiclePreset  preset,
                                   const gchar      *system);

G_END_DECLS
