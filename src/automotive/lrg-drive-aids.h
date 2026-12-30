/* lrg-drive-aids.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDriveAids: what stands between a driver and the car.  Brakes that do not lock,
 * wheels that do not spin, a car that goes where it is steered, hands that catch a slide,
 * and a start at the right speed of the engine.  Each has a switch of its own.
 *
 * docs/modules/automotive/aids.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_DRIVE_AIDS_WHEELS:
 *
 * As many wheels the aids can watch: the left and the right one of each axle in turn.
 *
 * Since: 0.46
 */
#define LRG_DRIVE_AIDS_WHEELS 16

/**
 * LrgDriveAidsError:
 * @LRG_DRIVE_AIDS_ERROR_VALUE: a number of them cannot be
 * @LRG_DRIVE_AIDS_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgDriveAids.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_DRIVE_AIDS_ERROR_VALUE,
	LRG_DRIVE_AIDS_ERROR_STATE
} LrgDriveAidsError;

/**
 * LRG_DRIVE_AIDS_ERROR:
 *
 * The error domain of #LrgDriveAids.
 *
 * Since: 0.46
 */
#define LRG_DRIVE_AIDS_ERROR (lrg_drive_aids_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_drive_aids_error_quark (void);

typedef struct _LrgDriveAidsSpec   LrgDriveAidsSpec;
typedef struct _LrgDriveAidsWheel  LrgDriveAidsWheel;
typedef struct _LrgDriveAidsInput  LrgDriveAidsInput;
typedef struct _LrgDriveAidsOutput LrgDriveAidsOutput;

/**
 * LrgDriveAidsSpec:
 * @anti_lock: brakes let go of a wheel that is about to lock
 * @traction: engine and brakes hold wheels that spin
 * @stability: single brakes turn a car back that turns more, or less, than it is steered
 * @launch: with both pedals down the engine is held at @launch_rpm
 * @steer_help: 0 to 1, how much of a slide is caught by the wheel, and how far that is
 *   kept from more than the front tires can use
 * @brake_slip: slip that braked wheels are held at, 0.03 to 0.5
 * @drive_slip: slip that driven wheels are held at, 0.03 to 1
 * @strength: how hard stability brakes: share of a full brake for 1 rad/s too much
 * @steady_speed: m/s at which a car of it needs twice the angle of a slow one
 * @launch_rpm: turns a minute before the start
 *
 * What the aids of one vehicle are.
 *
 * Since: 0.46
 */
struct _LrgDriveAidsSpec
{
	gboolean anti_lock;
	gboolean traction;
	gboolean stability;
	gboolean launch;
	gdouble  steer_help;
	gdouble  brake_slip;
	gdouble  drive_slip;
	gdouble  strength;
	gdouble  steady_speed;
	gdouble  launch_rpm;
};

/**
 * LrgDriveAidsWheel:
 * @on_ground: it stands on something
 * @driven: the engine turns it
 * @over_ground: m/s ahead that its hub goes
 * @rolls: m/s that its tread goes: spin by radius
 *
 * One wheel as the aids see it.
 *
 * Since: 0.46
 */
struct _LrgDriveAidsWheel
{
	gboolean on_ground;
	gboolean driven;
	gdouble  over_ground;
	gdouble  rolls;
};

/**
 * LrgDriveAidsInput:
 * @throttle: 0 to 1, of the driver
 * @brake: 0 to 1
 * @steer: -1 to 1, to the right is positive
 * @most_steer: rad of the front wheels at 1
 * @wheelbase: m
 * @speed: m/s ahead
 * @aside: m/s to the right
 * @turns: rad/s, to the right is positive
 * @pull: m/s2 to the right
 * @rpm: of the engine
 * @n_wheels: up to %LRG_DRIVE_AIDS_WHEELS, an even number
 * @wheels: left and right of each axle, from the front
 *
 * What the aids go by.
 *
 * Since: 0.46
 */
