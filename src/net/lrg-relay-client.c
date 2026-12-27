/* lrg-relay-client.c - the other end of an LrgRelayServer
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * It asks until it is let in, and gets in again when the relay was started
 * anew, or when a router gave this machine another address. What only says
 * that something went wrong and cannot be proved is told, never obeyed.
 */

#include "config.h"

#include "lrg-relay-client-private.h"

#include <openssl/crypto.h>
#include <string.h>

/* All in milliseconds */
#define FIRST_WAIT      (250)
#define MOST_WAIT       (4000)
#define KEEP_INTERVAL   (5000)     /* well within what routers remember */
#define KEEP_AGAIN      (1000)
#define SILENCE         (12000)    /* after which the relay counts as gone */
#define UNREACHABLE     (5000)
#define QUICK_TRIES     (12u)      /* before it asks less often */
#define COOKIE_TRIES    (8u)       /* joins with one cookie: it may have grown old */

GInetSocketAddress *
_lrg_relay_parse_address (const gchar  *host,
                          guint16       port,
                          GError      **error)
{
	g_autoptr(GInetAddress) inet = g_inet_address_new_from_string (host);

	if (inet == NULL || port == 0)
	{
		g_set_error (error, G_IO_ERROR, G_IO_ERROR_INVALID_ARGUMENT,
		             inet == NULL ? "'%s' is not a numeric IP address" : "The relay %s has no port", host);
		return NULL;
	}
	return G_INET_SOCKET_ADDRESS (g_inet_socket_address_new (inet, port));
}

static void
member_free (LrgRelayMember *member)
{
	g_clear_object (&member->place);
	g_clear_pointer (&member->homes, g_ptr_array_unref);
	g_free (member);
}

static void
forget_arriving (LrgRelayClient *self)
{
	g_ptr_array_set_size (self->arriving, 0);
	self->arriving_parts = 0;
}

/* Tries to get in, from the first question on */
static void
begin (LrgRelayClient *self)
{
	self->state = LRG_RELAY_STATE_KNOCKING;
	self->began_at = self->now;
	self->asked_at = G_MININT64 / 2;
	self->wait = FIRST_WAIT;
	self->tries = 0;
	self->rtt = -1.0;
	forget_arriving (self);
}

LrgRelayClient *
_lrg_relay_client_new (LrgDatagramSocket    *socket,
                       GInetSocketAddress   *relay,
                       const LrgRelayTicket *ticket,
                       const LrgRelayEvents *events,
                       gpointer              user_data)
{
	LrgRelayClient *self = g_new0 (LrgRelayClient, 1);

	self->socket = g_object_ref (socket);
	self->relay = g_object_ref (relay);
	self->ticket = lrg_relay_ticket_copy (ticket);
	self->events = *events;
	self->user_data = user_data;
	self->homes = g_ptr_array_new_with_free_func (g_object_unref);
	self->members = g_ptr_array_new_with_free_func ((GDestroyNotify) member_free);
	self->arriving = g_ptr_array_new_with_free_func ((GDestroyNotify) member_free);
	self->seconds_left = G_MAXINT64;
	self->now = G_MININT64;
	begin (self);
	return self;
}

static void
send_sealed (LrgRelayClient *self,
             LrgRelayKind    kind,
             gconstpointer   data,
             gsize           size)
{
	guint8 out[LRG_RELAY_MAX_DATAGRAM];
	gsize  length = _lrg_relay_seal_make (&self->seal, kind, data, size, out);

	if (length > 0)
		lrg_datagram_socket_send (self->socket, self->relay, out, length);
}

void
_lrg_relay_client_free (LrgRelayClient *self)
{
	if (self == NULL)
		return;
	if (self->state == LRG_RELAY_STATE_IN)
		send_sealed (self, LRG_RELAY_KIND_BYE, NULL, 0);
	_lrg_relay_seal_clear (&self->seal);
	g_clear_pointer (&self->ticket, lrg_relay_ticket_free);
	g_clear_pointer (&self->homes, g_ptr_array_unref);
	g_clear_pointer (&self->members, g_ptr_array_unref);
	g_clear_pointer (&self->arriving, g_ptr_array_unref);
	g_clear_object (&self->place);
	g_clear_object (&self->relay);
	g_clear_object (&self->socket);
	g_clear_error (&self->error);
	g_free (self);
}

void
_lrg_relay_client_set_ticket (LrgRelayClient       *self,
                              const LrgRelayTicket *ticket)
{
	lrg_relay_ticket_free (self->ticket);
	self->ticket = lrg_relay_ticket_copy (ticket);
	g_clear_error (&self->error);
	begin (self);
}

