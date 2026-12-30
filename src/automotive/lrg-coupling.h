/* lrg-coupling.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCoupling: what holds a trailer to the vehicle ahead of it, and tells it to brake.
 *
 * docs/modules/automotive/towing.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-dynamics.h"
#include "lrg-tow-anchor.h"

G_BEGIN_DECLS

/**
 * LrgCouplingKind:
 * @LRG_COUPLING_KIND_BALL: the ball of a car and the head of its trailer
 * @LRG_COUPLING_KIND_DRAWBAR: a jaw with a pin, and the eye of a drawbar
 * @LRG_COUPLING_KIND_FIFTH_WHEEL: the plate of a tractor and the pin of a semi-trailer
 *
 * How a trailer hangs on.
 *
 * Since: 0.49
 */
typedef enum
{
	LRG_COUPLING_KIND_BALL,
	LRG_COUPLING_KIND_DRAWBAR,
	LRG_COUPLING_KIND_FIFTH_WHEEL
} LrgCouplingKind;

LRG_AVAILABLE_IN_ALL
GType lrg_coupling_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COUPLING_KIND (lrg_coupling_kind_get_type ())

/**
 * LrgCouplingBrake:
 * @LRG_COUPLING_BRAKE_NONE: the trailer has none, or somebody else works them
 * @LRG_COUPLING_BRAKE_OVERRUN: it brakes by how hard it runs into the vehicle ahead, and
 *   not while it stands or is backed up
 * @LRG_COUPLING_BRAKE_ELECTRIC: magnets, by the pedal of the vehicle ahead
 * @LRG_COUPLING_BRAKE_AIR: compressed air, by that pedal and somewhat later; it brakes
 *   by springs when the lines are off
 *
 * How the brakes of a trailer know that they are to brake.
 *
 * Since: 0.49
 */
typedef enum
{
	LRG_COUPLING_BRAKE_NONE,
	LRG_COUPLING_BRAKE_OVERRUN,
	LRG_COUPLING_BRAKE_ELECTRIC,
	LRG_COUPLING_BRAKE_AIR
} LrgCouplingBrake;

LRG_AVAILABLE_IN_ALL
GType lrg_coupling_brake_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_COUPLING_BRAKE (lrg_coupling_brake_get_type ())

typedef struct _LrgCouplingSpec LrgCouplingSpec;

/**
 * LrgCouplingSpec:
 * @kind: what it is
 * @strength: N at which it breaks, whichever way it is pulled
 * @moment: N m at which it breaks when the trailer pries at the end of one of its angles
 * @yaw: rad that the trailer can turn to either side
 * @pitch: rad that it can nod
 * @roll: rad that it can lean beside the vehicle ahead
 * @reach: m that the two parts may be apart to lock
 * @brake: how the trailer is told to brake
 * @gain: for electric brakes and air: the share of the pedal that they brake with
 * @delay: s until they do
 * @push_least: N that a trailer with overrun brakes pushes with before it brakes
 * @push_full: N at which it brakes as hard as it can
 *
 * A coupling.  Begin with lrg_coupling_spec_init().
 *
 * Since: 0.49
 */
struct _LrgCouplingSpec
{
	LrgCouplingKind  kind;
	gdouble          strength;
	gdouble          moment;
	gdouble          yaw;
	gdouble          pitch;
	gdouble          roll;
	gdouble          reach;
	LrgCouplingBrake brake;
	gdouble          gain;
	gdouble          delay;
	gdouble          push_least;
	gdouble          push_full;
};

