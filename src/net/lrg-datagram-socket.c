/* lrg-datagram-socket.c - something that sends and receives datagrams
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 */

#include "config.h"

#define LRG_LOG_DOMAIN LRG_LOG_DOMAIN_NET

#include "lrg-datagram-socket.h"
#include "../lrg-log.h"

#include <string.h>
#ifdef G_OS_WIN32
#include <winsock2.h>
#else
#include <sys/socket.h>
#endif

G_DEFINE_INTERFACE (LrgDatagramSocket, lrg_datagram_socket, G_TYPE_OBJECT)

static void
lrg_datagram_socket_default_init (LrgDatagramSocketInterface *iface)
{
}

void
lrg_datagram_socket_send (LrgDatagramSocket  *self,
                          GInetSocketAddress *to,
                          gconstpointer       data,
                          gsize               size)
{
	g_return_if_fail (LRG_IS_DATAGRAM_SOCKET (self));
	g_return_if_fail (G_IS_INET_SOCKET_ADDRESS (to));
	g_return_if_fail (data != NULL || size == 0);

	LRG_DATAGRAM_SOCKET_GET_IFACE (self)->send (self, to, data, size);
}

GBytes *
lrg_datagram_socket_receive (LrgDatagramSocket   *self,
                             GInetSocketAddress **from)
{
	g_autoptr(GInetSocketAddress) source = NULL;
	GBytes                       *data;

	g_return_val_if_fail (LRG_IS_DATAGRAM_SOCKET (self), NULL);

	if (from != NULL)
		*from = NULL;
	data = LRG_DATAGRAM_SOCKET_GET_IFACE (self)->receive (self, &source);
	if (data != NULL && from != NULL)
		*from = g_steal_pointer (&source);
	return data;
}

GInetSocketAddress *
lrg_datagram_socket_get_local_address (LrgDatagramSocket *self)
{
	g_return_val_if_fail (LRG_IS_DATAGRAM_SOCKET (self), NULL);

	return LRG_DATAGRAM_SOCKET_GET_IFACE (self)->get_local_address (self);
}

/* ==========================================================================
 * The real one
 * ========================================================================== */

struct _LrgUdpSocket
{
	GObject             parent_instance;

	GSocket            *socket;
	GInetSocketAddress *local;
};

static void lrg_udp_socket_iface_init (LrgDatagramSocketInterface *iface);

G_DEFINE_FINAL_TYPE_WITH_CODE (LrgUdpSocket, lrg_udp_socket, G_TYPE_OBJECT,
                               G_IMPLEMENT_INTERFACE (LRG_TYPE_DATAGRAM_SOCKET, lrg_udp_socket_iface_init))

/*
 * On a socket for both kinds an IPv4 address is written as an IPv6 one,
 * ::ffff:a.b.c.d. Nobody else has to know: these two change it on the way
 * out and in.
 */
static GInetSocketAddress *
map_out (GInetSocketAddress *address)
{
	GInetAddress           *inet = g_inet_socket_address_get_address (address);
	g_autoptr(GInetAddress) mapped = NULL;
	guint8                  bytes[16] = { 0 };

	if (g_inet_address_get_family (inet) != G_SOCKET_FAMILY_IPV4)
		return g_object_ref (address);
	bytes[10] = 0xff;
	bytes[11] = 0xff;
	memcpy (bytes + 12, g_inet_address_to_bytes (inet), 4);
	mapped = g_inet_address_new_from_bytes (bytes, G_SOCKET_FAMILY_IPV6);
	return G_INET_SOCKET_ADDRESS (g_inet_socket_address_new (mapped, g_inet_socket_address_get_port (address)));
}

static GInetSocketAddress *
map_in (GInetSocketAddress *address)
{
	static const guint8     prefix[12] = { 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff };
	GInetAddress           *inet = g_inet_socket_address_get_address (address);
	g_autoptr(GInetAddress) plain = NULL;
	const guint8           *bytes = g_inet_address_to_bytes (inet);

	if (g_inet_address_get_family (inet) != G_SOCKET_FAMILY_IPV6 || memcmp (bytes, prefix, sizeof prefix) != 0)
		return g_object_ref (address);
	plain = g_inet_address_new_from_bytes (bytes + 12, G_SOCKET_FAMILY_IPV4);
	return G_INET_SOCKET_ADDRESS (g_inet_socket_address_new (plain, g_inet_socket_address_get_port (address)));
}

static void
lrg_udp_socket_send (LrgDatagramSocket  *socket,
                     GInetSocketAddress *to,
                     gconstpointer       data,
                     gsize               size)
{
	LrgUdpSocket                 *self = LRG_UDP_SOCKET (socket);
	g_autoptr(GInetSocketAddress) mapped = NULL;
	g_autoptr(GError)             error = NULL;

	mapped = g_socket_get_family (self->socket) == G_SOCKET_FAMILY_IPV6 ? map_out (to) : g_object_ref (to);
	/* best effort: a full send buffer is just another lost datagram */
	if (g_socket_send_to (self->socket, G_SOCKET_ADDRESS (mapped), data, size, NULL, &error) < 0)
		lrg_debug (LRG_LOG_DOMAIN_NET, "UDP send failed: %s", error->message);
}

