/* lrg-shooter-component.h - somebody who holds a gun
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
#include "../ecs/lrg-component.h"
#include "lrg-aim.h"
#include "lrg-firearm-component.h"

G_BEGIN_DECLS

/**
 * LRG_FIREARM_SYSTEM_HANDLING:
 *
 * The switch for guns that kick and sway in the hands of a `shooter3d`.  Off: they stay
 * where they are aimed.  Off until it is asked for.
 *
 * Since: 0.52
 */
#define LRG_FIREARM_SYSTEM_HANDLING "handling"

/**
 * LRG_FIREARM_SYSTEM_PROJECTILES:
 *
 * The switch for bullets that are made of parts, by the #LrgProjectile of their cartridge.
 * Off: they are a lump of lead in a jacket, whatever that says.  Off until it is asked for.
 *
 * Since: 0.53
 */
#define LRG_FIREARM_SYSTEM_PROJECTILES "projectiles"

#define LRG_TYPE_SHOOTER_COMPONENT (lrg_shooter_component_get_type ())

/**
 * LrgShooterComponent:
 *
 * `shooter3d` in levels, beside a `person3d`: they hold the gun that it names, with its
 * sights between their eye and what they aim at, both hands on its grips and a finger on
 * the trigger.  When the action asks for a hand (a slide to rack, a magazine to change) a
 * hand does that.
 *
 * Entities of the gun called `GripRight` and `GripLeft` say where hands hold it: +Y goes
 * along the grip towards the thumb, -Z is where the fingers point before they close.
 * `TriggerPoint` is where the finger lies, `GripSlide` (below the part that moves) and
 * `GripMagazine` what the other hand takes hold of.
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgShooterComponent, lrg_shooter_component, LRG, SHOOTER_COMPONENT, LrgComponent)

/**
 * lrg_shooter_component_new:
 *
 * Returns: (transfer full): a new #LrgShooterComponent
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgShooterComponent * lrg_shooter_component_new (void);

/**
 * lrg_shooter_component_aim_at:
 * @self: an #LrgShooterComponent
 * @point: (nullable) (array fixed-size=3): a place in the world; %NULL: what the property
 *   `target` names, or straight ahead
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_shooter_component_aim_at (LrgShooterComponent *self,
                                   const gfloat        *point);

/**
 * lrg_shooter_component_get_gun:
 * @self: an #LrgShooterComponent
 *
 * Returns: (transfer none) (nullable): what they hold
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
LrgFirearmComponent * lrg_shooter_component_get_gun (LrgShooterComponent *self);

/**
 * lrg_shooter_component_get_aim:
 * @self: an #LrgShooterComponent
 * @out: (out caller-allocates): where the gun is beside where it is aimed
 *
 * Since: 0.52
 */
LRG_AVAILABLE_IN_ALL
void lrg_shooter_component_get_aim (LrgShooterComponent *self,
                                    LrgAim              *out);

G_END_DECLS
