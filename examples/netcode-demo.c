/* netcode-demo.c - A rollback match people come to and go from, headless
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * Three slots, two players at first, a bad line (60 ms, jitter, 8 % loss):
 *
 *   0 s   players 0 and 1 start, slot 2 is vacant
 *   2 s   a spectator starts to watch through player 0
 *   4 s   player 2 joins the running match
 *   8 s   player 1's program crashes; the others go on after the timeout
 *   12 s  player 1 comes back into its slot
 *   16 s  the end: everybody must have the same checksum
 *
 * Then two players exchange inputs over real UDP sockets on 127.0.0.1,
 * encrypted and authenticated with a match key, and a third party with the
 * wrong key gets nowhere.
 *
 * Exits with 1 if anything is not as it should be.
 */

#include <libregnum.h>
#include <stdlib.h>

#define N_SLOTS    (3)
#define N_SEATS    (N_SLOTS + 1)   /* and the spectator */
#define SPECTATOR  (100)           /* its address: any above the players' */
#define SECOND     (60)

/* ==========================================================================
 * The game: a dot per player that its two axes push about. What a tick
 * changes is in one LrgSimStateful, as the determinism contract asks.
 * ========================================================================== */

#define DEMO_TYPE_DOTS (demo_dots_get_type ())
G_DECLARE_FINAL_TYPE (DemoDots, demo_dots, DEMO, DOTS, GObject)

struct _DemoDots
{
    GObject parent_instance;
    gfloat  x[N_SLOTS];
    gfloat  y[N_SLOTS];
};

static void
demo_dots_save (LrgSimStateful *stateful,
                LrgStateBuffer *buffer)
{
    DemoDots *self = DEMO_DOTS (stateful);
    guint p;

    for (p = 0; p < N_SLOTS; p++)
    {
        lrg_state_buffer_write_float (buffer, self->x[p]);
        lrg_state_buffer_write_float (buffer, self->y[p]);
    }
}

static gboolean
demo_dots_load (LrgSimStateful  *stateful,
                LrgStateBuffer  *buffer,
                GError         **error)
{
    DemoDots *self = DEMO_DOTS (stateful);
    guint p;

    for (p = 0; p < N_SLOTS; p++)
    {
        self->x[p] = lrg_state_buffer_read_float (buffer);
        self->y[p] = lrg_state_buffer_read_float (buffer);
    }
    return lrg_state_buffer_check (buffer, error);
}

static void
demo_dots_stateful_init (LrgSimStatefulInterface *iface)
{
    iface->save_state = demo_dots_save;
    iface->load_state = demo_dots_load;
}

G_DEFINE_FINAL_TYPE_WITH_CODE (DemoDots, demo_dots, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_SIM_STATEFUL,
                                                      demo_dots_stateful_init))

static void
demo_dots_class_init (DemoDotsClass *klass)
{
}

static void
demo_dots_init (DemoDots *self)
{
}

static const gchar *const actions[] = { "x", "y", NULL };

static void
on_tick (LrgSimulation *sim,
         guint64        tick,
         gdouble        step,
         DemoDots      *dots)
{
    guint p;

    for (p = 0; p < N_SLOTS; p++)
    {
        dots->x[p] += 5.0f * (gfloat) step * lrg_simulation_get_axis (sim, p, "x");
        dots->y[p] += 5.0f * (gfloat) step * lrg_simulation_get_axis (sim, p, "y");
    }
}

static LrgSimulation *
new_game (void)
{
    LrgSimulation *sim = lrg_simulation_new (20261226);
    g_autoptr(DemoDots) dots = g_object_new (DEMO_TYPE_DOTS, NULL);

    lrg_simulation_set_n_players (sim, N_SLOTS);
    lrg_simulation_set_actions (sim, actions);
    lrg_simulation_add_object (sim, G_OBJECT (dots));
    g_signal_connect_object (sim, "tick", G_CALLBACK (on_tick), dots, 0);
    return sim;
}

/* What a player does with the stick at some moment */
static LrgInputSnapshot *
play (guint  player,
      gint64 frame)
{
    LrgInputSnapshot *input = lrg_input_snapshot_new ();

    lrg_input_snapshot_set_axis (input, 0, (frame / 23 + player) % 3 == 0 ? 1.0f : -0.25f);
    lrg_input_snapshot_set_axis (input, 1, (frame / 31 + player) % 2 == 0 ? 0.5f : -0.5f);
    return input;
}

/* ==========================================================================
 * 1: a match on a simulated network
 * ========================================================================== */

static const gchar *const names[N_SEATS] = { "player 0", "player 1", "player 2", "spectator" };

/* Seconds since the network began, as the sessions' clock */
static gint64
network_clock (gpointer network)
{
    return (gint64) (lrg_loopback_network_get_time (network) * 1e6);
}

