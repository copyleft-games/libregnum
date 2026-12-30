/* lrg-car-electrics.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarElectrics: the battery of a car, what charges it, and all that takes current.
 *
 * docs/modules/automotive/electrics.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../electric/lrg-wiring.h"
#include "lrg-car-state.h"

G_BEGIN_DECLS

/**
 * LRG_CAR_ELECTRICS_BULBS:
 *
 * The most bulbs that one #LrgCarLoad has.
 *
 * Since: 0.48
 */
#define LRG_CAR_ELECTRICS_BULBS 4

/**
 * LrgCarElectricsError:
 * @LRG_CAR_ELECTRICS_ERROR_VALUE: a number of it cannot be
 * @LRG_CAR_ELECTRICS_ERROR_NAME: there is no fault of that name
 * @LRG_CAR_ELECTRICS_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgCarElectrics. Nothing has changed when one is reported.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_CAR_ELECTRICS_ERROR_VALUE,
	LRG_CAR_ELECTRICS_ERROR_NAME,
	LRG_CAR_ELECTRICS_ERROR_STATE
} LrgCarElectricsError;

/**
 * LRG_CAR_ELECTRICS_ERROR:
 *
 * The domain of #LrgCarElectricsError.
 *
 * Since: 0.48
 */
#define LRG_CAR_ELECTRICS_ERROR (lrg_car_electrics_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_car_electrics_error_quark (void);

#define LRG_TYPE_CAR_ELECTRICS_FAULT (lrg_car_electrics_fault_get_type ())

/**
 * LrgCarElectricsFault:
 * @LRG_CAR_ELECTRICS_FAULT_FUSE: the fuse of a load has blown; others may hang on the same
 * @LRG_CAR_ELECTRICS_FAULT_CUT: the wire to a load is cut
 * @LRG_CAR_ELECTRICS_FAULT_SHORT: the wire to a load has lost its insulation and touches
 *   the body: its fuse blows as soon as it is switched on. The starter has none
 * @LRG_CAR_ELECTRICS_FAULT_BULB: a bulb has burnt out
 * @LRG_CAR_ELECTRICS_FAULT_BELT: the belt of the alternator is torn
 * @LRG_CAR_ELECTRICS_FAULT_ALTERNATOR: the alternator, or its regulator, is dead
 * @LRG_CAR_ELECTRICS_FAULT_FLAT: the battery is empty
 * @LRG_CAR_ELECTRICS_FAULT_OLD: the battery is worn out: it holds little and gives little
 *
 * What can be broken. The first three are of an #LrgCarLoad, the fourth of one of its
 * bulbs, the others of the whole car.
 *
 * Since: 0.48
 */
typedef enum
{
	LRG_CAR_ELECTRICS_FAULT_FUSE,
	LRG_CAR_ELECTRICS_FAULT_CUT,
	LRG_CAR_ELECTRICS_FAULT_SHORT,
	LRG_CAR_ELECTRICS_FAULT_BULB,
	LRG_CAR_ELECTRICS_FAULT_BELT,
	LRG_CAR_ELECTRICS_FAULT_ALTERNATOR,
	LRG_CAR_ELECTRICS_FAULT_FLAT,
	LRG_CAR_ELECTRICS_FAULT_OLD
} LrgCarElectricsFault;

LRG_AVAILABLE_IN_ALL
GType lrg_car_electrics_fault_get_type (void) G_GNUC_CONST;

typedef struct _LrgCarElectricsSpec   LrgCarElectricsSpec;
typedef struct _LrgCarElectricsInput  LrgCarElectricsInput;
typedef struct _LrgCarElectricsOutput LrgCarElectricsOutput;

/**
 * LrgCarElectricsSpec:
 * @volts: 12 or 24
 * @capacity: Ah of the battery, new, warm and taken in 20 hours
 * @cold_amps: A that it gives at -18 °C for ten seconds, as is printed on it (EN)
 * @charge: 0 to 1, how full it is at first
 * @worn: 0 new to 1 worn out, at first
 * @alternator: A that the alternator gives at most; 0: there is none
 * @alternator_ratio: how many times faster than the crank it turns
 * @regulator: V that it holds, with the battery at 25 °C
 * @converter: it is charged from the battery that drives the car, and by no belt
 * @starter_torque: N m at the crank while that stands; 0: there is no starter
 * @starter_rpm: turns a minute of the crank at which nothing is left of it
 * @watts: (array fixed-size=16): W of each #LrgCarLoad at 13.5 V, all its bulbs together;
 *   0: there is none. That of the starter is not used
 * @fuses: (array fixed-size=16): A of the fuse of each. Some share that of another, see
 *   lrg_car_electrics_get_fuse()
 * @led: a bit, `1 << load`, for each load whose lamps are diodes and not filaments
 * @ignition: W of engine control and spark, while the ignition is on
 * @standby: A that clock, alarm and locks take always
 *
 * What there is in a car. Begin with lrg_car_electrics_spec_init().
 *
 * Since: 0.48
 */
