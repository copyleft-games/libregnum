/* lrg-creature-component.h - an entity that lives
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

#define LRG_TYPE_CREATURE_COMPONENT (lrg_creature_component_get_type ())

/**
 * LrgCreatureComponent:
 *
 * `creature3d` in levels: the entity it is on is an animal or a person.  Where there is a
 * `life3d` it gets hungry and afraid, and goes where that takes it: by the `nav-agent3d`
 * beside it, or straight over the ground when there is none.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgCreatureComponent, lrg_creature_component, LRG, CREATURE_COMPONENT, LrgComponent)

/**
 * lrg_creature_component_new:
 * @species: (nullable): what it is
 *
 * Returns: (transfer full): a new #LrgCreatureComponent
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgCreatureComponent * lrg_creature_component_new (const gchar *species);

/**
 * lrg_creature_component_get_life:
 * @self: an #LrgCreatureComponent
 *
 * Returns: (transfer none) (nullable): what it lives in, %NULL before the first step
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgLife * lrg_creature_component_get_life (LrgCreatureComponent *self);

/**
 * lrg_creature_component_get_id:
 * @self: an #LrgCreatureComponent
 *
 * Returns: its number there, or 0
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
guint lrg_creature_component_get_id (LrgCreatureComponent *self);

/**
 * lrg_creature_component_read:
 * @self: an #LrgCreatureComponent
 * @out: (out caller-allocates): how it is with it
 *
 * Returns: %FALSE while it does not live anywhere
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_creature_component_read (LrgCreatureComponent *self,
                                      LrgLifeReading       *out);

G_END_DECLS
