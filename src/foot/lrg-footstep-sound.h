/* lrg-footstep-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What one step sounds like, from the sole, the ground and the force.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgFootstepGround:
 * @LRG_FOOTSTEP_GROUND_STONE: stone, concrete, asphalt: hard and heavy
 * @LRG_FOOTSTEP_GROUND_TILE: tiles, which ring a little
 * @LRG_FOOTSTEP_GROUND_BOARDS: boards over a hollow, which ring by their span
 * @LRG_FOOTSTEP_GROUND_METAL: a plate or a grating
 * @LRG_FOOTSTEP_GROUND_CARPET: something soft on something hard
 * @LRG_FOOTSTEP_GROUND_GRASS: grass on earth
 * @LRG_FOOTSTEP_GROUND_LEAVES: dry leaves
 * @LRG_FOOTSTEP_GROUND_SOIL: earth and clay
 * @LRG_FOOTSTEP_GROUND_SAND: sand
 * @LRG_FOOTSTEP_GROUND_GRAVEL: gravel
 * @LRG_FOOTSTEP_GROUND_MUD: mud: it slaps, and sucks as the foot is lifted
 * @LRG_FOOTSTEP_GROUND_SNOW: snow, whose bonds break
 * @LRG_FOOTSTEP_GROUND_ICE: ice
 *
 * What is stepped on.
 *
 * Since: 0.51
 */
typedef enum
{
	LRG_FOOTSTEP_GROUND_STONE,
	LRG_FOOTSTEP_GROUND_TILE,
	LRG_FOOTSTEP_GROUND_BOARDS,
	LRG_FOOTSTEP_GROUND_METAL,
	LRG_FOOTSTEP_GROUND_CARPET,
	LRG_FOOTSTEP_GROUND_GRASS,
	LRG_FOOTSTEP_GROUND_LEAVES,
	LRG_FOOTSTEP_GROUND_SOIL,
	LRG_FOOTSTEP_GROUND_SAND,
	LRG_FOOTSTEP_GROUND_GRAVEL,
	LRG_FOOTSTEP_GROUND_MUD,
	LRG_FOOTSTEP_GROUND_SNOW,
	LRG_FOOTSTEP_GROUND_ICE
} LrgFootstepGround;

LRG_AVAILABLE_IN_ALL
GType lrg_footstep_ground_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_FOOTSTEP_GROUND (lrg_footstep_ground_get_type ())

typedef struct _LrgFootstep LrgFootstep;

/**
 * LrgFootstep:
 * @ground: what is stepped on
 * @weight: N of the body and what it carries
 * @speed: m/s that the body goes
 * @care: 0 to 1, how softly the foot is put down
 * @duty: 0 to 1 of a stride that the foot is on the ground
 * @seconds: that it is
 * @hardness: Shore A of the sole
 * @shoe: kg of the shoe
 * @water: m of water that stand there
 * @sunk: m that the foot goes in
 * @slid: m that it slips
 * @span: m of a board or plate from one support to the next
 * @seed: another one falls out a little differently
 *
 * One step.
 *
 * Since: 0.51
 */
struct _LrgFootstep
{
	LrgFootstepGround ground;
	gdouble           weight;
	gdouble           speed;
	gdouble           care;
	gdouble           duty;
	gdouble           seconds;
	gdouble           hardness;
	gdouble           shoe;
	gdouble           water;
	gdouble           sunk;
	gdouble           slid;
	gdouble           span;
	guint32           seed;
};

/**
 * lrg_footstep_init:
 * @step: (out caller-allocates): a step of 80 kg at 1.3 m/s in a soft shoe
 * @ground: what is stepped on
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_footstep_init (LrgFootstep       *step,
                        LrgFootstepGround  ground);

/**
 * lrg_footstep_get_blow:
 * @step: a step
 * @out_seconds: (out) (optional): how long the heel takes to come to rest: the shorter, the
 *   brighter it sounds
 *
 * The blow of the heel: what of the leg stops at once, by how fast it comes down.  Softly
 * put down it is a tenth of that.
 *
 * Returns: N s
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_footstep_get_blow (const LrgFootstep *step,
                               gdouble           *out_seconds);

/**
 * lrg_footstep_synthesize:
 * @step: a step; what is no number counts as usual
 * @rate: Hz, 8000 to 96000
 * @out_length: (out): how many samples there are
 *
 * All of the step from the heel to the toe, at a distance of 1 m.  Same steps, same samples.
 *
 * Returns: (transfer full) (array length=out_length): Pa; free with g_free()
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_footstep_synthesize (const LrgFootstep *step,
                                  guint              rate,
                                  guint             *out_length);

/**
 * lrg_footstep_get_level:
 * @samples: (array length=n): Pa
 * @n: how many
 * @rate: Hz
 *
 * Returns: dB, the loudest eighth of a second, weighted as ears hear (A)
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_footstep_get_level (const gfloat *samples,
                                guint         n,
                                guint         rate);

/**
 * lrg_footstep_get_loudness:
 * @step: a step
 *
 * How loud it is 1 m away without making its sound: within some 5 dB of what
 * lrg_footstep_get_level() says of that, and the same on every machine.  For who listens in a game.
 *
 * Returns: dB
 *
 * Since: 0.56
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_footstep_get_loudness (const LrgFootstep *step);

G_END_DECLS
