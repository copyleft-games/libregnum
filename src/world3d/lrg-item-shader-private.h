/* lrg-item-shader-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * For CUSTOM render items drawn from inside the library.  Not installed.
 */

#pragma once

#include "lrg-world3d-renderer.h"

G_BEGIN_DECLS

/* Copies the raylib Shader the current pass draws the current item with (a
 * depth shader in shadow passes, a debug one in debug modes) into
 * @out_shader.  Returns whether it is the light set's lit shader, in whose
 * place a lit shader of the item's own may draw. */
gboolean _lrg_world3d_renderer_get_item_shader (LrgWorld3DRenderer *self,
                                                gpointer            out_shader);

/* The pass the current item is drawn in, for items that bring a program for
 * each: shadow maps, the depth prepass, or one of the colour passes. */
LrgWorld3DRenderPass _lrg_world3d_renderer_get_item_pass (LrgWorld3DRenderer *self);

/* In a shadow pass: 0 for a map of depths, 1 for one of distances to the light, whose place
 * and range are in @out_light (4 numbers).  FALSE elsewhere. */
gboolean _lrg_world3d_renderer_get_item_caster (LrgWorld3DRenderer *self,
                                                gint               *out_mode,
                                                gfloat             *out_light);

G_END_DECLS
