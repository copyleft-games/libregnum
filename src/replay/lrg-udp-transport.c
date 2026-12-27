/* lrg-udp-transport.c - UDP datagram transport for rollback sessions
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * With a key every peer has a secure link (src/net/lrg-secure-link.c): the
 * handshake and the encryption are there. Here are the addresses. A peer is
 * reached over one route, an address or the relay. Datagrams are taken from
 * the address it was added with; with an LrgNatTraversal also from the last
 * few it proved to be at, since both ends rarely change over to a better
 * way in the same instant.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_REPLAY

#include "lrg-udp-transport-private.h"
#include "../net/lrg-secure-link-private.h"
#include "../lrg-log.h"

#include <string.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/rand.h>

#define MAX_PLACES     (8u)            /* addresses a peer is heard from */
#define MAX_INBOX      (1024u)         /* packets kept while nobody asks */
#define PUMP_DATAGRAMS (1024u)         /* read in one go, at most */

G_STATIC_ASSERT (LRG_UDP_TRANSPORT_OVERHEAD == LRG_LINK_OVERHEAD);

typedef struct
{
    GInetSocketAddress *address;
    gboolean            proved;        /* something sealed came from there */
} Place;

typedef struct
{
    GInetSocketAddress *route;         /* NULL: the relay */
    GArray             *places;        /* Place, the oldest first */
    LrgSecureLink      *link;          /* NULL: in the clear */
} Peer;

typedef struct
{
    guint   peer;
    GBytes *packet;
} Waiting;

struct _LrgUdpTransport
{
    GObject           parent_instance;

    LrgDatagramSocket *socket;
    GHashTable        *peers;          /* GUINT_TO_POINTER (peer) -> Peer */
    GQueue             inbox;          /* Waiting */

    guint              local_address;
    GBytes            *key;
    gboolean           insecure;
    guint64            n_rejected;

    LrgTransportHooks  hooks;
    gpointer           hooks_data;
};

static void lrg_udp_transport_iface_init (LrgRollbackTransportInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgUdpTransport, lrg_udp_transport, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_ROLLBACK_TRANSPORT,
                                                      lrg_udp_transport_iface_init))

static void
place_clear (Place *place)
{
    g_clear_object (&place->address);
}

static void
waiting_free (Waiting *waiting)
{
    g_bytes_unref (waiting->packet);
    g_free (waiting);
}

static void
peer_free (Peer *peer)
{
    g_clear_object (&peer->route);
    g_clear_pointer (&peer->places, g_array_unref);
    g_clear_pointer (&peer->link, _lrg_secure_link_free);
    g_free (peer);
}

static void
lrg_udp_transport_finalize (GObject *object)
{
    LrgUdpTransport *self = LRG_UDP_TRANSPORT (object);

    g_queue_clear_full (&self->inbox, (GDestroyNotify) waiting_free);
    g_clear_pointer (&self->peers, g_hash_table_unref);
    g_clear_pointer (&self->key, g_bytes_unref);
    g_clear_object (&self->socket);

    G_OBJECT_CLASS (lrg_udp_transport_parent_class)->finalize (object);
}

static void
lrg_udp_transport_class_init (LrgUdpTransportClass *klass)
{
    G_OBJECT_CLASS (klass)->finalize = lrg_udp_transport_finalize;
}

static void
lrg_udp_transport_init (LrgUdpTransport *self)
{
    g_queue_init (&self->inbox);
    self->peers = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL,
                                         (GDestroyNotify) peer_free);
}

LrgUdpTransport *
lrg_udp_transport_new_with_socket (LrgDatagramSocket *socket)
{
    LrgUdpTransport *self;

    g_return_val_if_fail (LRG_IS_DATAGRAM_SOCKET (socket), NULL);

    self = g_object_new (LRG_TYPE_UDP_TRANSPORT, NULL);
    self->socket = g_object_ref (socket);
    return self;
}

LrgUdpTransport *
lrg_udp_transport_new (const gchar  *bind_address,
                       guint16       port,
                       GError      **error)
{
    g_autoptr(LrgUdpSocket) socket = lrg_udp_socket_new (bind_address, port, error);

    return socket == NULL ? NULL : lrg_udp_transport_new_with_socket (LRG_DATAGRAM_SOCKET (socket));
}

guint16
lrg_udp_transport_get_port (LrgUdpTransport *self)
{
    g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (self), 0);

    return g_inet_socket_address_get_port (lrg_datagram_socket_get_local_address (self->socket));
}

/* ==========================================================================
 * Keys
 * ========================================================================== */

