/* lrg-rope-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRopeComponent: a rope that hangs, lies on things and presses what is soft.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../physics/lrg-rope.h"

G_BEGIN_DECLS

#define LRG_TYPE_ROPE_COMPONENT (lrg_rope_component_get_type ())

/**
 * LrgRopeComponent:
 *
 * `rope3d` in levels: an #LrgRope from a point of its entity to one of a target or of the
 * level.  It hangs, lies on bodies and on what is soft, and presses that by its weight, once
 * `soft` is switched on (#LrgSubstanceParts).  It pulls at nobody: what bears a load is an
 * #LrgStrapComponent.  An entity of its own with a mesh renderer draws it.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgRopeComponent, lrg_rope_component, LRG, ROPE_COMPONENT, LrgComponent)

/**
 * lrg_rope_component_new:
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgRopeComponent * lrg_rope_component_new (void);

/**
 * lrg_rope_component_get_rope:
 * @self: an #LrgRopeComponent
 *
 * Returns: (transfer none) (nullable): the rope, %NULL until what holds it is there
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgRope * lrg_rope_component_get_rope (LrgRopeComponent *self);

/**
 * lrg_rope_component_reset:
 * @self: an #LrgRopeComponent
 *
 * Lays it out afresh between its ends.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_rope_component_reset (LrgRopeComponent *self);

G_END_DECLS
