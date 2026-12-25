/* lrg-ocean-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgOceanComponent ("ocean3d"): an #LrgOcean in a level: its height is the
 * entity's, its ground is the level's, its wind that of an air-flow3d, and the
 * bodies of the level float in it.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"
#include "../graphics/lrg-water-surface.h"
#include "../liquid/lrg-buoyancy.h"
#include "lrg-ocean.h"

G_BEGIN_DECLS

#define LRG_TYPE_OCEAN_COMPONENT (lrg_ocean_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgOceanComponent, lrg_ocean_component, LRG, OCEAN_COMPONENT, LrgComponent)

/**
 * lrg_ocean_component_new:
 *
 * Returns: (transfer full): a new #LrgOceanComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgOceanComponent * lrg_ocean_component_new (void);

/**
 * lrg_ocean_component_find:
 * @world: (nullable): an #LrgWorld3D
 *
 * Returns: (transfer none) (nullable): the ocean of a level, if it has one that is
 *   switched on
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgOceanComponent * lrg_ocean_component_find (LrgWorld3D *world);

/**
 * lrg_ocean_component_get_ocean:
 * @self: an #LrgOceanComponent
 *
 * The component sets it by its properties at the next step after one of them has
 * changed.
 *
 * Returns: (transfer none): the water
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgOcean * lrg_ocean_component_get_ocean (LrgOceanComponent *self);

/**
 * lrg_ocean_component_get_surface:
 * @self: an #LrgOceanComponent
 *
 * Returns: (transfer none): what draws it: colours, sky, reflections
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgWaterSurface * lrg_ocean_component_get_surface (LrgOceanComponent *self);

/**
 * lrg_ocean_component_get_buoyancy:
 * @self: an #LrgOceanComponent
 *
 * Returns: (transfer none) (nullable): what makes bodies float, shared by all the
 *   liquids of the level; %NULL before the first step
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgBuoyancy * lrg_ocean_component_get_buoyancy (LrgOceanComponent *self);

/**
 * lrg_ocean_component_set_focus:
 * @self: an #LrgOceanComponent
 * @point: (array fixed-size=3) (nullable): where wakes, surf and foam are worked
 *   out, or %NULL for around the camera
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_ocean_component_set_focus (LrgOceanComponent *self,
                                    const gfloat      *point);

G_END_DECLS
