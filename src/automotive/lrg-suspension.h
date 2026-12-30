/* lrg-suspension.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSuspension: what is between a body and the two wheels of one axle: springs,
 * dampers, stops, an anti-roll bar, and how the wheels lean and turn as they travel.
 *
 * docs/modules/automotive/suspension.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgSuspensionError:
 * @LRG_SUSPENSION_ERROR_VALUE: a number of it cannot be
 * @LRG_SUSPENSION_ERROR_STATE: a saved state is damaged or of another version
 *
 * What can go wrong with an #LrgSuspension.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_SUSPENSION_ERROR_VALUE,
	LRG_SUSPENSION_ERROR_STATE
} LrgSuspensionError;

/**
 * LRG_SUSPENSION_ERROR:
 *
 * The domain of #LrgSuspensionError.
 *
 * Since: 0.46
 */
#define LRG_SUSPENSION_ERROR (lrg_suspension_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_suspension_error_quark (void);

/**
 * LrgSuspensionKind:
 * @LRG_SUSPENSION_KIND_INDEPENDENT: each wheel travels by itself: wishbones, struts,
 *   trailing arms
 * @LRG_SUSPENSION_KIND_SOLID: a beam from wheel to wheel: what lifts one leans both
 *
 * How the two wheels hang together.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_SUSPENSION_KIND_INDEPENDENT,
	LRG_SUSPENSION_KIND_SOLID
} LrgSuspensionKind;

#define LRG_TYPE_SUSPENSION_KIND (lrg_suspension_kind_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_suspension_kind_get_type (void) G_GNUC_CONST;

/**
 * LrgSuspensionSpring:
 * @LRG_SUSPENSION_SPRING_COIL: a coil spring; it does not pull
 * @LRG_SUSPENSION_SPRING_LEAF: leaves that rub on each other: they hold still until
 *   the push is more than their friction
 * @LRG_SUSPENSION_SPRING_TORSION: a bar that is twisted: as a coil, and it pulls too
 * @LRG_SUSPENSION_SPRING_AIR: a bellows: the more it carries the stiffer it is, so
 *   that the body swings as fast with a load as without
 *
 * What carries the body.
 *
 * Since: 0.46
 */
typedef enum
{
	LRG_SUSPENSION_SPRING_COIL,
	LRG_SUSPENSION_SPRING_LEAF,
	LRG_SUSPENSION_SPRING_TORSION,
	LRG_SUSPENSION_SPRING_AIR
} LrgSuspensionSpring;

#define LRG_TYPE_SUSPENSION_SPRING (lrg_suspension_spring_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_suspension_spring_get_type (void) G_GNUC_CONST;

typedef struct _LrgSuspensionSpec   LrgSuspensionSpec;
typedef struct _LrgSuspensionInput  LrgSuspensionInput;
typedef struct _LrgSuspensionOutput LrgSuspensionOutput;

/**
 * LrgSuspensionSpec:
 * @kind: how the wheels hang together
 * @spring: what carries the body
 * @track: m from the middle of one wheel to that of the other
 * @spring_base: m from one spring to the other, of a solid axle only; 0 counts as
 *   seven tenths of @track
 * @rate: N/m of one spring: as felt at the wheel, of a solid axle where it stands. Of an air spring the
 *   rate it has at @load
 * @progression: how much more of @rate there is for each metre it is pressed
 * @load: N that one spring carries at rest: it holds the body at its height
 * @friction: N that the leaves rub with
 * @bump: N s/m of one damper while the wheel comes up
 * @rebound: N s/m while it goes down
 * @knee: m/s above which a damper opens and gives only @above of these; 0: never
 * @above: that share, 0 to 1
 * @travel_up: m from rest to the upper stop
 * @travel_down: m to the lower one
 * @stop_rate: N/m of the stops; 0 counts as ten times @rate
 * @anti_roll: N/m of the bar at the wheel: what it adds for each metre that one wheel
 *   is higher than the other
 * @wheel_mass: kg that travels with one wheel: wheel, tire, hub, brake and its share of
 *   arms or axle
 * @roll_inertia: kg m2 of a solid axle about the way it goes; 0 counts as that of its
 *   masses at the wheels
 * @camber: rad that the wheels lean at rest, less than nothing: their tops to the
 *   middle
 * @camber_gain: rad for each metre that a wheel comes up
 * @toe: rad that the wheels point to the middle at rest
 * @toe_gain: rad for each metre that a wheel comes up
 *
 * What the suspension of an axle is. Begin with lrg_suspension_spec_init().
 *
 * Since: 0.46
 */
struct _LrgSuspensionSpec
{
	LrgSuspensionKind   kind;
	LrgSuspensionSpring spring;
	gdouble             track;
	gdouble             spring_base;
	gdouble             rate;
	gdouble             progression;
	gdouble             load;
	gdouble             friction;
	gdouble             bump;
	gdouble             rebound;
	gdouble             knee;
	gdouble             above;
	gdouble             travel_up;
	gdouble             travel_down;
	gdouble             stop_rate;
	gdouble             anti_roll;
	gdouble             wheel_mass;
	gdouble             roll_inertia;
	gdouble             camber;
	gdouble             camber_gain;
	gdouble             toe;
	gdouble             toe_gain;
};

