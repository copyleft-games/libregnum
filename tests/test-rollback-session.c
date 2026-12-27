/* test-rollback-session.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Who takes part in a rollback session, and when: vacant slots, players
 * that crash, leave, are kicked or cut off from some of the others, late
 * joiners, spectators and time synchronisation. Everything runs on a
 * simulated network and clock, so every run is the same. The rule behind
 * most checks: whatever happens, everybody still in the match has the same
 * checksums, and where the inputs that count are known, those of an offline
 * run with exactly these inputs.
 */

#include "replay-scenario.h"

#include <string.h>

#define MAX_PEERS  (6)
#define SPECTATOR  (100)     /* transport address of the first spectator */
#define INTERVAL   (5)       /* checksum interval */
#define DELAY      (2)

/* ==========================================================================
 * A transport whose links can be cut one by one
 * ========================================================================== */

#define TEST_TYPE_WIRE (test_wire_get_type ())
G_DECLARE_FINAL_TYPE (TestWire, test_wire, TEST, WIRE, GObject)

struct _TestWire
{
    GObject               parent_instance;

    LrgRollbackTransport *inner;
    guint64               cut_mask;     /* addresses nothing is sent to */
    GQueue                injected;     /* GBytes received before all else */
    guint                 injected_from;
    GBytes               *last_sent;
    guint                 largest;
};

static void
test_wire_send (LrgRollbackTransport *transport,
                guint                 peer,
                GBytes               *packet)
{
    TestWire *self = TEST_WIRE (transport);

    self->largest = MAX (self->largest, (guint) g_bytes_get_size (packet));
    g_clear_pointer (&self->last_sent, g_bytes_unref);
    self->last_sent = g_bytes_ref (packet);
    if (peer < 64 && (self->cut_mask & (G_GUINT64_CONSTANT (1) << peer)) != 0)
        return;
    lrg_rollback_transport_send (self->inner, peer, packet);
}

static GBytes *
test_wire_receive (LrgRollbackTransport *transport,
                   guint                *peer)
{
    TestWire *self = TEST_WIRE (transport);

    if (!g_queue_is_empty (&self->injected))
    {
        *peer = self->injected_from;
        return g_queue_pop_head (&self->injected);
    }
    return lrg_rollback_transport_receive (self->inner, peer);
}

static void
test_wire_iface_init (LrgRollbackTransportInterface *iface)
{
    iface->send = test_wire_send;
    iface->receive = test_wire_receive;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (TestWire, test_wire, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_ROLLBACK_TRANSPORT,
                                                      test_wire_iface_init))

static void
test_wire_finalize (GObject *object)
{
    TestWire *self = TEST_WIRE (object);

    g_queue_clear_full (&self->injected, (GDestroyNotify) g_bytes_unref);
    g_clear_pointer (&self->last_sent, g_bytes_unref);
    g_clear_object (&self->inner);
    G_OBJECT_CLASS (test_wire_parent_class)->finalize (object);
}

static void
test_wire_class_init (TestWireClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = test_wire_finalize;
}

static void
test_wire_init (TestWire *self)
{
    g_queue_init (&self->injected);
}

/* ==========================================================================
 * A large object, so that a state takes many datagrams
 * ========================================================================== */

#define BLOB_SIZE (150000)

#define TEST_TYPE_BLOB (test_blob_get_type ())
G_DECLARE_FINAL_TYPE (TestBlob, test_blob, TEST, BLOB, GObject)

struct _TestBlob
{
    GObject  parent_instance;
    guint8  *data;
};

static const gchar *
test_blob_get_state_id (LrgSimStateful *stateful)
{
    return "blob";
}

static void
test_blob_save_state (LrgSimStateful *stateful,
                      LrgStateBuffer *buffer)
{
    lrg_state_buffer_write_data (buffer, TEST_BLOB (stateful)->data, BLOB_SIZE);
}

static gboolean
test_blob_load_state (LrgSimStateful  *stateful,
                      LrgStateBuffer  *buffer,
                      GError         **error)
{
    g_autoptr(GBytes) data = lrg_state_buffer_read_data (buffer);

    if (!lrg_state_buffer_check (buffer, error))
        return FALSE;
    g_assert_cmpuint (g_bytes_get_size (data), ==, BLOB_SIZE);
    memcpy (TEST_BLOB (stateful)->data, g_bytes_get_data (data, NULL), BLOB_SIZE);
    return TRUE;
}

static void
test_blob_stateful_init (LrgSimStatefulInterface *iface)
{
    iface->get_state_id = test_blob_get_state_id;
    iface->save_state = test_blob_save_state;
    iface->load_state = test_blob_load_state;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (TestBlob, test_blob, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                      test_blob_stateful_init))

static void
test_blob_finalize (GObject *object)
{
    g_free (TEST_BLOB (object)->data);
    G_OBJECT_CLASS (test_blob_parent_class)->finalize (object);
}

static void
test_blob_class_init (TestBlobClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = test_blob_finalize;
}

static void
test_blob_init (TestBlob *self)
{
    self->data = g_malloc0 (BLOB_SIZE);
}

/* ==========================================================================
 * A match: a network, its clock, and everybody in it
 * ========================================================================== */

typedef struct
{
    Scenario           *scenario;
    TestWire           *wire;
    LrgRollbackSession *session;
    guint               player;        /* G_MAXUINT: a spectator */
    gboolean            running;       /* its program is there */
    GError             *error;

    guint               desyncs;
    guint               interrupted;
    guint               resumed;
    guint               clients_gone;
    gint64              gone[SCENARIO_MAX_PLAYERS];     /* last frame, -2: not gone */
    gint64              joined[SCENARIO_MAX_PLAYERS];   /* first frame, -2: never */
    GHashTable         *sums;          /* frame -> checksum, final ones */
} Peer;

typedef struct
{
    LrgLoopbackNetwork *network;
    guint               n_slots;
    gboolean            blob;
    Peer                peers[MAX_PEERS];
    guint               n_peers;
} Match;

static gint64
match_clock (gpointer data)
{
    return (gint64) (lrg_loopback_network_get_time (data) * 1e6) + 5000000;
}

static void
on_desync (LrgRollbackSession *session, gint64 frame, guint peer,
           guint64 local, guint64 remote, Peer *self)
{
    self->desyncs++;
}

static void
on_interrupted (LrgRollbackSession *session, guint player, guint remaining, Peer *self)
{
    self->interrupted++;
}

static void
on_resumed (LrgRollbackSession *session, guint player, Peer *self)
{
    self->resumed++;
}

static void
on_gone (LrgRollbackSession *session, guint player, gint64 last_frame, Peer *self)
{
    self->gone[player] = last_frame;
}

static void
on_joined (LrgRollbackSession *session, guint player, gint64 first_frame, Peer *self)
{
    self->joined[player] = first_frame;
    self->gone[player] = -2;
}

static void
on_client_gone (LrgRollbackSession *session, guint address, Peer *self)
{
    self->clients_gone++;
}

