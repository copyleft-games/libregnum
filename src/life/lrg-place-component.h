/* lrg-place-component.h - a place in a level that is good for something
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

#define LRG_TYPE_PLACE_COMPONENT (lrg_place_component_get_type ())

/**
 * LrgPlaceComponent:
 *
 * `place3d` in levels: where its entity is, somebody can sleep, eat, drink, take shelter or
 * work.  It belongs to the `life3d` of the level and moves with its entity.  In there it is
 * called as its entity is, so that a routine can ask for it by name.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPlaceComponent, lrg_place_component, LRG, PLACE_COMPONENT, LrgComponent)

/**
 * lrg_place_component_new:
 * @kind: (nullable): what it is for: "bed", "water", "grass", "work"
 *
 * Returns: (transfer full): a new #LrgPlaceComponent
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgPlaceComponent * lrg_place_component_new (const gchar *kind);

/**
 * lrg_place_component_get_id:
 * @self: an #LrgPlaceComponent
 *
 * Returns: its number in the #LrgLife of the level; 0 before the first step, and when
 *   nothing is left of it
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_place_component_get_id (LrgPlaceComponent *self);

/**
 * lrg_place_component_get_n_users:
 * @self: an #LrgPlaceComponent
 *
 * Returns: how many are there and about it; not those who are still on their way
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_place_component_get_n_users (LrgPlaceComponent *self);

G_END_DECLS
