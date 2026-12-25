/* lrg-paint-outline.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Private: the distance field of one glyph by its number, from the outline
 * HarfBuzz draws. raylib only rasterises codepoints, and shaped text has
 * glyphs no codepoint stands for.
 */

#ifndef LRG_PAINT_OUTLINE_H
#define LRG_PAINT_OUTLINE_H

#include <glib.h>

#ifdef LRG_HAS_HARFBUZZ

#include <hb.h>

G_BEGIN_DECLS

/*
 * _lrg_paint_outline_render:
 * @font: scaled so that one unit is one design unit
 * @gid: the glyph
 * @scale: pixels per design unit
 * @spread: pixels the field reaches to either side of the edge
 * @width: (out): of the field
 * @height: (out): of the field
 * @left: (out): pixels from the pen to the field's left edge
 * @top: (out): pixels from the baseline down to its top edge (mostly negative)
 *
 * Returns: (transfer full) (nullable): @width * @height bytes, 128 on the
 *   edge, 255 @spread pixels inside, 1 as far outside; %NULL for a glyph
 *   without ink, or one too large to be one
 */
guint8 * _lrg_paint_outline_render (hb_font_t *font,
                                    guint      gid,
                                    gfloat     scale,
                                    gint       spread,
                                    gint      *width,
                                    gint      *height,
                                    gint      *left,
                                    gint      *top);

G_END_DECLS

#endif /* LRG_HAS_HARFBUZZ */

#endif /* LRG_PAINT_OUTLINE_H */
