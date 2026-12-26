/* lrg-groom-wear-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#pragma once

#include "lrg-groom-coat.h"
#include "../scene/lrg-mesh-data.h"

G_BEGIN_DECLS

/* Something worn on a head, as it is seen from the middle of the skull. */
typedef struct _GroomWorn GroomWorn;

G_GNUC_INTERNAL
GroomWorn *    _lrg_groom_worn_new      (const LrgMeshData *worn,
                                         const LrgMeshData *head,
                                         const gfloat      *middle);
G_GNUC_INTERNAL
void           _lrg_groom_worn_free     (GroomWorn         *self);
/* whether it lies over a place, and how far below its inside that is, below 0 above it */
G_GNUC_INTERNAL
gboolean       _lrg_groom_worn_covers   (const GroomWorn   *self,
                                         const gfloat      *point,
                                         gfloat            *out_depth);
/* All from the middle to its outside, as something hair cannot get into. */
G_GNUC_INTERNAL
LrgMeshData *  _lrg_groom_worn_to_solid (const GroomWorn   *self);
/* A copy whose hair lies under it.  @tucks: what would come out below goes back up. */
G_GNUC_INTERNAL
LrgGroomCoat * _lrg_groom_coat_press    (LrgGroomCoat      *self,
                                         const GroomWorn   *worn,
                                         gboolean           tucks);
/* in lrg-groom-coat.c */
G_GNUC_INTERNAL
LrgGroomCoat * _lrg_groom_coat_copy     (LrgGroomCoat      *self);

G_END_DECLS
