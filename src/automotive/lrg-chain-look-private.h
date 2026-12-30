/* lrg-chain-look-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Snow chains, as they are drawn on a tire.  Not installed.
 */

#pragma once

#include "../world3d/lrg-world3d.h"

G_BEGIN_DECLS

typedef struct _LrgChainLook LrgChainLook;

G_GNUC_INTERNAL LrgChainLook * _lrg_chain_look_new     (void);
G_GNUC_INTERNAL void           _lrg_chain_look_free    (LrgChainLook *self);

/* Adds the chains of a tire to a picture: @tire is its entity, the axle along Z.  @twin is the
 * distance between the middles of twins, of which each has its own; 0: one tire. */
G_GNUC_INTERNAL void           _lrg_chain_look_collect (LrgChainLook  *self,
                                                        LrgComponent  *car,
                                                        LrgEntity3D   *tire,
                                                        gfloat         radius,
                                                        gfloat         width,
                                                        gfloat         rim,
                                                        gfloat         twin,
                                                        LrgRenderList *list);

/* The links as triangles: 3 numbers for each corner in @at and @normals. Free with g_array_unref(). */
G_GNUC_INTERNAL guint          _lrg_chain_look_build   (gfloat         radius,
                                                        gfloat         width,
                                                        gfloat         rim,
                                                        gfloat         twin,
                                                        GArray        *at,
                                                        GArray        *normals,
                                                        GArray        *faces);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgChainLook, _lrg_chain_look_free)

G_END_DECLS
