/* lrg-cushion-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgCushionComponent: pillows, cushions and mattresses in a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-soft-body.h"
#include "lrg-soft-fluff.h"

G_BEGIN_DECLS

#define LRG_TYPE_CUSHION_COMPONENT (lrg_cushion_component_get_type ())

/**
 * LrgCushionComponent:
 *
 * `cushion3d` in levels: a cover with a real amount of something in it, or with layers of
 * springs, foam and wadding, once `soft` is switched on (#LrgSubstanceParts).  It moves its
 * entity, which wants a `mesh-renderer` beside it, and no collider and no body.  It flattens
 * and is shaken, wears, gets wet with a `condition3d`, rips, and loses what is in it, which
 * flies about and can be put back.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCushionComponent, lrg_cushion_component, LRG, CUSHION_COMPONENT, LrgComponent)

/**
 * lrg_cushion_component_new:
 *
 * Returns: (transfer full): a new component: a pillow of down
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgCushionComponent * lrg_cushion_component_new (void);

/**
 * lrg_cushion_component_get_body:
 * @self: an #LrgCushionComponent
 *
 * Returns: (transfer none) (nullable): the body, %NULL until it is made
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgSoftBody * lrg_cushion_component_get_body (LrgCushionComponent *self);

/**
 * lrg_cushion_component_get_fluff:
 * @self: an #LrgCushionComponent
 *
 * Returns: (transfer none) (nullable): what came out of it; %NULL as long as nothing did
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
LrgSoftFluff * lrg_cushion_component_get_fluff (LrgCushionComponent *self);

/**
 * lrg_cushion_component_shake:
 * @self: an #LrgCushionComponent
 * @how_well: 0 to 1
 *
 * As lrg_soft_body_shake().
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_cushion_component_shake (LrgCushionComponent *self,
                                  gdouble              how_well);

/**
 * lrg_cushion_component_rip:
 * @self: an #LrgCushionComponent
 * @place: (array fixed-size=3): where, about, in the world
 * @length: m
 *
 * Along the seam.
 *
 * Returns: %FALSE when there is nothing to rip
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cushion_component_rip (LrgCushionComponent *self,
                                    const gfloat        *place,
                                    gdouble              length);

/**
 * lrg_cushion_component_restuff:
 * @self: an #LrgCushionComponent
 * @place: (array fixed-size=3): m
 * @reach: m about it
 *
 * Gathers up what lies and flies there and puts it back in.
 *
 * Returns: kg that this was
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_cushion_component_restuff (LrgCushionComponent *self,
                                       const gfloat        *place,
                                       gdouble              reach);

/**
 * lrg_cushion_component_sew:
 * @self: an #LrgCushionComponent
 *
 * Closes its slits.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_cushion_component_sew (LrgCushionComponent *self);

/**
 * lrg_cushion_component_repair:
 * @self: an #LrgCushionComponent
 *
 * A new one in its place, as it is described; what flew about is gone.
 *
 * Since: 0.41
 */
LRG_AVAILABLE_IN_ALL
void lrg_cushion_component_repair (LrgCushionComponent *self);

G_END_DECLS
