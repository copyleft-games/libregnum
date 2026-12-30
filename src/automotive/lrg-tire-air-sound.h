/* lrg-tire-air-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTireAirSound: the hiss of a tire that loses air, and the bang of one that bursts.
 *
 * docs/modules/automotive/tire-air.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

#define LRG_TYPE_TIRE_AIR_SOUND (lrg_tire_air_sound_get_type ())

/**
 * LrgTireAirSound:
 *
 * Air that comes out of a tire, slowly or all at once.
 *
 * It is an #LrgAudioSource of pascal at 1 m.  All that is set may be set from any
 * thread and as often as it changes; rendering allocates nothing and waits for nobody.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTireAirSound, lrg_tire_air_sound, LRG, TIRE_AIR_SOUND, GObject)

/**
 * lrg_tire_air_sound_new:
 * @rate: Hz that it will be rendered at
 * @seed: of its noise
 *
 * Returns: (transfer full): a new #LrgTireAirSound, silent
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgTireAirSound * lrg_tire_air_sound_new (guint   rate,
                                          guint32 seed);

/**
 * lrg_tire_air_sound_set:
 * @self: an #LrgTireAirSound
 * @leaving: kg/s that blow out, as #LrgTireAirOutput.leaving has it
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_air_sound_set (LrgTireAirSound *self,
                             gfloat           leaving);

/**
 * lrg_tire_air_sound_bang:
 * @self: an #LrgTireAirSound
 * @joules: pressure times volume of what was in it: 7000 for a car, 100000 for a truck
 *
 * It bursts now.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_air_sound_bang (LrgTireAirSound *self,
                              gfloat           joules);

G_END_DECLS
