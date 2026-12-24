/* lrg-air-pane-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAirPaneComponent: a window that breaks when the air presses too hard.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

/**
 * lrg_air_pane_get_strength:
 * @width: metres
 * @height: metres
 * @thickness: metres
 * @strength: the bending stress it holds, in Pa
 *
 * The pressure that breaks a pane of glass which lies in a frame on all four
 * sides: strength t^2 / (beta b^2), b the shorter side, beta from Navier's
 * solution for thin plates with a Poisson's ratio of 0.22.  Panes that bend by
 * more than their thickness hold more than that.
 *
 * Returns: Pa
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_pane_get_strength (gdouble width,
                                   gdouble height,
                                   gdouble thickness,
                                   gdouble strength);

#define LRG_TYPE_AIR_PANE_COMPONENT (lrg_air_pane_component_get_type ())

/**
 * LrgAirPaneComponent:
 *
 * A component (`air-pane3d` in levels): a pane of glass in the middle of its
 * entity.  It looks at the pressure of the air on both sides of it, that of
 * rooms and that of wind on the facade, and when that is more than it holds it
 * emits #LrgAirPaneComponent::broke and switches its entity off, so that the
 * hole is open for the air, sound and bodies.  It needs an
 * #LrgAirFlowComponent in the level.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAirPaneComponent, lrg_air_pane_component, LRG, AIR_PANE_COMPONENT, LrgComponent)

/**
 * lrg_air_pane_component_new:
 *
 * Returns: (transfer full): a new #LrgAirPaneComponent
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
LrgAirPaneComponent * lrg_air_pane_component_new (void);

/**
 * lrg_air_pane_component_get_load:
 * @self: an #LrgAirPaneComponent
 *
 * How near it is to breaking: for glass that creaks.
 *
 * Returns: the pressure on it against the one that breaks it, 1 when it broke
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_air_pane_component_get_load (LrgAirPaneComponent *self);

/**
 * lrg_air_pane_component_break:
 * @self: an #LrgAirPaneComponent
 *
 * Breaks it: a stone, a shot.
 *
 * Since: 0.35
 */
LRG_AVAILABLE_IN_ALL
void lrg_air_pane_component_break (LrgAirPaneComponent *self);

G_END_DECLS
