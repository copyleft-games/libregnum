/* lrg-strap-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgStrapComponent: a strap, rope or cable between two bodies of a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-strap.h"

G_BEGIN_DECLS

#define LRG_TYPE_STRAP_COMPONENT (lrg_strap_component_get_type ())

/**
 * LrgStrapComponent:
 *
 * `strap3d` in levels: an #LrgStrap from a point of its entity to one of the
 * target, or of the level itself.  It pulls at both, hums, frays, snaps, and makes
 * a ribbon for the mesh renderer of an entity of its own, if there is one: the
 * component may sit on an empty entity below the body it is fastened to.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgStrapComponent, lrg_strap_component, LRG, STRAP_COMPONENT, LrgComponent)

/**
 * lrg_strap_component_new:
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgStrapComponent * lrg_strap_component_new (void);

/**
 * lrg_strap_component_set_stuff:
 * @self: an #LrgStrapComponent
 * @stuff: (nullable): what it is made of, in the place of `material`
 *
 * For materials that have no name.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_component_set_stuff (LrgStrapComponent *self,
                                    const LrgStuff    *stuff);

/**
 * lrg_strap_component_get_strap:
 * @self: an #LrgStrapComponent
 *
 * Returns: (transfer none) (nullable): the strap, %NULL until both ends are there
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
LrgStrap * lrg_strap_component_get_strap (LrgStrapComponent *self);

/**
 * lrg_strap_component_repair:
 * @self: an #LrgStrapComponent
 *
 * A new strap in its place, as it is described.
 *
 * Since: 0.38
 */
LRG_AVAILABLE_IN_ALL
void lrg_strap_component_repair (LrgStrapComponent *self);

G_END_DECLS
