/* lrg-paint-emoji-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Internal colour emoji entry points shared by the two text paths
 * (lrg-paint-font.c's SDF layout and lrg-paint-list.c's bitmap fonts).
 */

#pragma once

#include <glib.h>
#include "lrg-paint-list.h"

G_BEGIN_DECLS

/*
 * _lrg_paint_emoji_draw:
 * @list: the paint list
 * @cluster: one emoji (UTF-8, @length bytes)
 * @length: its length in bytes
 * @x: left edge
 * @baseline: the text baseline
 * @size: the text size
 * @alpha: the text colour's alpha
 *
 * Records one colour emoji. FALSE when it is not drawn in colour; the
 * caller then draws it as text.
 */
gboolean _lrg_paint_emoji_draw (LrgPaintList *list,
                                const gchar  *cluster,
                                gsize         length,
                                gfloat        x,
                                gfloat        baseline,
                                gfloat        size,
                                guint8        alpha);

/* _lrg_paint_gl_context: the current GL context (lrg-paint-font.c) */
gpointer _lrg_paint_gl_context (void);

/*
 * _lrg_paint_list_color_image:
 *
 * An untinted quad over @rect (x0, y0, x1, y1) sampling all of
 * @texture, with @alpha (lrg-paint-list.c).
 */
void _lrg_paint_list_color_image (LrgPaintList *self,
                                  const gfloat *rect,
                                  guint         texture,
                                  guint8        alpha);

G_END_DECLS
