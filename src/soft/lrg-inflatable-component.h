/* lrg-inflatable-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgInflatableComponent: balls, air beds and balloons in a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-soft-body.h"

G_BEGIN_DECLS

#define LRG_TYPE_INFLATABLE_COMPONENT (lrg_inflatable_component_get_type ())

/**
 * LrgInflatableComponent:
 *
 * `inflatable3d` in levels: a skin with gas in it, once `soft` is switched on
 * (#LrgSubstanceParts).  It loses gas through a hole by its size, sags, bursts, and is patched
 * and pumped up again.  It moves its entity, which wants a `mesh-renderer` beside it.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgInflatableComponent, lrg_inflatable_component, LRG, INFLATABLE_COMPONENT, LrgComponent)

/**
 * lrg_inflatable_component_new:
 *
 * Returns: (transfer full): a new component: an air bed
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgInflatableComponent * lrg_inflatable_component_new (void);

/**
 * lrg_inflatable_component_get_body:
 * @self: an #LrgInflatableComponent
 *
 * Returns: (transfer none) (nullable): the body, %NULL until it is made
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgSoftBody * lrg_inflatable_component_get_body (LrgInflatableComponent *self);

/**
 * lrg_inflatable_component_inflate:
 * @self: an #LrgInflatableComponent
 * @pressure: Pa above the air outside
 *
 * Pumps it up, or lets some out, to that; it takes a second.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_inflatable_component_inflate (LrgInflatableComponent *self,
                                       gdouble                 pressure);

/**
 * lrg_inflatable_component_puncture:
 * @self: an #LrgInflatableComponent
 * @area: m2 of the hole, in addition to those there are
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_inflatable_component_puncture (LrgInflatableComponent *self,
                                        gdouble                 area);

/**
 * lrg_inflatable_component_patch:
 * @self: an #LrgInflatableComponent
 *
 * Closes all holes.  What got out stays out.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_inflatable_component_patch (LrgInflatableComponent *self);

/**
 * lrg_inflatable_component_repair:
 * @self: an #LrgInflatableComponent
 *
 * A new one in its place, as it is described.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_inflatable_component_repair (LrgInflatableComponent *self);

G_END_DECLS