GBytes *
lrg_udp_transport_generate_key (void)
{
    guint8 key[LRG_UDP_TRANSPORT_KEY_SIZE];
    GBytes *bytes;

    if (RAND_bytes (key, sizeof (key)) != 1)
    {
        ERR_clear_error ();
        return NULL;
    }
    bytes = g_bytes_new (key, sizeof (key));
    OPENSSL_cleanse (key, sizeof (key));
    return bytes;
}

gboolean
lrg_udp_transport_set_key (LrgUdpTransport  *self,
                           guint             local_address,
                           GBytes           *key,
                           GError          **error)
{
    g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (self), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    /* A peer added in the clear must not stay so unnoticed */
    if (g_hash_table_size (self->peers) > 0)
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                             "Set the key before adding peers");
        return FALSE;
    }
    if (key != NULL && !_lrg_secure_link_check_key (key, error))
        return FALSE;

    if (key != NULL)
        g_bytes_ref (key);
    g_clear_pointer (&self->key, g_bytes_unref);
    self->key = key;
    self->local_address = local_address;
    return TRUE;
}

void
lrg_udp_transport_set_insecure (LrgUdpTransport *self,
                                gboolean         insecure)
{
    g_return_if_fail (LRG_IS_UDP_TRANSPORT (self));

    self->insecure = insecure != FALSE;
}

gboolean
lrg_udp_transport_get_insecure (LrgUdpTransport *self)
{
    g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (self), FALSE);

    return self->insecure;
}

gboolean
lrg_udp_transport_set_peer_key (LrgUdpTransport  *self,
                                guint             peer,
                                GBytes           *key,
                                GError          **error)
{
    LrgSecureLink *link;
    Peer *state;

    g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (self), FALSE);
    g_return_val_if_fail (key != NULL, FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    state = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (peer));
    if (state == NULL || self->key == NULL)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND,
                     state == NULL ? "There is no peer %u"
                                   : "Peer %u has no secure link: set the shared key first",
                     peer);
        return FALSE;
    }
    link = _lrg_secure_link_new (self->local_address, peer, key, error);
    if (link == NULL)
        return FALSE;
    g_clear_pointer (&state->link, _lrg_secure_link_free);
    state->link = link;
    return TRUE;
}

/* ==========================================================================
 * Peers
 * ========================================================================== */

static gboolean
same_address (GInetSocketAddress *a,
              GInetSocketAddress *b)
{
    return a == b ||
           (g_inet_socket_address_get_port (a) == g_inet_socket_address_get_port (b) &&
            g_inet_address_equal (g_inet_socket_address_get_address (a),
                                  g_inet_socket_address_get_address (b)));
}

static Place *
find_place (Peer               *peer,
            GInetSocketAddress *address)
{
    guint i;

    for (i = 0; i < peer->places->len; i++)
    {
        Place *place = &g_array_index (peer->places, Place, i);

        if (same_address (place->address, address))
            return place;
    }
    return NULL;
}

/*
 * add_place:
 *
 * From now on the peer is heard from there. The oldest place that never
 * proved itself makes room: a recorded hello is enough to get an address in
 * here, and must not push out one that works.
 */
static void
add_place (Peer               *peer,
           GInetSocketAddress *address)
{
    Place place = { NULL, FALSE };
    guint i;

    if (find_place (peer, address) != NULL)
        return;
    if (peer->places->len >= MAX_PLACES)
    {
        for (i = 0; i < peer->places->len; i++)
        {
            const Place *old = &g_array_index (peer->places, Place, i);

            if (!old->proved && (peer->route == NULL || !same_address (old->address, peer->route)))
                break;
        }
        g_array_remove_index (peer->places, i < peer->places->len ? i : 0);
    }
    place.address = g_object_ref (address);
    g_array_append_val (peer->places, place);
}

static gboolean
add_peer (LrgUdpTransport     *self,
          guint                number,
          GInetSocketAddress  *address,
          GError             **error)
{
    LrgSecureLink *link = NULL;
    Peer *peer;

    if (self->key == NULL && !self->insecure)
    {
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                             "The transport has no key: set one, or allow it to work in the clear");
        return FALSE;
    }
    if (self->key != NULL)
    {
        link = _lrg_secure_link_new (self->local_address, number, self->key, error);
        if (link == NULL)
            return FALSE;
    }
    peer = g_new0 (Peer, 1);
    peer->link = link;
    peer->places = g_array_new (FALSE, FALSE, sizeof (Place));
    g_array_set_clear_func (peer->places, (GDestroyNotify) place_clear);
    if (address != NULL)
    {
        peer->route = g_object_ref (address);
        add_place (peer, address);
    }
    g_hash_table_insert (self->peers, GUINT_TO_POINTER (number), peer);
    return TRUE;
}

