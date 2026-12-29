/* lrg-tire-sound.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTireSound: a tire that rolls, slides, throws gravel, and the wind around a car.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../audio/lrg-audio-source.h"

G_BEGIN_DECLS

#define LRG_TYPE_TIRE_SOUND (lrg_tire_sound_get_type ())

/**
 * LrgTireSound:
 *
 * One tire on whatever it stands on: the rush of rolling, by octaves as it is measured
 * beside roads, the tone of its tread, the squeal of rubber that sticks and slips,
 * stones that fly, mud, snow and water.  With lrg_tire_sound_set_wind() also the wind
 * around the car; one of the four, or one of its own, is enough for that.
 *
 * It is an #LrgAudioSource of pascal at 1 m.  All that is set may be set from any
 * thread and as often as it changes; rendering allocates nothing and waits for nobody.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTireSound, lrg_tire_sound, LRG, TIRE_SOUND, GObject)

/**
 * lrg_tire_sound_new:
 * @rate: samples a second, those of the mixer that plays it
 * @seed: the same seed gives the same sound. Give each wheel its own
 *
 * A road tire of 0.32 m that stands on dry asphalt.
 *
 * Returns: (transfer full): a new #LrgTireSound
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgTireSound * lrg_tire_sound_new (guint   rate,
                                   guint32 seed);

/**
 * lrg_tire_sound_set_tire:
 * @self: an #LrgTireSound
 * @radius: metres, 0.1 to 2
 * @tread: 0 for a slick, 0.3 for a road tire, 1 for the lugs of a mud tire
 *
 * What tire it is: coarse tread hums louder and lower.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_sound_set_tire (LrgTireSound *self,
                              gfloat        radius,
                              gfloat        tread);

/**
 * lrg_tire_sound_set_ground:
 * @self: an #LrgTireSound
 * @roughness: 0 for polished concrete, 0.3 for asphalt, 1 for coarse stones
 * @looseness: 0 for what holds together to 1 for what gives way
 * @wetness: 0 for dry to 1 for a film of water or mud that is all water
 *
 * What it stands on. Loose and rough is gravel, loose and smooth is sand or snow, and
 * mud when it is wet.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_sound_set_ground (LrgTireSound *self,
                                gfloat        roughness,
                                gfloat        looseness,
                                gfloat        wetness);

/**
 * lrg_tire_sound_set:
 * @self: an #LrgTireSound
 * @speed: m/s of the wheel's place over the ground
 * @slide: m/s of the rubber against the ground, in any direction: spinning, locked or
 *   sideways
 * @load: N on it, 0 while it is in the air
 *
 * What it does from now on. On hard dry ground it begins to squeal between 0.5 and
 * 1 m/s of @slide.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_sound_set (LrgTireSound *self,
                         gfloat        speed,
                         gfloat        slide,
                         gfloat        load);

/**
 * lrg_tire_sound_set_wind:
 * @self: an #LrgTireSound
 * @speed: m/s of the air against the car, 0 for none
 * @drag_area: m2 its drag is reckoned with: 0.65 for a car, 6 for a truck
 *
 * The wind around the car, as heard 1 m beside it. What a microphone or an ear makes of
 * wind itself is an #LrgAirWindNoise.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
void lrg_tire_sound_set_wind (LrgTireSound *self,
                              gfloat        speed,
                              gfloat        drag_area);

/**
 * lrg_tire_sound_get_rolling_level:
 * @speed: m/s
 * @load: N on the tire
 *
 * What a tire of a car makes on dry asphalt by CNOSSOS-EU (Directive (EU) 2015/996,
 * table F-1), 1 m from it over hard ground: a quarter of a car, and 3 dB more for twice
 * the 4000 N.
 *
 * Returns: dB without weighting, 0 for one that stands or hangs
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_tire_sound_get_rolling_level (gfloat speed,
                                         gfloat load);

/**
 * lrg_tire_sound_get_squeal:
 * @slide: m/s of the rubber against the ground
 * @load: N on the tire
 * @looseness: of the ground, 0 to 1
 * @wetness: of the ground, 0 to 1
 *
 * How much of a squeal there is, for a game that wants to show it as well.
 *
 * Returns: 0 for none to 1
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_tire_sound_get_squeal (gfloat slide,
                                  gfloat load,
                                  gfloat looseness,
                                  gfloat wetness);

G_END_DECLS
