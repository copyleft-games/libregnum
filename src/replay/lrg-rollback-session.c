/* lrg-rollback-session.c - GGPO-style rollback netcode session
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * Frame bookkeeping, for every player P:
 *
 *   slots     ring of known inputs, by frame
 *   confirmed every frame <= confirmed is known (contiguous)
 *
 * and for the session:
 *
 *   frame       the next frame to simulate
 *   records     per simulated frame F: the simulation state before F and
 *               the inputs F was simulated with (real or predicted)
 *   rollback_to the earliest frame whose real input differs from the one
 *               it was simulated with
 *
 * Membership. A slot is played by one occupant after another; `epoch`
 * counts them. A slot's input is the occupant's up to `cut`, empty in
 * [vacant_from, start), and the next occupant's from `start` on. Every
 * packet carries the sender's whole membership table, and how far it holds
 * every player's input:
 *
 *   Leaving. A peer that drops X stops reading X's packets, which freezes
 *   how much of X's input it holds, and says so in its table. Once the
 *   tables of all live peers are equal, the largest amount any of them
 *   holds is the cut. A peer applies the cut only when it holds that much
 *   itself (the others send what it lacks), so if the best informed peer
 *   vanishes first, nobody waits for input that no longer exists. No input
 *   is taken as final before the cut is known, so nothing final is ever
 *   revised.
 *
 *   Joining. The host picks a start J beyond every frame its own input is
 *   known for. A peer can only take frame J as final with the host's input
 *   for J, and that only travels in packets whose table already names J:
 *   nobody can have taken the slot's input at J as empty for good.
 *
 * Spectators and late joiners ("clients") get a saved state and then the
 * final input of all players as one ordered stream of units, where unit
 * number U is player U % n_players at frame U / n_players.
 *
 * The wire format is described in docs/modules/replay/rollback.org.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_REPLAY

#include "lrg-rollback-session-private.h"
#include "lrg-replay.h"
#include "../lrg-log.h"

#include <gio/gio.h>
#include <string.h>

/* Ring sizes: well beyond the worst-case span between the oldest frame a
 * peer may still need and the newest one (delay + 2 * max rollback) */
#define INPUT_RING     (256)
#define CHECKSUM_RING  (64)

#define PACKET_MAGIC          (0x4b42524cu)   /* "LRBK" */
#define PACKET_VERSION        (2)
#define PACKET_MAX_INPUTS     (200)

#define FLAG_LEAVING          (1u << 0)       /* the sender's last packets */
#define FLAG_CATCHING_UP      (1u << 1)       /* not in step: no time sync */

#define ENTRY_DROPPED         (1u << 0)
#define ENTRY_EXTENDED        (1u << 1)       /* epoch, start and cut follow */
#define ENTRY_FINAL           (1u << 2)       /* the cut is known */

#define NO_ROLLBACK           (G_MAXINT64)
#define FOREVER               (G_MAXINT64 - 1)  /* confirmed: empty for good */
#define NO_PLAYER             (G_MAXUINT)

/* Time synchronisation */
#define SYNC_SMOOTHING        (8.0f)          /* packets averaged over */
#define SYNC_COOLDOWN         (10)            /* frames between held frames */
#define SYNC_MAX_ADVANTAGE    (64.0f)

/* Clients */
#define FRAGMENT_SIZE         (1000u)
#define FRAGMENT_WINDOW       (64u)
#define FRAGMENTS_PER_POLL    (8u)
#define STREAM_PACKETS        (4u)            /* datagrams per poll, at most */
#define HISTORY_FRAMES        (3600)          /* the furthest a client may lag */
#define JOIN_CAUGHT_UP        (60)            /* frames behind that count as there */
#define JOIN_MARGIN           (15)            /* frames a new player has spare */
#define CATCH_UP_FRAMES       (8)             /* frames simulated per call, at most */

typedef enum
{
    KIND_PEER = 1,    /* player to player: inputs, acks, membership */
    KIND_CLIENT,      /* client to host: what it has */
    KIND_SNAPSHOT,    /* host to client: a piece of the saved state */
    KIND_STREAM       /* host to client: final inputs */
} PacketKind;

typedef enum
{
    PHASE_REQUEST,    /* wants a state */
    PHASE_RECEIVING,  /* has some of its pieces */
    PHASE_STREAMING   /* loaded it */
} ClientPhase;

typedef enum
{
    ROLE_PLAYER,
    ROLE_SPECTATOR,
    ROLE_JOINER
} Role;

typedef struct
{
    gint64            frame;     /* -1: empty */
    LrgInputSnapshot *input;
} InputSlot;

typedef struct
{
    gint64   frame;              /* -1: empty */
    guint64  checksum;
    gboolean compared;
} ChecksumSlot;

/* What is known of the other end of one connection */
typedef struct
{
    gboolean bound;              /* the nonce is known */
    guint32  nonce;              /* of the session at the other end */
    guint32  old_nonce;
    guint32  sequence;           /* newest packet */
    gboolean heard;              /* timeouts run */
    gint64   last_heard;         /* ms */
    gboolean interrupted;
    guint32  remote_time;        /* its clock in its newest packet, 0: none */
    gint64   remote_time_at;     /* when that arrived, ms */
    gdouble  ping;               /* ms, < 0: unknown */
} Link;

typedef struct
{
    guint8   epoch;              /* the sender's */
    guint8   kind;
    guint8   sender;
    guint8   flags;
    guint32  nonce;
    guint32  sequence;
    guint32  time;
    guint32  echo;
} PacketHeader;

/* One line of a membership table on the wire */
typedef struct
{
    guint8   flags;
    guint8   epoch;
    gint64   confirmed;
    gint64   start;
    gint64   cut;
} Entry;

typedef struct
{
    InputSlot    slots[INPUT_RING];
    gint64       confirmed;      /* all inputs up to here are known */

    /* Membership */
    guint8       epoch;
    gboolean     dropped;
    gint64       vacant_from;    /* first empty frame, -1: none yet */
    gint64       start;          /* the occupant's first frame */

    /* The peer that plays the slot */
    Link         link;
    gint64       acked;          /* remote: our inputs it has, contiguous */
    gint64       reported;       /* remote: frame it said it was on */
    gboolean     catching_up;
    gfloat       local_advantage;   /* frames we see ourselves ahead of it */
    gfloat       remote_advantage;  /* frames it sees itself ahead of us */
    gboolean     notify;         /* tell a dropped peer that it is out */
    gboolean     has_table;
    Entry        table[LRG_SIMULATION_MAX_PLAYERS];
    ChecksumSlot sums[CHECKSUM_RING];  /* checksums it sent */
} Player;

typedef struct
{
    gint64            frame;     /* -1: empty */
    GBytes           *state;     /* simulation before this frame */
    LrgInputSnapshot *used[LRG_SIMULATION_MAX_PLAYERS];
} FrameRecord;

/* A spectator or late joiner served by this session */
typedef struct
{
    guint        address;
    gboolean     joiner;
    gboolean     joined;         /* joiner: has its start frame */
    Link         link;

    ClientPhase  phase;          /* as it last reported */
    guint32      transfer;       /* number of its state, 0: none taken */
    GBytes      *state;
    guint64      state_hash;
    gint64       state_frame;
    guint32      fragments_acked;
    guint64      fragment_mask;  /* pieces it has after fragments_acked */
    guint32      cursor;
    gint64       units_acked;    /* the next unit it needs */
    gint64       frame;          /* the frame it is on */
} Client;

struct _LrgRollbackSession
{
    GObject               parent_instance;

    LrgSimulation        *simulation;
    LrgRollbackTransport *transport;
    Role                  role;
    guint                 local_player;   /* NO_PLAYER: a spectator */
    guint                 n_players;

    guint                 input_delay;
    guint                 max_rollback;
    guint                 checksum_interval;
    gboolean              time_sync;
    guint                 timeout_ms;
    guint                 notify_ms;
    gboolean              started;
    gboolean              mesh;           /* exchanges input with every player */
    gboolean              busy;           /* inside a public call */
    LrgRollbackState      state;
    GError               *over;           /* why the session ended */

    LrgRollbackTimeFunc   time_func;
    gpointer              time_data;
    GDestroyNotify        time_destroy;

    guint32               nonce;
    guint32               sequence;
    LrgStateBuffer       *packet;         /* scratch */
    LrgStateBuffer       *block;          /* scratch */

    gint64                frame;
    gint64                rollback_to;
    Player               *players;   /* LRG_SIMULATION_MAX_PLAYERS, heap: */
    FrameRecord          *records;   /* INPUT_RING; too big for an instance */
    LrgInputSnapshot     *empty;

    /* Desync detection */
    ChecksumSlot          local_sums[CHECKSUM_RING];
    gint64                last_checksummed;
    gint64                latest_checksum_frame;
    guint64               latest_checksum;
    gint64                last_verified;
    gint64                desync_frame;

    /* As a host: clients and the final inputs they still need */
    GPtrArray            *clients;
    guint32               next_transfer;
    GByteArray           *history;          /* units, one after the other */
    GArray               *history_offsets;  /* guint32 per unit into history */
    gint64                history_base;     /* first unit kept */
    gint64                history_frame;    /* next frame to append */

    /* As a client: the state on its way */
    guint                 host;
    guint32               transfer;
    gint64                transfer_frame;
    guint32               transfer_size;
    guint64               transfer_hash;
    guint                 transfer_delay;
    guint                 transfer_interval;
    guint8               *transfer_data;
    guint8               *transfer_have;    /* one byte per piece */
    guint32               transfer_pieces;
    guint32               transfer_next;    /* pieces below it are all here */
    gboolean              reply;            /* the host still streams */
    gboolean              has_tables;       /* it told its membership */

    /* Statistics */
    guint                 rollbacks;
    guint                 resimulated;
    guint                 skipped;
    gint64                last_skip;
};

G_DEFINE_FINAL_TYPE (LrgRollbackSession, lrg_rollback_session, G_TYPE_OBJECT)

enum
{
    SIGNAL_DESYNC,
    SIGNAL_STATE_CHANGED,
    SIGNAL_PLAYER_INTERRUPTED,
    SIGNAL_PLAYER_RESUMED,
    SIGNAL_PLAYER_DISCONNECTED,
    SIGNAL_PLAYER_JOINED,
    SIGNAL_CLIENT_DISCONNECTED,
    N_SIGNALS
};

static guint signals[N_SIGNALS];

GType
lrg_rollback_state_get_type (void)
{
    static gsize type_id = 0;

    if (g_once_init_enter (&type_id))
    {
        static const GEnumValue values[] = {
            { LRG_ROLLBACK_STATE_CONNECTING, "LRG_ROLLBACK_STATE_CONNECTING", "connecting" },
            { LRG_ROLLBACK_STATE_SYNCHRONIZING, "LRG_ROLLBACK_STATE_SYNCHRONIZING", "synchronizing" },
            { LRG_ROLLBACK_STATE_CATCHING_UP, "LRG_ROLLBACK_STATE_CATCHING_UP", "catching-up" },
            { LRG_ROLLBACK_STATE_RUNNING, "LRG_ROLLBACK_STATE_RUNNING", "running" },
            { LRG_ROLLBACK_STATE_DISCONNECTED, "LRG_ROLLBACK_STATE_DISCONNECTED", "disconnected" },
            { 0, NULL, NULL }
        };
        GType type;

        type = g_enum_register_static (g_intern_static_string ("LrgRollbackState"), values);
        g_once_init_leave (&type_id, type);
    }
    return type_id;
}

GType
lrg_rollback_player_state_get_type (void)
{
    static gsize type_id = 0;

    if (g_once_init_enter (&type_id))
    {
        static const GEnumValue values[] = {
            { LRG_ROLLBACK_PLAYER_CONNECTING, "LRG_ROLLBACK_PLAYER_CONNECTING", "connecting" },
            { LRG_ROLLBACK_PLAYER_CONNECTED, "LRG_ROLLBACK_PLAYER_CONNECTED", "connected" },
            { LRG_ROLLBACK_PLAYER_INTERRUPTED, "LRG_ROLLBACK_PLAYER_INTERRUPTED", "interrupted" },
            { LRG_ROLLBACK_PLAYER_VACANT, "LRG_ROLLBACK_PLAYER_VACANT", "vacant" },
            { 0, NULL, NULL }
        };
        GType type;

        type = g_enum_register_static (g_intern_static_string ("LrgRollbackPlayerState"), values);
        g_once_init_leave (&type_id, type);
    }
    return type_id;
}

