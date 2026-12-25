/* lrg-air-surface-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirSurfaceComponent: what an entity is made of, for sound, heat and air.
 * It counts for the entity it sits on and everything below it, until another
 * one there says otherwise.  Without one the material is guessed from names.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../ecs/lrg-component.h"
#include "lrg-air-material.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_SURFACE_COMPONENT (lrg_air_surface_component_get_type ())

/**
 * LrgAirSurfaceComponent:
 *
 * A component (`air-surface3d` in levels) with two properties: `material`, a
 * preset of #LrgAirMaterial, and `solid`, whether the air sees the entity at
 * all.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirSurfaceComponent, lrg_air_surface_component, LRG, AIR_SURFACE_COMPONENT, LrgComponent)

/**
 * lrg_air_surface_component_new:
 * @material: (nullable): a preset of #LrgAirMaterial, or %NULL to guess
 *
 * Returns: (transfer full): a new #LrgAirSurfaceComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirSurfaceComponent * lrg_air_surface_component_new (const gchar *material);

/**
 * lrg_air_surface_component_set_custom:
 * @self: an #LrgAirSurfaceComponent
 * @material: (nullable): a material of the game's own, instead of a preset
 *
 * Gives the entity a material that is not in the table.  When it got other
 * numbers, set it again: that is what the grid looks at.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_surface_component_set_custom (LrgAirSurfaceComponent *self,
                                           LrgAirMaterial         *material);

/**
 * lrg_air_surface_component_ref_material:
 * @self: an #LrgAirSurfaceComponent
 *
 * Returns: (transfer full) (nullable): the material it stands for, %NULL to
 *   guess
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgAirMaterial * lrg_air_surface_component_ref_material (LrgAirSurfaceComponent *self);

/**
 * lrg_air_surface_component_get_solid:
 * @self: an #LrgAirSurfaceComponent
 *
 * Returns: whether the air sees the entity
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_air_surface_component_get_solid (LrgAirSurfaceComponent *self);

/**
 * lrg_air_surface_component_set_solid:
 * @self: an #LrgAirSurfaceComponent
 * @solid: %FALSE for something air passes through: leaves, a banner, a ghost
 *
 * Sets #LrgAirSurfaceComponent:solid.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_surface_component_set_solid (LrgAirSurfaceComponent *self,
                                          gboolean                solid);

G_END_DECLS
