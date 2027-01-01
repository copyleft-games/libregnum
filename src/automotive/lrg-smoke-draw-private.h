/* lrg-smoke-draw-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Draws the puffs of a component that makes smoke: of tires, of an exhaust.
 */

#pragma once

#include "../ecs/lrg-component.h"
#include "../world3d/lrg-world3d.h"
#include "lrg-tire-smoke-private.h"

G_BEGIN_DECLS

typedef struct _SmokeDraw SmokeDraw;

G_GNUC_INTERNAL SmokeDraw * _lrg_smoke_draw_new     (void);
/* On the thread of the window, if there is one. */
G_GNUC_INTERNAL void        _lrg_smoke_draw_free    (SmokeDraw       *self);
G_GNUC_INTERNAL gboolean    _lrg_smoke_draw_prewarm (SmokeDraw       *self);
/* The brightness of lights is read as a surface does, decoded from the screen's: so it is as dark at
 * night as all else.  Exhaust and the smoke of tires came before that and look as they did. */
G_GNUC_INTERNAL void        _lrg_smoke_draw_set_as_surfaces (SmokeDraw *self);
/* Whether it ends softly where it meets something, as it begins.  That costs a copy of how far
 * all in the picture is; smoke high above the ground can do without. */
G_GNUC_INTERNAL void _lrg_smoke_draw_set_soft (SmokeDraw *self,
                                               gboolean   soft);
/* How much lamps count for it, 1 as made. Below that it is also as dark as the night is: large
 * clouds far over a fire, which a glow near the road would not show. */
G_GNUC_INTERNAL void        _lrg_smoke_draw_set_lamps (SmokeDraw     *self,
                                                     gfloat           lamps);

/* Forgets the puffs of the last picture; then each puff of this one is added, and all of
 * them are given to the renderer as things of @component, which has to own @self. Beyond
 * @reach m they are not seen. */
G_GNUC_INTERNAL void        _lrg_smoke_draw_begin   (SmokeDraw       *self);
G_GNUC_INTERNAL void        _lrg_smoke_draw_add     (SmokeDraw       *self,
                                                     const SmokePuff *puff);
G_GNUC_INTERNAL void        _lrg_smoke_draw_collect (SmokeDraw       *self,
                                                     LrgComponent    *component,
                                                     LrgRenderList   *list,
                                                     gfloat           reach);

G_END_DECLS
