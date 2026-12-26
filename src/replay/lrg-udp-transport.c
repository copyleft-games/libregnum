/* lrg-udp-transport.c - UDP datagram transport for rollback sessions
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * With a key, a link between two ends A and B works as follows. Each end
 * picks a random salt when it adds the other. Three secrets follow from
 * the key (HKDF-SHA256, RFC 5869), each bound to who sends and who
 * receives:
 *
 *   hello   from the key alone: authenticates the handshake
 *   send    from the key and both salts: this end's data
 *   receive the same for the other direction
 *
 *   hello   u32 "LRUH", u8 wants answer, salt, echo of the peer's salt
 *           (zeros: not known), 16-byte HMAC-SHA256 tag
 *   data    u32 "LRUD", u64 counter, ciphertext, 16-byte tag
 *           (ChaCha20-Poly1305; the header is authenticated, the counter
 *           is the nonce)
 *
 * An end accepts the other's salt only from a hello that echoes its own:
 * that proves the hello is an answer and no recording. Data keys contain
 * both salts, so data recorded from another match or an earlier link does
 * not open either. A peer that restarts comes with a new salt and is
 * accepted the same way; salts once replaced are never accepted again.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_REPLAY

#include "lrg-udp-transport.h"
#include "../lrg-log.h"

#include <gio/gio.h>
#include <string.h>
#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#define HELLO_MAGIC    (0x4855524cu)   /* "LRUH" */
#define DATA_MAGIC     (0x4455524cu)   /* "LRUD" */
#define MIN_KEY_SIZE   (16u)
#define SECRET_SIZE    (32u)
#define SALT_SIZE      (16u)
#define TAG_SIZE       (16u)
#define NONCE_SIZE     (12u)
#define DATA_HEADER    (12u)
#define HELLO_SIZE     (4u + 1u + 2u * SALT_SIZE + TAG_SIZE)
#define REPLAY_WINDOW  (1024u)         /* datagrams a late one may lag */
#define MAX_RETIRED    (64u)           /* restarts of a peer per link */

G_STATIC_ASSERT (LRG_UDP_TRANSPORT_OVERHEAD == DATA_HEADER + TAG_SIZE);

typedef struct
{
    GInetSocketAddress *address;

    /* The link; unused without a key */
    gboolean  secure;
    GBytes   *key;
    guint8    salt[SALT_SIZE];         /* ours */
    guint8    peer_salt[SALT_SIZE];
    gboolean  has_peer_salt;           /* it proved to be there */
    guint8    offered[SALT_SIZE];      /* a salt it still has to prove */
    gboolean  has_offered;
    GArray   *retired;                 /* its earlier salts */
    guint8    hello_send[SECRET_SIZE];
    guint8    hello_receive[SECRET_SIZE];
    guint8    send_key[SECRET_SIZE];
    guint8    receive_key[SECRET_SIZE];
    guint64   sent;                    /* counter of the last datagram */
    guint64   highest;                 /* newest counter received */
    guint8    seen[REPLAY_WINDOW / 8];
} Peer;

struct _LrgUdpTransport
{
    GObject         parent_instance;

    GSocket        *socket;
    guint16         port;
    GHashTable     *peers;             /* GUINT_TO_POINTER (peer) -> Peer */

    guint           local_address;
    GBytes         *key;
    EVP_CIPHER_CTX *cipher;
    guint64         n_rejected;
};

static void lrg_udp_transport_iface_init (LrgRollbackTransportInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgUdpTransport, lrg_udp_transport, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_ROLLBACK_TRANSPORT,
                                                      lrg_udp_transport_iface_init))

static void
peer_free (Peer *peer)
{
    g_clear_object (&peer->address);
    g_clear_pointer (&peer->key, g_bytes_unref);
    g_clear_pointer (&peer->retired, g_array_unref);
    OPENSSL_cleanse (peer, sizeof (*peer));
    g_free (peer);
}

