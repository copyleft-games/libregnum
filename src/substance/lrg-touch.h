/* lrg-touch.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTouch: what follows when two materials touch: friction at rest and sliding,
 * how much of a blow comes back at which speed, what rolling costs, how deep one is
 * pressed into the other.  LrgTouches lets the bodies of a world do so.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../physics/lrg-dynamics.h"
#include "lrg-layers.h"
#include "lrg-weight-settings.h"

G_BEGIN_DECLS

typedef struct _LrgTouchSide LrgTouchSide;

/**
 * LrgTouchSide:
 * @friction: sliding on something hard, force along by force across
 * @friction_at_rest: until it begins to slide
 * @stiffness: Young's modulus, Pa
 * @poisson: Poisson's ratio
 * @hardness: the pressure at which it gives way for good, Pa
 * @density: kg/m3
 * @damping: loss factor
 * @bounce: the most it gives back of a gentle blow, %NAN when it is not known
 * @water: 0 dry, 1 a film of water on it
 * @ice: 0 none, 1 ice all over it
 * @quick: times as hard for a blow, which is over in a ten-thousandth of a second, as for
 *   the minute of a test; 0 counts as 1
 * @grain: how stiff it is when one presses on it, by @stiffness: wood is pressed across its
 *   grain; 0 counts as 1
 *
 * One of two surfaces, as far as touching goes.  Numbers that are not known are
 * %NAN and are not guessed: what needs them is then not worked out.
 *
 * Since: 0.38
 */
struct _LrgTouchSide
{
	gdouble friction;
	gdouble friction_at_rest;
	gdouble stiffness;
	gdouble poisson;
	gdouble hardness;
	gdouble density;
	gdouble damping;
	gdouble bounce;
	gdouble water;
	gdouble ice;
	gdouble quick;
	gdouble grain;
};

LRG_AVAILABLE_IN_ALL
GType lrg_touch_side_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TOUCH_SIDE (lrg_touch_side_get_type ())

/**
 * lrg_touch_side_copy:
 * @self: an #LrgTouchSide
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgTouchSide * lrg_touch_side_copy (const LrgTouchSide *self);

/**
 * lrg_touch_side_free:
 * @self: (transfer full) (nullable): an #LrgTouchSide
 *
 * Frees it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_touch_side_free (LrgTouchSide *self);

/**
 * lrg_touch_side_init:
 * @self: (out caller-allocates): an #LrgTouchSide
 * @layers: what the thing is made of; the outermost is what touches
 * @temperature: kelvin
 * @water: 0 dry, 1 a film of water on it
 * @ice: 0 none, 1 ice all over it.  Its friction is then that of the material
 *   "ice", at @temperature, or 0.05 where nobody knows ice
 *
 * Asks a material for all that touching needs.
 *
 * Returns: %FALSE when not even its friction is known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_touch_side_init (LrgTouchSide *self,
                              LrgLayers    *layers,
                              gdouble       temperature,
                              gdouble       water,
                              gdouble       ice);

typedef struct _LrgTouch LrgTouch;

/**
 * LrgTouch:
 * @friction: while they slide
 * @friction_at_rest: until they do
 * @modulus: how stiff they are against each other: 1 / ((1 - v1^2) / E1 +
 *   (1 - v2^2) / E2), Pa
 * @hardness: of the softer one, Pa
 * @loss: loss factor of both, by how much of the way each gives
 * @bounce: what the loss factor leaves of a blow too gentle to leave a mark
 * @most: the measured #LrgTouchSide.bounce of the one that gives more, which nothing
 *   comes back above; 1 when there is none
 * @quick: times as hard @hardness is for a blow; 0 counts as 1
 *
 * Two surfaces against each other.
 *
 * Since: 0.38
 */
struct _LrgTouch
{
	gdouble friction;
	gdouble friction_at_rest;
	gdouble modulus;
	gdouble hardness;
	gdouble loss;
	gdouble bounce;
	gdouble most;
	gdouble quick;
};

LRG_AVAILABLE_IN_ALL
GType lrg_touch_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TOUCH (lrg_touch_get_type ())

