/* lrg-rollback-session.h - GGPO-style rollback netcode session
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
#include "lrg-simulation.h"
#include "lrg-input-snapshot.h"
#include "lrg-rollback-transport.h"

G_BEGIN_DECLS

/**
 * LRG_ROLLBACK_MAX_FRAMES:
 *
 * The largest #LrgRollbackSession:max-rollback.
 *
 * Since: 0.4
 */
#define LRG_ROLLBACK_MAX_FRAMES (32)

/**
 * LRG_ROLLBACK_MAX_INPUT_DELAY:
 *
 * The largest #LrgRollbackSession:input-delay.
 *
 * Since: 0.4
 */
#define LRG_ROLLBACK_MAX_INPUT_DELAY (16)

/**
 * LRG_ROLLBACK_MAX_PACKET:
 *
 * The largest datagram an #LrgRollbackSession hands to its transport, in
 * bytes. It leaves room for the authentication of #LrgUdpTransport below
 * %LRG_UDP_TRANSPORT_MAX_DATAGRAM.
 *
 * Since: 0.40
 */
#define LRG_ROLLBACK_MAX_PACKET (1150)

/**
 * LRG_ROLLBACK_MAX_STATE_SIZE:
 *
 * The largest saved simulation a spectator or late joiner can be sent, in
 * bytes (16 MiB).
 *
 * Since: 0.40
 */
#define LRG_ROLLBACK_MAX_STATE_SIZE (16u * 1024u * 1024u)

/**
 * LrgRollbackState:
 * @LRG_ROLLBACK_STATE_CONNECTING: not everybody was heard from yet (a
 *   player), or the host has not answered (a spectator or late joiner)
 * @LRG_ROLLBACK_STATE_SYNCHRONIZING: receiving the host's saved state
 * @LRG_ROLLBACK_STATE_CATCHING_UP: simulating several frames a call to
 *   reach the others
 * @LRG_ROLLBACK_STATE_RUNNING: in step with the match
 * @LRG_ROLLBACK_STATE_DISCONNECTED: over for this peer; every call fails
 *   with %LRG_REPLAY_ERROR_DISCONNECTED or the error that ended it
 *
 * What an #LrgRollbackSession is doing.
 *
 * Since: 0.40
 */
typedef enum
{
    LRG_ROLLBACK_STATE_CONNECTING,
    LRG_ROLLBACK_STATE_SYNCHRONIZING,
    LRG_ROLLBACK_STATE_CATCHING_UP,
    LRG_ROLLBACK_STATE_RUNNING,
    LRG_ROLLBACK_STATE_DISCONNECTED
} LrgRollbackState;

LRG_AVAILABLE_IN_ALL
GType lrg_rollback_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ROLLBACK_STATE (lrg_rollback_state_get_type ())

/**
 * LrgRollbackPlayerState:
 * @LRG_ROLLBACK_PLAYER_CONNECTING: never heard from; no timeout runs
 * @LRG_ROLLBACK_PLAYER_CONNECTED: sending (the local player always is)
 * @LRG_ROLLBACK_PLAYER_INTERRUPTED: silent for longer than the notify time
 * @LRG_ROLLBACK_PLAYER_VACANT: nobody plays this slot: it was declared
 *   vacant, or its player left or was dropped. Its input is empty.
 *
 * What one session knows about one player slot.
 *
 * Since: 0.40
 */
typedef enum
{
    LRG_ROLLBACK_PLAYER_CONNECTING,
    LRG_ROLLBACK_PLAYER_CONNECTED,
    LRG_ROLLBACK_PLAYER_INTERRUPTED,
    LRG_ROLLBACK_PLAYER_VACANT
} LrgRollbackPlayerState;

LRG_AVAILABLE_IN_ALL
GType lrg_rollback_player_state_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ROLLBACK_PLAYER_STATE (lrg_rollback_player_state_get_type ())

/**
 * LrgRollbackTimeFunc:
 * @user_data: the data given with the function
 *
 * A monotonic clock, for timeouts and round-trip times only; it never
 * reaches the simulation.
 *
 * Returns: the time in microseconds
 *
 * Since: 0.40
 */
typedef gint64 (*LrgRollbackTimeFunc) (gpointer user_data);

#define LRG_TYPE_ROLLBACK_SESSION (lrg_rollback_session_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgRollbackSession, lrg_rollback_session, LRG, ROLLBACK_SESSION, GObject)