static void
lrg_udp_transport_finalize (GObject *object)
{
    LrgUdpTransport *self = LRG_UDP_TRANSPORT (object);

    if (self->socket != NULL)
        g_socket_close (self->socket, NULL);
    g_clear_object (&self->socket);
    g_clear_pointer (&self->peers, g_hash_table_unref);
    g_clear_pointer (&self->key, g_bytes_unref);
    g_clear_pointer (&self->cipher, EVP_CIPHER_CTX_free);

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
    self->peers = g_hash_table_new_full (g_direct_hash, g_direct_equal, NULL,
                                         (GDestroyNotify) peer_free);
}

LrgUdpTransport *
lrg_udp_transport_new (const gchar  *bind_address,
                       guint16       port,
                       GError      **error)
{
    g_autoptr(LrgUdpTransport) self = NULL;
    g_autoptr(GInetAddress) inet = NULL;
    g_autoptr(GSocketAddress) address = NULL;
    g_autoptr(GSocketAddress) local = NULL;

    /* 1. Resolve the bind address (numeric only: no blocking DNS) */
    if (bind_address != NULL)
        inet = g_inet_address_new_from_string (bind_address);
    else
        inet = g_inet_address_new_any (G_SOCKET_FAMILY_IPV4);
    if (inet == NULL)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                     "'%s' is not a numeric IP address", bind_address);
        return NULL;
    }

    /* 2. A non-blocking datagram socket */
    self = g_object_new (LRG_TYPE_UDP_TRANSPORT, NULL);
    self->socket = g_socket_new (g_inet_address_get_family (inet), G_SOCKET_TYPE_DATAGRAM,
                                 G_SOCKET_PROTOCOL_UDP, error);
    if (self->socket == NULL)
        return NULL;
    g_socket_set_blocking (self->socket, FALSE);

    address = g_inet_socket_address_new (inet, port);
    if (!g_socket_bind (self->socket, address, FALSE, error))
        return NULL;

    /* 3. Learn the port the kernel picked for port 0 */
    local = g_socket_get_local_address (self->socket, error);
    if (local == NULL)
        return NULL;
    self->port = g_inet_socket_address_get_port (G_INET_SOCKET_ADDRESS (local));

    return g_steal_pointer (&self);
}

guint16
lrg_udp_transport_get_port (LrgUdpTransport *self)
{
    g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (self), 0);

    return self->port;
}

/* ==========================================================================
 * Secrets
 * ========================================================================== */

static void
put_le (guint8  *out,
        guint64  value,
        guint    size)
{
    guint i;

    for (i = 0; i < size; i++)
        out[i] = (guint8) (value >> (8 * i));
}

static guint64
get_le (const guint8 *in,
        guint         size)
{
    guint64 value = 0;
    guint i;

    for (i = 0; i < size; i++)
        value |= (guint64) in[i] << (8 * i);
    return value;
}

/* HMAC-SHA256 of two pieces */
static void
hmac_sha256 (const guint8 *key,
             gsize         key_size,
             const guint8 *a,
             gsize         a_size,
             const guint8 *b,
             gsize         b_size,
             guint8       *out)
{
    g_autoptr(GHmac) hmac = g_hmac_new (G_CHECKSUM_SHA256, key, key_size);
    gsize size = SECRET_SIZE;

    g_hmac_update (hmac, a, (gssize) a_size);
    if (b_size > 0)
        g_hmac_update (hmac, b, (gssize) b_size);
    g_hmac_get_digest (hmac, out, &size);
}

/*
 * derive_secret:
 *
 * HKDF-SHA256 (RFC 5869) with one block of output. The salt is the
 * sender's and the receiver's salt, or nothing for hellos; the info names
 * the purpose and the two ends.
 */
static void
derive_secret (GBytes       *key,
               const guint8 *sender_salt,
               const guint8 *receiver_salt,
               const gchar  *purpose,
               guint         sender,
               guint         receiver,
               guint8       *out)
{
    static const guint8 one = 1;
    guint8 salt[2 * SALT_SIZE] = { 0 };
    guint8 extracted[SECRET_SIZE];
    guint8 info[24] = { 0 };
    gconstpointer data;
    gsize size;

    if (sender_salt != NULL)
    {
        memcpy (salt, sender_salt, SALT_SIZE);
        memcpy (salt + SALT_SIZE, receiver_salt, SALT_SIZE);
    }
    g_strlcpy ((gchar *) info, purpose, 16);
    put_le (info + 16, sender, 4);
    put_le (info + 20, receiver, 4);

    data = g_bytes_get_data (key, &size);
    hmac_sha256 (salt, sizeof (salt), data, size, NULL, 0, extracted);
    hmac_sha256 (extracted, sizeof (extracted), info, sizeof (info), &one, 1, out);
    OPENSSL_cleanse (extracted, sizeof (extracted));
}

