/* lrg-pusher-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPusherComponent ("pusher3d"): lets whoever walks push what stands in the way, as
 * hard as a person can.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"

G_BEGIN_DECLS

#define LRG_TYPE_PUSHER_COMPONENT (lrg_pusher_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPusherComponent, lrg_pusher_component, LRG, PUSHER_COMPONENT, LrgComponent)

/**
 * lrg_pusher_component_new:
 *
 * It pushes when #LrgWeightSettings:pushing or its own #LrgPusherComponent:pushes is
 * on.
 *
 * Returns: (transfer full): a new #LrgPusherComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgPusherComponent * lrg_pusher_component_new (void);

/**
 * lrg_pusher_component_walk:
 * @self: an #LrgPusherComponent
 * @velocity: (array fixed-size=3) (nullable): where they want to go, m/s; %NULL to
 *   stop
 *
 * Say it for a character that a wall or a safe holds up: it does not move, but it
 * pushes.  Without it the way the entity moves counts.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
void lrg_pusher_component_walk (LrgPusherComponent *self,
                                const gfloat       *velocity);

/**
 * lrg_pusher_component_get_body:
 * @self: an #LrgPusherComponent
 * @force: (out) (optional): with how much, N
 *
 * Returns: the body that is being pushed, %LRG_PHYSICS_NO_BODY for none
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pusher_component_get_body (LrgPusherComponent *self,
                                     gfloat             *force);

G_END_DECLS