gboolean
lrg_udp_transport_add_peer (LrgUdpTransport  *self,
                            guint             peer,
                            const gchar      *host,
                            guint16           port,
                            GError          **error)
{
    g_autoptr(GInetAddress) inet = NULL;
    g_autoptr(GInetSocketAddress) address = NULL;

    g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (self), FALSE);
    g_return_val_if_fail (host != NULL, FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    inet = g_inet_address_new_from_string (host);
    if (inet == NULL)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                     "'%s' is not a numeric IP address", host);
        return FALSE;
    }
    address = G_INET_SOCKET_ADDRESS (g_inet_socket_address_new (inet, port));
    return add_peer (self, peer, address, error);
}

gboolean
lrg_udp_transport_remove_peer (LrgUdpTransport *self,
                               guint            peer)
{
    g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (self), FALSE);

    return g_hash_table_remove (self->peers, GUINT_TO_POINTER (peer));
}

gboolean
lrg_udp_transport_is_peer_ready (LrgUdpTransport *self,
                                 guint            peer)
{
    const Peer *state;

    g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (self), FALSE);

    state = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (peer));
    return state != NULL && (state->link == NULL || state->link->ready);
}

gboolean
lrg_udp_transport_check_peer (LrgUdpTransport  *self,
                              guint             peer,
                              GError          **error)
{
    const Peer *state;

    g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (self), FALSE);
    g_return_val_if_fail (error == NULL || *error == NULL, FALSE);

    state = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (peer));
    if (state == NULL)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "There is no peer %u", peer);
        return FALSE;
    }
    switch (state->link != NULL ? state->link->problem : LRG_LINK_PROBLEM_NONE)
    {
    case LRG_LINK_PROBLEM_OLDER:
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                     "Peer %u runs an older version of the game's network code (libregnum 0.40 to 0.43)", peer);
        return FALSE;
    case LRG_LINK_PROBLEM_NEWER:
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_NOT_SUPPORTED,
                     "Peer %u runs a newer version of the game's network code", peer);
        return FALSE;
    case LRG_LINK_PROBLEM_KEY:
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_PERMISSION_DENIED,
                     "Peer %u has another key, or another number than it was added with", peer);
        return FALSE;
    case LRG_LINK_PROBLEM_NONE:
    default:
        return TRUE;
    }
}

guint64
lrg_udp_transport_get_n_rejected (LrgUdpTransport *self)
{
    g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (self), 0);

    return self->n_rejected;
}

/* ==========================================================================
 * Datagrams
 * ========================================================================== */

static void
send_raw (LrgUdpTransport    *self,
          guint               number,
          GInetSocketAddress *route,
          gconstpointer       data,
          gsize               size)
{
    if (route != NULL)
        lrg_datagram_socket_send (self->socket, route, data, size);
    else if (self->hooks.relay_send != NULL)
        self->hooks.relay_send (number, data, size, self->hooks_data);
}

static void
send_hello (LrgUdpTransport    *self,
            guint               number,
            Peer               *peer,
            GInetSocketAddress *route)
{
    guint8 hello[LRG_LINK_HELLO_SIZE];

    _lrg_secure_link_make_hello (peer->link, hello);
    send_raw (self, number, route, hello, sizeof (hello));
}

static void
lrg_udp_transport_send (LrgRollbackTransport *transport,
                        guint                 peer,
                        GBytes               *packet)
{
    LrgUdpTransport *self = LRG_UDP_TRANSPORT (transport);
    guint8 sealed[LRG_UDP_TRANSPORT_MAX_DATAGRAM];
    Peer *state;
    const guint8 *data;
    gsize size;
    gsize limit = LRG_UDP_TRANSPORT_MAX_DATAGRAM;

    state = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (peer));
    data = g_bytes_get_data (packet, &size);
    if (state != NULL && state->link != NULL)
        limit -= LRG_UDP_TRANSPORT_OVERHEAD;
    if (state == NULL || size > limit)
    {
        lrg_log_debug ("Dropping datagram for peer %u (%s)", peer,
                       state == NULL ? "unknown peer" : "too large");
        return;
    }
    if (state->link == NULL)
        send_raw (self, peer, state->route, data, size);
    else if (!state->link->ready)
        send_hello (self, peer, state, state->route);
    else if (_lrg_secure_link_seal (state->link, LRG_LINK_DATA_MAGIC, data, size, sealed))
        send_raw (self, peer, state->route, sealed, size + LRG_LINK_OVERHEAD);
    else
        lrg_log_debug ("Could not encrypt a datagram for peer %u", peer);
}

