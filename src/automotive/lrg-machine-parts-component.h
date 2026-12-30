/* lrg-machine-parts-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The parts of a machine that follow others: chains, links, rods, springs, shafts.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_MACHINE_PARTS_COMPONENT (lrg_machine_parts_component_get_type ())

/**
 * LrgMachinePartsComponent:
 *
 * `machine-parts3d` in levels, on the root of a machine: reads its `.machine.yaml` and
 * draws what bodies, joints, wheels and tracks do. Barrels and rods point at each other,
 * rockers and links meet, shoes go round with the chain and its wheels turn, axles go up
 * and down between their hubs, with the springs, arms and shafts at them.
 *
 * It only moves pictures: nothing of a simulation depends on it.
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMachinePartsComponent, lrg_machine_parts_component, LRG, MACHINE_PARTS_COMPONENT, LrgComponent)

/**
 * lrg_machine_parts_component_new:
 * @file: (nullable): path of a `.machine.yaml`, or the name of a machine in the folder
 *   `vehicles` of the engine or the game
 *
 * Returns: (transfer full): a new #LrgMachinePartsComponent
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
LrgMachinePartsComponent * lrg_machine_parts_component_new (const gchar *file);

/**
 * lrg_machine_parts_component_pose:
 * @self: an #LrgMachinePartsComponent
 *
 * Puts all parts where they belong now. Each frame of a level with physics does that by
 * itself; call it after joints were turned by hand.
 *
 * Returns: whether the file was read, now or before
 *
 * Since: 0.47
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_machine_parts_component_pose (LrgMachinePartsComponent *self);

G_END_DECLS
