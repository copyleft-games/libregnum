/* lrg-soft-body-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSoftBodyComponent: a cushion, a ball, anything soft with a volume.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../substance/lrg-stuff.h"
#include "lrg-soft-body.h"

G_BEGIN_DECLS

#define LRG_TYPE_SOFT_BODY_COMPONENT (lrg_soft_body_component_get_type ())

/**
 * LrgSoftBodyComponent:
 *
 * `softbody3d` in levels: an #LrgSoftBody in the shape of a box, a ball or the closed mesh of
 * the renderer beside it.  It moves its entity, and the mesh is drawn as it is dented, once
 * `soft` is switched on (#LrgSubstanceParts).  It needs no collider and no body.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSoftBodyComponent, lrg_soft_body_component, LRG, SOFT_BODY_COMPONENT, LrgComponent)

/**
 * lrg_soft_body_component_new:
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgSoftBodyComponent * lrg_soft_body_component_new (void);

/**
 * lrg_soft_body_component_set_stuff:
 * @self: an #LrgSoftBodyComponent
 * @stuff: (nullable): what it is made of, in the place of `material`
 *
 * For materials that have no name.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_component_set_stuff (LrgSoftBodyComponent *self,
                                        const LrgStuff *stuff);

/**
 * lrg_soft_body_component_get_body:
 * @self: an #LrgSoftBodyComponent
 *
 * Returns: (transfer none) (nullable): the body, %NULL until it is made
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgSoftBody * lrg_soft_body_component_get_body (LrgSoftBodyComponent *self);

/**
 * lrg_soft_body_component_repair:
 * @self: an #LrgSoftBodyComponent
 *
 * A new one in its place, as it is described.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_soft_body_component_repair (LrgSoftBodyComponent *self);

G_END_DECLS