struct _LrgCarElectricsSpec
{
	gdouble  volts;
	gdouble  capacity;
	gdouble  cold_amps;
	gdouble  charge;
	gdouble  worn;
	gdouble  alternator;
	gdouble  alternator_ratio;
	gdouble  regulator;
	gboolean converter;
	gdouble  starter_torque;
	gdouble  starter_rpm;
	gdouble  watts[LRG_CAR_LOAD_LAST];
	gdouble  fuses[LRG_CAR_LOAD_LAST];
	guint    led;
	gdouble  ignition;
	gdouble  standby;
};

/**
 * LrgCarElectricsInput:
 * @want: (array fixed-size=16): 0 to 1 for each #LrgCarLoad: what is switched on, and how
 *   far for a motor. Indicators blink by themselves
 * @ignition: whether the key is turned
 * @rpm: of the engine, turns a minute
 * @temperature: K around the battery
 * @drive_charge: 0 to 1 of the battery that drives the car; only for a @converter
 * @belt_gone: the belt of the alternator does not turn, whoever tore it
 *
 * What an #LrgCarElectrics is told for a step.
 *
 * Since: 0.48
 */
struct _LrgCarElectricsInput
{
	gdouble  want[LRG_CAR_LOAD_LAST];
	gboolean ignition;
	gdouble  rpm;
	gdouble  temperature;
	gdouble  drive_charge;
	gboolean belt_gone;
};

/**
 * LrgCarElectricsOutput:
 * @volts: V behind the battery
 * @amps: A into the battery, less than 0 out of it
 * @battery: 0 to 1, how full it is
 * @battery_temperature: K
 * @lit: (array fixed-size=16): how well each #LrgCarLoad works: 0 not at all, 1 as made.
 *   The light of its lamps together, the speed of a motor, the warmth of a heater
 * @alternator: A that the alternator or converter gives
 * @alternator_watts: W that it takes, from the belt or from the battery that drives
 * @torque: N m that its belt holds the crank back with
 * @starter: 0 to 1, for lrg_motor_vehicle_set_starter_strength()
 * @starter_amps: A
 * @sparks: whether ignition and fuel pump have the voltage that the engine needs to run.
 *   %TRUE too while the key is not turned
 * @charging: whether something charges the battery
 * @warning: whether the lamp with the battery is lit: the key is turned and nothing
 *   charges, or the voltage is low
 *
 * What an #LrgCarElectrics did in its last step.
 *
 * Since: 0.48
 */
struct _LrgCarElectricsOutput
{
	gdouble  volts;
	gdouble  amps;
	gdouble  battery;
	gdouble  battery_temperature;
	gdouble  lit[LRG_CAR_LOAD_LAST];
	gdouble  alternator;
	gdouble  alternator_watts;
	gdouble  torque;
	gdouble  starter;
	gdouble  starter_amps;
	gboolean sparks;
	gboolean charging;
	gboolean warning;
};

