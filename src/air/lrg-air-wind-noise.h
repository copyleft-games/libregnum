/* lrg-air-wind-noise.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirWindNoise: the rumble that wind makes in a microphone or an ear.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../audio/lrg-audio-effect.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_WIND_NOISE (lrg_air_wind_noise_get_type ())

/**
 * LrgAirWindNoise:
 *
 * An #LrgAudioEffect that adds the pressure of wind on a microphone to the
 * frames, in pascal: put it before an #LrgAirMicrophone.  An
 * #LrgAirSoundComponent has one and gives it the wind at the listener.
 *
 * It is not sound that travels but the swirls of the wind that meet the
 * microphone, by van den Berg (2006): in a third of an octave about f
 * 40 lg V - 6.67 lg (f D / V) - 10 lg (1 + (3 f D / V)^2) + 42 dB, V the wind
 * and D the size of what stands in it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirWindNoise, lrg_air_wind_noise, LRG, AIR_WIND_NOISE, LrgAudioEffect)

/**
 * lrg_air_wind_noise_new:
 * @diameter: metres: 0.09 for a foam ball, 0.18 for a head, 0.03 for a small
 *   recorder
 *
 * Returns: (transfer full): a new #LrgAirWindNoise in the calm
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirWindNoise * lrg_air_wind_noise_new (gfloat diameter);

/**
 * lrg_air_wind_noise_set_speed:
 * @self: an #LrgAirWindNoise
 * @speed: m/s of the air against it
 *
 * The wind, from any thread and as often as it changes.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wind_noise_set_speed (LrgAirWindNoise *self,
                                   gfloat           speed);

/**
 * lrg_air_wind_noise_set_diameter:
 * @self: an #LrgAirWindNoise
 * @diameter: metres
 *
 * What stands in the wind, from any thread.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_wind_noise_set_diameter (LrgAirWindNoise *self,
                                      gfloat           diameter);

/**
 * lrg_air_wind_noise_get_level:
 * @speed: m/s
 * @diameter: metres
 * @frequency: the middle of a third of an octave, in Hz
 *
 * Returns: the sound pressure level in it, in dB
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_wind_noise_get_level (gdouble speed,
                                      gdouble diameter,
                                      gdouble frequency);

G_END_DECLS
