/* lrg-shimmer-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Air over hot things bends the light that goes through it.  What is hot tells its world of a
 * warm column; the renderer adds those and the gas of flames up into angles, and moves the
 * picture behind by them.
 */

#pragma once

#include "lrg-flame.h"
#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

/* Warm air that rises from something */
typedef struct
{
	gfloat at[3];        /* its middle, m */
	gfloat along[3];     /* half of its length; 0 for a round one */
	gfloat radius;       /* m */
	gfloat kelvin;       /* over the air, at its surface */
	gfloat wind[3];      /* m/s */
	gfloat strength;     /* 1 for what is really there */
} ShimmerColumn;

/* Of @key, from now on for half a second: whoever is hot says it again in each step. */
G_GNUC_INTERNAL void     _lrg_shimmer_give    (LrgWorld3D          *world,
                                               gconstpointer        key,
                                               const ShimmerColumn *column);
/* Whether something in @world has warm air over it.  Called once for each picture. */
G_GNUC_INTERNAL gboolean _lrg_shimmer_is_seen (LrgWorld3D          *world);

typedef struct _LrgShimmer LrgShimmer;

G_GNUC_INTERNAL LrgShimmer * _lrg_shimmer_new  (void);
G_GNUC_INTERNAL void         _lrg_shimmer_free (LrgShimmer *self);
/* Bends the image in the framebuffer that is bound, @width by @height.  @flames: of LrgFlame. */
G_GNUC_INTERNAL gboolean     _lrg_shimmer_render (LrgShimmer    *self,
                                                  LrgWorld3D    *world,
                                                  GPtrArray     *flames,
                                                  guint          depth_texture,
                                                  gint           width,
                                                  gint           height,
                                                  const gfloat  *view,
                                                  const gfloat  *projection,
                                                  const gdouble *origin,
                                                  gdouble        time,
                                                  GError       **error);

/* Light through air at 0 C and up: n - 1 goes with the density; at 15 C, for the yellow of
 * sodium, 2.77e-4 (Kaye and Laby, quoted) */
#define SHIMMER_AIR (2.77e-4f)

G_END_DECLS
