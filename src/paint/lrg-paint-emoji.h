/* lrg-paint-emoji.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Colour emoji for paint text.
 */

#pragma once

#if !defined (LIBREGNUM_INSIDE) && !defined (LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * SECTION:lrg-paint-emoji
 * @title: Colour emoji
 * @short_description: Colour emoji in paint text
 *
 * Text drawn through the paint layer (lrg_paint_list_text(),
 * lrg_paint_font_draw_text(), and every widget built on them) shows emoji
 * in colour when a colour emoji face is installed -- Noto Color Emoji or
 * any face fontconfig gives for "emoji" with COLR, CBDT or sbix tables.
 *
 * An emoji is one grapheme cluster: a ZWJ family, a skin-tone variant, a
 * flag, a keycap or a VS16 form each draw as one picture. Clusters are
 * shaped with HarfBuzz and rasterised with cairo (which renders COLRv1),
 * both loaded at run time like fontconfig, so libregnum gains no build or
 * link dependency. Without them, without a colour face, or with colour
 * emoji switched off, text is drawn exactly as before: the emoji's
 * monochrome glyph from the fallback chain, or a box.
 *
 * Each cluster is rasterised once per size bucket into its own texture
 * and drawn as an image quad, untinted except for the text's alpha.
 * Measuring uses the shaped advance, needs no window, and agrees with
 * drawing.
 */

LRG_AVAILABLE_IN_ALL
gboolean      lrg_paint_emoji_is_available    (void);

LRG_AVAILABLE_IN_ALL
const gchar * lrg_paint_emoji_get_font_path   (void);

LRG_AVAILABLE_IN_ALL
void          lrg_paint_emoji_set_enabled     (gboolean enabled);

LRG_AVAILABLE_IN_ALL
gboolean      lrg_paint_emoji_get_enabled     (void);

LRG_AVAILABLE_IN_ALL
guint         lrg_paint_emoji_cluster_length  (const gunichar *codepoints,
                                               gsize           n);

LRG_AVAILABLE_IN_ALL
gsize         lrg_paint_emoji_cluster_bytes   (const gchar *text,
                                               gsize        length);

LRG_AVAILABLE_IN_ALL
gboolean      lrg_paint_emoji_measure         (const gchar *cluster,
                                               gssize       length,
                                               gfloat       size,
                                               gfloat      *advance,
                                               gfloat      *ascent);

LRG_AVAILABLE_IN_ALL
guint8 *      lrg_paint_emoji_rasterize       (const gchar *cluster,
                                               gssize       length,
                                               guint        pixel_size,
                                               guint       *width,
                                               guint       *height);

G_END_DECLS
