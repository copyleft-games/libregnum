/* lrg-air-flow-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirFlowComponent: the air of a level.  One of these in a level gives it
 * wind, rooms with air in them, drafts, and forces on its bodies.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-air-flow.h"
#include "lrg-air-forces.h"
#include "lrg-air-smoke.h"

G_BEGIN_DECLS

#define LRG_TYPE_AIR_FLOW_COMPONENT (lrg_air_flow_component_get_type ())

/**
 * LrgAirFlowComponent:
 *
 * A component (`air-flow3d` in levels).  Its entity stands in the middle of
 * the bottom of the place that is looked at in cells.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirFlowComponent, lrg_air_flow_component, LRG, AIR_FLOW_COMPONENT, LrgComponent)

/**
 * lrg_air_flow_component_new:
 *
 * Returns: (transfer full): a new #LrgAirFlowComponent
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirFlowComponent * lrg_air_flow_component_new (void);

/**
 * lrg_air_flow_component_find:
 * @world: a world
 *
 * Returns: (transfer none) (nullable): the first one in the world that is
 *   enabled
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirFlowComponent * lrg_air_flow_component_find (LrgWorld3D *world);

/**
 * lrg_air_flow_component_get_flow:
 * @self: an #LrgAirFlowComponent
 *
 * The air itself, made with the first call or the first step.  Its
 * #LrgAirGrid can be shared with sound and liquids.
 *
 * Returns: (transfer none) (nullable): the air, %NULL while the component is
 *   in no world, or while another thread still makes the grid of a large one
 *   (#LrgAirComponent:background)
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirFlow * lrg_air_flow_component_get_flow (LrgAirFlowComponent *self);

/**
 * lrg_air_flow_component_get_forces:
 * @self: an #LrgAirFlowComponent
 *
 * Returns: (transfer none) (nullable): what pushes the bodies, %NULL while the
 *   component is in no world
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirForces * lrg_air_flow_component_get_forces (LrgAirFlowComponent *self);

/**
 * lrg_air_flow_component_get_smoke:
 * @self: an #LrgAirFlowComponent
 *
 * The box of detailed air, where #LrgAirFlowComponent:smoke is on.  The
 * renderer draws it.
 *
 * Returns: (transfer none) (nullable): the smoke
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirSmoke * lrg_air_flow_component_get_smoke (LrgAirFlowComponent *self);

G_END_DECLS
