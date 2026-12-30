/* lrg-cabin.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCabin: the air in a car: how warm and damp it is, what people breathe out, and what
 * heater, air conditioning, windows and leaks do to it.
 *
 * docs/modules/automotive/cabin-and-glass.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_CABIN_WINDOWS:
 *
 * How many windows of a cabin can be opened.
 *
 * Since: 0.48
 */
#define LRG_CABIN_WINDOWS 4

/**
 * LrgCabinError:
 * @LRG_CABIN_ERROR_VALUE: a number of it cannot be
 * @LRG_CABIN_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgCabin.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_CABIN_ERROR_VALUE,
	LRG_CABIN_ERROR_STATE
} LrgCabinError;

/**
 * LRG_CABIN_ERROR:
 *
 * The domain of #LrgCabinError.
 *
 * Since: 0.48
 */
#define LRG_CABIN_ERROR (lrg_cabin_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_cabin_error_quark (void);

/**
 * LrgCabinFault:
 * @LRG_CABIN_FAULT_HEATER: the heater core is clogged: less warmth
 * @LRG_CABIN_FAULT_COOLER: refrigerant is lost: less cold
 * @LRG_CABIN_FAULT_FILTER: the filter is clogged: less air from the blower
 * @LRG_CABIN_FAULT_SEALS: seals of the doors are torn: it draws
 * @LRG_CABIN_FAULT_LAST: how many there are
 *
 * What can be broken, each from 0 to 1.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_CABIN_FAULT_HEATER,
	LRG_CABIN_FAULT_COOLER,
	LRG_CABIN_FAULT_FILTER,
	LRG_CABIN_FAULT_SEALS,
	LRG_CABIN_FAULT_LAST
} LrgCabinFault;

#define LRG_TYPE_CABIN_FAULT (lrg_cabin_fault_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_cabin_fault_get_type (void) G_GNUC_CONST;

typedef struct _LrgCabinSpec   LrgCabinSpec;
typedef struct _LrgCabinInput  LrgCabinInput;
typedef struct _LrgCabinOutput LrgCabinOutput;
typedef struct _LrgCabinWater  LrgCabinWater;

/**
 * LrgCabinSpec:
 * @volume: m3 of air
 * @people: how many sit in it at first
 * @trim_area: m2 of dashboard, seats and lining that the air touches
 * @trim: J/K of the skin of those, which follows the air
 * @body: J/K of what is behind it
 * @link: W/K between the two
 * @walls: W/K from @body to the outside of a car that stands; more when it drives
 * @glass: m2 of all panes
 * @glass_sun: m2 through which the sun comes in: panes by what they let through
 * @blower: m3/s of its fan at full speed
 * @heater: W that the heater core gives at full fan for 100 K between coolant and air
 * @cooler: W that the air conditioning takes at most, warmth and moisture together
 * @cooler_rpm: turns of the engine a minute from which on it can do that
 * @cooler_gain: W it takes for each W of its compressor
 * @leaks: air changes an hour of a closed car that stands
 * @leaks_speed: as many more for each m/s
 * @window: m2 of an open window
 *
 * What a cabin is. Begin with lrg_cabin_spec_init().
 *
 * Since: 0.48
 */
struct _LrgCabinSpec
{
	gdouble volume;
	guint   people;
	gdouble trim_area;
	gdouble trim;
	gdouble body;
	gdouble link;
	gdouble walls;
	gdouble glass;
	gdouble glass_sun;
	gdouble blower;
	gdouble heater;
	gdouble cooler;
	gdouble cooler_rpm;
	gdouble cooler_gain;
	gdouble leaks;
	gdouble leaks_speed;
	gdouble window;
};

