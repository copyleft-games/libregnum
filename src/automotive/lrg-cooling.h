/* lrg-cooling.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCooling: what keeps an engine, or the motor and battery of an electric car, as warm
 * as it likes best: coolant, a pump, a thermostat, a radiator and its fan, and a cap that
 * holds the pressure.
 *
 * docs/modules/automotive/cooling-and-wear.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-car-leaks.h"
#include "lrg-car-state.h"
#include "lrg-combustion.h"

G_BEGIN_DECLS

/**
 * LrgCoolingError:
 * @LRG_COOLING_ERROR_VALUE: a number of it cannot be
 * @LRG_COOLING_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgCooling.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_COOLING_ERROR_VALUE,
	LRG_COOLING_ERROR_STATE
} LrgCoolingError;

/**
 * LRG_COOLING_ERROR:
 *
 * The domain of #LrgCoolingError.
 *
 * Since: 0.48
 */
#define LRG_COOLING_ERROR (lrg_cooling_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_cooling_error_quark (void);

/**
 * LrgCoolingFan:
 * @LRG_COOLING_FAN_ELECTRIC: a motor that a switch in the coolant turns on; it needs
 *   current
 * @LRG_COOLING_FAN_BELT: turned by the engine through a coupling that closes when it is hot
 * @LRG_COOLING_FAN_NONE: only the air that the car drives into
 *
 * What blows through a radiator.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_COOLING_FAN_ELECTRIC,
	LRG_COOLING_FAN_BELT,
	LRG_COOLING_FAN_NONE
} LrgCoolingFan;

#define LRG_TYPE_COOLING_FAN (lrg_cooling_fan_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_cooling_fan_get_type (void) G_GNUC_CONST;

/**
 * LrgCoolingPart:
 * @LRG_COOLING_PART_RADIATOR: broken it leaks, low down at the front
 * @LRG_COOLING_PART_HOSE: broken it leaks, a lot
 * @LRG_COOLING_PART_PUMP: moves less coolant the worse it is
 * @LRG_COOLING_PART_THERMOSTAT: broken it stays where it is; see
 *   lrg_cooling_set_stuck()
 * @LRG_COOLING_PART_FAN: turns more slowly the worse it is
 * @LRG_COOLING_PART_CAP: holds less pressure the worse it is, so that it boils sooner
 * @LRG_COOLING_PART_GASKET: that of the cylinder head: goes when the engine gets too hot,
 *   and then coolant is burned and power is lost
 * @LRG_COOLING_PART_BLOCK: goes when it gets hotter still; at 0 the engine has seized
 * @LRG_COOLING_PART_LAST: how many there are
 *
 * What can be broken of it, and mended.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_COOLING_PART_RADIATOR,
	LRG_COOLING_PART_HOSE,
	LRG_COOLING_PART_PUMP,
	LRG_COOLING_PART_THERMOSTAT,
	LRG_COOLING_PART_FAN,
	LRG_COOLING_PART_CAP,
	LRG_COOLING_PART_GASKET,
	LRG_COOLING_PART_BLOCK,
	LRG_COOLING_PART_LAST
} LrgCoolingPart;

#define LRG_TYPE_COOLING_PART (lrg_cooling_part_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_cooling_part_get_type (void) G_GNUC_CONST;

typedef struct _LrgCoolingSpec   LrgCoolingSpec;
typedef struct _LrgCoolingInput  LrgCoolingInput;
typedef struct _LrgCoolingOutput LrgCoolingOutput;

/**
 * LrgCoolingSpec:
 * @block_heat: J/K of the metal that gets warm with the engine
 * @volume: l of coolant with a full tank, 0.5 to 500
 * @radiator_share: of that is in the radiator and its hoses
 * @tank: l of it that may be lost before the pump draws air
 * @antifreeze: share of glycol in it by volume, 0 to 0.7
 * @pump_flow: kg/s at @full_rpm
 * @full_rpm: turns a minute of the engine at which pump and belt fan are at their full
 *   speed; an electric pump always is
 * @electric_pump: whether its pump has a motor of its own
 * @opens: °C at which the thermostat begins to open
 * @full_open: °C at which it is all open
 * @radiator_area: m2 of its front
 * @radiator_conductance: W/K from coolant to air at 5 m/s of air through it and the full
 *   flow of the pump
 * @ram: share of the speed of the car with which air goes through it
 * @fan: what blows
 * @fan_speed: m/s of air through it by the fan alone
 * @fan_on: °C of the coolant at which the fan goes on
 * @fan_off: °C at which it goes off again
 * @cap_pressure: kPa above the air that the cap holds
 * @block_conductance: W/K from the metal to the coolant at the full flow
 * @loss: W/K from the block to still air
 * @hot: °C of the coolant from which on the warning is lit
 * @gasket_limit: °C of the metal above which the gasket suffers
 * @block_limit: °C of the metal above which the engine does
 * @diesel: whether the cold hits it harder, as it does an engine that lights by heat and
 *   whose fuel thickens
 * @electric: whether it cools a motor and its battery: cold does not hold those back, and
 *   what is too hot gives less and breaks nothing. @gasket_limit is where that begins and
 *   @block_limit where nothing is left
 * @radiator_place: (array fixed-size=3): m, its lower edge in the frame of the vehicle
 * @engine_place: (array fixed-size=3): m, the hoses at the engine
 *
 * What cools an engine. Begin with lrg_cooling_spec_init() or
 * lrg_cooling_spec_init_electric().
 *
 * Since: 0.48
 */
