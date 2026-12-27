/* lrg-drive-train.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDriveTrain: things that turn.  Shafts with mass, joined by gears, belts,
 * clutches and freewheels, driven by motors that are generators when something else
 * turns them, and braked by what they have to do.
 *
 * docs/modules/machine/drive-train.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_DRIVE_TRAIN_MOST:
 *
 * As many shafts, links and motors a train can have, all together.
 *
 * Since: 0.42
 */
#define LRG_DRIVE_TRAIN_MOST 4000

/**
 * LRG_DRIVE_TRAIN_HOUSING:
 *
 * Instead of a shaft: what stands still.
 *
 * Since: 0.42
 */
#define LRG_DRIVE_TRAIN_HOUSING 0

/**
 * LrgDriveTrainError:
 * @LRG_DRIVE_TRAIN_ERROR_VALUE: a number of it cannot be
 * @LRG_DRIVE_TRAIN_ERROR_SHAFT: it is to be joined with a shaft that is not there, or
 *   with the same one twice
 * @LRG_DRIVE_TRAIN_ERROR_FULL: there are %LRG_DRIVE_TRAIN_MOST
 * @LRG_DRIVE_TRAIN_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgDriveTrain.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_DRIVE_TRAIN_ERROR_VALUE,
	LRG_DRIVE_TRAIN_ERROR_SHAFT,
	LRG_DRIVE_TRAIN_ERROR_FULL,
	LRG_DRIVE_TRAIN_ERROR_STATE
} LrgDriveTrainError;

/**
 * LRG_DRIVE_TRAIN_ERROR:
 *
 * The domain of #LrgDriveTrainError.
 *
 * Since: 0.42
 */
#define LRG_DRIVE_TRAIN_ERROR (lrg_drive_train_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_drive_train_error_quark (void);

/**
 * LrgDriveLaw:
 * @LRG_DRIVE_LAW_CONSTANT: the same torque at any speed: a saw, a hoist, a mill
 * @LRG_DRIVE_LAW_LINEAR: by the speed: stirring something thick
 * @LRG_DRIVE_LAW_FAN: by its square: fans, propellers, pumps that throw water
 *
 * What a machine asks for by its speed.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_DRIVE_LAW_CONSTANT,
	LRG_DRIVE_LAW_LINEAR,
	LRG_DRIVE_LAW_FAN
} LrgDriveLaw;

#define LRG_TYPE_DRIVE_LAW (lrg_drive_law_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_drive_law_get_type (void) G_GNUC_CONST;

/**
 * LrgDriveLinkKind:
 * @LRG_DRIVE_LINK_GEAR: teeth: does not slip
 * @LRG_DRIVE_LINK_BELT: slips when more than `most` is asked of it
 * @LRG_DRIVE_LINK_CLUTCH: joins two shafts as far as it is `engaged`; with the
 *   housing it is a brake
 * @LRG_DRIVE_LINK_FREEWHEEL: takes the second along and lets it run ahead. With the
 *   housing and a ratio of -1 it is a pawl: the shaft turns forward only
 * @LRG_DRIVE_LINK_DIFFERENTIAL: two shafts share what comes from one
 *
 * How shafts are joined.
 *
 * Since: 0.42
 */
typedef enum
{
	LRG_DRIVE_LINK_GEAR,
	LRG_DRIVE_LINK_BELT,
	LRG_DRIVE_LINK_CLUTCH,
	LRG_DRIVE_LINK_FREEWHEEL,
	LRG_DRIVE_LINK_DIFFERENTIAL
} LrgDriveLinkKind;

#define LRG_TYPE_DRIVE_LINK_KIND (lrg_drive_link_kind_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_drive_link_kind_get_type (void) G_GNUC_CONST;

typedef struct _LrgDriveShaft   LrgDriveShaft;
typedef struct _LrgDriveLink    LrgDriveLink;
typedef struct _LrgDriveMotor   LrgDriveMotor;
typedef struct _LrgDriveReading LrgDriveReading;
typedef struct _LrgDriveLedger  LrgDriveLedger;

/**
 * LrgDriveShaft:
 * @inertia: kg m2 of all that turns with it
 * @speed: rad/s it begins with
 * @friction: N m of its bearings at any speed
 * @drag: N m for each rad/s
 * @load: N m that its work takes at @load_speed
 * @load_speed: rad/s, 0 or at least 1e-9
 * @law: how @load goes by the speed
 * @drive: N m that something turns it with while it stands: a crank, a water wheel, an
 *   engine. Less than nothing turns it backwards
 * @drive_speed: rad/s at which that gives nothing any more, and above which it brakes;
 *   0: it gives the same at any speed, up to the 1e6 that no shaft goes beyond. Else at
 *   least 1e-9
 * @torque: N m from outside, whichever way it turns: a weight on a drum
 *
 * A mass that turns. Fill it with zeros first; it needs @inertia only.
 *
 * Since: 0.42
 */
