/* lrg-udp-transport-private.h - what LrgNatTraversal does with a transport
 *
 * Copyright 2026 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * A route is where datagrams for a peer go: an address, or NULL for the
 * relay. The transport uses one route for each peer; finding and choosing
 * them is the traversal's work.
 */

#pragma once

#include "lrg-udp-transport.h"

G_BEGIN_DECLS

typedef struct
{
    /* A datagram of the relay's protocol; TRUE if it was one. The function
     * hands what other players sent to _lrg_udp_transport_take(). */
    gboolean (*relay_received) (GInetSocketAddress *from,
                                GBytes             *data,
                                gpointer            user_data);
    /* Sends a finished datagram to a peer by way of the relay */
    void     (*relay_send)     (guint               peer,
                                gconstpointer       data,
                                gsize               size,
                                gpointer            user_data);
    /* The peer proved to be at @from (NULL: behind the relay) */
    gboolean (*heard)          (guint               peer,
                                GInetSocketAddress *from,
                                gpointer            user_data);
    /* A sealed probe of the peer */
    void     (*probed)         (guint               peer,
                                GInetSocketAddress *from,
                                GBytes             *probe,
                                gpointer            user_data);
} LrgTransportHooks;

G_GNUC_INTERNAL void     _lrg_udp_transport_set_hooks  (LrgUdpTransport         *self,
                                                        const LrgTransportHooks *hooks,
                                                        gpointer                 user_data);
G_GNUC_INTERNAL gboolean _lrg_udp_transport_has_key    (LrgUdpTransport         *self);
G_GNUC_INTERNAL guint    _lrg_udp_transport_get_number (LrgUdpTransport         *self);
G_GNUC_INTERNAL LrgDatagramSocket *
                         _lrg_udp_transport_get_socket (LrgUdpTransport         *self);
/* A peer whose address is not known yet: it goes by the relay */
G_GNUC_INTERNAL gboolean _lrg_udp_transport_add_unplaced (LrgUdpTransport       *self,
                                                        guint                    peer,
                                                        GError                 **error);
G_GNUC_INTERNAL void     _lrg_udp_transport_set_route  (LrgUdpTransport         *self,
                                                        guint                    peer,
                                                        GInetSocketAddress      *route);
G_GNUC_INTERNAL void     _lrg_udp_transport_send_hello (LrgUdpTransport         *self,
                                                        guint                    peer,
                                                        GInetSocketAddress      *route);
G_GNUC_INTERNAL gboolean _lrg_udp_transport_send_probe (LrgUdpTransport         *self,
                                                        guint                    peer,
                                                        GInetSocketAddress      *route,
                                                        gconstpointer            data,
                                                        gsize                    size);
/* A datagram of @peer that came by the relay */
G_GNUC_INTERNAL void     _lrg_udp_transport_take       (LrgUdpTransport         *self,
                                                        guint                    peer,
                                                        const guint8            *data,
                                                        gsize                    size);
/* Reads what waits, and keeps packets for lrg_rollback_transport_receive() */
G_GNUC_INTERNAL void     _lrg_udp_transport_pump       (LrgUdpTransport         *self);

G_END_DECLS
