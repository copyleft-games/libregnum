/* lrg-ground-renderer-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What LrgGroundSpray has of LrgGroundRenderer.  Not installed.
 */

#pragma once

#include "lrg-ground-renderer.h"

G_BEGIN_DECLS

/* The fragment shader of something lit: @varyings, the library of lit shaders as ground
 * needs it, then @shade.  The sun is multiplied by `groundSun'. */
G_GNUC_INTERNAL gchar *_lrg_ground_make_lit_source (const gchar *varyings,
                                                    const gchar *shade);

/* Gives the program, that is in use, the looks of all soils. */
G_GNUC_INTERNAL void _lrg_ground_renderer_set_looks (LrgGroundRenderer *self,
                                                     guint              id);

/* Ground that lies in this one cuts it where it is drawn; NULL for none.  Not kept alive. */
G_GNUC_INTERNAL void _lrg_ground_renderer_set_finer (LrgGroundRenderer *self,
                                                     LrgGroundRenderer *finer);

G_GNUC_INTERNAL GrlShader *_lrg_ground_renderer_get_shader (LrgGroundRenderer *self);

/* The pictures of the grain, an array; 0 without a window */
G_GNUC_INTERNAL guint _lrg_ground_renderer_get_grain (LrgGroundRenderer *self);

G_GNUC_INTERNAL void _lrg_ground_renderer_get_origin (LrgGroundRenderer *self,
                                                      gdouble           *out);

G_END_DECLS
