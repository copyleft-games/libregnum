/* lrg-surf-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the ocean and its drawing need of the surf.  Private.
 */

#pragma once

#include "lrg-surf.h"

G_BEGIN_DECLS

/* Four numbers for each cell: world y of the surface, the depth, how much it
 * counts against the sea, how much it breaks (0 to 1). */
G_GNUC_INTERNAL void     _lrg_surf_write      (LrgSurf *self,
                                               gfloat  *out);
G_GNUC_INTERNAL guint    _lrg_surf_get_serial (LrgSurf *self);

/* Where the sea's waves have been carried by a current (_lrg_ocean). */
G_GNUC_INTERNAL void     _lrg_surf_set_shift  (LrgSurf *self,
                                               gdouble  x,
                                               gdouble  z);

/* W/m2 of breaking around a point, and where most of it is. */
G_GNUC_INTERNAL gfloat   _lrg_surf_listen     (LrgSurf *self,
                                               gdouble  x,
                                               gdouble  z,
                                               gfloat  *out_place);

/* What is left of the sea's waves over water of @depth: they cannot be higher
 * than some part of it (Thornton and Guza 1982: 0.42 of it for the root mean
 * square, 0.6 for the significant height). */
static inline gfloat
_lrg_surf_share (gfloat depth,
                 gfloat significant)
{
	return depth <= 0.0f ? 0.0f : depth > 5.0f * significant ? 1.0f : tanhf (0.6f * depth / MAX (significant, 1e-3f));
}

G_END_DECLS
