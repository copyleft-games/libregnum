/* lrg-texel-map-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the mesh painter, the mesh baker and the automatic rig share: which
 * texels a mesh's uvs cover and where on the mesh each one is, the texels
 * around the charts and what they copy, vertices at one position, and a
 * parallel loop.
 */

#pragma once

#include <glib.h>
#include "lrg-mesh-data.h"

G_BEGIN_DECLS

#define LRG_TEXEL_NONE (G_MAXUINT32)

/* The place on the mesh whose uv is the centre of @texel (y * width + x);
 * for a texel only touched by the edge of a chart, the nearest place. */
typedef struct
{
	guint32 texel;
	guint32 triangle;
	gfloat  u;          /* weight of the second vertex */
	gfloat  v;          /* weight of the third vertex */
} LrgTexelSample;

typedef struct
{
	guint           width;
	guint           height;
	LrgTexelSample *samples;     /* a texel may appear more than once */
	gsize           n_samples;
	guint32        *first;       /* per texel: its first sample, or LRG_TEXEL_NONE */
} LrgTexelMap;

/* A texel outside every chart, and the covered one nearest to it. */
typedef struct
{
	guint32 texel;
	guint32 source;
} LrgTexelCopy;

/*
 * Rasterises the uvs (@target: UV or UV2).  With @wrap uvs outside 0 .. 1
 * repeat the texture; without, what is outside is left out.  With
 * @first_only a texel gets one sample, however many places share it.
 */
G_GNUC_INTERNAL LrgTexelMap * _lrg_texel_map_new (const LrgMeshData  *mesh,
                                                  LrgMeshAttribute    target,
                                                  guint               width,
                                                  guint               height,
                                                  gboolean            wrap,
                                                  gboolean            first_only,
                                                  GError            **error);

G_GNUC_INTERNAL void _lrg_texel_map_free (LrgTexelMap *map);

/*
 * The texels up to @padding texels away from the covered ones of a
 * @width x @height image, in rows.  @covered has a byte per texel.
 */
G_GNUC_INTERNAL LrgTexelCopy * _lrg_texel_gutter (const guint8 *covered,
                                                  guint         width,
                                                  guint         height,
                                                  guint         padding,
                                                  gsize        *out_n);

/*
 * Numbers the distinct positions: @out_map gives each vertex the number of
 * its position, in order of first appearance.  Returns how many there are.
 */
G_GNUC_INTERNAL guint _lrg_position_map (const gfloat *positions,
                                         guint         n_vertices,
                                         guint32      *out_map);

/* Runs @func over [0, n) in pieces of @grain, on @n_threads (0 = all). */
typedef void (*LrgRangeFunc) (gsize    first,
                              gsize    last,
                              gpointer user_data);

G_GNUC_INTERNAL void _lrg_parallel_for (gsize        n,
                                        gsize        grain,
                                        guint        n_threads,
                                        LrgRangeFunc func,
                                        gpointer     user_data);

G_END_DECLS