static GBytes *
lrg_udp_socket_receive (LrgDatagramSocket   *socket,
                        GInetSocketAddress **from)
{
	LrgUdpSocket *self = LRG_UDP_SOCKET (socket);
	guint8        buffer[LRG_UDP_SOCKET_MAX_SIZE];

	for (;;)
	{
		g_autoptr(GSocketAddress) source = NULL;
		g_autoptr(GError)         error = NULL;
		gssize                    size;

		size = g_socket_receive_from (self->socket, &source, (gchar *) buffer, sizeof buffer, NULL, &error);
		if (size < 0)
		{
			/* an earlier datagram met a closed port: the next may be fine */
			if (g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CONNECTION_REFUSED) ||
			    g_error_matches (error, G_IO_ERROR, G_IO_ERROR_CONNECTION_CLOSED) ||
			    g_error_matches (error, G_IO_ERROR, G_IO_ERROR_MESSAGE_TOO_LARGE))
				continue;
			if (!g_error_matches (error, G_IO_ERROR, G_IO_ERROR_WOULD_BLOCK))
				lrg_debug (LRG_LOG_DOMAIN_NET, "UDP receive failed: %s", error->message);
			return NULL;
		}
		if (source == NULL || !G_IS_INET_SOCKET_ADDRESS (source))
			continue;
		*from = map_in (G_INET_SOCKET_ADDRESS (source));
		return g_bytes_new (buffer, (gsize) size);
	}
}

static GInetSocketAddress *
lrg_udp_socket_get_local_address (LrgDatagramSocket *socket)
{
	return LRG_UDP_SOCKET (socket)->local;
}

static void
lrg_udp_socket_iface_init (LrgDatagramSocketInterface *iface)
{
	iface->send = lrg_udp_socket_send;
	iface->receive = lrg_udp_socket_receive;
	iface->get_local_address = lrg_udp_socket_get_local_address;
}

static void
lrg_udp_socket_finalize (GObject *object)
{
	LrgUdpSocket *self = LRG_UDP_SOCKET (object);

	if (self->socket != NULL)
		g_socket_close (self->socket, NULL);
	g_clear_object (&self->socket);
	g_clear_object (&self->local);

	G_OBJECT_CLASS (lrg_udp_socket_parent_class)->finalize (object);
}

static void
lrg_udp_socket_class_init (LrgUdpSocketClass *klass)
{
	G_OBJECT_CLASS (klass)->finalize = lrg_udp_socket_finalize;
}

static void
lrg_udp_socket_init (LrgUdpSocket *self)
{
}

LrgUdpSocket *
lrg_udp_socket_new (const gchar  *bind_address,
                    guint16       port,
                    GError      **error)
{
	g_autoptr(LrgUdpSocket)   self = NULL;
	g_autoptr(GInetAddress)   inet = NULL;
	g_autoptr(GSocketAddress) address = NULL;

	/* numeric only: no name is looked up, that would block */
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

	self = g_object_new (LRG_TYPE_UDP_SOCKET, NULL);
	self->socket = g_socket_new (g_inet_address_get_family (inet), G_SOCKET_TYPE_DATAGRAM,
	                             G_SOCKET_PROTOCOL_UDP, error);
	if (self->socket == NULL)
		return NULL;
	g_socket_set_blocking (self->socket, FALSE);
	address = g_inet_socket_address_new (inet, port);
	if (!g_socket_bind (self->socket, address, FALSE, error))
		return NULL;

	/* the system picks the port for port 0 */
	self->local = G_INET_SOCKET_ADDRESS (g_socket_get_local_address (self->socket, error));
	if (self->local == NULL)
		return NULL;
	return g_steal_pointer (&self);
}

gboolean
lrg_udp_socket_set_buffer_size (LrgUdpSocket *self,
                                guint         bytes)
{
	gboolean ok;

	g_return_val_if_fail (LRG_IS_UDP_SOCKET (self), FALSE);

	bytes = MIN (bytes, (guint) G_MAXINT);
	ok = g_socket_set_option (self->socket, SOL_SOCKET, SO_RCVBUF, (gint) bytes, NULL);
	return g_socket_set_option (self->socket, SOL_SOCKET, SO_SNDBUF, (gint) bytes, NULL) && ok;
}

GSocket *
lrg_udp_socket_get_socket (LrgUdpSocket *self)
{
	g_return_val_if_fail (LRG_IS_UDP_SOCKET (self), NULL);

	return self->socket;
}