/**
 * lrg_rollback_session_new:
 * @simulation: the local copy of the shared simulation; every peer creates
 *   one with the same seed, players, action table, objects and state
 * @transport: how peers are reached (by player index)
 * @local_player: the player index this peer controls
 *
 * Creates a peer-to-peer rollback session (GGPO style) for a non-MMO game
 * with up to %LRG_SIMULATION_MAX_PLAYERS players in a full mesh. Each
 * frame the local input is scheduled @input-delay frames ahead and sent
 * to every peer; remote inputs that have not arrived are predicted by
 * repeating the player's last confirmed input. When a real input differs
 * from its prediction the session loads the state saved before that frame
 * and re-simulates up to the present. Confirmed frames (all inputs known)
 * are checksummed every #LrgRollbackSession:checksum-interval frames and
 * the checksums are exchanged to detect desyncs.
 *
 * Session frame N is the Nth tick simulated by the session; the simulation
 * must be at the same tick on every peer when the session is created.
 *
 * Returns: (transfer full): a new #LrgRollbackSession
 *
 * Since: 0.4
 */
LRG_AVAILABLE_IN_ALL
LrgRollbackSession *lrg_rollback_session_new (LrgSimulation        *simulation,
                                              LrgRollbackTransport *transport,
                                              guint                 local_player);

/**
 * lrg_rollback_session_new_spectator:
 * @simulation: a copy of the shared simulation: same players, action table
 *   and objects; its state is replaced by the host's
 * @transport: how the host is reached
 * @host: the transport address (player index) of the peer to watch through;
 *   it must have called lrg_rollback_session_add_spectator() with this
 *   end's address
 *
 * Creates a session that watches a match. The host sends its saved state
 * once and then every player's final input, so a spectator may start at any
 * time, never predicts, never rolls back and never holds up the players. It
 * runs a little behind them (the time final input takes to reach it) and
 * catches up by itself when it falls back.
 *
 * Drive it like a player's session; the input given to
 * lrg_rollback_session_advance_frame() is ignored and may be %NULL. The
 * input delay and checksum interval are the host's.
 *
 * Returns: (transfer full): a new #LrgRollbackSession
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgRollbackSession *lrg_rollback_session_new_spectator (LrgSimulation        *simulation,
                                                        LrgRollbackTransport *transport,
                                                        guint                 host);

/**
 * lrg_rollback_session_new_joiner:
 * @simulation: a copy of the shared simulation: same players, action table
 *   and objects; its state is replaced by the host's
 * @transport: how the other peers are reached
 * @local_player: the vacant player slot to take
 * @host: the player index of the match's host
 *   (lrg_rollback_session_get_host() on any peer), which must have called
 *   lrg_rollback_session_admit_player() for @local_player
 *
 * Creates a session that enters a running match. It follows the match like
 * a spectator until it has caught up; then the host picks a frame a moment
 * ahead from which the slot's input is this peer's, and tells everybody.
 * Local input before that frame is ignored. From then on this is a player's
 * session like any other: every peer talks to every other, so each peer's
 * transport must know the address of @local_player.
 *
 * Returns: (transfer full): a new #LrgRollbackSession
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgRollbackSession *lrg_rollback_session_new_joiner (LrgSimulation        *simulation,
                                                     LrgRollbackTransport *transport,
                                                     guint                 local_player,
                                                     guint                 host);

/**
 * lrg_rollback_session_get_simulation:
 * @self: an #LrgRollbackSession
 *
 * Returns: (transfer none): the simulation
 */
LRG_AVAILABLE_IN_ALL
LrgSimulation *lrg_rollback_session_get_simulation (LrgRollbackSession *self);

/**
 * lrg_rollback_session_set_input_delay:
 * @self: an #LrgRollbackSession
 * @frames: 0 to %LRG_ROLLBACK_MAX_INPUT_DELAY
 *
 * Sets how many frames after it is sampled a local input takes effect
 * (default 2). More delay means fewer rollbacks and more input lag. Every
 * peer must use the same delay, and it must be set before the first frame.
 */
LRG_AVAILABLE_IN_ALL
void lrg_rollback_session_set_input_delay (LrgRollbackSession *self,
                                           guint               frames);

/**
 * lrg_rollback_session_get_input_delay:
 * @self: an #LrgRollbackSession
 *
 * Returns: the input delay in frames
 */
LRG_AVAILABLE_IN_ALL
guint lrg_rollback_session_get_input_delay (LrgRollbackSession *self);

