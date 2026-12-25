/* lrg-text-layout.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgTextLayout: styled, wrapped, proportional text with hit testing.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../paint/lrg-paint-font.h"
#include "../paint/lrg-paint-list.h"

G_BEGIN_DECLS

/**
 * LrgTextLayoutStyle:
 * @LRG_TEXT_LAYOUT_STYLE_NONE: plain
 * @LRG_TEXT_LAYOUT_STYLE_BOLD: the bold face, or thickened glyphs
 * @LRG_TEXT_LAYOUT_STYLE_ITALIC: the italic face when one is set
 * @LRG_TEXT_LAYOUT_STYLE_MONO: the monospace face
 * @LRG_TEXT_LAYOUT_STYLE_UNDERLINE: a line under the text
 * @LRG_TEXT_LAYOUT_STYLE_STRIKE: a line through the text
 * @LRG_TEXT_LAYOUT_STYLE_CONCEAL: covered by a bar of the text's colour
 *   (spoilers) until lrg_text_layout_set_reveal() says otherwise
 *
 * How the characters of a span are drawn.
 */
typedef enum
{
	LRG_TEXT_LAYOUT_STYLE_NONE      = 0,
	LRG_TEXT_LAYOUT_STYLE_BOLD      = 1 << 0,
	LRG_TEXT_LAYOUT_STYLE_ITALIC    = 1 << 1,
	LRG_TEXT_LAYOUT_STYLE_MONO      = 1 << 2,
	LRG_TEXT_LAYOUT_STYLE_UNDERLINE = 1 << 3,
	LRG_TEXT_LAYOUT_STYLE_STRIKE    = 1 << 4,
	LRG_TEXT_LAYOUT_STYLE_CONCEAL   = 1 << 5
} LrgTextLayoutStyle;

LRG_AVAILABLE_IN_ALL
GType lrg_text_layout_style_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_TEXT_LAYOUT_STYLE (lrg_text_layout_style_get_type ())

#define LRG_TYPE_TEXT_LAYOUT (lrg_text_layout_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgTextLayout, lrg_text_layout, LRG, TEXT_LAYOUT, GObject)

/**
 * LrgTextLayoutRectFunc:
 * @x: left edge, relative to the layout
 * @y: top edge
 * @width: width
 * @height: height
 * @user_data: user data
 *
 * Receives one rectangle of a byte range (one per line it touches).
 */
typedef void (*LrgTextLayoutRectFunc) (gfloat   x,
                                       gfloat   y,
                                       gfloat   width,
                                       gfloat   height,
                                       gpointer user_data);

LRG_AVAILABLE_IN_ALL
LrgTextLayout * lrg_text_layout_new            (const gchar        *text);

LRG_AVAILABLE_IN_ALL
const gchar *   lrg_text_layout_get_text       (LrgTextLayout      *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_set_text       (LrgTextLayout      *self,
                                                const gchar        *text);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_clear_spans    (LrgTextLayout      *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_add_span       (LrgTextLayout      *self,
                                                gsize               start,
                                                gsize               end,
                                                LrgTextLayoutStyle  style,
                                                const GrlColor     *color,
                                                const GrlColor     *background,
                                                gfloat              scale,
                                                const gchar        *link);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_add_object     (LrgTextLayout      *self,
                                                gsize               start,
                                                gsize               end,
                                                gfloat              width,
                                                gfloat              height,
                                                GrlTexture         *texture);

LRG_AVAILABLE_IN_ALL
guint           lrg_text_layout_get_n_spans    (LrgTextLayout      *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_set_fonts      (LrgTextLayout      *self,
                                                LrgPaintFont       *regular,
                                                LrgPaintFont       *bold,
                                                LrgPaintFont       *italic,
                                                LrgPaintFont       *mono);

LRG_AVAILABLE_IN_ALL
gfloat          lrg_text_layout_get_font_size  (LrgTextLayout      *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_set_font_size  (LrgTextLayout      *self,
                                                gfloat              size);

LRG_AVAILABLE_IN_ALL
guint           lrg_text_layout_get_tab_width  (LrgTextLayout      *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_set_tab_width  (LrgTextLayout      *self,
                                                guint               columns);

LRG_AVAILABLE_IN_ALL
gfloat          lrg_text_layout_get_width      (LrgTextLayout      *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_set_width      (LrgTextLayout      *self,
                                                gfloat              width);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_set_line_height (LrgTextLayout     *self,
                                                 gfloat             factor);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_set_max_lines  (LrgTextLayout      *self,
                                                guint               max_lines);

LRG_AVAILABLE_IN_ALL
gboolean        lrg_text_layout_is_ellipsized  (LrgTextLayout      *self);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_set_reveal     (LrgTextLayout      *self,
                                                gboolean            reveal);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_get_size       (LrgTextLayout      *self,
                                                gfloat             *width,
                                                gfloat             *height);

LRG_AVAILABLE_IN_ALL
guint           lrg_text_layout_get_n_lines    (LrgTextLayout      *self);

LRG_AVAILABLE_IN_ALL
gboolean        lrg_text_layout_get_line       (LrgTextLayout      *self,
                                                guint               line,
                                                gsize              *start,
                                                gsize              *end,
                                                gfloat             *y,
                                                gfloat             *height);

LRG_AVAILABLE_IN_ALL
guint           lrg_text_layout_get_line_at    (LrgTextLayout      *self,
                                                gsize               index);

LRG_AVAILABLE_IN_ALL
gsize           lrg_text_layout_index_at       (LrgTextLayout      *self,
                                                gfloat              x,
                                                gfloat              y);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_get_cursor     (LrgTextLayout      *self,
                                                gsize               index,
                                                gfloat             *x,
                                                gfloat             *y,
                                                gfloat             *height);

LRG_AVAILABLE_IN_ALL
const gchar *   lrg_text_layout_link_at        (LrgTextLayout      *self,
                                                gfloat              x,
                                                gfloat              y);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_foreach_rect   (LrgTextLayout      *self,
                                                gsize               start,
                                                gsize               end,
                                                LrgTextLayoutRectFunc func,
                                                gpointer            user_data);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_paint          (LrgTextLayout      *self,
                                                LrgPaintList       *list,
                                                gfloat              x,
                                                gfloat              y,
                                                const GrlColor     *color);

LRG_AVAILABLE_IN_ALL
void            lrg_text_layout_paint_range    (LrgTextLayout      *self,
                                                LrgPaintList       *list,
                                                gfloat              x,
                                                gfloat              y,
                                                gsize               start,
                                                gsize               end,
                                                const GrlColor     *color);

LRG_AVAILABLE_IN_ALL
gsize           lrg_text_next_grapheme         (const gchar        *text,
                                                gsize               index);

LRG_AVAILABLE_IN_ALL
gsize           lrg_text_previous_grapheme     (const gchar        *text,
                                                gsize               index);

LRG_AVAILABLE_IN_ALL
void            lrg_text_word_bounds           (const gchar        *text,
                                                gsize               index,
                                                gsize              *start,
                                                gsize              *end);

G_END_DECLS
