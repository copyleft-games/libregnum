/* lrg-ground-tool-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The edge of a blade or a bucket in a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-ground-tool.h"

G_BEGIN_DECLS

#define LRG_TYPE_GROUND_TOOL_COMPONENT (lrg_ground_tool_component_get_type ())

/**
 * LrgGroundToolComponent:
 *
 * `ground-tool3d` in levels: an edge that cuts into the ground of the level. Its entity is
 * the middle of the edge; x is where it cuts to, y goes up its face and z along it to the
 * right. The nearest body above it bears what the soil does to it, and goes through the
 * ground instead of standing on it. With a capacity it is a bucket: what it digs weighs on
 * the body, and falls out when its mouth looks down.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroundToolComponent, lrg_ground_tool_component, LRG, GROUND_TOOL_COMPONENT, LrgComponent)

/**
 * lrg_ground_tool_component_new:
 * @width: m
 * @height: m
 * @capacity: kg that it can carry; 0 for a blade
 *
 * Returns: (transfer full): a new #LrgGroundToolComponent
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgGroundToolComponent * lrg_ground_tool_component_new (gfloat width,
                                                        gfloat height,
                                                        gfloat capacity);

/**
 * lrg_ground_tool_component_get_load:
 * @self: an #LrgGroundToolComponent
 * @masses: (out caller-allocates) (array fixed-size=16) (nullable): kg of each soil
 *
 * Returns: kg that are in it
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_ground_tool_component_get_load (LrgGroundToolComponent *self,
                                            gdouble                *masses);

/**
 * lrg_ground_tool_component_get_hold:
 * @self: an #LrgGroundToolComponent
 * @hold: (out caller-allocates): the most that the soil can hold it with
 *
 * Returns: whether it was in soil in the last step
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_tool_component_get_hold (LrgGroundToolComponent *self,
                                             LrgGroundHold          *hold);

G_END_DECLS
