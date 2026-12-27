/* lrg-relay-ticket.c - tickets, and the parts of the relay's protocol
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * A ticket is 60 bytes that say what it allows, the last 16 of them a tag
 * by the secret of lobby and relay, and a key made from the same bytes and
 * the same secret. The bytes are sent to the relay in the clear; the key
 * never is. The relay makes it anew from the bytes, so it needs no list of
 * tickets, and whoever only saw the bytes cannot use them.
 */

#include "config.h"

#include "lrg-relay-private.h"

#include <openssl/crypto.h>
#include <openssl/err.h>
#include <openssl/rand.h>
#include <string.h>

#define TICKET_BODY  (LRG_RELAY_TICKET_SIZE - LRG_LINK_TAG_SIZE)
#define ALL_ROLES    (LRG_RELAY_ROLE_PLAYER | LRG_RELAY_ROLE_BROADCAST | LRG_RELAY_ROLE_VIEWER)

G_DEFINE_QUARK (lrg-relay-error-quark, lrg_relay_error)
G_DEFINE_BOXED_TYPE (LrgRelayTicket, lrg_relay_ticket, lrg_relay_ticket_copy, lrg_relay_ticket_free)
G_DEFINE_FLAGS_TYPE (LrgRelayRole, lrg_relay_role,
                     G_DEFINE_ENUM_VALUE (LRG_RELAY_ROLE_PLAYER, "player"),
                     G_DEFINE_ENUM_VALUE (LRG_RELAY_ROLE_BROADCAST, "broadcast"),
                     G_DEFINE_ENUM_VALUE (LRG_RELAY_ROLE_VIEWER, "viewer"))

/* ==========================================================================
 * Tickets
 * ========================================================================== */

/* The tag and the key of a ticket's bytes */
static void
make_proofs (GBytes       *secret,
             const guint8 *bytes,
             guint8       *tag,
             guint8       *key)
{
	static const gchar for_tag[] = "lrg-relay tag";
	static const gchar for_key[] = "lrg-relay key";
	gconstpointer      data;
	gsize              size;

	data = g_bytes_get_data (secret, &size);
	_lrg_link_hmac (data, size, for_tag, sizeof for_tag, bytes, TICKET_BODY, tag);
	_lrg_link_hmac (data, size, for_key, sizeof for_key, bytes, TICKET_BODY, key);
}

