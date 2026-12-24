/* lrg-air-sound-bus.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSoundBus: where everything in a level that makes a sound hands it on.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-air-pulse.h"
#include "lrg-air-free-field.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_SOUND_BUS (lrg_air_sound_bus_get_type ())

/**
 * LrgAirSoundBus:
 *
 * Guns, contacts and blasts emit #LrgAirPulse objects here; whatever carries
 * sound listens to #LrgAirSoundBus::sound.  A level has one
 * (lrg_air_sound_bus_get()).  Times are those of the level's fixed clock
 * (lrg_world3d_get_fixed_time()).
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirSoundBus, lrg_air_sound_bus, LRG, AIR_SOUND_BUS, GObject)

/**
 * lrg_air_sound_bus_new:
 *
 * Returns: (transfer full): a bus of its own
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirSoundBus * lrg_air_sound_bus_new (void);

/**
 * lrg_air_sound_bus_get:
 * @world: a level
 *
 * Returns: (transfer none): the bus of @world, made when first asked for
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirSoundBus * lrg_air_sound_bus_get (LrgWorld3D *world);

/**
 * lrg_air_sound_bus_emit:
 * @self: an #LrgAirSoundBus
 * @sound: a sound
 *
 * Hands a sound on.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_bus_emit (LrgAirSoundBus *self,
                             LrgAirPulse    *sound);

/**
 * lrg_air_sound_bus_set_listener:
 * @self: an #LrgAirSoundBus
 * @position: (array fixed-size=3) (nullable): where the player's ears are;
 *   %NULL for nowhere
 *
 * The crack of a bullet comes from another place for every listener, so guns
 * have to know where that is.  Without one there are no cracks.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_bus_set_listener (LrgAirSoundBus *self,
                                     const gfloat   *position);

/**
 * lrg_air_sound_bus_get_listener:
 * @self: an #LrgAirSoundBus
 * @out_position: (out caller-allocates) (array fixed-size=3): where
 *
 * Returns: %FALSE without a listener
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_sound_bus_get_listener (LrgAirSoundBus *self,
                                         gfloat         *out_position);

/**
 * lrg_air_sound_bus_set_field:
 * @self: an #LrgAirSoundBus
 * @field: (nullable): plays every sound, over open ground
 *
 * The simplest way to hear a level: @field, then an #LrgAirMicrophone, in an
 * #LrgAudioEffectChain.  Its listener follows that of the bus.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_bus_set_field (LrgAirSoundBus  *self,
                                  LrgAirFreeField *field);

G_END_DECLS
