/* lrg-tow-line-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTowLineComponent: `tow-line3d` in levels.
 * docs/modules/automotive/towing.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-tow-line.h"

G_BEGIN_DECLS

#define LRG_TYPE_TOW_LINE_COMPONENT (lrg_tow_line_component_get_type ())

/**
 * LrgTowLineComponent:
 *
 * `tow-line3d` in levels: a towing rope, a strap between two cars, a chain, a bar, or the
 * lashing of a load. It hangs on the body of its entity, or on that of the nearest one above
 * it, and leads to another entity or to a place in the level. On an entity of its own with a
 * mesh renderer it is seen.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTowLineComponent, lrg_tow_line_component, LRG, TOW_LINE_COMPONENT, LrgComponent)

/**
 * lrg_tow_line_component_new:
 *
 * Returns: (transfer full): a new #LrgTowLineComponent
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgTowLineComponent * lrg_tow_line_component_new (void);

/**
 * lrg_tow_line_component_get_line:
 * @self: an #LrgTowLineComponent
 *
 * Returns: (transfer none) (nullable): the rope while it is hooked on, also once it has
 *   snapped; %NULL before that and after
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgTowLine * lrg_tow_line_component_get_line (LrgTowLineComponent *self);

G_END_DECLS