void
_lrg_relay_client_add_home (LrgRelayClient     *self,
                            GInetSocketAddress *home)
{
	guint i;

	for (i = 0; i < self->homes->len; i++)
		if (_lrg_wire_same_place (g_ptr_array_index (self->homes, i), home))
			return;
	if (self->homes->len < LRG_RELAY_MAX_PLACES)
		g_ptr_array_add (self->homes, g_object_ref (home));
}

/* ==========================================================================
 * Asking
 * ========================================================================== */

static void
knock (LrgRelayClient *self)
{
	guint8  data[LRG_RELAY_KNOCK_SIZE];
	LrgWire wire;

	_lrg_relay_begin (&wire, data, sizeof data, LRG_RELAY_KIND_KNOCK);
	_lrg_wire_put_data (&wire, self->ticket->bytes, LRG_RELAY_TICKET_SIZE);
	lrg_datagram_socket_send (self->socket, self->relay, data, wire.at);
}

static void
join (LrgRelayClient *self)
{
	guint8  data[LRG_RELAY_KNOCK_SIZE + LRG_RELAY_COOKIE_SIZE + 18 +
	             LRG_RELAY_MAX_PLACES * LRG_RELAY_PLACE_SIZE + LRG_LINK_TAG_SIZE];
	guint8  digest[LRG_LINK_SECRET_SIZE];
	LrgWire wire;
	guint   i;
	guint   n = self->hidden ? 0 : self->homes->len;

	/* grows from one start of the program to the next too */
	self->counter = MAX (self->counter + 1, (guint64) g_get_real_time ());
	_lrg_relay_begin (&wire, data, sizeof data, LRG_RELAY_KIND_JOIN);
	_lrg_wire_put_data (&wire, self->ticket->bytes, LRG_RELAY_TICKET_SIZE);
	_lrg_wire_put_data (&wire, self->cookie, sizeof self->cookie);
	_lrg_wire_put (&wire, self->counter, 8);
	_lrg_wire_put (&wire, self->seal.session, 8);
	_lrg_wire_put (&wire, self->hidden ? LRG_RELAY_FLAG_HIDDEN : 0u, 1);
	_lrg_wire_put (&wire, n, 1);
	for (i = 0; i < n; i++)
		_lrg_wire_put_place (&wire, g_ptr_array_index (self->homes, i));
	_lrg_link_hmac (self->ticket->key, sizeof self->ticket->key, data, wire.at, NULL, 0, digest);
	_lrg_wire_put_data (&wire, digest, LRG_LINK_TAG_SIZE);
	lrg_datagram_socket_send (self->socket, self->relay, data, wire.at);
}

static void
keep (LrgRelayClient *self)
{
	guint8 data[8];

	_lrg_link_put_le (data, self->version, 4);
	_lrg_link_put_le (data + 4, (guint64) self->now, 4);
	send_sealed (self, LRG_RELAY_KIND_KEEP, data, sizeof data);
	self->kept_at = self->now;
}

void
_lrg_relay_client_step (LrgRelayClient *self,
                        gint64          now)
{
	if (self->now == G_MININT64)
		self->began_at = now;
	self->now = MAX (self->now, now);
	switch (self->state)
	{
	case LRG_RELAY_STATE_KNOCKING:
	case LRG_RELAY_STATE_JOINING:
		if (self->error == NULL && self->now - self->began_at >= UNREACHABLE)
			g_set_error_literal (&self->error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_UNREACHABLE,
			                     "The relay does not answer");
		if (self->now - self->asked_at < self->wait)
			break;
		if (self->state == LRG_RELAY_STATE_JOINING && ++self->joins > COOKIE_TRIES)
			self->state = LRG_RELAY_STATE_KNOCKING;
		self->asked_at = self->now;
		self->wait = ++self->tries < QUICK_TRIES ? FIRST_WAIT : MIN (self->wait * 2, MOST_WAIT);
		if (self->state == LRG_RELAY_STATE_KNOCKING)
			knock (self);
		else
			join (self);
		break;
	case LRG_RELAY_STATE_IN:
		if (self->now - self->heard >= SILENCE)
			begin (self);
		else if (self->now - self->kept_at >= (self->kept_at > self->heard ? KEEP_AGAIN : KEEP_INTERVAL))
			keep (self);
		break;
	case LRG_RELAY_STATE_OUT:
	default:
		break;
	}
}

/* ==========================================================================
 * Answers
 * ========================================================================== */

