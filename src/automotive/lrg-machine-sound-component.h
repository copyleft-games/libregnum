/* lrg-machine-sound-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMachineSoundComponent: a machine on tracks in a level is heard.
 *
 * docs/modules/automotive/sound.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

typedef struct _LrgMachineSoundReading      LrgMachineSoundReading;
typedef struct _LrgMachineSoundTrackReading LrgMachineSoundTrackReading;

/**
 * LrgMachineSoundReading:
 * @rpm: of the engine
 * @load: 0 to 1, what is asked of the engine as a share of its power
 * @running: whether the engine fires
 * @idles: whether it was let fall back because nobody moved a lever
 * @tracks: W that the tracks take
 * @pump: W that the pump takes
 * @pressure: Pa that the pump works against
 * @relief: W that are lost in the relief valve, which hisses
 * @n_tracks: 2, or 0 without tracks
 * @n_playing: how many sounds are heard in the level: engine, oil and tracks
 *
 * What an #LrgMachineSoundComponent last gave its sounds.
 *
 * Since: 0.47
 */
struct _LrgMachineSoundReading
{
	gfloat   rpm;
	gfloat   load;
	gboolean running;
	gboolean idles;
	gfloat   tracks;
	gfloat   pump;
	gfloat   pressure;
	gfloat   relief;
	guint    n_tracks;
	guint    n_playing;
};

/**
 * LrgMachineSoundTrackReading:
 * @position: (array fixed-size=3): m, where it is in the world
 * @speed: m/s of the chain
 * @slide: m/s that it is dragged sideways or spins
 * @load: N on it
 * @hardness: of the ground below it: 1 is hard, 0 is soil
 * @clanks: how many shoes meet the sprocket each second
 *
 * What an #LrgMachineSoundComponent last gave the sound of a track.
 *
 * Since: 0.47
 */
struct _LrgMachineSoundTrackReading
{
	gfloat position[3];
	gfloat speed;
	gfloat slide;
	gfloat load;
	gfloat hardness;
	gfloat clanks;
};

#define LRG_TYPE_MACHINE_SOUND_COMPONENT (lrg_machine_sound_component_get_type ())

/**
 * LrgMachineSoundComponent:
 *
 * `machine-sound3d` in levels, on the entity of an #LrgTrackDriveComponent or an
 * #LrgHydraulicsComponent, above or below it. It plays the diesel, the pump with the
 * motors that it feeds, and each track through the `air-sound3d` of the level, as an
 * #LrgCombustionSound, an #LrgHydraulicSound and two #LrgTrackSound. Without an
 * `air-sound3d` it is silent. It never changes what the machine does.
 *
 * Neither tracks nor hydraulics know an engine: this one is worked out here, to be heard.
 * It is held at its working speed by a governor, gives way a little under load, and falls
 * back to idle when no lever was moved for a while.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMachineSoundComponent, lrg_machine_sound_component, LRG, MACHINE_SOUND_COMPONENT, LrgComponent)

/**
 * lrg_machine_sound_component_new:
 *
 * Returns: (transfer full): a new #LrgMachineSoundComponent
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgMachineSoundComponent * lrg_machine_sound_component_new (void);

/**
 * lrg_machine_sound_component_read:
 * @self: an #LrgMachineSoundComponent
 * @out: (out caller-allocates): what it last gave its sounds
 *
 * Works without an `air-sound3d` and without an audio device too: @n_playing is 0 then.
 *
 * Returns: %FALSE while there is no machine; @out is zero then
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_machine_sound_component_read (LrgMachineSoundComponent *self,
                                           LrgMachineSoundReading   *out);

/**
 * lrg_machine_sound_component_read_track:
 * @self: an #LrgMachineSoundComponent
 * @side: 0 is left, 1 right
 * @out: (out caller-allocates): what it last gave that sound
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_machine_sound_component_read_track (LrgMachineSoundComponent    *self,
                                                 guint                        side,
                                                 LrgMachineSoundTrackReading *out);

G_END_DECLS
