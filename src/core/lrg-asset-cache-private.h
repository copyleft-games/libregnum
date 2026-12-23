/* lrg-asset-cache-private.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * For the generators inside the library.  Not installed.
 */

#pragma once

#include "lrg-asset-cache.h"

G_BEGIN_DECLS

/* The files a key was made from: canonical paths, the first one asked for
 * first.  Owned by the key. */
G_GNUC_INTERNAL GPtrArray * _lrg_asset_key_get_files (const LrgAssetKey *self);

/* The material a `.texture.yaml` bakes to (lrg-asset-manager.c). */
G_GNUC_INTERNAL gchar * _lrg_bake_texture_material (const gchar  *path,
                                                    GError      **error);

G_END_DECLS
