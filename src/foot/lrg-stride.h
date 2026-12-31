/* lrg-stride.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two feet that carry somebody: where they are put, with how much force, whether they hold,
 * and what becomes of the walk when they do not.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ground/lrg-ground.h"
#include "lrg-footwear.h"

G_BEGIN_DECLS

typedef struct _LrgStrideGround LrgStrideGround;

/**
 * LrgStrideGround:
 * @height: m
 * @normal: (array fixed-size=3): where it looks, 1 long
 * @friction: of plain rubber on it, dry
 * @friction_wet: the same with a film of water between them
 * @water: m of water that stand on it
 * @ice: whether it is ice
 * @soft: whether feet go into it; then @soil says how
 * @soil: what it is made of when it is @soft
 * @thickness: m of that soil; 0 when it has no end
 * @under_soft: whether what lies under it is @under; else that is firm
 * @under: the soil under it
 *
 * The ground at one place, as feet have it.
 *
 * Since: 0.51
 */
struct _LrgStrideGround
{
	gdouble       height;
	gdouble       normal[3];
	gdouble       friction;
	gdouble       friction_wet;
	gdouble       water;
	gboolean      ice;
	gboolean      soft;
	LrgGroundSoil soil;
	gdouble       thickness;
	gboolean      under_soft;
	LrgGroundSoil under;
};

/**
 * LrgStrideGroundFunc:
 * @x: m
 * @y: m, how high the body stands: ground far over it is a ceiling
 * @z: m
 * @ground: (inout): what is there; flat, dry and at @y before
 * @user_data: what was given with it
 *
 * Tells feet what they step on.
 *
 * Returns: %FALSE when there is nothing to stand on
 *
 * Since: 0.51
 */
typedef gboolean (*LrgStrideGroundFunc) (gdouble          x,
                                         gdouble          y,
                                         gdouble          z,
                                         LrgStrideGround *ground,
                                         gpointer         user_data);

typedef struct _LrgStrideFoot LrgStrideFoot;

/**
 * LrgStrideFoot:
 * @down: whether it is on the ground
 * @at: (array fixed-size=3): m, the middle of the sole in the world, as if the ground did
 *   not give
 * @normal: (array fixed-size=3): of the ground under it, 1 long
 * @turn: radians about the upright, 0 looks along +X
 * @roll: radians: over 0 the heel is lifted and it stands on the ball, below 0 on the heel
 * @part: 0 to 1, how much of its time on the ground, or in the air, is over
 * @load: N across the ground
 * @push: N along the ground: ahead, and to the right
 * @holds: N that it can push along before it slips
 * @sunk: m that it is in the ground
 * @slid: m that it has slipped since it was put down
 *
 * What one foot does.
 *
 * Since: 0.51
 */
struct _LrgStrideFoot
{
	gboolean down;
	gdouble  at[3];
	gdouble  normal[3];
	gdouble  turn;
	gdouble  roll;
	gdouble  part;
	gdouble  load;
	gdouble  push[2];
	gdouble  holds;
	gdouble  sunk;
	gdouble  slid;
};

typedef struct _LrgStrideReading LrgStrideReading;

/**
 * LrgStrideReading:
 * @speed: m/s that the body goes
 * @runs: whether there are times without a foot on the ground
 * @stride: m from one step of a foot to the next of the same
 * @phase: 0 to 1 of the stride; 0 is when the left foot is put down
 * @duty: 0 to 1 of the stride that each foot is on the ground
 * @gives: 0 to 1, how much of the speed that was wanted the ground gives back: less when
 *   feet slip or sink
 * @drop: m that the hips have to go down so that both feet reach the ground
 * @slips: how often a foot has slipped so far that one feels it
 * @falls: whether it slipped too far and too fast to be caught
 *
 * How the walk goes.
 *
 * Since: 0.51
 */
struct _LrgStrideReading
{
	gdouble  speed;
	gboolean runs;
	gdouble  stride;
	gdouble  phase;
	gdouble  duty;
	gdouble  gives;
	gdouble  drop;
	guint    slips;
	gboolean falls;
};

#define LRG_TYPE_STRIDE (lrg_stride_get_type ())

