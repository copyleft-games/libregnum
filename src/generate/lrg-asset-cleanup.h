/* lrg-asset-cleanup.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAssetCleanup - turns the picture an image model paints into something
 * a game can use: the background removed, specks dropped, edges that
 * repeat, cropped, scaled, with a hook for further processing.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../pixelart/lrg-palette.h"
#include "lrg-asset-generation.h"

G_BEGIN_DECLS

/**
 * LrgAssetKeyMode:
 * @LRG_ASSET_KEY_MODE_NONE: the background stays
 * @LRG_ASSET_KEY_MODE_AUTO: the colour most of the image's border has is
 *   removed; nothing is when the border has no such colour or the image
 *   has transparency already
 * @LRG_ASSET_KEY_MODE_COLOR: exactly #LrgAssetCleanup:key-color is removed
 *
 * How the background of an image becomes transparent.
 *
 * Since: 0.34
 */
typedef enum
{
    LRG_ASSET_KEY_MODE_NONE,
    LRG_ASSET_KEY_MODE_AUTO,
    LRG_ASSET_KEY_MODE_COLOR
} LrgAssetKeyMode;

LRG_AVAILABLE_IN_ALL
GType lrg_asset_key_mode_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ASSET_KEY_MODE (lrg_asset_key_mode_get_type ())

#define LRG_TYPE_ASSET_CLEANUP (lrg_asset_cleanup_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAssetCleanup, lrg_asset_cleanup, LRG, ASSET_CLEANUP, GObject)

/**
 * LrgAssetPostProcessFunc:
 * @image: the image (RGBA8), keyed and cropped, not yet scaled
 * @user_data: the function's data
 * @error: return location for a #GError
 *
 * Processes a generated image further: grid snapping, a palette, an
 * outline. Runs on the generator's worker thread, so it must not touch the
 * GPU or the scene.
 *
 * Returns: (transfer full) (nullable): the image to go on with (it may be
 *   a new reference to @image), or %NULL with @error
 *
 * Since: 0.34
 */
typedef GrlImage *(*LrgAssetPostProcessFunc) (GrlImage  *image,
                                              gpointer   user_data,
                                              GError   **error);

/**
 * lrg_asset_cleanup_new:
 *
 * Returns: (transfer full): a clean-up that changes nothing until its
 *   properties are set
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetCleanup *
lrg_asset_cleanup_new (void);

/**
 * lrg_asset_cleanup_new_for_kind:
 * @kind: what the image is for
 *
 * The clean-up a request of @kind gets by default. Sprites: background
 * keyed (%LRG_ASSET_KEY_MODE_AUTO), specks under 16 pixels dropped, cropped
 * with a pixel of margin, alpha either 0 or 255. Tiles and textures: made
 * to repeat (#LrgAssetCleanup:seamless). Concepts and models: nothing.
 *
 * Returns: (transfer full): a new #LrgAssetCleanup
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetCleanup *
lrg_asset_cleanup_new_for_kind (LrgAssetKind kind);

/**
 * lrg_asset_cleanup_copy:
 * @self: an #LrgAssetCleanup
 *
 * Returns: (transfer full): a copy, which shares the post-process function
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetCleanup *
lrg_asset_cleanup_copy (LrgAssetCleanup *self);

/**
 * lrg_asset_cleanup_set_post_process:
 * @self: an #LrgAssetCleanup
 * @func: (scope notified) (nullable) (closure user_data) (destroy destroy):
 *   the function, %NULL for none
 * @user_data: its data
 * @destroy: (nullable): frees @user_data
 *
 * Adds a step after keying and cropping and before scaling. An image that
 * comes back in the requested size is not scaled again, so a pixel art
 * step can do its own reduction. @destroy may run on a worker thread.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_asset_cleanup_set_post_process (LrgAssetCleanup         *self,
                                    LrgAssetPostProcessFunc  func,
                                    gpointer                 user_data,
                                    GDestroyNotify           destroy);

/**
 * lrg_asset_cleanup_set_palette:
 * @self: an #LrgAssetCleanup
 * @palette: (nullable): the only colours pixel art may have (copied), or
 *   %NULL to choose #LrgAssetCleanup:pixel-colors from the image
 *
 * Sets #LrgAssetCleanup:palette, so that every asset of a game shares its
 * colours. Used with #LrgAssetCleanup:pixel-art.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_asset_cleanup_set_palette (LrgAssetCleanup *self,
                               LrgPalette      *palette);

/**
 * lrg_asset_cleanup_get_key_mode:
 * @self: an #LrgAssetCleanup
 *
 * Returns: how the background is removed
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetKeyMode
lrg_asset_cleanup_get_key_mode (LrgAssetCleanup *self);

/**
 * lrg_asset_cleanup_get_key_color:
 * @self: an #LrgAssetCleanup
 * @r: (out) (optional): red, 0 .. 255
 * @g: (out) (optional): green
 * @b: (out) (optional): blue
 *
 * The background colour prompts ask for (magenta by default) and
 * %LRG_ASSET_KEY_MODE_COLOR removes.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_asset_cleanup_get_key_color (LrgAssetCleanup *self,
                                 guint8          *r,
                                 guint8          *g,
                                 guint8          *b);

/**
 * lrg_asset_cleanup_apply:
 * @self: an #LrgAssetCleanup
 * @image: the image, which is not changed
 * @width: width of the result, 0 for the width it has by then
 * @height: height of the result, 0 for the height it has by then
 * @error: (nullable): return location for a #GError
 *
 * Runs the steps in this order: key, specks, seamless, trim, pixel art,
 * post-process, scale, alpha threshold. A trimmed image keeps its proportions when it is
 * scaled and is centred on transparency; any other image is stretched to
 * the size. With only one of @width and @height the other follows.
 * Scaling down averages (weighted by alpha, so the removed background does
 * not bleed in), scaling up repeats pixels. With
 * #LrgAssetCleanup:pixel-art the reduction chooses whole art pixels, and a
 * trimmed image only grows by a whole factor. Needs no window.
 *
 * Fails with %LRG_ASSET_GENERATION_ERROR_INVALID_DATA when nothing is left
 * of the image, or with the post-process function's error.
 *
 * Returns: (transfer full) (nullable): a new RGBA8 image, or %NULL with
 *   @error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *
lrg_asset_cleanup_apply (LrgAssetCleanup  *self,
                         GrlImage         *image,
                         guint             width,
                         guint             height,
                         GError          **error);

G_END_DECLS
