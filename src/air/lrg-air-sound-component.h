/* lrg-air-sound-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSoundComponent: gives a level air that carries sound.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../audio/lrg-audio-mixer.h"
#include "../ecs/lrg-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-air-grid.h"
#include "lrg-air-sound.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_SOUND_COMPONENT (lrg_air_sound_component_get_type ())

/**
 * LrgAirSoundComponent:
 *
 * A component (`air-sound3d` in levels), one for a level, on an entity in its
 * middle.  It keeps an #LrgAirGrid of the space around the entity, follows
 * the world with it, and owns the #LrgAirSound that sources with
 * #LrgAudioSourceComponent:air-level play through.  The listener is the
 * world's (lrg_world3d_get_audio_listener()), else its active camera.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirSoundComponent, lrg_air_sound_component, LRG, AIR_SOUND_COMPONENT, LrgComponent)

/**
 * lrg_air_sound_component_new:
 *
 * Returns: (transfer full): a new #LrgAirSoundComponent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirSoundComponent * lrg_air_sound_component_new (void);

/**
 * lrg_air_sound_component_find:
 * @world: a world
 *
 * Returns: (transfer none) (nullable): the component that carries the sound of
 *   @world, %NULL without one
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirSoundComponent * lrg_air_sound_component_find (LrgWorld3D *world);

/**
 * lrg_air_sound_component_get_sound:
 * @self: an #LrgAirSoundComponent
 *
 * Returns: (transfer none): the system that plays, for sounds from code
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirSound * lrg_air_sound_component_get_sound (LrgAirSoundComponent *self);

/**
 * lrg_air_sound_component_get_grid:
 * @self: an #LrgAirSoundComponent
 *
 * Returns: (transfer none) (nullable): the grid, %NULL until the component is
 *   in a world and lrg_air_sound_component_sync() was called or a frame has
 *   passed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirGrid * lrg_air_sound_component_get_grid (LrgAirSoundComponent *self);

/**
 * lrg_air_sound_component_sync:
 * @self: an #LrgAirSoundComponent
 *
 * Brings grid, listener and sounds up to date with the world, as every late
 * update does.  The first call makes the grid: call it while a level loads.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_component_sync (LrgAirSoundComponent *self);

/**
 * lrg_air_sound_component_set_mixer:
 * @self: an #LrgAirSoundComponent
 * @mixer: (nullable): the mixer it plays into, on
 *   #LrgAirSoundComponent:bus; %NULL for the one of the default
 *   #LrgAudioManager
 *
 * Sets where the sound goes.  Its rate has to be #LrgAirSoundComponent:rate.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_component_set_mixer (LrgAirSoundComponent *self,
                                        LrgAudioMixer        *mixer);

G_END_DECLS