static void
set_error (LrgRelayClient *self,
           guint           code)
{
	static const gchar *const texts[] = {
		"The relay does not take this ticket",
		"The time of the ticket for the relay is over",
		"Somebody else uses the ticket for the relay",
		"The relay is full",
		"The connection to the relay is too slow for this match",
		"The relay speaks another version",
	};

	g_clear_error (&self->error);
	if (code < G_N_ELEMENTS (texts))
		g_set_error_literal (&self->error, LRG_RELAY_ERROR, (gint) code, texts[code]);
	else
		g_set_error_literal (&self->error, LRG_RELAY_ERROR, LRG_RELAY_ERROR_TICKET, "The relay refuses, for no reason known here");
}

/* A tag over all of the datagram before it, by the ticket's key */
static gboolean
check_tag (LrgRelayClient *self,
           LrgWire        *wire)
{
	gsize         signed_size = wire->at;
	const guint8 *tag = _lrg_wire_get_data (wire, LRG_LINK_TAG_SIZE);
	guint8        digest[LRG_LINK_SECRET_SIZE];

	if (tag == NULL || wire->at != wire->size)
		return FALSE;
	_lrg_link_hmac (self->ticket->key, sizeof self->ticket->key, wire->data, signed_size, NULL, 0, digest);
	return CRYPTO_memcmp (digest, tag, LRG_LINK_TAG_SIZE) == 0;
}

static void
handle_cookie (LrgRelayClient *self,
               LrgWire        *wire)
{
	const guint8 *cookie = _lrg_wire_get_data (wire, LRG_RELAY_COOKIE_SIZE);

	if (cookie == NULL || self->state != LRG_RELAY_STATE_KNOCKING)
		return;
	memcpy (self->cookie, cookie, sizeof self->cookie);
	self->state = LRG_RELAY_STATE_JOINING;
	self->asked_at = self->now;
	self->wait = FIRST_WAIT;
	self->joins = 1;
	join (self);
}

static void
handle_welcome (LrgRelayClient *self,
                LrgWire        *wire)
{
	guint64                        counter = _lrg_wire_get (wire, 8);
	guint64                        session = _lrg_wire_get (wire, 8);
	g_autoptr(GInetSocketAddress)  place = _lrg_wire_get_place (wire);
	gint64                         left = (gint64) _lrg_wire_get (wire, 4);

	if (self->state != LRG_RELAY_STATE_JOINING || !check_tag (self, wire) || counter != self->counter)
		return;
	_lrg_relay_seal_init (&self->seal, self->ticket->key, session, FALSE);
	self->state = LRG_RELAY_STATE_IN;
	self->heard = self->now;
	self->kept_at = self->now;
	self->seconds_left = left;
	self->left_at = self->now;
	self->version = 0;
	g_set_object (&self->place, place);
	g_clear_error (&self->error);
	keep (self);       /* measures the way */
}

static void
handle_refused (LrgRelayClient *self,
                LrgWire        *wire)
{
	guint   code = (guint) _lrg_wire_get (wire, 1);
	guint64 counter = _lrg_wire_get (wire, 8);

	if ((self->state != LRG_RELAY_STATE_JOINING && self->state != LRG_RELAY_STATE_KNOCKING) || wire->bad)
		return;
	/* not proved: anybody can say that, so it goes on asking */
	if (!check_tag (self, wire) || counter != self->counter)
	{
		if (code == LRG_RELAY_ERROR_TICKET || code == LRG_RELAY_ERROR_VERSION)
			set_error (self, code);
		return;
	}
	set_error (self, code);
	if (code == LRG_RELAY_ERROR_EXPIRED || code == LRG_RELAY_ERROR_TICKET)
		self->state = LRG_RELAY_STATE_OUT;
	else
		self->wait = MOST_WAIT / 2;
}

static void
handle_rejoin (LrgRelayClient *self,
               LrgWire        *wire)
{
	guint64 session = _lrg_wire_get (wire, 8);

	/* only who saw our datagrams knows that number */
	if (self->state == LRG_RELAY_STATE_IN && !wire->bad && session == self->seal.session)
		begin (self);
}