static void
client_free (Client *client)
{
    g_clear_pointer (&client->state, g_bytes_unref);
    g_free (client);
}

static void
clear_transfer (LrgRollbackSession *self)
{
    g_clear_pointer (&self->transfer_data, g_free);
    g_clear_pointer (&self->transfer_have, g_free);
}

static void
lrg_rollback_session_finalize (GObject *object)
{
    LrgRollbackSession *self = LRG_ROLLBACK_SESSION (object);
    guint i;
    guint p;

    for (i = 0; i < INPUT_RING; i++)
    {
        g_clear_pointer (&self->records[i].state, g_bytes_unref);
        for (p = 0; p < LRG_SIMULATION_MAX_PLAYERS; p++)
        {
            g_clear_pointer (&self->records[i].used[p], lrg_input_snapshot_free);
            g_clear_pointer (&self->players[p].slots[i].input, lrg_input_snapshot_free);
        }
    }
    g_clear_pointer (&self->players, g_free);
    g_clear_pointer (&self->records, g_free);
    g_clear_pointer (&self->empty, lrg_input_snapshot_free);
    g_clear_pointer (&self->clients, g_ptr_array_unref);
    g_clear_pointer (&self->history, g_byte_array_unref);
    g_clear_pointer (&self->history_offsets, g_array_unref);
    clear_transfer (self);
    if (self->time_destroy != NULL)
        self->time_destroy (self->time_data);
    g_clear_error (&self->over);
    g_clear_object (&self->packet);
    g_clear_object (&self->block);
    g_clear_object (&self->simulation);
    g_clear_object (&self->transport);

    G_OBJECT_CLASS (lrg_rollback_session_parent_class)->finalize (object);
}

static void
lrg_rollback_session_class_init (LrgRollbackSessionClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_rollback_session_finalize;

    /**
     * LrgRollbackSession::desync:
     * @self: the session
     * @frame: the frame whose checksums differ
     * @peer: the player whose checksum differs from the local one
     * @local: the local checksum
     * @remote: the peer's checksum
     *
     * Emitted once per frame and peer when a confirmed frame's state
     * checksum differs between this peer and @peer: the simulations have
     * diverged (a determinism-contract violation).
     *
     * Since: 0.4
     */
    signals[SIGNAL_DESYNC] =
        g_signal_new ("desync", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 4, G_TYPE_INT64, G_TYPE_UINT,
                      G_TYPE_UINT64, G_TYPE_UINT64);

    /**
     * LrgRollbackSession::state-changed:
     * @self: the session
     * @state: the new state
     *
     * Emitted when lrg_rollback_session_get_state() changes.
     *
     * Since: 0.40
     */
    signals[SIGNAL_STATE_CHANGED] =
        g_signal_new ("state-changed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 1, LRG_TYPE_ROLLBACK_STATE);

    /**
     * LrgRollbackSession::player-interrupted:
     * @self: the session
     * @player: the silent player
     * @remaining_ms: milliseconds until it is dropped, 0 if it never is
     *
     * Emitted when nothing was heard from @player for the notify time
     * (lrg_rollback_session_set_disconnect_timeout()).
     *
     * Since: 0.40
     */
    signals[SIGNAL_PLAYER_INTERRUPTED] =
        g_signal_new ("player-interrupted", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_UINT);

    /**
     * LrgRollbackSession::player-resumed:
     * @self: the session
     * @player: the player heard again
     *
     * Emitted when an interrupted player is heard from in time.
     *
     * Since: 0.40
     */
    signals[SIGNAL_PLAYER_RESUMED] =
        g_signal_new ("player-resumed", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 1, G_TYPE_UINT);

    /**
     * LrgRollbackSession::player-disconnected:
     * @self: the session
     * @player: the player that is gone
     * @last_frame: the last frame its input counts for, the same on every
     *   player's session; -1 on a spectator, which gets the empty input
     *   that follows like any other
     *
     * Emitted when @player left or was dropped and the remaining players
     * agree on where its input ends.
     *
     * Since: 0.40
     */
    signals[SIGNAL_PLAYER_DISCONNECTED] =
        g_signal_new ("player-disconnected", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_INT64);

    /**
     * LrgRollbackSession::player-joined:
     * @self: the session
     * @player: the player that takes a vacant slot
     * @first_frame: the first frame its input counts for, the same on
     *   every peer
     *
     * Emitted when the match learns of a late joiner, the joiner's own
     * session included, usually a moment before @first_frame.
     *
     * Since: 0.40
     */
    signals[SIGNAL_PLAYER_JOINED] =
        g_signal_new ("player-joined", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 2, G_TYPE_UINT, G_TYPE_INT64);

    /**
     * LrgRollbackSession::client-disconnected:
     * @self: the session
     * @address: the transport address of the spectator, or of the late
     *   joiner that had not joined yet
     *
     * Emitted when a peer this session serves left, fell silent or fell
     * too far behind. Add or admit it again to let it back in.
     *
     * Since: 0.40
     */
    signals[SIGNAL_CLIENT_DISCONNECTED] =
        g_signal_new ("client-disconnected", G_TYPE_FROM_CLASS (klass), G_SIGNAL_RUN_LAST,
                      0, NULL, NULL, NULL,
                      G_TYPE_NONE, 1, G_TYPE_UINT);
}

static void
lrg_rollback_session_init (LrgRollbackSession *self)
{
    guint i;
    guint p;

    self->input_delay = 2;
    self->max_rollback = 8;
    self->checksum_interval = 10;
    self->time_sync = TRUE;
    self->timeout_ms = 5000;
    self->notify_ms = 750;
    self->rollback_to = NO_ROLLBACK;
    self->last_checksummed = 0;
    self->latest_checksum_frame = -1;
    self->last_verified = -1;
    self->desync_frame = -1;
    self->local_player = NO_PLAYER;
    self->host = NO_PLAYER;
    self->last_skip = -SYNC_COOLDOWN;
    self->nonce = g_random_int ();    /* names this session; not simulated */
    self->next_transfer = 1;
    self->empty = lrg_input_snapshot_new ();
    self->packet = lrg_state_buffer_new ();
    self->block = lrg_state_buffer_new ();
    self->clients = g_ptr_array_new_with_free_func ((GDestroyNotify) client_free);
    self->history = g_byte_array_new ();
    self->history_offsets = g_array_new (FALSE, FALSE, sizeof (guint32));
    self->players = g_new0 (Player, LRG_SIMULATION_MAX_PLAYERS);
    self->records = g_new0 (FrameRecord, INPUT_RING);

    for (i = 0; i < INPUT_RING; i++)
        self->records[i].frame = -1;
    for (i = 0; i < CHECKSUM_RING; i++)
        self->local_sums[i].frame = -1;
    for (p = 0; p < LRG_SIMULATION_MAX_PLAYERS; p++)
    {
        self->players[p].vacant_from = -1;
        self->players[p].confirmed = -1;
        self->players[p].link.ping = -1.0;
        for (i = 0; i < INPUT_RING; i++)
            self->players[p].slots[i].frame = -1;
        for (i = 0; i < CHECKSUM_RING; i++)
            self->players[p].sums[i].frame = -1;
    }
}

static LrgRollbackSession *
session_new (LrgSimulation        *simulation,
             LrgRollbackTransport *transport,
             Role                  role,
             guint                 local_player,
             guint                 host)
{
    LrgRollbackSession *self;

    self = g_object_new (LRG_TYPE_ROLLBACK_SESSION, NULL);
    self->simulation = g_object_ref (simulation);
    self->transport = g_object_ref (transport);
    self->role = role;
    self->mesh = role == ROLE_PLAYER;
    self->local_player = local_player;
    self->host = host;
    self->n_players = lrg_simulation_get_n_players (simulation);
    return self;
}

LrgRollbackSession *
lrg_rollback_session_new (LrgSimulation        *simulation,
                          LrgRollbackTransport *transport,
                          guint                 local_player)
{
    g_return_val_if_fail (LRG_IS_SIMULATION (simulation), NULL);
    g_return_val_if_fail (LRG_IS_ROLLBACK_TRANSPORT (transport), NULL);
    g_return_val_if_fail (local_player < lrg_simulation_get_n_players (simulation), NULL);

    return session_new (simulation, transport, ROLE_PLAYER, local_player, NO_PLAYER);
}

LrgRollbackSession *
lrg_rollback_session_new_spectator (LrgSimulation        *simulation,
                                    LrgRollbackTransport *transport,
                                    guint                 host)
{
    g_return_val_if_fail (LRG_IS_SIMULATION (simulation), NULL);
    g_return_val_if_fail (LRG_IS_ROLLBACK_TRANSPORT (transport), NULL);
    g_return_val_if_fail (host < lrg_simulation_get_n_players (simulation), NULL);

    return session_new (simulation, transport, ROLE_SPECTATOR, NO_PLAYER, host);
}

LrgRollbackSession *
lrg_rollback_session_new_joiner (LrgSimulation        *simulation,
                                 LrgRollbackTransport *transport,
                                 guint                 local_player,
                                 guint                 host)
{
    g_return_val_if_fail (LRG_IS_SIMULATION (simulation), NULL);
    g_return_val_if_fail (LRG_IS_ROLLBACK_TRANSPORT (transport), NULL);
    g_return_val_if_fail (local_player < lrg_simulation_get_n_players (simulation), NULL);
    g_return_val_if_fail (host < lrg_simulation_get_n_players (simulation), NULL);
    g_return_val_if_fail (host != local_player, NULL);

    return session_new (simulation, transport, ROLE_JOINER, local_player, host);
}

LrgSimulation *
lrg_rollback_session_get_simulation (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), NULL);
    return self->simulation;
}

void
lrg_rollback_session_set_input_delay (LrgRollbackSession *self,
                                      guint               frames)
{
    g_return_if_fail (LRG_IS_ROLLBACK_SESSION (self));
    g_return_if_fail (frames <= LRG_ROLLBACK_MAX_INPUT_DELAY);
    g_return_if_fail (!self->started);

    self->input_delay = frames;
}

guint
lrg_rollback_session_get_input_delay (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), 0);
    return self->input_delay;
}

void
lrg_rollback_session_set_max_rollback (LrgRollbackSession *self,
                                       guint               frames)
{
    g_return_if_fail (LRG_IS_ROLLBACK_SESSION (self));
    g_return_if_fail (frames >= 1 && frames <= LRG_ROLLBACK_MAX_FRAMES);

    self->max_rollback = frames;
}

guint
lrg_rollback_session_get_max_rollback (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), 0);
    return self->max_rollback;
}

void
lrg_rollback_session_set_checksum_interval (LrgRollbackSession *self,
                                            guint               frames)
{
    g_return_if_fail (LRG_IS_ROLLBACK_SESSION (self));
    g_return_if_fail (!self->started);

    self->checksum_interval = frames;
}

void
lrg_rollback_session_set_player_vacant (LrgRollbackSession *self,
                                        guint               player,
                                        gboolean            vacant)
{
    g_return_if_fail (LRG_IS_ROLLBACK_SESSION (self));
    g_return_if_fail (self->role == ROLE_PLAYER);
    g_return_if_fail (player < self->n_players && player != self->local_player);
    g_return_if_fail (!self->started);

    self->players[player].dropped = vacant;
}

void
lrg_rollback_session_set_time_sync (LrgRollbackSession *self,
                                    gboolean            enabled)
{
    g_return_if_fail (LRG_IS_ROLLBACK_SESSION (self));
    self->time_sync = enabled != FALSE;
}

gboolean
lrg_rollback_session_get_time_sync (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), FALSE);
    return self->time_sync;
}

