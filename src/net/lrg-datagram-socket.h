/* lrg-datagram-socket.h - something that sends and receives datagrams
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

#include <gio/gio.h>
#include "../lrg-version.h"

G_BEGIN_DECLS

#define LRG_TYPE_DATAGRAM_SOCKET (lrg_datagram_socket_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_INTERFACE (LrgDatagramSocket, lrg_datagram_socket, LRG, DATAGRAM_SOCKET, GObject)

/**
 * LrgDatagramSocketInterface:
 * @parent_iface: the parent interface
 * @send: sends one datagram without blocking; a datagram that cannot be
 *   sent is lost like any other
 * @receive: returns the next datagram that waits and where it came from, or
 *   %NULL. Must not block.
 * @get_local_address: returns the address it is bound to
 *
 * What #LrgUdpTransport, #LrgRelayServer and #LrgRelayClient talk through:
 * #LrgUdpSocket is a real one, those of #LrgVirtualInternet are simulated,
 * with routers, delay and loss.
 *
 * Since: 0.44
 */
struct _LrgDatagramSocketInterface
{
	GTypeInterface parent_iface;

	/*< public >*/
	void                 (*send)              (LrgDatagramSocket   *self,
	                                           GInetSocketAddress  *to,
	                                           gconstpointer        data,
	                                           gsize                size);
	GBytes *             (*receive)           (LrgDatagramSocket   *self,
	                                           GInetSocketAddress **from);
	GInetSocketAddress * (*get_local_address) (LrgDatagramSocket   *self);

	/*< private >*/
	gpointer _reserved[5];
};

/**
 * lrg_datagram_socket_send:
 * @self: an #LrgDatagramSocket
 * @to: where to
 * @data: (array length=size) (element-type guint8): what
 * @size: how many bytes
 *
 * Sends a datagram, best effort.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_datagram_socket_send (LrgDatagramSocket  *self,
                               GInetSocketAddress *to,
                               gconstpointer       data,
                               gsize               size);

/**
 * lrg_datagram_socket_receive:
 * @self: an #LrgDatagramSocket
 * @from: (out) (transfer full) (optional) (nullable): who sent it
 *
 * Returns: (transfer full) (nullable): the next datagram, or %NULL if none
 *   waits
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
GBytes *lrg_datagram_socket_receive (LrgDatagramSocket   *self,
                                     GInetSocketAddress **from);

/**
 * lrg_datagram_socket_get_local_address:
 * @self: an #LrgDatagramSocket
 *
 * Returns: (transfer none): the address it is bound to, as the machine
 *   itself sees it
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
GInetSocketAddress *lrg_datagram_socket_get_local_address (LrgDatagramSocket *self);

/**
 * LRG_UDP_SOCKET_MAX_SIZE:
 *
 * The largest datagram an #LrgUdpSocket receives whole; of a larger one the
 * rest is lost, and whoever checks it refuses it.
 *
 * Since: 0.44
 */
#define LRG_UDP_SOCKET_MAX_SIZE (2048)

#define LRG_TYPE_UDP_SOCKET (lrg_udp_socket_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgUdpSocket, lrg_udp_socket, LRG, UDP_SOCKET, GObject)

/**
 * lrg_udp_socket_new:
 * @bind_address: (nullable): numeric local address, %NULL for any IPv4 and
 *   "::" for any of both kinds
 * @port: local port, 0 for one the system picks
 * @error: (nullable): return location for an error
 *
 * Opens a UDP socket that never blocks. One bound to "::" also speaks IPv4,
 * where the system allows it; IPv4 addresses look like ordinary ones there
 * too.
 *
 * Returns: (transfer full) (nullable): a new #LrgUdpSocket, or %NULL
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgUdpSocket *lrg_udp_socket_new (const gchar  *bind_address,
                                  guint16       port,
                                  GError      **error);

/**
 * lrg_udp_socket_set_buffer_size:
 * @self: an #LrgUdpSocket
 * @bytes: how much the system holds while the program does something else
 *
 * Asks for larger buffers, both ways; the system may give less. For a relay
 * that serves many.
 *
 * Returns: whether the system took it
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_udp_socket_set_buffer_size (LrgUdpSocket *self,
                                         guint         bytes);

/**
 * lrg_udp_socket_get_socket:
 * @self: an #LrgUdpSocket
 *
 * For a main loop that wants to wake up when something arrives
 * (g_socket_create_source()).
 *
 * Returns: (transfer none): the socket
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
GSocket *lrg_udp_socket_get_socket (LrgUdpSocket *self);

G_END_DECLS
