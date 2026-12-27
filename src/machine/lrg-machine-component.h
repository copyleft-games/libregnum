/* lrg-machine-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMachineComponent: all that turns in a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-drive-train.h"

G_BEGIN_DECLS

#define LRG_TYPE_MACHINE_COMPONENT (lrg_machine_component_get_type ())

/**
 * LrgMachineComponent:
 *
 * `machine3d` in levels: one of them, anywhere. It makes one #LrgDriveTrain of all
 * #LrgShaftComponent, #LrgGearboxComponent, #LrgWinchComponent and #LrgMotorComponent
 * in the level and lets time pass in it. Without one nothing turns.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMachineComponent, lrg_machine_component, LRG, MACHINE_COMPONENT, LrgComponent)

/**
 * lrg_machine_component_new:
 *
 * Returns: (transfer full): a new #LrgMachineComponent
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgMachineComponent * lrg_machine_component_new (void);

/**
 * lrg_machine_component_find:
 * @world: a level
 *
 * Returns: (transfer none) (nullable): the first one in it that is enabled
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgMachineComponent * lrg_machine_component_find (LrgWorld3D *world);

/**
 * lrg_machine_component_get_train:
 * @self: an #LrgMachineComponent
 *
 * Returns: (transfer none): what does the work
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
LrgDriveTrain * lrg_machine_component_get_train (LrgMachineComponent *self);

/**
 * lrg_machine_component_find_shaft:
 * @self: an #LrgMachineComponent
 * @entity: something in the level
 *
 * Returns: the number in the train of the shaft that this entity has: that of its
 *   shaft3d, or of its motor or winch when that has one of its own; else 0
 *
 * Since: 0.42
 */
LRG_AVAILABLE_IN_ALL
guint lrg_machine_component_find_shaft (LrgMachineComponent *self,
                                        LrgEntity3D         *entity);

G_END_DECLS
