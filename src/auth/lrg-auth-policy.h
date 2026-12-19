/* lrg-auth-policy.h - who may connect: anyone, listed keys, listed addresses
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * A server decides whether to let a connection in with one of three
 * methods, any combination of them (a connection passes if any passes):
 *
 *  - %LRG_AUTH_METHOD_NONE: everyone;
 *  - %LRG_AUTH_METHOD_ADDRESS: clients whose address is in a list of
 *    addresses and networks (`192.168.1.0/24`, `::1`);
 *  - %LRG_AUTH_METHOD_KEY: clients that prove they hold a private key
 *    listed in an LrgAuthAuthorizedKeys, by signing a fresh challenge.
 *
 * The key exchange is transport-agnostic; a game carries it in its own
 * packets:
 *
 *   server: nonce = lrg_auth_new_nonce(), sends it
 *   client: for each key of its LrgAuthKeyring, in order:
 *             signature = lrg_auth_key_sign(key,
 *                 lrg_auth_build_message(CONTEXT, nonce, identity))
 *             sends identity, lrg_auth_key_get_public_line(key), signature
 *   server: lrg_auth_policy_check_key(); on anything but
 *           %LRG_AUTH_RESULT_ACCEPTED says so, and the client tries its
 *           next key (the server caps the attempts)
 *
 * CONTEXT names what is being joined, so a signature for one game or
 * server is worthless for another.
 */

#ifndef LRG_AUTH_POLICY_H
#define LRG_AUTH_POLICY_H

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-auth-key.h"

G_BEGIN_DECLS

/**
 * LrgAuthMethods:
 * @LRG_AUTH_METHOD_NONE: let everyone in
 * @LRG_AUTH_METHOD_KEY: a listed key, proven by a signed challenge
 * @LRG_AUTH_METHOD_ADDRESS: a listed address or network
 *
 * Ways a connection may be let in; a policy allows any of those it has.
 *
 * Since: 0.25
 */
typedef enum /*< flags >*/
{
    LRG_AUTH_METHOD_NONE    = 1 << 0,
    LRG_AUTH_METHOD_KEY     = 1 << 1,
    LRG_AUTH_METHOD_ADDRESS = 1 << 2
} LrgAuthMethods;

LRG_AVAILABLE_IN_ALL
GType lrg_auth_methods_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AUTH_METHODS (lrg_auth_methods_get_type ())

/**
 * LrgAuthResult:
 * @LRG_AUTH_RESULT_ACCEPTED: the key is listed (for this identity) and
 *   the signature is right
 * @LRG_AUTH_RESULT_UNKNOWN_KEY: the key is not listed
 * @LRG_AUTH_RESULT_WRONG_IDENTITY: the key is listed for someone else
 * @LRG_AUTH_RESULT_BAD_SIGNATURE: the signature does not verify
 * @LRG_AUTH_RESULT_MALFORMED: the key or signature cannot be parsed
 * @LRG_AUTH_RESULT_NOT_ALLOWED: the policy does not take keys
 *
 * What lrg_auth_policy_check_key() found.  Tell the client only that it
 * was refused; the detail is for the server's log.
 *
 * Since: 0.25
 */
typedef enum
{
    LRG_AUTH_RESULT_ACCEPTED,
    LRG_AUTH_RESULT_UNKNOWN_KEY,
    LRG_AUTH_RESULT_WRONG_IDENTITY,
    LRG_AUTH_RESULT_BAD_SIGNATURE,
    LRG_AUTH_RESULT_MALFORMED,
    LRG_AUTH_RESULT_NOT_ALLOWED
} LrgAuthResult;

LRG_AVAILABLE_IN_ALL
GType lrg_auth_result_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_AUTH_RESULT (lrg_auth_result_get_type ())

/**
 * lrg_auth_methods_from_string:
 * @text: method names separated by commas or spaces: `none`, `key`,
 *   `address`
 * @out_methods: (out): the methods
 * @error: (nullable): return location for a #GError
 *
 * Returns: %TRUE when every name is known and at least one is given
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_methods_from_string (const gchar     *text,
                                       LrgAuthMethods  *out_methods,
                                       GError         **error);

/**
 * lrg_auth_result_to_string:
 * @result: a result
 *
 * Returns: (transfer none): a short description for a log
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
const gchar *lrg_auth_result_to_string (LrgAuthResult result);

/* ── authorized keys ───────────────────────────────────────────────────── */

#define LRG_TYPE_AUTH_AUTHORIZED_KEYS (lrg_auth_authorized_keys_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAuthAuthorizedKeys, lrg_auth_authorized_keys, LRG, AUTH_AUTHORIZED_KEYS, GObject)

