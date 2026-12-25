/* lrg-sessile.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a drop on something solid does by itself: how flat it lies, how much of
 * it can hang, how hard it holds on, how fast it dries.  Numbers only; the
 * drops of #LrgSurfaceDrops and liquids that cling go by them.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib.h>
#include "../lrg-version.h"
#include "../liquid/lrg-liquid.h"

G_BEGIN_DECLS

/**
 * lrg_sessile_get_angle_of:
 * @liquid: a liquid
 * @water_angle: contact angle of water on the surface, in degrees
 *
 * The contact angle of another liquid on the surface: from that of water comes
 * the energy of the surface, and from this any other angle (Li and Neumann's
 * equation of state, 1990).  Oil spreads where water stands as beads.
 *
 * Liquid metals do not follow it: mercury comes out rounder than it is.
 *
 * Returns: degrees, 0 for one that spreads all over it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sessile_get_angle_of (const LrgLiquid *liquid,
                                  gdouble          water_angle);

/**
 * lrg_sessile_get_capillary_length:
 * @liquid: a liquid
 * @gravity: m/s2 that presses it on or pulls it off, either sign
 *
 * Drops smaller than this are round, larger ones flat: 2.7 mm for water.
 *
 * Returns: metres; very much without gravity
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sessile_get_capillary_length (const LrgLiquid *liquid,
                                          gdouble          gravity);

/**
 * lrg_sessile_get_shape:
 * @volume: m3
 * @angle: where it meets the surface, in degrees
 * @capillary_length: metres; below 0 for a drop that hangs
 * @out_radius: (out) (optional): of what it covers, in metres
 * @out_height: (out) (optional): metres
 *
 * How a drop lies, or hangs, on something flat: the equation of Young and
 * Laplace, solved once for all sizes.  A drop that hangs and is larger than
 * lrg_sessile_get_most_hanging() has the shape of that one, only larger.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_sessile_get_shape (gdouble  volume,
                            gdouble  angle,
                            gdouble  capillary_length,
                            gdouble *out_radius,
                            gdouble *out_height);

/**
 * lrg_sessile_get_angle:
 * @volume: m3
 * @radius: of what it covers, in metres
 * @capillary_length: metres; below 0 for a drop that hangs
 *
 * The other way round: the angle a drop has whose edge sits where it is.
 *
 * Returns: degrees, 2 to 178
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sessile_get_angle (gdouble volume,
                               gdouble radius,
                               gdouble capillary_length);

/**
 * lrg_sessile_get_most_hanging:
 * @angle: where it meets the surface, in degrees
 * @capillary_length: metres, either sign
 *
 * The largest drop that can hang under something flat (Padday and Pitt 1973).
 *
 * Returns: m3
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sessile_get_most_hanging (gdouble angle,
                                      gdouble capillary_length);

/**
 * lrg_sessile_get_falling_share:
 * @radius: of the rim it hangs from, in metres
 * @volume: m3 that hang there
 *
 * When a drop falls off, a part of it stays (Tate 1864; Harkins and Brown
 * 1919, by the fit of Lee, Chan and Pogaku 2008).  As well the share of
 * 2 pi r sigma that a falling drop weighs.
 *
 * Returns: 0.6 to 1
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sessile_get_falling_share (gdouble radius,
                                       gdouble volume);

/**
 * lrg_sessile_get_grip:
 * @tension: of the liquid, N/m
 * @width: of the drop across the way it is pulled, in metres
 * @receding: the smallest angle its edge has before it draws back, degrees
 * @advancing: the largest before it moves on, degrees
 *
 * The force along the surface that a drop bears before it slides (Macdougall
 * and Ockrent 1942, Furmidge 1962).
 *
 * Returns: N
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sessile_get_grip (gdouble tension,
                              gdouble width,
                              gdouble receding,
                              gdouble advancing);

/**
 * lrg_sessile_get_drying:
 * @radius: of what it covers, in metres
 * @angle: degrees
 * @difference: vapour at its surface less that of the air, kg/m3
 *
 * How fast a drop dries in still air (Hu and Larson 2002), and how fast one
 * grows where the air has more vapour than its surface.
 *
 * Returns: kg/s
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_sessile_get_drying (gdouble radius,
                                gdouble angle,
                                gdouble difference);

G_END_DECLS