LrgRelayTicket *
lrg_relay_ticket_new (GBytes        *secret,
                      const gchar   *room,
                      guint          member,
                      LrgRelayRole   role,
                      gint64         valid_until,
                      guint          bytes_per_second,
                      GError       **error)
{
	g_autoptr(GChecksum)  sum = g_checksum_new (G_CHECKSUM_SHA256);
	LrgRelayTicket       *self;
	LrgWire               wire;
	guint8                digest[LRG_LINK_SECRET_SIZE];
	guint8                serial[8];
	gsize                 size = sizeof digest;

	g_return_val_if_fail (secret != NULL, NULL);
	g_return_val_if_fail (room != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	if (g_bytes_get_size (secret) < LRG_LINK_MIN_KEY_SIZE || (role & ALL_ROLES) == 0 || (role & ~ALL_ROLES) != 0)
	{
		g_set_error_literal (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET,
		                     g_bytes_get_size (secret) < LRG_LINK_MIN_KEY_SIZE ?
		                     "The secret of a relay has 16 bytes or more" : "A ticket allows something");
		return NULL;
	}
	if (RAND_bytes (serial, sizeof serial) != 1)
	{
		ERR_clear_error ();
		g_set_error_literal (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET, "No random numbers for a ticket");
		return NULL;
	}
	g_checksum_update (sum, (const guchar *) room, -1);
	g_checksum_get_digest (sum, digest, &size);

	self = g_new0 (LrgRelayTicket, 1);
	_lrg_wire_init (&wire, self->bytes, sizeof self->bytes);
	_lrg_wire_put (&wire, LRG_RELAY_VERSION, 1);
	_lrg_wire_put (&wire, (guint64) role, 1);
	_lrg_wire_put (&wire, 0, 2);
	_lrg_wire_put (&wire, member, 4);
	_lrg_wire_put (&wire, (guint64) MAX (valid_until, 0), 8);
	_lrg_wire_put (&wire, bytes_per_second, 4);
	_lrg_wire_put_data (&wire, digest, 16);
	_lrg_wire_put_data (&wire, serial, sizeof serial);
	make_proofs (secret, self->bytes, digest, self->key);
	_lrg_wire_put_data (&wire, digest, LRG_LINK_TAG_SIZE);
	return self;
}

void
_lrg_relay_ticket_read (const guint8  *bytes,
                        LrgRelayClaim *out)
{
	out->role = (LrgRelayRole) bytes[1];
	out->member = (guint) _lrg_link_get_le (bytes + 4, 4);
	out->valid_until = (gint64) (_lrg_link_get_le (bytes + 8, 8) & G_MAXINT64);
	out->bytes_per_second = (guint) _lrg_link_get_le (bytes + 16, 4);
	memcpy (out->room, bytes + 20, sizeof out->room);
	memcpy (out->serial, bytes + 36, sizeof out->serial);
}

gboolean
_lrg_relay_ticket_check (GBytes       *secret,
                         const guint8 *bytes,
                         guint8       *key)
{
	guint8 tag[LRG_LINK_SECRET_SIZE];

	make_proofs (secret, bytes, tag, key);
	return bytes[0] == LRG_RELAY_VERSION && CRYPTO_memcmp (tag, bytes + TICKET_BODY, LRG_LINK_TAG_SIZE) == 0;
}

LrgRelayTicket *
lrg_relay_ticket_new_from_string (const gchar  *text,
                                  GError      **error)
{
	g_autofree guchar *data = NULL;
	LrgRelayTicket    *self = NULL;
	gsize              size = 0;

	g_return_val_if_fail (text != NULL, NULL);
	g_return_val_if_fail (error == NULL || *error == NULL, NULL);

	/* base64 drops what it does not know, so the length alone says little */
	if (strlen (text) == ((sizeof self->bytes + sizeof self->key + 2) / 3) * 4)
		data = g_base64_decode (text, &size);
	if (data == NULL || size != sizeof self->bytes + sizeof self->key ||
	    data[0] != LRG_RELAY_VERSION || (data[1] & ALL_ROLES) == 0)
	{
		g_set_error_literal (error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET, "This is no ticket of a relay");
		return NULL;
	}
	self = g_new0 (LrgRelayTicket, 1);
	memcpy (self->bytes, data, sizeof self->bytes);
	memcpy (self->key, data + sizeof self->bytes, sizeof self->key);
	OPENSSL_cleanse (data, size);
	return self;
}

gchar *
lrg_relay_ticket_to_string (const LrgRelayTicket *self)
{
	guint8  data[sizeof self->bytes + sizeof self->key];
	gchar  *text;

	g_return_val_if_fail (self != NULL, NULL);

	memcpy (data, self->bytes, sizeof self->bytes);
	memcpy (data + sizeof self->bytes, self->key, sizeof self->key);
	text = g_base64_encode (data, sizeof data);
	OPENSSL_cleanse (data, sizeof data);
	return text;
}

LrgRelayTicket *
lrg_relay_ticket_copy (const LrgRelayTicket *self)
{
	g_return_val_if_fail (self != NULL, NULL);

	return g_memdup2 (self, sizeof *self);
}

void
lrg_relay_ticket_free (LrgRelayTicket *self)
{
	if (self == NULL)
		return;
	OPENSSL_cleanse (self, sizeof *self);
	g_free (self);
}

guint
lrg_relay_ticket_get_member (const LrgRelayTicket *self)
{
	LrgRelayClaim claim;

	g_return_val_if_fail (self != NULL, 0);

	_lrg_relay_ticket_read (self->bytes, &claim);
	return claim.member;
}

LrgRelayRole
lrg_relay_ticket_get_role (const LrgRelayTicket *self)
{
	LrgRelayClaim claim;

	g_return_val_if_fail (self != NULL, 0);

	_lrg_relay_ticket_read (self->bytes, &claim);
	return claim.role;
}

gint64
lrg_relay_ticket_get_valid_until (const LrgRelayTicket *self)
{
	LrgRelayClaim claim;

	g_return_val_if_fail (self != NULL, 0);

	_lrg_relay_ticket_read (self->bytes, &claim);
	return claim.valid_until;
}

guint
lrg_relay_ticket_get_bytes_per_second (const LrgRelayTicket *self)
{
	LrgRelayClaim claim;

	g_return_val_if_fail (self != NULL, 0);

	_lrg_relay_ticket_read (self->bytes, &claim);
	return claim.bytes_per_second;
}

/* ==========================================================================
 * Reading and writing
 * ========================================================================== */

void
_lrg_wire_init (LrgWire *wire,
                guint8  *data,
                gsize    size)
{
	wire->data = data;
	wire->size = size;
	wire->at = 0;
	wire->bad = FALSE;
}

void
_lrg_wire_put (LrgWire *wire,
               guint64  value,
               guint    bytes)
{
	if (wire->bad || wire->size - wire->at < bytes)
	{
		wire->bad = TRUE;
		return;
	}
	_lrg_link_put_le (wire->data + wire->at, value, bytes);
	wire->at += bytes;
}

void
_lrg_wire_put_data (LrgWire       *wire,
                    gconstpointer  data,
                    gsize          size)
{
	if (wire->bad || wire->size - wire->at < size)
	{
		wire->bad = TRUE;
		return;
	}
	if (size > 0)
		memcpy (wire->data + wire->at, data, size);
	wire->at += size;
}

/* u8 4, 6 or 0 for none, 16 bytes, u16 port */
void
_lrg_wire_put_place (LrgWire            *wire,
                     GInetSocketAddress *place)
{
	guint8        bytes[16] = { 0 };
	GInetAddress *address = place != NULL ? g_inet_socket_address_get_address (place) : NULL;

	if (address == NULL)
	{
		_lrg_wire_put (wire, 0, 1);
		_lrg_wire_put_data (wire, bytes, sizeof bytes);
		_lrg_wire_put (wire, 0, 2);
		return;
	}
	memcpy (bytes, g_inet_address_to_bytes (address), g_inet_address_get_native_size (address));
	_lrg_wire_put (wire, g_inet_address_get_family (address) == G_SOCKET_FAMILY_IPV6 ? 6 : 4, 1);
	_lrg_wire_put_data (wire, bytes, sizeof bytes);
	_lrg_wire_put (wire, g_inet_socket_address_get_port (place), 2);
}

guint64
_lrg_wire_get (LrgWire *wire,
               guint    bytes)
{
	guint64 value;

	if (wire->bad || wire->size - wire->at < bytes)
	{
		wire->bad = TRUE;
		return 0;
	}
	value = _lrg_link_get_le (wire->data + wire->at, bytes);
	wire->at += bytes;
	return value;
}

const guint8 *
_lrg_wire_get_data (LrgWire *wire,
                    gsize    size)
{
	const guint8 *data;

	if (wire->bad || wire->size - wire->at < size)
	{
		wire->bad = TRUE;
		return NULL;
	}
	data = wire->data + wire->at;
	wire->at += size;
	return data;
}

GInetSocketAddress *
_lrg_wire_get_place (LrgWire *wire)
{
	guint                   kind = (guint) _lrg_wire_get (wire, 1);
	const guint8           *bytes = _lrg_wire_get_data (wire, 16);
	guint16                 port = (guint16) _lrg_wire_get (wire, 2);
	g_autoptr(GInetAddress) address = NULL;

	if (wire->bad || (kind != 4 && kind != 6) || port == 0)
		return NULL;
	address = g_inet_address_new_from_bytes (bytes, kind == 6 ? G_SOCKET_FAMILY_IPV6 : G_SOCKET_FAMILY_IPV4);
	return G_INET_SOCKET_ADDRESS (g_inet_socket_address_new (address, port));
}

gboolean
_lrg_wire_same_place (GInetSocketAddress *a,
                      GInetSocketAddress *b)
{
	return a == b ||
	       (a != NULL && b != NULL &&
	        g_inet_socket_address_get_port (a) == g_inet_socket_address_get_port (b) &&
	        g_inet_address_equal (g_inet_socket_address_get_address (a), g_inet_socket_address_get_address (b)));
}

void
_lrg_relay_begin (LrgWire      *wire,
                  guint8       *data,
                  gsize         size,
                  LrgRelayKind  kind)
{
	_lrg_wire_init (wire, data, size);
	_lrg_wire_put (wire, LRG_RELAY_CONTROL_MAGIC, 4);
	_lrg_wire_put (wire, LRG_RELAY_VERSION, 1);
	_lrg_wire_put (wire, (guint64) kind, 1);
}

/* ==========================================================================
 * Sealed control datagrams
 * ========================================================================== */

void
_lrg_relay_seal_init (LrgRelaySeal *self,
                      const guint8 *ticket_key,
                      guint64       session,
                      gboolean      is_relay)
{
	static const gchar up[] = "lrg-relay up";
	static const gchar down[] = "lrg-relay down";
	guint8             salt[8];

	_lrg_relay_seal_clear (self);
	self->cipher = EVP_CIPHER_CTX_new ();
	self->session = session;
	/* the relay picks a session at random, so the keys never come twice */
	_lrg_link_put_le (salt, session, sizeof salt);
	_lrg_link_hkdf (ticket_key, LRG_LINK_SECRET_SIZE, salt, sizeof salt, up, sizeof up,
	                is_relay ? self->receive_key : self->send_key);
	_lrg_link_hkdf (ticket_key, LRG_LINK_SECRET_SIZE, salt, sizeof salt, down, sizeof down,
	                is_relay ? self->send_key : self->receive_key);
}

void
_lrg_relay_seal_clear (LrgRelaySeal *self)
{
	g_clear_pointer (&self->cipher, EVP_CIPHER_CTX_free);
	OPENSSL_cleanse (self, sizeof *self);
}

gsize
_lrg_relay_seal_make (LrgRelaySeal  *self,
                      LrgRelayKind   kind,
                      gconstpointer  data,
                      gsize          size,
                      guint8        *out)
{
	LrgWire wire;

	_lrg_relay_begin (&wire, out, LRG_RELAY_CONTROL_HEADER, kind);
	_lrg_wire_put (&wire, self->session, 8);
	_lrg_wire_put (&wire, ++self->sent, 8);
	if (self->cipher == NULL ||
	    !_lrg_link_encrypt (self->cipher, self->send_key, self->sent, out, LRG_RELAY_CONTROL_HEADER,
	                        size > 0 ? data : (gconstpointer) "", size, out + LRG_RELAY_CONTROL_HEADER))
		return 0;
	return LRG_RELAY_CONTROL_HEADER + size + LRG_LINK_TAG_SIZE;
}

gssize
_lrg_relay_seal_open (LrgRelaySeal *self,
                      const guint8 *data,
                      gsize         size,
                      guint8       *out)
{
	guint64 counter;

	if (self->cipher == NULL || size < LRG_RELAY_CONTROL_HEADER + LRG_LINK_TAG_SIZE ||
	    _lrg_link_get_le (data + 6, 8) != self->session)
		return -1;
	/* each counts once; what was overtaken by 64 others is too old */
	counter = _lrg_link_get_le (data + 14, 8);
	if ((counter <= self->received &&
	     (self->received - counter >= 64 || (self->seen & (G_GUINT64_CONSTANT (1) << (self->received - counter))) != 0)) ||
	    !_lrg_link_decrypt (self->cipher, self->receive_key, counter, data, LRG_RELAY_CONTROL_HEADER,
	                        data + LRG_RELAY_CONTROL_HEADER, size - LRG_RELAY_CONTROL_HEADER, out))
		return -1;
	if (counter > self->received)
	{
		self->seen = counter - self->received >= 64 ? 0 : self->seen << (counter - self->received);
		self->received = counter;
	}
	self->seen |= G_GUINT64_CONSTANT (1) << (self->received - counter);
	return (gssize) (size - LRG_RELAY_CONTROL_HEADER - LRG_LINK_TAG_SIZE);
}

/* ==========================================================================
 * Which records are there
 * ========================================================================== */

/* How long after a record was sent it counts as lost, in ms: a little more
 * than it takes for the receiver to say that it has it */
#define FIRST_PATIENCE   (300)
#define LEAST_PATIENCE   (120)
#define MOST_PATIENCE    (2000)
#define ANSWER_DELAY     (60)

#define BIT(array, slot)        (((array)[(slot) / 8] & (1u << ((slot) % 8))) != 0)
#define SET_BIT(array, slot)    ((array)[(slot) / 8] |= (guint8) (1u << ((slot) % 8)))
#define CLEAR_BIT(array, slot)  ((array)[(slot) / 8] &= (guint8) ~(1u << ((slot) % 8)))

void
_lrg_stream_window_begin (LrgStreamWindow *self,
                          guint32          base)
{
	memset (self, 0, sizeof *self);
	self->base = base;
	self->next = base;
	self->patience = FIRST_PATIENCE;
}

/* Moves the window on; what comes into it was neither sent nor held */
static void
move_to (LrgStreamWindow *self,
         guint32          base)
{
	guint32 by = base - self->base;
	guint32 i;

	for (i = 0; i < MIN (by, LRG_RELAY_WINDOW); i++)
	{
		guint slot = (self->base + i) % LRG_RELAY_WINDOW;

		self->sent_at[slot] = 0;
		CLEAR_BIT (self->held, slot);
		CLEAR_BIT (self->again, slot);
	}
	self->base = base;
	if ((gint32) (self->next - base) < 0)
		self->next = base;
}

gboolean
_lrg_stream_window_heard (LrgStreamWindow *self,
                          gint64           now,
                          guint32          base,
                          const guint8    *held)
{
	guint32 i;

	/* old news, or records that were never sent */
	if ((gint32) (base - self->base) < 0 || (gint32) (self->next - base) < 0)
		return FALSE;
	if (base != self->base && base - self->base <= LRG_RELAY_WINDOW)
	{
		guint slot = (base - 1) % LRG_RELAY_WINDOW;

		/* of one sent twice nobody knows which of the two arrived */
		if (self->sent_at[slot] != 0 && !BIT (self->again, slot))
		{
			gint64 took = CLAMP ((now - self->sent_at[slot]) * 3 / 2 + ANSWER_DELAY, LEAST_PATIENCE, MOST_PATIENCE);

			self->patience += (took - self->patience) / 4;
		}
	}
	move_to (self, base);
	for (i = 0; i < self->next - base && i < LRG_RELAY_WINDOW; i++)
		if (BIT (held, i))
			SET_BIT (self->held, (base + i) % LRG_RELAY_WINDOW);
	return TRUE;
}

gboolean
_lrg_stream_window_take (LrgStreamWindow *self,
                         guint32          sequence,
                         gint64           now)
{
	guint slot = sequence % LRG_RELAY_WINDOW;

	if (sequence - self->base >= LRG_RELAY_WINDOW || BIT (self->held, slot))
		return FALSE;
	if (self->sent_at[slot] != 0)
	{
		if (now - self->sent_at[slot] < self->patience)
			return FALSE;
		SET_BIT (self->again, slot);
	}
	self->sent_at[slot] = MAX (now, 1);
	if ((gint32) (sequence + 1 - self->next) > 0)
		self->next = sequence + 1;
	return TRUE;
}

gboolean
_lrg_stream_window_receive (LrgStreamWindow *self,
                            guint32          sequence)
{
	guint slot = sequence % LRG_RELAY_WINDOW;

	if (sequence - self->base >= LRG_RELAY_WINDOW || BIT (self->held, slot))
		return FALSE;
	SET_BIT (self->held, slot);
	if ((gint32) (sequence + 1 - self->next) > 0)
		self->next = sequence + 1;
	for (slot = self->base % LRG_RELAY_WINDOW; BIT (self->held, slot); slot = self->base % LRG_RELAY_WINDOW)
	{
		CLEAR_BIT (self->held, slot);
		self->base++;
	}
	return TRUE;
}

void
_lrg_stream_window_describe (LrgStreamWindow *self,
                             guint8          *held)
{
	guint i;

	memset (held, 0, LRG_RELAY_WINDOW / 8);
	for (i = 0; i < LRG_RELAY_WINDOW; i++)
		if (BIT (self->held, (self->base + i) % LRG_RELAY_WINDOW))
			SET_BIT (held, i);
}

gboolean
_lrg_stream_window_has_gap (LrgStreamWindow *self)
{
	return self->next != self->base;
}