static void
peer_stop (Peer *peer)
{
    if (peer->session == NULL)
        return;
    peer->running = FALSE;
    g_signal_handlers_disconnect_by_data (peer->session, peer);
    g_clear_object (&peer->session);
    g_clear_object (&peer->wire);
    g_clear_error (&peer->error);
    g_clear_pointer (&peer->sums, g_hash_table_unref);
    scenario_free (peer->scenario);
    peer->scenario = NULL;
}

/* A peer in place @index, at @address, with a simulation of its own */
static Peer *
match_prepare (Match *match,
               guint  index,
               guint  address)
{
    Peer *peer = &match->peers[index];
    guint p;

    peer_stop (peer);
    memset (peer, 0, sizeof (*peer));
    match->n_peers = MAX (match->n_peers, index + 1);
    peer->scenario = scenario_new (31337, match->n_slots);
    if (match->blob)
    {
        g_autoptr(TestBlob) blob = g_object_new (TEST_TYPE_BLOB, NULL);

        lrg_simulation_add_object (peer->scenario->simulation, G_OBJECT (blob));
    }
    peer->wire = g_object_new (TEST_TYPE_WIRE, NULL);
    peer->wire->inner =
        LRG_ROLLBACK_TRANSPORT (lrg_loopback_network_create_endpoint (match->network, address));
    peer->sums = g_hash_table_new_full (g_int64_hash, g_int64_equal, g_free, g_free);
    peer->running = TRUE;
    peer->player = address < match->n_slots ? address : G_MAXUINT;
    for (p = 0; p < SCENARIO_MAX_PLAYERS; p++)
        peer->gone[p] = peer->joined[p] = -2;
    return peer;
}

static void
match_connect (Match *match,
               Peer  *peer)
{
    lrg_rollback_session_set_time_func (peer->session, match_clock,
                                        g_object_ref (match->network), g_object_unref);
    lrg_rollback_session_set_disconnect_timeout (peer->session, 1000, 300);
    lrg_rollback_session_set_max_rollback (peer->session, 12);
    g_signal_connect (peer->session, "desync", G_CALLBACK (on_desync), peer);
    g_signal_connect (peer->session, "player-interrupted", G_CALLBACK (on_interrupted), peer);
    g_signal_connect (peer->session, "player-resumed", G_CALLBACK (on_resumed), peer);
    g_signal_connect (peer->session, "player-disconnected", G_CALLBACK (on_gone), peer);
    g_signal_connect (peer->session, "player-joined", G_CALLBACK (on_joined), peer);
    g_signal_connect (peer->session, "client-disconnected", G_CALLBACK (on_client_gone), peer);
}

static Peer *
match_add_player (Match *match,
                  guint  player,
                  guint  vacant_mask)
{
    Peer *peer = match_prepare (match, player, player);
    guint p;

    peer->session = lrg_rollback_session_new (peer->scenario->simulation,
                                              LRG_ROLLBACK_TRANSPORT (peer->wire), player);
    lrg_rollback_session_set_input_delay (peer->session, DELAY);
    lrg_rollback_session_set_checksum_interval (peer->session, INTERVAL);
    for (p = 0; p < match->n_slots; p++)
    {
        if ((vacant_mask & (1u << p)) != 0)
            lrg_rollback_session_set_player_vacant (peer->session, p, TRUE);
    }
    match_connect (match, peer);
    return peer;
}

static Peer *
match_add_joiner (Match *match,
                  guint  player,
                  guint  host)
{
    Peer *peer = match_prepare (match, player, player);

    peer->session = lrg_rollback_session_new_joiner (peer->scenario->simulation,
                                                     LRG_ROLLBACK_TRANSPORT (peer->wire),
                                                     player, host);
    match_connect (match, peer);
    return peer;
}

static Peer *
match_add_spectator (Match *match,
                     guint  index,
                     guint  address,
                     guint  host)
{
    Peer *peer = match_prepare (match, index, address);

    peer->session = lrg_rollback_session_new_spectator (peer->scenario->simulation,
                                                        LRG_ROLLBACK_TRANSPORT (peer->wire), host);
    match_connect (match, peer);
    return peer;
}

static void
match_init (Match   *match,
            guint    n_slots,
            guint    vacant_mask,
            guint64  seed,
            gdouble  latency,
            gdouble  jitter,
            gdouble  loss)
{
    guint p;

    memset (match, 0, sizeof (*match));
    match->n_slots = n_slots;
    match->network = lrg_loopback_network_new (seed);
    lrg_loopback_network_set_latency (match->network, latency, jitter);
    lrg_loopback_network_set_loss (match->network, loss, loss / 4.0);
    match->n_peers = n_slots;
    for (p = 0; p < n_slots; p++)
    {
        if ((vacant_mask & (1u << p)) == 0)
            match_add_player (match, p, vacant_mask);
    }
}

static void
match_clear (Match *match)
{
    guint i;

    for (i = 0; i < MAX_PEERS; i++)
        peer_stop (&match->peers[i]);
    g_clear_object (&match->network);
}

/* Keeps the checksums the session has; they age out of its ring */
static void
peer_note_sums (Peer *peer)
{
    gint64 confirmed = lrg_rollback_session_get_confirmed_frame (peer->session) + 1;
    gint64 f;

    for (f = confirmed - confirmed % INTERVAL; f > 0 && f > confirmed - 60; f -= INTERVAL)
    {
        guint64 sum;
        guint64 *known = g_hash_table_lookup (peer->sums, &f);

        if (!lrg_rollback_session_lookup_checksum (peer->session, f, &sum))
            continue;
        if (known != NULL)
            g_assert_cmpuint (*known, ==, sum);    /* final means final */
        else
            g_hash_table_insert (peer->sums, g_memdup2 (&f, sizeof (f)),
                                 g_memdup2 (&sum, sizeof (sum)));
    }
}

static void
peer_tick (Peer *peer)
{
    g_autoptr(LrgInputSnapshot) input = NULL;

    if (!peer->running || peer->error != NULL)
        return;
    if (peer->player != G_MAXUINT)
        input = scripted_input (peer->player,
                                lrg_rollback_session_get_current_frame (peer->session));
    lrg_rollback_session_advance_frame (peer->session, input, &peer->error);
    peer_note_sums (peer);
}

static void
match_run (Match *match,
           guint  n_ticks)
{
    guint t;
    guint i;

    for (t = 0; t < n_ticks; t++)
    {
        for (i = 0; i < match->n_peers; i++)
            peer_tick (&match->peers[i]);
        lrg_loopback_network_advance (match->network, SCENARIO_STEP);
    }
}

