/* lrg-groom-motion-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgGroomComponent takes from LrgGroomMotion.  Not installed.
 */

#pragma once

#include "lrg-groom-motion.h"
#include "lrg-groom-solve-private.h"

G_BEGIN_DECLS

/* m above the skin that a strand stays which moves: as much as the distance field errs.  The
 * vertex shader has the same number */
#define LRG_GROOM_MOTION_ABOVE (0.003f)

const GroomField3 * _lrg_groom_motion_get_field (LrgGroomMotion *self);
guint               _lrg_groom_motion_get_layer (LrgGroomMotion *self);
guint               _lrg_groom_motion_get_stamp (LrgGroomMotion *self);
/* counts how often its fields were made, for those who have a copy of them */
guint               _lrg_groom_motion_get_solid (LrgGroomMotion *self);
/* of its longest guide, m */
gfloat              _lrg_groom_motion_get_length (LrgGroomMotion *self);

/* registers the part "strands" */
G_GNUC_INTERNAL
void                _lrg_groom_motion_know      (void);

/* Where the nodes of the guides come to rest, 3 a node in the space of the skin; strand i of the
 * coat is guide i.  NULL before the first step. */
const gfloat * _lrg_groom_motion_get_rests (LrgGroomMotion *self,
                                            guint          *n_guides,
                                            guint          *n_nodes);

/* Whether steps are worked out on another thread; whoever asks for something waits. */
void _lrg_groom_motion_set_apart (LrgGroomMotion *self,
                                  gboolean        apart);
/* From afar half the parts of a step do, and one guide in @thin. */
void _lrg_groom_motion_set_far (LrgGroomMotion *self,
                                gboolean        is_far,
                                guint           thin);
/* Asked before each step for what is near the places in @spots (_lrg_groom_spots_add ()). */
typedef void (*GroomNearFunc) (LrgGroomMotion *motion,
                               GroomSpots     *spots,
                               gfloat          dt,
                               gpointer        data);
void _lrg_groom_motion_set_near (LrgGroomMotion *self,
                                 GroomNearFunc   func,
                                 gpointer        data);
/* Asked in every step while hair rests: whether something comes that is too fast to wait for the
 * next look.  @low and @high: where the hair is. */
typedef gboolean (*GroomWatchFunc) (LrgGroomMotion *motion,
                                    const gfloat   *low,
                                    const gfloat   *high,
                                    gpointer        data);
void _lrg_groom_motion_set_watch (LrgGroomMotion *self,
                                  GroomWatchFunc  func,
                                  gpointer        data);
/* where the nodes of the guides were grown, 3 a node, in the space of the skin */
const gfloat * _lrg_groom_motion_get_combed (LrgGroomMotion *self,
                                             guint          *n_guides,
                                             guint          *n_nodes);
const GroomSolve * _lrg_groom_motion_get_solve (LrgGroomMotion *self);
/* the same without waiting: only what _lrg_groom_solve_publish () has written, and what never
 * changes in a step */
const GroomSolve * _lrg_groom_motion_peek_solve (LrgGroomMotion *self);
/* what was near in the last step */
const GroomSpots * _lrg_groom_motion_get_spots (LrgGroomMotion *self);
/* m: as wide as the hairs are together that a guide stands for */
gdouble _lrg_groom_motion_get_room (LrgGroomMotion *self);
/* m between its guides at the skin */
gfloat _lrg_groom_motion_get_apart (LrgGroomMotion *self);
/* What the strands that follow need, 4 numbers a node, a row for each guide: how far its nodes
 * are from where they were combed, then how they are turned, then where they were combed, then
 * twice a ball each that is near (its middle and radius, 0: none). @touches: whether there is any. */
#define GROOM_CARRY_ROWS (5u)
const gfloat * _lrg_groom_motion_get_carry (LrgGroomMotion *self,
                                            gboolean       *touches);

/* Something worn on the head whose hair this is (_lrg_groom_worn_to_solid ()): hair stays out of
 * it, and what lies in it at rest is held.  After lrg_groom_motion_set_skin (). */
void _lrg_groom_motion_set_worn (LrgGroomMotion    *self,
                                 const LrgMeshData *solid);
/* Hair that lay under something and does not know yet that it is gone: @pressed is the same coat
 * as it was pressed, @amount how much of that is left, 1 .. 0. */
void _lrg_groom_motion_set_pressed (LrgGroomMotion *self,
                                    LrgGroomCoat   *pressed,
                                    gfloat          amount);
gboolean _lrg_groom_motion_is_worn (LrgGroomMotion *self);
/* how far each place is from that, the fourth number, on the grid of the field of the skin */
const GroomField3 * _lrg_groom_motion_get_worn (LrgGroomMotion *self);

G_END_DECLS
