/* lrg-combustion.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCombustion: an engine that burns petrol or diesel.  It says what torque it has at
 * its crank and what it burns for that; an LrgDriveTrain turns the crank.
 *
 * docs/modules/automotive/engine.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../machine/lrg-drive-train.h"

G_BEGIN_DECLS

/**
 * LRG_COMBUSTION_POINTS:
 *
 * As many points the torque curve of an engine can have.
 *
 * Since: 0.46
 */
#define LRG_COMBUSTION_POINTS 16

/**
 * LrgCombustionError:
 * @LRG_COMBUSTION_ERROR_VALUE: a number of it cannot be, or some do not go together
 * @LRG_COMBUSTION_ERROR_CURVE: its torque curve has too few points, or they do not rise
 *   in speed
 * @LRG_COMBUSTION_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgCombustion.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_COMBUSTION_ERROR_VALUE,
	LRG_COMBUSTION_ERROR_CURVE,
	LRG_COMBUSTION_ERROR_STATE
} LrgCombustionError;

/**
 * LRG_COMBUSTION_ERROR:
 *
 * The domain of #LrgCombustionError.
 *
 * Since: 0.46
 */
#define LRG_COMBUSTION_ERROR (lrg_combustion_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_combustion_error_quark (void);

/**
 * LrgCombustionKind:
 * @LRG_COMBUSTION_KIND_PETROL: a throttle and sparks
 * @LRG_COMBUSTION_KIND_DIESEL: no throttle; as much fuel as torque is wanted
 *
 * What an engine burns.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_COMBUSTION_KIND_PETROL,
	LRG_COMBUSTION_KIND_DIESEL
} LrgCombustionKind;

#define LRG_TYPE_COMBUSTION_KIND (lrg_combustion_kind_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_combustion_kind_get_type (void) G_GNUC_CONST;

/**
 * LrgCombustionFactor:
 * @LRG_COMBUSTION_FACTOR_WEAR: worn: less torque from the same fuel
 * @LRG_COMBUSTION_FACTOR_HEAT: overheated: less torque from the same fuel
 * @LRG_COMBUSTION_FACTOR_AIR: a blocked filter, thin air: less torque and less fuel
 * @LRG_COMBUSTION_FACTOR_COLD: cold: less torque, more friction, slow to catch
 *
 * What makes an engine weaker than it was built.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_COMBUSTION_FACTOR_WEAR,
	LRG_COMBUSTION_FACTOR_HEAT,
	LRG_COMBUSTION_FACTOR_AIR,
	LRG_COMBUSTION_FACTOR_COLD
} LrgCombustionFactor;

#define LRG_TYPE_COMBUSTION_FACTOR (lrg_combustion_factor_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_combustion_factor_get_type (void) G_GNUC_CONST;

typedef struct _LrgCombustionSpec   LrgCombustionSpec;
typedef struct _LrgCombustionOutput LrgCombustionOutput;

/**
 * LrgCombustionSpec:
 * @kind: what it burns
 * @cylinders: how many, 1 to 24; for its sound, nothing here depends on it
 * @displacement: l, all cylinders together
 * @inertia: kg m2 of crank and flywheel; for the shaft that the caller makes
 * @idle_rpm: turns a minute with nobody on the pedal
 * @limit_rpm: where the limiter cuts
 * @limiter_band: rpm below that where it lets go again
 * @n_points: how many of the next two are used, 2 to %LRG_COMBUSTION_POINTS
 * @curve_rpm: turns a minute, each more than the one before
 * @curve_torque: N m at the flywheel there with the pedal down and full boost
 * @friction: kPa of mean pressure that its friction takes: this, and @friction_1 for each
 *   1000 rpm, and @friction_2 for each 1000 rpm squared
 * @friction_1: kPa for each 1000 rpm
 * @friction_2: kPa for each 1000 rpm squared
 * @pumping: kPa more with the throttle closed
 * @boost: kPa above that of the air that its turbo makes, 0 without one
 * @boost_wake_rpm: where that begins
 * @boost_full_rpm: from where it is all there
 * @spool_time: s from no boost to 0.9 of it
 * @best_consumption: g/kWh where it is best
 * @best_rpm: turns a minute there
 * @best_load: share of the full torque there, 0.3 to 1
 * @speed_rise: how much more it burns, as a share, at @limit_rpm by its speed alone
 * @load_rise: how much more it burns, as a share, with the pedal down than at @best_load
 * @idle_consumption: kg/h while it idles without a load; 0: worked out
 * @heating_value: MJ/kg of its fuel
 * @coolant_share: of what is neither work nor friction how much warms the coolant; the
 *   rest leaves by the exhaust
 * @starter_torque: N m its starter has at the crank while that stands
 * @starter_rpm: turns a minute of the crank at which nothing is left of it
 *
 * What an engine is. Begin with lrg_combustion_spec_init() or
 * lrg_combustion_spec_from_peaks().
 *
 * Since: 0.46
 */