/* Two peers agree wherever both know a checksum, and do so up to @until */
static void
assert_same_match (Peer   *a,
                   Peer   *b,
                   gint64  until)
{
    GHashTableIter iter;
    gpointer key;
    gpointer value;
    gint64 newest = 0;

    g_assert_no_error (a->error);
    g_assert_no_error (b->error);
    g_assert_cmpuint (a->desyncs, ==, 0);
    g_assert_cmpuint (b->desyncs, ==, 0);
    g_hash_table_iter_init (&iter, a->sums);
    while (g_hash_table_iter_next (&iter, &key, &value))
    {
        const guint64 *other = g_hash_table_lookup (b->sums, key);

        if (other == NULL)
            continue;
        g_assert_cmpuint (*other, ==, *(const guint64 *) value);
        newest = MAX (newest, *(const gint64 *) key);
    }
    g_assert_cmpint (newest, >=, until);
}

/*
 * assert_truth:
 *
 * @peer has the checksums of an offline run in which player P's scripted
 * input counts up to frame @last[P] and nothing after it.
 */
static void
assert_truth (Peer         *peer,
              guint         n_slots,
              const gint64 *last,
              gint64        until)
{
    Scenario *scenario = scenario_new (31337, n_slots);
    guint compared = 0;
    gint64 f;
    guint p;

    for (f = 0; f < until; f++)
    {
        LrgInputSnapshot *inputs[SCENARIO_MAX_PLAYERS];
        gint64 after = f + 1;
        const guint64 *sum;

        for (p = 0; p < n_slots; p++)
            inputs[p] = f >= DELAY && f <= last[p] ? scripted_input (p, f - DELAY)
                                                  : lrg_input_snapshot_new ();
        lrg_simulation_step (scenario->simulation, inputs, n_slots);
        for (p = 0; p < n_slots; p++)
            lrg_input_snapshot_free (inputs[p]);
        sum = g_hash_table_lookup (peer->sums, &after);
        if (sum == NULL)
            continue;
        compared++;
        g_assert_cmpuint (*sum, ==, lrg_simulation_checksum (scenario->simulation));
    }
    scenario_free (scenario);
    g_assert_cmpuint (compared, >=, until / INTERVAL - 1);
}

#define FOREVER (G_MAXINT64)

/* ==========================================================================
 * Leaving
 * ========================================================================== */

static void
test_vacant_slot (void)
{
    const gint64 last[] = { FOREVER, -1, FOREVER };
    Match match;

    match_init (&match, 3, 1u << 1, 1, 0.04, 0.02, 0.05);
    match_run (&match, 200);

    g_assert_cmpint (lrg_rollback_session_get_player_state (match.peers[0].session, 1), ==,
                     LRG_ROLLBACK_PLAYER_VACANT);
    g_assert_cmpint (lrg_rollback_session_get_player_state (match.peers[0].session, 0), ==,
                     LRG_ROLLBACK_PLAYER_CONNECTED);
    g_assert_cmpint (lrg_rollback_session_get_state (match.peers[0].session), ==,
                     LRG_ROLLBACK_STATE_RUNNING);
    assert_same_match (&match.peers[0], &match.peers[2], 150);
    assert_truth (&match.peers[0], 3, last, 150);
    match_clear (&match);
}

static void
test_crash (void)
{
    gint64 last[] = { FOREVER, FOREVER, FOREVER };
    gint64 before;
    Match match;
    guint waited;

    match_init (&match, 3, 0, 2, 0.05, 0.03, 0.10);
    match_run (&match, 120);
    match.peers[2].running = FALSE;
    before = lrg_rollback_session_get_current_frame (match.peers[0].session);

    /* Everybody waits at the rollback window, says so, then goes on */
    match_run (&match, 40);
    g_assert_cmpuint (match.peers[0].interrupted, ==, 1);
    g_assert_cmpint (lrg_rollback_session_get_player_state (match.peers[0].session, 2), ==,
                     LRG_ROLLBACK_PLAYER_INTERRUPTED);
    g_assert_cmpint (lrg_rollback_session_get_current_frame (match.peers[0].session), <, before + 30);
    g_assert_cmpint (match.peers[0].gone[2], ==, -2);
    for (waited = 0; waited < 60 && match.peers[1].gone[2] == -2; waited++)
        match_run (&match, 1);
    g_assert_cmpuint (waited, <, 60);
    match_run (&match, 150);

    g_assert_cmpint (match.peers[0].gone[2], >, 100);
    g_assert_cmpint (match.peers[0].gone[2], ==, match.peers[1].gone[2]);
    g_assert_cmpint (lrg_rollback_session_get_player_state (match.peers[1].session, 2), ==,
                     LRG_ROLLBACK_PLAYER_VACANT);
    last[2] = match.peers[0].gone[2];
    assert_same_match (&match.peers[0], &match.peers[1], 220);
    assert_truth (&match.peers[0], 3, last, 220);
    match_clear (&match);
}

static void
test_interruption_ends (void)
{
    gint64 last[] = { FOREVER, FOREVER };
    Match match;

    match_init (&match, 2, 0, 3, 0.02, 0.0, 0.0);
    match_run (&match, 60);
    match.peers[1].running = FALSE;       /* half a second, below the timeout */
    match_run (&match, 30);
    match.peers[1].running = TRUE;
    match_run (&match, 150);

    g_assert_cmpuint (match.peers[0].interrupted, ==, 1);
    g_assert_cmpuint (match.peers[0].resumed, ==, 1);
    g_assert_cmpint (match.peers[0].gone[1], ==, -2);
    /* It was away itself: the others' packets were waiting, so to it
     * nobody was ever silent */
    g_assert_cmpuint (match.peers[1].interrupted, ==, 0);
    assert_same_match (&match.peers[0], &match.peers[1], 150);
    assert_truth (&match.peers[1], 2, last, 150);
    match_clear (&match);
}

static void
test_long_sleep (void)
{
    Match match;

    /* Away for longer than the timeout: the others go on without it, and it
     * learns so rather than playing on alone */
    match_init (&match, 3, 0, 4, 0.02, 0.0, 0.0);
    match_run (&match, 60);
    match.peers[1].running = FALSE;
    match_run (&match, 200);
    match.peers[1].running = TRUE;
    match_run (&match, 60);

    g_assert_error (match.peers[1].error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_DISCONNECTED);
    g_assert_cmpint (lrg_rollback_session_get_state (match.peers[1].session), ==,
                     LRG_ROLLBACK_STATE_DISCONNECTED);
    assert_same_match (&match.peers[0], &match.peers[2], 180);
    match_clear (&match);
}

