/* lrg-pixel-cleanup.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Turning generated, scaled or scanned "pixel art" into real pixel art:
 * finding and snapping to the pixel grid, orphan pixels, jagged and doubled
 * lines, background removal and outlines.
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
 * LrgPixelGrid:
 * @size: edge of one art pixel in image pixels (may be fractional)
 * @offset_x: where the first grid line lies, 0 to @size
 * @offset_y: the same vertically
 * @columns: art pixels across
 * @rows: art pixels down
 * @confidence: how clearly the image follows the grid, 0 to 1
 *
 * The pixel grid of an enlarged piece of pixel art (boxed).
 *
 * Since: 0.34
 */
typedef struct _LrgPixelGrid LrgPixelGrid;

struct _LrgPixelGrid
{
	gdouble size;
	gdouble offset_x;
	gdouble offset_y;
	gint    columns;
	gint    rows;
	gdouble confidence;
};

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_grid_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_GRID (lrg_pixel_grid_get_type ())

/**
 * lrg_pixel_grid_new:
 * @size: edge of one art pixel in image pixels (>= 1)
 * @offset_x: where the first vertical grid line lies
 * @offset_y: where the first horizontal grid line lies
 * @image_width: width of the image
 * @image_height: height of the image
 *
 * Describes a known grid.
 *
 * Returns: (transfer full): the grid
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelGrid *lrg_pixel_grid_new (gdouble size,
                                  gdouble offset_x,
                                  gdouble offset_y,
                                  gint    image_width,
                                  gint    image_height);

/**
 * lrg_pixel_grid_copy:
 * @self: an #LrgPixelGrid
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelGrid *lrg_pixel_grid_copy (const LrgPixelGrid *self);

/**
 * lrg_pixel_grid_free:
 * @self: (nullable): an #LrgPixelGrid
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_pixel_grid_free (LrgPixelGrid *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgPixelGrid, lrg_pixel_grid_free)

/**
 * LrgPixelVote:
 * @LRG_PIXEL_VOTE_MAJORITY: the most common colour of the cell, or the
 *   average of the largest group of similar ones when noise leaves no colour
 *   common; keeps flat colours and thin lines crisp
 * @LRG_PIXEL_VOTE_MEDIAN: the median of each channel; steadier on noisy or
 *   compressed images
 * @LRG_PIXEL_VOTE_CENTER: the pixel in the middle of the cell
 *
 * How the colour of an art pixel is chosen from the pixels it covers.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PIXEL_VOTE_MAJORITY,
	LRG_PIXEL_VOTE_MEDIAN,
	LRG_PIXEL_VOTE_CENTER
} LrgPixelVote;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_vote_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_VOTE (lrg_pixel_vote_get_type ())

/**
 * lrg_pixel_detect_grid:
 * @image: the image (converted to RGBA8 in place if it is not)
 * @max_size: the largest art pixel to look for (2 to 256; 64 is a good
 *   start)
 *
 * Finds the grid of enlarged pixel art.  Exact enlargements by a whole
 * number are found first: no change of colour lies off the grid, so reducing
 * the image to it loses nothing but slivers of cells that were cut off at the
 * border.  Then come uneven, noisy and slightly blurred
 * ones, such as the output of image generators.  For those many of the grid's
 * lines must have edges: a few shapes on a plain ground follow no grid.
 *
 * Returns: (transfer full) (nullable): the grid, or %NULL when the image
 *   does not follow one (or is already at its real size)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelGrid *lrg_pixel_detect_grid (GrlImage *image,
                                     gint      max_size);

/**
 * lrg_pixel_snap_to_grid:
 * @image: the image (converted to RGBA8 in place if it is not)
 * @grid: its grid
 * @vote: how to choose colours
 * @adaptive: let every grid line move to the nearest strong edge, for
 *   images whose pixels are not all the same size
 *
 * Reduces an image to one pixel per grid cell.
 *
 * Returns: (transfer full) (nullable): an image of @grid's columns x rows,
 *   or %NULL when the grid has more cells than the image has pixels
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_pixel_snap_to_grid (GrlImage           *image,
                                  const LrgPixelGrid *grid,
                                  LrgPixelVote        vote,
                                  gboolean            adaptive);

/**
 * lrg_pixel_threshold_alpha:
 * @image: the image to change
 * @threshold: pixels with less alpha become transparent, the others opaque
 *
 * Returns: the number of pixels changed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_threshold_alpha (GrlImage *image,
                                 guint8    threshold);

/**
 * lrg_pixel_remove_orphans:
 * @image: the image to change
 * @max_pixels: largest group of equal pixels that counts as an orphan
 *   (usually 1)
 * @max_distance: replace only pixels this close in colour to their
 *   surroundings, 0 to 1; about 0.15 removes noise and keeps glints and
 *   eyes, 2 removes every orphan
 *
 * Replaces lone pixels with the most common colour around them.  Pixels that
 * touch at a corner belong together.
 *
 * Returns: the number of pixels changed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_remove_orphans (GrlImage *image,
                                guint     max_pixels,
                                gfloat    max_distance);

/**
 * lrg_pixel_fix_jaggies:
 * @image: the image to change
 * @smooth_edges: also remove single pixels that stick out of, or are
 *   missing from, a straight edge at least five pixels long
 *
 * Takes out the spare corner pixels of one pixel wide stair-stepped lines,
 * so diagonals read as clean steps.  Real corners, where both arms are
 * longer than one pixel, stay.
 *
 * Returns: the number of pixels changed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_fix_jaggies (GrlImage *image,
                             gboolean  smooth_edges);

/**
 * lrg_pixel_thin_lines:
 * @image: the image to change
 * @color: the lines' colour
 * @tolerance: how different a line pixel may be from @color, 0 to 1
 * @max_width: thickest line to thin; larger areas of the colour are kept
 *
 * Reduces doubled and thick lines to one pixel.  The pixels freed take the
 * colour next to them.
 *
 * Returns: the number of pixels changed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_thin_lines (GrlImage       *image,
                            const GrlColor *color,
                            gfloat          tolerance,
                            gint            max_width);

/**
 * lrg_pixel_find_outline_color:
 * @image: an image with a transparent background
 * @out_color: (out caller-allocates): the most common colour next to
 *   transparent pixels
 *
 * Returns: %FALSE when nothing borders on transparency
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_find_outline_color (GrlImage *image,
                                       GrlColor *out_color);

/**
 * lrg_pixel_remove_background:
 * @image: the image to change
 * @key: (nullable): the background colour; %NULL takes the most common
 *   colour on the image's border
 * @tolerance: how different the background may be from @key, 0 to 1 (0.05
 *   to 0.1 for generated images)
 * @contiguous: only remove what is connected to the border; otherwise also
 *   the same colour inside the picture
 *
 * Makes the background transparent.
 *
 * Returns: the number of pixels removed; 0 when the border is mostly
 *   transparent already
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_remove_background (GrlImage       *image,
                                   const GrlColor *key,
                                   gfloat          tolerance,
                                   gboolean        contiguous);

/**
 * LrgPixelOutline:
 * @LRG_PIXEL_OUTLINE_NONE: no outline
 * @LRG_PIXEL_OUTLINE_OUTER: around the shape, on transparent pixels
 * @LRG_PIXEL_OUTLINE_INNER: on the shape's own border pixels
 * @LRG_PIXEL_OUTLINE_SELECTIVE_OUTER: around the shape, each pixel a darker
 *   shade of the colour it borders on
 * @LRG_PIXEL_OUTLINE_SELECTIVE_INNER: the border pixels, darkened
 *
 * Kinds of outline.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PIXEL_OUTLINE_NONE,
	LRG_PIXEL_OUTLINE_OUTER,
	LRG_PIXEL_OUTLINE_INNER,
	LRG_PIXEL_OUTLINE_SELECTIVE_OUTER,
	LRG_PIXEL_OUTLINE_SELECTIVE_INNER
} LrgPixelOutline;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_outline_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_OUTLINE (lrg_pixel_outline_get_type ())

/**
 * lrg_pixel_add_outline:
 * @image: the image to change; leave a free pixel around the shape for an
 *   outer outline (lrg_pixel_pad())
 * @kind: which outline
 * @color: (nullable): its colour (%NULL: black); not used by the selective
 *   kinds
 * @corners: also outline across corners, for a thicker look without
 *   diagonal steps
 *
 * Draws an outline of one pixel around everything that is not transparent.
 *
 * Returns: the number of pixels changed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_pixel_add_outline (GrlImage        *image,
                             LrgPixelOutline  kind,
                             const GrlColor  *color,
                             gboolean         corners);

/**
 * lrg_pixel_pad:
 * @image: an image
 * @pixels: transparent pixels to add on every side
 *
 * Returns: (transfer full) (nullable): the larger image, or %NULL when it
 *   would hold more than 2^28 pixels
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_pixel_pad (GrlImage *image,
                         gint      pixels);

/**
 * LrgPixelCleanupFlags:
 * @LRG_PIXEL_CLEANUP_NONE: only the grid and the colours
 * @LRG_PIXEL_CLEANUP_BACKGROUND: remove the background
 * @LRG_PIXEL_CLEANUP_ALPHA: make alpha all or nothing
 * @LRG_PIXEL_CLEANUP_ORPHANS: remove lone pixels close to their surroundings
 * @LRG_PIXEL_CLEANUP_JAGGIES: fix stair-stepped lines
 * @LRG_PIXEL_CLEANUP_ALL: all of these
 *
 * Steps of lrg_pixel_cleanup().
 *
 * Since: 0.34
 */
