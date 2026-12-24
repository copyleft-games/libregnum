/* lrg-asset-generator.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAssetGenerator - something that turns an LrgAssetRequest into an
 * asset. LrgAiAssetGenerator asks an image model through ai-glib,
 * LrgHttpAssetGenerator a service described in YAML, and
 * LrgMockAssetGenerator makes placeholders offline.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "lrg-asset-generation.h"
#include "lrg-asset-request.h"
#include "lrg-generated-asset.h"

G_BEGIN_DECLS

#define LRG_TYPE_ASSET_GENERATOR (lrg_asset_generator_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_INTERFACE (LrgAssetGenerator, lrg_asset_generator, LRG, ASSET_GENERATOR, GObject)

/**
 * LrgAssetGeneratorInterface:
 * @g_iface: parent interface
 * @get_name: a short name for the provenance record. Required
 * @supports_kind: whether it makes a kind of asset. The default says yes
 *   to all
 * @generate_async: starts a generation. Required. The request is valid, of
 *   a supported kind and belongs to the generator (nobody changes it). The
 *   asset is made with lrg_generated_asset_new(), on a worker thread
 * @generate_finish: ends it. The default takes the pointer of the #GTask
 *   @generate_async completed
 *
 * Implement it to add a generator.
 *
 * Since: 0.34
 */
struct _LrgAssetGeneratorInterface
{
    GTypeInterface g_iface;

    const gchar *       (*get_name)        (LrgAssetGenerator    *self);
    gboolean            (*supports_kind)   (LrgAssetGenerator    *self,
                                            LrgAssetKind          kind);
    void                (*generate_async)  (LrgAssetGenerator    *self,
                                            LrgAssetRequest      *request,
                                            LrgAssetProgress     *progress,
                                            GCancellable         *cancellable,
                                            GAsyncReadyCallback   callback,
                                            gpointer              user_data);
    LrgGeneratedAsset * (*generate_finish) (LrgAssetGenerator    *self,
                                            GAsyncResult         *result,
                                            GError              **error);

    /*< private >*/
    gpointer _reserved[8];
};

/**
 * lrg_asset_generator_get_name:
 * @self: an #LrgAssetGenerator
 *
 * Returns: (transfer none): its name, as recorded with its assets
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_asset_generator_get_name (LrgAssetGenerator *self);

/**
 * lrg_asset_generator_supports_kind:
 * @self: an #LrgAssetGenerator
 * @kind: a kind of asset
 *
 * Returns: whether it can make @kind
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_asset_generator_supports_kind (LrgAssetGenerator *self,
                                   LrgAssetKind       kind);

/**
 * lrg_asset_generator_generate_async:
 * @self: an #LrgAssetGenerator
 * @request: what to make; copied, so it may be changed right after
 * @progress: (nullable): where to report progress
 * @cancellable: (nullable): a #GCancellable
 * @callback: (scope async) (closure user_data): called when it is done, on
 *   the thread-default main context of this call
 * @user_data: its data
 *
 * Starts making an asset. Several may run at once. Progress reaches 1
 * before @callback is called, on success.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_asset_generator_generate_async (LrgAssetGenerator   *self,
                                    LrgAssetRequest     *request,
                                    LrgAssetProgress    *progress,
                                    GCancellable        *cancellable,
                                    GAsyncReadyCallback  callback,
                                    gpointer             user_data);

/**
 * lrg_asset_generator_generate_finish:
 * @self: an #LrgAssetGenerator
 * @result: the #GAsyncResult
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the asset, or %NULL with an
 *   %LRG_ASSET_GENERATION_ERROR, or %G_IO_ERROR_CANCELLED
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGeneratedAsset *
lrg_asset_generator_generate_finish (LrgAssetGenerator  *self,
                                     GAsyncResult       *result,
                                     GError            **error);

/**
 * lrg_asset_generator_generate:
 * @self: an #LrgAssetGenerator
 * @request: what to make
 * @cancellable: (nullable): a #GCancellable
 * @error: (nullable): return location for a #GError
 *
 * Makes an asset and waits for it, which can take minutes: for tools and
 * tests, not for a game loop.
 *
 * Returns: (transfer full) (nullable): the asset, or %NULL with @error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGeneratedAsset *
lrg_asset_generator_generate (LrgAssetGenerator  *self,
                              LrgAssetRequest    *request,
                              GCancellable       *cancellable,
                              GError            **error);

G_END_DECLS
