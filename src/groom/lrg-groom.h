/* lrg-groom.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroom - a set of hair, fur and feather layers for one body: the
 * `.rgroom` document.  Growing it on a skin gives an LrgGroomCoat.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "../lrg-types.h"
#include "../scene/lrg-mesh-data.h"
#include "lrg-groom-layer.h"
#include "lrg-groom-coat.h"

G_BEGIN_DECLS

#define LRG_TYPE_GROOM (lrg_groom_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroom, lrg_groom, LRG, GROOM, GObject)

/**
 * lrg_groom_new:
 * @name: (nullable): a name
 *
 * Returns: (transfer full): a groom without layers
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroom * lrg_groom_new (const gchar *name);

/**
 * lrg_groom_new_from_file:
 * @path: a `.rgroom` file
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the groom, or %NULL with every
 *   problem of the file in @error (domain %LRG_DATA_LOADER_ERROR)
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroom * lrg_groom_new_from_file (const gchar  *path,
                                    GError      **error);

/**
 * lrg_groom_new_from_data:
 * @data: `.rgroom` text
 * @length: its length in bytes, or -1 when it ends with a zero
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the groom, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroom * lrg_groom_new_from_data (const gchar  *data,
                                    gssize        length,
                                    GError      **error);

/**
 * lrg_groom_save_to_data:
 * @self: an #LrgGroom
 * @length: (out) (optional): length in bytes
 * @error: (nullable): return location for a #GError
 *
 * Writes the groom as `.rgroom` text.  Settings with their default value
 * are left out; field functions are not part of a file.
 *
 * Returns: (transfer full) (nullable): the text
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_groom_save_to_data (LrgGroom  *self,
                                gsize     *length,
                                GError   **error);

/**
 * lrg_groom_save_to_file:
 * @self: an #LrgGroom
 * @path: where to write
 * @error: (nullable): return location for a #GError
 *
 * Returns: %TRUE when written
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_groom_save_to_file (LrgGroom     *self,
                                 const gchar  *path,
                                 GError      **error);

/**
 * lrg_groom_add_layer:
 * @self: an #LrgGroom
 * @layer: a layer
 *
 * Adds a layer.  Their order is that of the submeshes and material slots
 * of the coat's meshes; layers do not push each other away.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_groom_add_layer (LrgGroom      *self,
                          LrgGroomLayer *layer);

/**
 * lrg_groom_remove_layer:
 * @self: an #LrgGroom
 * @index: a layer
 *
 * Returns: %FALSE when there is no such layer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_groom_remove_layer (LrgGroom *self,
                                 guint     index);

/**
 * lrg_groom_get_n_layers:
 * @self: an #LrgGroom
 *
 * Returns: the number of layers
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_groom_get_n_layers (LrgGroom *self);

/**
 * lrg_groom_get_layer:
 * @self: an #LrgGroom
 * @index: a layer
 *
 * Returns: (transfer none) (nullable): the layer
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomLayer * lrg_groom_get_layer (LrgGroom *self,
                                     guint     index);

/**
 * lrg_groom_grow:
 * @self: an #LrgGroom
 * @skin: the body; it needs outward facing triangles, and smooth normals
 *   for a smooth coat
 * @error: (nullable): return location for a #GError
 *
 * Grows every enabled layer.  The same groom, seed and skin always give
 * the same coat.  A large coat takes seconds: grow it once (in a tool or
 * while loading) and pose or keep the result.
 *
 * Returns: (transfer full) (nullable): the coat, or %NULL when the skin
 *   lacks a layer or submesh the groom names
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgGroomCoat * lrg_groom_grow (LrgGroom           *self,
                               const LrgMeshData  *skin,
                               GError            **error);

G_END_DECLS
