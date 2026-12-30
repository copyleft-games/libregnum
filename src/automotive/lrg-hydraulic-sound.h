/* lrg-hydraulic-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHydraulicSound: the whine of the pump and the motors of a machine that works with oil.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

/**
 * LRG_HYDRAULIC_SOUND_MOTORS:
 *
 * How many motors an #LrgHydraulicSound has beside its pump: two for tracks, one for a
 * swing.
 *
 * Since: 0.47
 */
#define LRG_HYDRAULIC_SOUND_MOTORS 3

#define LRG_TYPE_HYDRAULIC_SOUND (lrg_hydraulic_sound_get_type ())

/**
 * LrgHydraulicSound:
 *
 * A pump with pistons in a ring, as diggers, loaders and presses have, and the motors that
 * its oil turns. Each piston that opens to the pressure gives a knock to the oil and the
 * housing; nine of them for each turn are a whine that rises with the speed and gets
 * louder with the pressure. To it come the rush of the oil and, when the relief valve
 * blows, a hiss.
 *
 * It is an #LrgAudioSource of pascal at 1 m. All that is set may be set from any
 * thread and as often as it changes; rendering allocates nothing and waits for nobody.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHydraulicSound, lrg_hydraulic_sound, LRG, HYDRAULIC_SOUND, GObject)

/**
 * lrg_hydraulic_sound_new:
 * @rate: samples a second, those of the mixer that plays it
 * @seed: the same seed gives the same sound; another one rings a little apart
 *
 * A pump of 100 kW with nine pistons, that stands.
 *
 * Returns: (transfer full): a new #LrgHydraulicSound
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgHydraulicSound * lrg_hydraulic_sound_new (guint   rate,
                                             guint32 seed);

/**
 * lrg_hydraulic_sound_set_pump:
 * @self: an #LrgHydraulicSound
 * @pistons: of the pump and of each motor, 3 to 15; nearly all have 7 or 9
 * @watts: the most that the pump takes, 1 to 10000000
 *
 * What pump it is.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_hydraulic_sound_set_pump (LrgHydraulicSound *self,
                                   guint              pistons,
                                   gfloat             watts);

/**
 * lrg_hydraulic_sound_set:
 * @self: an #LrgHydraulicSound
 * @rpm: how fast the pump is turned
 * @pressure: Pa that it pumps against
 * @relief: W that are lost in the relief valve, 0 while it is shut
 *
 * What the pump does from now on. One that stands is silent.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_hydraulic_sound_set (LrgHydraulicSound *self,
                              gfloat             rpm,
                              gfloat             pressure,
                              gfloat             relief);

/**
 * lrg_hydraulic_sound_set_motor:
 * @self: an #LrgHydraulicSound
 * @index: which one, less than %LRG_HYDRAULIC_SOUND_MOTORS
 * @rpm: how fast it turns, before any gear, in either direction
 * @watts: that it gives, or takes when it holds back
 *
 * What a motor does from now on.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_hydraulic_sound_set_motor (LrgHydraulicSound *self,
                                    guint              index,
                                    gfloat             rpm,
                                    gfloat             watts);

G_END_DECLS
