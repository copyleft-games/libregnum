/* lrg-asset-request.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAssetRequest - what to generate: the kind of asset, the prompt and
 * its template, reference images, the seed, the size and the clean-up.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-asset-generation.h"
#include "lrg-asset-cleanup.h"

G_BEGIN_DECLS

#define LRG_TYPE_ASSET_REQUEST (lrg_asset_request_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAssetRequest, lrg_asset_request, LRG, ASSET_REQUEST, GObject)

/**
 * lrg_asset_request_new:
 * @kind: what to make
 * @prompt: (nullable): what it shows ("a wooden barrel"); an image-to-3D
 *   request may do without
 *
 * The rest is set through the properties. The clean-up is the one of
 * lrg_asset_cleanup_new_for_kind().
 *
 * Returns: (transfer full): a new #LrgAssetRequest
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetRequest *
lrg_asset_request_new (LrgAssetKind  kind,
                       const gchar  *prompt);

/**
 * lrg_asset_request_copy:
 * @self: an #LrgAssetRequest
 *
 * Generators work on such a copy, so a request may be changed and sent
 * again while the first one runs.
 *
 * Returns: (transfer full): a deep copy (reference images are shared, they
 *   never change)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetRequest *
lrg_asset_request_copy (LrgAssetRequest *self);

/**
 * lrg_asset_request_validate:
 * @self: an #LrgAssetRequest
 * @error: (nullable): return location for a #GError
 *
 * Checks that there is a prompt or a reference image, that every text is
 * UTF-8 and that the template can be expanded. lrg_asset_generator_generate_async() does this first.
 *
 * Returns: %FALSE with %LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_asset_request_validate (LrgAssetRequest  *self,
                            GError          **error);

/**
 * lrg_asset_request_get_default_template:
 * @kind: a kind of asset
 *
 * The prompt template used when #LrgAssetRequest:template is %NULL.
 *
 * Returns: (transfer none): the template
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_asset_request_get_default_template (LrgAssetKind kind);

/**
 * lrg_asset_request_build_prompt:
 * @self: an #LrgAssetRequest
 * @error: (nullable): return location for a #GError
 *
 * Expands the template into the prompt a generator sends. `${name}` is
 * replaced by a variable: `prompt`, `style`, `kind`, `width`, `height`
 * (the size of the result, empty when it is 0) or `key_color` (the
 * background to paint, like "magenta (#FF00FF)", empty when the clean-up
 * removes none). A part in square brackets is left out when a variable in
 * it is empty: `${prompt}[, ${style}]`. `$$`, `$[` and `$]` stand for the
 * characters themselves. The prompt's own text is never expanded.
 *
 * Returns: (transfer full) (nullable): the prompt, or %NULL with
 *   %LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST for an unknown variable or
 *   an open bracket
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_asset_request_build_prompt (LrgAssetRequest  *self,
                                GError          **error);

/**
 * lrg_asset_request_get_kind:
 * @self: an #LrgAssetRequest
 *
 * Returns: what to make
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetKind
lrg_asset_request_get_kind (LrgAssetRequest *self);

/**
 * lrg_asset_request_get_prompt:
 * @self: an #LrgAssetRequest
 *
 * Returns: (transfer none) (nullable): what it shows, before the template
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_asset_request_get_prompt (LrgAssetRequest *self);

/**
 * lrg_asset_request_get_negative_prompt:
 * @self: an #LrgAssetRequest
 *
 * Returns: (transfer none) (nullable): what must not be in it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_asset_request_get_negative_prompt (LrgAssetRequest *self);

/**
 * lrg_asset_request_get_style:
 * @self: an #LrgAssetRequest
 *
 * Returns: (transfer none) (nullable): the style ("16-bit pixel art")
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_asset_request_get_style (LrgAssetRequest *self);

/**
 * lrg_asset_request_get_model:
 * @self: an #LrgAssetRequest
 *
 * Returns: (transfer none) (nullable): the model to use, %NULL for the
 *   generator's default
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_asset_request_get_model (LrgAssetRequest *self);

/**
 * lrg_asset_request_get_seed:
 * @self: an #LrgAssetRequest
 *
 * Returns: the seed, -1 when the generator chooses
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint64
lrg_asset_request_get_seed (LrgAssetRequest *self);

/**
 * lrg_asset_request_get_size:
 * @self: an #LrgAssetRequest
 * @width: (out) (optional): #LrgAssetRequest:width
 * @height: (out) (optional): #LrgAssetRequest:height
 *
 * The size of the finished image.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_asset_request_get_size (LrgAssetRequest *self,
                            guint           *width,
                            guint           *height);

/**
 * lrg_asset_request_get_source_size:
 * @self: an #LrgAssetRequest
 * @width: (out) (optional): #LrgAssetRequest:source-width
 * @height: (out) (optional): #LrgAssetRequest:source-height
 *
 * The size the image is generated in, before the clean-up scales it.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_asset_request_get_source_size (LrgAssetRequest *self,
                                   guint           *width,
                                   guint           *height);

/**
 * lrg_asset_request_get_licence:
 * @self: an #LrgAssetRequest
 *
 * Returns: (transfer none) (nullable): the licence note to record, %NULL
 *   for the generator's
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_asset_request_get_licence (LrgAssetRequest *self);

/**
 * lrg_asset_request_get_cleanup:
 * @self: an #LrgAssetRequest
 *
 * Returns: (transfer none) (nullable): what is done to the image, %NULL
 *   for nothing but scaling
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetCleanup *
lrg_asset_request_get_cleanup (LrgAssetRequest *self);

/**
 * lrg_asset_request_set_cleanup:
 * @self: an #LrgAssetRequest
 * @cleanup: (nullable) (transfer none): what to do to the image, %NULL to
 *   only scale it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_asset_request_set_cleanup (LrgAssetRequest *self,
                               LrgAssetCleanup *cleanup);

/**
 * lrg_asset_request_add_reference:
 * @self: an #LrgAssetRequest
 * @data: a PNG or JPEG file
 * @role: (nullable): what it is for ("front", "style"); some generators
 *   use it
 * @name: (nullable): a name for the provenance record; of a path only the
 *   last part is kept
 * @error: (nullable): return location for a #GError
 *
 * Adds a reference image: the picture an image-to-3D service turns into a
 * model, or an example of the style.
 *
 * Returns: %FALSE with @error when it is not a sound PNG or JPEG
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_asset_request_add_reference (LrgAssetRequest  *self,
                                 GBytes           *data,
                                 const gchar      *role,
                                 const gchar      *name,
                                 GError          **error);

/**
 * lrg_asset_request_add_reference_file:
 * @self: an #LrgAssetRequest
 * @path: (type filename): a PNG or JPEG file
 * @role: (nullable): what it is for
 * @error: (nullable): return location for a #GError
 *
 * lrg_asset_request_add_reference() for a file. It is read now.
 *
 * Returns: %FALSE with @error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_asset_request_add_reference_file (LrgAssetRequest  *self,
                                      const gchar      *path,
                                      const gchar      *role,
                                      GError          **error);

/**
 * lrg_asset_request_get_n_references:
 * @self: an #LrgAssetRequest
 *
 * Returns: the number of reference images
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint
lrg_asset_request_get_n_references (LrgAssetRequest *self);

/**
 * lrg_asset_request_get_reference:
 * @self: an #LrgAssetRequest
 * @index: which one
 * @mime_type: (out) (optional) (transfer none): "image/png" or "image/jpeg"
 * @role: (out) (optional) (transfer none) (nullable): what it is for
 * @name: (out) (optional) (transfer none) (nullable): its name
 *
 * Returns: (transfer none) (nullable): the file, %NULL out of range
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes *
lrg_asset_request_get_reference (LrgAssetRequest  *self,
                                 guint             index,
                                 const gchar     **mime_type,
                                 const gchar     **role,
                                 const gchar     **name);

/**
 * lrg_asset_request_set_parameter:
 * @self: an #LrgAssetRequest
 * @name: a name (letters, digits, "_" and "-")
 * @value: (nullable): the value, %NULL to remove it
 *
 * Sets a value for one service: `${param.NAME}` in the description of an
 * #LrgHttpAssetGenerator. Not for secrets: parameters are written to the
 * provenance record.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_asset_request_set_parameter (LrgAssetRequest *self,
                                 const gchar     *name,
                                 const gchar     *value);

/**
 * lrg_asset_request_get_parameter:
 * @self: an #LrgAssetRequest
 * @name: a name
 *
 * Returns: (transfer none) (nullable): the value
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_asset_request_get_parameter (LrgAssetRequest *self,
                                 const gchar     *name);

/**
 * lrg_asset_request_list_parameters:
 * @self: an #LrgAssetRequest
 *
 * Returns: (transfer full) (array zero-terminated=1): the parameters'
 *   names, sorted
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar **
lrg_asset_request_list_parameters (LrgAssetRequest *self);

G_END_DECLS