static void
test_leave (void)
{
    gint64 last[] = { FOREVER, FOREVER, FOREVER };
    gint64 frame;
    g_autoptr(GError) error = NULL;
    Match match;

    match_init (&match, 3, 0, 5, 0.03, 0.0, 0.0);
    match_run (&match, 100);
    frame = lrg_rollback_session_get_current_frame (match.peers[1].session);
    lrg_rollback_session_leave (match.peers[1].session);
    lrg_rollback_session_leave (match.peers[1].session);       /* no harm */

    /* Its last word counts, and nobody has to wait for a timeout */
    match_run (&match, 12);
    g_assert_cmpint (match.peers[0].gone[1], ==, frame + DELAY - 1);
    g_assert_cmpint (match.peers[2].gone[1], ==, frame + DELAY - 1);
    g_assert_cmpuint (match.peers[0].interrupted, ==, 0);
    match_run (&match, 100);
    last[1] = frame + DELAY - 1;
    assert_same_match (&match.peers[0], &match.peers[2], 180);
    assert_truth (&match.peers[2], 3, last, 180);

    g_assert_cmpint (lrg_rollback_session_get_state (match.peers[1].session), ==,
                     LRG_ROLLBACK_STATE_DISCONNECTED);
    g_assert_false (lrg_rollback_session_poll (match.peers[1].session, &error));
    g_assert_error (error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_DISCONNECTED);
    match_clear (&match);
}

static void
leave_on_desync (LrgRollbackSession *session, gint64 frame, guint peer,
                 guint64 local, guint64 remote, gpointer data)
{
    lrg_rollback_session_leave (session);
}

static void
test_leave_in_handler (void)
{
    Match match;

    /* A game that ends the match from inside a signal, which comes in the
     * middle of reading a packet */
    match_init (&match, 2, 0, 10, 0.0, 0.0, 0.0);
    g_signal_connect (match.peers[0].session, "desync", G_CALLBACK (leave_on_desync), NULL);
    match_run (&match, 42);
    match.peers[1].scenario->arena->x[0] += 1.0f;
    match_run (&match, 40);
    g_assert_cmpuint (match.peers[0].desyncs, ==, 1);
    g_assert_error (match.peers[0].error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_DISCONNECTED);
    g_assert_cmpint (match.peers[1].gone[0], >, 40);
    match_clear (&match);
}

static void
test_kick (void)
{
    Match match;

    match_init (&match, 3, 0, 6, 0.03, 0.02, 0.05);
    match_run (&match, 80);
    lrg_rollback_session_disconnect_player (match.peers[0].session, 1);
    match_run (&match, 100);

    g_assert_error (match.peers[1].error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_DISCONNECTED);
    g_assert_cmpint (match.peers[0].gone[1], ==, match.peers[2].gone[1]);
    g_assert_cmpint (match.peers[0].gone[1], >, 0);
    assert_same_match (&match.peers[0], &match.peers[2], 150);
    match_clear (&match);
}

static void
test_last_one_plays_on (void)
{
    gint64 last[] = { FOREVER, FOREVER };
    Match match;

    match_init (&match, 2, 0, 7, 0.03, 0.0, 0.0);
    match_run (&match, 60);
    match.peers[1].running = FALSE;
    match_run (&match, 200);
    last[1] = match.peers[0].gone[1];
    g_assert_cmpint (last[1], >, 0);
    assert_truth (&match.peers[0], 2, last, 150);
    match_clear (&match);
}

static void
test_never_appeared (void)
{
    gint64 last[] = { FOREVER, DELAY - 1 };
    Match match;

    /* No timeout for somebody who was never there: the game decides */
    match_init (&match, 2, 0, 8, 0.03, 0.0, 0.0);
    match.peers[1].running = FALSE;
    match_run (&match, 200);
    g_assert_cmpint (lrg_rollback_session_get_state (match.peers[0].session), ==,
                     LRG_ROLLBACK_STATE_CONNECTING);
    g_assert_cmpint (lrg_rollback_session_get_player_state (match.peers[0].session, 1), ==,
                     LRG_ROLLBACK_PLAYER_CONNECTING);
    g_assert_cmpint (lrg_rollback_session_get_ping (match.peers[0].session, 1), ==, -1);
    lrg_rollback_session_disconnect_player (match.peers[0].session, 1);
    match_run (&match, 100);
    g_assert_cmpint (lrg_rollback_session_get_state (match.peers[0].session), ==,
                     LRG_ROLLBACK_STATE_RUNNING);
    assert_truth (&match.peers[0], 2, last, 90);
    match_clear (&match);
}

static void
test_broken_link (void)
{
    Match match;
    Peer *in;

    /* 0 and 1 cannot reach each other, both reach 2: one of them has to go,
     * and the rest is one match */
    match_init (&match, 3, 0, 9, 0.03, 0.0, 0.0);
    match_run (&match, 60);
    match.peers[0].wire->cut_mask = 1u << 1;
    match.peers[1].wire->cut_mask = 1u << 0;
    match_run (&match, 250);

    g_assert_true ((match.peers[0].error != NULL) != (match.peers[1].error != NULL));
    in = match.peers[0].error == NULL ? &match.peers[0] : &match.peers[1];
    assert_same_match (in, &match.peers[2], 180);
    match_clear (&match);
}

/*
 * The hard case: a peer dies while some of its last packets reach only some
 * of the others, and soon after it another one that may be the only one to
 * know them. Whoever is left must have cut both at the same frames.
 */
static void
test_crashes_random (void)
{
    guint n_seeds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 4 : 60;
    guint seed;

    for (seed = 1; seed <= n_seeds; seed++)
    {
        g_autoptr(LrgRandomStream) random = lrg_random_stream_new (seed, 77);
        gint64 last[] = { FOREVER, FOREVER, FOREVER, FOREVER };
        Match match;
        guint first = lrg_random_stream_bounded (random, 4);
        guint second = (first + 1 + lrg_random_stream_bounded (random, 3)) % 4;
        Peer *left[2] = { NULL, NULL };
        guint n_left = 0;
        guint i;

        match_init (&match, 4, 0, seed, 0.02 + 0.01 * lrg_random_stream_bounded (random, 6),
                    0.03, 0.15);
        match_run (&match, 60 + lrg_random_stream_bounded (random, 20));
        match.peers[first].wire->cut_mask = lrg_random_stream_bounded (random, 16);
        match_run (&match, 1 + lrg_random_stream_bounded (random, 10));
        match.peers[first].running = FALSE;
        match_run (&match, lrg_random_stream_bounded (random, 90));
        match.peers[second].wire->cut_mask = lrg_random_stream_bounded (random, 16);
        match_run (&match, 1 + lrg_random_stream_bounded (random, 10));
        match.peers[second].running = FALSE;
        match_run (&match, 260);

        for (i = 0; i < 4; i++)
        {
            if (i != first && i != second)
                left[n_left++] = &match.peers[i];
        }
        g_assert_cmpint (left[0]->gone[first], >=, 0);
        g_assert_cmpint (left[0]->gone[second], >=, 0);
        g_assert_cmpint (left[0]->gone[first], ==, left[1]->gone[first]);
        g_assert_cmpint (left[0]->gone[second], ==, left[1]->gone[second]);
        last[first] = left[0]->gone[first];
        last[second] = left[0]->gone[second];
        assert_same_match (left[0], left[1], 150);
        assert_truth (left[0], 4, last, 150);
        match_clear (&match);
    }
}

/* ==========================================================================
 * Time synchronisation
 * ========================================================================== */

