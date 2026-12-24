/* lrg-air-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirComponent: the air of a level as one switch: sound that travels, wind
 * and gas, smoke, all on one grid, by quality and within a budget.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-air-flow-component.h"
#include "lrg-air-sound-component.h"

G_BEGIN_DECLS

/**
 * LrgAirQuality:
 * @LRG_AIR_QUALITY_OFF: no air at all
 * @LRG_AIR_QUALITY_LOW: cells of 25 cm, sound by ways and coarse waves, wind
 *   and gas in rooms, no smoke
 * @LRG_AIR_QUALITY_MEDIUM: cells of 12.5 cm, smoke in cells of 25 cm
 * @LRG_AIR_QUALITY_HIGH: finer waves, smoke in cells of 12.5 cm
 * @LRG_AIR_QUALITY_ULTRA: more of both, further around
 *
 * How much is worked out.
 *
 * Since: 0.35
 */
typedef enum
{
	LRG_AIR_QUALITY_OFF,
	LRG_AIR_QUALITY_LOW,
	LRG_AIR_QUALITY_MEDIUM,
	LRG_AIR_QUALITY_HIGH,
	LRG_AIR_QUALITY_ULTRA
} LrgAirQuality;

LRG_AVAILABLE_IN_ALL
GType lrg_air_quality_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AIR_QUALITY (lrg_air_quality_get_type ())

#define LRG_TYPE_AIR_COMPONENT (lrg_air_component_get_type ())

/**
 * LrgAirComponent:
 *
 * `air3d` in levels.  Its entity stands in the middle of the bottom of the
 * place that has air.  While #LrgAirComponent:quality is off, as it is at first,
 * nothing happens.  Otherwise it gives its entity an #LrgAirSoundComponent and an
 * #LrgAirFlowComponent, unless the level has some, and everything in the level
 * that asks for an #LrgAirGrid gets the same one: guns, charges, panes, smoke,
 * wind and sound.  Liquids keep one of their own, for deep liquid is a floor to
 * the air but not to itself.
 *
 * It is an #LrgSaveable: the air in rooms, panes that broke and liquid on
 * floors go into a saved game.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirComponent, lrg_air_component, LRG, AIR_COMPONENT, LrgComponent)

/**
 * lrg_air_component_new:
 * @quality: how much is worked out
 *
 * Returns: (transfer full): a new #LrgAirComponent
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirComponent * lrg_air_component_new (LrgAirQuality quality);

/**
 * lrg_air_component_find:
 * @world: a level
 *
 * One of them runs at a time: the first that is enabled and has a quality.
 *
 * Returns: (transfer none) (nullable): the first one that is in it
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirComponent * lrg_air_component_find (LrgWorld3D *world);

/**
 * lrg_air_component_prepare:
 * @self: an #LrgAirComponent in a level
 *
 * Reads the level now, a second or more for large ones, and starts the smoke,
 * and not in the first frame.  Call it while the level loads.
 *
 * Returns: whether there is air
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_component_prepare (LrgAirComponent *self);

/**
 * lrg_air_component_get_sound_component:
 * @self: an #LrgAirComponent
 *
 * Returns: (transfer none) (nullable): what carries the sound
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirSoundComponent * lrg_air_component_get_sound_component (LrgAirComponent *self);

/**
 * lrg_air_component_get_flow_component:
 * @self: an #LrgAirComponent
 *
 * Returns: (transfer none) (nullable): wind, gas and smoke
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirFlowComponent * lrg_air_component_get_flow_component (LrgAirComponent *self);

/**
 * lrg_air_component_set_offline:
 * @self: an #LrgAirComponent
 * @offline: whether nothing is left out
 *
 * For films: every frame waits for all of its sound, wind and smoke, whatever
 * the budget, and comes out the same each time.  Render the sound of a frame
 * after its lrg_world3d_step() with lrg_audio_source_render() of the
 * #LrgAirSound.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_component_set_offline (LrgAirComponent *self,
                                    gboolean         offline);

/**
 * lrg_air_component_get_cost:
 * @self: an #LrgAirComponent
 * @out_grid: (out) (optional): looking at what changed
 * @out_flow: (out) (optional): rooms, wind and bodies
 * @out_smoke: (out) (optional): the box of detailed air
 * @out_sound: (out) (optional): handing over to the threads of the sound
 *
 * What it costs the thread of the game, in milliseconds a frame, a mean over the
 * last half second.  Threads of its own and the graphics card are not in it.
 *
 * Returns: the sum
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_component_get_cost (LrgAirComponent *self,
                                    gdouble         *out_grid,
                                    gdouble         *out_flow,
                                    gdouble         *out_smoke,
                                    gdouble         *out_sound);

/**
 * lrg_air_component_get_thrift:
 * @self: an #LrgAirComponent
 *
 * Returns: how much is left out to stay within #LrgAirComponent:budget: 0 for
 *   nothing, 3 at most
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
guint lrg_air_component_get_thrift (LrgAirComponent *self);

G_END_DECLS