/**
 * lrg_coupling_spec_init:
 * @spec: (out caller-allocates): to fill
 * @kind: what it is
 * @towing: kg of the vehicle ahead
 * @trailer: kg of the trailer
 *
 * One that is made for these two, with the brakes that such a trailer usually has: none
 * below 750 kg, overrun up to 3500 kg, and air above that.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_coupling_spec_init (LrgCouplingSpec *spec,
                             LrgCouplingKind  kind,
                             gdouble          towing,
                             gdouble          trailer);

/**
 * lrg_coupling_spec_set_brake:
 * @spec: a coupling
 * @brake: how the trailer is told to brake
 *
 * Changes that, and the delay to what is usual with it.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_coupling_spec_set_brake (LrgCouplingSpec  *spec,
                                  LrgCouplingBrake  brake);

/**
 * lrg_coupling_spec_check:
 * @spec: what it is to be
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such a coupling
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_coupling_spec_check (const LrgCouplingSpec  *spec,
                                  GError                **error);

#define LRG_TYPE_COUPLING (lrg_coupling_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCoupling, lrg_coupling, LRG, COUPLING, GObject)

/**
 * lrg_coupling_new:
 * @spec: what it is
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgCoupling that is open
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgCoupling * lrg_coupling_new (const LrgCouplingSpec  *spec,
                                GError                **error);

/**
 * lrg_coupling_get_spec:
 * @self: an #LrgCoupling
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_coupling_get_spec (LrgCoupling     *self,
                            LrgCouplingSpec *out);

/**
 * lrg_coupling_lock:
 * @self: an #LrgCoupling
 * @world: the world of both
 * @towing: the body of the vehicle ahead
 * @place: (array fixed-size=3): m, its ball, jaw or plate, in the frame of that body
 * @trailer: the body of the trailer
 * @trailer_place: (array fixed-size=3): m, its head, eye or pin, in the frame of that
 * @error: (nullable): return location for a #GError
 *
 * Locks the two parts when they are near enough and point the same way.  What is still
 * between them closes within a second.  The two bodies do not touch each other from then on:
 * the angles stand in for that.  A vehicle at a coupling should count what others do to it,
 * see lrg_motor_vehicle_set_feels_others().  Not from within a step of the world.
 *
 * Returns: whether it is locked
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_coupling_lock (LrgCoupling       *self,
                            LrgDynamicsWorld  *world,
                            guint              towing,
                            const gfloat      *place,
                            guint              trailer,
                            const gfloat      *trailer_place,
                            GError           **error);

/**
 * lrg_coupling_unlock:
 * @self: an #LrgCoupling
 *
 * Opens it, also while both are running.  The two touch each other again when
 * lrg_coupling_step() finds that nothing of one is in the other.  Not from within a step of the world.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_coupling_unlock (LrgCoupling *self);

/**
 * lrg_coupling_is_locked:
 * @self: an #LrgCoupling
 *
 * Returns: whether it holds a trailer
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_coupling_is_locked (LrgCoupling *self);

/**
 * lrg_coupling_is_broken:
 * @self: an #LrgCoupling
 *
 * Returns: whether it was torn apart; such a one does not lock again until
 *   lrg_coupling_mend()
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_coupling_is_broken (LrgCoupling *self);

/**
 * lrg_coupling_mend:
 * @self: an #LrgCoupling
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_coupling_mend (LrgCoupling *self);

/**
 * lrg_coupling_step:
 * @self: an #LrgCoupling
 * @pedal: 0 to 1 of the brake pedal of the vehicle ahead
 * @hand_brake: 0 to 1 of its parking brake, which air passes on
 * @seconds: until the next one
 *
 * Works out how the trailer brakes, and closes the gap after locking.  Call it ahead of each
 * step of the world.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_coupling_step (LrgCoupling *self,
                        gdouble      pedal,
                        gdouble      hand_brake,
                        gdouble      seconds);

/**
 * lrg_coupling_get_brake:
 * @self: an #LrgCoupling
 *
 * Returns: 0 to 1, how hard the trailer is to brake: also when it is off, when its cable was
 *   pulled or its air is gone.  It is for the controls of the trailer
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_coupling_get_brake (LrgCoupling *self);

/**
 * lrg_coupling_get_force:
 * @self: an #LrgCoupling
 * @out: (out caller-allocates) (array fixed-size=3): N that the vehicle ahead was given
 *   in the last step, in the frame of the trailer: +x, it is pushed ahead, -y, the trailer
 *   rests on it
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_coupling_get_force (LrgCoupling *self,
                             gdouble     *out);

/**
 * lrg_coupling_get_angles:
 * @self: an #LrgCoupling
 * @yaw: (out) (optional): rad, the trailer points to the left of the vehicle ahead
 * @pitch: (out) (optional): rad, its nose is higher
 * @roll: (out) (optional): rad, it leans to the right
 *
 * How the two were to each other in the last step; at more than a right angle of yaw a
 * trailer has jack-knifed.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
void lrg_coupling_get_angles (LrgCoupling *self,
                              gdouble     *yaw,
                              gdouble     *pitch,
                              gdouble     *roll);

G_END_DECLS
