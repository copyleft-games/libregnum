/* lrg-soft-fluff.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftFluff: feathers and wadding that fly and lie about, to the gram.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-version.h"
#include "../physics/lrg-dynamics.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-soft-world.h"

G_BEGIN_DECLS

#define LRG_TYPE_SOFT_FLUFF (lrg_soft_fluff_get_type ())

/**
 * LrgSoftFluff:
 *
 * What came out of a pillow.  Pieces go with the wind, sink, lie on what they meet and are
 * blown up again.  Each stands for so many grams, and their sum is what was put in: gather it
 * up, and it can go back.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSoftFluff, lrg_soft_fluff, LRG, SOFT_FLUFF, GObject)

/**
 * lrg_soft_fluff_new:
 * @piece: kg that each piece stands for; when there are more than 4000 of them, old ones that
 *   lie near each other become one
 * @fall: m/s with which it sinks in still air: some 0.3 for down, 0.7 for a feather, 1.5 for a
 *   flock of cotton (guesses)
 *
 * Returns: (transfer full): none yet
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgSoftFluff * lrg_soft_fluff_new (gdouble piece,
                                   gdouble fall);

/**
 * lrg_soft_fluff_add:
 * @self: an #LrgSoftFluff
 * @mass: kg
 * @place: (array fixed-size=3): where it comes from, m
 * @velocity: (array fixed-size=3) (nullable): m/s it is thrown with
 * @spread: m about @place
 *
 * What is less than a piece waits for more.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_fluff_add (LrgSoftFluff *self,
                         gdouble       mass,
                         const gfloat *place,
                         const gfloat *velocity,
                         gdouble       spread);

/**
 * lrg_soft_fluff_step:
 * @self: an #LrgSoftFluff
 * @dt: s
 * @air: (nullable) (scope call) (closure user_data): the wind; %NULL: still air
 * @user_data: for @air
 * @physics: (nullable): what it lies down on
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_fluff_step (LrgSoftFluff     *self,
                          gdouble           dt,
                          LrgSoftAirFunc    air,
                          gpointer          user_data,
                          LrgDynamicsWorld *physics);

/**
 * lrg_soft_fluff_get_mass:
 * @self: an #LrgSoftFluff
 * @out_flying: (out) (optional): kg of it that are in the air
 *
 * Returns: kg in all
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_fluff_get_mass (LrgSoftFluff *self,
                                 gdouble      *out_flying);

/**
 * lrg_soft_fluff_gather:
 * @self: an #LrgSoftFluff
 * @place: (array fixed-size=3): m
 * @reach: m about it
 *
 * Returns: kg that were there and are taken away
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_soft_fluff_gather (LrgSoftFluff *self,
                               const gfloat *place,
                               gdouble       reach);

/**
 * lrg_soft_fluff_get_points:
 * @self: an #LrgSoftFluff
 * @out_n_floats: (out) (optional): three for each piece
 *
 * Returns: (transfer none) (array length=out_n_floats) (nullable): where they are, m
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
const gfloat * lrg_soft_fluff_get_points (LrgSoftFluff *self,
                                          guint        *out_n_floats);

/**
 * lrg_soft_fluff_get_turn:
 * @self: an #LrgSoftFluff
 * @index: a piece
 * @out_turn: (out caller-allocates) (array fixed-size=4): quaternion, x y z w: how it is turned
 *
 * Returns: %FALSE when there is no such piece
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_fluff_get_turn (LrgSoftFluff *self,
                                  guint         index,
                                  gfloat       *out_turn);

/**
 * lrg_soft_fluff_save_state:
 * @self: an #LrgSoftFluff
 * @buffer: where to
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_fluff_save_state (LrgSoftFluff   *self,
                                LrgStateBuffer *buffer);

/**
 * lrg_soft_fluff_load_state:
 * @self: an #LrgSoftFluff
 * @buffer: where from
 * @error: return location for an error
 *
 * Returns: %FALSE when that is none; nothing is changed then
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_soft_fluff_load_state (LrgSoftFluff    *self,
                                    LrgStateBuffer  *buffer,
                                    GError         **error);

G_END_DECLS
