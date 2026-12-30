/* lrg-traction-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTractionSound: the whine of the electric motor that drives a car.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

#define LRG_TYPE_TRACTION_SOUND (lrg_traction_sound_get_type ())

/**
 * LrgTractionSound:
 *
 * An electric motor as cars have them: cooled by water, with magnets in its rotor, fed by
 * an inverter and with a gear of its own. What one hears are tones that rise and fall with
 * the rotor: its poles as they pull at the stator, and the teeth of the gear. They get
 * louder with the torque, also when it brakes. The inverter sings faintly around 10 kHz.
 * For a motor with a fan on the mains, as in a workshop, see #LrgMotorSound.
 *
 * It is an #LrgAudioSource of pascal at 1 m. All that is set may be set from any
 * thread and as often as it changes; rendering allocates nothing and waits for nobody.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTractionSound, lrg_traction_sound, LRG, TRACTION_SOUND, GObject)

/**
 * lrg_traction_sound_new:
 * @rate: samples a second, those of the mixer that plays it
 * @seed: the same seed gives the same sound; another one rings a little apart
 *
 * A motor of 100 kW with 4 pairs of poles and a gear, that stands.
 *
 * Returns: (transfer full): a new #LrgTractionSound
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgTractionSound * lrg_traction_sound_new (guint   rate,
                                           guint32 seed);

/**
 * lrg_traction_sound_set_motor:
 * @self: an #LrgTractionSound
 * @watts: the most that it gives, 1 to 10000000
 * @pole_pairs: 1 to 16; cars have 3 or 4
 * @teeth: of the gear on its rotor, 1 to 200; 0 when it has none of its own, as in a hybrid
 *
 * What motor it is.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_traction_sound_set_motor (LrgTractionSound *self,
                                   gfloat            watts,
                                   guint             pole_pairs,
                                   guint             teeth);

/**
 * lrg_traction_sound_set:
 * @self: an #LrgTractionSound
 * @rpm: how fast its rotor turns, in either direction
 * @load: its torque as a share of the most it has: -1 to 1, less than nothing when it brakes
 *
 * What it does from now on. One that stands is silent, whatever it pulls.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_traction_sound_set (LrgTractionSound *self,
                             gfloat            rpm,
                             gfloat            load);

G_END_DECLS
