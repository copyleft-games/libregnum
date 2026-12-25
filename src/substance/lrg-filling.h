/* lrg-filling.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFilling: half a tank of water, a load of gravel: something in a body that
 * moves by its balance point.  LrgWeightLink: a body that weighs what its LrgWeight
 * says, whatever happens to that.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-contact-solver.h"
#include "../physics/lrg-dynamics.h"
#include "lrg-weight.h"

G_BEGIN_DECLS

#define LRG_TYPE_FILLING (lrg_filling_get_type ())

/**
 * LrgFilling:
 *
 * The filling of a part as a constraint between it and its body.  Its balance point
 * runs where that of a level surface would be for each way down can be, which is
 * exact at rest however far the body is tilted.  A liquid swings there with the
 * frequency of its first standing wave, pi g / L tanh (pi h / L), and pushes its
 * body with the force that takes.  Loose stuff holds until it is steeper than its
 * angle of rest.  It is not in the mass the world has of the body.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFilling, lrg_filling, LRG, FILLING, LrgPhysicsConstraint)

/**
 * lrg_filling_get_center:
 * @self: an #LrgFilling
 * @out: (out caller-allocates) (array fixed-size=3): its balance point in the
 *   coordinates of the thing, m
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_filling_get_center (LrgFilling *self,
                             gfloat     *out);

/**
 * lrg_filling_get_velocity:
 * @self: an #LrgFilling
 * @out: (out caller-allocates) (array fixed-size=3): how fast that moves in the
 *   world, m/s
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_filling_get_velocity (LrgFilling *self,
                               gfloat     *out);

/**
 * lrg_filling_get_mass:
 * @self: an #LrgFilling
 *
 * Returns: kg
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_filling_get_mass (LrgFilling *self);

/**
 * lrg_filling_get_frequency:
 * @self: an #LrgFilling
 * @gravity: m/s2
 *
 * Returns: how often a liquid swings to and fro on its slower way, Hz; 0 for loose
 *   stuff
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_filling_get_frequency (LrgFilling *self,
                                   gdouble     gravity);

#define LRG_TYPE_WEIGHT_LINK (lrg_weight_link_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWeightLink, lrg_weight_link, LRG, WEIGHT_LINK, GObject)

/**
 * lrg_weight_link_new:
 * @weight: what the thing is made of, in the coordinates of the shape of its body
 * @world: a world
 * @body: a dynamic body in it
 *
 * Gives a body the mass, balance point and inertia of @weight.  Fillings that move
 * become #LrgFilling constraints of the world.
 *
 * Returns: (transfer full): the link; when it goes the body keeps what it weighs
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgWeightLink * lrg_weight_link_new (LrgWeight        *weight,
                                     LrgDynamicsWorld *world,
                                     guint             body);

/**
 * lrg_weight_link_update:
 * @self: an #LrgWeightLink
 * @how: what happened to the weight since the last time
 * @velocity: (array fixed-size=3) (nullable): of what joined, in the world
 *
 * To be called between two steps.  When nothing has changed it is a comparison of
 * two numbers.  Changes of less than a thousandth wait until there are more.
 *
 * Returns: whether the body weighs something else now
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weight_link_update (LrgWeightLink         *self,
                                 LrgDynamicsMassChange  how,
                                 const gfloat          *velocity);

/**
 * lrg_weight_link_get_n_fillings:
 * @self: an #LrgWeightLink
 *
 * Returns: how many fillings move in it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_weight_link_get_n_fillings (LrgWeightLink *self);

/**
 * lrg_weight_link_get_filling:
 * @self: an #LrgWeightLink
 * @index: 0 for the first
 *
 * Returns: (transfer none) (nullable): a filling that moves
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFilling * lrg_weight_link_get_filling (LrgWeightLink *self,
                                          guint          index);

/**
 * lrg_weight_link_get_mass:
 * @self: an #LrgWeightLink
 *
 * lrg_dynamics_world_get_mass() leaves out what moves inside; this does not.
 *
 * Returns: kg, all of it, as the body has it now
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_weight_link_get_mass (LrgWeightLink *self);

G_END_DECLS
