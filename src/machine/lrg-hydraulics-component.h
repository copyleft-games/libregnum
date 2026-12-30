/* lrg-hydraulics-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A pump and its cylinders in a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-hydraulics.h"

G_BEGIN_DECLS

#define LRG_TYPE_HYDRAULICS_COMPONENT (lrg_hydraulics_component_get_type ())

/**
 * LrgHydraulicsComponent:
 *
 * `hydraulics3d` in levels: a tank, a pump with a relief valve, and a lever for each
 * #LrgCylinderComponent that belongs to it.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback. Its state has
 * the bodies that its cylinders push.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHydraulicsComponent, lrg_hydraulics_component, LRG, HYDRAULICS_COMPONENT, LrgComponent)

/**
 * lrg_hydraulics_component_new:
 *
 * Returns: (transfer full): a new #LrgHydraulicsComponent
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgHydraulicsComponent * lrg_hydraulics_component_new (void);

/**
 * lrg_hydraulics_component_get_circuit:
 * @self: an #LrgHydraulicsComponent
 *
 * The circuit itself, for what it does. It is made anew when a cylinder comes or goes.
 *
 * Returns: (transfer none) (nullable): it; %NULL before the first step
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgHydraulics * lrg_hydraulics_component_get_circuit (LrgHydraulicsComponent *self);

#define LRG_TYPE_CYLINDER_COMPONENT (lrg_cylinder_component_get_type ())

/**
 * LrgCylinderComponent:
 *
 * `cylinder3d` in levels: a cylinder between its entity and another one. The nearest body
 * at each of them, or above it, is pushed. Entities below it that are named `barrel` and
 * `rod` are put along it, with their x to the other end and their z as it was.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCylinderComponent, lrg_cylinder_component, LRG, CYLINDER_COMPONENT, LrgComponent)

/**
 * lrg_cylinder_component_new:
 * @to: name of the entity at its other end
 *
 * Returns: (transfer full): a new #LrgCylinderComponent
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgCylinderComponent * lrg_cylinder_component_new (const gchar *to);

/**
 * lrg_cylinder_component_read:
 * @self: an #LrgCylinderComponent
 * @out: (out caller-allocates): what it does
 *
 * Returns: whether it is part of a circuit
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_cylinder_component_read (LrgCylinderComponent *self,
                                      LrgHydraulicReading  *out);

G_END_DECLS
