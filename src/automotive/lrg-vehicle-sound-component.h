/* lrg-vehicle-sound-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgVehicleSoundComponent: a vehicle of a level is heard.
 *
 * docs/modules/automotive/sound.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-combustion-sound.h"

G_BEGIN_DECLS

/**
 * LRG_VEHICLE_SOUND_TIRES:
 *
 * The most sounds that the tires of a vehicle have together.
 *
 * Since: 0.46
 */
#define LRG_VEHICLE_SOUND_TIRES 16

typedef struct _LrgVehicleSoundReading     LrgVehicleSoundReading;
typedef struct _LrgVehicleSoundTireReading LrgVehicleSoundTireReading;

/**
 * LrgVehicleSoundReading:
 * @rpm: of the engine
 * @load: -1 to 1, as lrg_combustion_sound_set() takes it
 * @running: whether it fires
 * @boost: bar that its turbocharger gives
 * @motor_rpm: of the electric motor; 0 without one
 * @motor_load: its torque as a share of the most it has, less than nothing when it brakes
 * @wind: m/s of the air past the body
 * @n_tires: how many sounds the tires have
 * @n_playing: how many sounds are heard in the level: engine, electric motor,
 *   tires, wind, horn and the relay of the indicators
 *
 * What an #LrgVehicleSoundComponent last gave its sounds.
 *
 * Since: 0.46
 */
struct _LrgVehicleSoundReading
{
	gfloat   rpm;
	gfloat   load;
	gboolean running;
	gfloat   boost;
	gfloat   motor_rpm;
	gfloat   motor_load;
	gfloat   wind;
	guint    n_tires;
	guint    n_playing;
};

/**
 * LrgVehicleSoundTireReading:
 * @position: (array fixed-size=3): m, where it is in the world
 * @speed: m/s that it rolls with
 * @slide: m/s that it slides with
 * @load: N on its tires together
 * @roughness: of the ground, as lrg_tire_sound_set_ground() takes it
 * @looseness: of the ground
 * @wetness: of the ground
 *
 * What an #LrgVehicleSoundComponent last gave the sound of some tires.
 *
 * Since: 0.46
 */
struct _LrgVehicleSoundTireReading
{
	gfloat position[3];
	gfloat speed;
	gfloat slide;
	gfloat load;
	gfloat roughness;
	gfloat looseness;
	gfloat wetness;
};

#define LRG_TYPE_VEHICLE_SOUND_COMPONENT (lrg_vehicle_sound_component_get_type ())

/**
 * LrgVehicleSoundComponent:
 *
 * `vehicle-sound3d` in levels, on the entity of a #LrgMotorVehicleComponent or on one
 * below it. It plays the engine with its exhaust, the electric motor, the tires, the
 * wind, the horn and the relay of the indicators through the `air-sound3d` of the level, as an #LrgCombustionSound, an
 * #LrgTractionSound, some #LrgTireSound and two #LrgCarSound. Without an `air-sound3d` it
 * is silent. It never changes what the vehicle does.
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVehicleSoundComponent, lrg_vehicle_sound_component, LRG, VEHICLE_SOUND_COMPONENT, LrgComponent)

/**
 * lrg_vehicle_sound_component_new:
 *
 * Returns: (transfer full): a new #LrgVehicleSoundComponent
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
LrgVehicleSoundComponent * lrg_vehicle_sound_component_new (void);

/**
 * lrg_vehicle_sound_component_read:
 * @self: an #LrgVehicleSoundComponent
 * @out: (out caller-allocates): what it last gave its sounds
 *
 * Works without an `air-sound3d` and without an audio device too: @n_playing is 0 then.
 *
 * Returns: %FALSE while there is no vehicle; @out is zero then
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_sound_component_read (LrgVehicleSoundComponent *self,
                                           LrgVehicleSoundReading   *out);

/**
 * lrg_vehicle_sound_component_read_tire:
 * @self: an #LrgVehicleSoundComponent
 * @index: less than @n_tires of #LrgVehicleSoundReading; from front to back, left before right
 * @out: (out caller-allocates): what it last gave that sound
 *
 * Returns: %FALSE when there is none
 *
 * Since: 0.46
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_vehicle_sound_component_read_tire (LrgVehicleSoundComponent   *self,
                                                guint                       index,
                                                LrgVehicleSoundTireReading *out);

G_END_DECLS
