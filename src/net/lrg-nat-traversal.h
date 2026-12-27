/* lrg-nat-traversal.h - players behind routers find one another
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

#include "../replay/lrg-udp-transport.h"
#include "../replay/lrg-rollback-session.h"
#include "lrg-relay-ticket.h"

G_BEGIN_DECLS

/**
 * LrgPeerPath:
 * @LRG_PEER_PATH_NONE: no way is known
 * @LRG_PEER_PATH_RELAY: through the relay
 * @LRG_PEER_PATH_DIRECT: straight from machine to machine
 *
 * How a peer is reached.
 *
 * Since: 0.44
 */
typedef enum
{
	LRG_PEER_PATH_NONE,
	LRG_PEER_PATH_RELAY,
	LRG_PEER_PATH_DIRECT
} LrgPeerPath;

LRG_AVAILABLE_IN_ALL
GType lrg_peer_path_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_PEER_PATH (lrg_peer_path_get_type ())

#define LRG_TYPE_NAT_TRAVERSAL (lrg_nat_traversal_get_type ())

/**
 * LrgNatTraversal:
 *
 * Connects the players of a match whose machines are behind routers. It
 * meets the others at an #LrgRelayServer, so that a match can begin at
 * once, through the relay; meanwhile it opens direct ways through the
 * routers, measures them and has the #LrgUdpTransport use the best. When a
 * way breaks it goes back to the relay and tries again.
 *
 * The relay cannot read the match: the transport's key is not given to it.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgNatTraversal, lrg_nat_traversal, LRG, NAT_TRAVERSAL, GObject)

/**
 * lrg_nat_traversal_new:
 * @transport: the transport of the match, with its key set
 * @relay_host: the numeric address of the relay
 * @relay_port: its port
 * @ticket: the lobby's ticket for this player
 * @error: (nullable): return location for an error
 *
 * The number in @ticket has to be the one given to
 * lrg_udp_transport_set_key(). The other players of the room are added to
 * the transport as they appear; none needs to be added by hand.
 *
 * Returns: (transfer full) (nullable): a new #LrgNatTraversal, or %NULL
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgNatTraversal *lrg_nat_traversal_new (LrgUdpTransport       *transport,
                                        const gchar           *relay_host,
                                        guint16                relay_port,
                                        const LrgRelayTicket  *ticket,
                                        GError               **error);

/**
 * lrg_nat_traversal_set_time_func:
 * @self: an #LrgNatTraversal
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): a clock, or
 *   %NULL for the system's
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * For tests, as lrg_rollback_session_set_time_func(). Set it before the
 * first update.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_nat_traversal_set_time_func (LrgNatTraversal     *self,
                                      LrgRollbackTimeFunc  func,
                                      gpointer             user_data,
                                      GDestroyNotify       destroy);

/**
 * lrg_nat_traversal_set_direct:
 * @self: an #LrgNatTraversal
 * @direct: %FALSE to go through the relay always
 *
 * Without direct ways no other player learns this one's address: the relay
 * does not tell it. That costs time on the way and traffic of the relay.
 * %TRUE at first. Set it before the first update.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_nat_traversal_set_direct (LrgNatTraversal *self,
                                   gboolean         direct);

/**
 * lrg_nat_traversal_get_direct:
 * @self: an #LrgNatTraversal
 *
 * Returns: whether direct ways are tried
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_nat_traversal_get_direct (LrgNatTraversal *self);

/**
 * lrg_nat_traversal_add_local_address:
 * @self: an #LrgNatTraversal
 * @host: a numeric address of this machine
 * @port: its port, 0 for the transport's
 * @error: (nullable): return location for an error
 *
 * Another address the other players may try, such as that of a second
 * network or a port opened in the router by hand. The one this machine uses
 * towards the relay is found by itself.
 *
 * Returns: %FALSE if @host is no numeric address
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_nat_traversal_add_local_address (LrgNatTraversal  *self,
                                              const gchar      *host,
                                              guint16           port,
                                              GError          **error);

/**
 * lrg_nat_traversal_set_ticket:
 * @self: an #LrgNatTraversal
 * @ticket: a new ticket for the same room and number
 * @error: (nullable): return location for an error
 *
 * Goes on with a new ticket before the time of the old one is over.
 *
 * Returns: %FALSE if @ticket is for another number
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_nat_traversal_set_ticket (LrgNatTraversal       *self,
                                       const LrgRelayTicket  *ticket,
                                       GError               **error);

/**
 * lrg_nat_traversal_update:
 * @self: an #LrgNatTraversal
 *
 * Reads what has arrived, asks, measures and chooses. Call it every frame,
 * before lrg_rollback_session_poll(), and while the match has not begun
 * too. Never blocks.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_nat_traversal_update (LrgNatTraversal *self);

/**
 * lrg_nat_traversal_is_connected:
 * @self: an #LrgNatTraversal
 *
 * Returns: whether the relay has let this player in
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_nat_traversal_is_connected (LrgNatTraversal *self);

/**
 * lrg_nat_traversal_check:
 * @self: an #LrgNatTraversal
 * @error: (nullable): return location for an error
 *
 * Why the relay cannot be used, if it cannot. It is still asked, unless the
 * ticket is refused or over; and direct ways that are open stay so.
 *
 * Returns: %FALSE with an #LrgRelayError if something is wrong
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_nat_traversal_check (LrgNatTraversal  *self,
                                  GError          **error);

/**
 * lrg_nat_traversal_get_ticket_time:
 * @self: an #LrgNatTraversal
 *
 * Returns: the seconds left of the ticket by the relay's clock, or -1
 *   before the relay has told
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gint64 lrg_nat_traversal_get_ticket_time (LrgNatTraversal *self);

/**
 * lrg_nat_traversal_get_public_address:
 * @self: an #LrgNatTraversal
 *
 * Returns: (transfer full) (nullable): this machine's address and port as
 *   the relay sees them, or %NULL
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gchar *lrg_nat_traversal_get_public_address (LrgNatTraversal *self);

/**
 * lrg_nat_traversal_get_peer_path:
 * @self: an #LrgNatTraversal
 * @peer: the number of another player
 *
 * Returns: how it is reached now
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgPeerPath lrg_nat_traversal_get_peer_path (LrgNatTraversal *self,
                                             guint            peer);

/**
 * lrg_nat_traversal_get_peer_address:
 * @self: an #LrgNatTraversal
 * @peer: the number of another player
 *
 * Returns: (transfer full) (nullable): its address and port on a direct
 *   way, or %NULL
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gchar *lrg_nat_traversal_get_peer_address (LrgNatTraversal *self,
                                           guint            peer);

/**
 * lrg_nat_traversal_get_peer_ping:
 * @self: an #LrgNatTraversal
 * @peer: the number of another player
 *
 * Returns: the time to @peer and back on the way in use, in seconds, or -1
 *   if it is not measured yet
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_nat_traversal_get_peer_ping (LrgNatTraversal *self,
                                         guint            peer);

G_END_DECLS
