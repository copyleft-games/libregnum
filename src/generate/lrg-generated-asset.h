/* lrg-generated-asset.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGeneratedAsset - a checked and cleaned image or model together with
 * the record of how it was made.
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
#include "../scene/lrg-mesh-data.h"
#include "lrg-asset-generation.h"
#include "lrg-asset-request.h"
#include "lrg-asset-validation.h"

G_BEGIN_DECLS

/**
 * LRG_ASSET_PROVENANCE_SUFFIX:
 *
 * What is added to an asset's file name to name its provenance record:
 * "barrel.png" has "barrel.png.provenance.yaml".
 *
 * Since: 0.34
 */
#define LRG_ASSET_PROVENANCE_SUFFIX ".provenance.yaml"

#define LRG_TYPE_GENERATED_ASSET (lrg_generated_asset_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGeneratedAsset, lrg_generated_asset, LRG, GENERATED_ASSET, GObject)

/**
 * lrg_generated_asset_new:
 * @request: what was asked for
 * @generator: the generator's name
 * @data: the file the generator gave
 * @limits: (nullable): the limits, %NULL for the defaults
 * @error: (nullable): return location for a #GError
 *
 * What every generator ends with: checks the file
 * (lrg_asset_validate_image(), lrg_asset_validate_model()), runs the
 * request's clean-up on an image, and starts the provenance record from
 * the request. An image is always written again as PNG, which also drops
 * whatever the service put into its metadata; a model is kept byte for
 * byte. Can take a while: call it on a worker thread.
 *
 * Returns: (transfer full) (nullable): the asset, or %NULL with @error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGeneratedAsset *
lrg_generated_asset_new (LrgAssetRequest       *request,
                         const gchar           *generator,
                         GBytes                *data,
                         const LrgAssetLimits  *limits,
                         GError               **error);

/**
 * lrg_generated_asset_new_from_file:
 * @path: (type filename): an asset lrg_generated_asset_save() wrote
 * @error: (nullable): return location for a #GError
 *
 * Reads an asset and its provenance record back, checking both. Fails with
 * %LRG_ASSET_GENERATION_ERROR_IO when a file cannot be read and
 * %LRG_ASSET_GENERATION_ERROR_INVALID_DATA when one is broken.
 *
 * Returns: (transfer full) (nullable): the asset, or %NULL with @error
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGeneratedAsset *
lrg_generated_asset_new_from_file (const gchar  *path,
                                   GError      **error);

/**
 * lrg_generated_asset_save:
 * @self: an #LrgGeneratedAsset
 * @directory: (type filename): where to; made when it does not exist
 * @name: (nullable): a file name without extension, %NULL to make one of
 *   the prompt; goes through lrg_asset_safe_name()
 * @error: (nullable): return location for a #GError
 *
 * Writes the asset and, next to it, its provenance record
 * (%LRG_ASSET_PROVENANCE_SUFFIX). Existing files are never overwritten: a
 * number is added to the name instead.
 *
 * Returns: (transfer full) (nullable) (type filename): the asset's path,
 *   or %NULL with %LRG_ASSET_GENERATION_ERROR_IO
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_generated_asset_save (LrgGeneratedAsset  *self,
                          const gchar        *directory,
                          const gchar        *name,
                          GError            **error);

/**
 * lrg_generated_asset_dup_provenance:
 * @self: an #LrgGeneratedAsset
 *
 * The provenance record as YAML: `version`, `generator`, `kind`, `type`,
 * `sha256` (of the asset), `source-sha256` (of what the generator gave),
 * `date`, `prompt`, `sent-prompt`, `negative-prompt`, `style`, `model`,
 * `seed`, `licence`, `parameters` and `references` (`name`, `role`,
 * `sha256`). What is not known is left out. Endpoints and keys are never
 * in it.
 *
 * Returns: (transfer full): the YAML text
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar *
lrg_generated_asset_dup_provenance (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_get_kind:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: what it is
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetKind
lrg_generated_asset_get_kind (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_get_data:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none): the file: PNG for an image, GLB for a model
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes *
lrg_generated_asset_get_data (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_get_mime_type:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none): "image/png" or "model/gltf-binary"
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_generated_asset_get_mime_type (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_get_extension:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none): ".png" or ".glb"
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_generated_asset_get_extension (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_get_image:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none) (nullable): the image, %NULL for a model
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GrlImage *
lrg_generated_asset_get_image (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_get_geometry:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none) (nullable): the model as read, with its
 *   materials and images, %NULL for an image
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGltfGeometry *
lrg_generated_asset_get_geometry (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_build_mesh:
 * @self: an #LrgGeneratedAsset
 * @error: (nullable): return location for a #GError
 *
 * The model as one #LrgMeshData in scene space: a submesh per primitive,
 * a material slot per glTF material, normals (computed where the file has
 * none), uvs, and vertex colours that hold the material's base colour
 * times the file's own. Textures stay in the geometry
 * (lrg_gltf_geometry_load_image()).
 *
 * Returns: (transfer full) (nullable): the mesh, or %NULL with @error
 *   (%LRG_ASSET_GENERATION_ERROR_UNSUPPORTED for an image)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgMeshData *
lrg_generated_asset_build_mesh (LrgGeneratedAsset  *self,
                                GError            **error);

/**
 * lrg_generated_asset_is_modified:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: whether the file read by lrg_generated_asset_new_from_file() is
 *   no longer the one that was generated (someone worked on it)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean
lrg_generated_asset_is_modified (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_get_generator:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none): the name of the generator
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_generated_asset_get_generator (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_get_prompt:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none) (nullable): the request's prompt
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_generated_asset_get_prompt (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_get_sent_prompt:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none) (nullable): the prompt the model got
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_generated_asset_get_sent_prompt (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_set_sent_prompt:
 * @self: an #LrgGeneratedAsset
 * @prompt: (nullable): the prompt the model got, when a generator or a
 *   service changed it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_generated_asset_set_sent_prompt (LrgGeneratedAsset *self,
                                     const gchar       *prompt);

/**
 * lrg_generated_asset_get_model:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none) (nullable): the model that made it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_generated_asset_get_model (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_set_model:
 * @self: an #LrgGeneratedAsset
 * @model: (nullable): the model that made it
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_generated_asset_set_model (LrgGeneratedAsset *self,
                               const gchar       *model);

/**
 * lrg_generated_asset_get_seed:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: the seed that was used, -1 when it is not known
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gint64
lrg_generated_asset_get_seed (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_set_seed:
 * @self: an #LrgGeneratedAsset
 * @seed: the seed that was used, -1 when it is not known
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_generated_asset_set_seed (LrgGeneratedAsset *self,
                              gint64             seed);

/**
 * lrg_generated_asset_get_date:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none): when it was made, ISO 8601 in UTC. The
 *   `SOURCE_DATE_EPOCH` environment variable replaces the clock, for
 *   builds that must be reproducible
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_generated_asset_get_date (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_get_licence:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none): the licence note; a reminder to look it up
 *   when neither the request nor the generator has one
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_generated_asset_get_licence (LrgGeneratedAsset *self);

/**
 * lrg_generated_asset_set_default_licence:
 * @self: an #LrgGeneratedAsset
 * @licence: (nullable): the generator's licence note
 *
 * For generators: records @licence unless the request had its own.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void
lrg_generated_asset_set_default_licence (LrgGeneratedAsset *self,
                                         const gchar       *licence);

/**
 * lrg_generated_asset_get_sha256:
 * @self: an #LrgGeneratedAsset
 *
 * Returns: (transfer none): the SHA-256 of lrg_generated_asset_get_data(),
 *   in hexadecimal
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar *
lrg_generated_asset_get_sha256 (LrgGeneratedAsset *self);

G_END_DECLS