/**
 * LrgSuspensionInput:
 * @push: (array fixed-size=2): N that the ground pushes each wheel up with
 * @body_speed: (array fixed-size=2): m/s at which the body goes up above each wheel
 * @gravity: m/s2 that pulls the wheels down
 * @twist: N m that a drive shaft turns a solid axle with: more than nothing presses the
 *   left wheel down and lifts the right one
 * @paired: whether @mate is said
 * @mate: (array fixed-size=2): m that the wheels of the next axle have come up. The two
 *   axles then share their springs, as those of a truck do on a walking beam
 *
 * What a suspension meets in a step. Index 0 is left, 1 is right.
 *
 * Since: 0.46
 */
struct _LrgSuspensionInput
{
	gdouble  push[2];
	gdouble  body_speed[2];
	gdouble  gravity;
	gdouble  twist;
	gboolean paired;
	gdouble  mate[2];
};

/**
 * LrgSuspensionOutput:
 * @force: (array fixed-size=2): N that the body is pushed up with above each wheel
 * @height: (array fixed-size=2): m that each wheel is above its place at rest, as seen
 *   from the body
 * @speed: (array fixed-size=2): m/s at which it comes up, as seen from the body
 * @camber: (array fixed-size=2): rad that each leans, less than nothing: its top to the
 *   middle
 * @toe: (array fixed-size=2): rad that each points to the middle
 * @heat: W that the dampers and leaves make warm
 * @stopped: (array fixed-size=2): whether each is at a stop
 *
 * What a suspension did in a step.
 *
 * Since: 0.46
 */
struct _LrgSuspensionOutput
{
	gdouble  force[2];
	gdouble  height[2];
	gdouble  speed[2];
	gdouble  camber[2];
	gdouble  toe[2];
	gdouble  heat;
	gboolean stopped[2];
};

/**
 * lrg_suspension_spec_init:
 * @spec: (out caller-allocates): to fill
 * @kind: how the wheels hang together
 * @load: N that each wheel carries of the body at rest
 * @hertz: how often in a second the body swings on it: 1.0 to 1.5 of a car, 1.5 to 2 of
 *   a sports car, 1.5 to 2.5 of a truck
 *
 * A suspension by how it feels: the rate comes from @load and @hertz, the dampers are
 * a third of what would keep it from swinging at all, stiffer in rebound.
 *
 * Returns: %FALSE when there can be no such suspension
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_suspension_spec_init (LrgSuspensionSpec *spec,
                                   LrgSuspensionKind  kind,
                                   gdouble            load,
                                   gdouble            hertz);

/**
 * lrg_suspension_spec_check:
 * @spec: what it is to be
 * @error: (nullable): return location for a #GError
 *
 * Returns: whether there can be such a suspension
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_suspension_spec_check (const LrgSuspensionSpec  *spec,
                                    GError                  **error);

#define LRG_TYPE_SUSPENSION (lrg_suspension_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSuspension, lrg_suspension, LRG, SUSPENSION, GObject)

/**
 * lrg_suspension_new:
 * @spec: what it is
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): a new #LrgSuspension, at rest
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgSuspension * lrg_suspension_new (const LrgSuspensionSpec  *spec,
                                    GError                  **error);

/**
 * lrg_suspension_get_spec:
 * @self: an #LrgSuspension
 * @out: (out caller-allocates): what it is
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_suspension_get_spec (LrgSuspension     *self,
                              LrgSuspensionSpec *out);

/**
 * lrg_suspension_set_spec:
 * @self: an #LrgSuspension
 * @spec: what it is from now on
 * @error: (nullable): return location for a #GError
 *
 * Other springs, another height, a load on the bed. The wheels stay where they are
 * and move from there.
 *
 * Returns: %FALSE when there can be no such suspension; nothing is changed then
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_suspension_set_spec (LrgSuspension            *self,
                                  const LrgSuspensionSpec  *spec,
                                  GError                  **error);

/**
 * lrg_suspension_place:
 * @self: an #LrgSuspension
 * @left: m that the left wheel is above its place at rest
 * @right: m that the right one is
 * @speed: m/s at which the body goes up
 *
 * Puts the wheels somewhere, at rest as seen from the body: for a vehicle that is put
 * into a level or moved to another place.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_suspension_place (LrgSuspension *self,
                           gdouble        left,
                           gdouble        right,
                           gdouble        speed);

/**
 * lrg_suspension_get_force:
 * @self: an #LrgSuspension
 * @height: m that a wheel is above its place at rest
 *
 * Returns: N that one spring and its stops push with there, without dampers, friction
 *   and bar
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_suspension_get_force (LrgSuspension *self,
                                  gdouble        height);

/**
 * lrg_suspension_step:
 * @self: an #LrgSuspension
 * @in: what it meets
 * @seconds: how long, 1/240 or less for a truck
 * @out: (out caller-allocates): what it did
 *
 * Lets the wheels travel. Numbers that are none count as 0.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_suspension_step (LrgSuspension            *self,
                          const LrgSuspensionInput *in,
                          gdouble                   seconds,
                          LrgSuspensionOutput      *out);

G_END_DECLS
