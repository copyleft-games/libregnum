/* lrg-car-state.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-motor-vehicle.h"

G_BEGIN_DECLS

/**
 * LRG_CAR_WINDOWS:
 *
 * How many side windows can be opened: front left, front right, rear left, rear right.
 *
 * Since: 0.48
 */
#define LRG_CAR_WINDOWS 4

#define LRG_TYPE_CAR_LIGHTS (lrg_car_lights_get_type ())
#define LRG_TYPE_CAR_LOAD (lrg_car_load_get_type ())
#define LRG_TYPE_CAR_WARNING (lrg_car_warning_get_type ())

/**
 * LrgCarLights:
 * @LRG_CAR_LIGHTS_OFF: none
 * @LRG_CAR_LIGHTS_SIDE: small ones at the front, tail lamps, the dials
 * @LRG_CAR_LIGHTS_LOW: and the low beam
 * @LRG_CAR_LIGHTS_HIGH: and the high beam
 *
 * What the light switch is turned to.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_CAR_LIGHTS_OFF,
	LRG_CAR_LIGHTS_SIDE,
	LRG_CAR_LIGHTS_LOW,
	LRG_CAR_LIGHTS_HIGH
} LrgCarLights;

LRG_AVAILABLE_IN_ALL
GType lrg_car_lights_get_type (void) G_GNUC_CONST;

/**
 * LrgCarLoad:
 * @LRG_CAR_LOAD_STARTER: the starter
 * @LRG_CAR_LOAD_SIDE: side and tail lamps, and those of the dials
 * @LRG_CAR_LOAD_LOW: the low beam
 * @LRG_CAR_LOAD_HIGH: the high beam
 * @LRG_CAR_LOAD_BRAKE: brake lamps
 * @LRG_CAR_LOAD_REVERSE: reversing lamps
 * @LRG_CAR_LOAD_LEFT: indicators on the left
 * @LRG_CAR_LOAD_RIGHT: indicators on the right
 * @LRG_CAR_LOAD_HORN: the horn
 * @LRG_CAR_LOAD_WIPERS: the motor of the wipers
 * @LRG_CAR_LOAD_WASHER: the pump of the washer
 * @LRG_CAR_LOAD_BLOWER: the fan of the heater
 * @LRG_CAR_LOAD_COOLING_FAN: the fan behind the radiator
 * @LRG_CAR_LOAD_REAR_HEATER: the wires in the rear window
 * @LRG_CAR_LOAD_COMPRESSOR: that pumps up tires
 * @LRG_CAR_LOAD_FUEL_PUMP: brings the fuel to the engine
 * @LRG_CAR_LOAD_LAST: how many there are
 *
 * What takes current in a car.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_CAR_LOAD_STARTER,
	LRG_CAR_LOAD_SIDE,
	LRG_CAR_LOAD_LOW,
	LRG_CAR_LOAD_HIGH,
	LRG_CAR_LOAD_BRAKE,
	LRG_CAR_LOAD_REVERSE,
	LRG_CAR_LOAD_LEFT,
	LRG_CAR_LOAD_RIGHT,
	LRG_CAR_LOAD_HORN,
	LRG_CAR_LOAD_WIPERS,
	LRG_CAR_LOAD_WASHER,
	LRG_CAR_LOAD_BLOWER,
	LRG_CAR_LOAD_COOLING_FAN,
	LRG_CAR_LOAD_REAR_HEATER,
	LRG_CAR_LOAD_COMPRESSOR,
	LRG_CAR_LOAD_FUEL_PUMP,
	LRG_CAR_LOAD_LAST
} LrgCarLoad;

LRG_AVAILABLE_IN_ALL
GType lrg_car_load_get_type (void) G_GNUC_CONST;

/**
 * LrgCarWarning:
 * @LRG_CAR_WARNING_BATTERY: the battery is not charged
 * @LRG_CAR_WARNING_OIL: the oil has no pressure
 * @LRG_CAR_WARNING_COOLANT: the engine is too hot
 * @LRG_CAR_WARNING_BRAKES: brake fluid is low, a circuit is lost, or the hand brake is on
 * @LRG_CAR_WARNING_TIRES: a tire is low
 * @LRG_CAR_WARNING_FUEL: the tank is nearly empty
 * @LRG_CAR_WARNING_ENGINE: something else is wrong with the engine
 * @LRG_CAR_WARNING_AIDS: a driver aid is at work
 * @LRG_CAR_WARNING_AIR: the air for the brakes of a truck is low
 *
 * Lamps on the dashboard. Each is a bit.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_CAR_WARNING_BATTERY = 1 << 0,
	LRG_CAR_WARNING_OIL = 1 << 1,
	LRG_CAR_WARNING_COOLANT = 1 << 2,
	LRG_CAR_WARNING_BRAKES = 1 << 3,
	LRG_CAR_WARNING_TIRES = 1 << 4,
	LRG_CAR_WARNING_FUEL = 1 << 5,
	LRG_CAR_WARNING_ENGINE = 1 << 6,
	LRG_CAR_WARNING_AIDS = 1 << 7,
	LRG_CAR_WARNING_AIR = 1 << 8
} LrgCarWarning;

LRG_AVAILABLE_IN_ALL
GType lrg_car_warning_get_type (void) G_GNUC_CONST;

typedef struct _LrgCarSwitches LrgCarSwitches;
typedef struct _LrgCarReading  LrgCarReading;
typedef struct _LrgCarLeak     LrgCarLeak;

/**
 * LrgCarSwitches:
 * @lights: the light switch
 * @indicator: -1 left, 1 right, 0 neither
 * @hazard: both sides blink
 * @horn: it is pressed
 * @wipers: 0 off, 1 now and then, 2 slow, 3 fast
 * @washer: water on the windscreen
 * @blower: 0 to 1, the fan of the heater
 * @warmth: 0 to 1, how much of its air goes through the heater
 * @screen: 0 to 1, how much of it blows on the windscreen; the rest into the cabin
 * @recirculate: it takes the air of the cabin and none from outside
 * @cooler: air conditioning
 * @rear_heater: the wires in the rear window
 * @windows: (array fixed-size=4): 0 closed to 1 open
 *
 * What a driver can switch besides driving. All 0 at first.
 *
 * Since: 0.48
 */
