/* lrg-gauge-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../ecs/lrg-component.h"
#include "lrg-gauge-set.h"

G_BEGIN_DECLS

#define LRG_TYPE_GAUGE_COMPONENT (lrg_gauge_component_get_type ())

/**
 * LrgGaugeComponent:
 *
 * `gauge3d` in levels: a dial or a screen on the dashboard of the `motor-vehicle3d` above
 * it, which works. It lies in the plane of X and Z of its entity and is seen from +Y;
 * +X is up in the picture and +Z to the right.
 *
 * It only looks: nothing of a simulation depends on it.
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGaugeComponent, lrg_gauge_component, LRG, GAUGE_COMPONENT, LrgComponent)

/**
 * lrg_gauge_component_new:
 * @shows: what it is about
 * @style: how it looks
 *
 * Returns: (transfer full): a new #LrgGaugeComponent
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGaugeComponent * lrg_gauge_component_new (LrgGaugeShows shows,
                                             LrgGaugeStyle style);

/**
 * lrg_gauge_component_get_set:
 * @self: an #LrgGaugeComponent
 *
 * Its gauges, to give values to those that show %LRG_GAUGE_SHOWS_VALUE. They are others
 * after a property was changed.
 *
 * Returns: (transfer none) (nullable): them, or %NULL when its file cannot be read
 *
 * Since: 0.48
 */
LRG_AVAILABLE_IN_ALL
LrgGaugeSet * lrg_gauge_component_get_set (LrgGaugeComponent *self);

G_END_DECLS
