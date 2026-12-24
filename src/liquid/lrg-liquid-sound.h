/* lrg-liquid-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidSound: what splashes and running liquid sound like.  Liquid is
 * nearly silent; what is heard are the bubbles it traps, each a bell with the
 * note of its size (Minnaert).  Splashes and falls of the simulation say how
 * many bubbles there are and how large; the sum is sound pressure in pascal at
 * 1 m.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-source.h"
#include "lrg-buoyancy.h"
#include "lrg-liquid.h"
#include "lrg-liquid-flow.h"

G_BEGIN_DECLS

#define LRG_TYPE_LIQUID_SOUND (lrg_liquid_sound_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLiquidSound, lrg_liquid_sound, LRG, LIQUID_SOUND, GObject)

/**
 * lrg_liquid_sound_new:
 * @liquid: (nullable): what it is, %NULL for water
 * @rate: samples a second, 48000
 * @seed: the same seed and events give the same sound
 *
 * One place that sounds, an #LrgAudioSource whose samples are pascal: give it
 * to lrg_air_sound_play_source() with 94 dB.  Events may come from one thread and
 * lrg_liquid_sound_render() run in another; neither waits.
 *
 * Returns: (transfer full): a new #LrgLiquidSound
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidSound * lrg_liquid_sound_new (const LrgLiquid *liquid,
                                       guint            rate,
                                       guint32          seed);

/**
 * lrg_liquid_sound_add_bubble:
 * @self: an #LrgLiquidSound
 * @radius: metres
 * @amplitude: how far it swings at first, in radii; 0.02 is usual for one that
 *   has just closed
 * @delay: seconds from now
 *
 * One bubble.
 *
 * Returns: %FALSE when too many events wait
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_sound_add_bubble (LrgLiquidSound *self,
                                      gfloat          radius,
                                      gfloat          amplitude,
                                      gfloat          delay);

/**
 * lrg_liquid_sound_add_splash:
 * @self: an #LrgLiquidSound
 * @splash: a body that fell in, from #LrgBuoyancy::splash
 * @delay: seconds from now
 *
 * The blow on the surface, the cavity behind the body that closes after 2.285
 * sqrt (r / g) (Glasheen and McMahon 1996) and leaves a large bubble, and the
 * small ones around it.
 *
 * Returns: %FALSE when too many events wait
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_sound_add_splash (LrgLiquidSound        *self,
                                      const LrgLiquidSplash *splash,
                                      gfloat                 delay);

/**
 * lrg_liquid_sound_set_pour:
 * @self: an #LrgLiquidSound
 * @rate: m3/s that fall into the liquid, 0 for none
 * @speed: m/s with which they arrive
 * @diameter: of the jet or thickness of the sheet, in metres
 * @length: metres it fell
 *
 * Liquid that keeps falling into liquid.  It takes air along after Bin (1993):
 * 0.04 (v2 / g d)^0.28 (l / d)^0.4 of its own volume.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_sound_set_pour (LrgLiquidSound *self,
                                gfloat          rate,
                                gfloat          speed,
                                gfloat          diameter,
                                gfloat          length);

/**
 * lrg_liquid_sound_listen_to_flow:
 * @self: an #LrgLiquidSound
 * @flow: liquid on floors
 * @point: (array fixed-size=3): the place that sounds
 * @radius: falls this near belong to it, in metres
 * @out_position: (out caller-allocates) (array fixed-size=3) (optional): the
 *   middle of them, weighted by power
 *
 * Sets the pour from the falls of a flow, after each
 * lrg_liquid_flow_advance().
 *
 * Returns: m3/s that fall there
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_liquid_sound_listen_to_flow (LrgLiquidSound *self,
                                        LrgLiquidFlow  *flow,
                                        const gfloat   *point,
                                        gfloat          radius,
                                        gfloat         *out_position);

/**
 * lrg_liquid_sound_set_below:
 * @self: an #LrgLiquidSound
 * @below: whether it is heard in the liquid
 *
 * Which pressure it has as an #LrgAudioSource: that in the air above, or the
 * some 400 times higher one in the liquid.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_sound_set_below (LrgLiquidSound *self,
                                 gboolean        below);

/**
 * lrg_liquid_sound_set_vessel:
 * @self: an #LrgLiquidSound
 * @radius: of a glass, bottle or bath, in metres; 0 for the open
 * @air: metres of air above the liquid in it
 *
 * The air in a vessel rings at c / 4 (air + 0.6 radius): the note that rises
 * while a glass fills.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_sound_set_vessel (LrgLiquidSound *self,
                                  gfloat          radius,
                                  gfloat          air);

/**
 * lrg_liquid_sound_render:
 * @self: an #LrgLiquidSound
 * @below: whether the pressure is wanted in the liquid instead of the air
 * @out: (out caller-allocates) (array length=n): pascal at 1 m
 * @n: samples
 *
 * The next samples.  It neither allocates nor waits.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_sound_render (LrgLiquidSound *self,
                              gboolean        below,
                              gfloat         *out,
                              guint           n);

/**
 * lrg_liquid_sound_get_n_bubbles:
 * @self: an #LrgLiquidSound
 *
 * Returns: how many bubbles sound now
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_liquid_sound_get_n_bubbles (LrgLiquidSound *self);

G_END_DECLS
