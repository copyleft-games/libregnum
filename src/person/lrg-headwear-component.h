/* lrg-headwear-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../world3d/lrg-entity3d.h"
#include "lrg-headwear.h"

G_BEGIN_DECLS

#define LRG_TYPE_HEADWEAR_COMPONENT (lrg_headwear_component_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHeadwearComponent, lrg_headwear_component, LRG, HEADWEAR_COMPONENT, LrgComponent)

/**
 * lrg_headwear_component_new:
 * @wears: (nullable): `hat:cap`, `FILE#NAME`, `none`; %NULL for what the person's file says
 *
 * Beside an #LrgPersonComponent: what they wear on their head is a thing of the world.  Wind
 * takes hold of it, it stays behind when the head goes away under it too fast, it is knocked
 * off, falls and lies there, and the hair that was under it gets up again.  `headwear3d` in a
 * level.
 *
 * Returns: (transfer full): the component
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgHeadwearComponent * lrg_headwear_component_new (const gchar *wears);

/**
 * lrg_headwear_component_get_headwear:
 * @self: an #LrgHeadwearComponent
 *
 * Returns: (transfer none) (nullable): what is worn, or lies somewhere; %NULL for nothing, and
 *   before the person is there
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgHeadwear * lrg_headwear_component_get_headwear (LrgHeadwearComponent *self);

/**
 * lrg_headwear_component_is_worn:
 * @self: an #LrgHeadwearComponent
 *
 * Returns: whether it is on the head
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_headwear_component_is_worn (LrgHeadwearComponent *self);

/**
 * lrg_headwear_component_get_entity:
 * @self: an #LrgHeadwearComponent
 *
 * Returns: (transfer none) (nullable): the thing in the world after it came off
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgEntity3D * lrg_headwear_component_get_entity (LrgHeadwearComponent *self);

/**
 * lrg_headwear_component_take_off:
 * @self: an #LrgHeadwearComponent
 * @velocity: (nullable) (array fixed-size=3): m/s it is thrown with, on top of that of the
 *   head; %NULL to let it fall
 *
 * Returns: (transfer none) (nullable): the thing in the world; %NULL when nothing is worn
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgEntity3D * lrg_headwear_component_take_off (LrgHeadwearComponent *self,
                                               const gfloat         *velocity);

/**
 * lrg_headwear_component_put_on:
 * @self: an #LrgHeadwearComponent
 *
 * Puts it back on the head, from wherever it lies.
 *
 * Returns: %FALSE when there is nothing to put on
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_headwear_component_put_on (LrgHeadwearComponent *self);

/**
 * lrg_headwear_component_strike:
 * @self: an #LrgHeadwearComponent
 * @direction: (array fixed-size=3): where the blow goes, in the world
 * @mass: kg of what strikes
 * @speed: m/s
 * @radius: m, how round it is there
 * @blow: (out caller-allocates) (optional): what the head got
 *
 * A blow on the head, with what is worn or bare (lrg_headwear_take_blow()).  It pushes the
 * head, may knock off what is worn, and where the part `living` is on whoever loses
 * consciousness more likely than not does.  What falls on them by itself does the same.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_headwear_component_strike (LrgHeadwearComponent *self,
                                    const gfloat         *direction,
                                    gdouble               mass,
                                    gdouble               speed,
                                    gdouble               radius,
                                    LrgHeadBlow          *blow);

G_END_DECLS