static void
handle_members (LrgRelayClient *self,
                LrgWire        *wire)
{
	guint32 version = (guint32) _lrg_wire_get (wire, 4);
	guint   part = (guint) _lrg_wire_get (wire, 1);
	guint   parts = (guint) _lrg_wire_get (wire, 1);
	guint   n = (guint) _lrg_wire_get (wire, 1);
	guint   i;

	if (wire->bad || part >= parts || parts > 32 || (gint32) (version - self->version) < 0)
		return;
	if (version != self->arriving_version || self->arriving_parts == 0)
	{
		forget_arriving (self);
		self->arriving_version = version;
	}
	if ((self->arriving_parts & (1u << part)) != 0)
		return;
	for (i = 0; i < n && !wire->bad; i++)
	{
		LrgRelayMember *member = g_new0 (LrgRelayMember, 1);
		guint           flags;
		guint           homes;

		member->number = (guint) _lrg_wire_get (wire, 4);
		flags = (guint) _lrg_wire_get (wire, 1);
		member->hidden = (flags & LRG_RELAY_FLAG_HIDDEN) != 0;
		member->place = _lrg_wire_get_place (wire);
		member->homes = g_ptr_array_new_with_free_func (g_object_unref);
		for (homes = (guint) _lrg_wire_get (wire, 1); homes > 0 && !wire->bad; homes--)
		{
			GInetSocketAddress *home = _lrg_wire_get_place (wire);

			if (home != NULL)
				g_ptr_array_add (member->homes, home);
		}
		g_ptr_array_add (self->arriving, member);
	}
	if (wire->bad)
	{
		forget_arriving (self);
		return;
	}
	self->arriving_parts |= 1u << part;
	if (self->arriving_parts != (parts == 32 ? G_MAXUINT32 : (1u << parts) - 1u))
		return;
	{
		GPtrArray *old = self->members;

		self->members = self->arriving;
		self->arriving = old;
	}
	self->version = version;
	forget_arriving (self);
	keep (self);       /* or the relay sends it again */
	if (self->events.members != NULL)
		self->events.members (self->user_data);
}

static void
handle_sealed (LrgRelayClient *self,
               const guint8   *data,
               gsize           size)
{
	guint8  plain[LRG_RELAY_MAX_DATAGRAM];
	gssize  length;
	LrgWire wire;

	if (self->state != LRG_RELAY_STATE_IN || size > sizeof plain)
		return;
	length = _lrg_relay_seal_open (&self->seal, data, size, plain);
	if (length < 0)
		return;
	self->heard = self->now;
	_lrg_wire_init (&wire, plain, (gsize) length);
	switch ((LrgRelayKind) data[5])
	{
	case LRG_RELAY_KIND_PONG:
	{
		guint32                       sent = (guint32) _lrg_wire_get (&wire, 4);
		gint64                        left = (gint64) _lrg_wire_get (&wire, 4);
		g_autoptr(GInetSocketAddress) place = _lrg_wire_get_place (&wire);
		gdouble                       rtt = (gdouble) ((guint32) self->now - sent) / 1000.0;

		if (wire.bad)
			break;
		self->rtt = self->rtt < 0.0 ? rtt : self->rtt + (rtt - self->rtt) * 0.25;
		self->seconds_left = left;
		self->left_at = self->now;
		if (place != NULL)
			g_set_object (&self->place, place);
		break;
	}
	case LRG_RELAY_KIND_MEMBERS:
		handle_members (self, &wire);
		break;
	case LRG_RELAY_KIND_START:
		if (length == 8 && self->events.start != NULL)
			self->events.start ((guint32) _lrg_link_get_le (plain, 4), (guint32) _lrg_link_get_le (plain + 4, 4),
			                    self->user_data);
		break;
	case LRG_RELAY_KIND_HELD:
		if (length == 4 + LRG_RELAY_HELD_SIZE && self->events.held != NULL)
			self->events.held ((guint32) _lrg_link_get_le (plain, 4), (guint32) _lrg_link_get_le (plain + 4, 4),
			                   plain + 12, self->user_data);
		break;
	case LRG_RELAY_KIND_BYE:
		set_error (self, length > 0 ? plain[0] : G_MAXUINT);
		self->state = LRG_RELAY_STATE_OUT;
		break;
	default:
		break;
	}
}

