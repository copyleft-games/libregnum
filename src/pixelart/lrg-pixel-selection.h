/* lrg-pixel-selection.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPixelSelection: a set of selected pixels on a canvas, built from
 * rectangles, ellipses, lassos and the magic wand.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LrgPixelSelectionMode:
 * @LRG_PIXEL_SELECTION_REPLACE: the shape becomes the selection
 * @LRG_PIXEL_SELECTION_ADD: the shape is added
 * @LRG_PIXEL_SELECTION_SUBTRACT: the shape is removed
 * @LRG_PIXEL_SELECTION_INTERSECT: only what is in both stays
 *
 * How a new shape combines with what is already selected.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PIXEL_SELECTION_REPLACE,
	LRG_PIXEL_SELECTION_ADD,
	LRG_PIXEL_SELECTION_SUBTRACT,
	LRG_PIXEL_SELECTION_INTERSECT
} LrgPixelSelectionMode;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_selection_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_SELECTION_MODE (lrg_pixel_selection_mode_get_type ())

/**
 * LrgPixelSelection:
 *
 * One bit per canvas pixel (boxed).
 *
 * Since: 0.34
 */
typedef struct _LrgPixelSelection LrgPixelSelection;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_selection_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_SELECTION (lrg_pixel_selection_get_type ())

/**
 * lrg_pixel_selection_new:
 * @width: canvas width (> 0)
 * @height: canvas height (> 0)
 *
 * Returns: (transfer full): an empty selection
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelSelection *lrg_pixel_selection_new (gint width,
                                            gint height);

/**
 * lrg_pixel_selection_copy:
 * @self: an #LrgPixelSelection
 *
 * Returns: (transfer full): an independent copy
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelSelection *lrg_pixel_selection_copy (const LrgPixelSelection *self);

/**
 * lrg_pixel_selection_free:
 * @self: (nullable): an #LrgPixelSelection
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_selection_free (LrgPixelSelection *self);

/**
 * lrg_pixel_selection_get_width:
 * @self: an #LrgPixelSelection
 *
 * Returns: the canvas width
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_pixel_selection_get_width (const LrgPixelSelection *self);

/**
 * lrg_pixel_selection_get_height:
 * @self: an #LrgPixelSelection
 *
 * Returns: the canvas height
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_pixel_selection_get_height (const LrgPixelSelection *self);

/**
 * lrg_pixel_selection_get_n_pixels:
 * @self: an #LrgPixelSelection
 *
 * Returns: the number of selected pixels
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_selection_get_n_pixels (const LrgPixelSelection *self);

/**
 * lrg_pixel_selection_contains:
 * @self: an #LrgPixelSelection
 * @x: column
 * @y: row
 *
 * Returns: %TRUE if the pixel is selected; %FALSE outside the canvas
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_selection_contains (const LrgPixelSelection *self,
                                       gint                     x,
                                       gint                     y);

/**
 * lrg_pixel_selection_get_bounds:
 * @self: an #LrgPixelSelection
 * @x: (out) (optional): left column
 * @y: (out) (optional): top row
 * @width: (out) (optional): width
 * @height: (out) (optional): height
 *
 * Gets the smallest rectangle around the selected pixels.
 *
 * Returns: %FALSE when nothing is selected
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_selection_get_bounds (const LrgPixelSelection *self,
                                         gint                    *x,
                                         gint                    *y,
                                         gint                    *width,
                                         gint                    *height);

/**
 * lrg_pixel_selection_clear:
 * @self: an #LrgPixelSelection
 *
 * Selects nothing.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_selection_clear (LrgPixelSelection *self);

/**
 * lrg_pixel_selection_select_all:
 * @self: an #LrgPixelSelection
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_selection_select_all (LrgPixelSelection *self);

/**
 * lrg_pixel_selection_invert:
 * @self: an #LrgPixelSelection
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_selection_invert (LrgPixelSelection *self);

/**
 * lrg_pixel_selection_set_pixel:
 * @self: an #LrgPixelSelection
 * @x: column
 * @y: row
 * @selected: whether it is selected
 *
 * Selects or deselects one pixel; positions outside the canvas are ignored.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_selection_set_pixel (LrgPixelSelection *self,
                                    gint               x,
                                    gint               y,
                                    gboolean           selected);

/**
 * lrg_pixel_selection_select_rectangle:
 * @self: an #LrgPixelSelection
 * @x: left column
 * @y: top row
 * @width: width
 * @height: height
 * @mode: how to combine
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_selection_select_rectangle (LrgPixelSelection     *self,
                                           gint                   x,
                                           gint                   y,
                                           gint                   width,
                                           gint                   height,
                                           LrgPixelSelectionMode  mode);

/**
 * lrg_pixel_selection_select_lasso:
 * @self: an #LrgPixelSelection
 * @points: (array length=n_values): x0, y0, x1, y1, ... pixel positions
 * @n_values: number of values (twice the point count)
 * @mode: how to combine
 *
 * Selects the area a freehand line surrounds, the pixels under the line
 * included.  The line is closed; where it crosses itself, areas surrounded
 * twice are left out.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_selection_select_lasso (LrgPixelSelection     *self,
                                       const gint            *points,
                                       guint                  n_values,
                                       LrgPixelSelectionMode  mode);

/**
 * lrg_pixel_selection_select_wand:
 * @self: an #LrgPixelSelection
 * @image: the image to look at, laid over the canvas's top-left corner
 * @x: column of the pixel to start from
 * @y: row of the pixel to start from
 * @tolerance: how different a colour may be: 0 for equal, 1 for anything
 * @contiguous: only pixels connected to the start
 * @mode: how to combine
 *
 * Selects pixels that look like the one at (@x, @y).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_selection_select_wand (LrgPixelSelection     *self,
                                      GrlImage              *image,
                                      gint                   x,
                                      gint                   y,
                                      gfloat                 tolerance,
                                      gboolean               contiguous,
                                      LrgPixelSelectionMode  mode);

/**
 * lrg_pixel_selection_select_opaque:
 * @self: an #LrgPixelSelection
 * @image: the image to look at, laid over the canvas's top-left corner
 * @mode: how to combine
 *
 * Selects the pixels of @image that are not fully transparent.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_selection_select_opaque (LrgPixelSelection     *self,
                                        GrlImage              *image,
                                        LrgPixelSelectionMode  mode);

/**
 * lrg_pixel_selection_translate:
 * @self: an #LrgPixelSelection
 * @dx: columns to the right
 * @dy: rows down
 *
 * Moves the selection (not the pixels); what leaves the canvas is dropped.
 * One that leaves it altogether is not the same as none, see
 * lrg_pixel_painter_move_selection().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_selection_translate (LrgPixelSelection *self,
                                    gint               dx,
                                    gint               dy);

/**
 * lrg_pixel_selection_expand:
 * @self: an #LrgPixelSelection
 * @pixels: how far to grow, or to shrink when negative
 *
 * Grows or shrinks the selection by whole pixels (up, down, left, right).
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_selection_expand (LrgPixelSelection *self,
                                 gint               pixels);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgPixelSelection, lrg_pixel_selection_free)

G_END_DECLS
