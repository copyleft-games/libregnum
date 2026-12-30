/* lrg-muffled-sound.h - a sound behind a wall that lets the low through
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

#define LRG_TYPE_MUFFLED_SOUND (lrg_muffled_sound_get_type ())
G_GNUC_INTERNAL
G_DECLARE_FINAL_TYPE (LrgMuffledSound, lrg_muffled_sound, LRG, MUFFLED_SOUND, GObject)

/* @behind is what sounds; it is kept.  Nothing is taken away until it is told to. */
G_GNUC_INTERNAL LrgMuffledSound *_lrg_muffled_sound_new (LrgAudioSource *behind);

/* @loss: dB that are gone at 500 Hz, 6 fewer for each octave below and 6 more above, as with
 * a panel by its mass; 0: it is not muffled.  From any thread; it takes a moment. */
G_GNUC_INTERNAL void _lrg_muffled_sound_set_loss (LrgMuffledSound *self,
                                                  gfloat           loss);

G_END_DECLS
