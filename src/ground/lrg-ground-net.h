/* lrg-ground-net.h
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * LrgGroundNet: one ground on several machines.
 *
 * docs/modules/ground/net.org
 */

#pragma once

#if !defined(LIBREGNUM_INSIDE) && !defined(LIBREGNUM_COMPILATION)
#error "Only <libregnum.h> can be included directly."
#endif

#include <gio/gio.h>
#include "../lrg-version.h"
#include "lrg-ground.h"

G_BEGIN_DECLS

/**
 * LRG_GROUND_NET_LEAST:
 *
 * The least bytes that a page may have: the largest row of columns fits into it.
 *
 * Since: 0.50
 */
#define LRG_GROUND_NET_LEAST (1000)

#define LRG_TYPE_GROUND_NET (lrg_ground_net_get_type ())

/**
 * LrgGroundNet:
 *
 * The ground of a host, and of guests who look at it.  The host sends what is another than by
 * nature, row by row and only what changed; guests need the same cover, soils and shape.  A
 * guest's own wheels may press its ground at once: what the host says comes over it.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
G_DECLARE_FINAL_TYPE (LrgGroundNet, lrg_ground_net, LRG, GROUND_NET, GObject)

/**
 * lrg_ground_net_new:
 * @ground: the ground on this machine
 * @host: whether this one decides
 *
 * Returns: (transfer full): a new #LrgGroundNet
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
LrgGroundNet * lrg_ground_net_new (LrgGround *ground,
                                   gboolean   host);

/**
 * lrg_ground_net_is_host:
 * @self: an #LrgGroundNet
 *
 * Returns: whether this machine decides
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_net_is_host (LrgGroundNet *self);

/**
 * lrg_ground_net_update:
 * @self: an #LrgGroundNet of the host
 *
 * Looks what changed.  Call it after each step of the world.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_net_update (LrgGroundNet *self);

/**
 * lrg_ground_net_tell_blast:
 * @self: an #LrgGroundNet of the host
 * @at: (array fixed-size=3): m, where it went off
 * @charge: kg of TNT
 *
 * Tells the guests of a blast, so that they see earth fly at once: #LrgGroundNet::blast.
 *
 * Returns: %FALSE for numbers that cannot be
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_net_tell_blast (LrgGroundNet  *self,
                                    const gdouble *at,
                                    gdouble        charge);

/**
 * lrg_ground_net_build_page:
 * @self: an #LrgGroundNet of the host
 * @viewer: number of a guest
 * @x: m, where this guest looks from
 * @z: m
 * @radius: m around there that ground is sent of
 * @budget: most bytes of the page, %LRG_GROUND_NET_LEAST at least
 * @more: (out) (optional): whether something did not fit
 *
 * What a guest does not have yet, the nearest first.  Somebody who comes late has nothing, and
 * gets all of it in this way over some pages.
 *
 * Returns: (transfer full) (nullable): a message for lrg_ground_net_take_page(), %NULL when there
 *   is nothing to say
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_ground_net_build_page (LrgGroundNet *self,
                                    guint         viewer,
                                    gdouble       x,
                                    gdouble       z,
                                    gdouble       radius,
                                    guint         budget,
                                    gboolean     *more);

/**
 * lrg_ground_net_take_page:
 * @self: an #LrgGroundNet of a guest
 * @page: a message of lrg_ground_net_build_page()
 * @error: return location for an error
 *
 * Pages may come twice, late or in another order.  The bytes are not trusted.
 *
 * Returns: %FALSE with %G_IO_ERROR_INVALID_DATA for something that is no page of this ground, or
 *   %G_IO_ERROR_NOT_SUPPORTED for one of another version; nothing has changed then
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_net_take_page (LrgGroundNet  *self,
                                   GBytes        *page,
                                   GError       **error);

/**
 * lrg_ground_net_make_reply:
 * @self: an #LrgGroundNet of a guest
 *
 * What has arrived, and which tiles are not as the host says.  Send one every few ticks while
 * there is one: without it the host sends everything again.
 *
 * Returns: (transfer full) (nullable): a message for lrg_ground_net_take_reply(), %NULL when no
 *   page came since the last one
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
GBytes * lrg_ground_net_make_reply (LrgGroundNet *self);

/**
 * lrg_ground_net_take_reply:
 * @self: an #LrgGroundNet of the host
 * @viewer: the guest that it came from, as the transport knows it
 * @reply: a message of lrg_ground_net_make_reply()
 * @error: return location for an error
 *
 * The bytes are not trusted.
 *
 * Returns: %FALSE with %G_IO_ERROR_INVALID_DATA for something that no guest says, or
 *   %G_IO_ERROR_NOT_SUPPORTED for one of another version; nothing has changed then
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
gboolean lrg_ground_net_take_reply (LrgGroundNet  *self,
                                    guint          viewer,
                                    GBytes        *reply,
                                    GError       **error);

/**
 * lrg_ground_net_forget:
 * @self: an #LrgGroundNet of the host
 * @viewer: a guest who has gone, or who begins anew
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_net_forget (LrgGroundNet *self,
                            guint         viewer);

/**
 * lrg_ground_net_get_counters:
 * @self: an #LrgGroundNet
 * @pages: (out) (optional): how many pages were made, or taken by a guest
 * @rows: (out) (optional): how many rows of 32 columns were in them
 * @repairs: (out) (optional): how many tiles were not as they should be, and are sent again
 *
 * Work done so far.
 *
 * Since: 0.50
 */
LRG_AVAILABLE_IN_ALL
void lrg_ground_net_get_counters (LrgGroundNet *self,
                                  guint64      *pages,
                                  guint64      *rows,
                                  guint64      *repairs);

G_END_DECLS
