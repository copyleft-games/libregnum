/* lrg-air-free-field.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirFreeField: carries sounds to one listener over open ground, without
 * walls.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-effect.h"
#include "lrg-air-pulse.h"

G_BEGIN_DECLS

/**
 * LRG_AIR_FREE_FIELD_VOICES:
 *
 * Most sounds an #LrgAirFreeField holds at a time, waiting ones too.
 *
 * Since: 0.35
 */
#define LRG_AIR_FREE_FIELD_VOICES (512)

#define LRG_TYPE_AIR_FREE_FIELD (lrg_air_free_field_get_type ())

/**
 * LrgAirFreeField:
 *
 * An #LrgAudioEffect that adds the pressure a listener gets, in pascal, to
 * the frames: each #LrgAirPulse with its delay, 1/r, directivity, what the
 * air takes (ISO 9613-1) and its bounce off flat ground.  There are no walls
 * in it: for open places, and to hear a source by itself.
 *
 * Sounds are prepared on the thread that calls lrg_air_free_field_play();
 * the audio thread only adds samples up, without locks or memory.  One
 * thread may play and one may process.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirFreeField, lrg_air_free_field, LRG, AIR_FREE_FIELD, LrgAudioEffect)

/**
 * lrg_air_free_field_new:
 *
 * Returns: (transfer full): a new #LrgAirFreeField without ground, its clock
 *   at 0
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirFreeField * lrg_air_free_field_new (void);

/**
 * lrg_air_free_field_set_listener:
 * @self: an #LrgAirFreeField
 * @position: (array fixed-size=3): where to listen, for what is played from
 *   now on
 *
 * Moves the listener.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_free_field_set_listener (LrgAirFreeField *self,
                                      const gfloat    *position);

/**
 * lrg_air_free_field_set_ground:
 * @self: an #LrgAirFreeField
 * @height: y of the ground in m
 * @material: (nullable): what it is made of; %NULL for no ground
 *
 * Lets sound bounce off flat ground, as a mirror that keeps what @material
 * does not absorb.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_free_field_set_ground (LrgAirFreeField *self,
                                    gfloat           height,
                                    LrgAirMaterial  *material);

/**
 * lrg_air_free_field_play:
 * @self: an #LrgAirFreeField
 * @sound: a sound; its time is on this field's clock
 *
 * Has it heard when it gets to the listener.  What should have been heard
 * already is heard at once.
 *
 * Returns: %FALSE when there are too many already
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_free_field_play (LrgAirFreeField *self,
                                  LrgAirPulse     *sound);

/**
 * lrg_air_free_field_follow:
 * @self: an #LrgAirFreeField
 * @time: the level's time now, lrg_world3d_get_fixed_time()
 *
 * For a game that plays live, before each step: the audio device's clock is
 * not that of the level, which begins at another moment, pauses and drifts.
 * This says how far they are apart, and what is played from now on is heard
 * at the right time after what caused it, 30 ms late.  Whoever processes the
 * field a step at a time by itself, as for a film, does not need it.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_free_field_follow (LrgAirFreeField *self,
                                gdouble          time);

/**
 * lrg_air_free_field_get_time:
 * @self: an #LrgAirFreeField
 *
 * Returns: its clock: seconds processed since it was made or reset
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_free_field_get_time (LrgAirFreeField *self);

/**
 * lrg_air_free_field_receive:
 * @self: an #LrgAirFreeField
 * @sound: a sound
 * @out_delay: (out): seconds from its time until the first sample; that is
 *   a third of a millisecond before the sound gets there, for the filters
 * @out_n_samples: (out): how many samples
 *
 * What the listener gets of one sound.
 *
 * Returns: (transfer full) (array length=out_n_samples): pascal at
 *   %LRG_AIR_PULSE_RATE
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gfloat * lrg_air_free_field_receive (LrgAirFreeField *self,
                                     LrgAirPulse     *sound,
                                     gdouble         *out_delay,
                                     guint           *out_n_samples);

G_END_DECLS