/**
 * lrg_auth_authorized_keys_new:
 *
 * The public keys a server accepts, in the format of OpenSSH's
 * `authorized_keys`: one key per line, `#` comments and blank lines
 * ignored, optionally preceded by options.  The option `name="alice"`
 * ties a key to one identity (compared without regard to ASCII case);
 * a key listed without it may claim any identity.  Other options are
 * ignored.  A key may appear on several lines with different names.
 *
 * Returns: (transfer full): an empty list
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthAuthorizedKeys *lrg_auth_authorized_keys_new (void);

/**
 * lrg_auth_authorized_keys_load_data:
 * @self: the list
 * @data: `authorized_keys` text
 * @error: (nullable): return location for a #GError
 *
 * Replaces the list with @data's keys.  Lines that are not keys are
 * skipped and reported (lrg_auth_authorized_keys_get_skipped()).
 *
 * Returns: %TRUE (it only fails on a %NULL @data)
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_authorized_keys_load_data (LrgAuthAuthorizedKeys  *self,
                                             const gchar            *data,
                                             GError                **error);

/**
 * lrg_auth_authorized_keys_load_file:
 * @self: the list
 * @path: an `authorized_keys` file; remembered for
 *   lrg_auth_authorized_keys_reload_if_changed()
 * @error: (nullable): return location for a #GError
 *
 * Replaces the list with the file's keys.  A missing file is an empty
 * list (and is watched for: create it later and it is read).
 *
 * Returns: %TRUE unless the file exists and cannot be read
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_authorized_keys_load_file (LrgAuthAuthorizedKeys  *self,
                                             const gchar            *path,
                                             GError                **error);

/**
 * lrg_auth_authorized_keys_reload_if_changed:
 * @self: a list loaded from a file
 * @error: (nullable): return location for a #GError
 *
 * Reads the file again when its modification time or size changed, so
 * an operator's edit takes effect without a restart.
 *
 * Returns: %TRUE when it was read again
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_authorized_keys_reload_if_changed (LrgAuthAuthorizedKeys  *self,
                                                     GError                **error);

/**
 * lrg_auth_authorized_keys_get_path:
 * @self: the list
 *
 * Returns: (transfer none) (nullable): the file it was loaded from
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
const gchar *lrg_auth_authorized_keys_get_path (LrgAuthAuthorizedKeys *self);

/**
 * lrg_auth_authorized_keys_add:
 * @self: the list
 * @key: a key (only its public half is kept)
 * @identity: (nullable): the only identity it may claim, or %NULL for any
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
void lrg_auth_authorized_keys_add (LrgAuthAuthorizedKeys *self,
                                   LrgAuthKey            *key,
                                   const gchar           *identity);

/**
 * lrg_auth_authorized_keys_get_n_entries:
 * @self: the list
 *
 * Returns: how many lines (keys with their names) it holds
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
guint lrg_auth_authorized_keys_get_n_entries (LrgAuthAuthorizedKeys *self);

/**
 * lrg_auth_authorized_keys_get_entry:
 * @self: the list
 * @index: an entry
 * @out_identity: (out) (optional) (transfer none) (nullable): the identity
 *   the key is tied to, or %NULL for any
 *
 * Returns: (transfer none) (nullable): the entry's key, %NULL past the end
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthKey *lrg_auth_authorized_keys_get_entry (LrgAuthAuthorizedKeys  *self,
                                                guint                   index,
                                                const gchar           **out_identity);

/**
 * lrg_auth_authorized_keys_check:
 * @self: the list
 * @key: a key a client offers
 * @identity: (nullable): who the client says it is
 *
 * Returns: %LRG_AUTH_RESULT_ACCEPTED when @key is listed without a name
 *   or with @identity's; %LRG_AUTH_RESULT_WRONG_IDENTITY when it is
 *   listed for others only; %LRG_AUTH_RESULT_UNKNOWN_KEY otherwise
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthResult lrg_auth_authorized_keys_check (LrgAuthAuthorizedKeys *self,
                                              LrgAuthKey            *key,
                                              const gchar           *identity);

/**
 * lrg_auth_authorized_keys_to_data:
 * @self: the list
 *
 * Returns: (transfer full): the list as `authorized_keys` text
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gchar *lrg_auth_authorized_keys_to_data (LrgAuthAuthorizedKeys *self);

/**
 * lrg_auth_authorized_keys_get_skipped:
 * @self: the list
 *
 * Returns: (transfer none) (element-type utf8): one line per line the
 *   last load skipped (`line 4: only ssh-ed25519 ...`)
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
GPtrArray *lrg_auth_authorized_keys_get_skipped (LrgAuthAuthorizedKeys *self);

/* ── the policy ────────────────────────────────────────────────────────── */

