/* lrg-blowout.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgBlowoutSpec:
 * @pressure: Pa by which the ground pushes it out more than it takes to lift it, while nothing flows
 * @rate: m3/s of oil that come at @pressure
 * @gas: m3 of gas, at the pressure of the air, that come out of each m3 of oil
 * @bore: m, inner width of the pipe
 * @store: m3 of oil that push: the pressure falls as they come out; 0 for so many that it does not
 * @density: kg/m3 of the oil
 * @heat: J/kg that it gives when it burns
 * @lights: K at which it lights by itself
 * @metal: kg of steel at the mouth that the flames heat
 *
 * A well that flows as it will.
 *
 * Since: 0.55
 */
typedef struct
{
	gdouble pressure;
	gdouble rate;
	gdouble gas;
	gdouble bore;
	gdouble store;
	gdouble density;
	gdouble heat;
	gdouble lights;
	gdouble metal;
} LrgBlowoutSpec;

/**
 * LrgBlowoutState:
 * @out: m3 of oil that came out so far
 * @lit: whether it burns
 * @kelvin: of the steel at its mouth
 * @water: kg/s that cool it, set by whoever sprays
 * @dead: s since the flames were blown off, below 0 when they never were
 *
 * How far it is.
 *
 * Since: 0.55
 */
typedef struct
{
	gdouble  out;
	gboolean lit;
	gdouble  kelvin;
	gdouble  water;
	gdouble  dead;
} LrgBlowoutState;

/**
 * LrgBlowoutJet:
 * @oil: kg/s
 * @gas: kg/s
 * @speed: m/s at the mouth
 * @density: kg/m3 of oil and gas together there
 * @choked: whether it is as fast as sound is in such a mixture, and no faster
 * @push: N, of the jet
 * @height: m that the column stands high in still air, when it does not burn
 * @drop: m, of the drops that the air tears it into
 * @mist: how much of the oil is so fine that it burns in the air or drifts away, 0 to 1
 * @watts: W that it gives, or would give, when it burns
 * @flame: m that its flames are high
 * @lift: m over the mouth where they begin
 *
 * What comes out of it now.
 *
 * Since: 0.55
 */
typedef struct
{
	gdouble  oil;
	gdouble  gas;
	gdouble  speed;
	gdouble  density;
	gboolean choked;
	gdouble  push;
	gdouble  height;
	gdouble  drop;
	gdouble  mist;
	gdouble  watts;
	gdouble  flame;
	gdouble  lift;
} LrgBlowoutJet;

/**
 * lrg_blowout_spec_init:
 * @self: (out caller-allocates): the well
 *
 * One of 5000 barrels a day with a hundred times its volume of gas, out of a pipe of 18 cm.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_blowout_spec_init (LrgBlowoutSpec *self);

/**
 * lrg_blowout_state_init:
 * @self: (out caller-allocates): the state of one that has just begun
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_blowout_state_init (LrgBlowoutState *self);

/**
 * lrg_blowout_get_jet:
 * @spec: the well
 * @state: how far it is
 * @out: (out caller-allocates): what comes out
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_blowout_get_jet (const LrgBlowoutSpec  *spec,
                          const LrgBlowoutState *state,
                          LrgBlowoutJet         *out);

/**
 * lrg_blowout_step:
 * @state: how far it is
 * @spec: the well
 * @dt: s
 *
 * It flows on.  Flames heat the steel round its mouth; the jet, the air and water cool it.  While
 * that steel is hot enough it lights what still comes out, some moments after a blast blew the
 * flames off.
 *
 * Returns: whether it was lit by the steel in this step
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_blowout_step (LrgBlowoutState      *state,
                           const LrgBlowoutSpec *spec,
                           gdouble               dt);

G_END_DECLS
