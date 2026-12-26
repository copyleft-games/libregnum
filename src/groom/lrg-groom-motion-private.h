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

G_BEGIN_DECLS

/* m above the skin that a strand stays which moves: as much as the distance field errs.  The
 * vertex shader has the same number */
#define LRG_GROOM_MOTION_ABOVE (0.003f)

/* The way out of the skin and how far it is, below 0 inside: 4 numbers a corner, x first. */
typedef struct
{
	gfloat  low[3];
	gfloat  cell;
	guint   n[3];
	gfloat *data;     /* NULL: there is none */
} GroomField3;

const GroomField3 * _lrg_groom_motion_get_field (LrgGroomMotion *self);
guint               _lrg_groom_motion_get_layer (LrgGroomMotion *self);
guint               _lrg_groom_motion_get_stamp (LrgGroomMotion *self);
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

/* From afar nobody sees a guide that goes into the skin for a moment: half the parts of a step. */
void _lrg_groom_motion_set_far (LrgGroomMotion *self,
                                gboolean        is_far);

/* How far @point, in the world, has to go to lie @above m over what the field does not know,
 * a shoulder that moved; FALSE: not at all. */
typedef gboolean (*LrgGroomGroundFunc) (const gfloat *point,
                                        gfloat        above,
                                        gfloat       *out_push,
                                        gpointer      data);

/* @seen: asked for each node after each step, for what is seen; the guides themselves lie on
 * colliders.  @bed: what guides come to rest on that is no collider, a pillow: they are put on
 * it, and stay where they are put.  Both nullable. */
void _lrg_groom_motion_set_ground (LrgGroomMotion     *self,
                                   LrgGroomGroundFunc  seen,
                                   LrgGroomGroundFunc  bed,
                                   gpointer            data);
/* where the nodes of the guides were grown, 3 a node, in the space of the skin */
const gfloat * _lrg_groom_motion_get_combed (LrgGroomMotion *self,
                                             guint          *n_guides,
                                             guint          *n_nodes);
/* A ball that comes and goes without settling the hair anew: @number is one that was given
 * before, or 0 for a new one.  @jumped: it is there at once and sweeps nothing along. */
guint _lrg_groom_motion_put_ball (LrgGroomMotion  *self,
                                  guint            number,
                                  LrgPhysicsShape *shape,
                                  const gfloat    *position,
                                  gboolean         jumped);
void  _lrg_groom_motion_take_ball (LrgGroomMotion *self,
                                   guint           number);

G_END_DECLS
