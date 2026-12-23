/* lrg-pixel-scale.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Enlarging and rotating pixel art without blurring it: Scale2x / Scale3x,
 * an xBR-style edge-following scaler and RotSprite-style rotation.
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
 * LrgPixelScaler:
 * @LRG_PIXEL_SCALER_NEAREST: plain blocks; any factor up to 32
 * @LRG_PIXEL_SCALER_SCALEX: Scale2x / Scale3x: rounds staircases, adds no
 *   colours; factors 2, 3, 4, 6, 8 and 9
 * @LRG_PIXEL_SCALER_XBR: follows edges in more directions and blends along
 *   them (adds colours); factors 2, 4 and 8
 * @LRG_PIXEL_SCALER_XBR_SHARP: the same edges without blending, so the
 *   palette stays the same; factors 2, 4 and 8
 *
 * Ways to enlarge pixel art.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_PIXEL_SCALER_NEAREST,
	LRG_PIXEL_SCALER_SCALEX,
	LRG_PIXEL_SCALER_XBR,
	LRG_PIXEL_SCALER_XBR_SHARP
} LrgPixelScaler;

LRG_AVAILABLE_IN_ALL
GType lrg_pixel_scaler_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PIXEL_SCALER (lrg_pixel_scaler_get_type ())

/**
 * lrg_pixel_scale:
 * @image: the image (converted to RGBA8 in place if it is not)
 * @scaler: how to enlarge
 * @factor: how many times larger
 *
 * Enlarges an image.
 *
 * Returns: (transfer full) (nullable): the new image, or %NULL when @scaler
 *   does not support @factor or the result would exceed 32768 pixels on a
 *   side or 2^28 in all
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_pixel_scale (GrlImage       *image,
                           LrgPixelScaler  scaler,
                           guint           factor);

/**
 * lrg_pixel_rotate:
 * @image: the image (converted to RGBA8 in place if it is not)
 * @degrees: the angle, clockwise on screen
 * @expand: make the result large enough to hold every corner; otherwise it
 *   keeps the size of @image
 *
 * Rotates around the centre the way RotSprite does: the image is enlarged
 * with Scale2x, rotated, and sampled back, which keeps lines and single
 * pixels intact and adds no colours.  Multiples of 90 degrees are exact when
 * @expand is set.  Images over 512x512 pixels are enlarged less, those over
 * 2048x2048 not at all.
 *
 * Returns: (transfer full): the rotated image
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *lrg_pixel_rotate (GrlImage *image,
                            gdouble   degrees,
                            gboolean  expand);

G_END_DECLS