/* Whether @key can be one; sets @error */
static gboolean
check_key (GBytes  *key,
           GError **error)
{
    if (g_bytes_get_size (key) >= MIN_KEY_SIZE)
        return TRUE;
    g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                 "A key has %u bytes or more, this one %" G_GSIZE_FORMAT,
                 MIN_KEY_SIZE, g_bytes_get_size (key));
    return FALSE;
}

/*
 * start_link:
 *
 * A fresh salt and the handshake's secrets for a peer.
 */
static gboolean
start_link (LrgUdpTransport  *self,
            guint             number,
            Peer             *peer,
            GBytes           *key,
            GError          **error)
{
    guint8 salt[SALT_SIZE];

    if (RAND_bytes (salt, SALT_SIZE) != 1)
    {
        ERR_clear_error ();
        g_set_error_literal (error, G_IO_ERROR, G_IO_ERROR_FAILED,
                             "No random numbers for a secure link");
        return FALSE;
    }
    g_bytes_ref (key);
    g_clear_pointer (&peer->key, g_bytes_unref);
    peer->key = key;
    peer->secure = TRUE;
    memcpy (peer->salt, salt, SALT_SIZE);
    peer->has_peer_salt = FALSE;
    peer->has_offered = FALSE;
    peer->sent = 0;
    if (peer->retired == NULL)
        peer->retired = g_array_new (FALSE, FALSE, SALT_SIZE);
    g_array_set_size (peer->retired, 0);
    derive_secret (key, NULL, NULL, "lrg-udp hello", self->local_address, number,
                   peer->hello_send);
    derive_secret (key, NULL, NULL, "lrg-udp hello", number, self->local_address,
                   peer->hello_receive);
    return TRUE;
}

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
    if (key != NULL && !check_key (key, error))
        return FALSE;
    if (key != NULL && self->cipher == NULL)
        self->cipher = EVP_CIPHER_CTX_new ();

    if (key != NULL)
        g_bytes_ref (key);
    g_clear_pointer (&self->key, g_bytes_unref);
    self->key = key;
    self->local_address = local_address;
    return TRUE;
}

gboolean
lrg_udp_transport_set_peer_key (LrgUdpTransport  *self,
                                guint             peer,
                                GBytes           *key,
                                GError          **error)
{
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
    return check_key (key, error) && start_link (self, peer, state, key, error);
}

/* ==========================================================================
 * Peers
 * ========================================================================== */

gboolean
lrg_udp_transport_add_peer (LrgUdpTransport  *self,
                            guint             peer,
                            const gchar      *host,
                            guint16           port,
                            GError          **error)
{
    g_autoptr(GInetAddress) inet = NULL;
    Peer *state;

    g_return_val_if_fail (LRG_IS_UDP_TRANSPORT (self), FALSE);
    g_return_val_if_fail (host != NULL, FALSE);

    inet = g_inet_address_new_from_string (host);
    if (inet == NULL)
    {
        g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
                     "'%s' is not a numeric IP address", host);
        return FALSE;
    }

    state = g_new0 (Peer, 1);
    state->address = G_INET_SOCKET_ADDRESS (g_inet_socket_address_new (inet, port));
    if (self->key != NULL && !start_link (self, peer, state, self->key, error))
    {
        peer_free (state);
        return FALSE;
    }
    g_hash_table_insert (self->peers, GUINT_TO_POINTER (peer), state);
    return TRUE;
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
    return state != NULL && (!state->secure || state->has_peer_salt);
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

