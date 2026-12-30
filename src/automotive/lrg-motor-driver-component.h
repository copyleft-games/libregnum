/* lrg-motor-driver-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMotorDriverComponent: `motor-driver3d` in levels.
 * docs/modules/automotive/ai.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-motor-driver.h"

G_BEGIN_DECLS

#define LRG_TYPE_MOTOR_DRIVER_COMPONENT (lrg_motor_driver_component_get_type ())

/**
 * LrgMotorDriverComponent:
 *
 * `motor-driver3d` in levels, beside a `motor-vehicle3d`: somebody who drives it along a
 * `drive-line3d` with its pedals, its wheel and its lever, and minds what is in the way.
 * Disabled, it lets go of them all.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMotorDriverComponent, lrg_motor_driver_component, LRG, MOTOR_DRIVER_COMPONENT, LrgComponent)

/**
 * lrg_motor_driver_component_new:
 *
 * Returns: (transfer full): a new #LrgMotorDriverComponent
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgMotorDriverComponent * lrg_motor_driver_component_new (void);

/**
 * lrg_motor_driver_component_get_driver:
 * @self: an #LrgMotorDriverComponent
 *
 * Returns: (transfer none): who drives, to read or to give a line of one's own
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgMotorDriver * lrg_motor_driver_component_get_driver (LrgMotorDriverComponent *self);

/**
 * lrg_motor_driver_component_set_drive_line:
 * @self: an #LrgMotorDriverComponent
 * @line: (nullable): where to drive instead of the `drive-line3d` that `line` names; %NULL:
 *   along that again
 *
 * It is not saved with a game: give it again after loading, before the next step.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_motor_driver_component_set_drive_line (LrgMotorDriverComponent *self,
                                                LrgDriveLine            *line);

/**
 * lrg_motor_driver_component_get_in_way:
 * @self: an #LrgMotorDriverComponent
 * @gap: (out) (optional): m between its bumper and that
 *
 * Returns: the physics body that is in its way, or %LRG_PHYSICS_NO_BODY
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
guint lrg_motor_driver_component_get_in_way (LrgMotorDriverComponent *self,
                                             gdouble                 *gap);

G_END_DECLS