void
lrg_rollback_session_set_disconnect_timeout (LrgRollbackSession *self,
                                             guint               timeout_ms,
                                             guint               notify_ms)
{
    g_return_if_fail (LRG_IS_ROLLBACK_SESSION (self));

    self->timeout_ms = timeout_ms;
    self->notify_ms = notify_ms;
}

guint
lrg_rollback_session_get_disconnect_timeout (LrgRollbackSession *self,
                                             guint              *notify_ms)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), 0);

    if (notify_ms != NULL)
        *notify_ms = self->notify_ms;
    return self->timeout_ms;
}

void
lrg_rollback_session_set_time_func (LrgRollbackSession  *self,
                                    LrgRollbackTimeFunc  func,
                                    gpointer             user_data,
                                    GDestroyNotify       destroy)
{
    g_return_if_fail (LRG_IS_ROLLBACK_SESSION (self));

    if (self->time_destroy != NULL)
        self->time_destroy (self->time_data);
    self->time_func = func;
    self->time_data = user_data;
    self->time_destroy = destroy;
}

/* ==========================================================================
 * Small helpers
 * ========================================================================== */

static gint64
now_ms (LrgRollbackSession *self)
{
    gint64 now = self->time_func != NULL ? self->time_func (self->time_data)
                                         : g_get_monotonic_time ();

    return now / 1000;
}

static void
set_state (LrgRollbackSession *self,
           LrgRollbackState    state)
{
    if (self->state == state || self->state == LRG_ROLLBACK_STATE_DISCONNECTED)
        return;
    self->state = state;
    g_signal_emit (self, signals[SIGNAL_STATE_CHANGED], 0, state);
}

/*
 * end_session:
 *
 * The session is over for this peer; every later call reports @error
 * (taken).
 */
static void
end_session (LrgRollbackSession *self,
             GError             *error)
{
    if (self->over != NULL)
    {
        g_error_free (error);
        return;
    }
    lrg_log_debug ("Rollback session over: %s", error->message);
    self->over = error;
    set_state (self, LRG_ROLLBACK_STATE_DISCONNECTED);
}

static gboolean
report_over (LrgRollbackSession  *self,
             GError             **error)
{
    if (self->over == NULL)
        return FALSE;
    if (error != NULL)
        *error = g_error_copy (self->over);
    return TRUE;
}

/* Another player that takes part in the match */
static gboolean
is_live_peer (LrgRollbackSession *self,
              guint               player)
{
    return player < self->n_players && player != self->local_player &&
           !self->players[player].dropped;
}

static guint
find_host (LrgRollbackSession *self)
{
    guint p;

    for (p = 0; p < self->n_players; p++)
    {
        if (p == self->local_player || !self->players[p].dropped)
            return p;
    }
    return NO_PLAYER;
}

/* ==========================================================================
 * Input bookkeeping
 * ========================================================================== */

/* An input somebody gave, or NULL */
static const LrgInputSnapshot *
real_input (LrgRollbackSession *self,
            guint               player,
            gint64              frame)
{
    const InputSlot *slot;

    if (frame < 0)
        return NULL;
    slot = &self->players[player].slots[frame % INPUT_RING];
    return slot->frame == frame ? slot->input : NULL;
}

static const LrgInputSnapshot *
known_input (LrgRollbackSession *self,
             guint               player,
             gint64              frame)
{
    const Player *state = &self->players[player];

    /* Nobody plays the slot: known to be empty */
    if (frame >= 0 && state->vacant_from >= 0 &&
        frame >= state->vacant_from && frame < state->start)
        return self->empty;
    return real_input (self, player, frame);
}

/*
 * extend_confirmed:
 *
 * Extends the contiguous run of known inputs, stepping over a vacancy at
 * once (it may have no end).
 */
static void
extend_confirmed (LrgRollbackSession *self,
                  guint               player)
{
    Player *state = &self->players[player];

    while (state->confirmed < FOREVER)
    {
        gint64 next = state->confirmed + 1;

        if (state->vacant_from >= 0 && next >= state->vacant_from && next < state->start)
            state->confirmed = state->start - 1;
        else if (real_input (self, player, next) != NULL)
            state->confirmed = next;
        else
            break;
    }
}

static void
store_input (LrgRollbackSession     *self,
             guint                   player,
             gint64                  frame,
             const LrgInputSnapshot *input)
{
    InputSlot *slot = &self->players[player].slots[frame % INPUT_RING];

    slot->frame = frame;
    if (slot->input == NULL)
        slot->input = lrg_input_snapshot_copy (input);
    else
        lrg_input_snapshot_assign (slot->input, input);

    extend_confirmed (self, player);
}

/*
 * check_prediction:
 *
 * Notes a rollback if @frame was simulated with other input than the one
 * now known.
 */
static void
check_prediction (LrgRollbackSession     *self,
                  guint                   player,
                  gint64                  frame,
                  const LrgInputSnapshot *input)
{
    const FrameRecord *record = &self->records[frame % INPUT_RING];

    if (frame < self->frame && record->frame == frame &&
        !lrg_input_snapshot_equal (record->used[player], input))
        self->rollback_to = MIN (self->rollback_to, frame);
}

/*
 * accept_input:
 *
 * One input from the network: kept if it is new and near enough that the
 * ring neither wraps over what is still missing nor over what is still to
 * be simulated.
 */
static void
accept_input (LrgRollbackSession     *self,
              guint                   player,
              gint64                  frame,
              const LrgInputSnapshot *input)
{
    Player *state = &self->players[player];

    if (frame <= state->confirmed || known_input (self, player, frame) != NULL ||
        frame - state->confirmed >= INPUT_RING / 2 ||
        frame - self->frame >= INPUT_RING / 2)
        return;
    /* Our own input is ours, except what the slot's last player gave */
    if (player == self->local_player && self->mesh && frame >= state->start)
        return;

    store_input (self, player, frame, input);
    check_prediction (self, player, frame, input);
}

/*
 * input_for_frame:
 *
 * The real input when known, otherwise the prediction: the player's last
 * confirmed input repeated (held buttons stay held, nothing is re-pressed).
 */
static const LrgInputSnapshot *
input_for_frame (LrgRollbackSession *self,
                 guint               player,
                 gint64              frame)
{
    const LrgInputSnapshot *input;

    input = known_input (self, player, frame);
    if (input != NULL)
        return input;
    input = known_input (self, player, self->players[player].confirmed);
    return input != NULL ? input : self->empty;
}

/*
 * ensure_started:
 *
 * The first input-delay frames have no input on any peer: every peer
 * treats them as known and empty, so nobody waits for them. Vacant slots
 * are empty for good.
 */
static void
ensure_started (LrgRollbackSession *self)
{
    guint p;
    gint64 f;

    if (self->started || self->role != ROLE_PLAYER)
        return;
    self->started = TRUE;

    for (p = 0; p < self->n_players; p++)
    {
        Player *state = &self->players[p];

        if (state->dropped)
        {
            state->vacant_from = 0;
            state->start = G_MAXINT64;
            state->confirmed = FOREVER;
            continue;
        }
        for (f = 0; f < (gint64) self->input_delay; f++)
            store_input (self, p, f, self->empty);
        state->acked = (gint64) self->input_delay - 1;
        state->reported = 0;
    }
}

static gint64
min_confirmed (LrgRollbackSession *self)
{
    gint64 result = G_MAXINT64;
    guint p;

    for (p = 0; p < self->n_players; p++)
        result = MIN (result, self->players[p].confirmed);
    return result;
}

/* The number of simulated frames whose state can no longer change */
static gint64
final_frames (LrgRollbackSession *self)
{
    return MIN (min_confirmed (self) + 1, self->frame);
}

/* For LrgMatchBroadcast */

gint64
_lrg_rollback_session_get_final_frames (LrgRollbackSession *self)
{
    return self->started ? final_frames (self) : 0;
}

GBytes *
_lrg_rollback_session_get_state_at (LrgRollbackSession *self,
                                    gint64              frame)
{
    const FrameRecord *record;

    if (frame < 0 || frame > self->frame)
        return NULL;
    if (frame == self->frame)
        return lrg_simulation_save_bytes (self->simulation);
    record = &self->records[frame % INPUT_RING];
    return record->frame == frame && record->state != NULL ? g_bytes_ref (record->state) : NULL;
}

gboolean
_lrg_rollback_session_write_input (LrgRollbackSession *self,
                                   gint64              frame,
                                   guint               player,
                                   LrgStateBuffer     *buffer)
{
    const LrgInputSnapshot *input;

    if (frame <= self->frame - INPUT_RING)
        return FALSE;
    input = known_input (self, player, frame);
    lrg_input_snapshot_write (input != NULL ? input : self->empty, buffer);
    return TRUE;
}

/* ==========================================================================
 * Simulation
 * ========================================================================== */

/*
 * simulate_frame:
 *
 * Saves the state before @frame, picks every player's input (real or
 * predicted), remembers it and steps the simulation.
 */
static void
simulate_frame (LrgRollbackSession *self,
                gint64              frame)
{
    FrameRecord *record = &self->records[frame % INPUT_RING];
    guint p;

    record->frame = frame;
    g_clear_pointer (&record->state, g_bytes_unref);
    record->state = lrg_simulation_save_bytes (self->simulation);

    for (p = 0; p < self->n_players; p++)
    {
        const LrgInputSnapshot *input = input_for_frame (self, p, frame);

        if (record->used[p] == NULL)
            record->used[p] = lrg_input_snapshot_copy (input);
        else
            lrg_input_snapshot_assign (record->used[p], input);
    }

    lrg_simulation_step (self->simulation, record->used, self->n_players);
}

/*
 * apply_rollback:
 *
 * Loads the state before the earliest mispredicted frame and simulates
 * forward to the present with the inputs now known.
 */
static gboolean
apply_rollback (LrgRollbackSession  *self,
                GError             **error)
{
    FrameRecord *record;
    gint64 target;
    gint64 f;

    if (self->rollback_to >= self->frame)
    {
        self->rollback_to = NO_ROLLBACK;
        return TRUE;
    }

    target = self->rollback_to;
    self->rollback_to = NO_ROLLBACK;
    record = &self->records[target % INPUT_RING];
    if (record->frame != target || record->state == NULL)
    {
        g_set_error (error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_FAILED,
                     "Cannot roll back to frame %" G_GINT64_FORMAT ": state no longer kept",
                     target);
        return FALSE;
    }

    if (!lrg_simulation_load_bytes (self->simulation, record->state, error))
        return FALSE;

    for (f = target; f < self->frame; f++)
    {
        simulate_frame (self, f);
        self->resimulated++;
    }
    self->rollbacks++;
    return TRUE;
}

/* ==========================================================================
 * Desync detection
 * ========================================================================== */

static void
compare_checksum (LrgRollbackSession *self,
                  guint               peer,
                  ChecksumSlot       *remote)
{
    const ChecksumSlot *local;

    if (remote->compared || remote->frame < 0)
        return;
    local = &self->local_sums[(remote->frame / MAX (self->checksum_interval, 1)) % CHECKSUM_RING];
    if (local->frame != remote->frame)
        return;

    remote->compared = TRUE;
    if (local->checksum == remote->checksum)
    {
        self->last_verified = MAX (self->last_verified, remote->frame);
        return;
    }

    if (self->desync_frame < 0 || remote->frame < self->desync_frame)
        self->desync_frame = remote->frame;
    lrg_log_debug ("Desync with player %u at frame %" G_GINT64_FORMAT, peer, remote->frame);
    g_signal_emit (self, signals[SIGNAL_DESYNC], 0, remote->frame, peer,
                   local->checksum, remote->checksum);
}

/* A checksum @peer sent */
static void
accept_checksum (LrgRollbackSession *self,
                 guint               peer,
                 gint64              frame,
                 guint64             checksum)
{
    ChecksumSlot *slot;

    if (frame <= 0 || self->checksum_interval == 0 || frame % self->checksum_interval != 0)
        return;
    slot = &self->players[peer].sums[(frame / self->checksum_interval) % CHECKSUM_RING];
    if (slot->frame == frame)
        return;
    slot->frame = frame;
    slot->checksum = checksum;
    slot->compared = FALSE;
    compare_checksum (self, peer, slot);
}