/**
 * LrgCabinInput:
 * @temperature: K outside
 * @humidity: outside, 0 to 1
 * @pressure: Pa
 * @speed: m/s of the air that goes past the car
 * @sun: W/m2 on level ground
 * @coolant: K of the water that comes to the heater core
 * @blower: 0 to 1: how fast the fan turns
 * @warmth: 0 to 1: how much of its air goes through the heater core
 * @screen: 0 to 1: how much of it blows on the windscreen
 * @recirculate: it takes the air of the cabin and none from outside
 * @cooler: the air conditioning is on
 * @rpm: turns a minute of the engine; 0: it stands, and so does the compressor
 * @windows: (array fixed-size=4): 0 closed to 1 open
 * @panes: whether somebody else works out the panes and tells what they took with
 *   lrg_cabin_exchange(). %FALSE: they are one flat pane here
 *
 * What a cabin meets in a step. Begin with lrg_cabin_input_init().
 *
 * Since: 0.48
 */
struct _LrgCabinInput
{
	gdouble  temperature;
	gdouble  humidity;
	gdouble  pressure;
	gdouble  speed;
	gdouble  sun;
	gdouble  coolant;
	gdouble  blower;
	gdouble  warmth;
	gdouble  screen;
	gboolean recirculate;
	gboolean cooler;
	gdouble  rpm;
	gdouble  windows[LRG_CABIN_WINDOWS];
	gboolean panes;
};

/**
 * LrgCabinOutput:
 * @temperature: K of the air
 * @humidity: 0 to 1
 * @vapour: kg of water in a m3 of it
 * @carbon_dioxide: parts in a million
 * @trim: K of dashboard and seats
 * @vent_temperature: K of the air that the blower brings
 * @vent_vapour: kg of water in a m3 of that
 * @vent_flow: kg/s of it
 * @screen_flow: kg/s of it that go to the windscreen
 * @fresh: m3/s that come in from outside, all ways together
 * @heater_watts: W taken from the coolant
 * @cooler_watts: W taken from the air by the air conditioning
 * @compressor_watts: W that its compressor wants from the engine
 *
 * What it is like in a cabin.
 *
 * Since: 0.48
 */
struct _LrgCabinOutput
{
	gdouble temperature;
	gdouble humidity;
	gdouble vapour;
	gdouble carbon_dioxide;
	gdouble trim;
	gdouble vent_temperature;
	gdouble vent_vapour;
	gdouble vent_flow;
	gdouble screen_flow;
	gdouble fresh;
	gdouble heater_watts;
	gdouble cooler_watts;
	gdouble compressor_watts;
};

/**
 * LrgCabinWater:
 * @breathed: kg that people gave
 * @spilled: kg put in with lrg_cabin_add_water()
 * @came: kg of vapour that came in with air
 * @went: kg that left with it
 * @drained: kg that ran out under the car
 * @panes: kg that lrg_cabin_exchange() took
 * @air: kg in the air now
 * @carpet: kg in the carpet now
 * @coil: kg on the coil of the air conditioning now
 * @pane: kg on its own flat pane now
 *
 * Where all the water is. What came in less what went out is what is there.
 *
 * Since: 0.48
 */
struct _LrgCabinWater
{
	gdouble breathed;
	gdouble spilled;
	gdouble came;
	gdouble went;
	gdouble drained;
	gdouble panes;
	gdouble air;
	gdouble carpet;
	gdouble coil;
	gdouble pane;
};