/* How far peer 0 is ahead after it had a head start and a faster clock.
 * With @by_hand the game holds the frames itself. */
static gint64
run_drift (gboolean  time_sync,
           gboolean  by_hand,
           guint    *skipped,
           guint    *skipped_slow)
{
    Match match;
    gint64 lead;
    guint t;
    guint i;
    guint held = 0;
    guint last_held = 0;

    match_init (&match, 2, 0, 11, 0.05, 0.0, 0.0);
    for (i = 0; i < 2; i++)
    {
        lrg_rollback_session_set_time_sync (match.peers[i].session, time_sync);
        g_assert_cmpint (lrg_rollback_session_get_time_sync (match.peers[i].session), ==, time_sync);
    }
    for (t = 0; t < 900; t++)
    {
        if (t >= 8)
            peer_tick (&match.peers[1]);
        if (by_hand && t >= last_held + 10 && lrg_rollback_session_get_lead (match.peers[0].session) >= 1.0)
        {
            last_held = t;
            held++;
        }
        else
            peer_tick (&match.peers[0]);
        /* whoever is behind has no lead */
        if (t == 850 && !time_sync && !by_hand)
        {
            g_assert_cmpfloat (lrg_rollback_session_get_lead (match.peers[0].session), >, 2.0);
            g_assert_cmpfloat (lrg_rollback_session_get_lead (match.peers[1].session), ==, 0.0);
        }
        if (t % 50 == 0)
            peer_tick (&match.peers[0]);      /* 2 % fast */
        lrg_loopback_network_advance (match.network, SCENARIO_STEP);
    }
    lead = lrg_rollback_session_get_current_frame (match.peers[0].session) -
           lrg_rollback_session_get_current_frame (match.peers[1].session);
    *skipped = by_hand ? held : lrg_rollback_session_get_skipped_frames (match.peers[0].session);
    *skipped_slow = lrg_rollback_session_get_skipped_frames (match.peers[1].session);
    assert_same_match (&match.peers[0], &match.peers[1], 800);
    match_clear (&match);
    return lead;
}

static void
test_time_sync (void)
{
    guint skipped;
    guint skipped_slow;

    /* Without: ahead until the rollback window stops it, latency and all */
    g_assert_cmpint (run_drift (FALSE, FALSE, &skipped, &skipped_slow), >=, 7);
    g_assert_cmpuint (skipped, ==, 0);

    /* With: the fast one gives way, the slow one never does */
    g_assert_cmpint (ABS (run_drift (TRUE, FALSE, &skipped, &skipped_slow)), <=, 2);
    g_assert_cmpuint (skipped, >=, 15);
    g_assert_cmpuint (skipped_slow, <=, 2);

    /* The game does it itself, by the lead the session measures */
    g_assert_cmpint (ABS (run_drift (FALSE, TRUE, &skipped, &skipped_slow)), <=, 2);
    g_assert_cmpuint (skipped, >=, 15);
    g_assert_cmpuint (skipped_slow, ==, 0);
}

static void
test_ping (void)
{
    Match match;
    gint ping;

    match_init (&match, 2, 0, 12, 0.06, 0.0, 0.0);
    match_run (&match, 200);
    ping = lrg_rollback_session_get_ping (match.peers[0].session, 1);
    /* Two ways of 60 ms, plus the wait for the next poll at both ends */
    g_assert_cmpint (ping, >=, 115);
    g_assert_cmpint (ping, <=, 160);
    match_clear (&match);
}

/* ==========================================================================
 * Spectators
 * ========================================================================== */

static void
test_spectators (void)
{
    const gint64 last[] = { FOREVER, FOREVER };
    Match match;
    Peer *early;
    Peer *late;

    match_init (&match, 2, 0, 21, 0.05, 0.03, 0.15);
    g_assert_true (lrg_rollback_session_add_spectator (match.peers[0].session, SPECTATOR));
    g_assert_false (lrg_rollback_session_add_spectator (match.peers[0].session, SPECTATOR));
    g_assert_false (lrg_rollback_session_add_spectator (match.peers[0].session, 1));
    early = match_add_spectator (&match, 2, SPECTATOR, 0);
    g_assert_cmpint (lrg_rollback_session_get_state (early->session), ==,
                     LRG_ROLLBACK_STATE_CONNECTING);
    match_run (&match, 300);

    /* One more, through the other player, long after the start */
    lrg_rollback_session_add_spectator (match.peers[1].session, SPECTATOR + 1);
    late = match_add_spectator (&match, 3, SPECTATOR + 1, 1);
    match_run (&match, 200);

    g_assert_cmpuint (lrg_rollback_session_get_n_spectators (match.peers[0].session), ==, 1);
    g_assert_cmpint (lrg_rollback_session_get_state (early->session), ==, LRG_ROLLBACK_STATE_RUNNING);
    g_assert_cmpint (lrg_rollback_session_get_state (late->session), ==, LRG_ROLLBACK_STATE_RUNNING);
    g_assert_cmpuint (lrg_rollback_session_get_rollback_count (early->session), ==, 0);
    g_assert_cmpuint (lrg_rollback_session_get_host (late->session), ==, 1);
    g_assert_cmpint (lrg_rollback_session_get_frames_ahead (late->session), <=, 0);
    g_assert_cmpint (lrg_rollback_session_get_last_verified_frame (late->session), >, 400);
    g_assert_cmpint (lrg_rollback_session_get_player_state (late->session, 0), ==,
                     LRG_ROLLBACK_PLAYER_CONNECTED);
    assert_same_match (early, &match.peers[0], 420);
    assert_same_match (late, &match.peers[0], 420);
    assert_truth (early, 2, last, 420);

    /* Players hear nothing of spectators that come and go */
    early->running = FALSE;
    lrg_rollback_session_leave (late->session);
    match_run (&match, 100);
    g_assert_cmpuint (match.peers[0].clients_gone, ==, 1);
    g_assert_cmpuint (match.peers[1].clients_gone, ==, 1);
    g_assert_cmpuint (match.peers[0].interrupted, ==, 0);
    g_assert_cmpuint (lrg_rollback_session_get_n_spectators (match.peers[0].session), ==, 0);
    assert_truth (&match.peers[0], 2, last, 560);
    match_clear (&match);
}

static void
test_spectator_sees_drop (void)
{
    Match match;
    Peer *spectator;

    match_init (&match, 3, 0, 22, 0.03, 0.01, 0.05);
    lrg_rollback_session_add_spectator (match.peers[0].session, SPECTATOR);
    spectator = match_add_spectator (&match, 3, SPECTATOR, 0);
    match_run (&match, 80);
    match.peers[2].running = FALSE;
    match_run (&match, 200);
    g_assert_cmpint (spectator->gone[2], ==, -1);
    g_assert_cmpint (lrg_rollback_session_get_player_state (spectator->session, 2), ==,
                     LRG_ROLLBACK_PLAYER_VACANT);
    assert_same_match (spectator, &match.peers[1], 180);

    /* It ends with its host: at once when that says goodbye */
    lrg_rollback_session_leave (match.peers[0].session);
    match_run (&match, 10);
    g_assert_error (spectator->error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_DISCONNECTED);
    match_clear (&match);
}