/*
 * update_checksums:
 *
 * Checksums every interval-th state that can no longer change: state
 * after F frames is final once every input of frames below F is known.
 */
static void
update_checksums (LrgRollbackSession *self)
{
    gint64 final_limit;
    gint64 next;
    guint p;

    if (self->checksum_interval == 0)
        return;

    final_limit = final_frames (self);
    for (next = self->last_checksummed + self->checksum_interval;
         next <= final_limit;
         next += self->checksum_interval)
    {
        ChecksumSlot *slot;
        guint64 checksum;

        if (next == self->frame)
            checksum = lrg_simulation_checksum (self->simulation);
        else
        {
            const FrameRecord *record = &self->records[next % INPUT_RING];
            gconstpointer data;
            gsize size;

            if (record->frame != next || record->state == NULL)
                break;
            data = g_bytes_get_data (record->state, &size);
            checksum = lrg_state_hash_data (data, size, 0);
        }

        slot = &self->local_sums[(next / self->checksum_interval) % CHECKSUM_RING];
        slot->frame = next;
        slot->checksum = checksum;
        self->last_checksummed = next;
        self->latest_checksum_frame = next;
        self->latest_checksum = checksum;

        for (p = 0; p < self->n_players; p++)
        {
            if (p != self->local_player)
                compare_checksum (self, p,
                                  &self->players[p].sums[(next / self->checksum_interval) % CHECKSUM_RING]);
        }
    }
}

/* ==========================================================================
 * Clients: what a host keeps for spectators and late joiners
 * ========================================================================== */

static Client *
find_client (LrgRollbackSession *self,
             guint               address)
{
    guint i;

    for (i = 0; i < self->clients->len; i++)
    {
        Client *client = g_ptr_array_index (self->clients, i);

        if (client->address == address)
            return client;
    }
    return NULL;
}

/*
 * remove_client:
 *
 * Forgets a client and says so, unless it became a player.
 */
static void
remove_client (LrgRollbackSession *self,
               Client             *client,
               gboolean            emit)
{
    guint address = client->address;

    emit = emit && !client->joined;
    g_ptr_array_remove (self->clients, client);
    if (emit)
        g_signal_emit (self, signals[SIGNAL_CLIENT_DISCONNECTED], 0, address);
}

static void
reset_client (Client *client)
{
    client->phase = PHASE_REQUEST;
    client->transfer = 0;
    g_clear_pointer (&client->state, g_bytes_unref);
    client->fragments_acked = 0;
    client->fragment_mask = 0;
    client->cursor = 0;
    client->units_acked = 0;
    client->frame = 0;
}

/*
 * update_history:
 *
 * Appends the inputs of newly final frames and drops what every client
 * has. Nothing is kept while no client needs it.
 */
static void
update_history (LrgRollbackSession *self)
{
    gint64 final_limit = final_frames (self);
    gint64 needed = G_MAXINT64;
    guint i;
    guint p;

    for (i = 0; i < self->clients->len; i++)
    {
        const Client *client = g_ptr_array_index (self->clients, i);

        if (client->transfer != 0)
            needed = MIN (needed, client->units_acked);
    }
    if (needed == G_MAXINT64)
    {
        g_byte_array_set_size (self->history, 0);
        g_array_set_size (self->history_offsets, 0);
        self->history_frame = final_limit;
        self->history_base = final_limit * self->n_players;
        return;
    }

    for (; self->history_frame < final_limit; self->history_frame++)
    {
        for (p = 0; p < self->n_players; p++)
        {
            const LrgInputSnapshot *input = known_input (self, p, self->history_frame);
            guint32 offset = self->history->len;
            const guint8 *data;
            gsize size;

            lrg_state_buffer_reset (self->block);
            lrg_input_snapshot_write (input != NULL ? input : self->empty, self->block);
            data = lrg_state_buffer_get_data (self->block, &size);
            g_array_append_val (self->history_offsets, offset);
            g_byte_array_append (self->history, data, (guint) size);
        }
    }

    /* Trim in large steps: every trim moves the rest */
    if (needed - self->history_base > (gint64) MAX (self->history_offsets->len / 2, 256u))
    {
        guint n_units = (guint) MIN (needed - self->history_base,
                                     (gint64) self->history_offsets->len);
        guint32 n_bytes = n_units < self->history_offsets->len
                              ? g_array_index (self->history_offsets, guint32, n_units)
                              : self->history->len;

        if (n_bytes > 0)
            g_byte_array_remove_range (self->history, 0, n_bytes);
        g_array_remove_range (self->history_offsets, 0, n_units);
        for (i = 0; i < self->history_offsets->len; i++)
            g_array_index (self->history_offsets, guint32, i) -= n_bytes;
        self->history_base += n_units;
    }
}

/*
 * take_client_state:
 *
 * Gives a client the newest final state. update_history() has run, so the
 * history goes on exactly from there.
 */
static gboolean
take_client_state (LrgRollbackSession *self,
                   Client             *client)
{
    gint64 frame = final_frames (self);
    gconstpointer data;
    gsize size;

    if (frame == self->frame)
        client->state = lrg_simulation_save_bytes (self->simulation);
    else
    {
        const FrameRecord *record = &self->records[frame % INPUT_RING];

        if (record->frame != frame || record->state == NULL)
            return FALSE;
        client->state = g_bytes_ref (record->state);
    }

    data = g_bytes_get_data (client->state, &size);
    if (size == 0 || size > LRG_ROLLBACK_MAX_STATE_SIZE)
    {
        lrg_log_debug ("A state of %" G_GSIZE_FORMAT " bytes cannot be sent", size);
        return FALSE;
    }
    client->state_hash = lrg_state_hash_data (data, size, 0);
    client->state_frame = frame;
    client->units_acked = frame * self->n_players;
    client->frame = frame;
    client->transfer = self->next_transfer++;
    if (self->next_transfer == 0)
        self->next_transfer = 1;
    return TRUE;
}

/* ==========================================================================
 * Membership
 * ========================================================================== */

/* How much of @player's input this peer holds, as told to the others */
static gint64
held_input (LrgRollbackSession *self,
            guint               player)
{
    const Player *state = &self->players[player];

    if (state->confirmed >= FOREVER)
        return state->vacant_from - 1;
    return state->confirmed;
}

/*
 * reset_occupant:
 *
 * Forgets what belonged to the peer that played a slot before.
 */
static void
reset_occupant (LrgRollbackSession *self,
                Player             *state)
{
    guint i;

    memset (&state->link, 0, sizeof (state->link));
    state->link.ping = -1.0;
    state->link.heard = TRUE;
    state->link.last_heard = now_ms (self);
    state->acked = state->start - 1;
    state->reported = self->frame;
    state->catching_up = TRUE;
    state->local_advantage = 0.0f;
    state->remote_advantage = 0.0f;
    state->notify = FALSE;
    state->has_table = FALSE;
    for (i = 0; i < CHECKSUM_RING; i++)
        state->sums[i].frame = -1;
}

/*
 * vacate:
 *
 * The slot's input ends at @cut: frames simulated past it with a
 * prediction are wrong unless they predicted nothing.
 */
static void
vacate (LrgRollbackSession *self,
        guint               player,
        gint64              cut,
        gint64              start)
{
    Player *state = &self->players[player];
    gint64 f;

    state->vacant_from = cut + 1;
    state->start = start;
    for (f = MAX (cut + 1, self->frame - INPUT_RING + 1); f < MIN (self->frame, start); f++)
        check_prediction (self, player, f, self->empty);
    extend_confirmed (self, player);
}

/*
 * drop_player:
 *
 * Stops listening to a player. Where its input ends is agreed on later, in
 * resolve_drops().
 */
static void
drop_player (LrgRollbackSession *self,
             guint               player)
{
    Player *state = &self->players[player];
    Client *client;
    gint64 f;
    guint i;

    if (state->dropped)
        return;
    lrg_log_debug ("Dropping player %u, input held up to frame %" G_GINT64_FORMAT,
                   player, state->confirmed);

    /* A slot that was vacant before keeps those frames as empty input: the
     * marks are for the vacancy that begins now */
    if (state->vacant_from >= 0)
    {
        for (f = MAX (state->vacant_from, state->start - INPUT_RING / 2); f < state->start; f++)
        {
            if (real_input (self, player, f) == NULL)
                store_input (self, player, f, self->empty);
        }
    }
    state->dropped = TRUE;
    state->vacant_from = -1;
    state->notify = TRUE;

    /* Its checksums may rest on input of another lost player that only it
     * had, and that does not count now: no evidence of a desync */
    for (i = 0; i < CHECKSUM_RING; i++)
        state->sums[i].frame = -1;

    client = find_client (self, player);
    if (client != NULL)
        remove_client (self, client, FALSE);
}

/*
 * adopt_player:
 *
 * The host gave a vacant slot to a new player, whose input counts from
 * @start on.
 */
static void
adopt_player (LrgRollbackSession *self,
              guint               player,
              guint8              epoch,
              gint64              cut,
              gint64              start)
{
    Player *state = &self->players[player];

    state->epoch = epoch;
    state->dropped = FALSE;
    if (state->confirmed >= cut)
        state->confirmed = cut;       /* it may have been empty for good */
    vacate (self, player, cut, start);
    reset_occupant (self, state);
    lrg_log_debug ("Player %u joins at frame %" G_GINT64_FORMAT, player, start);
    g_signal_emit (self, signals[SIGNAL_PLAYER_JOINED], 0, player, start);
}

/*
 * tables_agree:
 *
 * Whether every live peer last reported the membership this peer has.
 */
static gboolean
tables_agree (LrgRollbackSession *self)
{
    guint p;
    guint q;

    for (q = 0; q < self->n_players; q++)
    {
        const Player *peer = &self->players[q];

        if (!is_live_peer (self, q))
            continue;
        if (!peer->has_table)
            return FALSE;
        for (p = 0; p < self->n_players; p++)
        {
            gboolean dropped = (peer->table[p].flags & ENTRY_DROPPED) != 0;

            if (peer->table[p].epoch != self->players[p].epoch ||
                dropped != self->players[p].dropped)
                return FALSE;
        }
    }
    return TRUE;
}

/*
 * resolve_drops:
 *
 * Settles where the input of dropped players ends, once everybody left
 * agrees on who they are and this peer holds as much of it as anybody.
 */
static void
resolve_drops (LrgRollbackSession *self)
{
    guint p;
    guint q;

    for (p = 0; p < self->n_players; p++)
    {
        Player *state = &self->players[p];
        gint64 cut;

        if (!state->dropped || state->vacant_from >= 0)
            continue;
        if (!tables_agree (self))
            return;

        cut = state->confirmed;
        for (q = 0; q < self->n_players; q++)
        {
            if (is_live_peer (self, q))
                cut = MAX (cut, self->players[q].table[p].confirmed);
        }
        if (cut > state->confirmed)
            continue;     /* a peer sends us the rest */

        vacate (self, p, cut, G_MAXINT64);
        g_signal_emit (self, signals[SIGNAL_PLAYER_DISCONNECTED], 0, p, cut);
    }
}

/*
 * admit_joiners:
 *
 * Gives late joiners that have caught up their start frame: beyond every
 * frame our own input is known for (see the top of this file), with time
 * for the news to reach them and their first input to reach everybody.
 */
static void
admit_joiners (LrgRollbackSession *self)
{
    guint i;

    for (i = 0; i < self->clients->len; i++)
    {
        Client *client = g_ptr_array_index (self->clients, i);
        Player *state;
        guint32 nonce = client->link.nonce;
        gint64 start;
        gint64 behind;

        if (!client->joiner || client->joined || client->phase != PHASE_STREAMING)
            continue;
        state = &self->players[client->address];
        if (!state->dropped || state->vacant_from < 0 || state->epoch == G_MAXUINT8 ||
            !tables_agree (self))
            continue;
        if (final_frames (self) - client->frame > JOIN_CAUGHT_UP)
            continue;

        behind = MAX (self->frame - client->frame, 0);
        start = self->frame + 2 * (gint64) self->input_delay + 1 + behind + JOIN_MARGIN;
        client->joined = TRUE;
        adopt_player (self, client->address, state->epoch + 1, state->vacant_from - 1, start);
        state->link.bound = TRUE;
        state->link.nonce = nonce;
        return;           /* the tables differ now */
    }
}