/**
 * lrg_rollback_session_set_max_rollback:
 * @self: an #LrgRollbackSession
 * @frames: 1 to %LRG_ROLLBACK_MAX_FRAMES
 *
 * Sets how many frames the session may run ahead of the last confirmed
 * frame (default 8). Past that, lrg_rollback_session_advance_frame() stalls
 * until remote input arrives, which bounds the re-simulation cost.
 */
LRG_AVAILABLE_IN_ALL
void lrg_rollback_session_set_max_rollback (LrgRollbackSession *self,
                                            guint               frames);

/**
 * lrg_rollback_session_get_max_rollback:
 * @self: an #LrgRollbackSession
 *
 * Returns: the rollback window in frames
 */
LRG_AVAILABLE_IN_ALL
guint lrg_rollback_session_get_max_rollback (LrgRollbackSession *self);

/**
 * lrg_rollback_session_set_checksum_interval:
 * @self: an #LrgRollbackSession
 * @frames: frames between exchanged checksums, 0 to turn desync
 *   detection off
 *
 * Sets the desync-detection cadence (default 10). Every peer must use the
 * same interval.
 */
LRG_AVAILABLE_IN_ALL
void lrg_rollback_session_set_checksum_interval (LrgRollbackSession *self,
                                                 guint               frames);

