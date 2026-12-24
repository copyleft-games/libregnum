/* lrg-asset-cache.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgAssetCache - what the engine made from recipes, kept on disk: meshes,
 * textures, skies, grooms, trees and landscapes that took seconds to make
 * are read in milliseconds at the next start.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>

#include "../lrg-types.h"
#include "../lrg-version.h"

G_BEGIN_DECLS

/* ==========================================================================
 * Keys
 * ========================================================================== */

/**
 * LrgAssetKey:
 *
 * The name of a made thing: a digest of everything that decides what it
 * looks like - the generator and its version, the contents of the files it is
 * made from, and parameters.
 *
 * Since: 0.34
 */
typedef struct _LrgAssetKey LrgAssetKey;

#define LRG_TYPE_ASSET_KEY (lrg_asset_key_get_type ())

LRG_AVAILABLE_IN_ALL
GType lrg_asset_key_get_type (void) G_GNUC_CONST;

/**
 * lrg_asset_key_new:
 * @generator: what makes the thing, in lower case letters, digits and dashes;
 *   also the name of the folder it is kept in
 * @version: a number that changes whenever the generator makes something else
 *   from the same input
 *
 * Starts a key.  Fill it with everything the result depends on.
 *
 * Returns: (transfer full): a new #LrgAssetKey
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetKey * lrg_asset_key_new (const gchar *generator,
                                 guint        version);

/**
 * lrg_asset_key_copy:
 * @self: an #LrgAssetKey
 *
 * Returns: (transfer full): a copy, to which other things can be added
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetKey * lrg_asset_key_copy (const LrgAssetKey *self);

/**
 * lrg_asset_key_free:
 * @self: (transfer full): an #LrgAssetKey
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_asset_key_free (LrgAssetKey *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LrgAssetKey, lrg_asset_key_free)

/**
 * lrg_asset_key_add_file:
 * @self: an #LrgAssetKey
 * @path: a file
 *
 * Adds the contents of a file and, when it is a text (YAML), of every file it
 * names, and so on: a mesh recipe brings its shape and its texture.  Names
 * are relative to the file they stand in.  What a file says it is made from is
 * thus known before anything is made.
 *
 * Returns: %FALSE when @path cannot be read; the key is then of no use
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_asset_key_add_file (LrgAssetKey *self,
                                 const gchar *path);

/**
 * lrg_asset_key_add_string:
 * @self: an #LrgAssetKey
 * @value: (nullable): a text
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_asset_key_add_string (LrgAssetKey *self,
                               const gchar *value);

/**
 * lrg_asset_key_add_number:
 * @self: an #LrgAssetKey
 * @value: a number
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_asset_key_add_number (LrgAssetKey *self,
                               gdouble      value);

/**
 * lrg_asset_key_add_data:
 * @self: an #LrgAssetKey
 * @data: (array length=length) (element-type guint8): bytes
 * @length: how many
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_asset_key_add_data (LrgAssetKey   *self,
                             gconstpointer  data,
                             gsize          length);

/**
 * lrg_asset_key_get_generator:
 * @self: an #LrgAssetKey
 *
 * Returns: (transfer none): the generator's name
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_asset_key_get_generator (const LrgAssetKey *self);

/**
 * lrg_asset_key_to_string:
 * @self: an #LrgAssetKey
 *
 * Returns: (transfer full): the digest, 64 hexadecimal digits
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_asset_key_to_string (const LrgAssetKey *self);

/* ==========================================================================
 * The cache
 * ========================================================================== */

#define LRG_TYPE_ASSET_CACHE (lrg_asset_cache_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAssetCache, lrg_asset_cache, LRG, ASSET_CACHE, GObject)