/* ==========================================================================
 * Packets: writing
 * ========================================================================== */

static void
begin_packet (LrgRollbackSession *self,
              PacketKind          kind,
              Link               *link,
              guint8              flags)
{
    gint64 now = now_ms (self);
    guint8 epoch = 0;
    guint32 clock = (guint32) now;
    guint32 echo = 0;

    if (self->local_player != NO_PLAYER)
        epoch = self->players[self->local_player].epoch;
    if (self->state == LRG_ROLLBACK_STATE_CATCHING_UP)
        flags |= FLAG_CATCHING_UP;
    /* Its clock as it is now, so that it can take the difference */
    if (link != NULL && link->remote_time != 0)
        echo = link->remote_time + (guint32) (now - link->remote_time_at);

    lrg_state_buffer_reset (self->packet);
    lrg_state_buffer_write_uint32 (self->packet, PACKET_MAGIC);
    lrg_state_buffer_write_uint8 (self->packet, PACKET_VERSION);
    lrg_state_buffer_write_uint8 (self->packet, (guint8) kind);
    lrg_state_buffer_write_uint8 (self->packet, self->local_player == NO_PLAYER
                                                    ? 0xff : (guint8) self->local_player);
    lrg_state_buffer_write_uint8 (self->packet, epoch);
    lrg_state_buffer_write_uint8 (self->packet, flags);
    lrg_state_buffer_write_uint32 (self->packet, self->nonce);
    lrg_state_buffer_write_uint32 (self->packet, ++self->sequence);
    lrg_state_buffer_write_uint32 (self->packet, clock != 0 ? clock : 1);
    lrg_state_buffer_write_uint32 (self->packet, echo);
}

static void
end_packet (LrgRollbackSession *self,
            guint               address)
{
    g_autoptr(GBytes) bytes = lrg_state_buffer_to_bytes (self->packet);

    lrg_rollback_transport_send (self->transport, address, bytes);
}

static void
write_table (LrgRollbackSession *self)
{
    guint p;

    lrg_state_buffer_write_uint8 (self->packet, (guint8) self->n_players);
    for (p = 0; p < self->n_players; p++)
    {
        const Player *state = &self->players[p];
        guint8 flags = 0;

        if (state->dropped)
            flags |= ENTRY_DROPPED;
        if (state->dropped && state->vacant_from >= 0)
            flags |= ENTRY_FINAL;
        if (state->dropped || state->epoch > 0)
            flags |= ENTRY_EXTENDED;

        lrg_state_buffer_write_uint8 (self->packet, flags);
        lrg_state_buffer_write_int64 (self->packet, held_input (self, p));
        if ((flags & ENTRY_EXTENDED) != 0)
        {
            lrg_state_buffer_write_uint8 (self->packet, state->epoch);
            lrg_state_buffer_write_int64 (self->packet, state->start);
            lrg_state_buffer_write_int64 (self->packet, state->vacant_from - 1);
        }
    }
}

static gsize
packet_room (LrgRollbackSession *self)
{
    gsize size = lrg_state_buffer_get_size (self->packet);

    return size < LRG_ROLLBACK_MAX_PACKET ? LRG_ROLLBACK_MAX_PACKET - size : 0;
}

/* The bytes of a block besides its inputs: player, first, count, length */
#define BLOCK_OVERHEAD (14u)

/*
 * write_block:
 *
 * One player's inputs from @first up to @last or as many as fit in @room
 * bytes. Returns whether there were any.
 */
static gboolean
write_block (LrgRollbackSession *self,
             guint               player,
             gint64              first,
             gint64              last,
             gsize               room)
{
    const guint8 *data;
    gsize size = 0;
    gint64 f;
    guint count = 0;

    lrg_state_buffer_reset (self->block);
    for (f = first; f <= last && count < PACKET_MAX_INPUTS; f++)
    {
        const LrgInputSnapshot *input = real_input (self, player, f);
        gsize before = size;

        if (input == NULL)
            break;
        lrg_input_snapshot_write (input, self->block);
        size = lrg_state_buffer_get_size (self->block);
        if (size + BLOCK_OVERHEAD > room)
        {
            size = before;
            break;
        }
        count++;
    }
    if (count == 0)
        return FALSE;

    data = lrg_state_buffer_get_data (self->block, NULL);
    lrg_state_buffer_write_uint8 (self->packet, (guint8) player);
    lrg_state_buffer_write_int64 (self->packet, first);
    lrg_state_buffer_write_uint8 (self->packet, (guint8) count);
    lrg_state_buffer_write_data (self->packet, data, size);
    return TRUE;
}

/*
 * send_peer:
 *
 * The regular packet of a player to another one: acks, membership, the
 * inputs of players that are gone which it lacks, and our own inputs it
 * has not acknowledged. Everything is repeated until acknowledged, so a
 * lost datagram costs nothing but latency.
 */
static void
send_peer (LrgRollbackSession *self,
           guint               address,
           guint8              flags)
{
    Player *peer = &self->players[address];
    const Player *own = &self->players[self->local_player];
    gint64 first;
    guint p;

    begin_packet (self, KIND_PEER, &peer->link, flags);
    lrg_state_buffer_write_int64 (self->packet, self->frame);
    lrg_state_buffer_write_int32 (self->packet, (gint32) (peer->local_advantage * 256.0f));
    lrg_state_buffer_write_int64 (self->packet, self->latest_checksum_frame);
    lrg_state_buffer_write_uint64 (self->packet, self->latest_checksum);
    write_table (self);

    if (!peer->dropped)
    {
        for (p = 0; p < self->n_players; p++)
        {
            const Player *state = &self->players[p];
            gint64 last;

            if (!peer->has_table || p == address)
                continue;
            /* Players that are gone, or were before the slot's present one */
            if (state->dropped)
                last = held_input (self, p);
            else if (state->vacant_from >= 0)
                last = state->vacant_from - 1;
            else
                continue;
            if (peer->table[p].confirmed < last)
                write_block (self, p, peer->table[p].confirmed + 1, last, packet_room (self) / 2);
        }

        first = MAX (peer->acked + 1, own->start);
        write_block (self, self->local_player, first, G_MAXINT64, packet_room (self));
    }
    end_packet (self, address);
}

/* What a client has, for its host */
static void
send_client (LrgRollbackSession *self,
             guint8              flags)
{
    ClientPhase phase = PHASE_REQUEST;
    guint64 mask = 0;
    gint64 units = 0;
    guint i;

    if (self->started)
    {
        gint64 next = min_confirmed (self) + 1;

        phase = PHASE_STREAMING;
        units = next * self->n_players;
        for (i = 0; i < self->n_players && self->players[i].confirmed >= next; i++)
            units++;
    }
    else if (self->transfer_data != NULL)
    {
        phase = PHASE_RECEIVING;
        for (i = 0; i < 64 && self->transfer_next + i < self->transfer_pieces; i++)
        {
            if (self->transfer_have[self->transfer_next + i])
                mask |= G_GUINT64_CONSTANT (1) << i;
        }
    }

    begin_packet (self, KIND_CLIENT, &self->players[self->host].link, flags);
    lrg_state_buffer_write_uint8 (self->packet, (guint8) phase);
    lrg_state_buffer_write_uint32 (self->packet, self->transfer);
    lrg_state_buffer_write_uint32 (self->packet, self->transfer_next);
    lrg_state_buffer_write_uint64 (self->packet, mask);
    lrg_state_buffer_write_int64 (self->packet, units);
    lrg_state_buffer_write_int64 (self->packet, self->frame);
    end_packet (self, self->host);
    self->reply = FALSE;
}

/* Some pieces of a client's state that it has not acknowledged */
static void
send_fragments (LrgRollbackSession *self,
                Client             *client)
{
    const guint8 *data;
    gsize size;
    guint32 n_pieces;
    guint32 window;
    guint sent = 0;
    guint tried;

    data = g_bytes_get_data (client->state, &size);
    n_pieces = (guint32) ((size + FRAGMENT_SIZE - 1) / FRAGMENT_SIZE);
    if (client->fragments_acked >= n_pieces)
        return;
    window = MIN (n_pieces - client->fragments_acked, FRAGMENT_WINDOW);

    for (tried = 0; tried < window && sent < FRAGMENTS_PER_POLL; tried++)
    {
        guint32 slot = client->cursor++ % window;
        guint32 piece = client->fragments_acked + slot;
        gsize offset = (gsize) piece * FRAGMENT_SIZE;

        if ((client->fragment_mask & (G_GUINT64_CONSTANT (1) << slot)) != 0)
            continue;

        begin_packet (self, KIND_SNAPSHOT, &client->link, 0);
        lrg_state_buffer_write_uint32 (self->packet, client->link.nonce);
        lrg_state_buffer_write_uint32 (self->packet, client->transfer);
        lrg_state_buffer_write_int64 (self->packet, client->state_frame);
        lrg_state_buffer_write_uint32 (self->packet, (guint32) size);
        lrg_state_buffer_write_uint64 (self->packet, client->state_hash);
        lrg_state_buffer_write_uint8 (self->packet, (guint8) self->input_delay);
        lrg_state_buffer_write_uint32 (self->packet, self->checksum_interval);
        lrg_state_buffer_write_uint8 (self->packet, (guint8) self->n_players);
        lrg_state_buffer_write_uint32 (self->packet, piece);
        lrg_state_buffer_write_data (self->packet, data + offset,
                                     MIN (size - offset, FRAGMENT_SIZE));
        end_packet (self, client->address);
        sent++;
    }
}

/*
 * send_stream:
 *
 * The final inputs a client lacks, in a few datagrams, or one without any
 * so that it knows the match goes on.
 */
static void
send_stream (LrgRollbackSession *self,
             Client             *client,
             guint8              flags)
{
    gint64 end = self->history_base + self->history_offsets->len;
    gint64 unit = MAX (client->units_acked, self->history_base);
    guint n_packets = 0;

    do
    {
        const guint8 *data = NULL;
        guint32 from = 0;
        guint32 to = 0;
        guint count = 0;
        gsize room;

        begin_packet (self, KIND_STREAM, &client->link, flags);
        lrg_state_buffer_write_uint32 (self->packet, client->link.nonce);
        lrg_state_buffer_write_int64 (self->packet, self->frame);
        lrg_state_buffer_write_int64 (self->packet, self->latest_checksum_frame);
        lrg_state_buffer_write_uint64 (self->packet, self->latest_checksum);
        write_table (self);

        room = packet_room (self) - BLOCK_OVERHEAD;
        if (client->phase == PHASE_STREAMING && unit < end)
        {
            from = g_array_index (self->history_offsets, guint32, unit - self->history_base);
            to = from;
            while (unit + count < end && count < PACKET_MAX_INPUTS)
            {
                gint64 next = unit + count + 1 - self->history_base;
                guint32 until = next < (gint64) self->history_offsets->len
                                    ? g_array_index (self->history_offsets, guint32, next)
                                    : self->history->len;

                if (until - from > room)
                    break;
                to = until;
                count++;
            }
            data = self->history->data + from;
        }
        lrg_state_buffer_write_int64 (self->packet, unit);
        lrg_state_buffer_write_uint8 (self->packet, (guint8) count);
        lrg_state_buffer_write_data (self->packet, data, to - from);
        end_packet (self, client->address);
        unit += count;
        n_packets++;
    }
    while (client->phase == PHASE_STREAMING && unit < end && n_packets < STREAM_PACKETS);
}