struct _LrgCoolingSpec
{
	gdouble       block_heat;
	gdouble       volume;
	gdouble       radiator_share;
	gdouble       tank;
	gdouble       antifreeze;
	gdouble       pump_flow;
	gdouble       full_rpm;
	gboolean      electric_pump;
	gdouble       opens;
	gdouble       full_open;
	gdouble       radiator_area;
	gdouble       radiator_conductance;
	gdouble       ram;
	LrgCoolingFan fan;
	gdouble       fan_speed;
	gdouble       fan_on;
	gdouble       fan_off;
	gdouble       cap_pressure;
	gdouble       block_conductance;
	gdouble       loss;
	gdouble       hot;
	gdouble       gasket_limit;
	gdouble       block_limit;
	gboolean      diesel;
	gboolean      electric;
	gdouble       radiator_place[3];
	gdouble       engine_place[3];
};

/**
 * LrgCoolingInput:
 * @heat: W that the engine gives to metal and coolant, `heat_coolant` of an
 *   #LrgCombustionOutput
 * @rpm: turns a minute of the engine
 * @belt: 1 while the belt turns pump and fan, 0 when it is torn
 * @running: whether the engine runs, or an electric car is ready to go
 * @fan_power: 0 to 1, how well an electric fan is fed: 0 without current
 * @air_speed: m/s that the air goes past the car with
 * @outside: °C of the air
 * @pressure: Pa of the air, 0 counts as 101325
 * @heater: W that a cabin takes out of the coolant
 *
 * What it meets in a step.
 *
 * Since: 0.48
 */
struct _LrgCoolingInput
{
	gdouble  heat;
	gdouble  rpm;
	gdouble  belt;
	gboolean running;
	gdouble  fan_power;
	gdouble  air_speed;
	gdouble  outside;
	gdouble  pressure;
	gdouble  heater;
};

