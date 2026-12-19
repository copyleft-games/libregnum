/* lrg-auth-key.h - Ed25519 keys in OpenSSH formats, for player authentication
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * A game server that wants to know who is connecting, without passwords,
 * can do what SSH does: each player holds a private key, the server keeps
 * a list of public keys it accepts, and on connecting the player signs a
 * fresh random challenge.  LrgAuthKey is one such key: Ed25519 (OpenSSL),
 * read and written in the formats OpenSSH uses, so players can reuse an
 * unencrypted ~/.ssh/id_ed25519 and server operators can paste public
 * keys exactly as `ssh-keygen` prints them.
 *
 * Only Ed25519 is supported, and only unencrypted private keys (a game
 * client cannot stop to ask for a passphrase in the middle of joining).
 */

#ifndef LRG_AUTH_KEY_H
#define LRG_AUTH_KEY_H

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

/**
 * LRG_AUTH_ERROR:
 *
 * Error domain for player authentication (keys, key lists, policies).
 *
 * Since: 0.25
 */
#define LRG_AUTH_ERROR (lrg_auth_error_quark ())

/**
 * LrgAuthError:
 * @LRG_AUTH_ERROR_PARSE: a key or a key list is malformed
 * @LRG_AUTH_ERROR_UNSUPPORTED: a key type other than Ed25519, or an
 *   encrypted private key
 * @LRG_AUTH_ERROR_NO_PRIVATE_KEY: signing needs the private half
 * @LRG_AUTH_ERROR_EXISTS: a key file is already there (never overwritten)
 * @LRG_AUTH_ERROR_IO: reading or writing a file failed
 * @LRG_AUTH_ERROR_CRYPTO: the cryptographic library failed
 *
 * Errors in the %LRG_AUTH_ERROR domain.
 *
 * Since: 0.25
 */
typedef enum
{
    LRG_AUTH_ERROR_PARSE,
    LRG_AUTH_ERROR_UNSUPPORTED,
    LRG_AUTH_ERROR_NO_PRIVATE_KEY,
    LRG_AUTH_ERROR_EXISTS,
    LRG_AUTH_ERROR_IO,
    LRG_AUTH_ERROR_CRYPTO
} LrgAuthError;

LRG_AVAILABLE_IN_ALL
GQuark lrg_auth_error_quark (void);

LRG_AVAILABLE_IN_ALL
GType lrg_auth_error_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AUTH_ERROR (lrg_auth_error_get_type ())

/**
 * LRG_AUTH_NONCE_SIZE:
 *
 * Bytes in a challenge from lrg_auth_new_nonce().
 *
 * Since: 0.25
 */
#define LRG_AUTH_NONCE_SIZE (32)

/**
 * LRG_AUTH_SIGNATURE_SIZE:
 *
 * Bytes in an Ed25519 signature.
 *
 * Since: 0.25
 */
#define LRG_AUTH_SIGNATURE_SIZE (64)

#define LRG_TYPE_AUTH_KEY (lrg_auth_key_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAuthKey, lrg_auth_key, LRG, AUTH_KEY, GObject)