static void
serve_clients (LrgRollbackSession *self)
{
    guint i;

    for (i = 0; i < self->clients->len; i++)
    {
        Client *client = g_ptr_array_index (self->clients, i);

        if (!client->link.heard)
            continue;
        if (client->transfer == 0 && !take_client_state (self, client))
            continue;
        if (client->phase == PHASE_STREAMING)
            send_stream (self, client, 0);
        else
            send_fragments (self, client);
    }
}

static void
send_packets (LrgRollbackSession *self)
{
    guint p;

    if (!self->mesh)
    {
        send_client (self, 0);
        return;
    }
    for (p = 0; p < self->n_players; p++)
    {
        if (is_live_peer (self, p) || (p != self->local_player && self->players[p].notify))
            send_peer (self, p, 0);
        self->players[p].notify = FALSE;
    }
    if (self->role == ROLE_JOINER && self->reply)
        send_client (self, 0);
    serve_clients (self);
}

/* ==========================================================================
 * Packets: reading
 * ========================================================================== */

/*
 * link_receive:
 *
 * Bookkeeping for a packet from the other end of @link. Returns whether it
 * is the newest one: older ones may still carry input, but their acks and
 * tables are out of date.
 */
static gboolean
link_receive (LrgRollbackSession *self,
              Link               *link,
              const PacketHeader *header)
{
    gint64 now = now_ms (self);

    link->heard = TRUE;
    link->last_heard = now;
    if (!link->bound)
    {
        link->bound = TRUE;
        link->nonce = header->nonce;
        link->sequence = 0;
    }
    if (header->sequence <= link->sequence)
        return FALSE;
    link->sequence = header->sequence;
    link->remote_time = header->time;
    link->remote_time_at = now;
    if (header->echo != 0)
    {
        gint32 sample = (gint32) ((guint32) now - header->echo);

        if (sample >= 0 && sample < 60000)
            link->ping = link->ping < 0.0 ? sample : link->ping + (sample - link->ping) / 8.0;
    }
    return TRUE;
}

static gboolean
read_table (LrgRollbackSession *self,
            LrgStateBuffer     *packet,
            Entry              *table)
{
    guint p;

    if (lrg_state_buffer_read_uint8 (packet) != self->n_players)
        return FALSE;
    for (p = 0; p < self->n_players; p++)
    {
        Entry *entry = &table[p];

        entry->flags = lrg_state_buffer_read_uint8 (packet);
        entry->confirmed = lrg_state_buffer_read_int64 (packet);
        entry->epoch = 0;
        entry->start = 0;
        entry->cut = -1;
        if ((entry->flags & ENTRY_EXTENDED) != 0)
        {
            entry->epoch = lrg_state_buffer_read_uint8 (packet);
            entry->start = lrg_state_buffer_read_int64 (packet);
            entry->cut = lrg_state_buffer_read_int64 (packet);
        }
        if (entry->confirmed < -1 || entry->start < 0 || entry->cut < -2 ||
            (entry->epoch > 0 && entry->start <= entry->cut))
            return FALSE;
    }
    return lrg_state_buffer_check (packet, NULL);
}

/*
 * merge_table:
 *
 * Takes over what the live peer @sender knows and we do not: players that
 * are gone and players that joined.
 */
static void
merge_table (LrgRollbackSession *self,
             guint               sender,
             const Entry        *table)
{
    guint p;

    for (p = 0; p < self->n_players; p++)
    {
        const Entry *entry = &table[p];
        Player *state = &self->players[p];

        if (p != self->local_player && entry->epoch == state->epoch + 1 &&
            entry->start < G_MAXINT64)
            adopt_player (self, p, entry->epoch, MAX (entry->cut, -1), entry->start);
        if (entry->epoch != state->epoch || (entry->flags & ENTRY_DROPPED) == 0)
            continue;
        if (p == self->local_player)
        {
            end_session (self, g_error_new (LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_DISCONNECTED,
                                            "Player %u dropped this peer from the match", sender));
            return;
        }
        drop_player (self, p);
    }
}

/*
 * handle_peer:
 *
 * A player's regular packet.
 */
static void
handle_peer (LrgRollbackSession *self,
             guint               sender,
             const PacketHeader *header,
             LrgStateBuffer     *packet)
{
    g_autoptr(LrgInputSnapshot) input = NULL;
    Player *peer;
    Entry table[LRG_SIMULATION_MAX_PLAYERS];
    gint64 sender_frame;
    gint64 checksum_frame;
    guint64 checksum;
    gint32 advantage;
    gboolean newest;

    if (!self->mesh || sender >= self->n_players || sender == self->local_player)
        return;
    peer = &self->players[sender];
    if (peer->epoch != header->epoch)
        return;
    if (peer->dropped)
    {
        peer->notify = TRUE;     /* it may not know yet */
        return;
    }
    if (peer->link.bound && peer->link.nonce != header->nonce)
        return;

    sender_frame = lrg_state_buffer_read_int64 (packet);
    advantage = lrg_state_buffer_read_int32 (packet);
    checksum_frame = lrg_state_buffer_read_int64 (packet);
    checksum = lrg_state_buffer_read_uint64 (packet);
    if (!read_table (self, packet, table))
        return;
    /* It speaks to whoever had this slot before us */
    if (table[self->local_player].epoch != self->players[self->local_player].epoch)
        return;

    newest = link_receive (self, &peer->link, header);
    if (newest)
    {
        gfloat ahead = CLAMP ((gfloat) (self->frame - sender_frame),
                              -SYNC_MAX_ADVANTAGE, SYNC_MAX_ADVANTAGE);

        peer->reported = MAX (peer->reported, sender_frame);
        peer->catching_up = (header->flags & FLAG_CATCHING_UP) != 0;
        peer->local_advantage += (ahead - peer->local_advantage) / SYNC_SMOOTHING;
        peer->remote_advantage = CLAMP ((gfloat) advantage / 256.0f,
                                        -SYNC_MAX_ADVANTAGE, SYNC_MAX_ADVANTAGE);
        accept_checksum (self, sender, checksum_frame, checksum);
    }

    /* Inputs, its own and those it passes on. They come before its table:
     * what a leaving player sent last still counts. */
    input = lrg_input_snapshot_new ();
    while (lrg_state_buffer_get_remaining (packet) > 0)
    {
        g_autoptr(LrgStateBuffer) inputs = NULL;
        g_autoptr(GBytes) block = NULL;
        guint player = lrg_state_buffer_read_uint8 (packet);
        gint64 first = lrg_state_buffer_read_int64 (packet);
        guint count = lrg_state_buffer_read_uint8 (packet);
        guint i;

        block = lrg_state_buffer_read_data (packet);
        if (block == NULL || player >= self->n_players || first < 0 ||
            first > G_MAXINT64 / 2)
            break;
        inputs = lrg_state_buffer_new_from_bytes (block);
        for (i = 0; i < count; i++)
        {
            if (!lrg_input_snapshot_read (input, inputs))
                break;
            accept_input (self, player, first + i, input);
        }
    }

    if (newest)
    {
        memcpy (peer->table, table, sizeof (table));
        peer->has_table = TRUE;
        peer->acked = table[self->local_player].confirmed;
        merge_table (self, sender, table);
        if ((header->flags & FLAG_LEAVING) != 0 && self->over == NULL)
            drop_player (self, sender);
    }
}

/*
 * handle_client:
 *
 * A spectator or late joiner says what it has.
 */
static void
handle_client (LrgRollbackSession *self,
               guint               address,
               const PacketHeader *header,
               LrgStateBuffer     *packet)
{
    Client *client;
    guint phase;
    guint32 transfer;
    guint32 next;
    guint64 mask;
    gint64 units;
    gint64 frame;

    client = find_client (self, address);
    if (client == NULL)
        return;

    phase = lrg_state_buffer_read_uint8 (packet);
    transfer = lrg_state_buffer_read_uint32 (packet);
    next = lrg_state_buffer_read_uint32 (packet);
    mask = lrg_state_buffer_read_uint64 (packet);
    units = lrg_state_buffer_read_int64 (packet);
    frame = lrg_state_buffer_read_int64 (packet);
    if (!lrg_state_buffer_check (packet, NULL) || phase > PHASE_STREAMING)
        return;

    /* Another session at the same address: it starts over, unless it was
     * admitted already, which is then for the timeout to end */
    if (client->link.bound && client->link.nonce != header->nonce)
    {
        guint32 old_nonce = client->link.nonce;

        if (header->nonce == client->link.old_nonce || client->joined)
            return;
        reset_client (client);
        memset (&client->link, 0, sizeof (client->link));
        client->link.ping = -1.0;
        client->link.old_nonce = old_nonce;
    }
    if (!link_receive (self, &client->link, header))
        return;

    if ((header->flags & FLAG_LEAVING) != 0)
    {
        if (client->joined)
            drop_player (self, address);
        else
            remove_client (self, client, TRUE);
        return;
    }
    if (phase == PHASE_REQUEST || transfer != client->transfer)
        return;

    client->phase = MAX (client->phase, (ClientPhase) phase);
    if (phase == PHASE_RECEIVING)
    {
        client->fragments_acked = next;
        client->fragment_mask = mask;
        return;
    }
    g_clear_pointer (&client->state, g_bytes_unref);
    client->units_acked = CLAMP (units, client->units_acked,
                                 self->history_frame * (gint64) self->n_players);
    client->frame = CLAMP (frame, client->frame, self->frame);

    /* A new player that has everything before its start is no client */
    if (client->joined && units >= self->players[address].start * self->n_players)
        remove_client (self, client, FALSE);
}

/*
 * handle_snapshot:
 *
 * A piece of the host's state.
 */
static void
handle_snapshot (LrgRollbackSession *self,
                 LrgStateBuffer     *packet)
{
    g_autoptr(GBytes) piece = NULL;
    guint32 transfer = lrg_state_buffer_read_uint32 (packet);
    gint64 frame = lrg_state_buffer_read_int64 (packet);
    guint32 size = lrg_state_buffer_read_uint32 (packet);
    guint64 hash = lrg_state_buffer_read_uint64 (packet);
    guint delay = lrg_state_buffer_read_uint8 (packet);
    guint32 interval = lrg_state_buffer_read_uint32 (packet);
    guint n_players = lrg_state_buffer_read_uint8 (packet);
    guint32 index = lrg_state_buffer_read_uint32 (packet);
    gconstpointer data;
    gsize length;
    gsize offset;

    piece = lrg_state_buffer_read_data (packet);
    if (self->started || piece == NULL || transfer == 0 || frame < 0 ||
        frame > G_MAXINT64 / 1024 || size == 0 || size > LRG_ROLLBACK_MAX_STATE_SIZE ||
        delay > LRG_ROLLBACK_MAX_INPUT_DELAY)
        return;
    if (n_players != self->n_players)
    {
        end_session (self, g_error_new (LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_INCOMPATIBLE,
                                        "The match has %u players, this simulation %u",
                                        n_players, self->n_players));
        return;
    }

    if (transfer != self->transfer)
    {
        if (self->transfer_data != NULL)
            return;              /* a late piece of an earlier state */
        self->transfer = transfer;
        self->transfer_frame = frame;
        self->transfer_size = size;
        self->transfer_hash = hash;
        self->transfer_delay = delay;
        self->transfer_interval = interval;
        self->transfer_pieces = (size + FRAGMENT_SIZE - 1) / FRAGMENT_SIZE;
        self->transfer_next = 0;
        self->transfer_data = g_malloc (size);
        self->transfer_have = g_new0 (guint8, self->transfer_pieces);
        set_state (self, LRG_ROLLBACK_STATE_SYNCHRONIZING);
    }

    data = g_bytes_get_data (piece, &length);
    offset = (gsize) index * FRAGMENT_SIZE;
    if (self->transfer_data == NULL || size != self->transfer_size ||
        index >= self->transfer_pieces || length != MIN (size - offset, FRAGMENT_SIZE))
        return;
    memcpy (self->transfer_data + offset, data, length);
    self->transfer_have[index] = TRUE;
    while (self->transfer_next < self->transfer_pieces &&
           self->transfer_have[self->transfer_next])
        self->transfer_next++;
}