/**
 * LrgCoolingOutput:
 * @coolant: °C of the coolant at the engine, what the gauge shows
 * @block: °C of the metal
 * @radiator: °C of the coolant that comes back from the radiator
 * @thermostat: how far it is open, 0 to 1
 * @flow: kg/s of the pump
 * @fan_wanted: whether an electric fan is to run
 * @fan: how fast the fan turns, 0 to 1
 * @radiator_heat: W that leave by the radiator
 * @level: share of the coolant that is still there
 * @pressure: kPa in it above the air
 * @boiling_point: °C at that pressure
 * @boils: whether it boils
 * @steam: kg/s that leave as steam
 * @leaks: l/s that run out
 * @burns: l/s of it that leave through a broken gasket with the exhaust, as white vapour
 * @heater: W that the heater of the cabin really had
 * @frozen: whether it is too stiff with ice to be pumped
 * @warmth: strength of the engine by the cold, for %LRG_COMBUSTION_FACTOR_COLD
 * @strength: strength of the engine by heat, for %LRG_COMBUSTION_FACTOR_HEAT; 0 when it
 *   has seized
 * @seized: whether it has
 * @warns: whether its lamp is lit: too hot, or hardly any coolant
 *
 * What it does.
 *
 * Since: 0.48
 */
struct _LrgCoolingOutput
{
	gdouble  coolant;
	gdouble  block;
	gdouble  radiator;
	gdouble  thermostat;
	gdouble  flow;
	gboolean fan_wanted;
	gdouble  fan;
	gdouble  radiator_heat;
	gdouble  level;
	gdouble  pressure;
	gdouble  boiling_point;
	gboolean boils;
	gdouble  steam;
	gdouble  leaks;
	gdouble  burns;
	gdouble  heater;
	gboolean frozen;
	gdouble  warmth;
	gdouble  strength;
	gboolean seized;
	gboolean warns;
};

