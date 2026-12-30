/* lrg-terrain-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-terrain-component.h"

G_BEGIN_DECLS

/* Takes a rectangle of the world (x and z) out of the body of a terrain, for ground that has
 * its own there.  It grows to whole cells of the terrain, and @low and @high get that.
 * NULL: nothing is taken out.  FALSE: the terrain is turned, has no asset or lies elsewhere. */
G_GNUC_INTERNAL gboolean _lrg_terrain_component_set_cut (LrgTerrainComponent *self,
                                                         gdouble             *low,
                                                         gdouble             *high);

G_END_DECLS
