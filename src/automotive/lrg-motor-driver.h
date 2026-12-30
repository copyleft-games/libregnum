/* lrg-motor-driver.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMotorDriver: somebody who drives an LrgMotorVehicle along a line with pedals, a
 * steering wheel and a gear lever.
 *
 * docs/modules/automotive/ai.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-drive-line.h"
#include "lrg-gearbox.h"
#include "lrg-motor-vehicle.h"

G_BEGIN_DECLS

/**
 * LrgMotorDriverError:
 * @LRG_MOTOR_DRIVER_ERROR_SPEC: there cannot be such a driver
 * @LRG_MOTOR_DRIVER_ERROR_STATE: a saved state that is not one of this driver
 *
 * Since: 0.50
 */
typedef enum
{
	LRG_MOTOR_DRIVER_ERROR_SPEC,
	LRG_MOTOR_DRIVER_ERROR_STATE
} LrgMotorDriverError;

#define LRG_MOTOR_DRIVER_ERROR (lrg_motor_driver_error_quark ())
LRG_AVAILABLE_IN_ALL
GQuark lrg_motor_driver_error_quark (void);

/**
 * LrgMotorDriverJob:
 * @LRG_MOTOR_DRIVER_JOB_REST: stands with the brakes on
 * @LRG_MOTOR_DRIVER_JOB_FOLLOW: drives along the line
 * @LRG_MOTOR_DRIVER_JOB_DRIFT: the same, but sideways through its tight bends. For a car
 *   that is driven at the back, with its aids off
 * @LRG_MOTOR_DRIVER_JOB_REVERSE: backs up along the line, with its trailer when there is one
 *
 * What a driver does.
 *
 * Since: 0.50
 */
typedef enum
{
	LRG_MOTOR_DRIVER_JOB_REST,
	LRG_MOTOR_DRIVER_JOB_FOLLOW,
	LRG_MOTOR_DRIVER_JOB_DRIFT,
	LRG_MOTOR_DRIVER_JOB_REVERSE
} LrgMotorDriverJob;

LRG_AVAILABLE_IN_ALL
GType lrg_motor_driver_job_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MOTOR_DRIVER_JOB (lrg_motor_driver_job_get_type ())

/**
 * LrgMotorDriverState:
 * @LRG_MOTOR_DRIVER_STATE_RESTS: it has nothing to do
 * @LRG_MOTOR_DRIVER_STATE_DRIVES: under way
 * @LRG_MOTOR_DRIVER_STATE_WAITS: it stands behind somebody
 * @LRG_MOTOR_DRIVER_STATE_FREES: it does not get on, and rocks to and fro
 * @LRG_MOTOR_DRIVER_STATE_SHUNTS: it pulls ahead to get its trailer straight
 * @LRG_MOTOR_DRIVER_STATE_ARRIVED: at the end of the line
 * @LRG_MOTOR_DRIVER_STATE_STUCK: it has given up
 *
 * How that goes.
 *
 * Since: 0.50
 */
typedef enum
{
	LRG_MOTOR_DRIVER_STATE_RESTS,
	LRG_MOTOR_DRIVER_STATE_DRIVES,
	LRG_MOTOR_DRIVER_STATE_WAITS,
	LRG_MOTOR_DRIVER_STATE_FREES,
	LRG_MOTOR_DRIVER_STATE_SHUNTS,
	LRG_MOTOR_DRIVER_STATE_ARRIVED,
	LRG_MOTOR_DRIVER_STATE_STUCK
} LrgMotorDriverState;

LRG_AVAILABLE_IN_ALL
GType lrg_motor_driver_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_MOTOR_DRIVER_STATE (lrg_motor_driver_state_get_type ())

typedef struct _LrgMotorDriverSpec    LrgMotorDriverSpec;
typedef struct _LrgMotorDriverReading LrgMotorDriverReading;

/**
 * LrgMotorDriverSpec:
 * @aside: m/s2 that it takes bends with
 * @faster: m/s2 that it gets faster by at most
 * @slower: m/s2 that it brakes with, when nothing is in the way
 * @most: m/s, never faster than this
 * @backward: m/s, never faster backward
 * @gap: m that it leaves to who stands ahead
 * @headway: s behind who drives ahead, beside @gap
 * @laps: how often it goes round a closed line; 0: for ever. Who begins on the second half
 *   of it stands before the start, and its rounds count from there
 * @locks: whether it locks differentials and takes the low range when wheels spin
 * @tries: how often it rocks to and fro before it gives up; 0: it does neither
 *
 * How somebody drives.  Begin with lrg_motor_driver_spec_init().
 *
 * Since: 0.50
 */
struct _LrgMotorDriverSpec
{
	gdouble  aside;
	gdouble  faster;
	gdouble  slower;
	gdouble  most;
	gdouble  backward;
	gdouble  gap;
	gdouble  headway;
	guint    laps;
	gboolean locks;
	guint    tries;
};

/**
 * LrgMotorDriverReading:
 * @state: how it goes
 * @distance: m along its line
 * @right: m that it is to the right of it, seen the way the line goes
 * @goal: m/s that it wants to go now; less than 0 backward
 * @laps: rounds that are done
 * @fold: rad that the vehicle points to the right of its trailer
 *
 * Since: 0.50
 */
