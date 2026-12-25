/* lrg-swimmer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSwimmer: a person in water: what carries, what pushes, what brakes, what a
 * breath lasts and what the cold takes.  It knows of no level: give it the water
 * and it gives the force.  #LrgSwimmerComponent puts it into one.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../liquid/lrg-liquid-field.h"
#include "lrg-decompression.h"

G_BEGIN_DECLS

/**
 * LrgSwimmerStroke:
 * @LRG_SWIMMER_STROKE_DRY: out of the water
 * @LRG_SWIMMER_STROKE_REST: does nothing, or cannot
 * @LRG_SWIMMER_STROKE_TREAD: upright, the mouth held above the water
 * @LRG_SWIMMER_STROKE_CRAWL: along the surface
 * @LRG_SWIMMER_STROKE_DIVE: under water
 *
 * What a swimmer does.
 *
 * Since: 0.36
 */
typedef enum
{
	LRG_SWIMMER_STROKE_DRY,
	LRG_SWIMMER_STROKE_REST,
	LRG_SWIMMER_STROKE_TREAD,
	LRG_SWIMMER_STROKE_CRAWL,
	LRG_SWIMMER_STROKE_DIVE
} LrgSwimmerStroke;

LRG_AVAILABLE_IN_ALL
GType lrg_swimmer_stroke_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SWIMMER_STROKE (lrg_swimmer_stroke_get_type ())

typedef struct _LrgSwimmerState LrgSwimmerState;

/**
 * LrgSwimmerState:
 * @stroke: an #LrgSwimmerStroke
 * @phase: where in the stroke, 0 to 1
 * @pitch: of the body, radians: 0 lies, pi/2 stands
 * @submerged: share of the body under water
 * @depth: of the mouth, metres; below 0 above the water
 * @lift: N of the water less the weight, with arms and legs at rest
 * @lungs: m3 of gas in them now, squeezed by the depth
 * @breath: m3/s that goes in; below 0 out
 * @bubbles: m3 of gas a second that goes into the water, as large as it is there
 * @oxygen: how full the blood is of it, 0 to 1; below about a half one faints
 * @carbon_dioxide: Pa in the lungs; 5300 at rest
 * @urge: to breathe: 0 none, 1 hard to bear, 2 cannot be borne
 * @held: seconds since the last breath
 * @water: m3 that were breathed in
 * @core: temperature inside, K
 * @strength: what is left of it, 0 to 1
 * @power: W the body turns over
 * @bottle: Pa left in it
 * @conscious: whether awake
 *
 * How a swimmer is.
 *
 * Since: 0.36
 */
struct _LrgSwimmerState
{
	guint    stroke;
	gfloat   phase;
	gfloat   pitch;
	gfloat   submerged;
	gfloat   depth;
	gfloat   lift;
	gfloat   lungs;
	gfloat   breath;
	gfloat   bubbles;
	gfloat   oxygen;
	gfloat   carbon_dioxide;
	gfloat   urge;
	gfloat   held;
	gfloat   water;
	gfloat   core;
	gfloat   strength;
	gfloat   power;
	gfloat   bottle;
	gboolean conscious;
};

LRG_AVAILABLE_IN_ALL
GType lrg_swimmer_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_SWIMMER_STATE (lrg_swimmer_state_get_type ())

