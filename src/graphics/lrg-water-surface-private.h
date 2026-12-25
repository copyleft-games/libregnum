/* lrg-water-surface-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What liquids tell the surface they are drawn with.  Not installed.
 */

#pragma once

#include "lrg-water-surface.h"

G_BEGIN_DECLS

/* The triangles of the next lrg_water_surface_set_moving_mesh() from index @first on are
 * not the top of the body: sheets that fall. */
G_GNUC_INTERNAL void _lrg_water_surface_set_loose (LrgWaterSurface *self,
                                                   gsize            first);

/* Whether the eye is in the body in the next draw. */
G_GNUC_INTERNAL void _lrg_water_surface_set_under (LrgWaterSurface *self,
                                                   gboolean         under);

G_END_DECLS
