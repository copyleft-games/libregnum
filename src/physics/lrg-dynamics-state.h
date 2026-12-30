/* lrg-dynamics-state.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDynamicsState: the bodies of a 3D physics world as state for rollback.
 *
 * docs/modules/physics/dynamics.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-dynamics.h"

G_BEGIN_DECLS

#define LRG_TYPE_DYNAMICS_STATE (lrg_dynamics_state_get_type ())

/**
 * LrgDynamicsState:
 *
 * All bodies of an #LrgDynamicsWorld that move, and what the solver remembers of their
 * contacts, as an #LrgSimStateful: register it with an #LrgSimulation after everything else
 * that has to do with that world.  Without it, what lies on or against something else goes on
 * almost the same after a rollback, and not to the bit.
 *
 * Which bodies there are is structure and not state: every machine has to make the same ones
 * in the same order, and a state with others is refused.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDynamicsState, lrg_dynamics_state, LRG, DYNAMICS_STATE, GObject)

/**
 * lrg_dynamics_state_new:
 * @world: the world, of a level that of lrg_world3d_get_physics()
 *
 * Returns: (transfer full): a new #LrgDynamicsState
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgDynamicsState * lrg_dynamics_state_new (LrgDynamicsWorld *world);

/**
 * lrg_dynamics_state_get_world:
 * @self: an #LrgDynamicsState
 *
 * Returns: (transfer none): its world
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgDynamicsWorld * lrg_dynamics_state_get_world (LrgDynamicsState *self);

G_END_DECLS