/* Best effort: a full send buffer is just another lost datagram */
static void
send_raw (LrgUdpTransport *self,
          Peer            *peer,
          gconstpointer    data,
          gsize            size)
{
    g_autoptr(GError) error = NULL;

    if (g_socket_send_to (self->socket, G_SOCKET_ADDRESS (peer->address), data, size,
                          NULL, &error) < 0)
        lrg_log_debug ("UDP send failed: %s", error->message);
}

/*
 * send_hello:
 *
 * Our salt and the newest salt heard from the peer. It asks for an answer
 * as long as the peer, or a new session of it, has not proved itself to us.
 */
static void
send_hello (LrgUdpTransport *self,
            Peer            *peer)
{
    guint8 hello[HELLO_SIZE] = { 0 };
    guint8 digest[SECRET_SIZE];
    gsize body = HELLO_SIZE - TAG_SIZE;

    put_le (hello, HELLO_MAGIC, 4);
    hello[4] = !peer->has_peer_salt || peer->has_offered;
    memcpy (hello + 5, peer->salt, SALT_SIZE);
    if (peer->has_offered)
        memcpy (hello + 5 + SALT_SIZE, peer->offered, SALT_SIZE);
    else if (peer->has_peer_salt)
        memcpy (hello + 5 + SALT_SIZE, peer->peer_salt, SALT_SIZE);
    hmac_sha256 (peer->hello_send, SECRET_SIZE, hello, body, NULL, 0, digest);
    memcpy (hello + body, digest, TAG_SIZE);
    send_raw (self, peer, hello, sizeof (hello));
}

/*
 * receive_hello:
 *
 * One step of the handshake. Returns %FALSE for a hello that is not the
 * peer's.
 */
static gboolean
receive_hello (LrgUdpTransport *self,
               guint            number,
               Peer            *peer,
               const guint8    *data,
               gsize            size)
{
    const guint8 *salt = data + 5;
    const guint8 *echo = data + 5 + SALT_SIZE;
    guint8 digest[SECRET_SIZE];
    gsize body = HELLO_SIZE - TAG_SIZE;
    gboolean wants_answer;
    gboolean known;
    guint i;

    if (size != HELLO_SIZE)
        return FALSE;
    hmac_sha256 (peer->hello_receive, SECRET_SIZE, data, body, NULL, 0, digest);
    if (CRYPTO_memcmp (digest, data + body, TAG_SIZE) != 0)
        return FALSE;

    /* 1. A salt that was replaced is a recording */
    for (i = 0; i < peer->retired->len; i++)
    {
        if (memcmp (peer->retired->data + (gsize) i * SALT_SIZE, salt, SALT_SIZE) == 0)
            return FALSE;
    }
    wants_answer = data[4] != 0;
    known = peer->has_peer_salt && memcmp (peer->peer_salt, salt, SALT_SIZE) == 0;

    /* 2. A salt we do not know: taken once it comes with ours */
    if (!known)
    {
        if (memcmp (echo, peer->salt, SALT_SIZE) == 0)
        {
            if (peer->has_peer_salt)
            {
                if (peer->retired->len >= MAX_RETIRED)
                    return FALSE;
                g_array_append_vals (peer->retired, peer->peer_salt, 1);
            }
            memcpy (peer->peer_salt, salt, SALT_SIZE);
            peer->has_peer_salt = TRUE;
            peer->has_offered = FALSE;
            derive_secret (peer->key, peer->salt, peer->peer_salt, "lrg-udp data",
                           self->local_address, number, peer->send_key);
            derive_secret (peer->key, peer->peer_salt, peer->salt, "lrg-udp data",
                           number, self->local_address, peer->receive_key);
            peer->highest = 0;
            memset (peer->seen, 0, sizeof (peer->seen));
        }
        else
        {
            memcpy (peer->offered, salt, SALT_SIZE);
            peer->has_offered = TRUE;
            wants_answer = TRUE;
        }
    }

    /* 3. One answer per hello that asks, so nothing is amplified */
    if (wants_answer)
        send_hello (self, peer);
    peer->has_offered = peer->has_offered && !peer->has_peer_salt;
    return TRUE;
}

