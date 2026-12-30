/* lrg-track-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTrackSound: the clank of a crawler track.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

#define LRG_TYPE_TRACK_SOUND (lrg_track_sound_get_type ())

/**
 * LrgTrackSound:
 *
 * One chain of steel shoes. Each shoe strikes the sprocket as it is taken along and the
 * ground as it is laid down, and rings by the shapes that a plate can swing in. No two
 * shoes are quite alike, so the beat limps, and does so again each time the chain has gone
 * round. The rollers rattle over the joints, the weight on them rumbles, and dry pins
 * squeak, most of all when the track is dragged sideways in a turn.
 *
 * It is an #LrgAudioSource of pascal at 1 m. All that is set may be set from any
 * thread and as often as it changes; rendering allocates nothing and waits for nobody.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTrackSound, lrg_track_sound, LRG, TRACK_SOUND, GObject)

/**
 * lrg_track_sound_new:
 * @rate: samples a second, those of the mixer that plays it
 * @seed: the same seed gives the same sound; another one has other shoes
 *
 * A chain of 40 shoes, 0.56 m wide and 0.2 m apart, on hard ground. It stands.
 *
 * Returns: (transfer full): a new #LrgTrackSound
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgTrackSound * lrg_track_sound_new (guint   rate,
                                     guint32 seed);

/**
 * lrg_track_sound_set_chain:
 * @self: an #LrgTrackSound
 * @pitch: m from shoe to shoe, 0.02 to 1
 * @width: m of a shoe across, 0.05 to 3; a wider one rings lower
 * @shoes: how many go round, 2 to 200
 *
 * What chain it is.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_track_sound_set_chain (LrgTrackSound *self,
                                gfloat         pitch,
                                gfloat         width,
                                guint          shoes);

/**
 * lrg_track_sound_set_ground:
 * @self: an #LrgTrackSound
 * @hardness: 1 is concrete or rock, 0 soil that gives way
 *
 * What it is laid on. Soil takes the ring from the shoes and leaves a thud.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_track_sound_set_ground (LrgTrackSound *self,
                                 gfloat         hardness);

/**
 * lrg_track_sound_set:
 * @self: an #LrgTrackSound
 * @speed: m/s of the chain over its frame, in either direction
 * @load: N on this track; 0 while it is in the air
 * @slide: m/s that it is dragged sideways or spins
 *
 * What it does from now on. A chain that does not go round is silent.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
void lrg_track_sound_set (LrgTrackSound *self,
                          gfloat         speed,
                          gfloat         load,
                          gfloat         slide);

/**
 * lrg_track_sound_get_clank_frequency:
 * @self: an #LrgTrackSound
 *
 * Returns: Hz: how many shoes meet the sprocket each second at the speed that was set
 *   last; as many meet the ground
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_track_sound_get_clank_frequency (LrgTrackSound *self);

G_END_DECLS
