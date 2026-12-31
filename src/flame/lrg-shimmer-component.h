/* lrg-shimmer-component.h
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

G_BEGIN_DECLS

#define LRG_TYPE_SHIMMER_COMPONENT (lrg_shimmer_component_get_type ())

/**
 * LrgShimmerComponent:
 *
 * `shimmer3d` in levels: warm air that rises from something hot and bends what is seen through
 * it: a stove, a sheet of metal in the sun, an exhaust.  The flames of a `flame3d` and the
 * barrel of a `firearm3d` that is hot do that by themselves.  It leans with the wind of the
 * level's air.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgShimmerComponent, lrg_shimmer_component, LRG, SHIMMER_COMPONENT, LrgComponent)

/**
 * lrg_shimmer_component_new:
 * @kelvin: how much hotter than the air its surface is
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
LrgShimmerComponent * lrg_shimmer_component_new (gfloat kelvin);

G_END_DECLS
