/* lrg-snuff.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../air/lrg-blast.h"
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgSnuffFire:
 * @watts: W that it gives
 * @width: m, of the pool, the thing or the pipe that its fuel comes from
 * @hottest: K, of what is solid beside the fuel: a pipe that has been in the flames; 0 for nothing
 * @lights: K at which its fuel lights by itself
 *
 * A fire that somebody wants to put out.
 *
 * Since: 0.55
 */
typedef struct
{
	gdouble watts;
	gdouble width;
	gdouble hottest;
	gdouble lights;
} LrgSnuffFire;

/**
 * LrgSnuffing:
 * @speed: m/s of the wind behind the front, where the fire is
 * @needs_speed: m/s that it takes: more than the flames rise with
 * @way: m that the air goes there, with the flames in it
 * @needs_way: m that take them off their fuel
 * @oxygen: kg that the charge takes from the air
 * @lacks: how much of the oxygen at the fire is gone, 0 to 1
 * @out: whether the flames are gone
 * @again: whether hot metal lights the fuel again at once
 *
 * What a blast does to a fire.
 *
 * Since: 0.55
 */
typedef struct
{
	gdouble  speed;
	gdouble  needs_speed;
	gdouble  way;
	gdouble  needs_way;
	gdouble  oxygen;
	gdouble  lacks;
	gboolean out;
	gboolean again;
} LrgSnuffing;

/**
 * lrg_snuff_fire_init:
 * @self: (out caller-allocates): the fire
 * @watts: W
 * @width: m
 *
 * One of oil, with nothing hot beside it.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_snuff_fire_init (LrgSnuffFire *self,
                          gdouble       watts,
                          gdouble       width);

/**
 * lrg_snuff_blast:
 * @fire: the fire
 * @tnt: kg of TNT, or of what is worth as much
 * @distance: m from the charge to where the fuel comes out
 * @burst: whether it lies on the ground
 * @out: (out caller-allocates): what happens
 *
 * A blast blows a fire out as a breath does a candle: the wind behind its front takes the flames
 * off their fuel, and the burnt gas pushes the air away.  That it uses up oxygen is the smaller
 * part: 0.74 kg for each kg of TNT, which is the oxygen of 2.7 m3 of air.  A charge that is too
 * small or too far off fails, and hot metal lights the fuel again.
 *
 * Returns: whether the fire stays out
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_snuff_blast (const LrgSnuffFire *fire,
                          gdouble             tnt,
                          gdouble             distance,
                          LrgBlastBurst       burst,
                          LrgSnuffing        *out);

/**
 * lrg_snuff_get_charge:
 * @fire: the fire
 * @distance: m
 * @burst: whether it lies on the ground
 *
 * Returns: kg of TNT that just blow it out from there, or 0 when 10 t do not
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_snuff_get_charge (const LrgSnuffFire *fire,
                              gdouble             distance,
                              LrgBlastBurst       burst);

G_END_DECLS
