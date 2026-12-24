/* lrg-pixel-painter.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPixelPainter: pixel art drawing tools on an LrgImageDocument: pencil
 * with pixel-perfect strokes, eraser, shading ink, lines, rectangles,
 * ellipses, fills, dithered gradients, selections that move, flip and
 * rotate, mirror symmetry and tiled drawing.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../imageedit/lrg-image-document.h"
#include "lrg-palette.h"
#include "lrg-pixel-selection.h"

G_BEGIN_DECLS

/**
 * LrgPixelInk:
 * @LRG_PIXEL_INK_REPLACE: write the colour as it is, alpha included
 * @LRG_PIXEL_INK_OVER: blend the colour over the pixel by its alpha
 * @LRG_PIXEL_INK_LOCK_ALPHA: change the colour of visible pixels, keep their
 *   alpha
 * @LRG_PIXEL_INK_ERASE: make pixels transparent
 * @LRG_PIXEL_INK_SHADE: move pixels along the shading ramp
 *
 * What a tool does to the pixels it covers.  A pixel is changed once per
 * stroke, however often the stroke passes over it.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PIXEL_INK_REPLACE,
	LRG_PIXEL_INK_OVER,
	LRG_PIXEL_INK_LOCK_ALPHA,
	LRG_PIXEL_INK_ERASE,
	LRG_PIXEL_INK_SHADE
} LrgPixelInk;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_ink_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_INK (lrg_pixel_ink_get_type ())

/**
 * LrgPixelBrushShape:
 * @LRG_PIXEL_BRUSH_SQUARE: a square
 * @LRG_PIXEL_BRUSH_CIRCLE: a disc
 *
 * Shapes of the brush.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PIXEL_BRUSH_SQUARE,
	LRG_PIXEL_BRUSH_CIRCLE
} LrgPixelBrushShape;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_brush_shape_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_BRUSH_SHAPE (lrg_pixel_brush_shape_get_type ())

/**
 * LrgPixelMirror:
 * @LRG_PIXEL_MIRROR_NONE: no symmetry
 * @LRG_PIXEL_MIRROR_HORIZONTAL: the left and right sides mirror each other
 * @LRG_PIXEL_MIRROR_VERTICAL: the top and bottom mirror each other
 * @LRG_PIXEL_MIRROR_DIAGONAL: the two sides of the falling diagonal through
 *   the centre mirror each other; with both others, eightfold symmetry
 *
 * Symmetry axes of the drawing tools.
 *
 * Since: 0.34
 */
typedef enum /*< flags >*/
{
	LRG_PIXEL_MIRROR_NONE       = 0,
	LRG_PIXEL_MIRROR_HORIZONTAL = 1 << 0,
	LRG_PIXEL_MIRROR_VERTICAL   = 1 << 1,
	LRG_PIXEL_MIRROR_DIAGONAL   = 1 << 2
} LrgPixelMirror;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_mirror_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_MIRROR (lrg_pixel_mirror_get_type ())

