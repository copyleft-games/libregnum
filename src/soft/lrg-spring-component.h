/* lrg-spring-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSpringComponent: a coil, leaf or torsion spring between two bodies.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../substance/lrg-stuff.h"
#include "lrg-soft-spring.h"

G_BEGIN_DECLS

#define LRG_TYPE_SPRING_COMPONENT (lrg_spring_component_get_type ())

/**
 * LrgSpringComponent:
 *
 * `spring3d` in levels: an #LrgSoftSpring from a point of its body to one of the target, or of
 * the level.  It pushes and pulls both, stays shorter when it is overloaded, tires and snaps,
 * once `soft` is switched on (#LrgSubstanceParts).  An entity of its own with a mesh renderer
 * draws it.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSpringComponent, lrg_spring_component, LRG, SPRING_COMPONENT, LrgComponent)

/**
 * lrg_spring_component_new:
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgSpringComponent * lrg_spring_component_new (void);

/**
 * lrg_spring_component_set_stuff:
 * @self: an #LrgSpringComponent
 * @stuff: (nullable): what it is made of, in the place of `material`
 *
 * For materials that have no name.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_spring_component_set_stuff (LrgSpringComponent *self,
                                     const LrgStuff *stuff);

/**
 * lrg_spring_component_get_spring:
 * @self: an #LrgSpringComponent
 *
 * Returns: (transfer none) (nullable): the spring, %NULL until both bodies are there
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgSoftSpring * lrg_spring_component_get_spring (LrgSpringComponent *self);

/**
 * lrg_spring_component_repair:
 * @self: an #LrgSpringComponent
 *
 * A new one in its place, as it is described.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_spring_component_repair (LrgSpringComponent *self);

G_END_DECLS
