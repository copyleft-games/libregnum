/* lrg-motor-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMotorSound: how an electric motor sounds.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

#define LRG_TYPE_MOTOR_SOUND (lrg_motor_sound_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMotorSound, lrg_motor_sound, LRG, MOTOR_SOUND, GObject)

/**
 * lrg_motor_sound_new:
 * @rate: samples a second
 * @seed: the same seed gives the same sound
 *
 * Silence. It is an #LrgAudioSource of pascal at 1 m.
 *
 * Returns: (transfer full): a new #LrgMotorSound
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgMotorSound * lrg_motor_sound_new (guint   rate,
                                     guint32 seed);

/**
 * lrg_motor_sound_set:
 * @self: an #LrgMotorSound
 * @watts: that it is made for
 * @rpm: how fast it turns
 * @load: its current as a share of that it is made for
 * @hertz: of its supply, 0 for direct current
 *
 * What is to be heard from now on: the fan's rush and the whine of the slots by the
 * speed, the hum at twice the mains by the current. From any thread.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_sound_set (LrgMotorSound *self,
                          gfloat         watts,
                          gfloat         rpm,
                          gfloat         load,
                          gfloat         hertz);

/**
 * lrg_motor_sound_get_level:
 * @watts: that a motor is made for
 * @rpm: how fast it turns
 *
 * What is measured 1 m from a closed motor with a fan of its own (Bies and Hansen,
 * "Engineering Noise Control").
 *
 * Returns: dB(A), 0 for one that stands
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_motor_sound_get_level (gfloat watts,
                                  gfloat rpm);

G_END_DECLS
