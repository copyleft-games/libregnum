/* lrg-gait-component.h - an animal in a level that goes on four legs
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
#include "../animation/lrg-gait.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_GAIT_COMPONENT (lrg_gait_component_get_type ())

/**
 * LrgGaitComponent:
 *
 * `gait3d` in levels: moves the legs of the `person3d` beside it, whose rig has four, with an
 * #LrgGait.  It asks the physics of the level where the ground is.  With a `creature3d`
 * beside it, it grazes, watches, lies down, limps and falls as that one lives.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGaitComponent, lrg_gait_component, LRG, GAIT_COMPONENT, LrgComponent)

/**
 * lrg_gait_component_new:
 *
 * Returns: (transfer full): a new #LrgGaitComponent
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgGaitComponent * lrg_gait_component_new (void);

/**
 * lrg_gait_component_get_gait:
 * @self: an #LrgGaitComponent
 *
 * Returns: (transfer none) (nullable): how it goes; %NULL until its body is there
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgGait * lrg_gait_component_get_gait (LrgGaitComponent *self);

G_END_DECLS