/**
 * lrg_touch_copy:
 * @self: an #LrgTouch
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgTouch * lrg_touch_copy (const LrgTouch *self);

/**
 * lrg_touch_free:
 * @self: (transfer full) (nullable): an #LrgTouch
 *
 * Frees it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_touch_free (LrgTouch *self);

/**
 * lrg_touch_init:
 * @self: (out caller-allocates): an #LrgTouch
 * @a: one side
 * @b: the other
 *
 * Friction is that of the one that gives way first, the smaller of the two.  A
 * measured value of the pair, where there is one, may be written into @self
 * afterwards.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_touch_init (LrgTouch           *self,
                     const LrgTouchSide *a,
                     const LrgTouchSide *b);

/**
 * lrg_touch_get_yield_speed:
 * @self: an #LrgTouch
 * @mass: of what strikes, kg; of two that move m1 m2 / (m1 + m2)
 * @radius: how round it is where it strikes, m
 *
 * The slowest blow that leaves a mark one sees, by Hertz: where the middle would bear all
 * of the hardness.  Metal yields inside from a quarter of that on.
 *
 * Returns: m/s, infinite when it is not known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_touch_get_yield_speed (const LrgTouch *self,
                                   gdouble         mass,
                                   gdouble         radius);

/**
 * lrg_touch_get_restitution:
 * @self: an #LrgTouch
 * @speed: at which they come together, m/s
 * @mass: of what strikes, kg
 * @radius: how round it is where it strikes, m
 *
 * What comes back of a blow: less than all by the loss factor and the bounce of the
 * material, and falling with speed once the softer one yields, in the end to the power of
 * a quarter (Johnson 1985).
 * What thin plates take, see lrg_touch_get_plate_loss().
 *
 * Returns: speed after by speed before, 0 to 1
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_touch_get_restitution (const LrgTouch *self,
                                   gdouble         speed,
                                   gdouble         mass,
                                   gdouble         radius);

/**
 * lrg_touch_get_time:
 * @self: an #LrgTouch
 * @speed: at which they come together, m/s
 * @mass: of what strikes, kg; of two that move m1 m2 / (m1 + m2)
 * @radius: how round it is where it strikes, m
 *
 * How long the two touch: Hertz' time for elastic things, or that of a dent where the
 * softer one gives way.  A short blow sounds bright, a long one dull.
 *
 * Returns: seconds, %NAN when it is not known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_touch_get_time (const LrgTouch *self,
                            gdouble         speed,
                            gdouble         mass,
                            gdouble         radius);

/**
 * lrg_touch_side_get_mobility:
 * @self: what a plate is made of
 * @thickness: m
 *
 * How fast a wide plate gives way where it is pushed: 1 / (8 sqrt (D rho h)), D its
 * stiffness against bending.
 *
 * Returns: m/s by N, 0 when it is not known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_touch_side_get_mobility (const LrgTouchSide *self,
                                     gdouble             thickness);

/**
 * lrg_touch_get_plate_loss:
 * @self: an #LrgTouch
 * @mobility: lrg_touch_side_get_mobility() of the plate; the sum where both are plates
 * @speed: at which they come together, m/s
 * @mass: of what strikes, kg
 * @radius: how round it is where it strikes, m
 *
 * What a plate or a thin floor takes of a blow by bending away under it: its waves carry
 * it off and do not come back in time (Raman 1920, Zener 1941).  It counts beside
 * lrg_touch_get_restitution().
 *
 * Returns: 0 to 1: 1 for a thick one, near 0 for a heavy thing on a thin plate
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_touch_get_plate_loss (const LrgTouch *self,
                                  gdouble         mobility,
                                  gdouble         speed,
                                  gdouble         mass,
                                  gdouble         radius);

/**
 * lrg_touch_get_rolling:
 * @self: an #LrgTouch
 * @load: N
 * @radius: of what rolls, m
 *
 * What a ball loses that rolls, by the patch it touches and its loss factor
 * (Greenwood, Minshall and Tabor 1961).
 *
 * Returns: the arm of the load, m; by the radius it is the coefficient of rolling
 *   resistance
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_touch_get_rolling (const LrgTouch *self,
                               gdouble         load,
                               gdouble         radius);

/**
 * lrg_touch_get_depth:
 * @self: an #LrgTouch
 * @load: N
 * @radius: how round the thing is where it stands, m
 *
 * How deep a round thing is pressed in at rest: by Hertz, and once the softer one
 * yields as deep as it takes to carry the load at its hardness.
 *
 * Returns: m, %NAN when it is not known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_touch_get_depth (const LrgTouch *self,
                             gdouble         load,
                             gdouble         radius);

/**
 * lrg_touch_side_get_depth:
 * @self: what is pressed
 * @load: N
 * @area: that carries it, m2
 * @thickness: of what is pressed, m
 *
 * How deep something with a flat foot sinks into a mat, a cushion or a lawn: by its
 * stiffness, all the way when the pressure is above its hardness.
 *
 * Returns: m, not more than @thickness, %NAN when it is not known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_touch_side_get_depth (const LrgTouchSide *self,
                                  gdouble             load,
                                  gdouble             area,
                                  gdouble             thickness);

#define LRG_TYPE_TOUCHES (lrg_touches_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTouches, lrg_touches, LRG, TOUCHES, GObject)

/**
 * lrg_touches_get:
 * @world: a world
 *
 * The one of a world; made, and set as its pair function, when it is first asked
 * for.  Bodies it knows nothing of touch as they always did.
 *
 * Returns: (transfer none): it lives as long as @world
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgTouches * lrg_touches_get (LrgDynamicsWorld *world);

/**
 * LrgTouchFunc:
 * @a: one side
 * @b: the other
 * @touch: what they are to each other, as worked out
 * @user_data: data
 *
 * Another law of touching, or a change to this one.  It is asked once for two bodies,
 * and again when one of them has changed.  That is in the middle of a step: it must not
 * add, change or remove bodies, constraints, entities or components.
 *
 * Since: 0.38
 */