/**
 * lrg_cooling_spec_init:
 * @spec: (out caller-allocates): to fill
 * @engine: (nullable): the engine it is for; %NULL: the petrol engine of
 *   lrg_combustion_spec_init()
 *
 * One of a common car or truck with that engine: metal and coolant by its size, a radiator
 * that holds it below 105 °C at its most power at 160 km/h on a hot day, half glycol. An
 * engine above 6 l has a fan on its crank, others an electric one.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cooling_spec_init (LrgCoolingSpec          *spec,
                            const LrgCombustionSpec *engine);

/**
 * lrg_cooling_spec_init_electric:
 * @spec: (out caller-allocates): to fill
 * @watts: the most power of the motor
 * @battery: kg of the battery that the same coolant goes through, 0 for none
 *
 * The one loop of a simple electric car: motor, inverter and battery in one mass, kept
 * below some 45 °C by an electric pump and fan.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cooling_spec_init_electric (LrgCoolingSpec *spec,
                                     gdouble         watts,
                                     gdouble         battery);

/**
 * lrg_cooling_spec_check:
 * @spec: what it is to be
 * @error: (nullable): return location for an #LrgCoolingError
 *
 * Returns: whether there can be such a one
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cooling_spec_check (const LrgCoolingSpec  *spec,
                                 GError               **error);

/**
 * lrg_cooling_get_freezing_point:
 * @antifreeze: share of glycol by volume, 0 to 0.7
 *
 * Returns: °C at which such coolant begins to freeze
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_cooling_get_freezing_point (gdouble antifreeze);

/**
 * lrg_cooling_get_boiling_point:
 * @antifreeze: share of glycol by volume, 0 to 0.7
 * @pressure: Pa, all of it: that of the air and what the cap holds
 *
 * Returns: °C at which such coolant boils
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_cooling_get_boiling_point (gdouble antifreeze,
                                       gdouble pressure);

#define LRG_TYPE_COOLING (lrg_cooling_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCooling, lrg_cooling, LRG, COOLING, GObject)

/**
 * lrg_cooling_new:
 * @spec: what it is
 * @temperature: °C that all of it has at first
 * @error: (nullable): return location for an #LrgCoolingError
 *
 * Returns: (transfer full) (nullable): a new #LrgCooling, full and whole
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCooling * lrg_cooling_new (const LrgCoolingSpec  *spec,
                              gdouble                temperature,
                              GError               **error);

/**
 * lrg_cooling_get_spec:
 * @self: an #LrgCooling
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cooling_get_spec (LrgCooling     *self,
                           LrgCoolingSpec *out);

/**
 * lrg_cooling_step:
 * @self: an #LrgCooling
 * @in: what it meets
 * @seconds: how long, up to 0.25; more counts as that
 * @out: (out caller-allocates) (optional): what it does
 *
 * Numbers that are none count as 0.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cooling_step (LrgCooling            *self,
                       const LrgCoolingInput *in,
                       gdouble                seconds,
                       LrgCoolingOutput      *out);

/**
 * lrg_cooling_read:
 * @self: an #LrgCooling
 * @out: (out caller-allocates): what it did in the last step
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cooling_read (LrgCooling       *self,
                       LrgCoolingOutput *out);

/**
 * lrg_cooling_set_temperature:
 * @self: an #LrgCooling
 * @temperature: °C, -60 to 150
 *
 * Makes all of it as warm as that at once, for a car that has stood or that has been
 * driven before the level began.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cooling_set_temperature (LrgCooling *self,
                                  gdouble     temperature);

/**
 * lrg_cooling_fill:
 * @self: an #LrgCooling
 * @litres: of coolant; less than nothing drains it
 * @antifreeze: share of glycol in what is filled in
 * @temperature: °C of it
 *
 * Tops it up and mixes. What does not fit in is not taken.
 *
 * Returns: the litres it took
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_cooling_fill (LrgCooling *self,
                          gdouble     litres,
                          gdouble     antifreeze,
                          gdouble     temperature);

/**
 * lrg_cooling_get_antifreeze:
 * @self: an #LrgCooling
 *
 * Only water boils away, so what is left has more of it.
 *
 * Returns: the share of glycol in what it holds
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_cooling_get_antifreeze (LrgCooling *self);

/**
 * lrg_cooling_set_leak:
 * @self: an #LrgCooling
 * @part: %LRG_COOLING_PART_RADIATOR or %LRG_COOLING_PART_HOSE
 * @area: m2 of the hole: 1e-6 is a square millimetre; 0 closes it
 *
 * Returns: %FALSE for a part that does not leak
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cooling_set_leak (LrgCooling     *self,
                               LrgCoolingPart  part,
                               gdouble         area);

/**
 * lrg_cooling_get_leaks:
 * @self: an #LrgCooling
 * @out: (out caller-allocates) (array length=most): where it leaks now
 * @most: how many there is room for; 2 are enough
 *
 * Returns: how many there are
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
guint lrg_cooling_get_leaks (LrgCooling *self,
                             LrgCarLeak *out,
                             guint       most);

/**
 * lrg_cooling_set_stuck:
 * @self: an #LrgCooling
 * @opening: 0 closed to 1 open, where the thermostat stays from now on
 *
 * Breaks the thermostat. lrg_cooling_repair() mends it.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cooling_set_stuck (LrgCooling *self,
                            gdouble     opening);

/**
 * lrg_cooling_set_condition:
 * @self: an #LrgCooling
 * @part: a part
 * @condition: 1 as new, 0 broken
 *
 * What has no hole yet gets one of 20 mm2 when a radiator or a hose is at 0, and less
 * before. A thermostat at 0 stays where it is.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cooling_set_condition (LrgCooling     *self,
                                LrgCoolingPart  part,
                                gdouble         condition);

/**
 * lrg_cooling_get_condition:
 * @self: an #LrgCooling
 * @part: a part
 *
 * Returns: 1 as new to 0 broken
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_cooling_get_condition (LrgCooling     *self,
                                   LrgCoolingPart  part);

/**
 * lrg_cooling_repair:
 * @self: an #LrgCooling
 * @part: a part; %LRG_COOLING_PART_LAST: all of them
 *
 * Puts in a new one. What has run out is not filled in: see lrg_cooling_fill().
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cooling_repair (LrgCooling     *self,
                         LrgCoolingPart  part);

G_END_DECLS