struct _LrgDriveAidsInput
{
	gdouble           throttle;
	gdouble           brake;
	gdouble           steer;
	gdouble           most_steer;
	gdouble           wheelbase;
	gdouble           speed;
	gdouble           aside;
	gdouble           turns;
	gdouble           pull;
	gdouble           rpm;
	guint             n_wheels;
	LrgDriveAidsWheel wheels[LRG_DRIVE_AIDS_WHEELS];
};

/**
 * LrgDriveAidsOutput:
 * @steer: -1 to 1, what the rack is told instead of the driver's
 * @cut: 0 to 1, how much of the engine's torque is taken away
 * @more: for each wheel, 0 to 1: brake that is added to the pedal
 * @share: for each wheel, 0 to 1: how much of pedal and @more comes to the brake
 * @anti_lock: that is at work now, as its lamp shows
 * @traction: the same
 * @stability: the same
 * @launch: the same
 *
 * What the aids do.
 *
 * Since: 0.46
 */
struct _LrgDriveAidsOutput
{
	gdouble  steer;
	gdouble  cut;
	gdouble  more[LRG_DRIVE_AIDS_WHEELS];
	gdouble  share[LRG_DRIVE_AIDS_WHEELS];
	gboolean anti_lock;
	gboolean traction;
	gboolean stability;
	gboolean launch;
};

#define LRG_TYPE_DRIVE_AIDS (lrg_drive_aids_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDriveAids, lrg_drive_aids, LRG, DRIVE_AIDS, GObject)

/**
 * lrg_drive_aids_spec_init:
 * @spec: (out caller-allocates): where to put it
 * @on: %TRUE: all of them as in a road car, %FALSE: none
 *
 * Aids to begin with. Their numbers are the same in both cases.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_drive_aids_spec_init (LrgDriveAidsSpec *spec,
                               gboolean          on);

/**
 * lrg_drive_aids_spec_check:
 * @spec: what to look at
 * @error: (nullable): return location for %LRG_DRIVE_AIDS_ERROR_VALUE
 *
 * Whether aids can be like that.
 *
 * Returns: %TRUE when they can
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_aids_spec_check (const LrgDriveAidsSpec  *spec,
                                    GError                 **error);

/**
 * lrg_drive_aids_new:
 *
 * Aids that are all off.
 *
 * Returns: (transfer full): a new #LrgDriveAids
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgDriveAids * lrg_drive_aids_new (void);

/**
 * lrg_drive_aids_set_spec:
 * @self: an #LrgDriveAids
 * @spec: what they are from now on
 * @error: (nullable): return location for %LRG_DRIVE_AIDS_ERROR_VALUE
 *
 * Changes them, also while they are at work. What is switched off lets go at once.
 *
 * Returns: %TRUE when they are changed, %FALSE when they stay as they were
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_aids_set_spec (LrgDriveAids            *self,
                                  const LrgDriveAidsSpec  *spec,
                                  GError                 **error);

/**
 * lrg_drive_aids_get_spec:
 * @self: an #LrgDriveAids
 * @spec: (out caller-allocates): where to put it
 *
 * What they are.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_drive_aids_get_spec (LrgDriveAids     *self,
                              LrgDriveAidsSpec *spec);

/**
 * lrg_drive_aids_step:
 * @self: an #LrgDriveAids
 * @input: what the driver wants and what the car does
 * @seconds: length of the step, above 0; 0.01 or less for brakes that are to work well
 * @output: (out caller-allocates): what to do
 *
 * One step. With all of them off @output is what the driver wants.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_drive_aids_step (LrgDriveAids            *self,
                          const LrgDriveAidsInput *input,
                          gdouble                  seconds,
                          LrgDriveAidsOutput      *output);

/**
 * lrg_drive_aids_reset:
 * @self: an #LrgDriveAids
 *
 * Lets go of everything, as after the car was put somewhere else.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_drive_aids_reset (LrgDriveAids *self);

G_END_DECLS