/**
 * lrg_cabin_spec_init:
 * @spec: (out caller-allocates): to fill
 * @volume: m3 of air: 2 of a small sports car, 3 of a compact one, 5 of a van
 *
 * A cabin by its size.
 *
 * Returns: %FALSE when there can be no such cabin
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cabin_spec_init (LrgCabinSpec *spec,
                              gdouble       volume);

/**
 * lrg_cabin_spec_check:
 * @spec: a cabin
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such a cabin; else %LRG_CABIN_ERROR_VALUE names the
 *   number that is wrong
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cabin_spec_check (const LrgCabinSpec  *spec,
                               GError             **error);

/**
 * lrg_cabin_input_init:
 * @input: (out caller-allocates): to fill
 *
 * A closed car that stands, all switched off, at 10 °C and 75 % humidity in the dark.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cabin_input_init (LrgCabinInput *input);

#define LRG_TYPE_CABIN (lrg_cabin_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCabin, lrg_cabin, LRG, CABIN, GObject)

/**
 * lrg_cabin_new:
 * @spec: what it is
 * @temperature: K in it, and of all that is in it
 * @humidity: of its air, 0 to 1
 * @error: (nullable): return location for a #GError
 *
 * It is an #LrgSimStateful: its state holds all of its data.
 *
 * Returns: (transfer full) (nullable): a cabin, or %NULL with @error set
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCabin * lrg_cabin_new (const LrgCabinSpec  *spec,
                          gdouble              temperature,
                          gdouble              humidity,
                          GError             **error);

/**
 * lrg_cabin_get_spec:
 * @self: an #LrgCabin
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cabin_get_spec (LrgCabin     *self,
                         LrgCabinSpec *out);

/**
 * lrg_cabin_set_spec:
 * @self: an #LrgCabin
 * @spec: what it is from now on
 * @error: (nullable): return location for a #GError
 *
 * Its air, people and faults stay as they are.
 *
 * Returns: %FALSE with @error set when there can be no such cabin
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cabin_set_spec (LrgCabin            *self,
                             const LrgCabinSpec  *spec,
                             GError             **error);

/**
 * lrg_cabin_step:
 * @self: an #LrgCabin
 * @input: what it meets
 * @seconds: how long, up to 1 s
 * @out: (out caller-allocates) (nullable): what it is like then
 *
 * Numbers of @input that cannot be count as the nearest that can.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cabin_step (LrgCabin            *self,
                     const LrgCabinInput *input,
                     gdouble              seconds,
                     LrgCabinOutput      *out);

/**
 * lrg_cabin_read:
 * @self: an #LrgCabin
 * @out: (out caller-allocates): as the last step left it
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cabin_read (LrgCabin       *self,
                     LrgCabinOutput *out);

/**
 * lrg_cabin_exchange:
 * @self: an #LrgCabin
 * @joules: J that something in it, such as a pane, took from its air; less than 0: gave
 * @water: kg of vapour that it took from it; less than 0: gave
 *
 * The air never has less than no water: what it lacks is not taken.
 *
 * Returns: kg that were taken
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_cabin_exchange (LrgCabin *self,
                            gdouble   joules,
                            gdouble   water);

/**
 * lrg_cabin_add_water:
 * @self: an #LrgCabin
 * @water: kg: 0.1 for wet shoes and coats, 0.5 for snow that melts in the carpet
 *
 * Wets the carpet. It dries into the air, which is why panes fog.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cabin_add_water (LrgCabin *self,
                          gdouble   water);

/**
 * lrg_cabin_get_water:
 * @self: an #LrgCabin
 * @out: (out caller-allocates): where all of it is
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cabin_get_water (LrgCabin      *self,
                          LrgCabinWater *out);

/**
 * lrg_cabin_set_people:
 * @self: an #LrgCabin
 * @people: how many are in it, up to 100
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cabin_set_people (LrgCabin *self,
                           guint     people);

/**
 * lrg_cabin_get_people:
 * @self: an #LrgCabin
 *
 * Returns: how many are in it
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
guint lrg_cabin_get_people (LrgCabin *self);

/**
 * lrg_cabin_set_fault:
 * @self: an #LrgCabin
 * @fault: what is broken
 * @amount: 0 whole to 1 all broken
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cabin_set_fault (LrgCabin      *self,
                          LrgCabinFault  fault,
                          gdouble        amount);

/**
 * lrg_cabin_get_fault:
 * @self: an #LrgCabin
 * @fault: which
 *
 * Returns: 0 to 1
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_cabin_get_fault (LrgCabin      *self,
                             LrgCabinFault  fault);

/**
 * lrg_cabin_repair:
 * @self: an #LrgCabin
 *
 * Nothing is broken any more.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_cabin_repair (LrgCabin *self);

/**
 * lrg_cabin_get_dew_point:
 * @temperature: K of air
 * @humidity: of it, 0 to 1
 *
 * How cold a pane has to be for that air to fog it.
 *
 * Returns: K
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_cabin_get_dew_point (gdouble temperature,
                                 gdouble humidity);

G_END_DECLS
