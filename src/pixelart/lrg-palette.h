/* lrg-palette.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgPalette: an ordered list of colours for pixel art.  Reads and writes
 * the common palette files (GIMP .gpl, JASC and RIFF .pal, .hex, Adobe
 * .act), extracts palettes from images, builds and finds colour ramps, and
 * maps images onto a palette with ordered or error diffusion dithers.
 * Colours are compared in OKLab.  CPU only.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>
#include <graylib.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_PALETTE_MAX_COLORS:
 *
 * The most colours an #LrgPalette holds.
 *
 * Since: 0.34
 */
#define LRG_PALETTE_MAX_COLORS (65536)

/**
 * LRG_PALETTE_ERROR:
 *
 * Error domain of the palette readers and writers.
 *
 * Since: 0.34
 */
#define LRG_PALETTE_ERROR (lrg_palette_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_palette_error_quark (void);

/**
 * LrgPaletteError:
 * @LRG_PALETTE_ERROR_FORMAT: the data is not a palette of the expected format
 * @LRG_PALETTE_ERROR_LIMIT: more colours than the format or #LrgPalette holds
 * @LRG_PALETTE_ERROR_UNKNOWN: no format fits the file name, or no built-in
 *   palette has the name
 *
 * Errors of #LrgPalette.  File errors use the #GFileError domain.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PALETTE_ERROR_FORMAT,
	LRG_PALETTE_ERROR_LIMIT,
	LRG_PALETTE_ERROR_UNKNOWN
} LrgPaletteError;

LRG_AVAILABLE_IN_ALL
GType lrg_palette_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PALETTE_ERROR (lrg_palette_error_get_type ())

/**
 * LrgPaletteFormat:
 * @LRG_PALETTE_FORMAT_AUTO: chosen from the file extension or the content
 * @LRG_PALETTE_FORMAT_GPL: GIMP palette, with colour names
 * @LRG_PALETTE_FORMAT_JASC: Paint Shop Pro text .pal
 * @LRG_PALETTE_FORMAT_RIFF: Microsoft RIFF .pal
 * @LRG_PALETTE_FORMAT_HEX: one RRGGBB per line
 * @LRG_PALETTE_FORMAT_ACT: Adobe Color Table (at most 256 colours)
 *
 * Palette file formats.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PALETTE_FORMAT_AUTO,
	LRG_PALETTE_FORMAT_GPL,
	LRG_PALETTE_FORMAT_JASC,
	LRG_PALETTE_FORMAT_RIFF,
	LRG_PALETTE_FORMAT_HEX,
	LRG_PALETTE_FORMAT_ACT
} LrgPaletteFormat;

LRG_AVAILABLE_IN_ALL
GType lrg_palette_format_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PALETTE_FORMAT (lrg_palette_format_get_type ())

/**
 * LrgPaletteExtraction:
 * @LRG_PALETTE_EXTRACTION_MEDIAN_CUT: median cut in OKLab, cutting where the
 *   error falls most: fast
 * @LRG_PALETTE_EXTRACTION_KMEANS: k-means in OKLab started from the median
 *   cut: a smaller error, slower
 *
 * How colours are chosen from an image.  Both are deterministic.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PALETTE_EXTRACTION_MEDIAN_CUT,
	LRG_PALETTE_EXTRACTION_KMEANS
} LrgPaletteExtraction;

LRG_AVAILABLE_IN_ALL
GType lrg_palette_extraction_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PALETTE_EXTRACTION (lrg_palette_extraction_get_type ())

/**
 * LrgPaletteSort:
 * @LRG_PALETTE_SORT_LIGHTNESS: dark to light
 * @LRG_PALETTE_SORT_HUE: greys first (dark to light), then by hue
 * @LRG_PALETTE_SORT_CHROMA: dull to vivid
 *
 * Orders for lrg_palette_sort().
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PALETTE_SORT_LIGHTNESS,
	LRG_PALETTE_SORT_HUE,
	LRG_PALETTE_SORT_CHROMA
} LrgPaletteSort;

LRG_AVAILABLE_IN_ALL
GType lrg_palette_sort_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PALETTE_SORT (lrg_palette_sort_get_type ())

/**
 * LrgPixelDither:
 * @LRG_PIXEL_DITHER_NONE: nearest colour
 * @LRG_PIXEL_DITHER_BAYER_2: ordered, 2x2 matrix (a checkerboard at one half)
 * @LRG_PIXEL_DITHER_BAYER_4: ordered, 4x4 matrix
 * @LRG_PIXEL_DITHER_BAYER_8: ordered, 8x8 matrix
 * @LRG_PIXEL_DITHER_FLOYD_STEINBERG: error diffusion, serpentine scan
 * @LRG_PIXEL_DITHER_ATKINSON: error diffusion that keeps contrast by dropping
 *   a quarter of the error
 * @LRG_PIXEL_DITHER_SIERRA_LITE: light error diffusion
 *
 * How colours between two palette entries are approximated.  Ordered
 * dithers are stable from frame to frame; use them for animations.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PIXEL_DITHER_NONE,
	LRG_PIXEL_DITHER_BAYER_2,
	LRG_PIXEL_DITHER_BAYER_4,
	LRG_PIXEL_DITHER_BAYER_8,
	LRG_PIXEL_DITHER_FLOYD_STEINBERG,
	LRG_PIXEL_DITHER_ATKINSON,
	LRG_PIXEL_DITHER_SIERRA_LITE
} LrgPixelDither;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_dither_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_DITHER (lrg_pixel_dither_get_type ())

#define LRG_TYPE_PALETTE (lrg_palette_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgPalette, lrg_palette, LRG, PALETTE, GObject)

/**
 * lrg_palette_new:
 * @name: (nullable): the palette's name
 *
 * Returns: (transfer full): an empty palette
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette *lrg_palette_new (const gchar *name);

/**
 * lrg_palette_new_from_colors:
 * @name: (nullable): the palette's name
 * @colors: (array length=n_colors): the colours
 * @n_colors: number of colours (at most %LRG_PALETTE_MAX_COLORS)
 *
 * Returns: (transfer full): a palette of @colors
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette *lrg_palette_new_from_colors (const gchar    *name,
                                         const GrlColor *colors,
                                         guint           n_colors);

/**
 * lrg_palette_new_builtin:
 * @name: a name from lrg_palette_list_builtin()
 * @error: return location for a #GError
 *
 * Creates a built-in palette.  "studio16" and "studio32" are general
 * purpose palettes made for libregnum and dedicated to the public domain
 * (CC0).  The others are the fixed colours of display hardware or colour
 * cubes: "1bit", "gray4", "gray16", "gameboy", "cga", "ega", "zx-spectrum",
 * "teletext", "websafe" and "rgb332".
 *
 * Returns: (transfer full) (nullable): the palette, or %NULL for an unknown
 *   name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette *lrg_palette_new_builtin (const gchar  *name,
                                     GError      **error);

/**
 * lrg_palette_list_builtin:
 *
 * Returns: (transfer none) (array zero-terminated=1): the built-in names
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * const *lrg_palette_list_builtin (void);

/**
 * lrg_palette_new_from_image:
 * @image: an image (converted to RGBA8 in place if it is not)
 * @max_colors: most colours to extract (1 to 256)
 * @method: how to choose them
 *
 * Extracts a palette, sorted dark to light.  Fully transparent pixels are
 * ignored.  An image with at most @max_colors colours gives exactly those;
 * otherwise each entry is a colour that occurs in the image (an average for
 * images with more than 65536 colours).
 *
 * Returns: (transfer full): the palette; empty for a transparent image
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette *lrg_palette_new_from_image (GrlImage             *image,
                                        guint                 max_colors,
                                        LrgPaletteExtraction  method);

/**
 * lrg_palette_new_from_images:
 * @images: (array length=n_images): images
 * @n_images: number of images
 * @max_colors: most colours to extract (1 to 256)
 * @method: how to choose them
 *
 * As lrg_palette_new_from_image() over several images together: one palette
 * for every frame of an animation, or for a whole set of sprites.
 *
 * Returns: (transfer full): the palette
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette *lrg_palette_new_from_images (GrlImage            **images,
                                         guint                 n_images,
                                         guint                 max_colors,
                                         LrgPaletteExtraction  method);

/**
 * lrg_palette_new_ramp:
 * @base: the colour in the middle of the ramp
 * @n_colors: colours in the ramp (at least 2)
 * @contrast: lightness from the darkest to the lightest entry (0 to 1; 0.6
 *   is a good start)
 * @hue_shift: degrees the hue turns from the darkest to the lightest entry:
 *   shadows towards blue, lights towards yellow; 0 for none, negative to turn
 *   the other way
 *
 * Builds a shading ramp around a colour, dark to light.
 *
 * Returns: (transfer full): the ramp
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette *lrg_palette_new_ramp (const GrlColor *base,
                                  guint           n_colors,
                                  gfloat          contrast,
                                  gfloat          hue_shift);

/**
 * lrg_palette_new_blend:
 * @from: the first colour
 * @to: the last colour
 * @n_colors: colours in the ramp, both ends included (at least 2)
 *
 * Builds a ramp of even perceptual steps between two colours.
 *
 * Returns: (transfer full): the ramp
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette *lrg_palette_new_blend (const GrlColor *from,
                                   const GrlColor *to,
                                   guint           n_colors);

/**
 * lrg_palette_copy:
 * @self: an #LrgPalette
 *
 * Returns: (transfer full): an independent copy
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette *lrg_palette_copy (LrgPalette *self);

/* ==========================================================================
 * Files
 * ========================================================================== */