/**
 * lrg_swimmer_state_copy:
 * @self: (nullable): what to copy
 *
 * Returns: (transfer full) (nullable): a copy, for lrg_swimmer_state_free()
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSwimmerState * lrg_swimmer_state_copy (const LrgSwimmerState *self);

/**
 * lrg_swimmer_state_free:
 * @self: (nullable) (transfer full): an #LrgSwimmerState
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_state_free (LrgSwimmerState *self);

#define LRG_TYPE_SWIMMER (lrg_swimmer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSwimmer, lrg_swimmer, LRG, SWIMMER, GObject)

/**
 * lrg_swimmer_new:
 * @mass: kg, 75 for most
 * @height: metres
 * @fat: share of it, 0.18 for most men, 0.25 for most women: it makes one float
 *
 * Returns: (transfer full): a new #LrgSwimmer, rested and warm
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSwimmer * lrg_swimmer_new (gfloat mass,
                              gfloat height,
                              gfloat fat);

/**
 * lrg_swimmer_set_clothes:
 * @self: an #LrgSwimmer
 * @mass: kg of cloth, dry
 * @air: m3 of air caught in it; it goes out in a minute or two
 * @neoprene: metres of a diving suit, 0 for none: it keeps warm and carries, less
 *   the deeper
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_set_clothes (LrgSwimmer *self,
                              gfloat      mass,
                              gfloat      air,
                              gfloat      neoprene);

/**
 * lrg_swimmer_set_load:
 * @self: an #LrgSwimmer
 * @mass: kg that is carried: tools, lead, a find
 * @volume: m3 it takes in the water; a life vest has 0.015 and weighs a kilogram
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_set_load (LrgSwimmer *self,
                           gfloat      mass,
                           gfloat      volume);

/**
 * lrg_swimmer_set_bottle:
 * @self: an #LrgSwimmer
 * @volume: m3 of a diving bottle, 0 for none; 0.012 is a common one
 * @pressure: Pa in it, 2e7 when full
 * @oxygen: share of oxygen, 0.21 in air
 * @helium: share of helium
 *
 * What it weighs belongs to the load.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_set_bottle (LrgSwimmer *self,
                             gfloat      volume,
                             gfloat      pressure,
                             gfloat      oxygen,
                             gfloat      helium);

/**
 * lrg_swimmer_set_fins:
 * @self: an #LrgSwimmer
 * @fins: whether there are fins on the feet
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_set_fins (LrgSwimmer *self,
                           gboolean    fins);

/**
 * lrg_swimmer_set_training:
 * @self: an #LrgSwimmer
 * @training: 0 somebody who can swim, 1 a free diver: how long the urge to breathe
 *   is borne, and how strong
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_set_training (LrgSwimmer *self,
                               gfloat      training);

/**
 * lrg_swimmer_set_surroundings:
 * @self: an #LrgSwimmer
 * @pressure: of the air above the water, Pa
 * @oxygen: share of oxygen in it
 * @water: temperature of the water, K
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_set_surroundings (LrgSwimmer *self,
                                   gfloat      pressure,
                                   gfloat      oxygen,
                                   gfloat      water);

/**
 * lrg_swimmer_steer:
 * @self: an #LrgSwimmer
 * @way: (array fixed-size=3): where to, in the world; 0 to stay
 * @effort: 0 to 1: how hard
 * @hold: whether to hold the breath; one takes a deep one first where there is air
 *
 * What the swimmer wants from now on.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_steer (LrgSwimmer   *self,
                        const gfloat *way,
                        gfloat        effort,
                        gboolean      hold);

/**
 * lrg_swimmer_get_mass:
 * @self: an #LrgSwimmer
 *
 * Returns: kg with all that is worn, carried and soaked up
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_swimmer_get_mass (LrgSwimmer *self);

/**
 * lrg_swimmer_get_height:
 * @self: an #LrgSwimmer
 *
 * Returns: metres
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_swimmer_get_height (LrgSwimmer *self);

/**
 * lrg_swimmer_advance:
 * @self: an #LrgSwimmer
 * @water: (nullable): the liquid at the middle of the body, %NULL out of it
 * @position: (array fixed-size=3): the middle of the body in the world
 * @velocity: (array fixed-size=3): m/s
 * @gravity: m/s2, downwards, 9.81
 * @dt: seconds
 * @out_force: (out caller-allocates) (array fixed-size=3): N on the body, without
 *   its weight
 *
 * Moves on by a step: strokes, breath, blood, warmth.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_advance (LrgSwimmer            *self,
                          const LrgLiquidSample *water,
                          const gfloat          *position,
                          const gfloat          *velocity,
                          gfloat                 gravity,
                          gfloat                 dt,
                          gfloat                *out_force);

/**
 * lrg_swimmer_get_state:
 * @self: an #LrgSwimmer
 * @out: (out caller-allocates): how he or she is
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_get_state (LrgSwimmer      *self,
                            LrgSwimmerState *out);

/**
 * lrg_swimmer_get_decompression:
 * @self: an #LrgSwimmer
 *
 * Returns: (transfer none): the gas in the body
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgDecompression * lrg_swimmer_get_decompression (LrgSwimmer *self);

/**
 * lrg_swimmer_recover:
 * @self: an #LrgSwimmer
 *
 * Rested, warm, awake and dry inside again.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_swimmer_recover (LrgSwimmer *self);

G_END_DECLS