typedef enum /*< flags >*/
{
	LRG_PIXEL_CLEANUP_NONE       = 0,
	LRG_PIXEL_CLEANUP_BACKGROUND = 1 << 0,
	LRG_PIXEL_CLEANUP_ALPHA      = 1 << 1,
	LRG_PIXEL_CLEANUP_ORPHANS    = 1 << 2,
	LRG_PIXEL_CLEANUP_JAGGIES    = 1 << 3,
	LRG_PIXEL_CLEANUP_ALL        = 0xf
} LrgPixelCleanupFlags;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_cleanup_flags_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_CLEANUP_FLAGS (lrg_pixel_cleanup_flags_get_type ())

/**
 * lrg_pixel_cleanup:
 * @image: the image (converted to RGBA8 in place if it is not)
 * @max_colors: most colours to keep (1 to 256), 0 for all
 * @flags: further steps
 *
 * The usual way from a generated image to a sprite: detects the grid (up to
 * 256 pixels) and snaps to it with moving grid lines and majority votes,
 * removes the background, reduces the colours with k-means, and cleans up
 * pixels.  An image without a grid keeps its size.  Fewer than @max_colors
 * are used when the rest would only be shades of the same colours.
 *
 * Returns: (transfer full) (nullable): the cleaned image, or %NULL when
 *   @image has no pixels
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_pixel_cleanup (GrlImage             *image,
                             guint                 max_colors,
                             LrgPixelCleanupFlags  flags);

G_END_DECLS
