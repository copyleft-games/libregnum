/* lrg-liquid-renderer.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgLiquidRenderer: draws #LrgLiquidParticles as one smooth surface.  Every
 * particle is a small ball; their depths are smoothed on the screen, and what
 * is behind is seen through the liquid, bent and coloured by how much of it
 * lies in between.  LrgLiquidParticlesComponent does this in a world.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../graphics/lrg-light-set.h"
#include "lrg-liquid-particles.h"
#include "lrg-buoyancy.h"

G_BEGIN_DECLS

#define LRG_TYPE_LIQUID_RENDERER (lrg_liquid_renderer_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLiquidRenderer, lrg_liquid_renderer, LRG, LIQUID_RENDERER, GObject)

/**
 * lrg_liquid_renderer_new:
 *
 * Returns: (transfer full): a new #LrgLiquidRenderer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidRenderer * lrg_liquid_renderer_new (void);

/**
 * lrg_liquid_renderer_set_smoothing:
 * @self: an #LrgLiquidRenderer
 * @cells: how far depths are smoothed, in cells of the liquid; 2 at first, 0
 *   shows balls
 *
 * Weighs drops against sheets.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_renderer_set_smoothing (LrgLiquidRenderer *self,
                                        gfloat             cells);

/**
 * lrg_liquid_renderer_set_foam:
 * @self: an #LrgLiquidRenderer
 * @amount: how white fast spray is, 0 to 1; 0.5 at first
 *
 * Sets how much foam there is.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_renderer_set_foam (LrgLiquidRenderer *self,
                                   gfloat             amount);

/**
 * lrg_liquid_renderer_set_sun:
 * @self: an #LrgLiquidRenderer
 * @direction: (array fixed-size=3): the way its light goes
 *
 * Sets where the glint comes from.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_renderer_set_sun (LrgLiquidRenderer *self,
                                  const gfloat      *direction);

/**
 * lrg_liquid_renderer_draw:
 * @self: an #LrgLiquidRenderer
 * @particles: the liquid
 * @lights: (nullable): the lights of the scene, for its environment
 *
 * Draws the liquid into the frame, after everything solid, with the camera
 * that is set.
 *
 * Returns: %FALSE when nothing was drawn
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_liquid_renderer_draw (LrgLiquidRenderer  *self,
                                   LrgLiquidParticles *particles,
                                   LrgLightSet        *lights);

/**
 * lrg_liquid_renderer_release_gpu:
 * @self: an #LrgLiquidRenderer
 *
 * Gives back what it has on the graphics card; the next draw makes it anew.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_liquid_renderer_release_gpu (LrgLiquidRenderer *self);

#define LRG_TYPE_LIQUID_PARTICLES_COMPONENT (lrg_liquid_particles_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLiquidParticlesComponent, lrg_liquid_particles_component, LRG, LIQUID_PARTICLES_COMPONENT, LrgComponent)

/**
 * lrg_liquid_particles_component_new:
 * @particles: (nullable): liquid the game made, %NULL to make it from the
 *   properties
 *
 * Liquid in three dimensions in a box around an entity.  It has the walls of
 * the #LrgLiquidComponent whose box it is in, catches its falls, and gives
 * back what lands.
 *
 * Returns: (transfer full): a new #LrgLiquidParticlesComponent
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidParticlesComponent * lrg_liquid_particles_component_new (LrgLiquidParticles *particles);

/**
 * lrg_liquid_particles_component_get_particles:
 * @self: an #LrgLiquidParticlesComponent
 *
 * Returns: (transfer none) (nullable): the liquid, %NULL before the first
 *   update in a world
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidParticles * lrg_liquid_particles_component_get_particles (LrgLiquidParticlesComponent *self);

/**
 * lrg_liquid_particles_component_get_renderer:
 * @self: an #LrgLiquidParticlesComponent
 *
 * Returns: (transfer none): what draws it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgLiquidRenderer * lrg_liquid_particles_component_get_renderer (LrgLiquidParticlesComponent *self);

/**
 * lrg_liquid_particles_component_get_buoyancy:
 * @self: an #LrgLiquidParticlesComponent
 *
 * What lifts and carries bodies, shared by all liquids of the world, for its
 * signal #LrgBuoyancy::splash.
 *
 * Returns: (transfer none) (nullable): it, %NULL before the first update in a
 *   world with physics
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgBuoyancy * lrg_liquid_particles_component_get_buoyancy (LrgLiquidParticlesComponent *self);

G_END_DECLS