/**
 * lrg_car_electrics_spec_init:
 * @spec: (out caller-allocates): to fill
 * @volts: 12 for a car, 24 for a truck
 * @litres: displacement of its engine; what is no number counts as 1.5
 * @diesel: whether that is a diesel, which is harder to turn
 *
 * What is usual for an engine of that size, with bulbs that have filaments. Change what
 * you like.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_electrics_spec_init (LrgCarElectricsSpec *spec,
                                  gdouble              volts,
                                  gdouble              litres,
                                  gboolean             diesel);

/**
 * lrg_car_electrics_spec_check:
 * @spec: what there is to be
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such electrics
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_electrics_spec_check (const LrgCarElectricsSpec  *spec,
                                       GError                    **error);

#define LRG_TYPE_CAR_ELECTRICS (lrg_car_electrics_get_type ())

/**
 * LrgCarElectrics:
 *
 * Battery, alternator, starter, fuses, relays, wires, lamps and motors of a car, on an
 * #LrgWiring of its own. It needs no vehicle and no level. It is an #LrgSimStateful: its
 * state holds all of it and goes on to the bit.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCarElectrics, lrg_car_electrics, LRG, CAR_ELECTRICS, GObject)

/**
 * lrg_car_electrics_new:
 * @spec: what there is
 * @temperature: K of the battery at first
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgCarElectrics
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarElectrics * lrg_car_electrics_new (const LrgCarElectricsSpec  *spec,
                                         gdouble                     temperature,
                                         GError                    **error);

/**
 * lrg_car_electrics_get_spec:
 * @self: an #LrgCarElectrics
 * @out: (out caller-allocates): what there is
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_electrics_get_spec (LrgCarElectrics     *self,
                                 LrgCarElectricsSpec *out);

/**
 * lrg_car_electrics_step:
 * @self: an #LrgCarElectrics
 * @in: what is switched on, and how fast the engine turns
 * @seconds: how much time passes, up to 0.1 at once
 * @out: (out caller-allocates) (optional): what it did
 *
 * Numbers that cannot be count as 0, and a temperature that cannot be as the last one.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_electrics_step (LrgCarElectrics            *self,
                             const LrgCarElectricsInput *in,
                             gdouble                     seconds,
                             LrgCarElectricsOutput      *out);

/**
 * lrg_car_electrics_read:
 * @self: an #LrgCarElectrics
 * @out: (out caller-allocates): what it did in the last step
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_electrics_read (LrgCarElectrics       *self,
                             LrgCarElectricsOutput *out);

/**
 * lrg_car_electrics_get_bulb:
 * @self: an #LrgCarElectrics
 * @load: whose lamp
 * @bulb: which one, less than lrg_car_electrics_count_bulbs(): left before right, and front
 *   before rear for the side lamps; the third brake lamp is in the middle
 *
 * Returns: its light, 0 dark to 1 as made
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_car_electrics_get_bulb (LrgCarElectrics *self,
                                    LrgCarLoad       load,
                                    guint            bulb);

/**
 * lrg_car_electrics_count_bulbs:
 * @load: a load
 *
 * Returns: how many bulbs it has, 0 for what is no lamp
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
guint lrg_car_electrics_count_bulbs (LrgCarLoad load);

/**
 * lrg_car_electrics_get_fuse:
 * @load: a load
 *
 * Returns: the load whose fuse it hangs on, which is often its own;
 *   %LRG_CAR_LOAD_LAST for the starter, which has none
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarLoad lrg_car_electrics_get_fuse (LrgCarLoad load);

/**
 * lrg_car_electrics_get_ready:
 * @self: an #LrgCarElectrics
 * @load: a load
 *
 * How well a load would work if it were switched on now.
 *
 * Returns: 0 when its fuse, wire or all its bulbs are gone, else by the voltage up to 1
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_car_electrics_get_ready (LrgCarElectrics *self,
                                     LrgCarLoad       load);

/**
 * lrg_car_electrics_set_demand:
 * @self: an #LrgCarElectrics
 * @load: a load
 * @share: 0 to 1
 *
 * Switches a load on beside what the input of a step wants, until it is changed: a wire
 * put to the cooling fan, a lamp for a test. It is in the state.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_electrics_set_demand (LrgCarElectrics *self,
                                   LrgCarLoad       load,
                                   gdouble          share);

/**
 * lrg_car_electrics_set_charge:
 * @self: an #LrgCarElectrics
 * @charge: 0 empty to 1 full
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_electrics_set_charge (LrgCarElectrics *self,
                                   gdouble          charge);

/**
 * lrg_car_electrics_set_worn:
 * @self: an #LrgCarElectrics
 * @worn: 0 new to 1 worn out
 *
 * How old the battery is. Emptying it below its half wears it too.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_electrics_set_worn (LrgCarElectrics *self,
                                 gdouble          worn);

/**
 * lrg_car_electrics_get_worn:
 * @self: an #LrgCarElectrics
 *
 * Returns: 0 new to 1 worn out
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_car_electrics_get_worn (LrgCarElectrics *self);

/**
 * lrg_car_electrics_swap_battery:
 * @self: an #LrgCarElectrics
 * @temperature: K of the new one
 *
 * Puts in a new, full battery.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_electrics_swap_battery (LrgCarElectrics *self,
                                     gdouble          temperature);

/**
 * lrg_car_electrics_jump:
 * @self: an #LrgCarElectrics
 * @volts: of the other battery with nothing connected: 12.7, or 14 when the engine of its
 *   car runs; 0 takes the cables off
 * @ohms: of that battery and the cables, 0.0001 to 1000; some 0.01 of a car like this,
 *   0.1 for a charger on the mains
 *
 * Connects something else that has current: another car, a booster, a charger. It stays
 * until it is taken off. What it gives is not taken from the other car: that is up to the
 * caller, see lrg_car_electrics_get_jump_amps().
 *
 * Returns: %FALSE for numbers that cannot be: more than 40 V, or less than 0
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_electrics_jump (LrgCarElectrics *self,
                                 gdouble          volts,
                                 gdouble          ohms);

/**
 * lrg_car_electrics_get_jump_amps:
 * @self: an #LrgCarElectrics
 *
 * Returns: A that came in the last step through the cables of lrg_car_electrics_jump();
 *   less than 0: this car gives
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_car_electrics_get_jump_amps (LrgCarElectrics *self);

/**
 * lrg_car_electrics_add_fault:
 * @self: an #LrgCarElectrics
 * @fault: what breaks
 * @load: of which load; not looked at where the fault is of the whole car
 * @bulb: which one of a load with bulbs; only for %LRG_CAR_ELECTRICS_FAULT_BULB
 *
 * Returns: %FALSE when there is no such thing in a car
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_electrics_add_fault (LrgCarElectrics      *self,
                                      LrgCarElectricsFault  fault,
                                      LrgCarLoad            load,
                                      guint                 bulb);

/**
 * lrg_car_electrics_remove_fault:
 * @self: an #LrgCarElectrics
 * @fault: what is repaired
 * @load: of which load
 * @bulb: which one
 *
 * Puts in a new fuse, wire, bulb, belt, alternator or battery, or fills the battery. A new
 * fuse blows again while the wire is still shorted.
 *
 * Returns: %FALSE when there is no such thing in a car
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_electrics_remove_fault (LrgCarElectrics      *self,
                                         LrgCarElectricsFault  fault,
                                         LrgCarLoad            load,
                                         guint                 bulb);

/**
 * lrg_car_electrics_has_fault:
 * @self: an #LrgCarElectrics
 * @fault: what may be broken
 * @load: of which load
 * @bulb: which one
 *
 * Returns: whether it is broken, whoever or whatever did it
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_electrics_has_fault (LrgCarElectrics      *self,
                                      LrgCarElectricsFault  fault,
                                      LrgCarLoad            load,
                                      guint                 bulb);

/**
 * lrg_car_electrics_add_fault_by_name:
 * @self: an #LrgCarElectrics
 * @name: `fuse:horn`, `cut:starter`, `short:low`, `bulb:brake:2`, `belt`, `alternator`,
 *   `flat` or `old`; loads by the nicks of #LrgCarLoad, bulbs from 0
 * @error: (nullable): return location for a #GError
 *
 * lrg_car_electrics_add_fault() for scripts, consoles and files.
 *
 * Returns: %FALSE when there is no such fault
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_electrics_add_fault_by_name (LrgCarElectrics  *self,
                                              const gchar      *name,
                                              GError          **error);

/**
 * lrg_car_electrics_remove_fault_by_name:
 * @self: an #LrgCarElectrics
 * @name: as in lrg_car_electrics_add_fault_by_name()
 * @error: (nullable): return location for a #GError
 *
 * Returns: %FALSE when there is no such fault
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_car_electrics_remove_fault_by_name (LrgCarElectrics  *self,
                                                 const gchar      *name,
                                                 GError          **error);

/**
 * lrg_car_electrics_list_faults:
 * @self: an #LrgCarElectrics
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of all that is broken
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_car_electrics_list_faults (LrgCarElectrics *self);

/**
 * lrg_car_electrics_list_possible_faults:
 *
 * Returns: (transfer full) (array zero-terminated=1): the names of all that can break in
 *   any car, for a menu
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
gchar ** lrg_car_electrics_list_possible_faults (void);

/**
 * lrg_car_electrics_repair:
 * @self: an #LrgCarElectrics
 *
 * Repairs everything. The battery stays as full and as old as it is, unless it is flat or
 * worn out.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_electrics_repair (LrgCarElectrics *self);

/**
 * lrg_car_electrics_flood:
 * @self: an #LrgCarElectrics
 * @depth: 0 to 1: how high water stands, from the bottom of the car to the top of its
 *   bonnet
 *
 * Shorts the wires that are under water and kills an alternator there. Nothing calls it by
 * itself. What has been under water stays broken.
 *
 * Returns: how many things it broke
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
guint lrg_car_electrics_flood (LrgCarElectrics *self,
                               gdouble          depth);

/**
 * lrg_car_electrics_get_wiring:
 * @self: an #LrgCarElectrics
 *
 * The installation behind it, to look at and to hear its signals: `spark`, `harmed` and
 * `opened`. Change it through this class only. Its parts are `battery`, `main`,
 * `alternator`, `starter`, and for each load `fuse-`, `relay-` and `wire-` with its nick,
 * and `low-0`, `low-1` or `horn` behind them.
 *
 * Returns: (transfer none): the wiring
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgWiring * lrg_car_electrics_get_wiring (LrgCarElectrics *self);

G_END_DECLS
