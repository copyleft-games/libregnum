/* lrg-auth-keyring.h - a player's private keys, offered in order
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * A client may hold several keys (one per server, a work key and a home
 * key, a copied ~/.ssh/id_ed25519) and offers them one after another
 * until a server accepts one, as an SSH client does.  LrgAuthKeyring is
 * that ordered list, usually read from one directory: every private key
 * file in it (a file whose `.pub` partner may sit beside it), sorted by
 * file name.  Files that are not keys, encrypted keys and keys of other
 * types are skipped and reported, never fatal: one bad file must not cost
 * a player the keys that work.
 */

#ifndef LRG_AUTH_KEYRING_H
#define LRG_AUTH_KEYRING_H

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-auth-key.h"

G_BEGIN_DECLS

#define LRG_TYPE_AUTH_KEYRING (lrg_auth_keyring_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAuthKeyring, lrg_auth_keyring, LRG, AUTH_KEYRING, GObject)

/**
 * lrg_auth_keyring_new:
 *
 * Returns: (transfer full): an empty keyring
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthKeyring *lrg_auth_keyring_new (void);

/**
 * lrg_auth_keyring_load_directory:
 * @self: a keyring
 * @directory: a directory of key files
 * @error: (nullable): return location for a #GError
 *
 * Adds every usable private key in @directory, in file-name order.
 * Skipped: `.pub` files, hidden files, anything not a regular file, and
 * files that are not unencrypted Ed25519 private keys (each named in
 * lrg_auth_keyring_get_skipped()).  A missing directory adds nothing and
 * is not an error.
 *
 * Returns: %TRUE unless the directory exists and cannot be read
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_keyring_load_directory (LrgAuthKeyring  *self,
                                          const gchar     *directory,
                                          GError         **error);

/**
 * lrg_auth_keyring_add:
 * @self: a keyring
 * @key: a key with its private half; offered after those already there
 *
 * Adds a key unless the keyring holds the same public key already.
 *
 * Returns: whether it was added
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_keyring_add (LrgAuthKeyring *self,
                               LrgAuthKey     *key);

/**
 * lrg_auth_keyring_get_n_keys:
 * @self: a keyring
 *
 * Returns: how many keys it holds
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
guint lrg_auth_keyring_get_n_keys (LrgAuthKeyring *self);

/**
 * lrg_auth_keyring_get_key:
 * @self: a keyring
 * @index: 0 for the first key offered
 *
 * Returns: (transfer none) (nullable): the key, or %NULL past the end
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthKey *lrg_auth_keyring_get_key (LrgAuthKeyring *self,
                                      guint           index);

/**
 * lrg_auth_keyring_get_key_name:
 * @self: a keyring
 * @index: a key's index
 *
 * Returns: (transfer none) (nullable): the file name the key came from,
 *   or %NULL for one added with lrg_auth_keyring_add()
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
const gchar *lrg_auth_keyring_get_key_name (LrgAuthKeyring *self,
                                            guint           index);

/**
 * lrg_auth_keyring_get_skipped:
 * @self: a keyring
 *
 * Returns: (transfer none) (element-type utf8): one line per file the
 *   last load skipped, saying why (`id_rsa: only ssh-ed25519 ...`)
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
GPtrArray *lrg_auth_keyring_get_skipped (LrgAuthKeyring *self);

/**
 * lrg_auth_keyring_generate:
 * @directory: where to keep it (created, mode 0700, when missing)
 * @name: the file name (`id_ed25519`); the public key goes to `NAME.pub`
 * @comment: (nullable): the key's label
 * @error: (nullable): return location for a #GError
 *
 * Makes a new key and saves it in @directory with lrg_auth_key_save()
 * (never overwriting).  @name must be a plain file name.
 *
 * Returns: (transfer full) (nullable): the new key
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthKey *lrg_auth_keyring_generate (const gchar  *directory,
                                       const gchar  *name,
                                       const gchar  *comment,
                                       GError      **error);

G_END_DECLS

#endif /* LRG_AUTH_KEYRING_H */
