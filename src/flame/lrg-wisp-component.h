/* lrg-wisp-component.h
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

#define LRG_TYPE_WISP_COMPONENT (lrg_wisp_component_get_type ())

/**
 * LrgWispComponent:
 *
 * `wisp3d` in levels: a thin thread of smoke: a cigarette, a candle that was blown out, a hot
 * case.  It rises smoothly at first, then it curls; the wind of the level takes it along, and it
 * trails behind what moves.  Only seen: no graphics card has to compute for it.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWispComponent, lrg_wisp_component, LRG, WISP_COMPONENT, LrgComponent)

/**
 * lrg_wisp_component_new:
 * @lasts: s that it smokes, 0 for all the time
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
LrgWispComponent * lrg_wisp_component_new (gfloat lasts);

/**
 * lrg_wisp_component_get_length:
 * @self: an #LrgWispComponent
 *
 * Returns: m from where it smokes to the end of what is seen
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
gfloat lrg_wisp_component_get_length (LrgWispComponent *self);

G_END_DECLS