static void
make_nonce (guint8  *nonce,
            guint64  counter)
{
    memset (nonce, 0, NONCE_SIZE);
    put_le (nonce + NONCE_SIZE - 8, counter, 8);
}

static void
lrg_udp_transport_send (LrgRollbackTransport *transport,
                        guint                 peer,
                        GBytes               *packet)
{
    LrgUdpTransport *self = LRG_UDP_TRANSPORT (transport);
    guint8 sealed[LRG_UDP_TRANSPORT_MAX_DATAGRAM];
    guint8 nonce[NONCE_SIZE];
    Peer *state;
    const guint8 *data;
    gsize size;
    gsize limit = LRG_UDP_TRANSPORT_MAX_DATAGRAM;
    gint length = 0;
    gint rest = 0;

    state = g_hash_table_lookup (self->peers, GUINT_TO_POINTER (peer));
    data = g_bytes_get_data (packet, &size);
    if (state != NULL && state->secure)
        limit -= LRG_UDP_TRANSPORT_OVERHEAD;
    if (state == NULL || size > limit)
    {
        lrg_log_debug ("Dropping datagram for peer %u (%s)", peer,
                       state == NULL ? "unknown peer" : "too large");
        return;
    }
    if (!state->secure)
    {
        send_raw (self, state, data, size);
        return;
    }
    if (!state->has_peer_salt)
    {
        send_hello (self, state);
        return;
    }

    put_le (sealed, DATA_MAGIC, 4);
    put_le (sealed + 4, ++state->sent, 8);
    make_nonce (nonce, state->sent);
    if (EVP_EncryptInit_ex (self->cipher, EVP_chacha20_poly1305 (), NULL,
                            state->send_key, nonce) != 1 ||
        EVP_EncryptUpdate (self->cipher, NULL, &length, sealed, DATA_HEADER) != 1 ||
        EVP_EncryptUpdate (self->cipher, sealed + DATA_HEADER, &length, data, (gint) size) != 1 ||
        EVP_EncryptFinal_ex (self->cipher, sealed + DATA_HEADER + length, &rest) != 1 ||
        EVP_CIPHER_CTX_ctrl (self->cipher, EVP_CTRL_AEAD_GET_TAG, TAG_SIZE,
                             sealed + DATA_HEADER + size) != 1)
    {
        ERR_clear_error ();
        lrg_log_debug ("Could not encrypt a datagram for peer %u", peer);
        return;
    }
    send_raw (self, state, sealed, DATA_HEADER + size + TAG_SIZE);
}

/*
 * is_fresh:
 *
 * The sliding window over the counters: one bit per datagram, and nothing
 * older than the window. @mark records the counter as seen.
 */
static gboolean
is_fresh (Peer     *peer,
          guint64   counter,
          gboolean  mark)
{
    guint bit = (guint) (counter % REPLAY_WINDOW);
    guint64 c;

    if (counter == 0)
        return FALSE;
    if (counter <= peer->highest &&
        (peer->highest - counter >= REPLAY_WINDOW ||
         (peer->seen[bit / 8] & (1u << (bit % 8))) != 0))
        return FALSE;
    if (!mark)
        return TRUE;

    if (counter > peer->highest)
    {
        if (counter - peer->highest >= REPLAY_WINDOW)
            memset (peer->seen, 0, sizeof (peer->seen));
        else
        {
            for (c = peer->highest + 1; c < counter; c++)
                peer->seen[(c % REPLAY_WINDOW) / 8] &= (guint8) ~(1u << (c % 8));
        }
        peer->highest = counter;
    }
    peer->seen[bit / 8] |= (guint8) (1u << (bit % 8));
    return TRUE;
}

/*
 * open_data:
 *
 * Returns the packet inside a datagram, or %NULL if it is not one the peer
 * sent on this link, or not for the first time.
 */