#define LRG_TYPE_AUTH_POLICY (lrg_auth_policy_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgAuthPolicy, lrg_auth_policy, LRG, AUTH_POLICY, GObject)

/**
 * lrg_auth_policy_new:
 * @methods: the ways in
 *
 * A policy with no addresses and no keys listed yet.  It is not
 * thread-safe: configure it, then use it from one thread (or lock).
 *
 * Returns: (transfer full): the policy
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthPolicy *lrg_auth_policy_new (LrgAuthMethods methods);

/**
 * lrg_auth_policy_get_methods:
 * @self: a policy
 *
 * Returns: its methods
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthMethods lrg_auth_policy_get_methods (LrgAuthPolicy *self);

/**
 * lrg_auth_policy_set_methods:
 * @self: a policy
 * @methods: the ways in
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
void lrg_auth_policy_set_methods (LrgAuthPolicy  *self,
                                  LrgAuthMethods  methods);

/**
 * lrg_auth_policy_add_address:
 * @self: a policy
 * @address: an address (`10.1.2.3`, `::1`) or a network (`10.0.0.0/8`)
 * @error: (nullable): return location for a #GError
 *
 * Returns: %TRUE when @address was understood and added
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_policy_add_address (LrgAuthPolicy  *self,
                                      const gchar    *address,
                                      GError        **error);

/**
 * lrg_auth_policy_clear_addresses:
 * @self: a policy
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
void lrg_auth_policy_clear_addresses (LrgAuthPolicy *self);

/**
 * lrg_auth_policy_get_n_addresses:
 * @self: a policy
 *
 * Returns: how many addresses and networks are listed
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
guint lrg_auth_policy_get_n_addresses (LrgAuthPolicy *self);

/**
 * lrg_auth_policy_set_authorized_keys:
 * @self: a policy
 * @keys: (nullable): the keys it accepts (referenced)
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
void lrg_auth_policy_set_authorized_keys (LrgAuthPolicy         *self,
                                          LrgAuthAuthorizedKeys *keys);

/**
 * lrg_auth_policy_get_authorized_keys:
 * @self: a policy
 *
 * Returns: (transfer none) (nullable): the keys it accepts
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthAuthorizedKeys *lrg_auth_policy_get_authorized_keys (LrgAuthPolicy *self);

/**
 * lrg_auth_policy_allows_address:
 * @self: a policy
 * @address: (nullable): the client's address (`203.0.113.4`, `::1`;
 *   `[::1]`, a port after the address, and IPv4 written as IPv6
 *   `::ffff:1.2.3.4` are understood)
 *
 * Whether the client is in without a key: the policy takes everyone, or
 * takes listed addresses and @address is one.
 *
 * Returns: %TRUE when no key is needed
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_policy_allows_address (LrgAuthPolicy *self,
                                         const gchar   *address);

/**
 * lrg_auth_policy_wants_key:
 * @self: a policy
 * @address: (nullable): the client's address
 *
 * Returns: whether to challenge the client for a key: it is not in by
 *   address and the policy takes keys (otherwise the client is refused)
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_auth_policy_wants_key (LrgAuthPolicy *self,
                                    const gchar   *address);

/**
 * lrg_auth_policy_check_key:
 * @self: a policy
 * @context: what is being joined (as given to lrg_auth_build_message())
 * @nonce: the challenge this connection was sent
 * @identity: (nullable): who the client says it is
 * @public_line: the key it offers (`ssh-ed25519 BASE64 ...`)
 * @signature: (nullable): its signature of the challenge
 * @out_key: (out) (optional) (transfer full) (nullable): the parsed key
 *   (for logging its fingerprint)
 *
 * Checks an offered key: it must parse, be listed for @identity, and
 * have signed lrg_auth_build_message(@context, @nonce, @identity).  An
 * authorized-keys list loaded from a file is read again first if the
 * file changed.
 *
 * Returns: the result
 *
 * Since: 0.25
 */
LRG_AVAILABLE_IN_ALL
LrgAuthResult lrg_auth_policy_check_key (LrgAuthPolicy  *self,
                                         const gchar    *context,
                                         GBytes         *nonce,
                                         const gchar    *identity,
                                         const gchar    *public_line,
                                         GBytes         *signature,
                                         LrgAuthKey    **out_key);

G_END_DECLS

#endif /* LRG_AUTH_POLICY_H */
