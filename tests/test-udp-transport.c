/* test-udp-transport.c
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * The secure links of LrgUdpTransport on 127.0.0.1. An attacker between
 * the two ends sees and handles every datagram: each end knows the other
 * under the attacker's address, so every test decides what gets through,
 * changed or not, now or later.
 */

#include "replay-scenario.h"

#include <gio/gio.h>
#include <string.h>

typedef struct
{
    LrgUdpTransport *a;            /* player 0 */
    LrgUdpTransport *b;            /* player 1 */
    GSocket         *as_a;         /* what B takes for A */
    GSocket         *as_b;         /* what A takes for B */
    guint16          port_as_a;
    guint16          port_as_b;
    GPtrArray       *from_a;       /* GBytes, everything A sent */
    GPtrArray       *from_b;
} Wire;

static GSocket *
open_socket (guint16 *port)
{
    g_autoptr(GInetAddress) inet = g_inet_address_new_from_string ("127.0.0.1");
    g_autoptr(GSocketAddress) address = g_inet_socket_address_new (inet, 0);
    g_autoptr(GSocketAddress) local = NULL;
    g_autoptr(GError) error = NULL;
    GSocket *socket;

    socket = g_socket_new (G_SOCKET_FAMILY_IPV4, G_SOCKET_TYPE_DATAGRAM, G_SOCKET_PROTOCOL_UDP, &error);
    g_assert_no_error (error);
    g_socket_set_blocking (socket, FALSE);
    g_assert_true (g_socket_bind (socket, address, FALSE, &error));
    local = g_socket_get_local_address (socket, &error);
    g_assert_no_error (error);
    *port = g_inet_socket_address_get_port (G_INET_SOCKET_ADDRESS (local));
    return socket;
}

static void
inject (GSocket       *from,
        guint16        to,
        gconstpointer  data,
        gsize          size)
{
    g_autoptr(GInetAddress) inet = g_inet_address_new_from_string ("127.0.0.1");
    g_autoptr(GSocketAddress) address = g_inet_socket_address_new (inet, to);

    g_assert_cmpint (g_socket_send_to (from, address, data, size, NULL, NULL), ==, (gssize) size);
}

static void
inject_bytes (GSocket *from,
              guint16  to,
              GBytes  *bytes)
{
    inject (from, to, g_bytes_get_data (bytes, NULL), g_bytes_get_size (bytes));
}

/* The next datagram waiting, or NULL; loopback delivers at once */
static GBytes *
intercept (GSocket   *socket,
           GPtrArray *log)
{
    guint8 buffer[2048];
    gssize size = g_socket_receive (socket, (gchar *) buffer, sizeof (buffer), NULL, NULL);
    GBytes *bytes;

    if (size < 0)
        return NULL;
    bytes = g_bytes_new (buffer, (gsize) size);
    g_ptr_array_add (log, g_bytes_ref (bytes));
    return bytes;
}

static LrgUdpTransport *
open_end (guint    number,
          GBytes  *key,
          guint16  peer_port)
{
    g_autoptr(GError) error = NULL;
    LrgUdpTransport *transport = lrg_udp_transport_new ("127.0.0.1", 0, &error);

    g_assert_no_error (error);
    if (key != NULL)
    {
        lrg_udp_transport_set_key (transport, number, key, &error);
        g_assert_no_error (error);
    }
    lrg_udp_transport_add_peer (transport, 1 - number, "127.0.0.1", peer_port, &error);
    g_assert_no_error (error);
    return transport;
}

static void
wire_init (Wire   *wire,
           GBytes *key_a,
           GBytes *key_b)
{
    wire->as_a = open_socket (&wire->port_as_a);
    wire->as_b = open_socket (&wire->port_as_b);
    wire->a = open_end (0, key_a, wire->port_as_b);
    wire->b = open_end (1, key_b, wire->port_as_a);
    wire->from_a = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
    wire->from_b = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
}

static void
wire_clear (Wire *wire)
{
    g_clear_object (&wire->a);
    g_clear_object (&wire->b);
    g_clear_object (&wire->as_a);
    g_clear_object (&wire->as_b);
    g_clear_pointer (&wire->from_a, g_ptr_array_unref);
    g_clear_pointer (&wire->from_b, g_ptr_array_unref);
}

/* Passes on everything that waits, both ways */
static void
pass_on (Wire *wire)
{
    GBytes *bytes;

    while ((bytes = intercept (wire->as_b, wire->from_a)) != NULL)
    {
        inject_bytes (wire->as_a, lrg_udp_transport_get_port (wire->b), bytes);
        g_bytes_unref (bytes);
    }
    while ((bytes = intercept (wire->as_a, wire->from_b)) != NULL)
    {
        inject_bytes (wire->as_b, lrg_udp_transport_get_port (wire->a), bytes);
        g_bytes_unref (bytes);
    }
}

