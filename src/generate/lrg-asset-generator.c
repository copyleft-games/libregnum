/* lrg-asset-generator.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */

#include "config.h"

#include "lrg-asset-generator.h"

G_DEFINE_INTERFACE (LrgAssetGenerator, lrg_asset_generator, G_TYPE_OBJECT)

static gboolean
supports_every_kind (LrgAssetGenerator *self,
                     LrgAssetKind       kind)
{
    return TRUE;
}

static LrgGeneratedAsset *
finish_task (LrgAssetGenerator  *self,
             GAsyncResult       *result,
             GError            **error)
{
    g_return_val_if_fail (g_task_is_valid (result, self), NULL);
    return g_task_propagate_pointer (G_TASK (result), error);
}

static void
lrg_asset_generator_default_init (LrgAssetGeneratorInterface *iface)
{
    iface->supports_kind = supports_every_kind;
    iface->generate_finish = finish_task;
}

const gchar *
lrg_asset_generator_get_name (LrgAssetGenerator *self)
{
    g_return_val_if_fail (LRG_IS_ASSET_GENERATOR (self), NULL);
    return LRG_ASSET_GENERATOR_GET_IFACE (self)->get_name (self);
}

gboolean
lrg_asset_generator_supports_kind (LrgAssetGenerator *self,
                                   LrgAssetKind       kind)
{
    g_return_val_if_fail (LRG_IS_ASSET_GENERATOR (self), FALSE);
    return LRG_ASSET_GENERATOR_GET_IFACE (self)->supports_kind (self, kind);
}

void
lrg_asset_generator_generate_async (LrgAssetGenerator   *self,
                                    LrgAssetRequest     *request,
                                    LrgAssetProgress    *progress,
                                    GCancellable        *cancellable,
                                    GAsyncReadyCallback  callback,
                                    gpointer             user_data)
{
    g_autoptr(LrgAssetRequest) copy = NULL;
    GError                    *error = NULL;

    g_return_if_fail (LRG_IS_ASSET_GENERATOR (self));
    g_return_if_fail (LRG_IS_ASSET_REQUEST (request));
    g_return_if_fail (progress == NULL || LRG_IS_ASSET_PROGRESS (progress));
    g_return_if_fail (cancellable == NULL || G_IS_CANCELLABLE (cancellable));

    if (!g_cancellable_set_error_if_cancelled (cancellable, &error) &&
        lrg_asset_request_validate (request, &error) &&
        !lrg_asset_generator_supports_kind (self, lrg_asset_request_get_kind (request)))
    {
        g_set_error (&error, LRG_ASSET_GENERATION_ERROR, LRG_ASSET_GENERATION_ERROR_UNSUPPORTED,
                     "\"%s\" does not make this kind of asset", lrg_asset_generator_get_name (self));
    }
    if (error != NULL)
    {
        g_task_report_error (self, callback, user_data, lrg_asset_generator_generate_async, error);
        return;
    }
    copy = lrg_asset_request_copy (request);
    LRG_ASSET_GENERATOR_GET_IFACE (self)->generate_async (self, copy, progress, cancellable, callback, user_data);
}

LrgGeneratedAsset *
lrg_asset_generator_generate_finish (LrgAssetGenerator  *self,
                                     GAsyncResult       *result,
                                     GError            **error)
{
    g_return_val_if_fail (LRG_IS_ASSET_GENERATOR (self), NULL);
    g_return_val_if_fail (G_IS_ASYNC_RESULT (result), NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    /* refused before the implementation saw it */
    if (g_async_result_is_tagged (result, lrg_asset_generator_generate_async))
        return finish_task (self, result, error);
    return LRG_ASSET_GENERATOR_GET_IFACE (self)->generate_finish (self, result, error);
}

static void
keep_result (GObject      *source,
             GAsyncResult *result,
             gpointer      user_data)
{
    GAsyncResult **kept = user_data;

    *kept = g_object_ref (result);
}

LrgGeneratedAsset *
lrg_asset_generator_generate (LrgAssetGenerator  *self,
                              LrgAssetRequest    *request,
                              GCancellable       *cancellable,
                              GError            **error)
{
    g_autoptr(GMainContext) context = NULL;
    g_autoptr(GAsyncResult) result = NULL;

    g_return_val_if_fail (LRG_IS_ASSET_GENERATOR (self), NULL);
    g_return_val_if_fail (LRG_IS_ASSET_REQUEST (request), NULL);
    g_return_val_if_fail (error == NULL || *error == NULL, NULL);

    context = g_main_context_new ();
    g_main_context_push_thread_default (context);
    lrg_asset_generator_generate_async (self, request, NULL, cancellable, keep_result, &result);
    while (result == NULL)
        g_main_context_iteration (context, TRUE);
    g_main_context_pop_thread_default (context);
    return lrg_asset_generator_generate_finish (self, result, error);
}