struct _LrgMotorDriverReading
{
	LrgMotorDriverState state;
	gdouble             distance;
	gdouble             right;
	gdouble             goal;
	guint               laps;
	gdouble             fold;
};

/**
 * lrg_motor_driver_spec_init:
 * @spec: (out caller-allocates): to fill
 *
 * Somebody calm on a road: 3 m/s2 in bends, 2.5 m/s2 faster and 3.5 m/s2 slower, up to
 * 25 m/s.  For a race take about 0.9 of what the tires hold.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_driver_spec_init (LrgMotorDriverSpec *spec);

/**
 * lrg_motor_driver_spec_check:
 * @spec: how somebody is to drive
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether that can be
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_driver_spec_check (const LrgMotorDriverSpec  *spec,
                                      GError                   **error);

#define LRG_TYPE_MOTOR_DRIVER (lrg_motor_driver_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMotorDriver, lrg_motor_driver, LRG, MOTOR_DRIVER, GObject)

/**
 * lrg_motor_driver_new:
 * @spec: how it drives
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgMotorDriver, who rests
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgMotorDriver * lrg_motor_driver_new (const LrgMotorDriverSpec  *spec,
                                       GError                   **error);

/**
 * lrg_motor_driver_get_spec:
 * @self: an #LrgMotorDriver
 * @out: (out caller-allocates): how it drives
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_driver_get_spec (LrgMotorDriver     *self,
                                LrgMotorDriverSpec *out);

/**
 * lrg_motor_driver_set_spec:
 * @self: an #LrgMotorDriver
 * @spec: how it is to drive from now on
 * @error: (nullable): return location for a #GError
 *
 * Its line is planned anew with that.
 *
 * Returns: %FALSE when that cannot be; nothing is changed then
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_driver_set_spec (LrgMotorDriver            *self,
                                    const LrgMotorDriverSpec  *spec,
                                    GError                   **error);

/**
 * lrg_motor_driver_set_line:
 * @self: an #LrgMotorDriver
 * @line: (nullable): where to drive
 *
 * It takes a copy and plans its own speed for it. It looks for its place on it anew, and
 * the rounds count from 0.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_driver_set_line (LrgMotorDriver *self,
                                LrgDriveLine   *line);

/**
 * lrg_motor_driver_get_line:
 * @self: an #LrgMotorDriver
 *
 * Returns: (transfer none) (nullable): its own line, with its speeds
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgDriveLine * lrg_motor_driver_get_line (LrgMotorDriver *self);

/**
 * lrg_motor_driver_set_job:
 * @self: an #LrgMotorDriver
 * @job: what to do from now on
 *
 * Without a line it rests, whatever its job is.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_driver_set_job (LrgMotorDriver    *self,
                               LrgMotorDriverJob  job);

/**
 * lrg_motor_driver_get_job:
 * @self: an #LrgMotorDriver
 *
 * Returns: what it does
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgMotorDriverJob lrg_motor_driver_get_job (LrgMotorDriver *self);

/**
 * lrg_motor_driver_set_ahead:
 * @self: an #LrgMotorDriver
 * @gap: m between its bumper and what is ahead of it; less than 0: nothing is
 * @speed: m/s that this goes the same way
 *
 * Who is in the way. It counts until something else is said.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_driver_set_ahead (LrgMotorDriver *self,
                                 gdouble         gap,
                                 gdouble         speed);

/**
 * lrg_motor_driver_set_trailer:
 * @self: an #LrgMotorDriver
 * @trailer: (nullable): what hangs on its vehicle; one that does not steer itself
 * @hitch: m from the origin of its vehicle to the coupling, ahead
 * @pin: m from the origin of the trailer to the coupling, ahead
 *
 * It needs to know it to back up. Ahead it makes no difference.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_driver_set_trailer (LrgMotorDriver  *self,
                                   LrgMotorVehicle *trailer,
                                   gdouble          hitch,
                                   gdouble          pin);

/**
 * lrg_motor_driver_step:
 * @self: an #LrgMotorDriver
 * @vehicle: what it drives, always the same one
 * @delta: s since the last step
 * @controls: (inout): its hands and feet: throttle, brake, clutch, steering wheel and hand
 *   brake are set; ignition and starter stay as they are
 * @mode: (out) (optional): where the gear lever is to stand
 *
 * Looks and decides. The controls are not given to the vehicle; do that with
 * lrg_motor_vehicle_set_controls(), and the lever with lrg_gearbox_set_mode(). With
 * @locks in its spec it works the locks of @vehicle itself.
 *
 * Returns: %FALSE when @vehicle has no body: then it rests
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_driver_step (LrgMotorDriver   *self,
                                LrgMotorVehicle  *vehicle,
                                gdouble           delta,
                                LrgMotorControls *controls,
                                LrgGearboxMode   *mode);

/**
 * lrg_motor_driver_read:
 * @self: an #LrgMotorDriver
 * @out: (out caller-allocates): how it goes
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_driver_read (LrgMotorDriver        *self,
                            LrgMotorDriverReading *out);

G_END_DECLS
