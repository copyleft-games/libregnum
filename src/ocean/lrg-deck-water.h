/* lrg-deck-water.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDeckWater: the water that stands in a boat or on a deck with a rail round
 * it: what comes over the sides and through leaks, what runs off, how it sloshes,
 * and what it weighs where.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgDeckWaterFunc:
 * @point: (array fixed-size=3): a place in the world
 * @out_velocity: (out caller-allocates) (array fixed-size=3): how the water moves
 *   there, m/s
 * @user_data: what was given with it
 *
 * The water around a boat.
 *
 * Returns: world y of its surface; -%G_MAXFLOAT where there is none
 *
 * Since: 0.36
 */
typedef gfloat (*LrgDeckWaterFunc) (const gfloat *point,
                                    gfloat       *out_velocity,
                                    gpointer      user_data);

#define LRG_TYPE_DECK_WATER (lrg_deck_water_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDeckWater, lrg_deck_water, LRG, DECK_WATER, GObject)

/**
 * lrg_deck_water_new:
 * @min: (array fixed-size=3): smallest corner of the well in the boat's frame; its
 *   y is the floor
 * @max: (array fixed-size=3): largest corner; its y is the top of the sides
 *
 * Returns: (transfer full): a new, dry #LrgDeckWater
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgDeckWater * lrg_deck_water_new (const gfloat *min,
                                   const gfloat *max);

/**
 * lrg_deck_water_set_openings:
 * @self: an #LrgDeckWater
 * @scuppers: m2 of holes in the floor or at the foot of the sides: gaps between
 *   planks, drains, a leak.  Water goes through them to the side where it stands
 *   lower
 * @pump: m3/s that is pumped or bailed out
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_deck_water_set_openings (LrgDeckWater *self,
                                  gfloat        scuppers,
                                  gfloat        pump);

/**
 * lrg_deck_water_add:
 * @self: an #LrgDeckWater
 * @volume: m3, below 0 to take some out
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_deck_water_add (LrgDeckWater *self,
                         gdouble       volume);

/**
 * lrg_deck_water_advance:
 * @self: an #LrgDeckWater
 * @matrix: (array fixed-size=16): the boat in the world, column-major, rigid
 * @velocity: (array fixed-size=3): of its origin, m/s
 * @acceleration: (array fixed-size=3): of its origin, m/s2
 * @gravity: m/s2 downwards
 * @around: (scope call) (nullable): the water outside
 * @user_data: for @around
 * @dt: seconds
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_deck_water_advance (LrgDeckWater     *self,
                             const gfloat     *matrix,
                             const gfloat     *velocity,
                             const gfloat     *acceleration,
                             gfloat            gravity,
                             LrgDeckWaterFunc  around,
                             gpointer          user_data,
                             gfloat            dt);

/**
 * lrg_deck_water_get_volume:
 * @self: an #LrgDeckWater
 *
 * Returns: m3 that are in it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_deck_water_get_volume (LrgDeckWater *self);

/**
 * lrg_deck_water_get_passed:
 * @self: an #LrgDeckWater
 * @out_over: (out) (optional): m3 that came over the sides so far
 * @out_through: (out) (optional): m3 that came through openings
 * @out_off: (out) (optional): m3 that went out, by all ways
 *
 * What is there is what was added and came less what went.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_deck_water_get_passed (LrgDeckWater *self,
                                gdouble      *out_over,
                                gdouble      *out_through,
                                gdouble      *out_off);

/**
 * lrg_deck_water_get_inflow:
 * @self: an #LrgDeckWater
 * @out_place: (out caller-allocates) (array fixed-size=3) (optional): the middle of
 *   where it comes over, in the boat's frame
 *
 * Returns: m3/s that come over the sides now
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_deck_water_get_inflow (LrgDeckWater *self,
                                  gfloat       *out_place);

/**
 * lrg_deck_water_get_center:
 * @self: an #LrgDeckWater
 * @out: (out caller-allocates) (array fixed-size=3): middle of the water, in the
 *   boat's frame
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_deck_water_get_center (LrgDeckWater *self,
                                    gfloat       *out);

/**
 * lrg_deck_water_get_kept_out:
 * @self: an #LrgDeckWater
 * @out: (out caller-allocates) (array fixed-size=3): its middle, in the boat's
 *   frame
 *
 * How much of the water outside the sides and the floor keep out: what stood in
 * the well if it stood there as high as beside it.  Its weight is what carries an
 * open boat, whose planks alone would sink; what is in the boat weighs against
 * it.
 *
 * Returns: m3
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_deck_water_get_kept_out (LrgDeckWater *self,
                                     gfloat       *out);

/**
 * lrg_deck_water_get_level:
 * @self: an #LrgDeckWater
 * @x: in the boat's frame
 * @z: in the boat's frame
 *
 * Returns: y of the surface there, in the boat's frame; the floor where it is dry
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_deck_water_get_level (LrgDeckWater *self,
                                 gfloat        x,
                                 gfloat        z);

G_END_DECLS
