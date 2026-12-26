/* lrg-rod-component.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgRodComponent: a stick, wire or tuft that bends and springs back.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../substance/lrg-stuff.h"
#include "lrg-soft-rods.h"

G_BEGIN_DECLS

#define LRG_TYPE_ROD_COMPONENT (lrg_rod_component_get_type ())

/**
 * LrgRodComponent:
 *
 * `rod3d` in levels: an #LrgSoftRods from a point of its entity to one of a target, of the
 * level or to nowhere.  It bends, sways, is pushed by what it touches and pushes back, stays
 * bent and snaps, once `soft` is switched on (#LrgSubstanceParts).  An entity of its own with
 * a mesh renderer draws it.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgRodComponent, lrg_rod_component, LRG, ROD_COMPONENT, LrgComponent)

/**
 * lrg_rod_component_new:
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgRodComponent * lrg_rod_component_new (void);

/**
 * lrg_rod_component_set_stuff:
 * @self: an #LrgRodComponent
 * @stuff: (nullable): what it is made of, in the place of `material`
 *
 * For materials that have no name.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_rod_component_set_stuff (LrgRodComponent *self,
                                  const LrgStuff *stuff);

/**
 * lrg_rod_component_get_rods:
 * @self: an #LrgRodComponent
 *
 * Returns: (transfer none) (nullable): the rods, %NULL until what holds them is there
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgSoftRods * lrg_rod_component_get_rods (LrgRodComponent *self);

/**
 * lrg_rod_component_repair:
 * @self: an #LrgRodComponent
 *
 * A new one in its place, as it is described.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_rod_component_repair (LrgRodComponent *self);

G_END_DECLS
