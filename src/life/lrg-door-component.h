/* lrg-door-component.h - a door that people open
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
#include "lrg-life.h"

G_BEGIN_DECLS

#define LRG_TYPE_DOOR_COMPONENT (lrg_door_component_get_type ())

/**
 * LrgDoorComponent:
 *
 * `door3d` in levels: turns its entity about its origin, or slides it, for those who want to
 * go through.  The door is closed as the entity stands in the level, and reaches from its
 * origin along its +X.  Whoever may not go through leaves the place behind it alone for an
 * hour of the game.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDoorComponent, lrg_door_component, LRG, DOOR_COMPONENT, LrgComponent)

/**
 * lrg_door_component_new:
 *
 * Returns: (transfer full): a new #LrgDoorComponent
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgDoorComponent * lrg_door_component_new (void);

/**
 * lrg_door_component_open:
 * @self: an #LrgDoorComponent
 *
 * Opens it, as a player does.  It closes again by itself after #LrgDoorComponent:stays.
 *
 * Returns: %FALSE when it is locked
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_door_component_open (LrgDoorComponent *self);

/**
 * lrg_door_component_close:
 * @self: an #LrgDoorComponent
 *
 * Closes it as soon as nobody stands in it.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
void lrg_door_component_close (LrgDoorComponent *self);

/**
 * lrg_door_component_get_openness:
 * @self: an #LrgDoorComponent
 *
 * Returns: how far it is open: 0 closed, 1 wide
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_door_component_get_openness (LrgDoorComponent *self);

G_END_DECLS
