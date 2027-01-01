/* lrg-blowout-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../ecs/lrg-component.h"
#include "lrg-blowout.h"

G_BEGIN_DECLS

#define LRG_TYPE_BLOWOUT_COMPONENT (lrg_blowout_component_get_type ())

/**
 * LrgBlowoutComponent:
 *
 * `blowout3d` in levels: a pipe that oil and gas come out of, upwards along Y of its entity.  The
 * air tears the oil into mist and drops; mist drifts away, drops rain down and run off in the
 * `liquid3d` they fall into.  Lit, it is a flame as high as a house, which a blast can blow out
 * (#LrgSnuffFire) unless the steel round its mouth is still hot enough to light it again.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgBlowoutComponent, lrg_blowout_component, LRG, BLOWOUT_COMPONENT, LrgComponent)

/**
 * lrg_blowout_component_new:
 * @barrels: a day
 *
 * Returns: (transfer full): a new component, which flows and does not burn
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
LrgBlowoutComponent * lrg_blowout_component_new (gdouble barrels);

/**
 * lrg_blowout_component_light:
 * @self: an #LrgBlowoutComponent
 *
 * Returns: %FALSE when nothing comes out of it, or it burns
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_blowout_component_light (LrgBlowoutComponent *self);

/**
 * lrg_blowout_component_put_out:
 * @self: an #LrgBlowoutComponent
 *
 * The flames are gone; it flows on, and may light again by its own hot steel.
 *
 * Returns: %FALSE when it did not burn
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_blowout_component_put_out (LrgBlowoutComponent *self);

/**
 * lrg_blowout_component_cool:
 * @self: an #LrgBlowoutComponent
 * @water: kg/s that are sprayed at its mouth from now on
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_blowout_component_cool (LrgBlowoutComponent *self,
                                 gdouble              water);

/**
 * lrg_blowout_component_get_spec:
 * @self: an #LrgBlowoutComponent
 * @out: (out caller-allocates): the well
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_blowout_component_get_spec (LrgBlowoutComponent *self,
                                     LrgBlowoutSpec      *out);

/**
 * lrg_blowout_component_get_state:
 * @self: an #LrgBlowoutComponent
 * @out: (out caller-allocates): how far it is
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_blowout_component_get_state (LrgBlowoutComponent *self,
                                      LrgBlowoutState     *out);

/**
 * lrg_blowout_component_set_state:
 * @self: an #LrgBlowoutComponent
 * @state: how far it is
 *
 * For a well that has burnt for hours already when the game begins.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_blowout_component_set_state (LrgBlowoutComponent   *self,
                                      const LrgBlowoutState *state);

G_END_DECLS