struct _LrgCombustionSpec
{
	LrgCombustionKind kind;
	guint             cylinders;
	gdouble           displacement;
	gdouble           inertia;
	gdouble           idle_rpm;
	gdouble           limit_rpm;
	gdouble           limiter_band;
	guint             n_points;
	gdouble           curve_rpm[LRG_COMBUSTION_POINTS];
	gdouble           curve_torque[LRG_COMBUSTION_POINTS];
	gdouble           friction;
	gdouble           friction_1;
	gdouble           friction_2;
	gdouble           pumping;
	gdouble           boost;
	gdouble           boost_wake_rpm;
	gdouble           boost_full_rpm;
	gdouble           spool_time;
	gdouble           best_consumption;
	gdouble           best_rpm;
	gdouble           best_load;
	gdouble           speed_rise;
	gdouble           load_rise;
	gdouble           idle_consumption;
	gdouble           heating_value;
	gdouble           coolant_share;
	gdouble           starter_torque;
	gdouble           starter_rpm;
};

/**
 * LrgCombustionOutput:
 * @torque: N m at the crank, all taken together: less than nothing brakes it
 * @drive: N m of it that push the crank: what burns, and the starter
 * @slope: N m that @drive changes by for each rad/s more, never above 0
 * @friction: N m of it that resist, whichever way the crank turns, never below 0
 * @speed: rad/s of the crank that all this is for
 * @rpm: the same as turns a minute
 * @running: whether it runs by itself
 * @stalled: whether it died in this step
 * @limited: whether the limiter cuts now
 * @overrun: whether it gets no fuel because the car drives it
 * @load: how much of all that it could do now it does, 0 to 1
 * @boost: kPa above that of the air
 * @manifold: kPa, absolute
 * @fuel_rate: kg/s
 * @power: W at the crank: @torque by @speed
 * @starter_power: W that its starter gives the crank
 * @heat_coolant: W into its coolant and oil
 * @heat_exhaust: W out of its exhaust
 *
 * What an engine does. The power of its fuel and @starter_power are the sum of @power,
 * @heat_coolant and @heat_exhaust.
 *
 * Since: 0.46
 */
struct _LrgCombustionOutput
{
	gdouble  torque;
	gdouble  drive;
	gdouble  slope;
	gdouble  friction;
	gdouble  speed;
	gdouble  rpm;
	gboolean running;
	gboolean stalled;
	gboolean limited;
	gboolean overrun;
	gdouble  load;
	gdouble  boost;
	gdouble  manifold;
	gdouble  fuel_rate;
	gdouble  power;
	gdouble  starter_power;
	gdouble  heat_coolant;
	gdouble  heat_exhaust;
};