gboolean
_lrg_relay_client_receive (LrgRelayClient     *self,
                           GInetSocketAddress *from,
                           GBytes             *datagram)
{
	gsize         size;
	const guint8 *data = g_bytes_get_data (datagram, &size);
	guint32       magic;
	LrgWire       wire;

	if (!_lrg_wire_same_place (from, self->relay))
		return FALSE;
	if (size < 6 || size > LRG_RELAY_MAX_DATAGRAM)
		return TRUE;
	magic = (guint32) _lrg_link_get_le (data, 4);
	if (magic == LRG_RELAY_DATA_MAGIC || magic == LRG_RELAY_STREAM_MAGIC)
	{
		gboolean is_data = magic == LRG_RELAY_DATA_MAGIC;

		if (self->state != LRG_RELAY_STATE_IN || size < (is_data ? LRG_RELAY_DATA_HEADER : LRG_RELAY_STREAM_HEADER) ||
		    _lrg_link_get_le (data + 4, 8) != self->seal.session)
			return TRUE;
		self->heard = self->now;
		if (is_data && self->events.data != NULL)
			self->events.data ((guint) _lrg_link_get_le (data + 12, 4), data + LRG_RELAY_DATA_HEADER,
			                   size - LRG_RELAY_DATA_HEADER, self->user_data);
		else if (!is_data && self->events.record != NULL)
			self->events.record ((guint32) _lrg_link_get_le (data + 12, 4), (guint32) _lrg_link_get_le (data + 16, 4),
			                     data + LRG_RELAY_STREAM_HEADER, size - LRG_RELAY_STREAM_HEADER, self->user_data);
		return TRUE;
	}
	if (magic != LRG_RELAY_CONTROL_MAGIC)
		return TRUE;
	_lrg_wire_init (&wire, (guint8 *) data, size);
	wire.at = 6;
	/* A relay of another version says so in its own words. The layout of a
	 * refusal is therefore the same in every version: do not change it. */
	if (data[4] != LRG_RELAY_VERSION)
	{
		if (data[5] == LRG_RELAY_KIND_REFUSED && size > 6 && data[6] == LRG_RELAY_ERROR_VERSION)
			handle_refused (self, &wire);
		return TRUE;
	}
	switch ((LrgRelayKind) data[5])
	{
	case LRG_RELAY_KIND_COOKIE:
		handle_cookie (self, &wire);
		break;
	case LRG_RELAY_KIND_WELCOME:
		handle_welcome (self, &wire);
		break;
	case LRG_RELAY_KIND_REFUSED:
		handle_refused (self, &wire);
		break;
	case LRG_RELAY_KIND_REJOIN:
		handle_rejoin (self, &wire);
		break;
	default:
		handle_sealed (self, data, size);
		break;
	}
	return TRUE;
}

void
_lrg_relay_client_pump (LrgRelayClient *self)
{
	guint n;

	for (n = 0; n < 4096; n++)
	{
		g_autoptr(GInetSocketAddress) from = NULL;
		g_autoptr(GBytes)             datagram = lrg_datagram_socket_receive (self->socket, &from);

		if (datagram == NULL)
			return;
		_lrg_relay_client_receive (self, from, datagram);
	}
}

/* ==========================================================================
 * Data
 * ========================================================================== */

gboolean
_lrg_relay_client_send_data (LrgRelayClient *self,
                             guint           member,
                             gconstpointer   data,
                             gsize           size)
{
	guint8 out[LRG_RELAY_MAX_DATAGRAM];

	if (self->state != LRG_RELAY_STATE_IN || size > sizeof out - LRG_RELAY_DATA_HEADER)
		return FALSE;
	_lrg_link_put_le (out, LRG_RELAY_DATA_MAGIC, 4);
	_lrg_link_put_le (out + 4, self->seal.session, 8);
	_lrg_link_put_le (out + 12, member, 4);
	memcpy (out + LRG_RELAY_DATA_HEADER, data, size);
	lrg_datagram_socket_send (self->socket, self->relay, out, size + LRG_RELAY_DATA_HEADER);
	return TRUE;
}

gboolean
_lrg_relay_client_send_record (LrgRelayClient *self,
                               guint32         stream,
                               guint32         sequence,
                               guint8          flags,
                               gconstpointer   data,
                               gsize           size)
{
	guint8 out[LRG_RELAY_MAX_DATAGRAM];

	if (self->state != LRG_RELAY_STATE_IN || size > LRG_RELAY_MAX_RECORD)
		return FALSE;
	_lrg_link_put_le (out, LRG_RELAY_STREAM_MAGIC, 4);
	_lrg_link_put_le (out + 4, self->seal.session, 8);
	_lrg_link_put_le (out + 12, stream, 4);
	_lrg_link_put_le (out + 16, sequence, 4);
	out[20] = flags;
	memcpy (out + LRG_RELAY_STREAM_HEADER, data, size);
	lrg_datagram_socket_send (self->socket, self->relay, out, size + LRG_RELAY_STREAM_HEADER);
	return TRUE;
}

void
_lrg_relay_client_send_held (LrgRelayClient  *self,
                             guint32          stream,
                             LrgStreamWindow *window)
{
	guint8 data[4 + LRG_RELAY_HELD_SIZE];

	if (self->state != LRG_RELAY_STATE_IN)
		return;
	_lrg_link_put_le (data, stream, 4);
	_lrg_link_put_le (data + 4, window->base, 4);
	_lrg_link_put_le (data + 8, 0, 4);
	_lrg_stream_window_describe (window, data + 12);
	send_sealed (self, LRG_RELAY_KIND_HELD, data, sizeof data);
}
