/* lrg-machine-parts.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What turns in a level: shafts, what joins them, and winches.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-drive-train.h"

G_BEGIN_DECLS

#define LRG_TYPE_SHAFT_COMPONENT (lrg_shaft_component_get_type ())

/**
 * LrgShaftComponent:
 *
 * `shaft3d` in levels: something with mass that turns, and its entity with it: a
 * shaft, a flywheel, a saw blade, a fan, a mill stone, a water wheel. Bearings, the
 * work it does and what drives it are properties. An #LrgMachineComponent makes one
 * #LrgDriveTrain of all of them.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgShaftComponent, lrg_shaft_component, LRG, SHAFT_COMPONENT, LrgComponent)

/**
 * lrg_shaft_component_new:
 * @inertia: kg m2
 *
 * Returns: (transfer full): a new #LrgShaftComponent
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgShaftComponent * lrg_shaft_component_new (gfloat inertia);

/**
 * lrg_shaft_component_read:
 * @self: an #LrgShaftComponent
 * @reading: (out caller-allocates): what it was doing in the last step
 *
 * Returns: %FALSE when it is in no machine
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_shaft_component_read (LrgShaftComponent *self,
                                   LrgDriveReading   *reading);

#define LRG_TYPE_GEARBOX_COMPONENT (lrg_gearbox_component_get_type ())

/**
 * LrgGearboxComponent:
 *
 * `gearbox3d` in levels: joins the shafts of two entities by gears, a belt, a clutch,
 * a freewheel or a differential; without a second one it is a brake.
 *
 * Its signal #LrgGearboxComponent::broken tells when its teeth or its belt gave way.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGearboxComponent, lrg_gearbox_component, LRG, GEARBOX_COMPONENT, LrgComponent)

/**
 * lrg_gearbox_component_new:
 * @kind: what it is
 * @from: (nullable): path, name or GUID of the entity that drives; %NULL: its own
 * @to: (nullable): that which is driven; %NULL: none, it is a brake or a pawl
 *
 * Returns: (transfer full): a new #LrgGearboxComponent
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgGearboxComponent * lrg_gearbox_component_new (LrgDriveLinkKind  kind,
                                                 const gchar      *from,
                                                 const gchar      *to);

/**
 * lrg_gearbox_component_read:
 * @self: an #LrgGearboxComponent
 * @reading: (out caller-allocates): what it was doing in the last step
 *
 * Returns: %FALSE when it joins nothing
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_gearbox_component_read (LrgGearboxComponent *self,
                                     LrgDriveReading     *reading);

#define LRG_TYPE_WINCH_COMPONENT (lrg_winch_component_get_type ())

/**
 * LrgWinchComponent:
 *
 * `winch3d` in levels: a drum on a shaft that winds in a rope. The rope is the
 * `joint3d` of kind `distance` on the same entity: its target is what hangs on it,
 * and it can break.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWinchComponent, lrg_winch_component, LRG, WINCH_COMPONENT, LrgComponent)

/**
 * lrg_winch_component_new:
 * @radius: metres of its drum
 *
 * Returns: (transfer full): a new #LrgWinchComponent
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgWinchComponent * lrg_winch_component_new (gfloat radius);

/**
 * lrg_winch_component_get_length:
 * @self: an #LrgWinchComponent
 *
 * Returns: metres of rope that are out, 0 before it knows
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_winch_component_get_length (LrgWinchComponent *self);

/**
 * lrg_winch_component_get_tension:
 * @self: an #LrgWinchComponent
 *
 * Returns: N in its rope
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_winch_component_get_tension (LrgWinchComponent *self);

G_END_DECLS