/**
 * lrg_combustion_spec_init:
 * @spec: (out caller-allocates): to fill
 * @kind: what it burns
 *
 * An engine of a common car: with petrol the 2.0 l that the EPA measured in a 2014
 * Mazda 3, with diesel a turbo of 2.0 l and 110 kW.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_spec_init (LrgCombustionSpec *spec,
                               LrgCombustionKind  kind);

/**
 * lrg_combustion_spec_from_peaks:
 * @spec: (out caller-allocates): to fill
 * @kind: what it burns
 * @displacement: l
 * @torque: N m, its most
 * @torque_rpm: turns a minute there; of a range the upper end
 * @watts: W, its most power
 * @power_rpm: turns a minute there, above @torque_rpm; of a range the upper end
 * @error: (nullable): return location for an #LrgCombustionError
 *
 * An engine by what is printed of any. With more torque than its size has without a
 * turbo it gets one. All else is guessed by its size and can be changed after.
 *
 * Returns: %FALSE when there can be no such engine
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_combustion_spec_from_peaks (LrgCombustionSpec  *spec,
                                         LrgCombustionKind   kind,
                                         gdouble             displacement,
                                         gdouble             torque,
                                         gdouble             torque_rpm,
                                         gdouble             watts,
                                         gdouble             power_rpm,
                                         GError            **error);

/**
 * lrg_combustion_spec_check:
 * @spec: an engine
 * @error: (nullable): return location for an #LrgCombustionError
 *
 * Returns: whether there can be such an engine
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_combustion_spec_check (const LrgCombustionSpec  *spec,
                                    GError                  **error);

/**
 * lrg_combustion_spec_get_torque:
 * @spec: an engine
 * @rpm: turns a minute
 *
 * Returns: N m it has there with the pedal down and full boost
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_combustion_spec_get_torque (const LrgCombustionSpec *spec,
                                        gdouble                  rpm);

/**
 * lrg_combustion_spec_get_drag:
 * @spec: an engine
 * @rpm: turns a minute
 *
 * Returns: N m that it brakes with there, without fuel and with the throttle closed
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_combustion_spec_get_drag (const LrgCombustionSpec *spec,
                                      gdouble                  rpm);

/**
 * lrg_combustion_output_feed:
 * @output: what an engine does
 * @train: the train that has its crank
 * @crank: the shaft that is the crank
 *
 * Sets `drive`, `drive_speed` and `friction` of the crank, and leaves all else of it.
 *
 * Returns: %FALSE when there is no such shaft
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_combustion_output_feed (const LrgCombustionOutput *output,
                                     LrgDriveTrain             *train,
                                     guint                      crank);

#define LRG_TYPE_COMBUSTION (lrg_combustion_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCombustion, lrg_combustion, LRG, COMBUSTION, GObject)

/**
 * lrg_combustion_new:
 * @spec: what it is
 * @error: (nullable): return location for an #LrgCombustionError
 *
 * It stands, with ignition and fuel: turn it with lrg_combustion_set_cranking(), or see
 * lrg_combustion_start().
 *
 * Returns: (transfer full) (nullable): an engine, or %NULL on error
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgCombustion * lrg_combustion_new (const LrgCombustionSpec  *spec,
                                    GError                  **error);

/**
 * lrg_combustion_get_spec:
 * @self: an #LrgCombustion
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_get_spec (LrgCombustion     *self,
                              LrgCombustionSpec *out);

/**
 * lrg_combustion_set_spec:
 * @self: an #LrgCombustion
 * @spec: what it is from now on
 * @error: (nullable): return location for an #LrgCombustionError
 *
 * Tunes an engine; it runs on.
 *
 * Returns: %FALSE when there can be no such engine; it stays what it was then
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_combustion_set_spec (LrgCombustion            *self,
                                  const LrgCombustionSpec  *spec,
                                  GError                  **error);

/**
 * lrg_combustion_step:
 * @self: an #LrgCombustion
 * @throttle: how far the pedal is down, 0 to 1
 * @crank_speed: rad/s of its crank now
 * @seconds: how long until the next step
 * @out: (out caller-allocates) (optional): what it does meanwhile
 *
 * To be called before each step of the train, with the speed after the last one. What is
 * no number counts as 0.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_step (LrgCombustion       *self,
                          gdouble              throttle,
                          gdouble              crank_speed,
                          gdouble              seconds,
                          LrgCombustionOutput *out);

/**
 * lrg_combustion_read:
 * @self: an #LrgCombustion
 * @out: (out caller-allocates): what it did in the last step
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_read (LrgCombustion       *self,
                          LrgCombustionOutput *out);

/**
 * lrg_combustion_start:
 * @self: an #LrgCombustion
 *
 * Lets it run at once, without a starter. Give its crank the speed of idling as well,
 * else it has to come up from where it is.
 *
 * Returns: %FALSE without ignition, without fuel or without any strength
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_combustion_start (LrgCombustion *self);

/**
 * lrg_combustion_is_running:
 * @self: an #LrgCombustion
 *
 * Returns: whether it runs by itself
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_combustion_is_running (LrgCombustion *self);

/**
 * lrg_combustion_set_ignition:
 * @self: an #LrgCombustion
 * @on: whether the key is turned; %FALSE stops it
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_set_ignition (LrgCombustion *self,
                                  gboolean       on);

/**
 * lrg_combustion_get_ignition:
 * @self: an #LrgCombustion
 *
 * Returns: whether the key is turned
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_combustion_get_ignition (LrgCombustion *self);

/**
 * lrg_combustion_set_cranking:
 * @self: an #LrgCombustion
 * @strength: of its starter: 0 is off, 1 is one with a good battery
 *
 * Both the torque and the speed of the starter go by it, as those of a motor go by its
 * volts.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_set_cranking (LrgCombustion *self,
                                  gdouble        strength);

/**
 * lrg_combustion_get_cranking:
 * @self: an #LrgCombustion
 *
 * Returns: the strength of its starter now
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_combustion_get_cranking (LrgCombustion *self);

/**
 * lrg_combustion_set_fuel:
 * @self: an #LrgCombustion
 * @there: whether fuel comes; %FALSE and it dies
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_set_fuel (LrgCombustion *self,
                              gboolean       there);

/**
 * lrg_combustion_get_fuel:
 * @self: an #LrgCombustion
 *
 * Returns: whether fuel comes
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_combustion_get_fuel (LrgCombustion *self);

/**
 * lrg_combustion_set_strength:
 * @self: an #LrgCombustion
 * @which: what makes it weaker
 * @strength: 1 is as built, 0 is nothing left
 *
 * All of them are multiplied. With nothing left of one it dies.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_set_strength (LrgCombustion       *self,
                                  LrgCombustionFactor  which,
                                  gdouble              strength);

/**
 * lrg_combustion_get_strength:
 * @self: an #LrgCombustion
 * @which: what makes it weaker
 *
 * Returns: 1 as built to 0 for nothing left
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_combustion_get_strength (LrgCombustion       *self,
                                     LrgCombustionFactor  which);

/**
 * lrg_combustion_set_torque_cut:
 * @self: an #LrgCombustion
 * @cut: 0 for none, 1 for all that burns
 *
 * Takes torque away at once, for a gearbox that shifts or a wheel that spins. It lasts
 * until it is set again.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_combustion_set_torque_cut (LrgCombustion *self,
                                    gdouble        cut);

/**
 * lrg_combustion_get_torque_cut:
 * @self: an #LrgCombustion
 *
 * Returns: how much is taken away
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_combustion_get_torque_cut (LrgCombustion *self);

/**
 * lrg_combustion_get_used:
 * @self: an #LrgCombustion
 *
 * Returns: kg of fuel it burned since it was made
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_combustion_get_used (LrgCombustion *self);

G_END_DECLS
