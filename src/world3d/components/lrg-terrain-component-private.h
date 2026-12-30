/* lrg-terrain-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../../ground/lrg-ground-renderer.h"
#include "lrg-terrain-component.h"

G_BEGIN_DECLS

/* Takes a rectangle of the world (x and z) out of the body of a terrain, for ground that has
 * its own there.  It grows to whole cells of the terrain, and @low and @high get that.
 * NULL: nothing is taken out.  FALSE: the terrain is turned, has no asset or lies elsewhere. */
G_GNUC_INTERNAL gboolean _lrg_terrain_component_set_cut (LrgTerrainComponent *self,
                                                         gdouble             *low,
                                                         gdouble             *high);

/* What draws ground of its own there: where it does, the terrain is not drawn.  NULL: none. */
G_GNUC_INTERNAL void                _lrg_terrain_component_set_ground_renderer (LrgTerrainComponent *self,
                                                                                LrgGroundRenderer   *renderer);
G_GNUC_INTERNAL LrgGroundRenderer * _lrg_terrain_component_get_ground_renderer (LrgTerrainComponent *self);

G_END_DECLS