struct _LrgCarSwitches
{
	LrgCarLights lights;
	gint         indicator;
	gboolean     hazard;
	gboolean     horn;
	guint        wipers;
	gboolean     washer;
	gdouble      blower;
	gdouble      warmth;
	gdouble      screen;
	gboolean     recirculate;
	gboolean     cooler;
	gboolean     rear_heater;
	gdouble      windows[LRG_CAR_WINDOWS];
};

/**
 * LrgCarReading:
 * @motor: speed, revs, gear and fuel, as lrg_motor_vehicle_read() has them
 * @fuel: 0 to 1 of the tank, or of the battery of an electric car
 * @boost: kPa of the turbo above the air
 * @pitch: degrees that the nose is up
 * @roll: degrees that it leans to the right
 * @hydraulics: kPa behind the pump of a machine; a car has none
 * @volts: V in the car
 * @amps: A into the battery; less than 0 out of it
 * @battery: 0 to 1, how full it is
 * @lit: (array fixed-size=16): for each #LrgCarLoad how well it works: 0 off, 1 as made.
 *   The light of a lamp, the speed of a motor
 * @coolant: °C
 * @oil_temperature: °C
 * @oil_pressure: kPa
 * @brake_pressure: (array fixed-size=2): kPa in the two circuits
 * @brake_fluid: 0 to 1 of what the reservoir holds
 * @brake_air: kPa in the tanks of air brakes; 0 without
 * @brake_heat: °C of the hottest disc
 * @n_tires: how many of @tire_pressure there are
 * @tire_pressure: (array fixed-size=16): kPa over the air, by axle and side
 * @cabin_temperature: °C
 * @cabin_humidity: 0 to 1
 * @outside_temperature: °C
 * @outside_humidity: 0 to 1
 * @clearness: 0 to 1 of the windscreen that one sees through
 * @warnings: #LrgCarWarning that are lit
 * @odometer: m that it has gone; 0 unless something counts them
 *
 * All that gauges show. A system that is off leaves here what is usual for a car that is
 * well: 12.6 V and 14.2 V when the engine runs, 90 °C, clear glass.
 *
 * Since: 0.48
 */
struct _LrgCarReading
{
	LrgMotorReading motor;
	gdouble         fuel;
	gdouble         boost;
	gdouble         pitch;
	gdouble         roll;
	gdouble         hydraulics;
	gdouble         volts;
	gdouble         amps;
	gdouble         battery;
	gdouble         lit[LRG_CAR_LOAD_LAST];
	gdouble         coolant;
	gdouble         oil_temperature;
	gdouble         oil_pressure;
	gdouble         brake_pressure[2];
	gdouble         brake_fluid;
	gdouble         brake_air;
	gdouble         brake_heat;
	guint           n_tires;
	gdouble         tire_pressure[LRG_MOTOR_VEHICLE_AXLES * 2];
	gdouble         cabin_temperature;
	gdouble         cabin_humidity;
	gdouble         outside_temperature;
	gdouble         outside_humidity;
	gdouble         clearness;
	guint           warnings;
	gdouble         odometer;
};

/**
 * LrgCarLeak:
 * @liquid: what runs out: "coolant", "oil", "petrol", "diesel" and others. "oil" and
 *   "petrol" are names of lrg_liquid_new_preset(); coolant looks like "water"
 * @place: (array fixed-size=3): m, where, in the frame of the vehicle: +X ahead, +Y up, +Z
 *   to the right
 * @rate: l/s
 *
 * A place where a car loses something, for who shows it or lets it run into a level.
 *
 * Since: 0.48
 */
struct _LrgCarLeak
{
	const gchar *liquid;
	gdouble      place[3];
	gdouble      rate;
};

G_END_DECLS