static void
test_spectator_pauses (void)
{
    guint t;
    Match match;
    Peer *spectator;

    match_init (&match, 2, 0, 23, 0.02, 0.0, 0.0);
    lrg_rollback_session_add_spectator (match.peers[0].session, SPECTATOR);
    spectator = match_add_spectator (&match, 2, SPECTATOR, 0);
    match_run (&match, 60);

    /* Paused, it only polls: ten seconds pile up, more than its ring takes */
    spectator->running = FALSE;
    for (t = 0; t < 600; t++)
    {
        g_autoptr(GError) error = NULL;

        match_run (&match, 1);
        g_assert_true (lrg_rollback_session_poll (spectator->session, &error));
    }
    g_assert_cmpint (lrg_rollback_session_get_frames_ahead (spectator->session), <, -500);
    spectator->running = TRUE;
    match_run (&match, 150);
    g_assert_cmpint (lrg_rollback_session_get_frames_ahead (spectator->session), >, -20);
    assert_same_match (spectator, &match.peers[1], 750);
    match_clear (&match);
}

static void
test_spectator_too_slow (void)
{
    guint t;
    Match match;
    Peer *spectator;

    if (g_getenv ("LRG_TEST_MEMCHECK") != NULL)
    {
        g_test_skip ("a minute of play");
        return;
    }
    match_init (&match, 2, 0, 24, 0.0, 0.0, 0.0);
    lrg_rollback_session_add_spectator (match.peers[0].session, SPECTATOR);
    spectator = match_add_spectator (&match, 2, SPECTATOR, 0);
    match_run (&match, 60);
    spectator->running = FALSE;
    for (t = 0; t < 3900; t++)
    {
        match_run (&match, 1);
        lrg_rollback_session_poll (spectator->session, NULL);
    }
    g_assert_cmpuint (match.peers[0].clients_gone, ==, 1);

    /* Dropped, not banned: it can start over */
    lrg_rollback_session_add_spectator (match.peers[0].session, SPECTATOR);
    spectator = match_add_spectator (&match, 2, SPECTATOR, 0);
    match_run (&match, 60);
    assert_same_match (spectator, &match.peers[1], 3950);

    g_assert_true (lrg_rollback_session_remove_spectator (match.peers[0].session, SPECTATOR));
    g_assert_false (lrg_rollback_session_remove_spectator (match.peers[0].session, SPECTATOR));
    match_run (&match, 5);
    g_assert_error (spectator->error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_DISCONNECTED);
    match_clear (&match);
}

static void
test_large_state (void)
{
    Match match;
    Peer *spectator;
    guint t;

    /* 150 pieces, a fifth of them lost, some out of order */
    memset (&match, 0, sizeof (match));
    match.n_slots = 2;
    match.blob = TRUE;
    match.network = lrg_loopback_network_new (25);
    lrg_loopback_network_set_latency (match.network, 0.04, 0.03);
    lrg_loopback_network_set_loss (match.network, 0.2, 0.05);
    match_add_player (&match, 0, 0);
    match_add_player (&match, 1, 0);
    match_run (&match, 50);
    lrg_rollback_session_add_spectator (match.peers[0].session, SPECTATOR);
    spectator = match_add_spectator (&match, 2, SPECTATOR, 0);
    for (t = 0; t < 60 && lrg_rollback_session_get_state (spectator->session) ==
                          LRG_ROLLBACK_STATE_CONNECTING; t++)
        match_run (&match, 1);
    g_assert_cmpint (lrg_rollback_session_get_state (spectator->session), ==,
                     LRG_ROLLBACK_STATE_SYNCHRONIZING);
    match_run (&match, 200);
    assert_same_match (spectator, &match.peers[1], 200);
    match_clear (&match);
}

static void
test_state_does_not_fit (void)
{
    Match match;
    Peer *spectator;

    /* Another number of players */
    match_init (&match, 2, 0, 26, 0.0, 0.0, 0.0);
    lrg_rollback_session_add_spectator (match.peers[0].session, SPECTATOR);
    match.n_slots = 3;
    spectator = match_add_spectator (&match, 2, SPECTATOR, 0);
    match_run (&match, 20);
    g_assert_error (spectator->error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_INCOMPATIBLE);

    /* Other objects */
    match.n_slots = 2;
    match.blob = TRUE;
    lrg_rollback_session_add_spectator (match.peers[0].session, SPECTATOR + 1);
    spectator = match_add_spectator (&match, 3, SPECTATOR + 1, 0);
    match_run (&match, 20);
    g_assert_error (spectator->error, G_IO_ERROR, G_IO_ERROR_INVALID_DATA);
    g_assert_cmpint (lrg_rollback_session_get_state (spectator->session), ==,
                     LRG_ROLLBACK_STATE_DISCONNECTED);
    match_clear (&match);
}

/* ==========================================================================
 * Late joiners
 * ========================================================================== */

static void
assert_joined (Match *match,
               guint  player)
{
    gint64 first = match->peers[player].joined[player];
    guint i;

    g_assert_no_error (match->peers[player].error);
    g_assert_cmpint (first, >, 0);
    for (i = 0; i < match->n_slots; i++)
    {
        if (match->peers[i].running && match->peers[i].error == NULL)
            g_assert_cmpint (match->peers[i].joined[player], ==, first);
    }
    g_assert_cmpint (lrg_rollback_session_get_state (match->peers[player].session), ==,
                     LRG_ROLLBACK_STATE_RUNNING);
}

static void
test_late_join (void)
{
    Match match;
    Peer *joiner;
    gfloat x;
    gint64 before;

    match_init (&match, 3, 1u << 2, 31, 0.05, 0.03, 0.10);
    match_run (&match, 200);
    g_assert_true (lrg_rollback_session_admit_player (match.peers[0].session, 2, NULL));
    joiner = match_add_joiner (&match, 2, 0);
    g_assert_cmpint (lrg_rollback_session_get_player_state (joiner->session, 1), ==,
                     LRG_ROLLBACK_PLAYER_CONNECTING);
    before = lrg_rollback_session_get_current_frame (match.peers[1].session);
    match_run (&match, 200);

    assert_joined (&match, 2);
    assert_same_match (joiner, &match.peers[0], 330);
    assert_same_match (joiner, &match.peers[1], 330);

    /* The others hardly noticed */
    g_assert_cmpint (lrg_rollback_session_get_current_frame (match.peers[1].session), >=, before + 185);

    /* It plays: its input moves its box, on the other peers too */
    x = match.peers[1].scenario->arena->x[2];
    match_run (&match, 7);
    g_assert_cmpfloat (x, !=, match.peers[1].scenario->arena->x[2]);

    /* And it is one of them: gone, it is missed by both */
    joiner->running = FALSE;
    match_run (&match, 150);
    g_assert_cmpint (match.peers[0].gone[2], ==, match.peers[1].gone[2]);
    g_assert_cmpint (match.peers[0].gone[2], >, 300);
    assert_same_match (&match.peers[0], &match.peers[1], 450);
    match_clear (&match);
}