/**
 * lrg_palette_new_from_file:
 * @path: (type filename): a palette file
 * @error: return location for a #GError
 *
 * Loads a palette.  The format is found from the content, then from the
 * extension.
 *
 * Returns: (transfer full) (nullable): the palette, or %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette *lrg_palette_new_from_file (const gchar  *path,
                                       GError      **error);

/**
 * lrg_palette_new_from_bytes:
 * @bytes: the contents of a palette file
 * @format: its format; %LRG_PALETTE_FORMAT_AUTO looks at the content
 * @error: return location for a #GError
 *
 * Parses a palette.  Malformed data fails with %LRG_PALETTE_ERROR_FORMAT.
 *
 * Returns: (transfer full) (nullable): the palette, or %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPalette *lrg_palette_new_from_bytes (GBytes            *bytes,
                                        LrgPaletteFormat   format,
                                        GError           **error);

/**
 * lrg_palette_to_bytes:
 * @self: an #LrgPalette
 * @format: the format (not %LRG_PALETTE_FORMAT_AUTO)
 * @error: return location for a #GError
 *
 * Writes the palette.  GPL, JASC and HEX keep alpha when a colour is not
 * opaque, as Aseprite does; RIFF and ACT drop it, but ACT keeps the
 * transparent index.  Only GPL keeps names.
 *
 * Returns: (transfer full) (nullable): the file's contents, or %NULL when the
 *   palette has more colours than the format holds
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes *lrg_palette_to_bytes (LrgPalette        *self,
                              LrgPaletteFormat   format,
                              GError           **error);

/**
 * lrg_palette_save_to_file:
 * @self: an #LrgPalette
 * @path: (type filename): where to write
 * @format: the format; %LRG_PALETTE_FORMAT_AUTO uses the extension (.gpl,
 *   .pal for JASC, .hex, .act)
 * @error: return location for a #GError
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_palette_save_to_file (LrgPalette        *self,
                                   const gchar       *path,
                                   LrgPaletteFormat   format,
                                   GError           **error);

/* ==========================================================================
 * Colours
 * ========================================================================== */

