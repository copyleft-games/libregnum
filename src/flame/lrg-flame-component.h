/* lrg-flame-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../ecs/lrg-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-flame.h"

G_BEGIN_DECLS

/**
 * LRG_FLAME_SYSTEM_FLAMES:
 *
 * The switch for burning gas in the fires of a `fire3d`.  Off: small pictures of flames, as
 * before 0.54.  A `flame3d` burns without it.
 *
 * Since: 0.54
 */
#define LRG_FLAME_SYSTEM_FLAMES "flames"

#define LRG_TYPE_FLAME_COMPONENT (lrg_flame_component_get_type ())

/**
 * LrgFlameComponent:
 *
 * `flame3d` in levels: something that gives off gas that burns: a log, a burner, a pool of
 * oil.  What burns alike and stands near each other shares one #LrgFlame, which follows the
 * wind of the level's air, goes round what is solid, lights the level and gives its smoke to
 * the smoke of that air.  Without a graphics card that can compute nothing is seen.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFlameComponent, lrg_flame_component, LRG, FLAME_COMPONENT, LrgComponent)

/**
 * lrg_flame_component_new:
 * @kind: what burns
 * @watts: heat that it gives
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
LrgFlameComponent * lrg_flame_component_new (LrgFlameKind kind,
                                             gdouble      watts);

/**
 * lrg_flame_component_get_flame:
 * @self: an #LrgFlameComponent
 *
 * Returns: (transfer none) (nullable): the box that it burns in, which others may burn in too
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
LrgFlame * lrg_flame_component_get_flame (LrgFlameComponent *self);

/**
 * lrg_flame_component_set_fuel:
 * @self: an #LrgFlameComponent
 * @fuel: (nullable): a fuel of your own, or %NULL for that of its kind
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_component_set_fuel (LrgFlameComponent  *self,
                                   const LrgFlameFuel *fuel);

/**
 * lrg_flame_component_set_offline:
 * @world: a level
 * @offline: whether its flames wait for the graphics card in each step
 *
 * For films, which come out the same each time then.
 *
 * Since: 0.54
 */
LRG_AVAILABLE_IN_ALL
void lrg_flame_component_set_offline (LrgWorld3D *world,
                                      gboolean    offline);

G_END_DECLS
