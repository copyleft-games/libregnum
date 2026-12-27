/* lrg-life-component.h - what lives in a level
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
#include "../world3d/lrg-world3d.h"
#include "lrg-ecology.h"
#include "lrg-life.h"

G_BEGIN_DECLS

#define LRG_TYPE_LIFE_COMPONENT (lrg_life_component_get_type ())

/**
 * LrgLifeComponent:
 *
 * `life3d` in levels: one of them, anywhere.  It has the clock, the weather and the
 * #LrgLife of the level, takes up every #LrgCreatureComponent in it and lets them live.
 * Without one they stand there.
 *
 * It is an #LrgSaveable for saved games and an #LrgSimStateful for rollback.
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgLifeComponent, lrg_life_component, LRG, LIFE_COMPONENT, LrgComponent)

/**
 * lrg_life_component_new:
 *
 * Returns: (transfer full): a new #LrgLifeComponent
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgLifeComponent * lrg_life_component_new (void);

/**
 * lrg_life_component_find:
 * @world: a level
 *
 * Returns: (transfer none) (nullable): the first one in it that is enabled
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgLifeComponent * lrg_life_component_find (LrgWorld3D *world);

/**
 * lrg_life_component_get_life:
 * @self: an #LrgLifeComponent
 *
 * Returns: (transfer none): what does the work
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgLife * lrg_life_component_get_life (LrgLifeComponent *self);

/**
 * lrg_life_component_get_ecology:
 * @self: an #LrgLifeComponent
 *
 * Returns: (transfer none) (nullable): what its `region3d` make up; %NULL without any, and
 *   before the first step
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgEcology * lrg_life_component_get_ecology (LrgLifeComponent *self);

/**
 * lrg_life_component_get_clock:
 * @self: an #LrgLifeComponent
 *
 * Returns: (transfer none): the time of the level
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgWorldClock * lrg_life_component_get_clock (LrgLifeComponent *self);

/**
 * lrg_life_component_find_creature:
 * @self: an #LrgLifeComponent
 * @id: the number of a creature in its #LrgLife
 *
 * Returns: (transfer none) (nullable): the entity that it is, or %NULL when it is none of
 *   the level
 *
 * Since: 0.43
 */
LRG_AVAILABLE_IN_ALL
LrgEntity3D * lrg_life_component_find_creature (LrgLifeComponent *self,
                                                guint             id);

G_END_DECLS