/**
 * lrg_rollback_session_set_player_vacant:
 * @self: an #LrgRollbackSession
 * @player: a player index other than the local one
 * @vacant: whether nobody plays this slot at the start
 *
 * Declares a slot empty from the first frame, to be filled later with
 * lrg_rollback_session_admit_player() or never. Every peer must declare the
 * same slots, before the first frame.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_rollback_session_set_player_vacant (LrgRollbackSession *self,
                                             guint               player,
                                             gboolean            vacant);

/**
 * lrg_rollback_session_set_time_sync:
 * @self: an #LrgRollbackSession
 * @enabled: whether to keep the peers in step
 *
 * With time synchronisation (the default) a peer that runs ahead of
 * another by a frame or more holds a frame back now and then:
 * lrg_rollback_session_advance_frame() returns %FALSE without an error, as
 * for a stall. Both ends compare how far ahead each sees itself, so a
 * symmetric latency cancels out and no clocks are compared.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_rollback_session_set_time_sync (LrgRollbackSession *self,
                                         gboolean            enabled);

/**
 * lrg_rollback_session_get_lead:
 * @self: an #LrgRollbackSession
 *
 * How many frames this player runs ahead of the slowest one that is there,
 * with the latency taken out; 0 for whoever is behind. For a game that
 * switches time synchronisation off and corrects its pace itself: it makes
 * its frames a little longer while this is above 0.5 or so, which nobody
 * sees, where a held frame can show in very smooth motion.
 *
 * Returns: the lead in frames, 0 or more
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_rollback_session_get_lead (LrgRollbackSession *self);

/**
 * lrg_rollback_session_get_time_sync:
 * @self: an #LrgRollbackSession
 *
 * Returns: whether time synchronisation is on
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_rollback_session_get_time_sync (LrgRollbackSession *self);

/**
 * lrg_rollback_session_set_disconnect_timeout:
 * @self: an #LrgRollbackSession
 * @timeout_ms: silence after which a peer is dropped, 0 for never
 * @notify_ms: silence after which #LrgRollbackSession::player-interrupted
 *   is emitted, 0 for never
 *
 * Sets the disconnect detection (default 5000 and 750 ms). It runs only
 * for peers heard from at least once, so a slow start is no disconnect,
 * and only counts what is still silent after the waiting packets were read.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_rollback_session_set_disconnect_timeout (LrgRollbackSession *self,
                                                  guint               timeout_ms,
                                                  guint               notify_ms);

/**
 * lrg_rollback_session_get_disconnect_timeout:
 * @self: an #LrgRollbackSession
 * @notify_ms: (out) (optional): return location for the notify time
 *
 * Returns: the disconnect timeout in milliseconds, 0 for never
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
guint lrg_rollback_session_get_disconnect_timeout (LrgRollbackSession *self,
                                                   guint              *notify_ms);

/**
 * lrg_rollback_session_set_time_func:
 * @self: an #LrgRollbackSession
 * @func: (nullable) (scope notified) (closure user_data) (destroy destroy):
 *   the clock, or %NULL for g_get_monotonic_time()
 * @user_data: data for @func
 * @destroy: (nullable): frees @user_data
 *
 * Replaces the clock of the timeouts and round-trip times, for tests on a
 * simulated network.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_rollback_session_set_time_func (LrgRollbackSession  *self,
                                         LrgRollbackTimeFunc  func,
                                         gpointer             user_data,
                                         GDestroyNotify       destroy);

/**
 * lrg_rollback_session_disconnect_player:
 * @self: an #LrgRollbackSession
 * @player: a player index other than the local one
 *
 * Drops a player now instead of waiting for the timeout: a kick, or a peer
 * that never appeared. The remaining peers follow and agree on the last
 * frame of the player's input that counts; the player's own session ends
 * with %LRG_REPLAY_ERROR_DISCONNECTED when it hears of it.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_rollback_session_disconnect_player (LrgRollbackSession *self,
                                             guint               player);

/**
 * lrg_rollback_session_leave:
 * @self: an #LrgRollbackSession
 *
 * Ends the session for this peer and tells the others, so that they go on
 * at once instead of waiting for the timeout. Afterwards every call fails
 * with %LRG_REPLAY_ERROR_DISCONNECTED.
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
void lrg_rollback_session_leave (LrgRollbackSession *self);

/**
 * lrg_rollback_session_get_state:
 * @self: an #LrgRollbackSession
 *
 * Returns: what the session is doing
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgRollbackState lrg_rollback_session_get_state (LrgRollbackSession *self);

/**
 * lrg_rollback_session_get_player_state:
 * @self: an #LrgRollbackSession
 * @player: a player index
 *
 * Returns: what is known of @player
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
LrgRollbackPlayerState lrg_rollback_session_get_player_state (LrgRollbackSession *self,
                                                              guint               player);

/**
 * lrg_rollback_session_get_ping:
 * @self: an #LrgRollbackSession
 * @peer: a player index
 *
 * Returns: the smoothed round-trip time to @peer in milliseconds, or -1
 *   while it is unknown
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gint lrg_rollback_session_get_ping (LrgRollbackSession *self,
                                    guint               peer);

/**
 * lrg_rollback_session_get_host:
 * @self: an #LrgRollbackSession
 *
 * The one peer that may admit late joiners: the connected player with the
 * lowest index. Another peer takes over when it leaves. For a spectator it
 * is the peer it watches through.
 *
 * Returns: the host's player index
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
guint lrg_rollback_session_get_host (LrgRollbackSession *self);

/**
 * lrg_rollback_session_add_spectator:
 * @self: an #LrgRollbackSession of a player
 * @address: the spectator's transport address: any number that is no
 *   player index
 *
 * Lets the peer at @address watch through this session. Nothing is sent
 * until its lrg_rollback_session_new_spectator() session asks. Any player
 * may have spectators; they end with it.
 *
 * Returns: %FALSE if @address is a player index or already a spectator
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_rollback_session_add_spectator (LrgRollbackSession *self,
                                             guint               address);

/**
 * lrg_rollback_session_remove_spectator:
 * @self: an #LrgRollbackSession
 * @address: the spectator's transport address
 *
 * Stops serving a spectator.
 *
 * Returns: %TRUE if there was one
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_rollback_session_remove_spectator (LrgRollbackSession *self,
                                                guint               address);

/**
 * lrg_rollback_session_get_n_spectators:
 * @self: an #LrgRollbackSession
 *
 * Returns: the spectators added here that did not disconnect
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
guint lrg_rollback_session_get_n_spectators (LrgRollbackSession *self);

/**
 * lrg_rollback_session_admit_player:
 * @self: the host's session (lrg_rollback_session_get_host())
 * @player: a vacant player slot
 * @error: (nullable): return location for an error
 *
 * Lets a lrg_rollback_session_new_joiner() session take a vacant slot.
 * #LrgRollbackSession::player-joined is emitted on every peer when the
 * match knows the frame the new player starts at.
 *
 * Returns: %TRUE on success; %FALSE with %LRG_REPLAY_ERROR_FAILED if this
 *   is not the host or the slot is taken
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_rollback_session_admit_player (LrgRollbackSession  *self,
                                            guint                player,
                                            GError             **error);

/**
 * lrg_rollback_session_advance_frame:
 * @self: an #LrgRollbackSession
 * @local_input: (nullable): this peer's input sampled for this frame;
 *   %NULL for none
 * @error: (nullable): return location for an error
 *
 * Processes received packets (rolling back and re-simulating when a
 * prediction was wrong), then, unless the session is too far ahead of the
 * last confirmed frame, schedules @local_input, simulates one frame and
 * sends the local inputs the peers have not acknowledged.
 *
 * A spectator, and a late joiner until it has caught up, may simulate
 * several frames in one call.
 *
 * Returns: %TRUE if a frame was simulated; %FALSE without @error when the
 *   session waits (for remote input, for a saved state, or to let a slower
 *   peer catch up: draw the same frame again and call again next frame);
 *   %FALSE with @error if a saved state could not be restored or the
 *   session is over for this peer (%LRG_REPLAY_ERROR_DISCONNECTED)
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_rollback_session_advance_frame (LrgRollbackSession      *self,
                                             const LrgInputSnapshot  *local_input,
                                             GError                 **error);

/**
 * lrg_rollback_session_poll:
 * @self: an #LrgRollbackSession
 * @error: (nullable): return location for an error
 *
 * Processes received packets and applies any rollback they require
 * without simulating a new frame, then re-sends unacknowledged input.
 * Call it while waiting (paused, stalled, or after the last frame) so
 * peers keep converging.
 *
 * Returns: %FALSE with @error if a saved state could not be restored or
 *   the session is over for this peer
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_rollback_session_poll (LrgRollbackSession  *self,
                                    GError             **error);

/**
 * lrg_rollback_session_get_current_frame:
 * @self: an #LrgRollbackSession
 *
 * Returns: the number of frames simulated
 */