static void
say (LrgUdpTransport *transport,
     guint            peer,
     const gchar     *text)
{
    g_autoptr(GBytes) packet = g_bytes_new (text, strlen (text));

    lrg_rollback_transport_send (LRG_ROLLBACK_TRANSPORT (transport), peer, packet);
}

static gchar *
hear (LrgUdpTransport *transport)
{
    guint from = 99;
    g_autoptr(GBytes) packet = lrg_rollback_transport_receive (LRG_ROLLBACK_TRANSPORT (transport), &from);

    if (packet == NULL)
        return NULL;
    if (g_bytes_get_size (packet) == 0)
        return g_strdup ("");
    return g_strndup (g_bytes_get_data (packet, NULL), g_bytes_get_size (packet));
}

#define assert_hears(transport, text) \
    G_STMT_START { \
        g_autofree gchar *heard = hear (transport); \
        g_assert_cmpstr (heard, ==, (text)); \
    } G_STMT_END

/* Runs the handshake; returns the rounds it took */
static guint
shake_hands (Wire *wire)
{
    guint round;

    for (round = 0; round < 10; round++)
    {
        if (lrg_udp_transport_is_peer_ready (wire->a, 1) &&
            lrg_udp_transport_is_peer_ready (wire->b, 0))
            break;
        say (wire->a, 1, "early");
        say (wire->b, 0, "early");
        pass_on (wire);
        g_free (hear (wire->a));
        g_free (hear (wire->b));
        pass_on (wire);
        g_free (hear (wire->a));
        g_free (hear (wire->b));
    }
    /* Nothing of it is left in the sockets */
    pass_on (wire);
    g_free (hear (wire->a));
    g_free (hear (wire->b));
    return round;
}

static gboolean
contains (GBytes      *bytes,
          const gchar *text)
{
    gsize size;
    const guint8 *data = g_bytes_get_data (bytes, &size);
    gsize length = strlen (text);
    gsize i;

    for (i = 0; i + length <= size; i++)
    {
        if (memcmp (data + i, text, length) == 0)
            return TRUE;
    }
    return FALSE;
}

/* ==========================================================================
 * Cases
 * ========================================================================== */

static void
test_keys (void)
{
    g_autoptr(GBytes) key = lrg_udp_transport_generate_key ();
    g_autoptr(GBytes) other = lrg_udp_transport_generate_key ();
    g_autoptr(GBytes) weak = g_bytes_new_static ("fifteen bytes!!", 15);
    g_autoptr(LrgUdpTransport) transport = NULL;
    g_autoptr(GError) error = NULL;

    g_assert_cmpuint (g_bytes_get_size (key), ==, LRG_UDP_TRANSPORT_KEY_SIZE);
    g_assert_false (g_bytes_equal (key, other));

    transport = lrg_udp_transport_new ("127.0.0.1", 0, &error);
    g_assert_no_error (error);
    g_assert_false (lrg_udp_transport_set_key (transport, 0, weak, &error));
    g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
    g_clear_error (&error);

    /* A peer in the clear is ready at once, and gets no key later */
    g_assert_false (lrg_udp_transport_is_peer_ready (transport, 1));
    g_assert_true (lrg_udp_transport_add_peer (transport, 1, "127.0.0.1", 9, &error));
    g_assert_true (lrg_udp_transport_is_peer_ready (transport, 1));
    g_assert_false (lrg_udp_transport_set_key (transport, 0, key, &error));
    g_assert_error (error, G_IO_ERROR, G_IO_ERROR_FAILED);
    g_clear_error (&error);
    g_assert_false (lrg_udp_transport_set_peer_key (transport, 1, key, &error));
    g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_clear_error (&error);
    g_assert_true (lrg_udp_transport_remove_peer (transport, 1));
    g_assert_false (lrg_udp_transport_remove_peer (transport, 1));

    g_assert_true (lrg_udp_transport_set_key (transport, 0, key, &error));
    g_assert_false (lrg_udp_transport_set_peer_key (transport, 1, key, &error));
    g_assert_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND);
    g_clear_error (&error);
    g_assert_true (lrg_udp_transport_add_peer (transport, 1, "127.0.0.1", 9, &error));
    g_assert_false (lrg_udp_transport_set_peer_key (transport, 1, weak, &error));
    g_assert_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT);
}

