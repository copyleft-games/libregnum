/* lrg-ocean-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgOceanSound: what open water sounds like: waves that break far and wide, the
 * sea as it is heard under water, water that slaps a hull, somebody's breath and
 * the bubbles of it.  One object for each place it comes from.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

#define LRG_TYPE_OCEAN_SOUND (lrg_ocean_sound_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgOceanSound, lrg_ocean_sound, LRG, OCEAN_SOUND, GObject)

/**
 * lrg_ocean_sound_new:
 * @rate: samples a second
 * @seed: the same seed gives the same sound
 *
 * Silence.  It is an #LrgAudioSource of pascal at 1 m.
 *
 * Returns: (transfer full): a new #LrgOceanSound
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgOceanSound * lrg_ocean_sound_new (guint   rate,
                                     guint32 seed);

/**
 * lrg_ocean_sound_set_sea:
 * @self: an #LrgOceanSound
 * @wind: m/s, 0 for none
 * @below: as it is under water: Knudsen's noise of the sea (as Coates 1990 has
 *   it); above it is the hiss of whitecaps
 *
 * The sound of open water all around, in pascal where one is.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_sound_set_sea (LrgOceanSound *self,
                              gfloat         wind,
                              gboolean       below);

/**
 * lrg_ocean_sound_set_surf:
 * @self: an #LrgOceanSound
 * @watts: what breaks there (lrg_surf_get_breaking())
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_sound_set_surf (LrgOceanSound *self,
                               gfloat         watts);

/**
 * lrg_ocean_sound_slap:
 * @self: an #LrgOceanSound
 * @impulse: N s
 * @size: metres of what is hit
 *
 * Water hits a hull, or the other way round.  From one thread at a time.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_sound_slap (LrgOceanSound *self,
                           gfloat         impulse,
                           gfloat         size);

/**
 * lrg_ocean_sound_set_breath:
 * @self: an #LrgOceanSound
 * @flow: m3/s through the mouth; below 0 out
 * @bubbles: m3/s that go into the water as bubbles
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_sound_set_breath (LrgOceanSound *self,
                                 gfloat         flow,
                                 gfloat         bubbles);

/**
 * lrg_ocean_sound_render:
 * @self: an #LrgOceanSound
 * @out: (array length=n) (out caller-allocates): pascal; written over
 * @n: samples
 *
 * Neither waits nor allocates: it may be called on the audio thread.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_sound_render (LrgOceanSound *self,
                             gfloat        *out,
                             guint          n);

G_END_DECLS
