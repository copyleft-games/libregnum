/* lrg-air-flow.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirFlow: the moving air of a level.  It joins the wind outside
 * (LrgAirWind), the gas in rooms (LrgAirGas) and smoke near the action
 * (LrgAirSmoke), and answers one question for everything else: what is the
 * air like here?  LrgAirState answers it from any thread.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-air-grid.h"
#include "lrg-air-gas.h"
#include "lrg-air-layers.h"
#include "lrg-air-wind.h"

G_BEGIN_DECLS

/**
 * LrgAirState:
 *
 * The air of a level at one moment.  It never changes; every call is safe from
 * any thread and takes no lock.
 *
 * Since: 0.36
 */
typedef struct _LrgAirState LrgAirState;

LRG_AVAILABLE_IN_ALL
GType lrg_air_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_STATE (lrg_air_state_get_type ())

/**
 * lrg_air_state_ref:
 * @self: an #LrgAirState
 *
 * Returns: (transfer full): @self
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirState * lrg_air_state_ref (LrgAirState *self);

/**
 * lrg_air_state_unref:
 * @self: (transfer full): an #LrgAirState
 *
 * Gives a reference back.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_state_unref (LrgAirState *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgAirState, lrg_air_state_unref)

/**
 * lrg_air_state_sample:
 * @self: an #LrgAirState
 * @point: (array fixed-size=3): a point in the world
 * @out: (out caller-allocates): the air there
 *
 * Velocity, pressure, temperature, density and composition of the air at a
 * point.
 *
 * Returns: %FALSE in something solid (@out is the air outside, at rest)
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_state_sample (LrgAirState  *self,
                               const gfloat *point,
                               LrgAirSample *out);

/**
 * lrg_air_state_get_velocity:
 * @self: an #LrgAirState
 * @point: (array fixed-size=3): a point in the world
 * @out_velocity: (out caller-allocates) (array fixed-size=3): m/s, 0 in
 *   something solid
 *
 * Only the velocity.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_state_get_velocity (LrgAirState  *self,
                                 const gfloat *point,
                                 gfloat       *out_velocity);

/**
 * LrgAirVelocityFunc:
 * @point: (array fixed-size=3): a point in the world
 * @out_velocity: (out caller-allocates) (array fixed-size=3): m/s
 * @user_data: what was given with the function
 *
 * How fast the air is at a point.  lrg_air_flow_get_velocity() has this shape,
 * with the #LrgAirFlow as @user_data.
 *
 * Since: 0.36
 */
typedef void (*LrgAirVelocityFunc) (const gfloat *point,
                                    gfloat       *out_velocity,
                                    gpointer      user_data);

#define LRG_TYPE_AIR_FLOW (lrg_air_flow_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirFlow, lrg_air_flow, LRG, AIR_FLOW, GObject)