static void
say (LrgRollbackSession *session,
     const gchar        *text,
     guint               player,
     gint64              frame)
{
    g_print ("  %-9s sees player %u %s frame %" G_GINT64_FORMAT "\n",
             (const gchar *) g_object_get_data (G_OBJECT (session), "name"), player, text, frame);
}

static void
on_interrupted (LrgRollbackSession *session,
                guint               player,
                guint               remaining_ms,
                gpointer            data)
{
    g_print ("  %-9s waits for player %u, %u ms at most\n",
             (const gchar *) g_object_get_data (G_OBJECT (session), "name"), player, remaining_ms);
}

static void
on_disconnected (LrgRollbackSession *session,
                 guint               player,
                 gint64              last_frame,
                 gpointer            data)
{
    if (last_frame >= 0)
        say (session, "gone after", player, last_frame);
}

static void
on_joined (LrgRollbackSession *session,
           guint               player,
           gint64              first_frame,
           gpointer            data)
{
    say (session, "in from", player, first_frame);
}

static LrgRollbackSession *
seat (LrgLoopbackNetwork *network,
      guint               index,
      gboolean            late)
{
    g_autoptr(LrgSimulation) sim = new_game ();
    g_autoptr(LrgLoopbackTransport) transport = NULL;
    LrgRollbackSession *session;

    transport = lrg_loopback_network_create_endpoint (network, index < N_SLOTS ? index : SPECTATOR);
    if (index >= N_SLOTS)
        session = lrg_rollback_session_new_spectator (sim, LRG_ROLLBACK_TRANSPORT (transport), 0);
    else if (late)
        session = lrg_rollback_session_new_joiner (sim, LRG_ROLLBACK_TRANSPORT (transport), index, 0);
    else
    {
        session = lrg_rollback_session_new (sim, LRG_ROLLBACK_TRANSPORT (transport), index);
        lrg_rollback_session_set_player_vacant (session, 2, TRUE);
    }
    lrg_rollback_session_set_time_func (session, network_clock, g_object_ref (network), g_object_unref);
    lrg_rollback_session_set_disconnect_timeout (session, 1500, 400);
    g_object_set_data (G_OBJECT (session), "name", (gpointer) names[index]);
    g_signal_connect (session, "player-interrupted", G_CALLBACK (on_interrupted), NULL);
    g_signal_connect (session, "player-disconnected", G_CALLBACK (on_disconnected), NULL);
    g_signal_connect (session, "player-joined", G_CALLBACK (on_joined), NULL);
    return session;
}

static gboolean
run_match (GError **error)
{
    g_autoptr(LrgLoopbackNetwork) network = lrg_loopback_network_new (12);
    LrgRollbackSession *seats[N_SEATS] = { NULL };
    gboolean ok = TRUE;
    gint64 verified;
    guint64 expected = 0;
    guint tick;
    guint i;

    lrg_loopback_network_set_latency (network, 0.06, 0.02);
    lrg_loopback_network_set_loss (network, 0.08, 0.01);
    seats[0] = seat (network, 0, FALSE);
    seats[1] = seat (network, 1, FALSE);

    for (tick = 0; tick < 16 * SECOND && ok; tick++)
    {
        switch (tick)
        {
        case 2 * SECOND:
            g_print ("2 s: somebody wants to watch\n");
            lrg_rollback_session_add_spectator (seats[0], SPECTATOR);
            seats[N_SLOTS] = seat (network, N_SLOTS, TRUE);
            break;
        case 4 * SECOND:
            g_print ("4 s: player 2 comes late\n");
            ok = lrg_rollback_session_admit_player (seats[0], 2, error);
            seats[2] = seat (network, 2, TRUE);
            break;
        case 8 * SECOND:
            g_print ("8 s: player 1's program crashes\n");
            g_clear_object (&seats[1]);
            break;
        case 12 * SECOND:
            g_print ("12 s: player 1 is back\n");
            ok = lrg_rollback_session_admit_player (seats[0], 1, error);
            seats[1] = seat (network, 1, TRUE);
            break;
        default:
            break;
        }

        for (i = 0; i < N_SEATS && ok; i++)
        {
            g_autoptr(LrgInputSnapshot) input = NULL;
            GError *problem = NULL;

            if (seats[i] == NULL)
                continue;
            if (i < N_SLOTS)
                input = play (i, lrg_rollback_session_get_current_frame (seats[i]));
            lrg_rollback_session_advance_frame (seats[i], input, &problem);
            if (problem != NULL)
            {
                g_propagate_error (error, problem);
                ok = FALSE;
            }
        }
        lrg_loopback_network_advance (network, 1.0 / SECOND);
    }

    /* Everybody at the newest frame all have made sure of */
    verified = G_MAXINT64;
    for (i = 0; i < N_SEATS && ok; i++)
        verified = MIN (verified, lrg_rollback_session_get_last_verified_frame (seats[i]));
    for (i = 0; i < N_SEATS && ok; i++)
    {
        guint64 checksum = 0;

        if (!lrg_rollback_session_lookup_checksum (seats[i], verified, &checksum) ||
            lrg_rollback_session_get_desync_frame (seats[i]) >= 0)
            ok = FALSE;
        if (i == 0)
            expected = checksum;
        ok = ok && checksum == expected;
        g_print ("%-9s frame %" G_GINT64_FORMAT ", checksum at %" G_GINT64_FORMAT ": %016"
                 G_GINT64_MODIFIER "x, %u rollbacks, %u frames held for time sync\n", names[i],
                 lrg_rollback_session_get_current_frame (seats[i]), verified, checksum,
                 lrg_rollback_session_get_rollback_count (seats[i]),
                 lrg_rollback_session_get_skipped_frames (seats[i]));
    }
    ok = ok && verified > 14 * SECOND;
    for (i = 0; i < N_SEATS; i++)
        g_clear_object (&seats[i]);
    return ok;
}