static void
test_rejoin (void)
{
    Match match;
    guint round;

    /* The same slot changes hands again and again, once with the host's own */
    match_init (&match, 3, 0, 32, 0.03, 0.02, 0.10);
    match_run (&match, 60);
    for (round = 0; round < 4; round++)
    {
        guint player = round == 2 ? 0 : 1;
        guint host = player == 0 ? 1 : 0;
        gint64 frame;

        if (round == 1)
            lrg_rollback_session_leave (match.peers[player].session);
        match.peers[player].running = FALSE;
        match_run (&match, 100);
        g_assert_cmpint (match.peers[2].gone[player], >, 0);
        g_assert_cmpuint (lrg_rollback_session_get_host (match.peers[2].session), ==, host);
        g_assert_true (lrg_rollback_session_admit_player (match.peers[host].session, player, NULL));
        match_add_joiner (&match, player, host);
        match_run (&match, 150);
        assert_joined (&match, player);
        frame = lrg_rollback_session_get_current_frame (match.peers[2].session);
        assert_same_match (&match.peers[0], &match.peers[1], frame - 60);
        assert_same_match (&match.peers[2], &match.peers[1], frame - 60);
    }
    match_clear (&match);
}

static void
test_admit_errors (void)
{
    g_autoptr(GError) error = NULL;
    Match match;
    guint t;

    match_init (&match, 3, 1u << 2, 33, 0.02, 0.0, 0.0);
    match_run (&match, 30);
    g_assert_false (lrg_rollback_session_admit_player (match.peers[1].session, 2, &error));
    g_assert_error (error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_FAILED);
    g_clear_error (&error);
    g_assert_false (lrg_rollback_session_admit_player (match.peers[0].session, 1, &error));
    g_assert_error (error, LRG_REPLAY_ERROR, LRG_REPLAY_ERROR_FAILED);

    /* Not admitted: nobody answers, and nobody minds */
    match_add_joiner (&match, 2, 0);
    match_run (&match, 60);
    g_assert_cmpint (lrg_rollback_session_get_state (match.peers[2].session), ==,
                     LRG_ROLLBACK_STATE_CONNECTING);
    g_assert_cmpint (lrg_rollback_session_get_player_state (match.peers[0].session, 2), ==,
                     LRG_ROLLBACK_PLAYER_VACANT);

    /* Admitted, then given up before it is through */
    g_assert_true (lrg_rollback_session_admit_player (match.peers[0].session, 2, NULL));
    match_run (&match, 1);
    lrg_rollback_session_leave (match.peers[2].session);
    match_run (&match, 5);
    g_assert_cmpuint (match.peers[0].clients_gone, ==, 1);
    g_assert_cmpint (match.peers[0].joined[2], ==, -2);

    /* Given up just when it was let in: a player like any other then, that
     * came and went at the same frames for everybody */
    g_assert_true (lrg_rollback_session_admit_player (match.peers[0].session, 2, NULL));
    match_add_joiner (&match, 2, 0);
    for (t = 0; t < 60 && match.peers[0].joined[2] == -2; t++)
        match_run (&match, 1);
    g_assert_cmpuint (t, <, 60);
    lrg_rollback_session_leave (match.peers[2].session);
    match_run (&match, 100);
    g_assert_cmpuint (match.peers[0].clients_gone, ==, 1);
    g_assert_cmpint (match.peers[0].gone[2], !=, -2);
    g_assert_cmpint (match.peers[0].gone[2], ==, match.peers[1].gone[2]);
    assert_same_match (&match.peers[0], &match.peers[1], 150);
    match_clear (&match);
}

/*
 * The host dies at any moment of somebody's joining: the others must agree
 * whether, and from which frame on, the new player is in.
 */
static void
test_join_host_dies (void)
{
    guint n_seeds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 4 : 60;
    guint n_in = 0;
    guint n_out = 0;
    guint seed;

    for (seed = 1; seed <= n_seeds; seed++)
    {
        g_autoptr(LrgRandomStream) random = lrg_random_stream_new (seed, 78);
        Match match;
        gint64 frame;

        match_init (&match, 4, 1u << 3, seed, 0.02 + 0.01 * lrg_random_stream_bounded (random, 5),
                    0.03, 0.15);
        match_run (&match, 80);
        lrg_rollback_session_admit_player (match.peers[0].session, 3, NULL);
        match_add_joiner (&match, 3, 0);
        match_run (&match, 2 + lrg_random_stream_bounded (random, 24));
        match.peers[0].wire->cut_mask = lrg_random_stream_bounded (random, 16);
        match_run (&match, 1 + lrg_random_stream_bounded (random, 8));
        match.peers[0].running = FALSE;
        match_run (&match, 260);

        frame = lrg_rollback_session_get_current_frame (match.peers[1].session);
        g_assert_cmpint (frame, >, 200);
        g_assert_cmpint (match.peers[1].gone[0], ==, match.peers[2].gone[0]);
        g_assert_cmpint (match.peers[1].joined[3], ==, match.peers[2].joined[3]);
        assert_same_match (&match.peers[1], &match.peers[2], frame - 60);
        if (match.peers[1].joined[3] != -2 && match.peers[1].gone[3] == -2)
        {
            assert_same_match (&match.peers[3], &match.peers[2], frame - 60);
            n_in++;
        }
        else
            n_out++;
        match_clear (&match);
    }
    if (n_seeds >= 60)
    {
        g_assert_cmpuint (n_in, >, 5);
        g_assert_cmpuint (n_out, >, 5);
    }
}

/* ==========================================================================
 * The wire
 * ========================================================================== */

static void
test_packet_size (void)
{
    static const gchar *names[LRG_INPUT_SNAPSHOT_MAX_ACTIONS + 1];
    gchar storage[LRG_INPUT_SNAPSHOT_MAX_ACTIONS][8];
    Match match;
    guint t;
    guint i;
    guint a;

    /* Every action an axis, a bad line, a spectator: the largest packets */
    for (a = 0; a < LRG_INPUT_SNAPSHOT_MAX_ACTIONS; a++)
    {
        g_snprintf (storage[a], sizeof (storage[a]), "a%u", a);
        names[a] = storage[a];
    }
    match_init (&match, 4, 0, 41, 0.10, 0.03, 0.10);
    lrg_rollback_session_add_spectator (match.peers[0].session, SPECTATOR);
    match_add_spectator (&match, 4, SPECTATOR, 0);
    for (i = 0; i < 5; i++)
        lrg_simulation_set_actions (match.peers[i].scenario->simulation, names);
    for (t = 0; t < 400; t++)
    {
        for (i = 0; i < 5; i++)
        {
            g_autoptr(LrgInputSnapshot) input = lrg_input_snapshot_new ();

            for (a = 0; a < LRG_INPUT_SNAPSHOT_MAX_ACTIONS; a++)
                lrg_input_snapshot_set_axis (input, a, 0.01f * (t + a + i + 1));
            lrg_rollback_session_advance_frame (match.peers[i].session, input,
                                                &match.peers[i].error);
            peer_note_sums (&match.peers[i]);
        }
        lrg_loopback_network_advance (match.network, SCENARIO_STEP);
    }
    for (i = 0; i < 5; i++)
        g_assert_cmpuint (match.peers[i].wire->largest, <=, LRG_ROLLBACK_MAX_PACKET);
    g_assert_cmpuint (match.peers[0].wire->largest, >, 800);
    /* Four such inputs fill a datagram: slow over 200 ms, but it goes on */
    assert_same_match (&match.peers[0], &match.peers[3], 50);
    assert_same_match (&match.peers[4], &match.peers[3], 50);
    match_clear (&match);
}

