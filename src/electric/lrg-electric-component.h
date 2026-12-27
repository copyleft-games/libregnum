/* lrg-electric-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgElectricComponent: the wiring of a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-electric-part.h"

G_BEGIN_DECLS

#define LRG_TYPE_ELECTRIC_COMPONENT (lrg_electric_component_get_type ())

/**
 * LrgElectricComponent:
 *
 * `electric3d` in levels: one of them, anywhere. It makes one #LrgWiring of all
 * #LrgElectricPartComponent in the level and lets time pass in it. Without one no
 * current flows.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgElectricComponent, lrg_electric_component, LRG, ELECTRIC_COMPONENT, LrgComponent)

/**
 * lrg_electric_component_new:
 *
 * Returns: (transfer full): a new #LrgElectricComponent
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgElectricComponent * lrg_electric_component_new (void);

/**
 * lrg_electric_component_find:
 * @world: a level
 *
 * Returns: (transfer none) (nullable): the first one in it that is enabled
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgElectricComponent * lrg_electric_component_find (LrgWorld3D *world);

/**
 * lrg_electric_component_get_wiring:
 * @self: an #LrgElectricComponent
 *
 * Returns: (transfer none): what does the work
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgWiring * lrg_electric_component_get_wiring (LrgElectricComponent *self);

/**
 * lrg_electric_component_find_part:
 * @self: an #LrgElectricComponent
 * @id: the number of a part in its wiring
 *
 * Returns: (transfer none) (nullable): the component that is that part, or the
 *   #LrgCircuitComponent whose file has it
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgElectricPartComponent * lrg_electric_component_find_part (LrgElectricComponent *self,
                                                             guint                 id);

/**
 * lrg_electric_component_get_leak:
 * @self: an #LrgElectricComponent
 * @part: one of its parts
 *
 * Returns: amperes that it loses into the water it lies in, and over its wet surface
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_electric_component_get_leak (LrgElectricComponent     *self,
                                         LrgElectricPartComponent *part);

/**
 * lrg_electric_component_get_water_volts:
 * @self: an #LrgElectricComponent
 * @at: (array fixed-size=3): a place in water
 * @volts: (out): against the ground
 *
 * For somebody who thinks before wading in, and for what one likes to draw.
 *
 * Returns: %FALSE when there is no water, or nothing electric in it
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_electric_component_get_water_volts (LrgElectricComponent *self,
                                                 const gfloat         *at,
                                                 gdouble              *volts);

G_END_DECLS