/**
 * lrg_auth_key_generate:
 * @comment: (nullable): a label kept with the key (`alice@laptop`)
 * @error: (nullable): return location for a #GError
 *
 * Makes a new Ed25519 key pair from the system's random source.
 *
 * Returns: (transfer full) (nullable): the key, with its private half
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthKey *lrg_auth_key_generate (const gchar  *comment,
                                   GError      **error);

/**
 * lrg_auth_key_new_from_public_line:
 * @line: a public key as OpenSSH writes it: `ssh-ed25519 BASE64 [comment]`
 * @error: (nullable): return location for a #GError
 *
 * Parses a public key (a line of a `.pub` file or of `authorized_keys`
 * without options).
 *
 * Returns: (transfer full) (nullable): the key, public half only
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthKey *lrg_auth_key_new_from_public_line (const gchar  *line,
                                               GError      **error);

/**
 * lrg_auth_key_new_from_private_data:
 * @data: the contents of an OpenSSH private key file
 *   (`-----BEGIN OPENSSH PRIVATE KEY-----`)
 * @error: (nullable): return location for a #GError
 *
 * Parses an unencrypted Ed25519 private key.  An encrypted one fails with
 * %LRG_AUTH_ERROR_UNSUPPORTED (decrypt it with `ssh-keygen -p` first).
 *
 * Returns: (transfer full) (nullable): the key, with its private half
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthKey *lrg_auth_key_new_from_private_data (const gchar  *data,
                                                GError      **error);

/**
 * lrg_auth_key_new_from_private_file:
 * @path: an OpenSSH private key file
 * @error: (nullable): return location for a #GError
 *
 * Reads lrg_auth_key_new_from_private_data() from a file.  Files over
 * 64 KiB are refused unread.
 *
 * Returns: (transfer full) (nullable): the key, with its private half
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthKey *lrg_auth_key_new_from_private_file (const gchar  *path,
                                                GError      **error);

/**
 * lrg_auth_key_save:
 * @self: a key with its private half
 * @path: where the private key goes; the public key goes to @path `.pub`
 * @error: (nullable): return location for a #GError
 *
 * Writes the key in OpenSSH's formats: the private key unencrypted with
 * mode 0600, the public key with mode 0644.  Existing files are never
 * overwritten (%LRG_AUTH_ERROR_EXISTS).
 *
 * Returns: %TRUE when both files were written
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_key_save (LrgAuthKey   *self,
                            const gchar  *path,
                            GError      **error);

/**
 * lrg_auth_key_to_private_data:
 * @self: a key with its private half
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the private key file's contents
 *   (OpenSSH format, unencrypted); wipe it when done
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gchar *lrg_auth_key_to_private_data (LrgAuthKey  *self,
                                     GError     **error);

/**
 * lrg_auth_key_get_public_line:
 * @self: a key
 *
 * Returns: (transfer full): `ssh-ed25519 BASE64 comment` (no comment part
 *   without one)
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gchar *lrg_auth_key_get_public_line (LrgAuthKey *self);

/**
 * lrg_auth_key_get_public_bytes:
 * @self: a key
 *
 * Returns: (transfer full): the 32 bytes of the public key
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
GBytes *lrg_auth_key_get_public_bytes (LrgAuthKey *self);

/**
 * lrg_auth_key_get_fingerprint:
 * @self: a key
 *
 * Returns: (transfer full): the key's fingerprint as OpenSSH shows it:
 *   `SHA256:` and the unpadded base64 SHA-256 of the public key blob
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gchar *lrg_auth_key_get_fingerprint (LrgAuthKey *self);

/**
 * lrg_auth_key_get_comment:
 * @self: a key
 *
 * Returns: (transfer none) (nullable): the key's comment
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
const gchar *lrg_auth_key_get_comment (LrgAuthKey *self);

/**
 * lrg_auth_key_set_comment:
 * @self: a key
 * @comment: (nullable): the new comment (one line)
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
void lrg_auth_key_set_comment (LrgAuthKey  *self,
                               const gchar *comment);

/**
 * lrg_auth_key_has_private:
 * @self: a key
 *
 * Returns: whether the key can sign
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_key_has_private (LrgAuthKey *self);

/**
 * lrg_auth_key_equal:
 * @self: a key
 * @other: another key
 *
 * Returns: whether both have the same public key (comments ignored)
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_key_equal (LrgAuthKey *self,
                             LrgAuthKey *other);

/**
 * lrg_auth_key_sign:
 * @self: a key with its private half
 * @message: what to sign
 * @error: (nullable): return location for a #GError
 *
 * Returns: (transfer full) (nullable): the 64-byte Ed25519 signature
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
GBytes *lrg_auth_key_sign (LrgAuthKey  *self,
                           GBytes      *message,
                           GError     **error);

/**
 * lrg_auth_key_verify:
 * @self: a key
 * @message: what was signed
 * @signature: (nullable): the signature
 *
 * Returns: whether @signature is @self's signature of @message
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_key_verify (LrgAuthKey *self,
                              GBytes     *message,
                              GBytes     *signature);

/**
 * lrg_auth_new_nonce:
 *
 * A fresh challenge: %LRG_AUTH_NONCE_SIZE bytes from the system's random
 * source.  A server sends one per connection; the client signs it with
 * lrg_auth_build_message(), so an old signature cannot be replayed.
 *
 * Returns: (transfer full): the nonce
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
GBytes *lrg_auth_new_nonce (void);

/**
 * lrg_auth_build_message:
 * @context: what is being joined (a game's name, a server's): ties the
 *   signature to it, so it is useless anywhere else
 * @nonce: the server's challenge
 * @identity: (nullable): who the client says it is (a player name)
 *
 * The bytes a client signs and a server verifies: a fixed prefix, then
 * each field length-prefixed (big-endian 32-bit), so no two different
 * field sets give the same message.
 *
 * Returns: (transfer full): the message
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
GBytes *lrg_auth_build_message (const gchar *context,
                                GBytes      *nonce,
                                const gchar *identity);

G_END_DECLS

#endif /* LRG_AUTH_KEY_H */