/*
 * handle:
 *
 * One datagram of a peer; @from is NULL if it came by the relay. Returns
 * the packet inside, if it is one for the session. @taken tells whether it
 * was the peer's at all.
 */
static GBytes *
handle (LrgUdpTransport    *self,
        guint               number,
        Peer               *peer,
        GInetSocketAddress *from,
        const guint8       *data,
        gsize               size,
        gboolean           *taken)
{
    g_autoptr(GBytes) packet = NULL;
    guint32 magic = size >= 4 ? (guint32) _lrg_link_get_le (data, 4) : 0;
    Place *place;

    *taken = FALSE;
    if (magic == LRG_LINK_HELLO_MAGIC)
    {
        LrgLinkResult result = _lrg_secure_link_receive_hello (peer->link, data, size);

        if (result == LRG_LINK_REFUSED)
            return NULL;
        *taken = TRUE;
        /* a recording may come with any address: not too many of them */
        if (self->hooks.heard != NULL && !self->hooks.heard (number, from, self->hooks_data))
            return NULL;
        if (from != NULL && self->hooks.heard != NULL)
            add_place (peer, from);
        if (result == LRG_LINK_ANSWER)
            send_hello (self, number, peer, from);
        return NULL;
    }
    if (magic != LRG_LINK_DATA_MAGIC && magic != LRG_LINK_PROBE_MAGIC)
        return NULL;
    packet = _lrg_secure_link_open (peer->link, data, size);
    if (packet == NULL)
        return NULL;
    *taken = TRUE;
    place = from != NULL ? find_place (peer, from) : NULL;
    if (place != NULL)
        place->proved = TRUE;
    if (magic == LRG_LINK_DATA_MAGIC)
        return g_steal_pointer (&packet);
    if (self->hooks.probed != NULL)
        self->hooks.probed (number, from, packet, self->hooks_data);
    return NULL;
}

/* Who is heard from that address. With a traversal a hello may come from an
 * address nobody knew: it says itself whose it is, and proves it. */
static Peer *
find_sender (LrgUdpTransport    *self,
             GInetSocketAddress *source,
             const guint8       *data,
             gsize               size,
             guint              *number)
{
    gboolean says_who = self->hooks.heard != NULL && size == LRG_LINK_HELLO_SIZE &&
                        _lrg_link_get_le (data, 4) == LRG_LINK_HELLO_MAGIC;
    GHashTableIter iter;
    gpointer key;
    gpointer value;

    /* a router may give one peer the port that another had */
    if (says_who)
    {
        *number = (guint) _lrg_link_get_le (data + 6, 4);
        return g_hash_table_lookup (self->peers, GUINT_TO_POINTER (*number));
    }
    g_hash_table_iter_init (&iter, self->peers);
    while (g_hash_table_iter_next (&iter, &key, &value))
    {
        if (find_place (value, source) != NULL)
        {
            *number = GPOINTER_TO_UINT (key);
            return value;
        }
    }
    return NULL;
}

/* The next packet for the session out of the socket, or NULL when it is
 * empty; @budget bounds the work. With @pumping, what came by the relay
 * stays in the inbox, where it is already. */
static GBytes *
read_packet (LrgUdpTransport *self,
             gboolean         pumping,
             guint           *number,
             guint           *budget)
{
    while (*budget > 0)
    {
        g_autoptr(GInetSocketAddress) from = NULL;
        g_autoptr(GBytes) datagram = lrg_datagram_socket_receive (self->socket, &from);
        const guint8 *data;
        gsize size;
        GBytes *packet;
        gboolean taken;
        Peer *sender;

        if (datagram == NULL)
            return NULL;
        (*budget)--;
        if (self->hooks.relay_received != NULL &&
            self->hooks.relay_received (from, datagram, self->hooks_data))
        {
            Waiting *waiting = pumping ? NULL : g_queue_pop_head (&self->inbox);

            if (waiting == NULL)
                continue;
            packet = g_steal_pointer (&waiting->packet);
            *number = waiting->peer;
            g_free (waiting);
            return packet;
        }
        data = g_bytes_get_data (datagram, &size);
        sender = find_sender (self, from, data, size, number);
        if (sender == NULL || size > LRG_UDP_TRANSPORT_MAX_DATAGRAM)
        {
            self->n_rejected++;
            continue;
        }
        if (sender->link == NULL)
            return g_steal_pointer (&datagram);
        packet = handle (self, *number, sender, from, data, size, &taken);
        if (packet != NULL)
            return packet;
        if (!taken)
            self->n_rejected++;
    }
    return NULL;
}

