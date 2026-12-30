/* lrg-ground-wheel.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A wheel on ground that gives: how deep it stands, what holds it, what it leaves behind.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "lrg-ground.h"

G_BEGIN_DECLS

/**
 * LrgGroundTireFunc:
 * @deflection: m that the ground presses the tire in by
 * @load: (out): N that it bears so
 * @length: (out): m that it lies on the ground by, on a hard floor
 * @width: (out): m, the same across
 * @user_data: what was given with it
 *
 * Says how a tire gives.  More deflection has to be more load.
 *
 * Since: 0.47
 */
typedef void (*LrgGroundTireFunc) (gdouble   deflection,
                                   gdouble  *load,
                                   gdouble  *length,
                                   gdouble  *width,
                                   gpointer  user_data);

typedef struct _LrgGroundWheel LrgGroundWheel;

/**
 * LrgGroundWheel:
 * @hub: (array fixed-size=3): m, the middle of the wheel
 * @ahead: (array fixed-size=2): x and z of where it points, of length 1
 * @radius: m without a load
 * @lug: m, how deep its tread is
 * @way: m that it has gone since the ground was pressed last, back is less than nothing
 *
 * A wheel over ground.
 *
 * Since: 0.47
 */
struct _LrgGroundWheel
{
	gdouble hub[3];
	gdouble ahead[2];
	gdouble radius;
	gdouble lug;
	gdouble way;
};

typedef struct _LrgGroundFooting LrgGroundFooting;

/**
 * LrgGroundFooting:
 * @deflection: m that the tire is pressed in by; 0 or less: it is in the air
 * @normal: (array fixed-size=3): away from the ground
 * @height: m, how high the ground is below the hub when it bears the wheel
 * @sunk: m that it gives below what lies there now
 * @load: N
 * @pressure: Pa on the ground
 * @length: m of the ground that it stands on, longer the deeper it is in
 * @front: m of that ahead of the hub
 * @width: m
 * @soil: what the tread holds on to; %G_MAXUINT: the firm floor
 * @shear: what it can hold at most, as part of the load
 * @give: m of slip until it holds 63 % of that; 0 on the firm floor
 *
 * How a wheel stands.
 *
 * Since: 0.47
 */
struct _LrgGroundFooting
{
	gdouble deflection;
	gdouble normal[3];
	gdouble height;
	gdouble sunk;
	gdouble load;
	gdouble pressure;
	gdouble length;
	gdouble front;
	gdouble width;
	guint   soil;
	gdouble shear;
	gdouble give;
};

typedef struct _LrgGroundTrack LrgGroundTrack;

/**
 * LrgGroundTrack:
 * @on: whether it was on the ground in the last step
 * @x: m, where it was
 * @z: m
 * @work: J that went into the ground and that it has not been slowed by yet
 * @drag: N that it is slowed by
 * @thrown: kg that it has thrown in the last step
 *
 * What a wheel remembers from one step to the next.  All zero is a wheel that begins.
 *
 * Since: 0.47
 */
struct _LrgGroundTrack
{
	gboolean on;
	gdouble  x;
	gdouble  z;
	gdouble  work;
	gdouble  drag;
	gdouble  thrown;
};

/**
 * lrg_ground_feel_wheel:
 * @self: an #LrgGround
 * @wheel: where it is
 * @tire: (scope call) (closure user_data): how it gives
 * @user_data: for @tire
 * @out: (out caller-allocates): how it stands
 *
 * Finds the place where tire and ground bear each other.  Changes nothing.
 *
 * Returns: whether it touches the ground
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_feel_wheel (LrgGround            *self,
                                const LrgGroundWheel *wheel,
                                LrgGroundTireFunc     tire,
                                gpointer              user_data,
                                LrgGroundFooting     *out);

/**
 * lrg_ground_roll_wheel:
 * @self: an #LrgGround
 * @wheel: where it is
 * @footing: (nullable): how it stands, from lrg_ground_feel_wheel(); %NULL: it is in the air
 * @slide_ahead: m/s that its tread slides over the ground, forward: less than nothing when
 *   it spins
 * @slide_aside: m/s, the same to x = -ahead z, z = ahead x
 * @seconds: how long
 * @track: (inout): what it remembers
 *
 * Presses the ground from where the wheel was to where it is, pushes aside what has to go,
 * and throws what it digs out against the way its tread slides.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_roll_wheel (LrgGround              *self,
                            const LrgGroundWheel   *wheel,
                            const LrgGroundFooting *footing,
                            gdouble                 slide_ahead,
                            gdouble                 slide_aside,
                            gdouble                 seconds,
                            LrgGroundTrack         *track);

G_END_DECLS
