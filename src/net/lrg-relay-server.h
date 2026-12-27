/* lrg-relay-server.h - where players meet, and what carries them if need be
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

#include "lrg-datagram-socket.h"
#include "lrg-relay-ticket.h"

G_BEGIN_DECLS

#define LRG_TYPE_RELAY_SERVER (lrg_relay_server_get_type ())

/**
 * LrgRelayServer:
 *
 * What the program `lrgrelay` runs: it tells the players of a match one
 * another's addresses, carries their datagrams where no direct way opens,
 * and copies a match's stream to its viewers. It never has a match's key:
 * what it carries is sealed. Whoever comes needs a ticket of the lobby
 * (#LrgRelayTicket).
 *
 * It has no thread and no clock of its own: call lrg_relay_server_step()
 * when something has arrived, and every ten milliseconds or so.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgRelayServer, lrg_relay_server, LRG, RELAY_SERVER, GObject)

/**
 * lrg_relay_server_new:
 * @socket: the public socket
 * @secret: what the lobby makes tickets with, 16 bytes or more
 * @error: (nullable): return location for an error
 *
 * Returns: (transfer full) (nullable): a new #LrgRelayServer, or %NULL if
 *   @secret is too short
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgRelayServer *lrg_relay_server_new (LrgDatagramSocket  *socket,
                                      GBytes             *secret,
                                      GError            **error);

/**
 * lrg_relay_server_add_secret:
 * @self: an #LrgRelayServer
 * @secret: another secret, 16 bytes or more
 * @error: (nullable): return location for an error
 *
 * Takes tickets of this secret too: of a second lobby, or while an old
 * secret is replaced.
 *
 * Returns: %FALSE if @secret is too short
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_relay_server_add_secret (LrgRelayServer  *self,
                                      GBytes          *secret,
                                      GError         **error);

/**
 * lrg_relay_server_step:
 * @self: an #LrgRelayServer
 * @now: a clock that never goes back, in milliseconds
 * @unix_time: the time of day, in seconds since 1970 (UTC), for tickets
 *
 * Reads what has arrived, answers, forwards and repairs.
 *
 * Returns: how many datagrams were read
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
guint lrg_relay_server_step (LrgRelayServer *self,
                             gint64          now,
                             gint64          unix_time);

/**
 * lrg_relay_server_get_n_rooms:
 * @self: an #LrgRelayServer
 *
 * Returns: the matches that somebody is in
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
guint lrg_relay_server_get_n_rooms (LrgRelayServer *self);

/**
 * lrg_relay_server_get_n_members:
 * @self: an #LrgRelayServer
 *
 * Returns: players and viewers in all of them
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
guint lrg_relay_server_get_n_members (LrgRelayServer *self);

/**
 * lrg_relay_server_get_counters:
 * @self: an #LrgRelayServer
 * @carried: (out) (optional): datagrams passed on from player to player
 * @copied: (out) (optional): records of streams sent to viewers
 * @repaired: (out) (optional): those of them that were sent again
 * @refused: (out) (optional): tickets refused
 * @dropped: (out) (optional): datagrams dropped: nonsense, for nobody, or
 *   above the sender's limit
 *
 * What it has done since it was made.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_relay_server_get_counters (LrgRelayServer *self,
                                    guint64        *carried,
                                    guint64        *copied,
                                    guint64        *repaired,
                                    guint64        *refused,
                                    guint64        *dropped);

G_END_DECLS
