/* lrg-asset-validation.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Checks on images and models that come from outside, before anything
 * else in the engine reads them. The declared sizes are checked before
 * memory is allocated for them.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <graylib.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../graphics/lrg-gltf-geometry.h"
#include "lrg-asset-generation.h"

G_BEGIN_DECLS

#define LRG_TYPE_ASSET_LIMITS (lrg_asset_limits_get_type ())

/**
 * LrgAssetLimits:
 * @max_bytes: the largest file, bytes (64 MiB)
 * @max_dimension: the largest width or height of an image, pixels (8192)
 * @max_vertices: the most vertices of a model, over all placed primitives,
 *   morph targets included (2000000)
 * @max_triangles: the most triangles of a model (2000000)
 * @max_images: the most images embedded in a model (64)
 *
 * How large a generated asset may be. The values in brackets are those of
 * lrg_asset_limits_new().
 *
 * Since: 0.34
 */
struct _LrgAssetLimits
{
    guint64 max_bytes;
    guint   max_dimension;
    guint   max_vertices;
    guint   max_triangles;
    guint   max_images;
};

LRG_AVAILABLE_IN_ALL
GType lrg_asset_limits_get_type (void) G_GNUC_CONST;

/**
 * lrg_asset_limits_new:
 *
 * Returns: (transfer full): the default limits
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetLimits *
lrg_asset_limits_new (void);

/**
 * lrg_asset_limits_copy:
 * @self: an #LrgAssetLimits
 *
 * Returns: (transfer full): a copy
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetLimits *
lrg_asset_limits_copy (const LrgAssetLimits *self);

/**
 * lrg_asset_limits_free:
 * @self: (nullable): an #LrgAssetLimits
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_asset_limits_free (LrgAssetLimits *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgAssetLimits, lrg_asset_limits_free)

/**
 * lrg_asset_sniff_type:
 * @data: file contents
 *
 * Tells the file type from the first bytes; what a server or a file name
 * claims is never used.
 *
 * Returns: (transfer none) (nullable): "image/png", "image/jpeg",
 *   "image/webp", "image/gif" or "model/gltf-binary", %NULL for anything
 *   else
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_asset_sniff_type (GBytes *data);

/**
 * lrg_asset_validate_image:
 * @data: a PNG or JPEG file
 * @limits: (nullable): the limits, %NULL for the defaults
 * @error: (nullable): return location for a #GError
 *
 * Checks an image file and decodes it. The size in its header is compared
 * with the limits before it is decoded; a PNG's chunks and their checksums
 * are checked as well, so a truncated download is refused. Needs no
 * window.
 *
 * Returns: (transfer full) (nullable): the image, or %NULL with
 *   %LRG_ASSET_GENERATION_ERROR_INVALID_DATA or
 *   %LRG_ASSET_GENERATION_ERROR_TOO_LARGE
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *
lrg_asset_validate_image (GBytes                *data,
                          const LrgAssetLimits  *limits,
                          GError               **error);

/**
 * lrg_asset_validate_model:
 * @data: a binary glTF 2.0 file (GLB)
 * @limits: (nullable): the limits, %NULL for the defaults
 * @error: (nullable): return location for a #GError
 *
 * Checks a model file and reads its geometry. Refused are: anything but a
 * GLB whose length matches its header; references to other files; required
 * extensions the engine cannot read (Draco, meshopt, Basis Universal,
 * WebP); more geometry than the limits allow, counted from the
 * declarations before it is read; broken references and accessors
 * (#LrgGltfInfo, #LrgGltfGeometry); positions that are not finite; a model
 * without a triangle or without extent; an embedded image that
 * lrg_asset_validate_image() refuses. Needs no window.
 *
 * Returns: (transfer full) (nullable): the geometry, or %NULL with
 *   %LRG_ASSET_GENERATION_ERROR_INVALID_DATA or
 *   %LRG_ASSET_GENERATION_ERROR_TOO_LARGE
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGltfGeometry *
lrg_asset_validate_model (GBytes                *data,
                          const LrgAssetLimits  *limits,
                          GError               **error);

G_END_DECLS