struct _LrgDriveShaft
{
	gdouble     inertia;
	gdouble     speed;
	gdouble     friction;
	gdouble     drag;
	gdouble     load;
	gdouble     load_speed;
	LrgDriveLaw law;
	gdouble     drive;
	gdouble     drive_speed;
	gdouble     torque;
};

/**
 * LrgDriveLink:
 * @kind: what it is
 * @a: a shaft
 * @b: another, or %LRG_DRIVE_TRAIN_HOUSING
 * @c: of a differential the second that it drives
 * @ratio: turns of @b for each of @a; less than nothing: the other way round. 0
 *   counts as 1
 * @efficiency: how much of what goes in comes out, 0 counts as 1
 * @most: N m at @a that it bears before it slips; 0: any
 * @engaged: how far it is, 0 to 1
 *
 * What joins shafts. Begin with zeros, and @engaged 1.
 *
 * Since: 0.42
 */
struct _LrgDriveLink
{
	LrgDriveLinkKind kind;
	guint            a;
	guint            b;
	guint            c;
	gdouble          ratio;
	gdouble          efficiency;
	gdouble          most;
	gdouble          engaged;
};

/**
 * LrgDriveMotor:
 * @shaft: what it turns
 * @volts_by_speed: V it makes for each rad/s, which is as well the N m it has for each
 *   ampere
 * @ohms: of its winding
 *
 * A motor, and a generator when it is turned faster than its volts would. See
 * lrg_drive_motor_init() for one by what is on its plate.
 *
 * Since: 0.42
 */
struct _LrgDriveMotor
{
	guint   shaft;
	gdouble volts_by_speed;
	gdouble ohms;
};

/**
 * LrgDriveReading:
 * @speed: rad/s of a shaft or that of a motor; of a link how much its sides slip, as
 *   seen from the second
 * @turned: rad that a shaft has turned since it was added
 * @torque: N m: of a shaft what makes it faster; of a link what it takes from its
 *   first shaft; of a motor what it has
 * @watts: of a shaft what its work takes; of a link what goes into it from its first
 *   shaft; of a motor what it gives, less than nothing for a generator
 * @heat: W that become warmth in it; of a motor only what a change of its speed within
 *   the step makes, less than nothing at times: its winding is warmed in its circuit
 * @amps: of a motor, less than nothing when it feeds
 * @volts: that a motor makes against its supply
 * @slips: whether the sides of a link do
 *
 * What a part was doing in the last step.
 *
 * Since: 0.42
 */
struct _LrgDriveReading
{
	gdouble  speed;
	gdouble  turned;
	gdouble  torque;
	gdouble  watts;
	gdouble  heat;
	gdouble  amps;
	gdouble  volts;
	gboolean slips;
};

/**
 * LrgDriveLedger:
 * @given: J that motors, drives and torques from outside have put in; what generators
 *   took is less of it
 * @stored: J that went into the speed of the shafts
 * @used: J that work took
 * @heat: J that friction, slipping and imperfect gears made warm. A step in which a
 *   shaft turns round can take a little of it back
 *
 * Where the energy went in all steps so far: @given is the sum of the others.
 *
 * Since: 0.42
 */
struct _LrgDriveLedger
{
	gdouble given;
	gdouble stored;
	gdouble used;
	gdouble heat;
};