static GBytes *
lrg_udp_transport_receive (LrgRollbackTransport *transport,
                           guint                *peer)
{
    LrgUdpTransport *self = LRG_UDP_TRANSPORT (transport);
    Waiting *waiting = g_queue_pop_head (&self->inbox);
    guint budget = G_MAXUINT;
    GBytes *packet;

    if (waiting == NULL)
        return read_packet (self, FALSE, peer, &budget);
    packet = g_steal_pointer (&waiting->packet);
    *peer = waiting->peer;
    g_free (waiting);
    return packet;
}

static void
lrg_udp_transport_iface_init (LrgRollbackTransportInterface *iface)
{
    iface->send = lrg_udp_transport_send;
    iface->receive = lrg_udp_transport_receive;
}

/* ==========================================================================
 * For the traversal
 * ========================================================================== */

static void
keep (LrgUdpTransport *self,
      guint            peer,
      GBytes          *packet)
{
    Waiting *waiting;

    /* Nobody reads: the newest are worth more */
    if (g_queue_get_length (&self->inbox) >= MAX_INBOX)
        waiting_free (g_queue_pop_head (&self->inbox));
    waiting = g_new0 (Waiting, 1);
    waiting->peer = peer;
    waiting->packet = packet;
    g_queue_push_tail (&self->inbox, waiting);
}

void
_lrg_udp_transport_set_hooks (LrgUdpTransport         *self,
                              const LrgTransportHooks *hooks,
                              gpointer                 user_data)
{
    if (hooks != NULL)
        self->hooks = *hooks;
    else
        memset (&self->hooks, 0, sizeof (self->hooks));
    self->hooks_data = user_data;
}

gboolean
_lrg_udp_transport_has_key (LrgUdpTransport *self)
{
    return self->key != NULL;
}

guint
_lrg_udp_transport_get_number (LrgUdpTransport *self)
{
    return self->local_address;
}

LrgDatagramSocket *
_lrg_udp_transport_get_socket (LrgUdpTransport *self)
{
    return self->socket;
}

gboolean
_lrg_udp_transport_add_unplaced (LrgUdpTransport  *self,
                                 guint             peer,
                                 GError          **error)
{
    return g_hash_table_contains (self->peers, GUINT_TO_POINTER (peer)) ||
           add_peer (self, peer, NULL, error);
}

void
_lrg_udp_transport_set_route (LrgUdpTransport    *self,
                              guint               peer,
                              GInetSocketAddress *route)
{
    Peer *state = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (peer));

    if (state == NULL)
        return;
    if (route != NULL)
        g_object_ref (route);
    g_clear_object (&state->route);
    state->route = route;
    if (route != NULL)
        add_place (state, route);
}

void
_lrg_udp_transport_send_hello (LrgUdpTransport    *self,
                               guint               peer,
                               GInetSocketAddress *route)
{
    Peer *state = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (peer));

    if (state != NULL && state->link != NULL)
        send_hello (self, peer, state, route);
}

gboolean
_lrg_udp_transport_send_probe (LrgUdpTransport    *self,
                               guint               peer,
                               GInetSocketAddress *route,
                               gconstpointer       data,
                               gsize               size)
{
    guint8 sealed[128];
    Peer *state = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (peer));

    g_return_val_if_fail (size + LRG_LINK_OVERHEAD <= sizeof (sealed), FALSE);

    if (state == NULL || state->link == NULL ||
        !_lrg_secure_link_seal (state->link, LRG_LINK_PROBE_MAGIC, data, size, sealed))
        return FALSE;
    send_raw (self, peer, route, sealed, size + LRG_LINK_OVERHEAD);
    return TRUE;
}

void
_lrg_udp_transport_take (LrgUdpTransport *self,
                         guint            peer,
                         const guint8    *data,
                         gsize            size)
{
    Peer *sender = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (peer));
    gboolean taken = FALSE;
    GBytes *packet = NULL;

    if (sender != NULL && sender->link != NULL && size <= LRG_UDP_TRANSPORT_MAX_DATAGRAM)
        packet = handle (self, peer, sender, NULL, data, size, &taken);
    if (packet != NULL)
        keep (self, peer, packet);
    else if (!taken)
        self->n_rejected++;
}

void
_lrg_udp_transport_pump (LrgUdpTransport *self)
{
    guint budget = PUMP_DATAGRAMS;
    guint peer = 0;
    GBytes *packet;

    while ((packet = read_packet (self, TRUE, &peer, &budget)) != NULL)
        keep (self, peer, packet);
}
