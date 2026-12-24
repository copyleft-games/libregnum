/* lrg-air-follow.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * How everything soft gets its wind from the air of a level instead of from
 * a setting of its own: cloth, grooms, leaves, billboards, grass, particles,
 * rain, snow, clouds and fire.  Nothing follows until it is asked to, and
 * then the settings it had come back when it stops.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../particles/lrg-particle-force.h"
#include "../destruction/lrg-fire-system.h"
#include "lrg-air-flow.h"

G_BEGIN_DECLS

/**
 * lrg_air_flow_lead:
 * @self: an #LrgAirFlow
 * @object: a component or thing with a wind of its own: #LrgClothComponent,
 *   #LrgCloth, #LrgGroomComponent, #LrgLandscapeComponent,
 *   #LrgParticleComponent, #LrgParticleSystem, #LrgGpuParticles,
 *   #LrgBillboardBatch, #LrgGrassField, #LrgWeather, #LrgWeatherManager,
 *   #LrgWeatherEffect, #LrgWetWeather, #LrgCloudLayer, #LrgVoxelWeatherFx,
 *   #LrgFoliage, #LrgFoliageComponent, #LrgWaterComponent or #LrgFireSystem
 * @point: (array fixed-size=3) (nullable): where the air is looked at for
 *   things that have no place (a batch of trees, the weather); %NULL for
 *   10 m over the ground.  Components know where they are, cloth and particles
 *   look for each of their points, clouds are looked at in 1000 m
 * @strength: 1 for the wind there is
 *
 * Makes a thing follow the air from now on.  It is looked after in each
 * lrg_air_flow_step(); the flow keeps only a weak reference.  Calling it again
 * changes @point and @strength.
 *
 * Returns: %FALSE for something that has no wind
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_flow_lead (LrgAirFlow   *self,
                            GObject      *object,
                            const gfloat *point,
                            gfloat        strength);

/**
 * lrg_air_flow_release:
 * @self: an #LrgAirFlow
 * @object: something that follows it
 *
 * Lets a thing go: it has the wind again that it had before.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_flow_release (LrgAirFlow *self,
                           GObject    *object);

/**
 * lrg_air_flow_add_fire:
 * @self: an #LrgAirFlow
 * @fire: a fire
 * @power: watts that go into the air for a watt of the fire's own grid.  0.2
 *   gives wood 200 kW for each half metre cell that burns, which is what a
 *   stack of it has; the grid burns in seconds what takes minutes, with a
 *   hundredth of the energy
 *
 * Joins a fire to the air: it takes oxygen from the room it burns in, gives it
 * heat, smoke and carbon dioxide, dies down when there is too little oxygen,
 * lights gas that can burn, and leans with the wind.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_flow_add_fire (LrgAirFlow    *self,
                            LrgFireSystem *fire,
                            gdouble        power);

#define LRG_TYPE_AIR_PARTICLE_FORCE (lrg_air_particle_force_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirParticleForce, lrg_air_particle_force, LRG, AIR_PARTICLE_FORCE, LrgParticleForce)

/**
 * lrg_air_particle_force_new:
 * @flow: the air
 * @response: how fast particles take on the speed of the air, 1/s: 10 for
 *   smoke and dust, 2 for leaves, 0.5 for drops and sparks
 *
 * A force for #LrgParticleSystem that carries each particle with the air where
 * it is.
 *
 * Returns: (transfer full): a new #LrgAirParticleForce
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirParticleForce * lrg_air_particle_force_new (LrgAirFlow *flow,
                                                  gfloat      response);

#define LRG_TYPE_AIR_FOLLOW_COMPONENT (lrg_air_follow_component_get_type ())

/**
 * LrgAirFollowComponent:
 *
 * A component (`air-follow3d` in levels): what is on its entity, and with
 * `children` on everything below it, follows the air of the level's
 * #LrgAirFlowComponent.  With `follow` off it stays out of the way where the
 * whole level follows.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirFollowComponent, lrg_air_follow_component, LRG, AIR_FOLLOW_COMPONENT, LrgComponent)

/**
 * lrg_air_follow_component_new:
 *
 * Returns: (transfer full): a new #LrgAirFollowComponent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAirFollowComponent * lrg_air_follow_component_new (void);

G_END_DECLS