LRG_AVAILABLE_IN_ALL
gint64 lrg_rollback_session_get_current_frame (LrgRollbackSession *self);

/**
 * lrg_rollback_session_get_confirmed_frame:
 * @self: an #LrgRollbackSession
 *
 * Returns: the last frame for which every player's input is known (state
 *   up to and including it is final), or -1
 */
LRG_AVAILABLE_IN_ALL
gint64 lrg_rollback_session_get_confirmed_frame (LrgRollbackSession *self);

/**
 * lrg_rollback_session_get_frames_ahead:
 * @self: an #LrgRollbackSession
 *
 * How far this peer runs ahead of the slowest peer, from the frame numbers
 * peers report, latency included. Time synchronisation
 * (lrg_rollback_session_set_time_sync()) acts on it by itself.
 *
 * Returns: local frame minus the oldest frame a connected peer reported;
 *   for a spectator minus the host's, so usually negative
 */
LRG_AVAILABLE_IN_ALL
gint64 lrg_rollback_session_get_frames_ahead (LrgRollbackSession *self);

/**
 * lrg_rollback_session_get_rollback_count:
 * @self: an #LrgRollbackSession
 *
 * Returns: the number of rollbacks performed
 */
LRG_AVAILABLE_IN_ALL
guint lrg_rollback_session_get_rollback_count (LrgRollbackSession *self);

/**
 * lrg_rollback_session_get_resimulated_frames:
 * @self: an #LrgRollbackSession
 *
 * Returns: the total number of frames simulated again after rollbacks
 */
LRG_AVAILABLE_IN_ALL
guint lrg_rollback_session_get_resimulated_frames (LrgRollbackSession *self);

/**
 * lrg_rollback_session_get_skipped_frames:
 * @self: an #LrgRollbackSession
 *
 * Returns: the frames held back by time synchronisation
 *
 * Since: 0.40
 */
LRG_AVAILABLE_IN_ALL
guint lrg_rollback_session_get_skipped_frames (LrgRollbackSession *self);

/**
 * lrg_rollback_session_lookup_checksum:
 * @self: an #LrgRollbackSession
 * @frame: a frame number (a multiple of the checksum interval)
 * @checksum: (out) (optional): return location for the checksum
 *
 * Looks up the local checksum of the confirmed state after @frame frames.
 *
 * Returns: %TRUE if it is known
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_rollback_session_lookup_checksum (LrgRollbackSession *self,
                                               gint64              frame,
                                               guint64            *checksum);

/**
 * lrg_rollback_session_get_last_verified_frame:
 * @self: an #LrgRollbackSession
 *
 * Returns: the last frame whose checksum matched a peer's, or -1
 */
LRG_AVAILABLE_IN_ALL
gint64 lrg_rollback_session_get_last_verified_frame (LrgRollbackSession *self);

/**
 * lrg_rollback_session_get_desync_frame:
 * @self: an #LrgRollbackSession
 *
 * Returns: the first frame whose checksum differed from a peer's, or -1
 */
LRG_AVAILABLE_IN_ALL
gint64 lrg_rollback_session_get_desync_frame (LrgRollbackSession *self);

G_END_DECLS