/**
 * LrgStride:
 *
 * Two legs under a body that something else moves.  It decides where and when feet are put
 * down, and works out what goes through them.  Part of the simulation: same inputs, same
 * steps.
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgStride, lrg_stride, LRG, STRIDE, GObject)

/**
 * lrg_stride_new:
 * @leg: m from the ground to the hip; between 0.2 and 3
 * @mass: kg with all that is carried
 *
 * Returns: (transfer full): somebody who stands at 0 in bare feet
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgStride * lrg_stride_new (gdouble leg,
                            gdouble mass);

/**
 * lrg_stride_set_footwear:
 * @self: an #LrgStride
 * @footwear: (nullable): what is on both feet, %NULL for nothing
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_stride_set_footwear (LrgStride   *self,
                              LrgFootwear *footwear);

/**
 * lrg_stride_get_footwear:
 * @self: an #LrgStride
 *
 * Returns: (transfer none): what is on the feet; a bare foot is footwear too
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgFootwear * lrg_stride_get_footwear (LrgStride *self);

/**
 * lrg_stride_set_mass:
 * @self: an #LrgStride
 * @mass: kg with all that is carried
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_stride_set_mass (LrgStride *self,
                          gdouble    mass);

/**
 * lrg_stride_set_care:
 * @self: an #LrgStride
 * @care: 0 for a usual walk, 1 for one that puts each foot down as softly as can be
 *
 * Who takes care makes short steps, puts the foot down flat and shifts the weight slowly.
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_stride_set_care (LrgStride *self,
                          gdouble    care);

/**
 * lrg_stride_set_crouch:
 * @self: an #LrgStride
 * @crouch: 0 upright, 1 as low as one can go on two feet
 *
 * Who crouches makes shorter steps, and #LrgStrideReading.drop has how far the hips are down.
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_stride_set_crouch (LrgStride *self,
                            gdouble    crouch);

/**
 * lrg_stride_set_ground:
 * @self: an #LrgStride
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): what is where;
 *   %NULL for a flat, dry floor under the body
 * @user_data: for @func
 * @destroy: (nullable): frees @user_data
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_stride_set_ground (LrgStride           *self,
                            LrgStrideGroundFunc  func,
                            gpointer             user_data,
                            GDestroyNotify       destroy);

/**
 * lrg_stride_place:
 * @self: an #LrgStride
 * @x: m
 * @y: m
 * @z: m
 * @turn: radians about the upright, 0 looks along +X
 *
 * Puts somebody there, with both feet on the ground.
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_stride_place (LrgStride *self,
                       gdouble    x,
                       gdouble    y,
                       gdouble    z,
                       gdouble    turn);

/**
 * lrg_stride_step:
 * @self: an #LrgStride
 * @x: m, where the body is now: the point between its feet
 * @y: m
 * @z: m
 * @turn: radians about the upright
 * @seconds: since the last step
 *
 * The body has gone there; the feet follow.  One that is suddenly far away was put there.
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_stride_step (LrgStride *self,
                      gdouble    x,
                      gdouble    y,
                      gdouble    z,
                      gdouble    turn,
                      gdouble    seconds);

/**
 * lrg_stride_read:
 * @self: an #LrgStride
 * @out: (out caller-allocates): how it goes
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_stride_read (LrgStride        *self,
                      LrgStrideReading *out);

/**
 * lrg_stride_get_foot:
 * @self: an #LrgStride
 * @side: 0 left, 1 right
 * @out: (out caller-allocates): what it does
 *
 * Returns: %FALSE when there is no such foot
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stride_get_foot (LrgStride     *self,
                              guint          side,
                              LrgStrideFoot *out);

/**
 * lrg_stride_get_sole:
 * @self: an #LrgStride
 * @side: 0 left, 1 right
 * @out: (out caller-allocates): what has happened to that sole
 *
 * Returns: %FALSE when there is no such foot
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_stride_get_sole (LrgStride    *self,
                              guint         side,
                              LrgSoleState *out);

/**
 * lrg_stride_set_sole:
 * @self: an #LrgStride
 * @side: 0 left, 1 right
 * @state: (nullable): what has happened to it; %NULL for a new and clean one
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_stride_set_sole (LrgStride          *self,
                          guint               side,
                          const LrgSoleState *state);

/**
 * lrg_stride_get_length:
 * @leg: m from the ground to the hip
 * @speed: m/s
 *
 * Alexander (1976) found one law for the strides of all that go on legs: 2.3 legs, times
 * v² / (g leg) to the power of 0.3.
 *
 * Returns: m from one step of a foot to the next of the same
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_stride_get_length (gdouble leg,
                               gdouble speed);

/**
 * lrg_stride_get_force:
 * @duty: 0 to 1 of the stride that a foot is on the ground
 * @part: 0 to 1 of that time
 * @care: 0 to 1, see lrg_stride_set_care()
 *
 * Alexander and Jayes (1978): two waves, that of a walk with a saddle in the middle, that
 * of a run without.  Over a stride both feet together bear the weight.
 *
 * Returns: the force on one foot by the weight of the body
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_stride_get_force (gdouble duty,
                              gdouble part,
                              gdouble care);

G_END_DECLS
