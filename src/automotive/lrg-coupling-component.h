/* lrg-coupling-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCouplingComponent: `coupling3d` in levels.
 * docs/modules/automotive/towing.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-coupling.h"

G_BEGIN_DECLS

#define LRG_TYPE_COUPLING_COMPONENT (lrg_coupling_component_get_type ())

/**
 * LrgCouplingComponent:
 *
 * `coupling3d` in levels, on a vehicle that tows: a ball, a drawbar or a fifth wheel that holds
 * a trailer, brakes it, and passes on the lamps by its plug. Where the two are fastened and
 * how is in their vehicle files, or else in its properties.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCouplingComponent, lrg_coupling_component, LRG, COUPLING_COMPONENT, LrgComponent)

/**
 * lrg_coupling_component_new:
 *
 * Returns: (transfer full): a new #LrgCouplingComponent
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgCouplingComponent * lrg_coupling_component_new (void);

/**
 * lrg_coupling_component_get_coupling:
 * @self: an #LrgCouplingComponent
 *
 * Returns: (transfer none) (nullable): the coupling, or %NULL before it closed for the first
 *   time
 *
 * Since: 0.49
 */
LRG_AVAILABLE_IN_ALL
LrgCoupling * lrg_coupling_component_get_coupling (LrgCouplingComponent *self);

G_END_DECLS
