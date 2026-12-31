/* lrg-smoke-component.h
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

#define LRG_TYPE_SMOKE_COMPONENT (lrg_smoke_component_get_type ())

/**
 * LrgSmokeComponent:
 *
 * `smoke3d` in levels: something that gives off smoke without a fire: a smoke grenade, a signal, a
 * hot engine.  The smoke is worked out on the graphics card as flames are: it spreads over the
 * ground, goes round what stands there and along with the wind; bullets leave threads in it and
 * charges tear it apart.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSmokeComponent, lrg_smoke_component, LRG, SMOKE_COMPONENT, LrgComponent)

/**
 * lrg_smoke_component_new:
 * @rate: g/s of smoke
 * @lasts: s, 0 for ever
 *
 * Returns: (transfer full): a new component, which smokes
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
LrgSmokeComponent * lrg_smoke_component_new (gdouble rate,
                                             gdouble lasts);

/**
 * lrg_smoke_component_start:
 * @self: an #LrgSmokeComponent
 *
 * Begins, or begins anew.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_smoke_component_start (LrgSmokeComponent *self);

/**
 * lrg_smoke_component_stop:
 * @self: an #LrgSmokeComponent
 *
 * No more comes; what there is stays until the wind has it.
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
void lrg_smoke_component_stop (LrgSmokeComponent *self);

/**
 * lrg_smoke_component_get_rate:
 * @self: an #LrgSmokeComponent
 *
 * Returns: g/s that it gives now: it takes a second or two to come, and dies down at the end
 *
 * Since: 0.55
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_smoke_component_get_rate (LrgSmokeComponent *self);

G_END_DECLS
