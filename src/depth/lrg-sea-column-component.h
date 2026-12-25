/* lrg-sea-column-component.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgSeaColumnComponent: what the sea of a level is like from its surface down.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../ecs/lrg-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-sea-column.h"

G_BEGIN_DECLS

#define LRG_TYPE_SEA_COLUMN_COMPONENT (lrg_sea_column_component_get_type ())

/**
 * LrgSeaColumnComponent:
 *
 * Salt and warmth of the sea, for the hulls of a level (sea-column3d).  With
 * a size it is the sea as well: a box of still water with its surface at the
 * entity, in which bodies float.  Without one the water is whatever else is in
 * the level: water3d with liquid3d.
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSeaColumnComponent, lrg_sea_column_component, LRG, SEA_COLUMN_COMPONENT, LrgComponent)

/**
 * lrg_sea_column_component_new:
 *
 * Returns: (transfer full): an ocean of 283.15 K at the top and 277.15 K far down
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSeaColumnComponent * lrg_sea_column_component_new (void);

/**
 * lrg_sea_column_component_find:
 * @world: a level
 *
 * Returns: (transfer none) (nullable): the first in @world that is switched on
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSeaColumnComponent * lrg_sea_column_component_find (LrgWorld3D *world);

/**
 * lrg_sea_column_component_get_column:
 * @self: an #LrgSeaColumnComponent
 *
 * Returns: (transfer none): the water, for the gravity of the level
 *
 * Since: 0.36
 */
LRG_AVAILABLE_IN_ALL
LrgSeaColumn * lrg_sea_column_component_get_column (LrgSeaColumnComponent *self);

G_END_DECLS
