/* lrg-sealed-transport.h - encryption around any transport
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"
#include "lrg-rollback-transport.h"

G_BEGIN_DECLS

/**
 * LRG_SEALED_TRANSPORT_OVERHEAD:
 *
 * What the encryption adds to every packet, in bytes.
 *
 * Since: 0.44
 */
#define LRG_SEALED_TRANSPORT_OVERHEAD (28)

#define LRG_TYPE_SEALED_TRANSPORT (lrg_sealed_transport_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgSealedTransport, lrg_sealed_transport, LRG, SEALED_TRANSPORT, GObject)

/**
 * lrg_sealed_transport_new:
 * @carrier: what moves the packets
 * @local_address: this end's own number, as the others address it
 * @key: the secret everybody in the match shares, 16 bytes or more
 * @error: (nullable): return location for an error
 *
 * Gives any transport the secure links of #LrgUdpTransport: the same
 * handshake, keys and protection, over whatever carries it (a platform's
 * peer-to-peer service, a transport of the game's own). #LrgUdpTransport
 * does this itself; there is no use in wrapping it.
 *
 * Every address a packet is sent to is a peer; of others, only those that
 * prove to hold @key become one.
 *
 * Returns: (transfer full) (nullable): a new #LrgSealedTransport, or %NULL
 *   if @key is too short
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgSealedTransport *lrg_sealed_transport_new (LrgRollbackTransport  *carrier,
                                              guint                  local_address,
                                              GBytes                *key,
                                              GError               **error);

/**
 * lrg_sealed_transport_get_carrier:
 * @self: an #LrgSealedTransport
 *
 * Returns: (transfer none): what moves the packets
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgRollbackTransport *lrg_sealed_transport_get_carrier (LrgSealedTransport *self);

/**
 * lrg_sealed_transport_set_peer_key:
 * @self: an #LrgSealedTransport
 * @peer: a peer
 * @key: the secret only the two ends share, 16 bytes or more
 * @error: (nullable): return location for an error
 *
 * Replaces the shared key for one peer, which starts the link anew.
 *
 * Returns: %FALSE if @key is too short
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sealed_transport_set_peer_key (LrgSealedTransport  *self,
                                            guint                peer,
                                            GBytes              *key,
                                            GError             **error);

/**
 * lrg_sealed_transport_remove_peer:
 * @self: an #LrgSealedTransport
 * @peer: a peer
 *
 * Wipes the keys of the link to a peer.
 *
 * Returns: %TRUE if there was one
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sealed_transport_remove_peer (LrgSealedTransport *self,
                                           guint               peer);

/**
 * lrg_sealed_transport_is_peer_ready:
 * @self: an #LrgSealedTransport
 * @peer: a peer
 *
 * Returns: whether the peer has proved that it holds the key
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_sealed_transport_is_peer_ready (LrgSealedTransport *self,
                                             guint               peer);

/**
 * lrg_sealed_transport_get_n_rejected:
 * @self: an #LrgSealedTransport
 *
 * Returns: the packets dropped so far because they were forged, altered,
 *   replayed or not encrypted
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_sealed_transport_get_n_rejected (LrgSealedTransport *self);

G_END_DECLS
