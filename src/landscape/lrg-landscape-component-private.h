/* lrg-landscape-component-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "../ground/lrg-ground-renderer.h"
#include "lrg-landscape-component.h"

G_BEGIN_DECLS

/* Takes a rectangle of the world (x and z) out of the body of a landscape, for ground that has
 * its own there; it grows to whole cells.  NULL: nothing is taken out.  FALSE: it is not all on
 * this land. */
G_GNUC_INTERNAL gboolean _lrg_landscape_component_set_cut (LrgLandscapeComponent *self,
                                                           gdouble               *low,
                                                           gdouble               *high);

/* What draws ground of its own there: where it does, neither the land nor its grass is drawn.
 * NULL: none. */
G_GNUC_INTERNAL void _lrg_landscape_component_set_ground_renderer (LrgLandscapeComponent *self,
                                                                   LrgGroundRenderer     *renderer);

G_END_DECLS
