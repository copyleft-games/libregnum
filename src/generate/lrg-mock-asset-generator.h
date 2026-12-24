/* lrg-mock-asset-generator.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgMockAssetGenerator - placeholders made on this machine, for tests,
 * for tools under development and for working without a service.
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

#define LRG_TYPE_MOCK_ASSET_GENERATOR (lrg_mock_asset_generator_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMockAssetGenerator, lrg_mock_asset_generator, LRG, MOCK_ASSET_GENERATOR, GObject)

/**
 * lrg_mock_asset_generator_new:
 *
 * A generator (named "mock") that needs no network, no model and no
 * window. The same request always gives the same asset; another prompt,
 * style, model, seed or reference image gives another one. Sprites are
 * symmetric creatures on the background the clean-up is to remove, tiles
 * and textures are patterns that do not repeat before the clean-up,
 * concepts are landscapes, models are lumpy balls. It never pretends to be
 * more: the licence note says "placeholder".
 *
 * Returns: (transfer full): a new #LrgMockAssetGenerator
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMockAssetGenerator *
lrg_mock_asset_generator_new (void);

/**
 * lrg_mock_asset_generator_set_delay:
 * @self: an #LrgMockAssetGenerator
 * @milliseconds: how long each generation takes (0 by default)
 *
 * Makes generations take time, to test progress bars and cancelling.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_mock_asset_generator_set_delay (LrgMockAssetGenerator *self,
                                    guint                  milliseconds);

/**
 * lrg_mock_asset_generator_set_response:
 * @self: an #LrgMockAssetGenerator
 * @data: (nullable): a file, %NULL to make placeholders again
 *
 * Makes every generation answer with @data, as if a service had sent it:
 * it is checked and cleaned like any other.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_mock_asset_generator_set_response (LrgMockAssetGenerator *self,
                                       GBytes                *data);

/**
 * lrg_mock_asset_generator_set_failure:
 * @self: an #LrgMockAssetGenerator
 * @failure: (nullable): the error, %NULL to succeed again
 *
 * Makes every generation fail with a copy of @failure, after the delay.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_mock_asset_generator_set_failure (LrgMockAssetGenerator *self,
                                      const GError          *failure);

G_END_DECLS