static GBytes *
open_data (LrgUdpTransport *self,
           Peer            *peer,
           guint8          *data,
           gsize            size)
{
    guint8 plain[LRG_UDP_TRANSPORT_MAX_DATAGRAM];
    guint8 nonce[NONCE_SIZE];
    guint64 counter;
    gint length = 0;
    gint rest = 0;
    gint body;

    if (!peer->has_peer_salt || size < LRG_UDP_TRANSPORT_OVERHEAD)
        return NULL;
    counter = get_le (data + 4, 8);
    if (!is_fresh (peer, counter, FALSE))
        return NULL;

    body = (gint) (size - LRG_UDP_TRANSPORT_OVERHEAD);
    make_nonce (nonce, counter);
    if (EVP_DecryptInit_ex (self->cipher, EVP_chacha20_poly1305 (), NULL,
                            peer->receive_key, nonce) != 1 ||
        EVP_DecryptUpdate (self->cipher, NULL, &length, data, DATA_HEADER) != 1 ||
        EVP_DecryptUpdate (self->cipher, plain, &length, data + DATA_HEADER, body) != 1 ||
        EVP_CIPHER_CTX_ctrl (self->cipher, EVP_CTRL_AEAD_SET_TAG, TAG_SIZE,
                             data + size - TAG_SIZE) != 1 ||
        EVP_DecryptFinal_ex (self->cipher, plain + length, &rest) != 1)
    {
        ERR_clear_error ();
        return NULL;
    }
    is_fresh (peer, counter, TRUE);
    return g_bytes_new (plain, (gsize) body);
}

static gboolean
peer_matches (GInetSocketAddress *a,
              GInetSocketAddress *b)
{
    return g_inet_socket_address_get_port (a) == g_inet_socket_address_get_port (b) &&
           g_inet_address_equal (g_inet_socket_address_get_address (a),
                                 g_inet_socket_address_get_address (b));
}

static Peer *
find_sender (LrgUdpTransport    *self,
             GInetSocketAddress *source,
             guint              *number)
{
    GHashTableIter iter;
    gpointer key;
    gpointer value;

    g_hash_table_iter_init (&iter, self->peers);
    while (g_hash_table_iter_next (&iter, &key, &value))
    {
        Peer *peer = value;

        if (peer_matches (source, peer->address))
        {
            *number = GPOINTER_TO_UINT (key);
            return peer;
        }
    }
    return NULL;
}

static GBytes *
lrg_udp_transport_receive (LrgRollbackTransport *transport,
                           guint                *peer)
{
    LrgUdpTransport *self = LRG_UDP_TRANSPORT (transport);
    guint8 buffer[LRG_UDP_TRANSPORT_MAX_DATAGRAM];

    /* Read until a packet from a known peer arrives or the socket is empty */
    for (;;)
    {
        g_autoptr(GSocketAddress) source = NULL;
        g_autoptr(GError) error = NULL;
        GBytes *packet = NULL;
        Peer *sender;
        gssize received;
        guint32 magic;

        received = g_socket_receive_from (self->socket, &source, (gchar *) buffer,
                                          sizeof (buffer), NULL, &error);
        if (received < 0)
        {
            /* An earlier datagram met a closed port: the next may be fine */
            if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CONNECTION_REFUSED))
                continue;
            if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK))
                lrg_log_debug ("UDP receive failed: %s", error->message);
            return NULL;
        }
        if (source == NULL || !G_IS_INET_SOCKET_ADDRESS (source))
            continue;

        sender = find_sender (self, G_INET_SOCKET_ADDRESS (source), peer);
        if (sender == NULL)
        {
            self->n_rejected++;
            continue;
        }
        if (!sender->secure)
            return g_bytes_new (buffer, (gsize) received);

        magic = received >= 4 ? (guint32) get_le (buffer, 4) : 0;
        if (magic == HELLO_MAGIC)
        {
            if (!receive_hello (self, *peer, sender, buffer, (gsize) received))
                self->n_rejected++;
            continue;
        }
        if (magic == DATA_MAGIC)
            packet = open_data (self, sender, buffer, (gsize) received);
        if (packet != NULL)
            return packet;
        self->n_rejected++;
    }
}

static void
lrg_udp_transport_iface_init (LrgRollbackTransportInterface *iface)
{
    iface->send = lrg_udp_transport_send;
    iface->receive = lrg_udp_transport_receive;
}
