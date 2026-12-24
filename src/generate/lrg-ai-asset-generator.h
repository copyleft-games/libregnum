/* lrg-ai-asset-generator.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAiAssetGenerator - sprites, tiles, textures and concept images from
 * an image model, through ai-glib (AI=1).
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

#define LRG_TYPE_AI_ASSET_GENERATOR (lrg_ai_asset_generator_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAiAssetGenerator, lrg_ai_asset_generator, LRG, AI_ASSET_GENERATOR, GObject)

/**
 * lrg_ai_asset_generator_new:
 * @provider: "openai", "gemini", "grok" or "openai-compatible"
 * @error: (nullable): return location for a #GError
 *
 * A generator over one of ai-glib's image models. The provider must be
 * named: none is ever chosen for you. Its key and address come from where
 * ai-glib reads them (`OPENAI_API_KEY`, `OPENAI_BASE_URL`,
 * `OPENAI_COMPATIBLE_BASE_URL`, `GEMINI_API_KEY`, `XAI_API_KEY`, ...). No
 * request is sent here.
 *
 * Returns: (transfer full) (nullable): the generator, or %NULL with
 *   %LRG_ASSET_GENERATION_ERROR_UNSUPPORTED in a build without ai-glib
 *   (AI=0) or for another name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAiAssetGenerator *
lrg_ai_asset_generator_new (const gchar  *provider,
                            GError      **error);

/**
 * lrg_ai_asset_generator_new_for_client:
 * @client: an object that implements ai-glib's `AiImageGenerator`
 * @name: its name for the provenance record
 * @error: (nullable): return location for a #GError
 *
 * For a game that sets up its ai-glib client itself, or has its own.
 *
 * Returns: (transfer full) (nullable): the generator, or %NULL with
 *   %LRG_ASSET_GENERATION_ERROR_UNSUPPORTED when @client makes no images
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAiAssetGenerator *
lrg_ai_asset_generator_new_for_client (GObject      *client,
                                       const gchar  *name,
                                       GError      **error);

/**
 * lrg_ai_asset_generator_is_built_in:
 *
 * Returns: whether this libregnum has ai-glib (AI=1)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_ai_asset_generator_is_built_in (void);

/**
 * lrg_ai_asset_generator_get_licence:
 * @self: an #LrgAiAssetGenerator
 *
 * Returns: (transfer none) (nullable): the licence note recorded with
 *   assets whose request has none
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_ai_asset_generator_get_licence (LrgAiAssetGenerator *self);

/**
 * lrg_ai_asset_generator_set_licence:
 * @self: an #LrgAiAssetGenerator
 * @licence: (nullable): what the provider's terms say about using its
 *   images
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_ai_asset_generator_set_licence (LrgAiAssetGenerator *self,
                                    const gchar         *licence);

G_END_DECLS
