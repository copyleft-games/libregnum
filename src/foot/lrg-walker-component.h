/* lrg-walker-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * `walker3d`: feet for somebody in a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-stride.h"

G_BEGIN_DECLS

/**
 * LRG_FOOT_SYSTEM_FOOTING:
 *
 * The switch of feet that are planted, slip and sink.  It is on where somebody has a
 * `walker3d` and nobody says otherwise; off, the animation walks as if there were none.
 *
 * Since: 0.51
 */
#define LRG_FOOT_SYSTEM_FOOTING "footing"

#define LRG_TYPE_WALKER_COMPONENT (lrg_walker_component_get_type ())

/**
 * LrgWalkerComponent:
 *
 * Feet for the entity it is on.  Whoever moves the entity goes on doing so; this puts an
 * #LrgStride under it, tells that what the level has underfoot, and gives the legs of a
 * `person3d` beside it to those feet.
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgWalkerComponent, lrg_walker_component, LRG, WALKER_COMPONENT, LrgComponent)

/**
 * lrg_walker_component_new:
 *
 * Returns: (transfer full): a new #LrgWalkerComponent
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgWalkerComponent * lrg_walker_component_new (void);

/**
 * lrg_walker_component_get_stride:
 * @self: an #LrgWalkerComponent
 *
 * Returns: (transfer none) (nullable): its feet, once it is in a level and has made a step
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
LrgStride * lrg_walker_component_get_stride (LrgWalkerComponent *self);

/**
 * lrg_walker_component_get_up:
 * @self: an #LrgWalkerComponent
 *
 * After a fall: both feet are under the body again.
 *
 * Since: 0.51
 */
LRG_AVAILABLE_IN_ALL
void lrg_walker_component_get_up (LrgWalkerComponent *self);

G_END_DECLS