/*
 * mirror_table:
 *
 * A client that does not take part keeps the host's membership for its
 * getters and signals only.
 */
static void
mirror_table (LrgRollbackSession *self,
              const Entry        *table)
{
    guint p;

    for (p = 0; p < self->n_players; p++)
    {
        Player *state = &self->players[p];
        gboolean dropped = (table[p].flags & ENTRY_DROPPED) != 0;
        gboolean joined = table[p].epoch != state->epoch && !dropped;
        gboolean left = dropped && !state->dropped;

        state->epoch = table[p].epoch;
        state->dropped = dropped;
        if (p == self->local_player)
            continue;
        if (joined && self->has_tables)
            g_signal_emit (self, signals[SIGNAL_PLAYER_JOINED], 0, p, table[p].start);
        else if (left && self->has_tables)
            g_signal_emit (self, signals[SIGNAL_PLAYER_DISCONNECTED], 0, p, (gint64) -1);
    }
    self->has_tables = TRUE;
}

/*
 * enter_match:
 *
 * The host gave this late joiner its start frame: from here on it is a
 * player. What it misses of the frames before comes from the host's stream
 * (or, should the host vanish, from the players themselves).
 */
static void
enter_match (LrgRollbackSession *self,
             const Entry        *table)
{
    guint p;

    self->mesh = TRUE;
    for (p = 0; p < self->n_players; p++)
    {
        Player *state = &self->players[p];
        gboolean dropped = (table[p].flags & ENTRY_DROPPED) != 0;
        gboolean final = (table[p].flags & ENTRY_FINAL) != 0;
        gint64 start = table[p].start;

        state->epoch = table[p].epoch;
        state->dropped = dropped;
        if (p != self->host)
        {
            state->start = start;
            reset_occupant (self, state);
        }
        state->start = start;
        state->reported = self->players[self->host].reported;
        state->acked = -1;       /* send_peer() starts at our first frame */
        if (dropped ? final : state->epoch > 0)
            vacate (self, p, table[p].cut, dropped ? G_MAXINT64 : start);
    }
    g_signal_emit (self, signals[SIGNAL_PLAYER_JOINED], 0, self->local_player,
                   self->players[self->local_player].start);
}

/*
 * handle_stream:
 *
 * Final inputs from the host.
 */
static void
handle_stream (LrgRollbackSession *self,
               LrgStateBuffer     *packet,
               gboolean            newest)
{
    g_autoptr(LrgInputSnapshot) input = NULL;
    g_autoptr(LrgStateBuffer) inputs = NULL;
    g_autoptr(GBytes) block = NULL;
    Entry table[LRG_SIMULATION_MAX_PLAYERS];
    Player *host = &self->players[self->host];
    gint64 host_frame;
    gint64 checksum_frame;
    guint64 checksum;
    gint64 first;
    guint count;
    guint i;

    if (!self->started)
        return;
    host_frame = lrg_state_buffer_read_int64 (packet);
    checksum_frame = lrg_state_buffer_read_int64 (packet);
    checksum = lrg_state_buffer_read_uint64 (packet);
    if (!read_table (self, packet, table))
        return;
    first = lrg_state_buffer_read_int64 (packet);
    count = lrg_state_buffer_read_uint8 (packet);
    block = lrg_state_buffer_read_data (packet);
    if (block == NULL || first < 0 || first > G_MAXINT64 / 2)
        return;

    self->reply = TRUE;
    host->reported = MAX (host->reported, host_frame);
    accept_checksum (self, self->host, checksum_frame, checksum);

    inputs = lrg_state_buffer_new_from_bytes (block);
    input = lrg_input_snapshot_new ();
    for (i = 0; i < count; i++)
    {
        gint64 unit = first + i;

        if (!lrg_input_snapshot_read (input, inputs))
            break;
        accept_input (self, (guint) (unit % self->n_players), unit / self->n_players, input);
    }

    if (self->mesh || !newest)
        return;
    if (self->role == ROLE_JOINER && table[self->local_player].epoch > 0 &&
        (table[self->local_player].flags & ENTRY_DROPPED) == 0)
        enter_match (self, table);
    else
        mirror_table (self, table);
}

static void
handle_packet (LrgRollbackSession *self,
               guint               address,
               GBytes             *bytes)
{
    g_autoptr(LrgStateBuffer) packet = lrg_state_buffer_new_from_bytes (bytes);
    PacketHeader header;
    Player *host;
    gboolean newest;

    if (lrg_state_buffer_read_uint32 (packet) != PACKET_MAGIC ||
        lrg_state_buffer_read_uint8 (packet) != PACKET_VERSION)
        return;
    header.kind = lrg_state_buffer_read_uint8 (packet);
    header.sender = lrg_state_buffer_read_uint8 (packet);
    header.epoch = lrg_state_buffer_read_uint8 (packet);
    header.flags = lrg_state_buffer_read_uint8 (packet);
    header.nonce = lrg_state_buffer_read_uint32 (packet);
    header.sequence = lrg_state_buffer_read_uint32 (packet);
    header.time = lrg_state_buffer_read_uint32 (packet);
    header.echo = lrg_state_buffer_read_uint32 (packet);
    if (!lrg_state_buffer_check (packet, NULL))
        return;

    switch (header.kind)
    {
    case KIND_PEER:
        if (header.sender == address)
            handle_peer (self, address, &header, packet);
        return;
    case KIND_CLIENT:
        if (self->mesh)
            handle_client (self, address, &header, packet);
        return;
    case KIND_SNAPSHOT:
    case KIND_STREAM:
        break;
    default:
        return;
    }

    /* From the host of this client */
    if (self->role == ROLE_PLAYER || address != self->host || header.sender != address)
        return;
    host = &self->players[self->host];
    if ((host->link.bound && host->link.nonce != header.nonce) ||
        (self->mesh && host->dropped))
        return;
    /* Meant for a session that had this address before */
    if (lrg_state_buffer_read_uint32 (packet) != self->nonce)
        return;
    newest = link_receive (self, &host->link, &header);
    if (header.kind == KIND_SNAPSHOT)
        handle_snapshot (self, packet);
    else
        handle_stream (self, packet, newest);
    if ((header.flags & FLAG_LEAVING) != 0 && !self->mesh)
        end_session (self, g_error_new_literal (LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_DISCONNECTED,
                                                "The host left the match"));
}

static void
receive_packets (LrgRollbackSession *self)
{
    while (self->over == NULL)
    {
        g_autoptr(GBytes) bytes = NULL;
        guint address = 0;

        bytes = lrg_rollback_transport_receive (self->transport, &address);
        if (bytes == NULL)
            break;
        handle_packet (self, address, bytes);
    }
}

/* ==========================================================================
 * Timeouts and states
 * ========================================================================== */

static gboolean
timed_out (LrgRollbackSession *self,
           const Link         *link)
{
    return self->timeout_ms > 0 && link->heard &&
           now_ms (self) - link->last_heard >= (gint64) self->timeout_ms;
}

/*
 * check_timeouts:
 *
 * Runs after the waiting packets were read, so that a game that was itself
 * away for a while does not take the others for gone.
 */
static void
check_timeouts (LrgRollbackSession *self)
{
    guint i;
    guint p;

    if (!self->mesh)
    {
        if (timed_out (self, &self->players[self->host].link))
            end_session (self, g_error_new (LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_DISCONNECTED,
                                            "Nothing heard from the host for %u ms",
                                            self->timeout_ms));
        return;
    }

    for (p = 0; p < self->n_players; p++)
    {
        Link *link = &self->players[p].link;
        gint64 silence;

        if (!is_live_peer (self, p) || !link->heard)
            continue;
        if (timed_out (self, link))
        {
            drop_player (self, p);
            continue;
        }
        silence = now_ms (self) - link->last_heard;
        if (!link->interrupted && self->notify_ms > 0 && silence >= (gint64) self->notify_ms)
        {
            guint remaining = self->timeout_ms > 0 ? self->timeout_ms - (guint) silence : 0;

            link->interrupted = TRUE;
            g_signal_emit (self, signals[SIGNAL_PLAYER_INTERRUPTED], 0, p, remaining);
        }
        else if (link->interrupted && silence < (gint64) self->notify_ms)
        {
            link->interrupted = FALSE;
            g_signal_emit (self, signals[SIGNAL_PLAYER_RESUMED], 0, p);
        }
    }

    /* A handler may change the list: look again after every removal */
    for (i = 0; i < self->clients->len; )
    {
        Client *client = g_ptr_array_index (self->clients, i);
        gint64 behind = self->history_frame - client->units_acked / self->n_players;

        if (timed_out (self, &client->link) ||
            (client->transfer != 0 && behind > HISTORY_FRAMES))
        {
            remove_client (self, client, TRUE);
            i = 0;
        }
        else
            i++;
    }
}

/* The newest frame anybody in the match reported */
static gint64
newest_reported (LrgRollbackSession *self)
{
    gint64 newest = 0;
    guint p;

    for (p = 0; p < self->n_players; p++)
    {
        if (is_live_peer (self, p) && !self->players[p].catching_up)
            newest = MAX (newest, self->players[p].reported);
    }
    return newest;
}

static void
update_state (LrgRollbackSession *self)
{
    guint p;

    if (self->state == LRG_ROLLBACK_STATE_CONNECTING && self->role == ROLE_PLAYER)
    {
        for (p = 0; p < self->n_players; p++)
        {
            if (is_live_peer (self, p) && !self->players[p].link.heard)
                return;
        }
        set_state (self, LRG_ROLLBACK_STATE_RUNNING);
    }
    else if (self->state == LRG_ROLLBACK_STATE_CATCHING_UP)
    {
        if (self->role == ROLE_SPECTATOR
                ? min_confirmed (self) - self->frame < CATCH_UP_FRAMES
                : self->mesh && self->frame + 1 >= newest_reported (self) &&
                  self->frame + (gint64) self->input_delay >=
                      self->players[self->local_player].start)
            set_state (self, LRG_ROLLBACK_STATE_RUNNING);
    }
}

/*
 * load_transfer:
 *
 * All pieces of the host's state are here: go on from its frame.
 */
static void
load_transfer (LrgRollbackSession *self)
{
    g_autoptr(GBytes) state = NULL;
    GError *error = NULL;
    guint p;

    if (self->started || self->transfer_data == NULL ||
        self->transfer_next < self->transfer_pieces)
        return;

    if (lrg_state_hash_data (self->transfer_data, self->transfer_size, 0) != self->transfer_hash)
    {
        end_session (self, g_error_new_literal (LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_PARSE,
                                                "The host's state arrived damaged"));
        clear_transfer (self);
        return;
    }
    state = g_bytes_new_take (g_steal_pointer (&self->transfer_data), self->transfer_size);
    clear_transfer (self);
    if (!lrg_simulation_load_bytes (self->simulation, state, &error))
    {
        g_prefix_error (&error, "The host's state does not fit this simulation: ");
        end_session (self, error);
        return;
    }

    self->started = TRUE;
    self->frame = self->transfer_frame;
    self->input_delay = self->transfer_delay;
    self->checksum_interval = self->transfer_interval;
    self->last_checksummed = self->frame;
    if (self->checksum_interval > 0)
        self->last_checksummed -= self->frame % self->checksum_interval;
    for (p = 0; p < self->n_players; p++)
        self->players[p].confirmed = self->frame - 1;
    set_state (self, LRG_ROLLBACK_STATE_CATCHING_UP);
}

/* ==========================================================================
 * Public API
 * ========================================================================== */

/*
 * take_in:
 *
 * The network's half of every call: packets, timeouts, membership and the
 * rollback they ask for.
 */
static gboolean
take_in (LrgRollbackSession  *self,
         GError             **error)
{
    if (report_over (self, error))
        return FALSE;
    ensure_started (self);
    receive_packets (self);
    if (self->over == NULL)
        check_timeouts (self);
    if (self->over == NULL && self->mesh)
        resolve_drops (self);
    if (self->over == NULL && !self->mesh)
        load_transfer (self);
    if (report_over (self, error))
        return FALSE;
    return apply_rollback (self, error);
}

