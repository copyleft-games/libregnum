/* lrg-virtual-internet.h - an internet with routers, for tests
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

#include "lrg-datagram-socket.h"

G_BEGIN_DECLS

/**
 * LrgRouterRule:
 * @LRG_ROUTER_RULE_ANY: the same for every destination
 * @LRG_ROUTER_RULE_ADDRESS: by the address of the other side
 * @LRG_ROUTER_RULE_PORT: by its address and port
 *
 * How a router that shares one public address behaves, in the words of
 * RFC 4787. Asked twice: when does something sent get a port of its own
 * (mapping), and from whom is something let in (filtering). The old names:
 * any and any is a full cone, any and address a restricted cone, any and
 * port a port restricted cone, port and port a symmetric router.
 *
 * Since: 0.44
 */
typedef enum
{
	LRG_ROUTER_RULE_ANY,
	LRG_ROUTER_RULE_ADDRESS,
	LRG_ROUTER_RULE_PORT
} LrgRouterRule;

LRG_AVAILABLE_IN_ALL
GType lrg_router_rule_get_type (void) G_GNUC_CONST;
#define LRG_TYPE_ROUTER_RULE (lrg_router_rule_get_type ())

#define LRG_TYPE_VIRTUAL_INTERNET (lrg_virtual_internet_get_type ())

LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgVirtualInternet, lrg_virtual_internet, LRG, VIRTUAL_INTERNET, GObject)

/**
 * lrg_virtual_internet_new:
 * @seed: seed of delay and loss
 *
 * Creates an internet that exists only in this process, with a clock of its
 * own, to try how a game gets through routers. Sockets behind a router have
 * private addresses; the router gives them ports of its public one, and
 * lets in what its rules allow.
 *
 * Returns: (transfer full): a new #LrgVirtualInternet
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgVirtualInternet *lrg_virtual_internet_new (guint64 seed);

/**
 * lrg_virtual_internet_set_latency:
 * @self: an #LrgVirtualInternet
 * @latency: one way, in seconds
 * @jitter: up to so much more, by chance
 *
 * Within the network behind one router it is a tenth.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_virtual_internet_set_latency (LrgVirtualInternet *self,
                                       gdouble             latency,
                                       gdouble             jitter);

/**
 * lrg_virtual_internet_set_loss:
 * @self: an #LrgVirtualInternet
 * @loss: how many of the datagrams vanish, 0 to 1
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_virtual_internet_set_loss (LrgVirtualInternet *self,
                                    gdouble             loss);

/**
 * lrg_virtual_internet_advance:
 * @self: an #LrgVirtualInternet
 * @seconds: by how much
 *
 * Moves the clock; what has arrived by then can be received.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_virtual_internet_advance (LrgVirtualInternet *self,
                                   gdouble             seconds);

/**
 * lrg_virtual_internet_get_time:
 * @self: an #LrgVirtualInternet
 *
 * Returns: its clock in seconds
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gdouble lrg_virtual_internet_get_time (LrgVirtualInternet *self);

/**
 * lrg_virtual_internet_add_router:
 * @self: an #LrgVirtualInternet
 * @behind: the router this one is behind (a provider's own), or 0
 * @address: its numeric public address
 * @mapping: when something sent gets another port
 * @filtering: from whom something is let in
 *
 * Returns: the router's number, or 0 if @address is none or taken, or
 *   @behind does not exist
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
guint lrg_virtual_internet_add_router (LrgVirtualInternet *self,
                                       guint               behind,
                                       const gchar        *address,
                                       LrgRouterRule       mapping,
                                       LrgRouterRule       filtering);

/**
 * lrg_virtual_internet_set_router_hairpin:
 * @self: an #LrgVirtualInternet
 * @router: a router
 * @hairpin: whether two behind it reach one another by its public address
 *
 * Many routers do not do that, and neither do these unless told.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_virtual_internet_set_router_hairpin (LrgVirtualInternet *self,
                                              guint               router,
                                              gboolean            hairpin);

/**
 * lrg_virtual_internet_set_router_timeout:
 * @self: an #LrgVirtualInternet
 * @router: a router
 * @seconds: after how long without anything sent it forgets a port; 30 at
 *   first
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_virtual_internet_set_router_timeout (LrgVirtualInternet *self,
                                              guint               router,
                                              gdouble             seconds);

/**
 * lrg_virtual_internet_restart_router:
 * @self: an #LrgVirtualInternet
 * @router: a router
 * @address: (nullable): its new public address, or %NULL for the old one
 *
 * The router forgets all it knew, as one does that lost its line.
 *
 * Returns: %FALSE if there is no such router or @address cannot be had
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_virtual_internet_restart_router (LrgVirtualInternet *self,
                                              guint               router,
                                              const gchar        *address);

/**
 * lrg_virtual_internet_open:
 * @self: an #LrgVirtualInternet
 * @router: the router it is behind, or 0 for a public address
 * @address: its numeric address there
 * @port: its port, 0 for a free one
 * @error: (nullable): return location for an error
 *
 * Returns: (transfer full) (nullable): a socket, or %NULL
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
LrgDatagramSocket *lrg_virtual_internet_open (LrgVirtualInternet  *self,
                                              guint                router,
                                              const gchar         *address,
                                              guint16              port,
                                              GError             **error);

/**
 * lrg_virtual_internet_set_reachable:
 * @self: an #LrgVirtualInternet
 * @address: a public address
 * @reachable: %FALSE to lose everything from and to it
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_virtual_internet_set_reachable (LrgVirtualInternet *self,
                                         const gchar        *address,
                                         gboolean            reachable);

/**
 * lrg_virtual_internet_get_traffic:
 * @self: an #LrgVirtualInternet
 * @address: a public address
 * @datagrams_out: (out) (optional): how many were sent from it
 * @bytes_out: (out) (optional): and how many bytes
 * @datagrams_in: (out) (optional): how many arrived at it
 * @bytes_in: (out) (optional): and how many bytes
 *
 * Counts at the line of a public address, a router's or a socket's.
 *
 * Since: 0.44
 */
LRG_AVAILABLE_IN_ALL
void lrg_virtual_internet_get_traffic (LrgVirtualInternet *self,
                                       const gchar        *address,
                                       guint64            *datagrams_out,
                                       guint64            *bytes_out,
                                       guint64            *datagrams_in,
                                       guint64            *bytes_in);

G_END_DECLS