/**
 * lrg_drive_motor_init:
 * @motor: (out caller-allocates): to fill
 * @shaft: what it turns
 * @volts: on its plate
 * @watts: on its plate: what its shaft gives
 * @rpm: on its plate: turns a minute while it gives these
 * @efficiency: watts it gives for each it takes, 0 to 1
 *
 * A motor by its plate. All it loses is taken to be lost in its winding.
 *
 * Returns: %FALSE when there can be no such motor
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_motor_init (LrgDriveMotor *motor,
                               guint          shaft,
                               gdouble        volts,
                               gdouble        watts,
                               gdouble        rpm,
                               gdouble        efficiency);

#define LRG_TYPE_DRIVE_TRAIN (lrg_drive_train_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDriveTrain, lrg_drive_train, LRG, DRIVE_TRAIN, GObject)

/**
 * lrg_drive_train_new:
 *
 * Returns: (transfer full): one with nothing in it
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgDriveTrain * lrg_drive_train_new (void);

/**
 * lrg_drive_train_add_shaft:
 * @self: an #LrgDriveTrain
 * @shaft: what to add
 * @error: (nullable): return location for an #LrgDriveTrainError
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_drive_train_add_shaft (LrgDriveTrain        *self,
                                 const LrgDriveShaft  *shaft,
                                 GError              **error);

/**
 * lrg_drive_train_add_link:
 * @self: an #LrgDriveTrain
 * @link: what to add
 * @error: (nullable): return location for an #LrgDriveTrainError
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_drive_train_add_link (LrgDriveTrain       *self,
                                const LrgDriveLink  *link,
                                GError             **error);

/**
 * lrg_drive_train_add_motor:
 * @self: an #LrgDriveTrain
 * @motor: what to add
 * @error: (nullable): return location for an #LrgDriveTrainError
 *
 * It has no current until lrg_drive_train_set_supply().
 *
 * Returns: its number, 0 on error
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_drive_train_add_motor (LrgDriveTrain        *self,
                                 const LrgDriveMotor  *motor,
                                 GError              **error);

/**
 * lrg_drive_train_remove:
 * @self: an #LrgDriveTrain
 * @id: a shaft, a link or a motor
 *
 * With a shaft go its links and motors.
 *
 * Returns: %FALSE when it is not there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_train_remove (LrgDriveTrain *self,
                                 guint          id);

/**
 * lrg_drive_train_get_shaft:
 * @self: an #LrgDriveTrain
 * @id: a shaft
 * @out: (out caller-allocates): what it is, with its speed now
 *
 * Returns: %FALSE when it is not there or no shaft
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_train_get_shaft (LrgDriveTrain *self,
                                    guint          id,
                                    LrgDriveShaft *out);

/**
 * lrg_drive_train_set_shaft:
 * @self: an #LrgDriveTrain
 * @id: a shaft
 * @shaft: what it is to be from now on, its speed included
 *
 * To change some of it begin with lrg_drive_train_get_shaft(). It costs nothing.
 *
 * Returns: %FALSE when it is not there or cannot be so
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_train_set_shaft (LrgDriveTrain       *self,
                                    guint                id,
                                    const LrgDriveShaft *shaft);

/**
 * lrg_drive_train_get_link:
 * @self: an #LrgDriveTrain
 * @id: a link
 * @out: (out caller-allocates): what it is
 *
 * Returns: %FALSE when it is not there or no link
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_train_get_link (LrgDriveTrain *self,
                                   guint          id,
                                   LrgDriveLink  *out);

/**
 * lrg_drive_train_set_engaged:
 * @self: an #LrgDriveTrain
 * @id: a link
 * @engaged: 0 lets go .. 1 is all of it
 *
 * Works a clutch, a brake, a belt that is tightened, a gear that is put in.
 *
 * Returns: %FALSE when it is not there or @engaged is no number
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_train_set_engaged (LrgDriveTrain *self,
                                      guint          id,
                                      gdouble        engaged);

/**
 * lrg_drive_train_set_ratio:
 * @self: an #LrgDriveTrain
 * @id: a link
 * @ratio: turns of the second shaft for each of the first, not 0
 *
 * Changes gear. The shafts come to their new speeds at once, and what that costs
 * is heat: a clutch in between makes it soft.
 *
 * Returns: %FALSE when it is not there or cannot be so
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_train_set_ratio (LrgDriveTrain *self,
                                    guint          id,
                                    gdouble        ratio);

/**
 * lrg_drive_train_set_supply:
 * @self: an #LrgDriveTrain
 * @id: a motor
 * @volts: of what it is connected with while no current flows
 * @ohms: inside that and on the way; infinite for a motor that is switched off
 *
 * Returns: %FALSE when it is not there or cannot be so
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_train_set_supply (LrgDriveTrain *self,
                                     guint          id,
                                     gdouble        volts,
                                     gdouble        ohms);

/**
 * lrg_drive_train_set_motor:
 * @self: an #LrgDriveTrain
 * @id: a motor
 * @motor: what it is to be from now on; its shaft stays
 *
 * Returns: %FALSE when it is not there or cannot be so
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_train_set_motor (LrgDriveTrain       *self,
                                    guint                id,
                                    const LrgDriveMotor *motor);

/**
 * lrg_drive_train_step:
 * @self: an #LrgDriveTrain
 * @seconds: how long
 *
 * Lets everything turn on. It is stable for any @seconds.
 *
 * Returns: %FALSE when it did not find which links slip in the rounds it has; the
 *   speeds are close then and not exact
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_train_step (LrgDriveTrain *self,
                               gdouble        seconds);

/**
 * lrg_drive_train_read:
 * @self: an #LrgDriveTrain
 * @id: a shaft, a link or a motor
 * @out: (out caller-allocates): what it was doing in the last step
 *
 * Returns: %FALSE when it is not there
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_drive_train_read (LrgDriveTrain   *self,
                               guint            id,
                               LrgDriveReading *out);

/**
 * lrg_drive_train_get_ledger:
 * @self: an #LrgDriveTrain
 * @out: (out caller-allocates): the sums
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_drive_train_get_ledger (LrgDriveTrain  *self,
                                 LrgDriveLedger *out);

G_END_DECLS
