/* lrg-fastened.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFastened: a joint that is there: so many nails, a line of weld or a patch of
 * glue, each part of it with its own load, slip and age.  What gives way hands its
 * load on to those that are left.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../destruction/lrg-stress-solver.h"
#include "../replay/lrg-state-buffer.h"
#include "lrg-fastening.h"
#include "lrg-sounding-plate.h"

G_BEGIN_DECLS

#define LRG_TYPE_FASTENED (lrg_fastened_get_type ())

/**
 * LrgFastened:
 *
 * Its own space has x and y in the face between the two parts and z from the
 * near one, under the heads, to the far one.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFastened, lrg_fastened, LRG, FASTENED, GObject)

/**
 * LRG_FASTENED_MAX:
 *
 * The most nails or patches of one joint.
 *
 * Since: 0.37
 */
#define LRG_FASTENED_MAX (256)

/**
 * lrg_fastened_new:
 * @fastening: the kind of joint
 * @near: what lies under its heads
 * @near_thickness: m
 * @far: what it goes into
 * @far_thickness: m
 *
 * Returns: (transfer full): one nail, or a patch of 0.1 x 0.1 m
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgFastened * lrg_fastened_new (LrgFastening   *fastening,
                                const LrgStuff *near,
                                gdouble         near_thickness,
                                const LrgStuff *far,
                                gdouble         far_thickness);

/**
 * lrg_fastened_set_layout:
 * @self: an #LrgFastened
 * @columns: how many along x
 * @rows: how many along y
 * @width: m of the face along x
 * @height: m along y
 *
 * Says where nails go, evenly over the face; glue and welds are cut into as many
 * patches, so that they can tear bit by bit.  A weld or seam runs along x, one at
 * each of its rows.  All is whole again after it.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastened_set_layout (LrgFastened *self,
                              guint        columns,
                              guint        rows,
                              gdouble      width,
                              gdouble      height);

/**
 * lrg_fastened_set_grain:
 * @self: an #LrgFastened
 * @near: between the grain of the near part and x, in radians
 * @far: the same of the far part
 * @axis: between z and the grain of the far part: half pi through the side of a
 *   board, 0 into its end
 *
 * Says how the grain runs.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastened_set_grain (LrgFastened *self,
                             gdouble      near,
                             gdouble      far,
                             gdouble      axis);

/**
 * lrg_fastened_set_state:
 * @self: an #LrgFastened
 * @temperature: kelvin
 * @wetness: kg/kg of the two parts
 * @near_loss: m gone from the near part
 * @far_loss: m gone from the far one
 * @own_loss: m gone from nail, weld or thread all round
 *
 * What rust, rot, heat and water have made of it.  What is no number changes
 * nothing.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastened_set_state (LrgFastened *self,
                             gdouble      temperature,
                             gdouble      wetness,
                             gdouble      near_loss,
                             gdouble      far_loss,
                             gdouble      own_loss);

/**
 * lrg_fastened_load:
 * @self: an #LrgFastened
 * @force: (array fixed-size=3): N on the far part, in the space of the joint;
 *   along z it is pulled off
 * @torque: (array fixed-size=3): N m on the far part, about the middle
 * @seconds: how long it acts
 *
 * Loads it.  Each nail bears by where it is and how stiff it still is; those that
 * are overloaded yield, and hand on what they cannot bear; those that slip too
 * far, or are loaded for too long, let go.
 *
 * Returns: how many let go
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_fastened_load (LrgFastened   *self,
                         const gdouble *force,
                         const gdouble *torque,
                         gdouble        seconds);

/**
 * lrg_fastened_set_rot:
 * @self: an #LrgFastened
 * @near: share of its strength the near part has lost
 * @far: the same of the far one
 *
 * Says how rotten the two are.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastened_set_rot (LrgFastened *self,
                           gdouble      near,
                           gdouble      far);

/**
 * lrg_fastened_get_limits:
 * @self: an #LrgFastened
 * @force: (array fixed-size=3) (nullable): the way it is loaded
 * @out_pull: (out) (optional): N, pulled off along z
 * @out_shear: (out) (optional): N, slid along the face
 * @out_twist: (out) (optional): N m about z
 * @out_pry: (out) (optional): N m about an edge of the face
 *
 * What it holds with, for a moment, when all that is left of it yields together.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastened_get_limits (LrgFastened   *self,
                              const gdouble *force,
                              gdouble       *out_pull,
                              gdouble       *out_shear,
                              gdouble       *out_twist,
                              gdouble       *out_pry);

/**
 * lrg_fastened_slide:
 * @self: an #LrgFastened
 * @move: (array fixed-size=3): m the far part has gone
 * @turn: (array fixed-size=3): radians it has turned about the middle, small
 * @out_held: (out) (optional): the share of the way on which anything of it held
 *
 * Moves it, while it yields: the counterpart of lrg_fastened_load() for whoever knows
 * the way and not the force.  What has given as far as it can lets go.
 *
 * Returns: how many let go
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_fastened_slide (LrgFastened   *self,
                          const gdouble *move,
                          const gdouble *turn,
                          gdouble       *out_held);

/**
 * lrg_fastened_get_work:
 * @self: an #LrgFastened
 *
 * Returns: J that bending its nails and tearing at the wood have taken so far
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_fastened_get_work (LrgFastened *self);

/**
 * lrg_fastened_get_play:
 * @self: an #LrgFastened
 *
 * Returns: m the two may go to and fro before it bears
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_fastened_get_play (LrgFastened *self);

/**
 * lrg_fastened_load_bond:
 * @self: an #LrgFastened
 * @solver: a structure that lrg_stress_solver_solve() was called for
 * @bond: the bond this joint is
 * @seconds: how long it acts
 *
 * lrg_fastened_load() with what a bond of a structure carries; its normal is z.
 * The bond breaks when nothing of the joint is left.  Solve again and load all
 * joints again until nothing lets go: the load goes on to the others.
 *
 * Returns: how many let go
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_fastened_load_bond (LrgFastened     *self,
                              LrgStressSolver *solver,
                              guint            bond,
                              gdouble          seconds);

/**
 * lrg_fastened_get_count:
 * @self: an #LrgFastened
 *
 * Returns: how many nails or patches it was made with
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_fastened_get_count (LrgFastened *self);

/**
 * lrg_fastened_get_left:
 * @self: an #LrgFastened
 *
 * Returns: how many still hold
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
guint lrg_fastened_get_left (LrgFastened *self);

/**
 * lrg_fastened_get_part:
 * @self: an #LrgFastened
 * @index: which one
 * @out_position: (out caller-allocates) (array fixed-size=2) (optional): x and y
 * @out_load: (out) (optional): the share of its strength that is used
 * @out_slip: (out) (optional): m it has given
 *
 * Returns: whether it still holds
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_fastened_get_part (LrgFastened *self,
                                guint        index,
                                gdouble     *out_position,
                                gdouble     *out_load,
                                gdouble     *out_slip);

/**
 * lrg_fastened_get_load:
 * @self: an #LrgFastened
 *
 * Returns: the share of its strength the worst of them uses
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_fastened_get_load (LrgFastened *self);

/**
 * lrg_fastened_get_slip:
 * @self: an #LrgFastened
 *
 * Returns: m the joint has given for good, the mean of those that hold
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_fastened_get_slip (LrgFastened *self);

/**
 * lrg_fastened_get_looseness:
 * @self: an #LrgFastened
 *
 * Returns: how much of its grip is gone, 0 to 1
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_fastened_get_looseness (LrgFastened *self);

/**
 * lrg_fastened_get_strength:
 * @self: an #LrgFastened
 * @pulled: whether it is pulled off, not sheared along x
 *
 * Returns: N the whole joint would bear in its middle for some minutes
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_fastened_get_strength (LrgFastened *self,
                                   gboolean     pulled);

/**
 * lrg_fastened_get_way:
 * @self: an #LrgFastened
 *
 * Returns: (transfer none): how it gives way under its present load, such as
 *   "pulls out"
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_fastened_get_way (LrgFastened *self);

/**
 * lrg_fastened_make_sound:
 * @self: an #LrgFastened
 * @plate: (nullable): what it is fastened to; %NULL: a board
 * @position: (array fixed-size=3): where, in m of the level
 * @time: when, in s
 *
 * What was heard of it since it was last asked: creaking while it slips, a crack
 * when something lets go.
 *
 * Returns: (transfer full) (nullable): the sound, %NULL when it was quiet
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgAirPulse * lrg_fastened_make_sound (LrgFastened            *self,
                                       const LrgSoundingPlate *plate,
                                       const gfloat           *position,
                                       gdouble                 time);

/**
 * lrg_fastened_repair:
 * @self: an #LrgFastened
 *
 * Makes all of it whole and tight.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastened_repair (LrgFastened *self);

/**
 * lrg_fastened_save_state:
 * @self: an #LrgFastened
 * @buffer: a buffer
 *
 * Writes what it has been through.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastened_save_state (LrgFastened    *self,
                              LrgStateBuffer *buffer);

/**
 * lrg_fastened_load_state:
 * @self: an #LrgFastened with the same layout
 * @buffer: a buffer
 * @error: return location for an error
 *
 * Reads what lrg_fastened_save_state() has written.
 *
 * Returns: %FALSE when it does not fit; nothing is changed then
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_fastened_load_state (LrgFastened     *self,
                                  LrgStateBuffer  *buffer,
                                  GError         **error);

G_END_DECLS
