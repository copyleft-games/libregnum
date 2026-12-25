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
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirSoundComponent, lrg_air_sound_component, LRG, AIR_SOUND_COMPONENT, LrgComponent)

/**
 * lrg_air_sound_component_new:
 *
 * Returns: (transfer full): a new #LrgAirSoundComponent
 *
 * Since: 0.36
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
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirSoundComponent * lrg_air_sound_component_find (LrgWorld3D *world);

/**
 * lrg_air_sound_component_get_sound:
 * @self: an #LrgAirSoundComponent
 *
 * Its ear is the component's: set #LrgAirSoundComponent:microphone or
 * #LrgAirSoundComponent:full-scale, not lrg_air_sound_set_ear_func().  While
 * the component is disabled it takes no sounds: playing one gives 0.
 *
 * Returns: (transfer none): the system that plays, for sounds from code
 *
 * Since: 0.36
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
 * Since: 0.36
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
 * Since: 0.36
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
 * Sets where the sound goes.  When its rate is not 48000 the sound is converted
 * to it.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_sound_component_set_mixer (LrgAirSoundComponent *self,
                                        LrgAudioMixer        *mixer);

/**
 * lrg_air_sound_component_bake:
 * @self: an #LrgAirSoundComponent in a world
 * @path: (nullable) (type filename): the file, %NULL for
 *   #LrgAirSoundComponent:responses-path
 * @level: of the grid: 0 for cells of #LrgAirSoundComponent:cell, 1 for
 *   twice as large ones
 * @seconds: length of the responses; 0.8 is right for a flat
 * @backend: where to run the waves
 * @compute: (nullable): the graphics card to use
 * @progress: (scope call) (nullable): told after each place, and can stop it
 * @user_data: for @progress
 * @error: return location for a #GError
 *
 * Bakes the level as it is now: places in every room and at every opening, the
 * responses between them, all into the file the level names, and plays with
 * them from now on.  When the file is there already what it knows is not done
 * again, so a bake that was stopped goes on, and one with the doors shut adds
 * to one with them open.  What was done is saved also when it is stopped.
 *
 * Returns: whether all of it is done and saved
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_sound_component_bake (LrgAirSoundComponent  *self,
                                       const gchar           *path,
                                       guint                  level,
                                       gfloat                 seconds,
                                       LrgAirBackend          backend,
                                       LrgGpuCompute         *compute,
                                       LrgAirBakeProgress     progress,
                                       gpointer               user_data,
                                       GError               **error);

G_END_DECLS
