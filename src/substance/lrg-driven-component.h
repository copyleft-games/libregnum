/* lrg-driven-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgDrivenComponent: a nail, a spike or a stake in a level that can be driven.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-driven.h"

G_BEGIN_DECLS

#define LRG_TYPE_DRIVEN_COMPONENT (lrg_driven_component_get_type ())

/**
 * LrgDrivenComponent:
 *
 * `driven3d` in levels.  Its entity is the place where the nail goes in, on the face of
 * what it stands in, and minus y of it the way it goes.  Make it a child of a board that
 * moves.  Whatever hits its head drives it, by its mass, speed and material, while
 * "striking" is on; home, it holds the two things together while "joints" is on too.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgDrivenComponent, lrg_driven_component, LRG, DRIVEN_COMPONENT, LrgComponent)

/**
 * lrg_driven_component_new:
 * @made_of: (nullable): what the nail is made of; %NULL: nail wire
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgDrivenComponent * lrg_driven_component_new (const gchar *made_of);

/**
 * lrg_driven_component_get_driven:
 * @self: an #LrgDrivenComponent
 *
 * Its state, to be read, saved with lrg_driven_save_state() for a guest, or set there
 * with lrg_driven_load_state(): what is seen follows.
 *
 * Returns: (transfer none) (nullable): the nail, %NULL until it is in a level
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgDriven * lrg_driven_component_get_driven (LrgDrivenComponent *self);

/**
 * lrg_driven_component_strike:
 * @self: an #LrgDrivenComponent
 * @striker: what strikes it on its head
 * @direction: (array fixed-size=3): the way that goes, in the world
 * @speed: m/s
 *
 * One blow without a body: a hammer that is only a picture.  Nothing happens to what
 * struck; what is returned says what should.
 *
 * Returns: (transfer full) (nullable): what came of it, the nail as the second; %NULL
 *   when "striking" is off for it, or it is a guest's, where the host says what happens
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgStrike * lrg_driven_component_strike (LrgDrivenComponent *self,
                                         const LrgStriker   *striker,
                                         const gfloat       *direction,
                                         gdouble             speed);

/**
 * lrg_driven_component_pull:
 * @self: an #LrgDrivenComponent
 * @force: N along it, outwards
 *
 * Pulls at it.  When it comes out it falls, and holds nothing any more.
 *
 * Returns: whether it came out
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_driven_component_pull (LrgDrivenComponent *self,
                                    gdouble             force);

G_END_DECLS
