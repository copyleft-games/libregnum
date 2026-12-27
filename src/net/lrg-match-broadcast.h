/* lrg-match-broadcast.h - a match for many to watch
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

#include "../replay/lrg-rollback-session.h"
#include "lrg-datagram-socket.h"
#include "lrg-relay-ticket.h"

G_BEGIN_DECLS

#define LRG_TYPE_MATCH_BROADCAST (lrg_match_broadcast_get_type ())

/**
 * LrgMatchBroadcast:
 *
 * Sends a match to an #LrgRelayServer, once however many watch; the relay
 * copies it to each #LrgMatchViewer. What is sent are the players' final
 * inputs, and the state of the simulation every few seconds for those who
 * come later. It is sealed with a key of its own: viewers have it, the relay
 * does not, and it opens nothing of the match between the players.
 *
 * One of the players runs it beside the session, usually the host.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMatchBroadcast, lrg_match_broadcast, LRG, MATCH_BROADCAST, GObject)

/**
 * lrg_match_broadcast_new:
 * @session: the match, as one of its players
 * @relay_host: the numeric address of the relay
 * @relay_port: its port
 * @ticket: a ticket that allows %LRG_RELAY_ROLE_BROADCAST
 * @key: the viewers' key, 16 bytes or more; not the match's
 * @error: (nullable): return location for an error
 *
 * Opens a socket of its own.
 *
 * Returns: (transfer full) (nullable): a new #LrgMatchBroadcast, or %NULL
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgMatchBroadcast *lrg_match_broadcast_new (LrgRollbackSession    *session,
                                            const gchar           *relay_host,
                                            guint16                relay_port,
                                            const LrgRelayTicket  *ticket,
                                            GBytes                *key,
                                            GError               **error);

/**
 * lrg_match_broadcast_new_with_socket:
 * @session: the match, as one of its players
 * @socket: a socket that nobody else reads
 * @relay_host: the numeric address of the relay
 * @relay_port: its port
 * @ticket: a ticket that allows %LRG_RELAY_ROLE_BROADCAST
 * @key: the viewers' key, 16 bytes or more
 * @error: (nullable): return location for an error
 *
 * Returns: (transfer full) (nullable): a new #LrgMatchBroadcast, or %NULL
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgMatchBroadcast *lrg_match_broadcast_new_with_socket (LrgRollbackSession    *session,
                                                        LrgDatagramSocket     *socket,
                                                        const gchar           *relay_host,
                                                        guint16                relay_port,
                                                        const LrgRelayTicket  *ticket,
                                                        GBytes                *key,
                                                        GError               **error);

/**
 * lrg_match_broadcast_set_time_func:
 * @self: an #LrgMatchBroadcast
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
void lrg_match_broadcast_set_time_func (LrgMatchBroadcast   *self,
                                        LrgRollbackTimeFunc  func,
                                        gpointer             user_data,
                                        GDestroyNotify       destroy);

/**
 * lrg_match_broadcast_update:
 * @self: an #LrgMatchBroadcast
 *
 * Sends what became final, and again what was lost. Call it every frame,
 * after lrg_rollback_session_advance_frame(). Never blocks.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_match_broadcast_update (LrgMatchBroadcast *self);

/**
 * lrg_match_broadcast_finish:
 * @self: an #LrgMatchBroadcast
 *
 * The match is over with the frames the session has now: viewers are told
 * after the last of them. That one is final only when the other players'
 * input for it has arrived, so go on calling lrg_rollback_session_poll()
 * and lrg_match_broadcast_update() until lrg_match_broadcast_is_done().
 * If the others are gone, the stream ends after seven seconds with what is
 * final by then.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_match_broadcast_finish (LrgMatchBroadcast *self);

/**
 * lrg_match_broadcast_is_done:
 * @self: an #LrgMatchBroadcast
 *
 * A match that was finished is done when the relay has all of it. It is also
 * done, for the game must not wait for ever, when the relay has put this one
 * out (see lrg_match_broadcast_check()) or has taken nothing for 20 seconds.
 *
 * Returns: whether nothing more is to be waited for
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_match_broadcast_is_done (LrgMatchBroadcast *self);

/**
 * lrg_match_broadcast_set_ticket:
 * @self: an #LrgMatchBroadcast
 * @ticket: another ticket for a broadcast, with the same number
 * @error: (nullable): return location for an error
 *
 * Goes on with a new ticket, before the time of the old one is over or after
 * the relay has put this one out for it.
 *
 * Returns: %TRUE, or %FALSE with #LRG_RELAY_ERROR_TICKET if it is a ticket for something else
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_match_broadcast_set_ticket (LrgMatchBroadcast     *self,
                                         const LrgRelayTicket  *ticket,
                                         GError               **error);

/**
 * lrg_match_broadcast_is_connected:
 * @self: an #LrgMatchBroadcast
 *
 * Returns: whether the relay has let it in
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_match_broadcast_is_connected (LrgMatchBroadcast *self);

/**
 * lrg_match_broadcast_check:
 * @self: an #LrgMatchBroadcast
 * @error: (nullable): return location for an error
 *
 * Returns: %FALSE with an #LrgRelayError if the relay cannot be used
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_match_broadcast_check (LrgMatchBroadcast  *self,
                                    GError            **error);

/**
 * lrg_match_broadcast_get_frame:
 * @self: an #LrgMatchBroadcast
 *
 * Returns: how many frames of the match were given to the stream
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gint64 lrg_match_broadcast_get_frame (LrgMatchBroadcast *self);

G_END_DECLS
