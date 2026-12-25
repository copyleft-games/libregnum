/* lrg-ageing-map.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the face of an aged thing looks like from near: where its paint went first,
 * how far rust has crept under it from a scratch, and what rain washed down.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-ageing.h"
#include "lrg-condition.h"

G_BEGIN_DECLS

/**
 * lrg_ageing_keep_map:
 * @self: an #LrgAgeing
 *
 * From now on @self remembers month by month how worn its coat was, some 40 bytes for
 * each, so that lrg_ageing_fill_map() knows since when each spot is bare.  Do it when the
 * thing is new; it is saved with it.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_keep_map (LrgAgeing *self);

/**
 * lrg_ageing_fill_map:
 * @self: an #LrgAgeing
 * @condition: (nullable): the condition of the same thing, which has a surface and spots
 * @kinds: (nullable): the kinds @condition was made with
 * @scratches: (nullable) (array): for each spot metres to the middle of the nearest
 *   scratch, @width times @height; %NULL for no scratch that is seen
 * @across: how wide the face is, in metres
 * @width: spots in a row
 * @height: rows, the first one at the top
 * @seed: which of all faces that are as old
 * @out_colors: (out caller-allocates) (array): red, green and blue of each spot, 0 to 1 as
 *   on a screen, three times @width times @height
 * @out_relief: (out caller-allocates) (array) (nullable): metres each spot stands out from
 *   the new face without a coat, @width times @height: below 0 in a pit, above it under
 *   a crust, and %NAN where there is a hole
 * @out_crust: (out caller-allocates) (array) (nullable): how much of each spot is rust or
 *   patina, 0 to 1: that is rough and no metal to the eye
 *
 * Draws the face as it is at the time of the last look.
 *
 * With @condition (lrg_ageing_advance_condition()) its rust, its paint and the streaks
 * below are drawn, spot by spot, in the texture coordinates of its surface; @scratches
 * is not looked at, and only the grain is made up.
 *
 * Without one all of it is a picture.  Its mean is what
 * lrg_ageing_get_amount() has; where it is more and where less is made up, the same
 * for the same @seed, and grows without jumps while time goes on.  The first coat that
 * was put on is followed month by month; with more of them, a spot counts as bare since
 * the lower ones were through.  The runs of rust below a spot are a picture and no
 * reckoning: how much of what is washed off stays there is a guess.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_ageing_fill_map (LrgAgeing          *self,
                          const LrgCondition *condition,
                          LrgConditionKinds  *kinds,
                          const gfloat       *scratches,
                          gdouble             across,
                          guint               width,
                          guint               height,
                          guint32             seed,
                          gfloat             *out_colors,
                          gfloat             *out_relief,
                          gfloat             *out_crust);

G_END_DECLS
