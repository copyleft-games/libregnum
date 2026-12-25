/* lrg-condition-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgConditionWorldComponent ("condition-world3d") switches on, for a level, that
 * things remember what they have been through, and says what the weather is like;
 * LrgConditionComponent ("condition3d") is a thing that does.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-condition-store.h"

G_BEGIN_DECLS

#define LRG_TYPE_CONDITION_WORLD_COMPONENT (lrg_condition_world_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgConditionWorldComponent, lrg_condition_world_component, LRG, CONDITION_WORLD_COMPONENT, LrgComponent)

/**
 * lrg_condition_world_component_new:
 *
 * One for a level.  It starts from the block `condition:` of the project and has of
 * its own what #LrgConditionWorldComponent:kinds and
 * #LrgConditionWorldComponent:settings say.  Nothing is remembered while neither
 * switches it on.
 *
 * Returns: (transfer full): a new #LrgConditionWorldComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgConditionWorldComponent * lrg_condition_world_component_new (void);

/**
 * lrg_condition_world_component_get_store:
 * @self: an #LrgConditionWorldComponent
 *
 * Returns: (transfer none) (nullable): what remembers the things of the level, for
 *   saves, other players and things without an entity; %NULL while nothing is switched
 *   on
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgConditionStore * lrg_condition_world_component_get_store (LrgConditionWorldComponent *self);

#define LRG_TYPE_CONDITION_COMPONENT (lrg_condition_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgConditionComponent, lrg_condition_component, LRG, CONDITION_COMPONENT, LrgComponent)

/**
 * lrg_condition_component_new:
 * @material: (nullable): a material of the library: "cotton"
 * @thickness: m
 *
 * Its shape is that of the mesh renderer beside it, without one a square metre.
 *
 * Returns: (transfer full): a new #LrgConditionComponent
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgConditionComponent * lrg_condition_component_new (const gchar *material,
                                                     gdouble      thickness);

/**
 * lrg_condition_component_get_condition:
 * @self: an #LrgConditionComponent
 *
 * Returns: (transfer none) (nullable): what it has been through, true for now, until
 *   the next frame; %NULL while nothing is remembered of it
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
const LrgCondition * lrg_condition_component_get_condition (LrgConditionComponent *self);

/**
 * lrg_condition_component_get_id:
 * @self: an #LrgConditionComponent
 *
 * Returns: its number in the store: from the path of its entity, so the same after a
 *   save and for each player
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
guint32 lrg_condition_component_get_id (LrgConditionComponent *self);

/**
 * lrg_condition_component_happen:
 * @self: an #LrgConditionComponent
 * @name: a channel or a layer: "film" for a splash of water, "wear", "mud"
 * @position: (nullable) (array fixed-size=3): where, in the world; %NULL for all over
 * @radius: m
 * @amount: kg; for a level as much in the middle; for "wear" and "rust" m3
 *
 * Something happens to it.
 *
 * Returns: what found room, 0 when it is not remembered
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_condition_component_happen (LrgConditionComponent *self,
                                        const gchar           *name,
                                        const gfloat          *position,
                                        gdouble                radius,
                                        gdouble                amount);

G_END_DECLS
