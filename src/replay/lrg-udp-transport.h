/* lrg-udp-transport.h - UDP datagram transport for rollback sessions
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

#include <glib-object.h>
#include "../lrg-version.h"
#include "lrg-rollback-transport.h"

G_BEGIN_DECLS

/**
 * LRG_UDP_TRANSPORT_MAX_DATAGRAM:
 *
 * Largest datagram the transport sends or receives, in bytes (below the
 * common 1280-byte IPv6 minimum MTU after headers).
 *
 * Since: 0.4
 */
#define LRG_UDP_TRANSPORT_MAX_DATAGRAM (1200)

/**
 * LRG_UDP_TRANSPORT_KEY_SIZE:
 *
 * The size of the keys lrg_udp_transport_generate_key() makes, in bytes.
 *
 * Since: 0.40
 */
#define LRG_UDP_TRANSPORT_KEY_SIZE (32)

/**
 * LRG_UDP_TRANSPORT_OVERHEAD:
 *
 * What authentication adds to every datagram, in bytes. With a key set the
 * largest packet is %LRG_UDP_TRANSPORT_MAX_DATAGRAM less this.
 *
 * Since: 0.40
 */
#define LRG_UDP_TRANSPORT_OVERHEAD (28)

#define LRG_TYPE_UDP_TRANSPORT (lrg_udp_transport_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgUdpTransport, lrg_udp_transport, LRG, UDP_TRANSPORT, GObject)

/**
 * lrg_udp_transport_new:
 * @bind_address: (nullable): local address to bind, %NULL for any IPv4
 * @port: local port, 0 for an ephemeral one
 * @error: (nullable): return location for an error
 *
 * Opens a non-blocking UDP socket. Datagrams from addresses that are not
 * registered peers are dropped. Without a key nothing is authenticated: a
 * source address is easily forged, so call lrg_udp_transport_set_key()
 * before adding peers on any network you do not trust.
 *
 * Returns: (transfer full) (nullable): a new #LrgUdpTransport, or %NULL
 *
 * Since: 0.4
 */
LRG_AVAILABLE_IN_ALL
LrgUdpTransport *lrg_udp_transport_new (const gchar  *bind_address,
                                        guint16       port,
                                        GError      **error);

/**
 * lrg_udp_transport_get_port:
 * @self: an #LrgUdpTransport
 *
 * Returns: the bound local port
 */
LRG_AVAILABLE_IN_ALL
guint16 lrg_udp_transport_get_port (LrgUdpTransport *self);

/**
 * lrg_udp_transport_generate_key:
 *
 * Makes a random key for one match. Give it to the players over a channel
 * that is already private and authenticated (the lobby's TLS connection).
 *
 * Returns: (transfer full) (nullable): %LRG_UDP_TRANSPORT_KEY_SIZE random
 *   bytes, or %NULL if the system has no randomness to give
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
GBytes *lrg_udp_transport_generate_key (void);

/**
 * lrg_udp_transport_set_key:
 * @self: an #LrgUdpTransport without peers
 * @local_address: this end's own number: the index the other ends pass to
 *   lrg_udp_transport_add_peer() for it
 * @key: (nullable): the secret everybody in the match shares, 16 bytes or
 *   more, or %NULL for none
 * @error: (nullable): return location for an error
 *
 * Encrypts and authenticates everything exchanged with peers added from
 * now on (ChaCha20-Poly1305). The two ends of each link prove to one
 * another that they hold the key and are there now, and derive a key of
 * their own per link and direction; altered, forged, replayed and plain
 * datagrams are dropped. Packets sent before that short handshake is
 * through are lost like any other datagram.
 *
 * Whoever has the shared key can pose as any player who shares it. Use
 * lrg_udp_transport_set_peer_key() to tell the players apart.
 *
 * Returns: %FALSE if @key is too short or there are peers already
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_udp_transport_set_key (LrgUdpTransport  *self,
                                    guint             local_address,
                                    GBytes           *key,
                                    GError          **error);

/**
 * lrg_udp_transport_set_peer_key:
 * @self: an #LrgUdpTransport with a key
 * @peer: a peer added before
 * @key: the secret only the two ends share, 16 bytes or more
 * @error: (nullable): return location for an error
 *
 * Replaces the shared key for one peer, which starts the link anew. With a
 * key for every pair no player can pose as another.
 *
 * Returns: %FALSE if @key is too short, @peer is unknown, or
 *   lrg_udp_transport_set_key() was not called
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_udp_transport_set_peer_key (LrgUdpTransport  *self,
                                         guint             peer,
                                         GBytes           *key,
                                         GError          **error);

/**
 * lrg_udp_transport_is_peer_ready:
 * @self: an #LrgUdpTransport
 * @peer: a peer
 *
 * Returns: whether packets to @peer go out: it is known and, with a key,
 *   has proved that it holds it
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_udp_transport_is_peer_ready (LrgUdpTransport *self,
                                          guint            peer);

/**
 * lrg_udp_transport_get_n_rejected:
 * @self: an #LrgUdpTransport
 *
 * Returns: the datagrams dropped so far because they came from an unknown
 *   address or were forged, altered, replayed or not encrypted
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
guint64 lrg_udp_transport_get_n_rejected (LrgUdpTransport *self);

/**
 * lrg_udp_transport_add_peer:
 * @self: an #LrgUdpTransport
 * @peer: the peer's player index
 * @host: the peer's numeric IP address
 * @port: the peer's port
 * @error: (nullable): return location for an error
 *
 * Registers where player @peer is reached. Adding a peer again replaces
 * its address and, with a key, starts the link anew.
 *
 * Returns: %TRUE on success
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_udp_transport_add_peer (LrgUdpTransport  *self,
                                     guint             peer,
                                     const gchar      *host,
                                     guint16           port,
                                     GError          **error);

/**
 * lrg_udp_transport_remove_peer:
 * @self: an #LrgUdpTransport
 * @peer: a peer
 *
 * Forgets a peer; what it still sends is dropped.
 *
 * Returns: %TRUE if it was known
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_udp_transport_remove_peer (LrgUdpTransport *self,
                                        guint            peer);

G_END_DECLS
