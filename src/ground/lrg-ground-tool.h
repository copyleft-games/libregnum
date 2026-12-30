/* lrg-ground-tool.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Blades and buckets: an edge that goes through the ground.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-ground.h"

G_BEGIN_DECLS

typedef struct _LrgGroundEdge LrgGroundEdge;

/**
 * LrgGroundEdge:
 * @at: (array fixed-size=3): m, the middle of the cutting edge
 * @ahead: (array fixed-size=2): x and z of where its face looks, of length 1
 * @tilt: how much it rises for each metre to its right
 * @width: m
 * @height: m that its face goes up; what lies higher flows over it
 * @rake: radians between the ground ahead and the face: a blade that stands upright has
 *   half of pi, a share that soil slides up on has less
 *
 * The edge of a blade or a bucket.
 *
 * Since: 0.47
 */
struct _LrgGroundEdge
{
	gdouble at[3];
	gdouble ahead[2];
	gdouble tilt;
	gdouble width;
	gdouble height;
	gdouble rake;
};

typedef struct _LrgGroundHold LrgGroundHold;

/**
 * LrgGroundHold:
 * @back: N that it takes to push the edge on
 * @up: N by which the soil lifts the edge while it is pushed; less than 0: it is drawn in
 * @down: N that it takes to press the edge deeper
 * @depth: m of soil that stand at the edge, on average
 *
 * How soil holds an edge.
 *
 * Since: 0.47
 */
struct _LrgGroundHold
{
	gdouble back;
	gdouble up;
	gdouble down;
	gdouble depth;
};

typedef struct _LrgGroundCut LrgGroundCut;

/**
 * LrgGroundCut:
 * @masses: (array fixed-size=16): kg of each soil that the tool has now, for a bucket
 * @taken: kg, all of those together
 * @pushed: kg that lie further ahead now
 * @over: kg that went over the face
 *
 * What an edge did on its way.
 *
 * Since: 0.47
 */
struct _LrgGroundCut
{
	gdouble masses[LRG_GROUND_SOILS];
	gdouble taken;
	gdouble pushed;
	gdouble over;
};

/**
 * lrg_ground_feel_edge:
 * @self: an #LrgGround
 * @edge: an edge
 * @out: (out caller-allocates): what holds it
 *
 * Works out what it takes to push an edge, without changing anything. In front of it a
 * wedge of soil has to break off and slide up a plane; of all planes the one counts that
 * takes the least. That is the earthmoving equation of Reece with the wedge of McKyes, but
 * with the soil that really stands there, so what a blade has heaped up weighs too.
 *
 * An edge below the firm floor is held by a force without end.
 *
 * Returns: whether the edge is in soil
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_feel_edge (LrgGround           *self,
                               const LrgGroundEdge *edge,
                               LrgGroundHold       *out);

/**
 * lrg_ground_move_edge:
 * @self: an #LrgGround
 * @was: where the edge was
 * @now: where it is now
 * @room: kg that go into the tool; 0 for a blade
 * @out: (out caller-allocates) (optional): what it did
 *
 * Takes an edge through the ground. Soil above it goes into the tool while there is @room,
 * then ahead of it, and what stands higher than its face goes behind it. An edge that goes
 * back takes nothing along.
 *
 * Returns: kg that were moved
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_move_edge (LrgGround           *self,
                              const LrgGroundEdge *was,
                              const LrgGroundEdge *now,
                              gdouble              room,
                              LrgGroundCut        *out);

G_END_DECLS
