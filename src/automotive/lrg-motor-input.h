/* lrg-motor-input.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMotorInput: what a driver does in one tick, for replays, rollback and servers.
 *
 * docs/modules/automotive/net.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../replay/lrg-input-snapshot.h"
#include "lrg-car-state.h"
#include "lrg-gearbox.h"
#include "lrg-motor-vehicle.h"
#include "lrg-motor-vehicle-component.h"

G_BEGIN_DECLS

/**
 * LRG_MOTOR_INPUT_ACTIONS:
 *
 * How many actions of an #LrgInputSnapshot one driver takes.
 *
 * Since: 0.50
 */
#define LRG_MOTOR_INPUT_ACTIONS 24

/**
 * LRG_MOTOR_INPUT_SIZE:
 *
 * Bytes of a packed #LrgMotorInput.
 *
 * Since: 0.50
 */
#define LRG_MOTOR_INPUT_SIZE 9

#define LRG_TYPE_MOTOR_INPUT (lrg_motor_input_get_type ())

typedef struct _LrgMotorInput LrgMotorInput;

/**
 * LrgMotorInput:
 * @controls: pedals, steering wheel, ignition and starter
 * @mode: where the gear lever stands
 * @gear: the gear that is asked for: more than 0 in %LRG_GEARBOX_MODE_MANUAL and
 *   %LRG_GEARBOX_MODE_DRIVE, less than 0 in %LRG_GEARBOX_MODE_REVERSE; 0: none in
 *   particular
 * @lights: the light switch
 * @indicator: -1 left, 1 right, 0 neither
 * @hazard: both sides blink
 * @horn: it is pressed
 * @wipers: 0 off to 3 fast
 *
 * Everything that a driver holds or has switched on in one tick.  Nothing in it is an event
 * ("one gear up"): when one is lost, the next says it again.
 *
 * An automatic box protects its engine also in %LRG_GEARBOX_MODE_MANUAL and leaves a gear that is too
 * high or too low.  Give it a @gear only while the player holds the paddle, a few ticks, and 0
 * after that; asked for again and again it would shift to and fro.
 *
 * Since: 0.50
 */
struct _LrgMotorInput
{
	LrgMotorControls controls;
	LrgGearboxMode   mode;
	gint             gear;
	LrgCarLights     lights;
	gint             indicator;
	gboolean         hazard;
	gboolean         horn;
	guint            wipers;
};

LRG_AVAILABLE_IN_ALL
GType lrg_motor_input_get_type (void) G_GNUC_CONST;

/**
 * lrg_motor_input_init:
 * @self: (out caller-allocates): an #LrgMotorInput
 *
 * No pedal is pressed, the ignition is on and the lever stands at
 * %LRG_GEARBOX_MODE_DRIVE, as with a new `motor-vehicle3d`.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_input_init (LrgMotorInput *self);

/**
 * lrg_motor_input_copy:
 * @self: an #LrgMotorInput
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgMotorInput * lrg_motor_input_copy (const LrgMotorInput *self);

/**
 * lrg_motor_input_free:
 * @self: (transfer full): an #LrgMotorInput of lrg_motor_input_copy()
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_input_free (LrgMotorInput *self);

/**
 * lrg_motor_input_equal:
 * @a: an #LrgMotorInput
 * @b: another one
 *
 * Returns: whether they are packed alike
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_input_equal (const LrgMotorInput *a,
                                const LrgMotorInput *b);

/**
 * lrg_motor_input_pack:
 * @self: an #LrgMotorInput
 * @out: (out caller-allocates) (array fixed-size=9): %LRG_MOTOR_INPUT_SIZE bytes
 *
 * Pedals to 1/255, the steering wheel to 1/32767.  What is out of range or no number is put
 * into it.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_input_pack (const LrgMotorInput *self,
                           guint8              *out);

/**
 * lrg_motor_input_unpack:
 * @self: (out caller-allocates): an #LrgMotorInput
 * @data: (array fixed-size=9): %LRG_MOTOR_INPUT_SIZE bytes
 *
 * Returns: %FALSE when no lrg_motor_input_pack() makes such bytes; @self is not changed then
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_motor_input_unpack (LrgMotorInput *self,
                                 const guint8  *data);

/**
 * lrg_motor_input_round:
 * @self: an #LrgMotorInput
 *
 * Makes it what the other side gets.  A car that is driven by this and one that is driven by
 * what came over the net do the same to the bit.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_input_round (LrgMotorInput *self);

/**
 * lrg_motor_input_to_snapshot:
 * @self: an #LrgMotorInput
 * @snapshot: where to put it
 * @first: the first of %LRG_MOTOR_INPUT_ACTIONS actions that it takes, at most 40
 *
 * Writes it, rounded, into the input of a player.  Other actions are left alone.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_input_to_snapshot (const LrgMotorInput *self,
                                  LrgInputSnapshot    *snapshot,
                                  guint                first);

/**
 * lrg_motor_input_from_snapshot:
 * @self: (out caller-allocates): an #LrgMotorInput
 * @snapshot: the input of a player
 * @first: the first action that it took
 *
 * Reads what lrg_motor_input_to_snapshot() wrote.  A snapshot comes from another player: what
 * cannot be is put into its range, and a snapshot in which nothing is set, as that of a player
 * who has gone, is a car whose ignition is off.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_input_from_snapshot (LrgMotorInput          *self,
                                    const LrgInputSnapshot *snapshot,
                                    guint                   first);

/**
 * lrg_motor_input_apply:
 * @self: an #LrgMotorInput
 * @vehicle: the car
 *
 * Does all of it to a car, before the world steps.  The switches that are not in it (heater,
 * windows) are left alone.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_input_apply (const LrgMotorInput      *self,
                            LrgMotorVehicleComponent *vehicle);

/**
 * lrg_motor_input_take:
 * @self: (out caller-allocates): an #LrgMotorInput
 * @vehicle: a car
 *
 * Reads what is held in a car, whoever drives it, to send or record that.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_input_take (LrgMotorInput            *self,
                           LrgMotorVehicleComponent *vehicle);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgMotorInput, lrg_motor_input_free)

G_END_DECLS
