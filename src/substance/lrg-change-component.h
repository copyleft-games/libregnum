/* lrg-change-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgChangeComponent: something in a level that becomes something else.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-changing.h"

G_BEGIN_DECLS

#define LRG_TYPE_CHANGE_COMPONENT (lrg_change_component_get_type ())

/**
 * LrgChangeComponent:
 *
 * `change3d` in levels: an #LrgChanging in the air of the level, which bakes in an
 * oven, sets, burns, or glows in a fire, and colours the mesh renderer of its
 * entity.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgChangeComponent, lrg_change_component, LRG, CHANGE_COMPONENT, LrgComponent)

/**
 * lrg_change_component_new:
 * @change: (nullable): the rule, in the place of `rule-path`
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgChangeComponent * lrg_change_component_new (LrgChange *change);

/**
 * lrg_change_component_get_changing:
 * @self: an #LrgChangeComponent
 *
 * Returns: (transfer none) (nullable): the thing, %NULL without a rule that can be
 *   read
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgChanging * lrg_change_component_get_changing (LrgChangeComponent *self);

/**
 * lrg_change_component_restart:
 * @self: an #LrgChangeComponent
 *
 * Begins anew with what the rule starts with.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_change_component_restart (LrgChangeComponent *self);

G_END_DECLS