static void
test_link (void)
{
    g_autoptr(GBytes) key = lrg_udp_transport_generate_key ();
    g_autofree guint8 *large = g_malloc0 (LRG_UDP_TRANSPORT_MAX_DATAGRAM);
    g_autoptr(GBytes) fits = NULL;
    g_autoptr(GBytes) too_large = NULL;
    g_autoptr(GBytes) empty = g_bytes_new_static ("", 0);
    g_autoptr(GBytes) got = NULL;
    guint from = 99;
    Wire wire;
    guint i;

    wire_init (&wire, key, key);
    g_assert_false (lrg_udp_transport_is_peer_ready (wire.a, 1));
    g_assert_cmpuint (shake_hands (&wire), <=, 2);

    say (wire.a, 1, "jump at frame 12");
    say (wire.b, 0, "duck");
    pass_on (&wire);
    assert_hears (wire.b, "jump at frame 12");
    assert_hears (wire.a, "duck");
    assert_hears (wire.a, NULL);
    for (i = 0; i < wire.from_a->len; i++)
    {
        g_assert_false (contains (g_ptr_array_index (wire.from_a, i), "jump"));
        g_assert_false (contains (g_ptr_array_index (wire.from_a, i), "early"));
    }

    /* The largest packet and the smallest */
    fits = g_bytes_new (large, LRG_UDP_TRANSPORT_MAX_DATAGRAM - LRG_UDP_TRANSPORT_OVERHEAD);
    too_large = g_bytes_new (large, LRG_UDP_TRANSPORT_MAX_DATAGRAM - LRG_UDP_TRANSPORT_OVERHEAD + 1);
    lrg_rollback_transport_send (LRG_ROLLBACK_TRANSPORT (wire.a), 1, too_large);
    lrg_rollback_transport_send (LRG_ROLLBACK_TRANSPORT (wire.a), 1, fits);
    lrg_rollback_transport_send (LRG_ROLLBACK_TRANSPORT (wire.a), 1, empty);
    pass_on (&wire);
    got = lrg_rollback_transport_receive (LRG_ROLLBACK_TRANSPORT (wire.b), &from);
    g_assert_true (g_bytes_equal (got, fits));
    g_assert_cmpuint (from, ==, 0);
    assert_hears (wire.b, "");
    assert_hears (wire.b, NULL);
    g_assert_cmpuint (lrg_udp_transport_get_n_rejected (wire.a), ==, 0);
    g_assert_cmpuint (lrg_udp_transport_get_n_rejected (wire.b), ==, 0);
    wire_clear (&wire);
}

static void
test_handshake_loss (void)
{
    g_autoptr(GBytes) key = lrg_udp_transport_generate_key ();
    guint lost;

    /* Whichever hello is lost, sending on repairs it */
    for (lost = 0; lost < 6; lost++)
    {
        Wire wire;
        guint seen = 0;
        guint round;

        wire_init (&wire, key, key);
        for (round = 0; round < 8; round++)
        {
            g_autoptr(GBytes) one = NULL;
            g_autoptr(GBytes) two = NULL;

            say (wire.a, 1, "x");
            one = intercept (wire.as_b, wire.from_a);
            if (one != NULL && seen++ != lost)
                inject_bytes (wire.as_a, lrg_udp_transport_get_port (wire.b), one);
            g_free (hear (wire.b));
            say (wire.b, 0, "y");
            two = intercept (wire.as_a, wire.from_b);
            if (two != NULL && seen++ != lost)
                inject_bytes (wire.as_b, lrg_udp_transport_get_port (wire.a), two);
            g_free (hear (wire.a));
        }
        g_assert_true (lrg_udp_transport_is_peer_ready (wire.a, 1));
        g_assert_true (lrg_udp_transport_is_peer_ready (wire.b, 0));
        wire_clear (&wire);
    }
}

static void
test_wrong_key (void)
{
    g_autoptr(GBytes) key = lrg_udp_transport_generate_key ();
    g_autoptr(GBytes) other = lrg_udp_transport_generate_key ();
    g_autoptr(GError) error = NULL;
    Wire wire;

    wire_init (&wire, key, other);
    g_assert_cmpuint (shake_hands (&wire), ==, 10);
    g_assert_false (lrg_udp_transport_is_peer_ready (wire.a, 1));
    g_assert_cmpuint (lrg_udp_transport_get_n_rejected (wire.a), >, 0);

    /* A key of their own puts that right */
    g_assert_true (lrg_udp_transport_set_peer_key (wire.b, 0, key, &error));
    g_assert_true (lrg_udp_transport_set_peer_key (wire.a, 1, key, &error));
    g_assert_cmpuint (shake_hands (&wire), <, 10);
    say (wire.a, 1, "hello");
    pass_on (&wire);
    assert_hears (wire.b, "hello");
    wire_clear (&wire);
}

