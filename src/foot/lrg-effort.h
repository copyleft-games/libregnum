/* lrg-effort.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What walking costs, and what is left of who walks.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-footstep-sound.h"

G_BEGIN_DECLS

/**
 * lrg_effort_get_terrain:
 * @ground: what is walked on
 * @sunk: m that feet go in
 *
 * How many times as hard as on a road it is to walk there: 1 for a road, 1.1 for earth, 1.8
 * for a swamp, 2.1 for loose sand (Soule and Goldman 1972), and 1.3 and 0.082 more for each
 * cm in snow (Pandolf et al. 1976).
 *
 * Returns: the terrain factor
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_effort_get_terrain (LrgFootstepGround ground,
                                gdouble           sunk);

/**
 * lrg_effort_get_power:
 * @body: kg of somebody
 * @load: kg that they carry
 * @shoes: kg on both feet, which count five times
 * @speed: m/s
 * @slope: m up for each metre ahead; less than 0: down
 * @terrain: from lrg_effort_get_terrain()
 *
 * What a body burns while it walks by Pandolf et al. (1977), downhill with the correction of
 * Santee et al. (2001); and while it runs, from 2.1 m/s on, by Minetti et al. (2002).
 *
 * Returns: W
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_effort_get_power (gdouble body,
                              gdouble load,
                              gdouble shoes,
                              gdouble speed,
                              gdouble slope,
                              gdouble terrain);

typedef struct _LrgEffortReading LrgEffortReading;

/**
 * LrgEffortReading:
 * @power: W that the body burns now
 * @lasting: W that it can burn for hours
 * @most: W that it can burn at all
 * @reserve: 0 to 1, what is left of that which it can give beyond @lasting
 * @breath: litres of air a minute
 * @breaths: a minute
 * @pulse: beats a minute
 * @spent: J since it was made
 *
 * How somebody is.
 *
 * Since: 0.51
 */
struct _LrgEffortReading
{
	gdouble power;
	gdouble lasting;
	gdouble most;
	gdouble reserve;
	gdouble breath;
	gdouble breaths;
	gdouble pulse;
	gdouble spent;
};

#define LRG_TYPE_EFFORT (lrg_effort_get_type ())

/**
 * LrgEffort:
 *
 * Somebody who gets tired: there is a power that lasts, and a reserve above it that is used
 * up and comes back with rest (Monod and Scherrer 1965).  Part of the simulation.
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgEffort, lrg_effort, LRG, EFFORT, GObject)

/**
 * lrg_effort_new:
 * @body: kg
 * @fitness: ml of oxygen a minute for each kg at the most: 30 for somebody who sits all day,
 *   45 for one who moves, 70 for an athlete
 *
 * Returns: (transfer full): somebody who has rested
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgEffort * lrg_effort_new (gdouble body,
                            gdouble fitness);

/**
 * lrg_effort_step:
 * @self: an #LrgEffort
 * @power: W that are burned, from lrg_effort_get_power()
 * @seconds: for so long
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_effort_step (LrgEffort *self,
                      gdouble    power,
                      gdouble    seconds);

/**
 * lrg_effort_get_speed:
 * @self: an #LrgEffort
 * @wanted: m/s
 * @load: kg that are carried
 * @shoes: kg on both feet
 * @slope: m up for each metre ahead
 * @terrain: from lrg_effort_get_terrain()
 *
 * Nobody burns more than they can, and with the reserve gone no more than what lasts.
 *
 * Returns: m/s, at most @wanted
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_effort_get_speed (LrgEffort *self,
                              gdouble    wanted,
                              gdouble    load,
                              gdouble    shoes,
                              gdouble    slope,
                              gdouble    terrain);

/**
 * lrg_effort_read:
 * @self: an #LrgEffort
 * @out: (out caller-allocates): how they are
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_effort_read (LrgEffort        *self,
                      LrgEffortReading *out);

G_END_DECLS
