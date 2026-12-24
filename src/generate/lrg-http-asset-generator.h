/* lrg-http-asset-generator.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgHttpAssetGenerator - a generation service reached over HTTP and
 * described in YAML: which address, what to send, where in the answers
 * the job, its state and its result are. For self-hosted image and
 * image-to-3D servers.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-asset-generator.h"

G_BEGIN_DECLS

#define LRG_TYPE_HTTP_ASSET_GENERATOR (lrg_http_asset_generator_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgHttpAssetGenerator, lrg_http_asset_generator, LRG, HTTP_ASSET_GENERATOR, GObject)

/**
 * lrg_http_asset_generator_new_from_file:
 * @path: (type filename): the service's description, YAML
 * @error: (nullable): return location for a #GError
 *
 * Reads the description of a service (docs/modules/generate/http.org has
 * its keys). No request is sent, and none is ever sent anywhere but to the
 * `endpoint` in it and the `download-hosts` it lists: there is no built-in
 * service.
 *
 * Returns: (transfer full) (nullable): the generator, or %NULL with
 *   %LRG_ASSET_GENERATION_ERROR_CONFIG or %LRG_ASSET_GENERATION_ERROR_IO
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgHttpAssetGenerator *
lrg_http_asset_generator_new_from_file (const gchar  *path,
                                        GError      **error);

/**
 * lrg_http_asset_generator_new_from_data:
 * @yaml: the service's description
 * @base_dir: (type filename) (nullable): the directory a relative key file
 *   is in, %NULL for the current one
 * @error: (nullable): return location for a #GError
 *
 * lrg_http_asset_generator_new_from_file() for text in memory.
 *
 * Returns: (transfer full) (nullable): the generator, or %NULL with
 *   %LRG_ASSET_GENERATION_ERROR_CONFIG
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgHttpAssetGenerator *
lrg_http_asset_generator_new_from_data (const gchar  *yaml,
                                        const gchar  *base_dir,
                                        GError      **error);

/**
 * lrg_http_asset_generator_is_built_in:
 *
 * Returns: whether this libregnum can send requests (SOUP=1). Without, a
 *   description still loads but every generation fails with
 *   %LRG_ASSET_GENERATION_ERROR_UNSUPPORTED
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_http_asset_generator_is_built_in (void);

/**
 * lrg_http_asset_generator_get_endpoint:
 * @self: an #LrgHttpAssetGenerator
 *
 * Returns: (transfer none): the address requests go to, to show before the
 *   first one
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_http_asset_generator_get_endpoint (LrgHttpAssetGenerator *self);

G_END_DECLS