/**
 * lrg_air_flow_new:
 * @grid: (nullable): the place, or %NULL for open flat land
 *
 * Calm air in a place.  The grid is updated by whoever made it.
 *
 * Returns: (transfer full): a new #LrgAirFlow
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirFlow * lrg_air_flow_new (LrgAirGrid *grid);

/**
 * lrg_air_flow_get_grid:
 * @self: an #LrgAirFlow
 *
 * Returns: (transfer none) (nullable): the place
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirGrid * lrg_air_flow_get_grid (LrgAirFlow *self);

/**
 * lrg_air_flow_get_gas:
 * @self: an #LrgAirFlow
 *
 * Returns: (transfer none): the air in its rooms, for tanks, fans, fires and
 *   what is outside
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirGas * lrg_air_flow_get_gas (LrgAirFlow *self);

/**
 * lrg_air_flow_get_wind:
 * @self: an #LrgAirFlow
 *
 * Returns: (transfer none): its wind
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirWind * lrg_air_flow_get_wind (LrgAirFlow *self);

/**
 * lrg_air_flow_get_layers:
 * @self: an #LrgAirFlow
 *
 * Returns: (transfer none) (nullable): what the air of its rooms is made of at
 *   each height, or %NULL while nobody asked for it
 *   (lrg_air_flow_set_layered())
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirLayers * lrg_air_flow_get_layers (LrgAirFlow *self);

/**
 * lrg_air_flow_set_layered:
 * @self: an #LrgAirFlow
 * @layered: whether rooms have layers
 *
 * Gives the rooms horizontal layers (#LrgAirLayers), so that propane sinks into
 * cellars and methane gathers under ceilings, and every question about the air
 * is answered for the height it is asked at.  It costs some tenths of a
 * millisecond a frame for a building.  Switched off again the rooms are even
 * once more and keep what they hold.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_flow_set_layered (LrgAirFlow *self,
                               gboolean    layered);

/**
 * lrg_air_flow_step:
 * @self: an #LrgAirFlow
 * @dt: seconds
 *
 * Goes on in time and makes a new #LrgAirState.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_flow_step (LrgAirFlow *self,
                        gdouble     dt);

/**
 * lrg_air_flow_finish:
 * @self: an #LrgAirFlow
 *
 * Waits for what other threads still work out, so that a render comes out the
 * same every time.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_flow_finish (LrgAirFlow *self);

/**
 * lrg_air_flow_ref_state:
 * @self: an #LrgAirFlow
 *
 * The air after the last step.  May be called from any thread; threads that
 * must not wait (sound) take it from one that may.
 *
 * Returns: (transfer full): the state
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirState * lrg_air_flow_ref_state (LrgAirFlow *self);

/**
 * lrg_air_flow_sample:
 * @self: an #LrgAirFlow
 * @point: (array fixed-size=3): a point in the world
 * @out: (out caller-allocates): the air there
 *
 * lrg_air_state_sample() of the newest state.
 *
 * Returns: %FALSE in something solid
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_flow_sample (LrgAirFlow   *self,
                              const gfloat *point,
                              LrgAirSample *out);

/**
 * lrg_air_flow_get_velocity:
 * @point: (array fixed-size=3): a point in the world
 * @out_velocity: (out caller-allocates) (array fixed-size=3): m/s
 * @flow: (type LrgAirFlow): the #LrgAirFlow
 *
 * An #LrgAirVelocityFunc for things that take one.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_flow_get_velocity (const gfloat *point,
                                gfloat       *out_velocity,
                                gpointer      flow);

/**
 * lrg_air_flow_add_jet:
 * @self: an #LrgAirFlow
 * @point: (array fixed-size=3): the middle of where it begins
 * @direction: (array fixed-size=3): where it blows
 * @area: m2 it begins with
 * @speed: m/s it begins with
 *
 * Air that is blown: a table fan, a rotor (its disc, straight down), an
 * engine.  It spreads and slows down like a free jet, in the room it is in,
 * and draws air in from behind.  Fans that move air between rooms are
 * lrg_air_gas_add_fan().
 *
 * Returns: its id
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_flow_add_jet (LrgAirFlow   *self,
                            const gfloat *point,
                            const gfloat *direction,
                            gfloat        area,
                            gfloat        speed);

/**
 * lrg_air_flow_set_jet:
 * @self: an #LrgAirFlow
 * @jet: the id of a jet
 * @point: (array fixed-size=3): the middle of where it begins
 * @direction: (array fixed-size=3): where it blows
 * @speed: m/s it begins with, 0 for none
 *
 * Moves a jet.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_flow_set_jet (LrgAirFlow   *self,
                           guint         jet,
                           const gfloat *point,
                           const gfloat *direction,
                           gfloat        speed);

/**
 * lrg_air_flow_remove_jet:
 * @self: an #LrgAirFlow
 * @jet: the id of a jet
 *
 * Takes it away.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_flow_remove_jet (LrgAirFlow *self,
                              guint       jet);

/**
 * lrg_air_flow_get_pressure_drop:
 * @self: an #LrgAirFlow
 * @point: (array fixed-size=3): the middle of a wall, a door or a pane
 * @normal: (array fixed-size=3): the way through it, of length 1
 * @half_depth: metres from its middle to its surfaces
 * @out_drop: (out): Pa behind it less those before it, where @normal goes:
 *   what pushes it along @normal
 *
 * The pressure on something flat that parts two rooms, or a room and the
 * outside, there with the wind on the facade.
 *
 * Returns: %FALSE when it parts nothing: the same air is on both sides
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_flow_get_pressure_drop (LrgAirFlow   *self,
                                         const gfloat *point,
                                         const gfloat *normal,
                                         gfloat        half_depth,
                                         gdouble      *out_drop);

/**
 * lrg_air_flow_puff:
 * @self: an #LrgAirFlow
 * @point: (array fixed-size=3): the middle
 * @radius: metres to where it is strongest
 * @speed: m/s there
 * @duration: seconds until it is gone
 *
 * Air that is pushed away from a point for a moment: the wind behind a blast.
 * Each state has the mean over its step, so the push is the same at every frame
 * rate.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_flow_puff (LrgAirFlow   *self,
                        const gfloat *point,
                        gfloat        radius,
                        gfloat        speed,
                        gfloat        duration);

/**
 * lrg_air_flow_set_mover:
 * @self: an #LrgAirFlow
 * @id: a number of the caller's choice for the thing
 * @center: (array fixed-size=3): its middle
 * @radius: metres, that of a ball of its size
 * @velocity: (array fixed-size=3): m/s
 *
 * Something that moves pushes the air out of its way: a car, a door, a person
 * who runs.  It counts for the next state only, so call it every step.
 * #LrgAirForces does it for the bodies it looks after.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_flow_set_mover (LrgAirFlow   *self,
                             guint         id,
                             const gfloat *center,
                             gfloat        radius,
                             const gfloat *velocity);

G_END_DECLS
