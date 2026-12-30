/* lrg-car-wear.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarWear: what wears in a car as it is driven, what that does, and putting in a new
 * one: engine, plugs, belt, clutch, pads and discs.  Also an engine that swallows water,
 * and a tank with a hole.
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
 * LRG_CAR_WEAR_AXLES:
 *
 * How many axles have pads and discs of their own.
 *
 * Since: 0.48
 */
#define LRG_CAR_WEAR_AXLES 8

/**
 * LrgCarWearError:
 * @LRG_CAR_WEAR_ERROR_VALUE: a number of it cannot be
 * @LRG_CAR_WEAR_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgCarWear.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_CAR_WEAR_ERROR_VALUE,
	LRG_CAR_WEAR_ERROR_STATE
} LrgCarWearError;

/**
 * LRG_CAR_WEAR_ERROR:
 *
 * The domain of #LrgCarWearError.
 *
 * Since: 0.48
 */
#define LRG_CAR_WEAR_ERROR (lrg_car_wear_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_car_wear_error_quark (void);

/**
 * LrgCarWearPart:
 * @LRG_CAR_WEAR_PART_ENGINE: its cylinders: worn it has less power and burns oil
 * @LRG_CAR_WEAR_PART_PLUGS: spark plugs, or the injectors of a diesel: worn it misfires
 * @LRG_CAR_WEAR_PART_BELT: turns water pump, fan and alternator: at 0 it is torn
 * @LRG_CAR_WEAR_PART_CLUTCH: its lining: worn it slips
 * @LRG_CAR_WEAR_PART_TANK: does not wear, but it can get a hole
 * @LRG_CAR_WEAR_PART_PADS: those of one axle: when they are gone, steel rubs on steel
 * @LRG_CAR_WEAR_PART_DISCS: those of one axle: thin ones hold less
 * @LRG_CAR_WEAR_PART_LAST: how many there are
 *
 * What wears, or can be broken.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_CAR_WEAR_PART_ENGINE,
	LRG_CAR_WEAR_PART_PLUGS,
	LRG_CAR_WEAR_PART_BELT,
	LRG_CAR_WEAR_PART_CLUTCH,
	LRG_CAR_WEAR_PART_TANK,
	LRG_CAR_WEAR_PART_PADS,
	LRG_CAR_WEAR_PART_DISCS,
	LRG_CAR_WEAR_PART_LAST
} LrgCarWearPart;

#define LRG_TYPE_CAR_WEAR_PART (lrg_car_wear_part_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_car_wear_part_get_type (void) G_GNUC_CONST;

typedef struct _LrgCarWearSpec   LrgCarWearSpec;
typedef struct _LrgCarWearInput  LrgCarWearInput;
typedef struct _LrgCarWearOutput LrgCarWearOutput;

/**
 * LrgCarWearSpec:
 * @speed: how many times faster all of it wears; 1 is as in life, where nothing is seen of
 *   it in hours, and 0 is never
 * @engine: turns of the crank that its cylinders last
 * @plugs: turns that plugs or injectors last
 * @belt: turns that the belt lasts
 * @clutch: J of slip that its lining lasts
 * @clutch_heat: J/K of what gets warm of the clutch
 * @pads: J that the pads of one axle last
 * @discs: J that its discs last
 * @tank: l that the tank holds when full
 * @intake: m that the intake of air is above the origin of the vehicle
 * @intake_along: m that it is ahead of that
 * @tank_place: (array fixed-size=3): m, the lowest point of the tank
 * @diesel: whether it burns diesel
 *
 * How long things last. Begin with lrg_car_wear_spec_init().
 *
 * Since: 0.48
 */
struct _LrgCarWearSpec
{
	gdouble  speed;
	gdouble  engine;
	gdouble  plugs;
	gdouble  belt;
	gdouble  clutch;
	gdouble  clutch_heat;
	gdouble  pads;
	gdouble  discs;
	gdouble  tank;
	gdouble  intake;
	gdouble  intake_along;
	gdouble  tank_place[3];
	gboolean diesel;
};

/**
 * LrgCarWearInput:
 * @rpm: turns a minute of the crank, 0 for an electric car
 * @load: 0 to 1, how hard it works
 * @coolant: °C: a cold engine wears faster, and one that is too hot as well
 * @grinds: 1 or more, how much faster by bad oil: `grinds` of an #LrgLubricationOutput;
 *   less counts as 1
 * @outside: °C of the air, which cools the clutch
 * @under_water: m of water above the intake; 0 or less when it is dry
 * @fuel: l in the tank
 *
 * What it meets in a step.
 *
 * Since: 0.48
 */
struct _LrgCarWearInput
{
	gdouble rpm;
	gdouble load;
	gdouble coolant;
	gdouble grinds;
	gdouble outside;
	gdouble under_water;
	gdouble fuel;
};

/**
 * LrgCarWearOutput:
 * @strength: strength of the engine by its wear, its plugs and water in it: 0 when it
 *   cannot run
 * @seized: whether a rod is bent or broken: it does not turn, and only a new engine helps
 * @worn: 0 to 1, how far its cylinders are, for the oil that it burns
 * @misfires: 0 to 1, how much of it does not burn as it should
 * @water: 0 to 1, how much water is in it: it does not start above 0.1
 * @belt: 1, or 0 when it is torn
 * @clutch: how much of its capacity the clutch still holds
 * @clutch_temperature: °C of its lining: it smells above 200
 * @brakes: (array fixed-size=8): for each axle, how much of what is asked its brakes hold
 * @fuel_leak: l/s that run out of the tank
 * @warns_engine: whether something is wrong with the engine
 * @warns_brakes: whether pads are nearly gone
 *
 * What that does.
 *
 * Since: 0.48
 */