static void
test_tampering (void)
{
    g_autoptr(GBytes) key = lrg_udp_transport_generate_key ();
    g_autoptr(GBytes) sealed = NULL;
    const guint8 *data;
    guint64 rejected;
    gsize size;
    gsize i;
    Wire wire;

    wire_init (&wire, key, key);
    shake_hands (&wire);
    say (wire.a, 1, "score 1");
    sealed = intercept (wire.as_b, wire.from_a);
    g_assert_nonnull (sealed);
    data = g_bytes_get_data (sealed, &size);
    g_assert_cmpuint (size, ==, 7 + LRG_UDP_TRANSPORT_OVERHEAD);

    /* Any bit changed, any length, plain text, and nonsense */
    rejected = lrg_udp_transport_get_n_rejected (wire.b);
    for (i = 0; i < size * 8; i++)
    {
        g_autofree guint8 *forged = g_memdup2 (data, size);

        forged[i / 8] ^= (guint8) (1u << (i % 8));
        inject (wire.as_a, lrg_udp_transport_get_port (wire.b), forged, size);
        assert_hears (wire.b, NULL);
    }
    for (i = 1; i < size; i++)
    {
        inject (wire.as_a, lrg_udp_transport_get_port (wire.b), data, i);
        assert_hears (wire.b, NULL);
    }
    inject (wire.as_a, lrg_udp_transport_get_port (wire.b), "score 9", 7);
    assert_hears (wire.b, NULL);
    g_assert_cmpuint (lrg_udp_transport_get_n_rejected (wire.b), ==, rejected + size * 8 + size);

    /* Not reflected to its sender either, nor taken from elsewhere */
    inject (wire.as_b, lrg_udp_transport_get_port (wire.a), data, size);
    assert_hears (wire.a, NULL);
    inject (wire.as_b, lrg_udp_transport_get_port (wire.b), data, size);
    assert_hears (wire.b, NULL);

    /* The original still counts, once */
    inject (wire.as_a, lrg_udp_transport_get_port (wire.b), data, size);
    inject (wire.as_a, lrg_udp_transport_get_port (wire.b), data, size);
    assert_hears (wire.b, "score 1");
    assert_hears (wire.b, NULL);
    wire_clear (&wire);
}

static void
test_replay_window (void)
{
    g_autoptr(GBytes) key = lrg_udp_transport_generate_key ();
    guint first;
    guint i;
    guint n_new = 0;
    Wire wire;

    wire_init (&wire, key, key);
    shake_hands (&wire);
    g_ptr_array_set_size (wire.from_a, 0);
    for (i = 0; i < 1500; i++)
    {
        g_autofree gchar *text = g_strdup_printf ("%u", i);

        say (wire.a, 1, text);
        g_bytes_unref (intercept (wire.as_b, wire.from_a));
    }
    g_assert_cmpuint (wire.from_a->len, ==, 1500);

    /* Backwards from the end: all within the window arrive, once, and what
     * is older does not */
    for (first = 0; first < 2; first++)
    {
        for (i = 1500; i > 0; i--)
        {
            g_autofree gchar *heard = NULL;

            inject_bytes (wire.as_a, lrg_udp_transport_get_port (wire.b),
                          g_ptr_array_index (wire.from_a, i - 1));
            heard = hear (wire.b);
            if (heard == NULL)
                continue;
            n_new++;
            g_assert_cmpuint (first, ==, 0);
            g_assert_cmpuint ((guint) g_ascii_strtoull (heard, NULL, 10), ==, i - 1);
            g_assert_cmpuint (i, >, 1500 - 1024);
        }
    }
    g_assert_cmpuint (n_new, ==, 1024);
    wire_clear (&wire);
}