/**
 * LrgPixelGradient:
 * @LRG_PIXEL_GRADIENT_LINEAR: along the line from start to end
 * @LRG_PIXEL_GRADIENT_RADIAL: circles around the start through the end
 *
 * Shapes of a gradient.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PIXEL_GRADIENT_LINEAR,
	LRG_PIXEL_GRADIENT_RADIAL
} LrgPixelGradient;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_gradient_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_GRADIENT (lrg_pixel_gradient_get_type ())

#define LRG_TYPE_PIXEL_PAINTER (lrg_pixel_painter_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPixelPainter, lrg_pixel_painter, LRG, PIXEL_PAINTER, GObject)

/**
 * lrg_pixel_painter_new:
 * @document: the document to draw on
 *
 * Creates a painter that works on the document's active layer: opaque black,
 * a brush of one pixel, no selection, no symmetry.  Coordinates are document
 * pixels.  Every operation takes one undo step of the document, and does
 * nothing on a locked layer.
 *
 * Returns: (transfer full): a new #LrgPixelPainter
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelPainter *lrg_pixel_painter_new (LrgImageDocument *document);

/**
 * lrg_pixel_painter_get_document:
 * @self: an #LrgPixelPainter
 *
 * Returns: (transfer none): the document
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgImageDocument *lrg_pixel_painter_get_document (LrgPixelPainter *self);

/**
 * lrg_pixel_painter_set_color:
 * @self: an #LrgPixelPainter
 * @color: the drawing colour
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_set_color (LrgPixelPainter *self,
                                  const GrlColor  *color);

/**
 * lrg_pixel_painter_get_color:
 * @self: an #LrgPixelPainter
 * @out_color: (out caller-allocates): the drawing colour
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_get_color (LrgPixelPainter *self,
                                  GrlColor        *out_color);

/**
 * lrg_pixel_painter_set_ink:
 * @self: an #LrgPixelPainter
 * @ink: what the tools do to pixels
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_set_ink (LrgPixelPainter *self,
                                LrgPixelInk      ink);

/**
 * lrg_pixel_painter_get_ink:
 * @self: an #LrgPixelPainter
 *
 * Returns: the ink
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelInk lrg_pixel_painter_get_ink (LrgPixelPainter *self);

/**
 * lrg_pixel_painter_set_shading:
 * @self: an #LrgPixelPainter
 * @ramp: (nullable) (transfer none): colours, dark to light
 * @steps: entries to move: positive lightens, negative darkens
 *
 * Sets up %LRG_PIXEL_INK_SHADE.  Colours that are not in the ramp are left
 * alone.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_set_shading (LrgPixelPainter *self,
                                    LrgPalette      *ramp,
                                    gint             steps);

/**
 * lrg_pixel_painter_set_brush:
 * @self: an #LrgPixelPainter
 * @shape: the brush's shape
 * @size: its width in pixels (1 to 256)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_set_brush (LrgPixelPainter    *self,
                                  LrgPixelBrushShape  shape,
                                  guint               size);

/**
 * lrg_pixel_painter_set_pixel_perfect:
 * @self: an #LrgPixelPainter
 * @pixel_perfect: whether strokes drop the extra corner pixels of freehand
 *   lines
 *
 * A freehand line that moves right and then down leaves an L of three
 * pixels; with this on, the corner is taken back and the line stays one
 * pixel thick.  Off by default.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_set_pixel_perfect (LrgPixelPainter *self,
                                          gboolean         pixel_perfect);

/**
 * lrg_pixel_painter_set_mirror:
 * @self: an #LrgPixelPainter
 * @mirror: the axes to use
 *
 * Turns symmetry on or off.  The axes cross in the middle of the canvas
 * until lrg_pixel_painter_set_mirror_center() moves them.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_set_mirror (LrgPixelPainter *self,
                                   LrgPixelMirror   mirror);

/**
 * lrg_pixel_painter_set_mirror_center:
 * @self: an #LrgPixelPainter
 * @x: the vertical axis's position: 8 lies between columns 7 and 8, 8.5 in
 *   the middle of column 8
 * @y: the horizontal axis's position
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_set_mirror_center (LrgPixelPainter *self,
                                          gfloat           x,
                                          gfloat           y);

/**
 * lrg_pixel_painter_set_tiled:
 * @self: an #LrgPixelPainter
 * @horizontal: drawing past the left or right edge comes in on the other side
 * @vertical: the same for top and bottom
 *
 * Draws on the canvas as if it repeated, for seamless tiles.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_set_tiled (LrgPixelPainter *self,
                                  gboolean         horizontal,
                                  gboolean         vertical);

/**
 * lrg_pixel_painter_set_auto_undo:
 * @self: an #LrgPixelPainter
 * @auto_undo: whether each operation pushes an undo step (the default)
 *
 * Turn it off to group several operations in one step pushed with
 * lrg_image_document_push_undo().
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_set_auto_undo (LrgPixelPainter *self,
                                      gboolean         auto_undo);

/* ==========================================================================
 * Drawing
 * ========================================================================== */