/**
 * lrg_palette_get_name:
 * @self: an #LrgPalette
 *
 * Returns: (transfer none) (nullable): the name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *lrg_palette_get_name (LrgPalette *self);

/**
 * lrg_palette_set_name:
 * @self: an #LrgPalette
 * @name: (nullable): the name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_palette_set_name (LrgPalette  *self,
                           const gchar *name);

/**
 * lrg_palette_get_columns:
 * @self: an #LrgPalette
 *
 * Returns: the columns an editor shows the palette in; 0 for no preference
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_palette_get_columns (LrgPalette *self);

/**
 * lrg_palette_set_columns:
 * @self: an #LrgPalette
 * @columns: columns, 0 for no preference
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_palette_set_columns (LrgPalette *self,
                              guint       columns);

/**
 * lrg_palette_get_transparent_index:
 * @self: an #LrgPalette
 *
 * Returns: the entry that stands for "transparent" in indexed images, or -1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_palette_get_transparent_index (LrgPalette *self);

/**
 * lrg_palette_set_transparent_index:
 * @self: an #LrgPalette
 * @index: an entry, or -1 for none
 *
 * Marks the entry that stands for "transparent" in indexed images.  It is
 * never chosen for a visible pixel.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_palette_set_transparent_index (LrgPalette *self,
                                        gint        index);

/**
 * lrg_palette_get_n_colors:
 * @self: an #LrgPalette
 *
 * Returns: the number of colours
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_palette_get_n_colors (LrgPalette *self);

/**
 * lrg_palette_get_color:
 * @self: an #LrgPalette
 * @index: an entry
 * @out_color: (out caller-allocates) (optional): the colour
 *
 * Returns: %FALSE when @index is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_palette_get_color (LrgPalette *self,
                                guint       index,
                                GrlColor   *out_color);

/**
 * lrg_palette_set_color:
 * @self: an #LrgPalette
 * @index: an entry
 * @color: the new colour
 *
 * Returns: %FALSE when @index is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_palette_set_color (LrgPalette     *self,
                                guint           index,
                                const GrlColor *color);

/**
 * lrg_palette_add_color:
 * @self: an #LrgPalette
 * @color: the colour
 * @name: (nullable): the colour's name
 *
 * Appends a colour.
 *
 * Returns: its index, or -1 when the palette is full
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_palette_add_color (LrgPalette     *self,
                            const GrlColor *color,
                            const gchar    *name);

/**
 * lrg_palette_remove_color:
 * @self: an #LrgPalette
 * @index: an entry
 *
 * Removes a colour; later ones move down by one.
 *
 * Returns: %FALSE when @index is out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_palette_remove_color (LrgPalette *self,
                                   guint       index);

/**
 * lrg_palette_clear:
 * @self: an #LrgPalette
 *
 * Removes every colour.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_palette_clear (LrgPalette *self);

/**
 * lrg_palette_get_color_name:
 * @self: an #LrgPalette
 * @index: an entry
 *
 * Returns: (transfer none) (nullable): the colour's name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *lrg_palette_get_color_name (LrgPalette *self,
                                         guint       index);

/**
 * lrg_palette_set_color_name:
 * @self: an #LrgPalette
 * @index: an entry
 * @name: (nullable): the name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_palette_set_color_name (LrgPalette  *self,
                                 guint        index,
                                 const gchar *name);

/**
 * lrg_palette_find_color:
 * @self: an #LrgPalette
 * @color: a colour
 *
 * Returns: the first entry equal to @color, alpha included, or -1
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_palette_find_color (LrgPalette     *self,
                             const GrlColor *color);

/**
 * lrg_palette_find_nearest:
 * @self: an #LrgPalette
 * @color: a colour
 *
 * Finds the entry that looks most like @color (OKLab distance, then alpha).
 * A fully transparent @color gives the transparent index or a transparent
 * entry when there is one; other colours never do.
 *
 * Returns: the entry, or -1 when there is none
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint lrg_palette_find_nearest (LrgPalette     *self,
                               const GrlColor *color);

/**
 * lrg_palette_sort:
 * @self: an #LrgPalette
 * @order: the order
 *
 * Reorders the colours (names and the transparent index follow).  Images
 * that hold indices into the palette must be converted again.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_palette_sort (LrgPalette     *self,
                       LrgPaletteSort  order);

/* ==========================================================================
 * Ramps
 * ========================================================================== */

