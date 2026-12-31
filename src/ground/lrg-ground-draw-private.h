/* lrg-ground-draw-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What a ground component shows: the ground, what wheels and tracks print into it and what
 * they throw.  Only looks at the simulation.  Not installed.
 */

#pragma once

#include "../world3d/lrg-world3d.h"
#include "lrg-ground-blast.h"
#include "lrg-ground-renderer.h"
#include "lrg-ground-spray.h"

G_BEGIN_DECLS

typedef struct _LrgGroundDraw LrgGroundDraw;

G_GNUC_INTERNAL LrgGroundDraw     * _lrg_ground_draw_new          (LrgGround     *ground);
G_GNUC_INTERNAL void                _lrg_ground_draw_free         (LrgGroundDraw *self);
G_GNUC_INTERNAL LrgGroundRenderer * _lrg_ground_draw_get_renderer (LrgGroundDraw *self);
G_GNUC_INTERNAL LrgGroundSpray    * _lrg_ground_draw_get_spray    (LrgGroundDraw *self);
/* Ground with finer columns that lies in it; NULL: none */
G_GNUC_INTERNAL void                _lrg_ground_draw_set_fine     (LrgGroundDraw *self,
                                                                   LrgGround     *fine);

/* After each step of the world: what wheels and tracks have done in the last one. */
G_GNUC_INTERNAL void _lrg_ground_draw_follow (LrgGroundDraw *self,
                                              LrgWorld3D    *world,
                                              gboolean       prints,
                                              gfloat         spray);
/* What a blast throws, as far as it is only seen: lumps and dust. @ejecta has its clods last. */
G_GNUC_INTERNAL void _lrg_ground_draw_burst (LrgGroundDraw         *self,
                                             LrgGroundEjecta       *ejecta,
                                             const LrgGroundBlast  *blast,
                                             const LrgGroundCrater *crater,
                                             gfloat                 much);
/* For each picture, before it is collected; @rain falls, mm/h. */
G_GNUC_INTERNAL void _lrg_ground_draw_advance (LrgGroundDraw *self,
                                               gdouble        rain,
                                               gdouble        seconds);
/* For each picture, once everything has its place in it: what lies in buckets. */
G_GNUC_INTERNAL void _lrg_ground_draw_carry (LrgGroundDraw *self,
                                             LrgWorld3D    *world);
G_GNUC_INTERNAL void _lrg_ground_draw_collect (LrgGroundDraw       *self,
                                               LrgRenderList       *list,
                                               const LrgRenderItem *base);

G_END_DECLS