static void
test_hostile_packets (void)
{
    g_autoptr(LrgRandomStream) random = lrg_random_stream_new (42, 1);
    guint n_rounds = g_getenv ("LRG_TEST_MEMCHECK") != NULL ? 10 : 150;
    guint round;

    /* Real packets with bytes changed, cut short or made up. They may end
     * a session, which trusts its peers, but nothing else. */
    for (round = 0; round < n_rounds; round++)
    {
        Match match;
        guint n;

        match_init (&match, 3, 1u << 2, round + 1, 0.02, 0.01, 0.0);
        lrg_rollback_session_add_spectator (match.peers[0].session, SPECTATOR);
        match_add_spectator (&match, 3, SPECTATOR, 0);
        lrg_rollback_session_admit_player (match.peers[0].session, 2, NULL);
        match_add_joiner (&match, 2, 0);
        for (n = 0; n < 60; n++)
        {
            guint from = lrg_random_stream_bounded (random, 4);
            guint to = lrg_random_stream_bounded (random, 4);
            GBytes *sent = match.peers[from].wire->last_sent;
            g_autofree guint8 *bytes = NULL;
            gsize size;
            guint changes;

            match_run (&match, 1);
            sent = match.peers[from].wire->last_sent;
            if (sent == NULL)
                continue;
            size = g_bytes_get_size (sent);
            bytes = g_memdup2 (g_bytes_get_data (sent, NULL), size);
            for (changes = lrg_random_stream_bounded (random, 6); changes > 0; changes--)
                bytes[lrg_random_stream_bounded (random, (guint32) size)] =
                    (guint8) lrg_random_stream_bounded (random, 256);
            if (lrg_random_stream_bounded (random, 4) == 0)
                size = lrg_random_stream_bounded (random, (guint32) size + 1);
            match.peers[to].wire->injected_from = from == 3 ? SPECTATOR : from;
            g_queue_push_tail (&match.peers[to].wire->injected, g_bytes_new (bytes, size));
        }
        match_run (&match, 20);
        match_clear (&match);
    }
}

static void
test_settings (void)
{
    g_autoptr(GEnumClass) states = g_type_class_ref (LRG_TYPE_ROLLBACK_STATE);
    g_autoptr(GEnumClass) players = g_type_class_ref (LRG_TYPE_ROLLBACK_PLAYER_STATE);
    g_autoptr(GEnumClass) errors = g_type_class_ref (LRG_TYPE_REPLAY_ERROR);
    guint notify = 0;
    Match match;

    g_assert_nonnull (g_enum_get_value (states, LRG_ROLLBACK_STATE_DISCONNECTED));
    g_assert_nonnull (g_enum_get_value (players, LRG_ROLLBACK_PLAYER_VACANT));
    g_assert_nonnull (g_enum_get_value (errors, LRG_REPLAY_ERROR_DISCONNECTED));

    match_init (&match, 2, 0, 51, 0.0, 0.0, 0.0);
    g_assert_cmpuint (lrg_rollback_session_get_disconnect_timeout (match.peers[0].session, &notify),
                      ==, 1000);
    g_assert_cmpuint (notify, ==, 300);

    /* No timeout: silence is told of, and then waited out */
    lrg_rollback_session_set_disconnect_timeout (match.peers[0].session, 0, 300);
    match_run (&match, 30);
    match.peers[1].running = FALSE;
    match_run (&match, 600);
    g_assert_cmpuint (match.peers[0].interrupted, ==, 1);
    g_assert_cmpint (match.peers[0].gone[1], ==, -2);

    /* The real clock works too */
    lrg_rollback_session_set_time_func (match.peers[0].session, NULL, NULL, NULL);
    g_assert_true (lrg_rollback_session_poll (match.peers[0].session, NULL));
    match_clear (&match);
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/rollback-session/leaving/vacant-slot", test_vacant_slot);
    g_test_add_func ("/rollback-session/leaving/crash", test_crash);
    g_test_add_func ("/rollback-session/leaving/interruption-ends", test_interruption_ends);
    g_test_add_func ("/rollback-session/leaving/long-sleep", test_long_sleep);
    g_test_add_func ("/rollback-session/leaving/leave", test_leave);
    g_test_add_func ("/rollback-session/leaving/leave-in-handler", test_leave_in_handler);
    g_test_add_func ("/rollback-session/leaving/kick", test_kick);
    g_test_add_func ("/rollback-session/leaving/last-one", test_last_one_plays_on);
    g_test_add_func ("/rollback-session/leaving/never-appeared", test_never_appeared);
    g_test_add_func ("/rollback-session/leaving/broken-link", test_broken_link);
    g_test_add_func ("/rollback-session/leaving/crashes-random", test_crashes_random);
    g_test_add_func ("/rollback-session/time/sync", test_time_sync);
    g_test_add_func ("/rollback-session/time/ping", test_ping);
    g_test_add_func ("/rollback-session/spectator/watch", test_spectators);
    g_test_add_func ("/rollback-session/spectator/sees-drop", test_spectator_sees_drop);
    g_test_add_func ("/rollback-session/spectator/pauses", test_spectator_pauses);
    g_test_add_func ("/rollback-session/spectator/too-slow", test_spectator_too_slow);
    g_test_add_func ("/rollback-session/spectator/large-state", test_large_state);
    g_test_add_func ("/rollback-session/spectator/does-not-fit", test_state_does_not_fit);
    g_test_add_func ("/rollback-session/join/late", test_late_join);
    g_test_add_func ("/rollback-session/join/rejoin", test_rejoin);
    g_test_add_func ("/rollback-session/join/errors", test_admit_errors);
    g_test_add_func ("/rollback-session/join/host-dies", test_join_host_dies);
    g_test_add_func ("/rollback-session/wire/packet-size", test_packet_size);
    g_test_add_func ("/rollback-session/wire/hostile", test_hostile_packets);
    g_test_add_func ("/rollback-session/settings", test_settings);

    return g_test_run ();
}
