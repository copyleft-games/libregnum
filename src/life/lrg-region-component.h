/* lrg-region-component.h - a part of a land with the animals that live there
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_REGION_COMPONENT (lrg_region_component_get_type ())

/**
 * LrgRegionComponent:
 *
 * `region3d` in levels: around its entity something grows and animals live.  Where nobody
 * is near they are only counted.  It belongs to the `life3d` of the level, whose
 * #LrgEcology has it under the name of its entity.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgRegionComponent, lrg_region_component, LRG, REGION_COMPONENT, LrgComponent)

/**
 * lrg_region_component_new:
 * @animals: (nullable): what lives there, as "deer: 40; wolf: 4"
 *
 * Returns: (transfer full): a new #LrgRegionComponent
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgRegionComponent * lrg_region_component_new (const gchar *animals);

/**
 * lrg_region_component_get_region:
 * @self: an #LrgRegionComponent
 *
 * Returns: (transfer none) (nullable): its name in the #LrgEcology of the level, %NULL
 *   before the first step
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_region_component_get_region (LrgRegionComponent *self);

G_END_DECLS