/**
 * lrg_palette_find_ramps:
 * @self: an #LrgPalette
 * @min_length: shortest ramp to report (at least 2)
 *
 * Groups the colours into shading ramps: runs of rising lightness with
 * related hues.  Every colour is in at most one ramp.
 *
 * Returns: (transfer full) (element-type LrgPalette): the ramps, each dark to
 *   light
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GPtrArray *lrg_palette_find_ramps (LrgPalette *self,
                                   guint       min_length);

/**
 * lrg_palette_step_color:
 * @self: an #LrgPalette holding one ramp
 * @color: a colour
 * @steps: entries to move along the ramp (negative: towards the start)
 * @out_color: (out caller-allocates): the stepped colour, with @color's alpha
 *
 * Moves a colour along a ramp, stopping at the ends: what the shading ink
 * does to every pixel.
 *
 * Returns: %FALSE, leaving @out_color as @color, when @color is not in the
 *   ramp
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_palette_step_color (LrgPalette     *self,
                                 const GrlColor *color,
                                 gint            steps,
                                 GrlColor       *out_color);

/* ==========================================================================
 * Images
 * ========================================================================== */

/**
 * lrg_palette_remap_image:
 * @self: an #LrgPalette
 * @image: the image to change
 * @dither: how to approximate missing colours
 * @strength: how much to dither, 0 (nearest colour) to 1
 *
 * Replaces every visible colour with one of the palette.  Alpha is kept.
 *
 * Returns: %FALSE when the palette has no usable colour
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_palette_remap_image (LrgPalette     *self,
                                  GrlImage       *image,
                                  LrgPixelDither  dither,
                                  gfloat          strength);

/**
 * lrg_palette_index_image:
 * @self: an #LrgPalette of at most 256 colours
 * @image: an image
 *
 * Converts an image to one byte per pixel: the nearest entry for visible
 * pixels, the transparent index (0 when there is none) for pixels with less
 * than half alpha.
 *
 * Returns: (transfer full) (nullable): width x height indices, or %NULL when
 *   the palette is empty or too large
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes *lrg_palette_index_image (LrgPalette *self,
                                 GrlImage   *image);

/**
 * lrg_palette_render_swatch:
 * @self: an #LrgPalette
 * @cell: edge of one colour's square in pixels (1 to 64)
 * @columns: colours per row; 0 uses the palette's columns, or 16
 *
 * Returns: (transfer full) (nullable): an image of the colours, or %NULL for
 *   an empty palette
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_palette_render_swatch (LrgPalette *self,
                                     guint       cell,
                                     guint       columns);

G_END_DECLS
