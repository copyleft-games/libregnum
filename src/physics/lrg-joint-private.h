/* lrg-joint-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A joint that yields: it holds with no more than it can, and gives while it does.
 * For joints of the substance module, which know how much that is.
 */

#pragma once

#include "lrg-joint.h"

G_BEGIN_DECLS

/* The most a joint holds with, in the space of its frame: N along +x (pulled apart;
 * pressed together it holds whatever comes), N across x, N m about x, and N m about
 * the others.  HUGE_VALF: no end; as every joint begins. */
G_GNUC_INTERNAL void     _lrg_joint_set_most     (LrgJoint *self,
                                                  gfloat    pull,
                                                  gfloat    shear,
                                                  gfloat    twist,
                                                  gfloat    pry);
/* Whether it had to give since it was last asked. */
G_GNUC_INTERNAL gboolean _lrg_joint_take_yielded (LrgJoint *self);
/* m/s its two ends part with for each N s along @way, a unit vector of the world, by
 * the last step; 0: they do not move. */
G_GNUC_INTERNAL gfloat   _lrg_joint_get_yielding (LrgJoint     *self,
                                                  const gfloat *way);
/* Puts its frame on body A elsewhere, without beginning anew. */
G_GNUC_INTERNAL void     _lrg_joint_set_frame_a  (LrgJoint     *self,
                                                  const gfloat *position,
                                                  const gfloat *rotation);
/* A distance joint whose upper end changes from step to step, as a rope on a drum: what
 * hangs on it is given the speed of the rope, and not only put where that allows. */
G_GNUC_INTERNAL void     _lrg_joint_set_reeled   (LrgJoint *self,
                                                  gboolean  reeled);

/* What it pushed with in the last substep, with which the next one begins. A state for
 * rollback needs it: without it a machine goes on almost the same, and not the same. */
#define LRG_JOINT_N_PUSHES 19
G_GNUC_INTERNAL void     _lrg_joint_get_pushes   (LrgJoint     *self,
                                                  gfloat       *out);
G_GNUC_INTERNAL void     _lrg_joint_set_pushes   (LrgJoint     *self,
                                                  const gfloat *pushes);

G_END_DECLS
