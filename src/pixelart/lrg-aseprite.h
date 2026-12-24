/* lrg-aseprite.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Aseprite .ase / .aseprite files for #LrgPixelAnimation, written from the
 * published file format specification.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-pixel-animation.h"

G_BEGIN_DECLS

/**
 * LRG_ASEPRITE_ERROR:
 *
 * Error domain of the Aseprite reader and writer.
 *
 * Since: 0.34
 */
#define LRG_ASEPRITE_ERROR (lrg_aseprite_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_aseprite_error_quark (void);

/**
 * LrgAsepriteError:
 * @LRG_ASEPRITE_ERROR_CORRUPT: not an Aseprite file, truncated or damaged
 * @LRG_ASEPRITE_ERROR_LIMIT: larger than the reader accepts, or than the
 *   format or an indexed palette can hold
 *
 * Errors of the Aseprite reader and writer.  File errors use the #GFileError
 * domain.
 *
 * Since: 0.34
 */
typedef enum
{
	LRG_ASEPRITE_ERROR_CORRUPT,
	LRG_ASEPRITE_ERROR_LIMIT
} LrgAsepriteError;

LRG_AVAILABLE_IN_ALL
GType lrg_aseprite_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ASEPRITE_ERROR (lrg_aseprite_error_get_type ())

/**
 * lrg_pixel_animation_new_from_aseprite:
 * @bytes: the contents of an .ase or .aseprite file
 * @error: return location for a #GError
 *
 * Reads an Aseprite file with its own new document: RGBA, greyscale and
 * indexed colour, layers (opacity, blend mode, visibility, lock, group
 * path), frame durations, cels (linked ones stay linked, opacity, z-index),
 * tags, slices and the palette.  Tilemap layers become ordinary layers.  A
 * layer in a hidden group is hidden.  Not kept: colour profiles, user data
 * other than tag colours, cel extra bounds, the grid and the pixel ratio.
 * Reference layers are skipped.
 *
 * Every length is checked: damaged input fails with
 * %LRG_ASEPRITE_ERROR_CORRUPT and one that would need more than about a
 * gigabyte of memory with %LRG_ASEPRITE_ERROR_LIMIT.
 *
 * Returns: (transfer full) (nullable): the animation, or %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelAnimation *lrg_pixel_animation_new_from_aseprite (GBytes  *bytes,
                                                          GError **error);

/**
 * lrg_pixel_animation_new_from_aseprite_file:
 * @path: (type filename): an .ase or .aseprite file
 * @error: return location for a #GError
 *
 * As lrg_pixel_animation_new_from_aseprite(), from a file.
 *
 * Returns: (transfer full) (nullable): the animation, or %NULL on error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgPixelAnimation *lrg_pixel_animation_new_from_aseprite_file (const gchar  *path,
                                                               GError      **error);

/**
 * lrg_pixel_animation_to_aseprite:
 * @self: an #LrgPixelAnimation
 * @error: return location for a #GError
 *
 * Writes an Aseprite file in the animation's colour mode.  Indexed files use
 * the animation's palette, which must hold every colour (others become the
 * nearest entry); without one the colours of the artwork are collected, at
 * most 255.  Partly transparent pixels are full or nothing in indexed files.
 *
 * Returns: (transfer full) (nullable): the file's contents, or %NULL when
 *   something does not fit the format
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes *lrg_pixel_animation_to_aseprite (LrgPixelAnimation  *self,
                                         GError            **error);

/**
 * lrg_pixel_animation_save_aseprite:
 * @self: an #LrgPixelAnimation
 * @path: (type filename): where to write
 * @error: return location for a #GError
 *
 * As lrg_pixel_animation_to_aseprite(), into a file.
 *
 * Returns: %TRUE on success
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_pixel_animation_save_aseprite (LrgPixelAnimation  *self,
                                            const gchar        *path,
                                            GError            **error);

G_END_DECLS