/**
 * lrg_pixel_painter_stroke_begin:
 * @self: an #LrgPixelPainter
 * @x: column
 * @y: row
 *
 * Puts the brush down.
 *
 * Returns: %FALSE when the layer cannot be drawn on or a stroke is already
 *   going on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_painter_stroke_begin (LrgPixelPainter *self,
                                         gint             x,
                                         gint             y);

/**
 * lrg_pixel_painter_stroke_to:
 * @self: an #LrgPixelPainter
 * @x: column
 * @y: row
 *
 * Moves the brush in a straight line; every pixel on the way is drawn.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_stroke_to (LrgPixelPainter *self,
                                  gint             x,
                                  gint             y);

/**
 * lrg_pixel_painter_stroke_end:
 * @self: an #LrgPixelPainter
 *
 * Lifts the brush.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_stroke_end (LrgPixelPainter *self);

/**
 * lrg_pixel_painter_draw_line:
 * @self: an #LrgPixelPainter
 * @x0: start column
 * @y0: start row
 * @x1: end column
 * @y1: end row
 *
 * Draws a line with the brush.
 *
 * Returns: %FALSE when the layer cannot be drawn on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_painter_draw_line (LrgPixelPainter *self,
                                      gint             x0,
                                      gint             y0,
                                      gint             x1,
                                      gint             y1);

/**
 * lrg_pixel_painter_draw_rectangle:
 * @self: an #LrgPixelPainter
 * @x: left column
 * @y: top row
 * @width: width (> 0)
 * @height: height (> 0)
 * @filled: fill it, or draw its border with the brush
 *
 * Returns: %FALSE when the layer cannot be drawn on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_painter_draw_rectangle (LrgPixelPainter *self,
                                           gint             x,
                                           gint             y,
                                           gint             width,
                                           gint             height,
                                           gboolean         filled);

/**
 * lrg_pixel_painter_draw_ellipse:
 * @self: an #LrgPixelPainter
 * @x: left column of the box around it
 * @y: top row of the box around it
 * @width: width of the box (> 0)
 * @height: height of the box (> 0)
 * @filled: fill it, or draw its border with the brush
 *
 * Draws the ellipse that touches all four sides of a box; even and odd sizes
 * are both symmetric, and the border has no doubled pixels.
 *
 * Returns: %FALSE when the layer cannot be drawn on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_painter_draw_ellipse (LrgPixelPainter *self,
                                         gint             x,
                                         gint             y,
                                         gint             width,
                                         gint             height,
                                         gboolean         filled);

/**
 * lrg_pixel_painter_fill:
 * @self: an #LrgPixelPainter
 * @x: column to start from
 * @y: row to start from
 * @tolerance: how different a filled colour may be: 0 for equal, 1 for any
 * @contiguous: only the area connected to the start; otherwise every pixel
 *   of that colour
 *
 * Fills with the ink.  Drawing tiled, the area continues across the edges.
 *
 * Returns: %FALSE when the layer cannot be drawn on or the start is outside
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_painter_fill (LrgPixelPainter *self,
                                 gint             x,
                                 gint             y,
                                 gfloat           tolerance,
                                 gboolean         contiguous);

/**
 * lrg_pixel_painter_draw_gradient:
 * @self: an #LrgPixelPainter
 * @kind: the gradient's shape
 * @colors: the colours from start to end; only these are used
 * @x0: start column
 * @y0: start row
 * @x1: end column
 * @y1: end row
 * @dither: how neighbouring colours mix; %LRG_PIXEL_DITHER_NONE gives even
 *   bands.  The error diffusion methods all use Floyd-Steinberg weights
 *
 * Fills the selection, or the canvas when nothing is selected, with a
 * gradient.  %LRG_PIXEL_INK_ERASE and %LRG_PIXEL_INK_SHADE are ignored: the
 * colours are written as with %LRG_PIXEL_INK_REPLACE.
 *
 * Returns: %FALSE when the layer cannot be drawn on or @colors is empty
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_painter_draw_gradient (LrgPixelPainter  *self,
                                          LrgPixelGradient  kind,
                                          LrgPalette       *colors,
                                          gint              x0,
                                          gint              y0,
                                          gint              x1,
                                          gint              y1,
                                          LrgPixelDither    dither);

/* ==========================================================================
 * Selection
 * ========================================================================== */

