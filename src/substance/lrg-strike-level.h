/* lrg-strike-level.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Two things of a level strike each other.  Where "striking" is on this happens by
 * itself whenever two bodies meet; this is for a game that moves its tools by its own
 * hand.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-strike.h"

G_BEGIN_DECLS

/**
 * lrg_strike_is_on:
 * @first: a thing in a level
 * @second: another one
 *
 * Whether "striking" holds for the two: it is on for one of them and nobody switched
 * it off for the other.
 *
 * Returns: whether they share a blow
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_strike_is_on (LrgEntity3D *first,
                           LrgEntity3D *second);

/**
 * lrg_strike_fill_from_entity:
 * @entity: a thing in a level that says what it is made of
 * @point: (array fixed-size=3): where it is touched, in the world
 * @direction: (array fixed-size=3): the way what comes at it goes, in the world
 * @striker: (out caller-allocates): it, as one of the two of lrg_strike_new(): its shape
 *   there by its collider, its material and state, and the mass behind the point
 *
 * Returns: %FALSE when nobody says what it is made of, or it has no body
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_strike_fill_from_entity (LrgEntity3D  *entity,
                                      const gfloat *point,
                                      const gfloat *direction,
                                      LrgStriker   *striker);

/**
 * lrg_strike_between:
 * @tool: a thing in a level: a hammer in somebody's hand
 * @target: what it hits
 * @point: (array fixed-size=3): where, in the world
 * @direction: (array fixed-size=3): the way the tool goes, in the world
 * @speed: m/s
 * @mass: kg behind the tool; 0: what its body weighs there
 *
 * One blow, with all it does to both: a `failure-panel3d` of either gets its dent, crack
 * or falls to pieces, and a `driven3d` goes in or bends.  Neither body is pushed: who
 * moves the tool knows what to do with lrg_strike_get_speed_after().
 *
 * Returns: (transfer full) (nullable): what came of it, with the tool as the first;
 *   %NULL when "striking" is not on for the two, or nobody says what one of them is
 *   made of
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgStrike * lrg_strike_between (LrgEntity3D  *tool,
                                LrgEntity3D  *target,
                                const gfloat *point,
                                const gfloat *direction,
                                gdouble       speed,
                                gdouble       mass);

G_END_DECLS