static void
test_restart_and_recordings (void)
{
    g_autoptr(GBytes) key = lrg_udp_transport_generate_key ();
    g_autoptr(GPtrArray) old = g_ptr_array_new_with_free_func ((GDestroyNotify) g_bytes_unref);
    Wire wire;
    guint i;

    wire_init (&wire, key, key);
    shake_hands (&wire);
    say (wire.b, 0, "old news");
    pass_on (&wire);
    assert_hears (wire.a, "old news");
    for (i = 0; i < wire.from_b->len; i++)
        g_ptr_array_add (old, g_bytes_ref (g_ptr_array_index (wire.from_b, i)));

    /* B's program starts again: A goes along without being told */
    g_clear_object (&wire.b);
    wire.b = open_end (1, key, wire.port_as_a);
    for (i = 0; i < 6; i++)
    {
        say (wire.b, 0, "here again");
        say (wire.a, 1, "still here");
        pass_on (&wire);
        g_free (hear (wire.a));
        g_free (hear (wire.b));
    }
    while (TRUE)
    {
        g_autofree gchar *rest = NULL;

        pass_on (&wire);
        rest = hear (wire.a);
        if (rest == NULL)
            break;
    }
    say (wire.b, 0, "new");
    pass_on (&wire);
    assert_hears (wire.a, "new");

    /* Everything B ever sent before, hellos and data: nothing happens, and
     * the link of now goes on */
    for (i = 0; i < old->len; i++)
    {
        inject_bytes (wire.as_b, lrg_udp_transport_get_port (wire.a), g_ptr_array_index (old, i));
        assert_hears (wire.a, NULL);
    }
    say (wire.b, 0, "newer");
    pass_on (&wire);
    assert_hears (wire.a, "newer");

    /* Against an A of another match with the same key they are worth
     * nothing either */
    g_clear_object (&wire.a);
    wire.a = open_end (0, key, wire.port_as_b);
    for (i = 0; i < old->len; i++)
    {
        inject_bytes (wire.as_b, lrg_udp_transport_get_port (wire.a), g_ptr_array_index (old, i));
        assert_hears (wire.a, NULL);
    }
    g_assert_false (lrg_udp_transport_is_peer_ready (wire.a, 1));
    wire_clear (&wire);
}

/* A match over secure links on localhost, while somebody throws forged
 * datagrams at both ends */
static void
test_match (void)
{
    g_autoptr(GBytes) key = lrg_udp_transport_generate_key ();
    LrgRollbackSession *sessions[2];
    Scenario *scenarios[2];
    guint iterations;
    guint64 sums[2] = { 0, 0 };
    Wire wire;
    guint i;

    wire_init (&wire, key, key);
    for (i = 0; i < 2; i++)
    {
        scenarios[i] = scenario_new (5, 2);
        sessions[i] = lrg_rollback_session_new (scenarios[i]->simulation,
                                                LRG_ROLLBACK_TRANSPORT (i == 0 ? wire.a : wire.b), i);
    }
    for (iterations = 0; iterations < 5000; iterations++)
    {
        for (i = 0; i < 2; i++)
        {
            g_autoptr(GError) error = NULL;
            gint64 frame = lrg_rollback_session_get_current_frame (sessions[i]);
            g_autoptr(LrgInputSnapshot) input = scripted_input (i, frame);

            if (frame < 120)
                lrg_rollback_session_advance_frame (sessions[i], input, &error);
            else
                lrg_rollback_session_poll (sessions[i], &error);
            g_assert_no_error (error);
        }
        inject (wire.as_a, lrg_udp_transport_get_port (wire.b), "LRBK\2\1\0\0\1spam", 13);
        pass_on (&wire);
        if (lrg_rollback_session_get_last_verified_frame (sessions[0]) >= 120 &&
            lrg_rollback_session_get_last_verified_frame (sessions[1]) >= 120)
            break;
        g_usleep (100);
    }
    for (i = 0; i < 2; i++)
        g_assert_true (lrg_rollback_session_lookup_checksum (sessions[i], 120, &sums[i]));
    g_assert_cmpuint (sums[0], ==, sums[1]);
    g_assert_cmpuint (lrg_udp_transport_get_n_rejected (wire.b), >, 0);
    for (i = 0; i < 2; i++)
    {
        g_object_unref (sessions[i]);
        scenario_free (scenarios[i]);
    }
    wire_clear (&wire);
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr(LrgUdpTransport) probe = NULL;
    g_autoptr(GError) error = NULL;

    g_test_init (&argc, &argv, NULL);

    probe = lrg_udp_transport_new ("127.0.0.1", 0, &error);
    if (probe == NULL)
    {
        g_print ("1..0 # SKIP no UDP on localhost: %s\n", error->message);
        return 0;
    }
    g_test_add_func ("/udp-transport/keys", test_keys);
    g_test_add_func ("/udp-transport/link", test_link);
    g_test_add_func ("/udp-transport/handshake-loss", test_handshake_loss);
    g_test_add_func ("/udp-transport/wrong-key", test_wrong_key);
    g_test_add_func ("/udp-transport/tampering", test_tampering);
    g_test_add_func ("/udp-transport/replay-window", test_replay_window);
    g_test_add_func ("/udp-transport/restart", test_restart_and_recordings);
    g_test_add_func ("/udp-transport/match", test_match);

    return g_test_run ();
}