typedef void (*LrgTouchFunc) (const LrgTouchSide *a,
                              const LrgTouchSide *b,
                              LrgTouch           *touch,
                              gpointer            user_data);

/**
 * lrg_touches_set_law: (skip)
 * @self: an #LrgTouches
 * @law: (nullable): what has the last word on two that touch, %NULL for nobody
 * @user_data: given to @law
 * @destroy: (nullable): frees @user_data
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_touches_set_law (LrgTouches     *self,
                          LrgTouchFunc    law,
                          gpointer        user_data,
                          GDestroyNotify  destroy);

/**
 * lrg_touches_set_settings:
 * @self: an #LrgTouches
 * @settings: (nullable): whose `friction-scale`, `bounce-scale`, `rolling-scale` and
 *   `bounce-from` count; %NULL for nature
 *
 * Its switches do not count here: a body that was made known touches by its material.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_touches_set_settings (LrgTouches        *self,
                               LrgWeightSettings *settings);

/**
 * lrg_touches_set_body:
 * @self: an #LrgTouches
 * @body: a body
 * @side: (nullable): what its surface is; %NULL to forget it
 * @radius: how round it is where it touches, m; 0 to take a ball of its volume
 *
 * From now on the body touches others that are known by their materials.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_touches_set_body (LrgTouches         *self,
                           guint               body,
                           const LrgTouchSide *side,
                           gdouble             radius);

/**
 * lrg_touches_set_body_layers:
 * @self: an #LrgTouches
 * @body: a body
 * @layers: what it is made of; the outermost is what touches
 * @temperature: kelvin
 * @water: 0 dry, 1 a film of water on it
 * @ice: 0 none, 1 ice all over it
 *
 * lrg_touches_set_body() with what lrg_touch_side_init() says.  Two bodies of
 * materials of the library have the friction the library has for the pair.
 *
 * Returns: %FALSE when not even its friction is known: it then touches as before
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_touches_set_body_layers (LrgTouches *self,
                                      guint       body,
                                      LrgLayers  *layers,
                                      gdouble     temperature,
                                      gdouble     water,
                                      gdouble     ice);

/**
 * lrg_touches_get_body:
 * @self: an #LrgTouches
 * @body: a body
 *
 * Returns: (nullable) (transfer none): its surface, %NULL when it is not known
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
const LrgTouchSide * lrg_touches_get_body (LrgTouches *self,
                                           guint       body);

/**
 * lrg_touches_set_pair:
 * @self: an #LrgTouches
 * @a: a body
 * @b: another
 * @touch: (nullable): what they are to each other, %NULL to have it worked out
 *
 * Says something measured of two bodies.  It holds until one of them gets another
 * surface.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_touches_set_pair (LrgTouches     *self,
                           guint           a,
                           guint           b,
                           const LrgTouch *touch);

G_END_DECLS