struct _LrgCarWearOutput
{
	gdouble  strength;
	gboolean seized;
	gdouble  worn;
	gdouble  misfires;
	gdouble  water;
	gdouble  belt;
	gdouble  clutch;
	gdouble  clutch_temperature;
	gdouble  brakes[LRG_CAR_WEAR_AXLES];
	gdouble  fuel_leak;
	gboolean warns_engine;
	gboolean warns_brakes;
};

/**
 * lrg_car_wear_spec_init:
 * @spec: (out caller-allocates): to fill
 * @engine: (nullable): its engine; %NULL: the petrol engine of lrg_combustion_spec_init()
 * @mass: kg of the vehicle
 *
 * What is usual: an engine for 300000 km, plugs for 60000, a belt for 100000, a clutch
 * for some 150000 starts, front pads for 50000 km and discs for twice as much.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_wear_spec_init (LrgCarWearSpec          *spec,
                             const LrgCombustionSpec *engine,
                             gdouble                  mass);

/**
 * lrg_car_wear_spec_check:
 * @spec: what it is to be
 * @error: (nullable): return location for an #LrgCarWearError
 *
 * Returns: whether there can be such a one
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_wear_spec_check (const LrgCarWearSpec  *spec,
                                  GError               **error);

#define LRG_TYPE_CAR_WEAR (lrg_car_wear_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCarWear, lrg_car_wear, LRG, CAR_WEAR, GObject)

/**
 * lrg_car_wear_new:
 * @spec: how long things last
 * @error: (nullable): return location for an #LrgCarWearError
 *
 * Returns: (transfer full) (nullable): a new #LrgCarWear where all is new
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarWear * lrg_car_wear_new (const LrgCarWearSpec  *spec,
                               GError               **error);

/**
 * lrg_car_wear_get_spec:
 * @self: an #LrgCarWear
 * @out: (out caller-allocates): how long things last
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_wear_get_spec (LrgCarWear     *self,
                            LrgCarWearSpec *out);

/**
 * lrg_car_wear_set_speed:
 * @self: an #LrgCarWear
 * @speed: how many times faster all of it wears, 0 to 1e6
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_wear_set_speed (LrgCarWear *self,
                             gdouble     speed);

/**
 * lrg_car_wear_step:
 * @self: an #LrgCarWear
 * @in: what it meets
 * @seconds: how long, up to 0.25; more counts as that
 * @out: (out caller-allocates) (optional): what it does
 *
 * The part that goes by time: engine, plugs, belt, water and what the clutch loses of its
 * warmth. What rubs goes by work: see lrg_car_wear_rub().
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_wear_step (LrgCarWear            *self,
                        const LrgCarWearInput *in,
                        gdouble                seconds,
                        LrgCarWearOutput      *out);

/**
 * lrg_car_wear_rub:
 * @self: an #LrgCarWear
 * @part: %LRG_CAR_WEAR_PART_CLUTCH, or %LRG_CAR_WEAR_PART_PADS, which wear the discs too
 * @axle: whose pads
 * @joules: what they made warm by slipping
 * @temperature: °C of the disc; that of the clutch it knows itself
 *
 * Returns: %FALSE for a part that does not rub, or an axle that is none
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_wear_rub (LrgCarWear     *self,
                           LrgCarWearPart  part,
                           guint           axle,
                           gdouble         joules,
                           gdouble         temperature);

/**
 * lrg_car_wear_read:
 * @self: an #LrgCarWear
 * @out: (out caller-allocates): what it does now
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_wear_read (LrgCarWear       *self,
                        LrgCarWearOutput *out);

/**
 * lrg_car_wear_set_leak:
 * @self: an #LrgCarWear
 * @area: m2 of a hole in the tank: 1e-6 is a square millimetre; 0 closes it
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_wear_set_leak (LrgCarWear *self,
                            gdouble     area);

/**
 * lrg_car_wear_get_leaks:
 * @self: an #LrgCarWear
 * @out: (out caller-allocates) (array length=most): where it leaks now
 * @most: how many there is room for; 1 is enough
 *
 * Returns: how many there are
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
guint lrg_car_wear_get_leaks (LrgCarWear *self,
                              LrgCarLeak *out,
                              guint       most);

/**
 * lrg_car_wear_dry:
 * @self: an #LrgCarWear
 *
 * Gets the water out of an engine that was drowned, as a mechanic does who takes out the
 * plugs and turns it. A rod that is bent stays so.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_wear_dry (LrgCarWear *self);

/**
 * lrg_car_wear_set_condition:
 * @self: an #LrgCarWear
 * @part: a part
 * @axle: whose pads or discs; 0 for all others
 * @condition: 1 as new, 0 gone
 *
 * Below one half a tank leaks.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_wear_set_condition (LrgCarWear     *self,
                                 LrgCarWearPart  part,
                                 guint           axle,
                                 gdouble         condition);

/**
 * lrg_car_wear_get_condition:
 * @self: an #LrgCarWear
 * @part: a part
 * @axle: whose pads or discs; 0 for all others
 *
 * Returns: 1 as new to 0 gone
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_car_wear_get_condition (LrgCarWear     *self,
                                    LrgCarWearPart  part,
                                    guint           axle);

/**
 * lrg_car_wear_repair:
 * @self: an #LrgCarWear
 * @part: a part; %LRG_CAR_WEAR_PART_LAST: all of them
 * @axle: whose pads or discs, or %LRG_CAR_WEAR_AXLES for those of all; 0 for all others
 *
 * Puts in a new one.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_wear_repair (LrgCarWear     *self,
                          LrgCarWearPart  part,
                          guint           axle);

G_END_DECLS