/* ==========================================================================
 * 2: secure links
 * ========================================================================== */

static void
send_text (LrgUdpTransport *transport,
           guint            peer,
           const gchar     *text)
{
    g_autoptr(GBytes) packet = g_bytes_new (text, strlen (text) + 1);

    lrg_rollback_transport_send (LRG_ROLLBACK_TRANSPORT (transport), peer, packet);
}

/* Both ends talk for a moment; returns what B hears from A at last */
static gchar *
talk (LrgUdpTransport *a,
      LrgUdpTransport *b)
{
    gchar *heard = NULL;
    guint i;

    for (i = 0; i < 100 && heard == NULL; i++)
    {
        GBytes *packet;
        guint from;

        send_text (a, 1, "jump");
        send_text (b, 0, "duck");
        g_usleep (500);
        while ((packet = lrg_rollback_transport_receive (LRG_ROLLBACK_TRANSPORT (a), &from)) != NULL)
            g_bytes_unref (packet);
        while ((packet = lrg_rollback_transport_receive (LRG_ROLLBACK_TRANSPORT (b), &from)) != NULL)
        {
            g_free (heard);
            heard = g_strdup (g_bytes_get_data (packet, NULL));
            g_bytes_unref (packet);
        }
    }
    return heard;
}

static gboolean
run_secure_links (GError **error)
{
    /* The lobby makes the key and gives it to the players over TLS */
    g_autoptr(GBytes) key = lrg_udp_transport_generate_key ();
    g_autoptr(GBytes) wrong = lrg_udp_transport_generate_key ();
    g_autoptr(LrgUdpTransport) a = lrg_udp_transport_new ("127.0.0.1", 0, error);
    g_autoptr(LrgUdpTransport) b = NULL;
    g_autofree gchar *heard = NULL;
    g_autofree gchar *forged = NULL;

    if (a == NULL || (b = lrg_udp_transport_new ("127.0.0.1", 0, error)) == NULL)
        return FALSE;
    if (!lrg_udp_transport_set_key (a, 0, key, error) ||
        !lrg_udp_transport_set_key (b, 1, key, error) ||
        !lrg_udp_transport_add_peer (a, 1, "127.0.0.1", lrg_udp_transport_get_port (b), error) ||
        !lrg_udp_transport_add_peer (b, 0, "127.0.0.1", lrg_udp_transport_get_port (a), error))
        return FALSE;
    heard = talk (a, b);
    g_print ("same key:  B hears \"%s\"\n", heard != NULL ? heard : "nothing");

    /* Somebody at A's address, but without the key */
    if (!lrg_udp_transport_set_peer_key (a, 1, wrong, error))
        return FALSE;
    forged = talk (a, b);
    g_print ("wrong key: B hears \"%s\", %" G_GUINT64_FORMAT " datagrams refused\n",
             forged != NULL ? forged : "nothing", lrg_udp_transport_get_n_rejected (b));
    return g_strcmp0 (heard, "jump") == 0 && forged == NULL &&
           lrg_udp_transport_get_n_rejected (b) > 0;
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr(GError) error = NULL;
    gboolean ok;

    ok = run_match (&error);
    if (error == NULL)
        ok = run_secure_links (&error) && ok;
    if (error != NULL)
        g_printerr ("netcode-demo: %s\n", error->message);
    g_print ("%s\n", ok && error == NULL ? "all as it should be" : "FAILED");
    return ok && error == NULL ? EXIT_SUCCESS : EXIT_FAILURE;
}
