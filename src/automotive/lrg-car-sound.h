/* lrg-car-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCarSound: a horn of two tones, and the relay of the indicators.
 *
 * docs/modules/automotive/electrics.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-version.h"
#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

#define LRG_TYPE_CAR_SOUND (lrg_car_sound_get_type ())

/**
 * LrgCarSound:
 *
 * An electric horn: two discs that a magnet makes knock, a third apart, with overtones up
 * to where the ear is keenest. With less than its volts it is weaker and a little lower.
 * And the click of a small relay, as it closes and as it opens. A vehicle plays them at two
 * places, as two of these.
 *
 * It is an #LrgAudioSource of pascal at 1 m. All that is set may be set from any thread;
 * rendering allocates nothing and waits for nobody.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCarSound, lrg_car_sound, LRG, CAR_SOUND, GObject)

/**
 * lrg_car_sound_new:
 * @rate: samples a second, those of the mixer that plays it
 * @seed: the same seed gives the same sound
 *
 * A horn of 400 and 500 Hz that is silent.
 *
 * Returns: (transfer full): a new #LrgCarSound
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgCarSound * lrg_car_sound_new (guint   rate,
                                 guint32 seed);

/**
 * lrg_car_sound_set_pitch:
 * @self: an #LrgCarSound
 * @hertz: of the lower tone, 50 to 1000: 400 for a car, 300 for a truck
 *
 * What horn it is.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_sound_set_pitch (LrgCarSound *self,
                              gfloat       hertz);

/**
 * lrg_car_sound_set_horn:
 * @self: an #LrgCarSound
 * @works: how well it works: 0 silent, 1 as made; as @lit of #LrgCarReading has it
 *
 * What the horn does from now on.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_sound_set_horn (LrgCarSound *self,
                             gfloat       works);

/**
 * lrg_car_sound_click:
 * @self: an #LrgCarSound
 * @closes: %TRUE when the relay closes, %FALSE when it opens
 *
 * One click. More than one of a kind within a millisecond or so are one.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_car_sound_click (LrgCarSound *self,
                          gboolean     closes);

G_END_DECLS
