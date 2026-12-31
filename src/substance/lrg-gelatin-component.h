/* lrg-gelatin-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGelatinComponent: a block of ballistic gelatine that is shot at.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "lrg-gelatin.h"

G_BEGIN_DECLS

#define LRG_TYPE_GELATIN_COMPONENT (lrg_gelatin_component_get_type ())

/**
 * LrgGelatinComponent:
 *
 * `gelatin3d` in levels: a clear block of ordnance gelatine, its long side along Z.  Each
 * bullet of an `air-gun3d` or `firearm3d` swells it, tears a track that stays, and is seen
 * where it stopped, with the shape that it has then.  Its entity needs a body of the size of
 * the block, or nothing hits it.
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGelatinComponent, lrg_gelatin_component, LRG, GELATIN_COMPONENT, LrgComponent)

/**
 * lrg_gelatin_component_new:
 *
 * Returns: (transfer full): a block of 15 x 15 x 40 cm
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
LrgGelatinComponent * lrg_gelatin_component_new (void);

/**
 * lrg_gelatin_component_get_gelatin:
 * @self: an #LrgGelatinComponent
 *
 * Returns: (transfer none): what is in it
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
LrgGelatin * lrg_gelatin_component_get_gelatin (LrgGelatinComponent *self);

/**
 * lrg_gelatin_component_strike:
 * @self: an #LrgGelatinComponent
 * @from: (array fixed-size=3): a place on the way of the bullet, in the world
 * @way: (array fixed-size=3): where it flies, in the world
 * @load: the bullet; it is changed to what is left of it behind the block
 * @yaw: (inout) (optional): radians that it is turned by
 *
 * What guns do; for bullets of a game's own.
 *
 * Returns: the number of its track, or -1 for a miss
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
gint lrg_gelatin_component_strike (LrgGelatinComponent *self,
                                   const gfloat        *from,
                                   const gfloat        *way,
                                   LrgLoad             *load,
                                   gdouble             *yaw);

/**
 * lrg_gelatin_component_clear:
 * @self: an #LrgGelatinComponent
 *
 * A new block.
 *
 * Since: 0.53
 */
LRG_AVAILABLE_IN_ALL
void lrg_gelatin_component_clear (LrgGelatinComponent *self);

G_END_DECLS