/**
 * lrg_asset_cache_get_default:
 *
 * The cache the engine's generators use: `libregnum/assets` in the user's
 * cache directory, at most 2 GiB.  The environment variable
 * `LRG_ASSET_CACHE` names another directory, or `off`.
 *
 * Returns: (transfer none): the cache of the process
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetCache * lrg_asset_cache_get_default (void);

/**
 * lrg_asset_cache_new:
 * @directory: where to keep things; made when something is stored
 *
 * Returns: (transfer full): a new #LrgAssetCache
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
LrgAssetCache * lrg_asset_cache_new (const gchar *directory);

/**
 * lrg_asset_cache_get_directory:
 * @self: an #LrgAssetCache
 *
 * Returns: (transfer none): where things are kept
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
const gchar * lrg_asset_cache_get_directory (LrgAssetCache *self);

/**
 * lrg_asset_cache_get_enabled:
 * @self: an #LrgAssetCache
 *
 * Returns: whether the disk is used
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_asset_cache_get_enabled (LrgAssetCache *self);

/**
 * lrg_asset_cache_set_enabled:
 * @self: an #LrgAssetCache
 * @enabled: whether to use the disk
 *
 * Without the disk everything is made anew at every start.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_asset_cache_set_enabled (LrgAssetCache *self,
                                  gboolean       enabled);

/**
 * lrg_asset_cache_load:
 * @self: an #LrgAssetCache
 * @key: what is wanted
 *
 * Reads something made before.  Files that are cut off, changed or belong to
 * another key are removed and count as not there.  A reader must still not
 * trust the bytes: whoever may write to the user's files can write here.  Any
 * thread may call this.
 *
 * Returns: (transfer full) (nullable): the bytes stored under @key, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_asset_cache_load (LrgAssetCache     *self,
                               const LrgAssetKey *key);

/**
 * lrg_asset_cache_store:
 * @self: an #LrgAssetCache
 * @key: what it is
 * @bytes: the thing
 *
 * Keeps something.  Another process sees all of it or nothing.  When the
 * disk is full or cannot be written to, nothing is kept and nothing else
 * happens.  Any thread may call this.
 *
 * Returns: whether it is on the disk now
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_asset_cache_store (LrgAssetCache     *self,
                                const LrgAssetKey *key,
                                GBytes            *bytes);

/**
 * lrg_asset_cache_find_folder:
 * @self: an #LrgAssetCache
 * @key: what is wanted
 *
 * For things that are several files, such as the maps of a material.
 * Folders with a damaged file are removed and count as not there.
 *
 * Returns: (transfer full) (nullable): the folder stored under @key, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_asset_cache_find_folder (LrgAssetCache     *self,
                                     const LrgAssetKey *key);

/**
 * lrg_asset_cache_begin_folder:
 * @self: an #LrgAssetCache
 * @key: what will be in it
 * @error: (nullable): return location for a #GError
 *
 * Makes an empty folder to write files into; no other process sees it before
 * lrg_asset_cache_finish_folder().  With the cache switched off, or without
 * room for it, the folder is a temporary one that goes with the process.
 *
 * Returns: (transfer full) (nullable): the folder, or %NULL
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_asset_cache_begin_folder (LrgAssetCache      *self,
                                      const LrgAssetKey  *key,
                                      GError            **error);

/**
 * lrg_asset_cache_finish_folder:
 * @self: an #LrgAssetCache
 * @key: what is in it
 * @folder: a folder from lrg_asset_cache_begin_folder(), with its files (but
 *   no folders) complete
 *
 * Keeps the folder.
 *
 * Returns: (transfer full): where the files are now
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
gchar * lrg_asset_cache_finish_folder (LrgAssetCache     *self,
                                       const LrgAssetKey *key,
                                       const gchar       *folder);

/**
 * lrg_asset_cache_hold:
 * @self: an #LrgAssetCache
 *
 * From now on what is loaded or stored also stays in memory, at most 1 GiB,
 * until lrg_asset_cache_release() was called as often.  Loading a level does
 * this: what threads made ahead is found there, with and without a disk.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_asset_cache_hold (LrgAssetCache *self);

/**
 * lrg_asset_cache_release:
 * @self: an #LrgAssetCache
 *
 * Ends what lrg_asset_cache_hold() began.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_asset_cache_release (LrgAssetCache *self);

/**
 * lrg_asset_cache_get_size:
 * @self: an #LrgAssetCache
 *
 * Returns: the bytes on the disk
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_asset_cache_get_size (LrgAssetCache *self);

/**
 * lrg_asset_cache_trim:
 * @self: an #LrgAssetCache
 * @max_size: how many bytes may stay
 *
 * Removes what was not used for the longest time until the rest fits, and what
 * processes that died left behind.  Storing does this by itself when the cache
 * gets larger than #LrgAssetCache:max-size.
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
void lrg_asset_cache_trim (LrgAssetCache *self,
                           guint64        max_size);

/**
 * lrg_asset_cache_get_hits:
 * @self: an #LrgAssetCache
 *
 * Returns: how often something was found
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_asset_cache_get_hits (LrgAssetCache *self);

/**
 * lrg_asset_cache_get_misses:
 * @self: an #LrgAssetCache
 *
 * Returns: how often something was not there
 *
 * Since: 0.34
 */
LRG_AVAILABLE_IN_ALL
guint lrg_asset_cache_get_misses (LrgAssetCache *self);

G_END_DECLS
