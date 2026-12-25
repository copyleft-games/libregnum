/* lrg-weight-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgWeightComponent ("weight3d"): says what a thing is made of and answers what it
 * weighs and why.  Beside a rigid body and its colliders, and where #LrgWeightSettings
 * or its own switches say so, it gives the body that weight, lets it touch other such
 * things by their materials, lets its filling move and blows sound.  Without a switch
 * the body stays as it is without this.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-filling.h"
#include "lrg-handling.h"
#include "lrg-weight-settings.h"
#include "lrg-weight.h"

G_BEGIN_DECLS

#define LRG_TYPE_WEIGHT_COMPONENT (lrg_weight_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWeightComponent, lrg_weight_component, LRG, WEIGHT_COMPONENT, LrgComponent)

/**
 * lrg_weight_component_new:
 * @made_of: (nullable): layers from the outside in, see lrg_layers_new_from_text();
 *   one list for each collider with ";" between, the last one for all that follow
 *
 * Returns: (transfer full): a new #LrgWeightComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgWeightComponent * lrg_weight_component_new (const gchar *made_of);

/**
 * lrg_weight_component_get_weight:
 * @self: an #LrgWeightComponent
 *
 * Its parts are the colliders of the entity in their order.  What is changed in it
 * counts from the next step on; parts may be added to it, and are lost when the
 * colliders or #LrgWeightComponent:made-of change.
 *
 * Returns: (transfer none) (nullable): what it weighs, %NULL without an entity
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgWeight * lrg_weight_component_get_weight (LrgWeightComponent *self);

/**
 * lrg_weight_component_get_mass:
 * @self: an #LrgWeightComponent
 *
 * Returns: kg, all of it; the mass typed into the rigid body when there is one
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_weight_component_get_mass (LrgWeightComponent *self);

/**
 * lrg_weight_component_explain:
 * @self: an #LrgWeightComponent
 *
 * Returns: (transfer full): what it weighs and why, line by line, with warnings
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_weight_component_explain (LrgWeightComponent *self);

/**
 * lrg_weight_component_joins:
 * @self: an #LrgWeightComponent
 * @velocity: (array fixed-size=3): m/s in the world
 *
 * What the weight gains until the next step comes with this speed: rain, snow, a
 * load that is thrown on.  Without it, it has that of the thing.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_weight_component_joins (LrgWeightComponent *self,
                                 const gfloat       *velocity);

/**
 * lrg_weight_component_get_link:
 * @self: an #LrgWeightComponent
 *
 * Returns: (transfer none) (nullable): what holds body and weight together, %NULL
 *   while there is no body or its mass was typed in
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgWeightLink * lrg_weight_component_get_link (LrgWeightComponent *self);

/**
 * lrg_weight_component_get_handling:
 * @self: an #LrgWeightComponent
 * @direction: (array fixed-size=3): where it would be pushed to, in the world
 * @hands: how high above its foot, m
 * @friction_at_rest: between it and the floor, or less than 0 for that of its own
 *   material
 * @out: (out caller-allocates): what it takes
 *
 * Returns: %FALSE for something that weighs nothing
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_weight_component_get_handling (LrgWeightComponent *self,
                                            const gfloat       *direction,
                                            gdouble             hands,
                                            gdouble             friction_at_rest,
                                            LrgHandling        *out);

G_END_DECLS
