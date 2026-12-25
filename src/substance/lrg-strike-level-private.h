/* lrg-strike-level-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the components that hear contacts share: who the two are, and what comes of it.
 * Both of them ask, each for itself, and get the same.
 */

#pragma once

#include "../world3d/lrg-world3d.h"
#include "lrg-failure-component.h"
#include "lrg-fastening-component.h"
#include "lrg-strike-level.h"

G_BEGIN_DECLS

typedef struct
{
	LrgStrike *strike;          /* NULL: too slow to count */
	guint      side;            /* which of the two asked */
	guint      bodies[2];
	gfloat     point[3];
	gfloat     way[3];          /* unit: the way the second goes against the first */
	gdouble    speed;
	gdouble    depth;           /* m the solver had them in each other */
} StrikeMeeting;

/* What @contact is for the body @asks, one of its two.  FALSE: "striking" is not on for
 * them or somebody does not say what it is of: go on as ever. */
G_GNUC_INTERNAL
gboolean _lrg_strike_meet (LrgWorld3D               *world,
                           LrgDynamicsWorld         *dynamics,
                           const LrgDynamicsContact *contact,
                           guint                     asks,
                           StrikeMeeting            *out);
G_GNUC_INTERNAL
void     _lrg_strike_meeting_clear (StrikeMeeting *self);
/* The solver stopped them as if both were rock.  Gives them the speed they really have
 * after it. */
G_GNUC_INTERNAL
void     _lrg_strike_meeting_push (const StrikeMeeting *self,
                                   LrgDynamicsWorld    *dynamics);
/* m/s of a point of a body */
G_GNUC_INTERNAL
void     _lrg_strike_get_speed_at (LrgDynamicsWorld *dynamics,
                                   guint             body,
                                   const gfloat     *point,
                                   gdouble          *out);
/* @second comes at @first along @way with @speed from now on, below 0: it goes away */
G_GNUC_INTERNAL
void     _lrg_strike_set_approach (LrgDynamicsWorld *dynamics,
                                   guint             first,
                                   guint             second,
                                   const gfloat     *point,
                                   const gfloat     *way,
                                   gdouble           speed);
/* A place on a flat face for a blow whose contact is told by one of its corners: a hair
 * towards the middle of the body, so that there is something under it, and @depth m
 * back, out of what the solver let them sink in. */
G_GNUC_INTERNAL
void     _lrg_strike_move_in (LrgDynamicsWorld *dynamics,
                              guint             body,
                              const gfloat     *way,
                              gdouble           depth,
                              gfloat           *point);
/* one side of it on what keeps its scars; FALSE: nothing is seen */
G_GNUC_INTERNAL
gboolean _lrg_strike_put (LrgFailureComponent *panel,
                          const LrgStrike     *strike,
                          guint                side,
                          const gfloat        *point,
                          const gfloat        *way,
                          guint64              seed);

/* ==== lrg-failure-component.c ==== */

/* who knows the numbers of its first layer */
G_GNUC_INTERNAL
gboolean _lrg_failure_component_get_ask (LrgFailureComponent *self,
                                         LrgSubstanceAskFunc *out_ask,
                                         gpointer            *out_substance);
/* its pieces fly on with this speed besides: what it had when it broke */
G_GNUC_INTERNAL
void     _lrg_failure_component_set_carried (LrgFailureComponent *self,
                                             const gfloat        *velocity);

/* ==== lrg-fastening-component.c ==== */

/* the joint itself, in the place of what `law` and `file-path` say */
G_GNUC_INTERNAL
void     _lrg_fastening_component_set_kind (LrgFasteningComponent *self,
                                            LrgFastening          *fastening);
/* what it has been through, as it is saved */
G_GNUC_INTERNAL
gchar *  _lrg_fastening_component_get_past (LrgFasteningComponent *self);
G_GNUC_INTERNAL
void     _lrg_fastening_component_set_past (LrgFasteningComponent *self,
                                            const gchar           *past);

/* ==== lrg-driven-component.c ==== */

/* where the middle of its head is, in the world */
G_GNUC_INTERNAL
void     _lrg_driven_component_get_head (LrgEntity3D *entity,
                                         gfloat      *out);
/* the nail as one of the two, struck at @point along @way with @velocity (of what comes) */
G_GNUC_INTERNAL
gboolean _lrg_driven_component_strike_as (LrgEntity3D      *entity,
                                          const LrgStriker *other,
                                          LrgEntity3D      *tool,
                                          const gfloat     *point,
                                          const gfloat     *way,
                                          gdouble           speed,
                                          gboolean          happens,
                                          LrgStrike       **out);

G_END_DECLS
