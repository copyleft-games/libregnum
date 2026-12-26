/* lrg-groom-live-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * A coat whose strands change while it is drawn: wet, and later moved and cut.  Its
 * strands lie in the buffers of the card patch by patch, so that only what changed is
 * sent.  Not installed.
 */

#pragma once

#include "lrg-groom-private.h"
#include "../substance/lrg-coat-water.h"
#include "lrg-groom-motion-private.h"

G_BEGIN_DECLS

/* What water makes of one strand; all 0 changes nothing. */
typedef struct
{
	gfloat clump;
	gfloat dark;
	gfloat gloss;
	gfloat down;      /* m that it lies lower */
} GroomWet;

/* Which strand of a layer each strand goes to when it is wet. */
typedef struct
{
	guint    n;
	guint   *cell;    /* of the water, by strand */
	guint   *lead;    /* the strand its lock gathers round */
	GroomV3 *up;      /* n * n_points: away from the skin below each point, only of a layer that lies far beyond its roots; else NULL */
	gfloat  *high;    /* the same: how far the skin is */
} GroomLocks;

GroomLocks * _lrg_groom_locks_new  (LrgGroomCoat *coat,
                                    guint         layer,
                                    guint         n_strands,
                                    LrgCoatWater *water);
void         _lrg_groom_locks_free (GroomLocks   *locks);
void         _lrg_groom_wet_at     (LrgCoatWater *water,
                                    guint         cell,
                                    GroomWet     *wet);

/* Bends and colours the vertices of strand @strand from how they were built. */
void         _lrg_groom_wet_strand (const GroomCoatLayer *l,
                                    guint                 strand,
                                    const GroomLocks     *locks,
                                    const GroomWet       *wet,
                                    guint                 n,
                                    const gfloat         *uvs,
                                    gfloat               *positions,
                                    gfloat               *normals,
                                    gfloat               *colors);

/* Where the vertices and indices of each strand of a mesh of this layer begin, one
 * more than there are strands; free both.  Returns how many strands it draws. */
guint        _lrg_groom_coat_get_units (LrgGroomCoat   *coat,
                                        guint           layer,
                                        LrgGroomDetail  detail,
                                        guint         **out_vertices,
                                        gsize         **out_indices);

typedef struct _GroomLive GroomLive;

/* One layer in one detail on the card; NULL without a window or when it is empty. */
GroomLive *  _lrg_groom_live_new      (LrgGroomCoat   *coat,
                                       guint           layer,
                                       LrgGroomDetail  detail,
                                       LrgCoatWater   *water,
                                       LrgGroomMotion *motion);
void         _lrg_groom_live_free     (GroomLive      *live);

/* Whether the card knows whom each strand follows; it cannot without vertex arrays. */
gboolean     _lrg_groom_live_follows  (GroomLive      *live);

/* Sends what looks different since the last time; returns how many bytes. */
gsize        _lrg_groom_live_update   (GroomLive      *live);

/* The same strands of another coat, where their roots are within @radius of @center.
 * FALSE when the coat is built otherwise. */
gboolean     _lrg_groom_live_set_coat (GroomLive      *live,
                                       LrgGroomCoat   *coat,
                                       const gfloat   *center,
                                       gfloat          radius,
                                       gsize          *out_bytes);

/* the models, a share of each of which is drawn */
guint        _lrg_groom_live_get_n    (GroomLive      *live);
GrlModel *   _lrg_groom_live_get      (GroomLive      *live,
                                       guint           i);
gsize        _lrg_groom_live_get_size (GroomLive      *live);

G_END_DECLS
