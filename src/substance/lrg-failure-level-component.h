/* lrg-failure-level-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-failure-settings.h"

G_BEGIN_DECLS

#define LRG_TYPE_FAILURE_LEVEL_COMPONENT (lrg_failure_level_component_get_type ())

/**
 * LrgFailureLevelComponent:
 *
 * A component (`failure3d` in levels), one for a level: the switches, factors and
 * constants of #LrgFailureSettings for all its `failure-panel3d`, unless they say
 * otherwise themselves.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFailureLevelComponent, lrg_failure_level_component, LRG, FAILURE_LEVEL_COMPONENT, LrgComponent)

LRG_AVAILABLE_IN_ALL
LrgFailureLevelComponent * lrg_failure_level_component_new (void);

/**
 * lrg_failure_level_component_get_settings:
 * @self: an #LrgFailureLevelComponent
 *
 * Returns: (transfer none): its settings; what is changed in them counts
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgFailureSettings * lrg_failure_level_component_get_settings (LrgFailureLevelComponent *self);

G_END_DECLS
