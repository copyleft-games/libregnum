/* lrg-match-viewer.h - watches a match over a relay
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

/**
 * LrgMatchViewerState:
 * @LRG_MATCH_VIEWER_CONNECTING: the relay has not let it in yet
 * @LRG_MATCH_VIEWER_WAITING: nothing to show: the match has not begun, or
 *   the next frames are on their way
 * @LRG_MATCH_VIEWER_PLAYING: frames are shown
 * @LRG_MATCH_VIEWER_ENDED: the last frame of the match was shown
 * @LRG_MATCH_VIEWER_FAILED: it cannot go on: see lrg_match_viewer_advance()
 *
 * What an #LrgMatchViewer is doing.
 *
 * Since: 0.44
 */
typedef enum
{
	LRG_MATCH_VIEWER_CONNECTING,
	LRG_MATCH_VIEWER_WAITING,
	LRG_MATCH_VIEWER_PLAYING,
	LRG_MATCH_VIEWER_ENDED,
	LRG_MATCH_VIEWER_FAILED
} LrgMatchViewerState;

#define LRG_TYPE_MATCH_VIEWER (lrg_match_viewer_get_type ())

/**
 * LrgMatchViewer:
 *
 * Shows the match that an #LrgMatchBroadcast sends. It drives an
 * #LrgSimulation made like the players' own, so everything can be looked at
 * from anywhere. It has no way to say anything to the match.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgMatchViewer, lrg_match_viewer, LRG, MATCH_VIEWER, GObject)

/**
 * lrg_match_viewer_new:
 * @simulation: a simulation with the same objects and players as the match
 * @relay_host: the numeric address of the relay
 * @relay_port: its port
 * @ticket: a ticket for %LRG_RELAY_ROLE_VIEWER
 * @key: the viewers' key, as the broadcast has it
 * @error: (nullable): return location for an error
 *
 * Opens a socket of its own.
 *
 * Returns: (transfer full) (nullable): a new #LrgMatchViewer, or %NULL
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgMatchViewer *lrg_match_viewer_new (LrgSimulation         *simulation,
                                      const gchar           *relay_host,
                                      guint16                relay_port,
                                      const LrgRelayTicket  *ticket,
                                      GBytes                *key,
                                      GError               **error);

/**
 * lrg_match_viewer_new_with_socket:
 * @simulation: a simulation with the same objects and players as the match
 * @socket: a socket that nobody else reads
 * @relay_host: the numeric address of the relay
 * @relay_port: its port
 * @ticket: a ticket for %LRG_RELAY_ROLE_VIEWER
 * @key: the viewers' key, as the broadcast has it
 * @error: (nullable): return location for an error
 *
 * Returns: (transfer full) (nullable): a new #LrgMatchViewer, or %NULL
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgMatchViewer *lrg_match_viewer_new_with_socket (LrgSimulation         *simulation,
                                                  LrgDatagramSocket     *socket,
                                                  const gchar           *relay_host,
                                                  guint16                relay_port,
                                                  const LrgRelayTicket  *ticket,
                                                  GBytes                *key,
                                                  GError               **error);

/**
 * lrg_match_viewer_set_time_func:
 * @self: an #LrgMatchViewer
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy): a clock, or
 *   %NULL for the system's
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * For tests, as lrg_rollback_session_set_time_func(). Set it before the
 * first frame.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_match_viewer_set_time_func (LrgMatchViewer      *self,
                                     LrgRollbackTimeFunc  func,
                                     gpointer             user_data,
                                     GDestroyNotify       destroy);

/**
 * lrg_match_viewer_advance:
 * @self: an #LrgMatchViewer
 * @error: (nullable): return location for an error
 *
 * Reads what has come and shows the next frame. Call it once per fixed step
 * of the match, also while nothing is shown. It steps the simulation once as
 * a rule; not at all while it waits; and a few times when it is behind. The
 * first time, and after a gap, the simulation is given a new state.
 *
 * Fails with an #LrgRelayError if the relay cannot be used
 * (%LRG_RELAY_ERROR_UNREACHABLE passes when it answers again) or the key is
 * another, and with an #LrgReplayError if the simulation is not the
 * match's.
 *
 * Returns: %FALSE with @error set if something is wrong
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_match_viewer_advance (LrgMatchViewer  *self,
                                   GError         **error);

/**
 * lrg_match_viewer_set_ticket:
 * @self: an #LrgMatchViewer
 * @ticket: another viewer's ticket
 * @error: (nullable): return location for an error
 *
 * Goes on with a new ticket, before the time of the old one is over or after
 * the relay has put this one out for it. The match goes on at the
 * next state the relay sends.
 *
 * Returns: %TRUE, or %FALSE with #LRG_RELAY_ERROR_TICKET if it is a ticket for something else
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_match_viewer_set_ticket (LrgMatchViewer        *self,
                                      const LrgRelayTicket  *ticket,
                                      GError               **error);

/**
 * lrg_match_viewer_get_state:
 * @self: an #LrgMatchViewer
 *
 * Returns: what it is doing
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgMatchViewerState lrg_match_viewer_get_state (LrgMatchViewer *self);

/**
 * lrg_match_viewer_get_frame:
 * @self: an #LrgMatchViewer
 *
 * Returns: the frame of the match that comes next, or -1 before the first
 *   state has arrived
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gint64 lrg_match_viewer_get_frame (LrgMatchViewer *self);

/**
 * lrg_match_viewer_get_frames_behind:
 * @self: an #LrgMatchViewer
 *
 * Returns: how many frames have arrived and were not shown yet
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
guint lrg_match_viewer_get_frames_behind (LrgMatchViewer *self);

/**
 * lrg_match_viewer_get_simulation:
 * @self: an #LrgMatchViewer
 *
 * Returns: (transfer none): the simulation it drives
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgSimulation *lrg_match_viewer_get_simulation (LrgMatchViewer *self);

G_END_DECLS
