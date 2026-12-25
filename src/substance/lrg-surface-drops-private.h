/* lrg-surface-drops-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What draws LrgSurfaceDrops needs to know of them.  Not installed.
 */

#pragma once

#include "lrg-surface-drops.h"
#include "lrg-surface-drops-renderer.h"

G_BEGIN_DECLS

/* A corner of the film: 12 floats. */
typedef struct
{
	gfloat position[3];
	gfloat thick;                /* m */
	gfloat normal[3];
	gfloat fog;                  /* 0 clear .. 1 fine dew */
	gfloat stain;                /* kg/m3 */
	gfloat soaked;               /* 0 dry .. 1 full */
	gfloat cover;                /* share of it that is under drops */
	gfloat bead;                 /* m, their mean radius */
} FilmVertex;

/* The triangles that have film or have drunk, as a list of corners.  @out grows. */
G_GNUC_INTERNAL guint _lrg_surface_drops_collect_film (LrgSurfaceDrops *self,
                                                       GArray          *out);

/* Counts up whenever something may have changed. */
G_GNUC_INTERNAL guint _lrg_surface_drops_get_serial   (LrgSurfaceDrops *self);

/* A box around all that is there, in the world; FALSE when that is nothing. */
G_GNUC_INTERNAL gboolean _lrg_surface_drops_get_bounds (LrgSurfaceDrops *self,
                                                        gfloat          *min,
                                                        gfloat          *max);

/* Where some eight of its points are, spread over it; how many. */
G_GNUC_INTERNAL guint    _lrg_surface_drops_get_places (LrgSurfaceDrops *self,
                                                        gfloat         (*out)[3]);

/* The depth of what the renderer drew last, for what works by depth after. */
G_GNUC_INTERNAL void     _lrg_surface_drops_renderer_draw_depth (LrgSurfaceDropsRenderer *self,
                                                                 LrgSurfaceDrops         *drops,
                                                                 LrgLightSet             *lights);

G_END_DECLS
