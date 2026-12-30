/* lrg-tow-anchor-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTowAnchorComponent: `tow-anchor3d` in levels.
 * docs/modules/automotive/towing.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-tow-anchor.h"

G_BEGIN_DECLS

#define LRG_TYPE_TOW_ANCHOR_COMPONENT (lrg_tow_anchor_component_get_type ())

/**
 * LrgTowAnchorComponent:
 *
 * `tow-anchor3d` in levels, on an entity without a body: a tree, a rock, pickets or a buried
 * log that a `tow-line3d` or a `vehicle-winch3d` hangs on with its `target-guid`. It gives way
 * at the load that its ground bears, moves along, and comes out. An entity without one holds
 * whatever comes.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTowAnchorComponent, lrg_tow_anchor_component, LRG, TOW_ANCHOR_COMPONENT, LrgComponent)

/**
 * lrg_tow_anchor_component_new:
 *
 * Returns: (transfer full): a new #LrgTowAnchorComponent
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgTowAnchorComponent * lrg_tow_anchor_component_new (void);

/**
 * lrg_tow_anchor_component_get_anchor:
 * @self: an #LrgTowAnchorComponent
 *
 * Returns: (transfer none) (nullable): what holds, or %NULL for properties that cannot be
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgTowAnchor * lrg_tow_anchor_component_get_anchor (LrgTowAnchorComponent *self);

G_END_DECLS
