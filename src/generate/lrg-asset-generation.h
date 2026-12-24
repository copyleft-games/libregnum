/* lrg-asset-generation.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the asset generation types share: the kinds of asset, the error
 * domain, the progress object and safe file names.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include <gio/gio.h>
#include "../lrg-version.h"
#include "../lrg-types.h"

G_BEGIN_DECLS

/**
 * LrgAssetKind:
 * @LRG_ASSET_KIND_SPRITE: one subject on a transparent background
 * @LRG_ASSET_KIND_TILE: a ground or wall tile that repeats
 * @LRG_ASSET_KIND_TEXTURE: a surface texture that repeats
 * @LRG_ASSET_KIND_CONCEPT: a picture to look at (concept art, a reference
 *   for a later image-to-3D request)
 * @LRG_ASSET_KIND_MODEL: a 3D model (binary glTF)
 *
 * What an #LrgAssetRequest asks for.
 *
 * Since: 0.34
 */
typedef enum
{
    LRG_ASSET_KIND_SPRITE,
    LRG_ASSET_KIND_TILE,
    LRG_ASSET_KIND_TEXTURE,
    LRG_ASSET_KIND_CONCEPT,
    LRG_ASSET_KIND_MODEL
} LrgAssetKind;

LRG_AVAILABLE_IN_ALL
GType lrg_asset_kind_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ASSET_KIND (lrg_asset_kind_get_type ())

/**
 * LRG_ASSET_GENERATION_ERROR:
 *
 * Error domain of asset generation. A cancelled operation fails with
 * %G_IO_ERROR_CANCELLED instead.
 *
 * Since: 0.34
 */
#define LRG_ASSET_GENERATION_ERROR (lrg_asset_generation_error_quark ())

LRG_AVAILABLE_IN_ALL
GQuark lrg_asset_generation_error_quark (void);

/**
 * LrgAssetGenerationError:
 * @LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST: the request cannot be sent
 *   (no prompt and no reference image, a bad size or template)
 * @LRG_ASSET_GENERATION_ERROR_UNSUPPORTED: the generator does not make this
 *   kind of asset, or this build lacks it
 * @LRG_ASSET_GENERATION_ERROR_CONFIG: a provider description is wrong, or
 *   its API key is missing
 * @LRG_ASSET_GENERATION_ERROR_NETWORK: the service could not be reached,
 *   or redirected somewhere it may not
 * @LRG_ASSET_GENERATION_ERROR_TIMEOUT: the service took too long
 * @LRG_ASSET_GENERATION_ERROR_REMOTE: the service answered with an error or
 *   with something that does not match its description
 * @LRG_ASSET_GENERATION_ERROR_TOO_LARGE: a size limit was exceeded
 * @LRG_ASSET_GENERATION_ERROR_INVALID_DATA: the image or model is broken or
 *   of an unknown format
 * @LRG_ASSET_GENERATION_ERROR_IO: a file could not be read or written
 *
 * Error codes of %LRG_ASSET_GENERATION_ERROR.
 *
 * Since: 0.34
 */
typedef enum
{
    LRG_ASSET_GENERATION_ERROR_INVALID_REQUEST,
    LRG_ASSET_GENERATION_ERROR_UNSUPPORTED,
    LRG_ASSET_GENERATION_ERROR_CONFIG,
    LRG_ASSET_GENERATION_ERROR_NETWORK,
    LRG_ASSET_GENERATION_ERROR_TIMEOUT,
    LRG_ASSET_GENERATION_ERROR_REMOTE,
    LRG_ASSET_GENERATION_ERROR_TOO_LARGE,
    LRG_ASSET_GENERATION_ERROR_INVALID_DATA,
    LRG_ASSET_GENERATION_ERROR_IO
} LrgAssetGenerationError;

LRG_AVAILABLE_IN_ALL
GType lrg_asset_generation_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ASSET_GENERATION_ERROR (lrg_asset_generation_error_get_type ())

/**
 * lrg_asset_safe_name:
 * @text: (nullable): any text: a prompt, a name typed by a person
 *
 * Makes a file name (without extension) of @text: ASCII letters in lower
 * case, digits, "-" and "_", at most 64 bytes. Everything else becomes a
 * single "-", so the result never holds a path separator, a leading dot or
 * a control character. Names Windows reserves get a leading "_"; text with
 * nothing usable gives "asset".
 *
 * Returns: (transfer full): the name, never empty
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_asset_safe_name (const gchar *text);

#define LRG_TYPE_ASSET_PROGRESS (lrg_asset_progress_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAssetProgress, lrg_asset_progress, LRG, ASSET_PROGRESS, GObject)

/**
 * lrg_asset_progress_new:
 *
 * Creates the object a generation reports to. Pass it to
 * lrg_asset_generator_generate_async() and either connect to
 * #LrgAssetProgress::changed or read it once per frame.
 *
 * The signal is emitted on the thread-default main context of this call,
 * whatever thread reports.
 *
 * Returns: (transfer full): a new #LrgAssetProgress at 0
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetProgress *
lrg_asset_progress_new (void);

/**
 * lrg_asset_progress_report:
 * @self: an #LrgAssetProgress
 * @fraction: 0 .. 1 (clamped; a value below the current one is ignored, so
 *   progress never goes back)
 * @stage: (nullable): what is being done ("queued", "generating",
 *   "downloading"), %NULL to keep the last one
 *
 * Reports progress; for generators. Safe on any thread. Reports that
 * arrive faster than the main context runs are merged into one signal.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_asset_progress_report (LrgAssetProgress *self,
                           gdouble           fraction,
                           const gchar      *stage);

/**
 * lrg_asset_progress_get_fraction:
 * @self: an #LrgAssetProgress
 *
 * Returns: the part that is done, 0 .. 1. Safe on any thread
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gdouble
lrg_asset_progress_get_fraction (LrgAssetProgress *self);

/**
 * lrg_asset_progress_dup_stage:
 * @self: an #LrgAssetProgress
 *
 * Returns: (transfer full) (nullable): what is being done, %NULL before the
 *   first report. Safe on any thread
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_asset_progress_dup_stage (LrgAssetProgress *self);

G_END_DECLS
