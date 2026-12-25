/* lrg-fastening-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgFasteningComponent: nails, welds, glue between two bodies of a level.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-fastened.h"

G_BEGIN_DECLS

#define LRG_TYPE_FASTENING_COMPONENT (lrg_fastening_component_get_type ())

/**
 * LrgFasteningComponent:
 *
 * `fastening3d` in levels.  Its entity and the target, or the level itself, are
 * one as long as it holds: an #LrgJoint carries the load, an #LrgFastened says
 * what becomes of it.  The heads are on the side of its own entity.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgFasteningComponent, lrg_fastening_component, LRG, FASTENING_COMPONENT, LrgComponent)

/**
 * lrg_fastening_component_new:
 * @law: the name of a law, see lrg_fastening_register_law()
 *
 * Returns: (transfer full): a new component
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgFasteningComponent * lrg_fastening_component_new (const gchar *law);

/**
 * lrg_fastening_component_set_stuffs:
 * @self: an #LrgFasteningComponent
 * @near: (nullable): what its own entity is made of, in the place of `near-material`
 * @far: (nullable): what the target is made of
 *
 * For materials that have no name.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastening_component_set_stuffs (LrgFasteningComponent *self,
                                         const LrgStuff        *near,
                                         const LrgStuff        *far);

/**
 * lrg_fastening_component_get_fastened:
 * @self: an #LrgFasteningComponent
 *
 * Returns: (transfer none) (nullable): the joint, %NULL until both bodies are there
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
LrgFastened * lrg_fastening_component_get_fastened (LrgFasteningComponent *self);

/**
 * lrg_fastening_component_repair:
 * @self: an #LrgFasteningComponent
 *
 * Makes it whole, in the place the two are in now.
 *
 * Since: 0.37
 */
LRG_AVAILABLE_IN_ALL
void lrg_fastening_component_repair (LrgFasteningComponent *self);

G_END_DECLS