/**
 * lrg_pixel_painter_get_selection:
 * @self: an #LrgPixelPainter
 *
 * Gets the selection, to change with the lrg_pixel_selection functions.
 * While it holds a pixel, the tools only touch selected pixels; an empty
 * selection does not restrict them.
 *
 * Returns: (transfer none): the selection, the size of the document
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelSelection *lrg_pixel_painter_get_selection (LrgPixelPainter *self);

/**
 * lrg_pixel_painter_set_selection:
 * @self: an #LrgPixelPainter
 * @selection: (nullable) (transfer none): a selection of the document's size,
 *   or %NULL to select nothing
 *
 * Replaces the selection by a copy.  C code can also change the one
 * lrg_pixel_painter_get_selection() returns; language bindings get a copy
 * from that function and hand the changed selection back with this one.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_set_selection (LrgPixelPainter         *self,
                                      const LrgPixelSelection *selection);

/**
 * lrg_pixel_painter_select_wand:
 * @self: an #LrgPixelPainter
 * @x: column to start from
 * @y: row to start from
 * @tolerance: how different a colour may be: 0 for equal, 1 for anything
 * @contiguous: only pixels connected to the start
 * @mode: how to combine
 *
 * Selects similar pixels of the active layer.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_painter_select_wand (LrgPixelPainter       *self,
                                    gint                   x,
                                    gint                   y,
                                    gfloat                 tolerance,
                                    gboolean               contiguous,
                                    LrgPixelSelectionMode  mode);

/**
 * lrg_pixel_painter_move_selection:
 * @self: an #LrgPixelPainter
 * @dx: columns to the right
 * @dy: rows down
 * @copy: leave the original pixels in place
 *
 * Moves the selected pixels of the active layer, and the selection with
 * them.  With nothing selected the whole layer moves.
 *
 * Pixels that leave the canvas are lost.  When all of them do, the selection
 * lies outside until it is changed: moving, flipping, rotating, deleting and
 * copying it, and gradients, then have nothing to work on, instead of
 * taking the whole canvas.
 *
 * Returns: %FALSE when the layer cannot be drawn on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_painter_move_selection (LrgPixelPainter *self,
                                           gint             dx,
                                           gint             dy,
                                           gboolean         copy);

/**
 * lrg_pixel_painter_flip_selection:
 * @self: an #LrgPixelPainter
 * @horizontal: swap left and right; otherwise top and bottom
 *
 * Flips the selected pixels inside the selection's bounds.
 *
 * Returns: %FALSE when the layer cannot be drawn on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_painter_flip_selection (LrgPixelPainter *self,
                                           gboolean         horizontal);

/**
 * lrg_pixel_painter_rotate_selection:
 * @self: an #LrgPixelPainter
 * @degrees: the angle, clockwise on screen
 *
 * Rotates the selected pixels around the middle of the selection with
 * lrg_pixel_rotate().
 *
 * Returns: %FALSE when the layer cannot be drawn on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_painter_rotate_selection (LrgPixelPainter *self,
                                             gdouble          degrees);

/**
 * lrg_pixel_painter_delete_selection:
 * @self: an #LrgPixelPainter
 *
 * Makes the selected pixels transparent; with nothing selected, all of them.
 *
 * Returns: %FALSE when the layer cannot be drawn on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_painter_delete_selection (LrgPixelPainter *self);

/**
 * lrg_pixel_painter_copy_selection:
 * @self: an #LrgPixelPainter
 *
 * Returns: (transfer full) (nullable): the selected pixels of the active
 *   layer cut to the selection's bounds, or the whole canvas when nothing is
 *   selected; %NULL when the selection was moved off the canvas
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_pixel_painter_copy_selection (LrgPixelPainter *self);

/**
 * lrg_pixel_painter_paste:
 * @self: an #LrgPixelPainter
 * @image: the pixels
 * @x: left column
 * @y: top row
 *
 * Puts the visible pixels of @image on the active layer and selects them.
 *
 * Returns: %FALSE when the layer cannot be drawn on
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_painter_paste (LrgPixelPainter *self,
                                  GrlImage        *image,
                                  gint             x,
                                  gint             y);

G_END_DECLS