/* The other half: checksums, clients and packets out */
static void
give_out (LrgRollbackSession *self)
{
    if (self->over != NULL)
        return;
    if (self->started)
    {
        update_checksums (self);
        if (self->mesh)
        {
            update_history (self);
            admit_joiners (self);
        }
    }
    send_packets (self);
    update_state (self);
}

gboolean
lrg_rollback_session_poll (LrgRollbackSession  *self,
                           GError             **error)
{
    gboolean ok;

    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
    g_return_val_if_fail (!self->busy, FALSE);

    g_object_ref (self);         /* a signal handler may drop the last one */
    self->busy = TRUE;
    ok = take_in (self, error);
    if (ok)
        give_out (self);
    self->busy = FALSE;
    g_object_unref (self);
    return ok;
}

/* Too far ahead of a player's confirmed input, or no input to go by */
static gboolean
must_wait (LrgRollbackSession *self)
{
    guint p;

    if (!self->started)
        return TRUE;
    if (!self->mesh)
        return self->frame > min_confirmed (self);
    for (p = 0; p < self->n_players; p++)
    {
        if (p != self->local_player &&
            self->frame - self->players[p].confirmed > (gint64) self->max_rollback)
            return TRUE;
    }
    return FALSE;
}

/*
 * lrg_rollback_session_get_lead:
 *
 * Each end measures how far ahead it sees itself, L and R; both contain
 * the latency, so half their difference is the true lead.
 */
gdouble
lrg_rollback_session_get_lead (LrgRollbackSession *self)
{
    gfloat lead = 0.0f;
    guint p;

    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), 0.0);

    if (self->state != LRG_ROLLBACK_STATE_RUNNING || self->local_player == NO_PLAYER)
        return 0.0;
    for (p = 0; p < self->n_players; p++)
    {
        const Player *peer = &self->players[p];

        if (is_live_peer (self, p) && !peer->catching_up)
            lead = MAX (lead, (peer->local_advantage - peer->remote_advantage) / 2.0f);
    }
    return lead;
}

/*
 * hold_frame:
 *
 * Time synchronisation. The peer with a lead of a frame or more holds one
 * frame back, then waits for the averages to follow.
 */
static gboolean
hold_frame (LrgRollbackSession *self)
{
    if (!self->time_sync || self->frame - self->last_skip < SYNC_COOLDOWN ||
        lrg_rollback_session_get_lead (self) < 1.0)
        return FALSE;

    self->last_skip = self->frame;
    self->skipped++;
    return TRUE;
}

/* How many frames this call may simulate */
static guint
frames_to_run (LrgRollbackSession *self)
{
    gint64 behind;

    if (!self->started || self->role == ROLE_PLAYER)
        return 1;
    if (self->mesh)
    {
        if (self->state != LRG_ROLLBACK_STATE_CATCHING_UP)
            return 1;
        behind = newest_reported (self) - self->frame;
        return behind > 1 ? (guint) MIN (1 + behind / 2, CATCH_UP_FRAMES) : 1;
    }
    behind = min_confirmed (self) - self->frame;
    return behind > 0 ? (guint) MIN (1 + behind / CATCH_UP_FRAMES, CATCH_UP_FRAMES) : 1;
}

/*
 * schedule_input:
 *
 * Local input takes effect input-delay frames from now. A late joiner's
 * counts from its start frame on; should it get there late, the frames in
 * between were empty.
 */
static void
schedule_input (LrgRollbackSession     *self,
                const LrgInputSnapshot *input)
{
    const Player *own = &self->players[self->local_player];
    gint64 frame = self->frame + self->input_delay;
    gint64 f;

    if (frame < own->start)
        return;
    for (f = MAX (own->start, frame - INPUT_RING / 4); f < frame; f++)
    {
        if (real_input (self, self->local_player, f) == NULL)
            store_input (self, self->local_player, f, self->empty);
    }
    store_input (self, self->local_player, frame, input);
}

gboolean
lrg_rollback_session_advance_frame (LrgRollbackSession      *self,
                                    const LrgInputSnapshot  *local_input,
                                    GError                 **error)
{
    gboolean advanced = FALSE;

    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);
    g_return_val_if_fail (!self->busy, FALSE);

    g_object_ref (self);
    self->busy = TRUE;

    /* 1. Network in, corrections applied */
    if (take_in (self, error))
    {
        /* 2. Schedule the local input and simulate, unless this peer must
         *    wait for the others */
        if (!must_wait (self) && !hold_frame (self))
        {
            guint n_frames = frames_to_run (self);

            for (; n_frames > 0 && !must_wait (self); n_frames--)
            {
                if (self->mesh)
                    schedule_input (self, local_input != NULL ? local_input : self->empty);
                simulate_frame (self, self->frame);
                self->frame++;
                advanced = TRUE;
            }
        }
        /* 3. Checksums of newly final frames, network out */
        give_out (self);
    }

    self->busy = FALSE;
    g_object_unref (self);
    return advanced;
}

void
lrg_rollback_session_disconnect_player (LrgRollbackSession *self,
                                        guint               player)
{
    g_return_if_fail (LRG_IS_ROLLBACK_SESSION (self));
    g_return_if_fail (player < self->n_players && player != self->local_player);
    g_return_if_fail (self->role != ROLE_SPECTATOR);

    if (self->over != NULL || !self->mesh)
        return;
    ensure_started (self);
    drop_player (self, player);
}

void
lrg_rollback_session_leave (LrgRollbackSession *self)
{
    guint copies;
    guint i;
    guint p;

    g_return_if_fail (LRG_IS_ROLLBACK_SESSION (self));

    if (self->over != NULL)
        return;
    ensure_started (self);

    /* Several copies: nobody acknowledges the last word. Losing them all
     * costs the others the timeout, no more. */
    for (copies = 0; copies < 3; copies++)
    {
        if (!self->mesh)
        {
            send_client (self, FLAG_LEAVING);
            continue;
        }
        for (p = 0; p < self->n_players; p++)
        {
            if (is_live_peer (self, p))
                send_peer (self, p, FLAG_LEAVING);
        }
        for (i = 0; i < self->clients->len; i++)
        {
            Client *client = g_ptr_array_index (self->clients, i);

            if (client->link.heard && !client->joined)
                send_stream (self, client, FLAG_LEAVING);
        }
    }
    end_session (self, g_error_new_literal (LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_DISCONNECTED,
                                            "This peer left the match"));
}

LrgRollbackState
lrg_rollback_session_get_state (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), LRG_ROLLBACK_STATE_DISCONNECTED);
    return self->state;
}

LrgRollbackPlayerState
lrg_rollback_session_get_player_state (LrgRollbackSession *self,
                                       guint               player)
{
    const Player *state;

    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), LRG_ROLLBACK_PLAYER_VACANT);
    g_return_val_if_fail (player < self->n_players, LRG_ROLLBACK_PLAYER_VACANT);

    state = &self->players[player];
    if (state->dropped)
        return LRG_ROLLBACK_PLAYER_VACANT;
    if (player == self->local_player)
        return LRG_ROLLBACK_PLAYER_CONNECTED;
    /* A client hears of the others through its host */
    if (!self->mesh && self->has_tables && player != self->host)
        return LRG_ROLLBACK_PLAYER_CONNECTED;
    if (!state->link.heard)
        return LRG_ROLLBACK_PLAYER_CONNECTING;
    return state->link.interrupted ? LRG_ROLLBACK_PLAYER_INTERRUPTED
                                   : LRG_ROLLBACK_PLAYER_CONNECTED;
}

gint
lrg_rollback_session_get_ping (LrgRollbackSession *self,
                               guint               peer)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), -1);
    g_return_val_if_fail (peer < self->n_players, -1);

    if (self->players[peer].link.ping < 0.0)
        return -1;
    return (gint) (self->players[peer].link.ping + 0.5);
}

guint
lrg_rollback_session_get_host (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), 0);

    return self->mesh ? find_host (self) : self->host;
}

static Client *
add_client (LrgRollbackSession *self,
            guint               address,
            gboolean            joiner)
{
    Client *client = g_new0 (Client, 1);

    client->address = address;
    client->joiner = joiner;
    client->link.ping = -1.0;
    g_ptr_array_add (self->clients, client);
    return client;
}

gboolean
lrg_rollback_session_add_spectator (LrgRollbackSession *self,
                                    guint               address)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), FALSE);

    if (self->role == ROLE_SPECTATOR || self->over != NULL ||
        address < self->n_players || find_client (self, address) != NULL)
        return FALSE;
    add_client (self, address, FALSE);
    return TRUE;
}

gboolean
lrg_rollback_session_remove_spectator (LrgRollbackSession *self,
                                       guint               address)
{
    Client *client;

    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), FALSE);

    client = find_client (self, address);
    if (client == NULL || client->joiner)
        return FALSE;
    if (client->link.heard && self->over == NULL)
        send_stream (self, client, FLAG_LEAVING);
    remove_client (self, client, FALSE);
    return TRUE;
}

guint
lrg_rollback_session_get_n_spectators (LrgRollbackSession *self)
{
    guint count = 0;
    guint i;

    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), 0);

    for (i = 0; i < self->clients->len; i++)
    {
        const Client *client = g_ptr_array_index (self->clients, i);

        if (!client->joiner)
            count++;
    }
    return count;
}

gboolean
lrg_rollback_session_admit_player (LrgRollbackSession  *self,
                                   guint                player,
                                   GError             **error)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), FALSE);
    g_return_val_if_fail (player < self->n_players, FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    if (report_over (self, error))
        return FALSE;
    if (!self->mesh || find_host (self) != self->local_player)
    {
        g_set_error (error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_FAILED,
                     "Only the host admits players; it is player %u",
                     lrg_rollback_session_get_host (self));
        return FALSE;
    }
    if (!self->players[player].dropped)
    {
        g_set_error (error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_FAILED,
                     "Player slot %u is taken", player);
        return FALSE;
    }
    if (find_client (self, player) == NULL)
        add_client (self, player, TRUE);
    return TRUE;
}

gint64
lrg_rollback_session_get_current_frame (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), 0);
    return self->frame;
}

gint64
lrg_rollback_session_get_confirmed_frame (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), -1);

    if (!self->started)
        return -1;
    return MIN (min_confirmed (self), self->frame - 1);
}

gint64
lrg_rollback_session_get_frames_ahead (LrgRollbackSession *self)
{
    gint64 oldest = G_MAXINT64;
    guint p;

    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), 0);

    if (!self->mesh)
        return self->started ? MIN (self->frame - self->players[self->host].reported, 0) : 0;
    for (p = 0; p < self->n_players; p++)
    {
        if (is_live_peer (self, p))
            oldest = MIN (oldest, self->players[p].reported);
    }
    return oldest == G_MAXINT64 ? 0 : self->frame - oldest;
}

guint
lrg_rollback_session_get_rollback_count (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), 0);
    return self->rollbacks;
}

guint
lrg_rollback_session_get_resimulated_frames (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), 0);
    return self->resimulated;
}

guint
lrg_rollback_session_get_skipped_frames (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), 0);
    return self->skipped;
}

gboolean
lrg_rollback_session_lookup_checksum (LrgRollbackSession *self,
                                      gint64              frame,
                                      guint64            *checksum)
{
    const ChecksumSlot *slot;

    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), FALSE);

    if (self->checksum_interval == 0 || frame <= 0 || frame % self->checksum_interval != 0)
        return FALSE;
    slot = &self->local_sums[(frame / self->checksum_interval) % CHECKSUM_RING];
    if (slot->frame != frame)
        return FALSE;
    if (checksum != NULL)
        *checksum = slot->checksum;
    return TRUE;
}

gint64
lrg_rollback_session_get_last_verified_frame (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), -1);
    return self->last_verified;
}

gint64
lrg_rollback_session_get_desync_frame (LrgRollbackSession *self)
{
    g_return_val_if_fail (LRG_IS_ROLLBACK_SESSION (self), -1);
    return self->desync_frame;
}
