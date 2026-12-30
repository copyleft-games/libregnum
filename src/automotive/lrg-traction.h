/* lrg-traction.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * An electric motor that drives a vehicle, with its inverter and its battery: the same
 * torque from standstill on, then the same power, and back into the battery when it
 * brakes.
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
 * LrgTractionError:
 * @LRG_TRACTION_ERROR_VALUE: a number of it cannot be
 *
 * What can go wrong with an #LrgTractionSpec.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_TRACTION_ERROR_VALUE
} LrgTractionError;

/**
 * LRG_TRACTION_ERROR:
 *
 * The domain of #LrgTractionError.
 *
 * Since: 0.46
 */
#define LRG_TRACTION_ERROR (lrg_traction_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_traction_error_quark (void);

typedef struct _LrgTractionSpec   LrgTractionSpec;
typedef struct _LrgTractionInput  LrgTractionInput;
typedef struct _LrgTractionOutput LrgTractionOutput;

/**
 * LrgTractionSpec:
 * @peak_torque: N m, from standstill to where @peak_power begins
 * @peak_power: W at the shaft
 * @limit_rpm: turns a minute at which nothing is left of it
 * @inertia: kg m2 of its rotor
 * @loss_torque: W lost for each N m squared: its winding
 * @loss_speed: W for each rad/s: its iron
 * @loss_wind: W for each rad/s cubed
 * @loss_still: W that inverter and pumps take while it is on
 * @coast: 0 to 1: how much of its torque brakes when nobody is on the pedal
 * @recover: 0 to 1: how much of its torque it may brake with for the brake pedal
 * @energy: kWh in its battery when that is full
 * @volts: V of the battery, half full and without a load
 * @ohms: inside the battery
 * @charge_power: W that the battery takes at most
 *
 * What an electric drive is. Begin with lrg_traction_spec_init().
 *
 * Since: 0.46
 */
struct _LrgTractionSpec
{
	gdouble peak_torque;
	gdouble peak_power;
	gdouble limit_rpm;
	gdouble inertia;
	gdouble loss_torque;
	gdouble loss_speed;
	gdouble loss_wind;
	gdouble loss_still;
	gdouble coast;
	gdouble recover;
	gdouble energy;
	gdouble volts;
	gdouble ohms;
	gdouble charge_power;
};

/**
 * LrgTractionInput:
 * @on: whether it may do anything
 * @speed: rad/s of its rotor
 * @ahead: which way it is to turn: %FALSE for backward
 * @throttle: how much of what it can is wanted, 0 to 1
 * @brake: N m that it is to brake with
 * @charge: of its battery, 0 to 1
 *
 * What is wanted of an electric drive.
 *
 * Since: 0.46
 */
struct _LrgTractionInput
{
	gboolean on;
	gdouble  speed;
	gboolean ahead;
	gdouble  throttle;
	gdouble  brake;
	gdouble  charge;
};

/**
 * LrgTractionOutput:
 * @torque: N m at its rotor, all together
 * @drive: N m of it that push
 * @slope: N m that @drive changes by for each rad/s more, never above 0
 * @friction: N m of it that brake, whichever way it turns, never below 0
 * @speed: rad/s that all this is for
 * @power: W at the rotor: @torque by @speed
 * @battery_power: W out of the cells, less than nothing into them
 * @heat: W that become warmth in motor, inverter and battery: @battery_power less @power
 *
 * What an electric drive does.
 *
 * Since: 0.46
 */
struct _LrgTractionOutput
{
	gdouble torque;
	gdouble drive;
	gdouble slope;
	gdouble friction;
	gdouble speed;
	gdouble power;
	gdouble battery_power;
	gdouble heat;
};

/**
 * lrg_traction_spec_init:
 * @spec: (out caller-allocates): to fill
 * @torque: N m, its most
 * @power: W, its most
 * @limit_rpm: turns a minute, its most
 * @energy: kWh of its battery
 * @error: (nullable): return location for an #LrgTractionError
 *
 * An electric drive by what is printed of any car. All else is worked out from that and
 * can be changed after.
 *
 * Returns: %FALSE when there can be no such drive
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_traction_spec_init (LrgTractionSpec  *spec,
                                 gdouble           torque,
                                 gdouble           power,
                                 gdouble           limit_rpm,
                                 gdouble           energy,
                                 GError          **error);

/**
 * lrg_traction_spec_check:
 * @spec: an electric drive
 * @error: (nullable): return location for an #LrgTractionError
 *
 * Returns: whether there can be such a drive
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_traction_spec_check (const LrgTractionSpec  *spec,
                                  GError                **error);

/**
 * lrg_traction_spec_get_torque:
 * @spec: an electric drive
 * @rpm: turns a minute, either way
 *
 * Returns: N m it has there at the most
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_traction_spec_get_torque (const LrgTractionSpec *spec,
                                      gdouble                rpm);

/**
 * lrg_traction_spec_work:
 * @spec: an electric drive that lrg_traction_spec_check() lets pass
 * @input: what is wanted of it
 * @out: (out caller-allocates): what it does
 *
 * It remembers nothing: the charge of the battery is with the caller, see
 * lrg_traction_spec_use().
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_traction_spec_work (const LrgTractionSpec  *spec,
                             const LrgTractionInput *input,
                             LrgTractionOutput      *out);

/**
 * lrg_traction_spec_use:
 * @spec: an electric drive
 * @charge: of its battery, 0 to 1
 * @watts: #LrgTractionOutput.battery_power
 * @seconds: how long
 *
 * Returns: the charge after that, 0 to 1
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_traction_spec_use (const LrgTractionSpec *spec,
                               gdouble                charge,
                               gdouble                watts,
                               gdouble                seconds);

/**
 * lrg_traction_output_feed:
 * @output: what a drive does
 * @train: the train that has its rotor
 * @rotor: the shaft it sits on
 *
 * Sets `drive` and `drive_speed` of the shaft and adds to its `friction`, which the
 * caller sets first. All else of it is left.
 *
 * Returns: %FALSE when there is no such shaft
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_traction_output_feed (const LrgTractionOutput *output,
                                   LrgDriveTrain           *train,
                                   guint                    rotor);

G_END_DECLS
